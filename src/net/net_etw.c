/*
 * net_etw.c - 进程启停事件 (ETW / NT Kernel Logger) 接入 IOCP
 *
 * 机制:
 *   1. IO 线程上 StartTraceW("NT Kernel Logger", EVENT_TRACE_FLAG_PROCESS);
 *      会话已被他人持有 (183) 时只消费不停止, 并校验对方启用了进程事件;
 *   2. 专用消费线程 OpenTrace + ProcessTrace(REAL_TIME); 经典回调按
 *      GUID + Class.Type 过滤, PID 取 MOF[8] (Header.ProcessId 对启动事件
 *      是父进程, 不能用);
 *   3. 回调只打包 NetEtwPkt 并 PostQueuedCompletionStatus 回 IOCP,
 *      IO 线程在完成派发里转成 NetEv, 经 APC 归位 GUI 线程;
 *   4. 停止时先置 running=0, 再用 opened 事件握手, ControlTrace(STOP)
 *      + CloseTrace 解除 ProcessTrace 阻塞, 最后 join 消费线程。
 *
 * 限制: 需要管理员; NT Kernel Logger 全系统唯一, 全进程只开一个会话。
 * 设计文档: docs/CUI-ETW-设计方案.md
 */
#include "net/net_internal.h"
#include "log.h"

#include <evntrace.h>
#include <evntcons.h>

void *malloc(size_t sz);
void *calloc(size_t n, size_t sz);
void free(void *p);
void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
int sprintf(char *buf, const char *fmt, ...);

#define E_KLOGGER L"NT Kernel Logger"

/* 经典内核进程事件 {3D6FA8D0-FE05-11D0-9DDA-00C04FD7BA7C} */
static const GUID kProcGuid = {
	0x3D6FA8D0, 0xFE05, 0x11D0,
	{ 0x9D, 0xDA, 0x00, 0xC0, 0x4F, 0xD7, 0xBA, 0x7C }
};

/* ── 命令 / 事件载荷 ────────────────────────────────────────────────── */

typedef struct NetEtwCmd {
	int mode;
	int ownStop;
} NetEtwCmd;

enum {
	ETW_PKT_OPENED = 1,
	ETW_PKT_PROC,
	ETW_PKT_ERROR
};

typedef struct NetEtwPkt {
	uint64_t id;
	int type;
	int mode;
	int attached;
	int start;
	int err;
	uint32_t pid;
	uint32_t parent;
	uint64_t time100ns;
	char msg[160];
} NetEtwPkt;

/* ── IO 侧状态 ──────────────────────────────────────────────────────── */

struct NetEtw {
	uint64_t id;
	NetIo *io;
	ULONG64 session;      /* StartTrace 句柄; 0=复用他人会话, 不停止 */
	ULONG64 consumer;     /* OpenTrace 句柄 */
	HANDLE thread;
	HANDLE opened;        /* 消费线程 OpenTrace 结束 (成功或失败) 后置位 */
	volatile LONG running;
	int mode;
	int attached;
	int ownStop;
	volatile LONG64 delivered;
	volatile LONG64 dropped;
};

/* 全进程唯一: NT Kernel Logger 本身就是系统唯一资源 */
static NetEtw *volatile g_etwGlobal;

/* ── 会话属性 ───────────────────────────────────────────────────────── */

static EVENT_TRACE_PROPERTIES *e_props_(void)
{
	ULONG size = sizeof(EVENT_TRACE_PROPERTIES) + sizeof(WCHAR) * 256;
	EVENT_TRACE_PROPERTIES *p =
		(EVENT_TRACE_PROPERTIES *)calloc(1, size);
	if (!p) return NULL;
	p->Wnode.BufferSize = size;
	p->Wnode.ClientContext = 1;             /* QPC */
	p->Wnode.Flags = WNODE_FLAG_TRACED_GUID;
	p->LogFileMode = EVENT_TRACE_REAL_TIME_MODE;
	p->FlushTimer = 1;
	p->LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
	lstrcpynW((LPWSTR)((PBYTE)p + p->LoggerNameOffset), E_KLOGGER, 256);
	return p;
}

/* session=0 时按名字停止 (用于 ownStop 抢占重建) */
static void e_stop_session_(ULONG64 session)
{
	EVENT_TRACE_PROPERTIES *p = e_props_();
	if (!p) return;
	ControlTraceW(session, session ? NULL : E_KLOGGER, p,
		EVENT_TRACE_CONTROL_STOP);
	free(p);
}

/* 查询现有 NT Kernel Logger 的 EnableFlags; 1=查询成功 */
static int e_query_flags_(ULONG *flags)
{
	EVENT_TRACE_PROPERTIES *p = e_props_();
	ULONG st;

	if (!p) return 0;
	st = ControlTraceW(0, E_KLOGGER, p, EVENT_TRACE_CONTROL_QUERY);
	if (st == ERROR_SUCCESS && flags) *flags = p->EnableFlags;
	free(p);
	return st == ERROR_SUCCESS;
}

static void e_release_(NetEtw *e)
{
	InterlockedCompareExchangePointer((PVOID volatile *)&g_etwGlobal,
		NULL, e);
}

/* 停止会话 + 收线程。返回 1=线程已收 (可 free), 0=线程超时 (调用方必须泄漏)。 */
static int e_stop_(NetEtw *e)
{
	int joined = 1;

	InterlockedExchange(&e->running, 0);
	/* 线程没起来 (创建失败) 时没人会置 opened, 不能等 */
	if (e->thread && e->opened) WaitForSingleObject(e->opened, 5000);
	if (e->session) {
		e_stop_session_(e->session);
		e->session = 0;
	}
	if (e->consumer) {
		CloseTrace(e->consumer);         /* 解除 ProcessTrace 阻塞 */
		e->consumer = 0;
	}
	if (e->thread) {
		if (WaitForSingleObject(e->thread, 5000) == WAIT_OBJECT_0)
			CloseHandle(e->thread);
		else
			joined = 0;
		e->thread = NULL;
	}
	if (joined && e->opened) {
		CloseHandle(e->opened);
		e->opened = NULL;
	}
	if (e->io && e->io->etw == e) e->io->etw = NULL;
	e_release_(e);
	return joined;
}

/* ── 事件投递 (消费线程) ────────────────────────────────────────────── */

static void e_post_pkt_(NetEtw *e, NetEtwPkt *p)
{
	NetOp *op;

	if (!p) return;
	if (!InterlockedCompareExchange(&e->running, 1, 1)) {
		free(p);
		return;
	}
	op = (NetOp *)calloc(1, sizeof(NetOp));
	if (!op) {
		free(p);
		InterlockedIncrement64(&e->dropped);
		return;
	}
	op->kind = NET_OP_ETW_EVENT;
	op->buf = (char *)p;
	op->bufCap = (int)sizeof(NetEtwPkt);
	if (!PostQueuedCompletionStatus(e->io->iocp, 0, 0, (OVERLAPPED *)op)) {
		free(p);
		free(op);
		InterlockedIncrement64(&e->dropped);
	}
}

static void e_post_open_(NetEtw *e)
{
	NetEtwPkt *p = (NetEtwPkt *)calloc(1, sizeof(NetEtwPkt));
	if (!p) return;
	p->id = e->id;
	p->type = ETW_PKT_OPENED;
	p->mode = e->mode;
	p->attached = e->attached;
	e_post_pkt_(e, p);
}

static void e_post_error_(NetEtw *e, int err, const char *msg)
{
	NetEtwPkt *p = (NetEtwPkt *)calloc(1, sizeof(NetEtwPkt));
	if (!p) return;
	p->id = e->id;
	p->type = ETW_PKT_ERROR;
	p->err = err;
	Net_StrCopy(p->msg, (int)sizeof(p->msg), msg ? msg : "");
	e_post_pkt_(e, p);
}

/* ── 消费线程回调 ───────────────────────────────────────────────────── */

static VOID WINAPI e_on_classic_(PEVENT_TRACE ev)
{
	NetEtw *e = g_etwGlobal;
	NetEtwPkt *p;
	ULONG pid, parent = 0;
	int type;

	if (!e || !ev) return;
	if (!InterlockedCompareExchange(&e->running, 1, 1)) return;
	type = (int)ev->Header.Class.Type;
	if (type != 1 && type != 2) return;
	if (memcmp(&ev->Header.Guid, &kProcGuid, sizeof(GUID)) != 0) return;

	pid = ev->Header.ProcessId;
	if (ev->MofData && ev->MofLength >= 12)
		pid = *(const ULONG *)((const BYTE *)ev->MofData + 8);
	if (!pid) return;
	if (type == 1 && ev->MofData && ev->MofLength >= 16)
		parent = *(const ULONG *)((const BYTE *)ev->MofData + 12);

	p = (NetEtwPkt *)calloc(1, sizeof(NetEtwPkt));
	if (!p) {
		InterlockedIncrement64(&e->dropped);
		return;
	}
	p->id = e->id;
	p->type = ETW_PKT_PROC;
	p->start = (type == 1);
	p->pid = pid;
	p->parent = parent;
	p->time100ns = (uint64_t)ev->Header.TimeStamp.QuadPart;
	e_post_pkt_(e, p);
}

static DWORD WINAPI e_thread_(LPVOID param)
{
	NetEtw *e = (NetEtw *)param;
	EVENT_TRACE_LOGFILEW lf;
	ULONG64 h;
	ULONG st;

	memset(&lf, 0, sizeof(lf));
	lf.LoggerName = (LPWSTR)E_KLOGGER;
	lf.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME;
	lf.EventCallback = e_on_classic_;

	h = OpenTraceW(&lf);
	if (h == INVALID_PROCESSTRACE_HANDLE || h == 0) {
		e_post_error_(e, UI_NET_E_ETW, "OpenTrace failed");
		SetEvent(e->opened);
		return 1;
	}
	e->consumer = h;
	SetEvent(e->opened);
	e_post_open_(e);

	if (InterlockedCompareExchange(&e->running, 1, 1)) {
		st = ProcessTrace(&h, 1, NULL, NULL);
		(void)st;
		if (InterlockedCompareExchange(&e->running, 1, 1))
			e_post_error_(e, UI_NET_E_CLOSED, "trace session ended");
	}
	return 0;
}

/* ── 事件 → NetEv (IO 线程) ─────────────────────────────────────────── */

static void e_emit_open_(NetIo *io, uint64_t id, int mode, int attached)
{
	NetEv *ev = net_ev_new(io->owner, NET_EV_ETW_OPENED, id);
	if (!ev) return;
	ev->code = mode;
	ev->connId = attached ? 1 : 0;
	net_post(io, ev);
}

static void e_emit_proc_(NetIo *io, uint64_t id, const NetEtwPkt *p)
{
	NetEv *ev = net_ev_new(io->owner, NET_EV_ETW_PROC, id);
	NetEtwPkt *c;

	if (!ev) return;
	c = (NetEtwPkt *)calloc(1, sizeof(NetEtwPkt));
	if (!c) { net_ev_free(ev); return; }
	*c = *p;
	ev->p = c;
	net_post(io, ev);
}

static void e_emit_error_id_(NetIo *io, uint64_t id, int err,
	const char *msg, int fatal)
{
	NetEv *ev = net_ev_new(io->owner, NET_EV_ETW_ERROR, id);
	if (!ev) return;
	ev->code = err;
	ev->connId = fatal ? 1 : 0;
	Net_StrCopy(ev->reason, (int)sizeof(ev->reason), msg ? msg : "");
	net_post(io, ev);
}

/* ── 命令 (IO 线程) ─────────────────────────────────────────────────── */

static void e_cmd_open_(NetIo *io, uint64_t id, NetEtwCmd *a)
{
	NetEtw *e;
	EVENT_TRACE_PROPERTIES *p;
	ULONG st;
	ULONG64 session = 0;
	ULONG flags = 0;
	int attached = 0;
	int mode;
	int ownStop;
	char msg[160];

	mode = a ? a->mode : UI_ETW_MODE_KERNEL;
	ownStop = a ? (a->ownStop ? 1 : 0) : 0;
	if (mode != UI_ETW_MODE_KERNEL) {
		e_emit_error_id_(io, id, UI_NET_E_PARAM, "unsupported etw mode", 1);
		return;
	}

	e = (NetEtw *)calloc(1, sizeof(NetEtw));
	if (!e) { e_emit_error_id_(io, id, UI_NET_E_OOM, "oom", 1); return; }
	e->id = id;
	e->io = io;
	e->mode = mode;
	e->ownStop = ownStop;

	if (InterlockedCompareExchangePointer((PVOID volatile *)&g_etwGlobal,
			e, NULL) != NULL) {
		free(e);
		e_emit_error_id_(io, id, UI_NET_E_LIMIT,
			"etw session already open in this process", 1);
		return;
	}

	p = e_props_();
	if (!p) {
		e_release_(e);
		free(e);
		e_emit_error_id_(io, id, UI_NET_E_OOM, "oom", 1);
		return;
	}
	p->EnableFlags = EVENT_TRACE_FLAG_PROCESS;
	st = StartTraceW(&session, E_KLOGGER, p);
	free(p);

	if (st == ERROR_ALREADY_EXISTS && ownStop) {
		e_stop_session_(0);
		p = e_props_();
		if (p) {
			p->EnableFlags = EVENT_TRACE_FLAG_PROCESS;
			st = StartTraceW(&session, E_KLOGGER, p);
			free(p);
		} else {
			st = ERROR_NOT_ENOUGH_MEMORY;
		}
	}
	if (st == ERROR_ALREADY_EXISTS) {
		/* 会话被其他工具持有: 只消费; 但必须确认对方开了进程事件 */
		if (!e_query_flags_(&flags) ||
		    !(flags & EVENT_TRACE_FLAG_PROCESS)) {
			e_release_(e);
			free(e);
			e_emit_error_id_(io, id, UI_NET_E_ETW,
				"NT Kernel Logger held without process flag", 1);
			return;
		}
		attached = 1;
		session = 0;
		st = ERROR_SUCCESS;
	}
	if (st != ERROR_SUCCESS) {
		e_release_(e);
		free(e);
		if (st == ERROR_ACCESS_DENIED || st == ERROR_PRIVILEGE_NOT_HELD)
			e_emit_error_id_(io, id, UI_NET_E_ETW,
				"need administrator rights", 1);
		else {
			sprintf(msg, "StartTrace failed %lu", (unsigned long)st);
			e_emit_error_id_(io, id, UI_NET_E_ETW, msg, 1);
		}
		return;
	}

	e->session = session;
	e->attached = attached;
	e->opened = CreateEventW(NULL, TRUE, FALSE, NULL);
	if (!e->opened) {
		if (e->session) { e_stop_session_(e->session); e->session = 0; }
		e_release_(e);
		free(e);
		e_emit_error_id_(io, id, UI_NET_E_OOM, "oom", 1);
		return;
	}
	InterlockedExchange(&e->running, 1);
	e->thread = CreateThread(NULL, 0, e_thread_, e, 0, NULL);
	if (!e->thread) {
		e_stop_(e);
		free(e);
		e_emit_error_id_(io, id, UI_NET_E_ETW, "CreateThread failed", 1);
		return;
	}
	io->etw = e;
}

static void e_cmd_close_(NetIo *io, uint64_t id)
{
	NetEtw *e = io->etw;

	if (!e || e->id != id) return;
	if (e_stop_(e)) free(e);
}

static void net_etw_on_cmd(NetIo *io, NetCmd *c)
{
	NetEtwCmd *a = (NetEtwCmd *)c->p;

	switch (c->type) {
	case NET_CMD_ETW_OPEN:  e_cmd_open_(io, c->id, a); break;
	case NET_CMD_ETW_CLOSE: e_cmd_close_(io, c->id); break;
	default: break;
	}
}

static void net_etw_cmd_free(NetCmd *c)
{
	if (c->p) {
		free(c->p);
		c->p = NULL;
	}
}

/* ── 完成派发 (IO 线程) ─────────────────────────────────────────────── */

static void net_etw_on_completion(NetIo *io, NetOp *op, DWORD bytes, DWORD st)
{
	NetEtwPkt *pk = (NetEtwPkt *)op->buf;
	NetEtw *e = io->etw;

	(void)bytes;
	(void)st;
	if (pk) {
		if (e && e->id == pk->id && pk->type != ETW_PKT_ERROR) {
			InterlockedIncrement64(&e->delivered);
			if (pk->type == ETW_PKT_OPENED)
				e_emit_open_(io, pk->id, pk->mode, pk->attached);
			else if (pk->type == ETW_PKT_PROC)
				e_emit_proc_(io, pk->id, pk);
		} else if (e && e->id == pk->id) {
			/* 终态: 先投递错误, 再收会话, 允许用户重新打开 */
			InterlockedIncrement64(&e->delivered);
			e_emit_error_id_(io, pk->id, pk->err, pk->msg, 1);
			if (e_stop_(e)) free(e);
		} else if (e) {
			InterlockedIncrement64(&e->dropped);
		}
		free(pk);
	}
	free(op);
}

static void net_etw_cleanup_op(NetOp *op)
{
	if (op && op->buf) {
		free(op->buf);
		op->buf = NULL;
	}
}

static void net_etw_cancel_all(NetIo *io)
{
	NetEtw *e = io->etw;

	if (!e) return;
	io->etw = NULL;
	if (e_stop_(e)) free(e);
}

static void net_etw_free_all(NetIo *io)
{
	NetEtw *e = io->etw;

	if (!e) return;
	io->etw = NULL;
	if (e_stop_(e)) free(e);
}

/* ── GUI 侧 ─────────────────────────────────────────────────────────── */

static UiEtwH *e_h_find_(UiNet *net, uint64_t id)
{
	UiEtwH *h;
	for (h = net->etwList; h; h = h->next)
		if (h->id == id) return h;
	return NULL;
}

static void e_h_unlink_(UiNet *net, UiEtwH *h)
{
	UiEtwH **pp;
	for (pp = &net->etwList; *pp; pp = &(*pp)->next) {
		if (*pp == h) { *pp = h->next; return; }
	}
}

static int net_etw_gui_dispatch(UiNet *net, NetEv *ev)
{
	UiEtwH *h = e_h_find_(net, ev->id);

	if (!h || h->state == 3) return 1;   /* 已关闭: 吞掉 */
	switch (ev->type) {
	case NET_EV_ETW_OPENED:
		h->state = 1;
		if (h->cb.opened)
			h->cb.opened(h->user, ev->code, (int)ev->connId);
		break;
	case NET_EV_ETW_PROC: {
		NetEtwPkt *p = (NetEtwPkt *)ev->p;
		UiEtwProc pr;
		ev->p = NULL;
		if (p) {
			pr.pid = p->pid;
			pr.parentPid = p->parent;
			pr.start = p->start;
			pr.time100ns = p->time100ns;
			free(p);
			if (h->cb.proc) h->cb.proc(h->user, &pr);
		}
		break;
	}
	case NET_EV_ETW_ERROR:
		h->state = 2;
		if (h->cb.error) h->cb.error(h->user, ev->code, ev->reason);
		break;
	default:
		break;
	}
	return 1;
}

/* 弱注册: 未使用 UiEtw_* 的程序不会把本 obj 钉进可执行文件 */
static void e_install_(void)
{
	if (g_netEtw.on_cmd) return;
	g_netEtw.on_cmd = net_etw_on_cmd;
	g_netEtw.cmd_free = net_etw_cmd_free;
	g_netEtw.on_completion = net_etw_on_completion;
	g_netEtw.cleanup_op = net_etw_cleanup_op;
	g_netEtw.cancel_all = net_etw_cancel_all;
	g_netEtw.free_all = net_etw_free_all;
	g_netEtw.gui_dispatch = net_etw_gui_dispatch;
}

/* ── 公开 API (GUI 线程) ────────────────────────────────────────────── */

void *UiEtw_Open(UiNet *net, const UiEtwOptions *opt,
	const UiEtwCallbacks *cb, void *user)
{
	UiEtwH *h;
	NetCmd *cmd;
	NetEtwCmd *a;
	uint64_t id;

	if (!net || !net->alive || !cb || !cb->proc) return NULL;
	e_install_();

	h = (UiEtwH *)calloc(1, sizeof(UiEtwH));
	cmd = (NetCmd *)calloc(1, sizeof(NetCmd));
	a = (NetEtwCmd *)calloc(1, sizeof(NetEtwCmd));
	if (!h || !cmd || !a) {
		free(h); free(cmd); free(a);
		return NULL;
	}
	if (opt) {
		a->mode = opt->mode;
		a->ownStop = opt->ownStop ? 1 : 0;
	} else {
		a->mode = UI_ETW_MODE_KERNEL;
	}

	id = net->nextId++;
	if (net->nextId == 0) net->nextId = 1;
	h->id = id;
	h->net = net;
	h->cb = *cb;
	h->user = user;
	h->next = net->etwList;
	net->etwList = h;

	cmd->type = NET_CMD_ETW_OPEN;
	cmd->id = id;
	cmd->p = a;
	net_cmd_post(net, cmd);
	return h;
}

void UiEtw_Close(void *handle)
{
	UiEtwH *h = (UiEtwH *)handle;

	if (!h) return;
	if (h->state != 3 && h->net && h->net->alive) {
		NetCmd *cmd = (NetCmd *)calloc(1, sizeof(NetCmd));
		if (cmd) {
			cmd->type = NET_CMD_ETW_CLOSE;
			cmd->id = h->id;
			net_cmd_post(h->net, cmd);
		}
	}
	h->state = 3;
	if (h->net) e_h_unlink_(h->net, h);
	free(h);
}

int UiEtw_State(void *handle)
{
	UiEtwH *h = (UiEtwH *)handle;
	return h ? h->state : 3;
}
