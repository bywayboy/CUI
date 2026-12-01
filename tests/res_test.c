/*
 * res_test.c - 资源打包回归: ZIP 内核 / 内存挂载 / 流式 / 负例 / RCDATA
 */
#include <windows.h>
#include <stdint.h>
#include <string.h>

#include "res/res_crc.h"
#include "res/res_deflate.h"
#include "res/res_inflate.h"
#include "res/res_zip.h"
#include "res/res_zipwrite.h"
#include "res/ui_res.h"

void *malloc(size_t n);
void *realloc(void *p, size_t n);
void free(void *p);
int sprintf(char *buf, const char *fmt, ...);
size_t strlen(const char *s);
int memcmp(const void *a, const void *b, size_t n);
void __security_init_cookie(void);

static int g_pass, g_fail;

static void out_(const char *s)
{
	DWORD n = 0;
	WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)strlen(s), &n, NULL);
}

#define CHECK(c) do { \
	if (c) g_pass++; \
	else { \
		char _m[224]; \
		g_fail++; \
		sprintf(_m, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
		out_(_m); \
	} \
} while (0)

/* ── 内存 sink ─────────────────────────────────────────────────────── */

typedef struct {
	unsigned char *p;
	int len, cap;
	int bad;
} Mem;

static int mem_sink_(void *u, const void *d, int n)
{
	Mem *m = (Mem *)u;

	if (m->bad) return 0;
	if (m->len + n > m->cap) {
		int nc = m->cap ? m->cap * 2 : 4096;
		unsigned char *np;
		while (nc < m->len + n) nc *= 2;
		np = (unsigned char *)realloc(m->p, (size_t)nc);
		if (!np) { m->bad = 1; return 0; }
		m->p = np;
		m->cap = nc;
	}
	memcpy(m->p + m->len, d, (size_t)n);
	m->len += n;
	return 1;
}

/* ── 样例数据 ──────────────────────────────────────────────────────── */

static const char k_text[] =
	"cui resource pack test: 资源打包 / zip / RCDATA / res://\n"
	"compressible line repeat repeat repeat repeat repeat repeat\n";

static unsigned char *make_big_(int n)
{
	unsigned char *p = (unsigned char *)malloc((size_t)n);
	uint32_t s = 0x12345678u;
	int i;

	if (!p) return NULL;
	for (i = 0; i < n; i++) {
		if ((i & 0x3FF) < 700) {
			s = s * 1664525u + 1013904223u;
			p[i] = (unsigned char)(s >> 24);
		} else {
			p[i] = (unsigned char)("CUI-RES-PATTERN"[i % 15]);
		}
	}
	return p;
}

#define BIG_LEN (100 * 1024 + 37)

/* 构建测试包 (条目按名字排序, 固定时间戳) */
static Mem build_pack_(int *ok)
{
	Mem m;
	ResZipWriter *w;
	unsigned char *big = make_big_(BIG_LEN);
	static unsigned char buf32[32768];
	int i;

	memset(&m, 0, sizeof(m));
	*ok = 0;
	if (!big) return m;
	for (i = 0; i < (int)sizeof(buf32); i++) buf32[i] = (unsigned char)(i * 7);

	w = ResZipWriter_Create(mem_sink_, &m);
	if (!w) { free(big); return m; }
	if (ResZipWriter_Add(w, "a.txt", k_text, (int)sizeof(k_text) - 1, 0) != 0) goto fail;
	if (ResZipWriter_Add(w, "big.bin", big, BIG_LEN, 0) != 0) goto fail;
	if (ResZipWriter_Add(w, "dir/b32.bin", buf32, (int)sizeof(buf32), 0) != 0) goto fail;
	if (ResZipWriter_Add(w, "empty.txt", "", 0, 0) != 0) goto fail;
	if (ResZipWriter_Add(w, "中文/名字.txt", k_text, 12, 0) != 0) goto fail;
	if (ResZipWriter_Finish(w) != 0) goto fail;
	ResZipWriter_Destroy(w);
	free(big);
	*ok = 1;
	return m;

fail:
	ResZipWriter_Destroy(w);
	free(big);
	free(m.p);
	memset(&m, 0, sizeof(m));
	return m;
}

/* ── M1: CRC / DEFLATE / INFLATE ───────────────────────────────────── */

static void test_crc(void)
{
	const char *a = "hello ";
	const char *b = "world";
	unsigned int whole, split;

	whole = Res_Crc32(0, "hello world", 11);
	split = Res_Crc32(Res_Crc32(0, a, 6), b, 5);
	CHECK(whole == split);
	CHECK(Res_Crc32(0, "", 0) == 0);
}

static void test_deflate_inflate(void)
{
	int len = 60000;
	unsigned char *src = make_big_(len);
	int cap = len + len / 4 + 4096;
	unsigned char *comp = (unsigned char *)malloc((size_t)cap);
	unsigned char *back = (unsigned char *)malloc((size_t)len);
	int clen = 0, blen = 0;

	CHECK(src && comp && back);
	if (src && comp && back) {
		CHECK(Res_Deflate(src, len, comp, cap, &clen) == 0);
		CHECK(clen > 0 && clen < len);
		CHECK(Res_Inflate(comp, clen, back, len, &blen) == 0);
		CHECK(blen == len && memcmp(src, back, (size_t)len) == 0);
	}

	/* 空输入: 空 deflate 流 */
	if (comp) {
		CHECK(Res_Deflate("", 0, comp, cap, &clen) == 0);
		CHECK(Res_Inflate(comp, clen, back, 0, &blen) == 0);
		CHECK(blen == 0);
	}

	/* 流式: 任意分片 */
	if (src && comp && back) {
		ResInflate *inf;
		int total = 0, n;
		unsigned char spare;
		CHECK(Res_Deflate(src, len, comp, cap, &clen) == 0);
		inf = ResInflate_Create(comp, clen);
		CHECK(inf != NULL);
		if (inf) {
			for (;;) {
				int c = len - total;
				if (c <= 0) {
					n = ResInflate_Pull(inf, &spare, 1);
					CHECK(n == 0);
					break;
				}
				if (c > 777) c = 777;
				n = ResInflate_Pull(inf, back + total, c);
				if (n < 0) { CHECK(0); break; }
				if (n == 0) break;
				total += n;
			}
			CHECK(ResInflate_Done(inf) && total == len &&
				memcmp(src, back, (size_t)len) == 0);
			ResInflate_Destroy(inf);
		}
	}
	free(src);
	free(comp);
	free(back);
}

/* ── M1: ZIP 读写 ─────────────────────────────────────────────────── */

static void test_zip_memory(void)
{
	int ok = 0;
	Mem m = build_pack_(&ok);
	ResZip *z;
	unsigned char *big = make_big_(BIG_LEN);
	unsigned char chunk[4096];
	int i;

	CHECK(ok && m.len > 0);
	if (!ok) return;
	z = ResZip_Open(m.p, m.len);
	CHECK(z != NULL);
	if (!z) { free(m.p); free(big); return; }

	CHECK(ResZip_Count(z) == 5);
	CHECK(ResZip_NameAt(z, 0) != NULL);
	CHECK(ResZip_Find(z, "A.TXT") != NULL);
	CHECK(ResZip_Find(z, "dir\\b32.bin") != NULL);
	CHECK(ResZip_Find(z, "missing.txt") == NULL);
	{
		const ResZipEntry *e = ResZip_Find(z, "big.bin");
		const ResZipEntry *e2 = ResZip_Find(z, "a.txt");
		const ResZipEntry *e3 = ResZip_Find(z, "empty.txt");
		void *p;
		int len = 0;

		CHECK(e && e2 && e3);
		if (e) {
			CHECK(ResZip_EntryMethod(e) == 8);
			CHECK(ResZip_EntrySize(e) == BIG_LEN);
			p = ResZip_Load(z, e, &len);
			CHECK(p && len == BIG_LEN && big &&
				memcmp(p, big, (size_t)BIG_LEN) == 0);
			free(p);

			/* 流式: 多种粒度 */
			{
				static const int k_chunks[3] = {1, 7, 4096};
				int ci;
				for (ci = 0; ci < 3; ci++) {
					ResZipFile *f = ResZip_OpenEntry(z, e);
					int total = 0, n;
					CHECK(f != NULL);
					if (!f) continue;
					while ((n = ResZip_Read(f, chunk, k_chunks[ci])) > 0) {
						if (big && total + n <= BIG_LEN)
							CHECK(memcmp(chunk, big + total, (size_t)n) == 0);
						total += n;
						if (total > BIG_LEN) break;
					}
					CHECK(total == BIG_LEN);
					ResZip_CloseFile(f);
				}
			}
		}
		if (e2) {
			void *p2 = ResZip_Load(z, e2, &len);
			CHECK(p2 && len == (int)sizeof(k_text) - 1 &&
				memcmp(p2, k_text, (size_t)len) == 0);
			free(p2);
		}
		if (e3) {
			void *p3 = ResZip_Load(z, e3, &len);
			CHECK(p3 != NULL && len == 0);
			free(p3);
		}
	}

	/* 查找不区分大小写, 中文名 */
	{
		const ResZipEntry *e = ResZip_Find(z, "中文/名字.txt");
		CHECK(e != NULL);
		if (e) {
			int len = 0;
			void *p = ResZip_Load(z, e, &len);
			CHECK(p && len == 12 && memcmp(p, k_text, 12) == 0);
			free(p);
		}
	}
	ResZip_Close(z);

	/* 确定性: 同样条目再打一次, 字节完全一致 */
	{
		int ok2 = 0;
		Mem m2 = build_pack_(&ok2);
		CHECK(ok2 && m2.len == m.len && memcmp(m2.p, m.p, (size_t)m.len) == 0);
		free(m2.p);
	}
	free(big);
	free(m.p);
	(void)i;
}

static void test_zip_negative(void)
{
	int ok = 0;
	Mem m = build_pack_(&ok);
	ResZipWriter *w;
	int rc;

	CHECK(ok);
	if (!ok) return;

	/* 截断 / 坏 EOCD */
	CHECK(ResZip_Open(m.p, m.len - 8) == NULL);
	{
		unsigned char *tmp = (unsigned char *)malloc((size_t)m.len);
		if (tmp) {
			memcpy(tmp, m.p, (size_t)m.len);
			tmp[m.len - 22] ^= 0xFF;
			CHECK(ResZip_Open(tmp, m.len) == NULL);
			free(tmp);
		}
	}

	/* 篡改第一段数据: 解压或 CRC 失败 */
	{
		unsigned char *tmp = (unsigned char *)malloc((size_t)m.len);
		if (tmp) {
			ResZip *z;
			const ResZipEntry *e;
			int off = -1, i, len = 0;
			memcpy(tmp, m.p, (size_t)m.len);
			z = ResZip_Open(tmp, m.len);
			CHECK(z != NULL);
			e = z ? ResZip_Find(z, "big.bin") : NULL;
			CHECK(e != NULL);
			/* 本地头签名 + 名字匹配定位数据区 */
			for (i = 0; i + 30 < m.len; i++) {
				if (tmp[i] == 'P' && tmp[i + 1] == 'K' &&
					tmp[i + 2] == 3 && tmp[i + 3] == 4 &&
					memcmp(tmp + i + 30, "big.bin", 7) == 0) {
					off = i + 30 + 7;   /* extraLen 为 0 */
					break;
				}
			}
			CHECK(off > 0);
			if (off > 0 && z) {
				/* 双保险: 直接改数据并重新打开 */
				tmp[off + 100] ^= 0x5A;
				ResZip_Close(z);
				z = ResZip_Open(tmp, m.len);
				CHECK(z != NULL);
				if (z) {
					const ResZipEntry *e2 = ResZip_Find(z, "big.bin");
					void *p = e2 ? ResZip_Load(z, e2, &len) : NULL;
					CHECK(p == NULL);
					free(p);
					ResZip_Close(z);
				}
			}
			free(tmp);
		}
	}

	/* 带 ".." 的条目名被写出拒绝 */
	w = ResZipWriter_Create(mem_sink_, &(Mem){0});
	CHECK(w != NULL);
	if (w) {
		rc = ResZipWriter_Add(w, "a/../b.txt", "x", 1, 0);
		CHECK(rc != 0);
		ResZipWriter_Destroy(w);
	}

	/* 空包可挂载, 条目数 0 */
	{
		Mem e;
		memset(&e, 0, sizeof(e));
		w = ResZipWriter_Create(mem_sink_, &e);
		if (w) {
			ResZip *z;
			CHECK(ResZipWriter_Finish(w) == 0);
			z = ResZip_Open(e.p, e.len);
			CHECK(z && ResZip_Count(z) == 0);
			ResZip_Close(z);
			ResZipWriter_Destroy(w);
		}
		free(e.p);
	}

	/* 加密位: 中央目录 flags bit0 */
	{
		unsigned char *tmp = (unsigned char *)malloc((size_t)m.len);
		if (tmp) {
			int i, patched = 0;
			memcpy(tmp, m.p, (size_t)m.len);
			for (i = 0; i + 46 < m.len; i++) {
				if (tmp[i] == 'P' && tmp[i + 1] == 'K' &&
					tmp[i + 2] == 1 && tmp[i + 3] == 2) {
					tmp[i + 8] |= 1;
					patched = 1;
					break;
				}
			}
			CHECK(patched);
			CHECK(ResZip_Open(tmp, m.len) == NULL);
			free(tmp);
		}
	}
	free(m.p);
}

/* ── M2: 挂载/RCDATA/res:// ───────────────────────────────────────── */

static void test_mount_memory(void)
{
	int ok = 0;
	Mem m = build_pack_(&ok);
	int len = 0;
	void *p;
	unsigned char buf[256];
	UiResFile *f;
	int n, total = 0;

	if (!ok) { CHECK(0); return; }
	CHECK(UiRes_AttachMemory(m.p, m.len) == 0);
	CHECK(UiRes_Attached());
	CHECK(UiRes_Count() == 5);
	CHECK(UiRes_AttachMemory(m.p, m.len) == UI_RES_E_ATTACHED);

	CHECK(UiRes_Has("res://a.txt"));
	CHECK(UiRes_Has("res:/A.TXT"));
	CHECK(UiRes_Has("a.txt"));
	CHECK(!UiRes_Has("nope.txt"));
	CHECK(!UiRes_Has("res://../a.txt"));

	p = UiRes_Load("res://a.txt", &len);
	CHECK(p && len == (int)sizeof(k_text) - 1 &&
		memcmp(p, k_text, (size_t)len) == 0);
	free(p);

	CHECK(UiRes_Read("res://a.txt", buf, (int)sizeof(buf)) ==
		(int)sizeof(k_text) - 1);

	f = UiRes_Open("res://dir/b32.bin");
	CHECK(f != NULL && UiRes_Size(f) == 32768);
	if (f) {
		while ((n = UiRes_ReadChunk(f, buf, (int)sizeof(buf))) > 0) total += n;
		CHECK(total == 32768);
		UiRes_Close(f);
	}

	CHECK(UiRes_PathAt(0) != NULL);
	CHECK(UiRes_PathAt(99) == NULL);

	UiRes_Detach();
	CHECK(!UiRes_Attached());
	CHECK(UiRes_Load("res://a.txt", &len) == NULL);
	CHECK(UiRes_LastError() == UI_RES_E_NOTATTACHED);
	free(m.p);
}

static void test_rcdata(void)
{
	int len = 0;
	void *p;
	UiResFile *f;
	unsigned char *whole;
	int n, total = 0;
	unsigned char buf[512];

	CHECK(UiRes_AttachResource(NULL, UI_RES_RCDATA_ID) == 0);
	CHECK(UiRes_Attached());
	CHECK(UiRes_Count() >= 3);
	CHECK(UiRes_Has("res://icons/logo.svg"));
	CHECK(UiRes_Has("res://web/index.html"));
	CHECK(UiRes_Has("res://data/info.json"));

	p = UiRes_Load("res://icons/logo.svg", &len);
	CHECK(p && len > 32 && memcmp(p, "<svg", 4) == 0);
	CHECK(p && len > 0 && strstr((const char *)p, "viewBox") != NULL);
	free(p);

	whole = (unsigned char *)UiRes_Load("res://web/index.html", &len);
	CHECK(whole && len > 0);
	if (whole) {
		f = UiRes_Open("res://web/index.html");
		CHECK(f != NULL);
		if (f) {
			while ((n = UiRes_ReadChunk(f, buf, (int)sizeof(buf))) > 0) {
				if (total + n <= len)
					CHECK(memcmp(buf, whole + total, (size_t)n) == 0);
				total += n;
			}
			CHECK(total == len);
			UiRes_Close(f);
		}
		free(whole);
	}
	UiRes_Detach();
	CHECK(!UiRes_Attached());
}

static int run_tests(void)
{
	test_crc();
	test_deflate_inflate();
	test_zip_memory();
	test_zip_negative();
	test_mount_memory();
	test_rcdata();
	{
		char summary[128];
		sprintf(summary, "res_test: %d passed, %d failed\n", g_pass, g_fail);
		out_(summary);
	}
	return g_fail != 0;
}

#ifdef NO_CRT_NO_DEFAULTLIB
void __stdcall startup(void)
{
	__security_init_cookie();
	ExitProcess(run_tests());
}
#endif
