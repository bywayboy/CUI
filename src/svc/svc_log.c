#include "svc/svc_log.h"
#include "svc/svc_util.h"

#include <stdarg.h>
#include <string.h>

void *calloc(size_t n, size_t sz);
void free(void *p);
int sprintf(char *buf, const char *fmt, ...);
int vsnprintf(char *buf, size_t cap, const char *fmt, va_list ap);

#define SVC_LOG_SLOTS 256
#define SVC_LOG_LINE  1024
#define SVC_LOG_DEF_BYTES (16 * 1024 * 1024)
#define SVC_LOG_DEF_FILES 7

typedef struct SvcLogItem {
	int len;
	char text[SVC_LOG_LINE];
} SvcLogItem;

typedef struct SvcLogState {
	CRITICAL_SECTION lock;
	int lockInit;
	volatile LONG ready;
	volatile LONG level;
	volatile LONG stop;
	volatile LONG flushPending;
	volatile LONG dropped;
	HANDLE dataEv;
	HANDLE flushDone;
	HANDLE thread;
	HANDLE file;
	SvcLogItem *q;
	int head;
	int tail;
	int count;
	int console;
	int debugOut;
	int maxBytes;
	int maxFiles;
	uint64_t fileSize;
	wchar_t dir[1024];
	wchar_t path[1024];
	wchar_t base[128];
} SvcLogState;

static SvcLogState g;

static void lock_init_(void)
{
	if (InterlockedCompareExchange((volatile LONG *)&g.lockInit, 1, 0) == 0)
		InitializeCriticalSection(&g.lock);
}

static void append_str_(char *dst, int cap, int *pos, const char *src)
{
	int i = *pos;
	if (!dst || cap <= 0 || !src) return;
	while (*src && i + 1 < cap) dst[i++] = *src++;
	dst[i] = 0;
	*pos = i;
}

static const char *level_name_(int level)
{
	switch (level) {
	case SVC_LOG_ERROR: return "ERR";
	case SVC_LOG_WARN:  return "WRN";
	case SVC_LOG_INFO:  return "INF";
	case SVC_LOG_DEBUG: return "DBG";
	case SVC_LOG_TRACE: return "TRC";
	default:            return "???";
	}
}

static int resolve_dir_(const SvcLogConfig *cfg, wchar_t *dir, int cap)
{
	wchar_t name[128];
	wchar_t env[1024];
	DWORD n;

	if (cfg && cfg->dir == SVC_LOG_DIR_CUSTOM && cfg->customDir && cfg->customDir[0]) {
		return SvcW_Copy(dir, cap, cfg->customDir) > 0;
	}
	if (cfg && cfg->dir == SVC_LOG_DIR_PROGRAMDATA) {
		n = GetEnvironmentVariableW(L"ProgramData", env,
			(DWORD)(sizeof(env) / sizeof(env[0])));
		if (n == 0 || n >= (DWORD)(sizeof(env) / sizeof(env[0])))
			SvcW_Copy(env, (int)(sizeof(env) / sizeof(env[0])), L"C:\\ProgramData");
		if (cfg->serviceName && cfg->serviceName[0])
			Svc_SanitizeName(cfg->serviceName, name,
				(int)(sizeof(name) / sizeof(name[0])));
		else
			Svc_ModuleBase(name, (int)(sizeof(name) / sizeof(name[0])), 1);
		Svc_JoinPath(dir, cap, env, name);
		Svc_JoinPath(dir, cap, dir, L"logs");
		return SvcW_Len(dir) > 0;
	}
	if (!Svc_ModuleDir(dir, cap)) return 0;
	Svc_JoinPath(dir, cap, dir, L"logs");
	return 1;
}

static wchar_t *find_slash_(wchar_t *path)
{
	wchar_t *p = path;
	wchar_t *hit = NULL;
	while (*p) {
		if (*p == L'\\' || *p == L'/') hit = p;
		p++;
	}
	return hit;
}

static int append_2_(wchar_t *dst, int cap, int v)
{
	wchar_t t[3];
	t[0] = (wchar_t)(L'0' + (v / 10) % 10);
	t[1] = (wchar_t)(L'0' + v % 10);
	t[2] = 0;
	return SvcW_Cat(dst, cap, t);
}

static int append_4_(wchar_t *dst, int cap, int v)
{
	wchar_t t[5];
	t[0] = (wchar_t)(L'0' + (v / 1000) % 10);
	t[1] = (wchar_t)(L'0' + (v / 100) % 10);
	t[2] = (wchar_t)(L'0' + (v / 10) % 10);
	t[3] = (wchar_t)(L'0' + v % 10);
	t[4] = 0;
	return SvcW_Cat(dst, cap, t);
}

static int open_file_(void)
{
	HANDLE h;
	LARGE_INTEGER sz;

	if (!g.path[0]) return 0;
	h = CreateFileW(g.path, GENERIC_WRITE | GENERIC_READ,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if (h == INVALID_HANDLE_VALUE) {
		/* 某些受限目录不允许 GENERIC_READ, 只追加也能工作 */
		h = CreateFileW(g.path, FILE_APPEND_DATA,
			FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
			NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	}
	if (h == INVALID_HANDLE_VALUE) return 0;
	sz.QuadPart = 0;
	if (!GetFileSizeEx(h, &sz)) sz.QuadPart = 0;
	g.fileSize = (uint64_t)sz.QuadPart;
	g.file = h;
	return 1;
}

static void cleanup_old_(void)
{
	wchar_t pattern[1200];
	wchar_t oldest[1200];
	HANDLE h;
	WIN32_FIND_DATAW fd;
	int maxFiles = g.maxFiles > 0 ? g.maxFiles : SVC_LOG_DEF_FILES;

	SvcW_Copy(pattern, (int)(sizeof(pattern) / sizeof(pattern[0])), g.dir);
	SvcW_Cat(pattern, (int)(sizeof(pattern) / sizeof(pattern[0])), L"\\");
	SvcW_Cat(pattern, (int)(sizeof(pattern) / sizeof(pattern[0])), g.base);
	SvcW_Cat(pattern, (int)(sizeof(pattern) / sizeof(pattern[0])), L"-*.log");

	for (;;) {
		int count = 0;
		int have = 0;
		FILETIME oldestTime;
		h = FindFirstFileW(pattern, &fd);
		if (h == INVALID_HANDLE_VALUE) return;
		do {
			if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
			count++;
			if (!have || CompareFileTime(&fd.ftLastWriteTime, &oldestTime) < 0) {
				have = 1;
				oldestTime = fd.ftLastWriteTime;
				Svc_JoinPath(oldest, (int)(sizeof(oldest) / sizeof(oldest[0])),
					g.dir, fd.cFileName);
			}
		} while (FindNextFileW(h, &fd));
		FindClose(h);
		if (count <= maxFiles || !have) return;
		if (!DeleteFileW(oldest)) return;
	}
}

static void rotate_(void)
{
	wchar_t name[1200];
	wchar_t stamp[128];
	SYSTEMTIME st;
	int n;

	if (g.file) {
		CloseHandle(g.file);
		g.file = NULL;
	}
	if (!Svc_FileExists(g.path)) {
		open_file_();
		return;
	}

	GetLocalTime(&st);
	stamp[0] = 0;
	SvcW_Cat(stamp, (int)(sizeof(stamp) / sizeof(stamp[0])), L"-");
	append_4_(stamp, (int)(sizeof(stamp) / sizeof(stamp[0])), st.wYear);
	append_2_(stamp, (int)(sizeof(stamp) / sizeof(stamp[0])), st.wMonth);
	append_2_(stamp, (int)(sizeof(stamp) / sizeof(stamp[0])), st.wDay);
	SvcW_Cat(stamp, (int)(sizeof(stamp) / sizeof(stamp[0])), L"-");
	append_2_(stamp, (int)(sizeof(stamp) / sizeof(stamp[0])), st.wHour);
	append_2_(stamp, (int)(sizeof(stamp) / sizeof(stamp[0])), st.wMinute);
	append_2_(stamp, (int)(sizeof(stamp) / sizeof(stamp[0])), st.wSecond);

	Svc_JoinPath(name, (int)(sizeof(name) / sizeof(name[0])), g.dir, g.base);
	SvcW_Cat(name, (int)(sizeof(name) / sizeof(name[0])), stamp);
	for (n = 0; n < 100 && Svc_FileExists(name); n++) {
		Svc_JoinPath(name, (int)(sizeof(name) / sizeof(name[0])), g.dir, g.base);
		SvcW_Cat(name, (int)(sizeof(name) / sizeof(name[0])), stamp);
		SvcW_Cat(name, (int)(sizeof(name) / sizeof(name[0])), L"-");
		SvcW_AppendInt(name, (int)(sizeof(name) / sizeof(name[0])), n + 1);
		SvcW_Cat(name, (int)(sizeof(name) / sizeof(name[0])), L".log");
	}
	/* 上面的名字在未冲突时缺 .log, 补齐 */
	{
		int len = SvcW_Len(name);
		if (len < 4 || SvcW_CmpI(name + len - 4, L".log") != 0)
			SvcW_Cat(name, (int)(sizeof(name) / sizeof(name[0])), L".log");
	}
	if (MoveFileW(g.path, name)) cleanup_old_();
	open_file_();
}

static void write_item_(const SvcLogItem *it)
{
	DWORD wrote = 0;
	HANDLE out;

	if (!it || it->len <= 0) return;
	if (g.file) {
		if (g.maxBytes > 0 && g.fileSize + (uint64_t)it->len > (uint64_t)g.maxBytes)
			rotate_();
		if (g.file) {
			if (WriteFile(g.file, it->text, (DWORD)it->len, &wrote, NULL))
				g.fileSize += wrote;
			else {
				CloseHandle(g.file);
				g.file = NULL;
			}
		}
	}
	if (g.debugOut) OutputDebugStringA(it->text);
	if (g.console) {
		out = GetStdHandle(STD_OUTPUT_HANDLE);
		if (out && out != INVALID_HANDLE_VALUE)
			WriteFile(out, it->text, (DWORD)it->len, &wrote, NULL);
	}
}

static DWORD WINAPI writer_thread_(LPVOID param)
{
	(void)param;
	for (;;) {
		WaitForSingleObject(g.dataEv, INFINITE);
		for (;;) {
			SvcLogItem item;
			int have = 0;
			EnterCriticalSection(&g.lock);
			if (g.count > 0) {
				item = g.q[g.head];
				g.head = (g.head + 1) % SVC_LOG_SLOTS;
				g.count--;
				have = 1;
			}
			LeaveCriticalSection(&g.lock);
			if (!have) break;
			write_item_(&item);
		}
		if (InterlockedExchange((volatile LONG *)&g.flushPending, 0) != 0)
			SetEvent(g.flushDone);
		if (InterlockedCompareExchange((volatile LONG *)&g.stop, 0, 0) != 0)
			break;
	}
	return 0;
}

int SvcLog_Init(const SvcLogConfig *cfg)
{
	wchar_t dir[1024];
	wchar_t name[128];
	int level;

	lock_init_();
	EnterCriticalSection(&g.lock);
	if (g.ready) {
		LeaveCriticalSection(&g.lock);
		return 1;
	}
	LeaveCriticalSection(&g.lock);

	g.stop = 0;
	g.flushPending = 0;
	g.dropped = 0;
	g.head = g.tail = g.count = 0;
	g.file = NULL;
	g.fileSize = 0;
	g.console = cfg ? cfg->console : 0;
	g.debugOut = cfg ? cfg->debugOutput : 0;
	g.maxBytes = (cfg && cfg->maxBytes > 0) ? cfg->maxBytes : SVC_LOG_DEF_BYTES;
	g.maxFiles = (cfg && cfg->maxFiles > 0) ? cfg->maxFiles : SVC_LOG_DEF_FILES;
	level = cfg ? cfg->level : SVC_LOG_INFO;
	if (level < SVC_LOG_ERROR || level > SVC_LOG_TRACE) level = SVC_LOG_INFO;
	g.level = level;

	if (!resolve_dir_(cfg, dir, (int)(sizeof(dir) / sizeof(dir[0]))))
		return 2;
	if (!Svc_MakeDir(dir)) {
		if (cfg && !cfg->fallbackToExe) return 3;
		if (!Svc_ModuleDir(dir, (int)(sizeof(dir) / sizeof(dir[0])))) return 3;
		Svc_JoinPath(dir, (int)(sizeof(dir) / sizeof(dir[0])), dir, L"logs");
		if (!Svc_MakeDir(dir)) return 3;
	}
	SvcW_Copy(g.dir, (int)(sizeof(g.dir) / sizeof(g.dir[0])), dir);
	if (cfg && cfg->serviceName && cfg->serviceName[0])
		Svc_SanitizeName(cfg->serviceName, name,
			(int)(sizeof(name) / sizeof(name[0])));
	else
		Svc_ModuleBase(name, (int)(sizeof(name) / sizeof(name[0])), 1);
	SvcW_Copy(g.base, (int)(sizeof(g.base) / sizeof(g.base[0])), name);
	Svc_JoinPath(g.path, (int)(sizeof(g.path) / sizeof(g.path[0])), g.dir, g.base);
	SvcW_Cat(g.path, (int)(sizeof(g.path) / sizeof(g.path[0])), L".log");

	g.q = (SvcLogItem *)calloc(SVC_LOG_SLOTS, sizeof(SvcLogItem));
	if (!g.q) return 4;
	g.dataEv = CreateEventW(NULL, FALSE, FALSE, NULL);
	g.flushDone = CreateEventW(NULL, FALSE, FALSE, NULL);
	g.stop = 0;
	if (!g.dataEv || !g.flushDone) {
		if (g.dataEv) CloseHandle(g.dataEv);
		if (g.flushDone) CloseHandle(g.flushDone);
		g.dataEv = g.flushDone = NULL;
		free(g.q);
		g.q = NULL;
		return 5;
	}
	if (!open_file_()) {
		/* 目标目录不可写: 若允许则回退到 exe\logs */
		wchar_t exeDir[1024];
		if ((!cfg || cfg->fallbackToExe) &&
			Svc_ModuleDir(exeDir, (int)(sizeof(exeDir) / sizeof(exeDir[0])))) {
			Svc_JoinPath(exeDir, (int)(sizeof(exeDir) / sizeof(exeDir[0])),
				exeDir, L"logs");
			if (SvcW_CmpI(exeDir, g.dir) != 0 && Svc_MakeDir(exeDir)) {
				SvcW_Copy(g.dir, (int)(sizeof(g.dir) / sizeof(g.dir[0])), exeDir);
				Svc_JoinPath(g.path, (int)(sizeof(g.path) / sizeof(g.path[0])),
					g.dir, g.base);
				SvcW_Cat(g.path, (int)(sizeof(g.path) / sizeof(g.path[0])), L".log");
				open_file_();
			}
		}
	}
	if (g.file && g.maxBytes > 0 && g.fileSize > (uint64_t)g.maxBytes) rotate_();
	g.thread = CreateThread(NULL, 0, writer_thread_, NULL, 0, NULL);
	if (!g.thread) {
		if (g.file) CloseHandle(g.file);
		g.file = NULL;
		CloseHandle(g.dataEv);
		CloseHandle(g.flushDone);
		g.dataEv = g.flushDone = NULL;
		free(g.q);
		g.q = NULL;
		return 6;
	}
	g.ready = 1;
	{
		char utf8[1024];
		Svc_Utf8(g.path, utf8, (int)sizeof(utf8));
		SvcLog_Write(SVC_LOG_INFO, "log", "log file: %s", utf8);
	}
	return 0;
}

void SvcLog_Shutdown(void)
{
	HANDLE th;
	if (!g.lockInit) return;
	EnterCriticalSection(&g.lock);
	if (!g.ready) {
		LeaveCriticalSection(&g.lock);
		return;
	}
	g.ready = 0;
	g.stop = 1;
	LeaveCriticalSection(&g.lock);
	if (g.dataEv) SetEvent(g.dataEv);
	th = g.thread;
	if (th) {
		WaitForSingleObject(th, 5000);
		CloseHandle(th);
	}
	if (g.dataEv) CloseHandle(g.dataEv);
	if (g.flushDone) CloseHandle(g.flushDone);
	if (g.file) CloseHandle(g.file);
	if (g.q) free(g.q);
	g.dataEv = g.flushDone = g.file = NULL;
	g.q = NULL;
	g.thread = NULL;
	g.stop = 0;
	g.flushPending = 0;
}

int SvcLog_Ready(void)
{
	return g.ready != 0;
}

void SvcLog_SetLevel(int level)
{
	if (level < SVC_LOG_ERROR || level > SVC_LOG_TRACE) return;
	InterlockedExchange((volatile LONG *)&g.level, level);
}

int SvcLog_Level(void)
{
	return (int)g.level;
}

int SvcLog_Flush(DWORD timeoutMs)
{
	if (!g.ready || !g.dataEv || !g.flushDone) return 0;
	InterlockedExchange((volatile LONG *)&g.flushPending, 1);
	SetEvent(g.dataEv);
	return WaitForSingleObject(g.flushDone, timeoutMs) == WAIT_OBJECT_0;
}

void SvcLog_Write(int level, const char *tag, const char *fmt, ...)
{
	char msg[768];
	char line[SVC_LOG_LINE];
	SYSTEMTIME st;
	va_list ap;
	int pos = 0;
	int n;

	if (!g.ready || !g.q) return;
	if (level < SVC_LOG_ERROR || level > (int)g.level) return;

	msg[0] = 0;
	if (fmt) {
		va_start(ap, fmt);
		vsnprintf(msg, sizeof(msg), fmt, ap);
		va_end(ap);
	}
	msg[sizeof(msg) - 1] = 0;

	GetLocalTime(&st);
	n = sprintf(line, "%04d-%02d-%02d %02d:%02d:%02d.%03d [%s] [%s] ",
		(int)st.wYear, (int)st.wMonth, (int)st.wDay,
		(int)st.wHour, (int)st.wMinute, (int)st.wSecond, (int)st.wMilliseconds,
		level_name_(level), tag ? tag : "-");
	if (n < 0) n = 0;
	if (n >= (int)sizeof(line)) n = (int)sizeof(line) - 1;
	line[n] = 0;
	pos = n;
	append_str_(line, (int)sizeof(line), &pos, msg);
	append_str_(line, (int)sizeof(line), &pos, "\r\n");

	EnterCriticalSection(&g.lock);
	if (!g.ready || !g.q) {
		LeaveCriticalSection(&g.lock);
		return;
	}
	if (g.count >= SVC_LOG_SLOTS) {
		g.dropped++;
		LeaveCriticalSection(&g.lock);
		return;
	}
	{
		SvcLogItem *it = &g.q[g.tail];
		it->len = pos;
		memcpy(it->text, line, (size_t)pos);
		g.tail = (g.tail + 1) % SVC_LOG_SLOTS;
		g.count++;
		if (g.count == 1) SetEvent(g.dataEv);
	}
	LeaveCriticalSection(&g.lock);
}

int SvcLog_Dir(wchar_t *out, int cap)
{
	int n = 0;
	if (!out || cap <= 0) return 0;
	out[0] = 0;
	if (!g.lockInit) return 0;
	EnterCriticalSection(&g.lock);
	if (g.dir[0]) n = SvcW_Copy(out, cap, g.dir);
	LeaveCriticalSection(&g.lock);
	return n;
}

int SvcLog_FilePath(wchar_t *out, int cap)
{
	int n = 0;
	if (!out || cap <= 0) return 0;
	out[0] = 0;
	if (!g.lockInit) return 0;
	EnterCriticalSection(&g.lock);
	if (g.path[0]) n = SvcW_Copy(out, cap, g.path);
	LeaveCriticalSection(&g.lock);
	return n;
}

void SvcLog_EnableConsole(int enable)
{
	g.console = enable ? 1 : 0;
}
