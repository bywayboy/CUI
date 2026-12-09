/*
 * gen_api_index.c - 构建期工具: 扫描公开头文件, 生成 samples\gallery_index_data.c
 *
 *   cui_gen_api [--out <path>] [--check] [--dump <header 相对 src/>]
 *   在仓库根目录运行; 头文件按 src\ 相对路径读取。
 *
 * 用库内 UiCSymbolIndex 解析头文件, 只保留公开声明, 按 头文件/前缀 → 画廊页
 * 映射盖章, 输出确定性排序的符号表。--check 只比对不写盘 (漂移门禁)。
 *
 * 0CRT: 入口 startup, 内存走 crtstub + heap (与 tools\zip_pack.c 同约定)。
 */
#include <windows.h>
#include <stdint.h>
#include <string.h>
#include <stdarg.h>

#include "ui/ui_c_symbols.h"
#include "gallery_docs.h"
#include "gallery_index.h"

void *malloc(size_t n);
void *realloc(void *p, size_t n);
void free(void *p);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
char *strcpy(char *d, const char *s);
int sprintf(char *buf, const char *fmt, ...);
void __security_init_cookie(void);

static void out_(const char *s)
{
	DWORD n = 0;
	WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)strlen(s), &n, NULL);
}

/* ── 字符串缓冲 ─────────────────────────────────────────────────────── */

typedef struct Buf {
	char *p;
	size_t len, cap;
	int failed;
} Buf;

static int buf_reserve(Buf *b, size_t need)
{
	size_t cap = b->cap ? b->cap : 8192;
	char *np;
	while (cap < b->len + need + 1) {
		if (cap > SIZE_MAX / 2) { b->failed = 1; return 0; }
		cap *= 2;
	}
	if (cap == b->cap) return 1;   /* 已经够用, 不必扩容 */
	np = (char *)realloc(b->p, cap);
	if (!np) { b->failed = 1; return 0; }
	b->p = np; b->cap = cap;
	return 1;
}

static void buf_add(Buf *b, const char *s)
{
	size_t n = strlen(s);
	if (!buf_reserve(b, n)) return;
	memcpy(b->p + b->len, s, n);
	b->len += n;
	b->p[b->len] = 0;
}

static void buf_addf(Buf *b, const char *fmt, long v)
{
	char tmp[64];
	sprintf(tmp, fmt, v);
	buf_add(b, tmp);
}

/* ── 文件读取 ───────────────────────────────────────────────────────── */

static char *read_file(const wchar_t *path, size_t *outLen)
{
	HANDLE h;
	LARGE_INTEGER sz;
	char *buf;
	DWORD got = 0;

	h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL,
		OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (h == INVALID_HANDLE_VALUE) return NULL;
	if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 ||
	    sz.QuadPart > (int64_t)64 * 1024 * 1024) {
		CloseHandle(h); return NULL;
	}
	buf = (char *)malloc((size_t)sz.QuadPart + 1);
	if (!buf) { CloseHandle(h); return NULL; }
	if (!ReadFile(h, buf, (DWORD)sz.QuadPart, &got, NULL) ||
	    got != (DWORD)sz.QuadPart) {
		free(buf); CloseHandle(h); return NULL;
	}
	CloseHandle(h);
	buf[got] = 0;
	if (outLen) *outLen = got;
	return buf;
}

/* 跳过 UTF-8 BOM (就地前移指针) */
static char *strip_bom(char *t)
{
	if ((unsigned char)t[0] == 0xEF && (unsigned char)t[1] == 0xBB &&
	    (unsigned char)t[2] == 0xBF) return t + 3;
	return t;
}

static int line_is(const char *s, int len, const char *want)
{
	while (len > 0 && (*s == ' ' || *s == '\t')) { s++; len--; }
	while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' ||
	    s[len - 1] == '\r')) len--;
	if ((int)strlen(want) != len) return 0;
	/* 行缓冲区不以 NUL 结尾: 按长度比较, 不能用 strcmp */
	return strncmp(s, want, (size_t)len) == 0;
}

/*
 * UiCSymbolIndex 不认 C++ 守卫块: `extern "C" {` 之后的顶层声明会全部丢失
 * (静态内联函数体不受影响, 已验证)。这里把守卫的 { 与配对的 } 就地抹成
 * 空白——保留字符偏移, 行号仍然准确。计数器保证只抹掉守卫的那一对括号,
 * 结构体/枚举/函数体的 } 不受影响。
 */
static void strip_extern_c(char *t)
{
	char *p = t;
	int open = 0, close = 0;

	while (*p) {
		char *eol = strchr(p, '\n');
		int len = eol ? (int)(eol - p) : (int)strlen(p);
		int i;
		if (line_is(p, len, "extern \"C\" {")) {
			for (i = 0; i < len; i++) p[i] = ' ';
			open++;
		} else if (open > close && line_is(p, len, "}")) {
			for (i = 0; i < len; i++) p[i] = ' ';
			close++;
		}
		if (!eol) break;
		p = eol + 1;
	}
}

/* ── 头文件 → 画廊页映射 ────────────────────────────────────────────── */

typedef struct HeaderMap { const char *header; int page; } HeaderMap;

static const HeaderMap kHeaderMap[] = {
	{ "net/ui_net.h",          PG_NET },
	{ "net/ui_udp.h",          PG_UDP },
	{ "net/ui_ws_server.h",    PG_WSSRV },
	{ "net/net_base.h",        PG_NET },
	{ "ui/ui_app.h",           PG_APP },
	{ "ui/ui_widgets.h",       PG_BUTTON },
	{ "ui/ui_controls.h",      PG_BUTTON },
	{ "ui/ui_button_group.h",  PG_BGROUP },
	{ "ui/ui_icon.h",          PG_ICON },
	{ "ui/ui_input.h",         PG_INPUT },
	{ "ui/ui_textarea.h",      PG_TEXTAREA },
	{ "ui/ui_code_edit.h",     PG_CODEEDIT },
	{ "ui/ui_select.h",        PG_SELECT },
	{ "ui/ui_datepicker.h",    PG_DATEPICKER },
	{ "ui/ui_datetime.h",      PG_DATEPICKER },
	{ "ui/ui_color_select.h",  PG_COLORSEL },
	{ "ui/ui_tab.h",           PG_TABS },
	{ "ui/ui_nav.h",           PG_NAV },
	{ "ui/ui_scroll.h",        PG_SCROLL },
	{ "ui/ui_layout.h",        PG_LAYOUT },
	{ "ui/ui_dialog.h",        PG_DIALOG },
	{ "ui/ui_popup.h",         PG_DIALOG },
	{ "ui/ui_menu.h",          PG_MENU },
	{ "ui/ui_toast.h",         PG_TOAST },
	{ "ui/ui_tooltip.h",       PG_TOOLTIP },
	{ "ui/ui_loading.h",       PG_LOADING },
	{ "ui/ui_progress.h",      PG_PROGRESS },
	{ "ui/ui_ring_progress.h", PG_RINGPROGRESS },
	{ "ui/ui_image.h",         PG_IMAGE },
	{ "ui/ui_qrcode.h",        PG_QRCODE },
	{ "ui/ui_md.h",            PG_MARKDOWN },
	{ "ui/ui_theme.h",         PG_THEME },
	{ "ui/ui_svg_edit.h",      PG_SVGEDIT },
	{ "ui/ui_feecard.h",       PG_FEECARD },
	{ "ui/ui_webview.h",       PG_WEBVIEW },
	/* 尚无画廊页, 但纳入全局搜索 */
	{ "ui/ui_paint.h",         -1 },
	{ "ui/ui_types.h",         -1 },
	{ "ui/ui_context.h",       -1 },
	{ "ui/ui_ime.h",           -1 },
	{ "ui/ui_frame.h",         -1 },
	{ "ui/ui_timer.h",         -1 },
	{ "ui/ui_anim.h",          -1 },
	{ "ui/ui_theme_edit.h",    -1 },
	{ "ui/ui_code_completion.h", -1 },
};

#define HEADER_MAP_N ((int)(sizeof(kHeaderMap) / sizeof(kHeaderMap[0])))

/* 前缀覆盖: 同一头文件里按符号前缀归到更贴切的页 (先于头文件映射判定). */
typedef struct PrefixMap { const char *prefix; int page; } PrefixMap;

static const PrefixMap kPrefixMap[] = {
	{ "Ui_Grid",        PG_GRID },
	{ "Ui_Column",      PG_FLEX },
	{ "Ui_Row",         PG_FLEX },
	{ "Ui_Stack",       PG_FLEX },
	{ "Ui_Flex",        PG_FLEX },
	{ "Ui_ScrollView",  PG_SCROLL },
	{ "Ui_CodeEdit",    PG_CODEEDIT },
	{ "Ui_Markdown",    PG_MARKDOWN },
	{ "Ui_RingProgress", PG_RINGPROGRESS },
	{ "Ui_FeeCard",     PG_FEECARD },
	{ "Ui_SvgEdit",     PG_SVGEDIT },
	{ "Ui_WebView",     PG_WEBVIEW },
	{ "Ui_Pagination",  PG_PAGINATION },
	{ "Ui_ColorSelect", PG_COLORSEL },
	{ "Ui_DatePicker",  PG_DATEPICKER },
	{ "Ui_DateTime",    PG_DATEPICKER },
	{ "Ui_TextArea",    PG_TEXTAREA },
	{ "Ui_ButtonGroup", PG_BGROUP },
	{ "Ui_Button",      PG_BUTTON },
	{ "Ui_Nav",         PG_NAV },
	{ "Ui_Tab",         PG_TABS },
	{ "Ui_Select",      PG_SELECT },
	{ "Ui_Input",       PG_INPUT },
	{ "Ui_Checkbox",    PG_CHECKBOX },
	{ "Ui_Radio",       PG_RADIO },
	{ "Ui_Switch",      PG_SWITCH },
	{ "Ui_Slider",      PG_SLIDER },
	{ "Ui_Progress",    PG_PROGRESS },
	{ "Ui_Toast",       PG_TOAST },
	{ "Ui_Tooltip",     PG_TOOLTIP },
	{ "Ui_Loading",     PG_LOADING },
	{ "Ui_Dialog",      PG_DIALOG },
	{ "Ui_Menu",        PG_MENU },
	{ "Ui_Popup",       PG_DIALOG },
	{ "Ui_Image",       PG_IMAGE },
	{ "Ui_QrCode",      PG_QRCODE },
	{ "Ui_Icon",        PG_ICON },
	{ "Ui_Theme",       PG_THEME },
};

#define PREFIX_MAP_N ((int)(sizeof(kPrefixMap) / sizeof(kPrefixMap[0])))

static int page_of(const char *header, const char *name)
{
	int i;
	for (i = 0; i < PREFIX_MAP_N; i++)
		if (strncmp(name, kPrefixMap[i].prefix, strlen(kPrefixMap[i].prefix)) == 0)
			return kPrefixMap[i].page;
	for (i = 0; i < HEADER_MAP_N; i++)
		if (strcmp(header, kHeaderMap[i].header) == 0)
			return kHeaderMap[i].page;
	return -1;
}

/* ── 宽 → UTF-8 ─────────────────────────────────────────────────────── */

static int wide_to_utf8(const wchar_t *w, char *out, int cap)
{
	int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL);
	if (n <= 0 || n > cap) return 0;
	return n - 1;
}

/* ── 符号表 ─────────────────────────────────────────────────────────── */

typedef struct Entry {
	char *name;
	char *sig;
	char *header;
	int line;
	int kind;
	int page;
} Entry;

static Entry *g_entries;
static int g_count, g_cap;

static int entry_add(const char *name, const char *sig, const char *header,
	int line, int kind, int page)
{
	Entry *p;
	if (g_count == g_cap) {
		int cap = g_cap ? g_cap * 2 : 512;
		p = (Entry *)realloc(g_entries, (size_t)cap * sizeof(*p));
		if (!p) return 0;
		g_entries = p; g_cap = cap;
	}
	p = &g_entries[g_count];
	p->name = (char *)malloc(strlen(name) + 1);
	p->sig = (char *)malloc(strlen(sig) + 1);
	p->header = (char *)malloc(strlen(header) + 1);
	if (!p->name || !p->sig || !p->header) return 0;
	strcpy(p->name, name);
	strcpy(p->sig, sig);
	strcpy(p->header, header);
	p->line = line; p->kind = kind; p->page = page;
	g_count++;
	return 1;
}

static int kind_of(int uiKind)
{
	switch (uiKind) {
	case UI_CSYM_FUNCTION: return GAPI_FN;
	case UI_CSYM_STRUCT:   return GAPI_STRUCT;
	case UI_CSYM_UNION:   return GAPI_UNION;
	case UI_CSYM_ENUM:    return GAPI_ENUM;
	case UI_CSYM_TYPEDEF: return GAPI_TYPEDEF;
	default:              return -1;
	}
}

/* 收录: 头文件里的公开声明. 排除局部/参数/静态函数/函数体内变量. */
static int keep_symbol(const UiCSymbol *s)
{
	if (kind_of(s->kind) < 0) return 0;
	if (s->flags & (UI_CSYM_F_LOCAL | UI_CSYM_F_PARAMETER | UI_CSYM_F_STATIC))
		return 0;
	if (s->kind == UI_CSYM_VARIABLE) return 0;
	return 1;
}

/*
 * 取声明原文: 去注释 + 压缩空白。
 * 解析器的 signature 只有 "返回类型 + 名字", 参数被拆成独立记录, 对字典不够用;
 * declOffset..endOffset 覆盖完整原型 (含参数列表)。
 */
static char *slice_decl(const char *t, int len, int a, int b)
{
	char *out;
	int i, o = 0;
	if (a < 0 || b <= a || b > len) return NULL;
	out = (char *)malloc((size_t)(b - a + 1));
	if (!out) return NULL;
	for (i = a; i < b; ) {
		if (t[i] == '/' && i + 1 < b && t[i + 1] == '*') {
			i += 2;
			while (i + 1 < b && !(t[i] == '*' && t[i + 1] == '/')) i++;
			i += 2;
			continue;
		}
		if (t[i] == '/' && i + 1 < b && t[i + 1] == '/') {
			while (i < b && t[i] != '\n') i++;
			continue;
		}
		if (t[i] == '"' || t[i] == '\'') {
			char q = t[i];
			out[o++] = t[i++];
			while (i < b && t[i] != q) {
				if (t[i] == '\\' && i + 1 < b) out[o++] = t[i++];
				if (i < b) out[o++] = t[i++];
			}
			if (i < b) out[o++] = t[i++];
			continue;
		}
		if (t[i] == ' ' || t[i] == '\t' || t[i] == '\r' || t[i] == '\n') {
			out[o++] = ' ';
			while (i < b && (t[i] == ' ' || t[i] == '\t' ||
			    t[i] == '\r' || t[i] == '\n')) i++;
			continue;
		}
		out[o++] = t[i++];
	}
	while (o > 0 && out[o - 1] == ' ') o--;
	out[o] = 0;
	return out;
}

/*
 * 宽缓冲切片 → UTF-8 → 去注释/压空白。
 * 解析器内部按 wchar 计偏移, 直接切在 UTF-8 窄串上会因中文错位。
 */
static char *slice_decl_wide(const wchar_t *w, int wlen, int a, int b)
{
	wchar_t *tmp;
	char *raw, *clean;
	int n;
	if (!w || a < 0 || b <= a || b > wlen) return NULL;
	tmp = (wchar_t *)malloc((size_t)(b - a + 1) * sizeof(wchar_t));
	if (!tmp) return NULL;
	memcpy(tmp, w + a, (size_t)(b - a) * sizeof(wchar_t));
	tmp[b - a] = 0;
	n = WideCharToMultiByte(CP_UTF8, 0, tmp, b - a, NULL, 0, NULL, NULL);
	if (n <= 0) { free(tmp); return NULL; }
	raw = (char *)malloc((size_t)n + 1);
	if (!raw) { free(tmp); return NULL; }
	WideCharToMultiByte(CP_UTF8, 0, tmp, b - a, raw, n, NULL, NULL);
	raw[n] = 0;
	free(tmp);
	clean = slice_decl(raw, n, 0, n);
	free(raw);
	return clean;
}

static int scan_header(const wchar_t *path, const char *relHeader, int *outKept)
{
	char *text, *raw;
	wchar_t *wtext = NULL;
	size_t textLen = 0;
	int wlen = 0, i, kept = 0;
	UiCSymbolIndex idx;

	raw = read_file(path, &textLen);
	if (!raw) return -1;
	text = strip_bom(raw);
	if (text != raw) textLen -= 3;
	strip_extern_c(text);

	wlen = MultiByteToWideChar(CP_UTF8, 0, text, (int)textLen, NULL, 0);
	if (wlen > 0) {
		wtext = (wchar_t *)malloc(((size_t)wlen + 1) * sizeof(wchar_t));
		if (wtext && MultiByteToWideChar(CP_UTF8, 0, text, (int)textLen,
		    wtext, wlen) != wlen) {
			free(wtext); wtext = NULL;
		}
	}
	if (wtext) wtext[wlen] = 0;

	UiCSymbolIndex_Init(&idx);
	if (!wtext || !UiCSymbolIndex_ParseWide(&idx, wtext, wlen)) {
		UiCSymbolIndex_Shutdown(&idx);
		free(wtext); free(raw);
		return -2;
	}
	for (i = 0; i < idx.count; i++) {
		const UiCSymbol *s = UiCSymbolIndex_At(&idx, i);
		char nameA[256], sigA[1200];
		char *sig;
		int owned = 1;
		if (!s || !keep_symbol(s)) continue;
		if (wide_to_utf8(s->name, nameA, (int)sizeof(nameA)) <= 0) continue;
		sig = slice_decl_wide(wtext, wlen, s->declOffset, s->endOffset);
		if (!sig) {
			if (wide_to_utf8(s->signature, sigA, (int)sizeof(sigA)) <= 0) continue;
			sig = sigA; owned = 0;
		}
		if (!entry_add(nameA, sig, relHeader, s->line, kind_of(s->kind),
		    page_of(relHeader, nameA))) { if (owned) free(sig); break; }
		if (owned) free(sig);
		kept++;
	}
	UiCSymbolIndex_Shutdown(&idx);
	free(wtext);
	free(raw);
	if (outKept) *outKept = kept;
	return kept;
}

/* ── 输出 ───────────────────────────────────────────────────────────── */

static const char *const kKindNames[5] = {
	"GAPI_FN", "GAPI_STRUCT", "GAPI_UNION", "GAPI_ENUM", "GAPI_TYPEDEF"
};

/*
 * 去掉 `typedef struct X { ... } X;` 里的裸 X 记录: 解析器会为标签与 typedef
 * 各记一条, 两条文本几乎相同, 字典里搜同一个名字会命中两行。
 * 只丢与同名 TYPEDEF 同头文件的标签记录; 标签名与 typedef 名不同的
 * (typedef struct impl {...} Pub;) 两条都留。
 */
static int drop_tag_record(int i)
{
	Entry *e = &g_entries[i];
	int k;
	if (e->kind != GAPI_STRUCT && e->kind != GAPI_UNION && e->kind != GAPI_ENUM)
		return 0;
	for (k = 0; k < g_count; k++) {
		Entry *o = &g_entries[k];
		if (o->kind != GAPI_TYPEDEF || k == i) continue;
		if (strcmp(o->header, e->header) != 0) continue;
		if (strcmp(o->name, e->name) == 0) return 1;
	}
	return 0;
}

static void emit_quoted(Buf *b, const char *s)
{
	const unsigned char *p = (const unsigned char *)s;
	buf_add(b, "\"");
	for (; *p; p++) {
		char one[2];
		if (*p == '"' || *p == '\\') { buf_add(b, "\\"); one[0] = (char)*p; one[1] = 0; buf_add(b, one); }
		else if (*p == '\n') buf_add(b, "\\n");
		else if (*p == '\t') buf_add(b, "\\t");
		else if (*p < 0x20) buf_addf(b, "\\x%02x", *p);
		else { one[0] = (char)*p; one[1] = 0; buf_add(b, one); }
	}
	buf_add(b, "\"");
}

static void emit_table(Buf *b)
{
	int i, n = 0;
	for (i = 0; i < g_count; i++) if (!drop_tag_record(i)) n++;
	buf_add(b,
		"/*\n"
		" * gallery_index_data.c - 自动生成, 请勿手改.\n"
		" *\n"
		" * 重新生成:  bin\\cui_gen_api.exe\n"
		" * 漂移校验:  bin\\cui_gen_api.exe --check\n"
		" *\n"
		" * 内容: 公开头文件的声明, 按 头文件映射顺序 + 文件内行号 排列 (确定性).\n"
		" * page = PG_* 或 -1 (所属模块尚无画廊页, 仍可被全局搜索命中).\n"
		" */\n"
		"#include \"gallery_index.h\"\n"
		"\n"
		"enum { kGalleryApiSymCountLit = ");
	buf_addf(b, "%d", n);
	/* C 里 const int 不是常量表达式, 数组尺寸只能靠 enum 字面量 */
	buf_add(b, " };\n\n"
		"const int kGalleryApiSymCount = kGalleryApiSymCountLit;\n\n"
		"const GalleryApiSym kGalleryApiSyms[kGalleryApiSymCountLit] = {\n");
	for (i = 0; i < g_count; i++) {
		Entry *e = &g_entries[i];
		if (drop_tag_record(i)) continue;
		buf_add(b, "\t{ ");
		emit_quoted(b, e->name);   buf_add(b, ", ");
		emit_quoted(b, e->sig);    buf_add(b, ", ");
		emit_quoted(b, e->header); buf_add(b, ", ");
		buf_addf(b, "%d", e->line); buf_add(b, ", ");
		buf_add(b, kKindNames[e->kind]); buf_add(b, ", ");
		buf_addf(b, "%d", e->page);
		buf_add(b, " },\n");
	}
	buf_add(b, "};\n");
}

static int write_file(const wchar_t *path, const char *text, size_t len)
{
	HANDLE h;
	DWORD wrote = 0;
	h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
		FILE_ATTRIBUTE_NORMAL, NULL);
	if (h == INVALID_HANDLE_VALUE) return 0;
	if (!WriteFile(h, text, (DWORD)len, &wrote, NULL) || wrote != (DWORD)len) {
		CloseHandle(h); return 0;
	}
	CloseHandle(h);
	return 1;
}

/* ── 主流程 ─────────────────────────────────────────────────────────── */

static int run_(int argc, LPWSTR *argv)
{
	static char outPath[512], dumpHeader[512];
	int check = 0, i, scanned = 0, failed = 0;
	Buf obuf = { NULL, 0, 0, 0 };
	wchar_t wpath[1024];

	lstrcpynA(outPath, "samples\\gallery_index_data.c", sizeof(outPath));
	dumpHeader[0] = 0;

	/* 0CRT 没有 wcscmp: 先转窄串再比较 */
	for (i = 1; i < argc; i++) {
		char flag[64];
		if (WideCharToMultiByte(CP_ACP, 0, argv[i], -1,
		    flag, (int)sizeof(flag), NULL, NULL) <= 0) return 2;
		if (strcmp(flag, "--out") == 0 && i + 1 < argc) {
			if (WideCharToMultiByte(CP_ACP, 0, argv[++i], -1,
			    outPath, (int)sizeof(outPath), NULL, NULL) <= 0) return 2;
		} else if (strcmp(flag, "--check") == 0) {
			check = 1;
		} else if (strcmp(flag, "--dump") == 0 && i + 1 < argc) {
			if (WideCharToMultiByte(CP_ACP, 0, argv[++i], -1,
			    dumpHeader, (int)sizeof(dumpHeader), NULL, NULL) <= 0) return 2;
		} else {
			out_("[cui_gen_api] usage: [--out path] [--check] [--dump header]\n"
			     "[cui_gen_api] 在仓库根目录运行 (头文件按 src\\ 相对路径读取)\n");
			return 2;
		}
	}

	if (dumpHeader[0]) {
		char rel[400];
		char *text;
		UiCSymbolIndex idx;
		int k;
		sprintf(rel, "src\\%s", dumpHeader);
		if (!MultiByteToWideChar(CP_ACP, 0, rel, -1, wpath, 1024)) return 2;
		text = read_file(wpath, NULL);
		if (!text) { out_("[cui_gen_api] cannot read header\n"); return 3; }
		text = strip_bom(text);
		strip_extern_c(text);
		UiCSymbolIndex_Init(&idx);
		if (!UiCSymbolIndex_ParseUtf8(&idx, text)) {
			out_("[cui_gen_api] parse failed\n"); return 3;
		}
		for (k = 0; k < idx.count; k++) {
			const UiCSymbol *s = UiCSymbolIndex_At(&idx, k);
			char nameA[256], sigA[1200];
			if (!s) continue;
			if (wide_to_utf8(s->name, nameA, (int)sizeof(nameA)) <= 0) continue;
			if (wide_to_utf8(s->signature, sigA, (int)sizeof(sigA)) <= 0) continue;
			{
				char msg[1600];
				sprintf(msg, "%04d kind=%d flags=0x%x line=%d parent=%d scopeEnd=%d | %s | %s\n",
					k, s->kind, s->flags, s->line, s->parent, s->scopeEnd, nameA, sigA);
				out_(msg);
			}
		}
		UiCSymbolIndex_Shutdown(&idx);
		free(text);
		return 0;
	}

	{
		for (i = 0; i < HEADER_MAP_N; i++) {
			char rel[400];
			int r;
			sprintf(rel, "src\\%s", kHeaderMap[i].header);
			if (!MultiByteToWideChar(CP_ACP, 0, rel, -1, wpath, 1024)) { failed++; continue; }
			r = scan_header(wpath, kHeaderMap[i].header, NULL);
			if (r < 0) { failed++; continue; }
			scanned++;
		}
	}

	emit_table(&obuf);
	if (obuf.failed) { out_("[cui_gen_api] out of memory\n"); return 4; }

	if (!MultiByteToWideChar(CP_ACP, 0, outPath, -1, wpath, 1024)) return 2;

	if (check) {
		char *cur;
		size_t curLen = 0;
		cur = read_file(wpath, &curLen);
		if (!cur) {
			char msg[320];
			sprintf(msg, "[cui_gen_api] STALE: %s missing\n", outPath);
			out_(msg);
			return 6;
		}
		if (curLen != obuf.len || strcmp(cur, obuf.p) != 0) {
			char msg[320];
			sprintf(msg, "[cui_gen_api] STALE: %s (disk %u, generated %u bytes)\n",
				outPath, (unsigned)curLen, (unsigned)obuf.len);
			out_(msg);
			free(cur);
			return 7;
		}
		free(cur);
	} else if (!write_file(wpath, obuf.p, obuf.len)) {
		out_("[cui_gen_api] write failed\n");
		return 5;
	}

	{
		char msg[320];
		sprintf(msg, "[cui_gen_api] %s: %d symbols, %d headers, %d failed, %u bytes\n",
			check ? "check OK" : "wrote", g_count, scanned, failed,
			(unsigned)obuf.len);
		out_(msg);
	}
	return check ? 0 : (failed ? 1 : 0);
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