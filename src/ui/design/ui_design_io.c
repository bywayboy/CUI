/*
 * ui_design_io.c - 符号名与 .cui 文件读写 (UTF-8, 去 BOM)
 */
#include "ui/design/ui_design_internal.h"

/* ── 符号名 ─────────────────────────────────────────────────────────── */

char *UiDesign_SymbolAlloc(const char *id)
{
	size_t len = id ? strlen(id) : 0;
	char *out = (char *)dn_alloc(len + 4);
	if (!out) return NULL;
	UiDesign_Symbol(id, out, (int)(len + 4));
	return out;
}

const char *UiDesign_Symbol(const char *id, char *out, int cap)
{
	int i = 0, n = 0;
	if (!out || cap <= 0) return "";
	out[0] = 0;
	if (!id || !id[0]) id = "item";
	while (id[i] && n < cap - 1) {
		char c = id[i++];
		if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
		    (c >= '0' && c <= '9') || c == '_')
			out[n++] = c;
		else if (n > 0 && out[n - 1] != '_')
			out[n++] = '_';
	}
	if (n == 0) {
		UiDesign_SetText(out, cap, "Item");
		return out;
	}
	out[n] = 0;
	if (out[0] >= '0' && out[0] <= '9') {
		char *tmp = dn_strdup(out);
		if (!tmp) return out;
		out[0] = 0;
		UiDesign_SetText(out, cap, "Ui_");
		if (cap > 3) UiDesign_SetText(out + 3, cap - 3, tmp);
		dn_free(tmp);
	}
	return out;
}

/* ── 文件 ───────────────────────────────────────────────────────────── */

char *dn_read_utf8(const wchar_t *path, int *outLen)
{
	HANDLE h;
	DWORD size, got = 0;
	char *buf;
	int n;
	h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
		FILE_ATTRIBUTE_NORMAL, NULL);
	if (h == INVALID_HANDLE_VALUE) return NULL;
	size = GetFileSize(h, NULL);
	if (size == INVALID_FILE_SIZE || size > 32u * 1024u * 1024u) {
		CloseHandle(h);
		return NULL;
	}
	buf = (char *)dn_alloc((size_t)size + 1);
	if (!buf) { CloseHandle(h); return NULL; }
	if (size && !ReadFile(h, buf, size, &got, NULL)) {
		dn_free(buf);
		CloseHandle(h);
		return NULL;
	}
	CloseHandle(h);
	buf[got] = 0;
	n = (int)got;
	if (n >= 3 && (unsigned char)buf[0] == 0xEF &&
	    (unsigned char)buf[1] == 0xBB && (unsigned char)buf[2] == 0xBF) {
		memmove(buf, buf + 3, (size_t)(n - 3));
		n -= 3;
		buf[n] = 0;
	}
	if (outLen) *outLen = n;
	return buf;
}

static wchar_t *dn_path_suffix(const wchar_t *path, const wchar_t *suffix)
{
	int n, m;
	wchar_t *out;
	if (!path || !suffix) return NULL;
	n = lstrlenW(path);
	m = lstrlenW(suffix);
	out = (wchar_t *)dn_alloc((size_t)(n + m + 1) * sizeof(wchar_t));
	if (!out) return NULL;
	memcpy(out, path, (size_t)n * sizeof(wchar_t));
	memcpy(out + n, suffix, (size_t)(m + 1) * sizeof(wchar_t));
	return out;
}

/* 原子写: 先写 <path>.tmp 再 MoveFileEx 覆盖, 中途失败不留半截文件. */
int dn_write_utf8(const wchar_t *path, const char *text, int len)
{
	HANDLE h;
	DWORD wrote = 0;
	wchar_t *tmp;
	int ok = 0;
	if (!path || !text || len < 0) return 0;
	tmp = dn_path_suffix(path, L".tmp");
	if (!tmp) return 0;
	h = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
		FILE_ATTRIBUTE_NORMAL, NULL);
	if (h != INVALID_HANDLE_VALUE) {
		if (!len || (WriteFile(h, text, (DWORD)len, &wrote, NULL) &&
		    (int)wrote == len))
			ok = 1;
		CloseHandle(h);
	}
	if (ok && !MoveFileExW(tmp, path,
	    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) ok = 0;
	if (!ok) DeleteFileW(tmp);
	dn_free(tmp);
	return ok;
}

static char *dn_path_utf8(const wchar_t *path)
{
	int n;
	char *out;
	if (!path) return NULL;
	n = WideCharToMultiByte(CP_UTF8, 0, path, -1, NULL, 0, NULL, NULL);
	if (n <= 0) return NULL;
	out = (char *)dn_alloc((size_t)n);
	if (!out) return NULL;
	WideCharToMultiByte(CP_UTF8, 0, path, -1, out, n, NULL, NULL);
	return out;
}

int UiDesign_LoadFile(UiFormDoc *doc, const wchar_t *path)
{
	char *text;
	int len = 0, ok;
	if (!doc || !path) return 0;
	text = dn_read_utf8(path, &len);
	if (!text) return 0;
	ok = UiDesign_FromJson(doc, text);
	dn_free(text);
	if (ok) {
		char *path8 = dn_path_utf8(path);
		if (!path8) return 0;
		dn_free(doc->path);
		doc->path = path8;
		doc->dirty = 0;
	}
	return ok;
}

int UiDesign_SaveFile(UiFormDoc *doc, const wchar_t *path)
{
	char *text;
	int len, ok;
	if (!doc || !path) return 0;
	text = UiDesign_ToJson(doc);
	if (!text) return 0;
	len = (int)strlen(text);
	{
		/* 滚动备份: 覆盖前把上一版留成 <path>.bak (源不存在则保留旧 .bak). */
		wchar_t *bak = dn_path_suffix(path, L".bak");
		if (bak) {
			CopyFileW(path, bak, FALSE);
			dn_free(bak);
		}
	}
	ok = dn_write_utf8(path, text, len);
	dn_free(text);
	if (ok) {
		char *path8 = dn_path_utf8(path);
		if (!path8) return 0;
		dn_free(doc->path);
		doc->path = path8;
		doc->dirty = 0;
	}
	return ok;
}
