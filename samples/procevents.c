/*
 * procevents.c - cui_procevents: 进程启停事件演示 (控制台, 0CRT)
 *
 * 打印全系统的进程启动/退出: [start] / [stop] pid (启动事件附带进程名)。
 * 需要管理员权限 (NT Kernel Logger)。Ctrl+C 退出。
 *
 * 演示 UiEtw 的能力: ETW 会话 (KLogger) 接入 IOCP, 回调在 GUI 线程;
 * 若 NT Kernel Logger 已被其他工具占用, 只消费不停止 (attached)。
 */
#include <windows.h>
#include <stdint.h>

#include "net/ui_etw.h"
#include "net/ui_net.h"

void *malloc(size_t n);
void free(void *p);
int sprintf(char *buf, const char *fmt, ...);
size_t strlen(const char *s);
void *memset(void *d, int c, size_t n);

static volatile LONG g_stop;
static volatile LONG g_fatal;
static unsigned long g_starts, g_stops;

static void out_(const char *s)
{
	DWORD n = 0;
	WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)strlen(s), &n, NULL);
}

static void proc_name_(uint32_t pid, char *out, int cap)
{
	WCHAR w[MAX_PATH];
	DWORD n = MAX_PATH;
	HANDLE p;
	WCHAR *base, *q;

	out[0] = '\0';
	p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
	if (!p) return;
	if (QueryFullProcessImageNameW(p, 0, w, &n)) {
		base = w;
		for (q = w; *q; q++)
			if (*q == L'\\') base = q + 1;
		WideCharToMultiByte(CP_UTF8, 0, base, -1, out, cap, NULL, NULL);
	}
	CloseHandle(p);
}

static void cb_opened_(void *user, int mode, int attached)
{
	char b_[160];
	(void)user;
	sprintf(b_, "[opened] mode=%d %s\n", mode,
		attached ? "(attached to existing NT Kernel Logger)"
		         : "(own NT Kernel Logger)");
	out_(b_);
}

static void cb_proc_(void *user, const UiEtwProc *p)
{
	char name[260];
	char b_[384];
	(void)user;
	if (p->start) {
		g_starts++;
		proc_name_(p->pid, name, sizeof(name));
		sprintf(b_, "[start] pid=%lu ppid=%lu %s\n",
			(unsigned long)p->pid, (unsigned long)p->parentPid, name);
	} else {
		g_stops++;
		sprintf(b_, "[stop ] pid=%lu\n", (unsigned long)p->pid);
	}
	out_(b_);
}

static void cb_error_(void *user, int err, const char *msg)
{
	char b_[320];
	(void)user;
	sprintf(b_, "[error] %d %s\n", err, msg ? msg : "");
	out_(b_);
	InterlockedExchange(&g_fatal, 1);
	InterlockedExchange(&g_stop, 1);
}

static BOOL WINAPI on_ctrl_(DWORD type)
{
	(void)type;
	InterlockedExchange(&g_stop, 1);
	return TRUE;
}

void __stdcall startup(void)
{
	UiNet *net;
	void *etw;
	UiEtwOptions opt;
	UiEtwCallbacks cb;
	char line[160];

	SetConsoleCtrlHandler(on_ctrl_, TRUE);
	net = UiNet_Create(NULL);
	if (!net) {
		out_("UiNet_Create failed\n");
		ExitProcess(2);
	}

	memset(&opt, 0, sizeof(opt));
	opt.mode = UI_ETW_MODE_KERNEL;
	memset(&cb, 0, sizeof(cb));
	cb.opened = cb_opened_;
	cb.proc = cb_proc_;
	cb.error = cb_error_;

	etw = UiEtw_Open(net, &opt, &cb, NULL);
	if (!etw) {
		out_("UiEtw_Open failed\n");
		UiNet_Destroy(net);
		ExitProcess(2);
	}
	out_("watching process start/stop (Ctrl+C to stop)\n");

	while (!InterlockedCompareExchange(&g_stop, 1, 1))
		MsgWaitForMultipleObjectsEx(0, NULL, 100, QS_ALLINPUT,
			MWMO_ALERTABLE);

	UiEtw_Close(etw);
	UiNet_Destroy(net);

	sprintf(line, "\n[summary] starts=%lu stops=%lu\n", g_starts, g_stops);
	out_(line);
	ExitProcess(g_fatal ? 1u : 0u);
}
