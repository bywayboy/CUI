/*
 * designer_paint.c - 静态预览绘制与画布交互把手
 */
#include "design/designer_internal.h"

/* ── 静态预览绘制 ───────────────────────────────────────────────────── */

static int d_tabs_geom(int idx, UiTabBarGeometry *geo, UiTabStyle *stl,
	const char **labels)
{
	UiDesignNode *n;
	UiRect inner;
	int i, cnt;
	if (idx < 0 || idx >= g_d.doc.nodeCount) return 0;
	n = &g_d.doc.nodes[idx];
	if (n->type != UI_DN_TABS) return 0;
	cnt = n->childCount;
	if (cnt <= 0 || !labels) return 0;
	for (i = 0; i < cnt; i++)
		labels[i] = g_d.doc.nodes[n->children[i]].name;
	if (n->variant == 1) *stl = UiTabStyle_Pill();
	else if (n->variant == 2) *stl = UiTabStyle_Card();
	else *stl = UiTabStyle_Line();
	d_inset(g_d.rects[idx], n->padding, &inner);
	return UiTabBar_Measure(&g_d.app->ui, inner, labels, NULL, stl, cnt, geo);
}

int d_tabs_item_at(int idx, float x, float y)
{
	UiTabBarGeometry geo;
	UiTabStyle stl;
	const char **labels;
	int i, cnt, found = -1;
	if (idx < 0 || idx >= g_d.doc.nodeCount) return -1;
	ZeroMemory(&geo, sizeof(geo));
	labels = (const char **)HeapAlloc(GetProcessHeap(), 0,
		(SIZE_T)g_d.doc.nodes[idx].childCount * sizeof(*labels));
	if (!labels) return -1;
	cnt = d_tabs_geom(idx, &geo, &stl, labels);
	if (cnt > 0 && Ui_RectContains(geo.header, x, y)) {
		for (i = 0; i < cnt; i++)
			if (Ui_RectContains(geo.items[i], x, y)) { found = i; break; }
	}
	UiTabBarGeometry_Free(&geo);
	HeapFree(GetProcessHeap(), 0, labels);
	return found;
}

/* activePass=0 画非活动页签与 Line/Pill 活动态; Card 活动页签在页面内容
 * 之后用 activePass=1 覆盖, 与运行时 DrawActive 的两阶段顺序一致. */
static void d_tabs_draw_header(int idx, int activePass)
{
	UiDesignNode *n;
	UiTheme *t = &g_d.app->theme;
	Gfx *g = g_d.app->gfx;
	UiTabBarGeometry geo;
	UiTabStyle stl;
	const char **labels;
	UiColor cBorder = t->neutral.border;
	UiColor cCardBg = t->neutral.soft;
	UiColor cActiveBg = t->neutral.base;
	int i, cnt, variant, sel;
	float radius;

	if (idx < 0 || idx >= g_d.doc.nodeCount) return;
	n = &g_d.doc.nodes[idx];
	ZeroMemory(&geo, sizeof(geo));
	labels = (const char **)HeapAlloc(GetProcessHeap(), 0,
		(SIZE_T)g_d.doc.nodes[idx].childCount * sizeof(*labels));
	if (!labels) return;
	cnt = d_tabs_geom(idx, &geo, &stl, labels);
	if (cnt <= 0) {
		UiTabBarGeometry_Free(&geo);
		HeapFree(GetProcessHeap(), 0, labels);
		return;
	}
	variant = geo.variant;
	sel = n->selected;
	if (sel < 0 || sel >= n->childCount) sel = 0;
	if (activePass && variant != UI_TAB_CARD) {
		UiTabBarGeometry_Free(&geo);
		HeapFree(GetProcessHeap(), 0, labels);
		return;
	}
	radius = stl.radius > 0.0f ? stl.radius : 8.0f;
	Gfx_PushClip(g, geo.header);
	if (!activePass && variant == UI_TAB_PILL)
		Gfx_FillRoundRect(g, geo.header, radius, t->neutral.soft);
	for (i = 0; i < cnt; i++) {
		UiRect item = geo.items[i];
		int isSel = i == sel;
		if (variant == UI_TAB_CARD) {
			if (isSel != (activePass != 0)) continue;
			if (isSel) {
				GfxCorners corners = Gfx_Corners(radius, radius, 0, 0);
				Gfx_FillRoundRectCorners(g,
					Ui_Rect(item.x, item.y, item.w, item.h + 1.0f),
					corners, t->card);
				Gfx_StrokeRoundRectOpen(g, item, corners, 1u | 2u | 8u,
					cBorder, 1.0f);
			} else {
				GfxCorners corners = Gfx_Corners(radius, radius, 0, 0);
				Gfx_FillRoundRectCorners(g, item, corners, cCardBg);
				Gfx_StrokeRoundRectOpen(g, item, corners, 1u | 2u | 8u,
					cBorder, 1.0f);
			}
			Gfx_Text(g, t->fLabel, labels[i], item,
				isSel ? t->primary.base : t->text2,
				GFX_TEXT_CENTER | GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		} else if (variant == UI_TAB_PILL) {
			UiRect ir = Ui_RectInset(item, 2.0f);
			if (isSel) {
				Gfx_FillRoundRect(g, ir, radius, cActiveBg);
				Gfx_StrokeRoundRect(g, ir, radius, cBorder, 1.0f);
			}
			Gfx_Text(g, t->fLabel, labels[i], item,
				isSel ? t->primary.base : t->text2,
				GFX_TEXT_CENTER | GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		} else {
			Gfx_Text(g, t->fLabel, labels[i], item,
				isSel ? t->primary.base : t->text2,
				GFX_TEXT_CENTER | GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
			if (isSel)
				Gfx_FillRect(g, Ui_Rect(item.x + 8.0f,
					item.y + item.h - 2.0f, item.w - 16.0f, 2.0f),
					t->primary.base);
		}
	}
	if (!activePass && variant == UI_TAB_LINE)
		Gfx_Line(g, geo.header.x, geo.header.y + geo.header.h - 1,
			geo.header.x + geo.header.w, geo.header.y + geo.header.h - 1,
			t->border, 1.0f);
	Gfx_PopClip(g);
	UiTabBarGeometry_Free(&geo);
	HeapFree(GetProcessHeap(), 0, labels);
}

/* 设计画布上的二维码预览: 每个节点复用一份编码/纹理, 避免逐帧重编码. */
#define D_QR_CACHE 8
static UiQrCode g_qrSlot[D_QR_CACHE];
static int g_qrSlotNode[D_QR_CACHE];
static int g_qrNext;

static UiQrCode *d_qr_slot(int idx)
{
	int i, slot = -1;
	for (i = 0; i < D_QR_CACHE; i++) {
		if (g_qrSlotNode[i] == idx) return &g_qrSlot[i];
		if (slot < 0 && g_qrSlotNode[i] < 0) slot = i;
	}
	if (slot < 0) {
		slot = g_qrNext++ % D_QR_CACHE;
		UiQrCode_Shutdown(&g_qrSlot[slot]);
	}
	UiQrCode_Init(&g_qrSlot[slot], UI_QR_ECC_M);
	g_qrSlotNode[slot] = idx;
	return &g_qrSlot[slot];
}

void d_qr_slots_free(void)
{
	int i;
	for (i = 0; i < D_QR_CACHE; i++) {
		UiQrCode_Shutdown(&g_qrSlot[i]);
		g_qrSlotNode[i] = -1;
	}
	g_qrNext = 0;
}

static void d_ring_trim_zeros(char *b)
{
	int n = (int)strlen(b);
	while (n > 0 && b[n - 1] == '0') b[--n] = 0;
	if (n > 0 && b[n - 1] == '.') b[--n] = 0;
	if (n == 2 && b[0] == '-' && b[1] == '0') b[1] = 0;
}

static void d_draw_ring_node(UiDesignNode *n, UiRect rc)
{
	UiTheme *t = &g_d.app->theme;
	Gfx *g = g_d.app->gfx;
	UiRect ringRc, titleRc, valueRc, unitRc;
	GfxFont *vf;
	GfxStrokeStyle st;
	char text[64];
	float titleH, gap, side, stroke, radius, ratio, max, opening;
	float inner, valueH, unitH, totalH, top, cx, cy;
	unsigned col;

	if (!n || rc.w <= 0.0f || rc.h <= 0.0f) return;
	titleH = n->text[0] ? Gfx_TextHeight(g, t->fSmall) : 0.0f;
	gap = n->text[0] ? 6.0f : 0.0f;
	side = rc.w < rc.h - titleH - gap ? rc.w : rc.h - titleH - gap;
	if (side < 0.0f) side = 0.0f;
	ringRc = Ui_Rect(rc.x + (rc.w - side) * 0.5f, rc.y, side, side);
	titleRc = Ui_Rect(rc.x, rc.y + side + gap, rc.w, titleH);
	ratio = d_clampf(n->value, 0.0f, 1.0f);
	max = n->ringMax > 0.0f ? n->ringMax : 100.0f;
	stroke = n->ringWidth;
	if (stroke < 2.0f) stroke = 2.0f;
	if (stroke > 64.0f) stroke = 64.0f;
	if (stroke > side * 0.5f) stroke = side * 0.5f;
	radius = (side - stroke) * 0.5f;
	col = n->color ? n->color : t->primary.base;
	cx = ringRc.x + side * 0.5f;
	cy = ringRc.y + side * 0.5f;
	if (side > 0.0f && stroke > 0.0f) {
		Gfx_StrokeEllipse(g, cx, cy, radius, t->progressTrack, stroke);
		if (ratio > 0.0f) {
			if (ratio >= 0.99999f)
				Gfx_StrokeEllipse(g, cx, cy, radius, col, stroke);
			else {
				st.cap = n->checked ? GFX_CAP_ROUND : GFX_CAP_BUTT;
				st.join = GFX_JOIN_ROUND;
				st.miterLimit = 4.0f;
				st.dashes = NULL;
				st.dashCount = 0;
				Gfx_StrokeArcStyle(g, cx, cy, radius, -90.0f,
					ratio * 360.0f, col, stroke, &st);
			}
		}
	}
	snprintf(text, sizeof(text), "%.2f", ratio * max);
	d_ring_trim_zeros(text);
	opening = side - stroke * 2.0f;
	inner = opening - 10.0f;
	if (inner < opening * 0.5f) inner = opening * 0.5f;
	if (inner < 1.0f) inner = 1.0f;
	vf = side >= 150.0f ? t->fTempBig : (side >= 100.0f ? t->fTemp : t->fBody);
	valueH = Gfx_TextHeight(g, vf);
	unitH = n->hint[0] ? Gfx_TextHeight(g, t->fSmall) : 0.0f;
	totalH = valueH + unitH + (unitH > 0.0f ? 2.0f : 0.0f);
	top = cy - totalH * 0.5f;
	valueRc = Ui_Rect(ringRc.x + (side - inner) * 0.5f, top, inner, valueH);
	Gfx_Text(g, vf, text, valueRc, t->text,
		GFX_TEXT_CENTER | GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
	if (unitH > 0.0f) {
		unitRc = Ui_Rect(valueRc.x, top + valueH + 2.0f, inner, unitH);
		Gfx_Text(g, t->fSmall, n->hint, unitRc, t->text3,
			GFX_TEXT_CENTER | GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
	}
	if (titleH > 0.0f)
		Gfx_Text(g, t->fSmall, n->text, titleRc, t->text2,
			GFX_TEXT_CENTER | GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
}

static void d_draw_radio(Gfx *g, UiRect r, const UiDesignNode *n,
	const UiTheme *t)
{
	int idx = (int)(n - g_d.doc.nodes);
	int gi = d_node_group_index(idx);
	UiDesignRadioGroup *rg = d_rg(gi);
	int selected = rg && rg->selectedRadioId[0] &&
		strcmp(rg->selectedRadioId, n->id) == 0;
	int enabled = n->enabled && (!rg || rg->enabled);
	float cx = r.x + 9.0f, cy = r.y + r.h * 0.5f;
	UiColor fg = enabled ? t->text2 : t->btnDisabledText;
	UiColor bd = enabled ? (selected ? t->primary.base : t->border)
		: t->btnDisabledText;
	Gfx_StrokeEllipse(g, cx, cy, 8.0f, bd, 1.2f);
	if (selected)
		Gfx_FillEllipse(g, cx, cy, 4.0f, 4.0f,
			enabled ? t->primary.base : t->btnDisabledText);
	Gfx_Text(g, t->fBody, n->text,
		Ui_Rect(r.x + 26.0f, r.y, r.w - 26.0f, r.h), fg,
		GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
}

static int d_option_labels(const UiDesignNode *n, char **buf,
	const char **labels, int cap)
{
	char *p, *s, *e;
	int count = 0;
	*buf = NULL;
	if (!n->options || !n->options[0]) return 0;
	*buf = (char *)HeapAlloc(GetProcessHeap(), 0, strlen(n->options) + 1);
	if (!*buf) return 0;
	memcpy(*buf, n->options, strlen(n->options) + 1);
	p = *buf;
	while (*p && count < cap) {
		s = p;
		while (*p && *p != ',') p++;
		if (*p) { *p = 0; p++; }
		while (*s == ' ' || *s == '\t') s++;
		e = s + strlen(s);
		while (e > s && (e[-1] == ' ' || e[-1] == '\t')) *--e = 0;
		if (*s) labels[count++] = s;
	}
	return count;
}

static float d_value_norm(const UiDesignNode *n)
{
	float lo = n->valueMin, hi = n->valueMax;
	if (hi <= lo) hi = lo + 1.0f;
	return d_clampf((n->value - lo) / (hi - lo), 0.0f, 1.0f);
}

void d_draw_static_node(int idx)
{
	UiTheme *t = &g_d.app->theme;
	Gfx *g = g_d.app->gfx;
	UiDesignNode *n = &g_d.doc.nodes[idx];
	UiRect r = g_d.rects[idx];
	int i;
	if (!n->visible || r.w <= 0 || r.h <= 0) return;
	if (n->type == UI_DN_TABS) {
		UiTabBarGeometry geo;
		UiTabStyle stl;
		const char **labels;
		UiRect inner, page;
		int cnt;
		ZeroMemory(&geo, sizeof(geo));
		labels = (const char **)HeapAlloc(GetProcessHeap(), 0,
			(SIZE_T)n->childCount * sizeof(*labels));
		cnt = labels ? d_tabs_geom(idx, &geo, &stl, labels) : 0;
		if (cnt > 0) {
			page = Ui_Rect(geo.header.x, geo.header.y + geo.header.h,
				geo.header.w, geo.inner.h - geo.header.h);
			if (page.h < 0.0f) page.h = 0.0f;
			if (geo.variant == UI_TAB_CARD && page.w > 0.0f && page.h > 0.0f) {
				Gfx_FillRect(g, page, t->card);
				Gfx_StrokeRoundRectCornersDashed(g, page,
					Gfx_Corners(0, 0, 8, 8), Ui_ColorAlpha(t->text3, 75), 1.0f);
			}
			d_tabs_draw_header(idx, 0);
			{
				int sel = n->selected;
				if (sel < 0 || sel >= n->childCount) sel = 0;
				if (n->childCount > 0) d_draw_static_node(n->children[sel]);
			}
			d_tabs_draw_header(idx, 1);
		} else {
			float hh;
			d_inset(r, n->padding, &inner);
			hh = d_tabs_header_h(n->variant);
			if (hh > inner.h) hh = inner.h;
			Gfx_Text(g, t->fSmall, "标签页: 无子页 · 属性页新增",
				Ui_Rect(inner.x, inner.y + hh, inner.w, inner.h - hh),
				t->text4, GFX_TEXT_CENTER | GFX_TEXT_VCENTER);
		}
		UiTabBarGeometry_Free(&geo);
		HeapFree(GetProcessHeap(), 0, labels);
		return;
	}
	if (UiDesign_IsContainer(n->type)) {
		if (n->type == UI_DN_PANEL)
			Gfx_FillRoundRect(g, r, n->radius > 0.0f ? n->radius : 0.0f,
				t->card);
		else if (n->type == UI_DN_SCROLL) {
			float bw = 6.0f, bx = r.x + r.w - bw - 3.0f;
			Gfx_StrokeRoundRectCornersDashed(g, r, Gfx_Corners(0, 0, 0, 0),
				Ui_ColorAlpha(t->text3, 75), 1.0f);
			Gfx_FillRoundRect(g, Ui_Rect(bx, r.y + 3, bw, r.h - 6), 3.0f,
				Ui_ColorAlpha(t->text3, 40));
			Gfx_FillRoundRect(g, Ui_Rect(bx, r.y + 3, bw, (r.h - 6) * 0.4f),
				3.0f, Ui_ColorAlpha(t->text3, 110));
		} else if (n->type != UI_DN_COLUMN && n->type != UI_DN_ROW) {
			Gfx_StrokeRoundRectCornersDashed(g, r, Gfx_Corners(0, 0, 0, 0),
				Ui_ColorAlpha(t->text3, 75), 1.0f);
		}
		for (i = 0; i < n->childCount; i++) d_draw_static_node(n->children[i]);
		return;
	}
	switch (n->type) {
	case UI_DN_LABEL: {
		uint32_t fl = GFX_TEXT_ELLIPSIS;
		UiRect tr = r;
		if (n->textAlign == UI_DN_ALIGN_CENTER) fl |= GFX_TEXT_CENTER;
		else if (n->textAlign == UI_DN_ALIGN_END) fl |= GFX_TEXT_RIGHT;
		if (n->textVAlign == UI_DN_VALIGN_CENTER) fl |= GFX_TEXT_VCENTER;
		else if (n->textVAlign == UI_DN_VALIGN_BOTTOM) {
			float th = Gfx_TextHeight(g, t->fBody);
			if (th < tr.h) {
				tr.y += tr.h - th;
				tr.h = th;
			}
		}
		Gfx_Text(g, t->fBody, n->text, tr, n->enabled ? t->text : t->text4, fl);
		break;
	}
	case UI_DN_BUTTON: {
		UiColor bg = n->variant == 1 ? t->primary.base
			: (n->variant == 2 ? t->error.base : t->btnBg);
		UiColor fg = n->variant == 1 || n->variant == 2 ? t->primary.text : t->text;
		Gfx_FillRoundRect(g, r, 6.0f, bg);
		Gfx_StrokeRoundRect(g, Ui_RectInset(r, 0.5f), 5.5f,
			n->variant == 0 ? t->border : bg, 1.0f);
		Gfx_Text(g, t->fBtn, n->text, r, fg,
			GFX_TEXT_CENTER | GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		break;
	}
	case UI_DN_INPUT:
	case UI_DN_SELECT: {
		const char *txt = n->text[0] ? n->text : n->hint;
		Gfx_FillRoundRect(g, r, 6.0f, t->inputBg);
		Gfx_StrokeRoundRect(g, r, 6.0f, t->inputBorder, 1.0f);
		Gfx_Text(g, t->fInput, txt, Ui_Rect(r.x + 8, r.y, r.w - 28, r.h),
			txt[0] ? t->text : t->text4, GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		if (n->type == UI_DN_SELECT) {
			float cx = r.x + r.w - 14.0f, cy = r.y + r.h * 0.5f;
			Gfx_Line(g, cx - 4, cy - 2, cx, cy + 2, t->text3, 1.4f);
			Gfx_Line(g, cx, cy + 2, cx + 4, cy - 2, t->text3, 1.4f);
		}
		break;
	}
	case UI_DN_CHECKBOX: {
		UiRect box = Ui_Rect(r.x + 2.0f, r.y + (r.h - 16.0f) * 0.5f, 16, 16);
		Gfx_FillRoundRect(g, box, 3.0f, n->checked ? t->primary.base : t->inputBg);
		Gfx_StrokeRoundRect(g, box, 3.0f, n->checked ? t->primary.base : t->inputBorder, 1.0f);
		if (n->checked) {
			Gfx_Line(g, box.x + 4, box.y + 8, box.x + 7, box.y + 11, t->primary.text, 1.8f);
			Gfx_Line(g, box.x + 7, box.y + 11, box.x + 12, box.y + 5, t->primary.text, 1.8f);
		}
		Gfx_Text(g, t->fBody, n->text, Ui_Rect(box.x + 22, r.y, r.w - 22, r.h),
			n->enabled ? t->text : t->text4, GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		break;
	}
	case UI_DN_RADIO:
		d_draw_radio(g, r, n, t);
		break;
	case UI_DN_SWITCH: {
		UiRect tr = Ui_Rect(r.x, r.y + (r.h - 20) * 0.5f, 38, 20);
		Gfx_FillRoundRect(g, tr, 10.0f, n->checked ? t->switchOn : t->switchOff);
		Gfx_FillEllipse(g, tr.x + (n->checked ? 28.0f : 10.0f), tr.y + 10,
			7, 7, t->neutral.base);
		Gfx_Text(g, t->fBody, n->text, Ui_Rect(tr.x + 46, r.y, r.w - 46, r.h),
			t->text, GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		break;
	}
	case UI_DN_SLIDER: {
		float y = r.y + r.h * 0.5f;
		float x = r.x + 8 + (r.w - 16) * d_value_norm(n);
		Gfx_Line(g, r.x + 8, y, r.x + r.w - 8, y, t->border, 3.0f);
		Gfx_Line(g, r.x + 8, y, x, y, t->primary.base, 3.0f);
		Gfx_FillEllipse(g, x, y, 7, 7, t->primary.base);
		break;
	}
	case UI_DN_PROGRESS: {
		UiRect tr = Ui_Rect(r.x, r.y + (r.h - 8) * 0.5f, r.w, 8);
		Gfx_FillRoundRect(g, tr, 4.0f, t->progressTrack);
		Gfx_FillRoundRect(g, Ui_Rect(tr.x, tr.y, tr.w * d_value_norm(n), tr.h),
			4.0f, t->primary.base);
		break;
	}
	case UI_DN_IMAGE: {
		float rad = n->radius > 0.0f ? n->radius : 0.0f;
		const char *cap = n->src && n->src[0] ? n->src
			: (n->text[0] ? n->text : "Image");
		Gfx_FillRoundRect(g, r, rad, Ui_ColorMix(t->card, t->primary.soft, 0.35f));
		Gfx_StrokeRoundRect(g, r, rad, t->border, 1.0f);
		Gfx_Text(g, t->fSmall, cap, r, t->text3,
			GFX_TEXT_CENTER | GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		break;
	}
	case UI_DN_TEXTAREA: {
		uint32_t fl = GFX_TEXT_WRAP | (n->align == UI_DN_ALIGN_CENTER ? GFX_TEXT_CENTER : 0);
		const char *txt = n->text[0] ? n->text : (n->hint[0] ? n->hint : "多行文本");
		Gfx_FillRoundRect(g, r, 6.0f, t->inputBg);
		Gfx_StrokeRoundRect(g, r, 6.0f, t->inputBorder, 1.0f);
		Gfx_PushClip(g, Ui_Rect(r.x + 8, r.y + 6, r.w - 16, r.h - 12));
		Gfx_Text(g, t->fBody, txt, Ui_Rect(r.x + 8, r.y + 6, r.w - 16, r.h - 12),
			n->text[0] ? t->text : t->text4, fl);
		Gfx_PopClip(g);
		break;
	}
	case UI_DN_DATEPICKER: {
		const char *txt = n->text[0] ? n->text : (n->hint[0] ? n->hint : "选择日期");
		float cx = r.x + r.w - 16.0f, cy = r.y + r.h * 0.5f;
		Gfx_FillRoundRect(g, r, 6.0f, t->inputBg);
		Gfx_StrokeRoundRect(g, r, 6.0f, t->inputBorder, 1.0f);
		Gfx_Text(g, t->fInput, txt, Ui_Rect(r.x + 8, r.y, r.w - 36, r.h),
			n->text[0] ? t->text : t->text4, GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		Gfx_StrokeRoundRect(g, Ui_Rect(cx - 6, cy - 7, 14, 14), 2.0f,
			t->text3, 1.2f);
		Gfx_Line(g, cx - 9, cy - 3, cx + 5, cy - 3, t->text3, 1.2f);
		break;
	}
	case UI_DN_COLORSEL: {
		UiColor c = n->color;
		UiRect sw = Ui_Rect(r.x + 5, r.y + 5, 24, r.h - 10);
		Gfx_FillRoundRect(g, r, 6.0f, t->inputBg);
		Gfx_StrokeRoundRect(g, r, 6.0f, t->inputBorder, 1.0f);
		Gfx_FillRoundRect(g, sw, 4.0f, 0xFF000000u | (c & 0x00FFFFFFu));
		Gfx_StrokeRoundRect(g, sw, 4.0f, Ui_ColorAlpha(t->text3, 90), 1.0f);
		{
			char hx[16];
			snprintf(hx, sizeof(hx), "#%02X%02X%02X",
				(c >> 16) & 0xFFu, (c >> 8) & 0xFFu, c & 0xFFu);
			Gfx_Text(g, t->fInput, hx, Ui_Rect(sw.x + sw.w + 8, r.y,
				r.w - sw.w - 16, r.h), t->text, GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		}
		break;
	}
	case UI_DN_SEPARATOR:
		Gfx_Line(g, r.x, r.y + r.h * 0.5f, r.x + r.w, r.y + r.h * 0.5f,
			t->border, 1.0f);
		break;
	case UI_DN_RINGPROGRESS:
		d_draw_ring_node(n, r);
		break;
	case UI_DN_QRCODE: {
		UiQrCode *q = d_qr_slot(idx);
		UiContext *uic = &g_d.app->ui;
		float zs = uic->scale;
		UiQrCode_SetEcc(q, n->ecc);
		UiQrCode_SetColors(q, n->color, n->bgColor);
		UiQrCode_SetText(q, n->text);
		UiQrCode_SetLogoSrc(q, n->logoSrc);
		UiQrCode_SetLogoRatio(q, n->logoRatio);
		UiQrCode_SetPadding(q, n->qrPad);
		/* 画布有缩放变换: 纹理按实际屏幕像素生成, 放大时不糊 */
		uic->scale = zs * (g_d.zoom > 0.0f ? g_d.zoom : 1.0f);
		UiQrCode_Draw(q, uic, r);
		uic->scale = zs;
		break;
	}
	case UI_DN_MENU: {
		float cx = r.x + r.w - 14.0f, cy = r.y + r.h * 0.5f;
		Gfx_FillRoundRect(g, r, 6.0f, t->btnBg);
		Gfx_StrokeRoundRect(g, Ui_RectInset(r, 0.5f), 5.5f, t->border, 1.0f);
		Gfx_Text(g, t->fBtn, n->text[0] ? n->text : "菜单",
			Ui_Rect(r.x + 8, r.y, r.w - 28, r.h), t->text,
			GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		Gfx_Line(g, cx - 4, cy - 2, cx, cy + 2, t->text3, 1.4f);
		Gfx_Line(g, cx, cy + 2, cx + 4, cy - 2, t->text3, 1.4f);
		break;
	}
	case UI_DN_NAVBAR:
	case UI_DN_BUTTONGROUP: {
		const char *labels[16];
		char *buf;
		int cnt = d_option_labels(n, &buf, labels, 16);
		int j;
		float iw;
		Gfx_FillRoundRect(g, r, 6.0f,
			n->type == UI_DN_NAVBAR ? t->card : t->btnBg);
		Gfx_StrokeRoundRect(g, r, 6.0f, t->border, 1.0f);
		if (cnt <= 0) {
			Gfx_Text(g, t->fSmall,
				n->type == UI_DN_NAVBAR ? "导航: 属性页配置选项" : "按钮组: 属性页配置选项",
				r, t->text4, GFX_TEXT_CENTER | GFX_TEXT_VCENTER);
			HeapFree(GetProcessHeap(), 0, buf);
			break;
		}
		iw = r.w / (float)cnt;
		for (j = 0; j < cnt; j++) {
			UiRect ir = Ui_Rect(r.x + iw * j, r.y, iw, r.h);
			int sel = n->selected == j;
			if (sel)
				Gfx_FillRoundRect(g, Ui_RectInset(ir, 2.0f), 4.0f,
					t->primary.soft);
			if (j > 0)
				Gfx_Line(g, ir.x, r.y + 6, ir.x, r.y + r.h - 6,
					t->border, 1.0f);
			Gfx_Text(g, t->fBtn, labels[j], ir,
				sel ? t->primary.base : t->text,
				GFX_TEXT_CENTER | GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		}
		HeapFree(GetProcessHeap(), 0, buf);
		break;
	}
	case UI_DN_PAGINATION: {
		float bw = 28.0f, gap = 4.0f, x = r.x;
		int ps = n->pageSize > 0 ? n->pageSize : 10;
		int pages = n->pageTotal > 0 ? (n->pageTotal + ps - 1) / ps : 1;
		int cur = (int)n->value, j;
		char num[16];
		if (pages < 1) pages = 1;
		if (cur >= pages) cur = pages - 1;
		for (j = -1; j <= pages && x + bw <= r.x + r.w; j++) {
			UiRect br = Ui_Rect(x, r.y + (r.h - 28) * 0.5f, bw, 28);
			const char *tx;
			int sel = j == cur;
			if (j == -1) tx = "‹";
			else if (j == pages) tx = "›";
			else {
				snprintf(num, sizeof(num), "%d", j + 1);
				tx = num;
			}
			Gfx_FillRoundRect(g, br, 4.0f, sel ? t->primary.base : t->btnBg);
			Gfx_StrokeRoundRect(g, br, 4.0f, sel ? t->primary.base : t->border, 1.0f);
			Gfx_Text(g, t->fBtn, tx, br, sel ? t->primary.text : t->text,
				GFX_TEXT_CENTER | GFX_TEXT_VCENTER);
			x += bw + gap;
			if (j == 2 && pages > 5) j = pages - 2;
		}
		break;
	}
	case UI_DN_LOADING: {
		float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f - 8.0f;
		Gfx_FillRoundRect(g, r, 6.0f, Ui_ColorAlpha(t->card, 200));
		Gfx_StrokeEllipse(g, cx, cy, 12.0f, t->border, 2.5f);
		Gfx_Text(g, t->fSmall, n->text[0] ? n->text : "加载中",
			Ui_Rect(r.x, cy + 16, r.w, 20), t->text3,
			GFX_TEXT_CENTER | GFX_TEXT_VCENTER);
		break;
	}
	case UI_DN_CODEEDIT: {
		float gw = 30.0f;
		Gfx_FillRoundRect(g, r, 6.0f, t->inputBg);
		Gfx_StrokeRoundRect(g, r, 6.0f, t->inputBorder, 1.0f);
		Gfx_FillRect(g, Ui_Rect(r.x + 1, r.y + 1, gw, r.h - 2),
			Ui_ColorMix(t->inputBg, t->border, 0.3f));
		Gfx_PushClip(g, Ui_Rect(r.x + gw + 6, r.y + 6, r.w - gw - 12, r.h - 12));
		Gfx_Text(g, t->fSmall, "1\n2\n3", Ui_Rect(r.x + 4, r.y + 6, gw - 8, r.h - 12),
			t->text4, 0);
		Gfx_Text(g, t->fBody, n->text[0] ? n->text : "// 代码",
			Ui_Rect(r.x + gw + 6, r.y + 6, r.w - gw - 12, r.h - 12),
			n->text[0] ? t->text : t->text4, GFX_TEXT_WRAP);
		Gfx_PopClip(g);
		break;
	}
	case UI_DN_MARKDOWN:
	case UI_DN_WEBVIEW: {
		const char *cap = n->type == UI_DN_MARKDOWN
			? (n->text[0] ? n->text : "Markdown")
			: (n->src && n->src[0] ? n->src : "WebView");
		Gfx_FillRoundRect(g, r, 6.0f, t->inputBg);
		Gfx_StrokeRoundRect(g, r, 6.0f, t->inputBorder, 1.0f);
		Gfx_PushClip(g, Ui_RectInset(r, 8.0f));
		Gfx_Text(g, t->fBody, cap, Ui_RectInset(r, 8.0f), t->text3,
			GFX_TEXT_WRAP | GFX_TEXT_ELLIPSIS);
		Gfx_PopClip(g);
		break;
	}
	default:
		break;
	}
}

void d_draw_handles(int idx)
{
	UiTheme *t = &g_d.app->theme;
	Gfx *g = g_d.app->gfx;
	UiRect r = g_d.rects[idx];
	float s = 7.0f;
	float xs[3], ys[3];
	int i, j;
	xs[0] = r.x - s * 0.5f; xs[1] = r.x + r.w * 0.5f - s * 0.5f; xs[2] = r.x + r.w - s * 0.5f;
	ys[0] = r.y - s * 0.5f; ys[1] = r.y + r.h * 0.5f - s * 0.5f; ys[2] = r.y + r.h - s * 0.5f;
	Gfx_StrokeRoundRect(g, Ui_Rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2),
		2.0f, t->primary.base, 1.5f);
	for (j = 0; j < 3; j++)
		for (i = 0; i < 3; i++) {
			if (i == 1 && j == 1) continue;
			Gfx_FillRect(g, Ui_Rect(xs[i], ys[j], s, s), t->card);
			Gfx_StrokeRoundRect(g, Ui_Rect(xs[i], ys[j], s, s), 0.0f,
				t->primary.base, 1.0f);
		}
}

void d_layout_current(void)
{
	if (g_d.selView < 0 || g_d.selView >= g_d.doc.viewCount) return;
	if (!g_d.rects || g_d.rectCount < g_d.doc.nodeCount) {
		UiRect *np;
		if (g_d.rects)
			np = (UiRect *)HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
				g_d.rects, (SIZE_T)g_d.doc.nodeCount * sizeof(UiRect));
		else
			np = (UiRect *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
				(SIZE_T)g_d.doc.nodeCount * sizeof(UiRect));
		if (!np) return;
		g_d.rects = np;
		g_d.rectCount = g_d.doc.nodeCount;
	}
	UiDesign_Layout(&g_d.doc, g_d.selView, g_d.winRc, g_d.rects, g_d.rectCount);
	g_d.layoutReady = 1;
}

