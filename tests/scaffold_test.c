/*
 * scaffold_test.c - 设计器应用脚手架 headless 断言
 *
 * 只调用 d_scaffold_generate (链接 designer_scaffold.obj), 不建窗口。
 */
#include <windows.h>
#include <string.h>
#include "ui/ui_design.h"
#include "design/designer_internal.h"

static int g_pass, g_fail;
static WCHAR g_root[512];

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

static int read_all(const wchar_t *path, char *buf, int cap)
{
	HANDLE h;
	DWORD n = 0;
	h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
		FILE_ATTRIBUTE_NORMAL, NULL);
	if (h == INVALID_HANDLE_VALUE) return 0;
	if (!ReadFile(h, buf, (DWORD)(cap - 1), &n, NULL)) {
		CloseHandle(h);
		return 0;
	}
	CloseHandle(h);
	buf[n] = 0;
	return 1;
}

static int has_sub(const char *s, const char *sub)
{
	size_t n = strlen(sub), i;
	const char *p = s;
	for (; p && *p; p++) {
		for (i = 0; i < n; i++)
			if (p[i] != sub[i]) break;
		if (i == n) return 1;
		if (!p[i]) return 0;
	}
	return 0;
}

static int write_text(const wchar_t *path, const char *text)
{
	HANDLE h;
	DWORD n = 0;
	h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
		FILE_ATTRIBUTE_NORMAL, NULL);
	if (h == INVALID_HANDLE_VALUE) return 0;
	if (!WriteFile(h, text, (DWORD)strlen(text), &n, NULL)) {
		CloseHandle(h);
		return 0;
	}
	CloseHandle(h);
	return 1;
}

static void del_file(const wchar_t *path)
{
	DeleteFileW(path);
}

static void rm_tree(const wchar_t *dir)
{
	WIN32_FIND_DATAW fd;
	HANDLE h;
	WCHAR pat[512], p[512];
	lstrcpyW(pat, dir); lstrcatW(pat, L"\\*");
	h = FindFirstFileW(pat, &fd);
	if (h == INVALID_HANDLE_VALUE) return;
	do {
		if (fd.cFileName[0] == L'.') continue;
		lstrcpyW(p, dir); lstrcatW(p, L"\\"); lstrcatW(p, fd.cFileName);
		if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) rm_tree(p);
		else DeleteFileW(p);
	} while (FindNextFileW(h, &fd));
	FindClose(h);
	RemoveDirectoryW(dir);
}

static void clean_dir(const wchar_t *dir)
{
	static const wchar_t *names[] = {
		L"app.c", L"app.h", L"main.ui.c", L"main.ui.h",
		L"build.mk", L"build.cmd", L"cui_root.txt", L"README.md",
		L".gitignore"
	};
	WCHAR p[512];
	int i;
	for (i = 0; i < (int)(sizeof(names) / sizeof(names[0])); i++) {
		lstrcpyW(p, dir); lstrcatW(p, L"\\"); lstrcatW(p, names[i]);
		del_file(p);
	}
	lstrcpyW(p, dir); lstrcatW(p, L"\\res");
	rm_tree(p);
	lstrcpyW(p, dir); lstrcatW(p, L"\\cui");
	rm_tree(p);
}

/* 检查 build.mk 引用的每个 $(CUI_ROOT)\src\... 源/着色器都存在. */
static int check_src_refs(const char *mk)
{
	const char *p = mk;
	int seen = 0;
	while ((p = strstr(p, "$(CUI_ROOT)\\src\\")) != NULL) {
		char rel[400];
		WCHAR wpath[512];
		int n = 0;
		p += 16;   /* strlen("$(CUI_ROOT)\\src\\") */
		while (*p && *p != '"' && *p != '\n' && n < (int)sizeof(rel) - 16) {
			rel[n++] = *p++;
		}
		if (n < 3) continue;
		rel[n] = 0;
		lstrcpyW(wpath, L".\\src\\");
		MultiByteToWideChar(CP_UTF8, 0, rel, -1, wpath + 6, 500);
		if (GetFileAttributesW(wpath) == INVALID_FILE_ATTRIBUTES) {
			char b[400];
			sprintf(b, "missing scaffold source: %s\n", rel);
			out_(b);
			return 0;
		}
		seen++;
	}
	return seen >= 40;
}

static void test_generate_ui(void)
{
	UiFormDoc d;
	char report[256];
	static char buf[24576];
	int r;
	WCHAR pc[512], pm[512], pb[512], pr[512];
	const wchar_t *dir = L"build\\gen\\scaf_ui";

	CreateDirectoryW(L"build", NULL);
	CreateDirectoryW(L"build\\gen", NULL);
	clean_dir(dir);
	UiDesign_Init(&d);
	UiDesign_DefaultDoc(&d);
	r = d_scaffold_generate(&d, dir, "Demo App", g_root, D_SCAFFOLD_UI,
		report, sizeof(report));
	CHECK(r > 0);
	CHECK(report[0] != 0);

	lstrcpyW(pc, dir); lstrcatW(pc, L"\\app.c");
	lstrcpyW(pm, dir); lstrcatW(pm, L"\\build.mk");
	lstrcpyW(pb, dir); lstrcatW(pb, L"\\build.cmd");
	lstrcpyW(pr, dir); lstrcatW(pr, L"\\README.md");
	CHECK(GetFileAttributesW(pc) != INVALID_FILE_ATTRIBUTES);
	CHECK(GetFileAttributesW(pm) != INVALID_FILE_ATTRIBUTES);
	CHECK(GetFileAttributesW(pb) != INVALID_FILE_ATTRIBUTES);
	CHECK(GetFileAttributesW(pr) != INVALID_FILE_ATTRIBUTES);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\main.ui.h");
	CHECK(GetFileAttributesW(pc) != INVALID_FILE_ATTRIBUTES);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\res\\app.ico");
	CHECK(GetFileAttributesW(pc) != INVALID_FILE_ATTRIBUTES);

	lstrcpyW(pc, dir); lstrcatW(pc, L"\\app.c");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(!has_sub(buf, "SetEventFn"));
	CHECK(!has_sub(buf, "strcmp(action"));
	CHECK(has_sub(buf, "host_Init(0, &app->ui, &a->pm, &app->ime, a);"));
	CHECK(has_sub(buf, "Main_main_Init"));
	CHECK(has_sub(buf, "Main_main_Draw"));
	CHECK(has_sub(buf, "UiApp_Run"));
	CHECK(has_sub(buf, "NO_CRT_NO_DEFAULTLIB"));
	CHECK(has_sub(buf, "\"main.ui.h\""));
	CHECK(!has_sub(buf, "UiNet_Create"));
	CHECK(!has_sub(buf, "on_http_done"));
	/* 窗口背景由生成的 <host>_Draw 负责, app.c 不再手画. */
	CHECK(!has_sub(buf, "Gfx_FillRoundRectGradV"));
	CHECK(has_sub(buf, "host_DrawOverlay(0);"));
	CHECK(!has_sub(buf, "UiDesign"));

	lstrcpyW(pc, dir); lstrcatW(pc, L"\\main.ui.c");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "UiForm_Layout("));
	CHECK(!has_sub(buf, "UiDesign_"));
	CHECK(!has_sub(buf, "switch (n->type)"));

	CHECK(read_all(pm, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "CUI_ROOT"));
	CHECK(has_sub(buf, "$(BIN)\\Demo_App.exe"));
	CHECK(has_sub(buf, "ui_app.obj"));
	CHECK(has_sub(buf, "ui_code_edit.obj"));
	CHECK(has_sub(buf, "gfx_d2d"));
	/* 纯 UI 模板不调用网络, 但 ui_image 依赖 UiNet, 构建仍需链接该层. */
	CHECK(has_sub(buf, "net_tcp.obj"));
	CHECK(has_sub(buf, "ws2_32.lib"));
	CHECK(has_sub(buf, "app.c app.h $(APP_HEADERS) $(HEADERS) build.mk"));
	CHECK(has_sub(buf, "gen_main.obj: \"main.ui.c\" $(APP_HEADERS) $(HEADERS) build.mk"));
	CHECK(check_src_refs(buf));

	CHECK(read_all(pb, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "vcvarsall"));
	CHECK(has_sub(buf, "dumpbin"));
	CHECK(has_sub(buf, "=== BUILD OK ==="));
	CHECK(has_sub(buf, "SET \"AHDRS=\""));
	CHECK(has_sub(buf, "ECHO APP_HEADERS =!AHDRS!"));
	CHECK(has_sub(buf, "IF NOT DEFINED CUI_ROOT SET \"CUI_ROOT=cui\""));

	/* 自包含: cui/ 源清单 + 默认 CUI_ROOT + 资源目录接线. */
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\cui\\src\\ui\\ui_app.c");
	CHECK(GetFileAttributesW(pc) != INVALID_FILE_ATTRIBUTES);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\cui\\src\\gfx\\gfx_d2d.cpp");
	CHECK(GetFileAttributesW(pc) != INVALID_FILE_ATTRIBUTES);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\cui\\src\\gfx\\grain.hlsl");
	CHECK(GetFileAttributesW(pc) != INVALID_FILE_ATTRIBUTES);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\cui\\src\\ui\\form\\ui_form_layout.c");
	CHECK(GetFileAttributesW(pc) != INVALID_FILE_ATTRIBUTES);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\cui\\src\\ui\\design\\ui_design_runtime.c");
	CHECK(GetFileAttributesW(pc) == INVALID_FILE_ATTRIBUTES);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\cui\\src\\ui\\ui_app.h");
	CHECK(GetFileAttributesW(pc) != INVALID_FILE_ATTRIBUTES);
	/* 纯 UI 也链接 net 层, 源必须一并拷入. */
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\cui\\src\\net\\net_base.c");
	CHECK(GetFileAttributesW(pc) != INVALID_FILE_ATTRIBUTES);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\cui_root.txt");
	CHECK(GetFileAttributesW(pc) == INVALID_FILE_ATTRIBUTES);
	CHECK(read_all(pm, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "!IFNDEF CUI_ROOT\nCUI_ROOT = cui\n!ENDIF"));
	CHECK(!has_sub(buf, "ui_md.obj"));
	CHECK(!has_sub(buf, "ui_webview.obj"));
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\app.c");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "app_set_res_dir(0);"));
	CHECK(has_sub(buf, "host_SetResourceDir(h, exe);"));
	CHECK(has_sub(buf, "GetModuleFileNameW(NULL, exe, MAX_PATH)"));
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\README.md");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "cui/"));

	/* 幂等: 手写文件保留, 生成代码刷新. */
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\app.c");
	CHECK(write_text(pc, "/* USER */\n"));
	r = d_scaffold_generate(&d, dir, "Demo App", g_root, D_SCAFFOLD_UI,
		report, sizeof(report));
	CHECK(r > 0);
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(strcmp(buf, "/* USER */\n") == 0);
	CHECK(has_sub(report, "跳过"));

	lstrcpyW(pc, dir); lstrcatW(pc, L"\\main.ui.c");
	CHECK(write_text(pc, "junk"));
	CHECK(d_scaffold_generate(&d, dir, "Demo App", L".", D_SCAFFOLD_UI,
		report, sizeof(report)) > 0);
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "Generated CUI form code"));
	UiDesign_Free(&d);
}

static void test_generate_net(void)
{
	UiFormDoc d;
	char report[256];
	static char buf[24576];
	int r;
	WCHAR pc[512];
	const wchar_t *dir = L"build\\gen\\scaf_net";

	CreateDirectoryW(L"build\\gen", NULL);
	clean_dir(dir);
	UiDesign_Init(&d);
	UiDesign_DefaultDoc(&d);
	r = d_scaffold_generate(&d, dir, "Net Demo", g_root, D_SCAFFOLD_UI_NET,
		report, sizeof(report));
	CHECK(r > 0);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\app.c");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "#include \"net/ui_net.h\""));
	CHECK(has_sub(buf, "UiNet_Create(NULL)"));
	CHECK(has_sub(buf, "UiNet_Destroy"));
	CHECK(has_sub(buf, "on_http_done"));
	CHECK(has_sub(buf, "UiHttp_Send"));

	lstrcpyW(pc, dir); lstrcatW(pc, L"\\README.md");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "UiNet_Create/Destroy"));

	lstrcpyW(pc, dir); lstrcatW(pc, L"\\build.mk");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "$(BIN)\\Net_Demo.exe"));
	UiDesign_Free(&d);
}

static int count_sub(const char *s, const char *sub)
{
	size_t n = strlen(sub);
	int c = 0;
	const char *p = s;
	while (p && *p && (p = strstr(p, sub)) != NULL) {
		c++;
		p += n;
	}
	return c;
}

static void test_events_and_hosts(void)
{
	UiFormDoc d;
	char report[256];
	static char buf[65536];
	int g, v, hw, hd, h2, root, a, b, vd, rd, v2, r2, rg;
	const wchar_t *dir = L"build\\gen\\scaf_ev";

	CreateDirectoryW(L"build\\gen", NULL);
	clean_dir(dir);
	UiDesign_Init(&d);
	g = UiDesign_AddGroup(&d, "main", "group");
	v = UiDesign_AddView(&d, "main", "view");
	UiDesign_View(&d, v)->group = g;
	root = UiDesign_AddNode(&d, v, UI_FN_COLUMN, -1, "root", "Root");
	a = UiDesign_AddNode(&d, v, UI_FN_BUTTON, root, "save", "Save");
	b = UiDesign_AddNode(&d, v, UI_FN_INPUT, root, "name", "Name");
	UiDesign_View(&d, v)->root = root;
	CHECK(UiDesign_SetString(&UiDesign_Node(&d, a)->onClick, "Save"));
	CHECK(UiDesign_SetString(&UiDesign_Node(&d, b)->onChange, "Save"));
	CHECK(UiDesign_SetString(&UiDesign_Node(&d, b)->onClick, "do it!"));
	rg = UiDesign_RadioGroupAdd(&d, v, "group1", "Group 1");
	CHECK(rg >= 0);
	CHECK(UiDesign_SetString(&UiDesign_RadioGroup(&d, rg)->onChange, "pick"));
	hw = UiDesign_AddHost(&d, "win", "win", UI_FH_WINDOW, g);
	hd = UiDesign_AddHost(&d, "dlg", "dlg", UI_FH_DIALOG, g);
	h2 = UiDesign_AddHost(&d, "win2", "win2", UI_FH_WINDOW, g);
	CHECK(hw >= 0 && hd >= 0 && h2 >= 0);
	vd = UiDesign_AddView(&d, "dlgview", "dlgview");
	UiDesign_View(&d, vd)->group = g;
	rd = UiDesign_AddNode(&d, vd, UI_FN_COLUMN, -1, "droot", "DRoot");
	UiDesign_View(&d, vd)->root = rd;
	v2 = UiDesign_AddView(&d, "win2view", "win2view");
	UiDesign_View(&d, v2)->group = g;
	r2 = UiDesign_AddNode(&d, v2, UI_FN_COLUMN, -1, "w2root", "W2Root");
	UiDesign_View(&d, v2)->root = r2;
	UiDesign_Host(&d, hw)->view = v;
	UiDesign_Host(&d, hd)->view = vd;
	UiDesign_Host(&d, h2)->view = v2;
	CHECK(d_scaffold_generate(&d, dir, "Ev Demo", g_root, D_SCAFFOLD_UI,
		report, sizeof(report)) > 0);
	{
		WCHAR pc[512];
		lstrcpyW(pc, dir); lstrcatW(pc, L"\\app.c");
		CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	}
	CHECK(count_sub(buf, "void on_Save(") == 1);
	CHECK(count_sub(buf, "void on_do_it(") == 1);
	CHECK(has_sub(buf, "void on_Save(void *user, const char *nodeId)"));
	/* 两个挂视图的 Window 宿主 → 低层多窗口壳, 按宿主索引分发. */
	CHECK(has_sub(buf, "#define WIN_COUNT 2"));
	CHECK(!has_sub(buf, "UiApp_Run"));
	CHECK(has_sub(buf, "MsgWaitForMultipleObjectsEx"));
	CHECK(has_sub(buf, "MWMO_ALERTABLE"));
	CHECK(has_sub(buf, "UiTimer_Every(g_timer, 530, blink_tick, NULL);"));
	CHECK(has_sub(buf, "MWin *w = (MWin *)user;"));
	CHECK(has_sub(buf, "case 0: main_win_Init(ui, pm, ime, user); break;"));
	CHECK(has_sub(buf, "case 1: main_win2_Init(ui, pm, ime, user); break;"));
	CHECK(has_sub(buf, "host_Init(w->id, &w->ui, &w->pm, &w->ime, &g_win[w->id]);"));
	CHECK(has_sub(buf, "host_MouseDown(active_host(w), x, y);"));
	CHECK(!has_sub(buf, "UiDesign"));
	CHECK(!has_sub(buf, "strcmp(action"));
	CHECK(!has_sub(buf, "on_event"));
	CHECK(has_sub(buf, "host_DialogOpen(WIN_COUNT + 0, owner);"));
	CHECK(has_sub(buf, "host_DialogDraw(WIN_COUNT + i);"));
	CHECK(has_sub(buf, "host_EndFrame(WIN_COUNT + i);"));
	CHECK(has_sub(buf, "host_DrawOverlay(w->id);"));
	UiDesign_Free(&d);

	/* 无事件文档: 不生成桩/分发表. */
	clean_dir(L"build\\gen\\scaf_noev");
	UiDesign_Init(&d);
	UiDesign_DefaultDoc(&d);
	CHECK(d_scaffold_generate(&d, L"build\\gen\\scaf_noev", "NoEv", g_root,
		D_SCAFFOLD_UI, report, sizeof(report)) > 0);
	{
		WCHAR pc[512];
		lstrcpyW(pc, L"build\\gen\\scaf_noev\\app.c");
		CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	}
	CHECK(!has_sub(buf, "/* TODO: 实现业务"));
	CHECK(!has_sub(buf, "strcmp(action"));
	CHECK(!has_sub(buf, "UiDesign_Bind"));
	UiDesign_Free(&d);
}

/* 已有 app.c: 新增事件只追加缺失的桩, 用户代码原样保留; 原子写不留 .tmp. */
static void test_patch_stubs(void)
{
	UiFormDoc d;
	char report[256];
	static char buf[65536];
	int g, v, h, root, btn;
	WCHAR pc[512];
	const wchar_t *dir = L"build\\gen\\scaf_patch";

	CreateDirectoryW(L"build\\gen", NULL);
	clean_dir(dir);
	UiDesign_Init(&d);
	g = UiDesign_AddGroup(&d, "main", "main");
	v = UiDesign_AddView(&d, "main", "main");
	UiDesign_View(&d, v)->group = g;
	root = UiDesign_AddNode(&d, v, UI_FN_COLUMN, -1, "root", "Root");
	UiDesign_View(&d, v)->root = root;
	btn = UiDesign_AddNode(&d, v, UI_FN_BUTTON, root, "ok", "OK");
	h = UiDesign_AddHost(&d, "win", "win", UI_FH_WINDOW, g);
	UiDesign_Host(&d, h)->view = v;
	CHECK(d_scaffold_generate(&d, dir, "Patch", g_root, D_SCAFFOLD_UI,
		report, sizeof(report)) > 0);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\app.c");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(!has_sub(buf, "void on_Save("));

	/* 用户把 app.c 换成自己的实现 (结尾无换行), 再给按钮加事件. */
	CHECK(write_text(pc, "/* USER_KEEP */"));
	CHECK(UiDesign_SetString(&UiDesign_Node(&d, btn)->onClick, "Save"));
	CHECK(d_scaffold_generate(&d, dir, "Patch", g_root, D_SCAFFOLD_UI,
		report, sizeof(report)) > 0);
	CHECK(has_sub(report, "已补事件桩"));
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "/* USER_KEEP */"));
	CHECK(has_sub(buf, "void on_Save(void *user, const char *nodeId)"));
	CHECK(count_sub(buf, "void on_Save(") == 1);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\app.c.tmp");
	CHECK(GetFileAttributesW(pc) == INVALID_FILE_ATTRIBUTES);

	/* 桩已存在: 不重复追加, 也不报补桩. */
	CHECK(d_scaffold_generate(&d, dir, "Patch", g_root, D_SCAFFOLD_UI,
		report, sizeof(report)) > 0);
	CHECK(!has_sub(report, "已补事件桩"));
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\app.c");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(count_sub(buf, "void on_Save(") == 1);
	UiDesign_Free(&d);
}

/* 单 Window + Dialog: 真实实例/打开函数/输入路由; Panel 给嵌入示例. */
static void test_dialog_single(void)
{
	UiFormDoc d;
	char report[256];
	static char buf[65536];
	int g, v, vd, vp, hw, hd, hp, root, btn, rd, bd, rp;
	WCHAR pc[512];
	const wchar_t *dir = L"build\\gen\\scaf_dlg";

	CreateDirectoryW(L"build\\gen", NULL);
	clean_dir(dir);
	UiDesign_Init(&d);
	g = UiDesign_AddGroup(&d, "main", "group");
	v = UiDesign_AddView(&d, "main", "view");
	UiDesign_View(&d, v)->group = g;
	root = UiDesign_AddNode(&d, v, UI_FN_COLUMN, -1, "root", "Root");
	UiDesign_View(&d, v)->root = root;
	btn = UiDesign_AddNode(&d, v, UI_FN_BUTTON, root, "ok", "OK");
	CHECK(UiDesign_SetString(&UiDesign_Node(&d, btn)->onClick, "Save"));
	vd = UiDesign_AddView(&d, "dlgview", "dlgview");
	UiDesign_View(&d, vd)->group = g;
	rd = UiDesign_AddNode(&d, vd, UI_FN_COLUMN, -1, "droot", "DRoot");
	UiDesign_View(&d, vd)->root = rd;
	bd = UiDesign_AddNode(&d, vd, UI_FN_BUTTON, rd, "dok", "DOK");
	CHECK(UiDesign_SetString(&UiDesign_Node(&d, bd)->onClick, "DAct"));
	vp = UiDesign_AddView(&d, "pnlview", "pnlview");
	UiDesign_View(&d, vp)->group = g;
	rp = UiDesign_AddNode(&d, vp, UI_FN_COLUMN, -1, "proot", "PRoot");
	UiDesign_View(&d, vp)->root = rp;
	hw = UiDesign_AddHost(&d, "win", "win", UI_FH_WINDOW, g);
	hd = UiDesign_AddHost(&d, "dlg", "dlg", UI_FH_DIALOG, g);
	hp = UiDesign_AddHost(&d, "pnl", "pnl", UI_FH_PANEL, g);
	CHECK(hw >= 0 && hd >= 0 && hp >= 0);
	UiDesign_Host(&d, hw)->view = v;
	UiDesign_Host(&d, hd)->view = vd;
	UiDesign_Host(&d, hp)->view = vp;
	CHECK(d_scaffold_generate(&d, dir, "Dlg Demo", g_root, D_SCAFFOLD_UI,
		report, sizeof(report)) > 0);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\app.c");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "UiApp_Run"));
	CHECK(has_sub(buf, "#include \"ui/ui_dialog.h\""));
	CHECK(has_sub(buf, "host_Init(1, &app->ui, &a->pm, &app->ime, a);"));
	CHECK(has_sub(buf, "app_set_res_dir(1);"));
	CHECK(has_sub(buf, "void App_OpenDlg_dlg(UiId owner)"));
	CHECK(has_sub(buf, "host_DialogOpen(1, owner);"));
	CHECK(has_sub(buf, "host_DialogDraw(1);"));
	CHECK(has_sub(buf, "host_EndFrame(1);"));
	CHECK(has_sub(buf, "host_Blink(1);"));
	CHECK(has_sub(buf, "host_Shutdown(1);"));
	CHECK(has_sub(buf, "static int active_host(App *a)"));
	CHECK(has_sub(buf, "if (h != 0 && host_DialogKey(h, vk)) return 1;"));
	CHECK(!has_sub(buf, "UiDesign"));
	CHECK(has_sub(buf, "main_pnl_Draw(Ui_Rect(x, y, w, h));"));
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\app.h");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(!has_sub(buf, "UiDesign") && !has_sub(buf, "设计器"));
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\build.mk");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(!has_sub(buf, "Designer") && !has_sub(buf, "设计器"));
	CHECK(!has_sub(buf, "ui_design_"));
	CHECK(has_sub(buf, "ui_form_layout.obj"));
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\build.cmd");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(!has_sub(buf, "Designer") && !has_sub(buf, "设计器"));
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\README.md");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(!has_sub(buf, "Designer") && !has_sub(buf, "设计器"));
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\cui\\src\\ui\\ui_design.h");
	CHECK(GetFileAttributesW(pc) == INVALID_FILE_ATTRIBUTES);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\cui\\src\\ui\\design");
	CHECK(GetFileAttributesW(pc) == INVALID_FILE_ATTRIBUTES);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\cui\\src\\ui\\ui_form.h");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(!has_sub(buf, "UiDesign") && !has_sub(buf, "ui_design") &&
		!has_sub(buf, "设计器"));
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\cui\\src\\ui\\form\\ui_form_layout.c");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(!has_sub(buf, "UiDesign") && !has_sub(buf, "ui_design") &&
		!has_sub(buf, "设计器"));
	UiDesign_Free(&d);
}

/* 本地图片资源拷入 res/ 并改写路径; http 地址不动; 设计态文档不污染. */
static void test_resources(void)
{
	UiFormDoc d;
	char report[256];
	static char buf[65536];
	int root, img, img2;
	WCHAR pc[512];
	const wchar_t *dir = L"build\\gen\\scaf_res";

	CreateDirectoryW(L"build\\gen", NULL);
	clean_dir(dir);
	CreateDirectoryW(dir, NULL);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\pic.png");
	CHECK(write_text(pc, "PNG-DATA"));
	UiDesign_Init(&d);
	UiDesign_DefaultDoc(&d);
	root = UiDesign_View(&d, 0)->root;
	img = UiDesign_AddNode(&d, 0, UI_FN_IMAGE, root, "pic", "Pic");
	CHECK(img >= 0);
	CHECK(UiDesign_SetString(&UiDesign_Node(&d, img)->src, "pic.png"));
	img2 = UiDesign_AddNode(&d, 0, UI_FN_IMAGE, root, "remote", "Remote");
	CHECK(img2 >= 0);
	CHECK(UiDesign_SetString(&UiDesign_Node(&d, img2)->src,
		"https://example.com/a.png"));
	CHECK(d_scaffold_generate(&d, dir, "Res Demo", g_root, D_SCAFFOLD_UI,
		report, sizeof(report)) > 0);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\res\\pic.png");
	CHECK(GetFileAttributesW(pc) != INVALID_FILE_ATTRIBUTES);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\main.ui.c");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "../res/pic.png"));
	CHECK(has_sub(buf, "https://example.com/a.png"));
	CHECK(!has_sub(buf, "../res/a.png"));
	CHECK(strcmp(UiDesign_Node(&d, img)->src, "pic.png") == 0);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\app.c");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "app_set_res_dir(0);"));
	UiDesign_Free(&d);
}

/* 重型模块按需链接: Markdown → md/gfx_rich; WebView → SDK 头 + DLL 规则. */
static void test_heavy_modules(void)
{
	UiFormDoc d;
	char report[256];
	static char buf[65536];
	int root, n;
	WCHAR pc[512];
	const wchar_t *dir = L"build\\gen\\scaf_md";

	CreateDirectoryW(L"build\\gen", NULL);
	clean_dir(dir);
	UiDesign_Init(&d);
	UiDesign_DefaultDoc(&d);
	root = UiDesign_View(&d, 0)->root;
	n = UiDesign_AddNode(&d, 0, UI_FN_MARKDOWN, root, "md", "Md");
	CHECK(n >= 0);
	CHECK(d_scaffold_generate(&d, dir, "Md Demo", g_root, D_SCAFFOLD_UI,
		report, sizeof(report)) > 0);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\build.mk");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "ui_md.obj"));
	CHECK(has_sub(buf, "gfx_rich.obj"));
	CHECK(has_sub(buf, "gfx_math.obj"));
	CHECK(!has_sub(buf, "ui_design_heavy.obj"));
	CHECK(has_sub(buf, "@cl $(CXXFLAGS) \"$(CUI_ROOT)\\src\\gfx\\gfx_rich.cpp\" /Fo$@"));
	/* 编译式直链: Markdown 工程不再捆绑 webview 源/SDK. */
	CHECK(!has_sub(buf, "ui_webview.obj"));
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\app.c");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(!has_sub(buf, "UiDesign_AttachHeavy"));
	CHECK(!has_sub(buf, "UiDesign"));
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\cui\\src\\ui\\ui_md.c");
	CHECK(GetFileAttributesW(pc) != INVALID_FILE_ATTRIBUTES);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\cui\\src\\gfx\\gfx_rich.cpp");
	CHECK(GetFileAttributesW(pc) != INVALID_FILE_ATTRIBUTES);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\cui\\third_party\\webview2\\include\\WebView2.h");
	CHECK(GetFileAttributesW(pc) == INVALID_FILE_ATTRIBUTES);
	UiDesign_Free(&d);

	dir = L"build\\gen\\scaf_web";
	clean_dir(dir);
	UiDesign_Init(&d);
	UiDesign_DefaultDoc(&d);
	root = UiDesign_View(&d, 0)->root;
	n = UiDesign_AddNode(&d, 0, UI_FN_WEBVIEW, root, "web", "Web");
	CHECK(n >= 0);
	CHECK(d_scaffold_generate(&d, dir, "Web Demo", g_root, D_SCAFFOLD_UI,
		report, sizeof(report)) > 0);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\build.mk");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "ui_webview.obj"));
	CHECK(!has_sub(buf, "ui_md.obj"));
	CHECK(has_sub(buf, "/I\"$(CUI_ROOT)\\third_party\\webview2\\include\""));
	CHECK(has_sub(buf, "all: $(TARGET) $(BIN)\\WebView2Loader.dll"));
	CHECK(has_sub(buf, "$(BIN)\\WebView2Loader.dll: "
		"\"$(CUI_ROOT)\\third_party\\webview2\\x64\\WebView2Loader.dll\""));
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\app.c");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(!has_sub(buf, "UiDesign_AttachHeavy"));
	CHECK(!has_sub(buf, "UiDesign"));
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\cui\\third_party\\webview2\\include\\WebView2.h");
	CHECK(GetFileAttributesW(pc) != INVALID_FILE_ATTRIBUTES);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\cui\\third_party\\webview2\\x64\\WebView2Loader.dll");
	CHECK(GetFileAttributesW(pc) != INVALID_FILE_ATTRIBUTES);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\cui\\src\\ui\\ui_webview.c");
	CHECK(GetFileAttributesW(pc) != INVALID_FILE_ATTRIBUTES);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\cui\\src\\ui\\ui_md.c");
	CHECK(GetFileAttributesW(pc) == INVALID_FILE_ATTRIBUTES);
	UiDesign_Free(&d);
}

static void test_title_escapes(void)
{
	UiFormDoc d;
	char report[256];
	static char buf[24576];
	WCHAR pc[512];
	const wchar_t *dir = L"build\\gen\\scaf_title";

	CreateDirectoryW(L"build\\gen", NULL);
	clean_dir(dir);
	DeleteFileW(L"build\\gen\\scaf_title\\app.c.legacy.bak");
	UiDesign_Init(&d);
	{
		int g = UiDesign_AddGroup(&d, "main", "group");
		int v = UiDesign_AddView(&d, "main", "view");
		int root = UiDesign_AddNode(&d, v, UI_FN_COLUMN, -1, "root", "Root");
		int h;
		UiDesign_View(&d, v)->group = g;
		UiDesign_View(&d, v)->root = root;
		h = UiDesign_AddHost(&d, "win", "主窗口", UI_FH_WINDOW, g);
		UiDesign_Host(&d, h)->view = v;
	}
	CHECK(d_scaffold_generate(&d, dir, "Title", g_root, D_SCAFFOLD_UI,
		report, sizeof(report)) > 0);
	lstrcpyW(pc, dir); lstrcatW(pc, L"\\app.c");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "L\"\\u4E3B\\u7A97\\u53E3\""));

	/* 旧模板把 UTF-8 原字节塞进宽字面量: 重新生成时按文档标题修复. */
	CHECK(write_text(pc, "#include <windows.h>\n"
		"int WINAPI WinMain(HINSTANCE a, HINSTANCE b, LPSTR c, int d)\n{\n"
		"\t(void)a; (void)b; (void)c; (void)d;\n"
		"\treturn UiApp_Run(L\"\xE4\xB8\xBB\xE7\xAA\x97\xE5\x8F\xA3\", 1, 2, 0, 0, 0);\n}\n"));
	CHECK(d_scaffold_generate(&d, dir, "Title", g_root, D_SCAFFOLD_UI,
		report, sizeof(report)) > 0);
	CHECK(has_sub(report, "已迁移"));
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "L\"\\u4E3B\\u7A97\\u53E3\""));
	CHECK(GetFileAttributesW(L"build\\gen\\scaf_title\\app.c.legacy.bak") !=
		INVALID_FILE_ATTRIBUTES);
	UiDesign_Free(&d);
}

static void test_dir_from_file(void)
{
	WCHAR out[64];
	CHECK(d_scaffold_dir_from_file(L"C:\\work\\demo.cui", out, 64) == 0);
	CHECK(lstrcmpW(out, L"C:\\work") == 0);
	CHECK(d_scaffold_dir_from_file(L"C:\\work\\sub\\demo.cui", out, 64) == 0);
	CHECK(lstrcmpW(out, L"C:\\work\\sub") == 0);
	CHECK(d_scaffold_dir_from_file(L"demo.cui", out, 64) == 0);
	CHECK(lstrcmpW(out, L".") == 0);
	CHECK(d_scaffold_dir_from_file(L"", out, 64) == -1);
	CHECK(d_scaffold_dir_from_file(NULL, out, 64) == -1);
	CHECK(d_scaffold_dir_from_file(L"C:\\work\\demo.cui", out, 4) == -1);
	{
		char n[64];
		CHECK(d_scaffold_name_from_file(L"C:\\work\\Demo.cui", n, 64) == 0);
		CHECK(strcmp(n, "Demo") == 0);
		CHECK(d_scaffold_name_from_file(L"C:\\my.dir\\my app.cui", n, 64) == 0);
		CHECK(strcmp(n, "my app") == 0);
		CHECK(d_scaffold_name_from_file(L"C:\\work\\noext", n, 64) == 0);
		CHECK(strcmp(n, "noext") == 0);
		CHECK(d_scaffold_name_from_file(L"C:\\work\\.cui", n, 64) == -1);
	}
	{
		char e[64];
		CHECK(d_scaffold_exe_name("my app", e, 64) == 1);
		CHECK(strcmp(e, "my_app") == 0);
		CHECK(d_scaffold_exe_name("2fast", e, 64) == 1);
		CHECK(strcmp(e, "App_2fast") == 0);
		CHECK(d_scaffold_exe_name("", e, 64) == 1);
		CHECK(strcmp(e, "app") == 0);
		CHECK(d_scaffold_exe_name("tool", e, 3) == 0);
	}
}

static void test_invalid(void)
{
	UiFormDoc d;
	char report[256];
	int g, v, h;
	WCHAR pc[512];

	CreateDirectoryW(L"build\\gen", NULL);
	UiDesign_Init(&d);
	g = UiDesign_AddGroup(&d, "main", "group");
	v = UiDesign_AddView(&d, "main", "view");
	h = UiDesign_AddHost(&d, "dlg", "dlg", UI_FH_DIALOG, g);
	UiDesign_View(&d, v)->group = g;
	UiDesign_Host(&d, h)->view = v;
	CHECK(d_scaffold_generate(&d, L"build\\gen\\scaf_bad", "x", L".",
		D_SCAFFOLD_UI, report, sizeof(report)) == -1);
	CHECK(report[0] != 0);
	UiDesign_Free(&d);

	UiDesign_Init(&d);
	UiDesign_DefaultDoc(&d);
	CHECK(d_scaffold_generate(&d, L"build\\gen\\scaf_bad", "x",
		L"build\\gen\\no_cui_root", D_SCAFFOLD_UI, report,
		sizeof(report)) == -1);
	CHECK(report[0] != 0);
	CHECK(d_scaffold_generate(&d, L"build\\gen\\scaf_bad", "x", L".", 9,
		report, sizeof(report)) == -1);

	/* 名称归一化: 数字开头, 空格/斜杠转 '_'. */
	clean_dir(L"build\\gen\\scaf_name");
	CHECK(d_scaffold_generate(&d, L"build\\gen\\scaf_name",
		"1 bad/name", g_root, D_SCAFFOLD_UI, report, sizeof(report)) > 0);
	lstrcpyW(pc, L"build\\gen\\scaf_name\\build.mk");
	{
		static char mk[24576];
		CHECK(read_all(pc, mk, sizeof(mk)) == 1);
		CHECK(has_sub(mk, "App_1_bad_name.exe"));
	}
	UiDesign_Free(&d);
}

static void test_event_fn(void)
{
	char fn[64];
	CHECK(d_scaffold_event_fn("Save", fn, sizeof(fn)) && strcmp(fn, "on_Save") == 0);
	CHECK(d_scaffold_event_fn("do it!", fn, sizeof(fn)) && strcmp(fn, "on_do_it") == 0);
	CHECK(d_scaffold_event_fn("", fn, sizeof(fn)) && strcmp(fn, "on_action") == 0);
	CHECK(!d_scaffold_event_fn("Save", fn, 4));
}

/* 旧脚手架 app.c 不覆盖策略下必须自动迁移, 否则 SetEventFn 已删除会链接失败. */
static void test_migrate_legacy_app(void)
{
	static const char legacy[] =
		"#include <windows.h>\n"
		"#include <string.h>\n"
		"#include \"ui/ui_app.h\"\n"
		"#include \"ui/ui_popup.h\"\n"
		"#include \"ui/ui_design.h\"\n"
		"#include \"app.h\"\n"
		"#include \"main.ui.h\"\n\n"
		"struct App {\n\tUiPopupManager pm;\n\tUiDesignInstance inst;\n};\n\n"
		"static App g_app;\n\n"
		"App *App_Get(void)\n{\n\treturn &g_app;\n}\n\n"
		"static void on_Save(App *a, const char *nodeId)\n{\n"
		"\t(void)a; (void)nodeId;\n"
		"\t/* USER_BUSINESS_MARK: 用户实现的业务. */\n}\n\n"
		"static void on_event(void *user, UiDesignInstance *inst,\n"
		"\tconst char *nodeId, const char *action, int kind)\n{\n"
		"\tApp *a = (App *)user;\n\t(void)inst; (void)kind;\n"
		"\tif (!action) return;\n"
		"\tif (strcmp(action, \"Save\") == 0) { on_Save(a, nodeId); return; }\n"
		"\t/* TODO: kind 1=click, 2=change; 未命名事件在这里分发. */\n}\n\n"
		"static void on_init(UiApp *app, void *user)\n{\n"
		"\tApp *a = (App *)user;\n\tUiPopupManager_Init(&a->pm);\n"
		"\tmain_win_Init(&a->inst, &app->ui, &a->pm, &app->ime);\n"
		"\tUiDesignInstance_SetEventFn(&a->inst, on_event, a);\n}\n";
	static const char legacy_mk[] =
		"# Generated by CUI Designer scaffold - DO NOT EDIT.\n"
		"CFLAGS = /nologo /c\n\n"
		"CUI_OBJS = $(OBJ)\\ui_design_util.obj $(OBJ)\\ui_design_layout.obj\n"
		"$(OBJ)\\app.obj: app.c app.h $(HEADERS) build.mk\n"
		"\t@echo [app] app.c\n\n"
		"$(OBJ)\\gen_main.obj: \"main.ui.c\" $(HEADERS) build.mk\n"
		"\t@echo [app] main.ui.c\n\n"
		"$(OBJ)\\ui_app.obj: \"$(CUI_ROOT)\\src\\ui\\ui_app.c\" $(HEADERS) build.mk\n"
		"\t@echo [cui] src\\ui\\ui_app.c\n";
	static const char legacy_cmd[] =
		"@ECHO OFF\n"
		"REM Generated by CUI Designer scaffold. Build the app with MSVC x64.\n"
		"SET \"HDRS=\"\n"
		"FOR /R \"%CUI_ROOT%\\src\" %%H IN (*.h *.hpp) DO SET \"HDRS=!HDRS! %%H\"\n"
		"FOR /R . %%H IN (*.h *.hpp) DO SET \"HDRS=!HDRS! %%H\"\n"
		"> \"build\\headers.mk\" ECHO HEADERS =!HDRS!\n"
		"nmake /NOLOGO /f build.mk\n";
	UiFormDoc d;
	int g, v, h, root, btn;
	char report[256];
	static char buf[65536];
	WCHAR pc[512];

	clean_dir(L"build\\gen\\scaf_mig");
	DeleteFileW(L"build\\gen\\scaf_mig\\app.c.legacy.bak");
	DeleteFileW(L"build\\gen\\scaf_mig\\build.mk.legacy.bak");
	DeleteFileW(L"build\\gen\\scaf_mig\\build.cmd.legacy.bak");
	CreateDirectoryW(L"build\\gen\\scaf_mig", NULL);
	UiDesign_Init(&d);
	g = UiDesign_AddGroup(&d, "main", "main");
	v = UiDesign_AddView(&d, "main", "main");
	h = UiDesign_AddHost(&d, "win", "win", UI_FH_WINDOW, g);
	UiDesign_View(&d, v)->group = g;
	UiDesign_Host(&d, h)->view = v;
	root = UiDesign_AddNode(&d, v, UI_FN_ABSOLUTE, -1, "root", "Root");
	UiDesign_View(&d, v)->root = root;
	btn = UiDesign_AddNode(&d, v, UI_FN_BUTTON, root, "ok", "OK");
	CHECK(btn >= 0);
	if (btn >= 0) CHECK(UiDesign_SetString(&UiDesign_Node(&d, btn)->onClick, "Save"));

	lstrcpyW(pc, L"build\\gen\\scaf_mig\\app.c");
	CHECK(write_text(pc, legacy));
	lstrcpyW(pc, L"build\\gen\\scaf_mig\\build.mk");
	CHECK(write_text(pc, legacy_mk));
	lstrcpyW(pc, L"build\\gen\\scaf_mig\\build.cmd");
	CHECK(write_text(pc, legacy_cmd));
	CHECK(d_scaffold_generate(&d, L"build\\gen\\scaf_mig", "Mig", g_root,
		D_SCAFFOLD_UI, report, sizeof(report)) > 0);
	CHECK(has_sub(report, "已迁移"));
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "SET \"AHDRS=\""));
	CHECK(has_sub(buf, "ECHO APP_HEADERS =!AHDRS!"));
	CHECK(!has_sub(buf, "CUI Designer"));
	CHECK(!has_sub(buf, "DO SET \"HDRS=!HDRS! %%H\"\nFOR /R ."));
	CHECK(GetFileAttributesW(L"build\\gen\\scaf_mig\\build.cmd.legacy.bak") !=
		INVALID_FILE_ATTRIBUTES);

	lstrcpyW(pc, L"build\\gen\\scaf_mig\\build.mk");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "app.c app.h $(APP_HEADERS) $(HEADERS) build.mk"));
	CHECK(has_sub(buf, "gen_main.obj: \"main.ui.c\" $(APP_HEADERS) $(HEADERS) build.mk"));
	CHECK(count_sub(buf, "$(APP_HEADERS) $(HEADERS) build.mk") == 2);
	CHECK(!has_sub(buf, "ui_design_"));
	CHECK(has_sub(buf, "ui_form_layout.obj"));
	/* CUI 源仍只依赖 CUI 头文件. */
	CHECK(has_sub(buf, "ui_app.c\" $(HEADERS) build.mk"));
	CHECK(!has_sub(buf, "$(OBJ)\\app.obj: app.c app.h $(HEADERS) build.mk"));
	CHECK(GetFileAttributesW(L"build\\gen\\scaf_mig\\build.mk.legacy.bak") !=
		INVALID_FILE_ATTRIBUTES);

	lstrcpyW(pc, L"build\\gen\\scaf_mig\\app.c");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(!has_sub(buf, "SetEventFn"));
	CHECK(!has_sub(buf, "strcmp(action"));
	CHECK(!has_sub(buf, "static void on_event("));
	CHECK(!has_sub(buf, "UiDesign"));
	CHECK(has_sub(buf, "void on_Save(void *user, const char *nodeId)"));
	CHECK(has_sub(buf, "App *a = (App *)user;"));
	CHECK(has_sub(buf, "host_Init(0, &app->ui, &a->pm, &app->ime, a);"));
	CHECK(GetFileAttributesW(L"build\\gen\\scaf_mig\\app.c.legacy.bak") !=
		INVALID_FILE_ATTRIBUTES);
	lstrcpyW(pc, L"build\\gen\\scaf_mig\\app.c.legacy.bak");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "USER_BUSINESS_MARK"));

	/* 幂等: 再次生成不再迁移, 绑定/依赖不重复. */
	CHECK(d_scaffold_generate(&d, L"build\\gen\\scaf_mig", "Mig", g_root,
		D_SCAFFOLD_UI, report, sizeof(report)) > 0);
	CHECK(!has_sub(report, "已迁移"));
	lstrcpyW(pc, L"build\\gen\\scaf_mig\\app.c");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(!has_sub(buf, "UiDesign"));
	lstrcpyW(pc, L"build\\gen\\scaf_mig\\build.mk");
	CHECK(read_all(pc, buf, sizeof(buf)) == 1);
	CHECK(count_sub(buf, "$(APP_HEADERS) $(HEADERS) build.mk") == 2);
	UiDesign_Free(&d);
}

void __stdcall startup(void)
{
	char line[160];
	GetCurrentDirectoryW(512, g_root);
	test_event_fn();
	test_generate_ui();
	test_generate_net();
	test_events_and_hosts();
	test_dialog_single();
	test_resources();
	test_heavy_modules();
	test_migrate_legacy_app();
	test_patch_stubs();
	test_title_escapes();
	test_dir_from_file();
	test_invalid();
	sprintf(line, "scaffold_test: %d passed, %d failed\n", g_pass, g_fail);
	out_(line);
	ExitProcess(g_fail ? 1u : 0u);
}