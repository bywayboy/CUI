/*
 * res_crc.c - CRC32 slice-by-8 (算法与 RemoteCtrl/agent/zip.c 相同)
 *
 * 注意: 不用 x86 的 crc32 指令 —— 那是 CRC-32C (Castagnoli),
 * 与 ZIP/zlib 要求的 CRC-32 (IEEE) 位级不同。
 */
#include <stdint.h>
#include <string.h>
#include "res/res_crc.h"

static uint32_t crc_tbl[8][256];
static int crc_ready = 0;

static void crc_init_(void)
{
	unsigned i;
	int k, t;

	for (i = 0; i < 256; i++) {
		uint32_t c = i;
		for (k = 0; k < 8; k++)
			c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
		crc_tbl[0][i] = c;
	}
	for (t = 1; t < 8; t++)
		for (i = 0; i < 256; i++)
			crc_tbl[t][i] = (crc_tbl[t - 1][i] >> 8) ^
				crc_tbl[0][crc_tbl[t - 1][i] & 0xFF];
	crc_ready = 1;
}

static uint32_t crc_upd_(uint32_t c, const unsigned char *p, int n)
{
	int i = 0;

	if (!crc_ready) crc_init_();   /* 只读表, 多线程首次并发写入同值无害 */
	for (; i + 8 <= n; i += 8) {
		uint32_t u, v;
		uint64_t cc;
		memcpy(&u, p + i, 4);
		memcpy(&v, p + i + 4, 4);
		cc = (uint64_t)c ^ (uint64_t)u ^ ((uint64_t)v << 32);
		c = crc_tbl[7][cc & 0xFF] ^ crc_tbl[6][(cc >> 8) & 0xFF] ^
			crc_tbl[5][(cc >> 16) & 0xFF] ^ crc_tbl[4][(cc >> 24) & 0xFF] ^
			crc_tbl[3][(cc >> 32) & 0xFF] ^ crc_tbl[2][(cc >> 40) & 0xFF] ^
			crc_tbl[1][(cc >> 48) & 0xFF] ^ crc_tbl[0][(cc >> 56) & 0xFF];
	}
	for (; i < n; i++)
		c = crc_tbl[0][(c ^ p[i]) & 0xFF] ^ (c >> 8);
	return c;
}

unsigned int Res_Crc32(unsigned int crc, const void *data, int len)
{
	if (!data || len <= 0) return crc;
	return crc_upd_(crc ^ 0xFFFFFFFFu, (const unsigned char *)data, len) ^
		0xFFFFFFFFu;
}
