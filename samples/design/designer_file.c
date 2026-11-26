/*
 * designer_file.c - 文件打开/保存/生成与预览快照
 */
#include "design/designer_internal.h"

/* ── 文件 ───────────────────────────────────────────────────────────── */

static int d_open_dialog(WCHAR **file)
{
	OPENFILENAMEW ofn;
	WCHAR *buf;
	ZeroMemory(&ofn, sizeof(ofn));
	buf = (WCHAR *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 32768 * sizeof(*buf));
	if (!buf) return 0;
	ofn.lStructSize = sizeof(ofn);
	ofn.hwndOwner = g_d.app ? g_d.app->hwnd : NULL;
	ofn.lpstrFilter = L"CUI 设计工程 (*.cui)\0*.cui\0";
	ofn.lpstrFile = buf;
	ofn.nMaxFile = 32768;
	ofn.lpstrDefExt = L"cui";
	ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
	if (g_d.lastDir && g_d.lastDir[0]) ofn.lpstrInitialDir = g_d.lastDir;
	if (!GetOpenFileNameW(&ofn)) {
		HeapFree(GetProcessHeap(), 0, buf);
		return 0;
	}
	*file = buf;
	return 1;
}

static int d_save_dialog(WCHAR **file, const WCHAR *initial)
{
	OPENFILENAMEW ofn;
	WCHAR *buf;
	ZeroMemory(&ofn, sizeof(ofn));
	buf = (WCHAR *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 32768 * sizeof(*buf));
	if (!buf) return 0;
	if (initial) lstrcpynW(buf, initial, 32768);
	ofn.lStructSize = sizeof(ofn);
	ofn.hwndOwner = g_d.app ? g_d.app->hwnd : NULL;
	ofn.lpstrFilter = L"CUI 设计工程 (*.cui)\0*.cui\0";
	ofn.lpstrFile = buf;
	ofn.nMaxFile = 32768;
	ofn.lpstrDefExt = L"cui";
	ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
	if (g_d.lastDir && g_d.lastDir[0]) ofn.lpstrInitialDir = g_d.lastDir;
	if (!GetSaveFileNameW(&ofn)) {
		HeapFree(GetProcessHeap(), 0, buf);
		return 0;
	}
	*file = buf;
	return 1;
}

void d_preview_capture_tabs(void)
{
	int i;
	if (g_d.previewTabN > 0) return;
	g_d.previewTabN = 0;
	for (i = 0; i < g_d.doc.nodeCount; i++) {
		UiDesignNode *n = &g_d.doc.nodes[i];
		if (n->type != UI_DN_TABS || n->parent < 0) continue;
		if (!d_reserve((void **)&g_d.previewTabs, &g_d.previewTabCap,
		    g_d.previewTabN + 1, sizeof(*g_d.previewTabs))) break;
		g_d.previewTabs[g_d.previewTabN].node = i;
		g_d.previewTabs[g_d.previewTabN].sel = n->selected;
		g_d.previewTabN++;
	}
}

void d_preview_restore_tabs(void)
{
	int i;
	for (i = 0; i < g_d.previewTabN; i++) {
		int idx = g_d.previewTabs[i].node;
		if (idx >= 0 && idx < g_d.doc.nodeCount &&
		    g_d.doc.nodes[idx].type == UI_DN_TABS) {
			g_d.doc.nodes[idx].selected = g_d.previewTabs[i].sel;
			UiDesign_TabsNormalize(&g_d.doc, idx);
		}
	}
	HeapFree(GetProcessHeap(), 0, g_d.previewTabs);
	g_d.previewTabs = NULL;
	g_d.previewTabN = g_d.previewTabCap = 0;
}

void d_preview_capture_radios(void)
{
	int i;
	if (g_d.previewRadioN > 0) return;
	g_d.previewRadioN = 0;
	for (i = 0; i < d_rg_count(); i++) {
		UiDesignRadioGroup *rg = d_rg(i);
		DPreviewRadio *item;
		char *selected;
		if (!rg) continue;
		if (!d_reserve((void **)&g_d.previewRadios, &g_d.previewRadioCap,
		    g_d.previewRadioN + 1, sizeof(*g_d.previewRadios))) break;
		selected = d_strdup(rg->selectedRadioId ? rg->selectedRadioId : "");
		if (!selected) break;
		item = &g_d.previewRadios[g_d.previewRadioN++];
		item->uid = rg->uid;
		item->selectedRadioId = selected;
	}
}

void d_preview_restore_radios(void)
{
	int i;
	for (i = 0; i < g_d.previewRadioN; i++) {
		int gi = UiDesign_RadioGroupFind(&g_d.doc, g_d.previewRadios[i].uid);
		UiDesignRadioGroup *rg = d_rg(gi);
		if (rg) {
			/* 只恢复元数据, 不影响 dirty/撤销. */
			UiDesign_SetString(&rg->selectedRadioId,
				g_d.previewRadios[i].selectedRadioId);
			UiDesign_RadioGroupNormalize(&g_d.doc, gi);
		}
		HeapFree(GetProcessHeap(), 0, g_d.previewRadios[i].selectedRadioId);
	}
	HeapFree(GetProcessHeap(), 0, g_d.previewRadios);
	g_d.previewRadios = NULL;
	g_d.previewRadioN = g_d.previewRadioCap = 0;
}

void d_preview_shutdown(void)
{
	if (g_d.instReady) {
		UiDesignInstance_Shutdown(&g_d.inst);
		g_d.instReady = 0;
	}
	d_preview_restore_tabs();
	d_preview_restore_radios();
	g_d.previewDialogTried = 0;
}

void d_reset_selection(void)
{
	int wi = g_d.doc.hostCount > 0 ? 0 : -1;
	d_preview_shutdown();
	d_code_close_all();
	g_d.selWin = wi;
	g_d.selView = wi >= 0 ? g_d.doc.hosts[wi].view : (g_d.doc.viewCount > 0 ? 0 : -1);
	if (g_d.selView < 0 && g_d.doc.viewCount > 0) g_d.selView = 0;
	g_d.selGroup = g_d.doc.groupCount > 0 ? 0 : -1;
	g_d.selKind = g_d.selView >= 0 ? DSEL_VIEW : DSEL_WINDOW;
	g_d.selNode = d_view_root();
	g_d.selRadioGroup = -1;
	d_sel_clear();
	if (g_d.selNode >= 0) d_sel_add(g_d.selNode);
	g_d.treeDragIdx = -1;
	g_d.treeDropIdx = -1;
	g_d.marquee = 0;
	g_d.dragListN = 0;
	g_d.preview = 0;
	g_d.instReady = 0;
	g_d.previewDialogTried = 0;
	g_d.layoutReady = 0;
}

int d_confirm_discard(void)
{
	if (!g_d.doc.dirty && !d_code_any_dirty()) return 1;
	return MessageBoxW(g_d.app ? g_d.app->hwnd : NULL,
		L"当前工程或代码有未保存的修改，是否放弃？", L"CUI Designer",
		MB_YESNO | MB_ICONWARNING) == IDYES;
}

/* ── 配置与最近文件 (%APPDATA%\cui_designer\config.txt) ─────────────── */

static int d_config_path(WCHAR *out, int cap)
{
	WCHAR dir[MAX_PATH];
	DWORD n = GetEnvironmentVariableW(L"APPDATA", dir, MAX_PATH);
	if (n == 0 || n >= MAX_PATH - 32) return 0;
	if (lstrlenW(dir) + 24 >= cap) return 0;
	lstrcpyW(out, dir);
	lstrcatW(out, L"\\cui_designer");
	CreateDirectoryW(out, NULL);
	lstrcatW(out, L"\\config.txt");
	return 1;
}

static void d_recent_label(const WCHAR *path, char *out, int cap)
{
	const WCHAR *base = path + lstrlenW(path);
	while (base > path && base[-1] != L'\\' && base[-1] != L'/') base--;
	WideCharToMultiByte(CP_UTF8, 0, base, -1, out, cap, NULL, NULL);
}

void d_config_load(void)
{
	WCHAR path[1024];
	HANDLE h;
	static char buf[8192];
	DWORD got = 0;
	char *line;
	int first = 1;
	if (!d_config_path(path, 1024)) return;
	h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL,
		OPEN_EXISTING, 0, NULL);
	if (h == INVALID_HANDLE_VALUE) return;
	ReadFile(h, buf, sizeof(buf) - 1, &got, NULL);
	CloseHandle(h);
	buf[got] = 0;
	line = buf;
	while (line && *line) {
		char *end = line, *next;
		int len;
		while (*end && *end != '\n') end++;
		next = *end ? end + 1 : NULL;
		*end = 0;
		len = (int)strlen(line);
		while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == ' '))
			line[--len] = 0;
		if (!line[0]) { line = next; continue; }
		if (first) {
			char *sp = line;
			float lw = (float)d_atof(line), rw = 0;
			while (*sp && *sp != ' ') sp++;
			if (*sp) rw = (float)d_atof(sp + 1);
			if (lw >= 200.0f && lw <= 480.0f) g_d.leftW = lw;
			if (rw >= 260.0f && rw <= 560.0f) g_d.rightW = rw;
			first = 0;
		} else if (g_d.recentN < 8) {
			WCHAR *w = d_wide_alloc(line);
			if (w) {
				if (GetFileAttributesW(w) != INVALID_FILE_ATTRIBUTES) {
					g_d.recent[g_d.recentN] = w;
					d_recent_label(w, g_d.recentLabel[g_d.recentN], 260);
					g_d.recentN++;
				} else {
					HeapFree(GetProcessHeap(), 0, w);
				}
			}
		}
		line = next;
	}
}

void d_config_save(void)
{
	WCHAR path[1024];
	HANDLE h;
	char buf[8192];
	int off, i;
	DWORD wrote;
	if (!d_config_path(path, 1024)) return;
	off = snprintf(buf, sizeof(buf), "%d %d\n",
		(int)g_d.leftW, (int)g_d.rightW);
	for (i = 0; i < g_d.recentN && off < (int)sizeof(buf) - 1024; i++) {
		char u8[1024];
		WideCharToMultiByte(CP_UTF8, 0, g_d.recent[i], -1, u8,
			sizeof(u8), NULL, NULL);
		off += snprintf(buf + off, sizeof(buf) - off, "%s\n", u8);
	}
	h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
	if (h == INVALID_HANDLE_VALUE) return;
	WriteFile(h, buf, (DWORD)off, &wrote, NULL);
	CloseHandle(h);
}

void d_recent_add(const WCHAR *path)
{
	int i, j;
	WCHAR *copy;
	if (!path || !path[0]) return;
	for (i = 0; i < g_d.recentN; i++)
		if (lstrcmpiW(g_d.recent[i], path) == 0) break;
	if (i < g_d.recentN) {
		copy = g_d.recent[i];
		for (j = i; j > 0; j--) {
			g_d.recent[j] = g_d.recent[j - 1];
			memcpy(g_d.recentLabel[j], g_d.recentLabel[j - 1], 260);
		}
	} else {
		copy = d_wstrdup(path);
		if (!copy) return;
		if (g_d.recentN >= 8) {
			HeapFree(GetProcessHeap(), 0, g_d.recent[7]);
			g_d.recentN = 7;
		}
		for (j = g_d.recentN; j > 0; j--) {
			g_d.recent[j] = g_d.recent[j - 1];
			memcpy(g_d.recentLabel[j], g_d.recentLabel[j - 1], 260);
		}
		g_d.recentN++;
	}
	g_d.recent[0] = copy;
	d_recent_label(copy, g_d.recentLabel[0], 260);
	d_recent_nav_refresh();
	d_config_save();
}

void d_recent_open(int i)
{
	WCHAR *file;
	if (i < 0 || i >= g_d.recentN) return;
	d_after_edit();
	if (!d_confirm_discard()) return;
	file = d_wstrdup(g_d.recent[i]);
	if (!file) return;
	d_preview_shutdown();
	if (!UiDesign_LoadFile(&g_d.doc, file)) {
		d_error("打开失败: .cui 解析错误或文件不存在");
		HeapFree(GetProcessHeap(), 0, file);
		return;
	}
	d_normalize_modes();
	d_set_dir(&g_d.lastDir, file);
	d_recent_add(file);
	HeapFree(GetProcessHeap(), 0, file);
	d_code_close_all_force();
	d_reset_selection();
	d_undo_reset();
	d_status("打开工程");
}

void d_new_doc(void)
{
	d_after_edit();
	if (!d_confirm_discard()) return;
	d_preview_shutdown();
	d_code_close_all_force();
	UiDesign_Free(&g_d.doc);
	UiDesign_DefaultDoc(&g_d.doc);
	d_reset_selection();
	d_undo_reset();
	d_status("新建工程");
}

void d_open_file(void)
{
	WCHAR *file = NULL;
	d_after_edit();
	if (!d_confirm_discard()) return;
	if (!d_open_dialog(&file)) return;
	d_preview_shutdown();
	if (!UiDesign_LoadFile(&g_d.doc, file)) {
		d_error("打开失败: .cui 解析错误");
		HeapFree(GetProcessHeap(), 0, file);
		return;
	}
	d_normalize_modes();
	d_set_dir(&g_d.lastDir, file);
	d_recent_add(file);
	HeapFree(GetProcessHeap(), 0, file);
	d_code_close_all_force();
	d_reset_selection();
	d_undo_reset();
	d_status("打开工程");
}

void d_save_file(int saveAs)
{
	WCHAR *file = NULL;
	d_after_edit();
	if ((!g_d.doc.path || !g_d.doc.path[0]) || saveAs) {
		WCHAR *initial = g_d.doc.path ? d_wide_alloc(g_d.doc.path) : NULL;
		if (!d_save_dialog(&file, initial)) {
			HeapFree(GetProcessHeap(), 0, initial);
			return;
		}
		HeapFree(GetProcessHeap(), 0, initial);
	} else {
		file = d_wide_alloc(g_d.doc.path);
		if (!file) { d_error("保存失败: 内存不足"); return; }
	}
	if (!UiDesign_SaveFile(&g_d.doc, file)) {
		d_error("保存失败");
		HeapFree(GetProcessHeap(), 0, file);
		return;
	}
	d_set_dir(&g_d.lastDir, file);
	d_recent_add(file);
	HeapFree(GetProcessHeap(), 0, file);
	d_undo_reset();
	d_status("已保存 .cui");
}

static int d_has_cui_root(const WCHAR *root)
{
	WCHAR probe[MAX_PATH];
	lstrcpynW(probe, root, MAX_PATH);
	lstrcatW(probe, L"\\src\\ui\\ui_app.h");
	return GetFileAttributesW(probe) != INVALID_FILE_ATTRIBUTES;
}

/* 设计器在 <root>\bin\ 下运行; 也接受直接从源码根运行. */
int d_scaffold_root_dir(WCHAR *out, int cap)
{
	WCHAR exe[MAX_PATH], dir[MAX_PATH];
	int len;
	if (!GetModuleFileNameW(NULL, exe, MAX_PATH)) return 0;
	d_dir_of(exe, dir, MAX_PATH);
	len = lstrlenW(dir);
	while (len > 0 && (dir[len - 1] == L'\\' || dir[len - 1] == L'/'))
		dir[--len] = 0;
	if (d_has_cui_root(dir)) {
		lstrcpynW(out, dir, cap);
		return 1;
	}
	while (len > 0 && dir[len - 1] != L'\\' && dir[len - 1] != L'/')
		len--;
	if (len > 0) dir[--len] = 0;
	if (d_has_cui_root(dir)) {
		lstrcpynW(out, dir, cap);
		return 1;
	}
	return 0;
}

/* 工程位置即 .cui 位置: 未保存先保存, 生成到同目录 (VB 式一键生成). */
static int d_generate_app_kind(int kind)
{
	WCHAR root[MAX_PATH];
	WCHAR *file = NULL, *dir = NULL;
	char report[512], err[256], projName[256];
	const char *name;
	int i, hasWin = 0, len;
	d_after_edit();
	if (!d_validate(err, sizeof(err))) {
		d_error(err);
		return 0;
	}
	for (i = 0; i < g_d.doc.hostCount; i++)
		if (g_d.doc.hosts[i].kind == UI_DH_WINDOW &&
		    g_d.doc.hosts[i].view >= 0) hasWin = 1;
	if (!hasWin) {
		d_error("生成应用需要至少一个挂载了视图的窗口宿主");
		return 0;
	}
	if (!g_d.doc.path || !g_d.doc.path[0]) {
		d_status("工程未保存: 请先保存 .cui，应用将生成到同目录");
		d_save_file(1);
		if (!g_d.doc.path || !g_d.doc.path[0]) {
			d_error("已取消: 需保存 .cui 后才能生成应用");
			return 0;
		}
	} else if (g_d.doc.dirty) {
		d_save_file(0);
		if (g_d.doc.dirty) {
			d_error("保存失败，已取消生成");
			return 0;
		}
	}
	file = d_wide_alloc(g_d.doc.path);
	if (!file) { d_error("内存不足"); return 0; }
	len = lstrlenW(file);
	dir = (WCHAR *)HeapAlloc(GetProcessHeap(), 0,
		(len + 2) * sizeof(*dir));
	if (!dir || d_scaffold_dir_from_file(file, dir, len + 2) != 0) {
		HeapFree(GetProcessHeap(), 0, dir);
		HeapFree(GetProcessHeap(), 0, file);
		d_error("无法确定工程目录");
		return 0;
	}
	name = g_d.doc.name;
	if (d_scaffold_name_from_file(file, projName, (int)sizeof(projName)) == 0 &&
	    projName[0])
		name = projName;
	HeapFree(GetProcessHeap(), 0, file);
	if (!d_scaffold_root_dir(root, MAX_PATH)) {
		HeapFree(GetProcessHeap(), 0, dir);
		d_error("找不到 CUI_ROOT: 请在 CUI 源码树的 bin 目录下运行设计器");
		return 0;
	}
	if (d_scaffold_generate(&g_d.doc, dir, name, root,
	    kind, report, sizeof(report)) < 0) {
		d_error(report[0] ? report : "生成应用失败");
		HeapFree(GetProcessHeap(), 0, dir);
		return 0;
	}
	d_status(report);
	d_code_reload();
	HeapFree(GetProcessHeap(), 0, dir);
	return 1;
}

int d_generate_app_prepare(void)
{
	return d_generate_app_kind(D_SCAFFOLD_UI);
}

void d_generate_app(void)
{
	d_generate_app_kind(D_SCAFFOLD_UI);
}

void d_generate_app_net(void)
{
	d_generate_app_kind(D_SCAFFOLD_UI_NET);
}

void d_generate_window(void)
{
	WCHAR *dir = NULL;
	char report[256], err[256];
	d_after_edit();
	if (g_d.selWin < 0 || g_d.selWin >= g_d.doc.hostCount) {
		d_error("请先选择一个宿主");
		return;
	}
	if (!d_validate(err, sizeof(err))) {
		d_error(err);
		return;
	}
	dir = d_wstrdup(L".");
	if (!dir) { d_error("内存不足"); return; }
	if (g_d.doc.path && g_d.doc.path[0]) {
		WCHAR *file = d_wide_alloc(g_d.doc.path);
		if (!file) { HeapFree(GetProcessHeap(), 0, dir); d_error("内存不足"); return; }
		HeapFree(GetProcessHeap(), 0, dir);
		dir = (WCHAR *)HeapAlloc(GetProcessHeap(), 0,
			(lstrlenW(file) + 1) * sizeof(*dir));
		if (dir) d_dir_of(file, dir, (int)lstrlenW(file) + 1);
		HeapFree(GetProcessHeap(), 0, file);
		if (!dir) { d_error("内存不足"); return; }
	}
	if (UiDesign_GenerateHost(&g_d.doc, g_d.selWin, dir, report,
	    sizeof(report)) < 0)
		d_error("单宿主生成失败 (检查输出目录)");
	else if (err[0]) {
		char out[512];
		snprintf(out, sizeof(out), "%s · 警告: %s", report, err);
		d_status(out);
	} else {
		d_status(report);
	}
	HeapFree(GetProcessHeap(), 0, dir);
}

void d_generate_commit(void)
{
	char report[256];
	int r;
	g_d.genPreview = 0;
	r = UiDesign_GenerateAll(&g_d.doc, g_d.genDir, report, sizeof(report));
	if (r < 0) d_error("生成失败 (检查分组输出路径)");
	else d_status(report);
	if (g_d.app) UiApp_Invalidate(g_d.app);
}

void d_generate(void)
{
	WCHAR *dir = NULL;
	char report[256], err[256];
	int i, need = 0;
	d_after_edit();
	if (!d_validate(err, sizeof(err))) {
		d_error(err);
		return;
	}
	dir = d_wstrdup(L".");
	if (!dir) { d_error("内存不足"); return; }
	if (g_d.doc.path && g_d.doc.path[0]) {
		WCHAR *file = d_wide_alloc(g_d.doc.path);
		if (!file) { HeapFree(GetProcessHeap(), 0, dir); d_error("内存不足"); return; }
		HeapFree(GetProcessHeap(), 0, dir);
		dir = (WCHAR *)HeapAlloc(GetProcessHeap(), 0,
			(lstrlenW(file) + 1) * sizeof(*dir));
		if (dir) d_dir_of(file, dir, (int)lstrlenW(file) + 1);
		HeapFree(GetProcessHeap(), 0, file);
		if (!dir) { d_error("内存不足"); return; }
	}
	{
		need = g_d.doc.groupCount * 2;
		for (i = 0; i < g_d.doc.hostCount; i++)
			if (g_d.doc.hosts[i].group < 0) need += 2;
		if (g_d.genFiles) {
			UiDesign_GenFilesFree(g_d.genFiles, g_d.genFileN > 0 ? g_d.genFileN : 0);
			HeapFree(GetProcessHeap(), 0, g_d.genFiles);
			g_d.genFiles = NULL;
		}
		g_d.genFileN = 0;
		if (need > 0) {
			g_d.genFiles = (UiDesignGenFile *)HeapAlloc(GetProcessHeap(),
				HEAP_ZERO_MEMORY, (SIZE_T)need * sizeof(*g_d.genFiles));
			if (!g_d.genFiles) {
				HeapFree(GetProcessHeap(), 0, dir);
				d_error("生成预览失败: 内存不足");
				return;
			}
		}
		g_d.genFileN = UiDesign_PreviewAll(&g_d.doc, dir, g_d.genFiles, need,
			report, sizeof(report));
	}
	if (g_d.genFileN < 0) {
		if (g_d.genFiles) UiDesign_GenFilesFree(g_d.genFiles, need);
		HeapFree(GetProcessHeap(), 0, g_d.genFiles);
		g_d.genFiles = NULL;
		HeapFree(GetProcessHeap(), 0, dir);
		d_error("生成预览失败 (检查分组输出路径)");
		return;
	}
	HeapFree(GetProcessHeap(), 0, g_d.genDir);
	g_d.genDir = d_wstrdup(dir);
	HeapFree(GetProcessHeap(), 0, dir);
	if (!g_d.genDir) { d_error("生成预览失败: 内存不足"); return; }
	g_d.genPreview = 1;
	if (err[0]) {
		char out[512];
		snprintf(out, sizeof(out), "%s · 警告: %s", report, err);
		d_status(out);
	} else {
		d_status(report);
	}
	UiApp_Invalidate(g_d.app);
}

/* ── 预览 ───────────────────────────────────────────────────────────── */

void d_preview_update(void)
{
	if (!g_d.preview) {
		d_preview_shutdown();
		return;
	}
	if (g_d.selWin < 0 || g_d.selWin >= g_d.doc.hostCount) return;
	if (g_d.doc.hosts[g_d.selWin].view < 0 ||
	    g_d.doc.hosts[g_d.selWin].view >= g_d.doc.viewCount) return;
	if (!g_d.instReady || g_d.inst.host != g_d.selWin) {
		if (g_d.instReady) UiDesignInstance_Shutdown(&g_d.inst);
		if (UiDesignInstance_Init(&g_d.inst, &g_d.doc, g_d.selWin,
			&g_d.app->ui, &g_d.pm, &g_d.app->ime))
			g_d.instReady = 1;
		g_d.previewDialogTried = 0;
	}
}

