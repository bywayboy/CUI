#include "svc/svc_util.h"

static wchar_t lower_w_(wchar_t c)
{
	if (c >= L'A' && c <= L'Z') return (wchar_t)(c - L'A' + L'a');
	return c;
}

int SvcW_Len(const wchar_t *s)
{
	int n = 0;
	if (!s) return 0;
	while (s[n]) n++;
	return n;
}

int SvcW_Copy(wchar_t *dst, int cap, const wchar_t *src)
{
	int i = 0;
	if (!dst || cap <= 0) return 0;
	if (src) {
		while (src[i] && i + 1 < cap) {
			dst[i] = src[i];
			i++;
		}
	}
	dst[i] = 0;
	return i;
}

int SvcW_Cat(wchar_t *dst, int cap, const wchar_t *src)
{
	int n = SvcW_Copy(dst, cap, dst);
	int i = 0;
	if (!dst || cap <= 0 || !src) return n;
	while (src[i] && n + 1 < cap) {
		dst[n++] = src[i++];
	}
	dst[n] = 0;
	return n;
}

int SvcW_CmpI(const wchar_t *a, const wchar_t *b)
{
	if (!a) a = L"";
	if (!b) b = L"";
	for (;;) {
		wchar_t ca = lower_w_(*a++);
		wchar_t cb = lower_w_(*b++);
		if (ca != cb) return ca < cb ? -1 : 1;
		if (!ca) return 0;
	}
}

int SvcW_CmpNI(const wchar_t *a, const wchar_t *b, int n)
{
	int i;
	if (!a) a = L"";
	if (!b) b = L"";
	for (i = 0; i < n; i++) {
		wchar_t ca = lower_w_(*a++);
		wchar_t cb = lower_w_(*b++);
		if (ca != cb) return ca < cb ? -1 : 1;
		if (!ca) return 0;
	}
	return 0;
}

int SvcW_Int(wchar_t *dst, int cap, int value)
{
	wchar_t tmp[24];
	int n = 0, i = 0;
	unsigned int v;
	int neg = value < 0;

	if (!dst || cap <= 0) return 0;
	v = neg ? (unsigned int)(-(value + 1)) + 1u : (unsigned int)value;
	do {
		tmp[n++] = (wchar_t)(L'0' + (v % 10u));
		v /= 10u;
	} while (v && n < (int)(sizeof(tmp) / sizeof(tmp[0])));
	if (neg && i + 1 < cap) dst[i++] = L'-';
	while (n > 0 && i + 1 < cap) dst[i++] = tmp[--n];
	dst[i] = 0;
	return i;
}

int SvcW_AppendInt(wchar_t *dst, int cap, int value)
{
	wchar_t tmp[24];
	SvcW_Int(tmp, (int)(sizeof(tmp) / sizeof(tmp[0])), value);
	return SvcW_Cat(dst, cap, tmp);
}

const wchar_t *SvcW_FileName(const wchar_t *path)
{
	const wchar_t *p, *name;
	if (!path) return L"";
	name = path;
	for (p = path; *p; p++) {
		if (*p == L'\\' || *p == L'/') name = p + 1;
	}
	return name;
}

const wchar_t *SvcW_Ext(const wchar_t *path)
{
	const wchar_t *name = SvcW_FileName(path);
	const wchar_t *dot = NULL;
	const wchar_t *p;
	for (p = name; *p; p++) {
		if (*p == L'.') dot = p;
	}
	return dot ? dot : L"";
}

int Svc_ModuleDir(wchar_t *out, int cap)
{
	wchar_t path[1024];
	DWORD n;
	int i;
	if (!out || cap <= 0) return 0;
	out[0] = 0;
	n = GetModuleFileNameW(NULL, path, (DWORD)(sizeof(path) / sizeof(path[0])));
	if (n == 0 || n >= (DWORD)(sizeof(path) / sizeof(path[0]))) return 0;
	for (i = (int)n - 1; i >= 0; i--) {
		if (path[i] == L'\\' || path[i] == L'/') break;
	}
	if (i < 0) return SvcW_Copy(out, cap, L".");
	path[i] = 0;
	return SvcW_Copy(out, cap, path);
}

int Svc_ModuleBase(wchar_t *out, int cap, int stripExt)
{
	wchar_t path[1024];
	const wchar_t *name;
	int i, n;
	if (!out || cap <= 0) return 0;
	out[0] = 0;
	n = (int)GetModuleFileNameW(NULL, path,
		(DWORD)(sizeof(path) / sizeof(path[0])));
	if (n <= 0) return SvcW_Copy(out, cap, L"CuiService");
	name = SvcW_FileName(path);
	n = SvcW_Copy(out, cap, name);
	if (stripExt) {
		for (i = n - 1; i >= 0; i--) {
			if (out[i] == L'.') {
				out[i] = 0;
				n = i;
				break;
			}
		}
	}
	return n;
}

int Svc_SanitizeName(const wchar_t *src, wchar_t *out, int cap)
{
	int i = 0, n = 0;
	if (!out || cap <= 0) return 0;
	if (!src || !src[0]) src = L"CuiService";
	while (src[i] && n + 1 < cap) {
		wchar_t c = src[i++];
		if (c < 32 || c == L'<' || c == L'>' || c == L':' || c == L'"' ||
			c == L'/' || c == L'\\' || c == L'|' || c == L'?' || c == L'*')
			c = L'_';
		out[n++] = c;
	}
	while (n > 0 && (out[n - 1] == L'.' || out[n - 1] == L' ')) n--;
	if (n == 0) return SvcW_Copy(out, cap, L"CuiService");
	out[n] = 0;
	return n;
}

int Svc_JoinPath(wchar_t *out, int cap, const wchar_t *dir, const wchar_t *leaf)
{
	wchar_t tmp[2048];
	int n;
	if (!out || cap <= 0) return 0;
	tmp[0] = 0;
	if (dir && dir[0]) {
		n = SvcW_Copy(tmp, (int)(sizeof(tmp) / sizeof(tmp[0])), dir);
		if (n > 0 && tmp[n - 1] != L'\\' && tmp[n - 1] != L'/')
			SvcW_Cat(tmp, (int)(sizeof(tmp) / sizeof(tmp[0])), L"\\");
	}
	if (leaf && leaf[0]) {
		const wchar_t *p = leaf;
		while (*p == L'\\' || *p == L'/') p++;
		SvcW_Cat(tmp, (int)(sizeof(tmp) / sizeof(tmp[0])), p);
	}
	SvcW_Copy(out, cap, tmp);
	return SvcW_Len(out);
}

int Svc_DirExists(const wchar_t *path)
{
	DWORD a;
	if (!path || !path[0]) return 0;
	a = GetFileAttributesW(path);
	return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

int Svc_FileExists(const wchar_t *path)
{
	DWORD a;
	if (!path || !path[0]) return 0;
	a = GetFileAttributesW(path);
	return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static int make_one_(wchar_t *path)
{
	if (!path || !path[0]) return 1;
	if (CreateDirectoryW(path, NULL)) return 1;
	if (GetLastError() == ERROR_ALREADY_EXISTS) return Svc_DirExists(path);
	return 0;
}

int Svc_MakeDir(const wchar_t *path)
{
	wchar_t buf[1024];
	int i, n;
	if (!path || !path[0]) return 0;
	n = SvcW_Copy(buf, (int)(sizeof(buf) / sizeof(buf[0])), path);
	if (n <= 0) return 0;
	for (i = 0; i < n; i++) {
		if (buf[i] != L'\\' && buf[i] != L'/') continue;
		if (i == 0 || buf[i - 1] == L':' || buf[i - 1] == L'\\' ||
			buf[i - 1] == L'/')
			continue;
		buf[i] = 0;
		make_one_(buf);
		buf[i] = path[i];
	}
	make_one_(buf);
	return Svc_DirExists(buf);
}

int Svc_Utf8(const wchar_t *src, char *out, int cap)
{
	int n;
	if (!out || cap <= 0) return 0;
	out[0] = 0;
	if (!src) return 0;
	n = WideCharToMultiByte(CP_UTF8, 0, src, -1, out, cap, NULL, NULL);
	if (n <= 0) out[0] = 0;
	return n > 0 ? n - 1 : 0;
}

int Svc_Wide(const char *src, wchar_t *out, int cap)
{
	int n;
	if (!out || cap <= 0) return 0;
	out[0] = 0;
	if (!src) return 0;
	n = MultiByteToWideChar(CP_UTF8, 0, src, -1, out, cap);
	if (n <= 0) out[0] = 0;
	return n > 0 ? n - 1 : 0;
}

int Svc_WideFromAnsi(const char *src, wchar_t *out, int cap)
{
	int n;
	if (!out || cap <= 0) return 0;
	out[0] = 0;
	if (!src) return 0;
	n = MultiByteToWideChar(CP_ACP, 0, src, -1, out, cap);
	if (n <= 0) out[0] = 0;
	return n > 0 ? n - 1 : 0;
}

uint64_t Svc_NowMs(void)
{
	return (uint64_t)GetTickCount64();
}
