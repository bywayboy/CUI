/*
 * svc_pool.c - worker 进程池
 */
#include "svc/svc_pool.h"
#include "svc/svc_util.h"

#include <string.h>

void *calloc(size_t n, size_t sz);
void free(void *p);

typedef struct PoolWorker {
	SvcProc *proc;
	int  want;            /* 1 = 应处于运行状态 */
	int  restarts;        /* 累计重启次数 (含启动失败) */
	uint64_t nextMs;      /* 0 = 立即; 否则等到该时刻再 spawn */
} PoolWorker;

struct SvcPool {
	SvcPoolOptions opt;
	PoolWorker *w;
	int count;
	int stopping;
};

void SvcPoolOptions_Init(SvcPoolOptions *opt)
{
	if (!opt) return;
	memset(opt, 0, sizeof(*opt));
	SvcProcOptions_Init(&opt->proc);
	opt->workers = 1;
	opt->restartDelayMs = 5000;
}

SvcPool *SvcPool_Create(const SvcPoolOptions *opt)
{
	SvcPool *p;
	int n;

	if (!opt || !opt->proc.exe || !opt->proc.exe[0]) return NULL;
	n = opt->workers > 0 ? opt->workers : 1;
	p = (SvcPool *)calloc(1, sizeof(SvcPool));
	if (!p) return NULL;
	p->w = (PoolWorker *)calloc((size_t)n, sizeof(PoolWorker));
	if (!p->w) {
		free(p);
		return NULL;
	}
	p->opt = *opt;
	p->opt.workers = n;
	if (p->opt.restartDelayMs <= 0) p->opt.restartDelayMs = 5000;
	p->count = n;
	return p;
}

static int pool_spawn_(SvcPool *p, int index)
{
	PoolWorker *w;
	SvcProc *proc;
	int err = 0;

	if (!p || index < 0 || index >= p->count) return 0;
	w = &p->w[index];
	proc = SvcProc_Start(&p->opt.proc, &err);
	w->restarts++;
	if (!proc) {
		w->nextMs = Svc_NowMs() + (uint64_t)p->opt.restartDelayMs;
		if (p->opt.maxRestarts > 0 && w->restarts >= p->opt.maxRestarts)
			w->want = 0;
		return err ? err : 1;
	}
	w->proc = proc;
	w->nextMs = 0;
	if (p->opt.onSpawn)
		p->opt.onSpawn(p->opt.user, index, SvcProc_Pid(proc));
	return 0;
}

int SvcPool_Spawn(SvcPool *p, int index)
{
	if (!p || index < 0 || index >= p->count) return 0;
	p->w[index].want = 1;
	return pool_spawn_(p, index);
}

int SvcPool_Start(SvcPool *p)
{
	int i;
	int ok = 0;

	if (!p) return 0;
	p->stopping = 0;
	for (i = 0; i < p->count; i++) {
		p->w[i].want = 1;
		p->w[i].nextMs = 0;
		if (pool_spawn_(p, i) == 0) ok++;
	}
	return ok;
}

void SvcPool_Poll(SvcPool *p)
{
	uint64_t now;
	int i;

	if (!p || p->stopping) return;
	now = Svc_NowMs();
	for (i = 0; i < p->count; i++) {
		PoolWorker *w = &p->w[i];
		DWORD code = 0;

		if (w->proc) {
			if (!SvcProc_ExitCode(w->proc, &code)) continue;
			SvcProc_Free(w->proc);
			w->proc = NULL;
			if (p->opt.maxRestarts > 0 && w->restarts >= p->opt.maxRestarts)
				w->want = 0;
			if (p->opt.onExit)
				p->opt.onExit(p->opt.user, i, code, w->want);
			if (w->want)
				w->nextMs = now + (uint64_t)p->opt.restartDelayMs;
		}
		if (!w->proc && w->want && now >= w->nextMs)
			pool_spawn_(p, i);
	}
}

int SvcPool_Count(SvcPool *p)
{
	return p ? p->count : 0;
}

int SvcPool_Running(SvcPool *p)
{
	int i;
	int n = 0;

	if (!p) return 0;
	for (i = 0; i < p->count; i++) {
		if (p->w[i].proc && SvcProc_Alive(p->w[i].proc)) n++;
	}
	return n;
}

SvcProc *SvcPool_Worker(SvcPool *p, int index)
{
	if (!p || index < 0 || index >= p->count) return NULL;
	return p->w[index].proc;
}

void SvcPool_Stop(SvcPool *p, DWORD graceMs)
{
	int i;

	if (!p) return;
	p->stopping = 1;
	for (i = 0; i < p->count; i++) {
		PoolWorker *w = &p->w[i];
		w->want = 0;
		w->nextMs = 0;
		if (!w->proc) continue;
		if (SvcProc_Alive(w->proc))
			SvcProc_Terminate(w->proc, 0, graceMs);
		SvcProc_Free(w->proc);
		w->proc = NULL;
	}
}

void SvcPool_Destroy(SvcPool *p)
{
	if (!p) return;
	if (!p->stopping) SvcPool_Stop(p, 3000);
	if (p->w) free(p->w);
	free(p);
}
