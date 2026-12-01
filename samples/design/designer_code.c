/*
 * designer_code.c - 中央代码编辑区 (多文件标签) + 底部构建输出窗
 */
#include "design/designer_internal.h"
#include <string.h>

#define OUTPUT_PANEL_H 200.0f
#define CODE_LOG_CAP (512 * 1024)
#define CODE_LOG_TRUNC "\n[output truncated]\n"

/* ── 文件 ───────────────────────────────────────────────────────────── */

static void d_path_join(WCHAR *out, int cap, const WCHAR *dir, const WCHAR *name)
{
	int n = lstrlenW(dir);
	lstrcpynW(out, dir, cap);
	if (n > 0 && out[n - 1] != L'\\' && out[n - 1] != L'/')
		lstrcatW(out, L"\\");
	lstrcatW(out, name);
}

static char *d_read_utf8(const WCHAR *path, int *outLen)
{
	HANDLE h;
	LARGE_INTEGER sz;
	DWORD rd = 0;
	char *buf;
	int n;
	*outLen = 0;
	h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
		NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (h == INVALID_HANDLE_VALUE) return NULL;
	if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0 ||
	    sz.QuadPart > 8 * 1024 * 1024) {
		CloseHandle(h);
		return NULL;
	}
	n = (int)sz.QuadPart;
	buf = (char *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)n + 1);
	if (!buf) { CloseHandle(h); return NULL; }
	if (n > 0 && !ReadFile(h, buf, (DWORD)n, &rd, NULL)) {
		HeapFree(GetProcessHeap(), 0, buf);
		CloseHandle(h);
		return NULL;
	}
	CloseHandle(h);
	if (rd >= 3 && (unsigned char)buf[0] == 0xEF &&
	    (unsigned char)buf[1] == 0xBB && (unsigned char)buf[2] == 0xBF) {
		memmove(buf, buf + 3, rd - 3);
		rd -= 3;
	}
	buf[rd] = 0;
	*outLen = (int)rd;
	return buf;
}

static int d_write_utf8(const WCHAR *path, const char *data, int len)
{
	HANDLE h;
	DWORD wr = 0;
	int ok;
	h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
		FILE_ATTRIBUTE_NORMAL, NULL);
	if (h == INVALID_HANDLE_VALUE) return 0;
	ok = len <= 0 || (WriteFile(h, data, (DWORD)len, &wr, NULL) &&
		wr == (DWORD)len);
	CloseHandle(h);
	return ok;
}

int d_code_project_dir(WCHAR *out, int cap)
{
	WCHAR *wide;
	int ok;
	if (!g_d.doc.path || !g_d.doc.path[0]) return 0;
	/* doc.path 是 UTF-8; scaffold 路径工具吃宽字符, 必须先转换 */
	wide = d_wide_alloc(g_d.doc.path);
	if (!wide) return 0;
	ok = d_scaffold_dir_from_file(wide, out, cap) == 0;
	HeapFree(GetProcessHeap(), 0, wide);
	return ok;
}

static int d_path_generated(const WCHAR *path)
{
	int n = lstrlenW(path);
	if (n < 5) return 0;
	return lstrcmpiW(path + n - 5, L".ui.c") == 0 ||
		lstrcmpiW(path + n - 5, L".ui.h") == 0;
}

static void d_title_from_path(const WCHAR *path, char *out, int cap)
{
	const WCHAR *base = path;
	int i, n;
	for (i = 0; path[i]; i++)
		if (path[i] == L'\\' || path[i] == L'/') base = path + i + 1;
	n = WideCharToMultiByte(CP_UTF8, 0, base, -1, out, cap - 1, NULL, NULL);
	if (n <= 0) { out[0] = 0; return; }
	out[n] = 0;
}

/* ── 标签 ───────────────────────────────────────────────────────────── */

static DCodeTab *d_tab_active(void)
{
	if (g_d.codeTabSel < 0 || g_d.codeTabSel >= g_d.codeTabN) return NULL;
	return &g_d.codeTab[g_d.codeTabSel];
}

UiCodeEdit *d_code_edit(void)
{
	DCodeTab *tb = d_tab_active();
	return tb ? &tb->ce : NULL;
}

DCodeTab *d_code_active_tab(void)
{
	return d_tab_active();
}

static int d_code_c_source(const WCHAR *path)
{
	int n = path ? lstrlenW(path) : 0;
	if (n < 3) return 0;
	return lstrcmpiW(path + n - 2, L".c") == 0 ||
		lstrcmpiW(path + n - 2, L".h") == 0;
}

static const UiCodeCandidate kCWords[] = {
	{ L"auto", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"break", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"case", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"char", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"const", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"continue", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"default", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"do", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"double", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"else", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"enum", NULL, UI_CSYM_STRUCT, 0 },
	{ L"extern", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"float", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"for", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"goto", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"if", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"inline", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"int", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"long", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"register", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"restrict", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"return", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"short", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"signed", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"sizeof", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"static", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"struct", NULL, UI_CSYM_STRUCT, 0 },
	{ L"switch", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"typedef", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"union", NULL, UI_CSYM_UNION, 0 },
	{ L"unsigned", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"void", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"volatile", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"while", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"_Alignas", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"_Alignof", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"_Atomic", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"_Bool", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"_Complex", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"_Generic", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"_Imaginary", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"_Noreturn", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"_Static_assert", NULL, UI_CSYM_TYPEDEF, 0 },
	{ L"_Thread_local", NULL, UI_CSYM_TYPEDEF, 0 }
};

static int d_code_provider(void *user, UiCodeEdit *ce,
	const wchar_t *prefix, int caret, const UiCodeCandidate **out, int cap)
{
	DCodeTab *tb = d_tab_active();
	const UiCSymbol *symbols[UI_CODE_COMPLETION_MAX];
	int i, n = 0, sn, wordN;
	(void)user; (void)ce;
	if (!tb || !d_code_c_source(tb->path) || cap <= 0) return 0;
	wordN = (int)(sizeof(kCWords) / sizeof(kCWords[0]));
	if (wordN > cap) wordN = cap;
	sn = UiCSymbolIndex_Query(&tb->symbols, prefix, caret,
		UI_CSYM_KIND_ALL, symbols, cap - wordN);
	for (i = 0; i < sn && n < cap; i++) {
		const UiCSymbol *s = symbols[i];
		tb->candidates[n].name = s->name;
		tb->candidates[n].signature = s->signature;
		tb->candidates[n].kind = s->kind;
		tb->candidates[n].flags = s->flags;
		out[n] = &tb->candidates[n];
		n++;
	}
	for (i = 0; n < cap && i < (int)(sizeof(kCWords) / sizeof(kCWords[0])); i++)
		out[n++] = &kCWords[i];
	return n;
}

void d_code_refresh_symbols(DCodeTab *tb, double nowMs, int force)
{
	unsigned rev;
	if (!tb || !d_code_c_source(tb->path)) return;
	rev = UiCodeEdit_TextRevision(&tb->ce);
	if (!force && rev == tb->indexedRevision) return;
	if (!force) {
		if (tb->indexDeadline == 0.0) tb->indexDeadline = nowMs + 120.0;
		if (tb->indexDeadline < 0.0 || nowMs < tb->indexDeadline) return;
	}
	if (UiCSymbolIndex_ParseWide(&tb->symbols, tb->ce.ta.text, tb->ce.ta.len)) {
		tb->indexedRevision = rev;
		tb->indexDeadline = 0.0;
	} else {
		tb->indexDeadline = -1.0;
		d_status("C 符号索引刷新失败，保留上次结果");
	}
}

void d_code_jump_symbol(int ordinal)
{
	DCodeTab *tb = d_tab_active();
	const UiCSymbol *s;
	int end;
	if (!tb) return;
	d_code_refresh_symbols(tb, UiFrame_Now(), 1);
	s = UiCSymbolIndex_At(&tb->symbols, ordinal);
	if (!s) return;
	end = s->nameOffset + (int)lstrlenW(s->name);
	UiCodeEdit_GotoOffset(&tb->ce, end);
	tb->ce.ta.anchor = s->nameOffset;
	tb->ce.caretGeomValid = 0;
	g_d.symbolFocus = 0;
	Ui_SetFocusId(&g_d.app->ui, tb->ce.ta.id);
	UiApp_Invalidate(g_d.app);
}

static void d_tab_sync_dirty(DCodeTab *tb);

void d_code_frame(double nowMs)
{
	DCodeTab *tb = d_tab_active();
	if (!tb || !d_code_visible()) return;
	d_tab_sync_dirty(tb);
	d_code_refresh_symbols(tb, nowMs, 0);
	UiCodeCompletion_Frame(&tb->completion, &g_d.app->ui, &tb->ce, nowMs);
}

void d_code_completion_draw(void)
{
	DCodeTab *tb = d_tab_active();
	if (tb && d_code_visible())
		UiCodeCompletion_Draw(&tb->completion, &g_d.app->ui);
}

static int d_tab_find(const WCHAR *path)
{
	int i;
	for (i = 0; i < g_d.codeTabN; i++) {
		if (g_d.codeTab[i].path && lstrcmpiW(g_d.codeTab[i].path, path) == 0)
			return i;
	}
	return -1;
}

static void d_tab_activate(int i)
{
	DCodeTab *tb;
	if (i < 0 || i >= g_d.codeTabN) return;
	if (g_d.codeTabSel != i) {
		tb = d_tab_active();
		if (tb) UiCodeCompletion_Dismiss(&tb->completion, &g_d.app->ui);
	}
	g_d.codeTabSel = i;
	g_d.codeOpen = 1;
	tb = &g_d.codeTab[i];
	d_code_refresh_symbols(tb, UiFrame_Now(), 1);
	d_symbols_blur();
	g_d.symbolSelected = 0;
	Ui_SetFocusId(&g_d.app->ui, tb->ce.ta.id);
	UiApp_Invalidate(g_d.app);
}

static void d_tab_sync_dirty(DCodeTab *tb)
{
	if (tb && tb->ce.ta.changed) {
		tb->ce.ta.changed = 0;
		tb->dirty = 1;
	}
}

int d_code_undo(int redo)
{
	DCodeTab *tb = d_tab_active();
	UiCodeEdit *ce = tb ? &tb->ce : NULL;
	int changed;
	if (!ce) return 0;
	UiCodeCompletion_Dismiss(&tb->completion, &g_d.app->ui);
	changed = redo ? UiCodeEdit_Redo(ce) : UiCodeEdit_Undo(ce);
	if (changed) {
		d_tab_sync_dirty(tb);
		d_code_refresh_symbols(tb, UiFrame_Now(), 1);
		d_status(redo ? "代码重做" : "代码撤销");
		UiApp_Invalidate(g_d.app);
	}
	return changed;
}

static int d_tab_save(DCodeTab *tb)
{
	UiTextArea *ta;
	char *u8;
	int bytes, ok;
	if (!tb || !tb->path) return 0;
	d_tab_sync_dirty(tb);
	if (!tb->dirty) return 1;
	if (!tb->editable) {
		d_status("生成文件只读, 无需保存");
		return 0;
	}
	ta = &tb->ce.ta;
	bytes = ta->len > 0
		? WideCharToMultiByte(CP_UTF8, 0, ta->text, ta->len, NULL, 0, NULL, NULL)
		: 0;
	if (bytes < 0) bytes = 0;
	u8 = (char *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)bytes + 1);
	if (!u8) {
		d_error("保存代码失败: 内存不足");
		return 0;
	}
	if (bytes > 0)
		WideCharToMultiByte(CP_UTF8, 0, ta->text, ta->len, u8, bytes, NULL, NULL);
	u8[bytes] = 0;
	ok = d_write_utf8(tb->path, u8, bytes);
	HeapFree(GetProcessHeap(), 0, u8);
	if (!ok) {
		d_error("保存代码失败: 无法写入文件");
		return 0;
	}
	tb->dirty = 0;
	d_code_refresh_symbols(tb, UiFrame_Now(), 1);
	return 1;
}

int d_code_save(void)
{
	DCodeTab *tb = d_tab_active();
	char msg[200];
	if (!g_d.codeReady) return 0;
	if (!tb) { d_error("没有可保存的代码文件"); return 0; }
	if (!d_tab_save(tb)) return 0;
	snprintf(msg, sizeof(msg), "已保存 %s", tb->title);
	d_status(msg);
	UiApp_Invalidate(g_d.app);
	return 1;
}

int d_code_save_all(void)
{
	int i;
	for (i = 0; i < g_d.codeTabN; i++) {
		if (!d_tab_save(&g_d.codeTab[i])) return 0;
	}
	return 1;
}

int d_code_any_dirty(void)
{
	int i;
	for (i = 0; i < g_d.codeTabN; i++) {
		d_tab_sync_dirty(&g_d.codeTab[i]);
		if (g_d.codeTab[i].dirty) return 1;
	}
	return 0;
}

/* 1 = 可以关闭 (已保存或放弃), 0 = 取消. */
static int d_tab_confirm_close(DCodeTab *tb)
{
	char msg[260];
	WCHAR wmsg[320];
	int r;
	d_tab_sync_dirty(tb);
	if (!tb->dirty || !tb->editable) return 1;
	snprintf(msg, sizeof(msg), "代码 %s 有未保存的修改，是否保存？", tb->title);
	if (MultiByteToWideChar(CP_UTF8, 0, msg, -1, wmsg, 320) <= 0)
		lstrcpynW(wmsg, L"代码有未保存的修改，是否保存？", 320);
	r = MessageBoxW(g_d.app ? g_d.app->hwnd : NULL, wmsg,
		L"CUI Designer", MB_YESNOCANCEL | MB_ICONWARNING);
	if (r == IDYES) return d_tab_save(tb);
	return r == IDNO;
}

static void d_tab_free(DCodeTab *tb)
{
	UiCodeCompletion_Shutdown(&tb->completion);
	UiCSymbolIndex_Shutdown(&tb->symbols);
	UiCodeEdit_Shutdown(&tb->ce);
	HeapFree(GetProcessHeap(), 0, tb->path);
	ZeroMemory(tb, sizeof(*tb));
}

static void d_tab_remove(int idx)
{
	int i, focusIdx = -1, wasActive;
	if (idx < 0 || idx >= g_d.codeTabN) return;
	if (!d_tab_confirm_close(&g_d.codeTab[idx])) return;
	for (i = 0; i < g_d.codeTabN; i++)
		if (g_d.app && g_d.app->ui.focusId == g_d.codeTab[i].ce.ta.id)
			focusIdx = i;
	wasActive = idx == g_d.codeTabSel;
	d_tab_free(&g_d.codeTab[idx]);
	for (i = idx; i + 1 < g_d.codeTabN; i++)
		g_d.codeTab[i] = g_d.codeTab[i + 1];
	g_d.codeTabN--;
	if (wasActive) {
		if (g_d.codeTabSel >= g_d.codeTabN) g_d.codeTabSel = g_d.codeTabN - 1;
	} else if (idx < g_d.codeTabSel) {
		g_d.codeTabSel--;
	}
	if (wasActive && g_d.codeTabSel >= 0) {
		if (g_d.app) Ui_SetFocusId(&g_d.app->ui,
			g_d.codeTab[g_d.codeTabSel].ce.ta.id);
	} else if (focusIdx >= 0) {
		if (focusIdx > idx && focusIdx - 1 < g_d.codeTabN)
			Ui_SetFocusId(&g_d.app->ui, g_d.codeTab[focusIdx - 1].ce.ta.id);
		else if (focusIdx < idx)
			Ui_SetFocusId(&g_d.app->ui, g_d.codeTab[focusIdx].ce.ta.id);
		else
			Ui_SetFocusId(&g_d.app->ui, UI_ID_NONE);
	}
	if (g_d.codeTabN <= 0) {
		g_d.codeTabN = 0;
		g_d.codeTabSel = -1;
		g_d.codeOpen = 0;
	}
	UiApp_Invalidate(g_d.app);
}

static void d_code_open_ex(const WCHAR *path, int line, const char *title,
	int editable)
{
	DCodeTab *tb;
	char *text;
	int len = 0, idx;
	UiCodeEdit *ce;
	idx = d_tab_find(path);
	if (idx >= 0) {
		tb = &g_d.codeTab[idx];
		d_tab_activate(idx);
		if (line > 0) {
			UiCodeEdit_GotoLine(&tb->ce, line);
			UiApp_Invalidate(g_d.app);
		}
		return;
	}
	if (g_d.codeTabN >= D_CODE_TAB_MAX) {
		d_error("代码标签已满 (最多 8 个), 请先关闭一个");
		return;
	}
	text = d_read_utf8(path, &len);
	if (!text) {
		d_error("无法读取代码文件");
		return;
	}
	tb = &g_d.codeTab[g_d.codeTabN];
	UiCodeEdit_Init(&tb->ce, Ui_IdIndex("dsn.code", g_d.codeIdSeq, 0, 0));
	UiCSymbolIndex_Init(&tb->symbols);
	UiCodeCompletion_Init(&tb->completion,
		Ui_IdIndex("dsn.completion", g_d.codeIdSeq, 0, 0));
	g_d.codeIdSeq++;
	UiCodeEdit_AttachIme(&tb->ce, &g_d.app->ime);
	UiCodeEdit_SetShowGutter(&tb->ce, 1);
	UiCodeEdit_SetSyntax(&tb->ce, 1);
	UiCodeEdit_SetTextUtf8(&tb->ce, text);
	HeapFree(GetProcessHeap(), 0, text);
	UiCodeEdit_SetReadonly(&tb->ce, editable ? 0 : 1);
	if (line > 0) UiCodeEdit_GotoLine(&tb->ce, line);
	tb->path = d_wstrdup(path);
	if (!tb->path) {
		UiCodeCompletion_Shutdown(&tb->completion);
		UiCSymbolIndex_Shutdown(&tb->symbols);
		UiCodeEdit_Shutdown(&tb->ce);
		d_error("内存不足");
		return;
	}
	UiCodeCompletion_Attach(&tb->completion, &g_d.pm, d_code_provider, NULL);
	if (title && title[0])
		snprintf(tb->title, sizeof(tb->title), "%s%s", title,
			editable ? "" : " (生成)");
	else {
		d_title_from_path(path, tb->title, sizeof(tb->title));
		if (!editable && strlen(tb->title) < sizeof(tb->title) - 8)
			lstrcatA(tb->title, " (生成)");
	}
	tb->dirty = 0;
	tb->editable = editable;
	d_code_refresh_symbols(tb, UiFrame_Now(), 1);
	g_d.codeTabN++;
	g_d.codeTabSel = g_d.codeTabN - 1;
	g_d.codeOpen = 1;
	g_d.leftPage = 2;
	d_symbols_blur();
	g_d.symbolSelected = 0;
	ce = &tb->ce;
	Ui_SetFocusId(&g_d.app->ui, ce->ta.id);
	UiApp_Invalidate(g_d.app);
}

void d_code_open_path(const WCHAR *path)
{
	if (!path || !path[0]) return;
	d_code_open_ex(path, 0, NULL, d_path_generated(path) ? 0 : 1);
}

/* ── 打开/关闭 ──────────────────────────────────────────────────────── */

static int d_code_app_path(WCHAR *out, int cap)
{
	WCHAR dir[600];
	if (!d_code_project_dir(dir, 600)) return 0;
	d_path_join(out, cap, dir, L"app.c");
	return GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES;
}

static int d_code_group_index(void)
{
	int gi = -1;
	if (g_d.selKind == DSEL_GROUP) {
		gi = g_d.selGroup;
	} else if (g_d.selKind == DSEL_WINDOW) {
		if (g_d.selWin >= 0 && g_d.selWin < g_d.doc.hostCount)
			gi = g_d.doc.hosts[g_d.selWin].group;
	} else if (g_d.selView >= 0 && g_d.selView < g_d.doc.viewCount) {
		gi = g_d.doc.views[g_d.selView].group;
	}
	return gi;
}

static int d_code_group_path(WCHAR *out, int cap)
{
	WCHAR dir[600], wname[300];
	UiFormGroup *gr;
	char rel[300];
	int gi = d_code_group_index();
	if (gi < 0 || gi >= g_d.doc.groupCount) return 0;
	gr = &g_d.doc.groups[gi];
	if (gr->outputC && gr->outputC[0])
		snprintf(rel, sizeof(rel), "%s", gr->outputC);
	else
		snprintf(rel, sizeof(rel), "%s.ui.c", gr->id ? gr->id : "group");
	if (!d_code_project_dir(dir, 600)) return 0;
	if (MultiByteToWideChar(CP_UTF8, 0, rel, -1, wname, 300) <= 0) return 0;
	d_path_join(out, cap, dir, wname);
	return GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES;
}

void d_code_init(void)
{
	if (!g_d.app) return;
	g_d.codeTabN = 0;
	g_d.codeTabSel = -1;
	g_d.codeIdSeq = 0;
	g_d.codeOpen = 0;
	g_d.codeShowOutput = 0;
	g_d.codeH = OUTPUT_PANEL_H;
	g_d.codeFocusedMove = 0;
	g_d.buildProc = NULL;
	g_d.buildPipe = NULL;
	g_d.buildRunning = 0;
	g_d.buildRun = 0;
	g_d.buildLog = NULL;
	g_d.buildLogLen = g_d.buildLogCap = 0;
	g_d.buildLogTrunc = 0;
	UiCodeEdit_Init(&g_d.codeOut, Ui_Id("dsn.codeout", 0, 0));
	UiCodeEdit_AttachIme(&g_d.codeOut, &g_d.app->ime);
	UiCodeEdit_SetReadonly(&g_d.codeOut, 1);
	UiCodeEdit_SetSyntax(&g_d.codeOut, 0);
	UiCodeEdit_SetShowGutter(&g_d.codeOut, 1);
	g_d.codeOutReady = 1;
	g_d.codeReady = 1;
	UiInput_Init(&g_d.symbolForm, &g_d.app->ui, &g_d.app->ime);
	UiInput_Add(&g_d.symbolForm, Ui_Id("dsn.symbol.search", 0, 0),
		0, 0, NULL, L"搜索名称或签名");
	UiButtonGroup_Init(&g_d.symbolFilter, Ui_Id("dsn.symbol.filter", 0, 0),
		UI_BG_SINGLE, 2);
	UiButtonGroup_SetSelected(&g_d.symbolFilter, 0);
	UiScrollView_Init(&g_d.symbolScroll, Ui_Id("dsn.symbol.scroll", 0, 0),
		&(UiScrollConfig){ 54.0f, 0.0f, 0.0f, 0.0f, 0, 0.55f, 40.0f, 0, 800.0f, 150.0f },
		&(UiScrollbarStyle){ 0 });
	UiScrollLayout_Init(&g_d.symbolLayout, NULL, 0);
	g_d.symbolListId = Ui_Id("dsn.symbol.list", 0, 0);
	g_d.symbolSelected = -1;
	g_d.symbolFocus = 0;
}

void d_code_shutdown(void)
{
	int i;
	if (!g_d.codeReady) return;
	for (i = 0; i < g_d.codeTabN; i++)
		d_tab_free(&g_d.codeTab[i]);
	g_d.codeTabN = 0;
	g_d.codeTabSel = -1;
	if (g_d.codeOutReady) {
		UiCodeEdit_Shutdown(&g_d.codeOut);
		g_d.codeOutReady = 0;
	}
	if (g_d.buildPipe) CloseHandle(g_d.buildPipe);
	if (g_d.buildProc) CloseHandle(g_d.buildProc);
	g_d.buildPipe = g_d.buildProc = NULL;
	g_d.buildRunning = 0;
	HeapFree(GetProcessHeap(), 0, g_d.buildLog);
	g_d.buildLog = NULL;
	g_d.buildLogLen = g_d.buildLogCap = 0;
	g_d.codeOpen = 0;
	g_d.codeReady = 0;
	UiInput_Shutdown(&g_d.symbolForm);
	HeapFree(GetProcessHeap(), 0, g_d.symbolMap);
	g_d.symbolMap = NULL;
	g_d.symbolMapCap = g_d.symbolCount = 0;
}

void d_code_close(void)
{
	UiCodeEdit *ce;
	DCodeTab *tb;
	if (!g_d.codeReady) return;
	ce = d_code_edit();
	tb = d_tab_active();
	if (tb) UiCodeCompletion_Dismiss(&tb->completion, &g_d.app->ui);
	if (ce && g_d.app->ui.focusId == ce->ta.id)
		Ui_SetFocusId(&g_d.app->ui, UI_ID_NONE);
	if (g_d.app->ui.focusId == g_d.symbolListId ||
	    g_d.app->ui.focusId == g_d.symbolForm.fields[0].id) {
		g_d.symbolForm.focus = -1;
		Ui_SetFocusId(&g_d.app->ui, UI_ID_NONE);
	}
	g_d.codeOpen = 0;  /* 只关编辑区; 输出栏独立开关 */
	if (g_d.app) UiApp_Invalidate(g_d.app);
}

void d_code_close_all(void)
{
	int i;
	for (i = g_d.codeTabN - 1; i >= 0; i--) {
		int before = g_d.codeTabN;
		d_tab_remove(i);
		if (g_d.codeTabN == before) break;  /* 用户取消, 保留剩余标签 */
	}
	if (g_d.codeTabN <= 0) {
		g_d.codeTabSel = -1;
		g_d.codeOpen = 0;
		g_d.codeShowOutput = 0;
	}
	if (g_d.app) UiApp_Invalidate(g_d.app);
}

/* 用户已确认放弃修改: 直接丢弃全部标签, 不再逐个确认. */
void d_code_close_all_force(void)
{
	int i;
	for (i = 0; i < g_d.codeTabN; i++)
		d_tab_free(&g_d.codeTab[i]);
	g_d.codeTabN = 0;
	g_d.codeTabSel = -1;
	g_d.codeOpen = 0;
	g_d.codeShowOutput = 0;
	if (g_d.app) {
		if (g_d.codeOutReady && g_d.app->ui.focusId == g_d.codeOut.ta.id)
			Ui_SetFocusId(&g_d.app->ui, UI_ID_NONE);
		UiApp_Invalidate(g_d.app);
	}
}

void d_code_reload(void)
{
	int i, skipped = 0;
	char *text;
	int len;
	DCodeTab *tb;
	if (!g_d.codeReady) return;
	tb = d_tab_active();
	if (tb) UiCodeCompletion_Dismiss(&tb->completion, &g_d.app->ui);
	for (i = 0; i < g_d.codeTabN; i++) {
		DCodeTab *tb = &g_d.codeTab[i];
		int line;
		if (!tb->path) continue;
		d_tab_sync_dirty(tb);
		if (tb->dirty) { skipped = 1; continue; }
		if (GetFileAttributesW(tb->path) == INVALID_FILE_ATTRIBUTES) continue;
		line = UiCodeEdit_CaretLine(&tb->ce);
		text = d_read_utf8(tb->path, &len);
		if (!text) continue;
		UiCodeCompletion_Dismiss(&tb->completion, &g_d.app->ui);
		UiCodeEdit_SetTextUtf8(&tb->ce, text);
		HeapFree(GetProcessHeap(), 0, text);
		UiCodeEdit_GotoLine(&tb->ce, line);
		d_code_refresh_symbols(tb, UiFrame_Now(), 1);
	}
	if (skipped) d_status("有未保存的代码标签，未刷新");
	UiApp_Invalidate(g_d.app);
}

void d_code_toggle(void)
{
	WCHAR path[900];
	if (!g_d.codeReady) return;
	if (g_d.codeOpen) {
		d_code_close();
		return;
	}
	g_d.leftPage = 2;
	if (g_d.codeTabN > 0) {
		if (g_d.codeTabSel < 0) g_d.codeTabSel = 0;
		d_tab_activate(g_d.codeTabSel);
		return;
	}
	if (d_code_app_path(path, 900)) {
		d_code_open_ex(path, 1, "app.c", 1);
		return;
	}
	if (d_code_group_path(path, 900)) {
		d_code_open_ex(path, 1, NULL, 0);
		return;
	}
	d_error("没有可显示的代码: 请先 Ctrl+G 生成代码，或生成应用");
}

int d_code_visible(void)
{
	return g_d.codeReady && g_d.codeOpen && g_d.codeTabN > 0 &&
		!g_d.preview && !g_d.genPreview;
}

int d_output_visible(void)
{
	return g_d.codeOutReady && g_d.codeShowOutput &&
		!g_d.preview && !g_d.genPreview;
}

int d_code_focused(void)
{
	UiCodeEdit *ce = d_code_edit();
	return d_code_visible() && ce && g_d.app->ui.focusId == ce->ta.id;
}

int d_output_focused(void)
{
	return d_output_visible() && g_d.app->ui.focusId == g_d.codeOut.ta.id;
}

int d_code_hit(float x, float y)
{
	UiRect rc;
	if (!d_code_visible()) return 0;
	rc = d_code_area();
	return rc.w > 0.0f && rc.h > 0.0f && Ui_RectContains(rc, x, y);
}

int d_output_hit(float x, float y)
{
	UiRect rc;
	if (!d_output_visible()) return 0;
	rc = d_output_area();
	return rc.w > 0.0f && rc.h > 0.0f && Ui_RectContains(rc, x, y);
}

/* ── 事件跳转 ──────────────────────────────────────────────────────── */

static int d_code_find(const char *s, int len, const char *needle, int *lineOut)
{
	int n = (int)strlen(needle), i, line = 1;
	if (n <= 0) return 0;
	for (i = 0; i + n <= len; i++) {
		if (s[i] == '\n') line++;
		if (memcmp(s + i, needle, (size_t)n) == 0) {
			*lineOut = line;
			return 1;
		}
	}
	return 0;
}

static void d_cstr_escape(char *out, int cap, const char *s)
{
	int n = 0;
	for (; s && *s && n < cap - 3; s++) {
		unsigned char c = (unsigned char)*s;
		if (c == '"' || c == '\\') { out[n++] = '\\'; out[n++] = (char)c; }
		else if (c == '\n') { out[n++] = '\\'; out[n++] = 'n'; }
		else out[n++] = (char)c;
	}
	if (cap > 0) out[n] = 0;
}

static int d_line_of(const char *s, int pos)
{
	int i, line = 1;
	for (i = 0; i < pos; i++)
		if (s[i] == '\n') line++;
	return line;
}

/* app.c 是在首次生成时写出的 (之后不覆盖). 新接入的事件在这里补:
 * 缺 on_<action> 函数就插到 on_init 前; 缺绑定就在 on_init 的绑定标记
 * 行后插一行 UiDesign_BindClick/BindChange/BindRadioChange.
 * kind: 1=click, 2=change, 3=RadioGroup change. */
static const char kBindMark[] = "/* 设计器补桩: 新事件绑定插在本行之后 */";

static void d_bind_line(char *out, int cap, int kind, const char *targetId,
	const char *fn)
{
	char esc[400];
	const char *api = kind == 3 ? "UiDesign_BindRadioChange" :
		(kind == 1 ? "UiDesign_BindClick" : "UiDesign_BindChange");
	d_cstr_escape(esc, sizeof(esc), targetId);
	snprintf(out, (size_t)cap, "\t%s(&a->inst, \"%s\", %s, a);\n",
		api, esc, fn);
}

static int d_app_patch_stub(const WCHAR *path, const char *fn,
	const char *targetId, int kind, int *lineOut)
{
	char *text, *out;
	const char *p1c, *mark;
	char bind[700], stub[900], needle[240];
	int len = 0, p1, p2, stubLen, bindLen, needStub, needBind, newLen;
	text = d_read_utf8(path, &len);
	if (!text) return 0;
	snprintf(needle, sizeof(needle), "static void %s(", fn);
	needStub = strstr(text, needle) == NULL;
	d_bind_line(bind, sizeof(bind), kind, targetId, fn);
	needBind = strstr(text, bind) == NULL;
	if (!needStub && !needBind) {
		HeapFree(GetProcessHeap(), 0, text);
		return 0;
	}
	p1c = needStub ? strstr(text, "static void on_init(") : NULL;
	mark = strstr(text, kBindMark);
	if ((needStub && !p1c) || (needBind && !mark)) {
		HeapFree(GetProcessHeap(), 0, text);
		return 0;
	}
	p1 = needStub ? (int)(p1c - text) : -1;
	if (needStub) while (p1 > 0 && text[p1 - 1] != '\n') p1--;
	/* 绑定插在标记行之后; 标记行可能没有换行 (文件尾). */
	p2 = mark ? (int)(mark - text) : -1;
	if (needBind) {
		while (p2 < len && text[p2] != '\n') p2++;
		if (p2 < len) p2++;
	}
	snprintf(stub, sizeof(stub), "static void %s(void *user, const char *nodeId)\n"
		"{\n\tApp *a = (App *)user;\n\t(void)a; (void)nodeId;\n"
		"\t/* TODO: 实现业务; nodeId 为触发节点 ID. */\n}\n\n",
		fn);
	stubLen = needStub ? (int)strlen(stub) : 0;
	bindLen = needBind ? (int)strlen(bind) : 0;
	newLen = len + stubLen + bindLen;
	out = (char *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)newLen + 1);
	if (!out) {
		HeapFree(GetProcessHeap(), 0, text);
		return 0;
	}
	{
		int pos = 0, src = 0;
		/* on_init 在标记行之前, 先插桩再插绑定. */
		if (needStub) {
			memcpy(out + pos, text + src, (size_t)(p1 - src));
			pos += p1 - src; src = p1;
			memcpy(out + pos, stub, (size_t)stubLen);
			pos += stubLen;
		}
		if (needBind) {
			memcpy(out + pos, text + src, (size_t)(p2 - src));
			pos += p2 - src; src = p2;
			memcpy(out + pos, bind, (size_t)bindLen);
			pos += bindLen;
		}
		memcpy(out + pos, text + src, (size_t)(len - src));
		pos += len - src;
		out[pos] = 0;
		newLen = pos;
	}
	{
		int stubPosOut = p1;
		int bindPosOut = needStub ? p2 + stubLen : p2;
		*lineOut = d_line_of(out, needStub ? stubPosOut : bindPosOut);
	}
	HeapFree(GetProcessHeap(), 0, text);
	if (!d_write_utf8(path, out, newLen)) {
		HeapFree(GetProcessHeap(), 0, out);
		return 0;
	}
	{
		int idx = d_tab_find(path);
		if (idx >= 0) {
			DCodeTab *tb = &g_d.codeTab[idx];
			d_tab_activate(idx);
			UiCodeEdit_SetTextUtf8(&tb->ce, out);
			tb->dirty = 0;
			UiCodeEdit_GotoLine(&tb->ce, *lineOut);
		} else {
			d_code_open_ex(path, *lineOut, NULL, 1);
		}
	}
	HeapFree(GetProcessHeap(), 0, out);
	return 1;
}

void d_code_jump_action(const char *action, int propKey)
{
	WCHAR path[900];
	char fn[200], needle[240], title[300];
	char target[300], bind[700];
	int kind = 1;
	int len = 0, line = 1, found = 0, hasBind = 0;
	char *text;
	if (!action || !action[0]) {
		d_error("该事件还没有名称");
		return;
	}
	if (!d_scaffold_event_fn(action, fn, sizeof(fn))) {
		d_error("事件名无法生成 C 函数名");
		return;
	}
	/* 绑定目标是事件所在的具体节点/单选组, 不是 action 文本. */
	if (propKey == DK_RG_CHANGE) {
		UiFormRadioGroup *rg = d_rg(g_d.selRadioGroup);
		if (!rg) {
			d_error("先选中单选组再跳转事件");
			return;
		}
		snprintf(target, sizeof(target), "%s", rg->id);
		kind = 3;
	} else {
		UiFormNode *n = d_selnode();
		if (!n) {
			d_error("先选中节点再跳转事件");
			return;
		}
		snprintf(target, sizeof(target), "%s", n->id);
		kind = propKey == DK_N_CHANGE ? 2 : 1;
	}
	if (!d_code_app_path(path, 900)) {
		d_error("事件桩写在 app.c: 先“文件 > 生成应用”再跳转");
		return;
	}
	snprintf(needle, sizeof(needle), "static void %s(", fn);
	d_bind_line(bind, sizeof(bind), kind, target, fn);
	text = d_read_utf8(path, &len);
	if (text) {
		found = d_code_find(text, len, needle, &line);
		hasBind = strstr(text, bind) != NULL;
		{
			char oldSig[260];
			snprintf(oldSig, sizeof(oldSig), "static void %s(App *", fn);
			if (found && strstr(text, oldSig)) {
				HeapFree(GetProcessHeap(), 0, text);
				d_error("app.c 事件桩是旧签名 (App *): 改成 (void *user, const char *nodeId)");
				return;
			}
		}
		HeapFree(GetProcessHeap(), 0, text);
	}
	if (!found || !hasBind) {
		char msg[420];
		WCHAR wmsg[460];
		int idx = d_tab_find(path);
		if (idx >= 0) d_tab_sync_dirty(&g_d.codeTab[idx]);
		if (idx >= 0 && g_d.codeTab[idx].dirty) {
			d_error("app.c 有未保存修改: 先保存 (Ctrl+S) 再跳转");
			return;
		}
		if (!found)
			snprintf(msg, sizeof(msg),
				"app.c 缺少事件桩 %s()，是否自动添加函数并绑定节点 %s？",
				fn, target);
		else
			snprintf(msg, sizeof(msg),
				"app.c 未绑定节点 %s，是否自动补上绑定？", target);
		if (MultiByteToWideChar(CP_UTF8, 0, msg, -1, wmsg, 460) <= 0)
			lstrcpynW(wmsg, L"app.c 缺少事件桩，是否自动添加？", 460);
		if (MessageBoxW(g_d.app ? g_d.app->hwnd : NULL, wmsg,
		    L"CUI Designer", MB_YESNO | MB_ICONQUESTION) == IDYES &&
		    d_app_patch_stub(path, fn, target, kind, &line)) {
			snprintf(msg, sizeof(msg), "已添加事件绑定 %s · %d 行", fn, line);
			d_status(msg);
			return;
		}
	}
	snprintf(title, sizeof(title), "app.c · %s", fn);
	d_code_open_ex(path, found ? line : 1, title, 1);
	if (found) {
		char msg[260];
		snprintf(msg, sizeof(msg), "已定位事件桩 %s() · %d 行", fn, line);
		d_status(msg);
	} else {
		d_status("app.c 中未找到该事件桩 · 可先保存后重试");
	}
}

/* ── 构建输出 ──────────────────────────────────────────────────────── */

/* 管道里是控制台代码页 (中文系统通常 936), 输出编辑器按 UTF-8 解码. */
static char *d_log_utf8(int *outLen)
{
	WCHAR *w;
	char *u;
	int wlen, ulen;
	*outLen = 0;
	if (!g_d.buildLog || g_d.buildLogLen <= 0) return NULL;
	wlen = MultiByteToWideChar(CP_ACP, 0, g_d.buildLog, g_d.buildLogLen,
		NULL, 0);
	if (wlen <= 0) return NULL;
	w = (WCHAR *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)wlen * sizeof(*w));
	if (!w) return NULL;
	MultiByteToWideChar(CP_ACP, 0, g_d.buildLog, g_d.buildLogLen, w, wlen);
	ulen = WideCharToMultiByte(CP_UTF8, 0, w, wlen, NULL, 0, NULL, NULL);
	u = ulen > 0 ? (char *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)ulen + 1)
		: NULL;
	if (u) {
		WideCharToMultiByte(CP_UTF8, 0, w, wlen, u, ulen, NULL, NULL);
		u[ulen] = 0;
		*outLen = ulen;
	}
	HeapFree(GetProcessHeap(), 0, w);
	return u;
}

static void d_output_refresh_editor(void)
{
	char *u8;
	int n = 0;
	if (!g_d.codeOutReady) return;
	u8 = d_log_utf8(&n);
	UiCodeEdit_SetTextUtf8(&g_d.codeOut, u8 ? u8 : "");
	HeapFree(GetProcessHeap(), 0, u8);
	if (n > 0)
		UiCodeEdit_GotoLine(&g_d.codeOut,
			UiCodeEdit_LineCount(&g_d.codeOut));
}

static void d_output_reset(void)
{
	g_d.buildLogLen = 0;
	g_d.buildLogTrunc = 0;
	if (g_d.buildLog) g_d.buildLog[0] = 0;
	d_output_refresh_editor();
}

static void d_output_append(const char *s, int n)
{
	int need;
	if (!s || n <= 0) return;
	if (g_d.buildLogLen + n >= CODE_LOG_CAP) {
		if (g_d.buildLogTrunc) return;
		g_d.buildLogTrunc = 1;
		s = CODE_LOG_TRUNC;
		n = (int)sizeof(CODE_LOG_TRUNC) - 1;
	}
	need = g_d.buildLogLen + n + 1;
	if (need > g_d.buildLogCap) {
		int cap = g_d.buildLogCap ? g_d.buildLogCap : 4096;
		char *nb;
		while (cap < need) cap *= 2;
		nb = (char *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)cap);
		if (!nb) return;
		if (g_d.buildLog && g_d.buildLogLen > 0)
			memcpy(nb, g_d.buildLog, (size_t)g_d.buildLogLen);
		HeapFree(GetProcessHeap(), 0, g_d.buildLog);
		g_d.buildLog = nb;
		g_d.buildLogCap = cap;
	}
	memcpy(g_d.buildLog + g_d.buildLogLen, s, (size_t)n);
	g_d.buildLogLen += n;
	g_d.buildLog[g_d.buildLogLen] = 0;
	d_output_refresh_editor();
}

static void d_output_show(void)
{
	g_d.codeShowOutput = 1;  /* 底部输出栏独立于编辑区 */
	UiApp_Invalidate(g_d.app);
}

/* 从输出行 "path(line): error ..." 提取并打开文件. */
static void d_output_try_jump(void)
{
	int cur = 1, i, p = 0, start = 0, line, digits;
	char buf[640], tok[520], num[24];
	WCHAR wpath[900], dir[600];
	line = UiCodeEdit_CaretLine(&g_d.codeOut);
	for (i = 0; i < g_d.buildLogLen; i++) {
		if (g_d.buildLog[i] == '\n') {
			if (cur == line) break;
			cur++;
			start = i + 1;
		}
	}
	if (cur != line) return;
	p = 0;
	while (start + p < g_d.buildLogLen && g_d.buildLog[start + p] != '\n' &&
	    p < (int)sizeof(buf) - 1) {
		buf[p] = g_d.buildLog[start + p];
		p++;
	}
	buf[p] = 0;
	{
		char *lp = strchr(buf, '(');
		char *rp;
		if (!lp || lp == buf) return;
		rp = strchr(lp + 1, ')');
		if (!rp) return;
		digits = (int)(rp - lp - 1);
		if (digits <= 0 || digits >= (int)sizeof(num)) return;
		memcpy(num, lp + 1, (size_t)digits);
		num[digits] = 0;
		p = 0;
		while (p < (int)sizeof(tok) - 1 && buf + p < lp) {
			tok[p] = buf[p];
			p++;
		}
		tok[p] = 0;
		while (p > 0 && (tok[p - 1] == ' ' || tok[p - 1] == '\t')) tok[--p] = 0;
		if (!strstr(tok, ".c") && !strstr(tok, ".h")) return;
	}
	line = d_atoi(num);
	if (line < 1) line = 1;
	if (tok[0] && tok[1] == ':') {
		MultiByteToWideChar(CP_ACP, 0, tok, -1, wpath, 900);
	} else {
		if (!d_code_project_dir(dir, 600)) return;
		{
			WCHAR wname[520];
			if (MultiByteToWideChar(CP_ACP, 0, tok, -1, wname, 520) <= 0)
				return;
			d_path_join(wpath, 900, dir, wname);
		}
	}
	if (GetFileAttributesW(wpath) == INVALID_FILE_ATTRIBUTES) return;
	d_code_open_ex(wpath, line, NULL, d_path_generated(wpath) ? 0 : 1);
	if (g_d.app) g_d.app->ui.released = UI_ID_NONE;
}

static int d_build_exe_path(WCHAR *out, int cap)
{
	WCHAR dir[600];
	char name[200], exe[200];
	int haveName = 0;
	if (!d_code_project_dir(dir, 600)) return 0;
	if (g_d.doc.path) {
		WCHAR *wide = d_wide_alloc(g_d.doc.path);
		if (wide) {
			haveName = d_scaffold_name_from_file(wide, name, sizeof(name)) == 0;
			HeapFree(GetProcessHeap(), 0, wide);
		}
	}
	if (!haveName || !name[0])
		snprintf(name, sizeof(name), "%s", g_d.doc.name);
	if (!d_scaffold_exe_name(name, exe, sizeof(exe))) return 0;
	d_path_join(out, cap, dir, L"bin");
	{
		WCHAR wname[220];
		if (MultiByteToWideChar(CP_UTF8, 0, exe, -1, wname, 220) <= 0) return 0;
		lstrcatW(out, L"\\");
		lstrcatW(out, wname);
		lstrcatW(out, L".exe");
	}
	return GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES;
}

void d_code_build(int runAfter)
{
	WCHAR dir[600], cmd[700], comspec[300], cmdline[1600];
	SECURITY_ATTRIBUTES sa;
	STARTUPINFOW si;
	PROCESS_INFORMATION pi;
	HANDLE rd = NULL, wr = NULL;
	BOOL ok;
	if (g_d.buildRunning) { d_status("构建正在进行"); return; }
	if (!g_d.codeReady) return;
	if (!d_code_save_all()) return;
	if (!d_generate_app_prepare()) return;
	if (!d_code_project_dir(dir, 600)) {
		d_error("无法确定工程目录");
		return;
	}
	d_path_join(cmd, 700, dir, L"build.cmd");
	if (GetFileAttributesW(cmd) == INVALID_FILE_ATTRIBUTES) {
		d_error("缺少 build.cmd: 先“文件 > 生成应用”");
		return;
	}
	if (!GetEnvironmentVariableW(L"ComSpec", comspec, 300))
		lstrcpynW(comspec, L"cmd.exe", 300);
	lstrcpynW(cmdline, comspec, 1600);
	lstrcatW(cmdline, L" /S /C \"\"");
	lstrcatW(cmdline, cmd);
	lstrcatW(cmdline, L"\"\"");
	ZeroMemory(&sa, sizeof(sa));
	sa.nLength = sizeof(sa);
	sa.bInheritHandle = TRUE;
	if (!CreatePipe(&rd, &wr, &sa, 0)) {
		d_error("构建启动失败: 无法创建管道");
		return;
	}
	SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
	ZeroMemory(&si, sizeof(si));
	si.cb = sizeof(si);
	si.dwFlags = STARTF_USESTDHANDLES;
	si.hStdOutput = wr;
	si.hStdError = wr;
	ZeroMemory(&pi, sizeof(pi));
	ok = CreateProcessW(NULL, cmdline, NULL, NULL, TRUE, CREATE_NO_WINDOW,
		NULL, dir, &si, &pi);
	CloseHandle(wr);
	if (!ok) {
		CloseHandle(rd);
		d_error("构建启动失败: 无法运行 cmd.exe");
		return;
	}
	CloseHandle(pi.hThread);
	g_d.buildPipe = rd;
	g_d.buildProc = pi.hProcess;
	g_d.buildRunning = 1;
	g_d.buildRun = runAfter;
	d_output_reset();
	{
		/* 输出首行带完整 build.cmd 路径: 构建错目录时一眼可见 */
		char u8[900];
		int n = WideCharToMultiByte(CP_UTF8, 0, cmd, -1, u8,
			(int)sizeof(u8), NULL, NULL);
		if (n > 1) {
			d_output_append("> ", 2);
			d_output_append(u8, n - 1);
			d_output_append("\n", 1);
		} else {
			d_output_append("> build.cmd\n", 12);
		}
	}
	d_output_show();
	d_status(runAfter ? "构建并运行…" : "构建中…");
}

void d_code_build_poll(void)
{
	char buf[4096];
	DWORD avail = 0, got = 0, code = 0;
	int success;
	if (!g_d.buildRunning || !g_d.buildPipe) return;
	while (PeekNamedPipe(g_d.buildPipe, NULL, 0, NULL, &avail, NULL) && avail > 0) {
		DWORD want = avail > sizeof(buf) ? (DWORD)sizeof(buf) : avail;
		if (!ReadFile(g_d.buildPipe, buf, want, &got, NULL) || got == 0) break;
		d_output_append(buf, (int)got);
	}
	if (WaitForSingleObject(g_d.buildProc, 0) != WAIT_OBJECT_0) {
		if (g_d.app) UiApp_Invalidate(g_d.app);
		return;
	}
	while (PeekNamedPipe(g_d.buildPipe, NULL, 0, NULL, &avail, NULL) && avail > 0) {
		DWORD want = avail > sizeof(buf) ? (DWORD)sizeof(buf) : avail;
		if (!ReadFile(g_d.buildPipe, buf, want, &got, NULL) || got == 0) break;
		d_output_append(buf, (int)got);
	}
	GetExitCodeProcess(g_d.buildProc, &code);
	CloseHandle(g_d.buildPipe);
	CloseHandle(g_d.buildProc);
	g_d.buildPipe = g_d.buildProc = NULL;
	g_d.buildRunning = 0;
	success = code == 0;
	if (!success) {
		char msg[120];
		snprintf(msg, sizeof(msg), "构建失败 (exit %u) · 点击错误行可跳转",
			(unsigned)code);
		d_status(msg);
	} else {
		d_status("构建成功");
		if (g_d.buildRun) {
			WCHAR exe[900];
			if (d_build_exe_path(exe, 900)) {
				HINSTANCE r = ShellExecuteW(NULL, L"open", exe, NULL,
					NULL, SW_SHOWNORMAL);
				if ((INT_PTR)r <= 32) d_error("启动 exe 失败");
				else d_status("已启动应用");
			} else {
				d_error("构建成功但未找到 exe");
			}
		}
	}
	g_d.buildRun = 0;
	if (g_d.app) UiApp_Invalidate(g_d.app);
}

/* ── 绘制 ──────────────────────────────────────────────────────────── */

static void d_draw_editor_tabs(UiContext *ui, UiRect panel)
{
	UiTheme *t = &g_d.app->theme;
	Gfx *g = g_d.app->gfx;
	float x = panel.x + 8.0f, y = panel.y + 4.0f, h = 24.0f;
	float designW = 56.0f;
	float right = panel.x + panel.w - 36.0f;
	float outW = 64.0f;
	float avail = right - (x + designW + 6.0f) - outW - 8.0f;
	float tw = g_d.codeTabN > 0
		? (avail - (g_d.codeTabN - 1) * 4.0f) / g_d.codeTabN : 0.0f;
	int i;
	if (tw > 170.0f) tw = 170.0f;
	if (tw < 84.0f) tw = 84.0f;

	/* “设计”标签: 从代码视图回到画布 (文件标签保留). */
	{
		UiRect rc = Ui_Rect(x, y, designW, h);
		UiId id = Ui_Id("dsn.designtab", 0, 0);
		UiWidgetState st = Ui_StateInstant(ui, id, rc, 1);
		if (st.hovered) Gfx_FillRoundRect(g, rc, 5.0f, t->rowOn);
		Gfx_Text(g, t->fSmall, "设计", rc, t->text2,
			GFX_TEXT_CENTER | GFX_TEXT_VCENTER);
		if (ui->clicked == id) {
			d_code_close();
			return;
		}
	}
	x += designW + 6.0f;

	for (i = 0; i < g_d.codeTabN; i++) {
		DCodeTab *tb = &g_d.codeTab[i];
		UiRect rc = Ui_Rect(x, y, tw, h);
		UiRect xr = Ui_Rect(rc.x + rc.w - 18.0f, rc.y + 3.0f, 15.0f, 18.0f);
		UiId id = Ui_IdIndex("dsn.codetab", i, 0, 0);
		UiId xid = Ui_IdIndex("dsn.codetabx", i, 0, 0);
		UiWidgetState st = Ui_StateInstant(ui, id, rc, 1);
		UiWidgetState xs = Ui_StateInstant(ui, xid, xr, 1);
		int active = i == g_d.codeTabSel;
		char label[200];
		if (active)
			Gfx_FillRoundRect(g, rc, 5.0f, t->primary.soft);
		else if (st.hovered)
			Gfx_FillRoundRect(g, rc, 5.0f, t->rowOn);
		snprintf(label, sizeof(label), "%s%s", tb->title,
			tb->dirty ? " *" : "");
		Gfx_Text(g, t->fSmall, label,
			Ui_Rect(rc.x + 7, rc.y, rc.w - 26, rc.h),
			active ? t->primary.base : t->text2,
			GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		Gfx_Text(g, t->fMini, "×", xr,
			xs.hovered ? t->error.base : t->text4,
			GFX_TEXT_CENTER | GFX_TEXT_VCENTER);
		if (ui->clicked == xid) {
			d_tab_remove(i);
			return;
		}
		if (ui->clicked == id) d_tab_activate(i);
		x += tw + 4.0f;
	}
	{
		UiRect rc = Ui_Rect(right - outW, y, outW, h);
		UiId id = Ui_Id("dsn.codeoutput", 0, 0);
		UiWidgetState st = Ui_StateInstant(ui, id, rc, 1);
		char label[32];
		snprintf(label, sizeof(label), "%s", g_d.buildRunning ? "输出 ●" : "输出");
		if (g_d.codeShowOutput)
			Gfx_FillRoundRect(g, rc, 5.0f, t->primary.soft);
		else if (st.hovered)
			Gfx_FillRoundRect(g, rc, 5.0f, t->rowOn);
		Gfx_Text(g, t->fSmall, label, rc,
			g_d.codeShowOutput ? t->primary.base : t->text2,
			GFX_TEXT_CENTER | GFX_TEXT_VCENTER);
		if (ui->clicked == id) {
			g_d.codeShowOutput = !g_d.codeShowOutput;
			if (!g_d.codeShowOutput && g_d.app->ui.focusId ==
			    g_d.codeOut.ta.id)
				Ui_SetFocusId(ui, UI_ID_NONE);
			UiApp_Invalidate(g_d.app);
		}
	}
	{
		UiId id = Ui_Id("dsn.code.close", 0, 0);
		UiRect rc = Ui_Rect(panel.x + panel.w - 30.0f, y, 24.0f, h);
		UiWidgetState st = Ui_StateInstant(ui, id, rc, 1);
		if (st.hovered) Gfx_FillRoundRect(g, rc, 4.0f, t->rowOn);
		Gfx_Text(g, t->fSmall, "×", rc, t->text3,
			GFX_TEXT_CENTER | GFX_TEXT_VCENTER);
		if (ui->clicked == id) {
			d_code_close();
			return;
		}
	}
}

void d_draw_code(void)
{
	UiContext *ui = &g_d.app->ui;
	UiRect panel = d_code_area();
	UiRect ed;
	UiCodeEdit *ce;

	if (panel.w <= 0.0f || panel.h <= 0.0f) return;
	Ui_Panel(ui, panel);
	d_draw_editor_tabs(ui, panel);
	if (!g_d.codeOpen) return;
	ed = Ui_Rect(panel.x + 8, panel.y + 38, panel.w - 16, panel.h - 46);
	ce = d_code_edit();
	if (!ce) return;
	if (Ui_CodeEdit(ce, ui, ed, 1)) {
		DCodeTab *tb = d_tab_active();
		if (tb) tb->dirty = 1;
	}
	d_code_frame(UiFrame_Now());
}

void d_draw_output(void)
{
	UiTheme *t = &g_d.app->theme;
	UiContext *ui = &g_d.app->ui;
	UiRect panel = d_output_area();
	UiRect ed;
	UiId closeId = Ui_Id("dsn.outclose", 0, 0);
	UiRect closeRc;

	if (panel.w <= 0.0f || panel.h <= 0.0f) return;
	Ui_Panel(ui, panel);
	Gfx_Text(g_d.app->gfx, t->fSmall, "输出",
		Ui_Rect(panel.x + 12, panel.y + 2, 60, 26), t->text2,
		GFX_TEXT_VCENTER);
	if (g_d.buildRunning)
		Gfx_Text(g_d.app->gfx, t->fMini, "构建中…",
			Ui_Rect(panel.x + 58, panel.y + 2, 120, 26),
			t->primary.base, GFX_TEXT_VCENTER);
	closeRc = Ui_Rect(panel.x + panel.w - 30.0f, panel.y + 3,
		24.0f, 24.0f);
	if (Ui_StateInstant(ui, closeId, closeRc, 1).hovered)
		Gfx_FillRoundRect(g_d.app->gfx, closeRc, 4.0f, t->rowOn);
	Gfx_Text(g_d.app->gfx, t->fSmall, "×", closeRc, t->text3,
		GFX_TEXT_CENTER | GFX_TEXT_VCENTER);
	if (ui->clicked == closeId) {
		g_d.codeShowOutput = 0;
		if (ui->focusId == g_d.codeOut.ta.id)
			Ui_SetFocusId(ui, UI_ID_NONE);
		UiApp_Invalidate(g_d.app);
		return;
	}
	if (!g_d.codeOutReady) return;
	ed = Ui_Rect(panel.x + 8, panel.y + 30, panel.w - 16, panel.h - 38);
	Ui_CodeEdit(&g_d.codeOut, ui, ed, 1);
	if (ui->released == g_d.codeOut.ta.id) d_output_try_jump();
}