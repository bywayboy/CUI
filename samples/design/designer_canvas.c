/*
 * designer_canvas.c - 画布/工具栏/导航/顶栏/整体绘制
 */
#include "design/designer_internal.h"

/* ── 画布/面板 ──────────────────────────────────────────────────────── */

static UiRect d_work_area(void)
{
	return Ui_Rect(g_d.leftW + GAP * 2.0f, TOP_H + PALETTE_H + GAP,
		g_d.app->w - g_d.leftW - g_d.rightW - GAP * 4.0f,
		g_d.app->h - TOP_H - PALETTE_H - STATUS_H - GAP * 2.0f);
}

/* 输出面板高度: 窗口变矮时最多占工作区 2/3, 保证上方编辑区/画布仍可见. */
static float d_output_panel_h(UiRect work)
{
	float h = g_d.codeH;
	float max = work.h * 0.66f;
	if (h > max) h = max;
	if (h < 0.0f) h = 0.0f;
	return h;
}

UiRect d_canvas_area(void)
{
	UiRect a = d_work_area();
	if (d_output_visible()) a.h -= d_output_panel_h(a) + GAP;
	return a;
}

/* 中央编辑区: 打开代码文件时占据整个工作区 (扣除底部输出栏). */
UiRect d_code_area(void)
{
	UiRect a = d_work_area();
	if (!d_code_visible()) return Ui_Rect(0, 0, 0, 0);
	if (d_output_visible()) a.h -= d_output_panel_h(a) + GAP;
	return a;
}

UiRect d_output_area(void)
{
	UiRect a = d_work_area();
	float h;
	if (!d_output_visible()) return Ui_Rect(0, 0, 0, 0);
	h = d_output_panel_h(a);
	a.y = a.y + a.h - h;
	a.h = h;
	return a;
}

static void d_draw_grid_cells(const UiFormNode *n, UiRect inner, GfxColor c)
{
	Gfx *g = g_d.app->gfx;
	float *xs = NULL, *ws = NULL;
	int cols = n->gridCols > d_track_count(n->gridColTracks)
		? n->gridCols : d_track_count(n->gridColTracks);
	int rows, i;
	if (cols > 0) {
		xs = (float *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)cols * sizeof(*xs));
		ws = (float *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)cols * sizeof(*ws));
		if (!xs || !ws) {
			HeapFree(GetProcessHeap(), 0, xs);
			HeapFree(GetProcessHeap(), 0, ws);
			return;
		}
		cols = UiForm_GridColumns(&g_d.doc, n, inner, xs, ws, cols);
	}
	if (cols < 1) cols = 1;
	rows = n->gridRows > 0 ? n->gridRows
		: (d_layout_item_count((int)(n - g_d.doc.nodes)) + cols - 1) / cols;
	if (rows < 1) rows = 1;
	{
		float rh = (inner.h - n->gridRowGap * (rows - 1)) / rows;
		for (i = 1; i < cols; i++)
			Gfx_Line(g, xs[i] - n->gridColGap * 0.5f, inner.y,
				xs[i] - n->gridColGap * 0.5f, inner.y + inner.h, c, 1.0f);
		for (i = 1; i < rows; i++)
			Gfx_Line(g, inner.x, inner.y + i * (rh + n->gridRowGap),
				inner.x + inner.w, inner.y + i * (rh + n->gridRowGap), c, 1.0f);
	}
	HeapFree(GetProcessHeap(), 0, xs);
	HeapFree(GetProcessHeap(), 0, ws);
}

static void d_draw_layout_guides(void)
{
	UiTheme *t = &g_d.app->theme;
	Gfx *g = g_d.app->gfx;
	UiFormNode *n = d_selnode();
	UiRect nr, inner;
	char b[160];
	int layoutParent;
	if (!n || !g_d.layoutReady) return;
	nr = g_d.rects[g_d.selNode];
	layoutParent = d_layout_parent(g_d.selNode);
	if (layoutParent >= 0 &&
	    UiForm_IsLayoutContainer(g_d.doc.nodes[layoutParent].type)) {
		UiFormNode *p = &g_d.doc.nodes[layoutParent];
		UiRect pr = g_d.rects[layoutParent];
		UiRect pi;
		d_inset(pr, p->padding, &pi);
		Gfx_StrokeRoundRectCornersDashed(g, pi, Gfx_Corners(0, 0, 0, 0),
			Ui_ColorAlpha(t->primary.base, 170), 1.0f);
		{
			int i, count = d_layout_item_count(layoutParent);
			for (i = 0; i < count; i++) {
				UiRect cr = g_d.rects[d_layout_item_at(layoutParent, i)];
				if (p->type == UI_FN_COLUMN || p->type == UI_FN_ROW) {
					if (p->type == UI_FN_COLUMN)
						Gfx_FillRect(g, Ui_Rect(pi.x, cr.y + cr.h,
							pi.w, p->gap), Ui_ColorAlpha(t->primary.base, 14));
					else
						Gfx_FillRect(g, Ui_Rect(cr.x + cr.w, pi.y,
							p->gap, pi.h), Ui_ColorAlpha(t->primary.base, 14));
				}
			}
			if (p->type == UI_FN_GRID)
				d_draw_grid_cells(p, pi, Ui_ColorAlpha(t->primary.base, 35));
		}
	}
	if (UiForm_IsLayoutContainer(n->type)) {
		d_inset(nr, n->padding, &inner);
		Gfx_StrokeRoundRectCornersDashed(g, inner, Gfx_Corners(0, 0, 0, 0),
			Ui_ColorAlpha(t->primary.base, 200), 1.0f);
		if (n->type == UI_FN_GRID) {
			int cols = n->gridCols > 0 ? n->gridCols : 1;
			int rows = n->gridRows > 0 ? n->gridRows
				: (d_layout_item_count(g_d.selNode) + cols - 1) / cols;
			if (rows < 1) rows = 1;
			snprintf(b, sizeof(b), "Grid %d×%d · gap %d/%d · W:%s H:%s",
				cols, rows, (int)n->gridColGap, (int)n->gridRowGap,
				d_size_mode(n->wMode), d_size_mode(n->hMode));
		} else {
			snprintf(b, sizeof(b), "%s · gap %d · W:%s H:%s",
				UiForm_TypeName(n->type), (int)n->gap,
				d_size_mode(n->wMode), d_size_mode(n->hMode));
		}
		Gfx_Text(g, t->fMini, b, Ui_Rect(nr.x + 4, nr.y + 2, nr.w - 8, 16),
			t->primary.base, GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		if (n->type == UI_FN_GRID)
			d_draw_grid_cells(n, inner, Ui_ColorAlpha(t->primary.base, 45));
	}
}

int d_to_design(float sx, float sy, float *x, float *y)
{
	float dx, dy;
	if (d_code_visible() || g_d.zoom <= 0.01f) return 0;
	dx = (sx - g_d.viewTx) / g_d.zoom;
	dy = (sy - g_d.viewTy) / g_d.zoom;
	if (dx < 0 || dy < 0 || dx > g_d.winRc.w || dy > g_d.winRc.h) return 0;
	*x = dx;
	*y = dy;
	return 1;
}

int d_in_canvas(float x, float y)
{
	UiRect c;
	if (d_code_visible()) return 0;  /* 编辑区盖住画布 */
	c = d_canvas_area();
	return x >= c.x && y >= c.y + 34.0f &&
		x <= c.x + c.w && y <= c.y + c.h;
}

static void d_draw_canvas(void)
{
	UiTheme *t = &g_d.app->theme;
	UiContext *ui = &g_d.app->ui;
	Gfx *g = g_d.app->gfx;
	UiRect area = d_canvas_area();
	UiRect tabs = Ui_Rect(area.x, area.y, area.w, 30.0f);
	UiRect body = Ui_Rect(area.x, area.y + 34.0f, area.w, area.h - 34.0f);
	float x = 14.0f;
	int i;

	Ui_Panel(ui, area);
	for (i = 0; i < g_d.doc.viewCount; i++) {
		UiFormView *v = &g_d.doc.views[i];
		float bw = 110.0f;
		UiRect rc = Ui_Rect(tabs.x + x, tabs.y + 2.0f, bw, 26.0f);
		UiWidgetState st;
		UiId id = Ui_IdIndex("dsn.viewtab", i, 0, 0);
		if (rc.x + bw > tabs.x + tabs.w) break;
		st = Ui_StateInstant(ui, id, rc, 1);
		if (i == g_d.selView) Gfx_FillRoundRect(g, rc, 5.0f, t->primary.soft);
		else if (st.hovered) Gfx_FillRoundRect(g, rc, 5.0f, t->rowOn);
		Gfx_Text(g, t->fSmall, v->name, rc,
			i == g_d.selView ? t->primary.base : t->text2,
			GFX_TEXT_CENTER | GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		if (ui->clicked == id) {
			d_select_view(i);
			UiApp_Invalidate(g_d.app);
		}
		x += bw + 6.0f;
	}

	if (g_d.selView < 0 || g_d.selView >= g_d.doc.viewCount) {
		Gfx_Text(g, t->fBody, "新建或打开一个 .cui 工程", body, t->text3,
			GFX_TEXT_CENTER | GFX_TEXT_VCENTER);
		return;
	}
	if (g_d.preview && (g_d.selWin < 0 || g_d.selWin >= g_d.doc.hostCount)) {
		Gfx_Text(g, t->fBody, "预览需要一个宿主", body, t->text3,
			GFX_TEXT_CENTER | GFX_TEXT_VCENTER);
		return;
	}
	{
		UiFormHost *w = (g_d.selWin >= 0 && g_d.selWin < g_d.doc.hostCount)
			? &g_d.doc.hosts[g_d.selWin] : NULL;
		UiFormView *vw = g_d.selView >= 0 && g_d.selView < g_d.doc.viewCount
			? &g_d.doc.views[g_d.selView] : NULL;
		float dw = vw ? vw->w : 800.0f;
		float dh = vw ? vw->h : 540.0f;
		UiRect win;
		d_autosize_window(w);
		if (g_d.preview && g_d.instReady && w) {
			/* 预览不做缩放: 运行时控件命中仍使用屏幕坐标 */
			win.w = w->kind == UI_FH_PANEL ? dw : w->w;
			win.h = w->kind == UI_FH_PANEL ? dh : w->h;
			win.x = body.x + (body.w - win.w) * 0.5f;
			win.y = body.y + 10.0f;
			g_d.winScreen = win;
			Gfx_PushClip(g, body);
			if (w->kind == UI_FH_DIALOG) {
				UiRect card;
				if (UiDesign_DialogIsOpen(&g_d.inst)) {
					/* 真实 UiDialog 会在整窗遮罩上绘制, 画布不再放占位卡. */
				} else {
					Gfx_FillRect(g, body, Ui_ColorAlpha(0xFF000000, 90));
					card = Ui_Rect(body.x + (body.w - 360.0f) * 0.5f,
						body.y + (body.h - 150.0f) * 0.5f, 360.0f, 150.0f);
					Gfx_FillRoundRect(g, card, 12.0f, t->card);
					Gfx_StrokeRoundRect(g, card, 12.0f, t->border, 1.0f);
					Gfx_Text(g, t->fTitle, "虚拟 Dialog 预览",
						Ui_Rect(card.x + 18, card.y + 14, card.w - 36, 28),
						t->text, GFX_TEXT_VCENTER);
					Gfx_Text(g, t->fSmall,
						"使用真实 UiDialog 覆盖层显示，不创建独立窗口",
						Ui_Rect(card.x + 18, card.y + 48, card.w - 36, 20),
						t->text3, GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
					if (Ui_Button(&g_d.app->ui,
					    Ui_Id("dsn.preview.reopen", 0, 0),
					    Ui_Rect(card.x + 18, card.y + 76, 120, 30),
					    "重新打开", UI_BTYPE_PRIMARY, 1)) {
						UiDesign_DialogOpen(&g_d.inst,
							Ui_Id("dsn.preview.owner", 0, 0));
						g_d.previewDialogTried = 1;
					}
				}
			} else {
				UiDesign_DrawWindow(&g_d.inst, win);
			}
			Gfx_PopClip(g);
		} else {
			UiRect base = Ui_Rect(0, 0, dw, dh);
			g_d.winRc = base;
			g_d.viewTx = body.x + (body.w - dw * g_d.zoom) * 0.5f + g_d.panX;
			g_d.viewTy = body.y + 10.0f + g_d.panY;
			g_d.winScreen = Ui_Rect(g_d.viewTx, g_d.viewTy,
				dw * g_d.zoom, dh * g_d.zoom);
			d_layout_current();
			Gfx_PushClip(g, body);
			Gfx_PushScaleTranslate(g, g_d.zoom, g_d.viewTx, g_d.viewTy);
			Gfx_FillRoundRect(g, Ui_Rect(-5, -5, dw + 10, dh + 10),
				10.0f, Ui_ColorAlpha(0xFF000000, 24));
			Gfx_FillRoundRect(g, base, 0.0f, t->page);
			Gfx_StrokeRoundRect(g, base, 0.0f, t->border, 1.0f);
			if (d_view_root() >= 0) {
				d_draw_static_node(d_view_root());
				{
					int si;
					for (si = 0; si < g_d.selSetN; si++) {
						int ni = g_d.selSet[si];
						if (ni == g_d.selNode || ni < 0 || ni >= g_d.doc.nodeCount) continue;
						if (g_d.doc.nodes[ni].owner != g_d.selView) continue;
						Gfx_StrokeRoundRect(g, g_d.rects[ni], 1.0f,
							Ui_ColorAlpha(t->primary.base, 190), 1.5f);
					}
				}
				if (g_d.selKind == DSEL_RADIOGROUP) {
					UiFormRadioGroup *rg = d_selrg();
					UiRect ur;
					if (rg && rg->owner == g_d.selView &&
					    d_rg_union_rect(g_d.selRadioGroup, &ur)) {
						UiRect gr = Ui_Rect(ur.x - 3, ur.y - 3, ur.w + 6, ur.h + 6);
						Gfx_StrokeRoundRectCornersDashed(g, gr, Gfx_Corners(4, 4, 4, 4),
							Ui_ColorAlpha(t->primary.base, 220), 1.5f);
					}
				}
				if (g_d.selKind == DSEL_NODE && g_d.selNode >= 0 &&
				    g_d.doc.nodes[g_d.selNode].owner == g_d.selView) {
					d_draw_layout_guides();
					d_draw_handles(g_d.selNode);
				}
				if (g_d.dragging && g_d.snapX)
					Gfx_Line(g, g_d.snapLineX, 0, g_d.snapLineX,
						w->h, Ui_ColorAlpha(t->primary.base, 150), 1.0f);
				if (g_d.dragging && g_d.snapY)
					Gfx_Line(g, 0, g_d.snapLineY, w->w,
						g_d.snapLineY, Ui_ColorAlpha(t->primary.base, 150), 1.0f);
				if (g_d.marquee) {
					UiRect mr = Ui_Rect(
						g_d.marqueeX0 < g_d.marqueeX1 ? g_d.marqueeX0 : g_d.marqueeX1,
						g_d.marqueeY0 < g_d.marqueeY1 ? g_d.marqueeY0 : g_d.marqueeY1,
						fabsf_local(g_d.marqueeX1 - g_d.marqueeX0),
						fabsf_local(g_d.marqueeY1 - g_d.marqueeY0));
					Gfx_FillRect(g, mr, Ui_ColorAlpha(t->primary.base, 24));
					Gfx_StrokeRoundRectCornersDashed(g, mr, Gfx_Corners(0, 0, 0, 0),
						t->primary.base, 1.0f);
				}
			}
			Gfx_PopTransform(g);
			Gfx_PopClip(g);
		}
	}
}

static UiIcon d_icon(UiApp *app, uint32_t cp)
{
	UiIcon ic;
	ZeroMemory(&ic, sizeof(ic));
	if (app && app->theme.fIcon) return UiIcon_Glyph(app->theme.fIcon, cp);
	return ic;
}

enum {
	DTB_LAYOUT = 0,
	DTB_COMPONENT,
	DTB_DELETE,
	DTB_DUPLICATE,
	DTB_MOVE_UP,
	DTB_MOVE_DOWN,
	DTB_PREVIEW,
	DTB_RADIOGROUP
};

#define D_TOOL_LAYOUT_N 7
#define D_TOOL_COMP_N   26
#define D_TOOL_ACTION_N 5
#define D_TOOL_LEFT_N   (D_TOOL_LAYOUT_N + D_TOOL_COMP_N)

/* 单选组不是节点类型, 用超出 UI_FN_* 范围的插入工具值表示. */

const DToolItem kToolbarItems[] = {
	{ "选择", DTB_LAYOUT, -1, 0xE8B0u },
	{ "自由布局", DTB_LAYOUT, UI_FN_ABSOLUTE, 0xE8B4u },
	{ "列布局", DTB_LAYOUT, UI_FN_COLUMN, 0xE784u },
	{ "行布局", DTB_LAYOUT, UI_FN_ROW, 0xE76Fu },
	{ "Grid 布局", DTB_LAYOUT, UI_FN_GRID, 0xF0E2u },
	{ "面板布局", DTB_LAYOUT, UI_FN_PANEL, 0xE8A5u },
	{ "滚动容器", DTB_LAYOUT, UI_FN_SCROLL, 0xEC8Fu },
	{ "标签", DTB_COMPONENT, UI_FN_LABEL, 0xE8D2u },
	{ "按钮", DTB_COMPONENT, UI_FN_BUTTON, 0xEECAu },
	{ "输入框", DTB_COMPONENT, UI_FN_INPUT, 0xE961u },
	{ "复选框", DTB_COMPONENT, UI_FN_CHECKBOX, 0xE73Au },
	{ "开关", DTB_COMPONENT, UI_FN_SWITCH, 0xE8ABu },
	{ "滑块", DTB_COMPONENT, UI_FN_SLIDER, 0xEC13u },
	{ "进度条", DTB_COMPONENT, UI_FN_PROGRESS, 0xF16Au },
	{ "下拉框", DTB_COMPONENT, UI_FN_SELECT, 0xE70Du },
	{ "单选组", DTB_RADIOGROUP, 0, 0x0000u },
	{ "单选项", DTB_COMPONENT, UI_FN_RADIO, 0x0000u },
	{ "图片", DTB_COMPONENT, UI_FN_IMAGE, 0xE8B9u },
	{ "分隔线", DTB_COMPONENT, UI_FN_SEPARATOR, 0xEF3Du },
	{ "Tabs", DTB_COMPONENT, UI_FN_TABS, 0x0000u },
	{ "多行输入", DTB_COMPONENT, UI_FN_TEXTAREA, 0xF465u },
	{ "日期", DTB_COMPONENT, UI_FN_DATEPICKER, 0xE787u },
	{ "颜色选择", DTB_COMPONENT, UI_FN_COLORSEL, 0xE790u },
	{ "二维码", DTB_COMPONENT, UI_FN_QRCODE, 0xED14u },
	{ "圆环进度", DTB_COMPONENT, UI_FN_RINGPROGRESS, 0xEA3Au },
	{ "菜单按钮", DTB_COMPONENT, UI_FN_MENU, 0xE700u },
	{ "导航条", DTB_COMPONENT, UI_FN_NAVBAR, 0xE8FDu },
	{ "按钮组", DTB_COMPONENT, UI_FN_BUTTONGROUP, 0xECA5u },
	{ "分页", DTB_COMPONENT, UI_FN_PAGINATION, 0xE761u },
	{ "加载遮罩", DTB_COMPONENT, UI_FN_LOADING, 0xE72Cu },
	{ "代码编辑", DTB_COMPONENT, UI_FN_CODEEDIT, 0xE943u },
	{ "Markdown", DTB_COMPONENT, UI_FN_MARKDOWN, 0xF000u },
	{ "WebView", DTB_COMPONENT, UI_FN_WEBVIEW, 0xE774u },
	{ "删除", DTB_DELETE, 0, 0xE74Du },
	{ "复制", DTB_DUPLICATE, 0, 0xE8C8u },
	{ "上移", DTB_MOVE_UP, 0, 0xE74Au },
	{ "下移", DTB_MOVE_DOWN, 0, 0xE74Bu },
	{ "预览", DTB_PREVIEW, 0, 0xE768u }
};


static int d_toolbar_item_enabled(const DToolItem *it)
{
	UiFormNode *n;
	if (!it) return 0;
	if (it->kind == DTB_RADIOGROUP) {
		int parent = d_container_parent();
		if (parent < 0) return 0;
		return UiForm_CanParent(g_d.doc.nodes[parent].type, UI_FN_RADIO);
	}
	if (it->kind == DTB_COMPONENT && it->value == UI_FN_RADIO) {
		if (g_d.selKind == DSEL_RADIOGROUP) return d_sel_radio_group_index() >= 0;
		n = d_selnode();
		return g_d.selKind == DSEL_NODE && n && n->type == UI_FN_RADIO &&
			d_node_group_index(g_d.selNode) >= 0;
	}
	switch (it->kind) {
	case DTB_DUPLICATE:
	case DTB_MOVE_UP:
	case DTB_MOVE_DOWN:
		return g_d.selKind == DSEL_NODE || g_d.selKind == DSEL_RADIOGROUP;
	default:
		return 1;
	}
}

static int d_toolbar_item_selected(const DToolItem *it)
{
	if (!it) return 0;
	if (it->kind == DTB_RADIOGROUP)
		return g_d.insertType == D_INSERT_RADIOGROUP;
	return (it->kind == DTB_LAYOUT || it->kind == DTB_COMPONENT) &&
		g_d.insertType == it->value;
}

void d_toolbar_activate(const DToolItem *it)
{
	if (!it || !d_toolbar_item_enabled(it)) return;
	switch (it->kind) {
	case DTB_LAYOUT:
		g_d.insertType = it->value;
		d_status(it->value < 0 ? "选择工具" : "布局工具: 在画布中点击插入");
		break;
	case DTB_COMPONENT:
		g_d.insertType = it->value;
		d_status("组件工具: 在画布中点击插入 (Esc 退出)");
		break;
	case DTB_RADIOGROUP:
		g_d.insertType = D_INSERT_RADIOGROUP;
		d_status("单选组工具: 在画布中点击插入 (Esc 退出)");
		break;
	case DTB_DELETE:
		d_del_selected();
		break;
	case DTB_DUPLICATE:
		d_dup_node();
		break;
	case DTB_MOVE_UP:
		d_move_node(0);
		break;
	case DTB_MOVE_DOWN:
		d_move_node(1);
		break;
	case DTB_PREVIEW:
		if (!g_d.preview && (g_d.selWin < 0 ||
		    g_d.selWin >= g_d.doc.hostCount ||
		    g_d.doc.hosts[g_d.selWin].view < 0)) {
			d_error("预览需要一个挂载了视图的宿主");
		} else {
			if (g_d.preview) {
				g_d.preview = 0;
				d_preview_shutdown();
			} else {
				g_d.preview = 1;
				g_d.instReady = 0;
				d_preview_capture_tabs();
				d_preview_capture_radios();
			}
			d_status(g_d.preview ? "预览模式" : "设计模式");
		}
		break;
	default:
		break;
	}
}

static void d_toolbar_open_overflow(UiContext *ui, int start, UiRect anchor)
{
	int i, n = 0;
	for (i = start; i < D_TOOL_LEFT_N && n < (int)(sizeof(g_d.toolbarMenuItems) /
	    sizeof(g_d.toolbarMenuItems[0])); i++) {
		const DToolItem *it = &kToolbarItems[i];
		UiMenuItem *mi = &g_d.toolbarMenuItems[n];
		snprintf(g_d.toolbarMenuLabels[n], sizeof(g_d.toolbarMenuLabels[n]),
			"%s%s", d_toolbar_item_selected(it) ? "✓ " : "", it->label);
		mi->label = g_d.toolbarMenuLabels[n];
		mi->shortcut = NULL;
		mi->flags = d_toolbar_item_enabled(it) ? 0 : UI_MENU_DISABLED;
		g_d.toolbarMenuIdx[n] = i;
		n++;
	}
	g_d.toolbarMenuN = n;
	if (n <= 0) return;
	UiMenu_SetItems(&g_d.toolbarMenu, g_d.toolbarMenuItems, n);
	UiMenu_OpenAt(&g_d.toolbarMenu, &g_d.pm, ui,
		Ui_Id("dsn.tool.more", 0, 0), anchor, 1);
}

static UiNavItem d_nav_leaf(const char *id, int kind, const char *label)
{
	UiNavItem it;
	ZeroMemory(&it, sizeof(it));
	it.id = Ui_Id(id, kind, 0);
	it.label = label;
	g_d.navAct[g_d.navActN] = it.id;
	g_d.navActKind[g_d.navActN] = kind;
	g_d.navActN++;
	return it;
}

static UiNavItem d_nav_root(UiId id, const char *label, uint32_t cp,
	const UiNavItem *children, int count)
{
	UiNavItem it;
	ZeroMemory(&it, sizeof(it));
	it.id = id;
	it.label = label;
	it.icon = d_icon(g_d.app, cp);
	it.children = children;
	it.childCount = count;
	return it;
}

void d_nav_init(void)
{
	UiNavStyle st;
	g_d.navActN = 0;
	g_d.navFile[0] = d_nav_leaf("dsn.nav.new", DNA_NEW, "新建");
	g_d.navFile[1] = d_nav_leaf("dsn.nav.open", DNA_OPEN, "打开");
	g_d.navFile[2] = d_nav_leaf("dsn.nav.recent", DNA_RECENT, "最近打开");
	g_d.navFile[3] = d_nav_leaf("dsn.nav.save", DNA_SAVE, "保存");
	g_d.navFile[4] = d_nav_leaf("dsn.nav.saveas", DNA_SAVEAS, "另存为");
	g_d.navFile[5] = d_nav_leaf("dsn.nav.gen", DNA_GENERATE, "生成代码");
	g_d.navFile[6] = d_nav_leaf("dsn.nav.scaffold", DNA_SCAFFOLD, "生成应用（纯 UI）…");
	g_d.navFile[7] = d_nav_leaf("dsn.nav.scaffoldnet", DNA_SCAFFOLD_NET, "生成应用（含 UiNet）…");
	g_d.navFile[8] = d_nav_leaf("dsn.nav.exit", DNA_EXIT, "退出");
	g_d.navFile[0].shortcut = "Ctrl+N";
	g_d.navFile[1].shortcut = "Ctrl+O";
	g_d.navFile[3].shortcut = "Ctrl+S";
	g_d.navFile[4].shortcut = "Ctrl+Shift+S";
	g_d.navFile[5].shortcut = "Ctrl+G";
	g_d.navFile[8].shortcut = "Alt+F4";
	g_d.navFile[6].shortcut = "Ctrl+Shift+B";
	{
		int i;
		for (i = 0; i < 8; i++)
			g_d.navRecent[i] = d_nav_leaf("dsn.nav.recentitem",
				DNA_RECENT0 + i, "");
	}
	d_recent_nav_refresh();
	g_d.navEdit[0] = d_nav_leaf("dsn.nav.undo", DNA_UNDO, "撤销");
	g_d.navEdit[1] = d_nav_leaf("dsn.nav.redo", DNA_REDO, "重做");
	g_d.navEdit[0].shortcut = "Ctrl+Z";
	g_d.navEdit[1].shortcut = "Ctrl+Y / Ctrl+Shift+Z";
	g_d.navEdit[2] = d_nav_leaf("dsn.nav.dup", DNA_DUP, "复制组件");
	g_d.navEdit[3] = d_nav_leaf("dsn.nav.del", DNA_DEL, "删除组件");
	g_d.navEdit[4] = d_nav_leaf("dsn.nav.up", DNA_UP, "上移");
	g_d.navEdit[5] = d_nav_leaf("dsn.nav.down", DNA_DOWN, "下移");
	g_d.navProj[0] = d_nav_leaf("dsn.nav.addwin", DNA_ADDWIN, "新建窗口");
	g_d.navProj[1] = d_nav_leaf("dsn.nav.adddlg", DNA_ADDDLG, "新建虚拟 Dialog");
	g_d.navProj[2] = d_nav_leaf("dsn.nav.addpanel", DNA_ADDPANEL, "新建 Panel 宿主");
	g_d.navProj[3] = d_nav_leaf("dsn.nav.addgrp", DNA_ADDGRP, "新建生成组");
	g_d.navProj[4] = d_nav_leaf("dsn.nav.genall", DNA_GENALL, "生成全部分组");
	g_d.navProj[5] = d_nav_leaf("dsn.nav.genwin", DNA_GENWIN, "生成当前宿主");
	g_d.navProj[6] = d_nav_leaf("dsn.nav.build", DNA_BUILD, "构建");
	g_d.navProj[7] = d_nav_leaf("dsn.nav.run", DNA_RUN, "运行");
	g_d.navProj[6].shortcut = "Ctrl+B";
	g_d.navProj[7].shortcut = "F5";
	g_d.navView[0] = d_nav_leaf("dsn.nav.design", DNA_DESIGN, "设计模式");
	g_d.navView[1] = d_nav_leaf("dsn.nav.preview", DNA_PREVIEW, "预览模式");
	g_d.navView[2] = d_nav_leaf("dsn.nav.code", DNA_CODE, "代码窗口");
	g_d.navView[2].shortcut = "F7";
	g_d.navRoot[0] = d_nav_root(Ui_Id("dsn.nav.root", 0, 0), "文件", 0xE8B7,
		g_d.navFile, (int)(sizeof(g_d.navFile) / sizeof(g_d.navFile[0])));
	g_d.navRoot[1] = d_nav_root(Ui_Id("dsn.nav.root", 1, 0), "编辑", 0xE70F,
		g_d.navEdit, (int)(sizeof(g_d.navEdit) / sizeof(g_d.navEdit[0])));
	g_d.navRoot[2] = d_nav_root(Ui_Id("dsn.nav.root", 2, 0), "工程", 0xE8A9,
		g_d.navProj, (int)(sizeof(g_d.navProj) / sizeof(g_d.navProj[0])));
	g_d.navRoot[3] = d_nav_root(Ui_Id("dsn.nav.root", 3, 0), "视图", 0xE768,
		g_d.navView, (int)(sizeof(g_d.navView) / sizeof(g_d.navView[0])));
	UiNavBar_Init(&g_d.nav, Ui_Id("dsn.nav", 0, 0));
	UiNavBar_SetItems(&g_d.nav, g_d.navRoot, 4);
	st = UiNavStyle_Default();
	st.barHeight = 34.0f;
	st.itemH = 30.0f;
	st.padX = 12.0f;
	st.radius = 7.0f;
	st.barBg = 0;
	st.barBorder = 0;
	UiNavBar_SetStyle(&g_d.nav, &st);
}

void d_recent_nav_refresh(void)
{
	int i;
	for (i = 0; i < 8; i++)
		g_d.navRecent[i].label = g_d.recentLabel[i];
	g_d.navFile[2].children = g_d.recentN > 0 ? g_d.navRecent : NULL;
	g_d.navFile[2].childCount = g_d.recentN;
	g_d.navFile[2].label = g_d.recentN > 0 ? "最近打开" : "最近打开（空）";
}

static void d_nav_do(int kind)
{
	switch (kind) {
	case DNA_NEW: d_new_doc(); break;
	case DNA_OPEN: d_open_file(); break;
	case DNA_SAVE: d_save_file(0); break;
	case DNA_SAVEAS: d_save_file(1); break;
	case DNA_EXIT: UiApp_Close(g_d.app); break;
	case DNA_GENERATE:
	case DNA_GENALL: d_generate(); break;
	case DNA_GENWIN: d_generate_window(); break;
	case DNA_UNDO: d_undo_command(0); break;
	case DNA_REDO: d_undo_command(1); break;
	case DNA_DUP: d_dup_node(); break;
	case DNA_DEL: d_del_selected(); break;
	case DNA_UP: d_move_node(0); break;
	case DNA_DOWN: d_move_node(1); break;
	case DNA_ADDWIN: d_add_window(UI_FH_WINDOW); break;
	case DNA_ADDDLG: d_add_window(UI_FH_DIALOG); break;
	case DNA_ADDPANEL: d_add_panel_host(); break;
	case DNA_ADDGRP: d_add_group(); break;
	case DNA_SCAFFOLD: d_generate_app(); break;
	case DNA_SCAFFOLD_NET: d_generate_app_net(); break;
	case DNA_DESIGN:
		g_d.preview = 0;
		d_preview_shutdown();
		d_status("设计模式");
		break;
	case DNA_PREVIEW:
		if (g_d.selWin < 0 || g_d.selWin >= g_d.doc.hostCount ||
		    g_d.doc.hosts[g_d.selWin].view < 0) {
			d_error("预览需要一个挂载了视图的宿主");
			break;
		}
		g_d.preview = 1;
		g_d.instReady = 0;
		d_preview_capture_tabs();
		d_preview_capture_radios();
		d_status("预览模式");
		break;
	case DNA_CODE: d_code_toggle(); break;
	case DNA_BUILD: d_code_build(0); break;
	case DNA_RUN: d_code_build(1); break;
	case DNA_RECENT: break;
	default:
		if (kind >= DNA_RECENT0 && kind < DNA_RECENT0 + 8)
			d_recent_open(kind - DNA_RECENT0);
		break;
	}
}

static void d_nav_take(void)
{
	UiId path[8];
	int n, i, kind = 0;
	if (!UiNavBar_TakeChanged(&g_d.nav, path, 8)) return;
	n = 0;
	while (n < 8 && path[n]) n++;
	if (n > 0) {
		for (i = 0; i < g_d.navActN; i++)
			if (g_d.navAct[i] == path[n - 1]) { kind = g_d.navActKind[i]; break; }
	}
	UiNavBar_SetSelected(&g_d.nav, NULL, 0);
	if (kind) d_nav_do(kind);
}

static void d_draw_topbar(void)
{
	UiTheme *t = &g_d.app->theme;
	Gfx *g = g_d.app->gfx;
	UiContext *ui = &g_d.app->ui;
	UiRect bar = Ui_Rect(0, 0, g_d.app->w, TOP_H);
	UiRect navRc = Ui_Rect(10, 3, 560, 34);

	Gfx_FillRoundRectCorners(g, bar,
		Gfx_Corners(t->windowRadius, t->windowRadius, 0, 0), t->frame);
	Gfx_Line(g, 0, TOP_H - 1, g_d.app->w, TOP_H - 1, t->border, 1.0f);
	UiNavBar_Draw(&g_d.nav, &g_d.pm, ui, navRc, 1);
	d_nav_take();
	{
		char tb[64];
		snprintf(tb, sizeof(tb), "CUI Designer%s", g_d.doc.dirty ? " *" : "");
		Gfx_Text(g, t->fHead, tb,
			Ui_Rect(g_d.app->w - 400, 0, 344, TOP_H), t->text2,
			GFX_TEXT_VCENTER | GFX_TEXT_RIGHT | GFX_TEXT_ELLIPSIS);
	}
	{
		UiId cid = Ui_Id("dsn.close", 0, 0);
		UiRect crc = Ui_Rect(g_d.app->w - 44.0f, 0, 44.0f, TOP_H);
		UiWidgetState cs = Ui_State(ui, cid, crc, 1);
		float mx = crc.x + crc.w * 0.5f;
		float my = crc.y + crc.h * 0.5f;
		float rr = 14.0f;
		float d = 4.5f;
		UiColor xc = Ui_ColorMix(t->text3, 0xFFFFFFFF, cs.hover);
		if (cs.hover > 0.01f)
			Gfx_FillRoundRect(g, Ui_Rect(mx - rr, my - rr, rr * 2, rr * 2),
				rr, Ui_ColorAlpha(0xFFE81123, (int)(cs.hover * 232.0f)));
		Gfx_Line(g, mx - d, my - d, mx + d, my + d, xc, 1.5f);
		Gfx_Line(g, mx - d, my + d, mx + d, my - d, xc, 1.5f);
		if (cs.hovered) Ui_SetCursor(ui, cid, UI_CURSOR_HAND);
		if (ui->clicked == cid) UiApp_Close(g_d.app);
	}
}

static void d_draw_tabs_icon(Gfx *g, UiRect rc, UiColor color)
{
	float x = rc.x + (rc.w - 16.0f) * 0.5f;
	float y = rc.y + (rc.h - 16.0f) * 0.5f;
	Gfx_Line(g, x + 1.0f, y + 4.0f, x + 1.0f, y + 15.0f, color, 1.25f);
	Gfx_Line(g, x + 1.0f, y + 15.0f, x + 15.0f, y + 15.0f, color, 1.25f);
	Gfx_Line(g, x + 15.0f, y + 4.0f, x + 15.0f, y + 15.0f, color, 1.25f);
	Gfx_Line(g, x + 1.0f, y + 4.0f, x + 6.0f, y + 4.0f, color, 1.25f);
	Gfx_Line(g, x + 6.0f, y + 4.0f, x + 6.0f, y + 7.0f, color, 1.25f);
	Gfx_Line(g, x + 6.0f, y + 4.0f, x + 11.0f, y + 4.0f, color, 1.25f);
	Gfx_Line(g, x + 11.0f, y + 4.0f, x + 11.0f, y + 7.0f, color, 1.25f);
	Gfx_Line(g, x + 11.0f, y + 4.0f, x + 15.0f, y + 4.0f, color, 1.25f);
	Gfx_Line(g, x + 1.0f, y + 7.0f, x + 15.0f, y + 7.0f, color, 1.25f);
}

static void d_draw_radio_icon(Gfx *g, UiRect rc, UiColor color)
{
	float x = rc.x + (rc.w - 16.0f) * 0.5f;
	float y = rc.y + (rc.h - 16.0f) * 0.5f;
	Gfx_StrokeEllipse(g, x + 4.0f, y + 4.5f, 2.8f, color, 1.2f);
	Gfx_FillEllipse(g, x + 4.0f, y + 4.5f, 1.5f, 1.5f, color);
	Gfx_StrokeEllipse(g, x + 4.0f, y + 11.5f, 2.8f, color, 1.2f);
	Gfx_Line(g, x + 9.0f, y + 4.5f, x + 15.0f, y + 4.5f, color, 1.2f);
	Gfx_Line(g, x + 9.0f, y + 11.5f, x + 15.0f, y + 11.5f, color, 1.2f);
}

static void d_draw_tool_item(UiContext *ui, const DToolItem *it, int index,
	UiRect rc, UiId *tipId, UiRect *tipRc, const char **tipText)
{
	UiTheme *t = &g_d.app->theme;
	UiButtonStyle normal = UiButtonStyle_Make(UI_BTYPE_DEFAULT,
		UI_BAPPEAR_TEXT, UI_BSHAPE_RECT, 0);
	UiButtonStyle selected = UiButtonStyle_Make(UI_BTYPE_PRIMARY,
		UI_BAPPEAR_PLAIN, UI_BSHAPE_RECT, 0);
	UiButtonStyle danger = UiButtonStyle_Make(UI_BTYPE_ERROR,
		UI_BAPPEAR_TEXT, UI_BSHAPE_RECT, 0);
	const UiButtonStyle *st = d_toolbar_item_selected(it) ? &selected : &normal;
	UiIcon ic;
	UiId id = Ui_Id("dsn.tool", index, 0);
	int customIcon = it->value == UI_FN_TABS || it->kind == DTB_RADIOGROUP ||
		it->value == UI_FN_RADIO;
	int enabled = d_toolbar_item_enabled(it);
	int clicked;
	if (it->kind == DTB_DELETE) st = &danger;
	if (customIcon)
		ZeroMemory(&ic, sizeof(ic));
	else
		ic = d_icon(g_d.app, it->cp);
	clicked = Ui_IconButton(ui, id, rc, &ic, st, enabled);
	if (customIcon) {
		UiColor color = enabled ? (d_toolbar_item_selected(it) ? t->primary.base
			: t->text2) : t->btnDisabledText;
		if (d_toolbar_item_selected(it) && ui->hover == id) color = 0xFFFFFFFFu;
		if (it->value == UI_FN_TABS) d_draw_tabs_icon(ui->gfx, rc, color);
		else if (it->value == UI_FN_RADIO) {
			float cx = rc.x + rc.w * 0.38f, cy = rc.y + rc.h * 0.5f;
			Gfx_StrokeEllipse(ui->gfx, cx, cy, 5.0f, color, 1.3f);
			Gfx_FillEllipse(ui->gfx, cx, cy, 2.5f, 2.5f, color);
			Gfx_Line(ui->gfx, cx + 8.0f, cy, rc.x + rc.w - 6.0f, cy,
				color, 1.3f);
		} else d_draw_radio_icon(ui->gfx, rc, color);
	}
	if (clicked) d_toolbar_activate(it);
	if (ui->hover == id) {
		*tipId = id;
		*tipRc = rc;
		*tipText = it->label;
	}
}

static void d_draw_toolbar(void)
{
	UiTheme *t = &g_d.app->theme;
	UiContext *ui = &g_d.app->ui;
	Gfx *g = g_d.app->gfx;
	UiButtonStyle more = UiButtonStyle_Make(UI_BTYPE_DEFAULT,
		UI_BAPPEAR_SOLID, UI_BSHAPE_RECT, 0);
	UiRect bar = Ui_Rect(0, TOP_H, g_d.app->w, PALETTE_H);
	UiId tipId = UI_ID_NONE;
	UiRect tipRc = Ui_Rect(0, 0, 0, 0);
	const char *tipText = NULL;
	float size = 30.0f, gap = 4.0f, groupExtra = 8.0f;
	float x = 12.0f, y = TOP_H + 6.0f;
	float actionW = D_TOOL_ACTION_N * size + (D_TOOL_ACTION_N - 1) * gap;
	float actionX = g_d.app->w - 12.0f - actionW;
	float leftAvail = actionX - 12.0f - x;
	float leftFullW = D_TOOL_LEFT_N * (size + gap) - gap + groupExtra;
	int fit, visible = D_TOOL_LEFT_N, overflow = 0, i;

	Gfx_FillRect(g, bar, Ui_ColorMix(t->page, t->frame, 0.45f));
	Gfx_Line(g, 0, TOP_H + PALETTE_H - 1, g_d.app->w,
		TOP_H + PALETTE_H - 1, t->border, 1.0f);
	if (leftAvail < size) leftAvail = size;

	if (leftFullW > leftAvail) {
		overflow = 1;
		fit = (int)((leftAvail - groupExtra + gap) / (size + gap));
		visible = fit - 1;
		if (visible < 0) visible = 0;
		if (visible >= D_TOOL_LEFT_N) visible = D_TOOL_LEFT_N - 1;
	}

	for (i = 0; i < visible; i++) {
		if (i == D_TOOL_LAYOUT_N) {
			x += groupExtra;
			Gfx_Line(g, x - (gap + groupExtra) * 0.5f, y + 7.0f,
				x - (gap + groupExtra) * 0.5f, y + size - 7.0f,
				t->border, 1.0f);
		}
		d_draw_tool_item(ui, &kToolbarItems[i], i, Ui_Rect(x, y, size, size),
			&tipId, &tipRc, &tipText);
		x += size + gap;
	}
	if (overflow) {
		UiId id = Ui_Id("dsn.tool.more", 0, 0);
		UiRect rc = Ui_Rect(x, y, size, size);
		if (Ui_ButtonEx(ui, id, rc, ">>", &more, 1))
			d_toolbar_open_overflow(ui, visible, rc);
		if (ui->hover == id) {
			tipId = id;
			tipRc = rc;
			tipText = "更多工具栏项";
		}
	}

	Gfx_Line(g, actionX - 6.0f, y + 7.0f, actionX - 6.0f,
		y + size - 7.0f, t->border, 1.0f);
	for (i = D_TOOL_LEFT_N; i < D_TOOL_ITEM_N; i++) {
		d_draw_tool_item(ui, &kToolbarItems[i], i,
			Ui_Rect(actionX, y, size, size), &tipId, &tipRc, &tipText);
		actionX += size + gap;
	}
	if (tipId)
		UiTooltip_Update(&g_d.toolbarTip, ui, tipId, tipRc, tipText,
			UiFrame_Now());
	else
		UiTooltip_Update(&g_d.toolbarTip, ui, UI_ID_NONE, tipRc, NULL,
			UiFrame_Now());
}

/* 该 Radio 是否为其父容器中同组第一项: 决定虚拟组行插入位置. */
static void d_draw_inline_edit(void)
{
	UiRect r;
	if (!g_d.editActive || !g_d.editInline || g_d.editMultiline) return;
	if (g_d.selKind != DSEL_NODE || g_d.selNode < 0 ||
	    g_d.selNode >= g_d.doc.nodeCount || !g_d.layoutReady) return;
	if (g_d.doc.nodes[g_d.selNode].owner != g_d.selView) return;
	r = g_d.rects[g_d.selNode];
	r = Ui_Rect(r.x * g_d.zoom + g_d.viewTx, r.y * g_d.zoom + g_d.viewTy,
		r.w * g_d.zoom, r.h * g_d.zoom);
	if (r.w < 60.0f) r.w = 60.0f;
	if (r.h < 24.0f) r.h = 24.0f;
	UiInput_BeginFrame(&g_d.propForm);
	UiInput_SetRect(&g_d.propForm, 0, r);
	UiInput_Draw(&g_d.propForm, 0);
	d_prop_apply_edit();
}

void d_draw_all(void)
{
	UiTheme *t = &g_d.app->theme;
	Gfx *g = g_d.app->gfx;
	Gfx_FillRoundRectGradV(g, Ui_Rect(0, 0, g_d.app->w, g_d.app->h),
		t->windowRadius, t->page, t->page2);
	d_draw_topbar();
	d_draw_toolbar();
	d_draw_left();
	if (d_code_visible()) d_draw_code();
	else d_draw_canvas();
	d_draw_output();
	d_draw_props();
	d_draw_inline_edit();
	d_draw_status();
	Gfx_StrokeRoundRect(g, Ui_Rect(0.5f, 0.5f, g_d.app->w - 1.0f,
		g_d.app->h - 1.0f), t->windowRadius - 0.5f, t->border, 1.0f);
	d_draw_gen_preview();
	d_code_completion_draw();
}

