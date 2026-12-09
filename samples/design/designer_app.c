/*
 * designer_app.c - UiApp 回调与入口 (WinMain/startup)
 */
#include "design/designer_internal.h"

Designer g_d;

/* ── App 回调 ───────────────────────────────────────────────────────── */

static void d_on_init(UiApp *app, void *user)
{
	(void)user;
	g_d.app = app;
	UiPopupManager_Init(&g_d.pm);
	d_qr_slots_free();
	UiInput_Init(&g_d.propForm, &app->ui, &app->ime);
	UiTextArea_Init(&g_d.propOptionsForm, Ui_Id("dsn.propoptions", 0, 0), 0);
	UiTextArea_AttachIme(&g_d.propOptionsForm, &app->ime);
	g_d.propForm.count = 0;
	g_d.propField = UiInput_Add(&g_d.propForm, Ui_Id("dsn.prop", 0, 0),
		0, 0, NULL, NULL);
	UiColorSelect_Init(&g_d.propColor, Ui_Id("dsn.propcolor", 0, 0),
		0xFF3B82F6u);
	UiColorSelect_AttachIme(&g_d.propColor, &app->ime);
	g_d.propColorReady = 1;
	g_d.propColorNode = -1;
	UiColorSelect_Init(&g_d.propColorBg, Ui_Id("dsn.propcolorbg", 0, 0),
		0xFFFFFFFFu);
	UiColorSelect_AttachIme(&g_d.propColorBg, &app->ime);
	g_d.propColorBgReady = 1;
	g_d.propColorBgNode = -1;
	UiSelect_Init(&g_d.propRgSelect, Ui_Id("dsn.proprg", 0, 0));
	UiSelect_SetFilterable(&g_d.propRgSelect, 0);
	g_d.propRgReady = 1;
	g_d.propRgNode = -1;
	g_d.propRgOwner = -1;
	UiMenu_Init(&g_d.toolbarMenu, Ui_Id("dsn.tool.menu", 0, 0));
	UiTooltip_Init(&g_d.toolbarTip, Ui_Id("dsn.tool.tip", 0, 0));
	UiTooltip_SetDelay(&g_d.toolbarTip, 400);
	g_d.toolbarMenuN = 0;
	d_code_init();
	UiButtonGroup_Init(&g_d.constraintW, Ui_Id("dsn.cw", 0, 0), UI_BG_SINGLE, 2);
	UiButtonGroup_Init(&g_d.constraintH, Ui_Id("dsn.ch", 0, 0), UI_BG_SINGLE, 2);
	UiButtonGroup_Init(&g_d.constraintAlign, Ui_Id("dsn.ca", 0, 0), UI_BG_SINGLE, 3);
	UiButtonGroup_Init(&g_d.constraintKind, Ui_Id("dsn.ck", 0, 0), UI_BG_SINGLE, 4);
	UiButtonGroup_Init(&g_d.multiAlign, Ui_Id("dsn.ma", 0, 0), UI_BG_SINGLE, 6);
	UiButtonGroup_Init(&g_d.multiDist, Ui_Id("dsn.md", 0, 0), UI_BG_SINGLE, 2);
	UiButtonGroup_SetSelected(&g_d.multiAlign, -1);
	UiButtonGroup_SetSelected(&g_d.multiDist, -1);
	g_d.insertType = -1;
	g_d.zoom = 1.0f;
	g_d.leftW = LEFT_W;
	g_d.rightW = RIGHT_W;
	d_config_load();
	d_nav_init();
	g_d.selWin = g_d.selView = g_d.selGroup = -1;
	g_d.selNode = -1;
	g_d.selKind = DSEL_NODE;
	UiDesign_DefaultDoc(&g_d.doc);
	d_reset_selection();
	d_undo_reset();
	d_status("就绪 · 打开或新建 .cui 工程");
	if (g_d.startupFile && g_d.startupFile[0]) {
		if (UiDesign_LoadFile(&g_d.doc, g_d.startupFile)) {
			d_normalize_modes();
			d_reset_selection();
			d_undo_reset();
			d_set_dir(&g_d.lastDir, g_d.startupFile);
			d_recent_add(g_d.startupFile);
			d_status("已打开 .cui 工程");
		} else {
			d_error("打开失败: .cui 解析错误");
		}
	}
	d_autosave_recover();
}

static void d_on_frame(UiApp *app, void *user)
{
	(void)user;
	UiPopupManager_BeginFrame(&g_d.pm, &app->ui);
	if (g_d.titleDirty != (g_d.doc.dirty != 0)) {
		g_d.titleDirty = g_d.doc.dirty != 0;
		SetWindowTextW(app->hwnd,
			g_d.titleDirty ? L"CUI Designer *" : L"CUI Designer");
	}
	d_preview_update();
	if (g_d.preview && g_d.instReady && !g_d.previewDialogTried &&
	    g_d.selWin >= 0 && g_d.selWin < g_d.doc.hostCount &&
	    g_d.doc.hosts[g_d.selWin].kind == UI_FH_DIALOG) {
		g_d.previewDialogTried = 1;
		UiDesign_DialogOpen(&g_d.inst, Ui_Id("dsn.preview.owner", 0, 0));
	}
	d_draw_all();
	if (g_d.preview && g_d.instReady) {
		UiDesign_DrawOverlay(&g_d.inst);
		if (UiDesign_DialogIsOpen(&g_d.inst)) UiDesign_DialogDraw(&g_d.inst);
	}
	if (!g_d.preview && !g_d.genPreview && g_d.propColorReady) {
		UiColorSelect_DrawPopup(&g_d.propColor, &g_d.pm, &app->ui);
		UiColorSelect_DrawPopup(&g_d.propColorBg, &g_d.pm, &app->ui);
	}
	if (!g_d.preview && !g_d.genPreview && g_d.propRgReady) {
		UiSelect_DrawPopup(&g_d.propRgSelect, &g_d.pm, &app->ui);
		d_rg_combo_commit();
	}
	UiNavBar_DrawPopups(&g_d.nav, &g_d.pm, &app->ui);
	UiMenu_Draw(&g_d.toolbarMenu, &g_d.pm, &app->ui);
	if (g_d.toolbarMenu.changed && g_d.toolbarMenu.item >= 0 &&
	    g_d.toolbarMenu.item < g_d.toolbarMenuN) {
		int idx = g_d.toolbarMenuIdx[g_d.toolbarMenu.item];
		if (idx >= 0 && idx < D_TOOL_ITEM_N)
			d_toolbar_activate(&kToolbarItems[idx]);
	}
	UiTooltip_Draw(&g_d.toolbarTip, &app->ui);
}

static void d_on_after(UiApp *app, void *user)
{
	(void)app; (void)user;
	if (g_d.preview && g_d.instReady) UiDesign_EndFrame(&g_d.inst);
	if (g_d.propColorReady) {
		if (g_d.propColor.committed) {
			g_d.propColor.committed = 0;
			d_undo_push();
		}
		UiColorSelect_EndFrame(&g_d.propColor, UiFrame_Now());
	}
	if (g_d.propColorBgReady) {
		if (g_d.propColorBg.committed) {
			g_d.propColorBg.committed = 0;
			d_undo_push();
		}
		UiColorSelect_EndFrame(&g_d.propColorBg, UiFrame_Now());
	}
}

static void d_on_mouse(UiApp *app, int msg, float x, float y, void *user)
{
	if (!g_d.preview && !g_d.genPreview && g_d.propColorReady &&
	    UiColorSelect_Mouse(&g_d.propColor, &app->ui, msg, x, y)) {
		UiColorSelect_EndFrame(&g_d.propColor, UiFrame_Now());
		UiApp_Invalidate(app);
		return;
	}
	if (!g_d.preview && !g_d.genPreview && g_d.propColorBgReady &&
	    UiColorSelect_Mouse(&g_d.propColorBg, &app->ui, msg, x, y)) {
		UiColorSelect_EndFrame(&g_d.propColorBg, UiFrame_Now());
		UiApp_Invalidate(app);
		return;
	}
	if (msg == UI_APP_MOUSE_DOWN) d_mouse_down(x, y);
	else if (msg == UI_APP_MOUSE_MOVE) d_mouse_move(x, y);
	else if (msg == UI_APP_MOUSE_UP) d_mouse_up();
}

static int d_on_input(UiApp *app, UINT msg, WPARAM wp, LPARAM lp,
	LRESULT *result, void *user)
{
	(void)app; (void)user;
	if (g_d.preview && g_d.instReady &&
	    UiDesign_Input(&g_d.inst, msg, wp, lp)) {
		*result = 0;
		return 1;
	}
	if (msg == WM_CLOSE && (g_d.doc.dirty || d_code_any_dirty())) {
		d_after_edit();
		if (!d_confirm_discard()) {
			*result = 0;
			return 1;
		}
	}
	return 0;
}

static int d_on_nchittest(UiApp *app, int x, int y, LRESULT *hit, void *user)
{
	float s = app && app->scale > 0.0f ? app->scale : 1.0f;
	int top = (int)(TOP_H * s);
	int navRight = (int)(620.0f * s);
	int closeLeft = (int)((app->w - 48.0f) * s);
	(void)user;
	if (y >= 0 && y < top && x >= navRight && x < closeLeft) {
		*hit = HTCAPTION;
		return 1;
	}
	return 0;
}

static int d_on_key(UiApp *app, UINT vk, void *user)
{
	(void)user;
	if (g_d.genPreview) return d_key(vk);
	if (g_d.preview) {
		if (UiPopupManager_Key(&g_d.pm, &app->ui, vk)) return 1;
		return d_key(vk);
	}
	/* 菜单面板打开时它优先 (模态); 其余情况先让输入框/画布消费按键,
	 * 否则编辑中的方向键、空格、回车会被导航栏截走. */
	if (UiPopupManager_IsOpen(&g_d.pm, g_d.nav.id) &&
	    UiNavBar_Key(&g_d.nav, &g_d.pm, &app->ui, vk))
		return 1;
	if (UiPopupManager_IsOpen(&g_d.pm, g_d.toolbarMenu.id) &&
	    UiMenu_Key(&g_d.toolbarMenu, &g_d.pm, &app->ui, vk))
		return 1;
	if (d_key(vk)) return 1;
	if (UiPopupManager_Key(&g_d.pm, &app->ui, vk)) return 1;
	if (UiNavBar_Key(&g_d.nav, &g_d.pm, &app->ui, vk)) return 1;
	return 0;
}

static int d_on_chr(UiApp *app, wchar_t ch, void *user)
{
	(void)app; (void)user;
	return d_chr(ch);
}

static void d_on_ime(UiApp *app, void *user)
{
	(void)app; (void)user;
	d_ime();
}

static void d_on_timer(UiApp *app, void *user)
{
	(void)app; (void)user;
	d_blink();
}

static void d_on_wheel(UiApp *app, float x, float y, float delta, void *user)
{
	float rx = app->w - g_d.rightW - 10.0f;
	float ry = TOP_H + PALETTE_H + GAP;
	(void)user;
	if (g_d.genPreview) return;
	if (!g_d.preview && d_code_visible()) {
		DCodeTab *tb = d_code_active_tab();
		if (tb && UiCodeCompletion_Wheel(&tb->completion, &app->ui, delta)) return;
	}
	if (d_symbols_wheel(x, y, delta)) return;
	if (d_code_hit(x, y) || d_output_hit(x, y)) {
		Ui_OnMouseWheel(&app->ui, x, y, delta);
		return;
	}
	if (!g_d.preview && g_d.propRgReady &&
	    UiPopupManager_IsOpen(&g_d.pm, g_d.propRgSelect.id) &&
	    Ui_RectContains(g_d.propRgSelect.listRc, x, y)) {
		Ui_OnMouseWheel(&app->ui, x, y, delta);
		return;
	}
	if (!g_d.preview && d_in_canvas(x, y) &&
	    (GetKeyState(VK_CONTROL) & 0x8000)) {
		UiRect body = d_canvas_area();
		float old = g_d.zoom, nz;
		float dx, dy;
		UiFormView *vw = d_selview();
		if (!vw) return;
		body.y += 34.0f;
		body.h -= 34.0f;
		nz = old * (delta > 0 ? 1.12f : 0.89f);
		if (nz < 0.35f) nz = 0.35f;
		if (nz > 3.0f) nz = 3.0f;
		dx = (x - g_d.viewTx) / old;
		dy = (y - g_d.viewTy) / old;
		g_d.zoom = nz;
		g_d.panX = (x - dx * nz) - (body.x + (body.w - vw->w * nz) * 0.5f);
		g_d.panY = (y - dy * nz) - (body.y + 10.0f);
		UiApp_Invalidate(app);
		return;
	}
	if (g_d.editActive && g_d.editMultiline &&
	    Ui_RectContains(g_d.propOptionsForm.rc, x, y)) {
		Ui_OnMouseWheel(&app->ui, x, y, delta);
		return;
	}
	if (!g_d.preview && g_d.leftPage == 0 &&
	    x >= 10 && x <= 10 + g_d.leftW && y >= ry) {
		int max = g_d.treeContentH -
			(int)(app->h - TOP_H - PALETTE_H - STATUS_H - GAP * 2 - 34);
		if (max < 0) max = 0;
		g_d.treeScroll -= (int)(delta * 54.0f);
		if (g_d.treeScroll < 0) g_d.treeScroll = 0;
		if (g_d.treeScroll > max) g_d.treeScroll = max;
		UiApp_Invalidate(app);
		return;
	}
	if (x >= rx && y >= ry) {
		int max = g_d.propContentH - (int)(app->h - TOP_H - PALETTE_H - STATUS_H - GAP * 2 - 48);
		if (max < 0) max = 0;
		g_d.propScroll -= (int)(delta * 54.0f);
		if (g_d.propScroll < 0) g_d.propScroll = 0;
		if (g_d.propScroll > max) g_d.propScroll = max;
		UiApp_Invalidate(app);
		return;
	}
	if (g_d.preview && g_d.instReady &&
	    UiDesign_Wheel(&g_d.inst, x, y, delta)) {
		UiApp_Invalidate(app);
		return;
	}
	Ui_OnMouseWheel(&app->ui, x, y, delta);
}

static void d_on_tick(UiApp *app, double dtMs, void *user)
{
	(void)user;
	if (g_d.preview && g_d.instReady && g_d.inst.dialogReady)
		UiDialog_Tick(&g_d.inst.dialog, &app->ui, dtMs);
	if (!g_d.preview && g_d.leftPage == 2)
		UiScrollView_Tick(&g_d.symbolScroll, &app->ui, (float)dtMs);
	d_autosave_tick(dtMs);
}

static void d_on_shutdown(UiApp *app, void *user)
{
	int i;
	(void)app; (void)user;
	d_after_edit();
	if (!g_d.doc.dirty) d_autosave_clear();
	d_config_save();
	for (i = 0; i < g_d.recentN; i++)
		HeapFree(GetProcessHeap(), 0, g_d.recent[i]);
	if (g_d.propColorReady) {
		UiColorSelect_Shutdown(&g_d.propColor);
		g_d.propColorReady = 0;
	}
	if (g_d.propColorBgReady) {
		UiColorSelect_Shutdown(&g_d.propColorBg);
		g_d.propColorBgReady = 0;
	}
	if (g_d.propRgReady) {
		d_rg_combo_clear();
		UiSelect_Shutdown(&g_d.propRgSelect);
		g_d.propRgReady = 0;
	}
	d_preview_shutdown();
	if (g_d.editOrig) HeapFree(GetProcessHeap(), 0, g_d.editOrig);
	g_d.editOrig = NULL;
	UiInput_Shutdown(&g_d.propForm);
	UiTextArea_Shutdown(&g_d.propOptionsForm);
	d_code_shutdown();
	d_qr_slots_free();
	UiDesign_Free(&g_d.doc);
	d_undo_free();
	if (g_d.rects) HeapFree(GetProcessHeap(), 0, g_d.rects);
	g_d.rects = NULL;
	HeapFree(GetProcessHeap(), 0, g_d.lastDir);
	HeapFree(GetProcessHeap(), 0, g_d.startupFile);
	HeapFree(GetProcessHeap(), 0, g_d.genDir);
	HeapFree(GetProcessHeap(), 0, g_d.selSet);
	HeapFree(GetProcessHeap(), 0, g_d.dragList);
	HeapFree(GetProcessHeap(), 0, g_d.treeRows);
	HeapFree(GetProcessHeap(), 0, g_d.props);
	HeapFree(GetProcessHeap(), 0, g_d.propRowRc);
	HeapFree(GetProcessHeap(), 0, g_d.treeCollapsed);
	HeapFree(GetProcessHeap(), 0, g_d.clipboard);
	if (g_d.genFiles) UiDesign_GenFilesFree(g_d.genFiles, g_d.genFileN);
	HeapFree(GetProcessHeap(), 0, g_d.genFiles);
}

static WCHAR *d_parse_startup_file(void)
{
	const WCHAR *p;
	int n = 0, cap;
	WCHAR *out;
	p = GetCommandLineW();
	if (!p) return NULL;
	if (*p == L'"') {
		p++;
		while (*p && *p != L'"') p++;
		if (*p) p++;
	} else {
		while (*p && *p != L' ' && *p != L'\t') p++;
	}
	while (*p == L' ' || *p == L'\t') p++;
	if (!*p) return NULL;
	cap = lstrlenW(p) + 1;
	out = (WCHAR *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)cap * sizeof(*out));
	if (!out) return NULL;
	if (*p == L'"') {
		p++;
		while (*p && *p != L'"') out[n++] = *p++;
	} else {
		while (*p && *p != L' ' && *p != L'\t') out[n++] = *p++;
	}
	out[n] = 0;
	return out;
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
	UiAppCallbacks cb;
	(void)inst; (void)prev; (void)cmd; (void)show;
	ZeroMemory(&g_d, sizeof(g_d));
	g_d.startupFile = d_parse_startup_file();
	UiDesign_AttachHeavy();
	ZeroMemory(&cb, sizeof(cb));
	cb.init = d_on_init;
	cb.frame = d_on_frame;
	cb.input = d_on_input;
	cb.after_frame = d_on_after;
	cb.shutdown = d_on_shutdown;
	cb.animating = d_animating;
	cb.tick = d_on_tick;
	cb.mouse = d_on_mouse;
	cb.wheel = d_on_wheel;
	cb.key = d_on_key;
	cb.chr = d_on_chr;
	cb.ime = d_on_ime;
	cb.timer = d_on_timer;
	cb.nchittest = d_on_nchittest;
	return UiApp_Run(L"CUI Designer", DW_W, DH_H, UI_THEME_LIGHT, &cb, &g_d);
}

#ifdef NO_CRT_NO_DEFAULTLIB
void __security_init_cookie(void);
void __stdcall startup(void)
{
	__security_init_cookie();
	ExitProcess(WinMain(GetModuleHandleW(NULL), NULL, GetCommandLineA(), SW_SHOWDEFAULT));
}
#endif



