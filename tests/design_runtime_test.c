/*
 * design_runtime_test.c - 新组件运行时 / 值与状态 API / 布局约束 headless 断言
 * 不链接 heavy 模块: Markdown/WebView 走占位路径.
 */
#include <windows.h>
#include <string.h>
#include "gfx/gfx.h"
#include "ui/ui_design.h"

int sprintf(char *buf, const char *fmt, ...);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);

static int g_pass, g_fail;

static void out_(const char *s)
{
	DWORD n = 0;
	WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)strlen(s), &n, NULL);
}

#define CHECK(c) do { \
	if (c) g_pass++; \
	else { \
		char b_[320]; \
		g_fail++; \
		sprintf(b_, "FAIL line %d: %s\n", __LINE__, #c); \
		out_(b_); \
	} \
} while (0)

static int g_clicks, g_changes;
static char g_last_change[64];

static void on_click(void *user, const char *nodeId)
{
	(void)user; (void)nodeId;
	g_clicks++;
}

static void on_change(void *user, const char *nodeId)
{
	(void)user;
	g_changes++;
	if (nodeId) {
		size_t i = 0;
		while (nodeId[i] && i < sizeof(g_last_change) - 1) {
			g_last_change[i] = nodeId[i];
			i++;
		}
		g_last_change[i] = 0;
	}
}

static LRESULT CALLBACK test_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
	return DefWindowProcW(hwnd, msg, wp, lp);
}

static int mk_view_host(UiDesignDoc *d, int group, int kind, const char *id)
{
	int v = UiDesign_AddView(d, id, id);
	int h = UiDesign_AddHost(d, id, id, kind, group);
	UiDesign_View(d, v)->group = group;
	UiDesign_Host(d, h)->view = v;
	return v;
}

static int has_sub(const char *hay, const char *needle)
{
	int i, k;
	if (!hay || !needle) return 0;
	for (i = 0; hay[i]; i++) {
		for (k = 0; needle[k] && hay[i + k] == needle[k]; k++) {}
		if (!needle[k]) return 1;
	}
	return 0;
}

static int read_all(const WCHAR *path, char *buf, int cap)
{
	HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL,
		OPEN_EXISTING, 0, NULL);
	DWORD n = 0;
	int ok;
	if (f == INVALID_HANDLE_VALUE) return 0;
	ok = ReadFile(f, buf, (DWORD)(cap - 1), &n, NULL);
	CloseHandle(f);
	if (!ok) return 0;
	buf[n] = 0;
	return 1;
}

/* ── 纯布局: min/max / grow / margin / Scroll 内容高 ─────────────────── */

static void test_layout_constraints(void)
{
	UiDesignDoc d;
	UiRect rects[16];
	UiRect client = { 0.0f, 0.0f, 400.0f, 300.0f };
	int v, root, a, b, c, sc, s1, s2;
	UiDesignNode *n;

	UiDesign_Init(&d);
	v = mk_view_host(&d, -1, UI_DH_WINDOW, "win");
	root = UiDesign_AddNode(&d, v, UI_DN_COLUMN, -1, "root", "Root");
	UiDesign_View(&d, v)->root = root;
	n = UiDesign_Node(&d, root);
	n->wMode = UI_DN_SIZE_FILL;
	n->hMode = UI_DN_SIZE_FILL;
	n->gap = 0.0f;

	a = UiDesign_AddNode(&d, v, UI_DN_LABEL, root, "a", "A");
	n = UiDesign_Node(&d, a);
	n->wMode = UI_DN_SIZE_FIXED; n->w = 50.0f;
	n->hMode = UI_DN_SIZE_FIXED; n->h = 20.0f;
	n->minW = 80.0f;
	b = UiDesign_AddNode(&d, v, UI_DN_LABEL, root, "b", "B");
	n = UiDesign_Node(&d, b);
	n->wMode = UI_DN_SIZE_FIXED; n->w = 200.0f;
	n->hMode = UI_DN_SIZE_FIXED; n->h = 20.0f;
	n->maxW = 30.0f;
	c = UiDesign_AddNode(&d, v, UI_DN_LABEL, root, "c", "C");
	n = UiDesign_Node(&d, c);
	n->wMode = UI_DN_SIZE_FILL;
	n->hMode = UI_DN_SIZE_FIXED; n->h = 20.0f;
	n->margin[0] = 10.0f; n->margin[2] = 20.0f;

	CHECK(UiDesign_Layout(&d, v, client, rects, 16) == 1);
	CHECK(rects[a].w == 80.0f);
	CHECK(rects[b].w == 30.0f);
	CHECK(rects[c].x == 10.0f);
	CHECK(rects[c].w == 370.0f);

	UiDesign_Free(&d);

	/* grow 权重 1:3 */
	UiDesign_Init(&d);
	v = mk_view_host(&d, -1, UI_DH_WINDOW, "win");
	root = UiDesign_AddNode(&d, v, UI_DN_ROW, -1, "root", "Root");
	UiDesign_View(&d, v)->root = root;
	n = UiDesign_Node(&d, root);
	n->wMode = UI_DN_SIZE_FILL; n->hMode = UI_DN_SIZE_FILL;
	n->gap = 0.0f;
	a = UiDesign_AddNode(&d, v, UI_DN_LABEL, root, "a", "A");
	UiDesign_Node(&d, a)->wMode = UI_DN_SIZE_GROW;
	UiDesign_Node(&d, a)->grow = 1.0f;
	UiDesign_Node(&d, a)->hMode = UI_DN_SIZE_FILL;
	b = UiDesign_AddNode(&d, v, UI_DN_LABEL, root, "b", "B");
	UiDesign_Node(&d, b)->wMode = UI_DN_SIZE_GROW;
	UiDesign_Node(&d, b)->grow = 3.0f;
	UiDesign_Node(&d, b)->hMode = UI_DN_SIZE_FILL;
	CHECK(UiDesign_Layout(&d, v, client, rects, 16) == 1);
	CHECK(rects[a].w == 100.0f);
	CHECK(rects[b].w == 300.0f);
	UiDesign_Free(&d);

	/* Scroll 内容高 = 子自然高 + margin + gap + padding */
	UiDesign_Init(&d);
	v = mk_view_host(&d, -1, UI_DH_WINDOW, "win");
	sc = UiDesign_AddNode(&d, v, UI_DN_SCROLL, -1, "sc", "Sc");
	UiDesign_View(&d, v)->root = sc;
	n = UiDesign_Node(&d, sc);
	n->wMode = UI_DN_SIZE_FILL; n->hMode = UI_DN_SIZE_FILL;
	n->gap = 5.0f;
	n->padding[1] = 7.0f; n->padding[3] = 9.0f;
	s1 = UiDesign_AddNode(&d, v, UI_DN_LABEL, sc, "s1", "S1");
	UiDesign_Node(&d, s1)->h = 40.0f;
	UiDesign_Node(&d, s1)->margin[1] = 2.0f;
	UiDesign_Node(&d, s1)->margin[3] = 3.0f;
	s2 = UiDesign_AddNode(&d, v, UI_DN_LABEL, sc, "s2", "S2");
	UiDesign_Node(&d, s2)->h = 60.0f;
	CHECK(UiDesign_ScrollContentH(&d, sc) ==
		40.0f + 2.0f + 3.0f + 60.0f + 5.0f + 7.0f + 9.0f);
	CHECK(UiDesign_Layout(&d, v, client, rects, 16) == 1);
	CHECK(rects[s1].y == 7.0f + 2.0f);
	CHECK(rects[s2].y == 7.0f + 2.0f + 40.0f + 3.0f + 5.0f);
	UiDesign_Free(&d);
}

/* ── JSON / codegen: 新类型与非默认字段 ─────────────────────────────── */

static void test_json_codegen(void)
{
	UiDesignDoc d, b;
	char *json;
	char report[256];
	static char buf[32768];
	WCHAR pc[MAX_PATH], ph[MAX_PATH];
	int g, v, root, i, type, idx;
	UiDesignNode *n;
	static const int types[] = {
		UI_DN_SCROLL, UI_DN_MENU, UI_DN_NAVBAR, UI_DN_BUTTONGROUP,
		UI_DN_PAGINATION, UI_DN_LOADING, UI_DN_CODEEDIT,
		UI_DN_MARKDOWN, UI_DN_WEBVIEW
	};

	UiDesign_Init(&d);
	g = UiDesign_AddGroup(&d, "g", "G");
	UiDesign_SetString(&d.groups[g].outputC, "design_runtime_test.ui.c");
	UiDesign_SetString(&d.groups[g].outputH, "design_runtime_test.ui.h");
	v = mk_view_host(&d, g, UI_DH_WINDOW, "win");
	root = UiDesign_AddNode(&d, v, UI_DN_ABSOLUTE, -1, "root", "Root");
	UiDesign_View(&d, v)->root = root;
	UiDesign_Node(&d, root)->wMode = UI_DN_SIZE_FILL;
	UiDesign_Node(&d, root)->hMode = UI_DN_SIZE_FILL;
	for (i = 0; i < 9; i++) {
		char id[32];
		sprintf(id, "n%d", i);
		idx = UiDesign_AddNode(&d, v, types[i], root, id, id);
		CHECK(idx >= 0);
		if (idx < 0) continue;
		n = UiDesign_Node(&d, idx);
		UiDesign_SetString(&n->tip, "提示");
		if (types[i] == UI_DN_MENU || types[i] == UI_DN_NAVBAR ||
		    types[i] == UI_DN_BUTTONGROUP)
			UiDesign_NodeSetOptions(n, "甲,乙,丙");
		if (types[i] == UI_DN_PAGINATION) {
			n->pageTotal = 95;
			n->pageSize = 20;
			n->value = 3.0f;
		}
		if (types[i] == UI_DN_CODEEDIT) {
			UiDesign_NodeSetText(n, "int x;");
			n->syntax = 0;
			n->readonly = 1;
		}
		if (types[i] == UI_DN_MARKDOWN)
			UiDesign_NodeSetText(n, "# 标题");
		if (types[i] == UI_DN_WEBVIEW)
			UiDesign_SetString(&n->src, "https://example.com");
		if (types[i] == UI_DN_BUTTONGROUP) {
			n->mode = UI_BG_SINGLE;
			n->selected = 1;
		}
	}
	idx = UiDesign_AddNode(&d, v, UI_DN_SLIDER, root, "sl", "Sl");
	n = UiDesign_Node(&d, idx);
	n->valueMin = 10.0f;
	n->valueMax = 20.0f;
	n->value = 15.0f;
	idx = UiDesign_AddNode(&d, v, UI_DN_IMAGE, root, "img", "Img");
	n = UiDesign_Node(&d, idx);
	UiDesign_SetString(&n->src, "pic.png");
	n->fit = UI_IMG_FIT_COVER;
	{
		int pv = mk_view_host(&d, g, UI_DH_PANEL, "panel1");
		int pr2 = UiDesign_AddNode(&d, pv, UI_DN_LABEL, -1, "pl", "Pl");
		UiDesign_View(&d, pv)->root = pr2;
	}

	json = UiDesign_ToJson(&d);
	CHECK(json != NULL);
	CHECK(has_sub(json, "\"pageTotal\":95"));
	CHECK(has_sub(json, "\"valueMin\":10"));
	CHECK(has_sub(json, "\"syntax\":0"));
	CHECK(has_sub(json, "\"tip\":"));
	UiDesign_Init(&b);
	CHECK(json && UiDesign_FromJson(&b, json));
	CHECK(UiDesign_FindNode(&b, v, "n4") >= 0);
	idx = UiDesign_FindNode(&b, v, "n4");
	if (idx >= 0) {
		CHECK(b.nodes[idx].pageTotal == 95);
		CHECK(b.nodes[idx].pageSize == 20);
		CHECK(b.nodes[idx].value == 3.0f);
	}
	idx = UiDesign_FindNode(&b, v, "sl");
	if (idx >= 0) {
		CHECK(b.nodes[idx].valueMin == 10.0f);
		CHECK(b.nodes[idx].valueMax == 20.0f);
	}
	idx = UiDesign_FindNode(&b, v, "img");
	if (idx >= 0) {
		CHECK(strcmp(b.nodes[idx].src, "pic.png") == 0);
		CHECK(b.nodes[idx].fit == UI_IMG_FIT_COVER);
	}
	idx = UiDesign_FindNode(&b, v, "n3");
	if (idx >= 0) {
		CHECK(b.nodes[idx].mode == UI_BG_SINGLE);
		CHECK(b.nodes[idx].selected == 1);
		CHECK(strcmp(b.nodes[idx].options, "甲,乙,丙") == 0);
	}
	HeapFree(GetProcessHeap(), 0, json);

	CreateDirectoryW(L"build\\gen_rt", NULL);
	CHECK(UiDesign_GenerateGroup(&d, g, L"build\\gen_rt", report,
		sizeof(report)) == 2);
	lstrcpyW(pc, L"build\\gen_rt\\design_runtime_test.ui.c");
	lstrcpyW(ph, L"build\\gen_rt\\design_runtime_test.ui.h");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "->pageTotal=95"));
	CHECK(has_sub(buf, "->pageSize=20"));
	CHECK(has_sub(buf, "->valueMin=10.000f"));
	CHECK(has_sub(buf, "->syntax=0"));
	CHECK(has_sub(buf, "->readonly=1"));
	CHECK(has_sub(buf, "https://example.com"));
	CHECK(has_sub(buf, "pic.png"));
	CHECK(has_sub(buf, "->fit=1"));
	CHECK(has_sub(buf, "->mode=1"));
	CHECK(has_sub(buf, "提示"));
	CHECK(has_sub(buf, "g_panel1_Draw(UiDesignInstance *inst, UiRect rc)\n{\n    UiDesign_Draw(inst, rc);"));
	CHECK(has_sub(buf, "g_win_Draw(UiDesignInstance *inst, UiRect rc)\n{\n    UiDesign_DrawWindow(inst, rc);"));
	DeleteFileW(pc);
	DeleteFileW(ph);
	UiDesign_Free(&d);
	UiDesign_Free(&b);
}

/* ── 运行时: 值/状态 API / 事件 / Scroll / 占位 ─────────────────────── */

static UiTheme g_theme;
static UiContext g_ctx;
static UiPopupManager g_pm;

static void draw_frame(Gfx *gfx, UiDesignInstance *inst, UiRect rc)
{
	Ui_FxFlush(inst->ui);
	Gfx_Begin(gfx);
	Gfx_Clear(gfx, 0xFF101010u);
	Ui_BeginFrame(inst->ui);
	UiDesign_Draw(inst, rc);
	UiDesign_DrawOverlay(inst);
	Ui_EndFrame(inst->ui);
	CHECK(Gfx_End(gfx) == 1);
	UiDesign_EndFrame(inst);
}

static void click_at(UiDesignInstance *inst, float x, float y)
{
	Ui_OnMouseMove(inst->ui, x, y);
	UiDesign_MouseMove(inst, x, y);
	UiDesign_MouseDown(inst, x, y);
	Ui_OnMouseDown(inst->ui, x, y);
	UiDesign_MouseUp(inst);
	Ui_OnMouseUp(inst->ui, x, y);
}

static void test_runtime(void)
{
	UiDesignDoc d;
	UiDesignInstance inst;
	WNDCLASSEXW wc;
	HWND hwnd = NULL;
	Gfx *g = NULL;
	UiRect rc = { 0.0f, 0.0f, 800.0f, 600.0f };
	int v, root, sl, pr, ring, pg, cb, sw, sel, bg, nav, menu, lbl;
	int sc, s1, s2, ce, md, web, img, ready = 0;
	float x, y, yBefore;
	UiDesignNode *n;

	SetEnvironmentVariableA("SCV2_ULW", "1");
	CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
	UiDesign_Init(&d);
	v = mk_view_host(&d, -1, UI_DH_WINDOW, "win");
	root = UiDesign_AddNode(&d, v, UI_DN_ABSOLUTE, -1, "root", "Root");
	UiDesign_View(&d, v)->root = root;
	n = UiDesign_Node(&d, root);
	n->wMode = UI_DN_SIZE_FILL; n->hMode = UI_DN_SIZE_FILL;

	sl = UiDesign_AddNode(&d, v, UI_DN_SLIDER, root, "sl", "Sl");
	n = UiDesign_Node(&d, sl);
	n->x = 10.0f; n->y = 10.0f; n->w = 200.0f; n->h = 24.0f; n->wMode = UI_DN_SIZE_FIXED;
	n->valueMin = 10.0f; n->valueMax = 20.0f; n->value = 10.0f;
	pr = UiDesign_AddNode(&d, v, UI_DN_PROGRESS, root, "pr", "Pr");
	n = UiDesign_Node(&d, pr);
	n->x = 10.0f; n->y = 40.0f; n->w = 200.0f; n->h = 12.0f; n->wMode = UI_DN_SIZE_FIXED;
	n->valueMin = 0.0f; n->valueMax = 200.0f;
	ring = UiDesign_AddNode(&d, v, UI_DN_RINGPROGRESS, root, "ring", "Ring");
	n = UiDesign_Node(&d, ring);
	n->x = 220.0f; n->y = 10.0f; n->w = 60.0f; n->h = 60.0f; n->wMode = UI_DN_SIZE_FIXED;
	pg = UiDesign_AddNode(&d, v, UI_DN_PAGINATION, root, "pg", "Pg");
	n = UiDesign_Node(&d, pg);
	n->x = 10.0f; n->y = 60.0f; n->w = 300.0f; n->h = 32.0f; n->wMode = UI_DN_SIZE_FIXED;
	n->pageTotal = 95; n->pageSize = 10;
	cb = UiDesign_AddNode(&d, v, UI_DN_CHECKBOX, root, "cb", "Cb");
	n = UiDesign_Node(&d, cb);
	n->x = 10.0f; n->y = 100.0f; n->w = 120.0f; n->h = 24.0f; n->wMode = UI_DN_SIZE_FIXED;
	sw = UiDesign_AddNode(&d, v, UI_DN_SWITCH, root, "sw", "Sw");
	n = UiDesign_Node(&d, sw);
	n->x = 140.0f; n->y = 100.0f; n->w = 60.0f; n->h = 24.0f; n->wMode = UI_DN_SIZE_FIXED;
	sel = UiDesign_AddNode(&d, v, UI_DN_SELECT, root, "sel", "Sel");
	n = UiDesign_Node(&d, sel);
	n->x = 10.0f; n->y = 130.0f; n->w = 160.0f; n->h = 32.0f; n->wMode = UI_DN_SIZE_FIXED;
	UiDesign_NodeSetOptions(n, "甲,乙,丙");
	bg = UiDesign_AddNode(&d, v, UI_DN_BUTTONGROUP, root, "bg", "Bg");
	n = UiDesign_Node(&d, bg);
	n->x = 10.0f; n->y = 170.0f; n->w = 240.0f; n->h = 32.0f; n->wMode = UI_DN_SIZE_FIXED;
	n->mode = UI_BG_SINGLE;
	UiDesign_NodeSetOptions(n, "一,二,三");
	UiDesign_SetString(&n->onChange, "on_bg");
	nav = UiDesign_AddNode(&d, v, UI_DN_NAVBAR, root, "nav", "Nav");
	n = UiDesign_Node(&d, nav);
	n->x = 10.0f; n->y = 210.0f; n->w = 240.0f; n->h = 160.0f; n->wMode = UI_DN_SIZE_FIXED;
	UiDesign_NodeSetOptions(n, "页一,页二");
	menu = UiDesign_AddNode(&d, v, UI_DN_MENU, root, "menu", "Menu");
	n = UiDesign_Node(&d, menu);
	n->x = 300.0f; n->y = 170.0f; n->w = 120.0f; n->h = 32.0f; n->wMode = UI_DN_SIZE_FIXED;
	UiDesign_NodeSetOptions(n, "打开,保存,-,退出");
	lbl = UiDesign_AddNode(&d, v, UI_DN_LABEL, root, "lbl", "Lbl");
	n = UiDesign_Node(&d, lbl);
	n->x = 300.0f; n->y = 10.0f; n->w = 120.0f; n->h = 24.0f; n->wMode = UI_DN_SIZE_FIXED;
	UiDesign_SetString(&n->onClick, "on_lbl");
	UiDesign_SetString(&n->tip, "标签提示");
	sc = UiDesign_AddNode(&d, v, UI_DN_SCROLL, root, "sc", "Sc");
	n = UiDesign_Node(&d, sc);
	n->x = 450.0f; n->y = 10.0f; n->w = 300.0f; n->h = 200.0f; n->wMode = UI_DN_SIZE_FIXED;
	n->gap = 0.0f;
	s1 = UiDesign_AddNode(&d, v, UI_DN_LABEL, sc, "s1", "S1");
	UiDesign_Node(&d, s1)->h = 150.0f;
	UiDesign_Node(&d, s1)->wMode = UI_DN_SIZE_FILL;
	s2 = UiDesign_AddNode(&d, v, UI_DN_LABEL, sc, "s2", "S2");
	UiDesign_Node(&d, s2)->h = 150.0f;
	UiDesign_Node(&d, s2)->wMode = UI_DN_SIZE_FILL;
	ce = UiDesign_AddNode(&d, v, UI_DN_CODEEDIT, root, "ce", "Ce");
	n = UiDesign_Node(&d, ce);
	n->x = 450.0f; n->y = 220.0f; n->w = 300.0f; n->h = 120.0f; n->wMode = UI_DN_SIZE_FIXED;
	UiDesign_NodeSetText(n, "int main;");
	md = UiDesign_AddNode(&d, v, UI_DN_MARKDOWN, root, "md", "Md");
	n = UiDesign_Node(&d, md);
	n->x = 450.0f; n->y = 350.0f; n->w = 300.0f; n->h = 100.0f; n->wMode = UI_DN_SIZE_FIXED;
	UiDesign_NodeSetText(n, "# head");
	web = UiDesign_AddNode(&d, v, UI_DN_WEBVIEW, root, "web", "Web");
	n = UiDesign_Node(&d, web);
	n->x = 10.0f; n->y = 380.0f; n->w = 300.0f; n->h = 120.0f; n->wMode = UI_DN_SIZE_FIXED;
	UiDesign_SetString(&n->src, "https://example.com");
	img = UiDesign_AddNode(&d, v, UI_DN_IMAGE, root, "img", "Img");
	n = UiDesign_Node(&d, img);
	n->x = 10.0f; n->y = 510.0f; n->w = 100.0f; n->h = 60.0f; n->wMode = UI_DN_SIZE_FIXED;
	UiDesign_SetString(&n->src, "no_such_image.png");

	ZeroMemory(&wc, sizeof(wc));
	wc.cbSize = sizeof(wc);
	wc.lpfnWndProc = test_wnd_proc;
	wc.hInstance = GetModuleHandleW(NULL);
	wc.lpszClassName = L"cui_design_rt_test";
	RegisterClassExW(&wc);
	hwnd = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW,
		L"cui_design_rt_test", L"", WS_POPUP, 0, 0, 800, 600,
		NULL, NULL, wc.hInstance, NULL);
	CHECK(hwnd != NULL);
	if (hwnd) {
		CHECK(Gfx_Init(&g, hwnd) == 1);
		if (g) {
			CHECK(Gfx_Resize(g, 800, 600, 1.0f) == 1);
			UiTheme_Init(&g_theme, g);
			Ui_ContextInit(&g_ctx, hwnd, g, &g_theme);
			Ui_SetViewport(&g_ctx, 800.0f, 600.0f, 1.0f);
			UiPopupManager_Init(&g_pm);
			CHECK(UiDesignInstance_Init(&inst, &d, v, &g_ctx, &g_pm, NULL));
			ready = inst.rects != NULL;
		}
	}
	if (ready) {
		draw_frame(g, &inst, rc);

		/* 值 API: 范围映射与钳制 */
		CHECK(UiDesign_SetValue(&inst, "sl", 15.0f) == 1);
		CHECK(UiDesign_GetValue(&inst, "sl") == 15.0f);
		CHECK(UiDesign_SetValue(&inst, "sl", 99.0f) == 1);
		CHECK(UiDesign_GetValue(&inst, "sl") == 20.0f);
		CHECK(UiDesign_SetValue(&inst, "sl", -5.0f) == 1);
		CHECK(UiDesign_GetValue(&inst, "sl") == 10.0f);
		CHECK(UiDesign_SetValue(&inst, "pr", 100.0f) == 1);
		CHECK(UiDesign_GetValue(&inst, "pr") == 100.0f);
		CHECK(UiDesign_SetValue(&inst, "ring", 2.0f) == 1);
		CHECK(UiDesign_GetValue(&inst, "ring") == 1.0f);
		CHECK(UiDesign_SetValue(&inst, "pg", 3.0f) == 1);
		CHECK(UiDesign_GetValue(&inst, "pg") == 3.0f);
		CHECK(UiDesign_SetValue(&inst, "lbl", 1.0f) == 0);
		CHECK(UiDesign_SetValue(&inst, "nope", 1.0f) == 0);
		draw_frame(g, &inst, rc);
		CHECK(UiDesign_GetValue(&inst, "sl") == 10.0f);

		/* 状态 API */
		CHECK(UiDesign_SetChecked(&inst, "cb", 1) == 1);
		CHECK(UiDesign_GetChecked(&inst, "cb") == 1);
		CHECK(UiDesign_SetChecked(&inst, "sw", 1) == 1);
		CHECK(UiDesign_GetChecked(&inst, "sw") == 1);
		CHECK(UiDesign_SetChecked(&inst, "lbl", 1) == 0);
		CHECK(UiDesign_SetSelected(&inst, "sel", 2) == 1);
		CHECK(UiDesign_GetSelected(&inst, "sel") == 2);
		CHECK(UiDesign_SetSelected(&inst, "bg", 1) == 1);
		CHECK(UiDesign_GetSelected(&inst, "bg") == 1);
		CHECK(UiDesign_SetSelected(&inst, "nav", 1) == 1);
		CHECK(UiDesign_GetSelected(&inst, "nav") == 1);
		UiDesign_SetTextValue(&inst, "ce", "void f;");
		CHECK(strcmp(UiDesign_GetText(&inst, "ce"), "void f;") == 0);
		UiDesign_SetTextValue(&inst, "md", "## t");
		CHECK(strcmp(UiDesign_GetText(&inst, "md"), "## t") == 0);
		CHECK(UiDesign_SetEnabled(&inst, "bg", 0) == 1);
		CHECK(d.nodes[bg].enabled == 0);
		CHECK(UiDesign_SetEnabled(&inst, "bg", 1) == 1);
		CHECK(UiDesign_SetVisible(&inst, "lbl", 0) == 1);
		draw_frame(g, &inst, rc);
		CHECK(inst.rects[lbl].w == 0.0f);
		CHECK(UiDesign_SetVisible(&inst, "lbl", 1) == 1);
		draw_frame(g, &inst, rc);
		CHECK(inst.rects[lbl].w == 120.0f);

		/* 事件: Label 点击 / ButtonGroup 选择 */
		CHECK(UiDesign_BindClick(&inst, "lbl", on_click, NULL) == 1);
		CHECK(UiDesign_BindChange(&inst, "bg", on_change, NULL) == 1);
		CHECK(UiDesign_BindClick(&inst, "nope", on_click, NULL) == 0);
		g_clicks = 0; g_changes = 0;
		x = inst.rects[lbl].x + inst.rects[lbl].w * 0.5f;
		y = inst.rects[lbl].y + inst.rects[lbl].h * 0.5f;
		click_at(&inst, x, y);
		CHECK(g_clicks == 1);
		x = inst.rects[bg].x + inst.rects[bg].w * 0.9f;
		y = inst.rects[bg].y + inst.rects[bg].h * 0.5f;
		click_at(&inst, x, y);
		draw_frame(g, &inst, rc);
		CHECK(g_changes >= 1);
		CHECK(strcmp(g_last_change, "bg") == 0);
		CHECK(UiDesign_GetSelected(&inst, "bg") == 2);

		/* Checkbox/Switch 点击 change; Image 点击 click */
		CHECK(UiDesign_BindChange(&inst, "cb", on_change, NULL) == 1);
		CHECK(UiDesign_BindChange(&inst, "sw", on_change, NULL) == 1);
		CHECK(UiDesign_BindClick(&inst, "img", on_click, NULL) == 1);
		g_changes = 0; g_clicks = 0;
		x = inst.rects[cb].x + 8.0f;
		y = inst.rects[cb].y + inst.rects[cb].h * 0.5f;
		click_at(&inst, x, y);
		draw_frame(g, &inst, rc);
		CHECK(g_changes >= 1);
		CHECK(strcmp(g_last_change, "cb") == 0);
		CHECK(UiDesign_GetChecked(&inst, "cb") == 0);
		g_changes = 0;
		x = inst.rects[sw].x + inst.rects[sw].w * 0.5f;
		y = inst.rects[sw].y + inst.rects[sw].h * 0.5f;
		click_at(&inst, x, y);
		draw_frame(g, &inst, rc);
		CHECK(g_changes >= 1);
		CHECK(strcmp(g_last_change, "sw") == 0);
		x = inst.rects[img].x + inst.rects[img].w * 0.5f;
		y = inst.rects[img].y + inst.rects[img].h * 0.5f;
		click_at(&inst, x, y);
		CHECK(g_clicks == 1);

		/* Scroll: 滚轮驱动偏移, 子树随之平移 */
		CHECK(UiDesign_ScrollContentH(&d, sc) == 300.0f);
		yBefore = inst.rects[s2].y;
		x = inst.rects[sc].x + 10.0f;
		y = inst.rects[sc].y + 10.0f;
		CHECK(UiDesign_Wheel(&inst, x, y, -120.0f) == 1);
		CHECK(UiDesign_Wheel(&inst, 5.0f, 5.0f, -120.0f) == 0);
		draw_frame(g, &inst, rc);
		CHECK(inst.states[sc].scroll.offset > 0.0f);
		CHECK(inst.rects[s2].y < yBefore);

		/* Menu: 点击弹出, Busy 为真; Esc 关闭 */
		x = inst.rects[menu].x + inst.rects[menu].w * 0.5f;
		y = inst.rects[menu].y + inst.rects[menu].h * 0.5f;
		click_at(&inst, x, y);
		draw_frame(g, &inst, rc);
		CHECK(UiPopupManager_IsOpen(&g_pm, inst.states[menu].menu.id));
		CHECK(UiDesign_Busy(&inst) == 1);
		UiPopupManager_Key(&g_pm, &g_ctx, VK_ESCAPE);
		draw_frame(g, &inst, rc);
		CHECK(!UiPopupManager_IsOpen(&g_pm, inst.states[menu].menu.id));

		/* Tooltip: 悬停提示进入 pending */
		x = inst.rects[lbl].x + 2.0f;
		y = inst.rects[lbl].y + 2.0f;
		Ui_OnMouseMove(&g_ctx, x, y);
		UiDesign_MouseMove(&inst, x, y);
		CHECK(inst.hoverNode == lbl);
		draw_frame(g, &inst, rc);

		/* Toast: 触发后 Busy, 覆盖层绘制不崩溃 */
		UiDesign_Toast(&inst, "完成", 1);
		CHECK(UiDesign_Busy(&inst) == 1);
		draw_frame(g, &inst, rc);

		/* 占位路径: 未链接 heavy 也能绘制 Markdown/WebView */
		CHECK(inst.states[md].md == NULL);
		CHECK(inst.states[web].web == NULL);
		CHECK(UiDesign_Input(&inst, WM_KEYDOWN, 0, 0) == 0);

		UiDesignInstance_Shutdown(&inst);
	}
	if (g) Gfx_Shutdown(g);
	if (hwnd) DestroyWindow(hwnd);
	UiDesign_Free(&d);
}

void __stdcall startup(void)
{
	char b[128];
	test_layout_constraints();
	test_json_codegen();
	test_runtime();
	sprintf(b, "design_runtime_test: %d passed, %d failed\n", g_pass, g_fail);
	out_(b);
	ExitProcess(g_fail ? 1u : 0u);
}