/*
 * code_edit_test.c - UiCodeEdit 无窗口断言 (行号/跳行/只读)
 */
#include <windows.h>
#include <string.h>
#include "ui/ui_code_edit.h"

static int g_pass, g_fail;
static UiTheme g_theme;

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
		sprintf(b_, "FAIL line %d: %s\n", __LINE__, #c); \
		out_(b_); \
	} \
} while (0)

static void test_lines(void)
{
	UiCodeEdit ce;
	UiCodeEdit_Init(&ce, Ui_Id("t.code", 0, 0));
	CHECK(UiCodeEdit_LineCount(&ce) == 1);
	UiCodeEdit_SetTextUtf8(&ce, "int a;\nint b;\n\nint c;");
	CHECK(UiCodeEdit_LineCount(&ce) == 4);
	CHECK(UiCodeEdit_CaretLine(&ce) == 4);
	UiCodeEdit_GotoLine(&ce, 2);
	CHECK(ce.ta.caret == 7);
	CHECK(UiCodeEdit_CaretLine(&ce) == 2);
	UiCodeEdit_GotoLine(&ce, 1);
	CHECK(ce.ta.caret == 0);
	CHECK(UiCodeEdit_CaretLine(&ce) == 1);
	UiCodeEdit_GotoLine(&ce, 3);
	CHECK(ce.ta.caret == 14);
	CHECK(UiCodeEdit_CaretLine(&ce) == 3);
	UiCodeEdit_GotoLine(&ce, 0);
	CHECK(ce.ta.caret == 0);
	UiCodeEdit_GotoLine(&ce, 99);
	CHECK(ce.ta.caret == 15);
	CHECK(UiCodeEdit_CaretLine(&ce) == 4);

	/* CRLF 与 UTF-8: 只按 '\n' 分逻辑行, 中文按宽字符计数. */
	UiCodeEdit_SetTextUtf8(&ce, "\xE4\xB8\xAD\r\n\xE6\x96\x87");
	CHECK(UiCodeEdit_LineCount(&ce) == 2);
	CHECK(ce.ta.len == 4);
	UiCodeEdit_GotoLine(&ce, 2);
	CHECK(ce.ta.caret == 3);
	CHECK(UiCodeEdit_CaretLine(&ce) == 2);

	UiCodeEdit_SetTextUtf8(&ce, "");
	CHECK(UiCodeEdit_LineCount(&ce) == 1);
	CHECK(UiCodeEdit_CaretLine(&ce) == 1);

	UiCodeEdit_SetReadonly(&ce, 1);
	CHECK(ce.ta.readonly == 1);
	UiCodeEdit_SetShowGutter(&ce, 0);
	CHECK(ce.showGutter == 0);
	UiCodeEdit_Shutdown(&ce);
}

static void test_syntax(void)
{
	UiCodeEdit ce;
	UiCodeEdit_Init(&ce, Ui_Id("t.syntax", 0, 0));
	CHECK(UiCodeEdit_SyntaxEnabled(&ce) == 1);
	CHECK(UiCodeEdit_TokenAt(&ce, 0) == -1);
	UiCodeEdit_SetTextUtf8(&ce,
		"#include <stdio.h>\n"
		"int main(void) {\n"
		"  // note\n"
		"  char *s = \"hi\";\n"
		"  /* block\n"
		"     comment */ return 0x1F;\n"
		"}\n"
		"  #define X 1\n"
		"const char *r = R\"x(a\\nb)x\";\n");
	CHECK(UiCodeEdit_TokenAt(&ce, 0) == UI_CT_PREPROC);
	CHECK(UiCodeEdit_TokenAt(&ce, 17) == UI_CT_STRING);  /* <stdio.h> */
	CHECK(UiCodeEdit_TokenAt(&ce, 19) == UI_CT_TYPE);
	CHECK(UiCodeEdit_TokenAt(&ce, 23) == UI_CT_FUNCTION);
	CHECK(UiCodeEdit_TokenAt(&ce, 28) == UI_CT_TYPE);
	CHECK(UiCodeEdit_TokenAt(&ce, 34) == UI_CT_TEXT);
	CHECK(UiCodeEdit_TokenAt(&ce, 38) == UI_CT_COMMENT);
	CHECK(UiCodeEdit_TokenAt(&ce, 44) == UI_CT_COMMENT);
	CHECK(UiCodeEdit_TokenAt(&ce, 48) == UI_CT_TYPE);
	CHECK(UiCodeEdit_TokenAt(&ce, 54) == UI_CT_VARIABLE);
	CHECK(UiCodeEdit_TokenAt(&ce, 59) == UI_CT_STRING);
	CHECK(UiCodeEdit_TokenAt(&ce, 62) == UI_CT_TEXT);
	CHECK(UiCodeEdit_TokenAt(&ce, 66) == UI_CT_COMMENT);
	CHECK(UiCodeEdit_TokenAt(&ce, 80) == UI_CT_COMMENT);
	CHECK(UiCodeEdit_TokenAt(&ce, 89) == UI_CT_COMMENT);
	CHECK(UiCodeEdit_TokenAt(&ce, 91) == UI_CT_KEYWORD);
	CHECK(UiCodeEdit_TokenAt(&ce, 98) == UI_CT_NUMBER);
	CHECK(UiCodeEdit_TokenAt(&ce, 102) == UI_CT_TEXT);
	CHECK(UiCodeEdit_TokenAt(&ce, 104) == UI_CT_TEXT);
	{
		int ind = 0, i;
		for (i = 0; i < ce.ta.len; i++) {
			if (i > 100 && ce.ta.text[i] == L'#') { ind = i; break; }
		}
		CHECK(ind > 0);
		CHECK(UiCodeEdit_TokenAt(&ce, ind) == UI_CT_PREPROC);
	}
	{
		int raw = 0, i;
		for (i = 0; i + 1 < ce.ta.len; i++) {
			if (ce.ta.text[i] == L'R' && ce.ta.text[i + 1] == L'"') {
				raw = i;
				break;
			}
		}
		CHECK(raw > 0);
		CHECK(UiCodeEdit_TokenAt(&ce, raw) == UI_CT_STRING);
		CHECK(UiCodeEdit_TokenAt(&ce, raw + 7) == UI_CT_STRING);
	}
	{
		const char *src = "#define MAX_LEN 32\n"
			"int parse(const char *s) { return MAX_LEN + '\\n'; }\n";
		int k, at;
		UiCodeEdit_SetTextUtf8(&ce, src);
		at = -1;
		for (k = 0; k + 1 < ce.ta.len; k++)
			if (ce.ta.text[k] == L'M' && ce.ta.text[k + 1] == L'A') {
				at = k;
				break;
			}
		CHECK(at > 0);
		CHECK(UiCodeEdit_TokenAt(&ce, at) == UI_CT_CONSTANT);
		CHECK(UiCodeEdit_TokenAt(&ce, at + 8) == UI_CT_NUMBER);  /* 32 */
		at = -1;
		for (k = 0; k + 3 < ce.ta.len; k++)
			if (ce.ta.text[k] == L'p' && ce.ta.text[k + 1] == L'a' &&
			    ce.ta.text[k + 2] == L'r' && ce.ta.text[k + 3] == L's') {
				at = k;
				break;
			}
		CHECK(at > 0);
		CHECK(UiCodeEdit_TokenAt(&ce, at) == UI_CT_FUNCTION);
		at = -1;
		for (k = 0; k + 3 < ce.ta.len; k++)
			if (ce.ta.text[k] == L'\'' && ce.ta.text[k + 1] == L'\\') {
				at = k;
				break;
			}
		CHECK(at > 0);
		CHECK(UiCodeEdit_TokenAt(&ce, at) == UI_CT_STRING);
		CHECK(UiCodeEdit_TokenAt(&ce, at + 1) == UI_CT_ESCAPE);
		CHECK(UiCodeEdit_TokenAt(&ce, at + 2) == UI_CT_ESCAPE);
		CHECK(UiCodeEdit_TokenAt(&ce, at + 3) == UI_CT_STRING);
	}
	UiCodeEdit_SetSyntax(&ce, 0);
	CHECK(UiCodeEdit_SyntaxEnabled(&ce) == 0);
	CHECK(UiCodeEdit_TokenAt(&ce, 19) == UI_CT_TYPE);
	UiCodeEdit_Shutdown(&ce);
}

static void test_select_word(void)
{
	UiCodeEdit ce;
	UiCodeEdit_Init(&ce, Ui_Id("t.word", 0, 0));
	UiCodeEdit_SetTextUtf8(&ce, "int value = 42;");
	CHECK(ce.ta.len == 15);

	/* 光标在标识符中间 */
	UiTextArea_SetCaret(&ce.ta, 6);
	UiCodeEdit_SelectWordAtCaret(&ce);
	CHECK(ce.ta.anchor == 4 && ce.ta.caret == 9);

	/* 光标紧贴词尾 (右侧空格上): 向左吸收 */
	UiTextArea_SetCaret(&ce.ta, 9);
	UiCodeEdit_SelectWordAtCaret(&ce);
	CHECK(ce.ta.anchor == 4 && ce.ta.caret == 9);

	/* 光标在纯空白/符号处: 不扩选 */
	UiTextArea_SetCaret(&ce.ta, 10);
	UiCodeEdit_SelectWordAtCaret(&ce);
	CHECK(ce.ta.anchor == 10 && ce.ta.caret == 10);

	/* 数字也算词字符 */
	UiTextArea_SetCaret(&ce.ta, 12);
	UiCodeEdit_SelectWordAtCaret(&ce);
	CHECK(ce.ta.anchor == 12 && ce.ta.caret == 14);

	/* 文本末尾: 光标 == len 时按最后一个字符判定 */
	UiTextArea_SetCaret(&ce.ta, ce.ta.len);
	UiCodeEdit_SelectWordAtCaret(&ce);
	CHECK(ce.ta.anchor == 12 && ce.ta.caret == 14);

	/* 空文本不越界 */
	UiCodeEdit_SetTextUtf8(&ce, "");
	UiCodeEdit_SelectWordAtCaret(&ce);
	CHECK(ce.ta.anchor == 0 && ce.ta.caret == 0);
	UiCodeEdit_Shutdown(&ce);
}

static int ident_ch(wchar_t c)
{
	return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
		(c >= L'0' && c <= L'9') || c == L'_';
}

/* 按完整标识符查找 (大小写敏感), 返回起始位置; -1 = 未找到. */
static int find_ident(const UiCodeEdit *ce, const wchar_t *w, int from)
{
	int n = lstrlenW(w), k;
	if (n <= 0) return -1;
	for (k = from; k + n <= ce->ta.len; k++) {
		int m = 0;
		while (m < n && ce->ta.text[k + m] == w[m]) m++;
		if (m != n) continue;
		if (k > 0 && ident_ch(ce->ta.text[k - 1])) continue;
		if (k + n < ce->ta.len && ident_ch(ce->ta.text[k + n])) continue;
		return k;
	}
	return -1;
}

static void test_custom_types(void)
{
	UiCodeEdit ce;
	int at;
	UiCodeEdit_Init(&ce, Ui_Id("t.types", 0, 0));
	UiCodeEdit_SetTextUtf8(&ce,
		"typedef struct App {\n"
		"  UiPopupManager pm;\n"
		"  int count;\n"
		"} App;\n"
		"static void on_http_done(App *app);\n");

	/* PascalCase 标识符按自定义类型着色 */
	at = find_ident(&ce, L"App", 0);
	CHECK(at > 0);
	CHECK(UiCodeEdit_TokenAt(&ce, at) == UI_CT_TYPE);
	at = find_ident(&ce, L"UiPopupManager", 0);
	CHECK(at > 0);
	CHECK(UiCodeEdit_TokenAt(&ce, at) == UI_CT_TYPE);

	/* 其余标识符按变量着色 */
	at = find_ident(&ce, L"pm", 0);
	CHECK(at > 0);
	CHECK(UiCodeEdit_TokenAt(&ce, at) == UI_CT_VARIABLE);
	at = find_ident(&ce, L"count", 0);
	CHECK(at > 0);
	CHECK(UiCodeEdit_TokenAt(&ce, at) == UI_CT_VARIABLE);
	at = find_ident(&ce, L"app", 0);
	CHECK(at > 0);
	CHECK(UiCodeEdit_TokenAt(&ce, at) == UI_CT_VARIABLE);

	/* 关键字/内建类型/函数优先级不变 */
	at = find_ident(&ce, L"struct", 0);
	CHECK(at > 0);
	CHECK(UiCodeEdit_TokenAt(&ce, at) == UI_CT_KEYWORD);
	at = find_ident(&ce, L"int", 0);
	CHECK(at > 0);
	CHECK(UiCodeEdit_TokenAt(&ce, at) == UI_CT_TYPE);
	at = find_ident(&ce, L"on_http_done", 0);
	CHECK(at > 0);
	CHECK(UiCodeEdit_TokenAt(&ce, at) == UI_CT_FUNCTION);

	/* 类型名出现在任意位置都认 (第二个 App 是声明后的使用) */
	{
		int first = find_ident(&ce, L"App", 0);
		int second = find_ident(&ce, L"App", first + 1);
		CHECK(second > first);
		CHECK(UiCodeEdit_TokenAt(&ce, second) == UI_CT_TYPE);
	}
	UiCodeEdit_Shutdown(&ce);
}

static void test_tabs(void)
{
	UiCodeEdit ce;
	UiContext ui;
	char buf[64];
	UiCodeEdit_Init(&ce, Ui_Id("t.tab", 0, 0));
	ZeroMemory(&ui, sizeof(ui));
	ui.focusId = ce.ta.id;

	/* 载入文本中的 '\t' 展开为 4 个空格 */
	UiCodeEdit_SetTextUtf8(&ce, "a\tb");
	UiTextArea_TextUtf8(&ce.ta, buf, sizeof(buf));
	CHECK(strcmp(buf, "a    b") == 0);

	/* 聚焦时 Tab 补到 4 字符制表位 (col=1 -> 3 空格) */
	UiCodeEdit_SetTextUtf8(&ce, "x");
	CHECK(UiCodeEdit_Key(&ce, &ui, VK_TAB) == 1);
	CHECK(ce.ta.len == 4);
	UiTextArea_TextUtf8(&ce.ta, buf, sizeof(buf));
	CHECK(strcmp(buf, "x   ") == 0);

	/* 未聚焦时 Tab 不拦截 */
	ui.focusId = 0;
	CHECK(UiCodeEdit_Key(&ce, &ui, VK_TAB) == 0);
	CHECK(ce.ta.len == 4);

	/* 只读时仍吞掉 Tab, 但不插入 */
	UiCodeEdit_SetReadonly(&ce, 1);
	ui.focusId = ce.ta.id;
	CHECK(UiCodeEdit_Key(&ce, &ui, VK_TAB) == 1);
	CHECK(ce.ta.len == 4);
	UiCodeEdit_Shutdown(&ce);
}

static void test_edit_habits(void)
{
	UiCodeEdit ce;
	UiContext ui;
	char buf[64];
	UiCodeEdit_Init(&ce, Ui_Id("t.habit", 0, 0));
	ZeroMemory(&ui, sizeof(ui));
	ui.focusId = ce.ta.id;

	/* Tab 对齐到下一个 4 字符制表位 */
	UiCodeEdit_SetTextUtf8(&ce, "  ab");
	UiTextArea_SetCaret(&ce.ta, 2);
	CHECK(UiCodeEdit_Key(&ce, &ui, VK_TAB) == 1);
	UiTextArea_TextUtf8(&ce.ta, buf, sizeof(buf));
	CHECK(strcmp(buf, "    ab") == 0);
	CHECK(ce.ta.caret == 4);

	/* 行首缩进里左右箭头按 4 字符跳 */
	UiCodeEdit_SetTextUtf8(&ce, "    abc");
	UiTextArea_SetCaret(&ce.ta, 4);
	CHECK(UiCodeEdit_Key(&ce, &ui, VK_LEFT) == 1);
	CHECK(ce.ta.caret == 0);
	CHECK(UiCodeEdit_Key(&ce, &ui, VK_RIGHT) == 1);
	CHECK(ce.ta.caret == 4);

	/* Home: 首个非空白 <-> 行首 */
	UiCodeEdit_SetTextUtf8(&ce, "    abc");
	UiTextArea_SetCaret(&ce.ta, 7);
	CHECK(UiCodeEdit_Key(&ce, &ui, VK_HOME) == 1);
	CHECK(ce.ta.caret == 4);
	CHECK(UiCodeEdit_Key(&ce, &ui, VK_HOME) == 1);
	CHECK(ce.ta.caret == 0);

	UiCodeEdit_Shutdown(&ce);
}

static void expect_text(UiCodeEdit *ce, const char *s)
{
	char buf[256];
	UiTextArea_TextUtf8(&ce->ta, buf, sizeof(buf));
	if (strcmp(buf, s) != 0) {
		char msg[320];
		sprintf(msg, "  text mismatch: got [%s] want [%s]\n", buf, s);
		out_(msg);
	}
	CHECK(strcmp(buf, s) == 0);
}

static void test_undo_text(void)
{
	UiCodeEdit ce;
	UiContext ui;
	UiCodeEdit_Init(&ce, Ui_Id("t.undo", 0, 0));
	ZeroMemory(&ui, sizeof(ui));
	ui.focusId = ce.ta.id;
	UiCodeEdit_SetTextUtf8(&ce, "XY");
	UiTextArea_SetCaret(&ce.ta, 0);

	CHECK(UiCodeEdit_Char(&ce, &ui, L'a') == 1);
	CHECK(UiCodeEdit_Char(&ce, &ui, L'b') == 1);
	CHECK(UiCodeEdit_Char(&ce, &ui, L'c') == 1);
	expect_text(&ce, "abcXY");
	CHECK(UiCodeEdit_CanUndo(&ce));
	CHECK(UiCodeEdit_Undo(&ce) == 1);
	expect_text(&ce, "XY");
	CHECK(ce.ta.caret == 0 && ce.ta.anchor == 0);
	CHECK(ce.ta.changed == 1);
	CHECK(UiCodeEdit_CanRedo(&ce));
	CHECK(UiCodeEdit_Undo(&ce) == 0);
	CHECK(UiCodeEdit_Redo(&ce) == 1);
	expect_text(&ce, "abcXY");
	CHECK(ce.ta.caret == 3 && ce.ta.anchor == 3);

	CHECK(UiCodeEdit_Undo(&ce) == 1);
	CHECK(UiCodeEdit_Char(&ce, &ui, L'z') == 1);
	expect_text(&ce, "zXY");
	CHECK(!UiCodeEdit_CanRedo(&ce));
	CHECK(UiCodeEdit_Undo(&ce) == 1);
	expect_text(&ce, "XY");
	UiCodeEdit_Shutdown(&ce);
}

static void test_undo_selection(void)
{
	UiCodeEdit ce;
	UiContext ui;
	UiCodeEdit_Init(&ce, Ui_Id("t.uselection", 0, 0));
	ZeroMemory(&ui, sizeof(ui));
	ui.focusId = ce.ta.id;
	UiCodeEdit_SetTextUtf8(&ce, "abcdef");
	ce.ta.anchor = 1;
	ce.ta.caret = 5;
	CHECK(UiCodeEdit_Char(&ce, &ui, L'X') == 1);
	expect_text(&ce, "aXf");
	CHECK(UiCodeEdit_Undo(&ce) == 1);
	expect_text(&ce, "abcdef");
	CHECK(ce.ta.caret == 5 && ce.ta.anchor == 1);
	CHECK(UiCodeEdit_Redo(&ce) == 1);
	expect_text(&ce, "aXf");
	CHECK(ce.ta.caret == 2 && ce.ta.anchor == 2);
	UiCodeEdit_Shutdown(&ce);
}

static void test_undo_delete(void)
{
	UiCodeEdit ce;
	UiContext ui;
	UiCodeEdit_Init(&ce, Ui_Id("t.udelete", 0, 0));
	ZeroMemory(&ui, sizeof(ui));
	ui.focusId = ce.ta.id;
	ui.theme = &g_theme;

	UiCodeEdit_SetTextUtf8(&ce, "abcdef");
	UiTextArea_SetCaret(&ce.ta, 3);
	CHECK(ce.ta.caret == 3);
	CHECK(UiCodeEdit_Key(&ce, &ui, VK_BACK) == 1);
	CHECK(ce.ta.caret == 2);
	expect_text(&ce, "abdef");
	CHECK(UiCodeEdit_Key(&ce, &ui, VK_BACK) == 1);
	expect_text(&ce, "adef");
	CHECK(UiCodeEdit_CanUndo(&ce));
	CHECK(UiCodeEdit_Undo(&ce) == 1);
	expect_text(&ce, "abcdef");
	CHECK(ce.ta.caret == 3);
	CHECK(UiCodeEdit_Redo(&ce) == 1);
	expect_text(&ce, "adef");
	CHECK(ce.ta.caret == 1);

	UiCodeEdit_SetTextUtf8(&ce, "abcdef");
	UiTextArea_SetCaret(&ce.ta, 1);
	CHECK(UiCodeEdit_Key(&ce, &ui, VK_DELETE) == 1);
	CHECK(UiCodeEdit_Key(&ce, &ui, VK_DELETE) == 1);
	expect_text(&ce, "adef");
	CHECK(UiCodeEdit_Undo(&ce) == 1);
	expect_text(&ce, "abcdef");
	CHECK(ce.ta.caret == 1);
	CHECK(UiCodeEdit_Redo(&ce) == 1);
	expect_text(&ce, "adef");
	UiCodeEdit_Shutdown(&ce);
}

static void test_undo_code_keys(void)
{
	UiCodeEdit ce;
	UiContext ui;
	UiCodeEdit_Init(&ce, Ui_Id("t.ukeys", 0, 0));
	ZeroMemory(&ui, sizeof(ui));
	ui.focusId = ce.ta.id;
	ui.theme = &g_theme;

	UiCodeEdit_SetTextUtf8(&ce, "a");
	CHECK(UiCodeEdit_Key(&ce, &ui, VK_TAB) == 1);
	expect_text(&ce, "a   ");
	CHECK(UiCodeEdit_Undo(&ce) == 1);
	expect_text(&ce, "a");
	CHECK(UiCodeEdit_Redo(&ce) == 1);
	expect_text(&ce, "a   ");

	UiCodeEdit_SetTextUtf8(&ce, "  ab");
	CHECK(UiCodeEdit_Key(&ce, &ui, VK_RETURN) == 1);
	expect_text(&ce, "  ab\n  ");
	CHECK(UiCodeEdit_Undo(&ce) == 1);
	expect_text(&ce, "  ab");
	CHECK(ce.ta.caret == 4);
	CHECK(UiCodeEdit_Redo(&ce) == 1);
	expect_text(&ce, "  ab\n  ");
	CHECK(ce.ta.caret == 7);
	UiCodeEdit_Shutdown(&ce);
}

static void test_undo_readonly_reload(void)
{
	UiCodeEdit ce;
	UiContext ui;
	UiCodeEdit_Init(&ce, Ui_Id("t.uro", 0, 0));
	ZeroMemory(&ui, sizeof(ui));
	ui.focusId = ce.ta.id;
	UiCodeEdit_SetTextUtf8(&ce, "a");
	CHECK(UiCodeEdit_Char(&ce, &ui, L'b') == 1);
	UiCodeEdit_SetReadonly(&ce, 1);
	CHECK(!UiCodeEdit_CanUndo(&ce));
	CHECK(UiCodeEdit_Undo(&ce) == 0);
	CHECK(UiCodeEdit_Char(&ce, &ui, L'c') == 1);
	expect_text(&ce, "ab");
	UiCodeEdit_SetReadonly(&ce, 0);
	CHECK(UiCodeEdit_Undo(&ce) == 1);
	expect_text(&ce, "a");

	CHECK(UiCodeEdit_Char(&ce, &ui, L'z') == 1);
	expect_text(&ce, "az");
	UiCodeEdit_SetTextUtf8(&ce, "loaded");
	CHECK(!UiCodeEdit_CanUndo(&ce));
	CHECK(!UiCodeEdit_CanRedo(&ce));
	CHECK(UiCodeEdit_Undo(&ce) == 0);
	expect_text(&ce, "loaded");
	UiCodeEdit_Shutdown(&ce);
}

static void test_undo_ime(void)
{
	UiCodeEdit ce;
	UiContext ui;
	UiCodeEdit_Init(&ce, Ui_Id("t.uime", 0, 0));
	ZeroMemory(&ui, sizeof(ui));
	ui.focusId = ce.ta.id;
	UiCodeEdit_SetTextUtf8(&ce, "a");
	CHECK(UiCodeEdit_Char(&ce, &ui, L'b') == 1);

	/* 组合串未上屏时, 撤销/重做不能改写其下方文档. */
	Edit_SetComposition(&ce.ta.imeEdit, L"ni", 2);
	CHECK(!UiCodeEdit_CanUndo(&ce));
	CHECK(UiCodeEdit_Undo(&ce) == 0);
	expect_text(&ce, "ab");
	Edit_ClearComposition(&ce.ta.imeEdit);
	CHECK(UiCodeEdit_Undo(&ce) == 1);
	expect_text(&ce, "a");
	Edit_SetComposition(&ce.ta.imeEdit, L"ni", 2);
	CHECK(!UiCodeEdit_CanRedo(&ce));
	CHECK(UiCodeEdit_Redo(&ce) == 0);
	Edit_ClearComposition(&ce.ta.imeEdit);
	CHECK(UiCodeEdit_Redo(&ce) == 1);
	expect_text(&ce, "ab");

	/* 只读切换丢弃待上屏文本, 恢复编辑后也不能补插. */
	Edit_SetText(&ce.ta.imeEdit, L"x");
	Edit_SetComposition(&ce.ta.imeEdit, L"x", 1);
	UiCodeEdit_SetReadonly(&ce, 1);
	CHECK(ce.ta.imeEdit.len == 0);
	CHECK(!Edit_HasComposition(&ce.ta.imeEdit));
	UiCodeEdit_OnIme(&ce, &ui);
	UiCodeEdit_SetReadonly(&ce, 0);
	UiCodeEdit_OnIme(&ce, &ui);
	expect_text(&ce, "ab");
	UiCodeEdit_Shutdown(&ce);
}

static void test_undo_unbounded(void)
{
	UiCodeEdit ce;
	UiContext ui;
	int i;
	const int count = 10005;
	UiCodeEdit_Init(&ce, Ui_Id("t.ubig", 0, 0));
	ZeroMemory(&ui, sizeof(ui));
	ui.focusId = ce.ta.id;
	for (i = 0; i < count; i++) {
		UiCodeEdit_GotoLine(&ce, 1);
		CHECK(UiCodeEdit_Char(&ce, &ui, L'x') == 1);
	}
	CHECK(ce.ta.len == count);
	CHECK(UiCodeEdit_CanUndo(&ce));
	for (i = 0; i < count; i++) {
		CHECK(UiCodeEdit_Undo(&ce) == 1);
		CHECK(ce.ta.len == count - i - 1);
	}
	CHECK(!UiCodeEdit_CanUndo(&ce));
	CHECK(UiCodeEdit_CanRedo(&ce));
	for (i = 0; i < count; i++) {
		CHECK(UiCodeEdit_Redo(&ce) == 1);
		CHECK(ce.ta.len == i + 1);
	}
	CHECK(!UiCodeEdit_CanRedo(&ce));
	UiCodeEdit_Shutdown(&ce);
}

static void test_range_api(void)
{
	UiCodeEdit ce;
	UiRect rc;
	unsigned rev;
	UiCodeEdit_Init(&ce, Ui_Id("t.range", 0, 0));
	UiCodeEdit_SetTextUtf8(&ce, "abcdef");
	rev = UiCodeEdit_TextRevision(&ce);
	UiCodeEdit_GotoOffset(&ce, -10);
	CHECK(ce.ta.caret == 0 && ce.ta.anchor == 0);
	UiCodeEdit_GotoOffset(&ce, 99);
	CHECK(ce.ta.caret == 6 && ce.ta.anchor == 6);
	CHECK(UiCodeEdit_TextRevision(&ce) == rev);
	CHECK(!UiCodeEdit_CaretRect(&ce, &rc));

	UiCodeEdit_GotoOffset(&ce, 2);
	CHECK(UiCodeEdit_ReplaceRange(&ce, 1, 3, L"XYZ", -1, -1));
	expect_text(&ce, "aXYZef");
	CHECK(ce.ta.caret == 4 && ce.ta.anchor == 4);
	CHECK(UiCodeEdit_TextRevision(&ce) > rev);
	CHECK(UiCodeEdit_CanUndo(&ce));
	CHECK(UiCodeEdit_Undo(&ce));
	expect_text(&ce, "abcdef");
	CHECK(ce.ta.caret == 2 && ce.ta.anchor == 2);
	CHECK(UiCodeEdit_Redo(&ce));
	expect_text(&ce, "aXYZef");
	CHECK(ce.ta.caret == 4 && ce.ta.anchor == 4);

	rev = UiCodeEdit_TextRevision(&ce);
	CHECK(!UiCodeEdit_ReplaceRange(&ce, -1, 1, L"x", -1, -1));
	CHECK(!UiCodeEdit_ReplaceRange(&ce, 5, 3, L"x", -1, -1));
	CHECK(UiCodeEdit_ReplaceRange(&ce, 0, 2, NULL, -1, -1));
	expect_text(&ce, "YZef");
	CHECK(UiCodeEdit_TextRevision(&ce) > rev);
	CHECK(UiCodeEdit_ReplaceRange(&ce, 0, 1, ce.ta.text + 1, -1, -1));
	expect_text(&ce, "ZefZef");
	rev = UiCodeEdit_TextRevision(&ce);
	CHECK(!UiCodeEdit_ReplaceRange(&ce, 0, 1, L"Z", 3, 1));
	expect_text(&ce, "ZefZef");
	CHECK(ce.ta.caret == 3 && ce.ta.anchor == 1);
	CHECK(UiCodeEdit_TextRevision(&ce) == rev);

	UiCodeEdit_SetTextUtf8(&ce, "abc");
	ce.ta.maxLen = 3;
	CHECK(!UiCodeEdit_ReplaceRange(&ce, 3, 0, L"d", -1, -1));
	CHECK(UiCodeEdit_ReplaceRange(&ce, 1, 1, L"", -1, -1));
	expect_text(&ce, "ac");
	UiCodeEdit_SetReadonly(&ce, 1);
	rev = UiCodeEdit_TextRevision(&ce);
	CHECK(!UiCodeEdit_ReplaceRange(&ce, 0, 1, L"z", -1, -1));
	CHECK(UiCodeEdit_TextRevision(&ce) == rev);
	UiCodeEdit_SetReadonly(&ce, 0);
	Edit_SetText(&ce.ta.imeEdit, L"x");
	CHECK(!UiCodeEdit_ReplaceRange(&ce, 0, 1, L"z", -1, -1));
	Edit_SetText(&ce.ta.imeEdit, L"");
	ce.ta.maxLen = 0;
	UiCodeEdit_SetTextUtf8(&ce, "X");
	UiCodeEdit_GotoOffset(&ce, 0);
	{
		UiContext ui;
		ZeroMemory(&ui, sizeof(ui));
		ui.focusId = ce.ta.id;
		CHECK(UiCodeEdit_Char(&ce, &ui, L'a'));
		CHECK(UiCodeEdit_Char(&ce, &ui, L'l'));
	}
	CHECK(UiCodeEdit_ReplaceRangeCompletion(&ce, 0, 3, L"alpha", 5));
	expect_text(&ce, "alpha");
	CHECK(UiCodeEdit_Undo(&ce));
	expect_text(&ce, "X");
	CHECK(UiCodeEdit_Redo(&ce));
	expect_text(&ce, "alpha");
	UiCodeEdit_Shutdown(&ce);
}

void __stdcall startup(void)
{
	char line[128];
	test_lines();
	test_syntax();
	test_custom_types();
	test_select_word();
	test_tabs();
	test_tabs();
	test_edit_habits();
	test_undo_text();
	test_undo_selection();
	test_undo_delete();
	test_undo_code_keys();
	test_undo_readonly_reload();
	test_undo_ime();
	test_undo_unbounded();
	test_range_api();
	sprintf(line, "code_edit_test: %d passed, %d failed\n", g_pass, g_fail);
	out_(line);
	ExitProcess(g_fail ? 1u : 0u);
}