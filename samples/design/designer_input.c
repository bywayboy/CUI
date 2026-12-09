/*
 * designer_input.c - 鼠标/键盘/IME/定时与动画
 */
#include "design/designer_internal.h"

/* ── 鼠标/键盘 ──────────────────────────────────────────────────────── */

static int d_handle_at(int idx, float x, float y)
{
	UiRect r;
	float cx[3], cy[3], s = 9.0f;
	int i, j, k = 0;
	if (idx < 0 || idx >= g_d.doc.nodeCount) return -1;
	r = g_d.rects[idx];
	cx[0] = r.x; cx[1] = r.x + r.w * 0.5f; cx[2] = r.x + r.w;
	cy[0] = r.y; cy[1] = r.y + r.h * 0.5f; cy[2] = r.y + r.h;
	for (j = 0; j < 3; j++)
		for (i = 0; i < 3; i++) {
			if (i == 1 && j == 1) continue;
			if (x >= cx[i] - s * 0.5f && x <= cx[i] + s * 0.5f &&
			    y >= cy[j] - s * 0.5f && y <= cy[j] + s * 0.5f)
				return k;
			k++;
		}
	return -1;
}

float d_round4(float v)
{
	return (float)(int)(v / 4.0f + (v >= 0 ? 0.5f : -0.5f)) * 4.0f;
}

static int d_container_at(float x, float y)
{
	int hit;
	if (!g_d.layoutReady) d_layout_current();
	hit = UiForm_FindNodeAt(&g_d.doc, g_d.selView, g_d.rects, x, y);
	if (hit < 0 && g_d.selView >= 0)
		hit = d_view_root();
	while (hit >= 0) {
		UiFormNode *n = &g_d.doc.nodes[hit];
		if (UiForm_IsContainer(n->type)) {
			if (n->type == UI_FN_TABS && n->childCount > 0) {
				int sel = n->selected;
				if (sel < 0) sel = 0;
				if (sel >= n->childCount) sel = n->childCount - 1;
				if (UiForm_IsContainer(g_d.doc.nodes[n->children[sel]].type))
					return n->children[sel];
				return -1;   /* 叶子页内部不可插入 */
			}
			return hit;
		}
		hit = n->parent;
	}
	return d_view_root();
}

static void d_insert_at(float x, float y)
{
	int parent, idx = -1, type = g_d.insertType, gi = -1;
	UiFormNode *p;
	char name[64];
	char *id;
	if (type < 0 || g_d.selView < 0) return;
	if (type == D_INSERT_RADIOGROUP) {
		parent = d_container_at(x, y);
		if (parent < 0) {
			d_status("当前页不是容器, 无法放入单选组");
			return;
		}
		p = UiDesign_Node(&g_d.doc, parent);
		if (!p || !UiForm_CanParent(p->type, UI_FN_RADIO)) {
			d_status("当前容器不能放入单选组");
			return;
		}
		d_after_edit();
		if (d_new_radio_group(parent, x, y, 1) < 0)
			d_status("添加单选组失败");
		return;
	}
	if (type == UI_FN_RADIO) {
		if (g_d.selKind == DSEL_RADIOGROUP) gi = d_sel_radio_group_index();
		else if (g_d.selKind == DSEL_NODE) gi = d_node_group_index(g_d.selNode);
		if (gi < 0) {
			d_status("单选项只能插入所选单选组内");
			return;
		}
		parent = d_rg_member_parent(gi);
		if (parent < 0) {
			d_status("单选组没有可用容器");
			return;
		}
	} else {
		parent = d_container_at(x, y);
		if (parent < 0) {
			d_status("当前页不是容器, 无法放入组件");
			return;
		}
		p = UiDesign_Node(&g_d.doc, parent);
		if (!p || !UiForm_CanParent(p->type, type)) {
			d_status("当前容器不能放入该组件");
			return;
		}
	}
	d_after_edit();
	if (type == UI_FN_RADIO) {
		idx = d_append_radio(gi, x, y);
	} else {
		UiDesign_SetText(name, sizeof(name),
			type == UI_FN_RINGPROGRESS ? "圆环" : UiForm_TypeName(type));
		id = d_unique_node_id(g_d.selView, UiForm_TypeName(type));
		if (!id) { d_status("内存不足"); return; }
		idx = UiDesign_AddNode(&g_d.doc, g_d.selView, type, parent, id, name);
		HeapFree(GetProcessHeap(), 0, id);
		if (idx >= 0) d_init_added_node(idx, parent, type, x, y);
	}
	if (idx < 0) { d_status("插入组件失败"); return; }
	if (type != UI_FN_RADIO) {
		int lp = d_layout_parent(idx);
		p = UiDesign_Node(&g_d.doc, lp);
		if (p && (p->type == UI_FN_ABSOLUTE || p->type == UI_FN_PANEL)) {
			UiRect pr = g_d.rects[lp];
			g_d.doc.nodes[idx].x = d_round4(x - pr.x - p->padding[0]);
			g_d.doc.nodes[idx].y = d_round4(y - pr.y - p->padding[1]);
		}
	}
	d_sel_single(idx);
	g_d.doc.dirty = 1;
	g_d.layoutReady = 0;
	d_undo_push();
	d_status("已插入组件 · Esc 退出插入工具");
}

static int d_tree_row_at(float x, float y)
{
	int i;
	float y0 = TOP_H + PALETTE_H + GAP + 30;
	float y1 = g_d.app->h - STATUS_H - GAP;
	if (x < 10 || x > 10 + g_d.leftW || y < y0 || y > y1) return -1;
	for (i = 0; i < g_d.treeRowN; i++)
		if (Ui_RectContains(g_d.treeRows[i].rc, x, y)) return i;
	return -1;
}

static int d_tree_child_pos(int parent, int child)
{
	int i;
	if (parent < 0 || parent >= g_d.doc.nodeCount) return 0;
	for (i = 0; i < g_d.doc.nodes[parent].childCount; i++)
		if (g_d.doc.nodes[parent].children[i] == child) return i;
	return g_d.doc.nodes[parent].childCount;
}

static void d_tree_drag_finish(void)
{
	int src = g_d.treeDragIdx, target = g_d.treeDropIdx;
	int mode = g_d.treeDropMode;
	int parent = -1, pos = 0;
	g_d.treeDragIdx = -1;
	g_d.treeDropIdx = -1;
	if (src >= 0 && target >= 0 && src != target) {
		UiFormNode *dn = &g_d.doc.nodes[target];
		int srcParent = g_d.doc.nodes[src].parent;
		int srcIsPage = srcParent >= 0 &&
			g_d.doc.nodes[srcParent].type == UI_FN_TABS;
		int srcIsRadio = g_d.doc.nodes[src].type == UI_FN_RADIO;
		if (mode == 1 && UiForm_IsContainer(dn->type)) {
			parent = target;
			pos = dn->childCount;
		} else {
			parent = dn->parent;
			pos = d_tree_child_pos(parent, target) + (mode == 2 ? 1 : 0);
		}
		if (srcIsPage && parent != srcParent) {
			d_status("页面只能在所属标签页内重排, 不能拖出或移入其他容器");
			UiApp_Invalidate(g_d.app);
			return;
		}
		if (srcIsRadio && parent != srcParent) {
			d_status("单选项只能在所属单选组内重排");
			UiApp_Invalidate(g_d.app);
			return;
		}
		if (!srcIsPage && parent >= 0 &&
		    g_d.doc.nodes[parent].type == UI_FN_TABS) {
			d_status("普通节点不能直接拖入标签页; 请用属性页“新增页”");
			UiApp_Invalidate(g_d.app);
			return;
		}
		if (parent >= 0 && !UiForm_CanParent(g_d.doc.nodes[parent].type,
		    g_d.doc.nodes[src].type)) {
			d_status("目标容器不能接收该组件");
			UiApp_Invalidate(g_d.app);
			return;
		}
		if (parent >= 0 && UiDesign_NodeMove(&g_d.doc, src, parent, pos)) {
			g_d.doc.dirty = 1;
			g_d.layoutReady = 0;
			d_undo_push();
			d_status(srcIsPage ? "页面顺序已调整" : "组件树层级已调整");
		}
	}
	UiApp_Invalidate(g_d.app);
}

void d_interaction_cancel(void)
{
	g_d.dragging = 0;
	g_d.dragHandle = 0;
	g_d.dragMoved = 0;
	g_d.dragClickNode = -1;
	g_d.dragReorderParent = g_d.dragReorderPos = -1;
	g_d.dragListN = 0;
	g_d.marquee = 0;
	g_d.snapX = g_d.snapY = 0;
	g_d.panning = 0;
	g_d.panelDrag = 0;
	g_d.propDrag = 0;
	g_d.treeDragIdx = -1;
	g_d.treeDropIdx = -1;
	g_d.treeDropMode = 0;
}

void d_mouse_down(float x, float y)
{
	UiFormNode *n;
	DCodeTab *tb;
	int hitNode, handle;
	float dx, dy;
	if (g_d.genPreview) return;
	if (!g_d.preview && d_code_visible()) {
		tb = d_code_active_tab();
		if (tb && UiCodeCompletion_Open(&tb->completion)) {
			if (UiCodeCompletion_MouseDown(&tb->completion, &g_d.app->ui)) return;
			UiCodeCompletion_Dismiss(&tb->completion, &g_d.app->ui);
			return;
		}
	}
	if (UiPopupManager_AnyOpen(&g_d.pm)) return;
	if (d_symbols_mouse_down(x, y)) return;
	if (g_d.symbolForm.focus >= 0 || g_d.symbolFocus) d_symbols_blur();
	g_d.dragClickNode = -1;
	if (g_d.preview) {
		if (g_d.instReady) UiDesign_MouseDown(&g_d.inst, x, y);
		return;
	}
	if (y >= TOP_H + PALETTE_H + GAP && y <= g_d.app->h - STATUS_H - GAP) {
		float lx = 10.0f + g_d.leftW;
		float rx = g_d.app->w - g_d.rightW - 10.0f;
		if (x >= lx && x <= lx + GAP) {
			g_d.panelDrag = 1;
			g_d.panelDragX = x;
			g_d.panelDragBase = g_d.leftW;
			return;
		}
		if (x >= rx - GAP && x <= rx) {
			g_d.panelDrag = 2;
			g_d.panelDragX = x;
			g_d.panelDragBase = g_d.rightW;
			return;
		}
	}
	if (d_code_hit(x, y)) {
		if (g_d.editActive) d_after_edit();
		g_d.codeFocusedMove = 1;
		return;
	}
	if (d_output_hit(x, y)) return;
	if (g_d.editActive) {
		UiId hit = Ui_HitTest(&g_d.app->ui, x, y);
		if (g_d.editMultiline) {
			if (hit == g_d.propOptionsForm.id) return;
		} else if (hit == g_d.propForm.fields[0].id) {
			UiInput_MouseDown(&g_d.propForm, hit, x);
			return;
		}
		d_after_edit();
	}
	{
		int tr = d_tree_row_at(x, y);
		if (tr >= 0) {
			int idx = g_d.treeRows[tr].idx;
			if (g_d.treeRows[tr].kind == DROW_RADIOGROUP) {
				d_sel_radio_group(g_d.treeRows[tr].group);
				g_d.treeDragIdx = -1;
				g_d.treeDropIdx = -1;
				return;
			}
			if (idx >= 0 && idx < g_d.doc.nodeCount &&
			    g_d.doc.nodes[idx].childCount > 0 &&
			    UiForm_IsContainer(g_d.doc.nodes[idx].type) &&
			    x < g_d.treeRows[tr].rc.x + 14.0f) {
				if (idx < g_d.treeCollapsedN)
					g_d.treeCollapsed[idx] = !g_d.treeCollapsed[idx];
				UiApp_Invalidate(g_d.app);
				return;
			}
			if (GetKeyState(VK_CONTROL) & 0x8000) d_sel_toggle(idx);
			else d_sel_single(idx);
			g_d.treeDragIdx = idx == d_view_root() ? -1 : idx;
			g_d.treeDropIdx = -1;
			g_d.treeDropMode = 1;
			return;
		}
	}
	if ((GetKeyState(VK_SHIFT) & 0x8000) && !g_d.editActive) {
		int i;
		for (i = 0; i < g_d.propN; i++) {
			DProp *p = &g_d.props[i];
			if (p->kind != DPK_FLOAT && p->kind != DPK_INT) continue;
			if (!Ui_RectContains(g_d.propRowRc[i], x, y)) continue;
			g_d.propDrag = 1;
			g_d.propDragKey = p->key;
			g_d.propDragX = x;
			g_d.propDragIsInt = p->kind == DPK_INT;
			g_d.propDragVal = p->kind == DPK_INT
				? (float)d_atoi(p->value) : (float)d_atof(p->value);
			d_status("数值拖动: 左右移动, Shift 已按下 (松开提交)");
			return;
		}
	}
	if (d_in_canvas(x, y) && (GetKeyState(VK_SPACE) & 0x8000)) {
		g_d.panning = 1;
		g_d.panStartX = x;
		g_d.panStartY = y;
		g_d.panBaseX = g_d.panX;
		g_d.panBaseY = g_d.panY;
		return;
	}
	if (g_d.insertType >= 0 && !d_in_canvas(x, y)) return;
	if (!d_to_design(x, y, &dx, &dy)) return;
	x = dx;
	y = dy;
	if (g_d.insertType >= 0) {
		d_layout_current();
		d_insert_at(x, y);
		return;
	}
	if (!g_d.layoutReady) d_layout_current();
	handle = -1;
	if (g_d.selKind == DSEL_NODE && g_d.selNode >= 0)
		handle = d_handle_at(g_d.selNode, x, y);
	if (handle >= 0) {
		n = d_selnode();
		if (n && n->parent >= 0) {
			UiRect vr = g_d.rects[g_d.selNode];
			g_d.dragging = 2;
			g_d.dragHandle = handle;
			g_d.dragStartX = x;
			g_d.dragStartY = y;
			g_d.dragNodeX = n->x;
			g_d.dragNodeY = n->y;
			/* FILL 节点的 w/h 不是实际尺寸; 首次拖动手柄即转 FIXED,
			 * 必须以画布矩形为基准, 否则会先跳到模型里的默认宽高. */
			g_d.dragNodeW = vr.w;
			g_d.dragNodeH = vr.h;
			g_d.dragMoved = 0;
		}
		return;
	}
	hitNode = UiForm_FindNodeAt(&g_d.doc, g_d.selView, g_d.rects, x, y);
	if (hitNode >= 0) {
		UiFormNode *p;
		UiFormNode *hn = &g_d.doc.nodes[hitNode];
		int additive = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
		{
			DWORD now = GetTickCount();
			int editable = hn->type == UI_FN_LABEL || hn->type == UI_FN_BUTTON ||
				hn->type == UI_FN_INPUT || hn->type == UI_FN_CHECKBOX ||
				hn->type == UI_FN_SWITCH || hn->type == UI_FN_RADIO;
			if (editable && !additive && hitNode == g_d.lastClickNode &&
			    now - g_d.lastClickTime < 400u) {
				g_d.lastClickNode = -1;
				d_sel_single(hitNode);
				d_inline_edit_start(hitNode, DK_N_TEXT);
				return;
			}
			g_d.lastClickNode = hitNode;
			g_d.lastClickTime = now;
		}
		if (hn->type == UI_FN_TABS && hn->childCount > 0) {
			int ti = d_tabs_item_at(hitNode, x, y);
			if (ti >= 0) {
				if (hn->selected != ti) {
					hn->selected = ti;
					g_d.doc.dirty = 1;
					g_d.layoutReady = 0;
					d_undo_push();
				}
				d_sel_single(hn->children[ti]);
				UiApp_Invalidate(g_d.app);
				return;
			}
		}
		{
			int dragNode = hitNode, gi = -1, lp;
			g_d.dragClickNode = -1;
			if (hn->type == UI_FN_RADIO && hn->radioGroupUid)
				gi = d_node_group_index(hitNode);
			if (gi >= 0 && !additive) {
				d_sel_radio_group(gi);
				dragNode = hitNode;
			} else if (additive) d_sel_toggle(hitNode);
			else if (d_sel_has(hitNode)) {
				g_d.selNode = hitNode;
				g_d.selKind = DSEL_NODE;
			} else d_sel_single(hitNode);
			n = &g_d.doc.nodes[dragNode];
			lp = d_layout_parent(dragNode);
			p = lp >= 0 ? &g_d.doc.nodes[lp] : NULL;
			/* 单选组仅在自由布局容器中整体拖动; 结构化容器里拖动会拆散成员. */
			if (p && dragNode != d_view_root() &&
			    (gi >= 0 ? d_parent_free(lp) : d_parent_free(lp) ||
			     p->type == UI_FN_ROW || p->type == UI_FN_COLUMN || p->type == UI_FN_GRID) &&
			    (gi >= 0 || d_sel_has(dragNode))) {
				g_d.dragging = 1;
				g_d.dragStartX = x;
				g_d.dragStartY = y;
				g_d.dragNodeX = n->x;
				g_d.dragNodeY = n->y;
				g_d.dragMoved = 0;
				d_drag_begin(dragNode);
			}
		}
		UiApp_Invalidate(g_d.app);
		return;
	}
	/* 空白: 框选 */
	if (!(GetKeyState(VK_CONTROL) & 0x8000)) d_sel_clear();
	g_d.marquee = 1;
	g_d.marqueeX0 = g_d.marqueeX1 = x;
	g_d.marqueeY0 = g_d.marqueeY1 = y;
	UiApp_Invalidate(g_d.app);
}

static void d_snap_move(UiFormNode *n, float *x, float *y)
{
	int idx = (int)(n - g_d.doc.nodes);
	int parent = d_layout_parent(idx);
	UiRect pr, inner, nr;
	float bestX = 4.0f, bestY = 4.0f;
	int i, k, count;
	if (parent < 0) return;
	pr = g_d.rects[parent];
	nr = g_d.rects[idx];
	d_inset(pr, g_d.doc.nodes[parent].padding, &inner);
	g_d.snapX = g_d.snapY = 0;
	count = d_layout_item_count(parent);
	for (i = 0; i < count; i++) {
		int ci = d_layout_item_at(parent, i);
		UiRect r;
		if (ci == idx || d_sel_has(ci) || d_has_selected_ancestor(ci)) continue;
		r = g_d.rects[ci];
		for (k = 0; k < 3; k++) {
			float tx = k == 0 ? r.x : (k == 1 ? r.x + r.w * 0.5f : r.x + r.w);
			float ty = k == 0 ? r.y : (k == 1 ? r.y + r.h * 0.5f : r.y + r.h);
			float ax[3] = { *x + inner.x, *x + inner.x + nr.w * 0.5f,
				*x + inner.x + nr.w };
			float ay[3] = { *y + inner.y, *y + inner.y + nr.h * 0.5f,
				*y + inner.y + nr.h };
			int a;
			for (a = 0; a < 3; a++) {
				float dx = ax[a] - tx;
				float dy = ay[a] - ty;
				if (fabsf_local(dx) < bestX) {
					bestX = fabsf_local(dx);
					*x -= dx;
					g_d.snapX = 1;
					g_d.snapLineX = tx;
				}
				if (fabsf_local(dy) < bestY) {
					bestY = fabsf_local(dy);
					*y -= dy;
					g_d.snapY = 1;
					g_d.snapLineY = ty;
				}
			}
		}
	}
	{
		float txs[3] = { inner.x, inner.x + inner.w * 0.5f, inner.x + inner.w };
		float tys[3] = { inner.y, inner.y + inner.h * 0.5f, inner.y + inner.h };
		for (k = 0; k < 3; k++) {
			float ax[3] = { *x + inner.x, *x + inner.x + nr.w * 0.5f,
				*x + inner.x + nr.w };
			float ay[3] = { *y + inner.y, *y + inner.y + nr.h * 0.5f,
				*y + inner.y + nr.h };
			int a;
			for (a = 0; a < 3; a++) {
				float dx = ax[a] - txs[k];
				float dy = ay[a] - tys[k];
				if (fabsf_local(dx) < bestX) {
					bestX = fabsf_local(dx);
					*x -= dx;
					g_d.snapX = 1;
					g_d.snapLineX = txs[k];
				}
				if (fabsf_local(dy) < bestY) {
					bestY = fabsf_local(dy);
					*y -= dy;
					g_d.snapY = 1;
					g_d.snapLineY = tys[k];
				}
			}
		}
	}
	*x = d_round4(*x);
	*y = d_round4(*y);
}

static int d_node_overflow(const UiFormNode *n)
{
	int idx = (int)(n - g_d.doc.nodes);
	int parent = d_layout_parent(idx);
	UiRect pr, inner, nr;
	if (!n || parent < 0) return 0;
	pr = g_d.rects[parent];
	d_inset(pr, g_d.doc.nodes[parent].padding, &inner);
	nr = g_d.rects[idx];
	return nr.x < inner.x - 1 || nr.y < inner.y - 1 ||
		nr.x + nr.w > inner.x + inner.w + 1 ||
		nr.y + nr.h > inner.y + inner.h + 1;
}

static void d_reorder_drag(UiFormNode *n, float dx, float dy)
{
	int idx = (int)(n - g_d.doc.nodes);
	int lp = d_layout_parent(idx), parent = n->parent;
	int type, steps, target, current = 0, i;
	if (lp < 0 || parent < 0 || parent != g_d.dragReorderParent) return;
	type = g_d.doc.nodes[lp].type;
	if (type != UI_FN_ROW && type != UI_FN_COLUMN && type != UI_FN_GRID) return;
	if (type == UI_FN_ROW || (type == UI_FN_GRID && fabsf_local(dx) >= fabsf_local(dy)))
		steps = (int)(dx / 32.0f);
	else steps = (int)(dy / 32.0f);
	target = g_d.dragReorderPos + steps;
	if (target < 0) target = 0;
	if (target >= g_d.doc.nodes[parent].childCount)
		target = g_d.doc.nodes[parent].childCount - 1;
	for (i = 0; i < g_d.doc.nodes[parent].childCount; i++)
		if (g_d.doc.nodes[parent].children[i] == idx) { current = i; break; }
	while (current < target && UiDesign_NodeMoveDown(&g_d.doc, idx)) current++;
	while (current > target && UiDesign_NodeMoveUp(&g_d.doc, idx)) current--;
}

void d_mouse_move(float x, float y)
{
	if (g_d.genPreview) return;
	if (!g_d.preview && d_code_visible()) {
		DCodeTab *ct = d_code_active_tab();
		if (ct) UiCodeCompletion_Hover(&ct->completion, &g_d.app->ui);
	}
	if (g_d.preview) {
		if (g_d.instReady) UiDesign_MouseMove(&g_d.inst, x, y);
		return;
	}
	if (g_d.codeFocusedMove) return;
	if (g_d.leftPage == 2 && g_d.symbolForm.drag >= 0) {
		UiInput_MouseMove(&g_d.symbolForm, x);
		return;
	}
	if (g_d.panelDrag) {
		float d = x - g_d.panelDragX;
		if (g_d.panelDrag == 1) {
			g_d.leftW = g_d.panelDragBase + d;
			if (g_d.leftW < 200.0f) g_d.leftW = 200.0f;
			if (g_d.leftW > 480.0f) g_d.leftW = 480.0f;
		} else {
			g_d.rightW = g_d.panelDragBase - d;
			if (g_d.rightW < 260.0f) g_d.rightW = 260.0f;
			if (g_d.rightW > 560.0f) g_d.rightW = 560.0f;
		}
		UiApp_Invalidate(g_d.app);
		return;
	}
	if (g_d.propDrag) {
		float dv = (x - g_d.propDragX) * (g_d.propDragIsInt ? 0.25f : 0.5f);
		char b[64];
		float v = g_d.propDragVal + dv;
		if (g_d.propDragIsInt) snprintf(b, sizeof(b), "%d", (int)(v + (v >= 0 ? 0.5f : -0.5f)));
		else d_fmt(b, sizeof(b), v);
		d_prop_apply_text(g_d.propDragKey, b);
		d_status(b);
		UiApp_Invalidate(g_d.app);
		return;
	}
	if (g_d.editActive) {
		if (!g_d.editMultiline) UiInput_MouseMove(&g_d.propForm, x);
		return;
	}
	if (g_d.panning) {
		g_d.panX = g_d.panBaseX + (x - g_d.panStartX);
		g_d.panY = g_d.panBaseY + (y - g_d.panStartY);
		UiApp_Invalidate(g_d.app);
		return;
	}
	if (g_d.treeDragIdx >= 0) {
		int tr = d_tree_row_at(x, y);
		if (tr < 0 || g_d.treeRows[tr].kind == DROW_RADIOGROUP) {
			g_d.treeDropIdx = -1;
		} else {
			UiRect rc = g_d.treeRows[tr].rc;
			float t = (y - rc.y) / (rc.h > 0 ? rc.h : 1.0f);
			g_d.treeDropIdx = g_d.treeRows[tr].idx;
			g_d.treeDropMode = t < 0.25f ? 0 : (t > 0.75f ? 2 : 1);
		}
		UiApp_Invalidate(g_d.app);
		return;
	}
	if (g_d.marquee) {
		g_d.marqueeX1 = (x - g_d.viewTx) / g_d.zoom;
		g_d.marqueeY1 = (y - g_d.viewTy) / g_d.zoom;
		UiApp_Invalidate(g_d.app);
		return;
	}
	if (g_d.dragging) {
			float dx = (x - g_d.viewTx) / g_d.zoom - g_d.dragStartX;
			float dy = (y - g_d.viewTy) / g_d.zoom - g_d.dragStartY;
			UiFormNode *n = d_selnode();
			int primary = g_d.selNode;
			if (!n && g_d.selKind == DSEL_RADIOGROUP) {
				primary = g_d.dragListN > 0 ? g_d.dragList[0].idx : -1;
				n = UiDesign_Node(&g_d.doc, primary);
			}
			if (!n) return;
			if (fabsf_local(dx) + fabsf_local(dy) > 1.5f) g_d.dragMoved = 1;
			if (g_d.dragging == 1) {
				int lp = d_layout_parent(primary);
				if (lp >= 0 && d_parent_free(lp)) {
				float nx = g_d.dragNodeX + dx, ny = g_d.dragNodeY + dy;
				float sdx, sdy;
				int i;
				d_snap_move(n, &nx, &ny);
				sdx = nx - g_d.dragNodeX;
				sdy = ny - g_d.dragNodeY;
				for (i = 0; i < g_d.dragListN; i++) {
					DDragItem *item = &g_d.dragList[i];
					UiFormNode *dn = UiDesign_Node(&g_d.doc, item->idx);
					if (!dn) continue;
					dn->x = item->x + sdx;
					dn->y = item->y + sdy;
				}
			} else d_reorder_drag(n, dx, dy);
		} else {
			/* 按抓取的手柄只改对应方向: 上下边只改高, 左右边只改宽,
			 * 左边/上边同时移动节点原点. 手柄编号见 d_handle_at. */
			int k = g_d.dragHandle;
			int left = (k == 0 || k == 3 || k == 5);
			int right = (k == 2 || k == 4 || k == 7);
			int top = (k == 0 || k == 1 || k == 2);
			int bottom = (k == 5 || k == 6 || k == 7);
			float nx = g_d.dragNodeX, ny = g_d.dragNodeY;
			float nw = g_d.dragNodeW, nh = g_d.dragNodeH;
			if (left) { nx += dx; nw -= dx; }
			else if (right) nw += dx;
			if (top) { ny += dy; nh -= dy; }
			else if (bottom) nh += dy;
			if (nw < 8.0f) {
				if (left) nx = g_d.dragNodeX + g_d.dragNodeW - 8.0f;
				nw = 8.0f;
			}
			if (nh < 8.0f) {
				if (top) ny = g_d.dragNodeY + g_d.dragNodeH - 8.0f;
				nh = 8.0f;
			}
			n->x = d_round4(nx);
			n->y = d_round4(ny);
			n->w = d_round4(nw);
			n->h = d_round4(nh);
			if (left || right) n->wMode = UI_FN_SIZE_FIXED;
			if (top || bottom) n->hMode = UI_FN_SIZE_FIXED;
			g_d.snapX = g_d.snapY = 0;
		}
		if (d_node_overflow(n))
			d_status("布局警告: 节点超出容器范围");
		g_d.doc.dirty = 1;
		g_d.layoutReady = 0;
		UiApp_Invalidate(g_d.app);
	}
}

void d_mouse_up(void)
{
	DCodeTab *tb = d_code_active_tab();
	if (g_d.genPreview) return;
	if (!g_d.preview && tb && d_code_visible() &&
	    UiCodeCompletion_MouseUp(&tb->completion, &g_d.app->ui, &tb->ce)) return;
	d_symbols_mouse_up();
	if (g_d.preview) {
		if (g_d.instReady) UiDesign_MouseUp(&g_d.inst);
		return;
	}
	if (g_d.codeFocusedMove) {
		g_d.codeFocusedMove = 0;
		return;
	}
	if (g_d.panelDrag) {
		g_d.panelDrag = 0;
		return;
	}
	{
		UiCodeEdit *ce = d_code_edit();
		if ((ce && g_d.app->ui.released == ce->ta.id) ||
		    (g_d.codeOutReady && g_d.app->ui.released == g_d.codeOut.ta.id))
			return;
	}
	if (g_d.treeDragIdx >= 0) {
		d_tree_drag_finish();
		return;
	}
	if (g_d.propDrag) {
		g_d.propDrag = 0;
		d_undo_push();
		d_status("数值已修改");
		return;
	}
	if (g_d.editActive) {
		if (!g_d.editMultiline) UiInput_MouseUp(&g_d.propForm);
		return;
	}
	if (g_d.panning) {
		g_d.panning = 0;
		return;
	}
	if (g_d.marquee) {
		UiRect r = Ui_Rect(
			g_d.marqueeX0 < g_d.marqueeX1 ? g_d.marqueeX0 : g_d.marqueeX1,
			g_d.marqueeY0 < g_d.marqueeY1 ? g_d.marqueeY0 : g_d.marqueeY1,
			fabsf_local(g_d.marqueeX1 - g_d.marqueeX0),
			fabsf_local(g_d.marqueeY1 - g_d.marqueeY0));
		int i;
		g_d.marquee = 0;
		if (r.w > 2.0f || r.h > 2.0f) {
			for (i = 0; i < g_d.doc.nodeCount; i++) {
				UiFormNode *nd = &g_d.doc.nodes[i];
				UiRect nr;
				if (nd->owner != g_d.selView || !nd->visible) continue;
				if (i == d_view_root()) continue;
				nr = g_d.rects[i];
				if (nr.x < r.x + r.w && nr.x + nr.w > r.x &&
				    nr.y < r.y + r.h && nr.y + nr.h > r.y) {
					int k, has = 0;
					for (k = 0; k < g_d.selSetN; k++)
						if (g_d.selSet[k] == i) has = 1;
					if (!has) d_sel_add(i);
					g_d.selNode = i;
				}
			}
			g_d.selKind = g_d.selSetN > 0 ? DSEL_NODE : DSEL_WINDOW;
		}
		UiApp_Invalidate(g_d.app);
		return;
	}
	if (g_d.dragging) {
		int moved = g_d.dragMoved;
		int clickNode = g_d.dragClickNode;
		g_d.dragging = 0;
		g_d.dragMoved = 0;
		g_d.dragClickNode = -1;
		g_d.dragListN = 0;
		g_d.snapX = g_d.snapY = 0;
		if (moved) d_undo_push();
		else if (clickNode >= 0) d_sel_single(clickNode);
		d_status(moved ? "布局已修改" : "已选中");
	}
}

float fabsf_local(float v) { return v < 0 ? -v : v; }

int d_key(UINT vk)
{
	int ctrl;
	ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
	if (g_d.genPreview) {
		if (vk == VK_ESCAPE) {
			g_d.genPreview = 0;
			UiApp_Invalidate(g_d.app);
		}
		return 1;
	}
	if (g_d.preview) {
		if (g_d.instReady && UiDesign_DialogIsOpen(&g_d.inst) &&
		    UiDialog_Key(&g_d.inst.dialog, &g_d.app->ui, vk))
			return 1;
		if (vk == VK_ESCAPE) {
			g_d.preview = 0;
			d_preview_shutdown();
			d_status("设计模式");
			return 1;
		}
		if (g_d.instReady && UiDesign_Key(&g_d.inst, vk)) return 1;
		return 0;
	}
	if (d_code_focused()) {
		DCodeTab *tb = d_code_active_tab();
		if (tb) {
			if (ctrl && vk == VK_SPACE)
				d_code_refresh_symbols(tb, UiFrame_Now(), 1);
			if (UiCodeCompletion_Key(&tb->completion, &g_d.app->ui,
			    &tb->ce, vk, (GetKeyState(VK_SHIFT) & 0x8000) != 0,
			    UiFrame_Now())) return 1;
		}
	}
	if (vk == VK_F6 && d_code_visible()) {
		if (g_d.symbolFocus || g_d.symbolForm.focus >= 0) {
			d_symbols_blur();
			if (d_code_edit()) Ui_SetFocusId(&g_d.app->ui, d_code_edit()->ta.id);
		} else d_symbols_focus_list();
		return 1;
	}
	if (d_symbols_key(vk)) return 1;
	if (!g_d.editActive && g_d.propColorReady &&
	    UiColorSelect_Key(&g_d.propColor, &g_d.pm, &g_d.app->ui, vk))
		return 1;
	if (!g_d.editActive && g_d.propColorBgReady &&
	    UiColorSelect_Key(&g_d.propColorBg, &g_d.pm, &g_d.app->ui, vk))
		return 1;
	if (!g_d.editActive && g_d.propRgReady &&
	    UiPopupManager_IsOpen(&g_d.pm, g_d.propRgSelect.id) &&
	    UiSelect_Key(&g_d.propRgSelect, &g_d.pm, &g_d.app->ui, vk)) {
		d_rg_combo_commit();
		return 1;
	}
	if (d_output_focused()) {
		int passthru = vk == VK_F5 || (ctrl && (vk == 'O' || vk == 'N' ||
			vk == 'G' || vk == 'Y' || vk == 'Z' || vk == 'S' || vk == 'B'));
		if (vk == VK_ESCAPE || vk == VK_F7) {
			g_d.codeShowOutput = 0;
			Ui_SetFocusId(&g_d.app->ui, UI_ID_NONE);
			UiApp_Invalidate(g_d.app);
			return 1;
		}
		if (!passthru) {
			UiCodeEdit_Key(&g_d.codeOut, &g_d.app->ui, vk);
			return 1;
		}
	}
	if (vk == VK_F5) { d_code_build(1); return 1; }
	if (ctrl && vk == 'B' && !(GetKeyState(VK_SHIFT) & 0x8000)) {
		d_code_build(0);
		return 1;
	}
	if (d_code_focused()) {
		UiCodeEdit *ce = d_code_edit();
		int passthru = vk == VK_F5 || (ctrl && (vk == 'O' || vk == 'N' ||
			vk == 'G'));
		if (vk == VK_ESCAPE || vk == VK_F7) {
			d_code_close();
			return 1;
		}
		if (ctrl && vk == 'S') {
			d_code_save();
			return 1;
		}
		if (!passthru && ce) {
			UiCodeEdit_Key(ce, &g_d.app->ui, vk);
			return 1;
		}
	}
	if (g_d.editActive) {
		if (vk == VK_ESCAPE) {
			d_edit_cancel();
			return 1;
		}
		if (vk == VK_TAB ||
		    (vk == VK_RETURN && !(GetKeyState(VK_SHIFT) & 0x8000))) {
			d_after_edit();
			return 1;
		}
		if (g_d.editMultiline)
			return UiTextArea_Key(&g_d.propOptionsForm, &g_d.app->ui, vk);
		return UiInput_Key(&g_d.propForm, g_d.app->hwnd, vk);
	}
	if (vk == VK_ESCAPE && g_d.insertType >= 0) {
		g_d.insertType = -1;
		d_status("选择工具");
		return 1;
	}
	/* 之后的命令都会改文档或换文档: 先收掉进行中的拖拽/框选/面板拖动,
	 * 否则残留的 dragList 索引会写到重建后的节点上. */
	d_interaction_cancel();
	if (ctrl && vk == 'S') {
		d_save_file((GetKeyState(VK_SHIFT) & 0x8000) ? 1 : 0);
		d_code_save_all();
		return 1;
	}
	if (ctrl && vk == 'O') { d_open_file(); return 1; }
	if (ctrl && vk == 'N') { d_new_doc(); return 1; }
	if (ctrl && vk == 'Z') {
		d_undo_command((GetKeyState(VK_SHIFT) & 0x8000) ? 1 : 0);
		return 1;
	}
	if (ctrl && vk == 'Y') { d_undo_command(1); return 1; }
	if (ctrl && vk == 'D') { d_dup_node(); return 1; }
	if (ctrl && vk == 'C') { d_copy_selection(); return 1; }
	if (ctrl && vk == 'X') { d_cut_selection(); return 1; }
	if (ctrl && vk == 'V') { d_paste(); return 1; }
	if (ctrl && vk == 'A') { d_select_all(); return 1; }
	if (vk == VK_F2 && g_d.selKind == DSEL_NODE && g_d.selNode >= 0) {
		d_inline_edit_start(g_d.selNode, DK_N_NAME);
		return 1;
	}
	if (ctrl && vk == 'G') { d_generate(); d_code_reload(); return 1; }
	if (ctrl && (GetKeyState(VK_SHIFT) & 0x8000) && vk == 'B') {
		d_generate_app();
		d_code_reload();
		return 1;
	}
	if (ctrl && (vk == '0' || vk == VK_NUMPAD0)) {
		g_d.zoom = 1.0f;
		g_d.panX = g_d.panY = 0;
		d_status("画布缩放已复位");
		return 1;
	}
	if (vk == VK_F7) {
		d_code_toggle();
		return 1;
	}
	if (vk == VK_DELETE) { d_del_selected(); return 1; }
	if (g_d.selKind == DSEL_RADIOGROUP) {
		int step = (GetKeyState(VK_SHIFT) & 0x8000) ? 8 : 1;
		int count = d_rg_member_count(g_d.selRadioGroup);
		int lp = d_layout_parent(d_rg_member_at(g_d.selRadioGroup, 0));
		float dx = 0, dy = 0;
		if (lp >= 0 && d_parent_free(lp) && count > 0) {
			if (vk == VK_LEFT) dx = -(float)step;
			else if (vk == VK_RIGHT) dx = (float)step;
			else if (vk == VK_UP) dy = -(float)step;
			else if (vk == VK_DOWN) dy = (float)step;
			else return 0;
			d_translate_layout_node(d_rg_member_at(g_d.selRadioGroup, 0), dx, dy);
			goto moved;
		}
	}
	if (g_d.selKind == DSEL_NODE && g_d.selNode >= 0) {
		UiFormNode *n = d_selnode();
		int step = (GetKeyState(VK_SHIFT) & 0x8000) ? 8 : 1;
		{
			int lp = n ? d_layout_parent(g_d.selNode) : -1;
			if (n && lp >= 0 && d_parent_free(lp)) {
				if (vk == VK_LEFT) { d_translate_layout_node(g_d.selNode, -(float)step, 0); goto moved; }
				if (vk == VK_RIGHT) { d_translate_layout_node(g_d.selNode, (float)step, 0); goto moved; }
				if (vk == VK_UP) { d_translate_layout_node(g_d.selNode, 0, -(float)step); goto moved; }
				if (vk == VK_DOWN) { d_translate_layout_node(g_d.selNode, 0, (float)step); goto moved; }
			}
		}
	}
	return 0;
moved:
	g_d.doc.dirty = 1;
	g_d.layoutReady = 0;
	d_undo_push();
	UiApp_Invalidate(g_d.app);
	return 1;
}

int d_chr(wchar_t ch)
{
	if (g_d.genPreview) return 0;
	if (g_d.preview) return g_d.instReady ? UiDesign_Char(&g_d.inst, ch) : 0;
	if (d_symbols_char(ch)) return 1;
	if (!g_d.editActive && g_d.propColorReady &&
	    UiColorSelect_Char(&g_d.propColor, &g_d.app->ui, ch))
		return 1;
	if (!g_d.editActive && g_d.propColorBgReady &&
	    UiColorSelect_Char(&g_d.propColorBg, &g_d.app->ui, ch))
		return 1;
	if (g_d.editActive) {
		if (g_d.editMultiline) return UiTextArea_Char(&g_d.propOptionsForm, &g_d.app->ui, ch);
		return UiInput_Char(&g_d.propForm, ch);
	}
	if (d_code_focused()) {
		DCodeTab *tb = d_code_active_tab();
		UiCodeEdit *ce = d_code_edit();
		if (!ce) return 0;
		if (!UiCodeEdit_Char(ce, &g_d.app->ui, ch)) return 0;
		if (tb) UiCodeCompletion_Char(&tb->completion, &g_d.app->ui,
			ce, ch, UiFrame_Now());
		return 1;
	}
	return 0;
}

void d_ime(void)
{
	if (g_d.preview) { if (g_d.instReady) UiDesign_OnIme(&g_d.inst); }
	else if (g_d.editActive) {
		if (g_d.editMultiline) UiTextArea_OnIme(&g_d.propOptionsForm, &g_d.app->ui);
		else UiInput_OnIme(&g_d.propForm);
	}
	else if (d_code_focused()) {
		DCodeTab *tb = d_code_active_tab();
		UiCodeEdit *ce = d_code_edit();
		if (tb) UiCodeCompletion_Ime(&tb->completion);
		if (ce) UiCodeEdit_OnIme(ce, &g_d.app->ui);
	}
	else if (g_d.leftPage == 2 && g_d.symbolForm.focus >= 0) d_symbols_ime();
	else {
		if (g_d.propColorReady) UiColorSelect_OnIme(&g_d.propColor, &g_d.app->ui);
		if (g_d.propColorBgReady) UiColorSelect_OnIme(&g_d.propColorBg, &g_d.app->ui);
	}
}

void d_blink(void)
{
	if (g_d.preview) { if (g_d.instReady) UiDesign_Blink(&g_d.inst); }
	else {
		if (g_d.editActive) {
			if (g_d.editMultiline) UiTextArea_Blink(&g_d.propOptionsForm, &g_d.app->ui);
			else UiInput_Blink(&g_d.propForm);
		}
		else if (d_code_focused()) {
			UiCodeEdit *ce = d_code_edit();
			if (ce) UiCodeEdit_Blink(ce, &g_d.app->ui);
		}
		else if (g_d.codeOutReady &&
		    g_d.app->ui.focusId == g_d.codeOut.ta.id) {
			UiCodeEdit_Blink(&g_d.codeOut, &g_d.app->ui);
		}
		else if (g_d.leftPage == 2 && g_d.symbolForm.focus >= 0)
			UiInput_Blink(&g_d.symbolForm);
		else {
			if (g_d.propColorReady) UiColorSelect_Blink(&g_d.propColor, &g_d.app->ui);
			if (g_d.propColorBgReady) UiColorSelect_Blink(&g_d.propColorBg, &g_d.app->ui);
		}
	}
}

int d_animating(UiApp *app, void *user)
{
	UiCodeEdit *ce;
	DCodeTab *tb;
	(void)app; (void)user;
	if (g_d.buildRunning) {
		d_code_build_poll();
		return 1;
	}
	if (g_d.preview && g_d.instReady) return UiDesign_Busy(&g_d.inst);
	ce = d_code_edit();
	tb = d_code_active_tab();
	if (d_code_focused() && ce && UiCodeEdit_Busy(ce)) return 1;
	if (tb && d_code_visible() && (tb->completion.pending ||
	    tb->indexDeadline > UiFrame_Now())) return 1;
	if (g_d.leftPage == 2 && d_code_visible() &&
	    UiScrollView_Busy(&g_d.symbolScroll)) return 1;
	if (g_d.editActive && g_d.editMultiline && UiTextArea_Busy(&g_d.propOptionsForm)) return 1;
	if (UiTooltip_Pending(&g_d.toolbarTip)) return 1;
	if (UiPopupManager_IsOpen(&g_d.pm, g_d.toolbarMenu.id)) return 1;
	if (!g_d.preview && g_d.propColorReady &&
	    UiColorSelect_IsOpen(&g_d.pm, &g_d.propColor))
		return 1;
	if (!g_d.preview && g_d.propColorBgReady &&
	    UiColorSelect_IsOpen(&g_d.pm, &g_d.propColorBg))
		return 1;
	if (!g_d.preview && g_d.propRgReady &&
	    (UiPopupManager_IsOpen(&g_d.pm, g_d.propRgSelect.id) ||
	     UiSelect_Busy(&g_d.propRgSelect)))
		return 1;
	return 0;
}

