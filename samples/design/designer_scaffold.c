/*
 * designer_scaffold.c - 由 .cui 生成可编译的应用工程骨架
 *
 * 属于设计器应用层 (模板/工程文件), 不进入 ui_design 运行时.
 *
 * 产物所有权:
 *   app.c/app.h、build.mk、build.cmd、README.md、.gitignore、res/*
 *   只在缺失时写入 (保留用户修改);
 *   生成组 .ui.c/.h 由 UiDesign_GenerateAll 每次覆盖;
 *   cui/ 自包含源按 mtime 同步; 本地图片资源拷入 res/ 并改写路径.
 */
#include "design/designer_internal.h"

void *memcpy(void *d, const void *s, size_t n);
int vsnprintf(char *buf, size_t cap, const char *fmt, va_list ap);

/* ── 本模块私有分配器/动态字符串 (0CRT) ───────────────────────────── */

static void *sc_alloc(size_t n)
{
	return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n);
}

static void *sc_realloc(void *p, size_t n)
{
	if (p) return HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, p, n);
	return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n);
}

static void sc_free(void *p)
{
	if (p) HeapFree(GetProcessHeap(), 0, p);
}

static char *sc_strdup(const char *s)
{
	size_t n;
	char *p;
	if (!s) s = "";
	n = strlen(s) + 1;
	p = (char *)sc_alloc(n);
	if (p) memcpy(p, s, n);
	return p;
}

typedef struct ScStr {
	char *p;
	int n, cap;
	int failed;
} ScStr;

static void ss_init(ScStr *s)
{
	ZeroMemory(s, sizeof(*s));
}

static void ss_free(ScStr *s)
{
	sc_free(s->p);
	ZeroMemory(s, sizeof(*s));
}

static int ss_reserve(ScStr *s, int need)
{
	int nc;
	char *np;
	if (s->failed) return 0;
	if (need <= s->cap) return 1;
	nc = s->cap > 0 ? s->cap : 512;
	while (nc < need) {
		if (nc > 0x3FFFFFFF) { s->failed = 1; return 0; }
		nc *= 2;
	}
	np = (char *)sc_realloc(s->p, (size_t)nc);
	if (!np) { s->failed = 1; return 0; }
	s->p = np;
	s->cap = nc;
	return 1;
}

static void ss_add(ScStr *s, const char *text)
{
	int n;
	if (!s || !text || s->failed) return;
	n = (int)strlen(text);
	if (!ss_reserve(s, s->n + n + 1)) return;
	memcpy(s->p + s->n, text, (size_t)n);
	s->n += n;
	s->p[s->n] = 0;
}

static void ss_addf(ScStr *s, const char *fmt, ...)
{
	char b[256], *text = b;
	va_list ap;
	size_t cap = sizeof(b);
	int n;
	if (!s || !fmt || s->failed) return;
	for (;;) {
		va_start(ap, fmt);
		n = vsnprintf(text, cap, fmt, ap);
		va_end(ap);
		if (n < 0) { s->failed = 1; break; }
		if ((size_t)n < cap - 1) break;
		if (cap > 0x3FFFFFFF) { s->failed = 1; break; }
		{
			char *next = (char *)sc_alloc(cap * 2);
			if (!next) { s->failed = 1; break; }
			if (text != b) sc_free(text);
			text = next;
			cap *= 2;
		}
	}
	if (!s->failed) {
		if (!ss_reserve(s, s->n + n + 1)) n = -1;
		else {
			memcpy(s->p + s->n, text, (size_t)n);
			s->n += n;
			s->p[s->n] = 0;
		}
	}
	if (text != b) sc_free(text);
}

typedef struct ScafSrc {
	const char *dir;   /* src 下的子目录, "" = src */
	const char *name;  /* 不含扩展名 */
} ScafSrc;

/* 纯 UI: 与主工程 CORE_OBJS 的 UI 部分对齐 (不含 net/md/webview/theme_edit). */
static const ScafSrc kUiSources[] = {
	{ "lib", "crtstub" }, { "", "edit" }, { "lib", "heap" },
	{ "", "log" }, { "lib", "mem_avx2" },
	{ "gfx", "gfx_d2d" },
	{ "svg", "svg_doc" }, { "ui", "ui_svg_edit" },
	{ "ui", "ui_anim" }, { "ui", "ui_app" }, { "ui", "ui_button_group" },
	{ "ui", "ui_color_select" }, { "ui", "ui_code_edit" },
	{ "ui", "ui_context" },
	{ "ui", "ui_controls" }, { "ui", "ui_datetime" },
	{ "ui", "ui_datepicker" }, { "ui", "ui_dialog" }, { "ui", "ui_feecard" },
	{ "ui", "ui_frame" }, { "ui", "ui_fx" }, { "ui", "ui_grid" },
	{ "ui", "ui_icon" }, { "ui", "ui_image" }, { "ui", "ui_ime" },
	{ "ui", "ui_input" }, { "ui", "ui_layout" }, { "ui", "ui_loading" },
	{ "ui", "ui_menu" }, { "ui", "ui_nav" }, { "ui", "ui_pagination" },
	{ "ui", "ui_paint" }, { "ui", "ui_popup" }, { "ui", "ui_progress" },
	{ "ui", "ui_qrcode" }, { "ui", "ui_ring_progress" },
	{ "ui", "ui_scroll" }, { "ui", "ui_select" }, { "ui", "ui_tab" },
	{ "ui", "ui_textarea" }, { "ui", "ui_theme" }, { "ui", "ui_timer" },
	{ "ui", "ui_toast" }, { "ui", "ui_tooltip" }, { "ui", "ui_widgets" },
	{ "ui\\form", "ui_form_layout" }
};

static const ScafSrc kNetSources[] = {
	{ "net", "net_base" }, { "net", "net_tcp" }, { "net", "net_dns" },
	{ "net", "net_tls" }, { "net", "net_http" }, { "net", "net_ws" },
	{ "net", "net_ws_server" }, { "net", "net_tls_server" },
	{ "net", "ui_net" }
};

/* 重型可选模块: 与主工程 OPT_OBJS/WEBVIEW_OBJS 对齐, 按节点类型按需链接. */
static const ScafSrc kMdSources[] = {
	{ "gfx", "gfx_rich" }, { "gfx", "gfx_math" },
	{ "ui", "ui_md_parse" }, { "ui", "ui_md_highlight" },
	{ "ui", "ui_md" }, { "ui", "md_math" }
};
static const ScafSrc kWebSources[] = { { "ui", "ui_webview" } };

static void scaf_doc_flags(const UiFormDoc *doc, int *hasMd, int *hasWeb)
{
	int i;
	*hasMd = 0;
	*hasWeb = 0;
	for (i = 0; doc && i < doc->nodeCount; i++) {
		if (doc->nodes[i].type == UI_FN_MARKDOWN) *hasMd = 1;
		if (doc->nodes[i].type == UI_FN_WEBVIEW) *hasWeb = 1;
	}
}

/* ── 路径/文本 helper ──────────────────────────────────────────────── */

static wchar_t *scaf_join(const wchar_t *dir, const wchar_t *name)
{
	int dl = dir ? lstrlenW(dir) : 0;
	int nl = name ? lstrlenW(name) : 0;
	int slash = dl > 0 && dir[dl - 1] != L'\\' && dir[dl - 1] != L'/';
	wchar_t *out;
	if (!name || !nl) return NULL;
	out = (wchar_t *)sc_alloc((size_t)(dl + slash + nl + 1) * sizeof(*out));
	if (!out) return NULL;
	if (dl) memcpy(out, dir, (size_t)dl * sizeof(*out));
	if (slash) out[dl++] = L'\\';
	memcpy(out + dl, name, (size_t)(nl + 1) * sizeof(*out));
	return out;
}

static wchar_t *scaf_wide(const char *s)
{
	int n;
	wchar_t *out;
	if (!s) s = "";
	n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
	if (n <= 0) return NULL;
	out = (wchar_t *)sc_alloc((size_t)n * sizeof(*out));
	if (!out) return NULL;
	MultiByteToWideChar(CP_UTF8, 0, s, -1, out, n);
	return out;
}

static char *scaf_utf8(const wchar_t *s)
{
	int n;
	char *out;
	if (!s) s = L"";
	n = WideCharToMultiByte(CP_UTF8, 0, s, -1, NULL, 0, NULL, NULL);
	if (n <= 0) return NULL;
	out = (char *)sc_alloc((size_t)n);
	if (!out) return NULL;
	WideCharToMultiByte(CP_UTF8, 0, s, -1, out, n, NULL, NULL);
	return out;
}

static int scaf_mkdirs(const wchar_t *path)
{
	wchar_t *tmp;
	int i, n;
	if (!path || !path[0]) return 0;
	n = lstrlenW(path);
	tmp = (wchar_t *)sc_alloc((size_t)(n + 1) * sizeof(*tmp));
	if (!tmp) return 0;
	memcpy(tmp, path, (size_t)(n + 1) * sizeof(*tmp));
	for (i = 0; i < n; i++) {
		if (tmp[i] != L'\\' && tmp[i] != L'/') continue;
		if (i == 2 && tmp[1] == L':') continue;   /* 盘符 */
		tmp[i] = 0;
		if (tmp[0]) CreateDirectoryW(tmp, NULL);
		tmp[i] = L'\\';
	}
	if (CreateDirectoryW(tmp, NULL) ||
	    GetLastError() == ERROR_ALREADY_EXISTS) {
		sc_free(tmp);
		return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
	}
	sc_free(tmp);
	return 0;
}

static int scaf_exists(const wchar_t *path)
{
	return path && GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

static wchar_t *scaf_path_suffix(const wchar_t *path, const wchar_t *suffix);

/* 原子写: 先写 <path>.tmp 再 MoveFileEx 覆盖, 失败不留半截文件. */
static int scaf_write_file(const wchar_t *path, const char *text, int len)
{
	HANDLE h;
	DWORD wrote = 0;
	wchar_t *tmp;
	int ok = 0;
	if (!path || !text || len < 0) return 0;
	tmp = scaf_path_suffix(path, L".tmp");
	if (!tmp) return 0;
	h = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
		FILE_ATTRIBUTE_NORMAL, NULL);
	if (h != INVALID_HANDLE_VALUE) {
		if (!len || (WriteFile(h, text, (DWORD)len, &wrote, NULL) &&
			(int)wrote == len)) ok = 1;
		CloseHandle(h);
	}
	if (ok && !MoveFileExW(tmp, path,
		MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) ok = 0;
	if (!ok) DeleteFileW(tmp);
	sc_free(tmp);
	return ok;
}

static int scaf_put(ScStr *s, const wchar_t *path, int overwrite,
	int *wrote, int *skipped)
{
	if (scaf_exists(path)) {
		if (!overwrite) {
			(*skipped)++;
			return 1;
		}
	}
	if (!scaf_write_file(path, s->p ? s->p : "", s->n)) return 0;
	(*wrote)++;
	return 1;
}

static int scaf_copy(const wchar_t *src, const wchar_t *dst,
	int *wrote, int *skipped)
{
	if (scaf_exists(dst)) {
		(*skipped)++;
		return 1;
	}
	if (!CopyFileW(src, dst, TRUE)) return 0;
	(*wrote)++;
	return 1;
}

/* ── 自包含: 把 CUI 源/头拷入工程 cui/, 按 mtime 同步 ─────────────── */

static int scaf_sync_file(const wchar_t *src, const wchar_t *dst,
	int *wrote, int *skipped)
{
	HANDLE hs, hd;
	FILETIME ts, td;
	int copy = 1;
	hs = CreateFileW(src, GENERIC_READ, FILE_SHARE_READ, NULL,
		OPEN_EXISTING, 0, NULL);
	if (hs == INVALID_HANDLE_VALUE) return 0;
	GetFileTime(hs, NULL, NULL, &ts);
	CloseHandle(hs);
	hd = CreateFileW(dst, GENERIC_READ, FILE_SHARE_READ, NULL,
		OPEN_EXISTING, 0, NULL);
	if (hd != INVALID_HANDLE_VALUE) {
		GetFileTime(hd, NULL, NULL, &td);
		CloseHandle(hd);
		if (CompareFileTime(&td, &ts) >= 0) copy = 0;
	}
	if (!copy) { (*skipped)++; return 1; }
	if (!CopyFileW(src, dst, FALSE)) return 0;
	(*wrote)++;
	return 1;
}

static int scaf_is_header(const wchar_t *name)
{
	int n = lstrlenW(name);
	return (n > 2 && lstrcmpiW(name + n - 2, L".h") == 0) ||
		(n > 4 && lstrcmpiW(name + n - 4, L".hpp") == 0);
}

static int scaf_vendor_headers(const wchar_t *src, const wchar_t *dst,
	int *wrote, int *skipped)
{
	WIN32_FIND_DATAW fd;
	HANDLE h;
	wchar_t *pat = scaf_join(src, L"*");
	int ok = 1;
	if (!pat) return 0;
	h = FindFirstFileW(pat, &fd);
	sc_free(pat);
	if (h == INVALID_HANDLE_VALUE) return 0;
	do {
		wchar_t *s, *d;
		if (fd.cFileName[0] == L'.') continue;
		if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY &&
			lstrcmpiW(fd.cFileName, L"design") == 0) continue;
		s = scaf_join(src, fd.cFileName);
		d = scaf_join(dst, fd.cFileName);
		if (!s || !d) ok = 0;
		else if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
			if (!scaf_mkdirs(d)) ok = 0;
			else if (!scaf_vendor_headers(s, d, wrote, skipped)) ok = 0;
		} else if (scaf_is_header(fd.cFileName) &&
			lstrcmpiW(fd.cFileName, L"ui_design.h") != 0) {
			if (!scaf_sync_file(s, d, wrote, skipped)) ok = 0;
		}
		sc_free(s); sc_free(d);
	} while (FindNextFileW(h, &fd));
	FindClose(h);
	return ok;
}

static int scaf_remove_tree(const wchar_t *dir)
{
	WIN32_FIND_DATAW fd;
	HANDLE h;
	wchar_t *pat = scaf_join(dir, L"*");
	int ok = 1;
	if (!pat) return 0;
	h = FindFirstFileW(pat, &fd);
	sc_free(pat);
	if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;
	do {
		wchar_t *path;
		if (fd.cFileName[0] == L'.') continue;
		path = scaf_join(dir, fd.cFileName);
		if (!path) ok = 0;
		else if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
			if (!scaf_remove_tree(path)) ok = 0;
		} else if (!DeleteFileW(path)) ok = 0;
		sc_free(path);
	} while (FindNextFileW(h, &fd));
	FindClose(h);
	if (!RemoveDirectoryW(dir) && GetLastError() != ERROR_FILE_NOT_FOUND) ok = 0;
	return ok;
}

static int scaf_vendor_src(const wchar_t *srcRoot, const wchar_t *dstRoot,
	const ScafSrc *s, int *wrote, int *skipped)
{
	ScStr rel;
	wchar_t *wrel, *src, *dst, *parent;
	int i, n, ok;
	ss_init(&rel);
	if (s->dir[0]) { ss_add(&rel, s->dir); ss_add(&rel, "\\"); }
	ss_add(&rel, s->name);
	ss_add(&rel, strcmp(s->name, "gfx_d2d") == 0 ||
		strcmp(s->name, "gfx_rich") == 0 ||
		strcmp(s->name, "gfx_math") == 0 ? ".cpp" : ".c");
	wrel = scaf_wide(rel.p ? rel.p : "");
	ss_free(&rel);
	if (!wrel) return 0;
	src = scaf_join(srcRoot, wrel);
	dst = scaf_join(dstRoot, wrel);
	sc_free(wrel);
	if (!src || !dst) { sc_free(src); sc_free(dst); return 0; }
	parent = sc_alloc(((size_t)lstrlenW(dst) + 1) * sizeof(*parent));
	ok = 0;
	if (parent) {
		lstrcpyW(parent, dst);
		n = lstrlenW(parent);
		while (n > 0 && parent[n - 1] != L'\\' && parent[n - 1] != L'/') n--;
		if (n > 0) parent[n - 1] = 0;
		ok = scaf_mkdirs(parent) && scaf_sync_file(src, dst, wrote, skipped);
		sc_free(parent);
	}
	sc_free(src); sc_free(dst);
	return ok;
}

static int scaf_vendor_cui(const wchar_t *dir, const wchar_t *cuiRoot,
	int hasMd, int hasWeb, int *wrote, int *skipped)
{
	wchar_t *srcRoot = scaf_join(cuiRoot, L"src");
	wchar_t *dstRoot = scaf_join(dir, L"cui\\src");
	int ok = 1, i;
	if (!srcRoot || !dstRoot || !scaf_mkdirs(dstRoot)) ok = 0;
	if (ok) {
		wchar_t *oldDesign = scaf_join(dstRoot, L"ui\\design");
		wchar_t *oldHeader = scaf_join(dstRoot, L"ui\\ui_design.h");
		if (!oldDesign || !oldHeader) ok = 0;
		else {
			scaf_remove_tree(oldDesign);
			DeleteFileW(oldHeader);
		}
		sc_free(oldDesign);
		sc_free(oldHeader);
	}
	if (ok) ok = scaf_vendor_headers(srcRoot, dstRoot, wrote, skipped);
	for (i = 0; ok && i < (int)(sizeof(kUiSources) / sizeof(kUiSources[0])); i++)
		ok = scaf_vendor_src(srcRoot, dstRoot, &kUiSources[i], wrote, skipped);
	/* 纯 UI 也链接 net 层 (ui_image 依赖 UiNet), 与 build.mk 的 CUI_OBJS 对齐. */
	for (i = 0; ok && i < (int)(sizeof(kNetSources) / sizeof(kNetSources[0])); i++)
		ok = scaf_vendor_src(srcRoot, dstRoot, &kNetSources[i], wrote, skipped);
	/* 编译式直链: Markdown 与 WebView2 各自按需, 不再共用 heavy 接线 obj. */
	if (hasMd) {
		for (i = 0; ok && i < (int)(sizeof(kMdSources) / sizeof(kMdSources[0])); i++)
			ok = scaf_vendor_src(srcRoot, dstRoot, &kMdSources[i], wrote, skipped);
	}
	if (hasWeb) {
		for (i = 0; ok && i < (int)(sizeof(kWebSources) / sizeof(kWebSources[0])); i++)
			ok = scaf_vendor_src(srcRoot, dstRoot, &kWebSources[i], wrote, skipped);
	}
	if (ok) {
		wchar_t *s = scaf_join(srcRoot, L"gfx\\grain.hlsl");
		wchar_t *d = scaf_join(dstRoot, L"gfx\\grain.hlsl");
		if (!s || !d || !scaf_sync_file(s, d, wrote, skipped)) ok = 0;
		sc_free(s); sc_free(d);
	}
	if (ok && hasWeb) {
		/* ui_webview.c 需要 SDK 头; DLL 仅 WebView 节点需要. */
		wchar_t *tp = scaf_join(cuiRoot, L"third_party\\webview2");
		wchar_t *td = scaf_join(dir, L"cui\\third_party\\webview2");
		wchar_t *inc = td ? scaf_join(td, L"include") : NULL;
		wchar_t *x64 = td ? scaf_join(td, L"x64") : NULL;
		wchar_t *s, *d;
		if (!tp || !td || !inc || !scaf_mkdirs(inc)) ok = 0;
		if (ok) {
			s = scaf_join(tp, L"include\\WebView2.h");
			d = scaf_join(inc, L"WebView2.h");
			if (!s || !d || !scaf_sync_file(s, d, wrote, skipped)) ok = 0;
			sc_free(s); sc_free(d);
		}
		if (ok) {
			if (!x64 || !scaf_mkdirs(x64)) ok = 0;
			if (ok) {
				s = scaf_join(tp, L"x64\\WebView2Loader.dll");
				d = scaf_join(x64, L"WebView2Loader.dll");
				if (!s || !d || !scaf_sync_file(s, d, wrote, skipped)) ok = 0;
				sc_free(s); sc_free(d);
			}
		}
		sc_free(tp); sc_free(td); sc_free(inc); sc_free(x64);
	}
	sc_free(srcRoot); sc_free(dstRoot);
	return ok;
}

/* ── 资源重定位: Image src / QR logoSrc 本地文件拷入 res/ ─────────── */

static const char *scaf_node_res_path(const UiFormNode *n)
{
	if (n->type == UI_FN_IMAGE) return n->src;
	if (n->type == UI_FN_QRCODE) return n->logoSrc;
	return NULL;
}

static int scaf_res_local(const char *path)
{
	return path && path[0] && !strstr(path, "://");
}

static int scaf_has_local_res(const UiFormDoc *doc)
{
	int i;
	for (i = 0; i < doc->nodeCount; i++)
		if (scaf_res_local(scaf_node_res_path(&doc->nodes[i]))) return 1;
	return 0;
}

/* 在克隆文档上把本地路径改写为 ../res/<basename> (相对 exe 目录, exe 在 bin/). */
static int scaf_relocate_res(UiFormDoc *doc, const wchar_t *dir,
	const wchar_t *resDir, int *wrote, int *skipped)
{
	int i, moved = 0;
	for (i = 0; i < doc->nodeCount; i++) {
		UiFormNode *n = &doc->nodes[i];
		const char *path = scaf_node_res_path(n);
		wchar_t *w, *src = NULL, *base, *dst;
		char *u8, rel[700];
		int k;
		if (!scaf_res_local(path)) continue;
		w = scaf_wide(path);
		if (!w) continue;
		if (w[0] && w[1] == L':') { src = w; w = NULL; }
		else src = scaf_join(dir, w);
		if (!src) { sc_free(w); continue; }
		base = src + lstrlenW(src);
		while (base > src && base[-1] != L'\\' && base[-1] != L'/') base--;
		dst = scaf_join(resDir, base);
		if (src && dst && scaf_exists(src) &&
		    scaf_copy(src, dst, wrote, skipped)) {
			u8 = scaf_utf8(base);
			if (u8) {
				snprintf(rel, sizeof(rel), "../res/%s", u8);
				if (n->type == UI_FN_IMAGE)
					k = UiDesign_SetString(&n->src, rel);
				else
					k = UiDesign_SetString(&n->logoSrc, rel);
				if (k) moved++;
				sc_free(u8);
			}
		}
		sc_free(w); sc_free(src); sc_free(dst);
	}
	return moved;
}

/* 不走 ss_addf: 0CRT 的 vsnprintf 对 %X 不可靠, 手写十六进制. */
static void scaf_add_u4(ScStr *s, unsigned int v)
{
	static const char kHex[] = "0123456789ABCDEF";
	char b[7];
	b[0] = '\\'; b[1] = 'u';
	b[2] = kHex[(v >> 12) & 0xFu];
	b[3] = kHex[(v >> 8) & 0xFu];
	b[4] = kHex[(v >> 4) & 0xFu];
	b[5] = kHex[v & 0xFu];
	b[6] = 0;
	ss_add(s, b);
}

/* 源文件是 UTF-8, 宽字符串必须按 UTF-16 编码写 \uXXXX; 直接塞 UTF-8 字节
 * 会被 MSVC 当成 ANSI 源码吞掉, 标题变乱码. */
static void scaf_add_wliteral(ScStr *s, const char *utf8)
{
	int i = 0;
	ss_add(s, "L\"");
	while (utf8 && utf8[i]) {
		unsigned char c = (unsigned char)utf8[i];
		unsigned int cp;
		int n, k;
		if (c < 0x80) {
			cp = c;
			n = 1;
		} else if ((c & 0xE0) == 0xC0) {
			cp = c & 0x1Fu;
			n = 2;
		} else if ((c & 0xF0) == 0xE0) {
			cp = c & 0x0Fu;
			n = 3;
		} else if ((c & 0xF8) == 0xF0) {
			cp = c & 0x07u;
			n = 4;
		} else {
			i++;
			continue;
		}
		if (n > 1) {
			for (k = 1; k < n && utf8[i + k]; k++) {
				unsigned char cc = (unsigned char)utf8[i + k];
				if ((cc & 0xC0) != 0x80) break;
				cp = (cp << 6) | (cc & 0x3Fu);
			}
			if (k != n) {
				i++;
				continue;
			}
		}
		i += n;
		if (cp < 0x80) {
			char one[2];
			if (cp == '"' || cp == '\\') {
				ss_add(s, "\\");
				one[0] = (char)cp;
				one[1] = 0;
				ss_add(s, one);
			} else if (cp < 32) {
				ss_add(s, " ");
			} else {
				one[0] = (char)cp;
				one[1] = 0;
				ss_add(s, one);
			}
		} else if (cp < 0x10000u) {
			scaf_add_u4(s, cp);
		} else {
			unsigned int v = cp - 0x10000u;
			scaf_add_u4(s, 0xD800u + (v >> 10));
			scaf_add_u4(s, 0xDC00u + (v & 0x3FFu));
		}
	}
	ss_add(s, "\"");
}

static char *scaf_sym_alloc(const char *id)
{
	char tmp[256];
	UiDesign_Symbol(id, tmp, (int)sizeof(tmp));
	return sc_strdup(tmp);
}

static char *scaf_name_alloc(const char *s, const char *fallback)
{
	ScStr n;
	int i, last = 0;
	char first;
	ss_init(&n);
	if (!s) s = "";
	for (i = 0; s[i]; i++) {
		unsigned char c = (unsigned char)s[i];
		if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
		    (c >= '0' && c <= '9')) {
			char one[2];
			one[0] = (char)c;
			one[1] = 0;
			ss_add(&n, one);
			last = 0;
		} else if (!last) {
			ss_add(&n, "_");
			last = 1;
		}
	}
	while (n.n > 0 && n.p[n.n - 1] == '_') n.p[--n.n] = 0;
	if (n.n == 0) ss_add(&n, fallback ? fallback : "app");
	first = n.p[0];
	if (first >= '0' && first <= '9') {
		ScStr p;
		ss_init(&p);
		ss_add(&p, "App_");
		ss_add(&p, n.p ? n.p : "");
		ss_free(&n);
		return p.p;
	}
	return n.p;
}

/* 工程名 → 生成 exe 名 (与脚手架一致: 非字母数字压成下划线). */
int d_scaffold_exe_name(const char *name, char *out, int cap)
{
	char *n;
	int ok;
	if (!out || cap <= 0) return 0;
	out[0] = 0;
	n = scaf_name_alloc(name, "app");
	if (!n) return 0;
	ok = (int)strlen(n) + 1 <= cap;
	if (ok) snprintf(out, cap, "%s", n);
	sc_free(n);
	return ok;
}

/* 事件 action → C 标识符 (不以数字开头加前缀, 这里直接加 on_, 开头顶多出 on_1). */
static char *scaf_ident_alloc(const char *s)
{
	ScStr n;
	int i, last = 0;
	ss_init(&n);
	if (!s) s = "";
	for (i = 0; s[i]; i++) {
		unsigned char c = (unsigned char)s[i];
		if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
		    (c >= '0' && c <= '9')) {
			char one[2];
			one[0] = (char)c;
			one[1] = 0;
			ss_add(&n, one);
			last = 0;
		} else if (!last) {
			ss_add(&n, "_");
			last = 1;
		}
	}
	while (n.n > 0 && n.p[n.n - 1] == '_') n.p[--n.n] = 0;
	if (n.n == 0) ss_add(&n, "action");
	return n.p;
}

int d_scaffold_event_fn(const char *action, char *out, int cap)
{
	char *id;
	int n;
	if (!out || cap <= 0) return 0;
	id = scaf_ident_alloc(action);
	if (!id) return 0;
	n = (int)strlen(id) + 3;
	if (n + 1 > cap) {
		sc_free(id);
		return 0;
	}
	snprintf(out, (size_t)cap, "on_%s", id);
	sc_free(id);
	return 1;
}

static void scaf_add_cstr(ScStr *c, const char *s)
{
	ss_add(c, "\"");
	for (; s && *s; s++) {
		unsigned char ch = (unsigned char)*s;
		if (ch == '\\' || ch == '"') { char e[3]; e[0] = '\\'; e[1] = (char)ch; e[2] = 0; ss_add(c, e); }
		else if (ch == '\n') ss_add(c, "\\n");
		else if (ch == '\r') ss_add(c, "\\r");
		else if (ch == '\t') ss_add(c, "\\t");
		else { char one[2]; one[0] = (char)ch; one[1] = 0; ss_add(c, one); }
	}
	ss_add(c, "\"");
}

typedef struct ScafEv {
	char *id;
} ScafEv;

/* 收集 onClick/onChange/RadioGroup onChange, 按归一化后的标识符去重
 * (同名 action 共用一个处理函数, 绑定行按节点分别生成). */
static ScafEv *scaf_collect_events(const UiFormDoc *doc, int *outCount)
{
	ScafEv *list;
	int cap = doc->nodeCount + doc->radioGroupCount, n = 0, i;
	*outCount = 0;
	if (cap <= 0) return NULL;
	list = (ScafEv *)sc_alloc((size_t)cap * sizeof(*list));
	if (!list) return NULL;
	for (i = 0; i < doc->nodeCount; i++) {
		const char *acts[2];
		int k;
		acts[0] = doc->nodes[i].onClick;
		acts[1] = doc->nodes[i].onChange;
		for (k = 0; k < 2; k++) {
			char *id;
			int j, dup = 0;
			if (!acts[k] || !acts[k][0]) continue;
			id = scaf_ident_alloc(acts[k]);
			if (!id) continue;
			for (j = 0; j < n; j++)
				if (strcmp(list[j].id, id) == 0) dup = 1;
			if (dup) {
				sc_free(id);
				continue;
			}
			list[n].id = id;
			n++;
		}
	}
	for (i = 0; i < doc->radioGroupCount; i++) {
		const char *act = doc->radioGroups[i].onChange;
		char *id;
		int j, dup = 0;
		if (!act || !act[0]) continue;
		id = scaf_ident_alloc(act);
		if (!id) continue;
		for (j = 0; j < n; j++)
			if (strcmp(list[j].id, id) == 0) dup = 1;
		if (dup) {
			sc_free(id);
			continue;
		}
		list[n].id = id;
		n++;
	}
	*outCount = n;
	return list;
}

static void scaf_free_events(ScafEv *list, int n)
{
	int i;
	if (!list) return;
	for (i = 0; i < n; i++)
		sc_free(list[i].id);
	sc_free(list);
}

/* ── 旧 app.c 迁移: 去掉 on_event/SetEventFn 文本分发 ───────────────── */

static char *scaf_read_all(const wchar_t *path)
{
	HANDLE h;
	LARGE_INTEGER sz;
	DWORD got = 0;
	char *buf;
	h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
		NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (h == INVALID_HANDLE_VALUE) return NULL;
	if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0 || sz.QuadPart > 0x4000000) {
		CloseHandle(h);
		return NULL;
	}
	buf = (char *)sc_alloc((size_t)sz.QuadPart + 1);
	if (!buf) { CloseHandle(h); return NULL; }
	if (sz.QuadPart && !ReadFile(h, buf, (DWORD)sz.QuadPart, &got, NULL)) {
		CloseHandle(h);
		sc_free(buf);
		return NULL;
	}
	CloseHandle(h);
	buf[got] = 0;
	return buf;
}

static int scaf_line_len(const char *s)
{
	const char *p = s;
	while (*p && *p != '\n') p++;
	return (int)(p - s) + (*p == '\n');
}

static void scaf_append_n(ScStr *s, const char *p, int n)
{
	if (s->failed || n <= 0) return;
	if (!ss_reserve(s, s->n + n + 1)) return;
	memcpy(s->p + s->n, p, (size_t)n);
	s->n += n;
	s->p[s->n] = 0;
}

static int scaf_contains(const char *p, int n, const char *sub)
{
	int m = (int)strlen(sub), i;
	if (m <= 0) return 1;
	for (i = 0; i + m <= n; i++)
		if (memcmp(p + i, sub, (size_t)m) == 0) return 1;
	return 0;
}

static int scaf_starts_kw(const char *p, int n, const char *kw)
{
	int m = (int)strlen(kw), i = 0;
	while (i < n && (p[i] == ' ' || p[i] == '\t')) i++;
	return n - i >= m && memcmp(p + i, kw, (size_t)m) == 0;
}

static int scaf_line_is(const char *p, int n, char ch)
{
	int i = 0;
	while (i < n && (p[i] == ' ' || p[i] == '\t')) i++;
	if (i >= n || p[i] != ch) return 0;
	i++;
	while (i < n && (p[i] == ' ' || p[i] == '\t' || p[i] == '\r' ||
		p[i] == '\n')) i++;
	return i == n;
}

static int scaf_line_blank(const char *p, int n)
{
	int i = 0;
	while (i < n && (p[i] == ' ' || p[i] == '\t' || p[i] == '\r' ||
		p[i] == '\n')) i++;
	return i == n;
}

static void scaf_add_rewritten_sig(ScStr *out, const char *p, int n)
{
	static const char kOld[] = "(App *a, const char *nodeId)";
	static const char kNew[] = "(void *user, const char *nodeId)";
	int m = (int)strlen(kOld), i = 0, done = 0;
	while (i < n) {
		if (!done && i + m <= n && memcmp(p + i, kOld, (size_t)m) == 0) {
			ss_add(out, kNew);
			i += m;
			done = 1;
		} else {
			char one[2];
			one[0] = p[i]; one[1] = 0;
			ss_add(out, one);
			i++;
		}
	}
	if (!done) scaf_append_n(out, p, n);
}

static wchar_t *scaf_path_suffix(const wchar_t *path, const wchar_t *suffix)
{
	int n = lstrlenW(path), m = lstrlenW(suffix);
	wchar_t *p = (wchar_t *)sc_alloc((size_t)(n + m + 1) * sizeof(wchar_t));
	if (!p) return NULL;
	memcpy(p, path, (size_t)n * sizeof(wchar_t));
	memcpy(p + n, suffix, (size_t)(m + 1) * sizeof(wchar_t));
	return p;
}

static void scaf_backup_file(const wchar_t *path, const char *data)
{
	wchar_t *bak = scaf_path_suffix(path, L".legacy.bak");
	if (bak && data && !scaf_exists(bak))
		scaf_write_file(bak, data, (int)strlen(data));
	sc_free(bak);
}

/* 返回: 1=已迁移 0=无需迁移 -1=读写失败.
 * 迁移保留处理函数体, 只改签名/删除 on_event 与 SetEventFn, 补齐事件调用. */
/* app.c 的窗口标题由旧模板直接写入 UTF-8 字节, 宽字面量会变乱码.
 * 仅当字面量内出现非 ASCII 原字节时修复, 不覆盖用户自定义的 ASCII 标题. */
static int scaf_title_literal_raw(const char *line, int n)
{
	const char *p = strstr(line, "UiApp_Run(L\"");
	if (!p || p >= line + n) return 0;
	p += 12;
	while (p < line + n && *p && *p != '"') {
		if ((unsigned char)*p >= 0x80) return 1;
		p++;
	}
	return 0;
}

static const char *scaf_main_host_title(const UiFormDoc *doc)
{
	int i;
	for (i = 0; doc && i < doc->hostCount; i++) {
		const UiFormHost *h = &doc->hosts[i];
		if (h->kind != UI_FH_WINDOW || h->view < 0) continue;
		if (h->title && h->title[0]) return h->title;
		if (h->name && h->name[0]) return h->name;
		return h->id;
	}
	return NULL;
}

static void scaf_add_title_line(ScStr *out, const char *line, int n,
	const char *title)
{
	const char *p = strstr(line, "UiApp_Run(L\"");
	const char *end;
	int head;
	if (!p || p >= line + n || !title || !title[0]) {
		scaf_append_n(out, line, n);
		return;
	}
	head = (int)(p - line) + 10;
	end = p + 12;
	while (end < line + n && *end && *end != '"') end++;
	if (end >= line + n) {
		scaf_append_n(out, line, n);
		return;
	}
	scaf_append_n(out, line, head);
	scaf_add_wliteral(out, title);
	scaf_append_n(out, end + 1, (int)((line + n) - (end + 1)));
}

static int scaf_migrate_app_c(const wchar_t *path, const UiFormDoc *doc)
{
	char *src, *cur;
	ScStr out;
	const char *title = scaf_main_host_title(doc);
	int changed = 0, skipEvent = 0, skipBlank = 0, awaitBrace = 0;
	int legacy, fixTitle = 0;
	if (!path) return -1;
	src = scaf_read_all(path);
	if (!src) return -1;
	legacy = strstr(src, "UiDesignInstance_SetEventFn") != NULL ||
		strstr(src, "static void on_event(") != NULL ||
		strstr(src, "strcmp(action, ") != NULL;
	if (title) {
		for (cur = src; *cur; ) {
			int n = scaf_line_len(cur);
			if (scaf_title_literal_raw(cur, n)) { fixTitle = 1; break; }
			cur += n;
		}
	}
	if (!legacy && !fixTitle) {
		sc_free(src);
		return 0;
	}
	ss_init(&out);
	cur = src;
	while (*cur) {
		int n = scaf_line_len(cur);
		const char *line = cur;
		cur += n;
		if (skipBlank) {
			skipBlank = 0;
			if (scaf_line_blank(line, n)) continue;
		}
		if (skipEvent) {
			if (scaf_line_is(line, n, '}')) {
				skipEvent = 0;
				skipBlank = 1;
			}
			continue;
		}
		if (title && scaf_title_literal_raw(line, n)) {
			scaf_add_title_line(&out, line, n, title);
			changed = 1;
			continue;
		}
		if (!legacy) {
			scaf_append_n(&out, line, n);
			continue;
		}
		if (scaf_starts_kw(line, n, "static void on_event(")) {
			skipEvent = 1;
			changed = 1;
			continue;
		}
		if (scaf_contains(line, n, "UiDesignInstance_SetEventFn(")) {
			changed = 1;
			continue;
		}
		if (awaitBrace) {
			scaf_append_n(&out, line, n);
			if (scaf_contains(line, n, "{")) {
				ss_add(&out, "\tApp *a = (App *)user;\n");
				awaitBrace = 0;
			}
			continue;
		}
		if (scaf_starts_kw(line, n, "static void ") &&
		    scaf_contains(line, n, "(App *a, const char *nodeId)")) {
			scaf_add_rewritten_sig(&out, line, n);
			awaitBrace = 1;
			changed = 1;
			continue;
		}
		scaf_append_n(&out, line, n);
	}
	if (!changed || out.failed) {
		ss_free(&out);
		sc_free(src);
		return changed ? -1 : 0;
	}
	{
		scaf_backup_file(path, src);
	}
	if (!scaf_write_file(path, out.p ? out.p : "", out.n)) {
		ss_free(&out);
		sc_free(src);
		return -1;
	}
	ss_free(&out);
	sc_free(src);
	return 1;
}

/* 已有 app.c 补桩: 事件新增后生成的 .ui.h 会声明 on_<id>, 不补就链接失败.
 * 只在文件尾追加缺失的桩, 不动用户已有代码.
 * 返回: 1=已补 0=无需 -1=读写失败. */
static int scaf_patch_app_stubs(const wchar_t *path, ScafEv *evs, int evCount)
{
	char *src;
	ScStr out;
	int i, missing = 0;
	if (!path || !evs || evCount <= 0) return 0;
	src = scaf_read_all(path);
	if (!src) return -1;
	ss_init(&out);
	ss_add(&out, src);
	for (i = 0; i < evCount; i++) {
		ScStr needle;
		ss_init(&needle);
		ss_add(&needle, "void on_");
		ss_add(&needle, evs[i].id);
		ss_add(&needle, "(");
		if (needle.failed) {
			ss_free(&needle);
			ss_free(&out);
			sc_free(src);
			return -1;
		}
		if (strstr(src, needle.p)) {
			ss_free(&needle);
			continue;
		}
		ss_free(&needle);
		if (out.n && out.p[out.n - 1] != '\n') ss_add(&out, "\n");
		ss_add(&out, "void on_");
		ss_add(&out, evs[i].id);
		ss_add(&out, "(void *user, const char *nodeId)\n{\n"
			"\t(void)user; (void)nodeId;\n"
			"\t/* TODO: 实现业务; nodeId 为触发节点或 RadioGroup 的 ID. */\n}\n\n");
		missing++;
	}
	if (!missing || out.failed) {
		int r = out.failed ? -1 : 0;
		ss_free(&out);
		sc_free(src);
		return r;
	}
	if (!scaf_write_file(path, out.p ? out.p : "", out.n)) {
		ss_free(&out);
		sc_free(src);
		return -1;
	}
	ss_free(&out);
	sc_free(src);
	return 1;
}

/* ── 旧 build.mk/build.cmd 迁移: 头文件依赖拆分, 避免改 UI 就全量重编 ── */

static int scaf_legacy_build_files(const wchar_t *mkPath, const wchar_t *cmdPath)
{
	char *mk = mkPath ? scaf_read_all(mkPath) : NULL;
	char *cmd = cmdPath ? scaf_read_all(cmdPath) : NULL;
	int legacy = 0;
	if (mk && strstr(mk, "ui_design_")) legacy = 1;
	if (cmd && strstr(cmd, "CUI Designer")) legacy = 1;
	sc_free(mk);
	sc_free(cmd);
	return legacy;
}

static const char kLegacyAppRule[] =
	"$(OBJ)\\app.obj: app.c app.h $(HEADERS) build.mk";
static const char kNewAppRule[] =
	"$(OBJ)\\app.obj: app.c app.h $(APP_HEADERS) $(HEADERS) build.mk";
static const char kLegacyGenDep[] = " $(HEADERS) build.mk";
static const char kNewGenDep[] = " $(APP_HEADERS) $(HEADERS) build.mk";

static void scaf_add_line_replaced(ScStr *out, const char *p, int n,
	const char *old, const char *neu)
{
	int m = (int)strlen(old), i = 0;
	while (i < n) {
		if (i + m <= n && memcmp(p + i, old, (size_t)m) == 0) {
			ss_add(out, neu);
			i += m;
		} else {
			char one[2];
			one[0] = p[i]; one[1] = 0;
			ss_add(out, one);
			i++;
		}
	}
}

/* 旧 mk: CUI 源也依赖工程头文件, 设计器刷新 .ui.h 会导致全量重编.
 * 只改 app.obj 与 gen_*.obj 规则, 用户自加的规则保持原样. */
static int scaf_migrate_build_mk(const wchar_t *path)
{
	char *src;
	ScStr out;
	const char *cur;
	int changed = 0, sawApp = 0;
	if (!path) return -1;
	src = scaf_read_all(path);
	if (!src) return -1;
	if (!strstr(src, kLegacyAppRule) || strstr(src, kNewAppRule)) {
		sc_free(src);
		return 0;
	}
	ss_init(&out);
	cur = src;
	while (*cur) {
		int n = scaf_line_len(cur);
		const char *line = cur;
		cur += n;
		if (scaf_contains(line, n, kLegacyAppRule)) {
			scaf_add_line_replaced(&out, line, n, kLegacyAppRule, kNewAppRule);
			sawApp = 1;
			changed = 1;
		} else if (scaf_starts_kw(line, n, "$(OBJ)\\gen_") &&
			scaf_contains(line, n, kLegacyGenDep)) {
			scaf_add_line_replaced(&out, line, n, kLegacyGenDep, kNewGenDep);
			changed = 1;
		} else {
			scaf_append_n(&out, line, n);
		}
	}
	if (!sawApp || !changed || out.failed) {
		ss_free(&out);
		sc_free(src);
		return 0;
	}
	scaf_backup_file(path, src);
	if (!scaf_write_file(path, out.p ? out.p : "", out.n)) {
		ss_free(&out);
		sc_free(src);
		return -1;
	}
	ss_free(&out);
	sc_free(src);
	return 1;
}

static const char kLegacyHdrBlock[] =
	"SET \"HDRS=\"\n"
	"FOR /R \"%CUI_ROOT%\\src\" %%H IN (*.h *.hpp) DO SET \"HDRS=!HDRS! %%H\"\n"
	"FOR /R . %%H IN (*.h *.hpp) DO SET \"HDRS=!HDRS! %%H\"\n"
	"> \"build\\headers.mk\" ECHO HEADERS =!HDRS!\n";

static const char kNewHdrBlock[] =
	"SET \"HDRS=\"\n"
	"FOR /R \"%CUI_ROOT%\\src\" %%H IN (*.h *.hpp) DO SET \"HDRS=!HDRS! %%H\"\n"
	"SET \"AHDRS=\"\n"
	"FOR /R . %%H IN (*.h *.hpp) DO SET \"AHDRS=!AHDRS! %%H\"\n"
	"> \"build\\headers.mk\" ECHO HEADERS =!HDRS!\n"
	">> \"build\\headers.mk\" ECHO APP_HEADERS =!AHDRS!\n";

/* 必须在 mk 已改为 APP_HEADERS 方案后调用, 否则 gen_*.obj 会丢 .ui.h 依赖. */
static int scaf_migrate_build_cmd(const wchar_t *path)
{
	char *src;
	const char *hit;
	ScStr out;
	if (!path) return -1;
	src = scaf_read_all(path);
	if (!src) return -1;
	hit = strstr(src, kLegacyHdrBlock);
	if (!hit) {
		sc_free(src);
		return 0;
	}
	ss_init(&out);
	scaf_append_n(&out, src, (int)(hit - src));
	ss_add(&out, kNewHdrBlock);
	ss_add(&out, hit + strlen(kLegacyHdrBlock));
	if (out.failed) {
		ss_free(&out);
		sc_free(src);
		return -1;
	}
	scaf_backup_file(path, src);
	if (!scaf_write_file(path, out.p ? out.p : "", out.n)) {
		ss_free(&out);
		sc_free(src);
		return -1;
	}
	ss_free(&out);
	sc_free(src);
	return 1;
}

static char *scaf_host_prefix(const UiFormDoc *doc, const UiFormHost *hs)
{
	if (hs->group >= 0 && hs->group < doc->groupCount) {
		const UiFormGroup *g = &doc->groups[hs->group];
		return scaf_sym_alloc(g->symbolPrefix[0] ? g->symbolPrefix : g->id);
	}
	return scaf_sym_alloc(hs->id);
}

/* 宿主的生成符号基名: <组前缀>_<宿主符号>. */
static char *scaf_host_base(const UiFormDoc *doc, const UiFormHost *hs)
{
	char *prefix = scaf_host_prefix(doc, hs);
	char *sym = scaf_sym_alloc(hs->id);
	ScStr b;
	ss_init(&b);
	if (prefix && sym) {
		ss_add(&b, prefix); ss_add(&b, "_"); ss_add(&b, sym);
	}
	sc_free(prefix); sc_free(sym);
	return b.p;
}

typedef struct ScafDlg {
	char *base;     /* <prefix>_<sym> */
	char *member;   /* dlg_<sym> */
	int view;
} ScafDlg;

static ScafDlg *scaf_collect_dialogs(const UiFormDoc *doc, int *outN)
{
	ScafDlg *list;
	int i, n = 0;
	*outN = 0;
	if (doc->hostCount <= 0) return NULL;
	list = (ScafDlg *)sc_alloc((size_t)doc->hostCount * sizeof(*list));
	if (!list) return NULL;
	for (i = 0; i < doc->hostCount; i++) {
		const UiFormHost *hs = &doc->hosts[i];
		char *sym, *base;
		ScStr m;
		if (hs->kind != UI_FH_DIALOG || hs->view < 0) continue;
		sym = scaf_sym_alloc(hs->id);
		base = scaf_host_base(doc, hs);
		ss_init(&m);
		ss_add(&m, "dlg_"); ss_add(&m, sym ? sym : "dlg");
		sc_free(sym);
		if (!base || !m.p) { sc_free(base); ss_free(&m); continue; }
		list[n].base = base;
		list[n].member = m.p;
		list[n].view = hs->view;
		n++;
	}
	*outN = n;
	return list;
}

static void scaf_free_dialogs(ScafDlg *list, int n)
{
	int i;
	if (!list) return;
	for (i = 0; i < n; i++) { sc_free(list[i].base); sc_free(list[i].member); }
	sc_free(list);
}

/* ── 编译式宿主分发: 按宿主索引直调 <base>_* (无 UiDesignInstance) ── */
typedef struct ScafHost { char *base; int isDlg; } ScafHost;

static ScafHost *scaf_host_list(const UiFormDoc *doc, const int *wins,
	int winN, ScafDlg *dlgs, int dlgN, int *outN)
{
	ScafHost *list;
	int i, n = 0;
	*outN = winN + dlgN;
	list = (ScafHost *)sc_alloc((size_t)(winN + dlgN > 0 ? winN + dlgN : 1) * sizeof(*list));
	if (!list) return NULL;
	for (i = 0; i < winN; i++) {
		list[n].base = scaf_host_base(doc, &doc->hosts[wins[i]]);
		list[n].isDlg = 0; n++;
	}
	for (i = 0; i < dlgN; i++) {
		list[n].base = dlgs[i].base ? sc_strdup(dlgs[i].base) : NULL;
		list[n].isDlg = 1; n++;
	}
	*outN = n;
	return list;
}

static void scaf_free_hosts(ScafHost *list, int n)
{
	int i;
	if (!list) return;
	for (i = 0; i < n; i++) sc_free(list[i].base);
	sc_free(list);
}

/* mode: 0=全部宿主 1=仅窗口 2=仅 Dialog. */
static void scaf_disp(ScStr *c, const char *ret, const char *name,
	const char *proto, const char *call, const char *def,
	const ScafHost *hosts, int n, int mode)
{
	int i;
	ss_addf(c, "static %s host_%s(int h%s%s)\n{\n\tswitch (h) {\n",
		ret, name, proto[0] ? ", " : "", proto);
	for (i = 0; i < n; i++) {
		if (!hosts[i].base) continue;
		if (mode == 1 && hosts[i].isDlg) continue;
		if (mode == 2 && !hosts[i].isDlg) continue;
		if (ret[0] == 'v')
			ss_addf(c, "\tcase %d: %s_%s(%s); break;\n", i,
				hosts[i].base, name, call);
		else
			ss_addf(c, "\tcase %d: return %s_%s(%s);\n", i,
				hosts[i].base, name, call);
	}
	ss_addf(c, "\tdefault: %s\n\t}\n}\n\n", def);
}

static void scaf_add_host_dispatch(ScStr *c, const UiFormDoc *doc,
	const int *wins, int winN, ScafDlg *dlgs, int dlgN)
{
	int n = 0;
	ScafHost *hosts = scaf_host_list(doc, wins, winN, dlgs, dlgN, &n);
	if (!hosts) return;
	scaf_disp(c, "void", "Init", "UiContext *ui, UiPopupManager *pm, UiIme *ime, void *user",
		"ui, pm, ime, user", "(void)h; (void)ui; (void)pm; (void)ime; (void)user;", hosts, n, 0);
	scaf_disp(c, "void", "Draw", "UiRect rc", "rc", "(void)h; (void)rc;", hosts, n, 1);
	scaf_disp(c, "void", "DrawOverlay", "", "", "(void)h;", hosts, n, 0);
	scaf_disp(c, "void", "EndFrame", "", "", "(void)h;", hosts, n, 0);
	scaf_disp(c, "int", "Key", "UINT vk", "vk", "(void)h; (void)vk; return 0;", hosts, n, 0);
	scaf_disp(c, "int", "Char", "wchar_t ch", "ch", "(void)h; (void)ch; return 0;", hosts, n, 0);
	scaf_disp(c, "void", "OnIme", "", "", "(void)h;", hosts, n, 0);
	scaf_disp(c, "void", "MouseDown", "float x, float y", "x, y", "(void)h; (void)x; (void)y;", hosts, n, 0);
	scaf_disp(c, "void", "MouseMove", "float x, float y", "x, y", "(void)h; (void)x; (void)y;", hosts, n, 0);
	scaf_disp(c, "void", "MouseUp", "", "", "(void)h;", hosts, n, 0);
	scaf_disp(c, "int", "Wheel", "float x, float y, float d", "x, y, d", "(void)h; (void)x; (void)y; (void)d; return 0;", hosts, n, 0);
	scaf_disp(c, "void", "Blink", "", "", "(void)h;", hosts, n, 0);
	scaf_disp(c, "int", "Busy", "", "", "(void)h; return 0;", hosts, n, 0);
	scaf_disp(c, "int", "Input", "UINT msg, WPARAM wp, LPARAM lp", "msg, wp, lp", "(void)h; (void)msg; (void)wp; (void)lp; return 0;", hosts, n, 0);
	scaf_disp(c, "void", "Shutdown", "", "", "(void)h;", hosts, n, 0);
	scaf_disp(c, "void", "SetResourceDir", "const wchar_t *dir", "dir", "(void)h; (void)dir;", hosts, n, 0);
	scaf_disp(c, "int", "DialogIsOpen", "", "", "(void)h; return 0;", hosts, n, 2);
	scaf_disp(c, "int", "DialogKey", "UINT vk", "vk", "(void)h; (void)vk; return 0;", hosts, n, 2);
	scaf_disp(c, "int", "DialogOpen", "UiId owner", "owner", "(void)h; (void)owner; return 0;", hosts, n, 2);
	scaf_disp(c, "void", "DialogDraw", "", "", "(void)h;", hosts, n, 2);
	scaf_free_hosts(hosts, n);
}

/* Panel 宿主嵌入示例 (Window/Dialog 已在模板里真实接线). */
static void scaf_host_notes(ScStr *c, const UiFormDoc *doc, int mainIdx)
{
	int i;
	for (i = 0; i < doc->hostCount; i++) {
		const UiFormHost *hs = &doc->hosts[i];
		char *base;
		if (i == mainIdx || hs->view < 0 || hs->kind != UI_FH_PANEL) continue;
		base = scaf_host_base(doc, hs);
		ss_add(c, "/* Panel 宿主 \"");
		ss_add(c, hs->name[0] ? hs->name : hs->id);
		ss_add(c, "\": 嵌入任意容器矩形, 直接调用生成视图:\n");
		if (base) {
			ss_add(c, " *   "); ss_add(c, base);
			ss_add(c, "_Draw(Ui_Rect(x, y, w, h));\n");
		}
		ss_add(c, " */\n\n");
		sc_free(base);
	}
}

/* 本地资源相对 exe 目录解析 (exe 在 bin/, 资源在 ../res). */
static void scaf_add_res_dir_fn(ScStr *c)
{
	ss_add(c, "static void app_set_res_dir(int h)\n{\n"
		"\tWCHAR exe[MAX_PATH];\n"
		"\tDWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH);\n"
		"\tif (n == 0 || n >= MAX_PATH) return;\n"
		"\twhile (n > 0 && exe[n - 1] != L'\\\\' && exe[n - 1] != L'/') n--;\n"
		"\texe[n] = 0;\n"
		"\thost_SetResourceDir(h, exe);\n}\n\n");
}

static void scaf_add_path_slash(ScStr *s, const char *path)
{
	for (; path && *path; path++) {
		char one[2];
		one[0] = (*path == '\\') ? '/' : *path;
		one[1] = 0;
		ss_add(s, one);
	}
}

/* ── 多窗口低层壳 (>1 个挂视图的 Window 宿主; 结构取自 samples/multiwindow.c) ── */

static void scaf_app_multi_c(ScStr *c, const char *header, int kind,
	const ScafEv *ev, int evCount, const UiFormDoc *doc,
	const int *wins, int winN)
{
	int net = (kind == D_SCAFFOLD_UI_NET);
	int dlgN = 0, i;
	ScafDlg *dlgs = scaf_collect_dialogs(doc, &dlgN);
	ss_add(c, "/* CUI app skeleton (multi-window low-level shell) - edit freely.\n"
		" * Generated CUI application scaffold. Each window owns its\n"
		" * Gfx/Theme/Context/IME; one shared frame clock + message loop. */\n");
	ss_add(c, "#include <windows.h>\n");
	ss_add(c, "#include \"gfx/gfx.h\"\n");
	ss_add(c, "#include \"ui/ui_context.h\"\n");
	ss_add(c, "#include \"ui/ui_theme.h\"\n");
	ss_add(c, "#include \"ui/ui_frame.h\"\n");
	ss_add(c, "#include \"ui/ui_anim.h\"\n");
	ss_add(c, "#include \"ui/ui_ime.h\"\n");
	ss_add(c, "#include \"ui/ui_popup.h\"\n");
	if (dlgN > 0) ss_add(c, "#include \"ui/ui_dialog.h\"\n");
	ss_add(c, "#include \"ui/ui_timer.h\"\n");
	ss_add(c, "#include \"log.h\"\n");
	if (net) ss_add(c, "#include \"net/ui_net.h\"\n");
	ss_add(c, "#include \"app.h\"\n");
	ss_add(c, "#include \""); scaf_add_path_slash(c, header); ss_add(c, "\"\n\n");
	ss_addf(c, "#define WIN_COUNT %d\n", winN);
	if (dlgN > 0) ss_addf(c, "#define DLG_COUNT %d\n", dlgN);
	ss_add(c, "\ntypedef struct MWin {\n"
		"\tHWND hwnd;\n\tGfx *gfx;\n\tUiTheme theme;\n\tUiContext ui;\n"
		"\tUiIme ime;\n\tUiPopupManager pm;\n"
		"\tfloat scale, w, h;\n\tint full, id, tracking;\n"
		"\tint wantW, wantH;\n} MWin;\n\n");
	ss_add(c, "static MWin g_win[WIN_COUNT];\n");
	ss_add(c, "static UiFrameClock g_clock;\nstatic UiTimer *g_timer;\n");
	if (net) ss_add(c, "static UiNet *g_net;\n");
	ss_add(c, "\nstatic const struct { int wantW, wantH, theme; const wchar_t *title; }\n"
		"kWinInfo[WIN_COUNT] = {\n");
	for (i = 0; i < winN; i++) {
		const UiFormHost *hs = &doc->hosts[wins[i]];
		const UiFormView *v = hs->view >= 0 && hs->view < doc->viewCount
			? &doc->views[hs->view] : NULL;
		int w = (int)(hs->w > 0 ? hs->w : (v && v->w > 0 ? v->w : 800));
		int h = (int)(hs->h > 0 ? hs->h : (v && v->h > 0 ? v->h : 540));
		const char *title = hs->title && hs->title[0] ? hs->title
			: hs->name && hs->name[0] ? hs->name : "CUI App";
		ss_addf(c, "\t{ %d, %d, %d, ", w, h, hs->theme ? 1 : 0);
		scaf_add_wliteral(c, title);
		ss_add(c, " },\n");
	}
	ss_add(c, "};\n\n");
	ss_add(c, "struct App { int winCount; };\n");
	ss_add(c, "static App g_app = { WIN_COUNT };\n\n"
		"App *App_Get(void)\n{\n\treturn &g_app;\n}\n\n");
	if (net) {
		ss_add(c, "/* TODO: HTTP 完成回调 (GUI 线程). resp->status==0 看 resp->error. */\n"
			"static void on_http_done(void *user, const UiHttpResponse *resp)\n{\n"
			"\t(void)user; (void)resp;\n}\n\n"
			"/* 发送示例 (GUI 线程; 回调最多一次):\n"
			" * UiHttpRequest rq = {0};\n"
			" * rq.url = \"https://example.com/\";\n"
			" * UiHttp_Send(g_net, &rq, on_http_done, NULL);\n"
			" * TODO: WS 回调用 UiWsCallbacks + UiWs_Open; 退出前 UiWs_Close. */\n\n");
	}
	for (i = 0; i < evCount; i++) {
		ss_add(c, "void on_");
		ss_add(c, ev[i].id);
		ss_add(c, "(void *user, const char *nodeId)\n{\n"
			"\tMWin *w = (MWin *)user;\n\t(void)w; (void)nodeId;\n"
			"\t/* TODO: 实现业务; nodeId 为触发节点或 RadioGroup 的 ID. */\n}\n\n");
	}
	scaf_host_notes(c, doc, wins[0]);
	scaf_add_host_dispatch(c, doc, wins, winN, dlgs, dlgN);
	scaf_add_res_dir_fn(c);
	for (i = 0; i < dlgN; i++) {
		ss_add(c, "/* 打开 Dialog (主窗口覆盖层): 业务代码里调用, owner 传任意节点 Id. */\n");
		ss_add(c, "void App_OpenDlg_");
		ss_add(c, dlgs[i].member + 4);
		ss_addf(c, "(UiId owner)\n{\n\thost_DialogOpen(WIN_COUNT + %d, owner);\n}\n\n", i);
	}
	ss_add(c, "/* Active host index for input routing: an open dialog on the\n"
		" * main window takes priority, else the window's own host. */\n");
	ss_add(c, "static int active_host(MWin *w)\n{\n");
	if (dlgN > 0) {
		ss_add(c, "\tint i;\n\tif (w == &g_win[0])\n"
			"\t\tfor (i = 0; i < DLG_COUNT; i++)\n"
			"\t\t\tif (host_DialogIsOpen(WIN_COUNT + i)) return WIN_COUNT + i;\n");
	}
	ss_add(c, "\treturn w->id;\n}\n\n");
	ss_add(c, "static void win_apply_dpi(MWin *w)\n{\n"
		"\tUINT dpi = 96;\n"
		"\tHMODULE u32 = GetModuleHandleW(L\"user32.dll\");\n"
		"\ttypedef UINT(WINAPI *FnGetDpiForWindow)(HWND);\n"
		"\tFnGetDpiForWindow fn = u32 ?\n"
		"\t\t(FnGetDpiForWindow)GetProcAddress(u32, \"GetDpiForWindow\") : NULL;\n"
		"\tif (fn) { UINT d = fn(w->hwnd); if (d > 0) dpi = d; }\n"
		"\tw->scale = (float)dpi / 96.0f;\n}\n\n");
	ss_add(c, "static void win_place(MWin *w)\n{\n"
		"\tRECT wa;\n\tint wpx, hpx, x, y;\n"
		"\twpx = (int)(w->wantW * w->scale + 0.5f);\n"
		"\thpx = (int)(w->wantH * w->scale + 0.5f);\n"
		"\tSystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);\n"
		"\tx = wa.left + (wa.right - wa.left - wpx) / 2 + (int)(32.0f * w->scale) * w->id;\n"
		"\ty = wa.top + (wa.bottom - wa.top - hpx) / 2 + (int)(24.0f * w->scale) * w->id;\n"
		"\tif (x + wpx > wa.right) x = wa.right - wpx;\n"
		"\tif (y + hpx > wa.bottom) y = wa.bottom - hpx;\n"
		"\tif (x < wa.left) x = wa.left;\n"
		"\tif (y < wa.top) y = wa.top;\n"
		"\tSetWindowPos(w->hwnd, NULL, x, y, wpx, hpx, SWP_NOZORDER | SWP_NOACTIVATE);\n}\n\n");
	ss_add(c, "static void win_invalidate_rect(MWin *w, UiRect r, float pad)\n{\n"
		"\tRECT rc;\n\tfloat s = w->scale > 0.0f ? w->scale : 1.0f;\n"
		"\tif (!w->hwnd || r.w <= 0.0f || r.h <= 0.0f) return;\n"
		"\trc.left = (LONG)((r.x - pad) * s);\n"
		"\trc.top = (LONG)((r.y - pad) * s);\n"
		"\trc.right = (LONG)((r.x + r.w + pad) * s + 1.0f);\n"
		"\trc.bottom = (LONG)((r.y + r.h + pad) * s + 1.0f);\n"
		"\tInvalidateRect(w->hwnd, &rc, FALSE);\n}\n\n");
	ss_add(c, "static void win_apply_cursor(MWin *w)\n{\n"
		"\tHCURSOR cur;\n"
		"\tif (!w->hwnd || !w->ui.mouseOver) return;\n"
		"\tcur = Ui_CursorHandle(Ui_CursorAt(&w->ui, w->ui.mouseX, w->ui.mouseY));\n"
		"\tif (cur && GetCursor() != cur) SetCursor(cur);\n}\n\n");
	/* win_init: 每窗口独立 Gfx/Context + 按宿主索引初始化生成视图. */
	ss_add(c, "static void win_init(MWin *w)\n{\n"
		"\tw->scale = 1.0f;\n\tw->full = 1;\n"
		"\tGfx_Init(&w->gfx, w->hwnd);\n"
		"\tif (!w->gfx) return;\n"
		"\tUiTheme_Init(&w->theme, w->gfx);\n"
		"\tUiTheme_SetTheme(&w->theme, (UiThemeId)kWinInfo[w->id].theme);\n"
		"\tUi_ContextInit(&w->ui, w->hwnd, w->gfx, &w->theme);\n"
		"\tUiIme_Init(&w->ime, w->hwnd);\n"
		"\tUiPopupManager_Init(&w->pm);\n"
		"\thost_Init(w->id, &w->ui, &w->pm, &w->ime, &g_win[w->id]);\n"
		"\tapp_set_res_dir(w->id);\n");
	if (dlgN > 0) {
		ss_add(c, "\tif (w->id == 0) {\n\t\tint i;\n"
			"\t\tfor (i = 0; i < DLG_COUNT; i++) {\n"
			"\t\t\thost_Init(WIN_COUNT + i, &w->ui, &w->pm, &w->ime, &g_win[0]);\n"
			"\t\t\tapp_set_res_dir(WIN_COUNT + i);\n\t\t}\n\t}\n");
	}
	ss_add(c, "}\n\n");
	ss_add(c, "static void win_draw(MWin *w)\n{\n"
		"\tUiPopupManager_BeginFrame(&w->pm, &w->ui);\n"
		"\thost_Draw(w->id, Ui_Rect(0, 0, w->w, w->h));\n"
		"\thost_DrawOverlay(w->id);\n");
	if (dlgN > 0) {
		ss_add(c, "\tif (w->id == 0) {\n\t\tint i;\n"
			"\t\tfor (i = 0; i < DLG_COUNT; i++) host_DialogDraw(WIN_COUNT + i);\n\t}\n");
	}
	ss_add(c, "}\n\n");
	ss_add(c, "static void win_after_frame(MWin *w)\n{\n"
		"\thost_EndFrame(w->id);\n");
	if (dlgN > 0) {
		ss_add(c, "\tif (w->id == 0) {\n\t\tint i;\n"
			"\t\tfor (i = 0; i < DLG_COUNT; i++) host_EndFrame(WIN_COUNT + i);\n\t}\n");
	}
	ss_add(c, "}\n\n");
	ss_add(c, "static int win_animating(MWin *w)\n{\n"
		"\tif (!w->hwnd) return 0;\n");
	if (dlgN > 0) {
		ss_add(c, "\tif (w->id == 0) {\n\t\tint i;\n"
			"\t\tfor (i = 0; i < DLG_COUNT; i++)\n"
			"\t\t\tif (host_Busy(WIN_COUNT + i)) return 1;\n\t}\n");
	}
	ss_add(c, "\treturn Ui_AnimBusy(&w->ui) || host_Busy(w->id);\n}\n\n");
	ss_add(c, "static void win_render(MWin *w, const RECT *dirty)\n{\n"
		"\tRECT rc;\n"
		"\tif (!w->hwnd || !w->gfx) return;\n"
		"\tGetClientRect(w->hwnd, &rc);\n"
		"\tif (rc.right <= 0 || rc.bottom <= 0) return;\n"
		"\tGfx_Resize(w->gfx, (int)rc.right, (int)rc.bottom, w->scale);\n"
		"\tw->w = (float)rc.right / w->scale;\n"
		"\tw->h = (float)rc.bottom / w->scale;\n"
		"\tUi_SetViewport(&w->ui, w->w, w->h, w->scale);\n"
		"\tGfx_SetDirtyRect(w->gfx, w->full ? NULL : dirty);\n"
		"\tGfx_Begin(w->gfx);\n"
		"\tGfx_Clear(w->gfx, 0x00000000);\n"
		"\tUi_BeginFrame(&w->ui);\n"
		"\twin_draw(w);\n"
		"\tUi_EndFrame(&w->ui);\n"
		"\tGfx_End(w->gfx);\n"
		"\tw->full = 0;\n"
		"\twin_after_frame(w);\n}\n\n");
	ss_add(c, "static void win_shutdown(MWin *w)\n{\n"
		"\thost_Shutdown(w->id);\n");
	if (dlgN > 0) {
		ss_add(c, "\tif (w->id == 0) {\n\t\tint i;\n"
			"\t\tfor (i = 0; i < DLG_COUNT; i++)\n"
			"\t\t\thost_Shutdown(WIN_COUNT + i);\n\t}\n");
	}
	ss_add(c, "\tif (w->gfx) {\n"
		"\t\tUiTheme_Shutdown(&w->theme, w->gfx);\n"
		"\t\tGfx_Shutdown(w->gfx);\n\t\tw->gfx = NULL;\n\t}\n"
		"\tw->hwnd = NULL;\n}\n\n");
	/* WndProc */
	ss_add(c, "static LRESULT CALLBACK AppWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)\n{\n"
		"\tMWin *w = (MWin *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);\n");
	ss_add(c, "\tif (w && w->gfx && host_Input(");
	ss_add(c, dlgN > 0 ? "active_host(w)" : "w->id");
	ss_add(c, ", msg, wp, lp)) return 0;\n");
	ss_add(c, "\tswitch (msg) {\n"
		"\tcase WM_NCCREATE:\n"
		"\t\tw = (MWin *)((CREATESTRUCTW *)lp)->lpCreateParams;\n"
		"\t\tif (w) {\n"
		"\t\t\tw->hwnd = hwnd;\n"
		"\t\t\tSetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)w);\n"
		"\t\t}\n"
		"\t\tDefWindowProcW(hwnd, msg, wp, lp);\n"
		"\t\treturn TRUE;\n"
		"\tcase WM_CREATE:\n"
		"\t\tif (!w) return -1;\n"
		"\t\twin_init(w);\n"
		"\t\treturn w->gfx ? 0 : -1;\n"
		"\tcase WM_SIZE:\n"
		"\t\tif (w) { w->full = 1; InvalidateRect(hwnd, NULL, FALSE); }\n"
		"\t\treturn 0;\n"
		"\tcase WM_ERASEBKGND:\n\t\treturn 1;\n"
		"\tcase WM_PAINT: {\n"
		"\t\tPAINTSTRUCT ps;\n"
		"\t\tBeginPaint(hwnd, &ps);\n"
		"\t\tEndPaint(hwnd, &ps);\n"
		"\t\tif (w) win_render(w, &ps.rcPaint);\n"
		"\t\treturn 0;\n\t}\n"
		"\tcase WM_NCHITTEST: {\n"
		"\t\tPOINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };\n"
		"\t\tif (!w) break;\n"
		"\t\tScreenToClient(hwnd, &pt);\n"
		"\t\t/* 顶部空白可拖动; 命中控件时不抢点击. */\n"
		"\t\tif (pt.y >= 0 && pt.y < (int)(32.0f * w->scale) &&\n"
		"\t\t\tUi_HitTest(&w->ui, pt.x / w->scale, pt.y / w->scale) == UI_ID_NONE)\n"
		"\t\t\treturn HTCAPTION;\n"
		"\t\treturn HTCLIENT;\n\t}\n");
	ss_add(c, "\tcase WM_MOUSEMOVE: {\n"
		"\t\tfloat x, y;\n"
		"\t\tif (!w) return 0;\n"
		"\t\tx = (short)LOWORD(lp) / w->scale; y = (short)HIWORD(lp) / w->scale;\n"
		"\t\tif (!w->tracking) {\n"
		"\t\t\tTRACKMOUSEEVENT tme;\n"
		"\t\t\ttme.cbSize = sizeof(tme);\n"
		"\t\t\ttme.dwFlags = TME_LEAVE;\n"
		"\t\t\ttme.hwndTrack = hwnd;\n"
		"\t\t\ttme.dwHoverTime = 0;\n"
		"\t\t\tif (TrackMouseEvent(&tme)) w->tracking = 1;\n"
		"\t\t}\n"
		"\t\thost_MouseMove(active_host(w), x, y);\n"
		"\t\tUi_OnMouseMove(&w->ui, x, y);\n"
		"\t\twin_apply_cursor(w);\n"
		"\t\tif (w->ui.mouseDown) {\n"
		"\t\t\tstatic ULONGLONG lastForced;\n"
		"\t\t\tULONGLONG now = GetTickCount64();\n"
		"\t\t\tif (now - lastForced >= 8) { lastForced = now; UpdateWindow(hwnd); }\n"
		"\t\t}\n"
		"\t\treturn 0;\n\t}\n");
	ss_add(c, "\tcase WM_MOUSELEAVE:\n"
		"\t\tif (w) { w->tracking = 0; Ui_OnMouseLeave(&w->ui); }\n"
		"\t\treturn 0;\n");
	ss_add(c, "\tcase WM_LBUTTONDOWN: {\n"
		"\t\tfloat x, y;\n"
		"\t\tif (!w) return 0;\n"
		"\t\tx = (short)LOWORD(lp) / w->scale; y = (short)HIWORD(lp) / w->scale;\n"
		"\t\tSetCapture(hwnd);\n\t\tSetFocus(hwnd);\n"
		"\t\tGfx_SetLowLatency(w->gfx, 1);\n"
		"\t\tUi_OnMouseDown(&w->ui, x, y);\n"
		"\t\tif (!UiPopupManager_AnyOpen(&w->pm))\n"
		"\t\t\thost_MouseDown(active_host(w), x, y);\n"
		"\t\treturn 0;\n\t}\n");
	ss_add(c, "\tcase WM_LBUTTONUP: {\n"
		"\t\tfloat x, y;\n"
		"\t\tif (!w) return 0;\n"
		"\t\tx = (short)LOWORD(lp) / w->scale; y = (short)HIWORD(lp) / w->scale;\n"
		"\t\thost_MouseUp(active_host(w));\n"
		"\t\tUi_OnMouseUp(&w->ui, x, y);\n"
		"\t\tReleaseCapture();\n"
		"\t\tGfx_SetLowLatency(w->gfx, 0);\n"
		"\t\treturn 0;\n\t}\n");
	ss_add(c, "\tcase WM_MOUSEWHEEL: {\n"
		"\t\tPOINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };\n"
		"\t\tfloat d, x, y;\n"
		"\t\tif (!w) return 0;\n"
		"\t\tScreenToClient(hwnd, &pt);\n"
		"\t\td = (float)GET_WHEEL_DELTA_WPARAM(wp) / (float)WHEEL_DELTA;\n"
		"\t\tx = pt.x / w->scale;\n\t\ty = pt.y / w->scale;\n"
		"\t\tif (host_Wheel(active_host(w), x, y, d)) {\n"
		"\t\t\tInvalidateRect(hwnd, NULL, FALSE);\n\t\t\treturn 0;\n\t\t}\n"
		"\t\tUi_OnMouseWheel(&w->ui, x, y, d);\n"
		"\t\treturn 0;\n\t}\n");
	ss_add(c, "\tcase WM_CAPTURECHANGED:\n"
		"\t\tif (w) { Ui_OnCaptureChanged(&w->ui); Gfx_SetLowLatency(w->gfx, 0); }\n"
		"\t\treturn 0;\n");
	ss_add(c, "\tcase WM_SETCURSOR:\n"
		"\t\tif (LOWORD(lp) == HTCLIENT && w && w->scale > 0.0f) {\n"
		"\t\t\tPOINT pt;\n"
		"\t\t\tHCURSOR cur;\n"
		"\t\t\tGetCursorPos(&pt);\n"
		"\t\t\tScreenToClient(hwnd, &pt);\n"
		"\t\t\tcur = Ui_CursorHandle(Ui_CursorAt(&w->ui,\n"
		"\t\t\t\tpt.x / w->scale, pt.y / w->scale));\n"
		"\t\t\tif (cur) { SetCursor(cur); return TRUE; }\n"
		"\t\t}\n"
		"\t\tbreak;\n");
	ss_add(c, "\tcase WM_KEYDOWN: {\n"
		"\t\tint h;\n"
		"\t\tif (!w) return 0;\n"
		"\t\th = active_host(w);\n");
	if (dlgN > 0)
		ss_add(c, "\t\tif (h != w->id && host_DialogKey(h, (UINT)wp)) return 0;\n");
	ss_add(c, "\t\tif (host_Key(h, (UINT)wp)) return 0;\n"
		"\t\tif (UiPopupManager_Key(&w->pm, &w->ui, (UINT)wp)) return 0;\n"
		"\t\treturn 0;\n\t}\n");
	ss_add(c, "\tcase WM_CHAR:\n"
		"\t\tif (w) host_Char(active_host(w), (wchar_t)wp);\n"
		"\t\treturn 0;\n");
	ss_add(c, "\tcase WM_SETFOCUS:\n"
		"\t\tif (w) UiIme_Apply(&w->ime);\n"
		"\t\treturn 0;\n"
		"\tcase WM_KILLFOCUS:\n"
		"\t\tif (w) UiIme_Cancel(&w->ime);\n"
		"\t\treturn 0;\n"
		"\tcase WM_IME_SETCONTEXT:\n"
		"\t\tif (w) UiIme_Pos(&w->ime, w->scale);\n"
		"\t\treturn DefWindowProcW(hwnd, msg, wp,\n"
		"\t\t\t(LPARAM)((DWORD)lp & ~(DWORD)ISC_SHOWUICOMPOSITIONWINDOW));\n"
		"\tcase WM_IME_STARTCOMPOSITION:\n"
		"\t\tif (w) {\n"
		"\t\t\tUiIme_Start(&w->ime);\n"
		"\t\t\tUiIme_Pos(&w->ime, w->scale);\n"
		"\t\t\thost_OnIme(active_host(w));\n"
		"\t\t}\n"
		"\t\treturn 0;\n"
		"\tcase WM_IME_COMPOSITION:\n"
		"\t\tif (w) {\n"
		"\t\t\tUiIme_Comp(&w->ime, lp);\n"
		"\t\t\tUiIme_Pos(&w->ime, w->scale);\n"
		"\t\t\thost_OnIme(active_host(w));\n"
		"\t\t}\n"
		"\t\treturn 0;\n"
		"\tcase WM_IME_ENDCOMPOSITION:\n"
		"\t\tif (w) { UiIme_End(&w->ime); host_OnIme(active_host(w)); }\n"
		"\t\treturn 0;\n"
		"\tcase WM_IME_CHAR:\n"
		"\t\tif (w) { UiIme_Char(&w->ime, (wchar_t)wp); host_OnIme(active_host(w)); }\n"
		"\t\treturn 0;\n");
	ss_add(c, "\tcase WM_DPICHANGED: {\n"
		"\t\tconst RECT *sugg = (const RECT *)lp;\n"
		"\t\tif (w) {\n"
		"\t\t\twin_apply_dpi(w);\n"
		"\t\t\tSetWindowPos(hwnd, NULL, sugg->left, sugg->top,\n"
		"\t\t\t\tsugg->right - sugg->left, sugg->bottom - sugg->top,\n"
		"\t\t\t\tSWP_NOZORDER | SWP_NOACTIVATE);\n"
		"\t\t\tUiIme_Pos(&w->ime, w->scale);\n"
		"\t\t\tw->full = 1;\n"
		"\t\t\tInvalidateRect(hwnd, NULL, FALSE);\n"
		"\t\t}\n"
		"\t\treturn 0;\n\t}\n");
	ss_add(c, "\tcase WM_CLOSE: {\n"
		"\t\tint i;\n"
		"\t\tif (w && w->id == 0)\n"
		"\t\t\tfor (i = 1; i < WIN_COUNT; i++)\n"
		"\t\t\t\tif (g_win[i].hwnd) DestroyWindow(g_win[i].hwnd);\n"
		"\t\tDestroyWindow(hwnd);\n"
		"\t\treturn 0;\n\t}\n");
	ss_add(c, "\tcase WM_DESTROY: {\n"
		"\t\tint i, any = 0;\n"
		"\t\tif (w) win_shutdown(w);\n"
		"\t\tfor (i = 0; i < WIN_COUNT; i++)\n"
		"\t\t\tif (g_win[i].hwnd) any = 1;\n"
		"\t\tif (!any) PostQuitMessage(0);\n"
		"\t\treturn 0;\n\t}\n");
	ss_add(c, "\tcase WM_NCDESTROY:\n"
		"\t\tSetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);\n"
		"\t\tbreak;\n"
		"\t}\n"
		"\treturn DefWindowProcW(hwnd, msg, wp, lp);\n}\n\n");
	ss_add(c, "static int win_create(int idx)\n{\n"
		"\tMWin *w = &g_win[idx];\n"
		"\tHWND hwnd;\n"
		"\tw->id = idx;\n"
		"\tw->wantW = kWinInfo[idx].wantW;\n"
		"\tw->wantH = kWinInfo[idx].wantH;\n"
		"\thwnd = CreateWindowExW(WS_EX_APPWINDOW | WS_EX_NOREDIRECTIONBITMAP,\n"
		"\t\tL\"CuiScafApp\", kWinInfo[idx].title, WS_POPUP,\n"
		"\t\t0, 0, 0, 0, NULL, NULL, GetModuleHandleW(NULL), w);\n"
		"\tif (!hwnd) return 0;\n"
		"\twin_apply_dpi(w);\n"
		"\twin_place(w);\n"
		"\tShowWindow(hwnd, SW_SHOW);\n"
		"\tUpdateWindow(hwnd);\n"
		"\treturn 1;\n}\n\n");
	ss_add(c, "static void blink_tick(void *user, uint64_t id)\n{\n"
		"\tint i;\n\t(void)user; (void)id;\n"
		"\tfor (i = 0; i < WIN_COUNT; i++) {\n"
		"\t\tif (!g_win[i].hwnd) continue;\n"
		"\t\thost_Blink(i);\n"
		"\t\tInvalidateRect(g_win[i].hwnd, NULL, FALSE);\n"
		"\t}\n");
	if (dlgN > 0) {
		ss_add(c, "\tfor (i = 0; i < DLG_COUNT; i++) host_Blink(WIN_COUNT + i);\n"
			"\tif (g_win[0].hwnd) InvalidateRect(g_win[0].hwnd, NULL, FALSE);\n");
	}
	ss_add(c, "}\n\n");
	ss_add(c, "static void app_enable_dpi(void)\n{\n"
		"\tHMODULE u32 = GetModuleHandleW(L\"user32.dll\");\n"
		"\ttypedef BOOL(WINAPI *FnSetCtx)(HANDLE);\n"
		"\tFnSetCtx f = u32 ?\n"
		"\t\t(FnSetCtx)GetProcAddress(u32, \"SetProcessDpiAwarenessContext\") : NULL;\n"
		"\tif (f && f((HANDLE)(INT_PTR)-4)) return;\n"
		"\tSetProcessDPIAware();\n}\n\n");
	ss_add(c, "int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)\n{\n"
		"\tMSG msg;\n\tint quit = 0, i;\n\tWNDCLASSW wc;\n"
		"\t(void)prev; (void)cmd; (void)show;\n"
		"\tapp_enable_dpi();\n"
		"\tCoInitializeEx(NULL, COINIT_APARTMENTTHREADED);\n"
		"\tLog_Init();\n");
	if (net) ss_add(c, "\tg_net = UiNet_Create(NULL);\n");
	ss_add(c, "\tZeroMemory(&wc, sizeof(wc));\n"
		"\twc.lpfnWndProc = AppWndProc;\n"
		"\twc.hInstance = inst;\n"
		"\twc.hCursor = LoadCursorW(NULL, IDC_ARROW);\n"
		"\twc.lpszClassName = L\"CuiScafApp\";\n"
		"\tif (!RegisterClassW(&wc)) { Log_Close(); CoUninitialize(); return 1; }\n"
		"\tfor (i = 0; i < WIN_COUNT; i++)\n"
		"\t\tif (!win_create(i)) { Log_Close(); CoUninitialize(); return 1; }\n"
		"\tUiFrame_Init(&g_clock, g_win[0].hwnd);\n"
		"\tg_timer = UiTimer_Create();\n"
		"\tif (g_timer) UiTimer_Every(g_timer, 530, blink_tick, NULL);\n"
		"\twhile (!quit) {\n"
		"\t\tint anim = 0;\n"
		"\t\tHANDLE th;\n"
		"\t\tfor (i = 0; i < WIN_COUNT; i++)\n"
		"\t\t\tif (win_animating(&g_win[i])) anim = 1;\n"
		"\t\tif (anim) {\n"
		"\t\t\tdouble t0 = UiFrame_Now();\n"
		"\t\t\tdouble dt = UiFrame_Tick(&g_clock);\n"
		"\t\t\tfor (i = 0; i < WIN_COUNT; i++) {\n"
		"\t\t\t\tMWin *w = &g_win[i];\n"
		"\t\t\t\tUiRect d;\n"
		"\t\t\t\tint kind;\n"
		"\t\t\t\tif (!w->hwnd || !w->gfx) continue;\n"
		"\t\t\t\tUi_AnimAdvance(&w->ui, (float)dt);\n"
		"\t\t\t\tkind = Ui_AnimTakeDirty(&w->ui, &d);\n"
		"\t\t\t\tif (kind == 2) { w->full = 1; InvalidateRect(w->hwnd, NULL, FALSE); }\n"
		"\t\t\t\telse if (kind == 1) win_invalidate_rect(w, d, 0.0f);\n"
		"\t\t\t}\n"
		"\t\t\tfor (i = 0; i < WIN_COUNT; i++)\n"
		"\t\t\t\tif (g_win[i].hwnd) UpdateWindow(g_win[i].hwnd);\n"
		"\t\t\tUiFrame_Delay(&g_clock, g_clock.periodMs - (UiFrame_Now() - t0));\n"
		"\t\t} else {\n"
		"\t\t\tth = g_timer ? UiTimer_WaitHandle(g_timer) : NULL;\n"
		"\t\t\tMsgWaitForMultipleObjectsEx(th ? 1 : 0, th ? &th : NULL,\n"
		"\t\t\t\tINFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE | MWMO_ALERTABLE);\n"
		"\t\t}\n"
		"\t\twhile (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {\n"
		"\t\t\tif (msg.message == WM_QUIT) { quit = 1; break; }\n"
		"\t\t\tTranslateMessage(&msg);\n"
		"\t\t\tDispatchMessageW(&msg);\n"
		"\t\t}\n"
		"\t\tif (g_timer) UiTimer_Dispatch(g_timer);\n"
		"\t}\n"
		"\tif (g_timer) UiTimer_Destroy(g_timer);\n"
		"\tUiFrame_Shutdown(&g_clock);\n");
	if (net) ss_add(c, "\tif (g_net) { UiNet_Destroy(g_net); g_net = NULL; }\n");
	ss_add(c, "\tLog_Close();\n\tCoUninitialize();\n\treturn 0;\n}\n\n");
	ss_add(c, "#ifdef NO_CRT_NO_DEFAULTLIB\n"
		"void __security_init_cookie(void);\n"
		"void __stdcall startup(void)\n{\n"
		"\t__security_init_cookie();\n"
		"\tExitProcess(WinMain(GetModuleHandleW(NULL), NULL, GetCommandLineA(), SW_SHOWDEFAULT));\n"
		"}\n#endif\n");
	scaf_free_dialogs(dlgs, dlgN);
}

/* ── build.mk ──────────────────────────────────────────────────────── */

static void scaf_emit_rule(ScStr *mk, const ScafSrc *src)
{
	int is_cpp = strcmp(src->name, "gfx_d2d") == 0 ||
		strcmp(src->name, "gfx_rich") == 0 ||
		strcmp(src->name, "gfx_math") == 0;
	int is_grain = strcmp(src->name, "gfx_d2d") == 0;
	int is_avx2 = strcmp(src->name, "mem_avx2") == 0;
	int is_web = strcmp(src->name, "ui_webview") == 0;
	ss_addf(mk, "$(OBJ)\\%s.obj: \"$(CUI_ROOT)\\src\\%s%s%s%s\"",
		src->name, src->dir, src->dir[0] ? "\\" : "", src->name,
		is_cpp ? ".cpp" : ".c");
	if (is_grain) ss_add(mk, " build\\grain_cso.h");
	if (is_web)
		ss_add(mk, " \"$(CUI_ROOT)\\third_party\\webview2\\include\\WebView2.h\"");
	ss_add(mk, " $(HEADERS) build.mk\n");
	ss_addf(mk, "\t@echo [cui] src\\%s%s%s%s\n", src->dir,
		src->dir[0] ? "\\" : "", src->name, is_cpp ? ".cpp" : ".c");
	if (is_cpp) {
		ss_addf(mk, "\t@cl $(CXXFLAGS) \"$(CUI_ROOT)\\src\\%s%s%s.cpp\" /Fo$@\n",
			src->dir, src->dir[0] ? "\\" : "", src->name);
	} else if (is_avx2) {
		ss_addf(mk, "\t@cl $(CFLAGS) /arch:AVX2 \"$(CUI_ROOT)\\src\\%s%s%s.c\" /Fo$@\n",
			src->dir, src->dir[0] ? "\\" : "", src->name);
	} else if (is_web) {
		ss_addf(mk, "\t@cl $(CFLAGS) /I\"$(CUI_ROOT)\\third_party\\webview2\\include\" "
			"\"$(CUI_ROOT)\\src\\%s%s%s.c\" /Fo$@\n",
			src->dir, src->dir[0] ? "\\" : "", src->name);
	} else {
		ss_addf(mk, "\t@cl $(CFLAGS) \"$(CUI_ROOT)\\src\\%s%s%s.c\" /Fo$@\n",
			src->dir, src->dir[0] ? "\\" : "", src->name);
	}
	ss_add(mk, "\n");
}

/* ── app.c ──────────────────────────────────────────────────────────── */

static void scaf_app_c(ScStr *c, const char *header, const char *init,
	const char *draw, const char *title, int w, int h, int theme, int kind,
	const ScafEv *ev, int evCount, const UiFormDoc *doc, int mainIdx)
{
	int net = (kind == D_SCAFFOLD_UI_NET);
	int dlgN = 0, i;
	ScafDlg *dlgs = scaf_collect_dialogs(doc, &dlgN);
	(void)init; (void)draw;
	ss_add(c, "/* CUI app skeleton - edit freely. Generated from the UI definition. */\n");
	ss_add(c, "#include <windows.h>\n");
	ss_add(c, "#include \"ui/ui_app.h\"\n");
	ss_add(c, "#include \"ui/ui_popup.h\"\n");
	if (dlgN > 0) ss_add(c, "#include \"ui/ui_dialog.h\"\n");
	if (net) ss_add(c, "#include \"net/ui_net.h\"\n");
	ss_add(c, "#include \"app.h\"\n");
	ss_add(c, "#include \""); scaf_add_path_slash(c, header); ss_add(c, "\"\n\n");
	ss_add(c, "struct App {\n\tUiPopupManager pm;\n");
	if (net) ss_add(c, "\tUiNet *net;\n");
	ss_add(c, "};\n\n");
	ss_add(c, "static App g_app;\n\nApp *App_Get(void)\n{\n\treturn &g_app;\n}\n\n");
	if (net) {
		ss_add(c, "/* TODO: HTTP 完成回调 (GUI 线程). resp->status==0 看 resp->error. */\n"
			"static void on_http_done(void *user, const UiHttpResponse *resp)\n{\n"
			"\t(void)user; (void)resp;\n}\n\n"
			"/* 发送示例 (GUI 线程; 回调最多一次):\n"
			" * UiHttpRequest rq = {0};\n"
			" * rq.url = \"https://example.com/\";\n"
			" * UiHttp_Send(a->net, &rq, on_http_done, a);\n"
			" * TODO: WS 回调用 UiWsCallbacks + UiWs_Open; 关闭窗口前 UiWs_Close. */\n\n");
	}
	for (i = 0; i < evCount; i++) {
		ss_add(c, "void on_");
		ss_add(c, ev[i].id);
		ss_add(c, "(void *user, const char *nodeId)\n{\n"
			"\tApp *a = (App *)user;\n\t(void)a; (void)nodeId;\n"
			"\t/* TODO: 实现业务; nodeId 为触发节点或 RadioGroup 的 ID. */\n}\n\n");
	}
	scaf_host_notes(c, doc, mainIdx);
	scaf_add_host_dispatch(c, doc, &mainIdx, 1, dlgs, dlgN);
	scaf_add_res_dir_fn(c);
	for (i = 0; i < dlgN; i++) {
		ss_add(c, "/* 打开 Dialog: 业务代码里调用 (如 on_<action> 内), owner 传任意节点 Id. */\n");
		ss_add(c, "void App_OpenDlg_");
		ss_add(c, dlgs[i].member + 4);
		ss_addf(c, "(UiId owner)\n{\n\thost_DialogOpen(%d, owner);\n}\n\n", i + 1);
	}
	ss_add(c, "/* Active host index: window=0, dialogs=1..dlgN; an open dialog\n"
		" * takes input priority. */\n");
	ss_add(c, "static int active_host(App *a)\n{\n");
	if (dlgN > 0) {
		ss_add(c, "\t(void)a;\n");
		for (i = 0; i < dlgN; i++)
			ss_addf(c, "\tif (host_DialogIsOpen(%d)) return %d;\n", i + 1, i + 1);
	} else {
		ss_add(c, "\t(void)a;\n");
	}
	ss_add(c, "\treturn 0;\n}\n\n");
	ss_add(c, "static void on_init(UiApp *app, void *user)\n{\n"
		"\tApp *a = (App *)user;\n"
		"\tUiPopupManager_Init(&a->pm);\n");
	if (net)
		ss_add(c, "\ta->net = UiNet_Create(NULL); /* NULL = 默认 UiNetConfig */\n");
	ss_add(c, "\thost_Init(0, &app->ui, &a->pm, &app->ime, a);\n");
	ss_add(c, "\tapp_set_res_dir(0);\n");
	for (i = 0; i < dlgN; i++) {
		ss_addf(c, "\thost_Init(%d, &app->ui, &a->pm, &app->ime, a);\n", i + 1);
		ss_addf(c, "\tapp_set_res_dir(%d);\n", i + 1);
	}
	ss_add(c, "}\n\n");
	ss_add(c, "static void on_frame(UiApp *app, void *user)\n{\n"
		"\tApp *a = (App *)user;\n"
		"\tUiPopupManager_BeginFrame(&a->pm, &app->ui);\n"
		"\t/* 窗口背景/边框由生成的 <host>_Draw 绘制, 空容器窗口也不透明. */\n"
		"\thost_Draw(0, Ui_Rect(0, 0, app->w, app->h));\n"
		"\thost_DrawOverlay(0);\n");
	for (i = 0; i < dlgN; i++)
		ss_addf(c, "\thost_DialogDraw(%d);\n", i + 1);
	ss_add(c, "}\n\n");
	ss_add(c, "static void on_after_frame(UiApp *app, void *user)\n{\n"
		"\tApp *a = (App *)user;\n\t(void)app; (void)a;\n"
		"\thost_EndFrame(0);\n");
	for (i = 0; i < dlgN; i++)
		ss_addf(c, "\thost_EndFrame(%d);\n", i + 1);
	ss_add(c, "}\n\n");
	ss_add(c, "static void on_mouse(UiApp *app, int msg, float x, float y, void *user)\n{\n"
		"\tApp *a = (App *)user;\n"
		"\tint h = active_host(a);\n\t(void)app;\n"
		"\tif (msg == UI_APP_MOUSE_DOWN) {\n"
		"\t\tif (UiPopupManager_AnyOpen(&a->pm)) return;\n"
		"\t\thost_MouseDown(h, x, y);\n"
		"\t} else if (msg == UI_APP_MOUSE_MOVE) {\n"
		"\t\thost_MouseMove(h, x, y);\n"
		"\t} else if (msg == UI_APP_MOUSE_UP) {\n"
		"\t\thost_MouseUp(h);\n\t}\n}\n\n");
	ss_add(c, "static void on_wheel(UiApp *app, float x, float y, float delta, void *user)\n{\n"
		"\tApp *a = (App *)user;\n"
		"\tif (host_Wheel(active_host(a), x, y, delta)) {\n"
		"\t\tUiApp_Invalidate(app);\n\t\treturn;\n\t}\n"
		"\tUi_OnMouseWheel(&app->ui, x, y, delta);\n}\n\n");
	ss_add(c, "static int on_input(UiApp *app, UINT msg, WPARAM wp, LPARAM lp,\n"
		"\tLRESULT *result, void *user)\n{\n"
		"\tApp *a = (App *)user;\n\t(void)app;\n"
		"\tif (host_Input(active_host(a), msg, wp, lp)) {\n"
		"\t\t*result = 0;\n\t\treturn 1;\n\t}\n"
		"\treturn 0;\n}\n\n");
	ss_add(c, "static int on_key(UiApp *app, UINT vk, void *user)\n{\n"
		"\tApp *a = (App *)user;\n"
		"\tint h = active_host(a);\n");
	if (dlgN > 0)
		ss_add(c, "\tif (h != 0 && host_DialogKey(h, vk)) return 1;\n");
	ss_add(c, "\tif (host_Key(h, vk)) return 1;\n"
		"\tif (UiPopupManager_Key(&a->pm, &app->ui, vk)) return 1;\n"
		"\treturn 0;\n}\n\n");
	ss_add(c, "static int on_char(UiApp *app, wchar_t ch, void *user)\n{\n"
		"\tApp *a = (App *)user;\n\t(void)app;\n"
		"\treturn host_Char(active_host(a), ch);\n}\n\n");
	ss_add(c, "static void on_ime(UiApp *app, void *user)\n{\n"
		"\tApp *a = (App *)user;\n\t(void)app;\n"
		"\thost_OnIme(active_host(a));\n}\n\n");
	ss_add(c, "static void on_timer(UiApp *app, void *user)\n{\n"
		"\tApp *a = (App *)user;\n\t(void)app; (void)a;\n"
		"\thost_Blink(0);\n");
	for (i = 0; i < dlgN; i++)
		ss_addf(c, "\thost_Blink(%d);\n", i + 1);
	ss_add(c, "}\n\n");
	ss_add(c, "static void on_shutdown(UiApp *app, void *user)\n{\n"
		"\t(void)app; (void)user;\n"
		"\thost_Shutdown(0);\n");
	for (i = 0; i < dlgN; i++)
		ss_addf(c, "\thost_Shutdown(%d);\n", i + 1);
	if (net)
		ss_add(c, "\tif (g_app.net) { UiNet_Destroy(g_app.net); g_app.net = NULL; }\n");
	ss_add(c, "}\n\n");
	ss_add(c, "int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)\n{\n"
		"\tUiAppCallbacks cb;\n"
		"\t(void)inst; (void)prev; (void)cmd; (void)show;\n"
		"\tZeroMemory(&cb, sizeof(cb));\n"
		"\tcb.init = on_init;\n\tcb.frame = on_frame;\n"
		"\tcb.after_frame = on_after_frame;\n\tcb.shutdown = on_shutdown;\n"
		"\tcb.mouse = on_mouse;\n\tcb.key = on_key;\n\tcb.chr = on_char;\n"
		"\tcb.ime = on_ime;\n\tcb.timer = on_timer;\n"
		"\tcb.wheel = on_wheel;\n\tcb.input = on_input;\n"
		"\treturn UiApp_Run(");
	scaf_add_wliteral(c, title && title[0] ? title : "CUI App");
	ss_addf(c, ", %d, %d, (UiThemeId)%d, &cb, &g_app);\n}\n\n", w, h,
		theme ? 1 : 0);
	ss_add(c, "#ifdef NO_CRT_NO_DEFAULTLIB\n"
		"void __security_init_cookie(void);\n"
		"void __stdcall startup(void)\n{\n"
		"\t__security_init_cookie();\n"
		"\tExitProcess(WinMain(GetModuleHandleA(NULL), NULL, GetCommandLineA(), SW_SHOWDEFAULT));\n"
		"}\n#endif\n");
	scaf_free_dialogs(dlgs, dlgN);
}

/* ── build.mk ──────────────────────────────────────────────────────── */

static void scaf_build_mk(ScStr *mk, const char *exeName,
	char *const *genSrcs, char *const *genObjs, int genCount,
	int hasMd, int hasWeb)
{
	int i;
	const ScafSrc *srcs = kUiSources;
	int srcCount = (int)(sizeof(kUiSources) / sizeof(kUiSources[0]));
	ss_add(mk, "# Generated CUI application build file - DO NOT EDIT.\n"
		"# Build: run build.cmd (loads VC env, writes build\\headers.mk, calls nmake).\n\n"
		"!IFNDEF CUI_ROOT\nCUI_ROOT = cui\n!ENDIF\n"
		"OBJ = build\\obj\nBIN = bin\n\n");
	ss_add(mk, "CFLAGS = /nologo /c /std:c11 /O1 /Oi- /GS- /Gy /Gs32768 /W3 /utf-8 "
		"/wd4244 /wd4996 /DNO_CRT_NO_DEFAULTLIB /D_WIN32_WINNT=0x0A00 "
		"/DUNICODE /D_UNICODE /I\"$(CUI_ROOT)\\src\"\n");
	ss_add(mk, "CXXFLAGS = /nologo /c /std:c++17 /O1 /GS- /Gy /Gs32768 /W3 /utf-8 "
		"/wd4244 /wd4996 /EHs-c- /GR- /D_HAS_EXCEPTIONS=0 /DNO_CRT_NO_DEFAULTLIB "
		"/D_WIN32_WINNT=0x0A00 /DUNICODE /D_UNICODE /I\"$(CUI_ROOT)\\src\" /Ibuild\n");
	ss_add(mk, "LIBS = kernel32.lib user32.lib gdi32.lib d2d1.lib dwrite.lib "
		"d3d11.lib dxgi.lib dcomp.lib ole32.lib uuid.lib advapi32.lib "
		"shell32.lib imm32.lib winmm.lib windowscodecs.lib "
		"ws2_32.lib secur32.lib crypt32.lib bcrypt.lib iphlpapi.lib\n");
	ss_add(mk, "LIBS_WIN = /nologo /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF "
		"/NODEFAULTLIB /Brepro /ENTRY:startup /MANIFEST:NO\n\n");
	ss_add(mk, "!IF EXIST(\"build\\headers.mk\")\n!INCLUDE build\\headers.mk\n!ENDIF\n\n");
	ss_add(mk, "TARGET = $(BIN)\\"); ss_add(mk, exeName); ss_add(mk, ".exe\n\n");

	ss_add(mk, "APP_OBJS = $(OBJ)\\app.obj");
	for (i = 0; i < genCount; i++) {
		ss_add(mk, " $(OBJ)\\"); ss_add(mk, genObjs[i]); ss_add(mk, ".obj");
	}
	ss_add(mk, "\nCUI_OBJS =");
	for (i = 0; i < srcCount; i++) {
		ss_add(mk, " $(OBJ)\\"); ss_add(mk, srcs[i].name); ss_add(mk, ".obj");
	}
	for (i = 0; i < (int)(sizeof(kNetSources) / sizeof(kNetSources[0])); i++) {
		ss_add(mk, " $(OBJ)\\"); ss_add(mk, kNetSources[i].name);
		ss_add(mk, ".obj");
	}
	if (hasMd) {
		for (i = 0; i < (int)(sizeof(kMdSources) / sizeof(kMdSources[0])); i++) {
			ss_add(mk, " $(OBJ)\\"); ss_add(mk, kMdSources[i].name);
			ss_add(mk, ".obj");
		}
	}
	if (hasWeb) {
		for (i = 0; i < (int)(sizeof(kWebSources) / sizeof(kWebSources[0])); i++) {
			ss_add(mk, " $(OBJ)\\"); ss_add(mk, kWebSources[i].name);
			ss_add(mk, ".obj");
		}
	}
	ss_add(mk, "\n\nall: $(TARGET)");
	if (hasWeb) ss_add(mk, " $(BIN)\\WebView2Loader.dll");
	ss_add(mk, "\n\n");

	ss_add(mk, "# Custom D2D effect shader: compiled offline into a byte array.\n");
	ss_add(mk, "build\\grain_cso.h: \"$(CUI_ROOT)\\src\\gfx\\grain.hlsl\"\n"
		"\t@\"$(FXC)\" /nologo /T ps_4_0 /E main /Fh $@ /Vn g_grainCso $**\n\n");
	for (i = 0; i < srcCount; i++) scaf_emit_rule(mk, &srcs[i]);
	for (i = 0; i < (int)(sizeof(kNetSources) / sizeof(kNetSources[0])); i++)
		scaf_emit_rule(mk, &kNetSources[i]);
	if (hasMd)
		for (i = 0; i < (int)(sizeof(kMdSources) / sizeof(kMdSources[0])); i++)
			scaf_emit_rule(mk, &kMdSources[i]);
	if (hasWeb)
		for (i = 0; i < (int)(sizeof(kWebSources) / sizeof(kWebSources[0])); i++)
			scaf_emit_rule(mk, &kWebSources[i]);
	if (hasWeb) {
		ss_add(mk, "# WebView2Loader.dll 必须与 exe 同目录 (APPLICATION_DIR 加载).\n"
			"$(BIN)\\WebView2Loader.dll: "
			"\"$(CUI_ROOT)\\third_party\\webview2\\x64\\WebView2Loader.dll\"\n"
			"\t@if not exist \"$(BIN)\" mkdir \"$(BIN)\"\n"
			"\t@echo [app] WebView2Loader.dll\n"
			"\t@copy /y $** $@ >NUL\n\n");
	}

	ss_add(mk, "$(OBJ)\\app.obj: app.c app.h $(APP_HEADERS) $(HEADERS) build.mk\n"
		"\t@echo [app] app.c\n\t@cl $(CFLAGS) app.c /Fo$@\n\n");
	for (i = 0; i < genCount; i++) {
		ss_addf(mk, "$(OBJ)\\%s.obj: \"%s\" $(APP_HEADERS) $(HEADERS) build.mk\n",
			genObjs[i], genSrcs[i]);
		ss_addf(mk, "\t@echo [app] %s\n\t@cl $(CFLAGS) \"%s\" /Fo$@\n\n",
			genSrcs[i], genSrcs[i]);
	}
	ss_add(mk, "$(OBJ)\\app.res: res\\app.rc res\\app.ico\n"
		"\t@echo [app] res\\app.rc\n\t@rc /nologo /fo $@ res\\app.rc\n\n");
	ss_add(mk, "$(TARGET): $(APP_OBJS) $(CUI_OBJS) $(OBJ)\\app.res\n"
		"\t@echo [app] link\n"
		"\t@link $(LIBS_WIN) /OUT:$@ $** $(LIBS)\n\n");
	ss_add(mk, "clean:\n"
		"\t-@if exist \"$(OBJ)\" rmdir /s /q \"$(OBJ)\"\n"
		"\t-@if exist \"$(BIN)\" rmdir /s /q \"$(BIN)\"\n");
}

/* ── build.cmd / README ────────────────────────────────────────────── */

static void scaf_build_cmd(ScStr *b, const char *exeName)
{
	ss_add(b, "@ECHO OFF\n"
		"REM Generated CUI application build script. Build the app with MSVC x64.\n"
		"SETLOCAL EnableDelayedExpansion\nCD /D \"%~dp0\"\n\n"
		"SET \"VCVARS=\"\n"
		"FOR %%V IN (18,2022,2019) DO (\n"
		"    IF NOT DEFINED VCVARS IF EXIST \"C:\\Program Files\\Microsoft Visual Studio\\%%V\\Community\\VC\\Auxiliary\\Build\\vcvarsall.bat\" SET \"VCVARS=C:\\Program Files\\Microsoft Visual Studio\\%%V\\Community\\VC\\Auxiliary\\Build\\vcvarsall.bat\"\n"
		"    IF NOT DEFINED VCVARS IF EXIST \"C:\\Program Files\\Microsoft Visual Studio\\%%V\\Professional\\VC\\Auxiliary\\Build\\vcvarsall.bat\" SET \"VCVARS=C:\\Program Files\\Microsoft Visual Studio\\%%V\\Professional\\VC\\Auxiliary\\Build\\vcvarsall.bat\"\n"
		"    IF NOT DEFINED VCVARS IF EXIST \"C:\\Program Files\\Microsoft Visual Studio\\%%V\\Enterprise\\VC\\Auxiliary\\Build\\vcvarsall.bat\" SET \"VCVARS=C:\\Program Files\\Microsoft Visual Studio\\%%V\\Enterprise\\VC\\Auxiliary\\Build\\vcvarsall.bat\"\n"
		")\n"
		"IF NOT DEFINED VCVARS (\n"
		"    ECHO [app] vcvarsall.bat not found - install Visual Studio C++ tools\n"
		"    EXIT /B 1\n)\n"
		"CALL \"%VCVARS%\" x64 >NUL\n"
		"IF ERRORLEVEL 1 (\n    ECHO [app] failed to load VS environment\n    EXIT /B 1\n)\n\n"
		"IF NOT DEFINED CUI_ROOT IF EXIST cui_root.txt FOR /F \"usebackq delims=\" %%R IN (\"cui_root.txt\") DO SET \"CUI_ROOT=%%R\"\n"
		"IF NOT DEFINED CUI_ROOT SET \"CUI_ROOT=cui\"\n"
		"IF NOT EXIST \"%CUI_ROOT%\\src\\ui\\ui_app.h\" (\n"
		"    ECHO [app] bad CUI_ROOT - missing src\\ui\\ui_app.h: %CUI_ROOT%\n"
		"    EXIT /B 1\n)\n\n"
		"IF NOT EXIST bin MKDIR bin\nIF NOT EXIST build MKDIR build\n"
		"IF NOT EXIST build\\obj MKDIR build\\obj\n\n"
		"SET \"FXC=%WindowsSdkVerBinPath%x64\\fxc.exe\"\n"
		"IF NOT EXIST \"%FXC%\" (\n"
		"    ECHO [app] fxc.exe not found - install Windows SDK\n"
		"    EXIT /B 1\n)\n\n"
		"SET \"HDRS=\"\n"
		"FOR /R \"%CUI_ROOT%\\src\" %%H IN (*.h *.hpp) DO SET \"HDRS=!HDRS! %%H\"\n"
		"SET \"AHDRS=\"\n"
		"FOR /R . %%H IN (*.h *.hpp) DO SET \"AHDRS=!AHDRS! %%H\"\n"
		"> \"build\\headers.mk\" ECHO HEADERS =!HDRS!\n"
		">> \"build\\headers.mk\" ECHO APP_HEADERS =!AHDRS!\n\n"
		"nmake /NOLOGO /f build.mk \"CUI_ROOT=%CUI_ROOT%\" \"FXC=%FXC%\" || GOTO :err\n\n"
		"dumpbin /imports \"bin\\");
	ss_add(b, exeName);
	ss_add(b, ".exe\" | findstr /i \"msvcrt ucrtbase api-ms-win-crt\" >NUL\n"
		"IF ERRORLEVEL 1 (ECHO [OK] no CRT dependency) ELSE (\n"
		"    ECHO [app] CRT dependency detected - 0CRT build broken\n    GOTO :err\n)\n"
		"ECHO === BUILD OK ===\n"
		"FOR %%I IN (\"bin\\");
	ss_add(b, exeName);
	ss_add(b, ".exe\") DO ECHO Output: %%~fI (%%~zI bytes)\n"
		"EXIT /B 0\n\n"
		":err\nECHO === BUILD FAILED ===\nEXIT /B 1\n");
}

static void scaf_readme(ScStr *r, const char *exeName, const char *header,
	int kind)
{
	ss_addf(r, "# %s\n\nCUI 应用工程.\n\n", exeName);
	ss_add(r, "## 构建\n\n```\nbuild.cmd\n```\n\n"
		"需要 Visual Studio 2019/2022/2026 (x64) 与 Windows SDK.\n"
		"CUI 源码自包含在工程 `cui/` (生成时拷入, 重新生成按 mtime 同步);\n"
		"环境变量 `CUI_ROOT` 或本目录 `cui_root.txt` 可覆盖.\n"
		"增量: CUI 源只依赖 `HEADERS`(CUI 头), 本工程源依赖 `APP_HEADERS`;\n"
		"UI 定义刷新 `.ui.h` 只重编 `app.obj` 与 `gen_*.obj`.\n\n");
	ss_add(r, "## 文件\n\n"
		"- `app.c` / `app.h`: 手写 (WinMain、事件函数); 重新生成不覆盖.\n");
	ss_addf(r, "- `%s`: 由 UI 定义生成; 重新生成会覆盖, 不要手改.\n", header);
	ss_add(r, "- `build.mk` / `build.cmd`: 构建图; 已存在时脚手架不覆盖.\n"
		"- `cui/`: 自包含 CUI 源/头/着色器 (重新生成时同步).\n"
		"- `res/`: 图标与资源; Image/QR 引用的本地文件拷入此处, 路径相对 exe.\n\n");
	ss_add(r, "## 扩展\n\n"
		"- 事件: UI 定义里的 onClick/onChange 会生成 `on_<action>` 空桩; "
		"生成的 `.ui.c` 在对应组件触发处内联直调 `on_<action>(user, nodeId)`, "
		"不查事件名、无运行期绑定; 不同组件可用同名 action 共享一份实现.\n"
		"- 改 UI: 修改 .cui 后重新生成, `.ui.*` 会更新.\n"
		"- 新源文件: 加入 `build.mk` 的 `APP_OBJS` 并补一条编译规则.\n\n");
	if (kind == D_SCAFFOLD_UI_NET)
		ss_add(r, "UiNet: `UiNet_Create/Destroy` 与所有回调都在 GUI 线程; "
			"`UiApp_Run` 已进入 alertable 等待.\n");
}

/* ── 主流程 ────────────────────────────────────────────────────────── */

int d_scaffold_dir_from_file(const wchar_t *cuiPath, wchar_t *out, int cap)
{
	int i, cut = -1;
	if (!out || cap < 2) return -1;
	out[0] = 0;
	if (!cuiPath || !cuiPath[0]) return -1;
	for (i = 0; cuiPath[i]; i++)
		if (cuiPath[i] == L'\\' || cuiPath[i] == L'/') cut = i;
	if (cut < 0) {
		out[0] = L'.';
		out[1] = 0;
		return 0;
	}
	if (cut >= cap - 1) return -1;
	for (i = 0; i <= cut; i++) out[i] = cuiPath[i];
	out[cut + 1] = 0;
	/* 去掉末尾分隔符; 盘符根 "C:\" 保留. */
	if (cut > 0 && (out[cut] == L'\\' || out[cut] == L'/') &&
	    !(cut == 2 && out[1] == L':'))
		out[cut] = 0;
	return 0;
}

int d_scaffold_name_from_file(const wchar_t *cuiPath, char *out, int cap)
{
	int i, start = 0, end = -1, n;
	if (!out || cap <= 0) return -1;
	out[0] = 0;
	if (!cuiPath || !cuiPath[0]) return -1;
	for (i = 0; cuiPath[i]; i++) {
		if (cuiPath[i] == L'\\' || cuiPath[i] == L'/') start = i + 1;
		if (cuiPath[i] == L'.') end = i;
	}
	if (end < start) end = i;
	n = end - start;
	if (n <= 0) return -1;
	n = WideCharToMultiByte(CP_UTF8, 0, cuiPath + start, n, out, cap - 1,
		NULL, NULL);
	if (n <= 0) return -1;
	out[n] = 0;
	return 0;
}

int d_scaffold_generate(const UiFormDoc *doc, const wchar_t *dir,
	const char *name, const wchar_t *cuiRoot, int kind,
	char *report, int cap)
{
	ScStr appC, appH, mk, cmd, readme, ign, rc;
	int i, wrote = 0, skipped = 0, hostIdx = -1, ok = 1, migrated = 0;
	int migratedBuild = 0;
	int patchedStubs = 0;
	int genCount = 0, genCap = 0, genWritten = 0;
	int hasMd = 0, hasWeb = 0, winN = 0;
	int *wins = NULL;
	ScafEv *evs = NULL;
	int evCount = 0;
	char **genSrcs = NULL, **genObjs = NULL;
	char *exeName = NULL, *header = NULL, *initName = NULL, *drawName = NULL;
	wchar_t *resDir = NULL, *path = NULL;
	wchar_t *iconSrc = NULL, *iconDst = NULL, *iconRoot = NULL;
	char rbuf[256];

	ss_init(&appC); ss_init(&appH); ss_init(&mk); ss_init(&cmd);
	ss_init(&readme); ss_init(&ign); ss_init(&rc);
	if (report && cap > 0) report[0] = 0;
	if (!doc || !dir || !dir[0]) return -1;
	if (kind != D_SCAFFOLD_UI && kind != D_SCAFFOLD_UI_NET) {
		if (report) snprintf(report, cap, "未知脚手架类型: %d", kind);
		return -1;
	}
	if (!cuiRoot || !cuiRoot[0]) {
		if (report) snprintf(report, cap, "CUI_ROOT 为空");
		return -1;
	}
	iconRoot = scaf_join(cuiRoot, L"src\\ui\\ui_app.h");
	iconSrc = scaf_join(cuiRoot, L"res\\cui_app.ico");
	if (!iconRoot || !iconSrc || !scaf_exists(iconRoot) || !scaf_exists(iconSrc)) {
		if (report) snprintf(report, cap, "CUI_ROOT 无效 (缺 ui_app.h 或 cui_app.ico)");
		sc_free(iconRoot); sc_free(iconSrc);
		return -1;
	}
	sc_free(iconRoot);
	iconRoot = NULL;

	scaf_doc_flags(doc, &hasMd, &hasWeb);
	if (doc->hostCount > 0) {
		wins = (int *)sc_alloc((size_t)doc->hostCount * sizeof(*wins));
		if (!wins) {
			if (report) snprintf(report, cap, "内存不足");
			sc_free(iconSrc);
			return -1;
		}
		for (i = 0; i < doc->hostCount; i++) {
			if (doc->hosts[i].kind != UI_FH_WINDOW) continue;
			if (doc->hosts[i].view < 0) continue;
			wins[winN++] = i;
		}
	}
	if (winN <= 0) {
		if (report) snprintf(report, cap, "没有可用的 Window 宿主 (需要挂载视图)");
		sc_free(iconSrc); sc_free(wins);
		return -1;
	}
	hostIdx = wins[0];
	exeName = scaf_name_alloc(name && name[0] ? name : doc->name, "app");

	{
		const UiFormHost *hs = &doc->hosts[hostIdx];
		char *prefix, *hsym;
		if (hs->group >= 0 && hs->group < doc->groupCount) {
			const UiFormGroup *g = &doc->groups[hs->group];
			prefix = scaf_sym_alloc(g->symbolPrefix[0] ? g->symbolPrefix : g->id);
			if (g->outputH[0]) {
				header = sc_strdup(g->outputH);
			} else {
				ScStr h;
				ss_init(&h);
				ss_add(&h, g->id ? g->id : "group");
				ss_add(&h, ".ui.h");
				header = h.p;
			}
		} else {
			ScStr h;
			prefix = scaf_sym_alloc(hs->id);
			ss_init(&h);
			ss_add(&h, prefix ? prefix : "host");
			ss_add(&h, ".ui.h");
			header = h.p;
		}
		hsym = scaf_sym_alloc(hs->id);
		if (!prefix || !hsym || !header) {
			sc_free(prefix); sc_free(hsym);
			ok = 0;
		} else {
			ScStr n;
			ss_init(&n);
			ss_add(&n, prefix); ss_add(&n, "_"); ss_add(&n, hsym);
			ss_add(&n, "_Init");
			initName = n.p;
			ss_init(&n);
			ss_add(&n, prefix); ss_add(&n, "_"); ss_add(&n, hsym);
			ss_add(&n, "_Draw");
			drawName = n.p;
			sc_free(prefix); sc_free(hsym);
		}
	}

	/* 生成组/独立宿主的 .ui.c 清单 (与 UiDesign_GenerateAll 同规则). */
	genCap = doc->groupCount + doc->hostCount;
	if (genCap > 0) {
		genSrcs = (char **)sc_alloc((size_t)genCap * sizeof(*genSrcs));
		genObjs = (char **)sc_alloc((size_t)genCap * sizeof(*genObjs));
		if (!genSrcs || !genObjs) ok = 0;
	}
	for (i = 0; ok && i < doc->groupCount; i++) {
		const UiFormGroup *g = &doc->groups[i];
		ScStr s, o;
		char *sym = scaf_sym_alloc(g->id);
		ss_init(&s);
		if (g->outputC[0]) ss_add(&s, g->outputC);
		else { ss_add(&s, g->id ? g->id : "group"); ss_add(&s, ".ui.c"); }
		ss_init(&o);
		ss_add(&o, "gen_"); ss_add(&o, sym ? sym : "group");
		sc_free(sym);
		genSrcs[genCount] = s.p;
		genObjs[genCount] = o.p;
		genCount++;
	}
	for (i = 0; ok && i < doc->hostCount; i++) {
		const UiFormHost *hs = &doc->hosts[i];
		ScStr s, o;
		char *sym;
		if (hs->group >= 0) continue;
		sym = scaf_sym_alloc(hs->id);
		ss_init(&s);
		ss_add(&s, sym ? sym : "host"); ss_add(&s, ".ui.c");
		ss_init(&o);
		ss_add(&o, "gen_"); ss_add(&o, sym ? sym : "host");
		sc_free(sym);
		genSrcs[genCount] = s.p;
		genObjs[genCount] = o.p;
		genCount++;
	}
	if (!exeName || !header || !initName || !drawName || !ok) {
		if (report) snprintf(report, cap, "脚手架名称/宿主解析失败");
		goto fail;
	}

	if (!scaf_mkdirs(dir)) {
		if (report) snprintf(report, cap, "无法创建输出目录");
		goto fail;
	}
	resDir = scaf_join(dir, L"res");
	if (!resDir || !scaf_mkdirs(resDir)) {
		if (report) snprintf(report, cap, "无法创建 res 目录");
		goto fail;
	}

	/* 本地资源: 拷入 res/ 并改写路径 (克隆文档, 不污染设计态). */
	if (scaf_has_local_res(doc)) {
		UiFormDoc clone;
		char *json = UiDesign_ToJson(doc);
		UiDesign_Init(&clone);
		if (!json || !UiDesign_FromJson(&clone, json)) {
			sc_free(json);
			UiDesign_Free(&clone);
			if (report) snprintf(report, cap, "克隆文档失败 (资源重定位)");
			goto fail;
		}
		sc_free(json);
		scaf_relocate_res(&clone, dir, resDir, &wrote, &skipped);
		genWritten = UiDesign_GenerateAll(&clone, dir, rbuf, sizeof(rbuf));
		UiDesign_Free(&clone);
	} else {
		genWritten = UiDesign_GenerateAll(doc, dir, rbuf, sizeof(rbuf));
	}
	if (genWritten < 0) {
		if (report) snprintf(report, cap, "生成 .ui.c/.h 失败");
		goto fail;
	}
	wrote += genWritten;

	/* 自包含: build.mk 引用的 CUI 源/头/着色器拷入工程 cui/. */
	if (!scaf_vendor_cui(dir, cuiRoot, hasMd, hasWeb, &wrote, &skipped)) {
		if (report) snprintf(report, cap, "拷贝 CUI 源到工程 cui/ 失败");
		goto fail;
	}

	/* app.c/app.h */
	{
		const UiFormHost *hs = &doc->hosts[hostIdx];
		const UiFormView *v = hs->view >= 0 && hs->view < doc->viewCount
			? &doc->views[hs->view] : NULL;
		int w = (int)(hs->w > 0 ? hs->w : (v && v->w > 0 ? v->w : 800));
		int h = (int)(hs->h > 0 ? hs->h : (v && v->h > 0 ? v->h : 540));
		const char *title = hs->title && hs->title[0] ? hs->title
			: hs->name && hs->name[0] ? hs->name : "CUI App";
		ss_init(&appC);
		evs = scaf_collect_events(doc, &evCount);
		if (winN > 1)
			scaf_app_multi_c(&appC, header, kind, evs, evCount, doc, wins, winN);
		else
			scaf_app_c(&appC, header, initName, drawName, title, w, h, hs->theme,
				kind, evs, evCount, doc, hostIdx);
		ss_init(&appH);
		ss_add(&appH, "#ifndef APP_H\n#define APP_H\n\n"
			"typedef struct App App;\n\n"
			"/* app.c 持有应用状态; 业务模块通过它访问 UI 与弹层管理器. */\n"
			"App *App_Get(void);\n\n#endif\n");
		path = scaf_join(dir, L"app.c");
		if (!path) ok = 0;
		else if (scaf_exists(path)) {
			char *old = scaf_read_all(path);
			if (old && strstr(old, "UiDesignInstance")) {
				/* 旧解释式壳层与编译式生成不兼容: 备份后整体重写. */
				scaf_backup_file(path, old);
				sc_free(old);
				if (!scaf_put(&appC, path, 1, &wrote, &skipped)) ok = 0;
				else migrated = 1;
			} else {
				int mig;
				sc_free(old);
				mig = scaf_migrate_app_c(path, doc);
				if (mig < 0) ok = 0;
				else if (mig > 0) { wrote++; migrated = 1; }
				else {
					int patched = scaf_patch_app_stubs(path, evs, evCount);
					if (patched < 0) ok = 0;
					else if (patched > 0) { wrote++; patchedStubs = 1; }
					else skipped++;
				}
			}
		} else if (!scaf_put(&appC, path, 0, &wrote, &skipped)) ok = 0;
		sc_free(path); path = NULL;
		path = scaf_join(dir, L"app.h");
		if (!path || !scaf_put(&appH, path, 0, &wrote, &skipped)) ok = 0;
		sc_free(path); path = NULL;
	}

	/* build.mk / build.cmd */
	ss_init(&mk);
	scaf_build_mk(&mk, exeName, genSrcs, genObjs, genCount, hasMd, hasWeb);
	ss_init(&cmd);
	scaf_build_cmd(&cmd, exeName);
	{
		wchar_t *mkPath = scaf_join(dir, L"build.mk");
		wchar_t *cmdPath = scaf_join(dir, L"build.cmd");
		int mkNew = 0, mm;
		if (!mkPath || !cmdPath) ok = 0;
		else if (scaf_exists(mkPath) &&
			scaf_legacy_build_files(mkPath, cmdPath)) {
			char *old = scaf_read_all(mkPath);
			if (old) scaf_backup_file(mkPath, old);
			sc_free(old);
			old = scaf_read_all(cmdPath);
			if (old) scaf_backup_file(cmdPath, old);
			sc_free(old);
			if (!scaf_put(&mk, mkPath, 1, &wrote, &skipped) ||
			    !scaf_put(&cmd, cmdPath, 1, &wrote, &skipped)) ok = 0;
			else migratedBuild = 1;
		} else {
			mm = scaf_exists(mkPath) ? scaf_migrate_build_mk(mkPath) : 1;
			if (mm < 0) ok = 0;
			else {
				if (mm > 0) mkNew = 1;
				if (!scaf_exists(mkPath)) {
					if (!scaf_put(&mk, mkPath, 0, &wrote, &skipped)) ok = 0;
				} else if (scaf_exists(mkPath) && mm == 0) {
					skipped++;
				} else if (mm > 0) {
					wrote++;
					migratedBuild = 1;
				}
				if (scaf_exists(cmdPath)) {
					if (mkNew) {
						int cm = scaf_migrate_build_cmd(cmdPath);
						if (cm < 0) ok = 0;
						else if (cm > 0) { wrote++; migratedBuild = 1; }
						else skipped++;
					} else skipped++;
				} else if (!scaf_put(&cmd, cmdPath, 0, &wrote, &skipped)) {
					ok = 0;
				}
			}
		}
		sc_free(mkPath);
		sc_free(cmdPath);
	}

	/* README / .gitignore / res */
	ss_init(&readme);
	scaf_readme(&readme, exeName, header, kind);
	path = scaf_join(dir, L"README.md");
	if (!path || !scaf_put(&readme, path, 0, &wrote, &skipped)) ok = 0;
	sc_free(path); path = NULL;

	ss_init(&ign);
	ss_add(&ign, "build/\nbin/\n*.obj\n");
	path = scaf_join(dir, L".gitignore");
	if (!path || !scaf_put(&ign, path, 0, &wrote, &skipped)) ok = 0;
	sc_free(path); path = NULL;

	ss_init(&rc);
	ss_add(&rc, "// Generated CUI application resource script.\n\n1 ICON \"app.ico\"\n");
	path = scaf_join(resDir, L"app.rc");
	if (!path || !scaf_put(&rc, path, 0, &wrote, &skipped)) ok = 0;
	sc_free(path); path = NULL;

	iconDst = scaf_join(resDir, L"app.ico");
	if (!iconDst || !scaf_copy(iconSrc, iconDst, &wrote, &skipped)) ok = 0;

	if (!ok) {
		if (report) snprintf(report, cap, "脚手架写入失败");
		goto fail;
	}
	if (report) snprintf(report, cap, "%s: %d 文件 (写入 %d, 跳过 %d)%s%s%s",
		exeName, wrote + skipped, wrote, skipped,
		migrated ? "; app.c 已迁移 (事件/标题)" : "",
		patchedStubs ? "; app.c 已补事件桩" : "",
		migratedBuild ? "; build 已迁移" : "");
	ok = wrote + skipped;
	goto done;

fail:
	ok = -1;
done:
	sc_free(iconSrc); sc_free(iconDst); sc_free(wins);
	sc_free(resDir); sc_free(path);
	sc_free(exeName); sc_free(header); sc_free(initName); sc_free(drawName);
	scaf_free_events(evs, evCount);
	if (genSrcs) {
		for (i = 0; i < genCount; i++) sc_free(genSrcs[i]);
		sc_free(genSrcs);
	}
	if (genObjs) {
		for (i = 0; i < genCount; i++) sc_free(genObjs[i]);
		sc_free(genObjs);
	}
	ss_free(&appC); ss_free(&appH); ss_free(&mk); ss_free(&cmd);
	ss_free(&readme); ss_free(&ign); ss_free(&rc);
	return ok;
}