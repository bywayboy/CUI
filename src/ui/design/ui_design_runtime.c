/*
 * ui_design_runtime.c - UiDesignInstance 运行时: 组件映射/绘制/输入/单选同步
 */
#include "ui/design/ui_design_internal.h"

/* ── 运行时 ─────────────────────────────────────────────────────────── */

static UiId dn_widget_id(const UiDesignInstance *inst, int idx, int kind)
{
	return Ui_IdIndex("cui.design", inst->view, idx, kind);
}

static UiId dn_node_widget_id(const UiDesignDoc *doc, int idx, int kind)
{
	const char *p = doc->nodes[idx].id;
	uint64_t h = 1469598103934665603ULL;
	unsigned char owner[4];
	int i;
	for (i = 0; i < 4; i++) owner[i] =
		(unsigned char)((unsigned)doc->nodes[idx].owner >> (i * 8));
	for (i = 0; i < 4; i++) {
		h ^= owner[i];
		h *= 1099511628211ULL;
	}
	while (*p) {
		h ^= (unsigned char)*p++;
		h *= 1099511628211ULL;
	}
	return Ui_IdIndex("cui.design.named", (int)(h >> 32), (int)h, kind);
}

static UiId dn_named_widget_id(const UiDesignInstance *inst, int idx, int kind)
{
	return dn_node_widget_id(inst->doc, idx, kind);
}

static UiId dn_radio_group_widget_id(const UiDesignDoc *doc, int group)
{
	if (!doc || group < 0 || group >= doc->radioGroupCount) return 0;
	return Ui_Id("cui.design.radiogroup", (int)doc->radioGroups[group].uid,
		doc->radioGroups[group].owner);
}

static int dn_group_selected_slot(const UiDesignInstance *inst, int group)
{
	UiDesignRadioGroupState *gs;
	UiDesignRadioGroup *rg;
	int node, slot;
	if (!inst || group < 0 || group >= inst->radioStateCount ||
	    group >= inst->doc->radioGroupCount) return -1;
	rg = &inst->doc->radioGroups[group];
	gs = &inst->radioStates[group];
	node = UiDesign_RadioGroupSelectedNode(inst->doc, group);
	if (node < 0 || node >= inst->stateCount) return -1;
	slot = inst->states[node].radioSlot;
	return slot >= 0 && slot < gs->radio.count ? slot : -1;
}

static int dn_group_slot_node(const UiDesignInstance *inst, int group, int slot)
{
	const UiDesignRadioGroup *rg;
	int i;
	if (!inst || group < 0 || group >= inst->doc->radioGroupCount) return -1;
	rg = &inst->doc->radioGroups[group];
	for (i = 0; i < inst->stateCount; i++) {
		const UiDesignNode *n = &inst->doc->nodes[i];
		if (n->type == UI_DN_RADIO && n->radioGroupUid == rg->uid &&
		    inst->states[i].radioSlot == slot)
			return i;
	}
	return -1;
}

static UiDesignNodeState *dn_state(UiDesignInstance *inst, int idx)
{
	if (!inst || idx < 0 || idx >= inst->stateCount) return NULL;
	return &inst->states[idx];
}

static void dn_options_select(UiDesignNode *n, UiDesignNodeState *st)
{
	int count = st->options.count;
	if (n->type == UI_DN_SELECT)
		UiSelect_SetSelected(&st->select,
			n->selected >= 0 && n->selected < count ? n->selected : 0);
}

static int dn_options_parse(UiDesignNode *n, UiDesignNodeState *st)
{
	int count = st->options.count;
	int changed = UiDesign_OptionsUpdate(&st->options, n->options);
	if (changed < 0) return count;
	count = st->options.count;
	if (changed > 0)
		UiSelect_SetItems(&st->select, st->options.items, count);
	if (!st->select.changed) dn_options_select(n, st);
	return count;
}

static char *dn_utf8_from_wide(const wchar_t *text, int len)
{
	int n;
	char *out;
	if (!text || len <= 0) return dn_strdup("");
	n = WideCharToMultiByte(CP_UTF8, 0, text, len, NULL, 0, NULL, NULL);
	if (n <= 0) return NULL;
	out = (char *)dn_alloc((size_t)n + 1);
	if (!out) return NULL;
	WideCharToMultiByte(CP_UTF8, 0, text, len, out, n, NULL, NULL);
	out[n] = 0;
	return out;
}

static wchar_t *dn_wide_from_utf8(const char *text)
{
	int n;
	wchar_t *out;
	if (!text) text = "";
	n = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0);
	if (n <= 0) return NULL;
	out = (wchar_t *)dn_alloc((size_t)n * sizeof(*out));
	if (!out) return NULL;
	MultiByteToWideChar(CP_UTF8, 0, text, -1, out, n);
	return out;
}

static void dn_state_init(UiDesignInstance *inst, int idx)
{
	UiDesignNode *n;
	UiDesignNodeState *st;
	if (!inst || idx < 0 || idx >= inst->stateCount) return;
	st = &inst->states[idx];
	if (st->inited) return;
	n = &inst->doc->nodes[idx];
	st->text = dn_strdup(n->text);
	if (!st->text) return;
	st->inited = 1;
	switch (n->type) {
	case UI_DN_INPUT:
		UiInput_Init(&st->input, inst->ui, inst->ime);
		UiInput_Add(&st->input, dn_widget_id(inst, idx, 1), 0, 0, NULL, NULL);
		Edit_SetTextUtf8(UiInput_Edit(&st->input, 0), st->text);
		st->input.blinkOn = 1;
		break;
	case UI_DN_CHECKBOX:
		UiCheckbox_Init(&st->checkbox, dn_widget_id(inst, idx, 2), n->checked);
		break;
	case UI_DN_SWITCH:
		UiSwitch_Init(&st->sw, dn_widget_id(inst, idx, 3), n->checked);
		break;
	case UI_DN_SLIDER:
		UiSlider_Init(&st->slider, dn_widget_id(inst, idx, 4),
			dn_clampf(n->value, 0.0f, 1.0f));
		break;
	case UI_DN_SELECT:
		UiSelect_Init(&st->select, dn_widget_id(inst, idx, 5));
		UiSelect_AttachIme(&st->select, inst->ime);
		dn_options_parse(n, st);
		break;
	case UI_DN_TEXTAREA:
		UiTextArea_Init(&st->ta, dn_widget_id(inst, idx, 7), 0);
		UiTextArea_AttachIme(&st->ta, inst->ime);
		UiTextArea_SetTextUtf8(&st->ta, st->text);
		st->taHint = dn_wide_from_utf8(n->hint[0] ? n->hint : "多行文本");
		if (st->taHint) UiTextArea_SetPlaceholder(&st->ta, st->taHint);
		UiTextArea_SetReadonly(&st->ta, n->readonly);
		break;
	case UI_DN_DATEPICKER: {
		int mode = n->mode >= 0 && n->mode <= UI_DP_RANGE_DATETIME
			? n->mode : UI_DP_DATE;
		UiDatePicker_Init(&st->dp, dn_widget_id(inst, idx, 8), mode);
		UiDatePicker_AttachIme(&st->dp, inst->ime);
		if (n->hint[0]) UiDatePicker_SetPlaceholder(&st->dp, n->hint);
		if (mode >= UI_DP_RANGE_DATE) {
			UiDateTime a, b;
			if (n->text[0] && n->options && n->options[0] &&
			    UiDate_Parse(n->text, st->dp.format, &a) &&
			    UiDate_Parse(n->options, st->dp.format, &b))
				UiDatePicker_SetRange(&st->dp, &a, &b);
		} else if (n->text[0]) {
			UiDateTime v;
			if (UiDate_Parse(n->text, st->dp.format, &v))
				UiDatePicker_SetValue(&st->dp, &v);
		}
		break;
	}
	case UI_DN_COLORSEL:
		UiColorSelect_Init(&st->cs, dn_widget_id(inst, idx, 9), n->color);
		UiColorSelect_AttachIme(&st->cs, inst->ime);
		break;
	case UI_DN_QRCODE:
		UiQrCode_Init(&st->qr, n->ecc);
		break;
	case UI_DN_RINGPROGRESS:
		UiRingProgress_Init(&st->ring, inst->ui);
		/* 设计器/生成界面是静态表单: 固定值不启动补间, 也无需宿主补调 EndFrame. */
		UiRingProgress_SetDurationMs(&st->ring, 0);
		break;
	case UI_DN_TABS:
		st->barCount = n->childCount;
		UiTabBar_Init(&st->bar, dn_widget_id(inst, idx, 6), st->barCount);
		if (n->selected >= 0 && n->selected < st->barCount)
			UiTabBar_SetSelected(&st->bar, n->selected);
		break;
	default:
		break;
	}
}

int UiDesignInstance_Init(UiDesignInstance *inst, UiDesignDoc *doc,
	int host, UiContext *ui, UiPopupManager *pm, UiIme *ime)
{
	int i;
	if (!inst) return 0;
	memset(inst, 0, sizeof(*inst));
	if (!doc || !ui || host < 0 || host >= doc->hostCount) return 0;
	inst->doc = doc;
	inst->host = host;
	inst->view = doc->hosts[host].view;
	inst->ui = ui;
	inst->pm = pm;
	inst->ime = ime;
	inst->stateCount = doc->nodeCount;
	inst->rects = (UiRect *)dn_alloc((size_t)doc->nodeCount * sizeof(UiRect));
	inst->states = (UiDesignNodeState *)dn_alloc(
		(size_t)doc->nodeCount * sizeof(UiDesignNodeState));
	if (!inst->rects || !inst->states) {
		UiDesignInstance_Shutdown(inst);
		return 0;
	}
	for (i = 0; i < inst->stateCount; i++)
		inst->states[i].radioSlot = -1;
	inst->radioStateCount = doc->radioGroupCount;
	if (inst->radioStateCount > 0) {
		inst->radioStates = (UiDesignRadioGroupState *)dn_alloc(
			(size_t)inst->radioStateCount * sizeof(UiDesignRadioGroupState));
		if (!inst->radioStates) {
			UiDesignInstance_Shutdown(inst);
			return 0;
		}
		for (i = 0; i < inst->radioStateCount; i++)
			UiRadioGroup_Init(&inst->radioStates[i].radio,
				dn_radio_group_widget_id(doc, i));
	}
	if (doc->hosts[host].kind == UI_DH_DIALOG) {
		UiDialog_Init(&inst->dialog, Ui_Id("cui.design.dialog", host, 0));
		UiDialog_AttachIme(&inst->dialog, ime);
		inst->dialogReady = 1;
	}
	return 1;
}

void UiDesignInstance_Shutdown(UiDesignInstance *inst)
{
	int i;
	if (!inst) return;
	for (i = 0; i < inst->stateCount; i++) {
		UiDesignNodeState *st = &inst->states[i];
		if (!st->inited) continue;
		UiInput_Shutdown(&st->input);
		UiSelect_Shutdown(&st->select);
		UiDesign_OptionsFree(&st->options);
		dn_free(st->text);
		dn_free(st->taHint);
		dn_free(st->tabLabels);
		if (inst->doc->nodes[i].type == UI_DN_TEXTAREA)
			UiTextArea_Shutdown(&st->ta);
		else if (inst->doc->nodes[i].type == UI_DN_DATEPICKER)
			UiDatePicker_Shutdown(&st->dp);
		else if (inst->doc->nodes[i].type == UI_DN_COLORSEL)
			UiColorSelect_Shutdown(&st->cs);
		else if (inst->doc->nodes[i].type == UI_DN_QRCODE)
			UiQrCode_Shutdown(&st->qr);
		else if (inst->doc->nodes[i].type == UI_DN_RINGPROGRESS)
			UiRingProgress_Shutdown(&st->ring);
	}
	for (i = 0; i < inst->radioStateCount; i++)
		dn_free(inst->radioStates[i].items);
	dn_free(inst->radioStates);
	dn_free(inst->rects);
	dn_free(inst->states);
	memset(inst, 0, sizeof(*inst));
}

/* 绑定按 ID 全文档查找 (跨视图), 之后按节点索引直接调用. */
static int dn_find_node_id(const UiDesignDoc *doc, const char *id)
{
	int i;
	if (!doc || !id) return -1;
	for (i = 0; i < doc->nodeCount; i++)
		if (strcmp(doc->nodes[i].id, id) == 0) return i;
	return -1;
}

int UiDesign_BindClick(UiDesignInstance *inst, const char *nodeId,
	UiDesignEventFn fn, void *user)
{
	int idx;
	if (!inst) return 0;
	idx = dn_find_node_id(inst->doc, nodeId);
	if (idx < 0) return 0;
	inst->states[idx].clickFn = fn;
	inst->states[idx].clickUser = user;
	return 1;
}

int UiDesign_BindChange(UiDesignInstance *inst, const char *nodeId,
	UiDesignEventFn fn, void *user)
{
	int idx;
	if (!inst) return 0;
	idx = dn_find_node_id(inst->doc, nodeId);
	if (idx < 0) return 0;
	inst->states[idx].changeFn = fn;
	inst->states[idx].changeUser = user;
	return 1;
}

int UiDesign_BindRadioChange(UiDesignInstance *inst, const char *groupId,
	UiDesignEventFn fn, void *user)
{
	int g;
	if (!inst || !groupId) return 0;
	for (g = 0; g < inst->radioStateCount && g < inst->doc->radioGroupCount; g++)
		if (strcmp(inst->doc->radioGroups[g].id, groupId) == 0) {
			inst->radioStates[g].changeFn = fn;
			inst->radioStates[g].changeUser = user;
			return 1;
		}
	return 0;
}

static void dn_emit_event(UiDesignInstance *inst, int idx, int kind)
{
	UiDesignNodeState *st;
	if (!inst || idx < 0 || idx >= inst->doc->nodeCount) return;
	st = &inst->states[idx];
	if (kind == 1) {
		if (st->clickFn) st->clickFn(st->clickUser, inst->doc->nodes[idx].id);
	} else if (st->changeFn) {
		st->changeFn(st->changeUser, inst->doc->nodes[idx].id);
	}
}

const char *UiDesign_GetText(UiDesignInstance *inst, const char *nodeId)
{
	int idx;
	UiDesignNodeState *st;
	if (!inst || !nodeId) return "";
	idx = UiDesign_FindNode(inst->doc, inst->view, nodeId);
	if (idx < 0) return "";
	if (inst->states[idx].inited &&
	    (inst->doc->nodes[idx].type == UI_DN_INPUT ||
	     inst->doc->nodes[idx].type == UI_DN_TEXTAREA))
		return inst->states[idx].text;
	st = &inst->states[idx];
	if (!st->inited) return inst->doc->nodes[idx].text;
	return inst->doc->nodes[idx].text;
}

void UiDesign_SetTextValue(UiDesignInstance *inst, const char *nodeId,
	const char *text)
{
	int idx;
	UiDesignNodeState *st;
	if (!inst || !nodeId) return;
	if (!text) text = "";
	idx = UiDesign_FindNode(inst->doc, inst->view, nodeId);
	if (idx < 0) return;
	UiDesign_NodeSetText(&inst->doc->nodes[idx], text);
	if (!inst->states[idx].inited)
		dn_state_init(inst, idx);
	st = &inst->states[idx];
	dn_free(st->text);
	st->text = dn_strdup(text);
	if (inst->doc->nodes[idx].type == UI_DN_INPUT)
		Edit_SetTextUtf8(UiInput_Edit(&st->input, 0), text);
	else if (inst->doc->nodes[idx].type == UI_DN_TEXTAREA)
		UiTextArea_SetTextUtf8(&st->ta, text);
	else if (inst->doc->nodes[idx].type == UI_DN_DATEPICKER) {
		UiDateTime v;
		if (text[0] && UiDate_Parse(text, st->dp.format, &v))
			UiDatePicker_SetValue(&st->dp, &v);
	}
}

static void dn_radio_collect(UiDesignInstance *inst, int idx)
{
	const UiDesignNode *n;
	int gi, i, slot;
	UiDesignRadioGroupState *gs;
	if (!inst || idx < 0 || idx >= inst->stateCount) return;
	n = &inst->doc->nodes[idx];
	if (!n->visible) return;
	if (n->type == UI_DN_RADIO && n->radioGroupUid) {
		gi = UiDesign_RadioGroupForNode(inst->doc, idx);
		if (gi >= 0 && gi < inst->radioStateCount) {
			gs = &inst->radioStates[gi];
			slot = gs->radio.count;
			if (slot >= gs->itemCap) {
				int nc = gs->itemCap > 0 ? gs->itemCap : 4;
				UiRadio *next;
				while (nc <= slot) nc *= 2;
				next = (UiRadio *)dn_realloc(gs->items,
					(size_t)nc * sizeof(*next));
				if (!next) return;
				gs->items = next;
				gs->itemCap = nc;
			}
			gs->items[slot].id = dn_named_widget_id(inst, idx, 12);
			gs->items[slot].enabled =
				inst->doc->radioGroups[gi].enabled && n->enabled;
			inst->states[idx].radioSlot = slot;
			gs->radio.count++;
		}
	}
	if (n->type == UI_DN_TABS && n->childCount > 0) {
		int sel = n->selected;
		if (sel < 0 || sel >= n->childCount) sel = 0;
		dn_radio_collect(inst, n->children[sel]);
		return;
	}
	for (i = 0; i < n->childCount; i++)
		dn_radio_collect(inst, n->children[i]);
}

/* 每帧一次 O(N): 按绘制顺序收集成员, 不做逐 Radio 兄弟扫描. */
static void dn_radio_prepare(UiDesignInstance *inst)
{
	int g, i;
	if (!inst || !inst->doc) return;
	for (i = 0; i < inst->stateCount; i++)
		inst->states[i].radioSlot = -1;
	for (g = 0; g < inst->radioStateCount && g < inst->doc->radioGroupCount; g++)
		inst->radioStates[g].radio.count = 0;
	if (inst->view >= 0 && inst->view < inst->doc->viewCount &&
	    inst->doc->views[inst->view].root >= 0)
		dn_radio_collect(inst, inst->doc->views[inst->view].root);
	for (g = 0; g < inst->radioStateCount && g < inst->doc->radioGroupCount; g++) {
		UiDesignRadioGroupState *gs = &inst->radioStates[g];
		int slot;
		UiId selected = 0;
		UiRadioGroup_SetItems(&gs->radio, gs->items, gs->radio.count);
		slot = dn_group_selected_slot(inst, g);
		if (slot >= 0) selected = gs->items[slot].id;
		if (!gs->radio.changed && gs->radio.selectedId != selected)
			UiRadioGroup_SetSelectedId(&gs->radio, selected);
	}
}

static void dn_radio_group_event(UiDesignInstance *inst, int group)
{
	UiDesignRadioGroupState *gs;
	if (!inst || group < 0 || group >= inst->doc->radioGroupCount) return;
	if (group >= inst->radioStateCount) return;
	gs = &inst->radioStates[group];
	if (gs->changeFn) gs->changeFn(gs->changeUser, inst->doc->radioGroups[group].id);
}

static void dn_radio_sync(UiDesignInstance *inst)
{
	int g;
	if (!inst) return;
	for (g = 0; g < inst->radioStateCount && g < inst->doc->radioGroupCount; g++) {
		UiDesignRadioGroupState *gs = &inst->radioStates[g];
		UiDesignRadioGroup *rg = &inst->doc->radioGroups[g];
		int slot, node = -1;
		if (!UiRadioGroup_TakeChanged(&gs->radio)) continue;
		for (slot = 0; slot < gs->radio.count; slot++)
			if (gs->items[slot].id == gs->radio.selectedId) {
				node = dn_group_slot_node(inst, g, slot);
				break;
			}
		if (node < 0) continue;
		if (!rg->selectedRadioId[0] ||
		    strcmp(rg->selectedRadioId, inst->doc->nodes[node].id) != 0) {
			UiDesign_SetString(&rg->selectedRadioId, inst->doc->nodes[node].id);
			dn_radio_group_event(inst, g);
		}
	}
}

static void dn_draw_node(UiDesignInstance *inst, int idx)
{
	UiContext *ui = inst->ui;
	UiTheme *t = ui->theme;
	Gfx *g = ui->gfx;
	UiDesignNode *n = &inst->doc->nodes[idx];
	UiDesignNodeState *st;
	UiRect r = inst->rects[idx];
	int i;
	if (!n->visible || r.w <= 0.0f || r.h <= 0.0f) return;
	dn_state_init(inst, idx);
	st = dn_state(inst, idx);
	if (n->type == UI_DN_TABS) {
		const char **labels;
		UiTabStyle stl;
		UiRect inner, page;
		int cnt, i, sel, ci;
		float hh;
		if (!st) return;
		cnt = n->childCount;
		if (cnt > st->tabLabelCap) {
			const char **next = (const char **)dn_realloc(st->tabLabels,
				(SIZE_T)cnt * sizeof(*next));
			if (!next) return;
			st->tabLabels = next;
			st->tabLabelCap = cnt;
		}
		labels = st->tabLabels;
		if (cnt != st->barCount) {
			UiTabBar_SetCount(&st->bar, cnt);
			st->barCount = cnt;
		}
		for (i = 0; i < cnt; i++)
			labels[i] = inst->doc->nodes[n->children[i]].name;
		sel = n->selected;
		if (sel < 0) sel = 0;
		if (sel >= cnt) sel = cnt > 0 ? cnt - 1 : -1;
		if (n->variant == 1) stl = UiTabStyle_Pill();
		else if (n->variant == 2) stl = UiTabStyle_Card();
		else stl = UiTabStyle_Line();
		dn_inset(r, n->padding, &inner);
		UiTabBar_SetSelected(&st->bar, sel);
		ci = UiTabBar_Draw(&st->bar, ui, inner, labels, &stl, n->enabled);
		if (ci >= 0) {
			n->selected = ci;
			dn_emit_event(inst, idx, 2);
		}
		hh = dn_tabs_header_h(n->variant);
		if (hh > inner.h) hh = inner.h;
		page = Ui_Rect(inner.x, inner.y + hh, inner.w, inner.h - hh);
		if (page.h < 0.0f) page.h = 0.0f;
		if (n->variant == 2 && page.w > 0.0f && page.h > 0.0f)
			Gfx_FillRect(g, page, stl.contentBg ? stl.contentBg : t->card);
		sel = n->selected;
		if (sel < 0) sel = 0;
		if (sel >= cnt) sel = cnt > 0 ? cnt - 1 : -1;
		if (sel >= 0)
			dn_draw_node(inst, n->children[sel]);
		else
			Gfx_Text(g, t->fSmall, "标签页: 无子页", page, t->text4,
				GFX_TEXT_CENTER | GFX_TEXT_VCENTER);
		/* Card 的活动页签延迟到页面内容之后, 才能盖住页面上沿接缝. */
		UiTabBar_DrawActive(&st->bar, ui, labels, &stl);
		return;
	}
	if (UiDesign_IsContainer(n->type)) {
		if (n->type == UI_DN_PANEL)
			Gfx_FillRoundRect(g, r, n->radius > 0.0f ? n->radius : 0.0f,
				t->card);
		for (i = 0; i < n->childCount; i++)
			dn_draw_node(inst, n->children[i]);
		return;
	}
	switch (n->type) {
	case UI_DN_LABEL: {
		uint32_t flags = GFX_TEXT_ELLIPSIS;
		UiRect tr = r;
		if (n->textAlign == UI_DN_ALIGN_CENTER) flags |= GFX_TEXT_CENTER;
		else if (n->textAlign == UI_DN_ALIGN_END) flags |= GFX_TEXT_RIGHT;
		if (n->textVAlign == UI_DN_VALIGN_CENTER) flags |= GFX_TEXT_VCENTER;
		else if (n->textVAlign == UI_DN_VALIGN_BOTTOM) {
			float th = Gfx_TextHeight(g, t->fBody);
			if (th < tr.h) {
				tr.y += tr.h - th;
				tr.h = th;
			}
		}
		Gfx_Text(g, t->fBody, n->text, tr,
			n->enabled ? t->text : t->btnDisabledText, flags);
		break;
	}
	case UI_DN_BUTTON: {
		int variant = n->variant == 1 ? UI_BTN_PRIMARY
			: (n->variant == 2 ? UI_BTN_DANGER : UI_BTN_SECONDARY);
		if (Ui_Button(ui, dn_widget_id(inst, idx, 10), r,
			n->text, variant, n->enabled))
			dn_emit_event(inst, idx, 1);
		break;
	}
	case UI_DN_INPUT: {
		char *buf;
		if (!st) break;
		UiInput_SetRect(&st->input, 0, r);
		UiInput_Draw(&st->input, 0);
		buf = dn_utf8_from_wide(UiInput_Edit(&st->input, 0)->text,
			UiInput_Edit(&st->input, 0)->len);
		if (!buf) break;
		if (strcmp(buf, st->text) != 0) {
			char *next = dn_strdup(buf);
			if (next && UiDesign_NodeSetText(n, buf)) {
				dn_free(st->text);
				st->text = next;
				dn_emit_event(inst, idx, 2);
			} else dn_free(next);
		}
		dn_free(buf);
		break;
	}
	case UI_DN_CHECKBOX: {
		if (!st) break;
		if (Ui_Checkbox(&st->checkbox, ui, r, n->text, n->enabled))
			dn_emit_event(inst, idx, 2);
		break;
	}
	case UI_DN_SWITCH: {
		if (!st) break;
		if (Ui_Switch(&st->sw, ui, r, n->text, n->enabled))
			dn_emit_event(inst, idx, 2);
		break;
	}
	case UI_DN_SLIDER: {
		if (!st) break;
		if (Ui_Slider(&st->slider, ui, r, NULL, n->enabled))
			dn_emit_event(inst, idx, 2);
		break;
	}
	case UI_DN_PROGRESS:
		Ui_ProgressBar(ui, r, dn_clampf(n->value, 0.0f, 1.0f), 1);
		break;
	case UI_DN_SELECT: {
		if (!st) break;
		dn_options_parse(n, st);
		if (Ui_Select(&st->select, inst->pm, ui, r,
			n->hint[0] ? n->hint : "请选择", n->enabled) ||
			n->selected != st->select.selected) {
			n->selected = st->select.selected;
			dn_emit_event(inst, idx, 2);
		}
		break;
	}
	case UI_DN_RADIO: {
		int group = UiDesign_RadioGroupForNode(inst->doc, idx);
		int slot = st ? st->radioSlot : -1;
		UiDesignRadioGroupState *gs;
		if (group < 0 || group >= inst->radioStateCount || slot < 0) break;
		gs = &inst->radioStates[group];
		if (slot < gs->radio.count)
			Ui_Radio(&gs->items[slot], &gs->radio, ui, r, n->text);
		break;
	}
	case UI_DN_IMAGE: {
		float rad = n->radius > 0.0f ? n->radius : 0.0f;
		Gfx_FillRoundRect(g, r, rad, Ui_ColorMix(t->card, t->primary.soft, 0.35f));
		Gfx_StrokeRoundRect(g, r, rad, t->border, 1.0f);
		Gfx_Text(g, t->fSmall, n->text[0] ? n->text : "Image", r,
			t->text3, GFX_TEXT_CENTER | GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		break;
	}
	case UI_DN_TEXTAREA:
		if (!st) break;
		UiTextArea_SetReadonly(&st->ta, n->readonly);
		if (Ui_TextArea(&st->ta, ui, r, n->enabled)) {
			char *buf = dn_utf8_from_wide(st->ta.text, st->ta.len);
			if (buf) {
				char *next = dn_strdup(buf);
				if (next && UiDesign_NodeSetText(n, buf)) {
					dn_free(st->text);
					st->text = next;
					dn_emit_event(inst, idx, 2);
				} else dn_free(next);
				dn_free(buf);
			}
		}
		break;
	case UI_DN_DATEPICKER:
		if (!st) break;
		Ui_DatePicker(&st->dp, inst->pm, ui, r,
			n->hint[0] ? n->hint : NULL, n->enabled);
		if (st->dp.changed || st->dp.committed) {
			char value[64], end[64];
			if (st->dp.hasValue) {
				UiDate_Format(&st->dp.value, st->dp.format, value, (int)sizeof(value));
				UiDesign_NodeSetText(n, value);
			} else UiDesign_NodeSetText(n, "");
			if (st->dp.mode >= UI_DP_RANGE_DATE) {
				if (st->dp.hasEnd) {
					UiDate_Format(&st->dp.end, st->dp.format, end, (int)sizeof(end));
					UiDesign_NodeSetOptions(n, end);
				} else UiDesign_NodeSetOptions(n, "");
			}
			st->dp.changed = 0;
			st->dp.committed = 0;
			dn_emit_event(inst, idx, 2);
		}
		break;
	case UI_DN_COLORSEL:
		if (!st) break;
		if (UiColorSelect_Draw(&st->cs, inst->pm, ui, r, n->enabled)) {
			n->color = UiColorSelect_GetColor(&st->cs);
			dn_emit_event(inst, idx, 2);
		}
		if (st->cs.committed) {
			st->cs.committed = 0;
			n->color = UiColorSelect_GetColor(&st->cs);
		}
		break;
	case UI_DN_SEPARATOR:
		Gfx_Line(g, r.x, r.y + r.h * 0.5f, r.x + r.w, r.y + r.h * 0.5f,
			t->border, 1.0f);
		break;
	case UI_DN_QRCODE:
		if (!st) break;
		UiQrCode_SetEcc(&st->qr, n->ecc);
		UiQrCode_SetColors(&st->qr, n->color, n->bgColor);
		UiQrCode_SetText(&st->qr, n->text);
		UiQrCode_SetLogoSrc(&st->qr, n->logoSrc);
		UiQrCode_SetLogoRatio(&st->qr, n->logoRatio);
		UiQrCode_SetPadding(&st->qr, n->qrPad);
		UiQrCode_Draw(&st->qr, ui, r);
		break;
	case UI_DN_RINGPROGRESS: {
		float max;
		if (!st) break;
		max = n->ringMax > 0.0f ? n->ringMax : 100.0f;
		UiRingProgress_SetStyle(&st->ring, n->ringWidth, n->color, n->checked);
		UiRingProgress_SetRange(&st->ring, 0.0, max);
		UiRingProgress_SetValue(&st->ring,
			(double)dn_clampf(n->value, 0.0f, 1.0f) * max);
		UiRingProgress_SetTitle(&st->ring, n->text);
		UiRingProgress_SetUnit(&st->ring, n->hint);
		UiRingProgress_Draw(&st->ring, r);
		break;
	}
	default:
		break;
	}
}

void UiDesign_Draw(UiDesignInstance *inst, UiRect rc)
{
	int i;
	if (!inst || !inst->doc || !inst->ui) return;
	if (inst->view < 0 || inst->view >= inst->doc->viewCount) return;
	UiDesign_Layout(inst->doc, inst->view, rc, inst->rects, inst->stateCount);
	dn_radio_prepare(inst);
	for (i = 0; i < inst->stateCount; i++) {
		UiDesignNodeState *st = &inst->states[i];
		if (st->inited && st->input.focus >= 0) {
			Ui_SetFocusId(inst->ui, dn_widget_id(inst, i, 1));
			break;
		}
	}
	if (inst->doc->views[inst->view].root >= 0)
		dn_draw_node(inst, inst->doc->views[inst->view].root);
	dn_radio_sync(inst);
}

void UiDesign_DrawWindow(UiDesignInstance *inst, UiRect rc)
{
	UiTheme *t;
	Gfx *g;
	if (!inst || !inst->ui || !inst->ui->theme || !inst->ui->gfx) return;
	if (rc.w <= 0.0f || rc.h <= 0.0f) return;
	t = inst->ui->theme;
	g = inst->ui->gfx;
	Gfx_FillRoundRectGradV(g, rc, t->windowRadius, t->page, t->page2);
	Gfx_StrokeRoundRect(g, Ui_Rect(rc.x + 0.5f, rc.y + 0.5f,
		rc.w - 1.0f, rc.h - 1.0f), t->windowRadius - 0.5f, t->frame, 1.0f);
	UiDesign_Draw(inst, rc);
}

void UiDesign_DrawOverlay(UiDesignInstance *inst)
{
	int i;
	if (!inst) return;
	for (i = 0; i < inst->stateCount; i++) {
		UiDesignNodeState *st = &inst->states[i];
		if (!st->inited) continue;
		if (inst->doc->nodes[i].type == UI_DN_SELECT)
			UiSelect_DrawPopup(&st->select, inst->pm, inst->ui);
		else if (inst->doc->nodes[i].type == UI_DN_DATEPICKER)
			UiDatePicker_DrawPopup(&st->dp, inst->pm, inst->ui);
		else if (inst->doc->nodes[i].type == UI_DN_COLORSEL)
			UiColorSelect_DrawPopup(&st->cs, inst->pm, inst->ui);
	}
}

void UiDesign_EndFrame(UiDesignInstance *inst)
{
	int i;
	if (!inst) return;
	for (i = 0; i < inst->stateCount; i++) {
		UiDesignNodeState *st = &inst->states[i];
		if (!st->inited) continue;
		if (inst->doc->nodes[i].type == UI_DN_COLORSEL)
			UiColorSelect_EndFrame(&st->cs, UiFrame_Now());
		else if (inst->doc->nodes[i].type == UI_DN_RINGPROGRESS)
			UiRingProgress_EndFrame(&st->ring);
	}
}

int UiDesign_DialogIsOpen(const UiDesignInstance *inst)
{
	return inst && inst->dialogReady && UiDialog_IsOpen(&inst->dialog);
}

int UiDesign_DialogOpen(UiDesignInstance *inst, UiId owner)
{
	if (!inst || !inst->dialogReady) return 0;
	return UiDialog_Open(&inst->dialog, inst->ui, owner);
}

void UiDesign_DialogDraw(UiDesignInstance *inst)
{
	UiDesignHost *w;
	UiRect body;
	if (!inst || !inst->dialogReady || !UiDialog_IsOpen(&inst->dialog)) return;
	w = &inst->doc->hosts[inst->host];
	if (UiDialog_Begin(&inst->dialog, inst->ui, w->title, w->w, w->h, &body)) {
		UiDesign_Draw(inst, body);
		UiDialog_End(&inst->dialog, inst->ui);
	}
	UiDesign_DrawOverlay(inst);
}

static int dn_hit_input(UiDesignInstance *inst, UiId hit)
{
	int i;
	if (!inst) return -1;
	for (i = 0; i < inst->stateCount; i++) {
		UiDesignNodeState *st = &inst->states[i];
		if (!st->inited || inst->doc->nodes[i].type != UI_DN_INPUT) continue;
		if (dn_widget_id(inst, i, 1) == hit) return i;
	}
	return -1;
}

static void dn_color_end(UiDesignInstance *inst)
{
	int i;
	for (i = 0; i < inst->stateCount; i++) {
		UiDesignNodeState *st = &inst->states[i];
		if (st->inited && inst->doc->nodes[i].type == UI_DN_COLORSEL)
			UiColorSelect_EndFrame(&st->cs, UiFrame_Now());
	}
}

void UiDesign_MouseDown(UiDesignInstance *inst, float x, float y)
{
	UiId hit;
	int target, i, used = 0;
	if (!inst || !inst->ui) return;
	for (i = 0; i < inst->stateCount; i++) {
		UiDesignNodeState *st = &inst->states[i];
		if (st->inited && inst->doc->nodes[i].type == UI_DN_COLORSEL)
			used |= UiColorSelect_Mouse(&st->cs, inst->ui,
				UI_COLOR_MOUSE_DOWN, x, y);
	}
	if (used) {
		dn_color_end(inst);
		return;
	}
	hit = Ui_HitTest(inst->ui, x, y);
	target = dn_hit_input(inst, hit);
	if (target >= 0) {
		for (i = 0; i < inst->stateCount; i++)
			if (i != target) inst->states[i].input.focus = -1;
	} else {
		/* 点到输入框以外: 释放 UiInput 焦点, 让 TextArea/DatePicker
		 * 等自管焦点的控件能拿到 focusId. */
		for (i = 0; i < inst->stateCount; i++)
			inst->states[i].input.focus = -1;
	}
	for (i = 0; i < inst->stateCount; i++) {
		UiDesignNodeState *st = &inst->states[i];
		if (st->inited && inst->doc->nodes[i].type == UI_DN_INPUT)
			UiInput_MouseDown(&st->input, hit, x);
	}
}

void UiDesign_MouseMove(UiDesignInstance *inst, float x, float y)
{
	int i, used = 0;
	if (!inst) return;
	for (i = 0; i < inst->stateCount; i++) {
		UiDesignNodeState *st = &inst->states[i];
		if (st->inited && inst->doc->nodes[i].type == UI_DN_COLORSEL)
			used |= UiColorSelect_Mouse(&st->cs, inst->ui,
				UI_COLOR_MOUSE_MOVE, x, y);
	}
	if (used) {
		dn_color_end(inst);
		return;
	}
	for (i = 0; i < inst->stateCount; i++) {
		UiDesignNodeState *st = &inst->states[i];
		if (st->inited && inst->doc->nodes[i].type == UI_DN_INPUT)
			UiInput_MouseMove(&st->input, x);
	}
}

void UiDesign_MouseUp(UiDesignInstance *inst)
{
	int i, used = 0;
	if (!inst) return;
	for (i = 0; i < inst->stateCount; i++) {
		UiDesignNodeState *st = &inst->states[i];
		if (st->inited && inst->doc->nodes[i].type == UI_DN_COLORSEL)
			used |= UiColorSelect_Mouse(&st->cs, inst->ui,
				UI_COLOR_MOUSE_UP, 0.0f, 0.0f);
	}
	if (used) {
		dn_color_end(inst);
		return;
	}
	for (i = 0; i < inst->stateCount; i++) {
		UiDesignNodeState *st = &inst->states[i];
		if (st->inited && inst->doc->nodes[i].type == UI_DN_INPUT)
			UiInput_MouseUp(&st->input);
	}
}

static int dn_focus_index(UiDesignInstance *inst)
{
	int i;
	for (i = 0; i < inst->stateCount; i++)
		if (inst->states[i].inited && inst->states[i].input.focus >= 0) return i;
	return -1;
}

int UiDesign_Key(UiDesignInstance *inst, UINT vk)
{
	int i;
	if (!inst) return 0;
	dn_radio_prepare(inst);
	for (i = 0; i < inst->radioStateCount && i < inst->doc->radioGroupCount; i++) {
		UiDesignRadioGroup *rg = &inst->doc->radioGroups[i];
		if (rg->enabled && UiRadioGroup_Key(&inst->radioStates[i].radio,
			inst->ui, vk)) {
			dn_radio_sync(inst);
			return 1;
		}
	}
	for (i = 0; i < inst->stateCount; i++) {
		UiDesignNodeState *st = &inst->states[i];
		UiDesignNode *n;
		if (!st->inited) continue;
		n = &inst->doc->nodes[i];
		if (n->type == UI_DN_DATEPICKER) {
			if (UiDatePicker_Key(&st->dp, inst->pm, inst->ui, vk)) return 1;
		} else if (n->type == UI_DN_COLORSEL) {
			if (UiColorSelect_Key(&st->cs, inst->pm, inst->ui, vk)) return 1;
		} else if (n->type == UI_DN_TEXTAREA) {
			if (UiTextArea_Key(&st->ta, inst->ui, vk)) return 1;
		} else if (n->type == UI_DN_TABS) {
			int before = st->bar.selected;
			if (UiTabBar_Key(&st->bar, inst->ui, vk)) {
				if (st->bar.selected != before) {
					n->selected = st->bar.selected;
					dn_emit_event(inst, i, 2);
				}
				return 1;
			}
		}
	}
	i = dn_focus_index(inst);
	if (i < 0) return 0;
	return UiInput_Key(&inst->states[i].input, inst->ui->hwnd, vk);
}

int UiDesign_Char(UiDesignInstance *inst, wchar_t ch)
{
	int i = dn_focus_index(inst);
	if (!inst) return 0;
	for (i = 0; i < inst->stateCount; i++) {
		UiDesignNodeState *st = &inst->states[i];
		UiDesignNode *n;
		if (!st->inited) continue;
		n = &inst->doc->nodes[i];
		if (n->type == UI_DN_DATEPICKER) {
			if (UiDatePicker_Char(&st->dp, inst->ui, ch)) return 1;
		} else if (n->type == UI_DN_COLORSEL) {
			if (UiColorSelect_Char(&st->cs, inst->ui, ch)) return 1;
		} else if (n->type == UI_DN_TEXTAREA) {
			if (UiTextArea_Char(&st->ta, inst->ui, ch)) return 1;
		}
	}
	i = dn_focus_index(inst);
	if (i < 0) return 0;
	return UiInput_Char(&inst->states[i].input, ch);
}

void UiDesign_OnIme(UiDesignInstance *inst)
{
	int i, focus;
	if (!inst) return;
	for (i = 0; i < inst->stateCount; i++) {
		UiDesignNodeState *st = &inst->states[i];
		if (!st->inited) continue;
		if (inst->doc->nodes[i].type == UI_DN_DATEPICKER)
			UiDatePicker_OnIme(&st->dp, inst->ui);
		else if (inst->doc->nodes[i].type == UI_DN_COLORSEL)
			UiColorSelect_OnIme(&st->cs, inst->ui);
		else if (inst->doc->nodes[i].type == UI_DN_TEXTAREA)
			UiTextArea_OnIme(&st->ta, inst->ui);
	}
	focus = dn_focus_index(inst);
	if (focus >= 0) UiInput_OnIme(&inst->states[focus].input);
}

void UiDesign_Blink(UiDesignInstance *inst)
{
	int i;
	if (!inst) return;
	for (i = 0; i < inst->stateCount; i++) {
		UiDesignNodeState *st = &inst->states[i];
		if (!st->inited) continue;
		if (inst->doc->nodes[i].type == UI_DN_INPUT)
			UiInput_Blink(&st->input);
		else if (inst->doc->nodes[i].type == UI_DN_DATEPICKER)
			UiDatePicker_Blink(&st->dp, inst->ui);
		else if (inst->doc->nodes[i].type == UI_DN_COLORSEL)
			UiColorSelect_Blink(&st->cs, inst->ui);
		else if (inst->doc->nodes[i].type == UI_DN_TEXTAREA)
			UiTextArea_Blink(&st->ta, inst->ui);
	}
}

int UiDesign_Busy(const UiDesignInstance *inst)
{
	int i;
	if (!inst) return 0;
	for (i = 0; i < inst->stateCount; i++) {
		UiDesignNodeState *st = &inst->states[i];
		if (!st->inited) continue;
		if (inst->doc->nodes[i].type == UI_DN_SELECT) {
			if (UiSelect_Busy(&st->select)) return 1;
		} else if (inst->doc->nodes[i].type == UI_DN_TEXTAREA) {
			if (UiTextArea_Busy(&st->ta)) return 1;
		} else if (inst->doc->nodes[i].type == UI_DN_DATEPICKER) {
			if (inst->pm && UiPopupManager_IsOpen(inst->pm, st->dp.id)) return 1;
		} else if (inst->doc->nodes[i].type == UI_DN_COLORSEL) {
			if (inst->pm && UiColorSelect_IsOpen(inst->pm, &st->cs)) return 1;
		}
	}
	if (inst->dialogReady && UiDialog_Busy(&inst->dialog)) return 1;
	return 0;
}
