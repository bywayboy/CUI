/*
 * file_test.c - 文件读取与监控 headless 断言 (0CRT 控制台)
 *
 * 覆盖: 打开/从尾打开 / 监控追加 / 截断 / 删除重建 (透明 REPLACED) /
 *       拉模式 Read + Seek / 打开失败错误回调.
 * 构建: build.cmd 产出 bin\cui_file_test.exe; 退出码 0=全通过。
 */
#include "net/ui_file.h"
#include "net/ui_net.h"
#include "log.h"

int sprintf(char *buf, const char *fmt, ...);
size_t strlen(const char *s);
void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
int memcmp(const void *a, const void *b, size_t n);

static int g_pass, g_fail;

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

/* ── 回调收集 ───────────────────────────────────────────────────────── */

typedef struct Sink {
	int opened;
	uint64_t openSize;
	int changed;          /* 出现过的 UI_FILE_F_* 位掩码 */
	uint64_t lastSize;
	char data[65536];
	int dataLen;
	uint64_t lastOff;
	int eofMarkers;
	int errors;
	int errCode;
} Sink;

static void cb_open_(void *u, uint64_t size)
{
	Sink *s = (Sink *)u;
	s->opened++;
	s->openSize = size;
}

static void cb_data_(void *u, const void *buf, int len, uint64_t off)
{
	Sink *s = (Sink *)u;
	if (len <= 0) { s->eofMarkers++; return; }
	if (s->dataLen + len <= (int)sizeof(s->data)) {
		memcpy(s->data + s->dataLen, buf, (size_t)len);
		s->dataLen += len;
	}
	s->lastOff = off;
}

static void cb_changed_(void *u, int flags, uint64_t size)
{
	Sink *s = (Sink *)u;
	s->changed |= flags;
	s->lastSize = size;
}

static void cb_error_(void *u, int err, const char *msg)
{
	Sink *s = (Sink *)u;
	s->errors++;
	s->errCode = err;
	if (msg && msg[0]) {
		char b_[240];
		sprintf(b_, "  error: %s\n", msg);
		out_(b_);
	}
}

static const UiFileCallbacks kCb = { cb_open_, cb_data_, cb_changed_, cb_error_ };

/* ── 等待 ───────────────────────────────────────────────────────────── */

static void pump_(int ms)
{
	uint64_t end = GetTickCount64() + (uint64_t)ms;
	while (GetTickCount64() < end)
		MsgWaitForMultipleObjectsEx(0, NULL, 20, QS_ALLINPUT, MWMO_ALERTABLE);
}

static int wait_for_(const int *cond, int ms)
{
	uint64_t end = GetTickCount64() + (uint64_t)ms;
	while (GetTickCount64() < end) {
		if (*cond) return 1;
		MsgWaitForMultipleObjectsEx(0, NULL, 20, QS_ALLINPUT, MWMO_ALERTABLE);
	}
	return *cond;
}

/* ── 文件工具 ───────────────────────────────────────────────────────── */

static HANDLE wopen_(const char *path, DWORD disp)
{
	return CreateFileA(path, GENERIC_WRITE,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		NULL, disp, 0, NULL);
}

static void append_(const char *path, const char *s)
{
	HANDLE h = wopen_(path, OPEN_ALWAYS);
	DWORD n = 0;
	if (h == INVALID_HANDLE_VALUE) return;
	SetFilePointer(h, 0, NULL, FILE_END);
	WriteFile(h, s, (DWORD)strlen(s), &n, NULL);
	CloseHandle(h);
}

static void truncate_(const char *path, int size)
{
	HANDLE h = wopen_(path, OPEN_EXISTING);
	if (h == INVALID_HANDLE_VALUE) return;
	SetFilePointer(h, size, NULL, FILE_BEGIN);
	SetEndOfFile(h);
	CloseHandle(h);
}

static void recreate_(const char *path, const char *content)
{
	DeleteFileA(path);
	append_(path, content);
}

/* ── 用例 ───────────────────────────────────────────────────────────── */

/* 监控: 追加 / 截断 / 删除重建 (透明替换) */
static void test_watch(void)
{
	char dir[512], path[512];
	static Sink s;
	UiNet *net;
	void *h;
	UiFileOptions opt;

	GetTempPathA(sizeof(dir), dir);
	sprintf(path, "%scui_file_test_%lu", dir, GetCurrentProcessId());
	CreateDirectoryA(path, NULL);
	sprintf(dir, "%s\\watch.log", path);
	append_(dir, "hello\n");

	net = UiNet_Create(NULL);
	CHECK(net != NULL);
	memset(&s, 0, sizeof(s));
	memset(&opt, 0, sizeof(opt));
	opt.watch = 1;
	opt.lifecycle = 1;
	h = UiFile_Open(net, dir, &opt, &kCb, &s);
	CHECK(h != NULL);

	CHECK(wait_for_(&s.opened, 5000));
	CHECK(s.openSize == 6);

	CHECK(wait_for_(&s.dataLen, 5000));
	CHECK(s.dataLen == 6 && memcmp(s.data, "hello\n", 6) == 0);

	/* 追加 */
	append_(dir, "world\n");
	{
		uint64_t end = GetTickCount64() + 5000;
		while (GetTickCount64() < end && s.dataLen < 12)
			MsgWaitForMultipleObjectsEx(0, NULL, 20, QS_ALLINPUT, MWMO_ALERTABLE);
	}
	CHECK(s.dataLen == 12 && memcmp(s.data + 6, "world\n", 6) == 0);
	CHECK(s.lastOff == 6);
	CHECK(s.changed & UI_FILE_F_APPEND);

	/* 截断到 3 字节: 从头重读 "hel" */
	truncate_(dir, 3);
	{
		uint64_t end = GetTickCount64() + 5000;
		while (GetTickCount64() < end && s.dataLen < 15)
			MsgWaitForMultipleObjectsEx(0, NULL, 20, QS_ALLINPUT, MWMO_ALERTABLE);
	}
	CHECK(s.changed & UI_FILE_F_TRUNCATED);
	CHECK(s.dataLen == 15 && memcmp(s.data + 12, "hel", 3) == 0);

	/* 删除重建: 旧句柄仍持有, 只应得到 REPLACED + 新内容 */
	recreate_(dir, "new\n");
	{
		uint64_t end = GetTickCount64() + 5000;
		while (GetTickCount64() < end && !(s.changed & UI_FILE_F_REPLACED))
			MsgWaitForMultipleObjectsEx(0, NULL, 20, QS_ALLINPUT, MWMO_ALERTABLE);
		/* 等新内容读完 */
		while (GetTickCount64() < end && s.dataLen < 19)
			MsgWaitForMultipleObjectsEx(0, NULL, 20, QS_ALLINPUT, MWMO_ALERTABLE);
	}
	CHECK(s.changed & UI_FILE_F_REPLACED);
	CHECK(s.dataLen == 19 && memcmp(s.data + 15, "new\n", 4) == 0);
	CHECK(s.errors == 0);

	UiFile_Close(h);
	pump_(100);
	UiNet_Destroy(net);

	DeleteFileA(dir);
	RemoveDirectoryA(path);
}

/* 拉模式: Read / EOF 标记 / Seek */
static void test_pull(void)
{
	char dir[512], path[512];
	static Sink s;
	UiNet *net;
	void *h;

	GetTempPathA(sizeof(dir), dir);
	sprintf(path, "%scui_file_test_%lu", dir, GetCurrentProcessId());
	CreateDirectoryA(path, NULL);
	sprintf(dir, "%s\\pull.log", path);
	append_(dir, "abcdef");

	net = UiNet_Create(NULL);
	CHECK(net != NULL);
	memset(&s, 0, sizeof(s));
	h = UiFile_Open(net, dir, NULL, &kCb, &s);
	CHECK(h != NULL);
	CHECK(wait_for_(&s.opened, 5000));

	/* 默认不监控: 不读就没有数据 */
	UiFile_Read(h, 0);
	{
		uint64_t end = GetTickCount64() + 5000;
		while (GetTickCount64() < end && s.dataLen < 6)
			MsgWaitForMultipleObjectsEx(0, NULL, 20, QS_ALLINPUT, MWMO_ALERTABLE);
	}
	CHECK(s.dataLen == 6 && memcmp(s.data, "abcdef", 6) == 0);

	/* 再要一次: 已到末尾, 得到 len=0 的末尾标记 */
	UiFile_Read(h, 0);
	CHECK(wait_for_(&s.eofMarkers, 5000));
	CHECK(s.eofMarkers == 1);

	/* Seek 回到 2, 读 2 字节 */
	CHECK(UiFile_Seek(h, 2) == 1);
	UiFile_Read(h, 2);
	{
		uint64_t end = GetTickCount64() + 5000;
		while (GetTickCount64() < end && s.dataLen < 8)
			MsgWaitForMultipleObjectsEx(0, NULL, 20, QS_ALLINPUT, MWMO_ALERTABLE);
	}
	CHECK(s.dataLen == 8 && memcmp(s.data + 6, "cd", 2) == 0);
	CHECK(s.lastOff == 2);

	UiFile_Close(h);
	pump_(100);
	UiNet_Destroy(net);

	DeleteFileA(dir);
	RemoveDirectoryA(path);
}

/* 从尾打开: 只读之后的追加 */
static void test_from_end(void)
{
	char dir[512], path[512];
	static Sink s;
	UiNet *net;
	void *h;
	UiFileOptions opt;

	GetTempPathA(sizeof(dir), dir);
	sprintf(path, "%scui_file_test_%lu", dir, GetCurrentProcessId());
	CreateDirectoryA(path, NULL);
	sprintf(dir, "%s\\tail.log", path);
	append_(dir, "old");

	net = UiNet_Create(NULL);
	CHECK(net != NULL);
	memset(&s, 0, sizeof(s));
	memset(&opt, 0, sizeof(opt));
	opt.watch = 1;
	opt.fromEnd = 1;
	h = UiFile_Open(net, dir, &opt, &kCb, &s);
	CHECK(h != NULL);
	CHECK(wait_for_(&s.opened, 5000));
	CHECK(s.openSize == 3);
	pump_(300);
	CHECK(s.dataLen == 0);            /* 旧内容不推送 */

	append_(dir, "new");
	{
		uint64_t end = GetTickCount64() + 5000;
		while (GetTickCount64() < end && s.dataLen < 3)
			MsgWaitForMultipleObjectsEx(0, NULL, 20, QS_ALLINPUT, MWMO_ALERTABLE);
	}
	CHECK(s.dataLen == 3 && memcmp(s.data, "new", 3) == 0);
	CHECK(s.lastOff == 3);
	CHECK(s.changed & UI_FILE_F_APPEND);

	UiFile_Close(h);
	pump_(100);
	UiNet_Destroy(net);

	DeleteFileA(dir);
	RemoveDirectoryA(path);
}

/* 打开目录: 必须报致命错误, 句柄状态变为失败 */
static void test_error(void)
{
	char dir[512];
	static Sink s;
	UiNet *net;
	void *h;

	GetTempPathA(sizeof(dir), dir);
	sprintf(dir + strlen(dir), "cui_file_test_dir");
	CreateDirectoryA(dir, NULL);

	net = UiNet_Create(NULL);
	CHECK(net != NULL);
	memset(&s, 0, sizeof(s));
	h = UiFile_Open(net, dir, NULL, &kCb, &s);
	CHECK(h != NULL);                 /* 句柄先返回, 错误经回调 */
	CHECK(wait_for_(&s.errors, 5000));
	CHECK(s.opened == 0);
	CHECK(UiFile_State(h) == 2);
	CHECK(s.errCode == UI_NET_E_PARAM);
	CHECK(UiFile_Read(h, 0) == 0);   /* 失败后拒绝读 */

	UiFile_Close(h);
	pump_(100);
	UiNet_Destroy(net);

	RemoveDirectoryA(dir);
}

void __stdcall startup(void)
{
	char line[128];

	test_watch();
	test_pull();
	test_from_end();
	test_error();
	sprintf(line, "file_test: %d passed, %d failed\n", g_pass, g_fail);
	out_(line);
	ExitProcess(g_fail ? 1u : 0u);
}
