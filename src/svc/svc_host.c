/*
 * svc_host.c - SCM 宿主与无窗口事件循环 (alertable)
 */
#include "svc/svc_host.h"
#include "svc/svc_util.h"

#include <stdarg.h>
#include <string.h>

void free(void *p);
int vsnprintf(char *buf, size_t cap, const char *fmt, va_list ap);

#define SVC_HOST_QUEUE 32

typedef struct SvcHostEvent {
	DWORD type;
	DWORD a;
	DWORD b;
} SvcHostEvent;

typedef struct SvcHostState {
	const SvcHostConfig *cfg;
	SERVICE_STATUS_HANDLE status;
	SERVICE_STATUS st;
	CRITICAL_SECTION lock;
	int lockInit;
	SvcHostEvent q[SVC_HOST_QUEUE];
	int head;
	int tail;
	int count;
	HANDLE stopEv;
	HANDLE wakeEv;
	UiTimer *timer;
	volatile LONG isService;
	volatile LONG stopping;
	volatile LONG stopReason;
	DWORD checkPoint;
	int console;
	int exitCode;
	wchar_t name[128];
} SvcHostState;

static SvcHostState gHost;

/* ── 控制台输出 (仅安装/查询等一次性命令) ──────────────────────────── */

static void out_(const char *s)
{
	HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
	DWORD n = 0;
	int len = 0;
	if (!s) return;
	if (!h || h == INVALID_HANDLE_VALUE) {
		OutputDebugStringA(s);
		return;
	}
	while (s[len]) len++;
	WriteFile(h, s, (DWORD)len, &n, NULL);
}

static void outf_(const char *fmt, ...)
{
	char buf[1024];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	buf[sizeof(buf) - 1] = 0;
	out_(buf);
}

static void outw_(const wchar_t *s)
{
	char u8[1024];
	if (!s) return;
	Svc_Utf8(s, u8, (int)sizeof(u8));
	u8[sizeof(u8) - 1] = 0;
	out_(u8);
}

static int arg_eq_(const wchar_t *arg, const wchar_t *word)
{
	if (!arg || !word) return 0;
	while (*arg == L'-') arg++;
	return SvcW_CmpI(arg, word) == 0;
}

/* ── 状态上报 ──────────────────────────────────────────────────────── */

static DWORD accepted_controls_(void)
{
	return SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN |
		SERVICE_ACCEPT_SESSIONCHANGE | SERVICE_ACCEPT_POWEREVENT |
		SERVICE_ACCEPT_PRESHUTDOWN;
}

static int host_set_status_(DWORD state, DWORD exitCode, DWORD waitHint)
{
	SERVICE_STATUS st;

	if (!gHost.isService || !gHost.status) return 0;
	memset(&st, 0, sizeof(st));
	st.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
	st.dwCurrentState = state;
	st.dwWin32ExitCode = exitCode;
	st.dwWaitHint = waitHint;
	st.dwControlsAccepted = (state == SERVICE_RUNNING) ? accepted_controls_() : 0;
	st.dwCheckPoint = (state == SERVICE_RUNNING || state == SERVICE_STOPPED)
		? 0 : ++gHost.checkPoint;

	EnterCriticalSection(&gHost.lock);
	gHost.st = st;
	LeaveCriticalSection(&gHost.lock);
	return SetServiceStatus(gHost.status, &st) ? 1 : 0;
}

static void host_push_(DWORD type, DWORD a, DWORD b)
{
	int full = 0;
	if (!gHost.lockInit) return;
	EnterCriticalSection(&gHost.lock);
	if (gHost.count < SVC_HOST_QUEUE) {
		gHost.q[gHost.tail].type = type;
		gHost.q[gHost.tail].a = a;
		gHost.q[gHost.tail].b = b;
		gHost.tail = (gHost.tail + 1) % SVC_HOST_QUEUE;
		gHost.count++;
	} else {
		full = 1;
	}
	LeaveCriticalSection(&gHost.lock);
	(void)full;
	if (gHost.wakeEv) SetEvent(gHost.wakeEv);
}

static void host_drain_(void)
{
	SvcHostEvent ev[8];
	int n = 0;
	int i;

	if (!gHost.lockInit) return;
	EnterCriticalSection(&gHost.lock);
	while (gHost.count > 0 && n < 8) {
		ev[n++] = gHost.q[gHost.head];
		gHost.head = (gHost.head + 1) % SVC_HOST_QUEUE;
		gHost.count--;
	}
	LeaveCriticalSection(&gHost.lock);

	for (i = 0; i < n; i++) {
		const SvcHostConfig *cfg = gHost.cfg;
		if (ev[i].type == SERVICE_CONTROL_SESSIONCHANGE) {
			if (cfg->onSession) cfg->onSession(cfg->user, ev[i].a, ev[i].b);
		} else if (ev[i].type == SERVICE_CONTROL_POWEREVENT) {
			if (cfg->onPower) cfg->onPower(cfg->user, ev[i].a);
		}
	}
}

static DWORD WINAPI ctrl_handler_(DWORD ctrl, DWORD type, void *data, void *ctx)
{
	SvcHostState *h = (SvcHostState *)ctx;
	(void)h;

	switch (ctrl) {
	case SERVICE_CONTROL_STOP:
		InterlockedExchange(&gHost.stopReason, SERVICE_CONTROL_STOP);
		InterlockedExchange(&gHost.stopping, 1);
		host_set_status_(SERVICE_STOP_PENDING, 0, 30000);
		if (gHost.stopEv) SetEvent(gHost.stopEv);
		return NO_ERROR;
	case SERVICE_CONTROL_SHUTDOWN:
	case SERVICE_CONTROL_PRESHUTDOWN:
		InterlockedExchange(&gHost.stopReason, SERVICE_CONTROL_SHUTDOWN);
		InterlockedExchange(&gHost.stopping, 1);
		host_set_status_(SERVICE_STOP_PENDING, 0, 30000);
		if (gHost.stopEv) SetEvent(gHost.stopEv);
		return NO_ERROR;
	case SERVICE_CONTROL_INTERROGATE:
		if (gHost.status) SetServiceStatus(gHost.status, &gHost.st);
		return NO_ERROR;
	case SERVICE_CONTROL_SESSIONCHANGE:
		if (data) {
			WTSSESSION_NOTIFICATION *n = (WTSSESSION_NOTIFICATION *)data;
			host_push_(SERVICE_CONTROL_SESSIONCHANGE, type, n->dwSessionId);
		}
		return NO_ERROR;
	case SERVICE_CONTROL_POWEREVENT:
		host_push_(SERVICE_CONTROL_POWEREVENT, type, 0);
		return NO_ERROR;
	default:
		return ERROR_CALL_NOT_IMPLEMENTED;
	}
}

/* ── 日志 ──────────────────────────────────────────────────────────── */

static void host_init_log_(int consoleMode)
{
	const SvcHostConfig *cfg = gHost.cfg;
	SvcLogConfig lc;

	if (SvcLog_Ready()) return;
	memset(&lc, 0, sizeof(lc));
	lc.serviceName = cfg->serviceName;
	if (cfg->logDir >= SVC_LOG_DIR_EXE && cfg->logDir <= SVC_LOG_DIR_CUSTOM)
		lc.dir = (SvcLogDir)cfg->logDir;
	else
		lc.dir = consoleMode ? SVC_LOG_DIR_EXE : SVC_LOG_DIR_PROGRAMDATA;
	lc.level = cfg->logLevel > 0 ? cfg->logLevel : SVC_LOG_INFO;
	lc.maxBytes = cfg->maxLogBytes;
	lc.maxFiles = cfg->maxLogFiles;
	lc.console = (consoleMode || cfg->console > 0) ? 1 : 0;
	lc.debugOutput = consoleMode ? 1 : 0;
	lc.fallbackToExe = 1;
	SvcLog_Init(&lc);
}

/* ── 主循环 ────────────────────────────────────────────────────────── */

static int host_loop_(void)
{
	const SvcHostConfig *cfg = gHost.cfg;
	uint64_t lastTick = Svc_NowMs();

	for (;;) {
		HANDLE hs[3];
		DWORD n = 0;
		DWORD waitMs = INFINITE;
		DWORD r;
		int next;

		if (InterlockedCompareExchange(&gHost.stopping, 0, 0) != 0)
			break;

		next = UiTimer_Dispatch(gHost.timer);
		if (next >= 0) waitMs = (DWORD)next;
		if (cfg->tickMs > 0 && (waitMs == INFINITE || waitMs > (DWORD)cfg->tickMs))
			waitMs = (DWORD)cfg->tickMs;

		hs[n++] = gHost.stopEv;
		hs[n++] = gHost.wakeEv;
		{
			HANDLE th = UiTimer_WaitHandle(gHost.timer);
			if (th) hs[n++] = th;
		}
		r = WaitForMultipleObjectsEx(n, hs, FALSE, waitMs, TRUE);

		if (InterlockedCompareExchange(&gHost.stopping, 0, 0) != 0)
			break;
		if (r == WAIT_OBJECT_0 + 1) ResetEvent(gHost.wakeEv);
		else if (r == WAIT_FAILED) Sleep(50);

		host_drain_();
		UiTimer_Dispatch(gHost.timer);

		if (cfg->onTick && cfg->tickMs > 0) {
			uint64_t now = Svc_NowMs();
			if (now - lastTick >= (uint64_t)cfg->tickMs) {
				lastTick = now;
				cfg->onTick(cfg->user, now);
			}
		}
	}
	return 0;
}

static int host_runtime_init_(int consoleMode)
{
	gHost.console = consoleMode;
	gHost.stopEv = CreateEventW(NULL, TRUE, FALSE, NULL);
	gHost.wakeEv = CreateEventW(NULL, FALSE, FALSE, NULL);
	if (!gHost.stopEv || !gHost.wakeEv) return 0;
	gHost.timer = UiTimer_Create();
	if (!gHost.timer) return 0;
	host_init_log_(consoleMode);
	return 1;
}

static void host_runtime_free_(void)
{
	if (gHost.timer) {
		UiTimer_Destroy(gHost.timer);
		gHost.timer = NULL;
	}
	if (gHost.wakeEv) CloseHandle(gHost.wakeEv);
	if (gHost.stopEv) CloseHandle(gHost.stopEv);
	gHost.wakeEv = NULL;
	gHost.stopEv = NULL;
}

static int host_run_body_(int consoleMode)
{
	const SvcHostConfig *cfg = gHost.cfg;
	DWORD reason;
	int rc = 0;

	if (!host_runtime_init_(consoleMode)) {
		SvcLog_Write(SVC_LOG_ERROR, "host", "runtime init failed (%lu)",
			(unsigned long)GetLastError());
		host_runtime_free_();
		SvcLog_Shutdown();
		return 3;
	}

	SvcLog_Write(SVC_LOG_INFO, "host", "%s starting (%s)",
		gHost.isService ? "service" : "console",
		gHost.isService ? "SCM" : "console");

	if (cfg->onStart) {
		rc = cfg->onStart(cfg->user);
		if (rc != 0) {
			SvcLog_Write(SVC_LOG_ERROR, "host", "onStart failed: %d", rc);
			goto done;
		}
	}
	host_set_status_(SERVICE_RUNNING, 0, 0);
	host_loop_();
	rc = 0;

done:
	reason = (DWORD)InterlockedCompareExchange(&gHost.stopReason, 0, 0);
	if (reason == 0) reason = SERVICE_CONTROL_STOP;
	host_set_status_(SERVICE_STOP_PENDING, 0, 30000);
	SvcLog_Write(SVC_LOG_INFO, "host", "stopping, reason=%lu",
		(unsigned long)reason);
	if (cfg->onStop) cfg->onStop(cfg->user, reason);
	host_runtime_free_();
	SvcLog_Shutdown();
	host_set_status_(SERVICE_STOPPED, (DWORD)rc, 0);
	return rc;
}

static void WINAPI service_main_(DWORD argc, LPWSTR *argv)
{
	(void)argc;
	(void)argv;
	/* Mark service mode before reporting any status: host_set_status_()
	 * ignores calls while isService is 0, which left the service stuck in
	 * START_PENDING. */
	InterlockedExchange(&gHost.isService, 1);
	gHost.status = RegisterServiceCtrlHandlerExW(gHost.name, ctrl_handler_, &gHost);
	if (!gHost.status) return;
	host_set_status_(SERVICE_START_PENDING, 0, 30000);
	gHost.exitCode = host_run_body_(0);
}

/* ── 控制台模式 ────────────────────────────────────────────────────── */

static BOOL WINAPI console_ctrl_(DWORD type)
{
	switch (type) {
	case CTRL_C_EVENT:
	case CTRL_BREAK_EVENT:
	case CTRL_CLOSE_EVENT:
	case CTRL_LOGOFF_EVENT:
	case CTRL_SHUTDOWN_EVENT:
		InterlockedExchange(&gHost.stopReason, SERVICE_CONTROL_STOP);
		InterlockedExchange(&gHost.stopping, 1);
		if (gHost.stopEv) SetEvent(gHost.stopEv);
		return TRUE;
	default:
		return FALSE;
	}
}

static int host_console_(void)
{
	int alloc = 0;
	int rc;

	if (!GetConsoleWindow() && AllocConsole()) alloc = 1;
	SetConsoleCtrlHandler(console_ctrl_, TRUE);
	SvcLog_EnableConsole(1);
	rc = host_run_body_(1);
	SetConsoleCtrlHandler(console_ctrl_, FALSE);
	if (alloc) FreeConsole();
	return rc;
}

/* ── 安装/卸载/查询 ────────────────────────────────────────────────── */

static int quoted_path_(wchar_t *out, int cap)
{
	wchar_t mod[1024];
	DWORD n;
	int quote = 0;
	const wchar_t *p;

	n = GetModuleFileNameW(NULL, mod, (DWORD)(sizeof(mod) / sizeof(mod[0])));
	if (n == 0 || n >= (DWORD)(sizeof(mod) / sizeof(mod[0]))) return 0;
	for (p = mod; *p; p++) {
		if (*p == L' ') { quote = 1; break; }
	}
	out[0] = 0;
	if (quote) SvcW_Copy(out, cap, L"\"");
	SvcW_Cat(out, cap, mod);
	if (quote) SvcW_Cat(out, cap, L"\"");
	return SvcW_Len(out) > 0;
}

int SvcHost_Install(const SvcHostConfig *cfg)
{
	SC_HANDLE scm;
	SC_HANDLE svc;
	wchar_t path[1200];
	DWORD startType;
	DWORD err;
	int rc = 0;

	if (!cfg || !cfg->serviceName || !cfg->serviceName[0]) return 2;
	if (!quoted_path_(path, (int)(sizeof(path) / sizeof(path[0])))) {
		out_("[svc] cannot resolve image path\n");
		return 2;
	}
	startType = cfg->startType ? cfg->startType : SERVICE_AUTO_START;

	scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CREATE_SERVICE);
	if (!scm) {
		outf_("[svc] OpenSCManager failed: %lu (need admin?)\n",
			(unsigned long)GetLastError());
		return 3;
	}
	svc = CreateServiceW(scm, cfg->serviceName,
		(cfg->displayName && cfg->displayName[0])
			? cfg->displayName : cfg->serviceName,
		SERVICE_ALL_ACCESS, SERVICE_WIN32_OWN_PROCESS, startType,
		SERVICE_ERROR_NORMAL, path, NULL, NULL, cfg->dependencies,
		NULL, NULL);
	if (!svc) {
		err = GetLastError();
		if (err == ERROR_SERVICE_EXISTS) {
			out_("[svc] service already exists\n");
			rc = 1;
		} else {
			outf_("[svc] CreateService failed: %lu\n", (unsigned long)err);
			rc = 4;
		}
		CloseServiceHandle(scm);
		return rc;
	}

	if (cfg->description && cfg->description[0]) {
		SERVICE_DESCRIPTIONW desc;
		memset(&desc, 0, sizeof(desc));
		desc.lpDescription = (LPWSTR)cfg->description;
		ChangeServiceConfig2W(svc, SERVICE_CONFIG_DESCRIPTION, &desc);
	}
	{
		SERVICE_FAILURE_ACTIONSW fa;
		SC_ACTION acts[3];
		memset(&fa, 0, sizeof(fa));
		memset(acts, 0, sizeof(acts));
		acts[0].Type = SC_ACTION_RESTART;
		acts[0].Delay = 60000;
		acts[1].Type = SC_ACTION_RESTART;
		acts[1].Delay = 120000;
		acts[2].Type = SC_ACTION_NONE;
		fa.dwResetPeriod = 86400;
		fa.cActions = 3;
		fa.lpsaActions = acts;
		ChangeServiceConfig2W(svc, SERVICE_CONFIG_FAILURE_ACTIONS, &fa);
	}
	{
		/* 允许服务访问用户桌面与各会话资源 (启动带 UI 的子进程需要) */
		SERVICE_SID_INFO si;
		memset(&si, 0, sizeof(si));
		si.dwServiceSidType = SERVICE_SID_TYPE_UNRESTRICTED;
		ChangeServiceConfig2W(svc, SERVICE_CONFIG_SERVICE_SID_INFO, &si);
	}

	CloseServiceHandle(svc);
	CloseServiceHandle(scm);
	out_("[svc] installed: ");
	outw_(cfg->serviceName);
	out_("\n");
	return 0;
}

int SvcHost_Installed(const SvcHostConfig *cfg)
{
	SC_HANDLE scm;
	SC_HANDLE svc;
	int found = 0;

	if (!cfg || !cfg->serviceName) return 0;
	scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
	if (!scm) return 0;
	svc = OpenServiceW(scm, cfg->serviceName, SERVICE_QUERY_STATUS);
	if (svc) {
		found = 1;
		CloseServiceHandle(svc);
	}
	CloseServiceHandle(scm);
	return found;
}

int SvcHost_Uninstall(const SvcHostConfig *cfg)
{
	SC_HANDLE scm;
	SC_HANDLE svc;
	SERVICE_STATUS st;
	int i;

	if (!cfg || !cfg->serviceName) return 2;
	scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
	if (!scm) {
		outf_("[svc] OpenSCManager failed: %lu (need admin?)\n",
			(unsigned long)GetLastError());
		return 3;
	}
	svc = OpenServiceW(scm, cfg->serviceName,
		SERVICE_STOP | DELETE | SERVICE_QUERY_STATUS);
	if (!svc) {
		DWORD err = GetLastError();
		CloseServiceHandle(scm);
		if (err == ERROR_SERVICE_DOES_NOT_EXIST) {
			out_("[svc] service not installed\n");
			return 0;
		}
		outf_("[svc] OpenService failed: %lu\n", (unsigned long)err);
		return 4;
	}

	memset(&st, 0, sizeof(st));
	if (ControlService(svc, SERVICE_CONTROL_STOP, &st)) {
		for (i = 0; i < 50; i++) {
			Sleep(100);
			if (!QueryServiceStatus(svc, &st)) break;
			if (st.dwCurrentState == SERVICE_STOPPED) break;
		}
	}
	if (DeleteService(svc)) {
		out_("[svc] uninstalled: ");
		outw_(cfg->serviceName);
		out_("\n");
	} else {
		outf_("[svc] DeleteService failed: %lu\n",
			(unsigned long)GetLastError());
	}

	CloseServiceHandle(svc);
	CloseServiceHandle(scm);
	return 0;
}

static const char *state_name_(DWORD state)
{
	switch (state) {
	case SERVICE_STOPPED: return "STOPPED";
	case SERVICE_START_PENDING: return "START_PENDING";
	case SERVICE_STOP_PENDING: return "STOP_PENDING";
	case SERVICE_RUNNING: return "RUNNING";
	case SERVICE_CONTINUE_PENDING: return "CONTINUE_PENDING";
	case SERVICE_PAUSE_PENDING: return "PAUSE_PENDING";
	case SERVICE_PAUSED: return "PAUSED";
	default: return "UNKNOWN";
	}
}

int SvcHost_Query(const SvcHostConfig *cfg)
{
	SC_HANDLE scm;
	SC_HANDLE svc;
	SERVICE_STATUS st;

	if (!cfg || !cfg->serviceName) return 2;
	scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
	if (!scm) {
		outf_("[svc] OpenSCManager failed: %lu\n", (unsigned long)GetLastError());
		return 3;
	}
	svc = OpenServiceW(scm, cfg->serviceName, SERVICE_QUERY_STATUS);
	if (!svc) {
		DWORD err = GetLastError();
		CloseServiceHandle(scm);
		if (err == ERROR_SERVICE_DOES_NOT_EXIST) {
			out_("[svc] service not installed\n");
			return 1;
		}
		outf_("[svc] OpenService failed: %lu\n", (unsigned long)err);
		return 4;
	}
	memset(&st, 0, sizeof(st));
	if (QueryServiceStatus(svc, &st)) {
		out_("[svc] ");
		outw_(cfg->serviceName);
		outf_(": %s\n", state_name_(st.dwCurrentState));
	} else {
		out_("[svc] QueryServiceStatus failed\n");
	}
	CloseServiceHandle(svc);
	CloseServiceHandle(scm);
	return 0;
}

/* ── 入口 ──────────────────────────────────────────────────────────── */

static void host_state_init_(const SvcHostConfig *cfg)
{
	memset(&gHost, 0, sizeof(gHost));
	gHost.cfg = cfg;
	InitializeCriticalSection(&gHost.lock);
	gHost.lockInit = 1;
	gHost.console = -1;
	SvcW_Copy(gHost.name, (int)(sizeof(gHost.name) / sizeof(gHost.name[0])),
		cfg->serviceName);
}

static int host_service_(void)
{
	SERVICE_TABLE_ENTRYW table[2];

	memset(table, 0, sizeof(table));
	table[0].lpServiceName = gHost.name;
	table[0].lpServiceProc = service_main_;
	if (!StartServiceCtrlDispatcherW(table)) {
		DWORD err = GetLastError();
		if (err == ERROR_FAILED_SERVICE_CONTROLLER_CONNECT)
			return host_console_();
		outf_("[svc] StartServiceCtrlDispatcher failed: %lu\n",
			(unsigned long)err);
		return (int)err;
	}
	return gHost.exitCode;
}

int SvcHost_Main(int argc, wchar_t **argv, const SvcHostConfig *cfg)
{
	const wchar_t *cmd = NULL;

	if (!cfg || !cfg->serviceName || !cfg->serviceName[0]) return 2;
	host_state_init_(cfg);

	if (argc > 1 && argv && argv[1] && argv[1][0]) cmd = argv[1];

	if (cmd) {
		if (arg_eq_(cmd, L"install")) return SvcHost_Install(cfg);
		if (arg_eq_(cmd, L"uninstall") || arg_eq_(cmd, L"remove"))
			return SvcHost_Uninstall(cfg);
		if (arg_eq_(cmd, L"query") || arg_eq_(cmd, L"status"))
			return SvcHost_Query(cfg);
		if (arg_eq_(cmd, L"console") || arg_eq_(cmd, L"debug") ||
			arg_eq_(cmd, L"run"))
			return host_console_();
	}
	return host_service_();
}

/* ── 运行期 API ────────────────────────────────────────────────────── */

int SvcHost_IsService(void)
{
	return gHost.isService != 0;
}

HANDLE SvcHost_StopEvent(void)
{
	return gHost.stopEv;
}

void SvcHost_Wake(void)
{
	if (gHost.wakeEv) SetEvent(gHost.wakeEv);
}

UiTimer *SvcHost_Timer(void)
{
	return gHost.timer;
}

int SvcHost_SetStatus(DWORD state, DWORD exitCode, DWORD waitHint)
{
	return host_set_status_(state, exitCode, waitHint);
}

const wchar_t *SvcHost_ServiceName(void)
{
	return gHost.name;
}
