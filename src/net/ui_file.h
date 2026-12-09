/*
 * ui_file.h - CUI 文件读取与变化监控
 *
 * 线程规则与 ui_net.h 相同:
 *   - UiFile_* 只能在 GUI 线程调用;
 *   - 所有回调都在 GUI 线程执行 (IO 线程经 APC 归位);
 *   - GUI 线程必须进入 alertable 等待才能收到回调;
 *   - 回调里不得调用 UiNet_Destroy, 可调用 UiFile_Close.
 *
 * 详细设计与代价见 docs/CUI-文件监控-设计方案.md
 */
#ifndef CUI_UI_FILE_H
#define CUI_UI_FILE_H

#include <stdint.h>
#include "net/ui_net.h"

#ifdef __cplusplus
extern "C" {
#endif

/* changed 事件的 flags */
enum {
	UI_FILE_F_APPEND    = 1 << 0,  /* 文件增长 (常规追加) */
	UI_FILE_F_TRUNCATED = 1 << 1,  /* 同一文件被截断, 已从头重读 */
	UI_FILE_F_REPLACED  = 1 << 2,  /* 删除/改名重建, 已切到新文件 */
	UI_FILE_F_GONE      = 1 << 3,  /* 文件消失 (旧句柄仍持有, 等待重建) */
	UI_FILE_F_RESYNC    = 1 << 4   /* 通知缓冲溢出, 已按文件大小全量对账 */
};

typedef struct UiFileCallbacks {
	void (*opened)(void *user, uint64_t size);
	/* len=0 表示拉模式已到当前文件末尾, offset 即末尾位置 */
	void (*data)(void *user, const void *buf, int len, uint64_t offset);
	/* 一个通知批次内先 changed 后 data; size 为当前已知大小 */
	void (*changed)(void *user, int flags, uint64_t size);
	/* 终态: 之后不再有事件 */
	void (*error)(void *user, int err, const char *msg);
} UiFileCallbacks;

typedef struct UiFileOptions {
	int fromEnd;    /* 1=定位到文件尾, 只关注之后追加; 默认 0 (开头) */
	int watch;      /* 1=打开即监控; 默认 0, 可用 UiFile_Watch 后开 */
	int chunk;      /* 单次读取上限, 默认 64KB, 夹在 4KB..1MB */
	int lifecycle;  /* 1=报告 GONE/RESYNC; 默认 0 */
} UiFileOptions;

/* 打开成功也会立即返回句柄; 打开失败经 error 回调 (与 UiWs_Open 一致)。
 * net=NULL 或 path 为空返回 NULL。 */
void *UiFile_Open(UiNet *net, const char *path, const UiFileOptions *opt,
	const UiFileCallbacks *cb, void *user);

/* 拉模式: 请求最多 maxBytes (<=0 用 chunk) 的增量读取;
 * 结果经 data 回调, 无新数据时回 data(len=0)。返回 1=已受理。 */
int UiFile_Read(void *h, int maxBytes);

/* 从 offset 继续; 在途读取的数据作废。返回 1=已受理。 */
int UiFile_Seek(void *h, uint64_t offset);

/* 运行期开关监控; 开启后会立即补读已有内容。返回 1=已受理。 */
int UiFile_Watch(void *h, int enable);

/* 幂等; 返回后该句柄不再有回调。 */
void UiFile_Close(void *h);

/* 0=待打开 1=就绪 2=失败 3=已关闭 */
int UiFile_State(void *h);

#ifdef __cplusplus
}
#endif

#endif /* CUI_UI_FILE_H */
