/*
 * res_inflate.c - DEFLATE 解压 (RFC1951)
 *
 * 状态机实现, 支持任意输出分片: 解码到字面量时只在本片还有空间时进行;
 * 长度/距离匹配拷贝可中途暂停 (copyRemain/copyDist 跨 Pull 保留)。
 * Huffman 解码用 zlib puff 式 "counts/symbols + first/index" 遍历,
 * 码长上限 15, 不建大表, 内存固定。
 */
#include <stdint.h>
#include <string.h>
#include "res/res_inflate.h"

void *malloc(size_t n);
void free(void *p);

#define INF_WSIZE 32768
#define INF_WMASK 32767

#define INF_E_DATA  (-1)
#define INF_E_NOMEM (-2)

enum {
	ST_HDR = 0,      /* 读块头 (BFINAL/BTYPE) */
	ST_SYM,          /* 解字面/长度符号 */
	ST_LENX,         /* 读长度额外位 */
	ST_DIST,         /* 解距离符号 */
	ST_DISTX,        /* 读距离额外位 */
	ST_COPY,         /* 匹配拷贝 */
	ST_STORED        /* stored 块拷数据 */
};

typedef struct {
	unsigned counts[16];
	unsigned short symbols[288];
} Huff;

struct ResInflate {
	const unsigned char *in;
	int inLen, inPos;
	unsigned bitbuf;
	int bitcnt;
	int overrun;

	unsigned char win[INF_WSIZE];
	unsigned wpos;
	unsigned long long totalOut;

	int err;
	int state;
	int isFinal;
	int type;

	Huff lt, dt, clh;
	unsigned char lens[320];
	int copyRemain, copyDist;
	int storedRemain;

	int done;
};

static const int length_base[29] = {
	3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
	35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};
static const int length_extra[29] = {
	0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
	3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
};
static const int dist_base[30] = {
	1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
	257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
};
static const int dist_extra[30] = {
	0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
	7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};
static const int blorder[19] = {
	16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
};

static int inf_bits_(ResInflate *s, int need, unsigned *out)
{
	while (s->bitcnt < need) {
		if (s->inPos >= s->inLen) {
			s->err = INF_E_DATA;
			return 0;
		}
		s->bitbuf |= (unsigned)s->in[s->inPos++] << s->bitcnt;
		s->bitcnt += 8;
	}
	*out = s->bitbuf & ((1u << need) - 1);
	s->bitbuf >>= need;
	s->bitcnt -= need;
	return 1;
}

static void inf_align_(ResInflate *s)
{
	int r = s->bitcnt & 7;
	if (r) {
		s->bitbuf >>= r;
		s->bitcnt -= r;
	}
}

/* 由码长表建规范 Huffman 解码表。允许"不完整树"(单个长度 1 的码,
 * 编码器只在只有一个符号时产生), 其余不完整/超订视为数据错误。 */
static int huff_build_(Huff *h, const unsigned char *lens, int n)
{
	int counts[16];
	int offs[16];
	int i, len, left;

	memset(counts, 0, sizeof(counts));
	for (i = 0; i < n; i++) {
		int l = lens[i];
		if (l > 15) return 0;
		counts[l]++;
	}
	counts[0] = 0;
	left = 1;
	for (len = 1; len <= 15; len++) {
		left <<= 1;
		left -= counts[len];
		if (left < 0) return 0;      /* 超订 */
	}
	offs[1] = 0;
	for (len = 2; len <= 15; len++)
		offs[len] = offs[len - 1] + counts[len - 1];
	for (i = 0; i < n; i++) {
		int l = lens[i];
		if (l) h->symbols[offs[l]++] = (unsigned short)i;
	}
	memcpy(h->counts, counts, sizeof(counts));
	return 1;
}

static int inf_decode_(ResInflate *s, const Huff *h, int *sym)
{
	unsigned code = 0, first = 0, index = 0;
	int len;

	for (len = 1; len <= 15; len++) {
		unsigned b, count;
		if (!inf_bits_(s, 1, &b)) return 0;
		code |= b;
		count = h->counts[len];
		if (code >= first && code - first < count) {
			*sym = h->symbols[index + (code - first)];
			return 1;
		}
		index += count;
		first = (first + count) << 1;
		code <<= 1;
	}
	s->err = INF_E_DATA;
	return 0;
}

static int inf_setup_fixed_(ResInflate *s)
{
	unsigned char lens[288];
	int i;

	for (i = 0; i < 144; i++) lens[i] = 8;
	for (; i < 256; i++) lens[i] = 9;
	for (; i < 280; i++) lens[i] = 7;
	for (; i < 288; i++) lens[i] = 8;
	if (!huff_build_(&s->lt, lens, 288)) return 0;
	for (i = 0; i < 30; i++) lens[i] = 5;
	if (!huff_build_(&s->dt, lens, 30)) return 0;
	return 1;
}

static int inf_parse_dyn_(ResInflate *s)
{
	unsigned v;
	int nlen, ndist, ncode, i, idx, total;
	unsigned char cl[19];

	if (!inf_bits_(s, 5, &v)) return 0;
	nlen = (int)v + 257;
	if (!inf_bits_(s, 5, &v)) return 0;
	ndist = (int)v + 1;
	if (!inf_bits_(s, 4, &v)) return 0;
	ncode = (int)v + 4;
	if (nlen > 286 || ndist > 30 || ncode > 19) {
		s->err = INF_E_DATA;
		return 0;
	}
	memset(cl, 0, sizeof(cl));
	for (i = 0; i < ncode; i++) {
		if (!inf_bits_(s, 3, &v)) return 0;
		cl[blorder[i]] = (unsigned char)v;
	}
	if (!huff_build_(&s->clh, cl, 19)) {
		s->err = INF_E_DATA;
		return 0;
	}

	idx = 0;
	total = nlen + ndist;
	while (idx < total) {
		int sym;
		unsigned r;
		if (!inf_decode_(s, &s->clh, &sym)) return 0;
		if (sym < 16) {
			s->lens[idx++] = (unsigned char)sym;
		} else if (sym == 16) {
			unsigned char prev;
			int rep;
			if (idx == 0) { s->err = INF_E_DATA; return 0; }
			if (!inf_bits_(s, 2, &r)) return 0;
			rep = (int)r + 3;
			if (idx + rep > total) { s->err = INF_E_DATA; return 0; }
			prev = s->lens[idx - 1];
			while (rep-- > 0) s->lens[idx++] = prev;
		} else if (sym == 17) {
			int rep;
			if (!inf_bits_(s, 3, &r)) return 0;
			rep = (int)r + 3;
			if (idx + rep > total) { s->err = INF_E_DATA; return 0; }
			while (rep-- > 0) s->lens[idx++] = 0;
		} else if (sym == 18) {
			int rep;
			if (!inf_bits_(s, 7, &r)) return 0;
			rep = (int)r + 11;
			if (idx + rep > total) { s->err = INF_E_DATA; return 0; }
			while (rep-- > 0) s->lens[idx++] = 0;
		} else {
			s->err = INF_E_DATA;
			return 0;
		}
	}
	if (s->lens[256] == 0) { s->err = INF_E_DATA; return 0; }
	if (!huff_build_(&s->lt, s->lens, nlen)) { s->err = INF_E_DATA; return 0; }
	if (!huff_build_(&s->dt, s->lens + nlen, ndist)) {
		s->err = INF_E_DATA;
		return 0;
	}
	return 1;
}

static void inf_emit_(ResInflate *s, unsigned char b)
{
	s->win[s->wpos & INF_WMASK] = b;
	s->wpos++;
	s->totalOut++;
}

ResInflate *ResInflate_Create(const void *in, int inLen)
{
	ResInflate *s;

	if (!in || inLen <= 0) return NULL;
	s = (ResInflate *)malloc(sizeof(ResInflate));
	if (!s) return NULL;
	memset(s, 0, sizeof(*s));
	s->in = (const unsigned char *)in;
	s->inLen = inLen;
	s->state = ST_HDR;
	return s;
}

void ResInflate_Destroy(ResInflate *inf)
{
	free(inf);
}

int ResInflate_Done(const ResInflate *inf)
{
	return inf ? inf->done : 0;
}

int ResInflate_Error(const ResInflate *inf)
{
	return inf ? inf->err : INF_E_DATA;
}

int ResInflate_Pull(ResInflate *inf, void *out, int cap)
{
	unsigned char *o = (unsigned char *)out;
	int op = 0;

	if (!inf) return INF_E_DATA;
	if (inf->err) return inf->err;
	if (!o || cap <= 0) return 0;

	while (!inf->done && op < cap) {
		switch (inf->state) {
		case ST_HDR: {
			unsigned v;
			if (!inf_bits_(inf, 3, &v)) return inf->err;
			inf->isFinal = (int)(v & 1);
			inf->type = (int)(v >> 1);
			if (inf->type == 0) {
				unsigned len, nlen;
				inf_align_(inf);
				if (!inf_bits_(inf, 16, &len)) return inf->err;
				if (!inf_bits_(inf, 16, &nlen)) return inf->err;
				if ((len ^ 0xFFFFu) != nlen) {
					inf->err = INF_E_DATA;
					return inf->err;
				}
				inf->storedRemain = (int)len;
				inf->state = ST_STORED;
			} else if (inf->type == 1) {
				if (!inf_setup_fixed_(inf)) {
					inf->err = INF_E_DATA;
					return inf->err;
				}
				inf->state = ST_SYM;
			} else if (inf->type == 2) {
				if (!inf_parse_dyn_(inf)) return inf->err;
				inf->state = ST_SYM;
			} else {
				inf->err = INF_E_DATA;
				return inf->err;
			}
			break;
		}
		case ST_SYM: {
			int sym;
			if (!inf_decode_(inf, &inf->lt, &sym)) return inf->err;
			if (sym < 256) {
				inf_emit_(inf, (unsigned char)sym);
				o[op++] = (unsigned char)sym;
			} else if (sym == 256) {
				if (inf->isFinal) inf->done = 1;
				else inf->state = ST_HDR;
			} else if (sym <= 285) {
				inf->copyRemain = sym - 257;   /* 暂存长度码索引 */
				inf->state = ST_LENX;
			} else {
				inf->err = INF_E_DATA;
				return inf->err;
			}
			break;
		}
		case ST_LENX: {
			int lc = inf->copyRemain;
			unsigned x = 0;
			int len = length_base[lc];
			if (length_extra[lc]) {
				if (!inf_bits_(inf, length_extra[lc], &x)) return inf->err;
				len += (int)x;
			}
			inf->copyRemain = len;
			inf->state = ST_DIST;
			break;
		}
		case ST_DIST: {
			int ds;
			if (!inf_decode_(inf, &inf->dt, &ds)) return inf->err;
			if (ds >= 30) {
				inf->err = INF_E_DATA;
				return inf->err;
			}
			inf->copyDist = dist_base[ds];
			if (dist_extra[ds]) {
				unsigned x;
				if (!inf_bits_(inf, dist_extra[ds], &x)) return inf->err;
				inf->copyDist += (int)x;
			}
			/* 距离不得超过已输出长度 (也保证不读到窗口未初始化区) */
			if (inf->copyDist <= 0 ||
				(unsigned long long)inf->copyDist > inf->totalOut) {
				inf->err = INF_E_DATA;
				return inf->err;
			}
			inf->state = ST_COPY;
			break;
		}
		case ST_COPY: {
			while (inf->copyRemain > 0 && op < cap) {
				unsigned char b = inf->win[(inf->wpos - (unsigned)inf->copyDist) & INF_WMASK];
				inf_emit_(inf, b);
				o[op++] = b;
				inf->copyRemain--;
			}
			if (inf->copyRemain == 0) inf->state = ST_SYM;
			break;
		}
		case ST_STORED: {
			while (inf->storedRemain > 0 && op < cap) {
				unsigned b;
				if (!inf_bits_(inf, 8, &b)) return inf->err;
				inf_emit_(inf, (unsigned char)b);
				o[op++] = (unsigned char)b;
				inf->storedRemain--;
			}
			if (inf->storedRemain == 0) {
				if (inf->isFinal) inf->done = 1;
				else inf->state = ST_HDR;
			}
			break;
		}
		default:
			inf->err = INF_E_DATA;
			return inf->err;
		}
	}
	return op;
}

int Res_Inflate(const void *in, int inLen, void *out, int outCap, int *outLen)
{
	ResInflate *inf;
	int total = 0;
	unsigned char scratch;

	if (outLen) *outLen = 0;
	if (inLen <= 0 || outCap < 0 || (outCap > 0 && !out)) return -1;
	inf = ResInflate_Create(in, inLen);
	if (!inf) return INF_E_NOMEM;

	for (;;) {
		int space, n;
		if (ResInflate_Done(inf)) break;
		if (ResInflate_Error(inf)) {
			ResInflate_Destroy(inf);
			return INF_E_DATA;
		}
		space = outCap - total;
		if (space > 0) {
			n = ResInflate_Pull(inf, (unsigned char *)out + total, space);
			if (n < 0) {
				ResInflate_Destroy(inf);
				return INF_E_DATA;
			}
			total += n;
			if (n == 0 && !ResInflate_Done(inf)) {
				ResInflate_Destroy(inf);
				return INF_E_DATA;
			}
		} else {
			/* 输出已满: 流必须恰好在此结束 */
			n = ResInflate_Pull(inf, &scratch, 1);
			if (n < 0) {
				ResInflate_Destroy(inf);
				return INF_E_DATA;
			}
			if (n > 0) {
				ResInflate_Destroy(inf);
				return -3;
			}
			if (!ResInflate_Done(inf)) {
				ResInflate_Destroy(inf);
				return INF_E_DATA;
			}
		}
	}
	ResInflate_Destroy(inf);
	if (outLen) *outLen = total;
	return 0;
}
