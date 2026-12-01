/*
 * res_zip.c - ZIP32 只读解析与读取
 *
 * EOCD 从尾部向前扫描 (注释 ≤64KB), 解析中央目录后按需定位本地头。
 * 条目名复制为 NUL 结尾字符串; 包数据不拷贝。
 */
#include <string.h>
#include "res/res_zip.h"
#include "res/res_crc.h"
#include "res/res_inflate.h"

void *malloc(size_t n);
void free(void *p);

#define SIG_LOCAL  0x04034b50u
#define SIG_CENTRAL 0x02014b50u
#define SIG_EOCD   0x06054b50u

#define FLAG_ENCRYPTED 0x0001u
#define FLAG_STRONG    0x0040u
#define FLAG_UTF8      0x0800u

struct ResZipEntry {
	char *name;
	unsigned int localOff;
	unsigned int dataOff;
	unsigned int csize;
	unsigned int usize;
	unsigned int crc;
	int method;
};

struct ResZip {
	const unsigned char *data;
	int len;
	ResZipEntry *entries;
	int count;
};

struct ResZipFile {
	ResZip *z;
	const ResZipEntry *e;
	int pos;
	ResInflate *inf;
	unsigned int crc;
	int done;
};

static unsigned int rd16_(const unsigned char *p)
{
	return (unsigned int)p[0] | ((unsigned int)p[1] << 8);
}

static unsigned int rd32_(const unsigned char *p)
{
	return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
		((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

static char lower_(char c)
{
	if (c >= 'A' && c <= 'Z') return (char)(c - 'A' + 'a');
	return c;
}

/* 名字规范化比较: 忽略前导 '/', '\\' 等价 '/', ASCII 大小写不敏感 */
static int name_eq_(const char *a, const char *b)
{
	while (*a == '/') a++;
	while (*b == '/') b++;
	for (;;) {
		char ca = *a, cb = *b;
		if (ca == '\\') ca = '/';
		if (cb == '\\') cb = '/';
		if (lower_(ca) != lower_(cb)) return 0;
		if (!ca) return 1;
		a++;
		b++;
	}
}

/* 拒绝绝对路径与 '..' 组件 */
static int name_ok_(const char *s, int len)
{
	int i = 0, comp = 0;

	if (len <= 0 || len > 1024) return 0;
	if (s[0] == '/' || s[0] == '\\') return 0;
	if (len >= 2 && s[1] == ':') return 0;
	for (i = 0; i <= len; i++) {
		char c = (i < len) ? s[i] : '/';
		if (c == '/' || c == '\\') {
			if (comp == 2 && s[i - 2] == '.' && s[i - 1] == '.') return 0;
			comp = 0;
			if (i == len) break;
		} else {
			comp++;
		}
	}
	return 1;
}

static void free_entries_(ResZip *z)
{
	int i;

	if (!z->entries) return;
	for (i = 0; i < z->count; i++) free(z->entries[i].name);
	free(z->entries);
	z->entries = NULL;
	z->count = 0;
}

ResZip *ResZip_Open(const void *data, int len)
{
	const unsigned char *d = (const unsigned char *)data;
	int pos, cdOff, cdSize, n, i;
	ResZip *z;

	if (!d || len < 22) return NULL;

	/* EOCD: 从尾部向前扫, 注释长度必须与文件长度吻合 */
	pos = -1;
	for (i = len - 22; i >= 0 && i >= len - 22 - 65535; i--) {
		if (rd32_(d + i) == SIG_EOCD) {
			unsigned int clen = rd16_(d + i + 20);
			if ((long long)i + 22 + (long long)clen == len) { pos = i; break; }
		}
	}
	if (pos < 0) return NULL;

	if (rd16_(d + pos + 4) != 0 || rd16_(d + pos + 6) != 0) return NULL;
	n = (int)rd16_(d + pos + 10);
	cdSize = (int)rd32_(d + pos + 12);
	cdOff = (int)rd32_(d + pos + 16);
	if (n < 0 || cdSize < 0 || cdOff < 0) return NULL;
	if ((long long)cdOff + cdSize > len || cdOff + cdSize > pos) return NULL;
	if (n > 0 && cdSize < n * 46) return NULL;

	z = (ResZip *)malloc(sizeof(ResZip));
	if (!z) return NULL;
	memset(z, 0, sizeof(*z));
	z->data = d;
	z->len = len;
	z->entries = (ResZipEntry *)malloc((size_t)(n ? n : 1) * sizeof(ResZipEntry));
	if (!z->entries) { free(z); return NULL; }
	memset(z->entries, 0, (size_t)(n ? n : 1) * sizeof(ResZipEntry));

	{
		int p = cdOff;
		for (i = 0; i < n; i++) {
			ResZipEntry *e = &z->entries[i];
			unsigned int flags, nameLen, extraLen, commentLen, localOff;
			unsigned int csize, usize;

			if (p + 46 > cdOff + cdSize || p + 46 > len) goto bad;
			if (rd32_(d + p) != SIG_CENTRAL) goto bad;
			flags = rd16_(d + p + 8);
			e->method = (int)rd16_(d + p + 10);
			e->crc = rd32_(d + p + 16);
			csize = rd32_(d + p + 20);
			usize = rd32_(d + p + 24);
			nameLen = rd16_(d + p + 28);
			extraLen = rd16_(d + p + 30);
			commentLen = rd16_(d + p + 32);
			localOff = rd32_(d + p + 42);

			if ((flags & (FLAG_ENCRYPTED | FLAG_STRONG)) != 0) goto bad;
			if (e->method != 0 && e->method != 8) goto bad;
			if (csize == 0xFFFFFFFFu || usize == 0xFFFFFFFFu) goto bad;
			if (p + 46 + (int)nameLen + (int)extraLen + (int)commentLen >
				cdOff + cdSize) goto bad;
			if (p + 46 + (int)nameLen > len) goto bad;
			if (!name_ok_((const char *)d + p + 46, (int)nameLen)) goto bad;

			e->name = (char *)malloc((size_t)nameLen + 1);
			if (!e->name) goto bad;
			memcpy(e->name, d + p + 46, nameLen);
			e->name[nameLen] = 0;

			/* 本地头: 校验签名与名字, 计算数据偏移 */
			if ((long long)localOff + 30 > len) { free(e->name); e->name = NULL; goto bad; }
			if (rd32_(d + localOff) != SIG_LOCAL) { free(e->name); e->name = NULL; goto bad; }
			{
				unsigned int lnLen = rd16_(d + localOff + 26);
				unsigned int lnExtra = rd16_(d + localOff + 28);
				unsigned int dataOff = localOff + 30 + lnLen + lnExtra;
				if (lnLen != nameLen) { free(e->name); e->name = NULL; goto bad; }
				if (memcmp(d + localOff + 30, e->name, nameLen) != 0) {
					free(e->name); e->name = NULL; goto bad;
				}
				if ((long long)dataOff + (long long)csize > len ||
					dataOff < localOff) {
					free(e->name); e->name = NULL; goto bad;
				}
				e->localOff = localOff;
				e->dataOff = dataOff;
			}
			e->csize = csize;
			e->usize = usize;
			z->count++;
			p += 46 + (int)nameLen + (int)extraLen + (int)commentLen;
		}
	}
	return z;

bad:
	free_entries_(z);
	free(z);
	return NULL;
}

void ResZip_Close(ResZip *z)
{
	if (!z) return;
	free_entries_(z);
	free(z);
}

int ResZip_Count(const ResZip *z)
{
	return z ? z->count : 0;
}

const char *ResZip_NameAt(const ResZip *z, int index)
{
	if (!z || index < 0 || index >= z->count) return NULL;
	return z->entries[index].name;
}

const ResZipEntry *ResZip_Find(const ResZip *z, const char *name)
{
	int i;

	if (!z || !name) return NULL;
	for (i = 0; i < z->count; i++)
		if (name_eq_(z->entries[i].name, name)) return &z->entries[i];
	return NULL;
}

int ResZip_EntrySize(const ResZipEntry *e)
{
	return e ? (int)e->usize : 0;
}

int ResZip_EntryMethod(const ResZipEntry *e)
{
	return e ? e->method : -1;
}

unsigned int ResZip_EntryCrc(const ResZipEntry *e)
{
	return e ? e->crc : 0;
}

void *ResZip_Load(ResZip *z, const ResZipEntry *e, int *outLen)
{
	unsigned char *buf;

	if (outLen) *outLen = 0;
	if (!z || !e) return NULL;
	buf = (unsigned char *)malloc(e->usize ? (size_t)e->usize : 1);
	if (!buf) return NULL;

	if (e->method == 0) {
		if (e->csize != e->usize) { free(buf); return NULL; }
		if (e->usize) memcpy(buf, z->data + e->dataOff, e->usize);
	} else {
		int got = 0;
		if (!e->usize) {
			/* 空 deflate 流: 用 1 字节缓冲确认确实没有输出 */
			unsigned char scratch;
			if (Res_Inflate(z->data + e->dataOff, (int)e->csize,
				&scratch, 0, &got) != 0 || got != 0) {
				free(buf);
				return NULL;
			}
		} else if (Res_Inflate(z->data + e->dataOff, (int)e->csize,
			buf, (int)e->usize, &got) != 0 || got != (int)e->usize) {
			free(buf);
			return NULL;
		}
	}
	if (Res_Crc32(0, buf, (int)e->usize) != e->crc) { free(buf); return NULL; }
	if (outLen) *outLen = (int)e->usize;
	return buf;
}

ResZipFile *ResZip_OpenEntry(ResZip *z, const ResZipEntry *e)
{
	ResZipFile *f;

	if (!z || !e) return NULL;
	f = (ResZipFile *)malloc(sizeof(ResZipFile));
	if (!f) return NULL;
	memset(f, 0, sizeof(*f));
	f->z = z;
	f->e = e;
	if (e->method == 8) {
		f->inf = ResInflate_Create(z->data + e->dataOff, (int)e->csize);
		if (!f->inf) { free(f); return NULL; }
	} else if (e->csize != e->usize) {
		free(f);
		return NULL;
	}
	return f;
}

/* 流结束后校验剩余输入与 CRC */
static int zip_finish_(ResZipFile *f)
{
	if (f->inf) {
		unsigned char scratch;
		int n = ResInflate_Pull(f->inf, &scratch, 1);
		if (n < 0) return -1;
		if (n > 0) return -1;              /* 实际输出超过声明长度 */
		if (!ResInflate_Done(f->inf)) return -1;
	}
	if (Res_Crc32(f->crc, NULL, 0) != f->e->crc) return -1;
	f->done = 1;
	return 0;
}

int ResZip_Read(ResZipFile *f, void *buf, int cap)
{
	int n, want;

	if (!f || !buf || cap <= 0) return -1;
	if (f->done) return 0;
	want = (int)f->e->usize - f->pos;
	if (want <= 0) {
		if (zip_finish_(f) != 0) return -1;
		return 0;
	}
	if (cap > want) cap = want;

	if (!f->inf) {
		n = cap;
		if (f->e->usize) memcpy(buf, f->z->data + f->e->dataOff + f->pos, (size_t)n);
	} else {
		n = ResInflate_Pull(f->inf, buf, cap);
		if (n < 0) return -1;
		if (n == 0) return -1;             /* 未到声明长度却已结束 */
	}
	f->crc = Res_Crc32(f->crc, buf, n);
	f->pos += n;
	if (f->pos >= (int)f->e->usize) {
		if (zip_finish_(f) != 0) return -1;
	}
	return n;
}

int ResZip_Size(ResZipFile *f)
{
	return f ? (int)f->e->usize : 0;
}

void ResZip_CloseFile(ResZipFile *f)
{
	if (!f) return;
	if (f->inf) ResInflate_Destroy(f->inf);
	free(f);
}
