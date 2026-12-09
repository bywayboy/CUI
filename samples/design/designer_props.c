/*
 * designer_props.c - 属性模型/单选组下拉/属性应用
 */
#include "design/designer_internal.h"

/* ── 属性模型 ───────────────────────────────────────────────────────── */

UiFormNode *d_selnode(void)
{
	return g_d.selNode >= 0 ? UiDesign_Node(&g_d.doc, g_d.selNode) : NULL;
}

int d_layout_parent(int idx)
{
	return UiForm_LayoutParent(&g_d.doc, idx);
}

/* ── 单选组元数据辅助 ──────────────────────────────────────────────── */

int d_rg_count(void)
{
	return g_d.doc.radioGroupCount;
}

UiFormRadioGroup *d_rg(int gi)
{
	return gi >= 0 ? UiDesign_RadioGroup(&g_d.doc, gi) : NULL;
}

int d_sel_radio_group_index(void)
{
	return g_d.selKind == DSEL_RADIOGROUP ? g_d.selRadioGroup : -1;
}

UiFormRadioGroup *d_selrg(void)
{
	return d_rg(d_sel_radio_group_index());
}

/* 节点所属单选组索引; 非 Radio 或未分组返回 -1. */
int d_node_group_index(int idx)
{
	return UiDesign_RadioGroupForNode(&g_d.doc, idx);
}

/* 选中项 Radio 的节点索引 (无选中返回 -1). */
int d_rg_selected_node(int gi)
{
	return UiDesign_RadioGroupSelectedNode(&g_d.doc, gi);
}

int d_rg_member_count(int gi)
{
	return UiDesign_RadioGroupMemberCount(&g_d.doc, gi);
}

int d_rg_member_at(int gi, int ordinal)
{
	return UiDesign_RadioGroupMemberAt(&g_d.doc, gi, ordinal);
}

int d_rg_member_parent(int gi)
{
	int n = d_rg_member_at(gi, 0);
	return n >= 0 ? g_d.doc.nodes[n].parent : -1;
}

/* ── 单选组下拉 (属性面板) ─────────────────────────────────────────── */

static unsigned d_rg_hash_str(unsigned h, const char *s)
{
	if (s) while (*s) { h ^= (unsigned char)*s++; h *= 16777619u; }
	return h * 16777619u;
}

static unsigned d_rg_hash_int(unsigned h, unsigned v)
{
	int k;
	for (k = 0; k < 4; k++) { h ^= (v >> (k * 8)) & 0xFFu; h *= 16777619u; }
	return h;
}

/* 组标签重名时附加 ID, 避免下拉出现无法区分的同名项. */
static int d_rg_label_dup(const UiFormRadioGroup *rg)
{
	const char *a = rg->name[0] ? rg->name : rg->id;
	int i;
	for (i = 0; i < g_d.doc.radioGroupCount; i++) {
		const UiFormRadioGroup *o = &g_d.doc.radioGroups[i];
		const char *b;
		if (o == rg || o->owner != rg->owner) continue;
		b = o->name[0] ? o->name : o->id;
		if (strcmp(a, b) == 0) return 1;
	}
	return 0;
}

static unsigned d_rg_combo_signature(int owner)
{
	unsigned h = 2166136261u;
	int i;
	h = d_rg_hash_int(h, (unsigned)owner);
	for (i = 0; i < g_d.doc.radioGroupCount; i++) {
		const UiFormRadioGroup *rg = &g_d.doc.radioGroups[i];
		if (rg->owner != owner) continue;
		h = d_rg_hash_int(h, rg->uid);
		h = d_rg_hash_str(h, rg->id);
		h = d_rg_hash_str(h, rg->name);
	}
	return h;
}

void d_rg_combo_clear(void)
{
	HeapFree(GetProcessHeap(), 0, g_d.propRgPool);
	HeapFree(GetProcessHeap(), 0, g_d.propRgItems);
	HeapFree(GetProcessHeap(), 0, g_d.propRgMap);
	g_d.propRgPool = NULL;
	g_d.propRgItems = NULL;
	g_d.propRgMap = NULL;
	g_d.propRgN = 0;
	g_d.propRgSigValid = 0;
}

static void d_rg_combo_build(int owner)
{
	UiSelect *s = &g_d.propRgSelect;
	int i, n = 1, total = (int)sizeof("未分组");
	char *p;
	unsigned k;
	d_rg_combo_clear();
	for (i = 0; i < g_d.doc.radioGroupCount; i++) {
		const UiFormRadioGroup *rg = &g_d.doc.radioGroups[i];
		const char *label;
		if (rg->owner != owner) continue;
		label = rg->name[0] ? rg->name : rg->id;
		n++;
		total += 1 + (int)strlen(label);
		if (d_rg_label_dup(rg))
			total += (int)strlen(" · ") + (int)strlen(rg->id);
	}
	g_d.propRgPool = (char *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)total);
	g_d.propRgItems = (const char **)HeapAlloc(GetProcessHeap(), 0,
		(SIZE_T)n * sizeof(*g_d.propRgItems));
	g_d.propRgMap = (int *)HeapAlloc(GetProcessHeap(), 0,
		(SIZE_T)n * sizeof(*g_d.propRgMap));
	if (!g_d.propRgPool || !g_d.propRgItems || !g_d.propRgMap) {
		d_rg_combo_clear();
		UiSelect_SetItems(s, NULL, 0);
		return;
	}
	p = g_d.propRgPool;
	memcpy(p, "未分组", sizeof("未分组"));
	g_d.propRgItems[0] = p;
	g_d.propRgMap[0] = -1;
	p += sizeof("未分组");
	k = 1;
	for (i = 0; i < g_d.doc.radioGroupCount; i++) {
		const UiFormRadioGroup *rg = &g_d.doc.radioGroups[i];
		const char *label;
		size_t len;
		if (rg->owner != owner) continue;
		label = rg->name[0] ? rg->name : rg->id;
		len = strlen(label);
		g_d.propRgItems[k] = p;
		g_d.propRgMap[k] = i;
		memcpy(p, label, len);
		p += len;
		if (d_rg_label_dup(rg)) {
			memcpy(p, " · ", 4);
			p += 4;
			len = strlen(rg->id);
			memcpy(p, rg->id, len);
			p += len;
		}
		*p++ = 0;
		k++;
	}
	g_d.propRgN = n;
	UiSelect_SetItems(s, g_d.propRgItems, n);
}

/* 按 owner 过滤并刷新项; 返回当前组成员对应的项下标. */
int d_rg_combo_index(int owner, int curGroup)
{
	unsigned sig;
	int i;
	if (!g_d.propRgSigValid || g_d.propRgOwner != owner) {
		d_rg_combo_build(owner);
		g_d.propRgOwner = owner;
		g_d.propRgSig = d_rg_combo_signature(owner);
		g_d.propRgSigValid = 1;
	} else {
		sig = d_rg_combo_signature(owner);
		if (sig != g_d.propRgSig) {
			d_rg_combo_build(owner);
			g_d.propRgSig = sig;
		}
	}
	if (curGroup < 0) return 0;
	for (i = 0; i < g_d.propRgN; i++)
		if (g_d.propRgMap[i] == curGroup) return i;
	return 0;
}

void d_rg_combo_commit(void)
{
	UiFormNode *n;
	int node = g_d.propRgNode;
	int idx, gi, old;
	if (!g_d.propRgReady || !g_d.propRgSelect.committed) return;
	g_d.propRgSelect.committed = 0;
	idx = g_d.propRgSelect.selected;
	if (node < 0 || node >= g_d.doc.nodeCount ||
	    g_d.selKind != DSEL_NODE || g_d.selNode != node)
		return;
	n = &g_d.doc.nodes[node];
	if (n->type != UI_FN_RADIO || idx < 0 || idx >= g_d.propRgN) return;
	gi = g_d.propRgMap[idx];
	old = d_node_group_index(node);
	if (gi == old) return;
	if (!UiDesign_RadioGroupAssign(&g_d.doc, node, gi)) {
		d_status("单选组不属于当前窗口");
		return;
	}
	d_undo_push();
	g_d.layoutReady = 0;
	d_status(gi >= 0 ? "已绑定单选组" : "已解除单选组");
	UiApp_Invalidate(g_d.app);
}

/* 组成员并集矩形 (仅可见且属于当前视图); 无可见成员返回 0. */
int d_rg_union_rect(int gi, UiRect *out)
{
	int i, count = d_rg_member_count(gi), got = 0;
	UiRect u = Ui_Rect(0, 0, 0, 0);
	if (!g_d.layoutReady || !out) return 0;
	for (i = 0; i < count; i++) {
		int ni = d_rg_member_at(gi, i);
		UiRect r;
		if (ni < 0 || ni >= g_d.doc.nodeCount) continue;
		if (g_d.doc.nodes[ni].owner != g_d.selView) continue;
		if (!g_d.doc.nodes[ni].visible) continue;
		r = g_d.rects[ni];
		if (r.w <= 0.0f && r.h <= 0.0f) continue;
		if (!got) { u = r; got = 1; }
		else {
			float x0 = u.x < r.x ? u.x : r.x;
			float y0 = u.y < r.y ? u.y : r.y;
			float x1 = u.x + u.w > r.x + r.w ? u.x + u.w : r.x + r.w;
			float y1 = u.y + u.h > r.y + r.h ? u.y + u.h : r.y + r.h;
			u = Ui_Rect(x0, y0, x1 - x0, y1 - y0);
		}
	}
	if (got && out) *out = u;
	return got;
}

/* 视图中唯一的单选组 ID. */
char *d_unique_rg_id(int view, const char *base)
{
	int i, n;
	size_t cap = strlen(base) + 32;
	char *out = (char *)HeapAlloc(GetProcessHeap(), 0, cap);
	if (!out) return NULL;
	for (n = 1; n < 10000; n++) {
		int used = 0;
		snprintf(out, cap, "%s%d", base, n);
		for (i = 0; i < d_rg_count(); i++) {
			UiFormRadioGroup *rg = d_rg(i);
			if (rg && rg->owner == view && strcmp(rg->id, out) == 0) {
				used = 1;
				break;
			}
		}
		if (!used) return out;
	}
	snprintf(out, cap, "%s", base);
	return out;
}

/* 组成员当前父容器中的起始位置与数量 (假设成员连续). */
int d_rg_block_span(int gi, int *parent, int *start, int *count)
{
	int p = d_rg_member_parent(gi);
	int i, n = d_rg_member_count(gi), s = -1, found = 0;
	if (p < 0 || p >= g_d.doc.nodeCount || n <= 0) return 0;
	for (i = 0; i < g_d.doc.nodes[p].childCount; i++) {
		int ci = g_d.doc.nodes[p].children[i];
		UiFormNode *cn = UiDesign_Node(&g_d.doc, ci);
		if (!cn || cn->type != UI_FN_RADIO) continue;
		if (d_node_group_index(ci) != gi) continue;
		if (s < 0) s = i;
		found++;
	}
	if (s < 0 || found != n) return 0;   /* 跨父容器时不做块移动 */
	if (parent) *parent = p;
	if (start) *start = s;
	if (count) *count = n;
	return 1;
}

/* 整组移动到父容器 newStart 位置 (保持成员相对顺序). */
static int d_rg_block_move_to(int gi, int newStart)
{
	int parent = -1, start = 0, count = 0, i, total;
	int *members;
	if (!d_rg_block_span(gi, &parent, &start, &count)) return 0;
	total = g_d.doc.nodes[parent].childCount;
	if (newStart > total - count) newStart = total - count;
	if (newStart < 0) newStart = 0;
	if (newStart == start) return 0;
	members = (int *)HeapAlloc(GetProcessHeap(), 0,
		(SIZE_T)count * sizeof(*members));
	if (!members) return 0;
	for (i = 0; i < count; i++) {
		members[i] = d_rg_member_at(gi, i);
		if (members[i] < 0) {
			HeapFree(GetProcessHeap(), 0, members);
			return 0;
		}
	}
	for (i = 0; i < count; i++)
		UiDesign_NodeMove(&g_d.doc, members[i], parent, newStart + i);
	HeapFree(GetProcessHeap(), 0, members);
	return 1;
}

int d_rg_block_move(int gi, int dir)
{
	int start = 0;
	if (!d_rg_block_span(gi, NULL, &start, NULL)) return 0;
	return d_rg_block_move_to(gi, start + (dir ? 1 : -1));
}

/* 删除所有成员后移除元数据. */
int d_del_radio_group(int gi)
{
	UiFormRadioGroup *rg = d_rg(gi);
	int i, n, parent = -1;
	if (!rg) return 0;
	parent = d_rg_member_parent(gi);
	n = d_rg_member_count(gi);
	for (i = 0; i < n; i++) {
		int ni = d_rg_member_at(gi, i);
		if (ni >= 0) UiDesign_NodeRemove(&g_d.doc, ni);
	}
	/* 元数据索引会因删除而前移; 按 uid 重新查找. */
	{
		unsigned uid = rg->uid;
		int at = UiDesign_RadioGroupFind(&g_d.doc, uid);
		if (at >= 0) UiDesign_RadioGroupRemove(&g_d.doc, at);
	}
	g_d.selRadioGroup = -1;
	g_d.selKind = DSEL_NODE;
	g_d.selNode = parent >= 0 ? parent : d_view_root();
	d_sel_clear();
	if (g_d.selNode >= 0) d_sel_add(g_d.selNode);
	g_d.doc.dirty = 1;
	g_d.layoutReady = 0;
	d_undo_push();
	d_status("已删除单选组");
	return 1;
}

int d_node_set_id(int idx, const char *id)
{
	UiFormNode *n = UiDesign_Node(&g_d.doc, idx);
	char *old;
	int gi, changed = 0;
	if (!n) return 0;
	old = d_strdup(n->id);
	if (!old) return 0;
	if (!UiDesign_SetString(&n->id, id)) {
		HeapFree(GetProcessHeap(), 0, old);
		return 0;
	}
	/* 单选组选中项使用稳定节点 ID, 重命名时同步. */
	gi = d_node_group_index(idx);
	if (gi >= 0) {
		UiFormRadioGroup *rg = d_rg(gi);
		if (rg && rg->selectedRadioId && strcmp(rg->selectedRadioId, old) == 0) {
			UiDesign_SetString(&rg->selectedRadioId, n->id);
			changed = 1;
		}
	}
	HeapFree(GetProcessHeap(), 0, old);
	return changed;
}

/* 参与布局的真实子项 (Radio 也是普通子项). */
int d_layout_item_count(int parent)
{
	const UiFormNode *p = UiDesign_Node(&g_d.doc, parent);
	int i, count = 0;
	if (!p) return 0;
	for (i = 0; i < p->childCount; i++) {
		const UiFormNode *n = UiDesign_Node(&g_d.doc, p->children[i]);
		if (n && n->visible) count++;
	}
	return count;
}

int d_layout_item_at(int parent, int pos)
{
	UiFormNode *p = UiDesign_Node(&g_d.doc, parent);
	int i, at = 0;
	if (!p || pos < 0) return -1;
	for (i = 0; i < p->childCount; i++) {
		UiFormNode *n = UiDesign_Node(&g_d.doc, p->children[i]);
		if (!n || !n->visible) continue;
		if (at++ == pos) return p->children[i];
	}
	return -1;
}

void d_translate_layout_node(int idx, float dx, float dy)
{
	UiFormNode *n = UiDesign_Node(&g_d.doc, idx);
	int i, gi;
	if (!n) return;
	gi = d_node_group_index(idx);
	if (gi >= 0) {
		int count = d_rg_member_count(gi);
		for (i = 0; i < count; i++) {
			UiFormNode *r = UiDesign_Node(&g_d.doc, d_rg_member_at(gi, i));
			if (!r) continue;
			r->x += dx;
			r->y += dy;
		}
		return;
	}
	n->x += dx;
	n->y += dy;
}

int d_sel_has(int idx)
{
	int i;
	for (i = 0; i < g_d.selSetN; i++)
		if (g_d.selSet[i] == idx) return 1;
	return 0;
}

int d_parent_free(int parent)
{
	if (parent < 0 || parent >= g_d.doc.nodeCount) return 0;
	return g_d.doc.nodes[parent].type == UI_FN_ABSOLUTE ||
		g_d.doc.nodes[parent].type == UI_FN_PANEL;
}

static int d_drag_append(int idx)
{
	UiFormNode *n = UiDesign_Node(&g_d.doc, idx);
	int k;
	if (!n || n->parent < 0 || !d_parent_free(d_layout_parent(idx))) return 0;
	for (k = 0; k < g_d.dragListN; k++)
		if (g_d.dragList[k].idx == idx) return 1;
	if (!d_reserve((void **)&g_d.dragList, &g_d.dragListCap,
	    g_d.dragListN + 1, sizeof(*g_d.dragList))) return 0;
	g_d.dragList[g_d.dragListN].idx = idx;
	g_d.dragList[g_d.dragListN].x = n->x;
	g_d.dragList[g_d.dragListN].y = n->y;
	g_d.dragListN++;
	return 1;
}

void d_drag_begin(int primary)
{
	int i;
	g_d.dragListN = 0;
	g_d.dragReorderParent = g_d.dragReorderPos = -1;
	if (g_d.selKind == DSEL_RADIOGROUP && g_d.selRadioGroup >= 0) {
		int count = d_rg_member_count(g_d.selRadioGroup);
		for (i = 0; i < count; i++)
			d_drag_append(d_rg_member_at(g_d.selRadioGroup, i));
	} else {
		for (i = 0; i < g_d.selSetN; i++) {
			int idx = g_d.selSet[i], k;
			int duplicate = 0;
			for (k = 0; k < i; k++)
				if (g_d.selSet[k] == idx) duplicate = 1;
			if (!duplicate) d_drag_append(idx);
		}
	}
	if (g_d.dragListN == 0) d_drag_append(primary);
	if (primary >= 0 && primary < g_d.doc.nodeCount) {
		UiFormNode *n = &g_d.doc.nodes[primary];
		g_d.dragReorderParent = n->parent;
		if (g_d.dragReorderParent >= 0) {
			UiFormNode *p = &g_d.doc.nodes[g_d.dragReorderParent];
			for (i = 0; i < p->childCount; i++)
				if (p->children[i] == primary) { g_d.dragReorderPos = i; break; }
		}
	}
}

void d_sel_clear(void)
{
	g_d.selSetN = 0;
}


static void d_tabs_reveal(int idx)
{
	while (idx >= 0 && idx < g_d.doc.nodeCount) {
		UiFormNode *n = &g_d.doc.nodes[idx];
		int p = n->parent;
		int i;
		if (p < 0) break;
		if (g_d.doc.nodes[p].type == UI_FN_TABS) {
			UiFormNode *pn = &g_d.doc.nodes[p];
			for (i = 0; i < pn->childCount; i++)
				if (pn->children[i] == idx) break;
			if (i < pn->childCount && pn->selected != i) {
				pn->selected = i;
				g_d.layoutReady = 0;
				g_d.doc.dirty = 1;
			}
		}
		idx = p;
	}
}

void d_sel_single(int idx)
{
	d_sel_clear();
	g_d.selRadioGroup = -1;
	if (idx >= 0) {
		d_sel_add(idx);
		g_d.selNode = idx;
		g_d.selKind = DSEL_NODE;
		d_tabs_reveal(idx);
	}
}

void d_sel_toggle(int idx)
{
	int i;
	g_d.selRadioGroup = -1;
	if (!d_sel_has(idx)) {
		d_sel_add(idx);
		g_d.selNode = idx;
		g_d.selKind = DSEL_NODE;
		d_tabs_reveal(idx);
		return;
	}
	for (i = 0; i < g_d.selSetN; i++)
		if (g_d.selSet[i] == idx) {
			int k;
			for (k = i + 1; k < g_d.selSetN; k++) g_d.selSet[k - 1] = g_d.selSet[k];
			g_d.selSetN--;
			break;
		}
	g_d.selNode = g_d.selSetN > 0 ? g_d.selSet[g_d.selSetN - 1] : -1;
}

/* 选中虚拟单选组行: 不占用 selNode/selSet. */
void d_sel_radio_group(int gi)
{
	d_sel_clear();
	g_d.selRadioGroup = gi;
	g_d.selNode = -1;
	g_d.selKind = DSEL_RADIOGROUP;
}

static void d_sel_prune(void)
{
	int i, n = 0;
	for (i = 0; i < g_d.selSetN; i++)
		if (g_d.selSet[i] >= 0 && g_d.selSet[i] < g_d.doc.nodeCount)
			g_d.selSet[n++] = g_d.selSet[i];
	g_d.selSetN = n;
	if (g_d.selNode >= g_d.doc.nodeCount) g_d.selNode = n > 0 ? g_d.selSet[n - 1] : -1;
}

static UiFormHost *d_selwindow(void)
{
	return g_d.selWin >= 0 ? UiDesign_Host(&g_d.doc, g_d.selWin) : NULL;
}

UiFormView *d_selview(void)
{
	return g_d.selView >= 0 ? UiDesign_View(&g_d.doc, g_d.selView) : NULL;
}

static UiFormGroup *d_selgroup(void)
{
	return g_d.selGroup >= 0 ? UiDesign_Group(&g_d.doc, g_d.selGroup) : NULL;
}

const char *d_size_mode(int m)
{
	switch (m) {
	case UI_FN_SIZE_AUTO: return "Auto";
	case UI_FN_SIZE_FILL: return "Fill";
	case UI_FN_SIZE_GROW: return "Grow";
	default: return "Fixed";
	}
}


static const char *d_group_name(int gi)
{
	if (gi < 0 || gi >= g_d.doc.groupCount) return "未分组";
	return g_d.doc.groups[gi].name;
}

static void d_prop_add(int key, int kind, const char *label, const char *val)
{
	DProp *p;
	if (!d_reserve((void **)&g_d.props, &g_d.propCap, g_d.propN + 1,
	    sizeof(*g_d.props))) return;
	if (!d_reserve((void **)&g_d.propRowRc, &g_d.propRowCap, g_d.propN + 1,
	    sizeof(*g_d.propRowRc))) return;
	p = &g_d.props[g_d.propN++];
	p->key = key;
	p->kind = kind;
	p->sec = g_d.propSection;
	p->label = label;
	p->valueRef = (kind == DPK_TEXT || kind == DPK_MULTILINE) ? val : NULL;
	UiDesign_SetText(p->value, sizeof(p->value), val ? val : "");
}

static void d_build_node_props(void);
static void d_build_props_batch(void);
static void d_cycle_node_key(int idx, int key);
static void d_apply_node_text(int idx, int key, const char *text);

const char *d_sec_title(int sec)
{
	static const char *titles[] = { "基本", "布局", "尺寸与位置", "内容", "事件", "输出" };
	if (sec < 0 || sec >= (int)(sizeof(titles) / sizeof(titles[0]))) return "";
	return titles[sec];
}

void d_build_props(void)
{
	char b[160];
	g_d.propN = 0;
	g_d.propSection = 0;
	if (g_d.selKind == DSEL_WINDOW) {
		UiFormHost *w = d_selwindow();
		if (!w) return;
		d_prop_add(DK_W_ID, DPK_TEXT, "ID", w->id);
		d_prop_add(DK_W_NAME, DPK_TEXT, "名称", w->name);
		d_prop_add(DK_W_TITLE, DPK_TEXT, "标题", w->title);
		d_prop_add(DK_W_THEME, DPK_ENUM, "主题", w->theme == UI_THEME_DARK ? "Dark" : "Light");
		g_d.propSection = 2;
		d_prop_add(DK_W_KIND, DPK_ENUM, "宿主类型",
			w->kind == UI_FH_DIALOG ? "Dialog" :
			(w->kind == UI_FH_PANEL ? "Panel" : "Window"));
		d_prop_add(DK_W_VIEW, DPK_ENUM, "挂载视图",
			w->view >= 0 && w->view < g_d.doc.viewCount
				? g_d.doc.views[w->view].name : "未挂载");
		d_prop_add(DK_W_GROUP, DPK_ENUM, "生成组", d_group_name(w->group));
		d_fmt(b, sizeof(b), w->w); d_prop_add(DK_W_W, DPK_FLOAT, "宽", b);
		d_fmt(b, sizeof(b), w->h); d_prop_add(DK_W_H, DPK_FLOAT, "高", b);
		d_fmt(b, sizeof(b), w->minW); d_prop_add(DK_W_MINW, DPK_FLOAT, "最小宽", b);
		d_fmt(b, sizeof(b), w->minH); d_prop_add(DK_W_MINH, DPK_FLOAT, "最小高", b);
		return;
	}
	if (g_d.selKind == DSEL_VIEW) {
		UiFormView *v = d_selview();
		if (!v) return;
		d_prop_add(DK_V_ID, DPK_TEXT, "ID", v->id);
		d_prop_add(DK_V_NAME, DPK_TEXT, "名称", v->name);
		g_d.propSection = 2;
		d_prop_add(DK_V_GROUP, DPK_ENUM, "生成组", d_group_name(v->group));
		d_fmt(b, sizeof(b), v->w); d_prop_add(DK_V_W, DPK_FLOAT, "设计宽", b);
		d_fmt(b, sizeof(b), v->h); d_prop_add(DK_V_H, DPK_FLOAT, "设计高", b);
		return;
	}
	if (g_d.selKind == DSEL_GROUP) {
		UiFormGroup *gr = d_selgroup();
		if (!gr) return;
		d_prop_add(DK_G_ID, DPK_TEXT, "ID", gr->id);
		d_prop_add(DK_G_NAME, DPK_TEXT, "名称", gr->name);
		g_d.propSection = 5;
		d_prop_add(DK_G_OUTC, DPK_TEXT, "输出 .c", gr->outputC);
		d_prop_add(DK_G_OUTH, DPK_TEXT, "输出 .h", gr->outputH);
		d_prop_add(DK_G_SYM, DPK_TEXT, "符号前缀", gr->symbolPrefix);
		return;
	}
	if (g_d.selKind == DSEL_RADIOGROUP) {
		UiFormRadioGroup *rg = d_selrg();
		int selNode;
		char selText[160];
		if (!rg) return;
		d_prop_add(DK_RG_ID, DPK_TEXT, "ID", rg->id);
		d_prop_add(DK_RG_NAME, DPK_TEXT, "名称", rg->name);
		d_prop_add(DK_RG_ENABLED, DPK_BOOL, "Enabled", rg->enabled ? "1" : "0");
		selNode = d_rg_selected_node(g_d.selRadioGroup);
		if (selNode >= 0)
			snprintf(selText, sizeof(selText), "%s · %s",
				g_d.doc.nodes[selNode].id, g_d.doc.nodes[selNode].text);
		else
			snprintf(selText, sizeof(selText), "无");
		d_prop_add(DK_RG_SELECTED, DPK_ENUM, "选中项", selText);
		snprintf(b, sizeof(b), "%d", d_rg_member_count(g_d.selRadioGroup));
		d_prop_add(DK_N_PAGECOUNT, DPK_READONLY, "成员数", b);
		g_d.propSection = 4;
		d_prop_add(DK_RG_CHANGE, DPK_TEXT, "OnChange",
			rg->onChange ? rg->onChange : "");
		return;
	}
	if (g_d.selKind == DSEL_NODE && g_d.selSetN > 1) {
		d_build_props_batch();
		return;
	}
	d_build_node_props();
}

static void d_build_node_props(void)
{
	char b[160];
	{
		UiFormNode *n = d_selnode();
		int layoutParent, freeParent, gridParent;
		if (!n) return;
		layoutParent = d_layout_parent(g_d.selNode);
		freeParent = layoutParent >= 0 &&
			(g_d.doc.nodes[layoutParent].type == UI_FN_ABSOLUTE ||
			 g_d.doc.nodes[layoutParent].type == UI_FN_PANEL);
		gridParent = layoutParent >= 0 &&
			g_d.doc.nodes[layoutParent].type == UI_FN_GRID;
		d_prop_add(DK_N_ID, DPK_TEXT, "ID", n->id);
		d_prop_add(DK_N_NAME, DPK_TEXT, "名称", n->name);
		d_prop_add(DK_N_TYPE, DPK_READONLY, "类型", UiForm_TypeName(n->type));
		g_d.propSection = 2;
		if (n->parent >= 0 &&
		    (layoutParent < 0 || g_d.doc.nodes[layoutParent].type != UI_FN_TABS)) {
			d_fmt(b, sizeof(b), n->w); d_prop_add(DK_N_W, DPK_FLOAT, "宽", b);
			d_fmt(b, sizeof(b), n->h); d_prop_add(DK_N_H, DPK_FLOAT, "高", b);
		}
		if (freeParent) {
			d_fmt(b, sizeof(b), n->x); d_prop_add(DK_N_X, DPK_FLOAT, "X", b);
			d_fmt(b, sizeof(b), n->y); d_prop_add(DK_N_Y, DPK_FLOAT, "Y", b);
		}
		d_fmt(b, sizeof(b), n->margin[0]); d_prop_add(DK_N_MARGINL, DPK_FLOAT, "Margin L", b);
		d_fmt(b, sizeof(b), n->margin[1]); d_prop_add(DK_N_MARGINT, DPK_FLOAT, "Margin T", b);
		d_fmt(b, sizeof(b), n->margin[2]); d_prop_add(DK_N_MARGINR, DPK_FLOAT, "Margin R", b);
		d_fmt(b, sizeof(b), n->margin[3]); d_prop_add(DK_N_MARGINB, DPK_FLOAT, "Margin B", b);
		d_fmt(b, sizeof(b), n->minW); d_prop_add(DK_N_MINW, DPK_FLOAT, "最小宽 (0=无)", b);
		d_fmt(b, sizeof(b), n->maxW); d_prop_add(DK_N_MAXW, DPK_FLOAT, "最大宽 (0=无)", b);
		d_fmt(b, sizeof(b), n->minH); d_prop_add(DK_N_MINH, DPK_FLOAT, "最小高 (0=无)", b);
		d_fmt(b, sizeof(b), n->maxH); d_prop_add(DK_N_MAXH, DPK_FLOAT, "最大高 (0=无)", b);
		g_d.propSection = 1;
		if (UiForm_IsLayoutContainer(n->type)) {
			d_fmt(b, sizeof(b), n->padding[0]); d_prop_add(DK_N_PADL, DPK_FLOAT, "Padding L", b);
			d_fmt(b, sizeof(b), n->padding[1]); d_prop_add(DK_N_PADT, DPK_FLOAT, "Padding T", b);
			d_fmt(b, sizeof(b), n->padding[2]); d_prop_add(DK_N_PADR, DPK_FLOAT, "Padding R", b);
			d_fmt(b, sizeof(b), n->padding[3]); d_prop_add(DK_N_PADB, DPK_FLOAT, "Padding B", b);
		}
		if (n->type == UI_FN_COLUMN || n->type == UI_FN_ROW ||
		    n->type == UI_FN_SCROLL) {
			d_fmt(b, sizeof(b), n->gap); d_prop_add(DK_N_GAP, DPK_FLOAT, "Gap", b);
		}
		if (n->type == UI_FN_PANEL || n->type == UI_FN_IMAGE) {
			d_fmt(b, sizeof(b), n->radius);
			d_prop_add(DK_N_RADIUS, DPK_FLOAT, "圆角", b);
		}
		if (n->type == UI_FN_GRID) {
			snprintf(b, sizeof(b), "%d", n->gridCols);
			d_prop_add(DK_N_GRIDCOLS, DPK_INT, "Grid Cols", b);
			snprintf(b, sizeof(b), "%d", n->gridRows);
			d_prop_add(DK_N_GRIDROWS, DPK_INT, "Grid Rows (0=自动)", b);
			d_fmt(b, sizeof(b), n->gridRowGap);
			d_prop_add(DK_N_GRIDROWGAP, DPK_FLOAT, "Row Gap", b);
			d_fmt(b, sizeof(b), n->gridColGap);
			d_prop_add(DK_N_GRIDCOLGAP, DPK_FLOAT, "Col Gap", b);
			d_prop_add(DK_N_GRIDCOLTRACKS, DPK_TEXT, "列宽",
				n->gridColTracks);
		} else if (gridParent) {
			snprintf(b, sizeof(b), "%d", n->gridRow);
			d_prop_add(DK_N_GRIDROW, DPK_INT, "Grid Row", b);
			snprintf(b, sizeof(b), "%d", n->gridCol);
			d_prop_add(DK_N_GRIDCOL, DPK_INT, "Grid Col", b);
			snprintf(b, sizeof(b), "%d", n->colSpan);
			d_prop_add(DK_N_COLSPAN, DPK_INT, "Col Span", b);
			snprintf(b, sizeof(b), "%d", n->rowSpan);
			d_prop_add(DK_N_ROWSPAN, DPK_INT, "Row Span", b);
		}
		g_d.propSection = 3;
		switch (n->type) {
		case UI_FN_LABEL:
			d_prop_add(DK_N_TEXT, DPK_TEXT, "Text", n->text);
			d_prop_add(DK_N_TEXTALIGN, DPK_ENUM, "水平对齐",
				n->textAlign == UI_FN_ALIGN_CENTER ? "Center" :
				(n->textAlign == UI_FN_ALIGN_END ? "End" : "Start"));
			d_prop_add(DK_N_TEXTVALIGN, DPK_ENUM, "垂直对齐",
				n->textVAlign == UI_FN_VALIGN_CENTER ? "Center" :
				(n->textVAlign == UI_FN_VALIGN_BOTTOM ? "Bottom" : "Top"));
			d_prop_add(DK_N_ENABLED, DPK_BOOL, "Enabled", n->enabled ? "1" : "0");
			break;
		case UI_FN_BUTTON:
			d_prop_add(DK_N_TEXT, DPK_TEXT, "Text", n->text);
			d_prop_add(DK_N_VARIANT, DPK_ENUM, "Variant",
				n->variant == 2 ? "Danger" : (n->variant == 1 ? "Primary" : "Default"));
			d_prop_add(DK_N_ENABLED, DPK_BOOL, "Enabled", n->enabled ? "1" : "0");
			break;
		case UI_FN_INPUT:
			d_prop_add(DK_N_TEXT, DPK_TEXT, "Text", n->text);
			d_prop_add(DK_N_HINT, DPK_TEXT, "Hint", n->hint);
			d_prop_add(DK_N_ENABLED, DPK_BOOL, "Enabled", n->enabled ? "1" : "0");
			break;
		case UI_FN_CHECKBOX:
		case UI_FN_SWITCH:
			d_prop_add(DK_N_TEXT, DPK_TEXT, "Text", n->text);
			d_prop_add(DK_N_CHECKED, DPK_BOOL, "Checked", n->checked ? "1" : "0");
			d_prop_add(DK_N_ENABLED, DPK_BOOL, "Enabled", n->enabled ? "1" : "0");
			break;
		case UI_FN_SLIDER:
			d_fmt(b, sizeof(b), n->value); d_prop_add(DK_N_VALUE, DPK_FLOAT, "Value", b);
			d_fmt(b, sizeof(b), n->valueMin); d_prop_add(DK_N_VALUEMIN, DPK_FLOAT, "最小值", b);
			d_fmt(b, sizeof(b), n->valueMax); d_prop_add(DK_N_VALUEMAX, DPK_FLOAT, "最大值", b);
			d_prop_add(DK_N_ENABLED, DPK_BOOL, "Enabled", n->enabled ? "1" : "0");
			break;
		case UI_FN_PROGRESS:
			d_fmt(b, sizeof(b), n->value); d_prop_add(DK_N_VALUE, DPK_FLOAT, "Value", b);
			d_fmt(b, sizeof(b), n->valueMin); d_prop_add(DK_N_VALUEMIN, DPK_FLOAT, "最小值", b);
			d_fmt(b, sizeof(b), n->valueMax); d_prop_add(DK_N_VALUEMAX, DPK_FLOAT, "最大值", b);
			break;
		case UI_FN_SELECT:
			d_prop_add(DK_N_OPTIONS, DPK_MULTILINE, "Options", n->options);
			snprintf(b, sizeof(b), "%d", n->selected);
			d_prop_add(DK_N_SELECTED, DPK_ENUM, "Selected", b);
			d_prop_add(DK_N_HINT, DPK_TEXT, "Hint", n->hint);
			d_prop_add(DK_N_ENABLED, DPK_BOOL, "Enabled", n->enabled ? "1" : "0");
			break;
		case UI_FN_RADIO: {
			int gi = d_node_group_index(g_d.selNode);
			UiFormRadioGroup *rg = d_rg(gi);
			int selNode = gi >= 0 ? d_rg_selected_node(gi) : -1;
			d_prop_add(DK_N_TEXT, DPK_TEXT, "Text", n->text);
			d_prop_add(DK_N_ENABLED, DPK_BOOL, "Enabled", n->enabled ? "1" : "0");
			d_prop_add(DK_N_RADIOGROUP, DPK_READONLY, "单选组",
				rg ? rg->name : "未分组");
			d_prop_add(DK_N_RADIOSELECTED, DPK_READONLY, "组选中项",
				selNode == g_d.selNode ? "是" : "否");
			break;
		}
		case UI_FN_IMAGE:
			d_prop_add(DK_N_SRC, DPK_TEXT, "图片路径/URL", n->src);
			d_prop_add(DK_N_FIT, DPK_ENUM, "缩放",
				n->fit == UI_IMG_FIT_COVER ? "Cover" :
				(n->fit == UI_IMG_FIT_STRETCH ? "Stretch" :
				(n->fit == UI_IMG_FIT_NONE ? "None" : "Contain")));
			d_prop_add(DK_N_TEXT, DPK_TEXT, "Text", n->text);
			break;
		case UI_FN_TABS:
			if (n->childCount > 0) {
				int sel = UiDesign_TabsSelectedPage(&g_d.doc, g_d.selNode);
				snprintf(b, sizeof(b), "%d/%d · %s", sel + 1, n->childCount,
					g_d.doc.nodes[n->children[sel]].name);
			} else {
				snprintf(b, sizeof(b), "无页");
			}
			d_prop_add(DK_N_SELECTED, DPK_ENUM, "当前页", b);
			snprintf(b, sizeof(b), "%d", n->childCount);
			d_prop_add(DK_N_PAGECOUNT, DPK_READONLY, "页数", b);
			d_prop_add(DK_N_ADDPAGE, DPK_ENUM, "页面操作", "＋ 新增页");
			d_prop_add(DK_N_VARIANT, DPK_ENUM, "页签样式",
				n->variant == 1 ? "Pill" : (n->variant == 2 ? "Card" : "Line"));
			d_prop_add(DK_N_TABANIM, DPK_ENUM, "切换动画",
				n->tabAnimAxis == 1 ? "横向" : (n->tabAnimAxis == 2 ? "纵向" : "关闭"));
			d_prop_add(DK_N_TABFADE, DPK_BOOL, "淡入淡出", n->tabAnimFade ? "1" : "0");
			d_prop_add(DK_N_TABREVERSE, DPK_BOOL, "反向", n->tabAnimReverse ? "1" : "0");
			d_fmt(b, sizeof(b), n->tabAnimMs);
			d_prop_add(DK_N_TABMS, DPK_FLOAT, "时长 (ms)", b);
			d_prop_add(DK_N_ENABLED, DPK_BOOL, "Enabled", n->enabled ? "1" : "0");
			break;
		case UI_FN_TEXTAREA:
			d_prop_add(DK_N_TEXT, DPK_TEXT, "Text", n->text);
			d_prop_add(DK_N_HINT, DPK_TEXT, "Hint", n->hint);
			d_prop_add(DK_N_READONLY, DPK_BOOL, "只读", n->readonly ? "1" : "0");
			d_prop_add(DK_N_ENABLED, DPK_BOOL, "Enabled", n->enabled ? "1" : "0");
			break;
		case UI_FN_DATEPICKER:
			d_prop_add(DK_N_MODE, DPK_ENUM, "模式", d_dp_mode_name(n->mode));
			d_prop_add(DK_N_HINT, DPK_TEXT, "Hint", n->hint);
			d_prop_add(DK_N_TEXT, DPK_TEXT, "起始值", n->text);
			if (n->mode >= 2)
				d_prop_add(DK_N_OPTIONS, DPK_TEXT, "结束值", n->options);
			d_prop_add(DK_N_ENABLED, DPK_BOOL, "Enabled", n->enabled ? "1" : "0");
			break;
		case UI_FN_COLORSEL:
			d_fmt_color(b, sizeof(b), n->color);
			d_prop_add(DK_N_COLOR, DPK_COLOR, "颜色", b);
			d_prop_add(DK_N_ENABLED, DPK_BOOL, "Enabled", n->enabled ? "1" : "0");
			break;
		case UI_FN_RINGPROGRESS:
			d_fmt(b, sizeof(b), n->value);
			d_prop_add(DK_N_VALUE, DPK_FLOAT, "进度 (0-1)", b);
			d_fmt(b, sizeof(b), n->ringMax);
			d_prop_add(DK_N_RINGMAX, DPK_FLOAT, "最大值", b);
			d_fmt(b, sizeof(b), n->ringWidth);
			d_prop_add(DK_N_RINGWIDTH, DPK_FLOAT, "环宽", b);
			d_prop_add(DK_N_TEXT, DPK_TEXT, "标题", n->text);
			d_prop_add(DK_N_HINT, DPK_TEXT, "单位", n->hint);
			d_prop_add(DK_N_CHECKED, DPK_BOOL, "圆角端点", n->checked ? "1" : "0");
			d_fmt_color(b, sizeof(b), n->color);
			d_prop_add(DK_N_COLOR, DPK_COLOR, "强调色", b);
			break;
		case UI_FN_QRCODE:
			d_prop_add(DK_N_TEXT, DPK_TEXT, "内容", n->text);
			d_prop_add(DK_N_ECC, DPK_ENUM, "纠错",
				n->ecc == UI_QR_ECC_L ? "L" : (n->ecc == UI_QR_ECC_Q ? "Q" :
				(n->ecc == UI_QR_ECC_H ? "H" : "M")));
			d_fmt_color(b, sizeof(b), n->color);
			d_prop_add(DK_N_COLOR, DPK_COLOR, "前景色", b);
			d_fmt_color(b, sizeof(b), n->bgColor);
			d_prop_add(DK_N_BGCOLOR, DPK_COLOR, "背景色", b);
			d_prop_add(DK_N_LOGOSRC, DPK_TEXT, "Logo 图片", n->logoSrc);
			d_fmt(b, sizeof(b), n->logoRatio);
			d_prop_add(DK_N_LOGORATIO, DPK_FLOAT, "Logo 比例", b);
			d_fmt(b, sizeof(b), n->qrPad);
			d_prop_add(DK_N_QRPAD, DPK_FLOAT, "留白 (模块)", b);
			d_prop_add(DK_N_ENABLED, DPK_BOOL, "Enabled", n->enabled ? "1" : "0");
			break;
		case UI_FN_MENU:
			d_prop_add(DK_N_TEXT, DPK_TEXT, "Text", n->text);
			d_prop_add(DK_N_OPTIONS, DPK_MULTILINE, "菜单项 (逗号, - 分隔线)", n->options);
			snprintf(b, sizeof(b), "%d", n->selected);
			d_prop_add(DK_N_SELECTED, DPK_ENUM, "Selected", b);
			d_prop_add(DK_N_ENABLED, DPK_BOOL, "Enabled", n->enabled ? "1" : "0");
			break;
		case UI_FN_NAVBAR:
			d_prop_add(DK_N_OPTIONS, DPK_MULTILINE, "导航项 (逗号)", n->options);
			snprintf(b, sizeof(b), "%d", n->selected);
			d_prop_add(DK_N_SELECTED, DPK_ENUM, "Selected", b);
			d_prop_add(DK_N_ENABLED, DPK_BOOL, "Enabled", n->enabled ? "1" : "0");
			break;
		case UI_FN_BUTTONGROUP:
			d_prop_add(DK_N_OPTIONS, DPK_MULTILINE, "按钮项 (逗号)", n->options);
			d_prop_add(DK_N_MODE, DPK_ENUM, "选择模式",
				n->mode == UI_BG_SINGLE ? "Single" :
				(n->mode == UI_BG_MULTI ? "Multi" : "Normal"));
			snprintf(b, sizeof(b), "%d", n->selected);
			d_prop_add(DK_N_SELECTED, DPK_ENUM, "Selected", b);
			d_prop_add(DK_N_VARIANT, DPK_ENUM, "Variant",
				n->variant == 2 ? "Danger" : (n->variant == 1 ? "Primary" : "Default"));
			d_prop_add(DK_N_ENABLED, DPK_BOOL, "Enabled", n->enabled ? "1" : "0");
			break;
		case UI_FN_PAGINATION:
			snprintf(b, sizeof(b), "%d", n->pageTotal);
			d_prop_add(DK_N_PAGETOTAL, DPK_INT, "总条数", b);
			snprintf(b, sizeof(b), "%d", n->pageSize);
			d_prop_add(DK_N_PAGESIZE, DPK_INT, "每页条数", b);
			d_fmt(b, sizeof(b), n->value);
			d_prop_add(DK_N_VALUE, DPK_FLOAT, "当前页", b);
			d_prop_add(DK_N_ENABLED, DPK_BOOL, "Enabled", n->enabled ? "1" : "0");
			break;
		case UI_FN_LOADING:
			d_prop_add(DK_N_TEXT, DPK_TEXT, "Text", n->text);
			break;
		case UI_FN_CODEEDIT:
			d_prop_add(DK_N_TEXT, DPK_MULTILINE, "Text", n->text);
			d_prop_add(DK_N_HINT, DPK_TEXT, "Hint", n->hint);
			d_prop_add(DK_N_SYNTAX, DPK_ENUM, "语法着色",
				n->syntax ? "C/C++" : "Off");
			d_prop_add(DK_N_READONLY, DPK_BOOL, "只读", n->readonly ? "1" : "0");
			d_prop_add(DK_N_ENABLED, DPK_BOOL, "Enabled", n->enabled ? "1" : "0");
			break;
		case UI_FN_MARKDOWN:
			d_prop_add(DK_N_TEXT, DPK_MULTILINE, "Markdown", n->text);
			break;
		case UI_FN_WEBVIEW:
			d_prop_add(DK_N_SRC, DPK_TEXT, "URL", n->src);
			break;
		default:
			break;
		}
		d_prop_add(DK_N_TIP, DPK_TEXT, "悬停提示", n->tip);
		if (n->type != UI_FN_TABS && n->parent >= 0 &&
		    g_d.doc.nodes[n->parent].type == UI_FN_TABS) {
			UiFormNode *tn = &g_d.doc.nodes[n->parent];
			int page = 0, i;
			for (i = 0; i < tn->childCount; i++)
				if (tn->children[i] == g_d.selNode) { page = i; break; }
			snprintf(b, sizeof(b), "%s · 第 %d 页", tn->name, page + 1);
			d_prop_add(DK_N_PAGECOUNT, DPK_READONLY, "所属页签", b);
			d_prop_add(DK_N_ADDPAGE, DPK_ENUM, "页面操作", "＋ 新增页");
		}
		g_d.propSection = 4;
		if (n->type == UI_FN_BUTTON || n->type == UI_FN_LABEL ||
		    n->type == UI_FN_IMAGE || n->type == UI_FN_PANEL)
			d_prop_add(DK_N_CLICK, DPK_TEXT, "OnClick", n->onClick);
		switch (n->type) {
		case UI_FN_INPUT: case UI_FN_CHECKBOX: case UI_FN_SWITCH:
		case UI_FN_SLIDER: case UI_FN_SELECT: case UI_FN_TEXTAREA:
		case UI_FN_DATEPICKER: case UI_FN_COLORSEL: case UI_FN_TABS:
		case UI_FN_MENU: case UI_FN_NAVBAR: case UI_FN_BUTTONGROUP:
		case UI_FN_PAGINATION: case UI_FN_CODEEDIT:
			d_prop_add(DK_N_CHANGE, DPK_TEXT, "OnChange", n->onChange);
			break;
		default:
			break;
		}
	}
}

/* 多选: 各节点属性键取交集 (ID/页面操作除外), 值显示锚点节点. */
static void d_build_props_batch(void)
{
	int save = g_d.selNode, i, j, keepN = 0, keepCap = 0, *keep = NULL;
	int out;
	g_d.selNode = g_d.selSet[0];
	g_d.propN = 0;
	g_d.propSection = 0;
	d_build_node_props();
	for (i = 0; i < g_d.propN; i++) {
		int key = g_d.props[i].key;
		if (key == DK_N_ID || key == DK_N_ADDPAGE) continue;
		if (d_reserve((void **)&keep, &keepCap, keepN + 1, sizeof(*keep)))
			keep[keepN++] = key;
	}
	for (i = 1; i < g_d.selSetN && keepN > 0; i++) {
		g_d.selNode = g_d.selSet[i];
		g_d.propN = 0;
		g_d.propSection = 0;
		d_build_node_props();
		for (j = 0; j < keepN; j++) {
			int k, found = 0;
			for (k = 0; k < g_d.propN; k++)
				if (g_d.props[k].key == keep[j]) { found = 1; break; }
			if (!found) { keep[j] = keep[--keepN]; j--; }
		}
	}
	g_d.selNode = save;
	g_d.propN = 0;
	g_d.propSection = 0;
	d_build_node_props();
	out = 0;
	for (i = 0; i < g_d.propN; i++) {
		int k, ok = 0;
		for (k = 0; k < keepN; k++)
			if (keep[k] == g_d.props[i].key) { ok = 1; break; }
		if (ok) g_d.props[out++] = g_d.props[i];
	}
	g_d.propN = out;
	HeapFree(GetProcessHeap(), 0, keep);
}

/* ── 属性修改 ───────────────────────────────────────────────────────── */

static void d_cycle_group(int dir)
{
	UiFormHost *w = d_selwindow();
	int g;
	if (!w) return;
	g = w->group;
	g += dir;
	if (g < -1) g = g_d.doc.groupCount - 1;
	if (g >= g_d.doc.groupCount) g = -1;
	w->group = g;
	g_d.doc.dirty = 1;
}

static void d_prop_cycle(int key)
{
	UiFormNode *n;
	UiFormHost *w;
	if (g_d.preview) return;
	n = d_selnode();
	w = d_selwindow();
	if (g_d.selKind == DSEL_WINDOW && w) {
		if (key == DK_W_KIND) w->kind = (w->kind + 1) % 3;
		else if (key == DK_W_VIEW) {
			int v = w->view + 1;
			if (v >= g_d.doc.viewCount) v = -1;
			w->view = v;
			if (v >= 0) g_d.selView = v;
			g_d.layoutReady = 0;
			d_preview_shutdown();
		} else if (key == DK_W_GROUP) d_cycle_group(1);
		else if (key == DK_W_THEME) w->theme = w->theme == UI_THEME_DARK ? UI_THEME_LIGHT : UI_THEME_DARK;
	} else if (g_d.selKind == DSEL_VIEW && d_selview()) {
		UiFormView *v = d_selview();
		if (key == DK_V_GROUP) {
			int g = v->group + 1;
			if (g >= g_d.doc.groupCount) g = -1;
			v->group = g;
		}
	} else if (g_d.selKind == DSEL_RADIOGROUP) {
		UiFormRadioGroup *rg = d_selrg();
		if (!rg) return;
		if (key == DK_RG_ENABLED) {
			rg->enabled = !rg->enabled;
		} else if (key == DK_RG_SELECTED) {
			int count = d_rg_member_count(g_d.selRadioGroup);
			int cur = d_rg_selected_node(g_d.selRadioGroup);
			int ord = -1, i, next = -1;
			for (i = 0; i < count; i++) {
				int mi = d_rg_member_at(g_d.selRadioGroup, i);
				if (cur < 0) { next = mi; break; }
				if (mi == cur) { ord = i; break; }
			}
			if (ord >= 0 && count > 1)
				next = d_rg_member_at(g_d.selRadioGroup, (ord + 1) % count);
			if (next >= 0)
				UiDesign_RadioGroupSetSelectedNode(&g_d.doc,
					g_d.selRadioGroup, next);
		}
		g_d.doc.dirty = 1;
		d_undo_push();
		UiApp_Invalidate(g_d.app);
		return;
	} else if (g_d.selKind == DSEL_NODE && n) {
		if (key == DK_N_ADDPAGE) {
			d_tabs_add_page();
			return;
		}
		if (g_d.selSetN > 1) {
			int i;
			for (i = 0; i < g_d.selSetN; i++)
				d_cycle_node_key(g_d.selSet[i], key);
		} else {
			d_cycle_node_key(g_d.selNode, key);
		}
	}
	g_d.doc.dirty = 1;
	d_undo_push();
	UiApp_Invalidate(g_d.app);
}

static void d_cycle_node_key(int idx, int key)
{
	UiFormNode *n = &g_d.doc.nodes[idx];
	{
		if (key == DK_N_WMODE) n->wMode = (n->wMode + 1) % 4;
		else if (key == DK_N_HMODE) n->hMode = (n->hMode + 1) % 4;
		else if (key == DK_N_ALIGN) n->align = (n->align + 1) % 3;
		else if (key == DK_N_TEXTALIGN) n->textAlign = (n->textAlign + 1) % 3;
		else if (key == DK_N_TEXTVALIGN) n->textVAlign = (n->textVAlign + 1) % 3;
		else if (key == DK_N_VARIANT) n->variant = (n->variant + 1) % 3;
		else if (key == DK_N_TABANIM) n->tabAnimAxis = (n->tabAnimAxis + 1) % 3;
		else if (key == DK_N_TABFADE) n->tabAnimFade = !n->tabAnimFade;
		else if (key == DK_N_TABREVERSE) n->tabAnimReverse = !n->tabAnimReverse;
		else if (key == DK_N_CHECKED) n->checked = !n->checked;
		else if (key == DK_N_ENABLED) n->enabled = !n->enabled;
		else if (key == DK_N_SELECTED) {
			if (n->type == UI_FN_TABS) {
				int cnt = UiDesign_TabsPageCount(&g_d.doc, idx);
				if (cnt > 0) {
					int sel = UiDesign_TabsSelectedPage(&g_d.doc, idx);
					UiDesign_TabsSetSelectedPage(&g_d.doc,
						idx, (sel + 1) % cnt);
				}
			} else {
				int cnt = d_option_count(n->options);
				if (cnt > 0) n->selected = (n->selected + 1) % cnt;
			}
		} else if (key == DK_N_MODE)
			n->mode = (n->mode + 1) % (n->type == UI_FN_BUTTONGROUP ? 3 : 4);
		else if (key == DK_N_FIT) n->fit = (n->fit + 1) % 4;
		else if (key == DK_N_SYNTAX) n->syntax = !n->syntax;
		else if (key == DK_N_READONLY) n->readonly = !n->readonly;
		else if (key == DK_N_ECC) {
			n->ecc = (n->ecc + 1) % 4;
			d_status("二维码纠错: L 7% / M 15% / Q 25% / H 30%");
		}
	}
}

void d_prop_apply_text(int key, const char *text)
{
	UiFormNode *n = d_selnode();
	UiFormHost *w = d_selwindow();
	UiFormGroup *gr = d_selgroup();
	if (g_d.selKind == DSEL_WINDOW && w) {
		if (key == DK_W_ID) UiDesign_SetString(&w->id, text);
		else if (key == DK_W_NAME) UiDesign_SetString(&w->name, text);
		else if (key == DK_W_TITLE) UiDesign_SetString(&w->title, text);
		else if (key == DK_W_W) w->w = (float)d_atof(text);
		else if (key == DK_W_H) w->h = (float)d_atof(text);
		else if (key == DK_W_MINW) w->minW = (float)d_atof(text);
		else if (key == DK_W_MINH) w->minH = (float)d_atof(text);
		d_autosize_window(w);
	} else if (g_d.selKind == DSEL_VIEW && d_selview()) {
		UiFormView *v = d_selview();
		if (key == DK_V_ID) UiDesign_SetString(&v->id, text);
		else if (key == DK_V_NAME) UiDesign_SetString(&v->name, text);
		else if (key == DK_V_W) v->w = (float)d_atof(text);
		else if (key == DK_V_H) v->h = (float)d_atof(text);
	} else if (g_d.selKind == DSEL_GROUP && gr) {
		if (key == DK_G_ID) UiDesign_SetString(&gr->id, text);
		else if (key == DK_G_NAME) UiDesign_SetString(&gr->name, text);
		else if (key == DK_G_OUTC) UiDesign_SetString(&gr->outputC, text);
		else if (key == DK_G_OUTH) UiDesign_SetString(&gr->outputH, text);
		else if (key == DK_G_SYM) UiDesign_SetString(&gr->symbolPrefix, text);
	} else if (g_d.selKind == DSEL_RADIOGROUP && d_selrg()) {
		UiFormRadioGroup *rg = d_selrg();
		if (key == DK_RG_ID) UiDesign_SetString(&rg->id, text);
		else if (key == DK_RG_NAME) UiDesign_SetString(&rg->name, text);
		else if (key == DK_RG_CHANGE) UiDesign_SetString(&rg->onChange, text);
	} else if (g_d.selKind == DSEL_NODE && n) {
		if (g_d.selSetN > 1) {
			int i;
			for (i = 0; i < g_d.selSetN; i++)
				d_apply_node_text(g_d.selSet[i], key, text);
		} else {
			d_apply_node_text(g_d.selNode, key, text);
		}
	}
	g_d.doc.dirty = 1;
	g_d.layoutReady = 0;
	d_doc_touch();
	if (g_d.app) UiApp_Invalidate(g_d.app);
}

static void d_apply_node_text(int idx, int key, const char *text)
{
	UiFormNode *n = &g_d.doc.nodes[idx];
	{
		if (key == DK_N_ID) d_node_set_id(idx, text);
		else if (key == DK_N_NAME) UiDesign_SetString(&n->name, text);
		else if (key == DK_N_W) n->w = (float)d_atof(text);
		else if (key == DK_N_H) n->h = (float)d_atof(text);
		else if (key == DK_N_GROW) n->grow = (float)d_atof(text);
		else if (key == DK_N_GAP) n->gap = (float)d_atof(text);
		else if (key == DK_N_RADIUS) n->radius = (float)d_atof(text);
		else if (key == DK_N_PADL) n->padding[0] = (float)d_atof(text);
		else if (key == DK_N_PADT) n->padding[1] = (float)d_atof(text);
		else if (key == DK_N_PADR) n->padding[2] = (float)d_atof(text);
		else if (key == DK_N_PADB) n->padding[3] = (float)d_atof(text);
		else if (key == DK_N_X) n->x = (float)d_atof(text);
		else if (key == DK_N_Y) n->y = (float)d_atof(text);
		else if (key == DK_N_MARGINL) n->margin[0] = (float)d_atof(text);
		else if (key == DK_N_MARGINT) n->margin[1] = (float)d_atof(text);
		else if (key == DK_N_MARGINR) n->margin[2] = (float)d_atof(text);
		else if (key == DK_N_MARGINB) n->margin[3] = (float)d_atof(text);
		else if (key == DK_N_TEXT) UiDesign_NodeSetText(n, text);
		else if (key == DK_N_HINT) UiDesign_NodeSetHint(n, text);
		else if (key == DK_N_OPTIONS) UiDesign_NodeSetOptions(n, text);
		else if (key == DK_N_VALUE) {
			n->value = (float)d_atof(text);
			if (n->type == UI_FN_RINGPROGRESS)
				n->value = d_clampf(n->value, 0.0f, 1.0f);
		}
		else if (key == DK_N_CLICK) UiDesign_SetString(&n->onClick, text);
		else if (key == DK_N_CHANGE) UiDesign_SetString(&n->onChange, text);
		else if (key == DK_N_GRIDCOLS) n->gridCols = d_atoi(text) > 0 ? d_atoi(text) : 1;
		else if (key == DK_N_GRIDROWS) n->gridRows = d_atoi(text) > 0 ? d_atoi(text) : 0;
		else if (key == DK_N_GRIDROW) n->gridRow = d_atoi(text);
		else if (key == DK_N_GRIDCOL) n->gridCol = d_atoi(text);
		else if (key == DK_N_GRIDROWGAP) n->gridRowGap = (float)d_atof(text);
		else if (key == DK_N_GRIDCOLGAP) n->gridColGap = (float)d_atof(text);
		else if (key == DK_N_GRIDCOLTRACKS) {
			int tn = d_track_count(text);
			UiDesign_SetString(&n->gridColTracks, text);
			if (tn > n->gridCols) n->gridCols = tn;
			d_status("列宽: 120 固定 / 1fr 弹性 / auto 随子项, 空=均分");
		}
		else if (key == DK_N_COLSPAN) n->colSpan = d_atoi(text) > 0 ? d_atoi(text) : 1;
		else if (key == DK_N_ROWSPAN) n->rowSpan = d_atoi(text) > 0 ? d_atoi(text) : 1;
		else if (key == DK_N_COLOR) n->color = d_parse_color(text, n->color);
		else if (key == DK_N_BGCOLOR) n->bgColor = d_parse_color(text, n->bgColor);
		else if (key == DK_N_LOGOSRC) {
			UiDesign_SetString(&n->logoSrc, text);
			if (n->logoSrc[0] && n->ecc < UI_QR_ECC_H)
				d_status("Logo 会遮挡码区, 建议纠错等级 H");
		}
		else if (key == DK_N_LOGORATIO) {
			float r = (float)d_atof(text);
			if (r < 0.0f) r = 0.0f;
			if (r > UI_QR_LOGO_RATIO_MAX) r = UI_QR_LOGO_RATIO_MAX;
			n->logoRatio = r;
		}
		else if (key == DK_N_QRPAD) {
			float p = (float)d_atof(text);
			if (p < 0.0f) p = 0.0f;
			if (p > UI_QR_PAD_MAX) p = UI_QR_PAD_MAX;
			n->qrPad = p;
		}
		else if (key == DK_N_RINGMAX) {
			float m = (float)d_atof(text);
			n->ringMax = m > 0.0f ? m : 100.0f;
		}
		else if (key == DK_N_RINGWIDTH) {
			float w = (float)d_atof(text);
			if (w < 2.0f) w = 2.0f;
			if (w > 64.0f) w = 64.0f;
			n->ringWidth = w;
		}
		else if (key == DK_N_TABMS) {
			float ms = (float)d_atof(text);
			if (ms < 0.0f) ms = 0.0f;
			if (ms > 2000.0f) ms = 2000.0f;
			n->tabAnimMs = ms;
		}
		else if (key == DK_N_SRC) UiDesign_SetString(&n->src, text);
		else if (key == DK_N_TIP) UiDesign_SetString(&n->tip, text);
		else if (key == DK_N_VALUEMIN) n->valueMin = (float)d_atof(text);
		else if (key == DK_N_VALUEMAX) n->valueMax = (float)d_atof(text);
		else if (key == DK_N_PAGETOTAL) {
			int t = d_atoi(text);
			n->pageTotal = t > 0 ? t : 0;
		}
		else if (key == DK_N_PAGESIZE) {
			int s = d_atoi(text);
			n->pageSize = s > 0 ? s : 10;
		}
		else if (key == DK_N_MINW) {
			float v = (float)d_atof(text);
			n->minW = v > 0.0f ? v : 0.0f;
		}
		else if (key == DK_N_MAXW) {
			float v = (float)d_atof(text);
			n->maxW = v > 0.0f ? v : 0.0f;
		}
		else if (key == DK_N_MINH) {
			float v = (float)d_atof(text);
			n->minH = v > 0.0f ? v : 0.0f;
		}
		else if (key == DK_N_MAXH) {
			float v = (float)d_atof(text);
			n->maxH = v > 0.0f ? v : 0.0f;
		}
	}
}

void d_prop_start_edit(int row)
{
	DProp *p;
	if (row < 0 || row >= g_d.propN) return;
	p = &g_d.props[row];
	if (p->kind == DPK_READONLY || p->kind == DPK_ENUM || p->kind == DPK_BOOL) {
		if (p->kind != DPK_READONLY) d_prop_cycle(p->key);
		return;
	}
	if (p->kind == DPK_COLOR) return;
	d_after_edit();
	g_d.editActive = 1;
	g_d.editKey = p->key;
	d_edit_set_orig(p->valueRef ? p->valueRef : p->value);
	g_d.editMultiline = p->kind == DPK_MULTILINE;
	if (g_d.editMultiline) {
		UiTextArea_SetTextUtf8(&g_d.propOptionsForm,
			p->valueRef ? p->valueRef : p->value);
		UiTextArea_SetCaret(&g_d.propOptionsForm, g_d.propOptionsForm.len);
		g_d.propOptionsForm.blinkOn = 1;
		Ui_SetFocusId(&g_d.app->ui, g_d.propOptionsForm.id);
		return;
	}
	g_d.propForm.focus = 0;
	g_d.propForm.blinkOn = 1;
	Edit_SetTextUtf8(UiInput_Edit(&g_d.propForm, 0),
		p->valueRef ? p->valueRef : p->value);
	if (g_d.app)
		UiIme_SetFocus(&g_d.app->ime, UiInput_Edit(&g_d.propForm, 0));
	Ui_SetFocusId(&g_d.app->ui, g_d.propForm.fields[0].id);
}

void d_inline_edit_start(int idx, int key)
{
	UiFormNode *n;
	if (idx < 0 || idx >= g_d.doc.nodeCount) return;
	n = &g_d.doc.nodes[idx];
	d_after_edit();
	g_d.editActive = 1;
	g_d.editInline = 1;
	g_d.editKey = key;
	d_edit_set_orig(key == DK_N_NAME ? n->name : n->text);
	g_d.editMultiline = 0;
	g_d.propForm.focus = 0;
	g_d.propForm.blinkOn = 1;
	Edit_SetTextUtf8(UiInput_Edit(&g_d.propForm, 0),
		key == DK_N_NAME ? n->name : n->text);
	if (g_d.app)
		UiIme_SetFocus(&g_d.app->ime, UiInput_Edit(&g_d.propForm, 0));
	Ui_SetFocusId(&g_d.app->ui, g_d.propForm.fields[0].id);
	UiApp_Invalidate(g_d.app);
}

void d_prop_apply_edit(void)
{
	char *text;
	if (!g_d.editActive) return;
	if (g_d.editMultiline)
		text = d_textarea_utf8_alloc(&g_d.propOptionsForm);
	else
		text = d_edit_utf8_alloc(UiInput_Edit(&g_d.propForm, 0));
	if (!text) return;
	/* 只在文本相对原值变化时写模型; 改回原值则回滚, 不留撤销记录. */
	if (!g_d.editOrig || strcmp(text, g_d.editOrig) != 0) {
		d_prop_apply_text(g_d.editKey, text);
		g_d.editApplied = 1;
	} else if (g_d.editApplied) {
		d_prop_apply_text(g_d.editKey, text);
		g_d.editApplied = 0;
	}
	HeapFree(GetProcessHeap(), 0, text);
}

