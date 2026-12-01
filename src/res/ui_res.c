/*
 * ui_res.c - 资源包挂载/路径规范化/读取, 并注册 UiImage 的 res:// 回调
 */
#include <string.h>
#include "res/ui_res.h"
#include "res/res_zip.h"
#include "ui/ui_image.h"

void *malloc(size_t n);
void free(void *p);

static ResZip *g_zip;
static void *g_own;        /* AttachFile/AttachMemory 所有权的缓冲 (仅 File) */
static int g_err;

struct UiResFile {
	ResZipFile *f;
};

/* 规范化: 去 scheme/前导 '/', 截 query/fragment, '\'->'/', 拒绝 ".." */
static int res_path_(const char *uri, char *out, int cap)
{
	const char *p = uri;
	int n = 0, comp = 0;

	if (!uri || !out || cap < 2) return 0;
	if ((p[0] == 'r' || p[0] == 'R') && (p[1] == 'e' || p[1] == 'E') &&
		(p[2] == 's' || p[2] == 'S') && p[3] == ':')
		p += 4;
	while (*p == '/' || *p == '\\') p++;
	for (; *p && *p != '?' && *p != '#'; p++) {
		char c = (*p == '\\') ? '/' : *p;
		if (n >= cap - 1) return 0;
		if (c == '/') {
			if (comp == 2 && out[n - 2] == '.' && out[n - 1] == '.') return 0;
			comp = 0;
		} else {
			comp++;
		}
		out[n++] = c;
	}
	if (n == 0) return 0;
	out[n] = 0;
	if (out[n - 1] == '/' && n > 1) out[--n] = 0;
	if (n >= 2 && out[1] == ':') return 0;   /* 盘符 */
	return 1;
}

/* UiImage 资源回调: res:// → 解压并交出 malloc 缓冲 (组件 free) */
static int res_fetch_(void *user, const char *source, void **outBytes,
	int *outLen)
{
	char path[1024];
	const ResZipEntry *e;
	void *b;
	int len = 0;

	(void)user;
	if (outBytes) *outBytes = NULL;
	if (outLen) *outLen = 0;
	if (!g_zip || !source) return 0;
	if (!res_path_(source, path, (int)sizeof(path))) { g_err = UI_RES_E_INVALID; return -1; }
	e = ResZip_Find(g_zip, path);
	if (!e) { g_err = UI_RES_E_NOTFOUND; return 0; }
	b = ResZip_Load(g_zip, e, &len);
	if (!b) { g_err = RES_ZIP_E_FORMAT; return -1; }
	if (outBytes) *outBytes = b;
	else free(b);
	if (outLen) *outLen = len;
	return 1;
}

static int attach_zip_(ResZip *z)
{
	if (!z) return RES_ZIP_E_FORMAT;
	g_zip = z;
	g_err = 0;
	UiImage_SetResHandler(res_fetch_, NULL);
	return 0;
}

int UiRes_AttachResource(HMODULE module, int rsrcId)
{
	HRSRC hr;
	HGLOBAL hg;
	void *data;
	DWORD size;
	wchar_t env[MAX_PATH];

	if (g_zip) return UI_RES_E_ATTACHED;

	/* 开发期热替换: CUI_RES_FILE 优先于内嵌资源 */
	if (GetEnvironmentVariableW(L"CUI_RES_FILE", env, MAX_PATH) > 0) {
		int r = UiRes_AttachFile(env);
		if (r == 0) return 0;
	}

	hr = FindResourceW(module, MAKEINTRESOURCEW(rsrcId), MAKEINTRESOURCEW(10));
	if (!hr) { g_err = UI_RES_E_INVALID; return UI_RES_E_INVALID; }
	size = SizeofResource(module, hr);
	hg = LoadResource(module, hr);
	if (!hg || size < 22 || size > 0x7FFFFFFFu) { g_err = UI_RES_E_INVALID; return UI_RES_E_INVALID; }
	data = LockResource(hg);
	if (!data) { g_err = UI_RES_E_INVALID; return UI_RES_E_INVALID; }
	{
		ResZip *z = ResZip_Open(data, (int)size);
		if (!z) { g_err = RES_ZIP_E_FORMAT; return RES_ZIP_E_FORMAT; }
		return attach_zip_(z);
	}
}

int UiRes_AttachMemory(const void *zip, int len)
{
	ResZip *z;

	if (g_zip) return UI_RES_E_ATTACHED;
	if (!zip || len < 22) return RES_ZIP_E_ARG;
	z = ResZip_Open(zip, len);
	if (!z) { g_err = RES_ZIP_E_FORMAT; return RES_ZIP_E_FORMAT; }
	return attach_zip_(z);
}

int UiRes_AttachFile(const wchar_t *path)
{
	HANDLE h;
	LARGE_INTEGER sz;
	unsigned char *buf;
	DWORD got = 0;
	ResZip *z;

	if (g_zip) return UI_RES_E_ATTACHED;
	if (!path || !path[0]) return RES_ZIP_E_ARG;
	h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL,
		OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (h == INVALID_HANDLE_VALUE) { g_err = UI_RES_E_INVALID; return UI_RES_E_INVALID; }
	if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 22 ||
		sz.QuadPart > 0x7FFFFFFF) {
		CloseHandle(h);
		g_err = UI_RES_E_INVALID;
		return UI_RES_E_INVALID;
	}
	buf = (unsigned char *)malloc((size_t)sz.QuadPart);
	if (!buf) { CloseHandle(h); return RES_ZIP_E_NOMEM; }
	if (!ReadFile(h, buf, (DWORD)sz.QuadPart, &got, NULL) ||
		got != (DWORD)sz.QuadPart) {
		CloseHandle(h);
		free(buf);
		g_err = UI_RES_E_INVALID;
		return UI_RES_E_INVALID;
	}
	CloseHandle(h);
	z = ResZip_Open(buf, (int)got);
	if (!z) { free(buf); g_err = RES_ZIP_E_FORMAT; return RES_ZIP_E_FORMAT; }
	g_own = buf;
	return attach_zip_(z);
}

void UiRes_Detach(void)
{
	if (!g_zip) return;
	UiImage_SetResHandler(NULL, NULL);
	ResZip_Close(g_zip);
	g_zip = NULL;
	free(g_own);
	g_own = NULL;
	g_err = 0;
}

int UiRes_Attached(void)
{
	return g_zip != NULL;
}

int UiRes_LastError(void)
{
	return g_err;
}

int UiRes_Count(void)
{
	return g_zip ? ResZip_Count(g_zip) : 0;
}

const char *UiRes_PathAt(int index)
{
	return g_zip ? ResZip_NameAt(g_zip, index) : NULL;
}

int UiRes_Has(const char *uri)
{
	char path[1024];

	if (!g_zip || !res_path_(uri, path, (int)sizeof(path))) return 0;
	return ResZip_Find(g_zip, path) != NULL;
}

void *UiRes_Load(const char *uri, int *outLen)
{
	char path[1024];
	const ResZipEntry *e;
	void *b;
	int len = 0;

	if (outLen) *outLen = 0;
	if (!g_zip) { g_err = UI_RES_E_NOTATTACHED; return NULL; }
	if (!uri || !res_path_(uri, path, (int)sizeof(path))) {
		g_err = UI_RES_E_INVALID;
		return NULL;
	}
	e = ResZip_Find(g_zip, path);
	if (!e) { g_err = UI_RES_E_NOTFOUND; return NULL; }
	b = ResZip_Load(g_zip, e, &len);
	if (!b) { g_err = RES_ZIP_E_FORMAT; return NULL; }
	if (outLen) *outLen = len;
	return b;
}

int UiRes_Read(const char *uri, void *buf, int cap)
{
	void *b;
	int len = 0, n;

	if (!buf || cap <= 0) return -1;
	b = UiRes_Load(uri, &len);
	if (!b) return -1;
	n = (len < cap) ? len : cap;
	if (n > 0) memcpy(buf, b, (size_t)n);
	free(b);
	return n;
}

UiResFile *UiRes_Open(const char *uri)
{
	char path[1024];
	const ResZipEntry *e;
	UiResFile *f;

	if (!g_zip) { g_err = UI_RES_E_NOTATTACHED; return NULL; }
	if (!res_path_(uri, path, (int)sizeof(path))) { g_err = UI_RES_E_INVALID; return NULL; }
	e = ResZip_Find(g_zip, path);
	if (!e) { g_err = UI_RES_E_NOTFOUND; return NULL; }
	f = (UiResFile *)malloc(sizeof(UiResFile));
	if (!f) return NULL;
	f->f = ResZip_OpenEntry(g_zip, e);
	if (!f->f) { free(f); g_err = RES_ZIP_E_FORMAT; return NULL; }
	return f;
}

int UiRes_ReadChunk(UiResFile *f, void *buf, int cap)
{
	return f ? ResZip_Read(f->f, buf, cap) : -1;
}

int UiRes_Size(UiResFile *f)
{
	return f ? ResZip_Size(f->f) : 0;
}

void UiRes_Close(UiResFile *f)
{
	if (!f) return;
	ResZip_CloseFile(f->f);
	free(f);
}
