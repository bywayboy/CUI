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

static void clean_dir(const wchar_t *dir)
{
	static const wchar_t *names[] = {
		L"app.c", L"app.h", L"main.ui.c", L"main.ui.h",
		L"build.mk", L"build.cmd", L"cui_root.txt", L"README.md",
		L".gitignore", L"res\\app.rc", L"res\\app.ico"
	};
	WCHAR p[512];
	int i;
	for (i = 0; i < (int)(sizeof(names) / sizeof(names[0])); i++) {
		lstrcpyW(p, dir); lstrcatW(p, L"\\"); lstrcatW(p, names[i]);
		del_file(p);
	}
	lstrcpyW(p, dir); lstrcatW(p, L"\\res");
	RemoveDirectoryW(p);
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
	UiDesignDoc d;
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
	CHECK(has_sub(buf, "UiDesignInstance_SetEventFn"));
	CHECK(has_sub(buf, "Main_main_Init"));
	CHECK(has_sub(buf, "Main_main_Draw"));
	CHECK(has_sub(buf, "UiApp_Run"));
	CHECK(has_sub(buf, "NO_CRT_NO_DEFAULTLIB"));
	CHECK(has_sub(buf, "\"main.ui.h\""));
	CHECK(!has_sub(buf, "UiNet_Create"));
	CHECK(!has_sub(buf, "on_http_done"));

	CHECK(read_all(pm, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "CUI_ROOT"));
	CHECK(has_sub(buf, "$(BIN)\\Demo_App.exe"));
	CHECK(has_sub(buf, "ui_app.obj"));
	CHECK(has_sub(buf, "gfx_d2d"));
	/* 纯 UI 模板不调用网络, 但 ui_image 依赖 UiNet, 构建仍需链接该层. */
	CHECK(has_sub(buf, "net_tcp.obj"));
	CHECK(has_sub(buf, "ws2_32.lib"));
	CHECK(check_src_refs(buf));

	CHECK(read_all(pb, buf, sizeof(buf)) == 1);
	CHECK(has_sub(buf, "vcvarsall"));
	CHECK(has_sub(buf, "dumpbin"));
	CHECK(has_sub(buf, "=== BUILD OK ==="));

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
	CHECK(has_sub(buf, "Generated by CUI Designer"));
	UiDesign_Free(&d);
}

static void test_generate_net(void)
{
	UiDesignDoc d;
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
	UiDesignDoc d;
	char report[256];
	static char buf[24576];
	int g, v, hw, hd, h2, root, a, b, vd, rd, v2, r2;
	const wchar_t *dir = L"build\\gen\\scaf_ev";

	CreateDirectoryW(L"build\\gen", NULL);
	clean_dir(dir);
	UiDesign_Init(&d);
	g = UiDesign_AddGroup(&d, "main", "group");
	v = UiDesign_AddView(&d, "main", "view");
	UiDesign_View(&d, v)->group = g;
	root = UiDesign_AddNode(&d, v, UI_DN_COLUMN, -1, "root", "Root");
	a = UiDesign_AddNode(&d, v, UI_DN_BUTTON, root, "save", "Save");
	b = UiDesign_AddNode(&d, v, UI_DN_INPUT, root, "name", "Name");
	UiDesign_View(&d, v)->root = root;
	CHECK(UiDesign_SetString(&UiDesign_Node(&d, a)->onClick, "Save"));
	CHECK(UiDesign_SetString(&UiDesign_Node(&d, b)->onChange, "Save"));
	CHECK(UiDesign_SetString(&UiDesign_Node(&d, b)->onClick, "do it!"));
	hw = UiDesign_AddHost(&d, "win", "win", UI_DH_WINDOW, g);
	hd = UiDesign_AddHost(&d, "dlg", "dlg", UI_DH_DIALOG, g);
	h2 = UiDesign_AddHost(&d, "win2", "win2", UI_DH_WINDOW, g);
	CHECK(hw >= 0 && hd >= 0 && h2 >= 0);
	vd = UiDesign_AddView(&d, "dlgview", "dlgview");
	UiDesign_View(&d, vd)->group = g;
	rd = UiDesign_AddNode(&d, vd, UI_DN_COLUMN, -1, "droot", "DRoot");
	UiDesign_View(&d, vd)->root = rd;
	v2 = UiDesign_AddView(&d, "win2view", "win2view");
	UiDesign_View(&d, v2)->group = g;
	r2 = UiDesign_AddNode(&d, v2, UI_DN_COLUMN, -1, "w2root", "W2Root");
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
	CHECK(count_sub(buf, "static void on_Save(") == 1);
	CHECK(count_sub(buf, "static void on_do_it(") == 1);
	CHECK(has_sub(buf, "strcmp(action, \"Save\")"));
	CHECK(has_sub(buf, "strcmp(action, \"do it!\")"));
	CHECK(has_sub(buf, "#include <string.h>"));
	CHECK(has_sub(buf, "main_dlg_DialogOpen"));
	CHECK(has_sub(buf, "main_dlg_DialogDraw"));
	CHECK(has_sub(buf, "其它窗口宿主"));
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
	UiDesignDoc d;
	char report[256];
	int g, v, h;
	WCHAR pc[512];

	CreateDirectoryW(L"build\\gen", NULL);
	UiDesign_Init(&d);
	g = UiDesign_AddGroup(&d, "main", "group");
	v = UiDesign_AddView(&d, "main", "view");
	h = UiDesign_AddHost(&d, "dlg", "dlg", UI_DH_DIALOG, g);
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

void __stdcall startup(void)
{
	char line[160];
	GetCurrentDirectoryW(512, g_root);
	test_event_fn();
	test_generate_ui();
	test_generate_net();
	test_events_and_hosts();
	test_dir_from_file();
	test_invalid();
	sprintf(line, "scaffold_test: %d passed, %d failed\n", g_pass, g_fail);
	out_(line);
	ExitProcess(g_fail ? 1u : 0u);
}