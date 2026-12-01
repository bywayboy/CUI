/*
 * designer_panels.c - 左树/校验/对齐/属性面板/状态栏/生成预览
 */
#include "design/designer_internal.h"

static int d_rg_parent_first(int idx)
{
	UiFormNode *n;
	int gi, p, i;
	if (idx < 0 || idx >= g_d.doc.nodeCount) return 0;
	n = &g_d.doc.nodes[idx];
	if (n->type != UI_FN_RADIO) return 0;
	gi = d_node_group_index(idx);
	if (gi < 0) return 0;
	p = n->parent;
	if (p < 0) return 1;
	for (i = 0; i < g_d.doc.nodes[p].childCount; i++) {
		int ci = g_d.doc.nodes[p].children[i];
		if (ci == idx) return 1;
		if (g_d.doc.nodes[ci].type == UI_FN_RADIO &&
		    d_node_group_index(ci) == gi) return 0;
	}
	return 1;
}

static void d_draw_tree_rec(int idx, int depth, float *y, UiRect panel)
{
	UiFormNode *nd;
	UiRect rc;
	UiWidgetState st;
	UiId id;
	char b[160];
	int collapsed, hasKids;
	if (idx < 0 || idx >= g_d.doc.nodeCount) return;
	if (d_rg_parent_first(idx)) {
		int gi = d_node_group_index(idx);
		UiFormRadioGroup *rg = d_rg(gi);
		if (rg) {
			UiRect grc = Ui_Rect(panel.x + 8 + depth * 14.0f, *y,
				panel.w - 16 - depth * 14.0f, ROW_H);
			UiWidgetState gs = Ui_StateInstant(&g_d.app->ui,
				Ui_IdIndex("dsn.treegrp", gi, 0, 0), grc, 1);
			if (g_d.selKind == DSEL_RADIOGROUP && g_d.selRadioGroup == gi)
				Gfx_FillRoundRect(g_d.app->gfx, grc, 4.0f,
					g_d.app->theme.primary.soft);
			else if (gs.hovered)
				Gfx_FillRoundRect(g_d.app->gfx, grc, 4.0f, g_d.app->theme.rowOn);
			if (d_reserve((void **)&g_d.treeRows, &g_d.treeRowCap,
			    g_d.treeRowN + 1, sizeof(*g_d.treeRows))) {
				g_d.treeRows[g_d.treeRowN].rc = grc;
				g_d.treeRows[g_d.treeRowN].idx = -1;
				g_d.treeRows[g_d.treeRowN].kind = DROW_RADIOGROUP;
				g_d.treeRows[g_d.treeRowN].group = gi;
				g_d.treeRowN++;
			}
			snprintf(b, sizeof(b), "◉ %s", rg->name[0] ? rg->name : rg->id);
			Gfx_Text(g_d.app->gfx, g_d.app->theme.fSmall, b,
				Ui_Rect(grc.x + 6, grc.y, grc.w - 82, grc.h),
				g_d.app->theme.text2, GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
			Gfx_Text(g_d.app->gfx, g_d.app->theme.fMini, "RadioGroup",
				Ui_Rect(grc.x + grc.w - 74, grc.y, 70, grc.h),
				g_d.app->theme.text4, GFX_TEXT_VCENTER | GFX_TEXT_RIGHT);
			*y += ROW_H + 1;
		}
	}
	nd = &g_d.doc.nodes[idx];
	rc = Ui_Rect(panel.x + 8 + depth * 14.0f, *y,
		panel.w - 16 - depth * 14.0f, ROW_H);
	if (d_reserve((void **)&g_d.treeRows, &g_d.treeRowCap,
	    g_d.treeRowN + 1, sizeof(*g_d.treeRows))) {
		g_d.treeRows[g_d.treeRowN].rc = rc;
		g_d.treeRows[g_d.treeRowN].idx = idx;
		g_d.treeRows[g_d.treeRowN].kind = DROW_NODE;
		g_d.treeRows[g_d.treeRowN].group = -1;
		g_d.treeRowN++;
	}
	id = Ui_IdIndex("dsn.tree", idx, 0, 0);
	st = Ui_StateInstant(&g_d.app->ui, id, rc, 1);
	if (d_sel_has(idx))
		Gfx_FillRoundRect(g_d.app->gfx, rc, 4.0f, g_d.app->theme.primary.soft);
	else if (st.hovered)
		Gfx_FillRoundRect(g_d.app->gfx, rc, 4.0f, g_d.app->theme.rowOn);
	if (g_d.treeDragIdx >= 0 && g_d.treeDropIdx == idx) {
		if (g_d.treeDropMode == 0)
			Gfx_Line(g_d.app->gfx, rc.x, rc.y, rc.x + rc.w, rc.y,
				g_d.app->theme.primary.base, 2.0f);
		else if (g_d.treeDropMode == 2)
			Gfx_Line(g_d.app->gfx, rc.x, rc.y + rc.h, rc.x + rc.w,
				rc.y + rc.h, g_d.app->theme.primary.base, 2.0f);
		else
			Gfx_StrokeRoundRect(g_d.app->gfx, rc, 4.0f,
				g_d.app->theme.primary.base, 2.0f);
	}
	hasKids = nd->childCount > 0 && UiForm_IsContainer(nd->type);
	collapsed = hasKids && idx < g_d.treeCollapsedN &&
		g_d.treeCollapsed[idx];
	if (hasKids) {
		float ax = rc.x + 3, ay = rc.y + rc.h * 0.5f;
		if (collapsed)
			Gfx_FillTriangle(g_d.app->gfx, ax, ay - 4, ax, ay + 4,
				ax + 6, ay, g_d.app->theme.text3);
		else
			Gfx_FillTriangle(g_d.app->gfx, ax - 1, ay - 2, ax + 7, ay - 2,
				ax + 3, ay + 4, g_d.app->theme.text3);
	}
	snprintf(b, sizeof(b), "%s", nd->name);
	Gfx_Text(g_d.app->gfx, g_d.app->theme.fSmall, b,
		Ui_Rect(rc.x + (hasKids ? 16 : 6), rc.y,
			rc.w - (hasKids ? 80 : 70), rc.h), g_d.app->theme.text2,
		GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
	Gfx_Text(g_d.app->gfx, g_d.app->theme.fMini, UiForm_TypeName(nd->type),
		Ui_Rect(rc.x + rc.w - 62, rc.y, 58, rc.h), g_d.app->theme.text4,
		GFX_TEXT_VCENTER | GFX_TEXT_RIGHT);
	*y += ROW_H + 1;
	if (!collapsed) {
		int k;
		for (k = 0; k < nd->childCount; k++)
			d_draw_tree_rec(nd->children[k], depth + 1, y, panel);
	}
}

static int d_path_ext(const WCHAR *name, const WCHAR *ext)
{
	int n = lstrlenW(name), m = lstrlenW(ext);
	if (n < m) return 0;
	return lstrcmpiW(name + n - m, ext) == 0;
}

static int d_file_rank(const WCHAR *path)
{
	if (d_path_ext(path, L".c")) return 0;
	if (d_path_ext(path, L".h")) return 1;
	if (d_path_ext(path, L".cmd")) return 2;
	if (d_path_ext(path, L".mk")) return 3;
	if (d_path_ext(path, L".rc")) return 4;
	return 5;
}

static int d_file_accept(const WCHAR *name)
{
	return d_path_ext(name, L".c") || d_path_ext(name, L".h") ||
		d_path_ext(name, L".cmd") || d_path_ext(name, L".mk") ||
		d_path_ext(name, L".rc") || d_path_ext(name, L".txt");
}

static void d_path_join_panel(WCHAR *out, int cap, const WCHAR *dir,
	const WCHAR *name)
{
	int n = lstrlenW(dir);
	lstrcpynW(out, dir, cap);
	if (n > 0 && out[n - 1] != L'\\' && out[n - 1] != L'/')
		lstrcatW(out, L"\\");
	lstrcatW(out, name);
}

static void d_files_collect(void)
{
	WCHAR dir[600], pat[700];
	WIN32_FIND_DATAW fd;
	HANDLE h;
	int i, j;
	g_d.fileN = 0;
	if (!d_code_project_dir(dir, 600)) return;
	d_path_join_panel(pat, 700, dir, L"*");
	h = FindFirstFileW(pat, &fd);
	if (h == INVALID_HANDLE_VALUE) return;
	do {
		DFileItem *it;
		if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
		if (!d_file_accept(fd.cFileName)) continue;
		if (g_d.fileN >= D_FILE_MAX) break;
		it = &g_d.files[g_d.fileN++];
		d_path_join_panel(it->path, 600, dir, fd.cFileName);
		WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, it->label,
			(int)sizeof(it->label) - 1, NULL, NULL);
		it->editable = !d_path_ext(fd.cFileName, L".ui.c") &&
			!d_path_ext(fd.cFileName, L".ui.h");
	} while (FindNextFileW(h, &fd));
	FindClose(h);
	/* .c → .h → build.cmd → .mk → .rc, 同序按文件名. */
	for (i = 1; i < g_d.fileN; i++) {
		DFileItem key = g_d.files[i];
		j = i - 1;
		while (j >= 0 && (d_file_rank(key.path) < d_file_rank(g_d.files[j].path) ||
		    (d_file_rank(key.path) == d_file_rank(g_d.files[j].path) &&
		     lstrcmpiW(key.path, g_d.files[j].path) < 0))) {
			g_d.files[j + 1] = g_d.files[j];
			j--;
		}
		g_d.files[j + 1] = key;
	}
}

static void d_draw_left_tabs(UiContext *ui, UiRect panel)
{
	UiRect a = Ui_Rect(panel.x + 8, panel.y + 6, 58, 22);
	UiRect b = Ui_Rect(panel.x + 70, panel.y + 6, 58, 22);
	UiRect c = Ui_Rect(panel.x + 132, panel.y + 6, 58, 22);
	if (Ui_Button(ui, Ui_Id("dsn.left.design", 0, 0), a, "设计",
	    g_d.leftPage == 0 ? UI_BTYPE_PRIMARY : UI_BTYPE_DEFAULT, 1)) {
		d_symbols_blur();
		g_d.leftPage = 0;
		UiApp_Invalidate(g_d.app);
	}
	if (Ui_Button(ui, Ui_Id("dsn.left.files", 0, 0), b, "文件",
	    g_d.leftPage == 1 ? UI_BTYPE_PRIMARY : UI_BTYPE_DEFAULT, 1)) {
		d_symbols_blur();
		g_d.leftPage = 1;
		UiApp_Invalidate(g_d.app);
	}
	if (Ui_Button(ui, Ui_Id("dsn.left.symbols", 0, 0), c, "符号",
	    g_d.leftPage == 2 ? UI_BTYPE_PRIMARY : UI_BTYPE_DEFAULT, 1)) {
		g_d.leftPage = 2;
		UiApp_Invalidate(g_d.app);
	}
}

static wchar_t d_symbol_lower(wchar_t c)
{
	return c >= L'A' && c <= L'Z' ? (wchar_t)(c + ('a' - 'A')) : c;
}

static int d_symbol_contains(const wchar_t *text, const wchar_t *query)
{
	int i, j;
	if (!query || !query[0]) return 1;
	if (!text) return 0;
	for (i = 0; text[i]; i++) {
		for (j = 0; query[j] && text[i + j] &&
			d_symbol_lower(query[j]) == d_symbol_lower(text[i + j]); j++);
		if (!query[j]) return 1;
	}
	return 0;
}

static int d_symbol_in_filter(const UiCSymbol *s)
{
	if (g_d.symbolFilter.selected == 0) return s->kind == UI_CSYM_FUNCTION;
	return s->kind == UI_CSYM_STRUCT || s->kind == UI_CSYM_UNION ||
		s->kind == UI_CSYM_ENUM || s->kind == UI_CSYM_TYPEDEF;
}

static const char *d_symbol_type(int kind)
{
	switch (kind) {
	case UI_CSYM_FUNCTION: return "函数";
	case UI_CSYM_STRUCT: return "结构体";
	case UI_CSYM_UNION: return "联合体";
	case UI_CSYM_ENUM: return "枚举";
	case UI_CSYM_TYPEDEF: return "typedef";
	default: return "符号";
	}
}

static void d_symbols_build(void)
{
	DCodeTab *tb = d_code_active_tab();
	const wchar_t *query = g_d.symbolForm.fields[0].edit.text;
	int i;
	g_d.symbolCount = 0;
	if (!tb) return;
	if (g_d.symbolCount + tb->symbols.count > g_d.symbolMapCap) {
		int *p = g_d.symbolMap
			? (int *)HeapReAlloc(GetProcessHeap(), 0, g_d.symbolMap,
				(SIZE_T)tb->symbols.count * sizeof(int))
			: (int *)HeapAlloc(GetProcessHeap(), 0,
				(SIZE_T)tb->symbols.count * sizeof(int));
		if (!p) return;
		g_d.symbolMap = p;
		g_d.symbolMapCap = tb->symbols.count;
	}
	for (i = 0; i < tb->symbols.count; i++) {
		const UiCSymbol *s = UiCSymbolIndex_At(&tb->symbols, i);
		if (!s || !d_symbol_in_filter(s)) continue;
		if (!d_symbol_contains(s->name, query) &&
		    !d_symbol_contains(s->signature, query)) continue;
		g_d.symbolMap[g_d.symbolCount++] = i;
	}
	if (g_d.symbolCount <= 0) g_d.symbolSelected = -1;
	else if (g_d.symbolSelected < 0 || g_d.symbolSelected >= g_d.symbolCount)
		g_d.symbolSelected = 0;
}

void d_symbols_blur(void)
{
	g_d.symbolForm.focus = -1;
	g_d.symbolFocus = 0;
	if (g_d.app && (g_d.app->ui.focusId == g_d.symbolListId ||
	    g_d.app->ui.focusId == g_d.symbolForm.fields[0].id))
		Ui_SetFocusId(&g_d.app->ui, UI_ID_NONE);
}

void d_symbols_focus_list(void)
{
	DCodeTab *tb = d_code_active_tab();
	if (!tb || !d_code_visible()) return;
	g_d.symbolForm.focus = -1;
	g_d.symbolFocus = 1;
	Ui_SetFocusId(&g_d.app->ui, g_d.symbolListId);
	UiApp_Invalidate(g_d.app);
}

void d_symbols_focus_search(void)
{
	if (!d_code_active_tab() || !d_code_visible()) return;
	g_d.leftPage = 2;
	g_d.symbolFocus = 0;
	g_d.symbolForm.focus = 0;
	UiInput_BeginFrame(&g_d.symbolForm);
	UiApp_Invalidate(g_d.app);
}

static void d_symbols_ensure_visible(void)
{
	float y, h;
	if (g_d.symbolSelected < 0) return;
	y = (float)g_d.symbolSelected * 42.0f;
	h = 42.0f;
	UiScrollView_EnsureVisible(&g_d.symbolScroll, &g_d.app->ui, y, h);
}

int d_symbols_key(UINT vk)
{
	int page;
	if (!d_code_visible() || g_d.leftPage != 2) return 0;
	if (g_d.app->ui.focusId == g_d.symbolForm.fields[0].id) {
		if (vk == VK_RETURN) { d_symbols_focus_list(); return 1; }
		if (vk == VK_ESCAPE) {
			d_symbols_blur();
			if (d_code_edit()) Ui_SetFocusId(&g_d.app->ui, d_code_edit()->ta.id);
			return 1;
		}
		if (UiInput_Key(&g_d.symbolForm, g_d.app->hwnd, vk)) {
			g_d.symbolSelected = 0;
			return 1;
		}
		return 0;
	}
	if (!g_d.symbolFocus) return 0;
	if (vk == VK_ESCAPE) {
		d_symbols_blur();
		if (d_code_edit()) Ui_SetFocusId(&g_d.app->ui, d_code_edit()->ta.id);
		return 1;
	}
	if (vk == VK_BACK) { d_symbols_focus_search(); return 1; }
	if (vk == VK_RETURN || vk == VK_SPACE) {
		if (g_d.symbolSelected >= 0 && g_d.symbolSelected < g_d.symbolCount)
			d_code_jump_symbol(g_d.symbolMap[g_d.symbolSelected]);
		return 1;
	}
	page = (int)(g_d.symbolViewport.h / 42.0f);
	if (page < 1) page = 1;
	if (vk == VK_DOWN && g_d.symbolSelected + 1 < g_d.symbolCount)
		g_d.symbolSelected++;
	else if (vk == VK_UP && g_d.symbolSelected > 0) g_d.symbolSelected--;
	else if (vk == VK_NEXT && g_d.symbolSelected < g_d.symbolCount)
		g_d.symbolSelected += page;
	else if (vk == VK_PRIOR && g_d.symbolSelected >= 0)
		g_d.symbolSelected -= page;
	else if (vk == VK_HOME) g_d.symbolSelected = 0;
	else if (vk == VK_END && g_d.symbolCount > 0)
		g_d.symbolSelected = g_d.symbolCount - 1;
	else return 0;
	if (g_d.symbolSelected < 0) g_d.symbolSelected = 0;
	if (g_d.symbolSelected >= g_d.symbolCount)
		g_d.symbolSelected = g_d.symbolCount - 1;
	d_symbols_ensure_visible();
	UiApp_Invalidate(g_d.app);
	return 1;
}

int d_symbols_char(wchar_t ch)
{
	if (g_d.leftPage != 2 || !d_code_visible()) return 0;
	if (g_d.symbolFocus && ch == L'/') {
		d_symbols_focus_search();
		return 1;
	}
	if (g_d.app->ui.focusId != g_d.symbolForm.fields[0].id) return 0;
	if (UiInput_Char(&g_d.symbolForm, ch)) {
		g_d.symbolSelected = 0;
		UiScrollView_ScrollTo(&g_d.symbolScroll, &g_d.app->ui, 0.0f, 0);
		return 1;
	}
	return 0;
}

void d_symbols_ime(void)
{
	if (g_d.leftPage == 2 && g_d.app->ui.focusId == g_d.symbolForm.fields[0].id) {
		UiInput_OnIme(&g_d.symbolForm);
		g_d.symbolSelected = 0;
	}
}

int d_symbols_mouse_down(float x, float y)
{
	UiId hit;
	if (g_d.leftPage != 2 || !d_code_visible()) return 0;
	if (x < 10.0f || x > 10.0f + g_d.leftW ||
	    y < TOP_H + PALETTE_H + GAP + 30.0f ||
	    y > g_d.app->h - STATUS_H - GAP) return 0;
	hit = Ui_HitTest(&g_d.app->ui, x, y);
	if (hit == g_d.symbolForm.fields[0].id) {
		UiInput_MouseDown(&g_d.symbolForm, hit, x);
		return 1;
	}
	if (Ui_RectContains(g_d.symbolViewport, x, y)) {
		d_symbols_focus_list();
		return 1;
	}
	d_symbols_blur();
	return 1;
}

void d_symbols_mouse_up(void)
{
	UiInput_MouseUp(&g_d.symbolForm);
}

int d_symbols_wheel(float x, float y, float delta)
{
	if (g_d.leftPage != 2 || !Ui_RectContains(g_d.symbolViewport, x, y)) return 0;
	return UiScrollView_Wheel(&g_d.symbolScroll, &g_d.app->ui, delta);
}

static void d_draw_symbols_page(UiContext *ui, UiRect panel)
{
	UiTheme *t = &g_d.app->theme;
	Gfx *g = g_d.app->gfx;
	DCodeTab *tb = d_code_active_tab();
	UiRect search = Ui_Rect(panel.x + 10, panel.y + 34, panel.w - 20, 26);
	UiRect filter = Ui_Rect(panel.x + 10, panel.y + 64, panel.w - 20, 24);
	UiRect viewport = Ui_Rect(panel.x + 8, panel.y + 118,
		panel.w - 16, panel.y + panel.h - 126.0f);
	UiRect content;
	const char *labels[2] = { "函数", "结构体" };
	int first, last, i, clicked;
	char name[256], sig[384], line[32];

	d_symbols_build();
	if (g_d.symbolForm.focus >= 0) UiInput_BeginFrame(&g_d.symbolForm);
	else if (g_d.symbolFocus) Ui_SetFocusId(ui, g_d.symbolListId);
	UiInput_SetRect(&g_d.symbolForm, 0, search);
	UiInput_Draw(&g_d.symbolForm, 0);
	clicked = UiButtonGroup_Draw(ui, &g_d.symbolFilter, filter,
		labels, NULL, NULL, 0);
	if (clicked >= 0) {
		d_symbols_build();
		g_d.symbolSelected = 0;
		UiScrollView_ScrollTo(&g_d.symbolScroll, ui, 0.0f, 0);
	}
	Gfx_Text(g, t->fSmall, tb ? tb->title : "当前文件",
		Ui_Rect(panel.x + 12, panel.y + 92, panel.w - 70, 20),
		t->text2, GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
	snprintf(line, sizeof(line), "%d", g_d.symbolCount);
	Gfx_Text(g, t->fSmall, line,
		Ui_Rect(panel.x + panel.w - 54, panel.y + 92, 42, 20),
		t->text3, GFX_TEXT_RIGHT | GFX_TEXT_VCENTER);
	g_d.symbolViewport = viewport;
	UiScrollLayout_SetFixed(&g_d.symbolLayout, g_d.symbolCount, 42.0f);
	UiScrollLayout_SetWidth(&g_d.symbolLayout, UiScrollView_ContentWidth(&g_d.symbolScroll, viewport));
	UiScrollLayout_Commit(&g_d.symbolLayout);
	UiScrollView_Begin(&g_d.symbolScroll, ui, viewport,
		UiScrollView_ContentWidth(&g_d.symbolScroll, viewport),
		UiScrollLayout_ContentHeight(&g_d.symbolLayout));
	d_symbols_ensure_visible();
	content = UiScrollView_ContentRect(&g_d.symbolScroll);
	UiScrollLayout_VisibleRange(&g_d.symbolLayout, g_d.symbolScroll.offset,
		viewport.h, &first, &last);
	for (i = first; i <= last && i < g_d.symbolCount; i++) {
		const UiCSymbol *s = UiCSymbolIndex_At(&tb->symbols, g_d.symbolMap[i]);
		UiRect rc = UiScrollLayout_ItemRect(&g_d.symbolLayout, i, content);
		UiId id = Ui_IdIndex("dsn.symbol.row", g_d.symbolMap[i], 0, 0);
		UiWidgetState st;
		if (!s || UiScrollView_Cull(&g_d.symbolScroll, rc)) continue;
		st = Ui_StateInstant(ui, id, rc, 1);
		if (i == g_d.symbolSelected)
			Gfx_FillRoundRect(g, rc, 4.0f, t->primary.soft);
		else if (st.hovered)
			Gfx_FillRoundRect(g, rc, 4.0f, t->rowOn);
		if (WideCharToMultiByte(CP_UTF8, 0, s->name, -1, name,
			(int)sizeof(name), NULL, NULL) <= 0) name[0] = 0;
		snprintf(line, sizeof(line), "%d", s->line);
		Gfx_Text(g, t->fSmall, name,
			Ui_Rect(rc.x + 8, rc.y + 2, rc.w - 54, 18),
			i == g_d.symbolSelected ? t->primary.base : t->text2,
			GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		Gfx_Text(g, t->fMini, line,
			Ui_Rect(rc.x + rc.w - 44, rc.y + 2, 36, 18),
			t->text4, GFX_TEXT_RIGHT | GFX_TEXT_VCENTER);
		if (s->signature && WideCharToMultiByte(CP_UTF8, 0, s->signature, -1,
			sig, (int)sizeof(sig), NULL, NULL) > 0)
			Gfx_Text(g, t->fMini, sig,
				Ui_Rect(rc.x + 8, rc.y + 21, rc.w - 16, 16),
				t->text3, GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		else
			Gfx_Text(g, t->fMini, d_symbol_type(s->kind),
				Ui_Rect(rc.x + 8, rc.y + 21, rc.w - 16, 16),
				t->text4, GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		if (ui->clicked == id) d_code_jump_symbol(g_d.symbolMap[i]);
	}
	if (g_d.symbolCount == 0) {
		Gfx_Text(g, t->fSmall, tb ? "没有匹配的 C 符号" : "打开 C 源文件后显示符号",
			Ui_Rect(viewport.x + 10, viewport.y + 8, viewport.w - 20, 24),
			t->text4, GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
	}
	if (g_d.symbolFocus)
		Gfx_StrokeRoundRect(g, viewport, 4.0f, t->primary.border, 1.0f);
	UiScrollView_End(&g_d.symbolScroll, ui);
}

static void d_draw_files_page(UiContext *ui, UiRect panel)
{
	UiTheme *t = &g_d.app->theme;
	Gfx *g = g_d.app->gfx;
	float y = panel.y + 34.0f;
	int i;
	d_files_collect();
	Gfx_Text(g, t->fLabel, "工程文件", Ui_Rect(panel.x + 12, y,
		panel.w - 24, 18), t->text2, GFX_TEXT_VCENTER);
	y += 24.0f;
	if (g_d.fileN == 0) {
		Gfx_Text(g, t->fSmall, "未保存 .cui 或目录里没有源文件",
			Ui_Rect(panel.x + 12, y, panel.w - 24, 20), t->text4,
			GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		return;
	}
	for (i = 0; i < g_d.fileN; i++) {
		DFileItem *it = &g_d.files[i];
		UiRect rc = Ui_Rect(panel.x + 8, y, panel.w - 16, ROW_H);
		UiId id = Ui_IdIndex("dsn.filerow", i, 0, 0);
		UiWidgetState st;
		if (y + ROW_H > panel.y + panel.h - 8) break;
		st = Ui_StateInstant(ui, id, rc, 1);
		if (st.hovered) Gfx_FillRoundRect(g, rc, 4.0f, t->rowOn);
		Gfx_Text(g, t->fSmall, it->label,
			Ui_Rect(rc.x + 10, rc.y, rc.w - 16, rc.h), t->text2,
			GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		if (ui->clicked == id) d_code_open_path(it->path);
		y += ROW_H + 1.0f;
	}
}

void d_draw_left(void)
{
	UiTheme *t = &g_d.app->theme;
	UiContext *ui = &g_d.app->ui;
	Gfx *g = g_d.app->gfx;
	UiRect panel = Ui_Rect(10, TOP_H + PALETTE_H + GAP,
		g_d.leftW, g_d.app->h - TOP_H - PALETTE_H - STATUS_H - GAP * 2);
	float y;
	int i;

	Ui_Panel(ui, panel);
	d_draw_left_tabs(ui, panel);
	if (g_d.leftPage == 1) {
		d_draw_files_page(ui, panel);
		return;
	}
	if (g_d.leftPage == 2) {
		d_draw_symbols_page(ui, panel);
		return;
	}
	y = panel.y + 34;
	if (g_d.doc.nodeCount > g_d.treeCollapsedN) {
		int old = g_d.treeCollapsedN;
		unsigned char *p = g_d.treeCollapsed
			? (unsigned char *)HeapReAlloc(GetProcessHeap(), 0,
				g_d.treeCollapsed, (SIZE_T)g_d.doc.nodeCount)
			: (unsigned char *)HeapAlloc(GetProcessHeap(), 0,
				(SIZE_T)g_d.doc.nodeCount);
		if (p) {
			ZeroMemory(p + old, (SIZE_T)(g_d.doc.nodeCount - old));
			g_d.treeCollapsed = p;
			g_d.treeCollapsedN = g_d.doc.nodeCount;
		}
	}
	Gfx_PushClip(g, Ui_Rect(panel.x, panel.y + 30, panel.w, panel.h - 30));
	y -= (float)g_d.treeScroll;
	Gfx_Text(g, t->fLabel, "宿主 (窗口/Dialog/Panel)",
		Ui_Rect(panel.x + 12, y, panel.w - 50, 18),
		t->text2, GFX_TEXT_VCENTER);
	if (Ui_Button(ui, Ui_Id("dsn.add.host", 0, 0),
	    Ui_Rect(panel.x + panel.w - 34, y - 2, 24, 20), "+",
	    UI_BTYPE_DEFAULT, 1)) {
		d_add_window(UI_FH_WINDOW);
		UiApp_Invalidate(g_d.app);
	}
	y += 24;
	for (i = 0; i < g_d.doc.hostCount; i++) {
		UiFormHost *w = &g_d.doc.hosts[i];
		UiRect rc = Ui_Rect(panel.x + 8, y, panel.w - 16, ROW_H);
		UiWidgetState st = Ui_StateInstant(ui, Ui_IdIndex("dsn.winrow", i, 0, 0), rc, 1);
		char b[128];
		const char *badge = w->kind == UI_FH_DIALOG ? "◇" :
			(w->kind == UI_FH_PANEL ? "▤" : "▣");
		if (g_d.selKind == DSEL_WINDOW && g_d.selWin == i)
			Gfx_FillRoundRect(g, rc, 5.0f, t->primary.soft);
		else if (st.hovered) Gfx_FillRoundRect(g, rc, 5.0f, t->rowOn);
		snprintf(b, sizeof(b), "%s %s", badge, w->name);
		Gfx_Text(g, t->fBody, b, Ui_Rect(rc.x + 8, rc.y, rc.w - 14, rc.h),
			t->text2, GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		if (ui->clicked == Ui_IdIndex("dsn.winrow", i, 0, 0)) {
			d_select_window(i);
			UiApp_Invalidate(g_d.app);
		}
		y += ROW_H + 2;
	}
	y += 4;
	Gfx_Text(g, t->fLabel, "视图 (可复用内容)",
		Ui_Rect(panel.x + 12, y, panel.w - 50, 18),
		t->text2, GFX_TEXT_VCENTER);
	if (Ui_Button(ui, Ui_Id("dsn.add.view", 0, 0),
	    Ui_Rect(panel.x + panel.w - 34, y - 2, 24, 20), "+",
	    UI_BTYPE_DEFAULT, 1)) {
		d_add_view();
		UiApp_Invalidate(g_d.app);
	}
	y += 24;
	for (i = 0; i < g_d.doc.viewCount; i++) {
		UiFormView *v = &g_d.doc.views[i];
		UiRect rc = Ui_Rect(panel.x + 8, y, panel.w - 16, ROW_H);
		UiWidgetState st = Ui_StateInstant(ui, Ui_IdIndex("dsn.viewrow", i, 0, 0), rc, 1);
		if (g_d.selView == i)
			Gfx_FillRoundRect(g, rc, 5.0f, t->primary.soft);
		else if (st.hovered) Gfx_FillRoundRect(g, rc, 5.0f, t->rowOn);
		Gfx_Text(g, t->fSmall, v->name,
			Ui_Rect(rc.x + 20, rc.y, rc.w - 28, rc.h),
			t->text2, GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		if (ui->clicked == Ui_IdIndex("dsn.viewrow", i, 0, 0)) {
			d_select_view(i);
			UiApp_Invalidate(g_d.app);
		}
		y += ROW_H + 2;
	}

	y += 4;
	Gfx_Text(g, t->fSmall, "生成组", Ui_Rect(panel.x + 12, y, panel.w - 24, 18),
		t->text3, GFX_TEXT_VCENTER);
	y += 20;
	for (i = 0; i < g_d.doc.groupCount; i++) {
		UiFormGroup *gr = &g_d.doc.groups[i];
		UiRect rc = Ui_Rect(panel.x + 8, y, panel.w - 16, ROW_H);
		UiWidgetState st = Ui_StateInstant(ui, Ui_IdIndex("dsn.grprow", i, 0, 0), rc, 1);
		if (g_d.selKind == DSEL_GROUP && g_d.selGroup == i)
			Gfx_FillRoundRect(g, rc, 5.0f, t->success.soft);
		else if (st.hovered) Gfx_FillRoundRect(g, rc, 5.0f, t->rowOn);
		Gfx_Text(g, t->fSmall, gr->name, Ui_Rect(rc.x + 20, rc.y, rc.w - 26, rc.h),
			t->text3, GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		if (ui->clicked == Ui_IdIndex("dsn.grprow", i, 0, 0)) {
			g_d.selKind = DSEL_GROUP;
			g_d.selGroup = i;
			UiApp_Invalidate(g_d.app);
		}
		y += ROW_H + 2;
	}

	y += 10;
	Gfx_Line(g, panel.x + 10, y, panel.x + panel.w - 10, y, t->border, 1.0f);
	y += 8;
	Gfx_Text(g, t->fLabel, "当前视图组件树",
		Ui_Rect(panel.x + 12, y, panel.w - 24, 18), t->text2, GFX_TEXT_VCENTER);
	y += 24;
	if (g_d.selView >= 0 && g_d.selView < g_d.doc.viewCount) {
		int root = d_view_root();
		g_d.treeRowN = 0;
		if (root >= 0) d_draw_tree_rec(root, 0, &y, panel);
	}
	Gfx_PopClip(g);
	g_d.treeContentH = (int)(y + (float)g_d.treeScroll - (panel.y + 34));
	{
		int max = g_d.treeContentH - (int)(panel.h - 34);
		if (max < 0) max = 0;
		if (g_d.treeScroll > max) g_d.treeScroll = max;
		if (g_d.treeScroll < 0) g_d.treeScroll = 0;
	}
}

static void d_collect_nodes(const UiFormDoc *doc, int idx, int *out, int cap,
	int *count)
{
	const UiFormNode *n;
	int i;
	if (idx < 0 || idx >= doc->nodeCount || *count >= cap) return;
	n = &doc->nodes[idx];
	out[(*count)++] = idx;
	for (i = 0; i < n->childCount; i++)
		d_collect_nodes(doc, n->children[i], out, cap, count);
}

static char *d_with_suffix(const char *s, const char *suffix)
{
	size_t a = strlen(s), b = strlen(suffix);
	char *out = (char *)HeapAlloc(GetProcessHeap(), 0, a + b + 1);
	if (!out) return NULL;
	memcpy(out, s, a);
	memcpy(out + a, suffix, b + 1);
	return out;
}

static int d_group_paths(int gi, char **outC, char **outH)
{
	const UiFormGroup *g = &g_d.doc.groups[gi];
	*outC = g->outputC[0] ? d_strdup(g->outputC) : d_with_suffix(g->id, ".ui.c");
	*outH = g->outputH[0] ? d_strdup(g->outputH) : d_with_suffix(g->id, ".ui.h");
	return *outC && *outH;
}

int d_validate(char *msg, int cap)
{
	int i, j, k, n, ok = 0;
	int *list = NULL;
	char *ci = NULL, *hi = NULL, *cj = NULL, *hj = NULL;
	char *sym = NULL, *wc = NULL, *wh = NULL, *sym2 = NULL;
	if (g_d.doc.nodeCount > 0) {
		list = (int *)HeapAlloc(GetProcessHeap(), 0,
			(SIZE_T)g_d.doc.nodeCount * sizeof(*list));
		if (!list) goto memfail;
	}
	for (i = 0; i < g_d.doc.groupCount; i++) {
		HeapFree(GetProcessHeap(), 0, ci); ci = NULL;
		HeapFree(GetProcessHeap(), 0, hi); hi = NULL;
		if (!d_group_paths(i, &ci, &hi)) goto memfail;
		for (j = i + 1; j < g_d.doc.groupCount; j++) {
			if (strcmp(g_d.doc.groups[i].id, g_d.doc.groups[j].id) == 0) {
				snprintf(msg, (size_t)cap, "生成组 ID 重复: %s", g_d.doc.groups[i].id);
				goto done;
			}
			if (strcmp(g_d.doc.groups[i].symbolPrefix, g_d.doc.groups[j].symbolPrefix) == 0) {
				snprintf(msg, (size_t)cap, "生成组符号前缀重复: %s", g_d.doc.groups[i].symbolPrefix);
				goto done;
			}
		}
		if (strcmp(ci, hi) == 0) {
			snprintf(msg, (size_t)cap, "输出 .c/.h 路径相同: %s", ci);
			goto done;
		}
		for (j = i + 1; j < g_d.doc.groupCount; j++) {
			HeapFree(GetProcessHeap(), 0, cj); cj = NULL;
			HeapFree(GetProcessHeap(), 0, hj); hj = NULL;
			if (!d_group_paths(j, &cj, &hj)) goto memfail;
			if (strcmp(ci, cj) == 0 || strcmp(ci, hj) == 0 ||
			    strcmp(hi, cj) == 0 || strcmp(hi, hj) == 0) {
				snprintf(msg, (size_t)cap, "生成组输出路径冲突: %s", ci);
				goto done;
			}
		}
	}
	for (i = 0; i < g_d.doc.hostCount; i++) {
		for (j = i + 1; j < g_d.doc.hostCount; j++)
			if (strcmp(g_d.doc.hosts[i].id, g_d.doc.hosts[j].id) == 0) {
				snprintf(msg, (size_t)cap, "窗口 ID 重复: %s", g_d.doc.hosts[i].id);
				goto done;
			}
		if (g_d.doc.hosts[i].view < 0 || g_d.doc.hosts[i].view >= g_d.doc.viewCount) {
			snprintf(msg, (size_t)cap, "宿主未挂载有效视图: %s", g_d.doc.hosts[i].id);
			goto done;
		}
		if (g_d.doc.views[g_d.doc.hosts[i].view].root < 0) {
			snprintf(msg, (size_t)cap, "视图根节点缺失: %s",
				g_d.doc.views[g_d.doc.hosts[i].view].id);
			goto done;
		}
		if (g_d.doc.hosts[i].group >= 0 &&
		    g_d.doc.views[g_d.doc.hosts[i].view].group != g_d.doc.hosts[i].group) {
			snprintf(msg, (size_t)cap, "宿主与视图必须属于同一生成组: %s", g_d.doc.hosts[i].id);
			goto done;
		}
		if (g_d.doc.hosts[i].group < 0) {
			sym = UiDesign_SymbolAlloc(g_d.doc.hosts[i].id);
			wc = sym ? d_with_suffix(sym, ".ui.c") : NULL;
			wh = sym ? d_with_suffix(sym, ".ui.h") : NULL;
			if (!wc || !wh) goto memfail;
			for (j = 0; j < g_d.doc.groupCount; j++) {
				HeapFree(GetProcessHeap(), 0, cj); cj = NULL;
				HeapFree(GetProcessHeap(), 0, hj); hj = NULL;
				if (!d_group_paths(j, &cj, &hj)) goto memfail;
				if (strcmp(wc, cj) == 0 || strcmp(wc, hj) == 0 ||
				    strcmp(wh, cj) == 0 || strcmp(wh, hj) == 0) {
					snprintf(msg, (size_t)cap, "未分组窗口输出与生成组冲突: %s", wc);
					goto done;
				}
			}
			for (j = 0; j < i; j++) {
				if (g_d.doc.hosts[j].group >= 0) continue;
				HeapFree(GetProcessHeap(), 0, sym2); sym2 = NULL;
				HeapFree(GetProcessHeap(), 0, cj); cj = NULL;
				HeapFree(GetProcessHeap(), 0, hj); hj = NULL;
				sym2 = UiDesign_SymbolAlloc(g_d.doc.hosts[j].id);
				cj = sym2 ? d_with_suffix(sym2, ".ui.c") : NULL;
				hj = sym2 ? d_with_suffix(sym2, ".ui.h") : NULL;
				if (!cj || !hj) goto memfail;
				if (strcmp(wc, cj) == 0 || strcmp(wc, hj) == 0 ||
				    strcmp(wh, cj) == 0 || strcmp(wh, hj) == 0) {
					snprintf(msg, (size_t)cap, "未分组窗口输出冲突: %s", wc);
					goto done;
				}
			}
			HeapFree(GetProcessHeap(), 0, sym); sym = NULL;
			HeapFree(GetProcessHeap(), 0, wc); wc = NULL;
			HeapFree(GetProcessHeap(), 0, wh); wh = NULL;
		}
		n = 0;
		d_collect_nodes(&g_d.doc, g_d.doc.views[g_d.doc.hosts[i].view].root,
			list, g_d.doc.nodeCount, &n);
		for (j = 0; j < n; j++)
			for (k = j + 1; k < n; k++)
				if (strcmp(g_d.doc.nodes[list[j]].id, g_d.doc.nodes[list[k]].id) == 0) {
					snprintf(msg, (size_t)cap, "组件 ID 重复: %s", g_d.doc.nodes[list[j]].id);
					goto done;
				}
	}
	for (i = 0; i < g_d.doc.viewCount; i++) {
		for (j = i + 1; j < g_d.doc.viewCount; j++)
			if (strcmp(g_d.doc.views[i].id, g_d.doc.views[j].id) == 0) {
				snprintf(msg, (size_t)cap, "视图 ID 重复: %s", g_d.doc.views[i].id);
				goto done;
			}
		if (g_d.doc.views[i].root < 0) {
			snprintf(msg, (size_t)cap, "视图根节点缺失: %s", g_d.doc.views[i].id);
			goto done;
		}
		n = 0;
		d_collect_nodes(&g_d.doc, g_d.doc.views[i].root, list, g_d.doc.nodeCount, &n);
		for (j = 0; j < n; j++)
			for (k = j + 1; k < n; k++)
				if (strcmp(g_d.doc.nodes[list[j]].id, g_d.doc.nodes[list[k]].id) == 0) {
					snprintf(msg, (size_t)cap, "组件 ID 重复: %s", g_d.doc.nodes[list[j]].id);
					goto done;
				}
	}
	msg[0] = 0;
	for (i = 0; i < g_d.doc.nodeCount; i++) {
		UiFormNode *tn = &g_d.doc.nodes[i];
		int j2, isRoot = 0;
		for (j2 = 0; j2 < g_d.doc.viewCount; j2++)
			if (g_d.doc.views[j2].root == i) isRoot = 1;
		if (tn->parent < 0) {
			if (isRoot && tn->type == UI_FN_RADIO) {
				snprintf(msg, (size_t)cap, "单选项不能作为根节点: %s", tn->id);
				goto done;
			}
			continue;    /* 已删除的分离节点不参与结构校验 */
		}
		if (tn->parent >= g_d.doc.nodeCount ||
		    !UiForm_CanParent(g_d.doc.nodes[tn->parent].type, tn->type)) {
			snprintf(msg, (size_t)cap, "节点父容器不合法: %s", tn->id);
			goto done;
		}
		if (tn->type == UI_FN_RADIO && tn->radioGroupUid &&
		    UiDesign_RadioGroupFind(&g_d.doc, tn->radioGroupUid) < 0 && !msg[0])
			snprintf(msg, (size_t)cap, "选项引用了不存在的单选组: %s", tn->id);
		if (tn->type != UI_FN_TABS || tn->parent < 0) continue;
		if (tn->selected < -1 || tn->selected >= tn->childCount) {
			UiDesign_TabsNormalize(&g_d.doc, i);
			g_d.doc.dirty = 1;
		}
		if (tn->childCount == 0 && !msg[0])
			snprintf(msg, (size_t)cap, "标签页无页面: %s", tn->id);
		for (j2 = 0; j2 < tn->childCount; j2++)
			if (!UiForm_IsContainer(g_d.doc.nodes[tn->children[j2]].type) && !msg[0]) {
				snprintf(msg, (size_t)cap, "标签页含非容器页: %s", g_d.doc.nodes[tn->children[j2]].name);
				break;
			}
	}
	ok = 1;
	goto done;
memfail:
	snprintf(msg, (size_t)cap, "校验失败: 内存不足");
done:
	HeapFree(GetProcessHeap(), 0, list);
	HeapFree(GetProcessHeap(), 0, ci); HeapFree(GetProcessHeap(), 0, hi);
	HeapFree(GetProcessHeap(), 0, cj); HeapFree(GetProcessHeap(), 0, hj);
	HeapFree(GetProcessHeap(), 0, sym); HeapFree(GetProcessHeap(), 0, sym2);
	HeapFree(GetProcessHeap(), 0, wc); HeapFree(GetProcessHeap(), 0, wh);
	return ok;
}

static float d_draw_constraints(UiContext *ui, UiRect panel, float y)
{
	UiTheme *t = &g_d.app->theme;
	UiFormNode *n = d_selnode();
	static const char *const wLabels[2] = { "固定", "填充" };
	static const char *const hLabels[2] = { "固定", "填充" };
	static const char *const aLabels[3] = { "起点", "居中", "末端" };
	static const char *const kLabels[4] = { "列", "行", "Grid", "自由" };
	int c;
	if (!n) return y;
	Gfx_Text(g_d.app->gfx, t->fLabel, "布局约束",
		Ui_Rect(panel.x + 4, y, 120, 18), t->text2, GFX_TEXT_VCENTER);
	y += 22;
	Gfx_Text(g_d.app->gfx, t->fSmall, "宽",
		Ui_Rect(panel.x + 4, y, 26, 26), t->text3, GFX_TEXT_VCENTER);
	UiButtonGroup_SetSelected(&g_d.constraintW, d_mode_index(n->wMode));
	c = UiButtonGroup_Draw(ui, &g_d.constraintW,
		Ui_Rect(panel.x + 32, y, panel.w - 36, 26), wLabels, NULL, NULL,
		UI_BTN_PRIMARY);
	if (c >= 0) {
		n->wMode = c ? UI_FN_SIZE_FILL : UI_FN_SIZE_FIXED;
		g_d.doc.dirty = 1;
		g_d.layoutReady = 0;
		d_undo_push();
		UiApp_Invalidate(g_d.app);
	}
	y += 30;
	Gfx_Text(g_d.app->gfx, t->fSmall, "高",
		Ui_Rect(panel.x + 4, y, 26, 26), t->text3, GFX_TEXT_VCENTER);
	UiButtonGroup_SetSelected(&g_d.constraintH, d_mode_index(n->hMode));
	c = UiButtonGroup_Draw(ui, &g_d.constraintH,
		Ui_Rect(panel.x + 32, y, panel.w - 36, 26), hLabels, NULL, NULL,
		UI_BTN_PRIMARY);
	if (c >= 0) {
		n->hMode = c ? UI_FN_SIZE_FILL : UI_FN_SIZE_FIXED;
		g_d.doc.dirty = 1;
		g_d.layoutReady = 0;
		d_undo_push();
		UiApp_Invalidate(g_d.app);
	}
	y += 30;
	Gfx_Text(g_d.app->gfx, t->fSmall, "对齐",
		Ui_Rect(panel.x + 4, y, 42, 26), t->text3, GFX_TEXT_VCENTER);
	UiButtonGroup_SetSelected(&g_d.constraintAlign, n->align);
	c = UiButtonGroup_Draw(ui, &g_d.constraintAlign,
		Ui_Rect(panel.x + 46, y, panel.w - 50, 26), aLabels, NULL,
		NULL, UI_BTN_PRIMARY);
	if (c >= 0) { n->align = c; g_d.doc.dirty = 1; g_d.layoutReady = 0; d_undo_push(); UiApp_Invalidate(g_d.app); }
	y += 30;
	if (UiForm_IsContainer(n->type)) {
		int kind = n->type == UI_FN_ABSOLUTE ? 3
			: (n->type == UI_FN_ROW ? 1 : (n->type == UI_FN_GRID ? 2 : 0));
		Gfx_Text(g_d.app->gfx, t->fSmall, "容器",
			Ui_Rect(panel.x + 4, y, 42, 26), t->text3, GFX_TEXT_VCENTER);
		UiButtonGroup_SetSelected(&g_d.constraintKind, kind);
		c = UiButtonGroup_Draw(ui, &g_d.constraintKind,
			Ui_Rect(panel.x + 46, y, panel.w - 50, 26), kLabels, NULL, NULL,
			UI_BTN_PRIMARY);
		if (c >= 0) {
			int types[4] = { UI_FN_COLUMN, UI_FN_ROW, UI_FN_GRID, UI_FN_ABSOLUTE };
			if (n->type != types[c]) {
				n->type = types[c];
				if (n->type == UI_FN_GRID) d_grid_defaults(n);
				g_d.doc.dirty = 1;
				g_d.layoutReady = 0;
				d_undo_push();
				UiApp_Invalidate(g_d.app);
			}
		}
		y += 32;
	}
	return y;
}

static void d_do_align(int action)
{
	int *list, n, i, j;
	float minX = 0, maxX = 0, minY = 0, maxY = 0;
	if (!g_d.layoutReady) d_layout_current();
	g_d.dragListN = 0;
	d_drag_begin(g_d.selNode);
	list = (int *)HeapAlloc(GetProcessHeap(), 0,
		(SIZE_T)(g_d.dragListN > 0 ? g_d.dragListN : 1) * sizeof(*list));
	if (!list) return;
	for (n = 0; n < g_d.dragListN; n++) list[n] = g_d.dragList[n].idx;
	if (n < 2) {
		HeapFree(GetProcessHeap(), 0, list);
		d_status("对齐需要至少两个自由布局组件");
		return;
	}
	minX = g_d.rects[list[0]].x;
	maxX = minX + g_d.rects[list[0]].w;
	minY = g_d.rects[list[0]].y;
	maxY = minY + g_d.rects[list[0]].h;
	for (i = 1; i < n; i++) {
		UiRect r = g_d.rects[list[i]];
		if (r.x < minX) minX = r.x;
		if (r.x + r.w > maxX) maxX = r.x + r.w;
		if (r.y < minY) minY = r.y;
		if (r.y + r.h > maxY) maxY = r.y + r.h;
	}
	if (action >= 6) {
		/* 分布: 首尾不动, 中间按中心等距. */
		if (n < 3) {
			HeapFree(GetProcessHeap(), 0, list);
			d_status("分布需要至少三个组件");
			return;
		}
		for (i = 1; i < n; i++) {
			int k = list[i];
			for (j = i; j > 0; j--) {
				UiRect a = g_d.rects[list[j - 1]], b = g_d.rects[list[j]];
				float av = action == 6 ? a.x : a.y;
				float bv = action == 6 ? b.x : b.y;
				if (av <= bv) break;
				list[j - 1] = list[j];
				list[j] = k;
			}
		}
		{
			UiRect fr = g_d.rects[list[0]], lr = g_d.rects[list[n - 1]];
			float c0 = action == 6 ? fr.x + fr.w * 0.5f : fr.y + fr.h * 0.5f;
			float c1 = action == 6 ? lr.x + lr.w * 0.5f : lr.y + lr.h * 0.5f;
			float step = (c1 - c0) / (float)(n - 1);
			for (i = 1; i < n - 1; i++) {
				int idx = list[i];
				UiFormNode *nd = &g_d.doc.nodes[idx];
				int parent = d_layout_parent(idx);
				UiRect pr = g_d.rects[parent];
				float inner = action == 6
					? pr.x + g_d.doc.nodes[parent].padding[0]
					: pr.y + g_d.doc.nodes[parent].padding[1];
				float c = c0 + step * (float)i;
				if (action == 6) nd->x = c - g_d.rects[idx].w * 0.5f - inner;
				else nd->y = c - g_d.rects[idx].h * 0.5f - inner;
			}
		}
	} else {
		for (i = 0; i < n; i++) {
			int idx = list[i];
			UiFormNode *nd = &g_d.doc.nodes[idx];
			int parent = d_layout_parent(idx);
			UiRect pr = g_d.rects[parent];
			float innerX = pr.x + g_d.doc.nodes[parent].padding[0];
			float innerY = pr.y + g_d.doc.nodes[parent].padding[1];
			UiRect r = g_d.rects[idx];
			if (action == 0) nd->x = minX - innerX;
			else if (action == 1) nd->x = (minX + maxX - r.w) * 0.5f - innerX;
			else if (action == 2) nd->x = maxX - r.w - innerX;
			else if (action == 3) nd->y = minY - innerY;
			else if (action == 4) nd->y = (minY + maxY - r.h) * 0.5f - innerY;
			else if (action == 5) nd->y = maxY - r.h - innerY;
		}
	}
	HeapFree(GetProcessHeap(), 0, list);
	g_d.doc.dirty = 1;
	g_d.layoutReady = 0;
	d_undo_push();
	d_status(action >= 6 ? "已分布组件" : "已对齐组件");
	UiApp_Invalidate(g_d.app);
}

void d_draw_props(void)
{
	UiTheme *t = &g_d.app->theme;
	UiContext *ui = &g_d.app->ui;
	Gfx *g = g_d.app->gfx;
	UiRect panel = Ui_Rect(g_d.app->w - g_d.rightW - 10,
		TOP_H + PALETTE_H + GAP, g_d.rightW,
		g_d.app->h - TOP_H - PALETTE_H - STATUS_H - GAP * 2);
	UiRect props = Ui_Rect(panel.x + 8, panel.y + 40, panel.w - 16, panel.h - 48);
	float y;
	int i;

	/* 属性行不再对应某个 Radio 时, 收起遗留的下拉弹层. */
	if (g_d.propRgReady && UiPopupManager_IsOpen(&g_d.pm, g_d.propRgSelect.id)) {
		UiFormNode *rn = d_selnode();
		if (g_d.propsTab != 0 || g_d.selKind != DSEL_NODE || !rn ||
		    rn->type != UI_FN_RADIO || g_d.selNode != g_d.propRgNode)
			UiPopupManager_Close(&g_d.pm, ui);
	}

	Ui_Panel(ui, panel);
	{
		UiRect tab1 = Ui_Rect(panel.x + 8, panel.y + 6, 90, 28);
		UiRect tab2 = Ui_Rect(panel.x + 104, panel.y + 6, 100, 28);
		UiWidgetState s1 = Ui_StateInstant(ui, Ui_Id("dsn.tabprop", 0, 0), tab1, 1);
		UiWidgetState s2 = Ui_StateInstant(ui, Ui_Id("dsn.tabcomp", 0, 0), tab2, 1);
		if (g_d.propsTab == 0) Gfx_FillRoundRect(g, tab1, 5, t->primary.soft);
		else if (s1.hovered) Gfx_FillRoundRect(g, tab1, 5, t->rowOn);
		if (g_d.propsTab == 1) Gfx_FillRoundRect(g, tab2, 5, t->primary.soft);
		else if (s2.hovered) Gfx_FillRoundRect(g, tab2, 5, t->rowOn);
		Gfx_Text(g, t->fSmall, "属性", tab1, t->text2, GFX_TEXT_CENTER | GFX_TEXT_VCENTER);
		Gfx_Text(g, t->fSmall, "组件表", tab2, t->text2, GFX_TEXT_CENTER | GFX_TEXT_VCENTER);
		if (ui->clicked == Ui_Id("dsn.tabprop", 0, 0)) { d_after_edit(); g_d.propsTab = 0; }
		if (ui->clicked == Ui_Id("dsn.tabcomp", 0, 0)) { d_after_edit(); g_d.propsTab = 1; }
	}
	if (g_d.propsTab == 1) {
		int root = d_view_root();
		int *list, count = 0;
		y = props.y - (float)g_d.propScroll;
		if (root < 0) {
			Gfx_Text(g, t->fSmall, "当前视图没有组件", props, t->text4,
				GFX_TEXT_CENTER | GFX_TEXT_VCENTER);
			return;
		}
		list = (int *)HeapAlloc(GetProcessHeap(), 0,
			(SIZE_T)g_d.doc.nodeCount * sizeof(*list));
		if (!list) return;
		d_collect_nodes(&g_d.doc, root, list, g_d.doc.nodeCount, &count);
		Gfx_PushClip(g, props);
		for (i = 0; i < count && y + 22 < props.y + props.h; i++) {
			int ni = list[i];
			UiFormNode *nd = &g_d.doc.nodes[ni];
			UiRect rc;
			UiWidgetState st;
			char b[160];
			rc = Ui_Rect(props.x, y, props.w, 22);
			st = Ui_StateInstant(ui, Ui_IdIndex("dsn.comp", ni, 0, 0), rc, 1);
			if (d_sel_has(ni))
				Gfx_FillRoundRect(g, rc, 4, t->primary.soft);
			else if (st.hovered) Gfx_FillRoundRect(g, rc, 4, t->rowOn);
			snprintf(b, sizeof(b), "%-10.10s  %s", nd->id, UiForm_TypeName(nd->type));
			Gfx_Text(g, t->fSmall, b, Ui_Rect(rc.x + 6, rc.y, rc.w - 8, rc.h),
				t->text2, GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
			if (ui->clicked == Ui_IdIndex("dsn.comp", ni, 0, 0)) {
				if (GetKeyState(VK_CONTROL) & 0x8000) d_sel_toggle(ni);
				else d_sel_single(ni);
				UiApp_Invalidate(g_d.app);
			}
			y += 22;
		}
		Gfx_PopClip(g);
		HeapFree(GetProcessHeap(), 0, list);
		g_d.propContentH = (int)(y - (props.y - (float)g_d.propScroll));
		if (g_d.propContentH <= (int)props.h) g_d.propScroll = 0;
		return;
	}

	float multiHead = 0.0f;
	if (g_d.propsTab == 0 && g_d.selSetN > 1) {
		static const char *const aLabels[6] = { "左", "水平", "右", "上", "垂直", "下" };
		static const char *const dLabels[2] = { "横向分布", "纵向分布" };
		char b[64];
		int c;
		snprintf(b, sizeof(b), "已选 %d 个组件", g_d.selSetN);
		Gfx_Text(g, t->fLabel, b,
			Ui_Rect(props.x, props.y, props.w, 22), t->text2,
			GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		UiButtonGroup_SetSelected(&g_d.multiAlign, -1);
		c = UiButtonGroup_Draw(ui, &g_d.multiAlign,
			Ui_Rect(props.x, props.y + 26, props.w, 26), aLabels,
			NULL, NULL, UI_BTN_PRIMARY);
		if (c >= 0) d_do_align(c);
		UiButtonGroup_SetSelected(&g_d.multiDist, -1);
		c = UiButtonGroup_Draw(ui, &g_d.multiDist,
			Ui_Rect(props.x, props.y + 58, props.w, 26), dLabels,
			NULL, NULL, UI_BTN_PRIMARY);
		if (c >= 0) d_do_align(6 + c);
		Gfx_Text(g, t->fMini, "对齐/分布作用于自由布局子项",
			Ui_Rect(props.x, props.y + 90, props.w, 16), t->text4,
			GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		multiHead = 110.0f;
	}

	d_build_props();
	if (g_d.editActive && !g_d.editMultiline && !g_d.editInline)
		UiInput_BeginFrame(&g_d.propForm);
	Gfx_PushClip(g, Ui_Rect(props.x, props.y + multiHead,
		props.w, props.h - multiHead));
	y = props.y + multiHead - (float)g_d.propScroll;
	if (g_d.selKind == DSEL_NODE && d_selnode() && g_d.selSetN <= 1)
		y = d_draw_constraints(ui, props, y);
	{
		int lastSec = -1;
		for (i = 0; i < g_d.propN; i++) {
			DProp *p = &g_d.props[i];
			UiRect rr = Ui_Rect(props.x, y, props.w, PROP_ROW_H);
			UiRect vr = Ui_Rect(props.x + 128, y + 2, props.w - 132, PROP_ROW_H - 4);
			UiWidgetState st;
			UiId rid = Ui_IdIndex("dsn.proprow", p->key, 0, 0);
			if (p->sec != lastSec) {
				UiRect hr = Ui_Rect(props.x, y, props.w, PROP_SEC_H);
				UiId hid = Ui_IdIndex("dsn.propsec", p->sec, 0, 0);
				UiWidgetState hs = Ui_StateInstant(ui, hid, hr, 1);
				lastSec = p->sec;
				g_d.propRowRc[i] = Ui_Rect(0, 0, 0, 0);
				if (hs.hovered) Gfx_FillRoundRect(g, hr, 4.0f, t->rowOn);
				if (g_d.secCollapsed[p->sec])
					Gfx_FillTriangle(g, hr.x + 8, hr.y + 8, hr.x + 8, hr.y + 16,
						hr.x + 14, hr.y + 12, t->text3);
				else
					Gfx_FillTriangle(g, hr.x + 7, hr.y + 10, hr.x + 15, hr.y + 10,
						hr.x + 11, hr.y + 16, t->text3);
				Gfx_Text(g, t->fSmall, d_sec_title(p->sec),
					Ui_Rect(hr.x + 22, hr.y, hr.w - 26, hr.h), t->text2,
					GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
				if (ui->clicked == hid &&
				    (multiHead == 0.0f || hr.y >= props.y + multiHead)) {
					d_after_edit();
					g_d.secCollapsed[p->sec] = !g_d.secCollapsed[p->sec];
					UiApp_Invalidate(g_d.app);
				}
				y += PROP_SEC_H;
				rr = Ui_Rect(props.x, y, props.w, PROP_ROW_H);
				vr = Ui_Rect(props.x + 128, y + 2, props.w - 132, PROP_ROW_H - 4);
			}
			float rowH = g_d.editActive && g_d.editMultiline &&
				g_d.editKey == p->key ? 120.0f : PROP_ROW_H;
			rr.h = rowH;
			vr.h = rowH - 4.0f;
			g_d.propRowRc[i] = rr;
			if (multiHead > 0.0f && rr.y + rowH <= props.y + multiHead) {
				g_d.propRowRc[i] = Ui_Rect(0, 0, 0, 0);
				y += rowH;
				continue;
			}
			if (y > props.y + props.h) break;
			if (g_d.secCollapsed[p->sec]) {
				g_d.propRowRc[i] = Ui_Rect(0, 0, 0, 0);
				continue;
			}
			st = Ui_StateInstant(ui, rid, rr, 1);
			if (st.hovered) Gfx_FillRoundRect(g, rr, 4.0f, t->rowOn);
			Gfx_Text(g, t->fSmall, p->label,
				Ui_Rect(rr.x + 4, rr.y, 120, rr.h), t->text3,
				GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
			if (p->kind == DPK_COLOR) {
				UiFormNode *cn = d_selnode();
				int isBg = p->key == DK_N_BGCOLOR;
				UiColorSelect *cs = isBg ? &g_d.propColorBg : &g_d.propColor;
				int *syncNode = isBg ? &g_d.propColorBgNode : &g_d.propColorNode;
				unsigned cur = cn ? (isBg ? cn->bgColor : cn->color) : 0;
				if (cn && g_d.propColorReady && g_d.propColorBgReady) {
					/* Draw 会把 changed 清零; 先留存拖动/输入产生的变化.
					 * committed 由应用读取后清 0, 覆盖松手/关闭提交. */
					int wasChanged = cs->changed;
					int drew = 0;
					if (*syncNode != g_d.selNode) {
						UiColorSelect_SetColor(cs, cur);
						*syncNode = g_d.selNode;
					}
					drew = UiColorSelect_Draw(cs, &g_d.pm, ui, vr, cn->enabled);
					if (drew || wasChanged || cs->committed) {
						unsigned c = UiColorSelect_GetColor(cs);
						int si, changed = 0;
						int cnt = g_d.selSetN > 1 ? g_d.selSetN : 1;
						for (si = 0; si < cnt; si++) {
							UiFormNode *sn = cnt > 1
								? &g_d.doc.nodes[g_d.selSet[si]] : cn;
							unsigned old = isBg ? sn->bgColor : sn->color;
							if (c != old) {
								if (isBg) sn->bgColor = c;
								else sn->color = c;
								changed = 1;
							}
						}
						if (changed) {
							g_d.doc.dirty = 1;
							UiApp_Invalidate(g_d.app);
						}
					}
				}
				y += PROP_ROW_H;
				continue;
			}
			if (p->key == DK_N_RADIOGROUP) {
				UiFormNode *rn = d_selnode();
				if (rn && rn->type == UI_FN_RADIO && g_d.propRgReady) {
					int ei = d_rg_combo_index(rn->owner,
						d_node_group_index(g_d.selNode));
					g_d.propRgNode = g_d.selNode;
					UiSelect_SetSelected(&g_d.propRgSelect, ei);
					Ui_Select(&g_d.propRgSelect, &g_d.pm, ui, vr,
						"未分组", 1);
				}
				y += PROP_ROW_H;
				continue;
			}
			if (!(g_d.editActive && g_d.editKey == p->key)) {
				int eventRow = p->kind == DPK_TEXT &&
					(p->key == DK_N_CLICK || p->key == DK_N_CHANGE ||
					 p->key == DK_RG_CHANGE);
				Gfx_FillRoundRect(g, vr, 4.0f, t->inputBg);
				Gfx_StrokeRoundRect(g, vr, 4.0f, t->inputBorder, 1.0f);
				Gfx_Text(g, t->fSmall, p->value,
					Ui_Rect(vr.x + 6, vr.y, vr.w - (eventRow ? 34.0f : 12.0f), vr.h),
					t->text, GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
				if (eventRow) {
					UiRect jr = Ui_Rect(vr.x + vr.w - 24, vr.y + 2, 20, vr.h - 4);
					UiId jid = Ui_IdIndex("dsn.propjump", p->key, 0, 0);
					UiWidgetState js = Ui_StateInstant(ui, jid, jr, 1);
					if (js.hovered) Gfx_FillRoundRect(g, jr, 3.0f, t->rowOn);
					Gfx_Text(g, t->fSmall, "→", jr, t->text3,
						GFX_TEXT_CENTER | GFX_TEXT_VCENTER);
					if (ui->clicked == jid) d_code_jump_action(p->value, p->key);
				}
			}
			if (ui->clicked == rid && !(g_d.editActive && g_d.editKey == p->key) &&
			    (multiHead == 0.0f || rr.y + rowH * 0.5f >= props.y + multiHead))
				d_prop_start_edit(i);
			y += rowH;
		}
	}
	if (g_d.editActive && !g_d.editInline) {
		for (i = 0; i < g_d.propN; i++) {
			if (g_d.props[i].key == g_d.editKey) {
				UiRect vr = Ui_Rect(props.x + 128, g_d.propRowRc[i].y + 2,
					props.w - 132, g_d.editMultiline ? 116.0f : PROP_ROW_H - 4.0f);
				if (g_d.editMultiline)
					Ui_TextArea(&g_d.propOptionsForm, ui, vr, 1);
				else {
					UiInput_SetRect(&g_d.propForm, 0, vr);
					UiInput_Draw(&g_d.propForm, 0);
				}
				break;
			}
		}
		d_prop_apply_edit();
	}
	Gfx_PopClip(g);
	g_d.propContentH = (int)(y - (props.y + multiHead - (float)g_d.propScroll));
	if (g_d.propContentH > (int)(props.h - multiHead)) {
		int max = g_d.propContentH - (int)(props.h - multiHead);
		if (g_d.propScroll > max) g_d.propScroll = max;
	} else {
		g_d.propScroll = 0;
	}
}

void d_draw_status(void)
{
	UiTheme *t = &g_d.app->theme;
	Gfx *g = g_d.app->gfx;
	UiRect bar = Ui_Rect(0, g_d.app->h - STATUS_H, g_d.app->w, STATUS_H);
	char b[520];
	snprintf(b, sizeof(b), "%s%s  ·  Ctrl+滚轮缩放 %d%%  ·  空格+拖动平移  ·  Ctrl+G 生成",
		g_d.status[0] ? g_d.status : "就绪",
		g_d.preview ? "  [预览]" : "", (int)(g_d.zoom * 100.0f + 0.5f));
	Gfx_FillRoundRectCorners(g, bar,
		Gfx_Corners(0, 0, t->windowRadius, t->windowRadius), t->frame);
	Gfx_Line(g, 0, bar.y, g_d.app->w, bar.y, t->border, 1.0f);
	Gfx_Text(g, t->fSmall, b,
		Ui_Rect(12, bar.y, g_d.app->w - 24, bar.h), t->text3,
		GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
}

void d_draw_gen_preview(void)
{
	UiTheme *t = &g_d.app->theme;
	Gfx *g = g_d.app->gfx;
	UiContext *ui = &g_d.app->ui;
	UiRect card;
	float w = 560.0f, h, y;
	int i, rows;
	char b[320];
	if (!g_d.genPreview) return;
	rows = g_d.genFileN < 10 ? g_d.genFileN : 10;
	h = 108.0f + (float)rows * 24.0f + 58.0f;
	card = Ui_Rect((g_d.app->w - w) * 0.5f, (g_d.app->h - h) * 0.5f, w, h);
	Gfx_FillRect(g, Ui_Rect(0, 0, g_d.app->w, g_d.app->h), 0x66000000);
	Gfx_FillRoundRect(g, card, 10.0f, t->card);
	Gfx_StrokeRoundRect(g, card, 10.0f, t->border, 1.0f);
	Gfx_Text(g, t->fBig, "生成预览",
		Ui_Rect(card.x + 20, card.y + 14, card.w - 40, 30), t->text,
		GFX_TEXT_VCENTER);
	Gfx_Text(g, t->fSmall, g_d.status,
		Ui_Rect(card.x + 20, card.y + 46, card.w - 40, 20), t->text3,
		GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
	y = card.y + 76;
	for (i = 0; i < rows; i++) {
		UiDesignGenFile *f = &g_d.genFiles[i];
		const char *st;
		GfxColor sc;
		if (f->status == 0) { st = "新增"; sc = t->green; }
		else if (f->status == 1) { st = "更新"; sc = t->orange; }
		else { st = "未变"; sc = t->text4; }
		Gfx_Text(g, t->fSmall, f->name,
			Ui_Rect(card.x + 20, y, card.w - 200, 22), t->text,
			GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		if (f->status == 0)
			snprintf(b, sizeof(b), "%s  %d 行", st, f->newLines);
		else if (f->status == 1)
			snprintf(b, sizeof(b), "%s  +%d -%d 行", st, f->added, f->removed);
		else
			snprintf(b, sizeof(b), "%s  %d 行", st, f->newLines);
		Gfx_Text(g, t->fSmall, b,
			Ui_Rect(card.x + card.w - 176, y, 156, 22), sc,
			GFX_TEXT_VCENTER | GFX_TEXT_RIGHT);
		y += 24.0f;
	}
	if (g_d.genFileN > rows) {
		snprintf(b, sizeof(b), "… 另有 %d 个文件", g_d.genFileN - rows);
		Gfx_Text(g, t->fSmall, b,
			Ui_Rect(card.x + 20, y, card.w - 40, 20), t->text4,
			GFX_TEXT_VCENTER);
	}
	{
		UiRect rc = Ui_Rect(card.x + card.w - 196, card.y + card.h - 46, 88, 32);
		UiRect rb = Ui_Rect(card.x + card.w - 100, card.y + card.h - 46, 84, 32);
		if (Ui_Button(ui, Ui_Id("dsn.gen.cancel", 0, 0), rc, "取消",
			UI_BTYPE_DEFAULT, 1)) {
			g_d.genPreview = 0;
			UiApp_Invalidate(g_d.app);
		}
		if (Ui_Button(ui, Ui_Id("dsn.gen.ok", 0, 0), rb, "生成",
			UI_BTYPE_PRIMARY, 1))
			d_generate_commit();
	}
}

