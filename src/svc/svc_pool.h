/*
 * svc_pool.h - 子进程工作池: 固定 worker 数 + 退出检测/自动重启
 *
 * 由服务主循环驱动 (SvcHost 的 onTick 或自建定时器调用 SvcPool_Poll):
 *
 *   SvcPoolOptions po;
 *   SvcPoolOptions_Init(&po);
 *   po.proc.exe = L"...\\Worker.exe";
 *   po.proc.launch = SVC_PROC_ACTIVE_USER;
 *   po.workers = 4;
 *   SvcPool *pool = SvcPool_Create(&po);
 *   SvcPool_Start(pool);
 *   // 每个 tick: SvcPool_Poll(pool);
 *   // 退出: SvcPool_Stop(pool, 5000);
 */
#ifndef CUI_SVC_POOL_H
#define CUI_SVC_POOL_H

#include <windows.h>
#include "svc/svc_process.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SvcPool SvcPool;

typedef struct SvcPoolOptions {
	SvcProcOptions proc;     /* 每轮 spawn 的模板 (字符串需长期有效) */
	int workers;             /* >=1, 默认 1 */
	int restartDelayMs;      /* 退出后重启延迟, 默认 5000 */
	int maxRestarts;         /* 单 worker 重启上限, 0=不限 */
	void (*onSpawn)(void *user, int index, DWORD pid);
	void (*onExit)(void *user, int index, DWORD exitCode, int willRestart);
	void *user;
} SvcPoolOptions;

void SvcPoolOptions_Init(SvcPoolOptions *opt);

SvcPool *SvcPool_Create(const SvcPoolOptions *opt);
int      SvcPool_Start(SvcPool *p);          /* 启动全部 worker */
int      SvcPool_Spawn(SvcPool *p, int index);
void     SvcPool_Poll(SvcPool *p);           /* 主循环周期调用 */
void     SvcPool_Stop(SvcPool *p, DWORD graceMs);
void     SvcPool_Destroy(SvcPool *p);

int      SvcPool_Count(SvcPool *p);          /* worker 总数 */
int      SvcPool_Running(SvcPool *p);        /* 当前存活数 */
SvcProc *SvcPool_Worker(SvcPool *p, int index);

#ifdef __cplusplus
}
#endif

#endif /* CUI_SVC_POOL_H */
