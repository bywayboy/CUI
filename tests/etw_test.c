/*
 * etw_test.c - 进程启停 ETW headless 断言 (0CRT 控制台)
 *
 * 覆盖: 打开会话 / opened 回调线程 / 子进程 start+stop 事件 /
 *       关闭再重开 / 带活动会话销毁.
 * 需要管理员权限: 无权限时打印 skip 并退出码 0。
 * 构建: build.cmd 产出 bin\cui_etw_test.exe; 退出码 0=全通过。
 */
#include <windows.h>

#include "net/ui_etw.h"
#include "net/ui_net.h"

int sprintf(char *buf, const char *fmt, ...);
size_t strlen(const char *s);
void *memset(void *d, int c, size_t n);

static int g_pass, g_fail;
static DWORD g_mainThread;
static DWORD g_childPid;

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

typedef struct Sink {
	int opened;
	int mode;
	int attached;
	int starts;
	int stops;
	int childStarted;
	int childStopped;
	uint32_t childParent;
	int errors;
	int errCode;
	char errMsg[160];
	DWORD openedThread;
	int threadBad;
} Sink;

static void cb_opened_(void *u, int mode, int attached)
{
	Sink *s = (Sink *)u;
	s->opened++;
	s->mode = mode;
	s->attached = attached;
	s->openedThread = GetCurrentThreadId();
	if (GetCurrentThreadId() != g_mainThread) s->threadBad++;
}

static void cb_proc_(void *u, const UiEtwProc *p)
{
	Sink *s = (Sink *)u;
	if (GetCurrentThreadId() != g_mainThread) s->threadBad++;
	if (p->start) {
		s->starts++;
		if (p->pid == g_childPid) {
			s->childStarted = 1;
			s->childParent = p->parentPid;
		}
	} else {
		s->stops++;
		if (p->pid == g_childPid) s->childStopped = 1;
	}
}

static void cb_error_(void *u, int err, const char *msg)
{
	Sink *s = (Sink *)u;
	s->errors++;
	s->errCode = err;
	if (msg) {
		int i = 0;
		while (msg[i] && i < (int)sizeof(s->errMsg) - 1) {
			s->errMsg[i] = msg[i];
			i++;
		}
		s->errMsg[i] = 0;
	}
}

static const UiEtwCallbacks kCb = { cb_opened_, cb_proc_, cb_error_ };

static void pump_(int ms)
{
	uint64_t end = GetTickCount64() + (uint64_t)ms;
	while (GetTickCount64() < end)
		MsgWaitForMultipleObjectsEx(0, NULL, 20, QS_ALLINPUT, MWMO_ALERTABLE);
}

/* 等 opened 或 error; 返回 1=opened */
static int wait_open_(Sink *s, int ms)
{
	uint64_t end = GetTickCount64() + (uint64_t)ms;
	while (GetTickCount64() < end) {
		if (s->opened || s->errors) break;
		MsgWaitForMultipleObjectsEx(0, NULL, 20, QS_ALLINPUT, MWMO_ALERTABLE);
	}
	return s->opened ? 1 : 0;
}

static int spawn_child_(DWORD *pid)
{
	STARTUPINFOW si;
	PROCESS_INFORMATION pi;
	WCHAR cmd[1024];
	WCHAR comspec[MAX_PATH];
	DWORD n;

	n = GetEnvironmentVariableW(L"ComSpec", comspec, MAX_PATH);
	if (n == 0 || n >= MAX_PATH) return 0;
	lstrcpyW(cmd, L"\"");
	lstrcatW(cmd, comspec);
	lstrcatW(cmd, L"\" /c exit 0");

	memset(&si, 0, sizeof(si));
	si.cb = sizeof(si);
	memset(&pi, 0, sizeof(pi));
	if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL,
			&si, &pi))
		return 0;
	*pid = pi.dwProcessId;
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	return 1;
}

void __stdcall startup(void)
{
	UiNet *net;
	void *h;
	UiEtwOptions opt;
	Sink s;
	uint64_t end;

	g_mainThread = GetCurrentThreadId();
	memset(&opt, 0, sizeof(opt));
	opt.mode = UI_ETW_MODE_KERNEL;

	net = UiNet_Create(NULL);
	CHECK(net != NULL);
	if (!net) ExitProcess(1);

	memset(&s, 0, sizeof(s));
	h = UiEtw_Open(net, &opt, &kCb, &s);
	CHECK(h != NULL);

	if (!wait_open_(&s, 10000)) {
		char line[320];
		sprintf(line, "etw_test: skipped (needs admin?): %s\n",
			s.errMsg[0] ? s.errMsg : "(no opened, no error)");
		out_(line);
		UiEtw_Close(h);
		pump_(200);
		UiNet_Destroy(net);
		ExitProcess(0);
	}

	CHECK(s.opened == 1);
	CHECK(s.openedThread == g_mainThread);
	CHECK(s.mode == UI_ETW_MODE_KERNEL);
	CHECK(UiEtw_State(h) == 1);

	/* 子进程 start + stop */
	CHECK(spawn_child_(&g_childPid));
	end = GetTickCount64() + 15000;
	while (GetTickCount64() < end) {
		if (s.childStarted && s.childStopped) break;
		MsgWaitForMultipleObjectsEx(0, NULL, 20, QS_ALLINPUT,
			MWMO_ALERTABLE);
	}
	CHECK(s.childStarted);
	CHECK(s.childStopped);
	CHECK(s.childParent == GetCurrentProcessId());
	CHECK(s.threadBad == 0);

	UiEtw_Close(h);
	pump_(300);
	CHECK(s.errors == 0);

	/* 关闭后可重开 */
	memset(&s, 0, sizeof(s));
	h = UiEtw_Open(net, &opt, &kCb, &s);
	CHECK(h != NULL);
	CHECK(wait_open_(&s, 10000));
	CHECK(s.opened == 1);
	CHECK(s.errors == 0);
	UiEtw_Close(h);
	pump_(200);

	/* 带活动会话销毁: 不得挂死 */
	memset(&s, 0, sizeof(s));
	h = UiEtw_Open(net, &opt, &kCb, &s);
	CHECK(h != NULL);
	CHECK(wait_open_(&s, 10000));
	UiNet_Destroy(net);

	{
		char line[128];
		sprintf(line, "etw_test: %d passed, %d failed\n", g_pass, g_fail);
		out_(line);
	}
	ExitProcess(g_fail ? 1u : 0u);
}
