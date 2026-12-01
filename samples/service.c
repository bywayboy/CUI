/*
 * service.c - CUI Windows 服务样例
 *
 *   cui_service.exe install     安装为自启动服务 (需管理员)
 *   cui_service.exe uninstall   停止并删除服务
 *   cui_service.exe query       查询状态
 *   cui_service.exe console     前台运行 (调试)
 *   cui_service.exe             由 SCM 启动 (无参数, 或双击自动转前台)
 *
 * 服务主体: 日志 -> WebSocket 回显服务器(127.0.0.1:8899) -> 心跳定时器
 * -> 可选的工作进程池 (在登录用户桌面启动 UI 进程)。
 *
 * 环境变量:
 *   CUI_SVC_PORT   监听端口 (默认 8899)
 *   CUI_SVC_CHILD  工作进程完整路径; 设置后在活动用户会话中托管:
 *                  创建后崩溃自动重启 (Job 对象保证服务退出时连带终止)
 */
#include <windows.h>
#include <stdint.h>
#include <string.h>

#include "svc/svc_host.h"
#include "svc/svc_pool.h"
#include "svc/svc_util.h"
#include "net/ui_net.h"
#include "net/ui_ws_server.h"

typedef struct SvcDemo {
	UiNet *net;
	UiWsServer *srv;
	SvcPool *pool;
	uint64_t hbTimer;
	int beats;
	int port;
	wchar_t childExe[1024];
} SvcDemo;

static SvcDemo g_demo;

/* ── WebSocket 回调 ────────────────────────────────────────────────── */

static void ws_listening(void *user, int port)
{
	(void)user;
	SvcLog_Write(SVC_LOG_INFO, "ws", "listening on 127.0.0.1:%d", port);
}

static void ws_open(void *user, UiWsConn *conn, const UiWsServerRequest *req)
{
	(void)user;
	SvcLog_Write(SVC_LOG_INFO, "ws", "open %s %s",
		UiWsConn_Peer(conn) ? UiWsConn_Peer(conn) : "?",
		(req && req->path) ? req->path : "/");
}

static void ws_message(void *user, UiWsConn *conn, const void *data, int len,
	int opcode)
{
	(void)user;
	SvcLog_Write(SVC_LOG_DEBUG, "ws", "recv %d bytes (opcode %d)", len, opcode);
	UiWsServer_Send(conn, data, len, opcode);
}

static void ws_close(void *user, UiWsConn *conn, int code, const char *reason)
{
	(void)user;
	(void)reason;
	SvcLog_Write(SVC_LOG_INFO, "ws", "close %s code=%d",
		UiWsConn_Peer(conn) ? UiWsConn_Peer(conn) : "?", code);
}

static void ws_error(void *user, int err, const char *message)
{
	(void)user;
	SvcLog_Write(SVC_LOG_ERROR, "ws", "error %d: %s", err,
		message ? message : "-");
}

/* ── 心跳与池驱动 ──────────────────────────────────────────────────── */

static void on_heartbeat(void *user, uint64_t id)
{
	SvcDemo *d = (SvcDemo *)user;
	(void)id;
	d->beats++;
	SvcLog_Write(SVC_LOG_DEBUG, "beat", "tick #%d, conns=%d workers=%d/%d",
		d->beats,
		d->srv ? UiWsServer_ConnCount(d->srv) : 0,
		d->pool ? SvcPool_Running(d->pool) : 0,
		d->pool ? SvcPool_Count(d->pool) : 0);
}

static void on_tick(void *user, uint64_t nowMs)
{
	SvcDemo *d = (SvcDemo *)user;
	(void)nowMs;
	if (d->pool) SvcPool_Poll(d->pool);
}

/* ── 工作池回调 ────────────────────────────────────────────────────── */

static void pool_spawned(void *user, int index, DWORD pid)
{
	(void)user;
	SvcLog_Write(SVC_LOG_INFO, "pool", "worker %d spawned pid=%lu",
		index, (unsigned long)pid);
}

static void pool_exited(void *user, int index, DWORD exitCode, int restart)
{
	(void)user;
	SvcLog_Write(restart ? SVC_LOG_WARN : SVC_LOG_INFO, "pool",
		"worker %d exited code=%lu, restart=%d",
		index, (unsigned long)exitCode, restart);
}

/* ── 宿主回调 ──────────────────────────────────────────────────────── */

static int on_start(void *user)
{
	SvcDemo *d = (SvcDemo *)user;
	UiWsServerConfig wc;
	UiWsServerCallbacks cb;

	SvcLog_Write(SVC_LOG_INFO, "demo", "onStart: port=%d child=%s",
		d->port, d->childExe[0] ? "yes" : "no");

	d->net = UiNet_Create(NULL);
	if (!d->net) {
		SvcLog_Write(SVC_LOG_ERROR, "demo", "UiNet_Create failed");
		return 1;
	}

	memset(&cb, 0, sizeof(cb));
	cb.listening = ws_listening;
	cb.open = ws_open;
	cb.message = ws_message;
	cb.close = ws_close;
	cb.error = ws_error;

	memset(&wc, 0, sizeof(wc));
	wc.bindHost = "127.0.0.1";
	wc.port = d->port;
	d->srv = UiWsServer_Create(d->net, &wc, &cb, d);
	if (!d->srv) {
		SvcLog_Write(SVC_LOG_ERROR, "demo", "UiWsServer_Create failed");
		return 2;
	}

	d->hbTimer = UiTimer_Every(SvcHost_Timer(), 5000, on_heartbeat, d);

	if (d->childExe[0]) {
		SvcPoolOptions po;
		SvcPoolOptions_Init(&po);
		po.proc.exe = d->childExe;
		po.proc.launch = SVC_PROC_ACTIVE_USER;
		po.workers = 1;
		po.restartDelayMs = 10000;
		po.maxRestarts = 0;
		po.onSpawn = pool_spawned;
		po.onExit = pool_exited;
		po.user = d;
		d->pool = SvcPool_Create(&po);
		if (!d->pool) {
			SvcLog_Write(SVC_LOG_ERROR, "demo", "SvcPool_Create failed");
		} else {
			SvcLog_Write(SVC_LOG_INFO, "demo",
				"pool started (%d workers)", SvcPool_Start(d->pool));
		}
	}
	return 0;
}

static void on_stop(void *user, DWORD reason)
{
	SvcDemo *d = (SvcDemo *)user;
	(void)reason;

	if (d->pool) {
		SvcPool_Stop(d->pool, 5000);
		SvcPool_Destroy(d->pool);
		d->pool = NULL;
	}
	if (d->hbTimer) {
		UiTimer_Cancel(SvcHost_Timer(), d->hbTimer);
		d->hbTimer = 0;
	}
	if (d->srv) {
		UiWsServer_Destroy(d->srv);
		d->srv = NULL;
	}
	if (d->net) {
		UiNet_Destroy(d->net);
		d->net = NULL;
	}
	SvcLog_Write(SVC_LOG_INFO, "demo", "onStop done");
}

static void on_session(void *user, DWORD event, DWORD sessionId)
{
	(void)user;
	SvcLog_Write(SVC_LOG_INFO, "session", "event=0x%lx session=%lu",
		(unsigned long)event, (unsigned long)sessionId);
}

static void on_power(void *user, DWORD event)
{
	(void)user;
	SvcLog_Write(SVC_LOG_INFO, "power", "event=0x%lx", (unsigned long)event);
}

/* ── 入口 ──────────────────────────────────────────────────────────── */

static void read_env_(void)
{
	char buf[32];
	DWORD n;
	wchar_t wbuf[1024];

	n = GetEnvironmentVariableA("CUI_SVC_PORT", buf, (DWORD)sizeof(buf));
	if (n > 0 && n < (DWORD)sizeof(buf)) {
		int port = 0;
		DWORD i;
		for (i = 0; i < n; i++) {
			if (buf[i] < '0' || buf[i] > '9') break;
			port = port * 10 + (buf[i] - '0');
		}
		if (port > 0 && port < 65536) g_demo.port = port;
	}
	n = GetEnvironmentVariableW(L"CUI_SVC_CHILD", wbuf,
		(DWORD)(sizeof(wbuf) / sizeof(wbuf[0])));
	if (n > 0 && n < (DWORD)(sizeof(wbuf) / sizeof(wbuf[0])))
		SvcW_Copy(g_demo.childExe,
			(int)(sizeof(g_demo.childExe) / sizeof(g_demo.childExe[0])), wbuf);
}

#ifdef NO_CRT_NO_DEFAULTLIB
void __security_init_cookie(void);
void __stdcall startup(void)
{
	SvcHostConfig cfg;
	SvcDemo *d = &g_demo;
	wchar_t **argv;
	int argc = 0;
	int rc;

	__security_init_cookie();
	memset(&cfg, 0, sizeof(cfg));
	memset(d, 0, sizeof(*d));
	d->port = 8899;
	read_env_();

	cfg.serviceName = L"CuiDemoService";
	cfg.displayName = L"CUI Demo Service";
	cfg.description = L"CUI windows service demo: ws echo + worker pool";
	cfg.startType = SERVICE_AUTO_START;
	cfg.logDir = -1;
	cfg.logLevel = SVC_LOG_DEBUG;
	cfg.tickMs = 1000;
	cfg.onStart = on_start;
	cfg.onTick = on_tick;
	cfg.onStop = on_stop;
	cfg.onSession = on_session;
	cfg.onPower = on_power;
	cfg.user = d;

	argv = CommandLineToArgvW(GetCommandLineW(), &argc);
	rc = SvcHost_Main(argc, argv, &cfg);
	if (argv) LocalFree((HLOCAL)argv);
	ExitProcess((UINT)rc);
}
#endif
