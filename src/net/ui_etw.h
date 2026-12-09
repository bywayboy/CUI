/*
 * ui_etw.h - CUI 进程启停事件 (ETW / NT Kernel Logger)
 *
 * 线程规则与 ui_net.h 相同:
 *   - UiEtw_* 只能在 GUI 线程调用;
 *   - 所有回调都在 GUI 线程执行 (IO 线程经 APC 归位);
 *   - GUI 线程必须进入 alertable 等待才能收到回调;
 *   - 回调里不得调用 UiNet_Destroy, 可调用 UiEtw_Close.
 *
 * 机制: 打开系统唯一的 "NT Kernel Logger" 实时会话 (EVENT_TRACE_FLAG_PROCESS),
 *       专用消费线程跑 ProcessTrace, 事件打包后经 IOCP 回投给 IO 线程,
 *       再由 APC 归位到 GUI 线程。会话已被其他工具启动时只消费不停止。
 *
 * 限制:
 *   - 需要管理员权限 (StartTrace 失败会经 error 回调报告);
 *   - NT Kernel Logger 全系统唯一; 全进程同时间只允许一个 UiEtw_Open,
 *     第二个返回 error(UI_NET_E_LIMIT);
 *   - 只解析 x64 经典 Process 事件; 时区为文件时间 (100ns since 1601).
 */
#ifndef CUI_UI_ETW_H
#define CUI_UI_ETW_H

#include <stdint.h>
#include "net/ui_net.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
	UI_ETW_MODE_KERNEL = 0   /* NT Kernel Logger (当前唯一模式) */
};

typedef struct UiEtwProc {
	uint32_t pid;
	uint32_t parentPid;   /* 仅启动事件有效, 退出事件为 0 */
	int      start;       /* 1=启动 0=退出 */
	uint64_t time100ns;   /* 事件时间戳 (FILETIME 基准) */
} UiEtwProc;

typedef struct UiEtwCallbacks {
	/* 会话就绪; attached=1 表示复用了别人已启动的 NT Kernel Logger */
	void (*opened)(void *user, int mode, int attached);
	void (*proc)(void *user, const UiEtwProc *p);
	/* 终态: 之后不再有事件 (启动失败/会话被宿主停止) */
	void (*error)(void *user, int err, const char *msg);
} UiEtwCallbacks;

typedef struct UiEtwOptions {
	int mode;     /* UI_ETW_MODE_*; 默认 KERNEL */
	int ownStop;  /* 1=允许停止已存在的 KLogger 并以本进程标志重建; 默认 0 */
} UiEtwOptions;

/* 打开成功也会立即返回句柄; 失败经 error 回调 (与 UiWs_Open 一致)。 */
void *UiEtw_Open(UiNet *net, const UiEtwOptions *opt,
	const UiEtwCallbacks *cb, void *user);

/* 幂等; 返回后该句柄不再有回调。 */
void UiEtw_Close(void *h);

/* 0=待打开 1=就绪 2=失败 3=已关闭 */
int UiEtw_State(void *h);

#ifdef __cplusplus
}
#endif

#endif /* CUI_UI_ETW_H */
