/*
 * designer_undo.c - 撤销栈与编辑提交/模式归一化
 */
#include "design/designer_internal.h"

/* ── 撤销 ───────────────────────────────────────────────────────────── */

void d_undo_free(void)
{
	int i;
	for (i = 0; i < g_d.undoN; i++) {
		if (g_d.undo[i]) HeapFree(GetProcessHeap(), 0, g_d.undo[i]);
		g_d.undo[i] = NULL;
		if (g_d.undoSel[i].set) HeapFree(GetProcessHeap(), 0, g_d.undoSel[i].set);
		g_d.undoSel[i].set = NULL;
		g_d.undoSel[i].setN = 0;
	}
	g_d.undoN = 0;
	g_d.undoPos = -1;
	g_d.undoSavedPos = -1;
}

static void d_undo_sel_capture(DUndoSel *s)
{
	int i;
	s->kind = g_d.selKind;
	s->win = g_d.selWin;
	s->view = g_d.selView;
	s->group = g_d.selGroup;
	s->node = g_d.selNode;
	s->rg = g_d.selRadioGroup;
	s->set = NULL;
	s->setN = 0;
	if (g_d.selSetN > 0) {
		s->set = (int *)HeapAlloc(GetProcessHeap(), 0,
			(SIZE_T)g_d.selSetN * sizeof(int));
		if (s->set) {
			for (i = 0; i < g_d.selSetN; i++) s->set[i] = g_d.selSet[i];
			s->setN = g_d.selSetN;
		}
	}
}

void d_doc_touch(void)
{
	g_d.docRev++;
}

void d_undo_push(void)
{
	char *j;
	int i;
	d_doc_touch();
	if (g_d.undoPos + 1 < g_d.undoN) {
		for (i = g_d.undoPos + 1; i < g_d.undoN; i++) {
			if (g_d.undo[i]) HeapFree(GetProcessHeap(), 0, g_d.undo[i]);
			g_d.undo[i] = NULL;
			if (g_d.undoSel[i].set) HeapFree(GetProcessHeap(), 0, g_d.undoSel[i].set);
			g_d.undoSel[i].set = NULL;
			g_d.undoSel[i].setN = 0;
		}
		g_d.undoN = g_d.undoPos + 1;
	}
	if (g_d.undoN >= (int)(sizeof(g_d.undo) / sizeof(g_d.undo[0]))) {
		if (g_d.undo[0]) HeapFree(GetProcessHeap(), 0, g_d.undo[0]);
		if (g_d.undoSel[0].set) HeapFree(GetProcessHeap(), 0, g_d.undoSel[0].set);
		for (i = 1; i < g_d.undoN; i++) {
			g_d.undo[i - 1] = g_d.undo[i];
			g_d.undoSel[i - 1] = g_d.undoSel[i];
		}
		g_d.undoSel[g_d.undoN - 1].set = NULL;
		g_d.undoSel[g_d.undoN - 1].setN = 0;
		g_d.undoN--;
		g_d.undoPos--;
	}
	j = UiDesign_ToJson(&g_d.doc);
	if (!j) return;
	g_d.undo[g_d.undoN] = j;
	d_undo_sel_capture(&g_d.undoSel[g_d.undoN]);
	g_d.undoN++;
	g_d.undoPos = g_d.undoN - 1;
}

void d_undo_reset(void)
{
	d_undo_free();
	d_undo_push();
	g_d.undoSavedPos = g_d.undoPos;
}

static char *d_wtext_utf8_alloc(const wchar_t *text, int len)
{
	char *p;
	int n;
	if (!text || len <= 0) {
		p = (char *)HeapAlloc(GetProcessHeap(), 0, 1);
		if (p) p[0] = 0;
		return p;
	}
	n = WideCharToMultiByte(CP_UTF8, 0, text, len, NULL, 0, NULL, NULL);
	if (n <= 0) return NULL;
	p = (char *)HeapAlloc(GetProcessHeap(), 0, (size_t)n + 1);
	if (!p) return NULL;
	WideCharToMultiByte(CP_UTF8, 0, text, len, p, n, NULL, NULL);
	p[n] = 0;
	return p;
}

char *d_textarea_utf8_alloc(const UiTextArea *ta)
{
	return ta ? d_wtext_utf8_alloc(ta->text, ta->len) : NULL;
}

char *d_edit_utf8_alloc(const UiEdit *e)
{
	return e ? d_wtext_utf8_alloc(e->text, e->len) : NULL;
}

void d_edit_set_orig(const char *text)
{
	if (g_d.editOrig) HeapFree(GetProcessHeap(), 0, g_d.editOrig);
	g_d.editOrig = d_strdup(text ? text : "");
	g_d.editApplied = 0;
}

static void d_edit_end(void)
{
	g_d.editActive = 0;
	g_d.editMultiline = 0;
	g_d.editInline = 0;
	g_d.editApplied = 0;
	g_d.propForm.focus = -1;
	if (g_d.editOrig) HeapFree(GetProcessHeap(), 0, g_d.editOrig);
	g_d.editOrig = NULL;
	if (g_d.app) UiIme_SetFocus(&g_d.app->ime, NULL);
	Ui_SetFocusId(&g_d.app->ui, UI_ID_NONE);
}

void d_after_edit(void)
{
	if (!g_d.editActive) return;
	d_prop_apply_edit();
	if (g_d.editApplied) d_undo_push();
	d_edit_end();
}

void d_edit_cancel(void)
{
	if (!g_d.editActive) return;
	if (g_d.editApplied && g_d.editOrig)
		d_prop_apply_text(g_d.editKey, g_d.editOrig);
	d_edit_end();
	if (g_d.undoPos == g_d.undoSavedPos) g_d.doc.dirty = 0;
	if (g_d.app) UiApp_Invalidate(g_d.app);
}

int d_view_root(void)
{
	if (g_d.selView >= 0 && g_d.selView < g_d.doc.viewCount)
		return g_d.doc.views[g_d.selView].root;
	return -1;
}

static int d_host_root(int host)
{
	int v;
	if (host < 0 || host >= g_d.doc.hostCount) return -1;
	v = g_d.doc.hosts[host].view;
	if (v < 0 || v >= g_d.doc.viewCount) return -1;
	return g_d.doc.views[v].root;
}

int d_mode_index(int mode)
{
	return mode == UI_FN_SIZE_FILL || mode == UI_FN_SIZE_GROW ? 1 : 0;
}

void d_normalize_modes(void)
{
	UiForm_NormalizeSizeModes(&g_d.doc);
}

void d_undo_step(int redo)
{
	int np;
	if (redo) {
		if (g_d.undoPos + 1 >= g_d.undoN) return;
		np = g_d.undoPos + 1;
	} else {
		if (g_d.undoPos <= 0) return;
		np = g_d.undoPos - 1;
	}
	if (!g_d.undo[np]) return;
	d_interaction_cancel();
	d_preview_shutdown();
	if (!UiDesign_FromJson(&g_d.doc, g_d.undo[np])) {
		d_error("撤销失败: 模型解析错误");
		return;
	}
	d_normalize_modes();
	g_d.undoPos = np;
	g_d.doc.dirty = (np != g_d.undoSavedPos);
	d_doc_touch();
	if (g_d.selWin >= g_d.doc.hostCount) g_d.selWin = g_d.doc.hostCount > 0 ? 0 : -1;
	if (g_d.selGroup >= g_d.doc.groupCount) g_d.selGroup = g_d.doc.groupCount > 0 ? 0 : -1;
	if (g_d.selView >= g_d.doc.viewCount) g_d.selView = g_d.doc.viewCount > 0 ? 0 : -1;
	if (g_d.selWin >= 0) g_d.selView = g_d.doc.hosts[g_d.selWin].view;
	g_d.selNode = -1;
	g_d.selRadioGroup = -1;
	d_sel_clear();
	{
		const DUndoSel *s = &g_d.undoSel[np];
		int i, nc = g_d.doc.nodeCount;
		if (s->win >= 0 && s->win < g_d.doc.hostCount) g_d.selWin = s->win;
		if (s->group >= 0 && s->group < g_d.doc.groupCount) g_d.selGroup = s->group;
		if (s->view >= 0 && s->view < g_d.doc.viewCount) g_d.selView = s->view;
		else if (g_d.selWin >= 0) g_d.selView = g_d.doc.hosts[g_d.selWin].view;
		if (s->kind == DSEL_NODE && s->node >= 0 && s->node < nc) {
			g_d.selKind = DSEL_NODE;
			g_d.selNode = s->node;
			for (i = 0; i < s->setN; i++)
				if (s->set[i] >= 0 && s->set[i] < nc) d_sel_add(s->set[i]);
			if (g_d.selSetN == 0) d_sel_add(s->node);
		} else if (s->kind == DSEL_RADIOGROUP && s->rg >= 0 &&
		           s->rg < d_rg_count()) {
			d_sel_radio_group(s->rg);
		} else if (s->kind == DSEL_WINDOW && g_d.selWin >= 0) {
			g_d.selKind = DSEL_WINDOW;
		} else if (s->kind == DSEL_GROUP && g_d.selGroup >= 0) {
			g_d.selKind = DSEL_GROUP;
		} else if (g_d.selView >= 0) {
			g_d.selKind = DSEL_VIEW;
			if (d_view_root() >= 0) {
				g_d.selNode = d_view_root();
				d_sel_add(g_d.selNode);
			}
		} else {
			g_d.selKind = DSEL_WINDOW;
		}
	}
	g_d.treeDragIdx = -1;
	g_d.marquee = 0;
	g_d.layoutReady = 0;
	d_status(redo ? "重做" : "撤销");
}

void d_undo_command(int redo)
{
	if (d_code_visible()) d_code_undo(redo);
	else d_undo_step(redo);
}

