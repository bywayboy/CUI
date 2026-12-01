#include <windows.h>
#include <string.h>
#include "gfx/gfx.h"
#include "ui/ui_theme.h"
#include "ui/ui_c_symbols.h"
#include "ui/ui_code_completion.h"

static int g_pass, g_fail;

static void out_(const char *s)
{
	DWORD n = 0;
	WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)strlen(s), &n, NULL);
}

#define CHECK(c) do { \
	if (c) g_pass++; \
	else { \
		char b_[200]; \
		g_fail++; \
		wsprintfA(b_, "FAIL line %d: %s\n", __LINE__, #c); \
		out_(b_); \
	} \
} while (0)

static int same(const wchar_t *a, const wchar_t *b)
{
	while (*a && *a == *b) { a++; b++; }
	return *a == *b;
}

static const UiCSymbol *find_symbol(const UiCSymbolIndex *idx,
	const wchar_t *name, int kind)
{
	int i;
	for (i = 0; i < idx->count; i++) {
		const UiCSymbol *s = UiCSymbolIndex_At(idx, i);
		if (s && s->kind == kind && same(s->name, name)) return s;
	}
	return NULL;
}

static int count_kind(const UiCSymbolIndex *idx, int kind)
{
	int i, n = 0;
	for (i = 0; i < idx->count; i++)
		if (UiCSymbolIndex_At(idx, i)->kind == kind) n++;
	return n;
}

static int wide_offset(const wchar_t *text, const wchar_t *part)
{
	int i, j;
	for (i = 0; text[i]; i++) {
		for (j = 0; part[j] && text[i + j] == part[j]; j++);
		if (!part[j]) return i;
	}
	return -1;
}

static void test_declarations(void)
{
	static const char *src =
		"#define LIMIT 64\r\n"
		"#define SQUARE(x) ((x) * (x))\r\n"
		"#define JOIN(a, b) \\\r\n"
		"  ((a) + (b))\r\n"
		"typedef struct Point {\r\n"
		"  int x;\r\n"
		"  int y;\r\n"
		"} Point;\r\n"
		"typedef union Value { int i; double d; } Value;\r\n"
		"typedef enum Mode { MODE_IDLE, MODE_RUN } Mode;\r\n"
		"struct Node;\r\n"
		"struct Node {\r\n"
		"  int value;\r\n"
		"  struct Node *next;\r\n"
		"};\r\n"
		"static int add(int left, const int right) {\r\n"
		"  int total = left + right, extra = 2;\r\n"
		"  UiRect rc = { 1, 2, 3, 4 };\r\n"
		"  if (total > LIMIT) { int inner = total; total += inner; }\r\n"
		"  total += extra;\r\n"
		"  return total;\r\n"
		"}\r\n"
		"int use(Point *p, void (*callback)(int)) {\r\n"
		"  int local = add(1, 2);\r\n"
		"  callback(local);\r\n"
		"  return local;\r\n"
		"}\r\n"
		"int prototype(const char *text);\r\n";
	UiCSymbolIndex idx;
	const UiCSymbol *s;
	int at, need;
	wchar_t *wide;
	UiCSymbolIndex_Init(&idx);
	CHECK(UiCSymbolIndex_ParseUtf8(&idx, src));
	CHECK(idx.count > 20);
	CHECK(count_kind(&idx, UI_CSYM_FUNCTION) == 3);
	CHECK(count_kind(&idx, UI_CSYM_MACRO) == 3);
	CHECK(count_kind(&idx, UI_CSYM_PARAMETER) == 5);
	CHECK(find_symbol(&idx, L"LIMIT", UI_CSYM_MACRO));
	CHECK(find_symbol(&idx, L"SQUARE", UI_CSYM_MACRO));
	CHECK(find_symbol(&idx, L"JOIN", UI_CSYM_MACRO));
	CHECK(find_symbol(&idx, L"Point", UI_CSYM_STRUCT));
	CHECK(find_symbol(&idx, L"Point", UI_CSYM_TYPEDEF));
	CHECK(find_symbol(&idx, L"Value", UI_CSYM_UNION));
	CHECK(find_symbol(&idx, L"Value", UI_CSYM_TYPEDEF));
	CHECK(find_symbol(&idx, L"Mode", UI_CSYM_ENUM));
	CHECK(find_symbol(&idx, L"Mode", UI_CSYM_TYPEDEF));
	CHECK(find_symbol(&idx, L"Node", UI_CSYM_STRUCT));
	CHECK(!find_symbol(&idx, L"x", UI_CSYM_VARIABLE));
	CHECK(!find_symbol(&idx, L"next", UI_CSYM_VARIABLE));
	s = find_symbol(&idx, L"add", UI_CSYM_FUNCTION);
	CHECK(s && (s->flags & UI_CSYM_F_DEFINITION));
	CHECK(s && (s->flags & UI_CSYM_F_STATIC));
	CHECK(find_symbol(&idx, L"use", UI_CSYM_FUNCTION));
	CHECK(find_symbol(&idx, L"prototype", UI_CSYM_FUNCTION));
	CHECK(find_symbol(&idx, L"left", UI_CSYM_PARAMETER));
	CHECK(find_symbol(&idx, L"right", UI_CSYM_PARAMETER));
	CHECK(find_symbol(&idx, L"p", UI_CSYM_PARAMETER));
	CHECK(find_symbol(&idx, L"callback", UI_CSYM_PARAMETER));
	CHECK(find_symbol(&idx, L"text", UI_CSYM_PARAMETER));
	CHECK(find_symbol(&idx, L"total", UI_CSYM_VARIABLE));
	CHECK(find_symbol(&idx, L"extra", UI_CSYM_VARIABLE));
	CHECK(find_symbol(&idx, L"rc", UI_CSYM_VARIABLE));
	CHECK(find_symbol(&idx, L"inner", UI_CSYM_VARIABLE));
	CHECK(find_symbol(&idx, L"local", UI_CSYM_VARIABLE));
	s = find_symbol(&idx, L"total", UI_CSYM_VARIABLE);
	CHECK(s && (s->flags & UI_CSYM_F_LOCAL));
	CHECK(s && s->line == 17);
	CHECK(s && !same(s->signature, L""));
	CHECK(s && s->endOffset > s->declOffset);

	need = MultiByteToWideChar(CP_UTF8, 0, src, -1, NULL, 0);
	CHECK(need > 0);
	wide = (wchar_t *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)need * sizeof(*wide));
	CHECK(wide != NULL);
	if (wide) {
		MultiByteToWideChar(CP_UTF8, 0, src, -1, wide, need);
		s = find_symbol(&idx, L"add", UI_CSYM_FUNCTION);
		at = wide_offset(wide, L"add");
		CHECK(at >= 0 && s && s->nameOffset == at);
		CHECK(UiCSymbolIndex_FindAt(&idx, at + 1) == s);
		at = wide_offset(wide, L"add(1, 2)");
		CHECK(at >= 0 && !UiCSymbolIndex_FindAt(&idx, at));
		at = wide_offset(wide, L"total += extra");
		CHECK(at >= 0 && !UiCSymbolIndex_FindAt(&idx, at));
		HeapFree(GetProcessHeap(), 0, wide);
	}
	UiCSymbolIndex_Shutdown(&idx);
}

static void test_query(void)
{
	UiCSymbolIndex idx;
	const UiCSymbol *out[16];
	const UiCSymbol *s;
	int n, caret;
	UiCSymbolIndex_Init(&idx);
	CHECK(UiCSymbolIndex_ParseUtf8(&idx,
		"int alpha;\n"
		"int alphabet;\n"
		"int beta;\n"
		"static int run(int count) {\n"
		"  int total = count;\n"
		"  if (total) { int inner = total; total = inner; }\n"
		"  total += count;\n"
		"  return total;\n"
		"}\n"
		"int other(int value) { return value; }\n"));
	n = UiCSymbolIndex_Query(&idx, L"alpha", -1, UI_CSYM_KIND_ALL, out, 16);
	CHECK(n == 2 && same(out[0]->name, L"alpha") && same(out[1]->name, L"alphabet"));
	n = UiCSymbolIndex_Query(&idx, L"ALPHA", -1, UI_CSYM_KIND_ALL, out, 16);
	CHECK(n == 2 && same(out[0]->name, L"alpha") && same(out[1]->name, L"alphabet"));
	n = UiCSymbolIndex_Query(&idx, L"phab", -1, UI_CSYM_KIND_ALL, out, 16);
	CHECK(n == 1 && same(out[0]->name, L"alphabet"));
	n = UiCSymbolIndex_Query(&idx, L"a", -1, UI_CSYM_KIND_ALL, out, 16);
	CHECK(n == 5 && same(out[0]->name, L"alpha") &&
		same(out[1]->name, L"alphabet") && same(out[2]->name, L"beta") &&
		same(out[3]->name, L"total") && same(out[4]->name, L"value"));
	n = UiCSymbolIndex_Query(&idx, L"beta", -1, 1u << UI_CSYM_FUNCTION, out, 16);
	CHECK(n == 0);
	n = UiCSymbolIndex_Query(&idx, L"run", -1, 1u << UI_CSYM_FUNCTION, out, 16);
	CHECK(n == 1 && same(out[0]->name, L"run"));
	CHECK(UiCSymbolIndex_Query(&idx, L"", -1, UI_CSYM_KIND_ALL, out, 0) == 0);
	CHECK(UiCSymbolIndex_Query(&idx, L"", -1, UI_CSYM_KIND_ALL, NULL, 16) == 0);

	s = find_symbol(&idx, L"run", UI_CSYM_FUNCTION);
	CHECK(s != NULL);
	if (!s) { UiCSymbolIndex_Shutdown(&idx); return; }
	caret = s->declOffset + 20;
	s = find_symbol(&idx, L"total", UI_CSYM_VARIABLE);
	CHECK(s != NULL);
	if (!s) { UiCSymbolIndex_Shutdown(&idx); return; }
	caret = s->nameOffset + 2;
	n = UiCSymbolIndex_Query(&idx, L"to", caret, UI_CSYM_KIND_ALL, out, 16);
	CHECK(n == 1 && same(out[0]->name, L"total"));
	n = UiCSymbolIndex_Query(&idx, L"co", caret, UI_CSYM_KIND_ALL, out, 16);
	CHECK(n == 1 && same(out[0]->name, L"count"));
	n = UiCSymbolIndex_Query(&idx, L"va", caret, UI_CSYM_KIND_ALL, out, 16);
	CHECK(n == 0);
	s = find_symbol(&idx, L"inner", UI_CSYM_VARIABLE);
	CHECK(s != NULL);
	if (!s) { UiCSymbolIndex_Shutdown(&idx); return; }
	n = UiCSymbolIndex_Query(&idx, L"inner", s->nameOffset + 2,
		UI_CSYM_KIND_ALL, out, 16);
	CHECK(n == 1 && same(out[0]->name, L"inner"));
	s = find_symbol(&idx, L"total", UI_CSYM_VARIABLE);
	n = UiCSymbolIndex_Query(&idx, L"inner", s->endOffset,
		UI_CSYM_KIND_ALL, out, 16);
	CHECK(n == 0);
	UiCSymbolIndex_Shutdown(&idx);
}

static void test_lexical_and_lifecycle(void)
{
	UiCSymbolIndex idx;
	const UiCSymbol *before;
	unsigned revision;
	UiCSymbolIndex_Init(&idx);
	CHECK(UiCSymbolIndex_ParseUtf8(&idx,
		"/* int fake_comment; struct FakeComment; */\n"
		"const char *s = \"int fake_string; struct FakeString;\";\n"
		"char c = '\\'';\n"
		"// int fake_line; struct FakeLine;\n"
		"static const char *\n"
		"lookup_name(const char *key)\n"
		"{\n"
		"  struct Pair pair = { 0 };\n"
		"  return key;\n"
		"}\n"));
	CHECK(find_symbol(&idx, L"lookup_name", UI_CSYM_FUNCTION));
	CHECK(find_symbol(&idx, L"key", UI_CSYM_PARAMETER));
	CHECK(find_symbol(&idx, L"pair", UI_CSYM_VARIABLE));
	CHECK(!find_symbol(&idx, L"fake_comment", UI_CSYM_VARIABLE));
	CHECK(!find_symbol(&idx, L"fake_string", UI_CSYM_VARIABLE));
	CHECK(!find_symbol(&idx, L"fake_line", UI_CSYM_VARIABLE));
	CHECK(!find_symbol(&idx, L"FakeComment", UI_CSYM_STRUCT));
	CHECK(!find_symbol(&idx, L"FakeString", UI_CSYM_STRUCT));
	CHECK(!find_symbol(&idx, L"FakeLine", UI_CSYM_STRUCT));
	CHECK(find_symbol(&idx, L"s", UI_CSYM_VARIABLE));
	CHECK(find_symbol(&idx, L"c", UI_CSYM_VARIABLE));

	before = find_symbol(&idx, L"lookup_name", UI_CSYM_FUNCTION);
	revision = idx.revision;
	CHECK(!UiCSymbolIndex_ParseWide(&idx, NULL, 1));
	CHECK(idx.revision == revision);
	CHECK(find_symbol(&idx, L"lookup_name", UI_CSYM_FUNCTION) == before);
	CHECK(UiCSymbolIndex_ParseWide(&idx, L"", 0));
	CHECK(idx.count == 0 && idx.revision > revision);
	CHECK(!UiCSymbolIndex_At(&idx, 0));
	CHECK(!UiCSymbolIndex_At(&idx, -1));
	CHECK(!UiCSymbolIndex_FindAt(&idx, 0));
	UiCSymbolIndex_Clear(&idx);
	CHECK(idx.count == 0 && !idx.symbols && !idx.pool);
	UiCSymbolIndex_Shutdown(&idx);
}

static UiCodeCandidate completion_source[6];
static int completion_calls;

static int completion_provider(void *user, UiCodeEdit *ce,
	const wchar_t *prefix, int caret, const UiCodeCandidate **out, int cap)
{
	int i;
	(void)user; (void)ce; (void)caret;
	completion_calls++;
	if (cap > 6) cap = 6;
	for (i = 0; i < cap; i++) *out++ = &completion_source[i];
	CHECK(!prefix[0] || (prefix[0] == L'a' && prefix[1] == L'l'));
	return 6;
}

static void type_prefix(UiCodeCompletion *cc, UiContext *ui, UiCodeEdit *ce)
{
	CHECK(UiCodeEdit_Char(ce, ui, L'a'));
	UiCodeCompletion_Char(cc, ui, ce, L'a', 1000.0);
	CHECK(UiCodeEdit_Char(ce, ui, L'l'));
	UiCodeCompletion_Char(cc, ui, ce, L'l', 1010.0);
}

static void test_completion(void)
{
	UiCodeEdit ce;
	UiCodeCompletion cc;
	UiContext ui;
	UiPopupManager pm;
	completion_source[0].name = L"alphabet";
	completion_source[1].name = L"alpha";
	completion_source[2].name = L"beta";
	completion_source[3].name = L"ALPHA";
	completion_source[4].name = L"gamma_alpha";
	completion_source[4].signature = L"(int value)";
	completion_source[5].name = NULL;
	UiCodeEdit_Init(&ce, 77);
	UiCodeCompletion_Init(&cc, 88);
	UiPopupManager_Init(&pm);
	ZeroMemory(&ui, sizeof(ui));
	ui.focusId = 77;
	UiCodeCompletion_Attach(&cc, &pm, completion_provider, NULL);
	UiCodeEdit_SetTextUtf8(&ce, "");
	UiCodeEdit_GotoOffset(&ce, 0);
	completion_calls = 0;
	type_prefix(&cc, &ui, &ce);
	CHECK(ce.ta.len == 2);
	CHECK(ce.ta.caret == 2);
	CHECK(cc.pending);
	CHECK(cc.deadline == 1130.0);
	UiCodeCompletion_Frame(&cc, &ui, &ce, 1129.0);
	CHECK(!UiCodeCompletion_Open(&cc) && completion_calls == 0);
	UiCodeCompletion_Frame(&cc, &ui, &ce, 1130.0);
	CHECK(UiCodeCompletion_Open(&cc) && completion_calls == 1);
	CHECK(UiCodeCompletion_Count(&cc) == 3);
	CHECK(same(UiCodeCompletion_Name(&cc, 0), L"alphabet"));
	CHECK(same(UiCodeCompletion_Name(&cc, 1), L"alpha"));
	CHECK(same(UiCodeCompletion_Name(&cc, 2), L"gamma_alpha"));
	cc.rows[0] = Ui_Rect(10.0f, 10.0f, 100.0f, 24.0f);
	cc.rows[1] = Ui_Rect(10.0f, 34.0f, 100.0f, 24.0f);
	ui.mouseX = 20.0f; ui.mouseY = 40.0f;
	UiCodeCompletion_Hover(&cc, &ui);
	CHECK(cc.selected == 1);
	CHECK(UiCodeCompletion_Key(&cc, &ui, &ce, VK_UP, 0, 1130.0));
	CHECK(UiCodeCompletion_Key(&cc, &ui, &ce, VK_DOWN, 0, 1130.0));
	CHECK(ce.undoCount == 1);
	CHECK(UiCodeCompletion_Key(&cc, &ui, &ce, VK_TAB, 0, 1130.0));
	CHECK(ce.undoCount == 1);
	CHECK(ce.ta.len == 5 && same(ce.ta.text, L"alpha"));
	CHECK(UiCodeEdit_Undo(&ce) && ce.ta.len == 0);
	CHECK(UiCodeEdit_Redo(&ce) && same(ce.ta.text, L"alpha"));

	UiCodeEdit_SetTextUtf8(&ce, "alXYZ");
	UiCodeEdit_GotoOffset(&ce, 2);
	completion_calls = 0;
	UiCodeCompletion_Char(&cc, &ui, &ce, L' ', 2000.0);
	CHECK(!UiCodeCompletion_Open(&cc));
	UiCodeCompletion_Request(&cc, &ui, &ce, 2000.0);
	CHECK(UiCodeCompletion_Open(&cc));
	CHECK(ce.ta.len == 5 && same(ce.ta.text, L"alXYZ"));
	CHECK(UiCodeCompletion_Key(&cc, &ui, &ce, VK_RETURN, 0, 2000.0));
	CHECK(same(ce.ta.text, L"alphabet"));

	UiCodeEdit_SetTextUtf8(&ce, "// al");
	UiCodeEdit_GotoOffset(&ce, 5);
	completion_calls = 0;
	UiCodeCompletion_Request(&cc, &ui, &ce, 3000.0);
	CHECK(!UiCodeCompletion_Open(&cc) && completion_calls == 0);
	UiCodeEdit_SetTextUtf8(&ce, "/* al");
	UiCodeEdit_GotoOffset(&ce, 4);
	UiCodeCompletion_Request(&cc, &ui, &ce, 3000.0);
	CHECK(!UiCodeCompletion_Open(&cc) && completion_calls == 0);
	UiCodeEdit_SetTextUtf8(&ce, "#define al");
	UiCodeEdit_GotoOffset(&ce, 10);
	UiCodeCompletion_Request(&cc, &ui, &ce, 3000.0);
	CHECK(!UiCodeCompletion_Open(&cc) && completion_calls == 0);
	UiCodeEdit_SetTextUtf8(&ce, "\"al");
	UiCodeEdit_GotoOffset(&ce, 2);
	UiCodeCompletion_Request(&cc, &ui, &ce, 3000.0);
	CHECK(!UiCodeCompletion_Open(&cc) && completion_calls == 0);
	UiCodeEdit_SetTextUtf8(&ce, "'a");
	UiCodeEdit_GotoOffset(&ce, 1);
	UiCodeCompletion_Request(&cc, &ui, &ce, 3000.0);
	CHECK(!UiCodeCompletion_Open(&cc) && completion_calls == 0);
	UiCodeEdit_SetTextUtf8(&ce, "\"al\" alpha");
	UiCodeEdit_GotoOffset(&ce, 7);
	UiCodeCompletion_Request(&cc, &ui, &ce, 3000.0);
	CHECK(UiCodeCompletion_Open(&cc) && completion_calls == 1);
	UiCodeCompletion_Dismiss(&cc, &ui);

	UiCodeEdit_SetTextUtf8(&ce, "");
	UiCodeEdit_GotoOffset(&ce, 0);
	UiCodeCompletion_Dismiss(&cc, &ui);
	type_prefix(&cc, &ui, &ce);
	UiCodeCompletion_Frame(&cc, &ui, &ce, 1130.0);
	CHECK(UiCodeCompletion_Open(&cc));
	CHECK(UiCodeCompletion_Key(&cc, &ui, &ce, VK_RETURN, 1, 1130.0) == 0);
	CHECK(UiCodeCompletion_Open(&cc));
	CHECK(UiCodeCompletion_Key(&cc, &ui, &ce, VK_ESCAPE, 0, 1130.0));
	CHECK(!UiCodeCompletion_Open(&cc));
	UiCodeCompletion_Frame(&cc, &ui, &ce, 1200.0);
	CHECK(!UiCodeCompletion_Open(&cc));
	ui.focusId = 0;
	UiCodeCompletion_Frame(&cc, &ui, &ce, 1200.0);
	CHECK(!UiCodeCompletion_Open(&cc));
	UiCodeCompletion_Shutdown(&cc);
	UiCodeEdit_Shutdown(&ce);
}

static LRESULT CALLBACK completion_test_wnd(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
	return DefWindowProcW(hwnd, msg, wp, lp);
}

static void test_completion_draw_cache(void)
{
	WNDCLASSW wc;
	HWND hwnd;
	Gfx *gfx = NULL;
	UiTheme theme;
	UiContext ui;
	UiCodeEdit ce;
	UiCodeCompletion cc;
	UiPopupManager pm;
	completion_source[0].name = L"alphabet";
	completion_source[0].signature = L"alphabet(int value)";
	ZeroMemory(&wc, sizeof(wc));
	wc.lpfnWndProc = completion_test_wnd;
	wc.hInstance = GetModuleHandleW(NULL);
	wc.lpszClassName = L"cui_code_intel_draw_test";
	RegisterClassW(&wc);
	hwnd = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW,
		wc.lpszClassName, L"", WS_POPUP, 0, 0, 400, 300,
		NULL, NULL, wc.hInstance, NULL);
	CHECK(hwnd != NULL);
	if (!hwnd) { completion_source[0].signature = NULL; return; }
	CHECK(Gfx_Init(&gfx, hwnd) == 1);
	if (!gfx) {
		DestroyWindow(hwnd);
		completion_source[0].signature = NULL;
		return;
	}
	CHECK(Gfx_Resize(gfx, 400, 300, 1.0f) == 1);
	UiTheme_Init(&theme, gfx);
	Ui_ContextInit(&ui, hwnd, gfx, &theme);
	Ui_SetViewport(&ui, 400.0f, 300.0f, 1.0f);
	UiCodeEdit_Init(&ce, 91);
	UiCodeCompletion_Init(&cc, 92);
	UiPopupManager_Init(&pm);
	UiCodeEdit_SetTextUtf8(&ce, "al");
	UiCodeEdit_GotoOffset(&ce, 2);
	ui.focusId = ce.ta.id;
	UiCodeCompletion_Attach(&cc, &pm, completion_provider, NULL);
	UiCodeCompletion_Request(&cc, &ui, &ce, 0.0);
	CHECK(UiCodeCompletion_Open(&cc));
	CHECK(cc.drawName != NULL);
	CHECK(cc.drawName && strcmp(cc.drawName, "alphabet") == 0);
	CHECK(cc.drawSig != NULL);
	CHECK(cc.drawSig && strcmp(cc.drawSig, "alphabet(int value)") == 0);
	UiCodeCompletion_Shutdown(&cc);
	UiCodeEdit_Shutdown(&ce);
	Ui_ContextShutdown(&ui);
	Gfx_Shutdown(gfx);
	DestroyWindow(hwnd);
	completion_source[0].signature = NULL;
}

void __stdcall startup(void)
{
	char line[128];
	test_declarations();
	test_query();
	test_lexical_and_lifecycle();
	test_completion();
	test_completion_draw_cache();
	wsprintfA(line, "code_intel_test: %d passed, %d failed\n", g_pass, g_fail);
	out_(line);
	ExitProcess(g_fail ? 1u : 0u);
}
