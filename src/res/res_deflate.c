/*
 * res_deflate.c - DEFLATE 压缩 (LZ77 两趟 + 固定/动态 Huffman)
 *
 * 算法逐段移植自 RemoteCtrl/agent/zip.c; 改动:
 *   - 位写入器直接写调用方缓冲 (无 sink/分片), 满了置 err;
 *   - 整条流一次调用, 输入按 256KB 分块, 块间保持比特连续, 仅末块补零;
 *   - 去掉目录遍历/进度/容器逻辑 (见 res_zipwrite.c)。
 */
#include <stdint.h>
#include <string.h>
#include "res/res_deflate.h"

void *malloc(size_t n);
void free(void *p);

#define WSIZE       32768
#define MIN_MATCH   3
#define MAX_MATCH   258
#define HASH_BITS   15
#define HASH_MASK   ((1u << HASH_BITS) - 1)
#define HUF_MAXN    600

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

/* ── 位写入器 (LSB 优先) ─────────────────────────────────────────────
 * 跨块必须保持比特连续: 不足 8 位的残位留在 bitbuf, 只有流的末块才 bs_flush。 */
typedef struct {
	unsigned char *buf;
	size_t cap, len;
	unsigned bitbuf;
	int bitcnt;
	int err;
} BitWriter;

static void bw_init(BitWriter *bw, unsigned char *buf, size_t cap)
{
	bw->buf = buf;
	bw->cap = cap;
	bw->len = 0;
	bw->bitbuf = 0;
	bw->bitcnt = 0;
	bw->err = 0;
}

static void bw_put(BitWriter *bw, unsigned v, int nbits)
{
	if (bw->err) return;
	bw->bitbuf |= v << bw->bitcnt;
	bw->bitcnt += nbits;
	while (bw->bitcnt >= 8) {
		if (bw->len >= bw->cap) { bw->err = 1; return; }
		bw->buf[bw->len++] = (unsigned char)bw->bitbuf;
		bw->bitbuf >>= 8;
		bw->bitcnt -= 8;
	}
}

/* 只有流的最后一块才允许调: 残位补零成整字节 */
static void bw_flush(BitWriter *bw)
{
	if (bw->err) return;
	if (bw->bitcnt > 0) {
		if (bw->len >= bw->cap) { bw->err = 1; return; }
		bw->buf[bw->len++] = (unsigned char)(bw->bitbuf & 0xFF);
		bw->bitbuf = 0;
		bw->bitcnt = 0;
	}
}

static unsigned revcode(unsigned code, int nbits)
{
	unsigned r = 0;
	int i;

	for (i = 0; i < nbits; i++) {
		r = (r << 1) | (code & 1);
		code >>= 1;
	}
	return r;
}

static void put_litlen(BitWriter *bw, int v)
{
	if (v < 144)      bw_put(bw, revcode(v + 0x30, 8), 8);
	else if (v < 256) bw_put(bw, revcode(v + 0x100, 9), 9);
	else if (v < 280) bw_put(bw, revcode(v - 256, 7), 7);
	else              bw_put(bw, revcode(v - 88, 8), 8);
}

static void put_dist(BitWriter *bw, int c)
{
	bw_put(bw, revcode(c, 5), 5);
}

static int length_code(int len)
{
	int lo = 0, hi = 28;

	while (lo < hi) {
		int mid = (lo + hi + 1) >> 1;
		if (len >= length_base[mid]) lo = mid;
		else hi = mid - 1;
	}
	return lo;
}

static int dist_code(int dist)
{
	int lo = 0, hi = 29;

	while (lo < hi) {
		int mid = (lo + hi + 1) >> 1;
		if (dist >= dist_base[mid]) lo = mid;
		else hi = mid - 1;
	}
	return lo;
}

static unsigned hash3(const unsigned char *p)
{
	return (((unsigned)p[0] << 10) ^ ((unsigned)p[1] << 5) ^ p[2]) & HASH_MASK;
}

static int match_len(const unsigned char *in, int pos, int dist, int maxLen)
{
	int l = 0;
	const unsigned char *a = in + pos, *b = in + pos - dist;

	while (l < maxLen && a[l] == b[l]) l++;
	return l;
}

typedef struct {
	int litlen[286];
	int dist[30];
} Freq;

typedef struct {
	int pos;
	unsigned short len, dist;
} MatchRec;

typedef struct {
	unsigned char len;
	unsigned short code;
} Code;

typedef struct { unsigned char sym; unsigned char count; } CodeRun;

/* ── 码长受限的 Huffman 树 ─────────────────────────────────────────── */

typedef struct { unsigned int w; int left, right; } HuffNode;

static void hp_push(int *heap, int *heapLen, int v, const HuffNode *node)
{
	heap[(*heapLen)++] = v;
	int i = *heapLen - 1;
	while (i > 0) {
		int p = (i - 1) / 2;
		if (node[heap[i]].w < node[heap[p]].w ||
			(node[heap[i]].w == node[heap[p]].w && heap[i] < heap[p])) {
			int t = heap[i]; heap[i] = heap[p]; heap[p] = t;
			i = p;
		} else break;
	}
}

static int hp_pop(int *heap, int *heapLen, const HuffNode *node)
{
	int top = heap[0];
	int i = 0;

	heap[0] = heap[--(*heapLen)];
	for (;;) {
		int l = i * 2 + 1, r = i * 2 + 2, m = i;
		if (l < *heapLen && (node[heap[l]].w < node[heap[m]].w ||
			(node[heap[l]].w == node[heap[m]].w && heap[l] < heap[m]))) m = l;
		if (r < *heapLen && (node[heap[r]].w < node[heap[m]].w ||
			(node[heap[r]].w == node[heap[m]].w && heap[r] < heap[m]))) m = r;
		if (m == i) break;
		int t = heap[i]; heap[i] = heap[m]; heap[m] = t;
		i = m;
	}
	return top;
}

static void huff_codelen(const int *freq, int nsym, int maxbits,
	unsigned char *len)
{
	int bl_count[32], i;
	int leaf[288], nn = 0;
	HuffNode node[HUF_MAXN];
	int heap[HUF_MAXN], heapLen = 0;
	int root, nint;

	for (i = 0; i < nsym; i++) len[i] = 0;
	for (i = 0; i < 32; i++) bl_count[i] = 0;
	for (i = 0; i < nsym; i++) if (freq[i] > 0) leaf[nn++] = i;
	if (nn == 0) return;
	if (nn == 1) { len[leaf[0]] = 1; return; }

	for (i = 0; i < nn; i++) {
		node[i].w = (unsigned)freq[leaf[i]];
		node[i].left = node[i].right = -1;
		hp_push(heap, &heapLen, i, node);
	}
	nint = nn;
	while (heapLen >= 2) {
		int a = hp_pop(heap, &heapLen, node);
		int b = hp_pop(heap, &heapLen, node);
		node[nint].w = node[a].w + node[b].w;
		node[nint].left = a;
		node[nint].right = b;
		hp_push(heap, &heapLen, nint, node);
		nint++;
	}
	root = heap[0];

	{
		int depth[HUF_MAXN], stk[HUF_MAXN], sp = 0, overflow = 0;
		depth[root] = 0;
		stk[sp++] = root;
		while (sp > 0) {
			int nd = stk[--sp];
			if (node[nd].left < 0) {
				int d = depth[nd];
				if (d > maxbits) { overflow++; d = maxbits; }
				bl_count[d]++;
			} else {
				depth[node[nd].left] = depth[nd] + 1;
				depth[node[nd].right] = depth[nd] + 1;
				stk[sp++] = node[nd].left;
				stk[sp++] = node[nd].right;
			}
		}
		/* 以 Kraft 和 = 1 为收敛判据, 逐轮平衡码长 (见 zip.c 注释) */
		if (overflow > 0) {
			for (;;) {
				int kraft = 0, bits;
				for (int b = 1; b <= maxbits; b++)
					kraft += bl_count[b] << (maxbits - b);
				if (kraft <= (1 << maxbits)) break;
				bits = maxbits - 1;
				while (bits > 0 && bl_count[bits] == 0) bits--;
				if (bits <= 0 || bl_count[maxbits] <= 0) break;
				bl_count[bits]--;
				bl_count[bits + 1] += 2;
				bl_count[maxbits]--;
			}
		}
	}

	{
		int sorted[288], m = 0, idx = 0, b;
		for (i = 0; i < nsym; i++) if (freq[i] > 0) sorted[m++] = i;
		/* 高频短码: 按频次降序 (稳定: 同频按符号序) */
		for (i = 0; i < m; i++) {
			int best = i;
			for (int j = i + 1; j < m; j++)
				if (freq[sorted[j]] > freq[sorted[best]]) best = j;
			{
				int t = sorted[i]; sorted[i] = sorted[best]; sorted[best] = t;
			}
		}
		for (b = 1; b <= maxbits; b++) {
			int c = bl_count[b];
			while (c-- > 0 && idx < m) len[sorted[idx++]] = (unsigned char)b;
		}
	}
}

static void huff_codes(const unsigned char *len, int nsym, Code *out)
{
	int bl_count[16] = {0}, next[16] = {0};
	int code = 0, s, b;

	for (s = 0; s < nsym; s++) if (len[s]) bl_count[len[s]]++;
	for (b = 1; b <= 15; b++) {
		code = (code + bl_count[b - 1]) << 1;
		next[b] = code;
	}
	for (s = 0; s < nsym; s++) {
		int l = len[s];
		if (!l) { out[s].code = 0; out[s].len = 0; }
		else {
			out[s].len = (unsigned char)l;
			out[s].code = (unsigned short)revcode((unsigned)next[l]++, l);
		}
	}
}

static long tree_opt_cost(const int *freq, int nsym, const unsigned char *len,
	int is_dist)
{
	long c = 0;
	int s;

	for (s = 0; s < nsym; s++) {
		int e = 0;
		if (freq[s] == 0) continue;
		if (is_dist) e = dist_extra[s];
		else if (s >= 257) e = length_extra[s - 257];
		c += (long)freq[s] * (len[s] + e);
	}
	return c;
}

static long tree_static_cost(const int *freq, int nsym, int is_dist)
{
	long c = 0;
	int s;

	for (s = 0; s < nsym; s++) {
		int l, e = 0;
		if (freq[s] == 0) continue;
		if (is_dist) { l = 5; e = dist_extra[s]; }
		else if (s < 144) l = 8;
		else if (s < 256) l = 9;
		else if (s < 280) l = 7;
		else l = 8;
		if (s >= 257) e = length_extra[s - 257];
		c += (long)freq[s] * (l + e);
	}
	return c;
}

static void put_run(int cur, int run, int *bl_freq, CodeRun *runs,
	int *nruns)
{
	if (cur == 0) {
		while (run > 138) {
			runs[(*nruns)++] = (CodeRun){18, 138}; bl_freq[18]++; run -= 138;
		}
		if (run > 10) { runs[(*nruns)++] = (CodeRun){18, (unsigned char)run}; bl_freq[18]++; }
		else if (run > 3) { runs[(*nruns)++] = (CodeRun){17, (unsigned char)run}; bl_freq[17]++; }
		else while (run-- > 0) { runs[(*nruns)++] = (CodeRun){0, 1}; bl_freq[0]++; }
		return;
	}
	if (run == 1) {
		runs[(*nruns)++] = (CodeRun){(unsigned char)cur, 1}; bl_freq[cur]++;
		return;
	}
	runs[(*nruns)++] = (CodeRun){(unsigned char)cur, 1}; bl_freq[cur]++;
	run--;
	while (run > 6) { runs[(*nruns)++] = (CodeRun){16, 6}; bl_freq[16]++; run -= 6; }
	if (run >= 3) { runs[(*nruns)++] = (CodeRun){16, (unsigned char)run}; bl_freq[16]++; }
	else while (run-- > 0) { runs[(*nruns)++] = (CodeRun){(unsigned char)cur, 1}; bl_freq[cur]++; }
}

static const int blorder[19] = {
	16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
};

static int lz77_count(const unsigned char *in, int n, Freq *f,
	unsigned int *head, unsigned int *prev, MatchRec *recs, int *nrecs)
{
	int i = 0, nr = 0;

	memset(head, 0, ((size_t)HASH_MASK + 1) * sizeof(unsigned int));
	while (i < n) {
		int matchLen = 0, matchDist = 0;
		if (n - i >= MIN_MATCH) {
			unsigned h = hash3(in + i);
			unsigned int oldHead = head[h];
			int cand, chain = 0;
			int maxLen;
			prev[i + 1] = oldHead;
			head[h] = (unsigned int)(i + 1);
			cand = (int)oldHead - 1;
			maxLen = (n - i < MAX_MATCH) ? (n - i) : MAX_MATCH;
			while (cand >= 0 && i - cand <= WSIZE && chain < 128) {
				int ml = match_len(in, i, i - cand, maxLen);
				if (ml > matchLen) {
					matchLen = ml;
					matchDist = i - cand;
					if (ml >= MAX_MATCH) break;
				}
				cand = (int)prev[cand + 1] - 1;
				chain++;
			}
		}
		if (matchLen >= MIN_MATCH) {
			int lc = length_code(matchLen);
			int dc = dist_code(matchDist);
			int k;
			f->litlen[257 + lc]++;
			f->dist[dc]++;
			recs[nr].pos = i;
			recs[nr].len = (unsigned short)matchLen;
			recs[nr].dist = (unsigned short)matchDist;
			nr++;
			for (k = 1; k < matchLen && i + k + 2 < n; k++) {
				unsigned h2 = hash3(in + i + k);
				prev[i + k + 1] = head[h2];
				head[h2] = (unsigned int)(i + k + 1);
			}
			i += matchLen;
		} else {
			f->litlen[in[i]]++;
			i++;
		}
	}
	*nrecs = nr;
	return 1;
}

static int lz77_emit(const unsigned char *in, int n, const MatchRec *recs,
	int nrecs, const Code *lt, const Code *dt, BitWriter *bw)
{
	int i = 0, m = 0;

	while (i < n) {
		if (m < nrecs && recs[m].pos == i) {
			int len = recs[m].len, dist = recs[m].dist;
			int lc = length_code(len);
			int dc = dist_code(dist);
			if (lt) bw_put(bw, lt[257 + lc].code, lt[257 + lc].len);
			else put_litlen(bw, 257 + lc);
			if (length_extra[lc])
				bw_put(bw, (unsigned)(len - length_base[lc]), length_extra[lc]);
			if (dt) bw_put(bw, dt[dc].code, dt[dc].len);
			else put_dist(bw, dc);
			if (dist_extra[dc])
				bw_put(bw, (unsigned)(dist - dist_base[dc]), dist_extra[dc]);
			i += len;
			m++;
		} else {
			if (lt) bw_put(bw, lt[in[i]].code, lt[in[i]].len);
			else put_litlen(bw, in[i]);
			i++;
		}
	}
	if (lt) bw_put(bw, lt[256].code, lt[256].len);
	else put_litlen(bw, 256);
	return !bw->err;
}

/* 写一个 DEFLATE 块: 优先动态 Huffman; final 才补零 */
static int deflate_block(BitWriter *bw, const unsigned char *in, int inLen,
	int final)
{
	Freq f;
	unsigned int *head, *prev;
	MatchRec *recs;
	int nrecs = 0, ok, hlit, hdist, hclen, nruns = 0, useDyn, k;
	unsigned char llen[286], dlen[30], bl_len[19];
	CodeRun runs[350];
	int bl_freq[19];
	Code lt[286], dt[30], bl[19];
	long opt, stat, blbits, dyn;

	memset(&f, 0, sizeof(f));
	f.litlen[256] = 1;
	head = (unsigned int *)malloc(((size_t)HASH_MASK + 1) * sizeof(unsigned int));
	prev = (unsigned int *)malloc(((size_t)inLen + 1) * sizeof(unsigned int));
	recs = (MatchRec *)malloc((size_t)(inLen / 3 + 8) * sizeof(MatchRec));
	if (!head || !prev || !recs) {
		free(head); free(prev); free(recs);
		return -1;
	}
	ok = lz77_count(in, inLen, &f, head, prev, recs, &nrecs);
	free(head);
	free(prev);
	if (!ok) { free(recs); return -1; }

	huff_codelen(f.litlen, 286, 15, llen);
	huff_codelen(f.dist, 30, 15, dlen);
	hlit = 257;
	for (k = 285; k >= 0; k--) if (llen[k]) { hlit = k + 1; break; }
	if (hlit < 257) hlit = 257;
	hdist = 1;
	for (k = 29; k >= 0; k--) if (dlen[k]) { hdist = k + 1; break; }
	if (hdist < 1) hdist = 1;

	memset(bl_freq, 0, sizeof(bl_freq));
	{
		int seqLen = hlit + hdist, i = 0;
		while (i < seqLen) {
			int cur = (i < hlit) ? llen[i] : dlen[i - hlit];
			int j = i + 1;
			while (j < seqLen) {
				int cj = (j < hlit) ? llen[j] : dlen[j - hlit];
				if (cj != cur) break;
				j++;
			}
			put_run(cur, j - i, bl_freq, runs, &nruns);
			i = j;
		}
	}
	huff_codelen(bl_freq, 19, 7, bl_len);
	hclen = 4;
	for (k = 18; k >= 4; k--)
		if (bl_len[blorder[k]]) { hclen = k + 1; break; }

	opt = tree_opt_cost(f.litlen, 286, llen, 0) +
		tree_opt_cost(f.dist, 30, dlen, 1);
	stat = tree_static_cost(f.litlen, 286, 0) +
		tree_static_cost(f.dist, 30, 1);
	blbits = 0;
	for (k = 0; k < nruns; k++) {
		int s = runs[k].sym;
		blbits += bl_len[s];
		if (s == 16) blbits += 2;
		else if (s == 17) blbits += 3;
		else if (s == 18) blbits += 7;
	}
	dyn = opt + blbits + 5 + 5 + 4 + 3 * (hclen + 4);
	useDyn = dyn < stat;

	huff_codes(llen, 286, lt);
	huff_codes(dlen, 30, dt);
	huff_codes(bl_len, 19, bl);

	if (useDyn) {
		bw_put(bw, (unsigned)final, 1);
		bw_put(bw, 2, 2);
		bw_put(bw, (unsigned)(hlit - 257), 5);
		bw_put(bw, (unsigned)(hdist - 1), 5);
		bw_put(bw, (unsigned)(hclen - 4), 4);
		for (k = 0; k < hclen; k++) bw_put(bw, bl_len[blorder[k]], 3);
		for (k = 0; k < nruns; k++) {
			int s = runs[k].sym;
			bw_put(bw, bl[s].code, bl[s].len);
			if (s == 16) bw_put(bw, (unsigned)(runs[k].count - 3), 2);
			else if (s == 17) bw_put(bw, (unsigned)(runs[k].count - 3), 3);
			else if (s == 18) bw_put(bw, (unsigned)(runs[k].count - 11), 7);
		}
		ok = lz77_emit(in, inLen, recs, nrecs, lt, dt, bw);
	} else {
		bw_put(bw, (unsigned)final, 1);
		bw_put(bw, 1, 2);
		ok = lz77_emit(in, inLen, recs, nrecs, NULL, NULL, bw);
	}
	free(recs);
	if (!ok || bw->err) return -1;
	if (final) bw_flush(bw);
	return bw->err ? -1 : 0;
}

int Res_Deflate(const void *in, int inLen, void *out, int outCap, int *outLen)
{
	BitWriter bw;
	const unsigned char *p = (const unsigned char *)in;
	int off = 0;

	if (outLen) *outLen = 0;
	if (!out || outCap <= 0 || inLen < 0 || (inLen > 0 && !in)) return -1;

	bw_init(&bw, (unsigned char *)out, (size_t)outCap);
	if (inLen == 0) {
		/* 空输入: 单个空的 stored final 块 (兼容性最好) */
		bw_put(&bw, 1, 1);
		bw_put(&bw, 0, 2);
		bw_flush(&bw);
		bw_put(&bw, 0, 8);
		bw_put(&bw, 0, 8);
		bw_put(&bw, 0xFF, 8);
		bw_put(&bw, 0xFF, 8);
		bw_flush(&bw);
		if (bw.err) return -1;
		if (outLen) *outLen = (int)bw.len;
		return 0;
	}
	while (off < inLen) {
		int n = inLen - off;
		if (n > 262144) n = 262144;
		if (deflate_block(&bw, p + off, n, off + n >= inLen) != 0) return -1;
		off += n;
	}
	if (outLen) *outLen = (int)bw.len;
	return 0;
}
