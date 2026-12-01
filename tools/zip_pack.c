/*
 * zip_pack.c - cui_zip: 资源目录打包工具 (构建期)
 *
 *   cui_zip --root res\app --out build\app_res.zip [--mtime now]
 *
 * 递归收集文件 (跳过重解析点), 相对路径排序后用 res_zipwrite 写出:
 * 确定性输出 (默认 1980-01-01 时间戳), 单文件上限 64MB。
 */
#include <windows.h>
#include <stdint.h>
#include <string.h>

#include "res/res_zipwrite.h"

void *malloc(size_t n);
void *realloc(void *p, size_t n);
void free(void *p);
int sprintf(char *buf, const char *fmt, ...);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
void qsort(void *base, size_t nmemb, size_t size,
	int (*cmp)(const void *, const void *));
void __security_init_cookie(void);

typedef struct {
	wchar_t *full;
	char *rel;
} Item;

typedef struct {
	Item *items;
	int count;
	int cap;
	int err;
} List;

static void out_(const char *s)
{
	DWORD n = 0;
	WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)strlen(s), &n, NULL);
}

static char *wide_to_utf8_(const wchar_t *w)
{
	int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
	char *p;

	if (n <= 0) return NULL;
	p = (char *)malloc((size_t)n);
	if (!p) return NULL;
	if (WideCharToMultiByte(CP_UTF8, 0, w, -1, p, n, NULL, NULL) <= 0) {
		free(p);
		return NULL;
	}
	return p;
}

static size_t wlen_(const wchar_t *s)
{
	size_t n = 0;
	while (s && s[n]) n++;
	return n;
}

static int weq_(const wchar_t *a, const wchar_t *b)
{
	size_t i = 0;
	while (a[i] && a[i] == b[i]) i++;
	return a[i] == b[i];
}

static wchar_t *wjoin_(const wchar_t *a, const wchar_t *b)
{
	size_t la = wlen_(a), lb = wlen_(b);
	wchar_t *p = (wchar_t *)malloc((la + lb + 2) * sizeof(wchar_t));

	if (!p) return NULL;
	memcpy(p, a, la * sizeof(wchar_t));
	p[la] = L'\\';
	memcpy(p + la + 1, b, (lb + 1) * sizeof(wchar_t));
	return p;
}

static int list_add_(List *l, wchar_t *full, char *rel)
{
	if (l->count == l->cap) {
		int ncap = l->cap ? l->cap * 2 : 32;
		Item *ni = (Item *)realloc(l->items, (size_t)ncap * sizeof(Item));
		if (!ni) return 0;
		l->items = ni;
		l->cap = ncap;
	}
	l->items[l->count].full = full;
	l->items[l->count].rel = rel;
	l->count++;
	return 1;
}

static int scan_dir_(const wchar_t *dir, const char *prefix, List *l)
{
	wchar_t *pat;
	WIN32_FIND_DATAW fd;
	HANDLE h;
	size_t plen = strlen(prefix);

	pat = wjoin_(dir, L"*");
	if (!pat) return 0;
	h = FindFirstFileW(pat, &fd);
	free(pat);
	if (h == INVALID_HANDLE_VALUE) {
		/* 空目录也会命中 "." / "..", 这里失败通常说明不存在 */
		return 1;
	}
	do {
		char *name8, *rel;
		wchar_t *full;
		size_t nlen;

		if (fd.cFileName[0] == L'.' &&
			(fd.cFileName[1] == 0 ||
			 (fd.cFileName[1] == L'.' && fd.cFileName[2] == 0)))
			continue;
		if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
			continue;

		name8 = wide_to_utf8_(fd.cFileName);
		if (!name8) { l->err = 1; break; }
		{
			size_t i;
			for (i = 0; name8[i]; i++)
				if (name8[i] == '\\') name8[i] = '/';
		}
		nlen = strlen(name8);
		rel = (char *)malloc(plen + nlen + 2);
		if (!rel) { free(name8); l->err = 1; break; }
		memcpy(rel, prefix, plen);
		memcpy(rel + plen, name8, nlen + 1);
		if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
			char *sub = (char *)malloc(plen + nlen + 2);
			if (!sub) { free(rel); free(name8); l->err = 1; break; }
			memcpy(sub, rel, plen + nlen);
			sub[plen + nlen] = '/';
			sub[plen + nlen + 1] = 0;
			full = wjoin_(dir, fd.cFileName);
			if (!full) { free(sub); free(rel); free(name8); l->err = 1; break; }
			if (!scan_dir_(full, sub, l)) {
				free(full); free(sub); free(rel); free(name8);
				l->err = 1;
				break;
			}
			free(full);
			free(sub);
			free(rel);
			free(name8);
		} else {
			full = wjoin_(dir, fd.cFileName);
			if (!full) { free(rel); free(name8); l->err = 1; break; }
			if (!list_add_(l, full, rel)) {
				free(full); free(rel); free(name8); l->err = 1; break;
			}
			free(name8);
		}
	} while (FindNextFileW(h, &fd));
	FindClose(h);
	return !l->err;
}

static int cmp_item_(const void *a, const void *b)
{
	return strcmp(((const Item *)a)->rel, ((const Item *)b)->rel);
}

typedef struct {
	HANDLE h;
} OutFile;

static int sink_(void *user, const void *data, int len)
{
	OutFile *o = (OutFile *)user;
	DWORD wrote = 0;

	if (!WriteFile(o->h, data, (DWORD)len, &wrote, NULL) || wrote != (DWORD)len)
		return 0;
	return 1;
}

static unsigned char *read_all_(const wchar_t *path, int *outLen)
{
	HANDLE h;
	LARGE_INTEGER sz;
	unsigned char *buf;
	DWORD got = 0;

	*outLen = 0;
	h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL,
		OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (h == INVALID_HANDLE_VALUE) return NULL;
	if (!GetFileSizeEx(h, &sz) || sz.QuadPart > 64LL * 1024 * 1024) {
		CloseHandle(h);
		return NULL;
	}
	buf = (unsigned char *)malloc(sz.QuadPart ? (size_t)sz.QuadPart : 1);
	if (!buf) { CloseHandle(h); return NULL; }
	if (sz.QuadPart > 0 &&
		(!ReadFile(h, buf, (DWORD)sz.QuadPart, &got, NULL) ||
		 got != (DWORD)sz.QuadPart)) {
		CloseHandle(h);
		free(buf);
		return NULL;
	}
	CloseHandle(h);
	*outLen = (int)sz.QuadPart;
	return buf;
}

static unsigned int dos_now_(void)
{
	SYSTEMTIME st;
	unsigned int date, time;

	GetLocalTime(&st);
	if (st.wYear < 1980) return 0x00210000u;
	date = (unsigned int)(((st.wYear - 1980) & 0x7F) << 9) |
		((unsigned int)st.wMonth << 5) | (unsigned int)st.wDay;
	time = ((unsigned int)st.wHour << 11) |
		((unsigned int)st.wMinute << 5) | ((unsigned int)st.wSecond / 2);
	return (date << 16) | time;
}

static int run_(int argc, wchar_t **argv)
{
	const wchar_t *root = NULL, *outPath = NULL;
	unsigned int dosDateTime = 0x00210000u;
	int i, rc = 0;
	List list;
	OutFile of;
	ResZipWriter *w;

	memset(&list, 0, sizeof(list));
	for (i = 1; i < argc; i++) {
		if (weq_(argv[i], L"--root") && i + 1 < argc) root = argv[++i];
		else if (weq_(argv[i], L"--out") && i + 1 < argc) outPath = argv[++i];
		else if (weq_(argv[i], L"--mtime") && i + 1 < argc) {
			if (weq_(argv[++i], L"now")) dosDateTime = dos_now_();
			else dosDateTime = 0x00210000u;
		} else {
			out_("[cui_zip] usage: cui_zip --root <dir> --out <zip> [--mtime now]\n");
			return 2;
		}
	}
	if (!root || !outPath) {
		out_("[cui_zip] usage: cui_zip --root <dir> --out <zip> [--mtime now]\n");
		return 2;
	}
	if (!scan_dir_(root, "", &list) || list.err) {
		out_("[cui_zip] scan failed\n");
		rc = 2;
		goto done;
	}
	qsort(list.items, (size_t)list.count, sizeof(Item), cmp_item_);
	for (i = 1; i < list.count; i++) {
		if (strcmp(list.items[i - 1].rel, list.items[i].rel) == 0) {
			out_("[cui_zip] duplicate entry name\n");
			rc = 2;
			goto done;
		}
	}

	of.h = CreateFileW(outPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
		FILE_ATTRIBUTE_NORMAL, NULL);
	if (of.h == INVALID_HANDLE_VALUE) {
		out_("[cui_zip] cannot create output\n");
		rc = 2;
		goto done;
	}
	w = ResZipWriter_Create(sink_, &of);
	if (!w) {
		out_("[cui_zip] out of memory\n");
		CloseHandle(of.h);
		rc = 2;
		goto done;
	}
	for (i = 0; i < list.count; i++) {
		int len = 0;
		unsigned char *data = read_all_(list.items[i].full, &len);
		if (!data) {
			char msg[512];
			sprintf(msg, "[cui_zip] read failed: %s\n", list.items[i].rel);
			out_(msg);
			rc = 2;
			break;
		}
		if (ResZipWriter_Add(w, list.items[i].rel, data, len, dosDateTime) != 0) {
			char msg[512];
			sprintf(msg, "[cui_zip] add failed: %s\n", list.items[i].rel);
			out_(msg);
			free(data);
			rc = 2;
			break;
		}
		free(data);
	}
	if (rc == 0 && ResZipWriter_Finish(w) != 0) {
		out_("[cui_zip] write failed\n");
		rc = 2;
	}
	ResZipWriter_Destroy(w);
	{
		LARGE_INTEGER sz;
		char msg[256];
		if (GetFileSizeEx(of.h, &sz))
			sprintf(msg, "[cui_zip] %d files, %lld bytes\n",
				list.count, (long long)sz.QuadPart);
		else
			sprintf(msg, "[cui_zip] %d files\n", list.count);
		out_(msg);
	}
	CloseHandle(of.h);
	if (rc != 0) DeleteFileW(outPath);

done:
	for (i = 0; i < list.count; i++) {
		free(list.items[i].full);
		free(list.items[i].rel);
	}
	free(list.items);
	return rc;
}

#ifdef NO_CRT_NO_DEFAULTLIB
void __stdcall startup(void)
{
	LPWSTR *argv;
	int argc = 0, rc;

	__security_init_cookie();
	argv = CommandLineToArgvW(GetCommandLineW(), &argc);
	rc = run_(argc, argv);
	if (argv) LocalFree((HLOCAL)argv);
	ExitProcess((UINT)rc);
}
#endif
