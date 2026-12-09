/*
 * filetail.c - cui_filetail: 文件监控演示 (控制台, 0CRT)
 *
 *   cui_filetail <path>    跟随指定文件 (Ctrl+C 退出)
 *   cui_filetail --demo    自造日志: 定时追加, 每 10 行改名重建 (演示透明换文件)
 *
 * 演示 UiFile 的能力: 从文件头打开 + 监控 (watch), 增量 DATA 实时打印,
 * CHANGED 事件打印 APPEND/TRUNCATED/REPLACED/GONE 标记。
 */
#include <windows.h>
#include <stdint.h>

#include "net/ui_file.h"
#include "net/ui_net.h"

void *malloc(size_t n);
void free(void *p);
int sprintf(char *buf, const char *fmt, ...);
size_t strlen(const char *s);

static volatile LONG g_stop;
static volatile LONG g_fatal;
static unsigned long g_dataBytes;
static int g_dataEvents;
static int g_changes;
static int g_replaces;

static void out_(const char *s)
{
	DWORD n = 0;
	WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)strlen(s), &n, NULL);
}

/* 0CRT 没有 strcat, 自己拼 (仅演示用) */
static void strcat_(char *dst, int cap, const char *src)
{
	int n = (int)strlen(dst);
	while (*src && n + 1 < cap) dst[n++] = *src++;
	dst[n] = '\0';
}

static void flag_name_(int f, char *buf, int cap)
{
	buf[0] = '\0';
	if (f & UI_FILE_F_APPEND)    strcat_(buf, cap, "APPEND ");
	if (f & UI_FILE_F_TRUNCATED) strcat_(buf, cap, "TRUNCATED ");
	if (f & UI_FILE_F_REPLACED)  strcat_(buf, cap, "REPLACED ");
	if (f & UI_FILE_F_GONE)      strcat_(buf, cap, "GONE ");
	if (f & UI_FILE_F_RESYNC)    strcat_(buf, cap, "RESYNC ");
	if (!buf[0]) strcat_(buf, cap, "- ");
}

static void cb_open_(void *user, uint64_t size)
{
	char b_[128];
	(void)user;
	sprintf(b_, "[opened] size=%lu\n", (unsigned long)size);
	out_(b_);
}

static void cb_data_(void *user, const void *buf, int len, uint64_t off)
{
	char b_[160];
	(void)user;
	if (len <= 0) {
		sprintf(b_, "[eof] at %lu\n", (unsigned long)off);
		out_(b_);
		return;
	}
	g_dataBytes += (unsigned long)len;
	g_dataEvents++;
	sprintf(b_, "[data] +%dB @%lu\n", len, (unsigned long)off);
	out_(b_);
	{
		DWORD n = 0;
		WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), buf, (DWORD)len, &n, NULL);
	}
}

static void cb_changed_(void *user, int flags, uint64_t size)
{
	char f[96];
	char b_[256];
	(void)user;
	g_changes++;
	if (flags & UI_FILE_F_REPLACED) g_replaces++;
	flag_name_(flags, f, sizeof(f));
	sprintf(b_, "[changed] %ssize=%lu\n", f, (unsigned long)size);
	out_(b_);
}

static void cb_error_(void *user, int err, const char *msg)
{
	char b_[320];
	(void)user;
	sprintf(b_, "[error] %d %s\n", err, msg ? msg : "");
	out_(b_);
	g_fatal = 1;
	g_stop = 1;
}

/* ── demo 写入器 ────────────────────────────────────────────────────── */

typedef struct DemoCtx {
	WCHAR path[MAX_PATH];
	WCHAR old[MAX_PATH];
} DemoCtx;

static DWORD WINAPI demo_writer_(LPVOID param)
{
	DemoCtx *c = (DemoCtx *)param;
	int i;

	for (i = 1; i <= 30 && !g_stop; i++) {
		HANDLE h;
		char line[128];
		DWORD n = 0;

		h = CreateFileW(c->path, FILE_APPEND_DATA,
			FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
			NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
		if (h != INVALID_HANDLE_VALUE) {
			sprintf(line, "line %03d tick=%lu\r\n", i,
				(unsigned long)GetTickCount());
			WriteFile(h, line, (DWORD)strlen(line), &n, NULL);
			CloseHandle(h);
		}
		if (i % 10 == 0) {   /* 改名重建: 触发 REPLACED */
			MoveFileExW(c->path, c->old,
				MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
		}
		Sleep(300);
	}
	InterlockedExchange(&g_stop, 1);
	return 0;
}

static BOOL WINAPI on_ctrl_(DWORD type)
{
	(void)type;
	InterlockedExchange(&g_stop, 1);
	return TRUE;
}

static void pump_(int ms)
{
	uint64_t end = GetTickCount64() + (uint64_t)ms;
	while (GetTickCount64() < end)
		MsgWaitForMultipleObjectsEx(0, NULL, 50, QS_ALLINPUT, MWMO_ALERTABLE);
}

static int utf8_from_wide_(const WCHAR *w, char *out, int cap)
{
	int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL);
	return n > 0 ? 1 : 0;
}

void __stdcall startup(void)
{
	LPWSTR *argv;
	int argc = 0;
	int demo = 0;
	char path[1024];
	DemoCtx ctx;
	HANDLE writer = NULL;
	UiNet *net;
	void *file;
	UiFileOptions opt;
	UiFileCallbacks cb;
	char line[256];

	argv = CommandLineToArgvW(GetCommandLineW(), &argc);
	if (!argv || argc < 2) {
		demo = 1;
	} else if (lstrcmpiW(argv[1], L"--demo") == 0) {
		demo = 1;
	} else if (!utf8_from_wide_(argv[1], path, sizeof(path))) {
		out_("bad path\n");
		ExitProcess(2);
	}
	if (argv) LocalFree((HLOCAL)argv);

	if (demo) {
		WCHAR tmp[MAX_PATH];
		DWORD n = GetTempPathW(MAX_PATH, tmp);
		if (n == 0 || n + 32 >= MAX_PATH) {
			out_("GetTempPath failed\n");
			ExitProcess(2);
		}
		lstrcpyW(ctx.path, tmp);
		lstrcatW(ctx.path, L"cui_filetail_demo.log");
		lstrcpyW(ctx.old, ctx.path);
		lstrcatW(ctx.old, L".1");
		DeleteFileW(ctx.path);
		DeleteFileW(ctx.old);
		{
			HANDLE h0 = CreateFileW(ctx.path, GENERIC_WRITE,
				FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
				NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
			if (h0 != INVALID_HANDLE_VALUE) CloseHandle(h0);
		}
		if (!utf8_from_wide_(ctx.path, path, sizeof(path))) {
			out_("temp path too long\n");
			ExitProcess(2);
		}
	}

	SetConsoleCtrlHandler(on_ctrl_, TRUE);
	net = UiNet_Create(NULL);
	if (!net) {
		out_("UiNet_Create failed\n");
		ExitProcess(2);
	}

	memset(&opt, 0, sizeof(opt));
	opt.watch = 1;
	opt.lifecycle = 1;
	memset(&cb, 0, sizeof(cb));
	cb.opened = cb_open_;
	cb.data = cb_data_;
	cb.changed = cb_changed_;
	cb.error = cb_error_;
	file = UiFile_Open(net, path, &opt, &cb, NULL);
	if (!file) {
		out_("UiFile_Open failed\n");
		UiNet_Destroy(net);
		ExitProcess(2);
	}

	if (demo) {
		sprintf(line, "[demo] watching %s\n", path);
		out_(line);
		writer = CreateThread(NULL, 0, demo_writer_, &ctx, 0, NULL);
	} else {
		sprintf(line, "[tail] watching %s (Ctrl+C to stop)\n", path);
		out_(line);
	}

	while (!g_stop)
		MsgWaitForMultipleObjectsEx(0, NULL, 100, QS_ALLINPUT, MWMO_ALERTABLE);

	if (writer) {
		WaitForSingleObject(writer, 3000);
		CloseHandle(writer);
		pump_(800);             /* 把尾巴读完 */
	}
	UiFile_Close(file);
	UiNet_Destroy(net);

	sprintf(line, "\n[summary] data=%luB events=%d changed=%d replaced=%d\n",
		g_dataBytes, g_dataEvents, g_changes, g_replaces);
	out_(line);
	ExitProcess(g_fatal ? 1u : 0u);
}
