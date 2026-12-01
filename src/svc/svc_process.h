/*
 * svc_process.h - 子进程监管, 支持在登录用户桌面 (winsta0\default) 运行 UI 进程
 *
 * 服务 (LocalSystem) 想在当前登录用户桌面启动带界面的程序:
 *
 *   SvcProcOptions o;
 *   SvcProcOptions_Init(&o);
 *   o.exe = L"C:\\Path\\App.exe";
 *   o.launch = SVC_PROC_ACTIVE_USER;
 *   int err;
 *   SvcProc *p = SvcProc_Start(&o, &err);
 *
 * 内部流程: WTSGetActiveConsoleSessionId / WTSEnumerateSessions 找活动会话,
 * WTSQueryUserToken (需 SeTcbPrivilege) -> linked token -> DuplicateTokenEx,
 * CreateEnvironmentBlock -> CreateProcessAsUserW(lpDesktop="winsta0\\default"),
 * 挂起创建 -> Job 对象(KILL_ON_JOB_CLOSE) -> 恢复运行。
 */
#ifndef CUI_SVC_PROCESS_H
#define CUI_SVC_PROCESS_H

#include <windows.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum SvcProcLaunch {
	SVC_PROC_CURRENT = 0,    /* 与宿主同会话, 普通 CreateProcess */
	SVC_PROC_SESSION = 1,    /* 指定 sessionId 的登录用户桌面 */
	SVC_PROC_ACTIVE_USER = 2 /* 自动选择活动的已登录用户 */
} SvcProcLaunch;

typedef struct SvcProcOptions {
	const wchar_t *exe;      /* 必填: 完整路径 */
	const wchar_t *cmdLine;  /* NULL => 仅 exe (自动加引号) */
	const wchar_t *workDir;  /* NULL => exe 所在目录 */
	int    launch;           /* SvcProcLaunch */
	DWORD  sessionId;        /* launch == SVC_PROC_SESSION 时有效 */
	int    uiAccess;         /* 1 => TokenUIAccess (UIAccess 程序) */
	int    hidden;           /* 1 => CREATE_NO_WINDOW */
	int    inheritHandles;
	int    killOnClose;      /* 1 => Job KILL_ON_JOB_CLOSE, 句柄关闭即杀进程 */
	int    suspended;        /* 1 => 创建后保持挂起 */
} SvcProcOptions;

typedef struct SvcProc SvcProc;

void SvcProcOptions_Init(SvcProcOptions *opt);

/* 成功返回句柄; 失败返回 NULL 并写 *err (系统错误码或 2=无活动用户) */
SvcProc *SvcProc_Start(const SvcProcOptions *opt, int *err);

int      SvcProc_Alive(SvcProc *p);
DWORD    SvcProc_Pid(SvcProc *p);
DWORD    SvcProc_Session(SvcProc *p);
HANDLE   SvcProc_ProcessHandle(SvcProc *p);
HANDLE   SvcProc_JobHandle(SvcProc *p);

/* 等待退出; 返回 1=已退出 (exitCode 有效), 0=超时 */
int  SvcProc_Wait(SvcProc *p, DWORD timeoutMs, DWORD *exitCode);
int  SvcProc_ExitCode(SvcProc *p, DWORD *exitCode);   /* 1=已退出 */

/* 杀进程: 有 Job 用 TerminateJobObject (连带子进程), 否则 TerminateProcess */
int  SvcProc_Terminate(SvcProc *p, UINT exitCode, DWORD graceMs);

/* 关闭句柄但不杀进程 (clear kill-on-close 后交出) */
void SvcProc_Detach(SvcProc *p);
/* 释放: killOnClose 时关闭 Job 会终止进程树 */
void SvcProc_Free(SvcProc *p);

/* 找到第一个有登录用户的活动会话; 1=成功, 0=无 */
int SvcSession_ActiveUser(DWORD *sessionId);
/* 枚举活动会话 (WTSActive), 返回写入个数 */
int SvcSession_FindActive(DWORD *ids, int max);

#ifdef __cplusplus
}
#endif

#endif /* CUI_SVC_PROCESS_H */
