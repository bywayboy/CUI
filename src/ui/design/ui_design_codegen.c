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
	case UI_DN_LABEL: case UI_DN_BUTTON: case UI_DN_INPUT:
	case UI_DN_CHECKBOX: case UI_DN_SWITCH: case UI_DN_SLIDER:
	case UI_DN_SELECT: case UI_DN_TEXTAREA: case UI_DN_DATEPICKER:
	case UI_DN_COLORSEL: case UI_DN_TABS:
	case UI_DN_RADIO:
	case UI_DN_MENU: case UI_DN_NAVBAR: case UI_DN_BUTTONGROUP:
	case UI_DN_PAGINATION: case UI_DN_CODEEDIT:
		return 1;
	default:
		return 0;
	}
}

static int cg_uses_text(int t)
{
	switch (t) {
	case UI_DN_LABEL: case UI_DN_BUTTON: case UI_DN_INPUT:
	case UI_DN_CHECKBOX: case UI_DN_SWITCH: case UI_DN_IMAGE:
	case UI_DN_TEXTAREA: case UI_DN_DATEPICKER: case UI_DN_QRCODE:
	case UI_DN_RINGPROGRESS: case UI_DN_RADIO:
	case UI_DN_MENU: case UI_DN_CODEEDIT: case UI_DN_MARKDOWN:
		return 1;
	default:
		return 0;
	}
}

static int cg_uses_hint(int t)
{
	return t == UI_DN_INPUT || t == UI_DN_SELECT ||
		t == UI_DN_TEXTAREA || t == UI_DN_DATEPICKER ||
		t == UI_DN_RINGPROGRESS;
}

static int cg_uses_change(int t)
{
	switch (t) {
	case UI_DN_INPUT: case UI_DN_CHECKBOX: case UI_DN_SWITCH:
	case UI_DN_SLIDER: case UI_DN_SELECT: case UI_DN_TEXTAREA:
	case UI_DN_DATEPICKER: case UI_DN_COLORSEL: case UI_DN_TABS:
	case UI_DN_MENU: case UI_DN_NAVBAR: case UI_DN_BUTTONGROUP:
	case UI_DN_PAGINATION: case UI_DN_CODEEDIT:
		return 1;
	default:
		return 0;
	}
}

static int cg_uses_click(int t)
{
	switch (t) {
	case UI_DN_BUTTON: case UI_DN_LABEL: case UI_DN_IMAGE:
	case UI_DN_PANEL: case UI_DN_MENU:
		return 1;
	default:
		return 0;
	}
}

static int cg_uses_options(int t)
{
	switch (t) {
	case UI_DN_SELECT: case UI_DN_MENU: case UI_DN_NAVBAR:
	case UI_DN_BUTTONGROUP:
		return 1;
	default:
		return 0;
	}
}

static int cg_parent_type(const UiDesignDoc *doc, const UiDesignNode *n,
	int wantFree, int wantGrid)
{
	int pt, lp;
	if (!doc || !n || n->parent < 0 || n->parent >= doc->nodeCount) return 0;
	lp = UiDesign_LayoutParent(doc, (int)(n - doc->nodes));
	if (lp < 0) return 0;
	pt = doc->nodes[lp].type;
	if (wantFree) return pt == UI_DN_ABSOLUTE || pt == UI_DN_PANEL;
	return pt == UI_DN_GRID;
}

static void cg_node(UiDStr *s, const UiDesignDoc *doc, int old, int viewNew,
	int parentOld, int *rootOut)
{
	const UiDesignNode *n = &doc->nodes[old];
	float defW = UiDesign_DefaultW(n->type);
	float defH = UiDesign_DefaultH(n->type);
	int freeParent = cg_parent_type(doc, n, 1, 0);
	int gridParent = cg_parent_type(doc, n, 0, 1);
	/* 根节点由宿主窗口定尺寸; Tabs 子页由页区定尺寸, 生成这些值无效. */
	int sized = n->parent >= 0 &&
		doc->nodes[UiDesign_LayoutParent(doc, old)].type != UI_DN_TABS;
	int i;
	ds_addf(s, "    int n%d = UiDesign_AddNode(&gDoc, %d, ",
		old, viewNew);
	ds_addf(s, "%d, ", n->type);
	if (parentOld >= 0) ds_addf(s, "n%d, ", parentOld);
	else ds_add(s, "-1, ");
	cg_quote(s, n->id);
	ds_add(s, ", ");
	cg_quote(s, n->name);
	ds_add(s, ");\n");
	ds_addf(s, "    UiDesignNode *p%d = UiDesign_Node(&gDoc, n%d);\n", old, old);
	/* AddNode 已写入类型与默认布局; 只输出与默认值不同的项, 且跳过
	 * 该类型用不到的字段, 避免生成代码臃肿. */
	if (!n->visible)
		ds_addf(s, "    p%d->visible=0;\n", old);
	if (!n->enabled && cg_uses_enabled(n->type))
		ds_addf(s, "    p%d->enabled=0;\n", old);
	if (n->wMode != UI_DN_SIZE_FILL && sized)
		ds_addf(s, "    p%d->wMode=%d;\n", old, n->wMode);
	if (n->hMode != UI_DN_SIZE_FIXED && sized)
		ds_addf(s, "    p%d->hMode=%d;\n", old, n->hMode);
	if (n->w != defW && sized) {
		ds_addf(s, "    p%d->w=", old); cg_num(s, n->w); ds_add(s, ";\n");
	}
	if (n->h != defH && sized) {
		ds_addf(s, "    p%d->h=", old); cg_num(s, n->h); ds_add(s, ";\n");
	}
	if (n->minW != 0.0f && sized) {
		ds_addf(s, "    p%d->minW=", old); cg_num(s, n->minW); ds_add(s, ";\n");
	}
	if (n->minH != 0.0f && sized) {
		ds_addf(s, "    p%d->minH=", old); cg_num(s, n->minH); ds_add(s, ";\n");
	}
	if (n->maxW != 0.0f && sized) {
		ds_addf(s, "    p%d->maxW=", old); cg_num(s, n->maxW); ds_add(s, ";\n");
	}
	if (n->maxH != 0.0f && sized) {
		ds_addf(s, "    p%d->maxH=", old); cg_num(s, n->maxH); ds_add(s, ";\n");
	}
	if (n->align != UI_DN_ALIGN_START && sized)
		ds_addf(s, "    p%d->align=%d;\n", old, n->align);
	if (n->type == UI_DN_LABEL) {
		if (n->textAlign != UI_DN_ALIGN_START)
			ds_addf(s, "    p%d->textAlign=%d;\n", old, n->textAlign);
		if (n->textVAlign != UI_DN_VALIGN_CENTER)
			ds_addf(s, "    p%d->textVAlign=%d;\n", old, n->textVAlign);
	}
	if ((n->type == UI_DN_COLUMN || n->type == UI_DN_ROW ||
	    n->type == UI_DN_SCROLL) && n->gap != 8.0f) {
		ds_addf(s, "    p%d->gap=", old); cg_num(s, n->gap); ds_add(s, ";\n");
	}
	if ((n->type == UI_DN_PANEL || n->type == UI_DN_IMAGE) &&
	    n->radius != (n->type == UI_DN_IMAGE ? 6.0f : 8.0f)) {
		ds_addf(s, "    p%d->radius=", old); cg_num(s, n->radius); ds_add(s, ";\n");
	}
	if (UiDesign_IsLayoutContainer(n->type)) {
		for (i = 0; i < 4; i++)
			if (n->padding[i] != 0.0f) {
				ds_addf(s, "    p%d->padding[%d]=", old, i);
				cg_num(s, n->padding[i]);
				ds_add(s, ";\n");
			}
	}
	if (freeParent) {
		if (n->x != 0.0f) {
			ds_addf(s, "    p%d->x=", old); cg_num(s, n->x); ds_add(s, ";\n");
		}
		if (n->y != 0.0f) {
			ds_addf(s, "    p%d->y=", old); cg_num(s, n->y); ds_add(s, ";\n");
		}
		for (i = 0; i < 4; i++)
			if (n->margin[i] != 0.0f) {
				ds_addf(s, "    p%d->margin[%d]=", old, i);
				cg_num(s, n->margin[i]);
				ds_add(s, ";\n");
			}
		if (n->anchors)
			ds_addf(s, "    p%d->anchors=%u;\n", old, n->anchors);
	}
	if (!freeParent) {
		for (i = 0; i < 4; i++)
			if (n->margin[i] != 0.0f) {
				ds_addf(s, "    p%d->margin[%d]=", old, i);
				cg_num(s, n->margin[i]);
				ds_add(s, ";\n");
			}
	}
	if (n->type == UI_DN_GRID) {
		if (n->gridCols != 1)
			ds_addf(s, "    p%d->gridCols=%d;\n", old, n->gridCols);
		if (n->gridRows != 1)
			ds_addf(s, "    p%d->gridRows=%d;\n", old, n->gridRows);
		if (n->gridRowGap != 0.0f) {
			ds_addf(s, "    p%d->gridRowGap=", old);
			cg_num(s, n->gridRowGap);
			ds_add(s, ";\n");
		}
		if (n->gridColGap != 0.0f) {
			ds_addf(s, "    p%d->gridColGap=", old);
			cg_num(s, n->gridColGap);
			ds_add(s, ";\n");
		}
		if (n->gridColTracks[0]) {
			ds_addf(s, "    UiDesign_SetString(&p%d->gridColTracks, ",
				old);
			cg_quote(s, n->gridColTracks);
			ds_add(s, ");\n");
		}
	}
	if (gridParent) {
		if (n->gridRow != -1)
			ds_addf(s, "    p%d->gridRow=%d;\n", old, n->gridRow);
		if (n->gridCol != -1)
			ds_addf(s, "    p%d->gridCol=%d;\n", old, n->gridCol);
		if (n->rowSpan != 1)
			ds_addf(s, "    p%d->rowSpan=%d;\n", old, n->rowSpan);
		if (n->colSpan != 1)
			ds_addf(s, "    p%d->colSpan=%d;\n", old, n->colSpan);
	}
	if (cg_uses_text(n->type) && n->text[0]) {
		ds_addf(s, "    UiDesign_NodeSetText(p%d, ", old);
		cg_quote(s, n->text);
		ds_add(s, ");\n");
	}
	if (cg_uses_hint(n->type) && n->hint[0]) {
		ds_addf(s, "    UiDesign_NodeSetHint(p%d, ", old);
		cg_quote(s, n->hint);
		ds_add(s, ");\n");
	}
	if ((cg_uses_options(n->type) ||
	    (n->type == UI_DN_DATEPICKER && n->mode >= UI_DP_RANGE_DATE)) &&
	    n->options && n->options[0]) {
		ds_addf(s, "    UiDesign_NodeSetOptions(p%d, ", old);
		cg_quote(s, n->options);
		ds_add(s, ");\n");
	}
	if ((n->type == UI_DN_SLIDER || n->type == UI_DN_PROGRESS ||
	    n->type == UI_DN_RINGPROGRESS) && n->value != 0.5f) {
		ds_addf(s, "    p%d->value=", old);
		cg_num(s, n->value);
		ds_add(s, ";\n");
	}
	if (n->type == UI_DN_PAGINATION && n->value != 0.0f) {
		ds_addf(s, "    p%d->value=", old);
		cg_num(s, n->value);
		ds_add(s, ";\n");
	}
	if ((n->type == UI_DN_SLIDER || n->type == UI_DN_PROGRESS) &&
	    (n->valueMin != 0.0f || n->valueMax != 1.0f)) {
		ds_addf(s, "    p%d->valueMin=", old);
		cg_num(s, n->valueMin);
		ds_add(s, ";\n");
		ds_addf(s, "    p%d->valueMax=", old);
		cg_num(s, n->valueMax);
		ds_add(s, ";\n");
	}
	if (n->type == UI_DN_PAGINATION) {
		if (n->pageTotal != 0)
			ds_addf(s, "    p%d->pageTotal=%d;\n", old, n->pageTotal);
		if (n->pageSize != 10)
			ds_addf(s, "    p%d->pageSize=%d;\n", old, n->pageSize);
	}
	if ((n->type == UI_DN_IMAGE || n->type == UI_DN_WEBVIEW) && n->src[0]) {
		ds_addf(s, "    UiDesign_SetString(&p%d->src, ", old);
		cg_quote(s, n->src);
		ds_add(s, ");\n");
	}
	if (n->type == UI_DN_IMAGE && n->fit != UI_IMG_FIT_CONTAIN)
		ds_addf(s, "    p%d->fit=%d;\n", old, n->fit);
	if (n->type == UI_DN_CODEEDIT && !n->syntax)
		ds_addf(s, "    p%d->syntax=0;\n", old);
	if (n->tip[0]) {
		ds_addf(s, "    UiDesign_SetString(&p%d->tip, ", old);
		cg_quote(s, n->tip);
		ds_add(s, ");\n");
	}
	if ((n->type == UI_DN_CHECKBOX || n->type == UI_DN_SWITCH) && n->checked)
		ds_addf(s, "    p%d->checked=1;\n", old);
	if (n->type == UI_DN_RINGPROGRESS && !n->checked)
		ds_addf(s, "    p%d->checked=0;\n", old);
	if ((n->type == UI_DN_SELECT || n->type == UI_DN_TABS ||
	    n->type == UI_DN_BUTTONGROUP || n->type == UI_DN_NAVBAR) &&
	    n->selected > 0)
		ds_addf(s, "    p%d->selected=%d;\n", old, n->selected);
	if (n->type == UI_DN_RADIO && n->radioGroupUid)
		ds_addf(s, "    p%d->radioGroupUid=%u;\n", old, n->radioGroupUid);
	if ((n->type == UI_DN_BUTTON || n->type == UI_DN_TABS ||
	    n->type == UI_DN_BUTTONGROUP) && n->variant)
		ds_addf(s, "    p%d->variant=%d;\n", old, n->variant);
	if ((n->type == UI_DN_DATEPICKER || n->type == UI_DN_BUTTONGROUP) &&
	    n->mode)
		ds_addf(s, "    p%d->mode=%d;\n", old, n->mode);
	if ((n->type == UI_DN_TEXTAREA || n->type == UI_DN_CODEEDIT) &&
	    n->readonly)
		ds_addf(s, "    p%d->readonly=1;\n", old);
	if (n->type == UI_DN_COLORSEL && n->color != 0xFF3B82F6u)
		ds_addf(s, "    p%d->color=0x%08Xu;\n", old, n->color);
	if (n->type == UI_DN_RINGPROGRESS) {
		if (n->color != 0xFF4F6FF3u)
			ds_addf(s, "    p%d->color=0x%08Xu;\n", old, n->color);
		if (n->ringMax != 100.0f) {
			ds_addf(s, "    p%d->ringMax=", old);
			cg_num(s, n->ringMax);
			ds_add(s, ";\n");
		}
		if (n->ringWidth != 14.0f) {
			ds_addf(s, "    p%d->ringWidth=", old);
			cg_num(s, n->ringWidth);
			ds_add(s, ";\n");
		}
	}
	if (n->type == UI_DN_QRCODE) {
		if (n->ecc != UI_QR_ECC_M)
			ds_addf(s, "    p%d->ecc=%d;\n", old, n->ecc);
		if (n->color != 0xFF000000u)
			ds_addf(s, "    p%d->color=0x%08Xu;\n", old, n->color);
		if (n->bgColor != 0xFFFFFFFFu)
			ds_addf(s, "    p%d->bgColor=0x%08Xu;\n", old, n->bgColor);
		if (n->logoRatio != UI_QR_LOGO_RATIO_DEFAULT) {
			ds_addf(s, "    p%d->logoRatio=", old);
			cg_num(s, n->logoRatio);
			ds_add(s, ";\n");
		}
		if (n->qrPad != UI_QR_PAD_DEFAULT) {
			ds_addf(s, "    p%d->qrPad=", old);
			cg_num(s, n->qrPad);
			ds_add(s, ";\n");
		}
		if (n->logoSrc[0]) {
			ds_addf(s, "    UiDesign_SetString(&p%d->logoSrc, ",
				old);
			cg_quote(s, n->logoSrc);
			ds_add(s, ");\n");
		}
	}
	if (cg_uses_click(n->type) && n->onClick[0]) {
		ds_addf(s, "    UiDesign_SetString(&p%d->onClick, ", old);
		cg_quote(s, n->onClick);
		ds_add(s, ");\n");
	}
	if (cg_uses_change(n->type) && n->onChange[0]) {
		ds_addf(s, "    UiDesign_SetString(&p%d->onChange, ", old);
		cg_quote(s, n->onChange);
		ds_add(s, ");\n");
	}
	if (rootOut) *rootOut = old;
	for (i = 0; i < n->childCount; i++)
		cg_node(s, doc, n->children[i], viewNew, old, NULL);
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

static int cg_build_group(const UiDesignDoc *doc, int group, int onlyHost,
	UiDStr *c, UiDStr *h, char **outC, char **outH, char **prefixOut,
	int *hostCount)
{
	int i, count = 0, vcount = 0;
	int *vmap = NULL;
	const UiDesignGroup *g = NULL;
	const char *gid, *gname, *baseH;
	char *guard = NULL, *prefix = NULL;
	if (!doc || !outC || !outH || !prefixOut) return -1;
	*outC = *outH = NULL;
	*prefixOut = NULL;
	if (group >= 0) {
		if (group >= doc->groupCount) return -1;
		g = &doc->groups[group];
		gid = g->id;
		gname = g->name;
		*outC = g->outputC[0] ? dn_strdup(g->outputC)
			: cg_name_alloc(g->id, ".ui.c");
		*outH = g->outputH[0] ? dn_strdup(g->outputH)
			: cg_name_alloc(g->id, ".ui.h");
		prefix = UiDesign_SymbolAlloc(g->symbolPrefix[0] ? g->symbolPrefix : g->id);
	} else {
		const UiDesignHost *w;
		if (onlyHost < 0 || onlyHost >= doc->hostCount) return -1;
		w = &doc->hosts[onlyHost];
		gid = w->id;
		gname = w->name;
		prefix = UiDesign_SymbolAlloc(w->id);
		if (prefix) {
			*outC = cg_name_alloc(prefix, ".ui.c");
			*outH = cg_name_alloc(prefix, ".ui.h");
		}
	}
	if (!*outC || !*outH || !prefix) goto fail;
	baseH = cg_base_name(*outH);
	if (doc->viewCount > 0) {
		vmap = (int *)dn_alloc((size_t)doc->viewCount * sizeof(int));
		if (!vmap) goto fail;
		for (i = 0; i < doc->viewCount; i++) vmap[i] = -1;
	}

	ds_addf(c, "/* Generated by CUI Designer. Source: %s */\n", doc->name);
	ds_add(c, "#include \"ui/ui_design.h\"\n");
	ds_add(c, "#include \""); ds_add(c, baseH); ds_add(c, "\"\n\n");
	ds_add(c, "static UiDesignDoc gDoc;\nstatic int gBuilt;\n\n");
	ds_add(c, "static void build_doc(void)\n{\n");
	ds_add(c, "    UiDesign_Init(&gDoc);\n");
	ds_add(c, "    UiDesign_AddGroup(&gDoc, "); cg_quote(c, gid);
	ds_add(c, ", "); cg_quote(c, gname); ds_add(c, ");\n");
	/* 视图: 同一视图只构建一次, 可被多个宿主复用. */
	for (i = 0; i < doc->viewCount; i++) {
		const UiDesignView *v = &doc->views[i];
		int vn;
		if (onlyHost >= 0) {
			int hv = doc->hosts[onlyHost].view;
			if (i != hv) continue;
		} else if (v->group != group) continue;
		vn = vcount++;
		vmap[i] = vn;
		ds_addf(c, "    int v%d;\n", vn);
		ds_addf(c, "    v%d = UiDesign_AddView(&gDoc, ", vn);
		cg_quote(c, v->id); ds_add(c, ", "); cg_quote(c, v->name);
		ds_add(c, ");\n");
		if (v->w != 800.0f) {
			ds_addf(c, "    UiDesign_View(&gDoc, v%d)->w=", vn);
			cg_num(c, v->w); ds_add(c, ";\n");
		}
		if (v->h != 540.0f) {
			ds_addf(c, "    UiDesign_View(&gDoc, v%d)->h=", vn);
			cg_num(c, v->h); ds_add(c, ";\n");
		}
	}
	/* RadioGroup 是文档级元数据: 必须在节点前建立, 节点只记录 uid. */
	for (i = 0; i < doc->radioGroupCount; i++) {
		const UiDesignRadioGroup *rg = &doc->radioGroups[i];
		int vn;
		if (rg->owner < 0 || rg->owner >= doc->viewCount) continue;
		vn = vmap[rg->owner];
		if (vn < 0) continue;
		ds_addf(c, "    { int rg%d = UiDesign_RadioGroupAdd(&gDoc, v%d, ",
			i, vn);
		cg_quote(c, rg->id); ds_add(c, ", "); cg_quote(c, rg->name);
		ds_add(c, ");\n");
		ds_addf(c, "      UiDesignRadioGroup *prg%d = UiDesign_RadioGroup(&gDoc, rg%d);\n",
			i, i);
		if (rg->uid)
			ds_addf(c, "      prg%d->uid=%u;\n", i, rg->uid);
		if (rg->selectedRadioId[0]) {
			ds_addf(c, "      UiDesign_SetString(&prg%d->selectedRadioId, ", i);
			cg_quote(c, rg->selectedRadioId); ds_add(c, ");\n");
		}
		if (rg->onChange[0]) {
			ds_addf(c, "      UiDesign_SetString(&prg%d->onChange, ", i);
			cg_quote(c, rg->onChange); ds_add(c, ");\n");
		}
		if (!rg->enabled)
			ds_addf(c, "      prg%d->enabled=0;\n", i);
		ds_add(c, "    }\n");
	}
	for (i = 0; i < doc->viewCount; i++) {
		const UiDesignView *v = &doc->views[i];
		int vn = vmap ? vmap[i] : -1;
		if (vn < 0 || v->root < 0) continue;
		ds_add(c, "    {\n");
		cg_node(c, doc, v->root, vn, -1, NULL);
		ds_addf(c, "      UiDesign_View(&gDoc, v%d)->root=n%d;\n",
			vn, v->root);
		ds_add(c, "    }\n");
	}
	/* 宿主: 只记录外壳与挂载的视图. */
	for (i = 0; i < doc->hostCount; i++) {
		const UiDesignHost *w = &doc->hosts[i];
		int n0, vn = -1;
		if (onlyHost >= 0) {
			if (i != onlyHost) continue;
		} else if (w->group != group) continue;
		n0 = count++;
		if (w->view >= 0 && w->view < doc->viewCount)
			vn = vmap[w->view];
		ds_addf(c, "    { int w%d = UiDesign_AddHost(&gDoc, ", n0);
		cg_quote(c, w->id); ds_add(c, ", "); cg_quote(c, w->name);
		ds_addf(c, ", %d, 0);\n", w->kind);
		ds_addf(c, "      UiDesignHost *pw%d = UiDesign_Host(&gDoc, w%d);\n",
			n0, n0);
		if (w->title[0] && strcmp(w->title, w->name) != 0) {
			ds_addf(c, "      UiDesign_SetString(&pw%d->title, ", n0);
			cg_quote(c, w->title); ds_add(c, ");\n");
		}
		if (w->kind != UI_DH_PANEL) {
			if (w->w != 800.0f) {
				ds_addf(c, "      pw%d->w=", n0); cg_num(c, w->w); ds_add(c, ";\n");
			}
			if (w->h != 540.0f) {
				ds_addf(c, "      pw%d->h=", n0); cg_num(c, w->h); ds_add(c, ";\n");
			}
			if (w->minW != 320.0f) {
				ds_addf(c, "      pw%d->minW=", n0); cg_num(c, w->minW); ds_add(c, ";\n");
			}
			if (w->minH != 240.0f) {
				ds_addf(c, "      pw%d->minH=", n0); cg_num(c, w->minH); ds_add(c, ";\n");
			}
		}
		if (w->theme != UI_THEME_LIGHT)
			ds_addf(c, "      pw%d->theme=%d;\n", n0, w->theme);
		if (vn >= 0)
			ds_addf(c, "      pw%d->view=v%d;\n", n0, vn);
		ds_add(c, "    }\n");
	}
	ds_add(c, "    gBuilt=1;\n}\n\n");
	ds_addf(c, "UiDesignDoc *%s_Doc(void)\n{\n", prefix);
	ds_add(c, "    if (!gBuilt) build_doc();\n    return &gDoc;\n}\n\n");

	ds_add(h, "/* Generated by CUI Designer. Do not edit by hand. */\n");
	guard = cg_upper_alloc(prefix);
	if (!guard) goto fail;
	ds_addf(h, "#ifndef %s_UI_H\n#define %s_UI_H\n\n", guard, guard);
	ds_add(h, "#include \"ui/ui_design.h\"\n\n");
	ds_add(h, "UiDesignDoc *"); ds_add(h, prefix); ds_add(h, "_Doc(void);\n\n");
	{
		int wi = 0;
		for (i = 0; i < doc->hostCount; i++) {
			if (onlyHost >= 0) {
				if (i != onlyHost) continue;
			} else if (doc->hosts[i].group != group) continue;
			{
				char *wu = cg_upper_alloc(doc->hosts[i].id);
				if (!wu) goto fail;
				ds_addf(h, "#define %s_HOST_%s %d\n", prefix, wu, wi++);
				dn_free(wu);
			}
		}
	}
	ds_add(h, "\n");
	count = 0;
	for (i = 0; i < doc->hostCount; i++) {
		const UiDesignHost *w = &doc->hosts[i];
		char *ws;
		if (onlyHost >= 0) {
			if (i != onlyHost) continue;
		} else if (w->group != group) continue;
		ws = UiDesign_SymbolAlloc(w->id);
		if (!ws) goto fail;
		ds_addf(h, "void %s_%s_Init(UiDesignInstance *inst, UiContext *ui, UiPopupManager *pm, UiIme *ime);\n", prefix, ws);
		if (w->kind == UI_DH_DIALOG) {
			ds_addf(h, "int  %s_%s_DialogOpen(UiDesignInstance *inst, UiId owner);\n", prefix, ws);
			ds_addf(h, "void %s_%s_DialogDraw(UiDesignInstance *inst);\n", prefix, ws);
		} else {
			ds_addf(h, "void %s_%s_Draw(UiDesignInstance *inst, UiRect rc);\n", prefix, ws);
		}
		ds_add(h, "\n");
		ds_addf(c, "void %s_%s_Init(UiDesignInstance *inst, UiContext *ui, UiPopupManager *pm, UiIme *ime)\n{\n", prefix, ws);
		ds_addf(c, "    UiDesignInstance_Init(inst, %s_Doc(), %d, ui, pm, ime);\n}\n\n", prefix, count);
		if (w->kind == UI_DH_DIALOG) {
			ds_addf(c, "int %s_%s_DialogOpen(UiDesignInstance *inst, UiId owner)\n{\n    return UiDesign_DialogOpen(inst, owner);\n}\n\n", prefix, ws);
			ds_addf(c, "void %s_%s_DialogDraw(UiDesignInstance *inst)\n{\n    UiDesign_DialogDraw(inst);\n}\n\n", prefix, ws);
		} else if (w->kind == UI_DH_PANEL) {
			ds_addf(c, "void %s_%s_Draw(UiDesignInstance *inst, UiRect rc)\n{\n    UiDesign_Draw(inst, rc);\n}\n\n", prefix, ws);
		} else {
			ds_addf(c, "void %s_%s_Draw(UiDesignInstance *inst, UiRect rc)\n{\n    UiDesign_DrawWindow(inst, rc);\n}\n\n", prefix, ws);
		}
		count++;
		dn_free(ws);
	}
	ds_addf(h, "#endif /* %s_UI_H */\n", guard);
	if (c->failed || h->failed) goto fail;
	if (vmap) dn_free(vmap);
	if (hostCount) *hostCount = count;
	*prefixOut = prefix;
	return 0;
fail:
	if (vmap) dn_free(vmap);
	dn_free(guard);
	dn_free(prefix);
	dn_free(*outC);
	dn_free(*outH);
	*outC = *outH = NULL;
	return -1;
}

int UiDesign_GenerateGroup(const UiDesignDoc *doc, int group,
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

int UiDesign_GenerateHost(const UiDesignDoc *doc, int host,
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

int UiDesign_GenerateAll(const UiDesignDoc *doc, const wchar_t *dir,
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

static int cg_preview_one(const UiDesignDoc *doc, int group, int onlyHost,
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

int UiDesign_PreviewAll(const UiDesignDoc *doc, const wchar_t *dir,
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
