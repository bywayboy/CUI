/*
 * res_zipwrite.c - ZIP32 确定性写出
 *
 * 每条目先整块压缩并暂存 (本地头直接写正确的 crc/尺寸, 不写数据描述符),
 * Finish 时依次写本地头+数据, 再写中央目录与 EOCD。
 */
#include <string.h>
#include "res/res_zipwrite.h"
#include "res/res_crc.h"
#include "res/res_deflate.h"

void *malloc(size_t n);
void *realloc(void *p, size_t n);
void free(void *p);

#define SIG_LOCAL   0x04034b50u
#define SIG_CENTRAL 0x02014b50u
#define SIG_EOCD    0x06054b50u
#define FLAG_UTF8   0x0800u
#define MAX_FILE    (64 * 1024 * 1024)
#define MAX_ENTRIES 65535

typedef struct {
	char *name;
	int nameLen;
	unsigned int crc;
	unsigned int csize;
	unsigned int usize;
	int method;
	unsigned int dosDateTime;
	unsigned int localOff;
	unsigned char *payload;   /* malloc: 压缩后数据或 store 的原样拷贝 */
} WEntry;

struct ResZipWriter {
	ResZipSink sink;
	void *user;
	WEntry *items;
	int count;
	int cap;
	unsigned int offset;
	int err;
};

static int name_valid_(const char *s)
{
	int i, comp = 0, len;

	if (!s || !s[0]) return 0;
	len = (int)strlen(s);
	if (len > 1024) return 0;
	if (s[0] == '/' || s[0] == '\\') return 0;
	if (len >= 2 && s[1] == ':') return 0;
	for (i = 0; i <= len; i++) {
		char c = (i < len) ? s[i] : '/';
		if (c == '/' || c == '\\') {
			if (comp == 2 && s[i - 2] == '.' && s[i - 1] == '.') return 0;
			comp = 0;
			if (i == len) break;
		} else if (c == 0) {
			return 0;
		} else {
			comp++;
		}
	}
	return 1;
}

static char *name_copy_(const char *s)
{
	int len = (int)strlen(s);
	char *p = (char *)malloc((size_t)len + 1);
	int i;

	if (!p) return NULL;
	for (i = 0; i < len; i++) p[i] = (s[i] == '\\') ? '/' : s[i];
	p[len] = 0;
	return p;
}

static int wput_(ResZipWriter *w, const void *data, int len)
{
	if (w->err) return 0;
	if (!w->sink(w->user, data, len)) { w->err = 1; return 0; }
	if ((unsigned long long)w->offset + (unsigned)len > 0xFFFFFFFFull) {
		w->err = 1;
		return 0;
	}
	w->offset += (unsigned)len;
	return 1;
}

static int w16_(ResZipWriter *w, unsigned v)
{
	unsigned char b[2];
	b[0] = (unsigned char)v;
	b[1] = (unsigned char)(v >> 8);
	return wput_(w, b, 2);
}

static int w32_(ResZipWriter *w, unsigned v)
{
	unsigned char b[4];
	b[0] = (unsigned char)v;
	b[1] = (unsigned char)(v >> 8);
	b[2] = (unsigned char)(v >> 16);
	b[3] = (unsigned char)(v >> 24);
	return wput_(w, b, 4);
}

ResZipWriter *ResZipWriter_Create(ResZipSink sink, void *user)
{
	ResZipWriter *w;

	if (!sink) return NULL;
	w = (ResZipWriter *)malloc(sizeof(ResZipWriter));
	if (!w) return NULL;
	memset(w, 0, sizeof(*w));
	w->sink = sink;
	w->user = user;
	return w;
}

int ResZipWriter_Add(ResZipWriter *w, const char *name,
	const void *data, int len, unsigned int dosDateTime)
{
	WEntry *e;
	char *nm;
	unsigned char *payload = NULL;
	int method = 0, csize = 0;
	unsigned int crc;

	if (!w || w->err || !name || len < 0 || (len > 0 && !data)) return -1;
	if (!name_valid_(name)) return -1;
	if (len > MAX_FILE) return -1;
	if (w->count >= MAX_ENTRIES) return -1;
	if ((unsigned long long)w->offset + (unsigned long long)len + 64 * 1024 >
		0xFFFFFFFFull) return -1;

	crc = Res_Crc32(0, data, len);
	if (len > 0) {
		int cap = len + len / 4 + 4096;
		unsigned char *tmp = (unsigned char *)malloc((size_t)cap);
		int got = 0;
		if (tmp && Res_Deflate(data, len, tmp, cap, &got) == 0 && got < len) {
			payload = tmp;
			method = 8;
			csize = got;
		} else {
			free(tmp);
		}
	}
	if (method == 0) {
		if (len > 0) {
			payload = (unsigned char *)malloc((size_t)len);
			if (!payload) return -1;
			memcpy(payload, data, (size_t)len);
		}
		csize = len;
	}

	nm = name_copy_(name);
	if (!nm) { free(payload); return -1; }

	if (w->count == w->cap) {
		int ncap = w->cap ? w->cap * 2 : 16;
		WEntry *ni = (WEntry *)realloc(w->items, (size_t)ncap * sizeof(WEntry));
		if (!ni) { free(nm); free(payload); return -1; }
		w->items = ni;
		w->cap = ncap;
	}
	e = &w->items[w->count];
	memset(e, 0, sizeof(*e));
	e->name = nm;
	e->nameLen = (int)strlen(nm);
	e->crc = crc;
	e->csize = (unsigned int)csize;
	e->usize = (unsigned int)len;
	e->method = method;
	e->dosDateTime = dosDateTime ? dosDateTime : 0x00210000u;
	e->payload = payload;
	w->count++;
	return 0;
}

int ResZipWriter_Finish(ResZipWriter *w)
{
	int i;
	unsigned int cdSize = 0, cdOff;

	if (!w || w->err) return -1;

	for (i = 0; i < w->count; i++) {
		WEntry *e = &w->items[i];
		e->localOff = w->offset;
		if (!w32_(w, SIG_LOCAL) || !w16_(w, 20) || !w16_(w, FLAG_UTF8) ||
			!w16_(w, (unsigned)e->method) ||
			!w16_(w, e->dosDateTime & 0xFFFFu) ||
			!w16_(w, (e->dosDateTime >> 16) & 0xFFFFu) ||
			!w32_(w, e->crc) || !w32_(w, e->csize) || !w32_(w, e->usize) ||
			!w16_(w, (unsigned)e->nameLen) || !w16_(w, 0)) return -1;
		if (!wput_(w, e->name, e->nameLen)) return -1;
		if (e->csize && !wput_(w, e->payload, (int)e->csize)) return -1;
	}

	cdOff = w->offset;
	for (i = 0; i < w->count; i++) {
		WEntry *e = &w->items[i];
		unsigned int start = w->offset;
		if (!w32_(w, SIG_CENTRAL) || !w16_(w, 20) || !w16_(w, 20) ||
			!w16_(w, FLAG_UTF8) || !w16_(w, (unsigned)e->method) ||
			!w16_(w, e->dosDateTime & 0xFFFFu) ||
			!w16_(w, (e->dosDateTime >> 16) & 0xFFFFu) ||
			!w32_(w, e->crc) || !w32_(w, e->csize) || !w32_(w, e->usize) ||
			!w16_(w, (unsigned)e->nameLen) || !w16_(w, 0) ||
			!w16_(w, 0) || !w16_(w, 0) || !w16_(w, 0) ||
			!w32_(w, 0) || !w32_(w, e->localOff)) return -1;
		if (!wput_(w, e->name, e->nameLen)) return -1;
		cdSize += w->offset - start;
	}

	if (!w32_(w, SIG_EOCD) || !w16_(w, 0) || !w16_(w, 0) ||
		!w16_(w, (unsigned)w->count) || !w16_(w, (unsigned)w->count) ||
		!w32_(w, cdSize) || !w32_(w, cdOff) || !w16_(w, 0)) return -1;
	return 0;
}

int ResZipWriter_Count(const ResZipWriter *w)
{
	return w ? w->count : 0;
}

void ResZipWriter_Destroy(ResZipWriter *w)
{
	int i;

	if (!w) return;
	for (i = 0; i < w->count; i++) {
		free(w->items[i].name);
		free(w->items[i].payload);
	}
	free(w->items);
	free(w);
}
