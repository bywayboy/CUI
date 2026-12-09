/*
 * designer_shell_test.c - 设计器外壳 headless 断言
 *
 * 链接除 designer_app.obj 外的全部外壳模块 (g_d 在这里定义), 只覆盖不需要窗口的
 * 数据安全路径: 撤销/重做的路径与脏标记, 删除节点不可复活, 原子写, 自动备份.
 */
#include <windows.h>
#include <string.h>
#include "ui/ui_design.h"
#include "design/designer_internal.h"

Designer g_d;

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

static const wchar_t *kDir = L"build\\gen\\shell";

static int exists_(const wchar_t *path)
{
	return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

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
	return s && sub && strstr(s, sub) != NULL;
}

static void path_of(WCHAR *out, const wchar_t *name)
{
	lstrcpyW(out, kDir);
	lstrcatW(out, L"\\");
	lstrcatW(out, name);
}

/* 干净文档 + 空撤销栈, 相当于刚打开工程. */
static void fresh_doc(void)
{
	UiDesign_Free(&g_d.doc);
	UiDesign_Init(&g_d.doc);
	UiDesign_DefaultDoc(&g_d.doc);
	d_reset_selection();
	d_undo_reset();
	g_d.doc.dirty = 0;
	g_d.autosaveMs = 0.0;
}

/* 撤销/重做靠整文档 JSON 重建: 磁盘路径与脏标记必须跟着撤销位置走. */
static void test_undo_path_and_dirty(void)
{
	WCHAR p[512];
	int root, n, before, after, rev;
	char buf[64];

	fresh_doc();
	path_of(p, L"a.cui");
	CHECK(UiDesign_SaveFile(&g_d.doc, p));
	CHECK(g_d.doc.path && strcmp(g_d.doc.path, "build\\gen\\shell\\a.cui") == 0);
	g_d.undoSavedPos = g_d.undoPos;
	before = g_d.doc.nodeCount;
	root = g_d.doc.views[g_d.selView >= 0 ? g_d.selView : 0].root;
	n = UiDesign_AddNode(&g_d.doc, g_d.selView >= 0 ? g_d.selView : 0,
		UI_FN_BUTTON, root, "b1", "B1");
	CHECK(n >= 0);
	after = g_d.doc.nodeCount;
	g_d.doc.dirty = 1;
	rev = g_d.docRev;
	d_undo_push();
	CHECK(g_d.docRev == rev + 1);
	CHECK(g_d.undoPos == g_d.undoSavedPos + 1);

	d_undo_step(0);
	CHECK(g_d.doc.nodeCount == before);
	CHECK(g_d.doc.dirty == 0);
	CHECK(g_d.doc.path && strcmp(g_d.doc.path, "build\\gen\\shell\\a.cui") == 0);
	CHECK(g_d.docRev == rev + 2);

	d_undo_step(1);
	CHECK(g_d.doc.nodeCount == after);
	CHECK(g_d.doc.dirty == 1);
	CHECK(g_d.doc.path && strcmp(g_d.doc.path, "build\\gen\\shell\\a.cui") == 0);
	CHECK(UiDesign_FindNode(&g_d.doc, g_d.selView, "b1") >= 0);

	/* 保存后撤销位置成为新的基线: 回到该位置即视为未修改. */
	g_d.undoSavedPos = g_d.undoPos;
	g_d.doc.dirty = 0;
	d_undo_step(0);
	CHECK(g_d.doc.dirty == 1);
	d_undo_step(1);
	CHECK(g_d.doc.dirty == 0);
	(void)buf;
}

/* 删除的节点保留索引但必须死掉: 不能再挂回树, 也不能被按 ID 找到. */
static void test_dead_node(void)
{
	int view, root, a, b;

	fresh_doc();
	view = g_d.selView >= 0 ? g_d.selView : 0;
	root = g_d.doc.views[view].root;
	a = UiDesign_AddNode(&g_d.doc, view, UI_FN_BUTTON, root, "a", "A");
	b = UiDesign_AddNode(&g_d.doc, view, UI_FN_BUTTON, root, "b", "B");
	CHECK(a >= 0 && b >= 0);
	CHECK(UiDesign_NodeRemove(&g_d.doc, a) == 1);
	CHECK(g_d.doc.nodes[a].owner == -1);
	CHECK(g_d.doc.nodes[a].visible == 0);
	CHECK(UiDesign_FindNode(&g_d.doc, view, "a") < 0);
	CHECK(UiDesign_FindNode(&g_d.doc, view, "b") == b);

	UiDesign_NodeAddChild(&g_d.doc, root, a);
	CHECK(g_d.doc.nodes[a].parent != root);
	CHECK(UiDesign_NodeMove(&g_d.doc, a, root, 0) == 0);
	CHECK(g_d.doc.nodes[a].owner == -1);
	CHECK(g_d.doc.nodes[b].parent == root);
}

static void test_atomic_write(void)
{
	WCHAR p[512], t[512];
	char buf[64];

	path_of(p, L"atom.txt");
	path_of(t, L"atom.txt.tmp");
	CHECK(d_atomic_write(p, "hello", 5));
	CHECK(read_all(p, buf, sizeof(buf)) && strcmp(buf, "hello") == 0);
	CHECK(!exists_(t));
	CHECK(d_atomic_write(p, "bye", 3));
	CHECK(read_all(p, buf, sizeof(buf)) && strcmp(buf, "bye") == 0);
	CHECK(!exists_(t));
	CHECK(d_atomic_write(p, "", 0));
	CHECK(read_all(p, buf, sizeof(buf)) && buf[0] == 0);
}

/* 自动备份: 20s 节流, 干净文档只删不写, 过期备份静默丢弃 (不弹框). */
static void test_autosave(void)
{
	WCHAR p[512], a[512];
	char buf[4096];
	HANDLE h;
	FILETIME old;
	SYSTEMTIME st;

	fresh_doc();
	path_of(p, L"b.cui");
	path_of(a, L"b.cui.autosave");
	DeleteFileW(a);
	CHECK(UiDesign_SaveFile(&g_d.doc, p));
	g_d.doc.dirty = 1;
	d_autosave_tick(1000.0);
	CHECK(!exists_(a));
	d_autosave_tick(20000.0);
	CHECK(exists_(a));
	CHECK(read_all(a, buf, sizeof(buf)) && has_sub(buf, "cui-design"));

	/* 未修改时不留备份. */
	g_d.doc.dirty = 0;
	g_d.autosaveMs = 0.0;
	d_autosave_tick(20000.0);
	CHECK(!exists_(a));

	/* 备份比 .cui 旧: 直接删掉, 返回 0, 不弹恢复询问. */
	g_d.doc.dirty = 1;
	g_d.autosaveMs = 0.0;
	d_autosave_tick(20000.0);
	CHECK(exists_(a));
	h = CreateFileW(a, FILE_WRITE_ATTRIBUTES, 0, NULL, OPEN_EXISTING, 0, NULL);
	CHECK(h != INVALID_HANDLE_VALUE);
	if (h != INVALID_HANDLE_VALUE) {
		st.wYear = 2000; st.wMonth = 1; st.wDay = 1;
		st.wHour = 0; st.wMinute = 0; st.wSecond = 0; st.wMilliseconds = 0;
		SystemTimeToFileTime(&st, &old);
		CHECK(SetFileTime(h, NULL, NULL, &old));
		CloseHandle(h);
	}
	CHECK(d_autosave_recover() == 0);
	CHECK(!exists_(a));
	d_autosave_clear();
	CHECK(!exists_(a));
}

/* 命令改文档前必须收掉进行中的拖拽/框选, 否则残留索引会写到重建后的节点上. */
static void test_interaction_cancel(void)
{
	g_d.dragging = 1;
	g_d.dragHandle = 1;
	g_d.dragMoved = 1;
	g_d.dragClickNode = 7;
	g_d.dragReorderParent = 3;
	g_d.dragReorderPos = 2;
	g_d.dragListN = 4;
	g_d.marquee = 1;
	g_d.snapX = g_d.snapY = 1;
	g_d.panning = 1;
	g_d.panelDrag = 1;
	g_d.propDrag = 1;
	g_d.treeDragIdx = 5;
	g_d.treeDropIdx = 6;
	g_d.treeDropMode = 1;
	d_interaction_cancel();
	CHECK(!g_d.dragging && !g_d.dragHandle && !g_d.dragMoved);
	CHECK(g_d.dragClickNode == -1);
	CHECK(g_d.dragReorderParent == -1 && g_d.dragReorderPos == -1);
	CHECK(g_d.dragListN == 0 && !g_d.marquee);
	CHECK(!g_d.snapX && !g_d.snapY);
	CHECK(!g_d.panning && !g_d.panelDrag && !g_d.propDrag);
	CHECK(g_d.treeDragIdx == -1 && g_d.treeDropIdx == -1);
	CHECK(g_d.treeDropMode == 0);
}

/* 干净文档直接放行, 不弹三态询问. */
static void test_confirm_discard_clean(void)
{
	fresh_doc();
	CHECK(d_confirm_discard() == 1);
	CHECK(g_d.doc.dirty == 0);
}

void __stdcall startup(void)
{
	char line[160];
	CreateDirectoryW(L"build", NULL);
	CreateDirectoryW(L"build\\gen", NULL);
	CreateDirectoryW(kDir, NULL);
	ZeroMemory(&g_d, sizeof(g_d));
	g_d.selWin = g_d.selView = g_d.selGroup = -1;
	g_d.selNode = g_d.selRadioGroup = -1;
	test_undo_path_and_dirty();
	test_dead_node();
	test_atomic_write();
	test_autosave();
	test_interaction_cancel();
	test_confirm_discard_clean();
	d_undo_free();
	UiDesign_Free(&g_d.doc);
	sprintf(line, "designer_shell_test: %d passed, %d failed\n", g_pass, g_fail);
	out_(line);
	ExitProcess(g_fail ? 1u : 0u);
}
