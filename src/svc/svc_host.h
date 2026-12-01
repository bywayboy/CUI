/*
 * svc_host.h - Windows 服务宿主: SCM 注册/安装/卸载 + 无窗口事件循环
 *
 * 典型用法:
 *
 *   static int on_start(void *u) { ... return 0; }
 *   static void on_stop(void *u, DWORD reason) { ... }
 *
 *   int wmain(int argc, wchar_t **argv) {
 *       SvcHostConfig cfg;
 *       ZeroMemory(&cfg, sizeof(cfg));
 *       cfg.serviceName = L"CuiDemoService";
 *       cfg.displayName = L"CUI Demo Service";
 *       cfg.onStart = on_start;
 *       cfg.onStop  = on_stop;
 *       cfg.logDir  = -1;               // 默认: 服务->ProgramData, 控制台->exe
 *       return SvcHost_Main(argc, argv, &cfg);
 *   }
 *
 * 命令行: install | uninstall | query | console | (默认=服务)
 * 主循环是 alertable 的, 因此可在此线程创建 UiNet / UiTimer,
 * 回调走 QueueUserAPC 或直接定时器派发。
 */
#ifndef CUI_SVC_HOST_H
#define CUI_SVC_HOST_H

#include <windows.h>
#include <stdint.h>

#include "svc/svc_log.h"
#include "ui/ui_timer.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SvcHostConfig {
	const wchar_t *serviceName;      /* 必填: SCM 服务名 */
	const wchar_t *displayName;      /* 可为 NULL */
	const wchar_t *description;      /* 可为 NULL */
	DWORD  startType;                /* 0 => SERVICE_AUTO_START */
	const wchar_t *dependencies;     /* 双 NUL 结尾多字符串, 可为 NULL */
	int    logDir;                   /* SvcLogDir; -1 => 服务用 ProgramData, 控制台用 exe */
	int    logLevel;                 /* SvcLog 级别; 0 => INFO */
	int    maxLogBytes;              /* 0 => 默认 16 MiB */
	int    maxLogFiles;              /* 0 => 默认 7 */
	int    console;                  /* 控制台模式输出日志; -1/0/1 (控制台模式默认 1) */
	int    tickMs;                   /* >0 时周期性回调 onTick, 0 = 不周期 tick */

	int  (*onStart)(void *user);                            /* 返回 0=成功 */
	void (*onTick)(void *user, uint64_t nowMs);
	void (*onStop)(void *user, DWORD reason);               /* SERVICE_CONTROL_STOP/SHUTDOWN */
	void (*onSession)(void *user, DWORD event, DWORD sessionId);
	void (*onPower)(void *user, DWORD event);
	void *user;
} SvcHostConfig;

/* 服务/控制台统一入口, 返回进程退出码 */
int SvcHost_Main(int argc, wchar_t **argv, const SvcHostConfig *cfg);

int SvcHost_Install(const SvcHostConfig *cfg);
int SvcHost_Uninstall(const SvcHostConfig *cfg);
int SvcHost_Query(const SvcHostConfig *cfg);
int SvcHost_Installed(const SvcHostConfig *cfg);

/* 运行期 API (仅主循环线程有效) */
int      SvcHost_IsService(void);
HANDLE   SvcHost_StopEvent(void);
void     SvcHost_Wake(void);                       /* 任意线程可调用 */
UiTimer *SvcHost_Timer(void);                      /* 主循环线程创建 */
int      SvcHost_SetStatus(DWORD state, DWORD exitCode, DWORD waitHint);
const wchar_t *SvcHost_ServiceName(void);

#ifdef __cplusplus
}
#endif

#endif /* CUI_SVC_HOST_H */
