/*
 * svc_test.c - Windows 服务模块回归: 宽字符工具 / 日志 / 进程 / 进程池
 */
#include <windows.h>
#include <string.h>

#include "svc/svc_util.h"
#include "svc/svc_log.h"
#include "svc/svc_process.h"
#include "svc/svc_pool.h"

int sprintf(char *buf, const char *fmt, ...);
size_t strlen(const char *s);
void __security_init_cookie(void);

static int g_pass, g_fail;

static void out_(const char *s)
{
	DWORD n = 0;
	WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)strlen(s), &n, NULL);
}

#define CHECK(c) do { \
	if (c) g_pass++; \
	else { \
		char _m[192]; \
		g_fail++; \
		sprintf(_m, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
		out_(_m); \
	} \
} while (0)

/* ── 工具 ──────────────────────────────────────────────────────────── */

static void test_wide_util(void)
{
	wchar_t buf[32];
	wchar_t a[32];

	CHECK(SvcW_Len(L"abc") == 3);
	CHECK(SvcW_Len(NULL) == 0);
	CHECK(SvcW_Copy(buf, 32, L"hello") == 5);
	CHECK(SvcW_CmpI(buf, L"HELLO") == 0);
	CHECK(SvcW_CmpNI(L"abcdef", L"abcXYZ", 3) == 0);
	CHECK(SvcW_CmpNI(L"abcdef", L"abcXYZ", 4) != 0);

	SvcW_Copy(buf, 4, L"abcdef");
	CHECK(SvcW_Len(buf) == 3);

	SvcW_Copy(buf, 32, L"ab");
	CHECK(SvcW_Cat(buf, 32, L"cd") == 4);
	CHECK(SvcW_CmpI(buf, L"abcd") == 0);

	CHECK(SvcW_Int(buf, 32, -1234) == 5);
	CHECK(SvcW_CmpI(buf, L"-1234") == 0);

	SvcW_Copy(buf, 32, L"n");
	CHECK(SvcW_AppendInt(buf, 32, 42) == 3);
	CHECK(SvcW_CmpI(buf, L"n42") == 0);

	CHECK(SvcW_CmpI(SvcW_FileName(L"C:\\a\\b.txt"), L"b.txt") == 0);
	CHECK(SvcW_CmpI(SvcW_Ext(L"C:\\a\\b.txt"), L".txt") == 0);
	CHECK(SvcW_Ext(L"noext")[0] == 0);

	Svc_SanitizeName(L"Cui/Demo:Service ", a, 32);
	CHECK(SvcW_CmpI(a, L"Cui_Demo_Service") == 0);
	Svc_SanitizeName(L"   ", a, 32);
	CHECK(SvcW_CmpI(a, L"CuiService") == 0);
	Svc_SanitizeName(NULL, a, 32);
	CHECK(SvcW_CmpI(a, L"CuiService") == 0);
}

static void test_join_path(void)
{
	wchar_t p[512];

	Svc_JoinPath(p, 512, L"C:\\x", L"y");
	CHECK(SvcW_CmpI(p, L"C:\\x\\y") == 0);

	Svc_JoinPath(p, 512, L"C:\\x\\", L"\\y");
	CHECK(SvcW_CmpI(p, L"C:\\x\\y") == 0);

	/* out == dir 的别名场景 (日志初始化使用) */
	SvcW_Copy(p, 512, L"C:\\x");
	Svc_JoinPath(p, 512, p, L"y");
	CHECK(SvcW_CmpI(p, L"C:\\x\\y") == 0);

	Svc_JoinPath(p, 512, NULL, L"leaf");
	CHECK(SvcW_CmpI(p, L"leaf") == 0);
}

static void test_module_path(void)
{
	wchar_t dir[1024];
	wchar_t base[256];
	wchar_t mod[1024];

	CHECK(Svc_ModuleDir(dir, 1024) > 0);
	CHECK(Svc_ModuleBase(base, 256, 1) > 0);
	CHECK(base[0] != 0);
	{
		DWORD n = GetModuleFileNameW(NULL, mod, 1024);
		CHECK(n > 0);
	}
}

/* ── 日志 ──────────────────────────────────────────────────────────── */

static int file_contains_(const wchar_t *path, const char *needle)
{
	HANDLE h;
	char buf[4096];
	DWORD got = 0;
	int found = 0;

	h = CreateFileW(path, GENERIC_READ,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
		OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (h == INVALID_HANDLE_VALUE) return 0;
	if (ReadFile(h, buf, sizeof(buf) - 1, &got, NULL)) {
		size_t i;
		buf[got] = 0;
		for (i = 0; i + strlen(needle) <= got; i++) {
			if (memcmp(buf + i, needle, strlen(needle)) == 0) {
				found = 1;
				break;
			}
		}
	}
	CloseHandle(h);
	return found;
}

static void test_log(void)
{
	wchar_t tmp[1024];
	wchar_t dir[1024];
	wchar_t path[1200];
	SvcLogConfig cfg;
	int rc;

	CHECK(GetTempPathW(1024, tmp) > 0);
	Svc_JoinPath(dir, 1024, tmp, L"cui_svc_test_logs");

	memset(&cfg, 0, sizeof(cfg));
	cfg.serviceName = L"cui_svc_test";
	cfg.dir = SVC_LOG_DIR_CUSTOM;
	cfg.customDir = dir;
	cfg.level = SVC_LOG_DEBUG;
	cfg.maxBytes = 1024 * 1024;
	cfg.maxFiles = 3;
	cfg.fallbackToExe = 1;

	rc = SvcLog_Init(&cfg);
	CHECK(rc == 0);
	CHECK(SvcLog_Ready() == 1);
	CHECK(SvcLog_Dir(path, 1200) > 0);
	CHECK(SvcW_CmpI(path, dir) == 0);

	SvcLog_Write(SVC_LOG_INFO, "test", "svc_test hello %d", 42);
	SvcLog_Write(SVC_LOG_DEBUG, "test", "second line");
	CHECK(SvcLog_Flush(5000) == 1);

	CHECK(SvcLog_FilePath(path, 1200) > 0);
	CHECK(Svc_FileExists(path) == 1);
	CHECK(file_contains_(path, "svc_test hello 42") == 1);
	CHECK(file_contains_(path, "second line") == 1);

	SvcLog_Shutdown();
	CHECK(SvcLog_Ready() == 0);

	DeleteFileW(path);
	RemoveDirectoryW(dir);
}

/* ── 进程 ──────────────────────────────────────────────────────────── */

static void test_process(void)
{
	wchar_t comspec[1024];
	wchar_t cmd[1200];
	SvcProcOptions opt;
	SvcProc *p;
	DWORD code = 0;
	int err = 0;
	DWORD n;

	n = GetEnvironmentVariableW(L"COMSPEC", comspec,
		(DWORD)(sizeof(comspec) / sizeof(comspec[0])));
	CHECK(n > 0 && n < (DWORD)(sizeof(comspec) / sizeof(comspec[0])));
	if (n == 0 || n >= (DWORD)(sizeof(comspec) / sizeof(comspec[0]))) return;

	SvcW_Copy(cmd, 1200, L"\"");
	SvcW_Cat(cmd, 1200, comspec);
	SvcW_Cat(cmd, 1200, L"\" /d /c exit 7");
	SvcProcOptions_Init(&opt);
	opt.exe = comspec;
	opt.cmdLine = cmd;
	opt.hidden = 1;

	p = SvcProc_Start(&opt, &err);
	CHECK(p != NULL);
	if (!p) {
		char m[128];
		sprintf(m, "  SvcProc_Start err=%d\n", err);
		out_(m);
		return;
	}
	CHECK(SvcProc_Pid(p) != 0);
	CHECK(SvcProc_Wait(p, 15000, &code) == 1);
	CHECK(code == 7);
	CHECK(SvcProc_Alive(p) == 0);
	SvcProc_Free(p);
}

static void test_session(void)
{
	DWORD ids[8];
	int n;
	DWORD sid = 0;

	n = SvcSession_FindActive(ids, 8);
	CHECK(n >= 0);
	SvcSession_ActiveUser(&sid);
}

/* ── 进程池 ────────────────────────────────────────────────────────── */

typedef struct PoolProbe {
	int spawns;
	int exits;
	DWORD lastCode;
	int lastRestart;
} PoolProbe;

static void probe_spawn(void *user, int index, DWORD pid)
{
	PoolProbe *pr = (PoolProbe *)user;
	(void)index;
	(void)pid;
	pr->spawns++;
}

static void probe_exit(void *user, int index, DWORD code, int restart)
{
	PoolProbe *pr = (PoolProbe *)user;
	(void)index;
	pr->exits++;
	pr->lastCode = code;
	pr->lastRestart = restart;
}

static void test_pool(void)
{
	wchar_t comspec[1024];
	wchar_t cmd[1200];
	SvcPoolOptions po;
	SvcPool *pool;
	PoolProbe probe;
	DWORD n;
	int i;

	n = GetEnvironmentVariableW(L"COMSPEC", comspec,
		(DWORD)(sizeof(comspec) / sizeof(comspec[0])));
	if (n == 0 || n >= (DWORD)(sizeof(comspec) / sizeof(comspec[0]))) return;

	SvcW_Copy(cmd, 1200, L"\"");
	SvcW_Cat(cmd, 1200, comspec);
	SvcW_Cat(cmd, 1200, L"\" /d /c exit 3");
	memset(&probe, 0, sizeof(probe));

	SvcPoolOptions_Init(&po);
	po.proc.exe = comspec;
	po.proc.cmdLine = cmd;
	po.proc.hidden = 1;
	po.workers = 1;
	po.restartDelayMs = 50;
	po.maxRestarts = 1;
	po.onSpawn = probe_spawn;
	po.onExit = probe_exit;
	po.user = &probe;

	pool = SvcPool_Create(&po);
	CHECK(pool != NULL);
	if (!pool) return;
	CHECK(SvcPool_Count(pool) == 1);
	CHECK(SvcPool_Start(pool) == 1);

	for (i = 0; i < 100 && probe.exits == 0; i++) {
		SvcPool_Poll(pool);
		Sleep(20);
	}
	CHECK(probe.spawns >= 1);
	CHECK(probe.exits >= 1);
	CHECK(probe.lastCode == 3);
	CHECK(probe.lastRestart == 0); /* maxRestarts 用尽, 不再重启 */

	SvcPool_Stop(pool, 1000);
	CHECK(SvcPool_Running(pool) == 0);
	SvcPool_Destroy(pool);
}

static int run_tests(void)
{
	test_wide_util();
	test_join_path();
	test_module_path();
	test_log();
	test_process();
	test_session();
	test_pool();
	{
		char summary[128];
		sprintf(summary, "svc_test: %d passed, %d failed\n", g_pass, g_fail);
		out_(summary);
	}
	return g_fail != 0;
}

#ifdef NO_CRT_NO_DEFAULTLIB
void __stdcall startup(void)
{
	__security_init_cookie();
	ExitProcess(run_tests());
}
#endif
