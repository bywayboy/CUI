/*
 * ui_design_codegen.c - C 代码生成 (.c/.h) 与预览/落盘
 */
#include "ui/design/ui_design_internal.h"

/* ── 代码生成 ───────────────────────────────────────────────────────── */

static void cg_quote(UiDStr *s, const char *text)
{
	int i;
	ds_add(s, "\"");
	if (text) {
		for (i = 0; text[i]; i++) {
			unsigned char c = (unsigned char)text[i];
			if (c == '"' || c == '\\') {
				char e[3] = { '\\', (char)c, 0 };
				ds_add(s, e);
			} else if (c == '\n') ds_add(s, "\\n");
			else if (c == '\r') ds_add(s, "\\r");
			else if (c == '\t') ds_add(s, "\\t");
			else {
				char e[2] = { (char)c, 0 };
				ds_add(s, e);
			}
		}
	}
	ds_add(s, "\"");
}

static char *cg_upper_alloc(const char *id)
{
	size_t len = id ? strlen(id) : 0;
	char *out = (char *)dn_alloc(len + 1);
	int i = 0, n = 0;
	if (!out) return NULL;
	while (id && id[i]) {
		char c = id[i++];
		if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
		if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')
			out[n++] = c;
		else if (n > 0 && out[n - 1] != '_')
			out[n++] = '_';
	}
	if (n == 0) {
		out[n++] = 'W';
		out[n++] = 'I';
		out[n++] = 'N';
	}
	out[n] = 0;
	return out;
}

static void cg_num(UiDStr *s, float v)
{
	ds_addf(s, "%.3ff", v);
}

static int cg_uses_enabled(int t)
{
	switch (t) {
	case UI_FN_LABEL: case UI_FN_BUTTON: case UI_FN_INPUT:
	case UI_FN_CHECKBOX: case UI_FN_SWITCH: case UI_FN_SLIDER:
	case UI_FN_SELECT: case UI_FN_TEXTAREA: case UI_FN_DATEPICKER:
	case UI_FN_COLORSEL: case UI_FN_TABS:
	case UI_FN_RADIO:
	case UI_FN_MENU: case UI_FN_NAVBAR: case UI_FN_BUTTONGROUP:
	case UI_FN_PAGINATION: case UI_FN_CODEEDIT:
		return 1;
	default:
		return 0;
	}
}

static int cg_uses_text(int t)
{
	switch (t) {
	case UI_FN_LABEL: case UI_FN_BUTTON: case UI_FN_INPUT:
	case UI_FN_CHECKBOX: case UI_FN_SWITCH: case UI_FN_IMAGE:
	case UI_FN_TEXTAREA: case UI_FN_DATEPICKER: case UI_FN_QRCODE:
	case UI_FN_RINGPROGRESS: case UI_FN_RADIO:
	case UI_FN_MENU: case UI_FN_CODEEDIT: case UI_FN_MARKDOWN:
		return 1;
	default:
		return 0;
	}
}

static int cg_uses_hint(int t)
{
	return t == UI_FN_INPUT || t == UI_FN_SELECT ||
		t == UI_FN_TEXTAREA || t == UI_FN_DATEPICKER ||
		t == UI_FN_RINGPROGRESS;
}

static int cg_uses_change(int t)
{
	switch (t) {
	case UI_FN_INPUT: case UI_FN_CHECKBOX: case UI_FN_SWITCH:
	case UI_FN_SLIDER: case UI_FN_SELECT: case UI_FN_TEXTAREA:
	case UI_FN_DATEPICKER: case UI_FN_COLORSEL: case UI_FN_TABS:
	case UI_FN_MENU: case UI_FN_NAVBAR: case UI_FN_BUTTONGROUP:
	case UI_FN_PAGINATION: case UI_FN_CODEEDIT:
		return 1;
	default:
		return 0;
	}
}

static int cg_uses_click(int t)
{
	switch (t) {
	case UI_FN_BUTTON: case UI_FN_LABEL: case UI_FN_IMAGE:
	case UI_FN_PANEL: case UI_FN_MENU:
		return 1;
	default:
		return 0;
	}
}

static int cg_uses_options(int t)
{
	switch (t) {
	case UI_FN_SELECT: case UI_FN_MENU: case UI_FN_NAVBAR:
	case UI_FN_BUTTONGROUP:
		return 1;
	default:
		return 0;
	}
}

static int cg_parent_type(const UiFormDoc *doc, const UiFormNode *n,
	int wantFree, int wantGrid)
{
	int pt, lp;
	if (!doc || !n || n->parent < 0 || n->parent >= doc->nodeCount) return 0;
	lp = UiForm_LayoutParent(doc, (int)(n - doc->nodes));
	if (lp < 0) return 0;
	pt = doc->nodes[lp].type;
	if (wantFree) return pt == UI_FN_ABSOLUTE || pt == UI_FN_PANEL;
	return pt == UI_FN_GRID;
}

/* action → C 标识符, 与脚手架 scaf_ident_alloc 同规则 (on_<ident>). */
static char *cg_ident_alloc(const char *s)
{
	UiDStr n;
	int i, last = 0;
	ds_init(&n);
	if (!s) s = "";
	for (i = 0; s[i]; i++) {
		unsigned char c = (unsigned char)s[i];
		if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
		    (c >= '0' && c <= '9')) {
			char one[2]; one[0] = (char)c; one[1] = 0;
			ds_add(&n, one);
			last = 0;
		} else if (!last) { ds_add(&n, "_"); last = 1; }
	}
	while (n.n > 0 && n.p[n.n - 1] == '_') n.p[--n.n] = 0;
	if (n.n == 0) ds_add(&n, "action");
	if (n.failed) { ds_free(&n); return NULL; }
	return n.p;
}

static void cg_collect(const UiFormDoc *doc, int idx, int *nmap, int *rev,
	int *count)
{
	const UiFormNode *n;
	int i;
	if (idx < 0 || idx >= doc->nodeCount || nmap[idx] >= 0) return;
	nmap[idx] = *count;
	rev[*count] = idx;
	(*count)++;
	n = &doc->nodes[idx];
	for (i = 0; i < n->childCount; i++)
		cg_collect(doc, n->children[i], nmap, rev, count);
}

/* 类型枚举标识符 (静态表 .type 用, 非 JSON 名). */
static const char *cg_type_enum(int t)
{
	switch (t) {
	case UI_FN_ABSOLUTE: return "UI_FN_ABSOLUTE";
	case UI_FN_COLUMN: return "UI_FN_COLUMN";
	case UI_FN_ROW: return "UI_FN_ROW";
	case UI_FN_GRID: return "UI_FN_GRID";
	case UI_FN_PANEL: return "UI_FN_PANEL";
	case UI_FN_LABEL: return "UI_FN_LABEL";
	case UI_FN_BUTTON: return "UI_FN_BUTTON";
	case UI_FN_INPUT: return "UI_FN_INPUT";
	case UI_FN_CHECKBOX: return "UI_FN_CHECKBOX";
	case UI_FN_SWITCH: return "UI_FN_SWITCH";
	case UI_FN_SLIDER: return "UI_FN_SLIDER";
	case UI_FN_PROGRESS: return "UI_FN_PROGRESS";
	case UI_FN_SELECT: return "UI_FN_SELECT";
	case UI_FN_IMAGE: return "UI_FN_IMAGE";
	case UI_FN_SEPARATOR: return "UI_FN_SEPARATOR";
	case UI_FN_TABS: return "UI_FN_TABS";
	case UI_FN_TEXTAREA: return "UI_FN_TEXTAREA";
	case UI_FN_DATEPICKER: return "UI_FN_DATEPICKER";
	case UI_FN_COLORSEL: return "UI_FN_COLORSEL";
	case UI_FN_QRCODE: return "UI_FN_QRCODE";
	case UI_FN_RINGPROGRESS: return "UI_FN_RINGPROGRESS";
	case UI_FN_RADIO: return "UI_FN_RADIO";
	case UI_FN_SCROLL: return "UI_FN_SCROLL";
	case UI_FN_MENU: return "UI_FN_MENU";
	case UI_FN_NAVBAR: return "UI_FN_NAVBAR";
	case UI_FN_BUTTONGROUP: return "UI_FN_BUTTONGROUP";
	case UI_FN_PAGINATION: return "UI_FN_PAGINATION";
	case UI_FN_LOADING: return "UI_FN_LOADING";
	case UI_FN_CODEEDIT: return "UI_FN_CODEEDIT";
	case UI_FN_MARKDOWN: return "UI_FN_MARKDOWN";
	case UI_FN_WEBVIEW: return "UI_FN_WEBVIEW";
	default: return "UI_FN_LABEL";
	}
}

/* 静态表行: FN_BASE 通用默认 + 类型默认 + 非默认覆盖 (字面量, 只读). */
static void cg_row(UiDStr *s, const UiFormDoc *doc, int gidx,
	const int *nmap, const int *vmap)
{
	const UiFormNode *n = &doc->nodes[gidx];
	float defW = UiForm_DefaultW(n->type);
	float defH = UiForm_DefaultH(n->type);
	int freeParent = cg_parent_type(doc, n, 1, 0);
	int gridParent = cg_parent_type(doc, n, 0, 1);
	int sized = n->parent >= 0 &&
		doc->nodes[UiForm_LayoutParent(doc, gidx)].type != UI_FN_TABS;
	int i;
	ds_add(s, "    { FN_BASE, ");
	ds_addf(s, ".type=%s, ", cg_type_enum(n->type));
	ds_addf(s, ".owner=%d, ", vmap[n->owner]);
	ds_addf(s, ".parent=%d, ", n->parent >= 0 ? nmap[n->parent] : -1);
	ds_add(s, ".id="); cg_quote(s, n->id);
	ds_add(s, ", .name="); cg_quote(s, n->name);
	ds_add(s, ", .w="); cg_num(s, n->w);
	ds_add(s, ", .h="); cg_num(s, n->h);
	ds_add(s, ", .radius="); cg_num(s, n->radius);
	ds_addf(s, ", .color=0x%08Xu", n->color);
	ds_addf(s, ", .checked=%d", n->checked);
	ds_addf(s, ", .selected=%d", n->selected);
	ds_add(s, ", .value="); cg_num(s, n->value);
	ds_add(s, ", .text="); cg_quote(s, cg_uses_text(n->type) ? n->text : "");
	ds_add(s, ", .hint="); cg_quote(s, cg_uses_hint(n->type) ? n->hint : "");
	if (n->childCount > 0) {
		ds_addf(s, ", .children=kKids_%d, .childCount=%d", nmap[gidx], n->childCount);
	}
	/* 通用默认覆盖 */
	if (!n->visible) ds_add(s, ", .visible=0");
	if (!n->enabled && cg_uses_enabled(n->type)) ds_add(s, ", .enabled=0");
	if (n->wMode != UI_FN_SIZE_FILL && sized) ds_addf(s, ", .wMode=%d", n->wMode);
	if (n->hMode != UI_FN_SIZE_FIXED && sized) ds_addf(s, ", .hMode=%d", n->hMode);
	if (n->minW != 0.0f && sized) { ds_add(s, ", .minW="); cg_num(s, n->minW); }
	if (n->minH != 0.0f && sized) { ds_add(s, ", .minH="); cg_num(s, n->minH); }
	if (n->maxW != 0.0f && sized) { ds_add(s, ", .maxW="); cg_num(s, n->maxW); }
	if (n->maxH != 0.0f && sized) { ds_add(s, ", .maxH="); cg_num(s, n->maxH); }
	if (n->align != UI_FN_ALIGN_START && sized) ds_addf(s, ", .align=%d", n->align);
	if (n->type == UI_FN_LABEL) {
		if (n->textAlign != UI_FN_ALIGN_START) ds_addf(s, ", .textAlign=%d", n->textAlign);
		if (n->textVAlign != UI_FN_VALIGN_CENTER) ds_addf(s, ", .textVAlign=%d", n->textVAlign);
	}
	if ((n->type == UI_FN_COLUMN || n->type == UI_FN_ROW || n->type == UI_FN_SCROLL)
	    && n->gap != 8.0f) { ds_add(s, ", .gap="); cg_num(s, n->gap); }
	if (UiForm_IsLayoutContainer(n->type)) {
		for (i = 0; i < 4; i++)
			if (n->padding[i] != 0.0f) {
				ds_addf(s, ", .padding[%d]=", i); cg_num(s, n->padding[i]);
			}
	}
	for (i = 0; i < 4; i++)
		if (n->margin[i] != 0.0f) {
			ds_addf(s, ", .margin[%d]=", i); cg_num(s, n->margin[i]);
		}
	if (freeParent) {
		if (n->x != 0.0f) { ds_add(s, ", .x="); cg_num(s, n->x); }
		if (n->y != 0.0f) { ds_add(s, ", .y="); cg_num(s, n->y); }
		if (n->anchors) ds_addf(s, ", .anchors=%u", n->anchors);
	}
	if (n->type == UI_FN_GRID) {
		if (n->gridCols != 1) ds_addf(s, ", .gridCols=%d", n->gridCols);
		if (n->gridRows != 1) ds_addf(s, ", .gridRows=%d", n->gridRows);
		if (n->gridRowGap != 0.0f) { ds_add(s, ", .gridRowGap="); cg_num(s, n->gridRowGap); }
		if (n->gridColGap != 0.0f) { ds_add(s, ", .gridColGap="); cg_num(s, n->gridColGap); }
		if (n->gridColTracks[0]) { ds_add(s, ", .gridColTracks="); cg_quote(s, n->gridColTracks); }
	}
	if (gridParent) {
		if (n->gridRow != -1) ds_addf(s, ", .gridRow=%d", n->gridRow);
		if (n->gridCol != -1) ds_addf(s, ", .gridCol=%d", n->gridCol);
		if (n->rowSpan != 1) ds_addf(s, ", .rowSpan=%d", n->rowSpan);
		if (n->colSpan != 1) ds_addf(s, ", .colSpan=%d", n->colSpan);
	}
	if ((cg_uses_options(n->type) ||
	    (n->type == UI_FN_DATEPICKER && n->mode >= UI_DP_RANGE_DATE)) &&
	    n->options && n->options[0]) { ds_add(s, ", .options="); cg_quote(s, n->options); }
	if ((n->type == UI_FN_SLIDER || n->type == UI_FN_PROGRESS) &&
	    (n->valueMin != 0.0f || n->valueMax != 1.0f)) {
		ds_add(s, ", .valueMin="); cg_num(s, n->valueMin);
		ds_add(s, ", .valueMax="); cg_num(s, n->valueMax);
	}
	if (n->type == UI_FN_PAGINATION) {
		if (n->pageTotal != 0) ds_addf(s, ", .pageTotal=%d", n->pageTotal);
		if (n->pageSize != 10) ds_addf(s, ", .pageSize=%d", n->pageSize);
	}
	if ((n->type == UI_FN_IMAGE || n->type == UI_FN_WEBVIEW) && n->src[0]) {
		ds_add(s, ", .src="); cg_quote(s, n->src);
	}
	if (n->type == UI_FN_IMAGE && n->fit != UI_IMG_FIT_CONTAIN) ds_addf(s, ", .fit=%d", n->fit);
	if (n->type == UI_FN_CODEEDIT && !n->syntax) ds_add(s, ", .syntax=0");
	if (n->type == UI_FN_TABS) {
		if (n->tabAnimAxis) ds_addf(s, ", .tabAnimAxis=%d", n->tabAnimAxis);
		if (n->tabAnimFade) ds_add(s, ", .tabAnimFade=1");
		if (n->tabAnimReverse) ds_add(s, ", .tabAnimReverse=1");
		if (n->tabAnimMs != 260.0f) { ds_add(s, ", .tabAnimMs="); cg_num(s, n->tabAnimMs); }
	}
	if (n->tip[0]) { ds_add(s, ", .tip="); cg_quote(s, n->tip); }
	if (n->type == UI_FN_RADIO && n->radioGroupUid) ds_addf(s, ", .radioGroupUid=%u", n->radioGroupUid);
	if ((n->type == UI_FN_BUTTON || n->type == UI_FN_TABS || n->type == UI_FN_BUTTONGROUP)
	    && n->variant) ds_addf(s, ", .variant=%d", n->variant);
	if ((n->type == UI_FN_DATEPICKER || n->type == UI_FN_BUTTONGROUP) && n->mode)
		ds_addf(s, ", .mode=%d", n->mode);
	if ((n->type == UI_FN_TEXTAREA || n->type == UI_FN_CODEEDIT) && n->readonly)
		ds_add(s, ", .readonly=1");
	if (n->type == UI_FN_RINGPROGRESS) {
		if (n->ringMax != 100.0f) { ds_add(s, ", .ringMax="); cg_num(s, n->ringMax); }
		if (n->ringWidth != 14.0f) { ds_add(s, ", .ringWidth="); cg_num(s, n->ringWidth); }
	}
	if (n->type == UI_FN_QRCODE) {
		if (n->ecc != UI_QR_ECC_M) ds_addf(s, ", .ecc=%d", n->ecc);
		if (n->bgColor != 0xFFFFFFFFu) ds_addf(s, ", .bgColor=0x%08Xu", n->bgColor);
		if (n->logoRatio != UI_QR_LOGO_RATIO_DEFAULT) { ds_add(s, ", .logoRatio="); cg_num(s, n->logoRatio); }
		if (n->qrPad != UI_QR_PAD_DEFAULT) { ds_add(s, ", .qrPad="); cg_num(s, n->qrPad); }
		if (n->logoSrc[0]) { ds_add(s, ", .logoSrc="); cg_quote(s, n->logoSrc); }
	}
	if (cg_uses_click(n->type) && n->onClick[0]) { ds_add(s, ", .onClick="); cg_quote(s, n->onClick); }
	if (cg_uses_change(n->type) && n->onChange[0]) { ds_add(s, ", .onChange="); cg_quote(s, n->onChange); }
	ds_add(s, " },\n");
}

static wchar_t *cg_join_path_alloc(const wchar_t *dir, const char *name)
{
	int dirLen = 0, nameLen, slash = 0, at;
	wchar_t *out;
	if (!name || !name[0]) return NULL;
	nameLen = MultiByteToWideChar(CP_UTF8, 0, name, -1, NULL, 0);
	if (nameLen <= 0) return NULL;
	if (name[0] == '/' || name[0] == '\\' ||
	    (name[0] && name[1] == ':')) {
		out = (wchar_t *)dn_alloc((size_t)nameLen * sizeof(*out));
		if (!out) return NULL;
		MultiByteToWideChar(CP_UTF8, 0, name, -1, out, nameLen);
		return out;
	}
	if (dir) dirLen = lstrlenW(dir);
	if (dirLen > 0 && dir[dirLen - 1] != L'\\' && dir[dirLen - 1] != L'/')
		slash = 1;
	out = (wchar_t *)dn_alloc((size_t)(dirLen + slash + nameLen) * sizeof(*out));
	if (!out) return NULL;
	if (dirLen > 0) memcpy(out, dir, (size_t)dirLen * sizeof(*out));
	at = dirLen;
	if (slash) out[at++] = L'\\';
	MultiByteToWideChar(CP_UTF8, 0, name, -1, out + at, nameLen);
	return out;
}

static const char *cg_base_name(const char *path)
{
	const char *base = path ? path : "";
	while (path && *path) {
		if (*path == '\\' || *path == '/') base = path + 1;
		path++;
	}
	return base;
}

static char *cg_name_alloc(const char *base, const char *suffix)
{
	UiDStr s;
	ds_init(&s);
	ds_add(&s, base);
	ds_add(&s, suffix);
	if (!s.p) return NULL;
	return s.p;
}

/* ── 编译式吐出: 类型在生成期解析, 运行期平铺直调, 无 switch(type)/doc 遍历 ── */

/* 纯数据工具 (与类型无关): 选项解析/编码转换/URL 判定/归一化. 每文件吐一次. */
static void cg_emit_utils(UiDStr *c)
{
	ds_add(c,
"static int fopt_count(const char *o)\n"
"{\n"
"    int n = 0;\n"
"    if (!o) return 0;\n"
"    for (;;) {\n"
"        const char *s = o, *e;\n"
"        while (*o && *o != ',') o++;\n"
"        e = o;\n"
"        while (s < e && (*s == ' ' || *s == '\\t')) s++;\n"
"        while (e > s && (e[-1] == ' ' || e[-1] == '\\t')) e--;\n"
"        if (s < e) n++;\n"
"        if (!*o) break;\n"
"        o++;\n"
"    }\n"
"    return n;\n"
"}\n"
"static char *fstrdup(const char *s)\n"
"{\n"
"    size_t n; char *p;\n"
"    if (!s) s = \"\";\n"
"    n = strlen(s);\n"
"    p = (char *)malloc(n + 1);\n"
"    if (p) memcpy(p, s, n + 1);\n"
"    return p;\n"
"}\n"
"static int fopt_update(UiFormOptions *opt, const char *o)\n"
"{\n"
"    char *cache, *storage, *p; const char **items; int count;\n"
"    if (!opt) return -1;\n"
"    if (!o) o = \"\";\n"
"    if (opt->cache && strcmp(o, opt->cache) == 0) return 0;\n"
"    count = fopt_count(o);\n"
"    if (count > opt->itemCap) {\n"
"        items = (const char **)realloc(opt->items, (size_t)count * sizeof(*items));\n"
"        if (!items) return -1;\n"
"        opt->items = items; opt->itemCap = count;\n"
"    }\n"
"    cache = fstrdup(o); storage = fstrdup(o);\n"
"    if (!cache || !storage) { free(cache); free(storage); return -1; }\n"
"    p = storage; count = 0;\n"
"    while (*p) {\n"
"        char *s = p, *cm = p, *e;\n"
"        while (*cm && *cm != ',') cm++;\n"
"        e = cm;\n"
"        while (s < e && (*s == ' ' || *s == '\\t')) s++;\n"
"        while (e > s && (e[-1] == ' ' || e[-1] == '\\t')) e--;\n"
"        p = *cm == ',' ? cm + 1 : cm;\n"
"        if (s < e) { *e = 0; opt->items[count++] = s; }\n"
"    }\n"
"    free(opt->cache); free(opt->storage);\n"
"    opt->cache = cache; opt->storage = storage; opt->count = count;\n"
"    return 1;\n"
"}\n"
"static void fopt_free(UiFormOptions *opt)\n"
"{\n"
"    if (!opt) return;\n"
"    free(opt->cache); free(opt->storage); free(opt->items);\n"
"    memset(opt, 0, sizeof(*opt));\n"
"}\n"
"static char *futf8(const wchar_t *t, int len)\n"
"{\n"
"    int n; char *out;\n"
"    if (!t || len <= 0) return fstrdup(\"\");\n"
"    n = WideCharToMultiByte(CP_UTF8, 0, t, len, NULL, 0, NULL, NULL);\n"
"    if (n <= 0) return NULL;\n"
"    out = (char *)malloc((size_t)n + 1);\n"
"    if (!out) return NULL;\n"
"    WideCharToMultiByte(CP_UTF8, 0, t, len, out, n, NULL, NULL);\n"
"    out[n] = 0;\n"
"    return out;\n"
"}\n"
"static wchar_t *fwide(const char *t)\n"
"{\n"
"    int n; wchar_t *out;\n"
"    if (!t) t = \"\";\n"
"    n = MultiByteToWideChar(CP_UTF8, 0, t, -1, NULL, 0);\n"
"    if (n <= 0) return NULL;\n"
"    out = (wchar_t *)malloc((size_t)n * sizeof(*out));\n"
"    if (!out) return NULL;\n"
"    MultiByteToWideChar(CP_UTF8, 0, t, -1, out, n);\n"
"    return out;\n"
"}\n"
"static wchar_t *fresolve(const wchar_t *dir, const char *src)\n"
"{\n"
"    wchar_t *w = fwide(src), *j; int n;\n"
"    if (!w) return NULL;\n"
"    if (!dir || !dir[0] || w[1] == L':' || w[0] == L'\\\\' || w[0] == L'/') return w;\n"
"    n = lstrlenW(dir);\n"
"    j = (wchar_t *)malloc(((size_t)n + (size_t)lstrlenW(w) + 2) * sizeof(wchar_t));\n"
"    if (!j) { free(w); return NULL; }\n"
"    memcpy(j, dir, (size_t)n * sizeof(wchar_t));\n"
"    j[n] = L'\\\\';\n"
"    memcpy(j + n + 1, w, ((size_t)lstrlenW(w) + 1) * sizeof(wchar_t));\n"
"    free(w);\n"
"    return j;\n"
"}\n"
"static int fisurl(const char *s)\n"
"{\n"
"    return s && (strncmp(s, \"http://\", 7) == 0 || strncmp(s, \"https://\", 8) == 0);\n"
"}\n"
"static float fnorm(const UiFormNode *n, float v)\n"
"{\n"
"    float lo = n->valueMin, hi = n->valueMax;\n"
"    if (hi <= lo) hi = lo + 1.0f;\n"
"    return dn_clampf((v - lo) / (hi - lo), 0.0f, 1.0f);\n"
"}\n"
"static UiId fnamed(const UiFormNode *n, int kind)\n"
"{\n"
"    const char *p = n->id; uint64_t h = 1469598103934665603ULL;\n"
"    unsigned char owner[4]; int i;\n"
"    for (i = 0; i < 4; i++) owner[i] = (unsigned char)((unsigned)n->owner >> (i * 8));\n"
"    for (i = 0; i < 4; i++) { h ^= owner[i]; h *= 1099511628211ULL; }\n"
"    while (*p) { h ^= (unsigned char)*p++; h *= 1099511628211ULL; }\n"
"    return Ui_IdIndex(\"cui.form.named\", (int)(h >> 32), (int)h, kind);\n"
"}\n\n");
}

/* 节点控件 static 声明 (按类型只声明用到的, 每宿主独立). */
static void cg_emit_statics(UiDStr *c, const UiFormDoc *doc, const int *rev,
	int lcount, const char *ws)
{
	int l;
	ds_addf(c, "static UiId s_%s_ids[%d];\n", ws, lcount > 0 ? lcount : 1);
	ds_addf(c, "static UiRect s_%s_rects[%d];\n", ws, lcount > 0 ? lcount : 1);
	ds_addf(c, "static void *s_%s_user;\n", ws);
	ds_addf(c, "static wchar_t *s_%s_rd;\n", ws);
	ds_addf(c, "static int s_%s_hv = -1, s_%s_pr = -1;\n", ws, ws);
	ds_addf(c, "static UiId s_%s_hvid;\n", ws);
	ds_addf(c, "static double s_%s_now;\n", ws);
	ds_addf(c, "static UiRect s_%s_rc;\n", ws);
	ds_addf(c, "static UiContext *s_%s_ui;\n", ws);
	ds_addf(c, "static UiPopupManager *s_%s_pm;\n", ws);
	ds_addf(c, "static UiIme *s_%s_ime;\n", ws);
	ds_addf(c, "static double s_%s_lastNow;\n", ws);
	ds_addf(c, "static int s_%s_slot[%d];\n", ws, lcount > 0 ? lcount : 1);
	ds_addf(c, "static UiTooltip s_%s_tip;\n", ws);
	ds_addf(c, "static UiToast s_%s_toast;\n", ws);
	ds_addf(c, "static int s_%s_toastReady;\n", ws);
	for (l = 0; l < lcount; l++) {
		const UiFormNode *n = &doc->nodes[rev[l]];
		switch (n->type) {
		case UI_FN_INPUT:
			ds_addf(c, "static UiInput w_%s_%d;\n", ws, l);
			ds_addf(c, "static wchar_t *hnt_%s_%d;\n", ws, l);
			ds_addf(c, "static char *txt_%s_%d;\n", ws, l);
			break;
		case UI_FN_CHECKBOX: ds_addf(c, "static UiCheckbox w_%s_%d;\n", ws, l); break;
		case UI_FN_SWITCH: ds_addf(c, "static UiSwitch w_%s_%d;\n", ws, l); break;
		case UI_FN_SLIDER: ds_addf(c, "static UiSlider w_%s_%d;\n", ws, l); break;
		case UI_FN_SELECT:
			ds_addf(c, "static UiSelect w_%s_%d;\n", ws, l);
			ds_addf(c, "static UiFormOptions opt_%s_%d;\n", ws, l);
			break;
		case UI_FN_TEXTAREA:
			ds_addf(c, "static UiTextArea w_%s_%d;\n", ws, l);
			ds_addf(c, "static wchar_t *hnt_%s_%d;\n", ws, l);
			ds_addf(c, "static char *txt_%s_%d;\n", ws, l);
			break;
		case UI_FN_DATEPICKER:
			ds_addf(c, "static UiDatePicker w_%s_%d;\n", ws, l);
			ds_addf(c, "static char *txt_%s_%d;\n", ws, l);
			ds_addf(c, "static char *de_%s_%d;\n", ws, l);
			break;
		case UI_FN_COLORSEL: ds_addf(c, "static UiColorSelect w_%s_%d;\n", ws, l); break;
		case UI_FN_QRCODE: ds_addf(c, "static UiQrCode w_%s_%d;\n", ws, l); break;
		case UI_FN_RINGPROGRESS: ds_addf(c, "static UiRingProgress w_%s_%d;\n", ws, l); break;
		case UI_FN_TABS:
			ds_addf(c, "static UiTabBar w_%s_%d;\n", ws, l);
			ds_addf(c, "static UiTabPager pg_%s_%d;\n", ws, l);
			ds_addf(c, "static const char **tab_%s_%d;\n", ws, l);
			ds_addf(c, "static int tabcap_%s_%d;\n", ws, l);
			break;
		case UI_FN_IMAGE:
			ds_addf(c, "static UiImage *img_%s_%d;\n", ws, l);
			ds_addf(c, "static char *src_%s_%d;\n", ws, l);
			break;
		case UI_FN_SCROLL:
			ds_addf(c, "static UiScrollView w_%s_%d;\n", ws, l);
			ds_addf(c, "static float sch_%s_%d;\n", ws, l);
			break;
		case UI_FN_MENU:
			ds_addf(c, "static UiMenu w_%s_%d;\n", ws, l);
			ds_addf(c, "static UiFormOptions opt_%s_%d;\n", ws, l);
			ds_addf(c, "static UiMenuItem *mi_%s_%d;\n", ws, l);
			ds_addf(c, "static int micap_%s_%d;\n", ws, l);
			break;
		case UI_FN_NAVBAR:
			ds_addf(c, "static UiNavBar w_%s_%d;\n", ws, l);
			ds_addf(c, "static UiFormOptions opt_%s_%d;\n", ws, l);
			ds_addf(c, "static UiNavItem *ni_%s_%d;\n", ws, l);
			ds_addf(c, "static int nicap_%s_%d;\n", ws, l);
			break;
		case UI_FN_BUTTONGROUP:
			ds_addf(c, "static UiButtonGroup w_%s_%d;\n", ws, l);
			ds_addf(c, "static UiFormOptions opt_%s_%d;\n", ws, l);
			break;
		case UI_FN_PAGINATION: ds_addf(c, "static UiPagination w_%s_%d;\n", ws, l); break;
		case UI_FN_LOADING: ds_addf(c, "static UiLoading w_%s_%d;\n", ws, l); break;
		case UI_FN_CODEEDIT:
			ds_addf(c, "static UiCodeEdit w_%s_%d;\n", ws, l);
			ds_addf(c, "static char *txt_%s_%d;\n", ws, l);
			break;
		case UI_FN_MARKDOWN:
			ds_addf(c, "static UiMarkdown *md_%s_%d;\n", ws, l);
			ds_addf(c, "static char *txt_%s_%d;\n", ws, l);
			break;
		case UI_FN_WEBVIEW:
			ds_addf(c, "static UiWebView *web_%s_%d;\n", ws, l);
			ds_addf(c, "static char *src_%s_%d;\n", ws, l);
			break;
		default: break;
		}
	}
}

/* 控件 id kind (与 runtime 一致); -1 = 不注册 id. radio 用命名 id. */
static int cg_kind(int t)
{
	switch (t) {
	case UI_FN_INPUT: return 1;
	case UI_FN_CHECKBOX: return 2;
	case UI_FN_SWITCH: return 3;
	case UI_FN_SLIDER: return 4;
	case UI_FN_SELECT: return 5;
	case UI_FN_TABS: return 6;
	case UI_FN_TEXTAREA: return 7;
	case UI_FN_DATEPICKER: return 8;
	case UI_FN_COLORSEL: return 9;
	case UI_FN_BUTTON: return 10;
	case UI_FN_RADIO: return 12;
	case UI_FN_SCROLL: return 13;
	case UI_FN_MENU: return 14;
	case UI_FN_NAVBAR: return 15;
	case UI_FN_BUTTONGROUP: return 16;
	case UI_FN_PAGINATION: return 17;
	case UI_FN_CODEEDIT: return 18;
	case UI_FN_MARKDOWN: return 19;
	case UI_FN_WEBVIEW: return 20;
	default: return -1;
	}
}

/* 内联事件: 直接调 on_<action>, 无绑定表/字符串查找. */
static void cg_event(UiDStr *c, const UiFormNode *n, const char *ws, int l, int kind)
{
	const char *act = kind == 1 ? n->onClick : n->onChange;
	char *id;
	if (kind == 1 && !cg_uses_click(n->type)) return;
	if (kind == 2 && !cg_uses_change(n->type)) return;
	if (!act || !act[0]) return;
	id = cg_ident_alloc(act);
	if (!id) return;
	ds_addf(c, "on_%s(s_%s_user, kNodes[%d].id); ", id, ws, l);
	dn_free(id);
}

/* 逐节点初始化 (类型已解析为直调). */
static void cg_emit_init_node(UiDStr *c, const UiFormDoc *doc, int gidx,
	int l, const char *ws, int viewLocal)
{
	const UiFormNode *n = &doc->nodes[gidx];
	int kind = cg_kind(n->type);
	if (kind >= 0 && n->type != UI_FN_RADIO)
		ds_addf(c, "    s_%s_ids[%d] = Ui_IdIndex(\"cui.form\", %d, %d, %d);\n",
			ws, l, viewLocal, l, kind);
	switch (n->type) {
	case UI_FN_INPUT:
		ds_addf(c, "    txt_%s_%d = fstrdup(kNodes[%d].text);\n", ws, l, l);
		ds_addf(c, "    UiInput_Init(&w_%s_%d, ui, ime);\n", ws, l);
		ds_addf(c, "    hnt_%s_%d = kNodes[%d].hint[0] ? fwide(kNodes[%d].hint) : NULL;\n", ws, l, l, l);
		ds_addf(c, "    UiInput_Add(&w_%s_%d, s_%s_ids[%d], 0, 0, NULL, hnt_%s_%d);\n", ws, l, ws, l, ws, l);
		ds_addf(c, "    Edit_SetTextUtf8(UiInput_Edit(&w_%s_%d, 0), txt_%s_%d);\n", ws, l, ws, l);
		ds_addf(c, "    w_%s_%d.blinkOn = 1;\n", ws, l);
		break;
	case UI_FN_CHECKBOX:
		ds_addf(c, "    UiCheckbox_Init(&w_%s_%d, s_%s_ids[%d], kNodes[%d].checked);\n", ws, l, ws, l, l);
		break;
	case UI_FN_SWITCH:
		ds_addf(c, "    UiSwitch_Init(&w_%s_%d, s_%s_ids[%d], kNodes[%d].checked);\n", ws, l, ws, l, l);
		break;
	case UI_FN_SLIDER:
		ds_addf(c, "    UiSlider_Init(&w_%s_%d, s_%s_ids[%d], fnorm(&kNodes[%d], kNodes[%d].value));\n", ws, l, ws, l, l, l);
		break;
	case UI_FN_SELECT:
		ds_addf(c, "    UiSelect_Init(&w_%s_%d, s_%s_ids[%d]);\n", ws, l, ws, l);
		ds_addf(c, "    UiSelect_AttachIme(&w_%s_%d, ime);\n", ws, l);
		ds_addf(c, "    fopt_update(&opt_%s_%d, kNodes[%d].options);\n", ws, l, l);
		ds_addf(c, "    UiSelect_SetItems(&w_%s_%d, opt_%s_%d.items, opt_%s_%d.count);\n", ws, l, ws, l, ws, l);
		ds_addf(c, "    UiSelect_SetSelected(&w_%s_%d, kNodes[%d].selected >= 0 && kNodes[%d].selected < opt_%s_%d.count ? kNodes[%d].selected : 0);\n", ws, l, l, l, ws, l, l);
		break;
	case UI_FN_TEXTAREA:
		ds_addf(c, "    txt_%s_%d = fstrdup(kNodes[%d].text);\n", ws, l, l);
		ds_addf(c, "    UiTextArea_Init(&w_%s_%d, s_%s_ids[%d], 0);\n", ws, l, ws, l);
		ds_addf(c, "    UiTextArea_AttachIme(&w_%s_%d, ime);\n", ws, l);
		ds_addf(c, "    UiTextArea_SetTextUtf8(&w_%s_%d, txt_%s_%d);\n", ws, l, ws, l);
		ds_addf(c, "    hnt_%s_%d = fwide(kNodes[%d].hint[0] ? kNodes[%d].hint : \"多行文本\");\n", ws, l, l, l);
		ds_addf(c, "    if (hnt_%s_%d) UiTextArea_SetPlaceholder(&w_%s_%d, hnt_%s_%d);\n", ws, l, ws, l, ws, l);
		ds_addf(c, "    UiTextArea_SetReadonly(&w_%s_%d, kNodes[%d].readonly);\n", ws, l, l);
		break;
	case UI_FN_DATEPICKER:
		ds_addf(c, "    txt_%s_%d = fstrdup(kNodes[%d].text);\n", ws, l, l);
		ds_addf(c, "    UiDatePicker_Init(&w_%s_%d, s_%s_ids[%d], kNodes[%d].mode >= 0 && kNodes[%d].mode <= UI_DP_RANGE_DATETIME ? kNodes[%d].mode : UI_DP_DATE);\n", ws, l, ws, l, l, l, l);
		ds_addf(c, "    UiDatePicker_AttachIme(&w_%s_%d, ime);\n", ws, l);
		ds_addf(c, "    if (kNodes[%d].hint[0]) UiDatePicker_SetPlaceholder(&w_%s_%d, kNodes[%d].hint);\n", l, ws, l, l);
		ds_addf(c, "    if (w_%s_%d.mode >= UI_DP_RANGE_DATE) {\n", ws, l);
		ds_addf(c, "        UiDateTime a, b;\n");
		ds_addf(c, "        if (kNodes[%d].text[0] && kNodes[%d].options[0] && UiDate_Parse(kNodes[%d].text, w_%s_%d.format, &a) && UiDate_Parse(kNodes[%d].options, w_%s_%d.format, &b)) UiDatePicker_SetRange(&w_%s_%d, &a, &b);\n", l, l, l, ws, l, l, ws, l, ws, l);
		ds_addf(c, "    } else if (kNodes[%d].text[0]) {\n", l);
		ds_addf(c, "        UiDateTime v;\n");
		ds_addf(c, "        if (UiDate_Parse(kNodes[%d].text, w_%s_%d.format, &v)) UiDatePicker_SetValue(&w_%s_%d, &v);\n", l, ws, l, ws, l);
		ds_addf(c, "    }\n");
		break;
	case UI_FN_COLORSEL:
		ds_addf(c, "    UiColorSelect_Init(&w_%s_%d, s_%s_ids[%d], kNodes[%d].color);\n", ws, l, ws, l, l);
		ds_addf(c, "    UiColorSelect_AttachIme(&w_%s_%d, ime);\n", ws, l);
		break;
	case UI_FN_QRCODE:
		ds_addf(c, "    UiQrCode_Init(&w_%s_%d, kNodes[%d].ecc);\n", ws, l, l);
		break;
	case UI_FN_RINGPROGRESS:
		ds_addf(c, "    UiRingProgress_Init(&w_%s_%d, ui);\n", ws, l);
		ds_addf(c, "    UiRingProgress_SetDurationMs(&w_%s_%d, 0);\n", ws, l);
		break;
	case UI_FN_TABS:
		ds_addf(c, "    UiTabBar_Init(&w_%s_%d, s_%s_ids[%d], kNodes[%d].childCount);\n", ws, l, ws, l, l);
		ds_addf(c, "    if (kNodes[%d].selected >= 0 && kNodes[%d].selected < kNodes[%d].childCount) UiTabBar_SetSelected(&w_%s_%d, kNodes[%d].selected);\n", l, l, l, ws, l, l);
		ds_addf(c, "    { UiTabPagerConfig pc; pc.axis = kNodes[%d].tabAnimAxis > 0 ? kNodes[%d].tabAnimAxis : UI_TAB_AXIS_HORIZONTAL; pc.fade = kNodes[%d].tabAnimFade; pc.reverse = kNodes[%d].tabAnimReverse; pc.durationMs = kNodes[%d].tabAnimMs > 0.0f ? kNodes[%d].tabAnimMs : 260.0f; UiTabPager_Init(&pg_%s_%d, s_%s_ids[%d], &pc); }\n", l, l, l, l, l, l, ws, l, ws, l);
		ds_addf(c, "    if (w_%s_%d.selected >= 0) UiTabPager_GoTo(&pg_%s_%d, ui, w_%s_%d.selected, 0);\n", ws, l, ws, l, ws, l);
		break;
	case UI_FN_IMAGE:
		ds_addf(c, "    img_%s_%d = UiImage_Create(ui->gfx, NULL);\n", ws, l);
		ds_addf(c, "    if (img_%s_%d) UiImage_SetContext(img_%s_%d, ui);\n", ws, l, ws, l);
		ds_addf(c, "    src_%s_%d = fstrdup(kNodes[%d].src);\n", ws, l, l);
		break;
	case UI_FN_SCROLL: {
		ds_addf(c, "    { UiScrollConfig cfg = UiScrollConfig_Desktop();\n");
		ds_addf(c, "      UiScrollView_Init(&w_%s_%d, s_%s_ids[%d], &cfg, NULL); }\n", ws, l, ws, l);
		break;
	}
	case UI_FN_MENU:
		ds_addf(c, "    UiMenu_Init(&w_%s_%d, s_%s_ids[%d]);\n", ws, l, ws, l);
		ds_addf(c, "    fopt_update(&opt_%s_%d, kNodes[%d].options);\n", ws, l, l);
		break;
	case UI_FN_NAVBAR:
		ds_addf(c, "    UiNavBar_Init(&w_%s_%d, s_%s_ids[%d]);\n", ws, l, ws, l);
		ds_addf(c, "    fopt_update(&opt_%s_%d, kNodes[%d].options);\n", ws, l, l);
		break;
	case UI_FN_BUTTONGROUP:
		ds_addf(c, "    fopt_update(&opt_%s_%d, kNodes[%d].options);\n", ws, l, l);
		ds_addf(c, "    UiButtonGroup_Init(&w_%s_%d, s_%s_ids[%d], kNodes[%d].mode == 2 ? UI_BG_MULTI : (kNodes[%d].mode == 1 ? UI_BG_SINGLE : UI_BG_NORMAL), opt_%s_%d.count);\n", ws, l, ws, l, l, l, ws, l);
		ds_addf(c, "    if (kNodes[%d].selected >= 0 && kNodes[%d].selected < opt_%s_%d.count) UiButtonGroup_SetSelected(&w_%s_%d, kNodes[%d].selected);\n", l, l, ws, l, ws, l, l);
		break;
	case UI_FN_PAGINATION:
		ds_addf(c, "    UiPagination_Init(&w_%s_%d, s_%s_ids[%d], kNodes[%d].pageTotal, kNodes[%d].pageSize > 0 ? kNodes[%d].pageSize : 10);\n", ws, l, ws, l, l, l, l);
		ds_addf(c, "    if (kNodes[%d].value > 0.0f) UiPagination_SetPage(&w_%s_%d, ui, (int)kNodes[%d].value);\n", l, ws, l, l);
		break;
	case UI_FN_LOADING:
		ds_addf(c, "    UiLoading_Init(&w_%s_%d, ui);\n", ws, l);
		break;
	case UI_FN_CODEEDIT:
		ds_addf(c, "    txt_%s_%d = fstrdup(kNodes[%d].text);\n", ws, l, l);
		ds_addf(c, "    UiCodeEdit_Init(&w_%s_%d, s_%s_ids[%d]);\n", ws, l, ws, l);
		ds_addf(c, "    UiCodeEdit_AttachIme(&w_%s_%d, ime);\n", ws, l);
		ds_addf(c, "    UiCodeEdit_SetTextUtf8(&w_%s_%d, txt_%s_%d);\n", ws, l, ws, l);
		ds_addf(c, "    UiCodeEdit_SetReadonly(&w_%s_%d, kNodes[%d].readonly);\n", ws, l, l);
		ds_addf(c, "    UiCodeEdit_SetSyntax(&w_%s_%d, kNodes[%d].syntax);\n", ws, l, l);
		break;
	case UI_FN_MARKDOWN:
		ds_addf(c, "    txt_%s_%d = fstrdup(kNodes[%d].text);\n", ws, l, l);
		ds_addf(c, "    md_%s_%d = UiMarkdown_Create(ui->gfx, s_%s_ids[%d], NULL);\n", ws, l, ws, l);
		ds_addf(c, "    if (md_%s_%d) { UiMarkdown_SetText(md_%s_%d, txt_%s_%d); if (s_%s_rd) UiMarkdown_SetBasePath(md_%s_%d, s_%s_rd); }\n", ws, l, ws, l, ws, l, ws, ws, l, ws);
		break;
	case UI_FN_WEBVIEW:
		ds_addf(c, "    { UiWebViewConfig cfg; UiWebViewConfig_Default(&cfg);\n");
		ds_addf(c, "      web_%s_%d = UiWebView_Create(ui->gfx, s_%s_ids[%d], &cfg, NULL); }\n", ws, l, ws, l);
		ds_addf(c, "    src_%s_%d = fstrdup(kNodes[%d].src);\n", ws, l, l);
		ds_addf(c, "    if (web_%s_%d && kNodes[%d].src[0]) { wchar_t *u = fwide(kNodes[%d].src); if (u) { UiWebView_Navigate(web_%s_%d, u); free(u); } }\n", ws, l, l, l, ws, l);
		break;
	default:
		break;
	}
}

/* 转场时临时平移整棵页面子树的 rect; 页面回调画完立即还原. */
static void cg_emit_shift_list(UiDStr *c, const UiFormDoc *doc, int gidx,
	const int *nmap, const char *ws)
{
	int i, cl = nmap[gidx];
	if (cl < 0) return;
	ds_addf(c, "        s_%s_rects[%d].x += dx; s_%s_rects[%d].y += dy;\n",
		ws, cl, ws, cl);
	for (i = 0; i < doc->nodes[gidx].childCount; i++)
		cg_emit_shift_list(c, doc, doc->nodes[gidx].children[i], nmap, ws);
}

/* 逐节点绘制函数 d_<ws>_<l>: 类型已解析, 直调控件 + 内联事件. */
static void cg_emit_draw_node(UiDStr *c, const UiFormDoc *doc, int gidx,
	int l, const char *ws, const int *nmap)
{
	const UiFormNode *n = &doc->nodes[gidx];
	int i;
	if (n->type == UI_FN_TABS) {
		int cnt = n->childCount;
		ds_addf(c, "static void pg_%s_%d_shift(int page, float dx, float dy)\n{\n    switch (page) {\n", ws, l);
		for (i = 0; i < cnt; i++) {
			ds_addf(c, "    case %d:\n", i);
			cg_emit_shift_list(c, doc, n->children[i], nmap, ws);
			ds_add(c, "        break;\n");
		}
		ds_add(c, "    default: break;\n    }\n}\n\n");
		ds_addf(c, "static void pg_%s_%d_page(UiContext *ui, void *user, int index, UiRect rc, int interactive)\n{\n", ws, l);
		ds_add(c, "    float dx, dy;\n    (void)user; (void)interactive;\n    switch (index) {\n");
		for (i = 0; i < cnt; i++) {
			int cl = nmap[n->children[i]];
			ds_addf(c, "    case %d: {\n        dx = rc.x - s_%s_rects[%d].x; dy = rc.y - s_%s_rects[%d].y;\n", i, ws, cl, ws, cl);
			ds_addf(c, "        if (dx != 0.0f || dy != 0.0f) pg_%s_%d_shift(index, dx, dy);\n", ws, l);
			ds_addf(c, "        d_%s_%d(ui, s_%s_rects[%d]);\n", ws, cl, ws, cl);
			ds_addf(c, "        if (dx != 0.0f || dy != 0.0f) pg_%s_%d_shift(index, -dx, -dy);\n", ws, l);
			ds_add(c, "    } break;\n");
		}
		ds_add(c, "    default: break;\n    }\n}\n\n");
	}
	ds_addf(c, "static void d_%s_%d(UiContext *ui, UiRect r)\n{\n", ws, l);
	ds_add(c, "    UiTheme *t = ui->theme; Gfx *g = ui->gfx;\n");
	ds_addf(c, "    UiPopupManager *pm = s_%s_pm;\n", ws);
	ds_addf(c, "    if (!kNodes[%d].visible || r.w <= 0.0f || r.h <= 0.0f) return;\n", l);
	if (n->type == UI_FN_TABS) {
		ds_add(c, "    const char **labels; UiTabStyle stl; UiRect inner, page; float hh; int sel, ci;\n");
		ds_addf(c, "    int cnt = kNodes[%d].childCount;\n", l);
		ds_addf(c, "    if (cnt > tabcap_%s_%d) { const char **nx = (const char **)realloc(tab_%s_%d, (size_t)cnt * sizeof(*nx)); if (!nx) return; tab_%s_%d = nx; tabcap_%s_%d = cnt; }\n", ws, l, ws, l, ws, l, ws, l);
		ds_addf(c, "    labels = tab_%s_%d;\n", ws, l);
		ds_addf(c, "    if (cnt != w_%s_%d.count) UiTabBar_SetCount(&w_%s_%d, cnt);\n", ws, l, ws, l);
		ds_addf(c, "    { int j; for (j = 0; j < cnt; j++) labels[j] = kNodes[kNodes[%d].children[j]].name; }\n", l);
		ds_addf(c, "    sel = kNodes[%d].selected; if (sel < 0) sel = 0; if (sel >= cnt) sel = cnt > 0 ? cnt - 1 : -1;\n", l);
		ds_addf(c, "    if (kNodes[%d].variant == 1) stl = UiTabStyle_Pill(); else if (kNodes[%d].variant == 2) stl = UiTabStyle_Card(); else stl = UiTabStyle_Line();\n", l, l);
		ds_addf(c, "    dn_inset(r, kNodes[%d].padding, &inner);\n", l);
		ds_addf(c, "    UiTabBar_SetSelected(&w_%s_%d, sel);\n", ws, l);
		ds_addf(c, "    ci = UiTabBar_Draw(&w_%s_%d, ui, inner, labels, &stl, kNodes[%d].enabled);\n", ws, l, l);
		ds_addf(c, "    if (ci >= 0) { kNodes[%d].selected = ci; if (kNodes[%d].tabAnimAxis > 0 && kNodes[%d].tabAnimMs > 0.0f) UiTabPager_GoTo(&pg_%s_%d, ui, ci, 1); else UiTabPager_GoTo(&pg_%s_%d, ui, ci, 0); ", l, l, l, ws, l, ws, l);
		cg_event(c, n, ws, l, 2);
		ds_add(c, "}\n");
		ds_addf(c, "    hh = dn_tabs_header_h(kNodes[%d].variant); if (hh > inner.h) hh = inner.h;\n", l);
		ds_add(c, "    page = Ui_Rect(inner.x, inner.y + hh, inner.w, inner.h - hh); if (page.h < 0.0f) page.h = 0.0f;\n");
		ds_addf(c, "    if (kNodes[%d].variant == 2 && page.w > 0.0f && page.h > 0.0f) Gfx_FillRect(g, page, stl.contentBg ? stl.contentBg : t->card);\n", l);
		ds_addf(c, "    sel = kNodes[%d].selected; if (sel < 0) sel = 0; if (sel >= cnt) sel = cnt > 0 ? cnt - 1 : -1;\n", l);
		ds_addf(c, "    if (sel >= 0 && pg_%s_%d.to != sel) UiTabPager_GoTo(&pg_%s_%d, ui, sel, 0);\n", ws, l, ws, l);
		ds_addf(c, "    if (sel >= 0) UiTabPager_Draw(&pg_%s_%d, ui, page, pg_%s_%d_page, NULL);\n", ws, l, ws, l);
		ds_add(c, "    else Gfx_Text(g, t->fSmall, \"标签页: 无子页\", page, t->text4, GFX_TEXT_CENTER | GFX_TEXT_VCENTER);\n");
		ds_addf(c, "    UiTabBar_DrawActive(&w_%s_%d, ui, labels, &stl);\n", ws, l);
		ds_add(c, "    return;\n}\n\n");
		return;
	}
	if (n->type == UI_FN_SCROLL) {
		ds_add(c, "    UiRect inner; UiScrollPadding pad;\n");
		ds_addf(c, "    dn_inset(r, kNodes[%d].padding, &inner);\n", l);
		ds_addf(c, "    pad.left = kNodes[%d].padding[0]; pad.top = kNodes[%d].padding[1]; pad.right = kNodes[%d].padding[2]; pad.bottom = kNodes[%d].padding[3];\n", l, l, l, l);
		ds_addf(c, "    UiScrollView_SetPadding(&w_%s_%d, pad);\n", ws, l);
		ds_addf(c, "    UiScrollView_Begin(&w_%s_%d, ui, r, inner.w, sch_%s_%d);\n", ws, l, ws, l);
		for (i = 0; i < n->childCount; i++) {
			int cl = nmap[n->children[i]];
			ds_addf(c, "    d_%s_%d(ui, s_%s_rects[%d]);\n", ws, cl, ws, cl);
		}
		ds_addf(c, "    UiScrollView_End(&w_%s_%d, ui);\n", ws, l);
		ds_add(c, "    return;\n}\n\n");
		return;
	}
	if (UiForm_IsContainer(n->type)) {
		if (n->type == UI_FN_PANEL)
			ds_addf(c, "    Gfx_FillRoundRect(g, r, kNodes[%d].radius > 0.0f ? kNodes[%d].radius : 0.0f, t->card);\n", l, l);
		for (i = 0; i < n->childCount; i++) {
			int cl = nmap[n->children[i]];
			ds_addf(c, "    d_%s_%d(ui, s_%s_rects[%d]);\n", ws, cl, ws, cl);
		}
		ds_add(c, "    return;\n}\n\n");
		return;
	}
	switch (n->type) {
	case UI_FN_LABEL:
		ds_add(c, "    { uint32_t flags = GFX_TEXT_ELLIPSIS; UiRect tr = r;\n");
		ds_addf(c, "    if (kNodes[%d].textAlign == UI_FN_ALIGN_CENTER) flags |= GFX_TEXT_CENTER; else if (kNodes[%d].textAlign == UI_FN_ALIGN_END) flags |= GFX_TEXT_RIGHT;\n", l, l);
		ds_addf(c, "    if (kNodes[%d].textVAlign == UI_FN_VALIGN_CENTER) flags |= GFX_TEXT_VCENTER; else if (kNodes[%d].textVAlign == UI_FN_VALIGN_BOTTOM) { float th = Gfx_TextHeight(g, t->fBody); if (th < tr.h) { tr.y += tr.h - th; tr.h = th; } }\n", l, l);
		ds_addf(c, "    Gfx_Text(g, t->fBody, kNodes[%d].text, tr, kNodes[%d].enabled ? t->text : t->btnDisabledText, flags); }\n", l, l);
		break;
	case UI_FN_BUTTON:
		ds_addf(c, "    if (Ui_Button(ui, s_%s_ids[%d], r, kNodes[%d].text, kNodes[%d].variant == 1 ? UI_BTN_PRIMARY : (kNodes[%d].variant == 2 ? UI_BTN_DANGER : UI_BTN_SECONDARY), kNodes[%d].enabled)) { ",
			ws, l, l, l, l, l);
		cg_event(c, n, ws, l, 1);
		ds_add(c, "}\n");
		break;
	case UI_FN_INPUT:
		ds_addf(c, "    { char *buf; UiInput_SetRect(&w_%s_%d, 0, r); UiInput_Draw(&w_%s_%d, 0);\n", ws, l, ws, l);
		ds_addf(c, "    buf = futf8(UiInput_Edit(&w_%s_%d, 0)->text, UiInput_Edit(&w_%s_%d, 0)->len);\n", ws, l, ws, l);
		ds_addf(c, "    if (buf) { if (strcmp(buf, txt_%s_%d) != 0) { char *nx = fstrdup(buf); if (nx) { free(txt_%s_%d); txt_%s_%d = nx; ", ws, l, ws, l, ws, l);
		cg_event(c, n, ws, l, 2);
		ds_add(c, "} } free(buf); } }\n");
		break;
	case UI_FN_CHECKBOX:
		ds_addf(c, "    if (Ui_Checkbox(&w_%s_%d, ui, r, kNodes[%d].text, kNodes[%d].enabled)) { kNodes[%d].checked = w_%s_%d.checked; ", ws, l, l, l, l, ws, l);
		cg_event(c, n, ws, l, 2);
		ds_add(c, "}\n");
		break;
	case UI_FN_SWITCH:
		ds_addf(c, "    if (Ui_Switch(&w_%s_%d, ui, r, kNodes[%d].text, kNodes[%d].enabled)) { kNodes[%d].checked = w_%s_%d.on; ", ws, l, l, l, l, ws, l);
		cg_event(c, n, ws, l, 2);
		ds_add(c, "}\n");
		break;
	case UI_FN_SLIDER:
		ds_addf(c, "    { float lo = kNodes[%d].valueMin, hi = kNodes[%d].valueMax; if (hi <= lo) hi = lo + 1.0f;\n", l, l);
		ds_addf(c, "    if (!w_%s_%d.dragging) { float nm = fnorm(&kNodes[%d], kNodes[%d].value); if (w_%s_%d.value != nm) UiSlider_SetValue(&w_%s_%d, nm); }\n", ws, l, l, l, ws, l, ws, l);
		ds_addf(c, "    if (Ui_Slider(&w_%s_%d, ui, r, NULL, kNodes[%d].enabled)) { kNodes[%d].value = lo + w_%s_%d.value * (hi - lo); ", ws, l, l, l, ws, l);
		cg_event(c, n, ws, l, 2);
		ds_add(c, "} }\n");
		break;
	case UI_FN_PROGRESS:
		ds_addf(c, "    Ui_ProgressBar(ui, r, fnorm(&kNodes[%d], kNodes[%d].value), 1);\n", l, l);
		break;
	case UI_FN_SELECT:
		ds_addf(c, "    fopt_update(&opt_%s_%d, kNodes[%d].options);\n", ws, l, l);
		ds_addf(c, "    UiSelect_SetItems(&w_%s_%d, opt_%s_%d.items, opt_%s_%d.count);\n", ws, l, ws, l, ws, l);
		ds_addf(c, "    if (!w_%s_%d.changed) UiSelect_SetSelected(&w_%s_%d, kNodes[%d].selected >= 0 && kNodes[%d].selected < opt_%s_%d.count ? kNodes[%d].selected : 0);\n", ws, l, ws, l, l, l, ws, l, l);
		ds_addf(c, "    if (Ui_Select(&w_%s_%d, pm, ui, r, kNodes[%d].hint[0] ? kNodes[%d].hint : \"请选择\", kNodes[%d].enabled) || kNodes[%d].selected != w_%s_%d.selected) { kNodes[%d].selected = w_%s_%d.selected; ", ws, l, l, l, l, l, ws, l, l, ws, l);
		cg_event(c, n, ws, l, 2);
		ds_add(c, "}\n");
		break;
	case UI_FN_RADIO:
		ds_addf(c, "    { int slot = s_%s_slot[%d], gi = -1, gi2;\n", ws, l);
		ds_addf(c, "    for (gi2 = 0; gi2 < %d; gi2++) if (kRadio[gi2].uid == kNodes[%d].radioGroupUid && kRadio[gi2].owner == kNodes[%d].owner) { gi = gi2; break; }\n", doc->radioGroupCount, l, l);
		ds_addf(c, "    if (gi >= 0 && slot >= 0 && rgit_%s[gi] && slot < rg_%s[gi].count) Ui_Radio(&rgit_%s[gi][slot], &rg_%s[gi], ui, r, kNodes[%d].text); }\n", ws, ws, ws, ws, l);
		break;
	case UI_FN_IMAGE:
		ds_addf(c, "    { const char *src = kNodes[%d].src; float rad = kNodes[%d].radius > 0.0f ? kNodes[%d].radius : 0.0f;\n", l, l, l);
		ds_addf(c, "    if (!img_%s_%d) { Gfx_FillRoundRect(g, r, rad, Ui_ColorMix(t->card, t->primary.soft, 0.35f)); Gfx_StrokeRoundRect(g, r, rad, t->border, 1.0f); Gfx_Text(g, t->fSmall, kNodes[%d].text[0] ? kNodes[%d].text : \"Image\", r, t->text3, GFX_TEXT_CENTER | GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS); }\n", ws, l, l, l);
		ds_addf(c, "    else { if (!src_%s_%d || strcmp(src_%s_%d, src) != 0) { char *nx = fstrdup(src); if (nx) { free(src_%s_%d); src_%s_%d = nx; }\n", ws, l, ws, l, ws, l, ws, l);
		ds_addf(c, "        if (fisurl(src)) UiImage_LoadUrl(img_%s_%d, src); else if (src[0]) { wchar_t *p = fresolve(s_%s_rd, src); if (p) { UiImage_LoadFile(img_%s_%d, p); free(p); } } else UiImage_Clear(img_%s_%d); }\n", ws, l, ws, ws, l, ws, l);
		ds_addf(c, "        UiImage_SetRect(img_%s_%d, r); UiImage_SetFit(img_%s_%d, kNodes[%d].fit); UiImage_Draw(img_%s_%d, t); } }\n", ws, l, ws, l, l, ws, l);
		break;
	case UI_FN_TEXTAREA:
		ds_addf(c, "    UiTextArea_SetReadonly(&w_%s_%d, kNodes[%d].readonly);\n", ws, l, l);
		ds_addf(c, "    if (Ui_TextArea(&w_%s_%d, ui, r, kNodes[%d].enabled)) { char *buf = futf8(w_%s_%d.text, w_%s_%d.len); if (buf) { char *nx = fstrdup(buf); if (nx) { free(txt_%s_%d); txt_%s_%d = nx; ", ws, l, l, ws, l, ws, l, ws, l, ws, l);
		cg_event(c, n, ws, l, 2);
		ds_add(c, "} free(buf); } }\n");
		break;
	case UI_FN_DATEPICKER:
		ds_addf(c, "    Ui_DatePicker(&w_%s_%d, pm, ui, r, kNodes[%d].hint[0] ? kNodes[%d].hint : NULL, kNodes[%d].enabled);\n", ws, l, l, l, l);
		ds_addf(c, "    if (w_%s_%d.changed || w_%s_%d.committed) { char value[64], end[64];\n", ws, l, ws, l);
		ds_addf(c, "        if (w_%s_%d.hasValue) { UiDate_Format(&w_%s_%d.value, w_%s_%d.format, value, (int)sizeof(value)); free(txt_%s_%d); txt_%s_%d = fstrdup(value); } else { free(txt_%s_%d); txt_%s_%d = fstrdup(\"\"); }\n", ws, l, ws, l, ws, l, ws, l, ws, l, ws, l, ws, l);
		ds_addf(c, "        if (w_%s_%d.mode >= UI_DP_RANGE_DATE) { if (w_%s_%d.hasEnd) { UiDate_Format(&w_%s_%d.end, w_%s_%d.format, end, (int)sizeof(end)); free(de_%s_%d); de_%s_%d = fstrdup(end); } else { free(de_%s_%d); de_%s_%d = fstrdup(\"\"); } }\n", ws, l, ws, l, ws, l, ws, l, ws, l, ws, l, ws, l, ws, l);
		ds_addf(c, "        w_%s_%d.changed = 0; w_%s_%d.committed = 0; ", ws, l, ws, l);
		cg_event(c, n, ws, l, 2);
		ds_add(c, "}\n");
		break;
	case UI_FN_COLORSEL:
		ds_addf(c, "    if (UiColorSelect_Draw(&w_%s_%d, pm, ui, r, kNodes[%d].enabled)) { kNodes[%d].color = UiColorSelect_GetColor(&w_%s_%d); ", ws, l, l, l, ws, l);
		cg_event(c, n, ws, l, 2);
		ds_add(c, "}\n");
		ds_addf(c, "    if (w_%s_%d.committed) { w_%s_%d.committed = 0; kNodes[%d].color = UiColorSelect_GetColor(&w_%s_%d); }\n", ws, l, ws, l, l, ws, l);
		break;
	case UI_FN_SEPARATOR:
		ds_add(c, "    Gfx_Line(g, r.x, r.y + r.h * 0.5f, r.x + r.w, r.y + r.h * 0.5f, t->border, 1.0f);\n");
		break;
	case UI_FN_QRCODE:
		ds_addf(c, "    UiQrCode_SetEcc(&w_%s_%d, kNodes[%d].ecc); UiQrCode_SetColors(&w_%s_%d, kNodes[%d].color, kNodes[%d].bgColor);\n", ws, l, l, ws, l, l, l);
		ds_addf(c, "    UiQrCode_SetText(&w_%s_%d, kNodes[%d].text); UiQrCode_SetLogoSrc(&w_%s_%d, kNodes[%d].logoSrc);\n", ws, l, l, ws, l, l);
		ds_addf(c, "    UiQrCode_SetLogoRatio(&w_%s_%d, kNodes[%d].logoRatio); UiQrCode_SetPadding(&w_%s_%d, kNodes[%d].qrPad);\n", ws, l, l, ws, l, l);
		ds_addf(c, "    UiQrCode_Draw(&w_%s_%d, ui, r);\n", ws, l);
		break;
	case UI_FN_RINGPROGRESS:
		ds_addf(c, "    { float max = kNodes[%d].ringMax > 0.0f ? kNodes[%d].ringMax : 100.0f;\n", l, l);
		ds_addf(c, "    UiRingProgress_SetStyle(&w_%s_%d, kNodes[%d].ringWidth, kNodes[%d].color, kNodes[%d].checked);\n", ws, l, l, l, l);
		ds_addf(c, "    UiRingProgress_SetRange(&w_%s_%d, 0.0, max); UiRingProgress_SetValue(&w_%s_%d, (double)dn_clampf(kNodes[%d].value, 0.0f, 1.0f) * max);\n", ws, l, ws, l, l);
		ds_addf(c, "    UiRingProgress_SetTitle(&w_%s_%d, kNodes[%d].text); UiRingProgress_SetUnit(&w_%s_%d, kNodes[%d].hint);\n", ws, l, l, ws, l, l);
		ds_addf(c, "    UiRingProgress_Draw(&w_%s_%d, r); }\n", ws, l);
		break;
	case UI_FN_MENU:
		ds_addf(c, "    { int j, count; fopt_update(&opt_%s_%d, kNodes[%d].options); count = opt_%s_%d.count;\n", ws, l, l, ws, l);
		ds_addf(c, "    if (count > micap_%s_%d) { UiMenuItem *nx = (UiMenuItem *)realloc(mi_%s_%d, (size_t)count * sizeof(*nx)); if (nx) { mi_%s_%d = nx; micap_%s_%d = count; } }\n", ws, l, ws, l, ws, l, ws, l);
		ds_addf(c, "    for (j = 0; j < count; j++) { mi_%s_%d[j].label = opt_%s_%d.items[j]; mi_%s_%d[j].shortcut = NULL; mi_%s_%d[j].flags = strcmp(opt_%s_%d.items[j], \"-\") == 0 ? UI_MENU_DIVIDER : 0; }\n", ws, l, ws, l, ws, l, ws, l, ws, l);
		ds_addf(c, "    UiMenu_SetItems(&w_%s_%d, mi_%s_%d, count);\n", ws, l, ws, l);
		ds_addf(c, "    if (Ui_Button(ui, s_%s_ids[%d], r, kNodes[%d].text[0] ? kNodes[%d].text : \"菜单\", UI_BTN_SECONDARY, kNodes[%d].enabled)) UiMenu_OpenAt(&w_%s_%d, pm, ui, s_%s_ids[%d], r, 1);\n", ws, l, l, l, l, ws, l, ws, l);
		ds_addf(c, "    if (w_%s_%d.changed) { w_%s_%d.changed = 0; kNodes[%d].selected = w_%s_%d.item; ", ws, l, ws, l, l, ws, l);
		cg_event(c, n, ws, l, 2);
		ds_add(c, "} }\n");
		break;
	case UI_FN_NAVBAR:
		ds_addf(c, "    { int j, count, depth; UiId path[8]; fopt_update(&opt_%s_%d, kNodes[%d].options); count = opt_%s_%d.count;\n", ws, l, l, ws, l);
		ds_addf(c, "    if (count > nicap_%s_%d) { UiNavItem *nx = (UiNavItem *)realloc(ni_%s_%d, (size_t)count * sizeof(*nx)); if (nx) { ni_%s_%d = nx; nicap_%s_%d = count; } }\n", ws, l, ws, l, ws, l, ws, l);
		ds_addf(c, "    for (j = 0; j < count; j++) { memset(&ni_%s_%d[j], 0, sizeof(ni_%s_%d[j])); ni_%s_%d[j].id = Ui_Id(\"cui.form.navitem\", %d, j); ni_%s_%d[j].label = opt_%s_%d.items[j]; }\n", ws, l, ws, l, ws, l, l, ws, l, ws, l);
		ds_addf(c, "    UiNavBar_SetItems(&w_%s_%d, ni_%s_%d, count); UiNavBar_Draw(&w_%s_%d, pm, ui, r, kNodes[%d].enabled);\n", ws, l, ws, l, ws, l, l);
		ds_addf(c, "    depth = UiNavBar_TakeChanged(&w_%s_%d, path, 8);\n", ws, l);
		ds_addf(c, "    if (depth > 0) { for (j = 0; j < count; j++) if (ni_%s_%d[j].id == path[0]) { kNodes[%d].selected = j; break; } ", ws, l, l);
		cg_event(c, n, ws, l, 2);
		ds_add(c, "} }\n");
		break;
	case UI_FN_BUTTONGROUP:
		ds_addf(c, "    fopt_update(&opt_%s_%d, kNodes[%d].options);\n", ws, l, l);
		ds_addf(c, "    if (opt_%s_%d.count != w_%s_%d.count) UiButtonGroup_SetCount(&w_%s_%d, opt_%s_%d.count);\n", ws, l, ws, l, ws, l, ws, l);
		ds_addf(c, "    UiButtonGroup_Draw(ui, &w_%s_%d, r, opt_%s_%d.items, NULL, NULL, kNodes[%d].variant);\n", ws, l, ws, l, l);
		ds_addf(c, "    if (w_%s_%d.changed) { w_%s_%d.changed = 0; if (w_%s_%d.mode == UI_BG_SINGLE) kNodes[%d].selected = w_%s_%d.selected; ", ws, l, ws, l, ws, l, l, ws, l);
		cg_event(c, n, ws, l, 2);
		ds_add(c, "}\n");
		break;
	case UI_FN_PAGINATION:
		ds_addf(c, "    if (w_%s_%d.total != kNodes[%d].pageTotal) UiPagination_SetTotal(&w_%s_%d, ui, kNodes[%d].pageTotal);\n", ws, l, l, ws, l, l);
		ds_addf(c, "    if (w_%s_%d.pageSize != (kNodes[%d].pageSize > 0 ? kNodes[%d].pageSize : 10)) UiPagination_SetPageSize(&w_%s_%d, ui, kNodes[%d].pageSize > 0 ? kNodes[%d].pageSize : 10);\n", ws, l, l, l, ws, l, l, l);
		ds_addf(c, "    UiPagination_Draw(&w_%s_%d, ui, r, NULL);\n", ws, l);
		ds_addf(c, "    if (UiPagination_TakeChanged(&w_%s_%d)) { kNodes[%d].value = (float)w_%s_%d.page; ", ws, l, l, ws, l);
		cg_event(c, n, ws, l, 2);
		ds_add(c, "}\n");
		break;
	case UI_FN_LOADING:
		ds_addf(c, "    { UiRect pr = r; if (kNodes[%d].parent >= 0) pr = s_%s_rects[kNodes[%d].parent]; UiLoading_Draw(&w_%s_%d, pr, UiFrame_Now()); }\n", l, ws, l, ws, l);
		break;
	case UI_FN_CODEEDIT:
		ds_addf(c, "    UiCodeEdit_SetReadonly(&w_%s_%d, kNodes[%d].readonly); UiCodeEdit_SetSyntax(&w_%s_%d, kNodes[%d].syntax);\n", ws, l, l, ws, l, l);
		ds_addf(c, "    if (Ui_CodeEdit(&w_%s_%d, ui, r, kNodes[%d].enabled)) { char *buf = futf8(w_%s_%d.ta.text, w_%s_%d.ta.len); if (buf) { char *nx = fstrdup(buf); if (nx) { free(txt_%s_%d); txt_%s_%d = nx; ", ws, l, l, ws, l, ws, l, ws, l, ws, l);
		cg_event(c, n, ws, l, 2);
		ds_add(c, "} free(buf); } }\n");
		break;
	case UI_FN_MARKDOWN:
		ds_addf(c, "    if (!md_%s_%d) { Gfx_FillRoundRect(g, r, 6.0f, t->inputBg); Gfx_StrokeRoundRect(g, r, 6.0f, t->inputBorder, 1.0f); Gfx_Text(g, t->fSmall, kNodes[%d].text[0] ? kNodes[%d].text : \"Markdown\", r, t->text3, GFX_TEXT_CENTER | GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS); }\n", ws, l, l, l);
		ds_addf(c, "    else Ui_Markdown(md_%s_%d, ui, r);\n", ws, l);
		break;
	case UI_FN_WEBVIEW:
		ds_addf(c, "    { const char *src = kNodes[%d].src;\n", l);
		ds_addf(c, "    if (!web_%s_%d) { Gfx_FillRoundRect(g, r, 6.0f, t->inputBg); Gfx_StrokeRoundRect(g, r, 6.0f, t->inputBorder, 1.0f); Gfx_Text(g, t->fSmall, src[0] ? src : \"WebView\", r, t->text3, GFX_TEXT_CENTER | GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS); }\n", ws, l);
		ds_addf(c, "    else { if (!src_%s_%d || strcmp(src_%s_%d, src) != 0) { char *nx = fstrdup(src); if (nx) { free(src_%s_%d); src_%s_%d = nx; } if (src[0]) { wchar_t *u = fwide(src); if (u) { UiWebView_Navigate(web_%s_%d, u); free(u); } } }\n", ws, l, ws, l, ws, l, ws, l, ws, l);
		ds_addf(c, "        Ui_WebView(web_%s_%d, ui, r); } }\n", ws, l);
		break;
	default:
		break;
	}
	ds_add(c, "}\n\n");
}

static int cg_acc_value(int t)
{
	return t == UI_FN_SLIDER || t == UI_FN_PROGRESS ||
		t == UI_FN_RINGPROGRESS || t == UI_FN_PAGINATION;
}

static int cg_acc_text(int t)
{
	return t == UI_FN_INPUT || t == UI_FN_TEXTAREA || t == UI_FN_CODEEDIT ||
		t == UI_FN_DATEPICKER || t == UI_FN_MARKDOWN;
}

static int cg_acc_checked(int t)
{
	return t == UI_FN_CHECKBOX || t == UI_FN_SWITCH;
}

static int cg_acc_selected(int t)
{
	return t == UI_FN_SELECT || t == UI_FN_TABS || t == UI_FN_BUTTONGROUP ||
		t == UI_FN_NAVBAR || t == UI_FN_MENU;
}

/* 类型化访问函数: 按类型适用性吐出, 双写模型活字段 + 控件态 (直调). */
static void cg_accessors(UiDStr *c, UiDStr *h, const char *prefix,
	const char *ws, const UiFormDoc *doc, const int *rev, int lcount)
{
	int l;
	for (l = 0; l < lcount; l++) {
		const UiFormNode *n = &doc->nodes[rev[l]];
		char *ni = cg_ident_alloc(n->id);
		if (!ni) continue;
		if (cg_acc_value(n->type)) {
			ds_addf(h, "void %s_%s_SetValue_%s(float v);\n", prefix, ws, ni);
			ds_addf(h, "float %s_%s_GetValue_%s(void);\n", prefix, ws, ni);
			ds_addf(c, "void %s_%s_SetValue_%s(float v)\n{\n", prefix, ws, ni);
			if (n->type == UI_FN_PAGINATION)
				ds_addf(c, "    int p = (int)v; if (p < 0) p = 0; kNodes[%d].value = (float)p; UiPagination_SetPage(&w_%s_%d, s_%s_ui, p);\n", l, ws, l, ws);
			else if (n->type == UI_FN_SLIDER)
				ds_addf(c, "    v = dn_clampf(v, kNodes[%d].valueMin, kNodes[%d].valueMax > kNodes[%d].valueMin ? kNodes[%d].valueMax : kNodes[%d].valueMin + 1.0f); kNodes[%d].value = v; UiSlider_SetValue(&w_%s_%d, fnorm(&kNodes[%d], v));\n", l, l, l, l, l, l, ws, l, l);
			else if (n->type == UI_FN_RINGPROGRESS)
				ds_addf(c, "    kNodes[%d].value = dn_clampf(v, 0.0f, 1.0f);\n", l);
			else
				ds_addf(c, "    kNodes[%d].value = dn_clampf(v, kNodes[%d].valueMin, kNodes[%d].valueMax > kNodes[%d].valueMin ? kNodes[%d].valueMax : kNodes[%d].valueMin + 1.0f);\n", l, l, l, l, l);
			ds_add(c, "}\n");
			ds_addf(c, "float %s_%s_GetValue_%s(void){ return kNodes[%d].value; }\n", prefix, ws, ni, l);
		}
		if (cg_acc_text(n->type)) {
			ds_addf(h, "void %s_%s_SetText_%s(const char *t);\n", prefix, ws, ni);
			ds_addf(h, "const char *%s_%s_GetText_%s(void);\n", prefix, ws, ni);
			ds_addf(c, "void %s_%s_SetText_%s(const char *t)\n{\n", prefix, ws, ni);
			ds_add(c, "    char *nx; if (!t) t = \"\";\n");
			ds_addf(c, "    nx = fstrdup(t); if (nx) { free(txt_%s_%d); txt_%s_%d = nx; }\n", ws, l, ws, l);
			if (n->type == UI_FN_INPUT)
				ds_addf(c, "    Edit_SetTextUtf8(UiInput_Edit(&w_%s_%d, 0), t);\n", ws, l);
			else if (n->type == UI_FN_TEXTAREA)
				ds_addf(c, "    UiTextArea_SetTextUtf8(&w_%s_%d, t);\n", ws, l);
			else if (n->type == UI_FN_CODEEDIT)
				ds_addf(c, "    UiCodeEdit_SetTextUtf8(&w_%s_%d, t);\n", ws, l);
			else if (n->type == UI_FN_MARKDOWN)
				ds_addf(c, "    if (md_%s_%d) UiMarkdown_SetText(md_%s_%d, t);\n", ws, l, ws, l);
			else if (n->type == UI_FN_DATEPICKER)
				ds_addf(c, "    { UiDateTime v; if (t[0] && UiDate_Parse(t, w_%s_%d.format, &v)) UiDatePicker_SetValue(&w_%s_%d, &v); }\n", ws, l, ws, l);
			ds_add(c, "}\n");
			ds_addf(c, "const char *%s_%s_GetText_%s(void){ return txt_%s_%d ? txt_%s_%d : \"\"; }\n", prefix, ws, ni, ws, l, ws, l);
		}
		if (cg_acc_checked(n->type)) {
			ds_addf(h, "void %s_%s_SetChecked_%s(int on);\n", prefix, ws, ni);
			ds_addf(h, "int %s_%s_GetChecked_%s(void);\n", prefix, ws, ni);
			ds_addf(c, "void %s_%s_SetChecked_%s(int on)\n{\n", prefix, ws, ni);
			ds_addf(c, "    kNodes[%d].checked = on ? 1 : 0;\n", l);
			if (n->type == UI_FN_CHECKBOX)
				ds_addf(c, "    w_%s_%d.checked = kNodes[%d].checked;\n", ws, l, l);
			else
				ds_addf(c, "    w_%s_%d.on = kNodes[%d].checked;\n", ws, l, l);
			ds_add(c, "}\n");
			ds_addf(c, "int %s_%s_GetChecked_%s(void){ return kNodes[%d].checked; }\n", prefix, ws, ni, l);
		}
		if (cg_acc_selected(n->type)) {
			ds_addf(h, "void %s_%s_SetSelected_%s(int i);\n", prefix, ws, ni);
			ds_addf(h, "int %s_%s_GetSelected_%s(void);\n", prefix, ws, ni);
			ds_addf(c, "void %s_%s_SetSelected_%s(int i)\n{\n", prefix, ws, ni);
			ds_add(c, "    if (i < 0) i = 0;\n");
			if (n->type == UI_FN_SELECT)
				ds_addf(c, "    kNodes[%d].selected = i; UiSelect_SetSelected(&w_%s_%d, i);\n", l, ws, l);
			else if (n->type == UI_FN_TABS)
				ds_addf(c, "    if (i < kNodes[%d].childCount) { kNodes[%d].selected = i; UiTabBar_SetSelected(&w_%s_%d, i); UiTabPager_GoTo(&pg_%s_%d, s_%s_ui, i, 0); }\n", l, l, ws, l, ws, l, ws);
			else if (n->type == UI_FN_BUTTONGROUP)
				ds_addf(c, "    kNodes[%d].selected = i; UiButtonGroup_SetSelected(&w_%s_%d, i);\n", l, ws, l);
			else if (n->type == UI_FN_NAVBAR)
				ds_addf(c, "    { UiId path[1]; fopt_update(&opt_%s_%d, kNodes[%d].options); if (i < opt_%s_%d.count) { kNodes[%d].selected = i; path[0] = Ui_Id(\"cui.form.navitem\", %d, i); UiNavBar_SetSelected(&w_%s_%d, path, 1); } }\n", ws, l, l, ws, l, l, l, ws, l);
			else
				ds_addf(c, "    kNodes[%d].selected = i;\n", l);
			ds_add(c, "}\n");
			ds_addf(c, "int %s_%s_GetSelected_%s(void){ return kNodes[%d].selected; }\n", prefix, ws, ni, l);
		}
		ds_addf(h, "void %s_%s_SetVisible_%s(int on);\n", prefix, ws, ni);
		ds_addf(h, "void %s_%s_SetEnabled_%s(int on);\n", prefix, ws, ni);
		ds_addf(c, "void %s_%s_SetVisible_%s(int on){ kNodes[%d].visible = on ? 1 : 0; }\n", prefix, ws, ni, l);
		ds_addf(c, "void %s_%s_SetEnabled_%s(int on){ kNodes[%d].enabled = on ? 1 : 0; }\n", prefix, ws, ni, l);
		dn_free(ni);
	}
}

/* 收集子树局部索引 (用于 Scroll 位移展开). */
static void cg_subtree(const UiFormDoc *doc, int gidx, const int *nmap,
	int *list, int *n, int cap)
{
	int i;
	const UiFormNode *nd = &doc->nodes[gidx];
	for (i = 0; i < nd->childCount; i++) {
		int cl = nmap[nd->children[i]];
		if (cl >= 0 && *n < cap) list[(*n)++] = cl;
		cg_subtree(doc, nd->children[i], nmap, list, n, cap);
	}
}

/* 每宿主: 静态控件 + 展开的 Init/Draw/输入路由/事件 (无 switch(type)/doc 遍历驱动). */
static void cg_emit_host(UiDStr *c, const char *prefix, const char *ws,
	const UiFormDoc *doc, int hostIdx, const int *rev, int count,
	const int *nmap, const int *vmap, int rcount, int hasWeb)
{
	const UiFormHost *w = &doc->hosts[hostIdx];
	int viewLocal = w->view >= 0 ? vmap[w->view] : -1;
	int rootLocal = (w->view >= 0 && doc->views[w->view].root >= 0)
		? nmap[doc->views[w->view].root] : -1;
	int l, gi, first;
	int *sub = NULL;

	cg_emit_statics(c, doc, rev, count, ws);
	if (rcount > 0) {
		ds_addf(c, "static UiRadioGroup rg_%s[%d];\n", ws, rcount);
		ds_addf(c, "static UiRadio *rgit_%s[%d];\n", ws, rcount);
		ds_addf(c, "static int *rgm_%s[%d];\n", ws, rcount);
		ds_addf(c, "static int rgcap_%s[%d];\n", ws, rcount);
		ds_addf(c, "static UiId rgselid_%s[%d];\n", ws, rcount);
	}
	if (w->kind == UI_FH_DIALOG) {
		ds_addf(c, "static UiDialog dlg_%s;\n", ws);
		ds_addf(c, "static int dlgReady_%s;\n", ws);
	}
	ds_add(c, "\n");

	/* radio 收集/准备/同步 (成员随 visible/选中页动态变化, 数据驱动). */
	if (rcount > 0) {
		ds_addf(c, "static void rcol_%s(int l)\n{\n", ws);
		ds_add(c, "    UiFormNode *n = &kNodes[l]; int i, gi;\n");
		ds_add(c, "    if (!n->visible) return;\n");
		ds_add(c, "    if (n->type == UI_FN_RADIO && n->radioGroupUid) {\n");
		ds_addf(c, "        for (gi = 0; gi < %d; gi++) if (kRadio[gi].uid == n->radioGroupUid && kRadio[gi].owner == n->owner) break;\n", rcount);
		ds_addf(c, "        if (gi < %d) {\n", rcount);
		ds_addf(c, "            int slot = rg_%s[gi].count;\n", ws);
		ds_addf(c, "            if (slot >= rgcap_%s[gi]) { int nc = rgcap_%s[gi] > 0 ? rgcap_%s[gi] : 4; UiRadio *ni; int *nm; while (nc <= slot) nc *= 2; ni = (UiRadio *)realloc(rgit_%s[gi], (size_t)nc * sizeof(*ni)); nm = (int *)realloc(rgm_%s[gi], (size_t)nc * sizeof(*nm)); if (!ni || !nm) { free(ni); free(nm); return; } rgit_%s[gi] = ni; rgm_%s[gi] = nm; rgcap_%s[gi] = nc; }\n", ws, ws, ws, ws, ws, ws, ws, ws, ws);
		ds_addf(c, "            rgit_%s[gi][slot].id = fnamed(n, 12);\n", ws);
		ds_addf(c, "            rgit_%s[gi][slot].enabled = kRadio[gi].enabled && n->enabled;\n", ws);
		ds_addf(c, "            rgm_%s[gi][slot] = l;\n", ws);
		ds_addf(c, "            s_%s_slot[l] = slot;\n", ws);
		ds_addf(c, "            if (kRadio[gi].selectedRadioId[0] && strcmp(n->id, kRadio[gi].selectedRadioId) == 0) rgselid_%s[gi] = rgit_%s[gi][slot].id;\n", ws, ws);
		ds_addf(c, "            rg_%s[gi].count++;\n", ws);
		ds_add(c, "        }\n    }\n");
		ds_add(c, "    if (n->type == UI_FN_TABS && n->childCount > 0) { int sel = n->selected; if (sel < 0 || sel >= n->childCount) sel = 0;\n");
		ds_addf(c, "        rcol_%s(n->children[sel]); return; }\n", ws);
		ds_addf(c, "    for (i = 0; i < n->childCount; i++) rcol_%s(n->children[i]);\n", ws);
		ds_add(c, "}\n\n");
		ds_addf(c, "static void rprep_%s(void)\n{\n", ws);
		ds_addf(c, "    int l, gi;\n");
		ds_addf(c, "    for (l = 0; l < %d; l++) s_%s_slot[l] = -1;\n", count, ws);
		ds_addf(c, "    for (gi = 0; gi < %d; gi++) { rg_%s[gi].count = 0; rgselid_%s[gi] = 0; }\n", rcount, ws, ws);
		if (rootLocal >= 0) ds_addf(c, "    rcol_%s(%d);\n", ws, rootLocal);
		ds_addf(c, "    for (gi = 0; gi < %d; gi++) {\n", rcount);
		ds_addf(c, "        UiRadioGroup_SetItems(&rg_%s[gi], rgit_%s[gi], rg_%s[gi].count);\n", ws, ws, ws);
		ds_addf(c, "        if (!rg_%s[gi].changed && rg_%s[gi].selectedId != rgselid_%s[gi]) UiRadioGroup_SetSelectedId(&rg_%s[gi], rgselid_%s[gi]);\n", ws, ws, ws, ws, ws);
		ds_add(c, "    }\n}\n\n");
		ds_addf(c, "static void rsync_%s(void)\n{\n", ws);
		ds_addf(c, "    int gi, j;\n");
		ds_addf(c, "    for (gi = 0; gi < %d; gi++) {\n", rcount);
		ds_addf(c, "        if (!UiRadioGroup_TakeChanged(&rg_%s[gi])) continue;\n", ws);
		ds_addf(c, "        for (j = 0; j < rg_%s[gi].count; j++) if (rgit_%s[gi][j].id == rg_%s[gi].selectedId) {\n", ws, ws, ws);
		ds_addf(c, "            int ml = rgm_%s[gi][j];\n", ws);
		ds_add(c, "            switch (gi) {\n");
		{
			int compact = 0;
			for (gi = 0; gi < doc->radioGroupCount; gi++) {
				const UiFormRadioGroup *rg = &doc->radioGroups[gi];
				char *id;
				if (rg->owner < 0 || rg->owner >= doc->viewCount || vmap[rg->owner] < 0) continue;
				id = rg->onChange[0] ? cg_ident_alloc(rg->onChange) : NULL;
				if (id) {
					ds_addf(c, "            case %d: on_%s(s_%s_user, kNodes[ml].id); break;\n", compact, id, ws);
					dn_free(id);
				}
				compact++;
			}
		}
		ds_add(c, "            default: break;\n            }\n            break;\n        }\n    }\n}\n\n");
	}

	/* Init */
	ds_addf(c, "void %s_%s_Init(UiContext *ui, UiPopupManager *pm, UiIme *ime, void *user)\n{\n", prefix, ws);
	ds_add(c, "    int gi; (void)gi; (void)ui; (void)ime;\n");
	ds_addf(c, "    s_%s_ui = ui; s_%s_pm = pm; s_%s_ime = ime; s_%s_user = user;\n", ws, ws, ws, ws);
	ds_addf(c, "    s_%s_hv = -1; s_%s_pr = -1;\n", ws, ws);
	ds_addf(c, "    UiTooltip_Init(&s_%s_tip, Ui_Id(\"cui.form.tip\", %d, 0));\n", ws, hostIdx);
	if (rcount > 0)
		ds_addf(c, "    for (gi = 0; gi < %d; gi++) UiRadioGroup_Init(&rg_%s[gi], Ui_Id(\"cui.form.radiogroup\", kRadio[gi].uid, kRadio[gi].owner));\n", rcount, ws);
	if (w->kind == UI_FH_DIALOG) {
		ds_addf(c, "    UiDialog_Init(&dlg_%s, Ui_Id(\"cui.form.dialog\", %d, 0));\n", ws, hostIdx);
		ds_addf(c, "    UiDialog_AttachIme(&dlg_%s, ime); dlgReady_%s = 1;\n", ws, ws);
	}
	for (l = 0; l < count; l++)
		cg_emit_init_node(c, doc, rev[l], l, ws, viewLocal);
	/* radio 节点命名 id */
	for (l = 0; l < count; l++)
		if (doc->nodes[rev[l]].type == UI_FN_RADIO)
			ds_addf(c, "    s_%s_ids[%d] = fnamed(&kNodes[%d], 12);\n", ws, l, l);
	ds_add(c, "}\n\n");

	/* 逐节点绘制函数 (类型已解析为直调) */
	for (l = 0; l < count; l++)
		ds_addf(c, "static void d_%s_%d(UiContext *ui, UiRect r);\n", ws, l);
	ds_add(c, "\n");
	for (l = 0; l < count; l++)
		cg_emit_draw_node(c, doc, rev[l], l, ws, nmap);

	/* Draw 核心 */
	ds_addf(c, "static void frame_%s(UiRect rc)\n{\n", ws);
	ds_addf(c, "    UiContext *ui = s_%s_ui; double now; float dt;\n", ws);
	ds_add(c, "    if (!ui) return;\n");
	ds_addf(c, "    UiForm_Layout(&kDoc, %d, rc, s_%s_rects, %d);\n", viewLocal, ws, count);
	ds_addf(c, "    now = UiFrame_Now(); dt = s_%s_lastNow > 0.0 ? (float)(now - s_%s_lastNow) : 16.0f;\n", ws, ws);
	ds_add(c, "    if (dt < 0.0f) dt = 0.0f; if (dt > 100.0f) dt = 100.0f;\n");
	ds_addf(c, "    s_%s_lastNow = now; s_%s_rc = rc;\n", ws, ws);
	sub = (int *)dn_alloc((size_t)(count > 0 ? count : 1) * sizeof(int));
	for (l = 0; l < count; l++) {
		const UiFormNode *n = &doc->nodes[rev[l]];
		if (n->type == UI_FN_SCROLL) {
			int sn = 0, j;
			ds_addf(c, "    if (kNodes[%d].visible) {\n", l);
			ds_addf(c, "        sch_%s_%d = UiForm_ScrollContentH(&kDoc, %d);\n", ws, l, rev[l]);
			ds_addf(c, "        UiScrollView_Tick(&w_%s_%d, ui, dt);\n", ws, l);
			ds_addf(c, "        { float off = w_%s_%d.offset;\n", ws, l);
			cg_subtree(doc, rev[l], nmap, sub, &sn, count);
			for (j = 0; j < sn; j++)
				ds_addf(c, "        s_%s_rects[%d].y -= off;\n", ws, sub[j]);
			ds_add(c, "        }\n    }\n");
		} else if (n->type == UI_FN_LOADING) {
			ds_addf(c, "    if (kNodes[%d].visible) UiLoading_Show(&w_%s_%d); else UiLoading_Hide(&w_%s_%d);\n", l, ws, l, ws, l);
			ds_addf(c, "    UiLoading_Tick(&w_%s_%d, now);\n", ws, l);
		} else if (n->type == UI_FN_TABS && n->visible) {
			ds_addf(c, "    UiTabPager_Tick(&pg_%s_%d, ui, dt);\n", ws, l);
		}
	}
	dn_free(sub); sub = NULL;
	if (rcount > 0) ds_addf(c, "    rprep_%s();\n", ws);
	/* 焦点 id: 首个聚焦 input (展开 else-if) */
	first = 1;
	for (l = 0; l < count; l++) {
		if (doc->nodes[rev[l]].type != UI_FN_INPUT) continue;
		ds_addf(c, "    %sif (w_%s_%d.focus >= 0) Ui_SetFocusId(ui, s_%s_ids[%d]);\n",
			first ? "" : "else ", ws, l, ws, l);
		first = 0;
	}
	if (rootLocal >= 0)
		ds_addf(c, "    d_%s_%d(ui, s_%s_rects[%d]);\n", ws, rootLocal, ws, rootLocal);
	if (rcount > 0) ds_addf(c, "    rsync_%s();\n", ws);
	ds_addf(c, "    if (s_%s_hv >= 0 && s_%s_hv < %d && kNodes[s_%s_hv].tip[0] && s_%s_hvid)\n", ws, ws, count, ws, ws);
	ds_addf(c, "        UiTooltip_Update(&s_%s_tip, ui, s_%s_hvid, s_%s_rects[s_%s_hv], kNodes[s_%s_hv].tip, now);\n", ws, ws, ws, ws, ws);
	ds_add(c, "}\n\n");

	/* 公开 Draw */
	if (w->kind != UI_FH_DIALOG) {
		ds_addf(c, "void %s_%s_Draw(UiRect rc)\n{\n", prefix, ws);
		if (w->kind == UI_FH_WINDOW) {
			ds_addf(c, "    UiContext *ui = s_%s_ui; UiTheme *t; Gfx *g;\n", ws);
			ds_add(c, "    if (!ui || !ui->theme || !ui->gfx || rc.w <= 0.0f || rc.h <= 0.0f) return;\n");
			ds_add(c, "    t = ui->theme; g = ui->gfx;\n");
			ds_add(c, "    Gfx_FillRoundRectGradV(g, rc, t->windowRadius, t->page, t->page2);\n");
			ds_add(c, "    Gfx_StrokeRoundRect(g, Ui_Rect(rc.x + 0.5f, rc.y + 0.5f, rc.w - 1.0f, rc.h - 1.0f), t->windowRadius - 0.5f, t->frame, 1.0f);\n");
		}
		ds_addf(c, "    frame_%s(rc);\n}\n\n", ws);
	}

	/* DrawOverlay */
	ds_addf(c, "void %s_%s_DrawOverlay(void)\n{\n", prefix, ws);
	ds_addf(c, "    UiContext *ui = s_%s_ui; UiPopupManager *pm = s_%s_pm;\n", ws, ws);
	ds_add(c, "    if (!ui) return;\n");
	for (l = 0; l < count; l++) {
		const UiFormNode *n = &doc->nodes[rev[l]];
		if (n->type == UI_FN_SELECT)
			ds_addf(c, "    UiSelect_DrawPopup(&w_%s_%d, pm, ui);\n", ws, l);
		else if (n->type == UI_FN_DATEPICKER)
			ds_addf(c, "    UiDatePicker_DrawPopup(&w_%s_%d, pm, ui);\n", ws, l);
		else if (n->type == UI_FN_COLORSEL)
			ds_addf(c, "    UiColorSelect_DrawPopup(&w_%s_%d, pm, ui);\n", ws, l);
		else if (n->type == UI_FN_MENU)
			ds_addf(c, "    UiMenu_Draw(&w_%s_%d, pm, ui);\n", ws, l);
		else if (n->type == UI_FN_NAVBAR)
			ds_addf(c, "    UiNavBar_DrawPopups(&w_%s_%d, pm, ui);\n", ws, l);
	}
	ds_addf(c, "    if (s_%s_toastReady) UiToast_Draw(ui, &s_%s_toast, UiFrame_Now(), s_%s_rc.w, s_%s_rc.h);\n", ws, ws, ws, ws);
	ds_addf(c, "    UiTooltip_Draw(&s_%s_tip, ui);\n}\n\n", ws);

	/* EndFrame */
	ds_addf(c, "void %s_%s_EndFrame(void)\n{\n", prefix, ws);
	for (l = 0; l < count; l++) {
		const UiFormNode *n = &doc->nodes[rev[l]];
		if (n->type == UI_FN_COLORSEL)
			ds_addf(c, "    UiColorSelect_EndFrame(&w_%s_%d, UiFrame_Now());\n", ws, l);
		else if (n->type == UI_FN_RINGPROGRESS)
			ds_addf(c, "    UiRingProgress_EndFrame(&w_%s_%d);\n", ws, l);
		else if (n->type == UI_FN_LOADING)
			ds_addf(c, "    UiLoading_EndFrame(&w_%s_%d, UiFrame_Now());\n", ws, l);
	}
	ds_addf(c, "    if (s_%s_toastReady) UiToast_EndFrame(&s_%s_toast, UiFrame_Now(), s_%s_rc.w, s_%s_rc.h);\n}\n\n", ws, ws, ws, ws);

	/* Key */
	ds_addf(c, "int %s_%s_Key(UINT vk)\n{\n", prefix, ws);
	ds_addf(c, "    UiContext *ui = s_%s_ui; UiPopupManager *pm = s_%s_pm;\n", ws, ws);
	ds_add(c, "    if (!ui) return 0;\n");
	if (rcount > 0) {
		ds_addf(c, "    rprep_%s();\n", ws);
		ds_addf(c, "    { int gi; for (gi = 0; gi < %d; gi++) if (kRadio[gi].enabled && UiRadioGroup_Key(&rg_%s[gi], ui, vk)) { rsync_%s(); return 1; } }\n", rcount, ws, ws);
	}
	for (l = 0; l < count; l++) {
		const UiFormNode *n = &doc->nodes[rev[l]];
		switch (n->type) {
		case UI_FN_DATEPICKER:
			ds_addf(c, "    if (UiDatePicker_Key(&w_%s_%d, pm, ui, vk)) return 1;\n", ws, l); break;
		case UI_FN_COLORSEL:
			ds_addf(c, "    if (UiColorSelect_Key(&w_%s_%d, pm, ui, vk)) return 1;\n", ws, l); break;
		case UI_FN_TEXTAREA:
			ds_addf(c, "    if (UiTextArea_Key(&w_%s_%d, ui, vk)) return 1;\n", ws, l); break;
		case UI_FN_TABS:
			ds_addf(c, "    { int before = w_%s_%d.selected; if (UiTabBar_Key(&w_%s_%d, ui, vk)) { if (w_%s_%d.selected != before) { kNodes[%d].selected = w_%s_%d.selected; UiTabPager_GoTo(&pg_%s_%d, ui, kNodes[%d].selected, kNodes[%d].tabAnimAxis > 0 && kNodes[%d].tabAnimMs > 0.0f); ", ws, l, ws, l, ws, l, l, ws, l, ws, l, l, l, l);
			cg_event(c, n, ws, l, 2);
			ds_add(c, "} return 1; } }\n");
			break;
		case UI_FN_CODEEDIT:
			ds_addf(c, "    if (UiCodeEdit_Key(&w_%s_%d, ui, vk)) return 1;\n", ws, l); break;
		case UI_FN_MENU:
			ds_addf(c, "    if (UiMenu_Key(&w_%s_%d, pm, ui, vk)) return 1;\n", ws, l); break;
		case UI_FN_NAVBAR:
			ds_addf(c, "    if (UiNavBar_Key(&w_%s_%d, pm, ui, vk)) { UiId path[8]; int depth = UiNavBar_TakeChanged(&w_%s_%d, path, 8); if (depth > 0) { int j; fopt_update(&opt_%s_%d, kNodes[%d].options); for (j = 0; j < opt_%s_%d.count; j++) if (ni_%s_%d[j].id == path[0]) { kNodes[%d].selected = j; break; } ", ws, l, ws, l, ws, l, l, ws, l, ws, l, l);
			cg_event(c, n, ws, l, 2);
			ds_add(c, "} return 1; }\n");
			break;
		case UI_FN_BUTTONGROUP:
			ds_addf(c, "    if (UiButtonGroup_Key(ui, &w_%s_%d, vk)) { if (w_%s_%d.changed) { w_%s_%d.changed = 0; if (w_%s_%d.mode == UI_BG_SINGLE) kNodes[%d].selected = w_%s_%d.selected; ", ws, l, ws, l, ws, l, ws, l, l, ws, l);
			cg_event(c, n, ws, l, 2);
			ds_add(c, "} return 1; }\n");
			break;
		case UI_FN_PAGINATION:
			ds_addf(c, "    if (UiPagination_Key(&w_%s_%d, ui, vk)) { if (UiPagination_TakeChanged(&w_%s_%d)) { kNodes[%d].value = (float)w_%s_%d.page; ", ws, l, ws, l, l, ws, l);
			cg_event(c, n, ws, l, 2);
			ds_add(c, "} return 1; }\n");
			break;
		default: break;
		}
	}
	first = 1;
	for (l = 0; l < count; l++) {
		if (doc->nodes[rev[l]].type != UI_FN_INPUT) continue;
		ds_addf(c, "    %sif (w_%s_%d.focus >= 0) return UiInput_Key(&w_%s_%d, ui->hwnd, vk);\n",
			first ? "" : "else ", ws, l, ws, l);
		first = 0;
	}
	ds_add(c, "    return 0;\n}\n\n");

	/* Char */
	ds_addf(c, "int %s_%s_Char(wchar_t ch)\n{\n", prefix, ws);
	ds_addf(c, "    UiContext *ui = s_%s_ui;\n", ws);
	ds_add(c, "    if (!ui) return 0;\n");
	for (l = 0; l < count; l++) {
		const UiFormNode *n = &doc->nodes[rev[l]];
		if (n->type == UI_FN_DATEPICKER)
			ds_addf(c, "    if (UiDatePicker_Char(&w_%s_%d, ui, ch)) return 1;\n", ws, l);
		else if (n->type == UI_FN_COLORSEL)
			ds_addf(c, "    if (UiColorSelect_Char(&w_%s_%d, ui, ch)) return 1;\n", ws, l);
		else if (n->type == UI_FN_TEXTAREA)
			ds_addf(c, "    if (UiTextArea_Char(&w_%s_%d, ui, ch)) return 1;\n", ws, l);
		else if (n->type == UI_FN_CODEEDIT)
			ds_addf(c, "    if (UiCodeEdit_Char(&w_%s_%d, ui, ch)) return 1;\n", ws, l);
	}
	first = 1;
	for (l = 0; l < count; l++) {
		if (doc->nodes[rev[l]].type != UI_FN_INPUT) continue;
		ds_addf(c, "    %sif (w_%s_%d.focus >= 0) return UiInput_Char(&w_%s_%d, ch);\n",
			first ? "" : "else ", ws, l, ws, l);
		first = 0;
	}
	ds_add(c, "    return 0;\n}\n\n");

	/* OnIme */
	ds_addf(c, "void %s_%s_OnIme(void)\n{\n", prefix, ws);
	ds_addf(c, "    UiContext *ui = s_%s_ui;\n", ws);
	ds_add(c, "    if (!ui) return;\n");
	for (l = 0; l < count; l++) {
		const UiFormNode *n = &doc->nodes[rev[l]];
		if (n->type == UI_FN_DATEPICKER)
			ds_addf(c, "    UiDatePicker_OnIme(&w_%s_%d, ui);\n", ws, l);
		else if (n->type == UI_FN_COLORSEL)
			ds_addf(c, "    UiColorSelect_OnIme(&w_%s_%d, ui);\n", ws, l);
		else if (n->type == UI_FN_TEXTAREA)
			ds_addf(c, "    UiTextArea_OnIme(&w_%s_%d, ui);\n", ws, l);
		else if (n->type == UI_FN_CODEEDIT)
			ds_addf(c, "    UiCodeEdit_OnIme(&w_%s_%d, ui);\n", ws, l);
	}
	first = 1;
	for (l = 0; l < count; l++) {
		if (doc->nodes[rev[l]].type != UI_FN_INPUT) continue;
		ds_addf(c, "    %sif (w_%s_%d.focus >= 0) UiInput_OnIme(&w_%s_%d);\n",
			first ? "" : "else ", ws, l, ws, l);
		first = 0;
	}
	ds_add(c, "}\n\n");

	/* MouseDown */
	ds_addf(c, "void %s_%s_MouseDown(float x, float y)\n{\n", prefix, ws);
	ds_addf(c, "    UiContext *ui = s_%s_ui; UiId hit; int used = 0;\n", ws);
	ds_add(c, "    if (!ui) return;\n");
	ds_addf(c, "    s_%s_pr = UiForm_FindNodeAt(&kDoc, %d, s_%s_rects, x, y);\n", ws, viewLocal, ws);
	for (l = 0; l < count; l++)
		if (doc->nodes[rev[l]].type == UI_FN_COLORSEL)
			ds_addf(c, "    used |= UiColorSelect_Mouse(&w_%s_%d, ui, UI_COLOR_MOUSE_DOWN, x, y);\n", ws, l);
	ds_add(c, "    if (used) {");
	for (l = 0; l < count; l++)
		if (doc->nodes[rev[l]].type == UI_FN_COLORSEL)
			ds_addf(c, " UiColorSelect_EndFrame(&w_%s_%d, UiFrame_Now());", ws, l);
	ds_add(c, " return; }\n");
	ds_add(c, "    hit = Ui_HitTest(ui, x, y);\n");
	/* 焦点清除: 命中 input 保留其焦点, 其余清除 (展开) */
	for (l = 0; l < count; l++) {
		if (doc->nodes[rev[l]].type != UI_FN_INPUT) continue;
		ds_addf(c, "    if (hit != s_%s_ids[%d]) w_%s_%d.focus = -1;\n", ws, l, ws, l);
	}
	for (l = 0; l < count; l++)
		if (doc->nodes[rev[l]].type == UI_FN_INPUT)
			ds_addf(c, "    UiInput_MouseDown(&w_%s_%d, hit, x);\n", ws, l);
	ds_add(c, "}\n\n");

	/* MouseMove */
	ds_addf(c, "void %s_%s_MouseMove(float x, float y)\n{\n", prefix, ws);
	ds_addf(c, "    UiContext *ui = s_%s_ui; int used = 0;\n", ws);
	ds_add(c, "    if (!ui) return;\n");
	ds_addf(c, "    s_%s_hv = UiForm_FindNodeAt(&kDoc, %d, s_%s_rects, x, y);\n", ws, viewLocal, ws);
	ds_addf(c, "    s_%s_hvid = Ui_HitTest(ui, x, y);\n", ws);
	for (l = 0; l < count; l++)
		if (doc->nodes[rev[l]].type == UI_FN_COLORSEL)
			ds_addf(c, "    used |= UiColorSelect_Mouse(&w_%s_%d, ui, UI_COLOR_MOUSE_MOVE, x, y);\n", ws, l);
	ds_add(c, "    if (used) {");
	for (l = 0; l < count; l++)
		if (doc->nodes[rev[l]].type == UI_FN_COLORSEL)
			ds_addf(c, " UiColorSelect_EndFrame(&w_%s_%d, UiFrame_Now());", ws, l);
	ds_add(c, " return; }\n");
	for (l = 0; l < count; l++)
		if (doc->nodes[rev[l]].type == UI_FN_INPUT)
			ds_addf(c, "    UiInput_MouseMove(&w_%s_%d, x);\n", ws, l);
	ds_add(c, "}\n\n");

	/* MouseUp */
	ds_addf(c, "void %s_%s_MouseUp(void)\n{\n", prefix, ws);
	ds_addf(c, "    UiContext *ui = s_%s_ui; int used = 0;\n", ws);
	ds_add(c, "    if (!ui) return;\n");
	for (l = 0; l < count; l++)
		if (doc->nodes[rev[l]].type == UI_FN_COLORSEL)
			ds_addf(c, "    used |= UiColorSelect_Mouse(&w_%s_%d, ui, UI_COLOR_MOUSE_UP, 0.0f, 0.0f);\n", ws, l);
	ds_add(c, "    if (used) {");
	for (l = 0; l < count; l++)
		if (doc->nodes[rev[l]].type == UI_FN_COLORSEL)
			ds_addf(c, " UiColorSelect_EndFrame(&w_%s_%d, UiFrame_Now());", ws, l);
	ds_add(c, " return; }\n");
	for (l = 0; l < count; l++)
		if (doc->nodes[rev[l]].type == UI_FN_INPUT)
			ds_addf(c, "    UiInput_MouseUp(&w_%s_%d);\n", ws, l);
	/* label/image/panel 点击事件 (展开, 按 press==hover) */
	for (l = 0; l < count; l++) {
		const UiFormNode *n = &doc->nodes[rev[l]];
		if ((n->type == UI_FN_LABEL || n->type == UI_FN_IMAGE || n->type == UI_FN_PANEL)
			&& cg_uses_click(n->type) && n->onClick[0]) {
			ds_addf(c, "    if (s_%s_pr == %d && s_%s_hv == %d && kNodes[%d].enabled) { ", ws, l, ws, l, l);
			cg_event(c, n, ws, l, 1);
			ds_add(c, "}\n");
		}
	}
	ds_addf(c, "    s_%s_pr = -1;\n}\n\n", ws);

	/* Wheel */
	ds_addf(c, "int %s_%s_Wheel(float x, float y, float delta)\n{\n", prefix, ws);
	ds_addf(c, "    UiContext *ui = s_%s_ui;\n", ws);
	ds_add(c, "    if (!ui) return 0;\n");
	for (l = count - 1; l >= 0; l--) {
		const UiFormNode *n = &doc->nodes[rev[l]];
		if (n->type != UI_FN_SCROLL) continue;
		ds_addf(c, "    if (kNodes[%d].visible && Ui_RectContains(s_%s_rects[%d], x, y) && UiScrollView_Wheel(&w_%s_%d, ui, delta)) return 1;\n", l, ws, l, ws, l);
	}
	ds_add(c, "    return 0;\n}\n\n");

	/* Blink */
	ds_addf(c, "void %s_%s_Blink(void)\n{\n", prefix, ws);
	ds_addf(c, "    UiContext *ui = s_%s_ui;\n", ws);
	ds_add(c, "    if (!ui) return;\n");
	for (l = 0; l < count; l++) {
		const UiFormNode *n = &doc->nodes[rev[l]];
		if (n->type == UI_FN_INPUT)
			ds_addf(c, "    UiInput_Blink(&w_%s_%d);\n", ws, l);
		else if (n->type == UI_FN_DATEPICKER)
			ds_addf(c, "    UiDatePicker_Blink(&w_%s_%d, ui);\n", ws, l);
		else if (n->type == UI_FN_COLORSEL)
			ds_addf(c, "    UiColorSelect_Blink(&w_%s_%d, ui);\n", ws, l);
		else if (n->type == UI_FN_TEXTAREA)
			ds_addf(c, "    UiTextArea_Blink(&w_%s_%d, ui);\n", ws, l);
		else if (n->type == UI_FN_CODEEDIT)
			ds_addf(c, "    UiCodeEdit_Blink(&w_%s_%d, ui);\n", ws, l);
	}
	ds_add(c, "}\n\n");

	/* Busy */
	ds_addf(c, "int %s_%s_Busy(void)\n{\n", prefix, ws);
	ds_addf(c, "    UiPopupManager *pm = s_%s_pm;\n", ws);
	for (l = 0; l < count; l++) {
		const UiFormNode *n = &doc->nodes[rev[l]];
		switch (n->type) {
		case UI_FN_SELECT:
			ds_addf(c, "    if (UiSelect_Busy(&w_%s_%d)) return 1;\n", ws, l); break;
		case UI_FN_TEXTAREA:
			ds_addf(c, "    if (UiTextArea_Busy(&w_%s_%d)) return 1;\n", ws, l); break;
		case UI_FN_DATEPICKER:
			ds_addf(c, "    if (pm && UiPopupManager_IsOpen(pm, s_%s_ids[%d])) return 1;\n", ws, l); break;
		case UI_FN_COLORSEL:
			ds_addf(c, "    if (pm && UiColorSelect_IsOpen(pm, &w_%s_%d)) return 1;\n", ws, l); break;
		case UI_FN_IMAGE:
			ds_addf(c, "    if (img_%s_%d && UiImage_Busy(img_%s_%d)) return 1;\n", ws, l, ws, l); break;
		case UI_FN_SCROLL:
			ds_addf(c, "    if (UiScrollView_Busy(&w_%s_%d)) return 1;\n", ws, l); break;
		case UI_FN_CODEEDIT:
			ds_addf(c, "    if (UiCodeEdit_Busy(&w_%s_%d)) return 1;\n", ws, l); break;
		case UI_FN_LOADING:
			ds_addf(c, "    if (UiLoading_Shown(&w_%s_%d)) return 1;\n", ws, l); break;
		case UI_FN_MENU:
			ds_addf(c, "    if (pm && UiPopupManager_IsOpen(pm, s_%s_ids[%d])) return 1;\n", ws, l); break;
		case UI_FN_TABS:
			ds_addf(c, "    if (UiTabPager_Busy(&pg_%s_%d)) return 1;\n", ws, l); break;
		case UI_FN_MARKDOWN:
			ds_addf(c, "    if (md_%s_%d && UiMarkdown_Busy(md_%s_%d)) return 1;\n", ws, l, ws, l); break;
		default: break;
		}
	}
	if (w->kind == UI_FH_DIALOG)
		ds_addf(c, "    if (dlgReady_%s && UiDialog_Busy(&dlg_%s)) return 1;\n", ws, ws);
	ds_addf(c, "    if (s_%s_toastReady && UiToast_IsVisible(&s_%s_toast)) return 1;\n", ws, ws);
	ds_addf(c, "    if (UiTooltip_Pending(&s_%s_tip)) return 1;\n", ws);
	ds_add(c, "    return 0;\n}\n\n");

	/* Input (WebView 消息转发; 无 WebView 时恒返回 0) */
	ds_addf(c, "int %s_%s_Input(UINT msg, WPARAM wp, LPARAM lp)\n{\n", prefix, ws);
	ds_addf(c, "    UiContext *ui = s_%s_ui;\n", ws);
	ds_add(c, "    if (!ui) return 0;\n");
	ds_add(c, "    (void)msg; (void)wp; (void)lp;\n");
	for (l = 0; l < count; l++)
		if (doc->nodes[rev[l]].type == UI_FN_WEBVIEW)
			ds_addf(c, "    if (web_%s_%d && UiWebView_Input(web_%s_%d, ui, msg, wp, lp)) return 1;\n", ws, l, ws, l);
	ds_add(c, "    return 0;\n}\n\n");

	/* Dialog */
	if (w->kind == UI_FH_DIALOG) {
		ds_addf(c, "int %s_%s_DialogIsOpen(void){ return dlgReady_%s && UiDialog_IsOpen(&dlg_%s); }\n", prefix, ws, ws, ws);
		ds_addf(c, "int %s_%s_DialogKey(UINT vk){ return dlgReady_%s ? UiDialog_Key(&dlg_%s, s_%s_ui, vk) : 0; }\n", prefix, ws, ws, ws, ws);
		ds_addf(c, "int %s_%s_DialogOpen(UiId owner)\n{\n", prefix, ws);
		ds_addf(c, "    if (!dlgReady_%s) return 0;\n", ws);
		ds_addf(c, "    return UiDialog_Open(&dlg_%s, s_%s_ui, owner);\n}\n\n", ws, ws);
		ds_addf(c, "void %s_%s_DialogDraw(void)\n{\n", prefix, ws);
		ds_addf(c, "    UiRect body;\n");
		ds_addf(c, "    if (!dlgReady_%s || !UiDialog_IsOpen(&dlg_%s)) return;\n", ws, ws);
		ds_addf(c, "    if (UiDialog_Begin(&dlg_%s, s_%s_ui, kHosts[%d].title, kHosts[%d].w, kHosts[%d].h, &body)) {\n", ws, ws, hostIdx, hostIdx, hostIdx);
		ds_addf(c, "        frame_%s(body);\n", ws);
		ds_addf(c, "        UiDialog_End(&dlg_%s, s_%s_ui);\n    }\n", ws, ws);
		ds_addf(c, "    %s_%s_DrawOverlay();\n}\n\n", prefix, ws);
	}

	/* SetResourceDir / Toast */
	ds_addf(c, "void %s_%s_SetResourceDir(const wchar_t *dir)\n{\n", prefix, ws);
	ds_addf(c, "    free(s_%s_rd); s_%s_rd = NULL;\n", ws, ws);
	ds_add(c, "    if (dir && dir[0]) { int n = lstrlenW(dir);\n");
	ds_addf(c, "        s_%s_rd = (wchar_t *)malloc(((size_t)n + 1) * sizeof(wchar_t));\n", ws);
	ds_addf(c, "        if (s_%s_rd) memcpy(s_%s_rd, dir, ((size_t)n + 1) * sizeof(wchar_t)); }\n", ws, ws);
	for (l = 0; l < count; l++)
		if (doc->nodes[rev[l]].type == UI_FN_MARKDOWN)
			ds_addf(c, "    if (md_%s_%d && s_%s_rd) UiMarkdown_SetBasePath(md_%s_%d, s_%s_rd);\n", ws, l, ws, ws, l, ws);
	ds_add(c, "}\n\n");
	ds_addf(c, "void %s_%s_Toast(const char *text, int kind)\n{\n", prefix, ws);
	ds_addf(c, "    if (!s_%s_ui || !text || !text[0]) return;\n", ws);
	ds_addf(c, "    if (!s_%s_toastReady) { UiToast_Init(&s_%s_toast); UiToast_Attach(&s_%s_toast, s_%s_ui); s_%s_toastReady = 1; }\n", ws, ws, ws, ws, ws);
	ds_addf(c, "    UiToast_Show(&s_%s_toast, text, UiFrame_Now(), 2500, kind);\n}\n\n", ws);

	/* Shutdown */
	ds_addf(c, "void %s_%s_Shutdown(void)\n{\n", prefix, ws);
	for (l = 0; l < count; l++) {
		const UiFormNode *n = &doc->nodes[rev[l]];
		switch (n->type) {
		case UI_FN_INPUT:
			ds_addf(c, "    UiInput_Shutdown(&w_%s_%d); free(hnt_%s_%d); free(txt_%s_%d);\n", ws, l, ws, l, ws, l); break;
		case UI_FN_SELECT:
			ds_addf(c, "    UiSelect_Shutdown(&w_%s_%d); fopt_free(&opt_%s_%d);\n", ws, l, ws, l); break;
		case UI_FN_TEXTAREA:
			ds_addf(c, "    UiTextArea_Shutdown(&w_%s_%d); free(hnt_%s_%d); free(txt_%s_%d);\n", ws, l, ws, l, ws, l); break;
		case UI_FN_DATEPICKER:
			ds_addf(c, "    UiDatePicker_Shutdown(&w_%s_%d); free(txt_%s_%d); free(de_%s_%d);\n", ws, l, ws, l, ws, l); break;
		case UI_FN_COLORSEL:
			ds_addf(c, "    UiColorSelect_Shutdown(&w_%s_%d);\n", ws, l); break;
		case UI_FN_QRCODE:
			ds_addf(c, "    UiQrCode_Shutdown(&w_%s_%d);\n", ws, l); break;
		case UI_FN_RINGPROGRESS:
			ds_addf(c, "    UiRingProgress_Shutdown(&w_%s_%d);\n", ws, l); break;
		case UI_FN_TABS:
			ds_addf(c, "    free(tab_%s_%d);\n", ws, l); break;
		case UI_FN_IMAGE:
			ds_addf(c, "    if (img_%s_%d) UiImage_Destroy(img_%s_%d); free(src_%s_%d);\n", ws, l, ws, l, ws, l); break;
		case UI_FN_MENU:
			ds_addf(c, "    fopt_free(&opt_%s_%d); free(mi_%s_%d);\n", ws, l, ws, l); break;
		case UI_FN_NAVBAR:
			ds_addf(c, "    UiNavBar_Shutdown(&w_%s_%d); fopt_free(&opt_%s_%d); free(ni_%s_%d);\n", ws, l, ws, l, ws, l); break;
		case UI_FN_BUTTONGROUP:
			ds_addf(c, "    fopt_free(&opt_%s_%d);\n", ws, l); break;
		case UI_FN_CODEEDIT:
			ds_addf(c, "    UiCodeEdit_Shutdown(&w_%s_%d); free(txt_%s_%d);\n", ws, l, ws, l); break;
		case UI_FN_LOADING:
			ds_addf(c, "    UiLoading_Shutdown(&w_%s_%d);\n", ws, l); break;
		case UI_FN_MARKDOWN:
			ds_addf(c, "    if (md_%s_%d) UiMarkdown_Destroy(md_%s_%d); free(txt_%s_%d);\n", ws, l, ws, l, ws, l); break;
		case UI_FN_WEBVIEW:
			ds_addf(c, "    if (web_%s_%d) UiWebView_Destroy(web_%s_%d); free(src_%s_%d);\n", ws, l, ws, l, ws, l); break;
		default: break;
		}
	}
	if (rcount > 0)
		ds_addf(c, "    { int gi; for (gi = 0; gi < %d; gi++) { free(rgit_%s[gi]); free(rgm_%s[gi]); } }\n", rcount, ws, ws);
	ds_addf(c, "    if (s_%s_toastReady) UiToast_Shutdown(&s_%s_toast);\n", ws, ws);
	ds_addf(c, "    free(s_%s_rd); s_%s_rd = NULL;\n", ws, ws);
	ds_add(c, "}\n\n");
}

static int cg_build_group(const UiFormDoc *doc, int group, int onlyHost,
	UiDStr *c, UiDStr *h, char **outC, char **outH, char **prefixOut,
	int *hostCount)
{
	int i, l, count = 0, vcount = 0, hcount = 0, rcount = 0;
	int *vmap = NULL, *nmap = NULL, *rev = NULL;
	int hasMd = 0, hasWeb = 0;
	const UiFormGroup *g = NULL;
	const char *baseH;
	char *guard = NULL, *prefix = NULL;
	if (!doc || !outC || !outH || !prefixOut) return -1;
	*outC = *outH = NULL;
	*prefixOut = NULL;
	if (group >= 0) {
		if (group >= doc->groupCount) return -1;
		g = &doc->groups[group];
		*outC = g->outputC[0] ? dn_strdup(g->outputC) : cg_name_alloc(g->id, ".ui.c");
		*outH = g->outputH[0] ? dn_strdup(g->outputH) : cg_name_alloc(g->id, ".ui.h");
		prefix = UiDesign_SymbolAlloc(g->symbolPrefix[0] ? g->symbolPrefix : g->id);
	} else {
		const UiFormHost *w;
		if (onlyHost < 0 || onlyHost >= doc->hostCount) return -1;
		w = &doc->hosts[onlyHost];
		prefix = UiDesign_SymbolAlloc(w->id);
		if (prefix) {
			*outC = cg_name_alloc(prefix, ".ui.c");
			*outH = cg_name_alloc(prefix, ".ui.h");
		}
	}
	if (!*outC || !*outH || !prefix) goto fail;
	baseH = cg_base_name(*outH);
	vmap = (int *)dn_alloc((size_t)(doc->viewCount > 0 ? doc->viewCount : 1) * sizeof(int));
	nmap = (int *)dn_alloc((size_t)(doc->nodeCount > 0 ? doc->nodeCount : 1) * sizeof(int));
	rev = (int *)dn_alloc((size_t)(doc->nodeCount > 0 ? doc->nodeCount : 1) * sizeof(int));
	if (!vmap || !nmap || !rev) goto fail;
	for (i = 0; i < doc->viewCount; i++) vmap[i] = -1;
	for (i = 0; i < doc->nodeCount; i++) nmap[i] = -1;

	/* 视图局部编号 + 节点 DFS 局部编号 (仅本组视图可达节点). */
	for (i = 0; i < doc->viewCount; i++) {
		const UiFormView *v = &doc->views[i];
		if (onlyHost >= 0) { if (i != doc->hosts[onlyHost].view) continue; }
		else if (v->group != group) continue;
		vmap[i] = vcount++;
		if (v->root >= 0) cg_collect(doc, v->root, nmap, rev, &count);
	}
	for (l = 0; l < count; l++) {
		int t = doc->nodes[rev[l]].type;
		if (t == UI_FN_MARKDOWN) hasMd = 1;
		if (t == UI_FN_WEBVIEW) hasWeb = 1;
	}

	/* ── .c 头部 + 静态模型 ── */
	ds_addf(c, "/* Generated CUI form code. Source: %s */\n", doc->name);
	ds_add(c, "#include \""); ds_add(c, baseH); ds_add(c, "\"\n");
	ds_add(c, "#include <windows.h>\n");
	ds_add(c, "#include \"ui/ui_form.h\"\n");
	ds_add(c, "#include \"ui/ui_frame.h\"\n");
	ds_add(c, "#include \"ui/ui_layout.h\"\n");
	ds_add(c, "#include \"ui/ui_widgets.h\"\n");
	ds_add(c, "#include \"ui/ui_controls.h\"\n");
	ds_add(c, "#include \"ui/ui_input.h\"\n");
	ds_add(c, "#include \"ui/ui_select.h\"\n");
	ds_add(c, "#include \"ui/ui_textarea.h\"\n");
	ds_add(c, "#include \"ui/ui_datepicker.h\"\n");
	ds_add(c, "#include \"ui/ui_color_select.h\"\n");
	ds_add(c, "#include \"ui/ui_qrcode.h\"\n");
	ds_add(c, "#include \"ui/ui_ring_progress.h\"\n");
	ds_add(c, "#include \"ui/ui_tab.h\"\n");
	ds_add(c, "#include \"ui/ui_image.h\"\n");
	ds_add(c, "#include \"ui/ui_scroll.h\"\n");
	ds_add(c, "#include \"ui/ui_menu.h\"\n");
	ds_add(c, "#include \"ui/ui_nav.h\"\n");
	ds_add(c, "#include \"ui/ui_button_group.h\"\n");
	ds_add(c, "#include \"ui/ui_pagination.h\"\n");
	ds_add(c, "#include \"ui/ui_loading.h\"\n");
	ds_add(c, "#include \"ui/ui_code_edit.h\"\n");
	ds_add(c, "#include \"ui/ui_dialog.h\"\n");
	ds_add(c, "#include \"ui/ui_toast.h\"\n");
	ds_add(c, "#include \"ui/ui_tooltip.h\"\n");
	if (hasMd) ds_add(c, "#include \"ui/ui_md.h\"\n");
	if (hasWeb) ds_add(c, "#include \"ui/ui_webview.h\"\n");
	ds_add(c, "\n#define FN_BASE \\\n");
	ds_add(c, "    .visible=1, .enabled=1, .wMode=UI_FN_SIZE_FILL, .hMode=UI_FN_SIZE_FIXED, \\\n");
	ds_add(c, "    .align=UI_FN_ALIGN_START, .textAlign=UI_FN_ALIGN_START, .textVAlign=UI_FN_VALIGN_CENTER, \\\n");
	ds_add(c, "    .gap=8.0f, .gridRows=1, .gridCols=1, .gridRow=-1, .gridCol=-1, .rowSpan=1, .colSpan=1, \\\n");
	ds_add(c, "    .valueMin=0.0f, .valueMax=1.0f, .pageSize=10, .fit=UI_IMG_FIT_CONTAIN, .syntax=1, \\\n");
	ds_add(c, "    .ringMax=100.0f, .ringWidth=14.0f, .ecc=UI_QR_ECC_M, \\\n");
	ds_add(c, "    .logoRatio=UI_QR_LOGO_RATIO_DEFAULT, .qrPad=UI_QR_PAD_DEFAULT, .bgColor=0xFFFFFFFFu, \\\n");
	ds_add(c, "    .tabAnimMs=260.0f\n\n");
	for (l = 0; l < count; l++) {
		const UiFormNode *n = &doc->nodes[rev[l]];
		if (n->childCount > 0) {
			int j;
			ds_addf(c, "static int kKids_%d[] = {", l);
			for (j = 0; j < n->childCount; j++)
				ds_addf(c, "%s%d", j ? ", " : " ", nmap[n->children[j]]);
			ds_add(c, " };\n");
		}
	}
	ds_add(c, "\nstatic UiFormNode kNodes[] = {\n");
	for (l = 0; l < count; l++) cg_row(c, doc, rev[l], nmap, vmap);
	ds_add(c, "};\n\n");
	ds_add(c, "static UiFormView kViews[] = {\n");
	for (i = 0; i < doc->viewCount; i++) {
		const UiFormView *v = &doc->views[i];
		if (vmap[i] < 0) continue;
		ds_add(c, "    { "); cg_quote(c, v->id); ds_add(c, ", "); cg_quote(c, v->name);
		ds_add(c, ", "); cg_num(c, v->w); ds_add(c, ", "); cg_num(c, v->h);
		ds_addf(c, ", %d, %d },\n", group, v->root >= 0 ? nmap[v->root] : -1);
	}
	ds_add(c, "};\n\n");
	for (i = 0; i < doc->radioGroupCount; i++) {
		const UiFormRadioGroup *rg = &doc->radioGroups[i];
		if (rg->owner < 0 || rg->owner >= doc->viewCount || vmap[rg->owner] < 0) continue;
		if (rcount == 0) ds_add(c, "static UiFormRadioGroup kRadio[] = {\n");
		ds_addf(c, "    { %u, %d, ", rg->uid, vmap[rg->owner]);
		cg_quote(c, rg->id); ds_add(c, ", "); cg_quote(c, rg->name); ds_add(c, ", ");
		cg_quote(c, rg->selectedRadioId); ds_add(c, ", "); cg_quote(c, rg->onChange);
		ds_addf(c, ", %d },\n", rg->enabled);
		rcount++;
	}
	if (rcount > 0) ds_add(c, "};\n\n");
	ds_add(c, "static UiFormHost kHosts[] = {\n");
	for (i = 0; i < doc->hostCount; i++) {
		const UiFormHost *w = &doc->hosts[i];
		if (onlyHost >= 0) { if (i != onlyHost) continue; }
		else if (w->group != group) continue;
		ds_add(c, "    { "); cg_quote(c, w->id); ds_add(c, ", "); cg_quote(c, w->name);
		ds_add(c, ", "); cg_quote(c, w->title[0] ? w->title : w->name);
		ds_addf(c, ", %d, %d, ", w->kind, group);
		cg_num(c, w->w); ds_add(c, ", "); cg_num(c, w->h); ds_add(c, ", ");
		cg_num(c, w->minW); ds_add(c, ", "); cg_num(c, w->minH);
		ds_addf(c, ", %d, %d },\n", w->theme,
			w->view >= 0 && w->view < doc->viewCount ? vmap[w->view] : -1);
		hcount++;
	}
	ds_add(c, "};\n\n");
	ds_add(c, "static UiFormDoc kDoc = {\n");
	ds_addf(c, "    .nodes=kNodes, .nodeCount=%d,\n", count);
	ds_addf(c, "    .views=kViews, .viewCount=%d,\n", vcount);
	ds_addf(c, "    .hosts=kHosts, .hostCount=%d,\n", hcount);
	if (rcount > 0) ds_addf(c, "    .radioGroups=kRadio, .radioGroupCount=%d,\n", rcount);
	ds_add(c, "    .name="); cg_quote(c, doc->name); ds_add(c, "\n};\n\n");

	/* ── 中性纯数据 helper (无类型分发) ── */
	cg_emit_utils(c);

	/* ── .h ── */
	ds_add(h, "/* Generated CUI form code. Do not edit by hand. */\n");
	guard = cg_upper_alloc(prefix);
	if (!guard) goto fail;
	ds_addf(h, "#ifndef %s_UI_H\n#define %s_UI_H\n\n", guard, guard);
	ds_add(h, "#include \"ui/ui_types.h\"\n");
	ds_add(h, "#include \"ui/ui_popup.h\"\n");
	ds_add(h, "#include \"ui/ui_ime.h\"\n\n");
	/* 事件桩声明 (app.c 定义, 非 static). */
	for (l = 0; l < count; l++) {
		const UiFormNode *n = &doc->nodes[rev[l]];
		const char *acts[2];
		int k;
		acts[0] = cg_uses_click(n->type) ? n->onClick : "";
		acts[1] = cg_uses_change(n->type) ? n->onChange : "";
		for (k = 0; k < 2; k++) {
			char *id;
			int j, dup = 0;
			if (!acts[k][0]) continue;
			id = cg_ident_alloc(acts[k]);
			if (!id) continue;
			for (j = 0; j < l; j++) {
				const UiFormNode *m = &doc->nodes[rev[j]];
				char *pid;
				if (cg_uses_click(m->type) && m->onClick[0]) {
					pid = cg_ident_alloc(m->onClick);
					if (pid && strcmp(pid, id) == 0) dup = 1;
					dn_free(pid);
				}
				if (!dup && cg_uses_change(m->type) && m->onChange[0]) {
					pid = cg_ident_alloc(m->onChange);
					if (pid && strcmp(pid, id) == 0) dup = 1;
					dn_free(pid);
				}
				if (dup) break;
			}
			if (!dup) ds_addf(h, "void on_%s(void *user, const char *nodeId);\n", id);
			dn_free(id);
		}
	}
	{
		int gi = 0;
		for (i = 0; i < doc->radioGroupCount; i++) {
			const UiFormRadioGroup *rg = &doc->radioGroups[i];
			char *id;
			if (rg->owner < 0 || rg->owner >= doc->viewCount || vmap[rg->owner] < 0) continue;
			if (rg->onChange[0]) {
				id = cg_ident_alloc(rg->onChange);
				if (id) { ds_addf(h, "void on_%s(void *user, const char *nodeId);\n", id); dn_free(id); }
			}
			gi++;
		}
	}
	ds_add(h, "\n");
	{
		int wi = 0;
		for (i = 0; i < doc->hostCount; i++) {
			char *wu;
			if (onlyHost >= 0) { if (i != onlyHost) continue; }
			else if (doc->hosts[i].group != group) continue;
			wu = cg_upper_alloc(doc->hosts[i].id);
			if (!wu) goto fail;
			ds_addf(h, "#define %s_HOST_%s %d\n", prefix, wu, wi++);
			dn_free(wu);
		}
	}
	ds_add(h, "\n");

	/* ── 每宿主包装 + 访问函数 ── */
	hcount = 0;
	for (i = 0; i < doc->hostCount; i++) {
		const UiFormHost *w = &doc->hosts[i];
		char *ws;
		if (onlyHost >= 0) { if (i != onlyHost) continue; }
		else if (w->group != group) continue;
		ws = UiDesign_SymbolAlloc(w->id);
		if (!ws) goto fail;
		ds_addf(h, "void %s_%s_Init(UiContext *ui, UiPopupManager *pm, UiIme *ime, void *user);\n", prefix, ws);
		ds_addf(h, "void %s_%s_Shutdown(void);\n", prefix, ws);
		if (w->kind == UI_FH_DIALOG) {
			ds_addf(h, "int  %s_%s_DialogIsOpen(void);\n", prefix, ws);
			ds_addf(h, "int  %s_%s_DialogKey(UINT vk);\n", prefix, ws);
			ds_addf(h, "int  %s_%s_DialogOpen(UiId owner);\n", prefix, ws);
			ds_addf(h, "void %s_%s_DialogDraw(void);\n", prefix, ws);
		} else {
			ds_addf(h, "void %s_%s_Draw(UiRect rc);\n", prefix, ws);
		}
		ds_addf(h, "void %s_%s_DrawOverlay(void);\n", prefix, ws);
		ds_addf(h, "void %s_%s_EndFrame(void);\n", prefix, ws);
		ds_addf(h, "int  %s_%s_Key(UINT vk);\n", prefix, ws);
		ds_addf(h, "int  %s_%s_Char(wchar_t ch);\n", prefix, ws);
		ds_addf(h, "void %s_%s_OnIme(void);\n", prefix, ws);
		ds_addf(h, "void %s_%s_MouseDown(float x, float y);\n", prefix, ws);
		ds_addf(h, "void %s_%s_MouseMove(float x, float y);\n", prefix, ws);
		ds_addf(h, "void %s_%s_MouseUp(void);\n", prefix, ws);
		ds_addf(h, "int  %s_%s_Wheel(float x, float y, float delta);\n", prefix, ws);
		ds_addf(h, "void %s_%s_Blink(void);\n", prefix, ws);
		ds_addf(h, "int  %s_%s_Busy(void);\n", prefix, ws);
		ds_addf(h, "void %s_%s_SetResourceDir(const wchar_t *dir);\n", prefix, ws);
		ds_addf(h, "void %s_%s_Toast(const char *text, int kind);\n", prefix, ws);
		ds_addf(h, "int  %s_%s_Input(UINT msg, WPARAM wp, LPARAM lp);\n", prefix, ws);
		ds_add(h, "\n");
		cg_emit_host(c, prefix, ws, doc, i, rev, count, nmap, vmap, rcount, hasWeb);
		cg_accessors(c, h, prefix, ws, doc, rev, count);
		ds_add(h, "\n");
		ds_add(c, "\n");
		hcount++;
		dn_free(ws);
	}
	ds_addf(h, "#endif /* %s_UI_H */\n", guard);
	if (c->failed || h->failed) goto fail;
	if (hostCount) *hostCount = hcount;
	*prefixOut = prefix;
	dn_free(vmap); dn_free(nmap); dn_free(rev);
	return 0;
fail:
	dn_free(vmap); dn_free(nmap); dn_free(rev);
	dn_free(guard);
	dn_free(prefix);
	dn_free(*outC);
	dn_free(*outH);
	*outC = *outH = NULL;
	return -1;
}

int UiDesign_GenerateGroup(const UiFormDoc *doc, int group,
	const wchar_t *dir, char *report, int cap)
{
	UiDStr c, h;
	int wrote = 0, count = 0;
	char *prefix = NULL, *outC = NULL, *outH = NULL;
	wchar_t *wc = NULL, *wh = NULL;
	if (!doc || group < 0 || group >= doc->groupCount) return -1;
	ds_init(&c);
	ds_init(&h);
	if (cg_build_group(doc, group, -1, &c, &h, &outC, &outH, &prefix,
	    &count) < 0) goto done;
	wc = cg_join_path_alloc(dir, outC);
	wh = cg_join_path_alloc(dir, outH);
	if (!wc || !wh) goto done;
	if (dn_write_utf8(wc, c.p ? c.p : "", c.n)) wrote++;
	if (dn_write_utf8(wh, h.p ? h.p : "", h.n)) wrote++;
	if (report) snprintf(report, cap, "group %s: %d file(s), %d host(s)",
		doc->groups[group].name, wrote, count);
done:
	dn_free(wc); dn_free(wh);
	dn_free(prefix); dn_free(outC); dn_free(outH);
	ds_free(&c); ds_free(&h);
	return wrote == 2 ? 2 : -1;
}

int UiDesign_GenerateHost(const UiFormDoc *doc, int host,
	const wchar_t *dir, char *report, int cap)
{
	UiDStr c, h;
	int wrote = 0, count = 0;
	char *prefix = NULL, *outC = NULL, *outH = NULL;
	wchar_t *wc = NULL, *wh = NULL;
	if (!doc || host < 0 || host >= doc->hostCount) return -1;
	ds_init(&c);
	ds_init(&h);
	if (cg_build_group(doc, -1, host, &c, &h, &outC, &outH, &prefix,
	    &count) < 0) goto done;
	wc = cg_join_path_alloc(dir, outC);
	wh = cg_join_path_alloc(dir, outH);
	if (!wc || !wh) goto done;
	if (dn_write_utf8(wc, c.p ? c.p : "", c.n)) wrote++;
	if (dn_write_utf8(wh, h.p ? h.p : "", h.n)) wrote++;
	if (report) snprintf(report, cap, "host %s: %d file(s)",
		doc->hosts[host].name, wrote);
done:
	dn_free(wc); dn_free(wh);
	dn_free(prefix); dn_free(outC); dn_free(outH);
	ds_free(&c); ds_free(&h);
	return wrote == 2 ? 2 : -1;
}

int UiDesign_GenerateAll(const UiFormDoc *doc, const wchar_t *dir,
	char *report, int cap)
{
	int i, total = 0;
	if (!doc) return -1;
	for (i = 0; i < doc->groupCount; i++) {
		int r = UiDesign_GenerateGroup(doc, i, dir, report, cap);
		if (r < 0) return -1;
		total += r;
	}
	for (i = 0; i < doc->hostCount; i++) {
		int r;
		if (doc->hosts[i].group >= 0) continue;
		r = UiDesign_GenerateHost(doc, i, dir, report, cap);
		if (r < 0) return -1;
		total += r;
	}
	if (report) snprintf(report, cap, "generated %d files", total);
	return total;
}

static int cg_line_count(const char *s, int n)
{
	int i, lines = 0;
	if (!s || n <= 0) return 0;
	for (i = 0; i < n; i++)
		if (s[i] == '\n') lines++;
	if (s[n - 1] != '\n') lines++;
	return lines;
}

static void cg_next_line(const char *s, int n, int *pos)
{
	while (*pos < n && s[*pos] != '\n') (*pos)++;
	if (*pos < n) (*pos)++;
}

/* 公共前缀/后缀行计数, 中间部分视为增删. */
static void cg_line_diff(const char *a, int an, const char *b, int bn,
	int *added, int *removed)
{
	int al = cg_line_count(a, an), bl = cg_line_count(b, bn);
	int ai = 0, bi = 0, pre = 0, suf = 0;
	int ae = an, be = bn;
	while (ai < an && bi < bn) {
		int as = ai, bs = bi;
		cg_next_line(a, an, &ai);
		cg_next_line(b, bn, &bi);
		if ((ai - as) != (bi - bs) ||
		    memcmp(a + as, b + bs, (size_t)(ai - as)) != 0) {
			ai = as;
			bi = bs;
			break;
		}
		pre++;
	}
	while (suf < al - pre && suf < bl - pre) {
		int as, bs, ae2, be2;
		ae2 = ae;
		if (ae2 > 0 && a[ae2 - 1] == '\n') ae2--;
		as = ae2;
		while (as > 0 && a[as - 1] != '\n') as--;
		be2 = be;
		if (be2 > 0 && b[be2 - 1] == '\n') be2--;
		bs = be2;
		while (bs > 0 && b[bs - 1] != '\n') bs--;
		if ((ae2 - as) != (be2 - bs) ||
		    memcmp(a + as, b + bs, (size_t)(ae2 - as)) != 0)
			break;
		ae = as;
		be = bs;
		suf++;
	}
	*added = bl - pre - suf;
	*removed = al - pre - suf;
	if (*added < 0) *added = 0;
	if (*removed < 0) *removed = 0;
}

static int cg_preview_one(const UiFormDoc *doc, int group, int onlyHost,
	const wchar_t *dir, UiDesignGenFile *files, int maxFiles,
	int *stored, int *fresh, int *changed, int *same)
{
	UiDStr c, h;
	char *prefix = NULL, *outC = NULL, *outH = NULL;
	wchar_t *wc = NULL, *wh = NULL;
	const char *texts[2], *names[2];
	wchar_t *paths[2];
	int k, result = -1;
	ds_init(&c);
	ds_init(&h);
	if (cg_build_group(doc, group, onlyHost, &c, &h, &outC, &outH, &prefix,
	    NULL) < 0) goto done;
	wc = cg_join_path_alloc(dir, outC);
	wh = cg_join_path_alloc(dir, outH);
	if (!wc || !wh) goto done;
	texts[0] = c.p ? c.p : "";
	texts[1] = h.p ? h.p : "";
	names[0] = outC;
	names[1] = outH;
	paths[0] = wc;
	paths[1] = wh;
	for (k = 0; k < 2; k++) {
		int oldLen = 0, newLen = k == 0 ? c.n : h.n;
		int newLines = cg_line_count(texts[k], newLen);
		int oldLines, status, added = 0, removed = 0;
		char *old = dn_read_utf8(paths[k], &oldLen);
		oldLines = old ? cg_line_count(old, oldLen) : 0;
		if (!old) {
			status = 0;
			(*fresh)++;
			added = newLines;
		} else if (oldLen == newLen &&
		    memcmp(old, texts[k], (size_t)newLen) == 0) {
			status = 2;
			(*same)++;
		} else {
			status = 1;
			(*changed)++;
			cg_line_diff(old, oldLen, texts[k], newLen, &added, &removed);
		}
		if (files && *stored < maxFiles) {
			UiDesignGenFile *f = &files[*stored];
			f->name = dn_strdup(names[k]);
			if (!f->name) {
				dn_free(old);
				goto done;
			}
			f->status = status;
			f->oldLines = oldLines;
			f->newLines = newLines;
			f->added = added;
			f->removed = removed;
			(*stored)++;
		}
		if (old) dn_free(old);
	}
	result = 2;
done:
	dn_free(wc); dn_free(wh);
	dn_free(prefix); dn_free(outC); dn_free(outH);
	ds_free(&c); ds_free(&h);
	return result;
}

void UiDesign_GenFilesFree(UiDesignGenFile *files, int count)
{
	int i;
	if (!files) return;
	for (i = 0; i < count; i++) {
		dn_free(files[i].name);
		files[i].name = NULL;
	}
}

int UiDesign_PreviewAll(const UiFormDoc *doc, const wchar_t *dir,
	UiDesignGenFile *files, int maxFiles, char *report, int cap)
{
	int i, total = 0, fresh = 0, changed = 0, same = 0, stored = 0;
	if (!doc) return -1;
	if (files && maxFiles > 0)
		memset(files, 0, sizeof(files[0]) * (size_t)maxFiles);
	for (i = 0; i < doc->groupCount; i++) {
		int r = cg_preview_one(doc, i, -1, dir, files, maxFiles,
			&stored, &fresh, &changed, &same);
		if (r < 0) return -1;
		total += r;
	}
	for (i = 0; i < doc->hostCount; i++) {
		int r;
		if (doc->hosts[i].group >= 0) continue;
		r = cg_preview_one(doc, -1, i, dir, files, maxFiles,
			&stored, &fresh, &changed, &same);
		if (r < 0) return -1;
		total += r;
	}
	if (report) snprintf(report, cap, "%d 个文件: 新增 %d, 更新 %d, 未变 %d",
		total, fresh, changed, same);
	return total;
}
