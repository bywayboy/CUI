/*
 * svc_process.c - 子进程创建/监管 (含用户桌面启动)
 */
#include "svc/svc_process.h"
#include "svc/svc_util.h"

#include <wtsapi32.h>
#include <userenv.h>
#include <string.h>

void *calloc(size_t n, size_t sz);
void free(void *p);

struct SvcProc {
	HANDLE process;
	HANDLE thread;
	HANDLE job;
	DWORD  pid;
	DWORD  sessionId;
};

void SvcProcOptions_Init(SvcProcOptions *opt)
{
	if (!opt) return;
	memset(opt, 0, sizeof(*opt));
	opt->launch = SVC_PROC_CURRENT;
	opt->killOnClose = 1;
}

static int enable_priv_(const wchar_t *name)
{
	HANDLE tok = NULL;
	TOKEN_PRIVILEGES tp;
	LUID luid;

	if (!OpenProcessToken(GetCurrentProcess(),
		TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok))
		return 0;
	if (!LookupPrivilegeValueW(NULL, name, &luid)) {
		CloseHandle(tok);
		return 0;
	}
	memset(&tp, 0, sizeof(tp));
	tp.PrivilegeCount = 1;
	tp.Privileges[0].Luid = luid;
	tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
	AdjustTokenPrivileges(tok, FALSE, &tp, sizeof(tp), NULL, NULL);
	CloseHandle(tok);
	return GetLastError() == ERROR_SUCCESS;
}

static int session_has_user_(DWORD sessionId)
{
	HANDLE tok = NULL;
	int ok;
	ok = WTSQueryUserToken(sessionId, &tok) ? 1 : 0;
	if (tok) CloseHandle(tok);
	return ok;
}

int SvcSession_FindActive(DWORD *ids, int max)
{
	WTS_SESSION_INFOW *info = NULL;
	DWORD count = 0;
	DWORD i;
	int n = 0;

	if (!ids || max <= 0) return 0;
	if (!WTSEnumerateSessionsW(WTS_CURRENT_SERVER_HANDLE, 0, 1, &info, &count))
		return 0;
	for (i = 0; i < count && n < max; i++) {
		if (info[i].State == WTSActive)
			ids[n++] = info[i].SessionId;
	}
	WTSFreeMemory(info);
	return n;
}

int SvcSession_ActiveUser(DWORD *sessionId)
{
	DWORD sid;
	DWORD ids[16];
	int n;
	int i;

	enable_priv_(SE_TCB_NAME);
	sid = WTSGetActiveConsoleSessionId();
	if (sid != 0xFFFFFFFF && session_has_user_(sid)) {
		if (sessionId) *sessionId = sid;
		return 1;
	}
	n = SvcSession_FindActive(ids, 16);
	for (i = 0; i < n; i++) {
		if (!session_has_user_(ids[i])) continue;
		if (sessionId) *sessionId = ids[i];
		return 1;
	}
	return 0;
}

static HANDLE user_token_(DWORD sessionId, int uiAccess)
{
	HANDLE wtok = NULL;
	HANDLE tok = NULL;
	TOKEN_LINKED_TOKEN lt;

	if (!WTSQueryUserToken(sessionId, &wtok)) return NULL;

	memset(&lt, 0, sizeof(lt));
	if (GetTokenInformation(wtok, TokenLinkedToken, &lt, sizeof(lt),
		NULL) && lt.LinkedToken) {
		if (DuplicateTokenEx(lt.LinkedToken, MAXIMUM_ALLOWED, NULL,
			SecurityImpersonation, TokenPrimary, &tok)) {
			CloseHandle(lt.LinkedToken);
			CloseHandle(wtok);
			goto got;
		}
		CloseHandle(lt.LinkedToken);
	}

	if (!DuplicateTokenEx(wtok, MAXIMUM_ALLOWED, NULL,
		SecurityImpersonation, TokenPrimary, &tok)) {
		CloseHandle(wtok);
		return NULL;
	}
	CloseHandle(wtok);

got:
	if (uiAccess) {
		BOOL ua = TRUE;
		SetTokenInformation(tok, TokenUIAccess, &ua, sizeof(ua));
	}
	return tok;
}

static int build_cmdline_(const SvcProcOptions *opt, wchar_t *out, int cap)
{
	const wchar_t *p;
	int quote = 0;

	out[0] = 0;
	if (opt->cmdLine && opt->cmdLine[0])
		return SvcW_Copy(out, cap, opt->cmdLine) > 0;
	for (p = opt->exe; p && *p; p++) {
		if (*p == L' ' || *p == L'\t') { quote = 1; break; }
	}
	if (quote) SvcW_Cat(out, cap, L"\"");
	SvcW_Cat(out, cap, opt->exe);
	if (quote) SvcW_Cat(out, cap, L"\"");
	return SvcW_Len(out) > 0;
}

static void default_workdir_(const SvcProcOptions *opt, wchar_t *out, int cap)
{
	const wchar_t *p;
	const wchar_t *slash = NULL;

	out[0] = 0;
	if (opt->workDir && opt->workDir[0]) {
		SvcW_Copy(out, cap, opt->workDir);
		return;
	}
	for (p = opt->exe; p && *p; p++) {
		if (*p == L'\\' || *p == L'/') slash = p;
	}
	if (!slash) return;
	SvcW_Copy(out, cap, opt->exe);
	out[slash - opt->exe] = 0;
}

static int step_session_(const SvcProcOptions *opt, DWORD *sessionId, int *err)
{
	DWORD sid;

	if (opt->launch == SVC_PROC_ACTIVE_USER) {
		if (!SvcSession_ActiveUser(&sid)) {
			*err = 2;
			return 0;
		}
		*sessionId = sid;
		return 1;
	}
	if (opt->launch == SVC_PROC_SESSION) {
		*sessionId = opt->sessionId;
		return 1;
	}
	sid = 0;
	ProcessIdToSessionId(GetCurrentProcessId(), &sid);
	*sessionId = sid;
	return 1;
}

static void attach_job_(SvcProc *p, HANDLE process, int killOnClose)
{
	JOBOBJECT_EXTENDED_LIMIT_INFORMATION li;
	HANDLE job;

	p->job = NULL;
	if (!killOnClose) return;
	job = CreateJobObjectW(NULL, NULL);
	if (!job) return;
	memset(&li, 0, sizeof(li));
	li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
	if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation,
		&li, sizeof(li)) || !AssignProcessToJobObject(job, process)) {
		CloseHandle(job);
		return; /* 进程可能已属于其他 Job: 退化为不连带 */
	}
	p->job = job;
}

SvcProc *SvcProc_Start(const SvcProcOptions *opt, int *err)
{
	SvcProc *p;
	STARTUPINFOW si;
	PROCESS_INFORMATION pi;
	wchar_t cmd[2048];
	wchar_t wd[1024];
	DWORD flags;
	DWORD sessionId = 0;
	HANDLE utok = NULL;
	void *env = NULL;
	BOOL ok = FALSE;

	if (err) *err = 0;
	if (!opt || !opt->exe || !opt->exe[0]) {
		if (err) *err = ERROR_INVALID_PARAMETER;
		return NULL;
	}
	if (!build_cmdline_(opt, cmd, (int)(sizeof(cmd) / sizeof(cmd[0])))) {
		if (err) *err = ERROR_BUFFER_OVERFLOW;
		return NULL;
	}
	default_workdir_(opt, wd, (int)(sizeof(wd) / sizeof(wd[0])));
	if (!step_session_(opt, &sessionId, err)) return NULL;

	p = (SvcProc *)calloc(1, sizeof(SvcProc));
	if (!p) {
		if (err) *err = ERROR_NOT_ENOUGH_MEMORY;
		return NULL;
	}
	p->sessionId = sessionId;

	memset(&si, 0, sizeof(si));
	si.cb = sizeof(si);
	flags = CREATE_UNICODE_ENVIRONMENT;
	if (opt->hidden) flags |= CREATE_NO_WINDOW;
	if (opt->suspended) flags |= CREATE_SUSPENDED;

	if (opt->launch == SVC_PROC_CURRENT) {
		si.lpDesktop = NULL;
		ok = CreateProcessW(opt->exe, cmd, NULL, NULL,
			opt->inheritHandles ? TRUE : FALSE, flags, NULL,
			wd[0] ? wd : NULL, &si, &pi);
	} else {
		si.lpDesktop = L"winsta0\\default";
		enable_priv_(SE_TCB_NAME);
		enable_priv_(SE_ASSIGNPRIMARYTOKEN_NAME);
		enable_priv_(SE_INCREASE_QUOTA_NAME);
		utok = user_token_(sessionId, opt->uiAccess);
		if (!utok) {
			if (err) *err = (int)GetLastError();
			free(p);
			return NULL;
		}
		if (!CreateEnvironmentBlock(&env, utok, FALSE)) env = NULL;
		ok = CreateProcessAsUserW(utok, opt->exe, cmd, NULL, NULL,
			opt->inheritHandles ? TRUE : FALSE, flags, env,
			wd[0] ? wd : NULL, &si, &pi);
		if (env) DestroyEnvironmentBlock(env);
		CloseHandle(utok);
	}

	if (!ok) {
		if (err) *err = (int)GetLastError();
		free(p);
		return NULL;
	}

	p->process = pi.hProcess;
	p->thread = pi.hThread;
	p->pid = pi.dwProcessId;
	attach_job_(p, p->process, opt->killOnClose ? 1 : 0);

	if (!(flags & CREATE_SUSPENDED) && p->thread)
		ResumeThread(p->thread);
	return p;
}

int SvcProc_Alive(SvcProc *p)
{
	if (!p || !p->process) return 0;
	return WaitForSingleObject(p->process, 0) == WAIT_TIMEOUT ? 1 : 0;
}

DWORD SvcProc_Pid(SvcProc *p)
{
	return p ? p->pid : 0;
}

DWORD SvcProc_Session(SvcProc *p)
{
	return p ? p->sessionId : 0;
}

HANDLE SvcProc_ProcessHandle(SvcProc *p)
{
	return p ? p->process : NULL;
}

HANDLE SvcProc_JobHandle(SvcProc *p)
{
	return p ? p->job : NULL;
}

int SvcProc_ExitCode(SvcProc *p, DWORD *exitCode)
{
	DWORD code = 0;
	if (!p || !p->process) return 0;
	if (WaitForSingleObject(p->process, 0) != WAIT_OBJECT_0) return 0;
	if (GetExitCodeProcess(p->process, &code) && exitCode) *exitCode = code;
	return 1;
}

int SvcProc_Wait(SvcProc *p, DWORD timeoutMs, DWORD *exitCode)
{
	DWORD code = 0;
	if (!p || !p->process) return 0;
	if (WaitForSingleObject(p->process, timeoutMs) != WAIT_OBJECT_0) return 0;
	if (GetExitCodeProcess(p->process, &code) && exitCode) *exitCode = code;
	return 1;
}

int SvcProc_Terminate(SvcProc *p, UINT exitCode, DWORD graceMs)
{
	int done = 0;

	if (!p) return 0;
	if (p->job) {
		TerminateJobObject(p->job, exitCode);
		done = 1;
	} else if (p->process) {
		TerminateProcess(p->process, exitCode);
		done = 1;
	}
	if (!done) return 0;
	if (p->process)
		WaitForSingleObject(p->process, graceMs ? graceMs : 5000);
	return 1;
}

void SvcProc_Detach(SvcProc *p)
{
	if (!p) return;
	if (p->job) {
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION li;
		memset(&li, 0, sizeof(li));
		li.BasicLimitInformation.LimitFlags = 0;
		SetInformationJobObject(p->job, JobObjectExtendedLimitInformation,
			&li, sizeof(li));
		CloseHandle(p->job);
		p->job = NULL;
	}
	if (p->thread) CloseHandle(p->thread);
	if (p->process) CloseHandle(p->process);
	p->thread = NULL;
	p->process = NULL;
}

void SvcProc_Free(SvcProc *p)
{
	if (!p) return;
	if (p->job) {
		/* KILL_ON_JOB_CLOSE: 关闭 Job 即终止整棵进程树 */
		CloseHandle(p->job);
		p->job = NULL;
	}
	if (p->thread) CloseHandle(p->thread);
	if (p->process) CloseHandle(p->process);
	free(p);
}
