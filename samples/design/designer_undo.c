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
	}
	g_d.undoN = 0;
	g_d.undoPos = -1;
}

void d_undo_push(void)
{
	char *j;
	int i;
	if (g_d.undoPos + 1 < g_d.undoN) {
		for (i = g_d.undoPos + 1; i < g_d.undoN; i++) {
			if (g_d.undo[i]) HeapFree(GetProcessHeap(), 0, g_d.undo[i]);
			g_d.undo[i] = NULL;
		}
		g_d.undoN = g_d.undoPos + 1;
	}
	if (g_d.undoN >= (int)(sizeof(g_d.undo) / sizeof(g_d.undo[0]))) {
		if (g_d.undo[0]) HeapFree(GetProcessHeap(), 0, g_d.undo[0]);
		for (i = 1; i < g_d.undoN; i++) g_d.undo[i - 1] = g_d.undo[i];
		g_d.undoN--;
		g_d.undoPos--;
	}
	j = UiDesign_ToJson(&g_d.doc);
	if (!j) return;
	g_d.undo[g_d.undoN++] = j;
	g_d.undoPos = g_d.undoN - 1;
}

void d_undo_reset(void)
{
	d_undo_free();
	d_undo_push();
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

void d_after_edit(void)
{
	if (!g_d.editActive) return;
	if (g_d.editMultiline) {
		char *text = d_textarea_utf8_alloc(&g_d.propOptionsForm);
		if (text) {
			d_prop_apply_text(g_d.editKey, text);
			HeapFree(GetProcessHeap(), 0, text);
		}
	} else {
		char *text = d_edit_utf8_alloc(UiInput_Edit(&g_d.propForm, 0));
		if (text) {
			d_prop_apply_text(g_d.editKey, text);
			HeapFree(GetProcessHeap(), 0, text);
		}
	}
	g_d.editActive = 0;
	g_d.editMultiline = 0;
	g_d.propForm.focus = -1;
	if (g_d.app) UiIme_SetFocus(&g_d.app->ime, NULL);
	Ui_SetFocusId(&g_d.app->ui, UI_ID_NONE);
	d_undo_push();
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
	return mode == UI_DN_SIZE_FILL || mode == UI_DN_SIZE_GROW ? 1 : 0;
}

void d_normalize_modes(void)
{
	UiDesign_NormalizeSizeModes(&g_d.doc);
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
	d_preview_shutdown();
	if (!UiDesign_FromJson(&g_d.doc, g_d.undo[np])) {
		d_error("撤销失败: 模型解析错误");
		return;
	}
	d_normalize_modes();
	g_d.undoPos = np;
	if (g_d.selWin >= g_d.doc.hostCount) g_d.selWin = g_d.doc.hostCount > 0 ? 0 : -1;
	if (g_d.selGroup >= g_d.doc.groupCount) g_d.selGroup = g_d.doc.groupCount > 0 ? 0 : -1;
	if (g_d.selView >= g_d.doc.viewCount) g_d.selView = g_d.doc.viewCount > 0 ? 0 : -1;
	if (g_d.selWin >= 0) g_d.selView = g_d.doc.hosts[g_d.selWin].view;
	g_d.selNode = -1;
	g_d.selRadioGroup = -1;
	g_d.selKind = g_d.selView >= 0 ? DSEL_VIEW : DSEL_WINDOW;
	d_sel_clear();
	if (d_view_root() >= 0) {
		g_d.selNode = d_view_root();
		d_sel_add(g_d.selNode);
	}
	g_d.treeDragIdx = -1;
	g_d.marquee = 0;
	g_d.layoutReady = 0;
	d_status(redo ? "重做" : "撤销");
}

