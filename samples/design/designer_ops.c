/*
 * designer_ops.c - 节点增删改/选择/布局操作
 */
#include "design/designer_internal.h"

static void d_rg_prune(void);

/* ── 操作 ───────────────────────────────────────────────────────────── */

char *d_unique_node_id(int win, const char *base)
{
	int i;
	size_t cap = strlen(base) + 32;
	char *out = (char *)HeapAlloc(GetProcessHeap(), 0, cap);
	if (!out) return NULL;
	for (i = 1; i < 10000; i++) {
		snprintf(out, cap, "%s%d", base, i);
		if (UiDesign_FindNode(&g_d.doc, win, out) < 0) return out;
	}
	snprintf(out, cap, "%s", base);
	return out;
}

int d_container_parent(void)
{
	UiDesignNode *n = d_selnode();
	if (n && UiDesign_IsContainer(n->type)) {
		if (n->type == UI_DN_TABS && n->childCount > 0) {
			int sel = n->selected;
			if (sel < 0) sel = 0;
			if (sel >= n->childCount) sel = n->childCount - 1;
			if (UiDesign_IsContainer(g_d.doc.nodes[n->children[sel]].type))
				return n->children[sel];
			return -1;   /* 叶子页不能作为插入容器 */
		}
		return g_d.selNode;
	}
	if (n && n->parent >= 0) return n->parent;
	return d_view_root();
}

void d_grid_defaults(UiDesignNode *n)
{
	if (!n) return;
	if (n->gridCols < 2) n->gridCols = 2;
	n->gridRows = 0;              /* 0 = 行数随子节点自动增长 */
	if (n->gridColGap <= 0.0f) n->gridColGap = 8.0f;
	if (n->gridRowGap <= 0.0f) n->gridRowGap = 8.0f;
}

static int d_grid_cell_at(int parent, float x, float y, int *row, int *col)
{
	UiDesignNode *p = UiDesign_Node(&g_d.doc, parent);
	UiRect pr, inner;
	float *xs = NULL, *ws = NULL, cellH;
	int cols, rows, i, r, c;
	if (!p || p->type != UI_DN_GRID) return 0;
	pr = g_d.rects[parent];
	d_inset(pr, p->padding, &inner);
	cols = d_track_count(p->gridColTracks);
	if (p->gridCols > cols) cols = p->gridCols;
	if (cols < 1) cols = 1;
	xs = (float *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)cols * sizeof(*xs));
	ws = (float *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)cols * sizeof(*ws));
	if (!xs || !ws) { HeapFree(GetProcessHeap(), 0, xs); HeapFree(GetProcessHeap(), 0, ws); return 0; }
	cols = UiDesign_GridColumns(&g_d.doc, p, inner, xs, ws, cols);
	if (cols < 1) cols = 1;
	rows = p->gridRows > 0 ? p->gridRows
		: (d_layout_item_count(parent) + cols - 1) / cols;
	if (rows < 1) rows = 1;
	cellH = (inner.h - p->gridRowGap * (rows - 1)) / rows;
	if (cellH + p->gridRowGap <= 0.0001f) {
		HeapFree(GetProcessHeap(), 0, xs);
		HeapFree(GetProcessHeap(), 0, ws);
		return 0;
	}
	r = (int)((y - inner.y) / (cellH + p->gridRowGap));
	if (r < 0) r = 0;
	if (r >= rows) r = rows - 1;
	c = cols - 1;
	for (i = 0; i < cols; i++) {
		if (x < xs[i] + ws[i]) { c = i; break; }
	}
	if (row) *row = r;
	if (col) *col = c;
	HeapFree(GetProcessHeap(), 0, xs);
	HeapFree(GetProcessHeap(), 0, ws);
	return 1;
}

static void d_tabs_add_pages(int win, int tabsIdx);

void d_init_added_node(int idx, int parent, int type, float x, float y)
{
	UiDesignNode *n = UiDesign_Node(&g_d.doc, idx);
	int layoutParent = d_layout_parent(idx);
	if (!n) return;
	if (UiDesign_IsContainer(type)) {
		n->wMode = UI_DN_SIZE_FILL;
		n->hMode = UI_DN_SIZE_FIXED;
		n->h = type == UI_DN_ROW ? 64.0f : 180.0f;
		n->padding[0] = n->padding[1] = n->padding[2] = n->padding[3] = 8.0f;
		n->gap = 8.0f;
		if (type == UI_DN_GRID) d_grid_defaults(n);
	} else {
		n->wMode = UI_DN_SIZE_FIXED;
		n->hMode = UI_DN_SIZE_FIXED;
		n->w = UiDesign_DefaultW(type);
		n->h = UiDesign_DefaultH(type);
		if (layoutParent >= 0) {
			int pt = g_d.doc.nodes[layoutParent].type;
			if (pt == UI_DN_GRID) {
				n->wMode = UI_DN_SIZE_FILL;
				n->hMode = UI_DN_SIZE_FILL;
			} else if (pt == UI_DN_COLUMN) {
				n->wMode = UI_DN_SIZE_FILL;
			} else if (pt == UI_DN_ROW) {
				n->hMode = UI_DN_SIZE_FILL;
			} else if (pt == UI_DN_PANEL && g_d.doc.nodes[layoutParent].parent >= 0 &&
				g_d.doc.nodes[g_d.doc.nodes[layoutParent].parent].type == UI_DN_TABS) {
				n->wMode = UI_DN_SIZE_FILL;
			}
		}
		if (parent >= 0) {
			UiDesignNode *p = UiDesign_Node(&g_d.doc, layoutParent >= 0 ? layoutParent : parent);
			if (p && (p->type == UI_DN_ABSOLUTE || p->type == UI_DN_PANEL)) {
				n->x = x;
				n->y = y;
			}
		}
		if (type == UI_DN_LABEL) UiDesign_NodeSetText(n, "Label");
		else if (type == UI_DN_BUTTON) UiDesign_NodeSetText(n, "Button");
		else if (type == UI_DN_INPUT) UiDesign_NodeSetHint(n, "请输入");
		else if (type == UI_DN_SELECT) {
			UiDesign_NodeSetOptions(n, "选项1,选项2,选项3");
			UiDesign_NodeSetHint(n, "请选择");
		} else if (type == UI_DN_IMAGE) UiDesign_NodeSetText(n, "Image");
		else if (type == UI_DN_TEXTAREA) UiDesign_NodeSetHint(n, "多行文本");
		else if (type == UI_DN_DATEPICKER) UiDesign_NodeSetHint(n, "选择日期");
		else if (type == UI_DN_RINGPROGRESS) {
			UiDesign_NodeSetText(n, "任务完成度");
			UiDesign_NodeSetHint(n, "%");
		}
	}
	if (type == UI_DN_TABS) {
		n->h = 220.0f;
		n->padding[0] = n->padding[1] = n->padding[2] = n->padding[3] = 10.0f;
		n->gap = 0.0f;
		n->selected = 0;
		d_tabs_add_pages(g_d.selView, idx);
	}
}

/* 在组末尾/父容器指定位置创建一个 Radio 成员. x/y 为设计坐标
 * (自由布局父容器下换算为相对父容器的坐标). pos<0 表示追加到组块之后. */
static int d_create_radio_node(int gi, int parent, float x, float y, int pos)
{
	UiDesignNode *p = UiDesign_Node(&g_d.doc, parent);
	UiDesignRadioGroup *rg = d_rg(gi);
	char *id;
	char text[48];
	int idx, count = d_rg_member_count(gi);
	if (!p || !rg) return -1;
	snprintf(text, sizeof(text), "选项%d", count + 1);
	id = d_unique_node_id(g_d.selView, "radio");
	if (!id) return -1;
	idx = UiDesign_AddNode(&g_d.doc, g_d.selView, UI_DN_RADIO, parent, id, text);
	HeapFree(GetProcessHeap(), 0, id);
	if (idx < 0) return -1;
	d_init_added_node(idx, parent, UI_DN_RADIO, 8.0f, 8.0f);
	UiDesign_NodeSetText(UiDesign_Node(&g_d.doc, idx), text);
	if (p->type == UI_DN_ABSOLUTE || p->type == UI_DN_PANEL) {
		UiRect pr = g_d.layoutReady ? g_d.rects[parent] : Ui_Rect(0, 0, 0, 0);
		g_d.doc.nodes[idx].x = d_round4(x - pr.x - p->padding[0]);
		g_d.doc.nodes[idx].y = d_round4(y - pr.y - p->padding[1]);
	}
	if (pos >= 0) UiDesign_NodeMove(&g_d.doc, idx, parent, pos);
	if (!UiDesign_RadioGroupAssign(&g_d.doc, idx, gi)) {
		UiDesign_NodeRemove(&g_d.doc, idx);
		return -1;
	}
	if (d_rg_selected_node(gi) < 0)
		UiDesign_RadioGroupSetSelectedNode(&g_d.doc, gi, idx);
	UiDesign_RadioGroupNormalize(&g_d.doc, gi);
	return idx;
}

/* 组在当前父容器中最后成员之后的位置 (组块尾部). */
static int d_rg_insert_pos(int gi)
{
	int parent = d_rg_member_parent(gi);
	int i, n = d_rg_member_count(gi), pos = -1;
	if (parent < 0 || parent >= g_d.doc.nodeCount) return -1;
	for (i = 0; i < n; i++) {
		int ni = d_rg_member_at(gi, i);
		int k;
		for (k = 0; k < g_d.doc.nodes[parent].childCount; k++)
			if (g_d.doc.nodes[parent].children[k] == ni) {
				if (k + 1 > pos) pos = k + 1;
				break;
			}
	}
	if (pos < 0) pos = g_d.doc.nodes[parent].childCount;
	return pos;
}

/* 追加一个 Radio 到已有组. */
int d_append_radio(int gi, float x, float y)
{
	int parent = d_rg_member_parent(gi);
	int pos = d_rg_insert_pos(gi);
	if (parent < 0) return -1;
	return d_create_radio_node(gi, parent, x, y, pos);
}

/* 新建单选组: 元数据 + 3 个连续 Radio 直接子节点. 返回组索引. */
int d_new_radio_group(int parent, float x, float y, int selectGroup)
{
	UiDesignNode *p = UiDesign_Node(&g_d.doc, parent);
	char name[64], *id;
	int gi, i, first = -1, pos;
	float baseX = 8.0f, baseY = 8.0f;
	if (!p || g_d.selView < 0) return -1;
	if (!UiDesign_CanParent(p->type, UI_DN_RADIO)) {
		d_status("当前容器不能放置单选组");
		return -1;
	}
	if (p->type == UI_DN_ABSOLUTE || p->type == UI_DN_PANEL) {
		if (!g_d.layoutReady) d_layout_current();
		baseX = x;
		baseY = y;
	}
	id = d_unique_rg_id(g_d.selView, "radiogroup");
	if (!id) return -1;
	snprintf(name, sizeof(name), "单选组 %d", d_rg_count() + 1);
	gi = UiDesign_RadioGroupAdd(&g_d.doc, g_d.selView, id, name);
	HeapFree(GetProcessHeap(), 0, id);
	if (gi < 0) return -1;
	pos = p->childCount;
	if (p->type != UI_DN_ABSOLUTE && p->type != UI_DN_PANEL) {
		baseX = 8.0f;
		baseY = 8.0f;
	}
	for (i = 0; i < 3; i++) {
		int idx = d_create_radio_node(gi, parent, baseX, baseY + (float)i * 28.0f,
			pos + i);
		if (idx < 0) {
			/* 回滚已创建的成员与元数据 */
			int k, n = d_rg_member_count(gi);
			for (k = n - 1; k >= 0; k--)
				UiDesign_NodeRemove(&g_d.doc, d_rg_member_at(gi, k));
			{
				int at = UiDesign_RadioGroupFind(&g_d.doc, d_rg(gi)->uid);
				if (at >= 0) UiDesign_RadioGroupRemove(&g_d.doc, at);
			}
			return -1;
		}
		if (first < 0) first = idx;
	}
	if (first >= 0)
		UiDesign_RadioGroupSetSelectedNode(&g_d.doc, gi, first);
	UiDesign_RadioGroupNormalize(&g_d.doc, gi);
	g_d.doc.dirty = 1;
	g_d.layoutReady = 0;
	if (selectGroup) d_sel_radio_group(gi);
	else if (first >= 0) d_sel_single(first);
	d_undo_push();
	d_status("已添加单选组 · 3 个选项");
	return gi;
}

static void d_tabs_add_pages(int win, int tabsIdx)
{
	int i;
	for (i = 0; i < 2; i++) {
		char base[24], name[32];
		char *id;
		snprintf(base, sizeof(base), "page%d", i + 1);
		id = d_unique_node_id(win, base);
		if (!id) return;
		snprintf(name, sizeof(name), "页 %d", i + 1);
		UiDesign_TabsInsertPage(&g_d.doc, tabsIdx,
			UiDesign_TabsPageCount(&g_d.doc, tabsIdx), id, name);
		HeapFree(GetProcessHeap(), 0, id);
	}
	UiDesign_TabsSetSelectedPage(&g_d.doc, tabsIdx, 0);
}

/* 当前选中节点所属的 Tabs (节点自身是 Tabs 时返回自身). */
static int d_tabs_context_idx(void)
{
	int idx = g_d.selNode;
	while (idx >= 0 && idx < g_d.doc.nodeCount) {
		if (g_d.doc.nodes[idx].type == UI_DN_TABS) return idx;
		idx = g_d.doc.nodes[idx].parent;
	}
	return -1;
}

void d_tabs_add_page(void)
{
	int tabs = d_tabs_context_idx();
	int count, pos, idx;
	char base[24], name[32];
	char *id;

	if (tabs < 0) {
		d_status("请先选中标签页或页内节点");
		return;
	}
	count = UiDesign_TabsPageCount(&g_d.doc, tabs);
	pos = UiDesign_TabsSelectedPage(&g_d.doc, tabs);
	pos = pos < 0 ? count : pos + 1;
	snprintf(base, sizeof(base), "page%d", count + 1);
	id = d_unique_node_id(g_d.selView, base);
	if (!id) return;
	snprintf(name, sizeof(name), "页 %d", count + 1);
	d_after_edit();
	idx = UiDesign_TabsInsertPage(&g_d.doc, tabs, pos, id, name);
	HeapFree(GetProcessHeap(), 0, id);
	if (idx < 0) {
		d_status("新增页失败");
		return;
	}
	d_sel_single(idx);
	g_d.doc.dirty = 1;
	g_d.layoutReady = 0;
	d_undo_push();
	d_status("已新增页并切换到该页");
}

static void d_add_node(int type)
{
	int parent, idx;
	char *id;
	if (g_d.selView < 0) return;
	if (type == UI_DN_RADIO) {
		int gi = -1;
		if (g_d.selKind == DSEL_RADIOGROUP) gi = d_sel_radio_group_index();
		else if (g_d.selKind == DSEL_NODE) gi = d_node_group_index(g_d.selNode);
		if (gi < 0) {
			d_status("请先选中单选组或其选项");
			return;
		}
		d_after_edit();
		idx = d_append_radio(gi, 8.0f, 8.0f);
		if (idx < 0) { d_status("添加组件失败"); return; }
		d_sel_single(idx);
		g_d.doc.dirty = 1;
		g_d.layoutReady = 0;
		d_undo_push();
		d_status("已添加选项");
		return;
	}
	parent = d_container_parent();
	if (parent < 0) return;
	if (!UiDesign_CanParent(g_d.doc.nodes[parent].type, type)) return;
	d_after_edit();
	id = d_unique_node_id(g_d.selView, UiDesign_TypeName(type));
	if (!id) return;
	idx = UiDesign_AddNode(&g_d.doc, g_d.selView, type, parent, id,
		UiDesign_TypeName(type));
	HeapFree(GetProcessHeap(), 0, id);
	if (idx < 0) { d_status("添加组件失败"); return; }
	d_init_added_node(idx, parent, type, 8.0f, 8.0f);
	d_sel_single(idx);
	g_d.doc.dirty = 1;
	g_d.layoutReady = 0;
	d_undo_push();
	d_status("已添加组件");
}

void d_add_window(int kind)
{
	int wi, vi, gi = g_d.selGroup;
	int root;
	char id[32], name[64];
	char vid[64], vname[96];
	if (g_d.doc.groupCount <= 0) {
		UiDesign_AddGroup(&g_d.doc, "group1", "分组 1");
		gi = 0;
	}
	if (gi < 0) gi = 0;
	{
		int i;
		for (i = 1; i < 100; i++) {
			snprintf(id, sizeof(id), "win%d", i);
			if (UiDesign_FindHost(&g_d.doc, id) < 0) break;
		}
	}
	snprintf(name, sizeof(name), kind == UI_DH_DIALOG ? "Dialog %d" : "窗口 %d",
		g_d.doc.hostCount + 1);
	{
		int i;
		for (i = 1; i < 1000; i++) {
			snprintf(vid, sizeof(vid), "%s_view%d", id, i);
			if (UiDesign_FindView(&g_d.doc, vid) < 0) break;
		}
	}
	snprintf(vname, sizeof(vname), "%s 视图", name);
	vi = UiDesign_AddView(&g_d.doc, vid, vname);
	UiDesign_View(&g_d.doc, vi)->group = gi;
	wi = UiDesign_AddHost(&g_d.doc, id, name, kind, gi);
	root = UiDesign_AddNode(&g_d.doc, vi, UI_DN_COLUMN, -1, "root", "根容器");
	UiDesign_Node(&g_d.doc, root)->wMode = UI_DN_SIZE_FILL;
	UiDesign_Node(&g_d.doc, root)->hMode = UI_DN_SIZE_FILL;
	UiDesign_Node(&g_d.doc, root)->padding[0] = 16;
	UiDesign_Node(&g_d.doc, root)->padding[1] = 16;
	UiDesign_Node(&g_d.doc, root)->padding[2] = 16;
	UiDesign_Node(&g_d.doc, root)->padding[3] = 16;
	UiDesign_Node(&g_d.doc, root)->gap = 8;
	UiDesign_View(&g_d.doc, vi)->root = root;
	UiDesign_Host(&g_d.doc, wi)->view = vi;
	UiDesign_Host(&g_d.doc, wi)->w = 800;
	UiDesign_Host(&g_d.doc, wi)->h = 540;
	g_d.selWin = wi;
	g_d.selView = vi;
	g_d.selKind = DSEL_VIEW;
	g_d.selNode = root;
	d_sel_clear();
	if (root >= 0) d_sel_add(root);
	g_d.doc.dirty = 1;
	g_d.layoutReady = 0;
	d_undo_push();
	d_status(kind == UI_DH_DIALOG ? "已添加虚拟 Dialog" : "已添加窗口");
}

void d_add_group(void)
{
	int i;
	char id[32], name[64];
	for (i = 1; i < 100; i++) {
		snprintf(id, sizeof(id), "group%d", i);
		if (UiDesign_FindGroup(&g_d.doc, id) < 0) break;
	}
	snprintf(name, sizeof(name), "分组 %d", g_d.doc.groupCount + 1);
	g_d.selGroup = UiDesign_AddGroup(&g_d.doc, id, name);
	g_d.selKind = DSEL_GROUP;
	g_d.doc.dirty = 1;
	d_undo_push();
	d_status("已添加生成组");
}

static void d_del_node(void)
{
	int i, parent = -1, tabsAfter = -1, removedPage = 0;
	if (g_d.preview) return;
	d_after_edit();
	if (g_d.selSetN == 0 && g_d.selNode >= 0) d_sel_single(g_d.selNode);
	for (i = 0; i < g_d.selSetN; i++) {
		int idx = g_d.selSet[i];
		UiDesignNode *n = UiDesign_Node(&g_d.doc, idx);
		if (!n || n->parent < 0) continue;
		if (idx == g_d.selNode) parent = n->parent;
		if (g_d.doc.nodes[n->parent].type == UI_DN_TABS) {
			tabsAfter = n->parent;
			removedPage = 1;
		}
		UiDesign_NodeRemove(&g_d.doc, idx);
	}
	d_rg_prune();
	d_sel_clear();
	if (tabsAfter >= 0 && g_d.doc.nodes[tabsAfter].parent < 0)
		tabsAfter = -1;
	if (tabsAfter >= 0) {
		int page = UiDesign_TabsSelectedPage(&g_d.doc, tabsAfter);
		int node = page >= 0 ? UiDesign_TabsPageAt(&g_d.doc, tabsAfter, page)
			: tabsAfter;
		d_sel_single(node >= 0 ? node : tabsAfter);
	} else if (parent >= 0 && parent < g_d.doc.nodeCount) {
		d_sel_single(parent);
	}
	g_d.selKind = DSEL_NODE;
	g_d.doc.dirty = 1;
	g_d.layoutReady = 0;
	d_undo_push();
	d_status(removedPage ? "已删除页面" : "已删除组件");
}

static void d_del_window(void)
{
	int wi = g_d.selWin, i;
	if (g_d.preview || wi < 0 || wi >= g_d.doc.hostCount) return;
	d_preview_shutdown();
	HeapFree(GetProcessHeap(), 0, g_d.doc.hosts[wi].id);
	HeapFree(GetProcessHeap(), 0, g_d.doc.hosts[wi].name);
	HeapFree(GetProcessHeap(), 0, g_d.doc.hosts[wi].title);
	for (i = wi + 1; i < g_d.doc.hostCount; i++)
		g_d.doc.hosts[i - 1] = g_d.doc.hosts[i];
	g_d.doc.hostCount--;
	g_d.selWin = g_d.doc.hostCount > 0
		? (wi >= g_d.doc.hostCount ? g_d.doc.hostCount - 1 : wi) : -1;
	if (g_d.selWin >= 0) g_d.selView = g_d.doc.hosts[g_d.selWin].view;
	g_d.selKind = g_d.selView >= 0 ? DSEL_VIEW : DSEL_WINDOW;
	g_d.selNode = d_view_root();
	d_sel_clear();
	if (g_d.selNode >= 0) d_sel_add(g_d.selNode);
	g_d.doc.dirty = 1;
	g_d.layoutReady = 0;
	d_undo_push();
	d_status("已删除宿主");
}

static void d_del_view(void)
{
	int vi = g_d.selView;
	if (g_d.preview || vi < 0 || vi >= g_d.doc.viewCount) return;
	d_preview_shutdown();
	UiDesign_ViewRemove(&g_d.doc, vi);
	if (g_d.selView >= g_d.doc.viewCount)
		g_d.selView = g_d.doc.viewCount - 1;
	g_d.selNode = -1;
	d_sel_clear();
	if (g_d.selView >= 0) {
		g_d.selKind = DSEL_VIEW;
		g_d.selNode = d_view_root();
		if (g_d.selNode >= 0) d_sel_add(g_d.selNode);
	} else {
		g_d.selKind = g_d.selWin >= 0 ? DSEL_WINDOW : DSEL_NODE;
	}
	g_d.doc.dirty = 1;
	g_d.layoutReady = 0;
	d_undo_push();
	d_status("已删除视图");
}

void d_add_view(void)
{
	int vi, root, gi = g_d.selGroup;
	char id[32], name[64];
	int i;
	for (i = 1; i < 1000; i++) {
		snprintf(id, sizeof(id), "view%d", i);
		if (UiDesign_FindView(&g_d.doc, id) < 0) break;
	}
	snprintf(name, sizeof(name), "视图 %d", g_d.doc.viewCount + 1);
	vi = UiDesign_AddView(&g_d.doc, id, name);
	UiDesign_View(&g_d.doc, vi)->group = gi;
	root = UiDesign_AddNode(&g_d.doc, vi, UI_DN_COLUMN, -1, "root", "根容器");
	UiDesign_Node(&g_d.doc, root)->wMode = UI_DN_SIZE_FILL;
	UiDesign_Node(&g_d.doc, root)->hMode = UI_DN_SIZE_FILL;
	UiDesign_Node(&g_d.doc, root)->padding[0] = 16;
	UiDesign_Node(&g_d.doc, root)->padding[1] = 16;
	UiDesign_Node(&g_d.doc, root)->padding[2] = 16;
	UiDesign_Node(&g_d.doc, root)->padding[3] = 16;
	UiDesign_Node(&g_d.doc, root)->gap = 8;
	UiDesign_View(&g_d.doc, vi)->root = root;
	g_d.selView = vi;
	g_d.selKind = DSEL_VIEW;
	g_d.selNode = root;
	d_sel_clear();
	d_sel_add(root);
	g_d.doc.dirty = 1;
	g_d.layoutReady = 0;
	d_undo_push();
	d_status("已添加视图 · 可被窗口/Dialog/Panel 复用");
}

void d_add_panel_host(void)
{
	int vi = g_d.selView, hi;
	char id[32], name[64];
	int i;
	if (vi < 0) {
		d_add_view();
		vi = g_d.selView;
	}
	for (i = 1; i < 1000; i++) {
		snprintf(id, sizeof(id), "panel%d", i);
		if (UiDesign_FindHost(&g_d.doc, id) < 0) break;
	}
	snprintf(name, sizeof(name), "Panel %d", g_d.doc.hostCount + 1);
	hi = UiDesign_AddHost(&g_d.doc, id, name, UI_DH_PANEL, g_d.selGroup);
	UiDesign_Host(&g_d.doc, hi)->view = vi;
	g_d.selWin = hi;
	g_d.selKind = DSEL_WINDOW;
	g_d.doc.dirty = 1;
	d_undo_push();
	d_status("已添加 Panel 宿主 (引用当前视图)");
}

static void d_del_group(void)
{
	int gi = g_d.selGroup, i;
	if (g_d.preview || gi < 0 || gi >= g_d.doc.groupCount) return;
	HeapFree(GetProcessHeap(), 0, g_d.doc.groups[gi].id);
	HeapFree(GetProcessHeap(), 0, g_d.doc.groups[gi].name);
	HeapFree(GetProcessHeap(), 0, g_d.doc.groups[gi].outputC);
	HeapFree(GetProcessHeap(), 0, g_d.doc.groups[gi].outputH);
	HeapFree(GetProcessHeap(), 0, g_d.doc.groups[gi].symbolPrefix);
	for (i = 0; i < g_d.doc.hostCount; i++) {
		if (g_d.doc.hosts[i].group == gi) g_d.doc.hosts[i].group = -1;
		else if (g_d.doc.hosts[i].group > gi) g_d.doc.hosts[i].group--;
	}
	for (i = 0; i < g_d.doc.viewCount; i++) {
		if (g_d.doc.views[i].group == gi) g_d.doc.views[i].group = -1;
		else if (g_d.doc.views[i].group > gi) g_d.doc.views[i].group--;
	}
	for (i = gi + 1; i < g_d.doc.groupCount; i++)
		g_d.doc.groups[i - 1] = g_d.doc.groups[i];
	g_d.doc.groupCount--;
	g_d.selGroup = g_d.doc.groupCount > 0
		? (gi >= g_d.doc.groupCount ? g_d.doc.groupCount - 1 : gi) : -1;
	g_d.doc.dirty = 1;
	d_undo_push();
	d_status("已删除生成组");
}

/* 清理已无成员的组元数据并修正选中索引. */
static void d_rg_prune(void)
{
	int i;
	for (i = g_d.doc.radioGroupCount - 1; i >= 0; i--) {
		if (UiDesign_RadioGroupMemberCount(&g_d.doc, i) > 0) {
			UiDesign_RadioGroupNormalize(&g_d.doc, i);
			continue;
		}
		UiDesign_RadioGroupRemove(&g_d.doc, i);
		if (g_d.selKind == DSEL_RADIOGROUP && g_d.selRadioGroup >= 0) {
			if (g_d.selRadioGroup == i) {
				g_d.selRadioGroup = -1;
				g_d.selKind = DSEL_NODE;
			} else if (g_d.selRadioGroup > i) g_d.selRadioGroup--;
		}
	}
}

void d_del_selected(void)
{
	if (g_d.selKind == DSEL_WINDOW) d_del_window();
	else if (g_d.selKind == DSEL_VIEW) d_del_view();
	else if (g_d.selKind == DSEL_GROUP) d_del_group();
	else if (g_d.selKind == DSEL_RADIOGROUP) d_del_radio_group(g_d.selRadioGroup);
	else d_del_node();
}

int d_has_selected_ancestor(int idx)
{
	int p;
	if (idx < 0 || idx >= g_d.doc.nodeCount) return 0;
	p = g_d.doc.nodes[idx].parent;
	while (p >= 0) {
		if (d_sel_has(p)) return 1;
		p = g_d.doc.nodes[p].parent;
	}
	return 0;
}

static void d_unique_all_ids(int win)
{
	int i, j;
	for (i = 0; i < g_d.doc.nodeCount; i++) {
		UiDesignNode *n = &g_d.doc.nodes[i];
		if (n->owner != win) continue;
		for (j = 0; j < i; j++) {
			if (g_d.doc.nodes[j].owner != win) continue;
			if (strcmp(g_d.doc.nodes[j].id, n->id) != 0) continue;
			{
				char *id = d_unique_node_id(win, n->id);
				if (!id) return;
				d_node_set_id(i, id);
				HeapFree(GetProcessHeap(), 0, id);
			}
			j = -1;
		}
	}
}

static void d_dup_radio_group(void)
{
	int gi = d_sel_radio_group_index();
	UiDesignRadioGroup *rg = d_rg(gi);
	int parent, start = 0, count, i, first = -1, ngi, after;
	int *members, origSel;
	char *id, *onChange;
	char name[96];
	int enabled;
	if (!rg) return;
	parent = d_rg_member_parent(gi);
	count = d_rg_member_count(gi);
	if (parent < 0 || count <= 0) return;
	d_after_edit();
	origSel = d_rg_selected_node(gi);
	enabled = rg->enabled;
	onChange = rg->onChange[0] ? d_strdup(rg->onChange) : NULL;
	snprintf(name, sizeof(name), "%s 副本", rg->name);
	members = (int *)HeapAlloc(GetProcessHeap(), 0,
		(SIZE_T)count * sizeof(*members));
	if (!members) {
		HeapFree(GetProcessHeap(), 0, onChange);
		return;
	}
	for (i = 0; i < count; i++) members[i] = d_rg_member_at(gi, i);
	if (d_rg_block_span(gi, NULL, &start, &count))
		after = start + count;
	else
		after = g_d.doc.nodes[parent].childCount;
	id = d_unique_rg_id(g_d.selView, "radiogroup");
	if (!id) {
		HeapFree(GetProcessHeap(), 0, members);
		HeapFree(GetProcessHeap(), 0, onChange);
		return;
	}
	ngi = UiDesign_RadioGroupAdd(&g_d.doc, g_d.selView, id, name);
	HeapFree(GetProcessHeap(), 0, id);
	if (ngi < 0) {
		HeapFree(GetProcessHeap(), 0, members);
		HeapFree(GetProcessHeap(), 0, onChange);
		return;
	}
	{
		UiDesignRadioGroup *ng = d_rg(ngi);
		if (onChange) UiDesign_SetString(&ng->onChange, onChange);
		ng->enabled = enabled;
	}
	HeapFree(GetProcessHeap(), 0, onChange);
	for (i = 0; i < count; i++) {
		int dup = UiDesign_NodeDuplicate(&g_d.doc, members[i]);
		if (dup < 0) continue;
		UiDesign_NodeMove(&g_d.doc, dup, parent, after + i);
		if (!UiDesign_RadioGroupAssign(&g_d.doc, dup, ngi)) continue;
		if (members[i] == origSel && first < 0) first = dup;
	}
	HeapFree(GetProcessHeap(), 0, members);
	d_unique_all_ids(g_d.selView);
	UiDesign_RadioGroupNormalize(&g_d.doc, ngi);
	if (first >= 0)
		UiDesign_RadioGroupSetSelectedNode(&g_d.doc, ngi, first);
	d_sel_radio_group(ngi);
	g_d.doc.dirty = 1;
	g_d.layoutReady = 0;
	d_undo_push();
	d_status("已复制单选组");
}

void d_dup_node(void)
{
	int i, idx, dup, count = 0, last = -1;
	int *sel;
	if (g_d.selKind == DSEL_RADIOGROUP) {
		d_dup_radio_group();
		return;
	}
	if (g_d.selKind != DSEL_NODE) return;
	d_after_edit();
	if (g_d.selSetN <= 1) {
		if (!d_selnode() || d_selnode()->parent < 0) return;
		dup = UiDesign_NodeDuplicate(&g_d.doc, g_d.selNode);
		if (dup < 0) return;
		if (g_d.doc.nodes[dup].type == UI_DN_RADIO)
			UiDesign_RadioGroupAssign(&g_d.doc, dup, -1);
		d_unique_all_ids(g_d.selView);
		g_d.selNode = dup;
		g_d.selKind = DSEL_NODE;
		d_sel_single(dup);
		g_d.doc.dirty = 1;
		g_d.layoutReady = 0;
		d_undo_push();
		d_status("已复制组件");
		return;
	}
	sel = (int *)HeapAlloc(GetProcessHeap(), 0,
		(SIZE_T)g_d.selSetN * sizeof(*sel));
	if (!sel) return;
	for (i = 0; i < g_d.selSetN; i++) sel[i] = g_d.selSet[i];
	for (i = 0; i < g_d.selSetN; i++) {
		UiDesignNode *sn;
		idx = sel[i];
		if (idx < 0 || idx >= g_d.doc.nodeCount) continue;
		sn = &g_d.doc.nodes[idx];
		if (sn->parent < 0 || d_has_selected_ancestor(idx)) continue;
		dup = UiDesign_NodeDuplicate(&g_d.doc, idx);
		if (dup < 0) continue;
		if (g_d.doc.nodes[dup].type == UI_DN_RADIO)
			UiDesign_RadioGroupAssign(&g_d.doc, dup, -1);
		sel[count++] = dup;
		last = dup;
	}
	if (count <= 0) {
		HeapFree(GetProcessHeap(), 0, sel);
		return;
	}
	d_unique_all_ids(g_d.selView);
	d_sel_clear();
	for (i = 0; i < count; i++) d_sel_add(sel[i]);
	HeapFree(GetProcessHeap(), 0, sel);
	g_d.selNode = last;
	g_d.selKind = DSEL_NODE;
	g_d.doc.dirty = 1;
	g_d.layoutReady = 0;
	d_undo_push();
	d_status("已复制多个组件");
}

int d_copy_selection(void)
{
	UiDesignDoc tmp;
	int v, root, i, count = 0;
	char *json;
	if (g_d.selKind != DSEL_NODE || g_d.selSetN <= 0) return 0;
	d_after_edit();
	UiDesign_Init(&tmp);
	v = UiDesign_AddView(&tmp, "clip", "剪贴板");
	root = UiDesign_AddNode(&tmp, v, UI_DN_ABSOLUTE, -1, "root", "根");
	if (v < 0 || root < 0) {
		UiDesign_Free(&tmp);
		return 0;
	}
	UiDesign_View(&tmp, v)->root = root;
	for (i = 0; i < g_d.selSetN; i++) {
		int idx = g_d.selSet[i];
		if (idx < 0 || idx >= g_d.doc.nodeCount) continue;
		if (idx == d_view_root() || g_d.doc.nodes[idx].parent < 0) continue;
		if (d_has_selected_ancestor(idx)) continue;
		if (UiDesign_NodeCloneTo(&g_d.doc, idx, &tmp, v, root) >= 0) count++;
	}
	json = count > 0 ? UiDesign_ToJson(&tmp) : NULL;
	UiDesign_Free(&tmp);
	if (!json) {
		d_status("没有可复制的组件");
		return 0;
	}
	if (g_d.clipboard) HeapFree(GetProcessHeap(), 0, g_d.clipboard);
	g_d.clipboard = json;
	d_status("已复制组件");
	return count;
}

void d_cut_selection(void)
{
	if (d_copy_selection() > 0) d_del_selected();
}

void d_paste(void)
{
	UiDesignDoc tmp;
	int v = -1, root = -1, parent, i, last = -1, count = 0;
	int *sel;
	if (!g_d.clipboard || g_d.selView < 0) return;
	d_after_edit();
	UiDesign_Init(&tmp);
	if (!UiDesign_FromJson(&tmp, g_d.clipboard)) {
		UiDesign_Free(&tmp);
		d_error("粘贴失败: 剪贴板解析错误");
		return;
	}
	for (i = 0; i < tmp.viewCount; i++) {
		if (tmp.views[i].root >= 0) {
			v = i;
			root = tmp.views[i].root;
			break;
		}
	}
	parent = d_container_parent();
	if (root < 0 || parent < 0) {
		UiDesign_Free(&tmp);
		return;
	}
	sel = (int *)HeapAlloc(GetProcessHeap(), 0,
		(SIZE_T)(tmp.nodes[root].childCount + 1) * sizeof(*sel));
	if (!sel) {
		UiDesign_Free(&tmp);
		return;
	}
	for (i = 0; i < tmp.nodes[root].childCount; i++) {
		int ni = UiDesign_NodeCloneTo(&tmp, tmp.nodes[root].children[i],
			&g_d.doc, g_d.selView, parent);
		if (ni < 0) continue;
		sel[count++] = ni;
		last = ni;
	}
	UiDesign_Free(&tmp);
	if (count <= 0) {
		HeapFree(GetProcessHeap(), 0, sel);
		return;
	}
	d_sel_clear();
	for (i = 0; i < count; i++) d_sel_add(sel[i]);
	HeapFree(GetProcessHeap(), 0, sel);
	g_d.selNode = last;
	g_d.selKind = DSEL_NODE;
	g_d.doc.dirty = 1;
	g_d.layoutReady = 0;
	d_undo_push();
	d_status("已粘贴组件");
}

void d_select_all(void)
{
	int i, root = d_view_root();
	if (g_d.selView < 0) return;
	d_after_edit();
	d_sel_clear();
	for (i = 0; i < g_d.doc.nodeCount; i++) {
		if (g_d.doc.nodes[i].owner != g_d.selView || i == root) continue;
		d_sel_add(i);
	}
	if (g_d.selSetN > 0) {
		g_d.selKind = DSEL_NODE;
		g_d.selNode = g_d.selSet[0];
	}
	UiApp_Invalidate(g_d.app);
}

void d_move_node(int dir)
{
	if (g_d.selKind == DSEL_RADIOGROUP) {
		d_after_edit();
		if (d_rg_block_move(g_d.selRadioGroup, dir)) {
			g_d.doc.dirty = 1;
			g_d.layoutReady = 0;
			d_undo_push();
			d_status("单选组顺序已调整");
		}
		return;
	}
	if (g_d.selKind != DSEL_NODE || !d_selnode()) return;
	d_after_edit();
	if (dir ? UiDesign_NodeMoveDown(&g_d.doc, g_d.selNode)
		: UiDesign_NodeMoveUp(&g_d.doc, g_d.selNode)) {
		g_d.doc.dirty = 1;
		g_d.layoutReady = 0;
		d_undo_push();
	}
}

void d_select_window(int wi)
{
	if (wi < 0 || wi >= g_d.doc.hostCount) return;
	g_d.selWin = wi;
	g_d.selView = g_d.doc.hosts[wi].view;
	g_d.selKind = DSEL_WINDOW;
	g_d.selNode = d_view_root();
	d_sel_clear();
	if (g_d.selNode >= 0) d_sel_add(g_d.selNode);
	g_d.layoutReady = 0;
	d_preview_shutdown();
}

void d_select_view(int vi)
{
	int i, host = -1;
	if (vi < 0 || vi >= g_d.doc.viewCount) return;
	g_d.selView = vi;
	g_d.selKind = DSEL_VIEW;
	g_d.selNode = -1;
	d_sel_clear();
	/* 预览跟随一个引用该视图的宿主. */
	if (g_d.selWin < 0 || g_d.selWin >= g_d.doc.hostCount ||
	    g_d.doc.hosts[g_d.selWin].view != vi) {
		for (i = 0; i < g_d.doc.hostCount; i++)
			if (g_d.doc.hosts[i].view == vi) { host = i; break; }
		if (host >= 0) g_d.selWin = host;
	}
	g_d.layoutReady = 0;
	d_preview_shutdown();
}

static void d_select_node(int idx)
{
	if (idx < 0 || idx >= g_d.doc.nodeCount) return;
	d_sel_single(idx);
}

