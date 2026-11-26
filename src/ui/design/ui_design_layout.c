/*
 * ui_design_layout.c - 布局求解 (绝对/线性/网格) 与画布命中
 */
#include "ui/design/ui_design_internal.h"

/* ── 布局 ───────────────────────────────────────────────────────────── */

float dn_clampf(float v, float lo, float hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static float dn_natural_w(const UiDesignNode *n)
{
	float w = n->w > 0.0f ? n->w : UiDesign_DefaultW(n->type);
	return w;
}

static float dn_natural_h(const UiDesignNode *n)
{
	return n->h > 0.0f ? n->h : UiDesign_DefaultH(n->type);
}

/* 与 UiTabStyle_Line/Pill/Card 的默认高度一致. */
float dn_tabs_header_h(int variant)
{
	if (variant == UI_TAB_PILL) return 34.0f;
	if (variant == UI_TAB_CARD) return 36.0f;
	return 38.0f;
}

void dn_inset(UiRect r, const float *pad, UiRect *out)
{
	out->x = r.x + pad[0];
	out->y = r.y + pad[1];
	out->w = r.w - pad[0] - pad[2];
	out->h = r.h - pad[1] - pad[3];
	if (out->w < 0.0f) out->w = 0.0f;
	if (out->h < 0.0f) out->h = 0.0f;
}

static void dn_layout_node(const UiDesignDoc *doc, int index, UiRect rect,
	UiRect *rects);

static void dn_constrain(const UiDesignNode *n, float *w, float *h)
{
	if (n->minW > 0.0f && *w < n->minW) *w = n->minW;
	if (n->maxW > 0.0f && *w > n->maxW) *w = n->maxW;
	if (n->minH > 0.0f && *h < n->minH) *h = n->minH;
	if (n->maxH > 0.0f && *h > n->maxH) *h = n->maxH;
}

static void dn_layout_absolute(const UiDesignDoc *doc, const UiDesignNode *p,
	UiRect inner, UiRect *rects)
{
	int i;
	for (i = 0; i < p->childCount; i++) {
		int ci = p->children[i];
		UiDesignNode *n;
		UiRect r;
		float w, h;
		if (!doc->nodes[ci].visible) continue;
		n = &doc->nodes[ci];
		w = n->wMode == UI_DN_SIZE_FILL ? inner.w : dn_natural_w(n);
		h = n->hMode == UI_DN_SIZE_FILL ? inner.h : dn_natural_h(n);
		if (n->wMode == UI_DN_SIZE_FILL && (n->anchors & (UI_DN_ANCHOR_LEFT | UI_DN_ANCHOR_RIGHT))) {
			w = inner.w - n->margin[0] - n->margin[2];
			r.x = inner.x + n->margin[0];
		} else if (n->anchors & UI_DN_ANCHOR_RIGHT) {
			r.x = inner.x + inner.w - n->margin[2] - w;
		} else {
			r.x = inner.x + n->x + n->margin[0];
		}
		if (n->hMode == UI_DN_SIZE_FILL && (n->anchors & (UI_DN_ANCHOR_TOP | UI_DN_ANCHOR_BOTTOM))) {
			h = inner.h - n->margin[1] - n->margin[3];
			r.y = inner.y + n->margin[1];
		} else if (n->anchors & UI_DN_ANCHOR_BOTTOM) {
			r.y = inner.y + inner.h - n->margin[3] - h;
		} else {
			r.y = inner.y + n->y + n->margin[1];
		}
		if (w < 0.0f) w = 0.0f;
		if (h < 0.0f) h = 0.0f;
		dn_constrain(n, &w, &h);
		r.w = w;
		r.h = h;
		dn_layout_node(doc, ci, r, rects);
	}
}

static const float *dn_layout_margin(const UiDesignNode *n)
{
	return n->margin;
}

float UiDesign_ScrollContentH(const UiDesignDoc *doc, int node)
{
	const UiDesignNode *n;
	float h = 0.0f;
	int i, count = 0;
	if (!doc || node < 0 || node >= doc->nodeCount) return 0.0f;
	n = &doc->nodes[node];
	for (i = 0; i < n->childCount; i++) {
		const UiDesignNode *c = &doc->nodes[n->children[i]];
		if (!c->visible) continue;
		h += dn_natural_h(c) + c->margin[1] + c->margin[3];
		count++;
	}
	if (count > 1) h += n->gap * (float)(count - 1);
	return h + n->padding[1] + n->padding[3];
}

/* Scroll: 子节点按列排布在内容坐标里, FILL 高度取自然高 (内容无限高). */
static void dn_layout_scroll(const UiDesignDoc *doc, const UiDesignNode *p,
	UiRect inner, UiRect *rects)
{
	float cursor = inner.y;
	int i;
	for (i = 0; i < p->childCount; i++) {
		int ci = p->children[i];
		UiDesignNode *n;
		float w, h, crossPos = inner.x;
		UiRect r;
		if (!doc->nodes[ci].visible) continue;
		n = &doc->nodes[ci];
		w = n->wMode == UI_DN_SIZE_FILL ? inner.w - n->margin[0] - n->margin[2]
			: dn_natural_w(n);
		h = dn_natural_h(n);
		dn_constrain(n, &w, &h);
		if (w < inner.w - n->margin[0] - n->margin[2]) {
			if (n->align == UI_DN_ALIGN_CENTER)
				crossPos = inner.x + n->margin[0] +
					(inner.w - n->margin[0] - n->margin[2] - w) * 0.5f;
			else if (n->align == UI_DN_ALIGN_END)
				crossPos = inner.x + inner.w - n->margin[2] - w;
			else crossPos = inner.x + n->margin[0];
		} else crossPos = inner.x + n->margin[0];
		r = Ui_Rect(crossPos, cursor + n->margin[1], w, h);
		cursor += n->margin[1] + h + n->margin[3] + p->gap;
		dn_layout_node(doc, ci, r, rects);
	}
}

static void dn_layout_linear(const UiDesignDoc *doc, const UiDesignNode *p,
	UiRect inner, int row, UiRect *rects)
{
	int i, count = 0;
	float growSum = 0.0f;
	float avail = row ? inner.w : inner.h;
	float fixed = 0.0f;
	float marginTotal = 0.0f;
	float gapTotal;
	float cursor = row ? inner.x : inner.y;
	for (i = 0; i < p->childCount; i++)
		if (doc->nodes[p->children[i]].visible) count++;
	if (count <= 0) return;
	gapTotal = p->gap * (count > 1 ? count - 1 : 0);
	if (gapTotal > avail) gapTotal = avail;
	avail -= gapTotal;
	for (i = 0; i < p->childCount; i++) {
		int ci = p->children[i];
		UiDesignNode *n;
		const float *m;
		int mode;
		if (!doc->nodes[ci].visible) continue;
		n = &doc->nodes[ci];
		m = dn_layout_margin(n);
		mode = row ? n->wMode : n->hMode;
		marginTotal += row ? m[0] + m[2] : m[1] + m[3];
		if (mode == UI_DN_SIZE_GROW || mode == UI_DN_SIZE_FILL)
			growSum += n->grow > 0.0f ? n->grow : 1.0f;
		else if (mode == UI_DN_SIZE_FIXED)
			fixed += row ? n->w : dn_natural_h(n);
		else fixed += row ? dn_natural_w(n) : dn_natural_h(n);
	}
	if (fixed > avail) fixed = avail;
	for (i = 0; i < p->childCount; i++) {
		int ci = p->children[i];
		UiDesignNode *n;
		const float *m;
		int mode, cmode;
		float mainSize, crossSize, mainPos, crossPos = 0.0f;
		float mainBefore, mainAfter, crossBefore, crossAfter, crossAvail;
		UiRect r;
		if (!doc->nodes[ci].visible) continue;
		n = &doc->nodes[ci];
		m = dn_layout_margin(n);
		mainBefore = row ? m[0] : m[1];
		mainAfter = row ? m[2] : m[3];
		crossBefore = row ? m[1] : m[0];
		crossAfter = row ? m[3] : m[2];
		crossAvail = (row ? inner.h : inner.w) -
			crossBefore - crossAfter;
		if (crossAvail < 0.0f) crossAvail = 0.0f;
		mode = row ? n->wMode : n->hMode;
		cmode = row ? n->hMode : n->wMode;
		if (mode == UI_DN_SIZE_GROW || mode == UI_DN_SIZE_FILL)
			mainSize = growSum > 0.0f
				? (avail - fixed - marginTotal) *
					(n->grow > 0.0f ? n->grow : 1.0f) / growSum -
					mainBefore - mainAfter : 0.0f;
		else if (mode == UI_DN_SIZE_FIXED) mainSize = row ? n->w : dn_natural_h(n);
		else mainSize = row ? dn_natural_w(n) : dn_natural_h(n);
		if (mainSize < 0.0f) mainSize = 0.0f;
		if (cmode == UI_DN_SIZE_FILL || cmode == UI_DN_SIZE_GROW)
			crossSize = crossAvail;
		else crossSize = row ? dn_natural_h(n) : dn_natural_w(n);
		{
			float cw = row ? mainSize : crossSize;
			float ch = row ? crossSize : mainSize;
			dn_constrain(n, &cw, &ch);
			mainSize = row ? cw : ch;
			crossSize = row ? ch : cw;
		}
		if (row) {
			mainPos = cursor + mainBefore;
			if (crossSize < crossAvail) {
				if (n->align == UI_DN_ALIGN_CENTER)
					crossPos = inner.y + crossBefore + (crossAvail - crossSize) * 0.5f;
				else if (n->align == UI_DN_ALIGN_END)
					crossPos = inner.y + crossBefore + crossAvail - crossSize;
				else crossPos = inner.y + crossBefore;
			} else crossPos = inner.y + crossBefore;
			r = Ui_Rect(mainPos, crossPos, mainSize, crossSize);
		} else {
			mainPos = cursor + mainBefore;
			if (crossSize < crossAvail) {
				if (n->align == UI_DN_ALIGN_CENTER)
					crossPos = inner.x + crossBefore + (crossAvail - crossSize) * 0.5f;
				else if (n->align == UI_DN_ALIGN_END)
					crossPos = inner.x + crossBefore + crossAvail - crossSize;
				else crossPos = inner.x + crossBefore;
			} else crossPos = inner.x + crossBefore;
			r = Ui_Rect(crossPos, mainPos, crossSize, mainSize);
		}
		cursor += mainBefore + mainSize + mainAfter + p->gap;
		dn_layout_node(doc, ci, r, rects);
	}
}

enum { DN_TRACK_FIXED = 0, DN_TRACK_FR, DN_TRACK_AUTO };

/* "120,1fr,auto" -> kinds/vals; 无效项按 1fr. 返回轨道数. */
static int dn_parse_col_tracks(const char *spec, int *kinds, float *vals, int cap)
{
	int n = 0;
	const char *p = spec;
	while (p && *p && n < cap) {
		const char *q, *end;
		int digits = 0, isFr = 0, neg = 0;
		float v = 0.0f;
		while (*p == ' ' || *p == '\t') p++;
		if (!*p) break;
		q = p;
		while (*p && *p != ',') p++;
		end = p;
		if (*p == ',') p++;
		while (end > q && (end[-1] == ' ' || end[-1] == '\t')) end--;
		if (end == q) continue;
		if (end - q == 4 &&
		    (q[0] == 'a' || q[0] == 'A') &&
		    (q[1] == 'u' || q[1] == 'U') &&
		    (q[2] == 't' || q[2] == 'T') &&
		    (q[3] == 'o' || q[3] == 'O')) {
			kinds[n] = DN_TRACK_AUTO;
			vals[n] = 0.0f;
			n++;
			continue;
		}
		if (*q == '-') { neg = 1; q++; }
		while (q < end && *q >= '0' && *q <= '9') {
			v = v * 10.0f + (float)(*q - '0');
			q++;
			digits = 1;
		}
		if (q < end && *q == '.') {
			float f = 0.0f, div = 1.0f;
			q++;
			while (q < end && *q >= '0' && *q <= '9') {
				f = f * 10.0f + (float)(*q - '0');
				div *= 10.0f;
				q++;
				digits = 1;
			}
			v += f / div;
		}
		if (neg) v = -v;
		if (q < end && (*q == 'f' || *q == 'F')) {
			isFr = 1;
			q++;
			if (q < end && (*q == 'r' || *q == 'R')) q++;
		} else if (q < end && (*q == 'p' || *q == 'P')) {
			q++;
			if (q < end && (*q == 'x' || *q == 'X')) q++;
		}
		if (!digits) {
			kinds[n] = DN_TRACK_FR;
			vals[n] = 1.0f;
		} else if (isFr || v <= 0.0f) {
			kinds[n] = DN_TRACK_FR;
			vals[n] = v > 0.0f ? v : 1.0f;
		} else {
			kinds[n] = DN_TRACK_FIXED;
			vals[n] = v;
		}
		n++;
	}
	return n;
}

static void dn_grid_auto_widths(const UiDesignDoc *doc, const UiDesignNode *p,
	int cols, float *widths)
{
	int i, ordinal = 0;
	for (i = 0; i < p->childCount; i++) {
		int ci = p->children[i];
		UiDesignNode *n;
		const float *m;
		float w;
		int c, cs;
		if (!doc->nodes[ci].visible) continue;
		n = &doc->nodes[ci];
		c = n->gridCol >= 0 ? n->gridCol : ordinal % cols;
		ordinal++;
		cs = n->colSpan > 0 ? n->colSpan : 1;
		if (c < 0) c = 0;
		if (c >= cols) c = cols - 1;
		if (cs > 1) continue;
		m = dn_layout_margin(n);
		w = dn_natural_w(n) + m[0] + m[2];
		if (w > widths[c]) widths[c] = w;
	}
}

static int dn_grid_track_count(const char *spec)
{
	int count = 0;
	const char *p = spec;
	if (!p) return 0;
	while (*p) {
		while (*p == ',' || *p == ' ' || *p == '\t') p++;
		if (!*p) break;
		count++;
		while (*p && *p != ',') p++;
	}
	return count;
}

int UiDesign_GridColumns(const UiDesignDoc *doc, const UiDesignNode *n,
	UiRect inner, float *xs, float *ws, int cap)
{
	int *kinds = NULL;
	float *vals = NULL, *widths = NULL;
	float fixedSum = 0.0f, frSum = 0.0f, autoSum = 0.0f;
	float avail, remain, cursor = inner.x;
	int ntok, cols, i;
	if (!doc || !n || !xs || !ws || cap <= 0) return 0;
	ntok = dn_grid_track_count(n->gridColTracks);
	cols = n->gridCols > 0 ? n->gridCols : (ntok > 0 ? ntok : 1);
	if (cols < 1) cols = 1;
	if (cols > cap) cols = cap;
	kinds = (int *)dn_alloc((size_t)cols * sizeof(*kinds));
	vals = (float *)dn_alloc((size_t)cols * sizeof(*vals));
	widths = (float *)dn_alloc((size_t)cols * sizeof(*widths));
	if (!kinds || !vals || !widths) {
		dn_free(kinds); dn_free(vals); dn_free(widths);
		return 0;
	}
	ntok = dn_parse_col_tracks(n->gridColTracks, kinds, vals, cols);
	for (i = 0; i < cols; i++) {
		if (i >= ntok) {
			kinds[i] = DN_TRACK_FR;
			vals[i] = 1.0f;
		}
		widths[i] = 0.0f;
	}
	dn_grid_auto_widths(doc, n, cols, widths);
	avail = inner.w - n->gridColGap * (float)(cols - 1);
	if (avail < 0.0f) avail = 0.0f;
	for (i = 0; i < cols; i++) {
		if (kinds[i] == DN_TRACK_FIXED) fixedSum += vals[i];
		else if (kinds[i] == DN_TRACK_AUTO) autoSum += widths[i];
		else frSum += vals[i];
	}
	remain = avail - fixedSum - autoSum;
	if (remain < 0.0f) remain = 0.0f;
	for (i = 0; i < cols; i++) {
		float w;
		if (kinds[i] == DN_TRACK_FIXED) w = vals[i];
		else if (kinds[i] == DN_TRACK_AUTO) w = widths[i];
		else w = frSum > 0.0f ? remain * vals[i] / frSum : 0.0f;
		if (w < 0.0f) w = 0.0f;
		xs[i] = cursor;
		ws[i] = w;
		cursor += w + n->gridColGap;
	}
	dn_free(kinds);
	dn_free(vals);
	dn_free(widths);
	return cols;
}

static void dn_layout_grid(const UiDesignDoc *doc, const UiDesignNode *p,
	UiRect inner, UiRect *rects)
{
	float *xs = NULL, *ws = NULL;
	int cols, rows, count = 0, i, ordinal = 0;
	float rowGap = p->gridRowGap;
	float cellH;
	cols = dn_grid_track_count(p->gridColTracks);
	if (p->gridCols > cols) cols = p->gridCols;
	if (cols < 1) cols = 1;
	xs = (float *)dn_alloc((size_t)cols * sizeof(*xs));
	ws = (float *)dn_alloc((size_t)cols * sizeof(*ws));
	if (!xs || !ws) {
		dn_free(xs); dn_free(ws);
		return;
	}
	cols = UiDesign_GridColumns(doc, p, inner, xs, ws, cols);
	if (cols < 1) cols = 1;
	for (i = 0; i < p->childCount; i++)
		if (doc->nodes[p->children[i]].visible) count++;
	if (count <= 0) {
		dn_free(xs); dn_free(ws);
		return;
	}
	rows = p->gridRows > 0 ? p->gridRows
		: count / cols + (count % cols != 0);
	if (rows < 1) rows = 1;
	cellH = (inner.h - rowGap * (rows - 1)) / rows;
	if (cellH < 0.0f) cellH = 0.0f;
	for (i = 0; i < p->childCount; i++) {
		int ci = p->children[i];
		UiDesignNode *n;
		int r, c, rs, cs;
		float w, h;
		UiRect cell;
		const float *m;
		float innerW, innerH;
		if (!doc->nodes[ci].visible) continue;
		n = &doc->nodes[ci];
		r = n->gridRow >= 0 ? n->gridRow : ordinal / cols;
		c = n->gridCol >= 0 ? n->gridCol : ordinal % cols;
		ordinal++;
		rs = n->rowSpan > 0 ? n->rowSpan : 1;
		cs = n->colSpan > 0 ? n->colSpan : 1;
		m = dn_layout_margin(n);
		if (r >= rows) r = rows - 1;
		if (c >= cols) c = cols - 1;
		if (rs > rows - r) rs = rows - r;
		if (cs > cols - c) cs = cols - c;
		cell.x = xs[c];
		cell.y = inner.y + r * (cellH + rowGap);
		cell.w = xs[c + cs - 1] + ws[c + cs - 1] - xs[c];
		cell.h = cellH * rs + rowGap * (rs - 1);
		innerW = cell.w - m[0] - m[2];
		innerH = cell.h - m[1] - m[3];
		if (innerW < 0.0f) innerW = 0.0f;
		if (innerH < 0.0f) innerH = 0.0f;
		w = n->wMode == UI_DN_SIZE_FIXED ? n->w
			: (n->wMode == UI_DN_SIZE_AUTO ? dn_natural_w(n) : innerW);
		h = n->hMode == UI_DN_SIZE_FIXED ? dn_natural_h(n)
			: (n->hMode == UI_DN_SIZE_AUTO ? dn_natural_h(n) : innerH);
		dn_constrain(n, &w, &h);
		{
			UiRect rct = Ui_Rect(cell.x + m[0], cell.y + m[1], w, h);
			float ox = 0.0f, oy = 0.0f;
			if (w < innerW) {
				if (n->align == UI_DN_ALIGN_CENTER) ox = (innerW - w) * 0.5f;
				else if (n->align == UI_DN_ALIGN_END) ox = innerW - w;
			}
			if (h < innerH) oy = (innerH - h) * 0.5f;
			rct.x += ox;
			rct.y += oy;
			dn_layout_node(doc, ci, rct, rects);
		}
	}
	dn_free(xs);
	dn_free(ws);
}

static void dn_layout_node(const UiDesignDoc *doc, int index, UiRect rect,
	UiRect *rects)
{
	UiDesignNode *n;
	UiRect inner;
	if (index < 0 || index >= doc->nodeCount) return;
	n = &doc->nodes[index];
	rects[index] = rect;
	if (!n->visible || n->childCount <= 0) return;
	dn_inset(rect, n->padding, &inner);
	if (n->type == UI_DN_TABS) {
		float hh = dn_tabs_header_h(n->variant);
		UiRect page;
		int i;
		if (hh > inner.h) hh = inner.h;
		page = Ui_Rect(inner.x, inner.y + hh, inner.w, inner.h - hh);
		if (page.h < 0.0f) page.h = 0.0f;
		/* 页与页重叠: 只显示 selected, 但每页都按同一页区布局. */
		for (i = 0; i < n->childCount; i++) {
			rects[n->children[i]] = page;
			dn_layout_node(doc, n->children[i], page, rects);
		}
		return;
	}
	switch (n->type) {
	case UI_DN_COLUMN: dn_layout_linear(doc, n, inner, 0, rects); break;
	case UI_DN_ROW: dn_layout_linear(doc, n, inner, 1, rects); break;
	case UI_DN_GRID: dn_layout_grid(doc, n, inner, rects); break;
	case UI_DN_SCROLL: dn_layout_scroll(doc, n, inner, rects); break;
	default: dn_layout_absolute(doc, n, inner, rects); break;
	}
}

int UiDesign_Layout(const UiDesignDoc *doc, int view, UiRect client,
	UiRect *rects, int rectCap)
{
	UiDesignView *v;
	int i;
	if (!doc || !rects || view < 0 || view >= doc->viewCount) return 0;
	if (rectCap < doc->nodeCount) return 0;
	for (i = 0; i < doc->nodeCount; i++) rects[i] = Ui_Rect(0, 0, 0, 0);
	v = &doc->views[view];
	if (v->root >= 0) dn_layout_node(doc, v->root, client, rects);
	return 1;
}

static int dn_hit_node(const UiDesignDoc *doc, int index, const UiRect *rects,
	float x, float y)
{
	UiDesignNode *n;
	int i;
	if (index < 0 || index >= doc->nodeCount) return -1;
	n = &doc->nodes[index];
	if (!n->visible) return -1;
	{
		int first = 0, last = n->childCount;
		if (n->type == UI_DN_TABS && n->childCount > 0) {
			int sel = n->selected;
			if (sel < 0) sel = 0;
			if (sel >= n->childCount) sel = n->childCount - 1;
			first = sel;
			last = sel + 1;
		}
		for (i = last - 1; i >= first; i--) {
			int hit = dn_hit_node(doc, n->children[i], rects, x, y);
			if (hit >= 0) return hit;
		}
	}
	if (Ui_RectContains(rects[index], x, y)) return index;
	return -1;
}

int UiDesign_FindNodeAt(const UiDesignDoc *doc, int view,
	const UiRect *rects, float x, float y)
{
	if (!doc || !rects || view < 0 || view >= doc->viewCount) return -1;
	return dn_hit_node(doc, doc->views[view].root, rects, x, y);
}
