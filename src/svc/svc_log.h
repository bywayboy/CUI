/*
 * svc_log.h - Windows 服务异步日志 (0CRT)
 *
 * 设计:
 *   - 调用线程只做格式化 + 入有界队列, 磁盘/控制台 IO 在独立写线程;
 *   - 目录可选 exe\logs、%ProgramData%\<ServiceName>\logs 或自定义目录;
 *   - 单文件按大小轮转, 历史文件按 maxFiles 清理;
 *   - 队列满时丢日志并计数, 不阻塞业务线程。
 *
 * 用法:
 *   SvcLogConfig cfg = {0};
 *   cfg.serviceName = L"MyService";
 *   cfg.dir = SVC_LOG_DIR_PROGRAMDATA;
 *   SvcLog_Init(&cfg);
 *   SvcLog_Write(SVC_LOG_INFO, "main", "started pid=%d", GetCurrentProcessId());
 *   SvcLog_Shutdown();
 */
#ifndef CUI_SVC_LOG_H
#define CUI_SVC_LOG_H

#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
	SVC_LOG_NONE = 0,
	SVC_LOG_ERROR = 1,
	SVC_LOG_WARN = 2,
	SVC_LOG_INFO = 3,
	SVC_LOG_DEBUG = 4,
	SVC_LOG_TRACE = 5
};

typedef enum SvcLogDir {
	SVC_LOG_DIR_EXE = 0,       /* <exe>\logs */
	SVC_LOG_DIR_PROGRAMDATA = 1, /* %ProgramData%\<ServiceName>\logs */
	SVC_LOG_DIR_CUSTOM = 2     /* cfg.customDir 原样使用 */
} SvcLogDir;

typedef struct SvcLogConfig {
	const wchar_t *serviceName; /* ProgramData 子目录名; NULL=exe 文件名 */
	SvcLogDir dir;
	const wchar_t *customDir;   /* SVC_LOG_DIR_CUSTOM 时的完整日志目录 */
	int level;                  /* SVC_LOG_*; 默认 INFO */
	int maxBytes;               /* 单文件上限, <=0 用 16 MiB */
	int maxFiles;               /* 轮转文件保留数, <=0 用 7 */
	int console;                /* 1=同时写 stdout */
	int debugOutput;            /* 1=同时 OutputDebugStringA */
	int fallbackToExe;          /* 目标目录创建失败时回退 exe\logs, 默认 1 */
} SvcLogConfig;

/* 0=成功; 已初始化或线程/文件创建失败返回非 0。 */
int  SvcLog_Init(const SvcLogConfig *cfg);
void SvcLog_Shutdown(void);
int  SvcLog_Ready(void);

void SvcLog_SetLevel(int level);
int  SvcLog_Level(void);

/* 任意线程可调; 未 Init、级别不够或队列满时直接返回。 */
void SvcLog_Write(int level, const char *tag, const char *fmt, ...);

/* 把当前队列尽量写完; 返回 1=已排空, 0=超时/未初始化。 */
int  SvcLog_Flush(DWORD timeoutMs);

int  SvcLog_Dir(wchar_t *out, int cap);
int  SvcLog_FilePath(wchar_t *out, int cap);
void SvcLog_EnableConsole(int enable);

#ifdef __cplusplus
}
#endif

#endif /* CUI_SVC_LOG_H */
