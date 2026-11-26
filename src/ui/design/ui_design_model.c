/*
 * ui_design_model.c - 设计器模型: 基础字段/组件类型/增删/单选项/Tabs 页
 * 所有函数只改 UiDesignDoc 内存模型, 不涉及 JSON/布局/绘制.
 */
#include "ui/design/ui_design_internal.h"

/* ── 基础 ───────────────────────────────────────────────────────────── */


int UiDesign_SetString(char **dst, const char *src)
{
	char *p;
	if (!dst) return 0;
	p = dn_strdup(src);
	if (!p) return 0;
	dn_free(*dst);
	*dst = p;
	return 1;
}

void UiDesign_SetText(char *dst, int cap, const char *src)
{
	int i = 0;
	if (!dst || cap <= 0) return;
	if (src) {
		while (src[i] && i < cap - 1) {
			dst[i] = src[i];
			i++;
		}
	}
	dst[i] = 0;
}

int UiDesign_NodeSetText(UiDesignNode *n, const char *text)
{
	return n ? UiDesign_SetString(&n->text, text) : 0;
}

int UiDesign_NodeSetHint(UiDesignNode *n, const char *hint)
{
	return n ? UiDesign_SetString(&n->hint, hint) : 0;
}

int UiDesign_NodeSetOptions(UiDesignNode *n, const char *options)
{
	return n ? UiDesign_SetString(&n->options, options) : 0;
}

void UiDesign_Init(UiDesignDoc *doc)
{
	if (!doc) return;
	memset(doc, 0, sizeof(*doc));
}

static void dn_free_node_strings(UiDesignNode *n)
{
	if (!n) return;
	dn_free(n->id);
	dn_free(n->name);
	dn_free(n->gridColTracks);
	dn_free(n->text);
	dn_free(n->hint);
	dn_free(n->options);
	dn_free(n->logoSrc);
	dn_free(n->src);
	dn_free(n->tip);
	dn_free(n->onClick);
	dn_free(n->onChange);
}

static void dn_free_view_strings(UiDesignView *v)
{
	if (!v) return;
	dn_free(v->id);
	dn_free(v->name);
}

static void dn_free_host_strings(UiDesignHost *h)
{
	if (!h) return;
	dn_free(h->id);
	dn_free(h->name);
	dn_free(h->title);
}

static void dn_free_group_strings(UiDesignGroup *g)
{
	if (!g) return;
	dn_free(g->id);
	dn_free(g->name);
	dn_free(g->outputC);
	dn_free(g->outputH);
	dn_free(g->symbolPrefix);
}

void dn_free_radio_group_strings(UiDesignRadioGroup *g)
{
	if (!g) return;
	dn_free(g->id);
	dn_free(g->name);
	dn_free(g->selectedRadioId);
	dn_free(g->onChange);
}

void UiDesign_Free(UiDesignDoc *doc)
{
	int i;
	if (!doc) return;
	for (i = 0; i < doc->nodeCount; i++) {
		dn_free(doc->nodes[i].children);
		dn_free_node_strings(&doc->nodes[i]);
	}
	for (i = 0; i < doc->groupCount; i++)
		dn_free_group_strings(&doc->groups[i]);
	for (i = 0; i < doc->radioGroupCount; i++)
		dn_free_radio_group_strings(&doc->radioGroups[i]);
	for (i = 0; i < doc->viewCount; i++)
		dn_free_view_strings(&doc->views[i]);
	for (i = 0; i < doc->hostCount; i++)
		dn_free_host_strings(&doc->hosts[i]);
	dn_free(doc->groups);
	dn_free(doc->radioGroups);
	dn_free(doc->views);
	dn_free(doc->hosts);
	dn_free(doc->nodes);
	dn_free(doc->name);
	dn_free(doc->path);
	memset(doc, 0, sizeof(*doc));
}

void UiDesign_NormalizeSizeModes(UiDesignDoc *doc)
{
	int i;
	if (!doc) return;
	for (i = 0; i < doc->nodeCount; i++) {
		UiDesignNode *n = &doc->nodes[i];
		if (n->wMode == UI_DN_SIZE_AUTO) {
			if (n->w <= 0.0f) n->w = UiDesign_DefaultW(n->type);
			n->wMode = UI_DN_SIZE_FIXED;
		} else if (n->wMode == UI_DN_SIZE_GROW) {
			n->wMode = UI_DN_SIZE_FILL;
		}
		if (n->hMode == UI_DN_SIZE_AUTO) {
			if (n->h <= 0.0f) n->h = UiDesign_DefaultH(n->type);
			n->hMode = UI_DN_SIZE_FIXED;
		} else if (n->hMode == UI_DN_SIZE_GROW) {
			n->hMode = UI_DN_SIZE_FILL;
		}
	}
}

/* ── 组件类型 ───────────────────────────────────────────────────────── */

static const struct {
	const char *name;
	float w, h;
	int container;
} kTypes[UI_DN_COUNT] = {
	{ "absolute", 320, 240, 1 },
	{ "column", 320, 240, 1 },
	{ "row", 320, 80, 1 },
	{ "grid", 320, 240, 1 },
	{ "panel", 240, 160, 1 },
	{ "label", 120, 20, 0 },
	{ "button", 96, 32, 0 },
	{ "input", 180, 34, 0 },
	{ "checkbox", 120, 24, 0 },
	{ "switch", 80, 28, 0 },
	{ "slider", 180, 28, 0 },
	{ "progress", 160, 10, 0 },
	{ "select", 180, 34, 0 },
	{ "image", 160, 100, 0 },
	{ "separator", 2, 2, 0 },
	{ "tabs", 320, 220, 1 },
	{ "textarea", 240, 120, 0 },
	{ "datepicker", 200, 34, 0 },
	{ "colorsel", 180, 34, 0 },
	{ "qrcode", 120, 120, 0 },
	{ "ringprogress", 160, 160, 0 },
	{ "radio", 120, 24, 0 },
	{ "scroll", 320, 240, 1 },
	{ "menu", 120, 32, 0 },
	{ "navbar", 200, 160, 0 },
	{ "buttongroup", 240, 32, 0 },
	{ "pagination", 240, 32, 0 },
	{ "loading", 240, 160, 0 },
	{ "codeedit", 320, 200, 0 },
	{ "markdown", 320, 240, 0 },
	{ "webview", 480, 320, 0 }
};

const char *UiDesign_TypeName(int type)
{
	if (type < 0 || type >= UI_DN_COUNT) return "?";
	return kTypes[type].name;
}

float UiDesign_DefaultW(int type)
{
	if (type < 0 || type >= UI_DN_COUNT) return 100.0f;
	return kTypes[type].w;
}

float UiDesign_DefaultH(int type)
{
	if (type < 0 || type >= UI_DN_COUNT) return 32.0f;
	return kTypes[type].h;
}

int UiDesign_IsContainer(int type)
{
	return type >= 0 && type < UI_DN_COUNT && kTypes[type].container;
}

int UiDesign_IsLayoutContainer(int type)
{
	return type == UI_DN_ABSOLUTE || type == UI_DN_COLUMN ||
		type == UI_DN_ROW || type == UI_DN_GRID || type == UI_DN_PANEL ||
		type == UI_DN_TABS || type == UI_DN_SCROLL;
}

int UiDesign_CanParent(int parentType, int childType)
{
	(void)childType;
	return UiDesign_IsContainer(parentType);
}

int UiDesign_LayoutParent(const UiDesignDoc *doc, int index)
{
	if (!doc || index < 0 || index >= doc->nodeCount) return -1;
	return doc->nodes[index].parent;
}

int UiDesign_TypeFromName(const char *name)
{
	int i;
	if (!name) return -1;
	for (i = 0; i < UI_DN_COUNT; i++)
		if (strcmp(name, kTypes[i].name) == 0) return i;
	return -1;
}

/* ── 模型增删 ───────────────────────────────────────────────────────── */

int UiDesign_OptionCount(const char *options)
{
	int count = 0;
	if (!options) return 0;
	for (;;) {
		const char *start = options, *end;
		while (*options && *options != ',') options++;
		end = options;
		while (start < end && (*start == ' ' || *start == '\t')) start++;
		while (end > start && (end[-1] == ' ' || end[-1] == '\t')) end--;
		if (start < end) count++;
		if (!*options) break;
		options++;
	}
	return count;
}

int UiDesign_OptionsUpdate(UiDesignOptions *opt, const char *options)
{
	char *cache, *storage, *p;
	const char **items;
	int count;
	if (!opt) return -1;
	if (!options) options = "";
	if (opt->cache && strcmp(options, opt->cache) == 0) return 0;
	count = UiDesign_OptionCount(options);
	if (count > opt->itemCap) {
		items = (const char **)dn_realloc(opt->items,
			(size_t)count * sizeof(*items));
		if (!items) return -1;
		opt->items = items;
		opt->itemCap = count;
	}
	cache = dn_strdup(options);
	storage = dn_strdup(options);
	if (!cache || !storage) {
		dn_free(cache);
		dn_free(storage);
		return -1;
	}
	p = storage;
	count = 0;
	while (*p) {
		char *start = p, *comma = p, *end;
		while (*comma && *comma != ',') comma++;
		end = comma;
		while (start < end && (*start == ' ' || *start == '\t')) start++;
		while (end > start && (end[-1] == ' ' || end[-1] == '\t')) end--;
		p = *comma == ',' ? comma + 1 : comma;
		if (start < end) {
			*end = 0;
			opt->items[count++] = start;
		}
	}
	dn_free(opt->cache);
	dn_free(opt->storage);
	opt->cache = cache;
	opt->storage = storage;
	opt->count = count;
	return 1;
}

void UiDesign_OptionsFree(UiDesignOptions *opt)
{
	if (!opt) return;
	dn_free(opt->cache);
	dn_free(opt->storage);
	dn_free(opt->items);
	memset(opt, 0, sizeof(*opt));
}

int dn_reserve(void **arr, int *cap, int need, size_t elem)
{
	int nc;
	void *np;
	if (need <= *cap) return 1;
	if (need < 0 || elem == 0 || (size_t)need > (size_t)-1 / elem) return 0;
	nc = *cap > 0 ? *cap : 8;
	while (nc < need) {
		if (nc > 0x3FFFFFFF) { nc = need; break; }
		nc *= 2;
	}
	if ((size_t)nc > (size_t)-1 / elem) return 0;
	np = dn_realloc(*arr, (size_t)nc * elem);
	if (!np) return 0;
	*arr = np;
	*cap = nc;
	return 1;
}

int UiDesign_AddGroup(UiDesignDoc *doc, const char *id, const char *name)
{
	UiDesignGroup *g;
	int idx;
	if (!doc || !dn_reserve((void **)&doc->groups, &doc->groupCap,
		doc->groupCount + 1, sizeof(UiDesignGroup))) return -1;
	idx = doc->groupCount++;
	g = &doc->groups[idx];
	memset(g, 0, sizeof(*g));
	if (!UiDesign_SetString(&g->id, id ? id : "group") ||
	    !UiDesign_SetString(&g->name, name ? name : id ? id : "分组") ||
	    !UiDesign_SetString(&g->outputC, "") ||
	    !UiDesign_SetString(&g->outputH, "")) {
		dn_free_group_strings(g);
		doc->groupCount--;
		return -1;
	}
	g->symbolPrefix = UiDesign_SymbolAlloc(g->id);
	if (!g->symbolPrefix) {
		dn_free_group_strings(g);
		doc->groupCount--;
		return -1;
	}
	return idx;
}

int UiDesign_AddView(UiDesignDoc *doc, const char *id, const char *name)
{
	UiDesignView *v;
	int idx;
	if (!doc || !dn_reserve((void **)&doc->views, &doc->viewCap,
		doc->viewCount + 1, sizeof(UiDesignView))) return -1;
	idx = doc->viewCount++;
	v = &doc->views[idx];
	memset(v, 0, sizeof(*v));
	if (!UiDesign_SetString(&v->id, id ? id : "view") ||
	    !UiDesign_SetString(&v->name, name ? name : id ? id : "视图")) {
		dn_free_view_strings(v);
		doc->viewCount--;
		return -1;
	}
	v->group = -1;
	v->w = 800.0f;
	v->h = 540.0f;
	v->root = -1;
	return idx;
}

int UiDesign_AddHost(UiDesignDoc *doc, const char *id, const char *name,
	int kind, int group)
{
	UiDesignHost *h;
	int idx;
	if (!doc || !dn_reserve((void **)&doc->hosts, &doc->hostCap,
		doc->hostCount + 1, sizeof(UiDesignHost))) return -1;
	idx = doc->hostCount++;
	h = &doc->hosts[idx];
	memset(h, 0, sizeof(*h));
	if (!UiDesign_SetString(&h->id, id ? id : "host") ||
	    !UiDesign_SetString(&h->name, name ? name : id ? id : "宿主") ||
	    !UiDesign_SetString(&h->title, name ? name : id ? id : "窗口")) {
		dn_free_host_strings(h);
		doc->hostCount--;
		return -1;
	}
	h->kind = kind == UI_DH_DIALOG ? UI_DH_DIALOG
		: (kind == UI_DH_PANEL ? UI_DH_PANEL : UI_DH_WINDOW);
	h->group = group;
	h->w = 800.0f;
	h->h = 540.0f;
	h->minW = 320.0f;
	h->minH = 240.0f;
	h->theme = UI_THEME_LIGHT;
	h->view = -1;
	return idx;
}

UiDesignNode *UiDesign_Node(UiDesignDoc *doc, int index)
{
	if (!doc || index < 0 || index >= doc->nodeCount) return NULL;
	return &doc->nodes[index];
}

UiDesignView *UiDesign_View(UiDesignDoc *doc, int index)
{
	if (!doc || index < 0 || index >= doc->viewCount) return NULL;
	return &doc->views[index];
}

UiDesignHost *UiDesign_Host(UiDesignDoc *doc, int index)
{
	if (!doc || index < 0 || index >= doc->hostCount) return NULL;
	return &doc->hosts[index];
}

UiDesignGroup *UiDesign_Group(UiDesignDoc *doc, int index)
{
	if (!doc || index < 0 || index >= doc->groupCount) return NULL;
	return &doc->groups[index];
}

int UiDesign_ViewRemove(UiDesignDoc *doc, int view)
{
	int *map;
	int i, j, keep = 0;
	if (!doc || view < 0 || view >= doc->viewCount) return 0;
	map = (int *)dn_alloc((size_t)doc->nodeCount * sizeof(int));
	if (!map) return 0;
	for (i = 0; i < doc->nodeCount; i++)
		map[i] = doc->nodes[i].owner == view ? -1 : keep++;
	/* 前移保留节点: newIndex 永远 <= oldIndex, 原地搬移安全. */
	j = 0;
	for (i = 0; i < doc->nodeCount; i++) {
		UiDesignNode *n = &doc->nodes[i];
		int k, w;
		if (map[i] < 0) {
			dn_free(n->children);
			dn_free_node_strings(n);
			n->children = NULL;
			n->options = NULL;
			continue;
		}
		if (j != i) doc->nodes[j] = *n;
		n = &doc->nodes[j];
		if (n->parent >= 0) {
			if (n->parent >= doc->nodeCount || map[n->parent] < 0)
				n->parent = -1;
			else n->parent = map[n->parent];
		}
		w = 0;
		for (k = 0; k < n->childCount; k++) {
			int c = n->children[k];
			if (c >= 0 && c < doc->nodeCount && map[c] >= 0)
				n->children[w++] = map[c];
		}
		n->childCount = w;
		if (n->owner > view) n->owner--;
		j++;
	}
	for (i = 0; i < doc->viewCount; i++) {
		if (doc->views[i].root >= 0 && doc->views[i].root < doc->nodeCount)
			doc->views[i].root = map[doc->views[i].root];
	}
	doc->nodeCount = j;
	dn_free_view_strings(&doc->views[view]);
	for (i = view + 1; i < doc->viewCount; i++)
		doc->views[i - 1] = doc->views[i];
	doc->viewCount--;
	/* RadioGroup 是文档级元数据: 丢弃属于被删视图的组, 其余 owner 前移. */
	for (i = doc->radioGroupCount - 1; i >= 0; i--) {
		UiDesignRadioGroup *rg = &doc->radioGroups[i];
		if (rg->owner == view) {
			int k;
			dn_free_radio_group_strings(rg);
			for (k = i + 1; k < doc->radioGroupCount; k++)
				doc->radioGroups[k - 1] = doc->radioGroups[k];
			doc->radioGroupCount--;
		} else if (rg->owner > view) {
			rg->owner--;
		}
	}
	for (i = 0; i < doc->hostCount; i++) {
		if (doc->hosts[i].view == view) doc->hosts[i].view = -1;
		else if (doc->hosts[i].view > view) doc->hosts[i].view--;
	}
	dn_free(map);
	doc->dirty = 1;
	return 1;
}

void UiDesign_NodeDetach(UiDesignDoc *doc, int index)
{
	UiDesignNode *n;
	int i, j;
	if (!doc || index < 0 || index >= doc->nodeCount) return;
	n = &doc->nodes[index];
	if (!n || n->parent < 0) return;
	{
		UiDesignNode *p = &doc->nodes[n->parent];
		for (i = 0; i < p->childCount; i++) {
			if (p->children[i] == index) {
				for (j = i + 1; j < p->childCount; j++)
					p->children[j - 1] = p->children[j];
				p->childCount--;
				break;
			}
		}
	}
	n->parent = -1;
}

/* ── RadioGroup 元数据 ─────────────────────────────────────────────── */

static int dn_group_count_at(const UiDesignDoc *doc, int index, unsigned uid,
	int owner)
{
	const UiDesignNode *n;
	int i, count;
	if (!doc || index < 0 || index >= doc->nodeCount) return 0;
	n = &doc->nodes[index];
	if (n->owner != owner) return 0;
	count = n->type == UI_DN_RADIO && n->radioGroupUid == uid ? 1 : 0;
	for (i = 0; i < n->childCount; i++)
		count += dn_group_count_at(doc, n->children[i], uid, owner);
	return count;
}

static int dn_group_at(const UiDesignDoc *doc, int index, unsigned uid,
	int owner, int *ordinal)
{
	const UiDesignNode *n;
	int i, found;
	if (!doc || index < 0 || index >= doc->nodeCount || *ordinal < 0)
		return -1;
	n = &doc->nodes[index];
	if (n->owner != owner) return -1;
	if (n->type == UI_DN_RADIO && n->radioGroupUid == uid) {
		if (*ordinal == 0) return index;
		(*ordinal)--;
	}
	for (i = 0; i < n->childCount; i++) {
		found = dn_group_at(doc, n->children[i], uid, owner, ordinal);
		if (found >= 0) return found;
	}
	return -1;
}

static int dn_group_first_visible(const UiDesignDoc *doc, int index,
	unsigned uid, int owner)
{
	const UiDesignNode *n;
	int i, found;
	if (!doc || index < 0 || index >= doc->nodeCount) return -1;
	n = &doc->nodes[index];
	if (n->owner != owner) return -1;
	if (n->type == UI_DN_RADIO && n->radioGroupUid == uid && n->visible)
		return index;
	for (i = 0; i < n->childCount; i++) {
		found = dn_group_first_visible(doc, n->children[i], uid, owner);
		if (found >= 0) return found;
	}
	return -1;
}

int dn_group_id_taken(const UiDesignDoc *doc, int owner, const char *id,
	int skip)
{
	int i;
	if (!doc || !id) return 0;
	for (i = 0; i < doc->radioGroupCount; i++) {
		if (i == skip || doc->radioGroups[i].owner != owner) continue;
		if (strcmp(doc->radioGroups[i].id, id) == 0) return 1;
	}
	return 0;
}

/* 解析用: 组 id 为空或重复时生成同视图内唯一 id (堆分配). */
char *dn_group_unique_id(const UiDesignDoc *doc, int owner,
	const char *base, int skip)
{
	size_t len = base && base[0] ? strlen(base) : 5;
	char *id = (char *)dn_alloc(len + 32);
	unsigned suffix = 0;
	if (!id) return NULL;
	if (!base || !base[0]) base = "group";
	for (;;) {
		if (suffix == 0) sprintf(id, "%s", base);
		else sprintf(id, "%s_%u", base, suffix);
		if (!dn_group_id_taken(doc, owner, id, skip)) return id;
		suffix++;
	}
}

int UiDesign_RadioGroupFind(const UiDesignDoc *doc, unsigned uid)
{
	int i;
	if (!doc || uid == 0) return -1;
	for (i = 0; i < doc->radioGroupCount; i++)
		if (doc->radioGroups[i].uid == uid) return i;
	return -1;
}

UiDesignRadioGroup *UiDesign_RadioGroup(UiDesignDoc *doc, int group)
{
	if (!doc || group < 0 || group >= doc->radioGroupCount) return NULL;
	return &doc->radioGroups[group];
}

static const UiDesignRadioGroup *dn_group_c(const UiDesignDoc *doc, int group)
{
	if (!doc || group < 0 || group >= doc->radioGroupCount) return NULL;
	return &doc->radioGroups[group];
}

int UiDesign_RadioGroupForNode(const UiDesignDoc *doc, int node)
{
	if (!doc || node < 0 || node >= doc->nodeCount) return -1;
	return UiDesign_RadioGroupFind(doc, doc->nodes[node].radioGroupUid);
}

int UiDesign_RadioGroupAdd(UiDesignDoc *doc, int view,
	const char *id, const char *name)
{
	UiDesignRadioGroup *g;
	unsigned uid;
	int idx;
	if (!doc || view < 0 || view >= doc->viewCount) return -1;
	if (!id || !id[0]) return -1;
	if (dn_group_id_taken(doc, view, id, -1)) return -1;
	if (!dn_reserve((void **)&doc->radioGroups, &doc->radioGroupCap,
		doc->radioGroupCount + 1, sizeof(UiDesignRadioGroup))) return -1;
	uid = doc->nextRadioGroupUid ? doc->nextRadioGroupUid : 1;
	while (UiDesign_RadioGroupFind(doc, uid) >= 0) uid++;
	idx = doc->radioGroupCount++;
	g = &doc->radioGroups[idx];
	memset(g, 0, sizeof(*g));
	if (!UiDesign_SetString(&g->id, id) ||
	    !UiDesign_SetString(&g->name, name ? name : id) ||
	    !UiDesign_SetString(&g->selectedRadioId, "") ||
	    !UiDesign_SetString(&g->onChange, "")) {
		dn_free_radio_group_strings(g);
		doc->radioGroupCount--;
		return -1;
	}
	g->uid = uid;
	g->owner = view;
	g->enabled = 1;
	doc->nextRadioGroupUid = uid + 1;
	doc->dirty = 1;
	return idx;
}

int UiDesign_RadioGroupRemove(UiDesignDoc *doc, int group)
{
	int i;
	if (!doc || group < 0 || group >= doc->radioGroupCount) return 0;
	{
		unsigned uid = doc->radioGroups[group].uid;
		for (i = 0; i < doc->nodeCount; i++)
			if (doc->nodes[i].radioGroupUid == uid)
				doc->nodes[i].radioGroupUid = 0;
	}
	dn_free_radio_group_strings(&doc->radioGroups[group]);
	for (i = group + 1; i < doc->radioGroupCount; i++)
		doc->radioGroups[i - 1] = doc->radioGroups[i];
	doc->radioGroupCount--;
	doc->dirty = 1;
	return 1;
}

int UiDesign_RadioGroupMemberCount(const UiDesignDoc *doc, int group)
{
	const UiDesignRadioGroup *g = dn_group_c(doc, group);
	if (!g || g->owner < 0 || g->owner >= doc->viewCount) return 0;
	if (doc->views[g->owner].root < 0) return 0;
	return dn_group_count_at(doc, doc->views[g->owner].root, g->uid, g->owner);
}

int UiDesign_RadioGroupMemberAt(const UiDesignDoc *doc, int group, int ordinal)
{
	const UiDesignRadioGroup *g = dn_group_c(doc, group);
	if (!g || g->owner < 0 || g->owner >= doc->viewCount ||
	    ordinal < 0) return -1;
	if (doc->views[g->owner].root < 0) return -1;
	return dn_group_at(doc, doc->views[g->owner].root, g->uid, g->owner,
		&ordinal);
}

int UiDesign_RadioGroupNormalize(UiDesignDoc *doc, int group)
{
	UiDesignRadioGroup *g = UiDesign_RadioGroup(doc, group);
	int idx = -1;
	if (!g || g->owner < 0 || g->owner >= doc->viewCount) return -1;
	if (g->selectedRadioId[0]) {
		idx = UiDesign_FindNode(doc, g->owner, g->selectedRadioId);
		if (idx >= 0 && doc->nodes[idx].type == UI_DN_RADIO &&
		    doc->nodes[idx].radioGroupUid == g->uid &&
		    doc->nodes[idx].visible)
			return 1;
	}
	idx = doc->views[g->owner].root >= 0
		? dn_group_first_visible(doc, doc->views[g->owner].root,
			g->uid, g->owner)
		: -1;
	if (idx >= 0)
		UiDesign_SetString(&g->selectedRadioId, doc->nodes[idx].id);
	else
		UiDesign_SetString(&g->selectedRadioId, "");
	return 1;
}

int UiDesign_RadioGroupSelectedNode(const UiDesignDoc *doc, int group)
{
	const UiDesignRadioGroup *g = dn_group_c(doc, group);
	int idx;
	if (!g || !g->selectedRadioId[0]) return -1;
	idx = UiDesign_FindNode(doc, g->owner, g->selectedRadioId);
	if (idx < 0 || doc->nodes[idx].type != UI_DN_RADIO ||
	    doc->nodes[idx].radioGroupUid != g->uid)
		return -1;
	return idx;
}

int UiDesign_RadioGroupSetSelectedNode(UiDesignDoc *doc, int group, int node)
{
	UiDesignRadioGroup *g = UiDesign_RadioGroup(doc, group);
	if (!g || node < 0 || node >= doc->nodeCount) return 0;
	if (doc->nodes[node].type != UI_DN_RADIO ||
	    doc->nodes[node].radioGroupUid != g->uid ||
	    doc->nodes[node].owner != g->owner)
		return 0;
	doc->dirty = 1;
	return UiDesign_SetString(&g->selectedRadioId, doc->nodes[node].id);
}

int UiDesign_RadioGroupAssign(UiDesignDoc *doc, int node, int group)
{
	UiDesignRadioGroup *g;
	UiDesignNode *n;
	unsigned uid;
	int oldGroup, newGroup;
	if (!doc || node < 0 || node >= doc->nodeCount) return 0;
	n = &doc->nodes[node];
	if (n->type != UI_DN_RADIO) return 0;
	oldGroup = UiDesign_RadioGroupForNode(doc, node);
	if (group < 0) {
		n->radioGroupUid = 0;
		if (oldGroup >= 0) {
			if (UiDesign_RadioGroupMemberCount(doc, oldGroup) == 0)
				UiDesign_RadioGroupRemove(doc, oldGroup);
			else
				UiDesign_RadioGroupNormalize(doc, oldGroup);
		}
		doc->dirty = 1;
		return 1;
	}
	g = UiDesign_RadioGroup(doc, group);
	if (!g || g->owner != n->owner) return 0;
	uid = g->uid;
	n->radioGroupUid = uid;
	if (oldGroup >= 0 && oldGroup != group) {
		if (UiDesign_RadioGroupMemberCount(doc, oldGroup) == 0)
			UiDesign_RadioGroupRemove(doc, oldGroup);
		else
			UiDesign_RadioGroupNormalize(doc, oldGroup);
	}
	newGroup = UiDesign_RadioGroupFind(doc, uid);
	if (newGroup >= 0) UiDesign_RadioGroupNormalize(doc, newGroup);
	doc->dirty = 1;
	return 1;
}

void UiDesign_NodeAddChild(UiDesignDoc *doc, int parent, int child)
{
	UiDesignNode *p;
	if (!doc || parent < 0 || child < 0 || parent >= doc->nodeCount ||
	    child >= doc->nodeCount) return;
	if (!UiDesign_CanParent(doc->nodes[parent].type, doc->nodes[child].type)) return;
	UiDesign_NodeDetach(doc, child);
	p = &doc->nodes[parent];
	if (!dn_reserve((void **)&p->children, &p->childCap,
		p->childCount + 1, sizeof(int))) return;
	p->children[p->childCount++] = child;
	doc->nodes[child].parent = parent;
}

int UiDesign_AddNode(UiDesignDoc *doc, int view, int type, int parent,
	const char *id, const char *name)
{
	UiDesignNode *n;
	int idx;
	if (!doc || type < 0 || type >= UI_DN_COUNT) return -1;
	if (parent < 0 && type == UI_DN_RADIO) return -1;
	if (parent >= 0 && (parent >= doc->nodeCount ||
	    !UiDesign_CanParent(doc->nodes[parent].type, type))) return -1;
	if (!doc || !dn_reserve((void **)&doc->nodes, &doc->nodeCap,
		doc->nodeCount + 1, sizeof(UiDesignNode))) return -1;
	if (type < 0 || type >= UI_DN_COUNT) type = UI_DN_LABEL;
	idx = doc->nodeCount++;
	n = &doc->nodes[idx];
	memset(n, 0, sizeof(*n));
	n->type = type;
	n->owner = view;
	n->parent = -1;
	n->visible = 1;
	n->enabled = 1;
	n->wMode = UI_DN_SIZE_FILL;
	n->hMode = UI_DN_SIZE_FIXED;
	n->w = UiDesign_DefaultW(type);
	n->h = UiDesign_DefaultH(type);
	n->align = UI_DN_ALIGN_START;
	n->textAlign = UI_DN_ALIGN_START;
	n->textVAlign = UI_DN_VALIGN_CENTER;
	n->gap = 8.0f;
	n->radius = type == UI_DN_IMAGE ? 6.0f : 8.0f;
	n->gridRows = 1;
	n->gridCols = 1;
	n->gridRow = -1;
	n->gridCol = -1;
	n->rowSpan = 1;
	n->colSpan = 1;
	n->value = 0.5f;
	if (type == UI_DN_PAGINATION) n->value = 0.0f;
	n->valueMin = 0.0f;
	n->valueMax = 1.0f;
	n->pageSize = 10;
	n->fit = UI_IMG_FIT_CONTAIN;
	n->syntax = 1;
	n->selected = type == UI_DN_TABS ? -1 : 0;
	n->color = type == UI_DN_QRCODE ? 0xFF000000u :
		(type == UI_DN_RINGPROGRESS ? 0xFF4F6FF3u : 0xFF3B82F6u);
	n->bgColor = 0xFFFFFFFFu;
	n->ringMax = 100.0f;
	n->ringWidth = 14.0f;
	if (type == UI_DN_RINGPROGRESS) n->checked = 1;
	n->ecc = UI_QR_ECC_M;
	n->logoRatio = UI_QR_LOGO_RATIO_DEFAULT;
	n->qrPad = UI_QR_PAD_DEFAULT;
	if (!UiDesign_SetString(&n->id, id ? id : "node") ||
	    !UiDesign_SetString(&n->name, name ? name : id ? id : "组件") ||
	    !UiDesign_SetString(&n->gridColTracks, "") ||
	    !UiDesign_SetString(&n->text, "") ||
	    !UiDesign_SetString(&n->hint, "") ||
	    !UiDesign_SetString(&n->options, "") ||
	    !UiDesign_SetString(&n->logoSrc, "") ||
	    !UiDesign_SetString(&n->src, "") ||
	    !UiDesign_SetString(&n->tip, "") ||
	    !UiDesign_SetString(&n->onClick, "") ||
	    !UiDesign_SetString(&n->onChange, "")) {
		dn_free_node_strings(n);
		doc->nodeCount--;
		return -1;
	}
	if (parent >= 0) UiDesign_NodeAddChild(doc, parent, idx);
	return idx;
}

static void dn_remove_subtree(UiDesignDoc *doc, int index)
{
	int i;
	UiDesignNode *n = UiDesign_Node(doc, index);
	if (!n) return;
	for (i = n->childCount - 1; i >= 0; i--)
		dn_remove_subtree(doc, n->children[i]);
	UiDesign_NodeDetach(doc, index);
}

static void dn_clear_group_uid(UiDesignDoc *doc, int index)
{
	UiDesignNode *n = UiDesign_Node(doc, index);
	int i;
	if (!n) return;
	n->radioGroupUid = 0;
	for (i = 0; i < n->childCount; i++)
		dn_clear_group_uid(doc, n->children[i]);
}

/* 删除子树并维护 RadioGroup 元数据: 清成员标记, 归一化选中项,
 * 组失去最后一个成员时删除组元数据. */
static void dn_remove_subtree_groups(UiDesignDoc *doc, int index)
{
	int *before;
	int g, count;
	if (!doc) return;
	count = doc->radioGroupCount;
	before = count > 0 ? (int *)dn_alloc((size_t)count * sizeof(int)) : NULL;
	if (count > 0 && !before) {
		dn_remove_subtree(doc, index);
		dn_clear_group_uid(doc, index);
		return;
	}
	for (g = 0; g < count; g++)
		before[g] = UiDesign_RadioGroupMemberCount(doc, g);
	dn_remove_subtree(doc, index);
	dn_clear_group_uid(doc, index);
	for (g = doc->radioGroupCount - 1; g >= 0 && g < count; g--) {
		int now = UiDesign_RadioGroupMemberCount(doc, g);
		if (before[g] > 0 && now == 0) {
			UiDesign_RadioGroupRemove(doc, g);
			continue;
		}
		if (now != before[g] ||
		    (doc->radioGroups[g].selectedRadioId[0] &&
		     UiDesign_RadioGroupSelectedNode(doc, g) < 0))
			UiDesign_RadioGroupNormalize(doc, g);
	}
	dn_free(before);
}

static UiDesignNode *dn_tabs_node(UiDesignDoc *doc, int tabs)
{
	UiDesignNode *n;
	if (!doc || tabs < 0 || tabs >= doc->nodeCount) return NULL;
	n = &doc->nodes[tabs];
	return n->type == UI_DN_TABS ? n : NULL;
}

static const UiDesignNode *dn_tabs_node_c(const UiDesignDoc *doc, int tabs)
{
	const UiDesignNode *n;
	if (!doc || tabs < 0 || tabs >= doc->nodeCount) return NULL;
	n = &doc->nodes[tabs];
	return n->type == UI_DN_TABS ? n : NULL;
}

static int dn_tabs_index_of_node(const UiDesignDoc *doc, int tabs, int node)
{
	const UiDesignNode *n = dn_tabs_node_c(doc, tabs);
	int i;
	if (!n || node < 0) return -1;
	for (i = 0; i < n->childCount; i++)
		if (n->children[i] == node) return i;
	return -1;
}

static int dn_tabs_selected_node(const UiDesignDoc *doc, int tabs)
{
	const UiDesignNode *n = dn_tabs_node_c(doc, tabs);
	int sel;
	if (!n || n->childCount <= 0) return -1;
	sel = n->selected;
	if (sel < 0 || sel >= n->childCount) sel = 0;
	return n->children[sel];
}

static void dn_tabs_select_node(UiDesignDoc *doc, int tabs, int node)
{
	UiDesignNode *n = dn_tabs_node(doc, tabs);
	int idx;
	if (!n) return;
	idx = dn_tabs_index_of_node(doc, tabs, node);
	if (idx >= 0) n->selected = idx;
	else UiDesign_TabsNormalize(doc, tabs);
}

int UiDesign_TabsPageCount(const UiDesignDoc *doc, int tabs)
{
	const UiDesignNode *n = dn_tabs_node_c(doc, tabs);
	return n ? n->childCount : -1;
}

int UiDesign_TabsPageAt(const UiDesignDoc *doc, int tabs, int page)
{
	const UiDesignNode *n = dn_tabs_node_c(doc, tabs);
	if (!n || page < 0 || page >= n->childCount) return -1;
	return n->children[page];
}

int UiDesign_TabsSelectedPage(const UiDesignDoc *doc, int tabs)
{
	const UiDesignNode *n = dn_tabs_node_c(doc, tabs);
	if (!n || n->childCount <= 0) return -1;
	if (n->selected < 0 || n->selected >= n->childCount) return 0;
	return n->selected;
}

int UiDesign_TabsSetSelectedPage(UiDesignDoc *doc, int tabs, int page)
{
	UiDesignNode *n = dn_tabs_node(doc, tabs);
	if (!n) return -1;
	if (n->childCount <= 0) {
		n->selected = -1;
		return -1;
	}
	if (page < 0) page = 0;
	if (page >= n->childCount) page = n->childCount - 1;
	n->selected = page;
	return page;
}

void UiDesign_TabsNormalize(UiDesignDoc *doc, int tabs)
{
	UiDesignNode *n = dn_tabs_node(doc, tabs);
	if (!n) return;
	if (n->childCount <= 0) {
		n->selected = -1;
		return;
	}
	if (n->selected < 0) n->selected = 0;
	else if (n->selected >= n->childCount)
		n->selected = n->childCount - 1;
}

int UiDesign_TabsInsertPage(UiDesignDoc *doc, int tabs, int pos,
	const char *id, const char *name)
{
	UiDesignNode *n = dn_tabs_node(doc, tabs);
	UiDesignNode *pg;
	int idx, count;
	if (!n) return -1;
	count = n->childCount;
	if (pos < 0 || pos > count) pos = count;
	idx = UiDesign_AddNode(doc, n->owner, UI_DN_COLUMN, tabs,
		id ? id : "page", name ? name : "页");
	if (idx < 0) return -1;
	pg = &doc->nodes[idx];
	pg->wMode = UI_DN_SIZE_FILL;
	pg->hMode = UI_DN_SIZE_FILL;
	pg->padding[0] = pg->padding[1] = 12.0f;
	pg->padding[2] = pg->padding[3] = 12.0f;
	pg->gap = 8.0f;
	if (pos < count)
		UiDesign_NodeMove(doc, idx, tabs, pos);
	n = &doc->nodes[tabs];
	n->selected = dn_tabs_index_of_node(doc, tabs, idx);
	if (n->selected < 0) UiDesign_TabsNormalize(doc, tabs);
	return idx;
}

int UiDesign_TabsRemovePage(UiDesignDoc *doc, int tabs, int page)
{
	UiDesignNode *n = dn_tabs_node(doc, tabs);
	int selNode, pageNode;
	if (!n || page < 0 || page >= n->childCount) return 0;
	selNode = dn_tabs_selected_node(doc, tabs);
	pageNode = n->children[page];
	dn_remove_subtree_groups(doc, pageNode);
	n = &doc->nodes[tabs];
	if (n->childCount <= 0) {
		n->selected = -1;
		return 1;
	}
	if (selNode == pageNode) {
		n->selected = page < n->childCount ? page : n->childCount - 1;
		return 1;
	}
	dn_tabs_select_node(doc, tabs, selNode);
	return 1;
}

int UiDesign_TabsMovePage(UiDesignDoc *doc, int tabs, int from, int to)
{
	UiDesignNode *n = dn_tabs_node(doc, tabs);
	int node;
	if (!n || from < 0 || from >= n->childCount) return 0;
	if (to < 0) to = 0;
	if (to >= n->childCount) to = n->childCount - 1;
	if (from == to) return 1;
	node = n->children[from];
	return UiDesign_NodeMove(doc, node, tabs, to);
}

int UiDesign_NodeRemove(UiDesignDoc *doc, int index)
{
	int p;
	if (!doc || index < 0 || index >= doc->nodeCount) return 0;
	p = doc->nodes[index].parent;
	if (p < 0) return 0;    /* 根节点不删 */
	if (p < doc->nodeCount && doc->nodes[p].type == UI_DN_TABS) {
		int page = dn_tabs_index_of_node(doc, p, index);
		if (page >= 0) return UiDesign_TabsRemovePage(doc, p, page);
	}
	dn_remove_subtree_groups(doc, index);
	return 1;
}

int UiDesign_NodeMove(UiDesignDoc *doc, int index, int parent, int pos)
{
	UiDesignNode *p;
	int i, j;
	int oldParent, oldSelNode = -1, newSelNode = -1;
	int radioGroup;
	if (!doc || index < 0 || index >= doc->nodeCount ||
	    parent < 0 || parent >= doc->nodeCount) return 0;
	if (index == parent) return 0;
	if (!UiDesign_CanParent(doc->nodes[parent].type, doc->nodes[index].type)) return 0;
	/* 禁止移到自己的子树 */
	for (i = parent; i >= 0; i = doc->nodes[i].parent)
		if (i == index) return 0;
	oldParent = doc->nodes[index].parent;
	radioGroup = doc->nodes[index].type == UI_DN_RADIO
		? UiDesign_RadioGroupForNode(doc, index) : -1;
	if (oldParent >= 0 && doc->nodes[oldParent].type == UI_DN_TABS)
		oldSelNode = dn_tabs_selected_node(doc, oldParent);
	if (doc->nodes[parent].type == UI_DN_TABS)
		newSelNode = dn_tabs_selected_node(doc, parent);
	UiDesign_NodeDetach(doc, index);
	p = &doc->nodes[parent];
	if (!dn_reserve((void **)&p->children, &p->childCap,
		p->childCount + 1, sizeof(int))) return 0;
	if (pos < 0 || pos > p->childCount) pos = p->childCount;
	for (j = p->childCount; j > pos; j--) p->children[j] = p->children[j - 1];
	p->children[pos] = index;
	p->childCount++;
	doc->nodes[index].parent = parent;
	/* Radio 换父节点后仍属于原组仅当新父节点在同视图且是布局容器. */
	if (radioGroup >= 0 && oldParent != parent &&
	    (doc->nodes[parent].owner != doc->nodes[index].owner ||
	     doc->radioGroups[radioGroup].owner != doc->nodes[index].owner ||
	     !UiDesign_IsLayoutContainer(doc->nodes[parent].type))) {
		doc->nodes[index].radioGroupUid = 0;
		if (UiDesign_RadioGroupMemberCount(doc, radioGroup) == 0)
			UiDesign_RadioGroupRemove(doc, radioGroup);
		else
			UiDesign_RadioGroupNormalize(doc, radioGroup);
	}
	if (oldParent >= 0 && oldParent != parent &&
	    doc->nodes[oldParent].type == UI_DN_TABS)
		dn_tabs_select_node(doc, oldParent, oldSelNode);
	if (doc->nodes[parent].type == UI_DN_TABS)
		dn_tabs_select_node(doc, parent,
			oldParent == parent ? oldSelNode : newSelNode);
	return 1;
}

int UiDesign_NodeMoveUp(UiDesignDoc *doc, int index)
{
	UiDesignNode *n;
	int i, p, selNode = -1;
	if (!doc || index < 0 || index >= doc->nodeCount) return 0;
	n = &doc->nodes[index];
	p = n->parent;
	if (p < 0) return 0;
	for (i = 0; i < doc->nodes[p].childCount; i++)
		if (doc->nodes[p].children[i] == index) break;
	if (i <= 0 || i >= doc->nodes[p].childCount) return 0;
	if (doc->nodes[p].type == UI_DN_TABS)
		selNode = dn_tabs_selected_node(doc, p);
	{
		int t = doc->nodes[p].children[i - 1];
		doc->nodes[p].children[i - 1] = index;
		doc->nodes[p].children[i] = t;
	}
	if (doc->nodes[p].type == UI_DN_TABS)
		dn_tabs_select_node(doc, p, selNode);
	return 1;
}

int UiDesign_NodeMoveDown(UiDesignDoc *doc, int index)
{
	UiDesignNode *n;
	int i, p, selNode = -1;
	if (!doc || index < 0 || index >= doc->nodeCount) return 0;
	n = &doc->nodes[index];
	p = n->parent;
	if (p < 0) return 0;
	for (i = 0; i < doc->nodes[p].childCount; i++)
		if (doc->nodes[p].children[i] == index) break;
	if (i < 0 || i + 1 >= doc->nodes[p].childCount) return 0;
	if (doc->nodes[p].type == UI_DN_TABS)
		selNode = dn_tabs_selected_node(doc, p);
	{
		int t = doc->nodes[p].children[i + 1];
		doc->nodes[p].children[i + 1] = index;
		doc->nodes[p].children[i] = t;
	}
	if (doc->nodes[p].type == UI_DN_TABS)
		dn_tabs_select_node(doc, p, selNode);
	return 1;
}

static char *dn_clone_id(const UiDesignDoc *doc, const char *base, int owner)
{
	size_t len = strlen(base);
	char *id = (char *)dn_alloc(len + 32);
	unsigned suffix = 0;
	if (!id) return NULL;
	for (;;) {
		if (suffix == 0) sprintf(id, "%s_copy", base);
		else sprintf(id, "%s_copy%u", base, suffix);
		if (UiDesign_FindNode(doc, owner, id) < 0) return id;
		suffix++;
	}
}

static int dn_clone_node_to(const UiDesignDoc *src, int srcIdx,
	UiDesignDoc *dst, int view, int parent, int crossDoc)
{
	const UiDesignNode *s;
	UiDesignNode copy;
	int *children = NULL;
	char *id;
	int idx, i, childCount;
	UiDesignNode *n;
	if (!src || srcIdx < 0 || srcIdx >= src->nodeCount) return -1;
	s = &src->nodes[srcIdx];
	copy = *s;
	childCount = s->childCount;
	if (childCount > 0) {
		children = (int *)dn_alloc((size_t)childCount * sizeof(*children));
		if (!children) return -1;
		memcpy(children, s->children, (size_t)childCount * sizeof(*children));
	}
	copy.id = copy.name = copy.gridColTracks = copy.text = copy.hint = NULL;
	copy.options = copy.logoSrc = copy.src = copy.tip = NULL;
	copy.onClick = copy.onChange = NULL;
	if (!(copy.id = dn_strdup(s->id)) ||
	    !(copy.name = dn_strdup(s->name)) ||
	    !(copy.gridColTracks = dn_strdup(s->gridColTracks)) ||
	    !(copy.text = dn_strdup(s->text)) ||
	    !(copy.hint = dn_strdup(s->hint)) ||
	    !(copy.options = dn_strdup(s->options)) ||
	    !(copy.logoSrc = dn_strdup(s->logoSrc)) ||
	    !(copy.src = dn_strdup(s->src)) ||
	    !(copy.tip = dn_strdup(s->tip)) ||
	    !(copy.onClick = dn_strdup(s->onClick)) ||
	    !(copy.onChange = dn_strdup(s->onChange))) {
		dn_free_node_strings(&copy);
		dn_free(children);
		return -1;
	}
	id = dn_clone_id(dst, copy.id, view);
	if (!id) {
		dn_free_node_strings(&copy);
		dn_free(children);
		return -1;
	}
	dn_free(copy.id);
	copy.id = id;
	idx = UiDesign_AddNode(dst, view, copy.type, parent, copy.id, copy.name);
	n = UiDesign_Node(dst, idx);
	if (!n) {
		dn_free_node_strings(&copy);
		dn_free(children);
		return -1;
	}
	dn_free_node_strings(n);
	*n = copy;
	n->owner = view;
	n->parent = parent;
	if (crossDoc) n->radioGroupUid = 0;
	n->children = NULL;
	n->childCount = n->childCap = 0;
	for (i = 0; i < childCount; i++)
		dn_clone_node_to(src, children[i], dst, view, idx, crossDoc);
	dn_free(children);
	return idx;
}

int UiDesign_NodeDuplicate(UiDesignDoc *doc, int index)
{
	UiDesignNode *s;
	int p, pos, i, dup;
	if (!doc || index < 0 || index >= doc->nodeCount) return -1;
	s = &doc->nodes[index];
	p = s->parent;
	if (p < 0) return -1;
	for (i = 0; i < doc->nodes[p].childCount; i++)
		if (doc->nodes[p].children[i] == index) break;
	pos = i + 1;
	dup = dn_clone_node_to(doc, index, doc, s->owner, p, 0);
	if (dup < 0) return -1;
	UiDesign_NodeMove(doc, dup, p, pos);
	return dup;
}

int UiDesign_NodeCloneTo(const UiDesignDoc *src, int index,
	UiDesignDoc *dst, int view, int parent)
{
	if (!src || !dst || index < 0 || index >= src->nodeCount) return -1;
	if (view < 0 || view >= dst->viewCount) return -1;
	if (parent < 0 || parent >= dst->nodeCount) return -1;
	return dn_clone_node_to(src, index, dst, view, parent, src != dst);
}

int UiDesign_FindNode(const UiDesignDoc *doc, int view, const char *id)
{
	int i;
	if (!doc || !id) return -1;
	for (i = 0; i < doc->nodeCount; i++)
		if (doc->nodes[i].owner == view && strcmp(doc->nodes[i].id, id) == 0)
			return i;
	return -1;
}

int UiDesign_FindView(const UiDesignDoc *doc, const char *id)
{
	int i;
	if (!doc || !id) return -1;
	for (i = 0; i < doc->viewCount; i++)
		if (strcmp(doc->views[i].id, id) == 0) return i;
	return -1;
}

int UiDesign_FindHost(const UiDesignDoc *doc, const char *id)
{
	int i;
	if (!doc || !id) return -1;
	for (i = 0; i < doc->hostCount; i++)
		if (strcmp(doc->hosts[i].id, id) == 0) return i;
	return -1;
}

int UiDesign_FindGroup(const UiDesignDoc *doc, const char *id)
{
	int i;
	if (!doc || !id) return -1;
	for (i = 0; i < doc->groupCount; i++)
		if (strcmp(doc->groups[i].id, id) == 0) return i;
	return -1;
}

int UiDesign_DefaultDoc(UiDesignDoc *doc)
{
	int g, v, hd, root, label, col;
	UiDesignNode *n;
	UiDesignView *view;
	UiDesignGroup *grp;
	if (!doc) return 0;
	UiDesign_Init(doc);
	if (!UiDesign_SetString(&doc->name, "未命名工程")) return 0;
	g = UiDesign_AddGroup(doc, "main", "主分组");
	v = UiDesign_AddView(doc, "main", "主视图");
	hd = UiDesign_AddHost(doc, "main", "主窗口", UI_DH_WINDOW, g);
	if (g < 0 || v < 0 || hd < 0) return 0;
	grp = UiDesign_Group(doc, g);
	if (!UiDesign_SetString(&grp->outputC, "main.ui.c") ||
	    !UiDesign_SetString(&grp->outputH, "main.ui.h") ||
	    !UiDesign_SetString(&grp->symbolPrefix, "Main")) return 0;
	view = UiDesign_View(doc, v);
	view->group = g;
	view->root = UiDesign_AddNode(doc, v, UI_DN_COLUMN, -1, "root", "根容器");
	root = view->root;
	if (root < 0) return 0;
	UiDesign_Host(doc, hd)->view = v;
	n = UiDesign_Node(doc, root);
	n->wMode = UI_DN_SIZE_FILL;
	n->hMode = UI_DN_SIZE_FILL;
	n->padding[0] = n->padding[1] = n->padding[2] = n->padding[3] = 16.0f;
	n->gap = 8.0f;
	label = UiDesign_AddNode(doc, v, UI_DN_LABEL, root, "title", "标题");
	if (label < 0) return 0;
	n = UiDesign_Node(doc, label);
	n->wMode = UI_DN_SIZE_FILL;
	n->hMode = UI_DN_SIZE_FIXED;
	n->h = 28.0f;
	UiDesign_NodeSetText(n, "新建窗口");
	col = UiDesign_AddNode(doc, v, UI_DN_BUTTON, root, "ok", "确定按钮");
	if (col < 0) return 0;
	n = UiDesign_Node(doc, col);
	n->wMode = UI_DN_SIZE_FIXED;
	n->hMode = UI_DN_SIZE_FIXED;
	n->w = 96.0f;
	n->h = 32.0f;
	n->variant = 1;
	n->enabled = 1;
	UiDesign_NodeSetText(n, "确定");
	return 1;
}
