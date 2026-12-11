/*
 * net_hls.c - HLS 直播服务端 (fMP4/CMAF, 单流), 并入 UiNet IO 线程
 *
 * 结构:
 *   NetHls      监听器 + 段环 + 当前段 (IO 线程)
 *   NetHlsConn  AcceptEx 接受的连接, 一次/多次 keep-alive HTTP 请求
 *   NetHlsSeg   已封出的段 (M1: 原始帧字节拼接; M2 换 fMP4)
 *
 * 只做封装与分发, 不做编码。上游任意线程经 UiHlsServer_PushFrame 投递
 * NET_CMD_HLS_PUSH, 所有网络状态只在 IO 线程, 事件经 APC 回 GUI。
 *
 * 弱注册: 通用层只经 g_netHls 调进来; 未使用 UiHlsServer_* 的程序不会
 * 把本对象钉进可执行文件 (首个 Create 时填充 vtable)。
 */
#include "net/net_internal.h"
#include "net/net_hls_mux.h"
#include "log.h"

void *malloc(size_t sz);
void *calloc(size_t n, size_t sz);
void free(void *p);
void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
char *strchr(const char *s, int c);
int sprintf(char *buf, const char *fmt, ...);

#define HLS_HDR_MAX  8192
#define HLS_RECV_SIZE NET_RECV_SIZE
#define HLS_FRAME_MAX (32 * 1024 * 1024)

/* ── 内部结构 ────────────────────────────────────────────────────────── */

typedef struct NetHlsSeg {
	int64_t seq;
	int64_t ptsMs;
	int durMs;
	int bytes;
	struct NetHlsSeg *next;
} NetHlsSeg;

struct NetHls {
	NetIo *io;
	uint64_t id;
	UiHlsConfig cfg;              /* 字符串所有权归本结构 */
	SOCKET listenSock;
	int state;                    /* NET_HLS_ST_* */
	int port;
	int family;
	int acceptPending;
	int stopping;
	int inStop;
	int connCount;
	uint64_t connSeq;
	HANDLE stopDone;
	NetHlsConn *conns;

	/* 段环 */
	NetHlsSeg *segsHead;
	NetHlsSeg *segsTail;
	int segLive;
	int64_t segBytes;
	int64_t nextSeq;
	int64_t targetDurMs;

	/* 当前段 (段数据在 mux 内累积) */
	HlsMux *mux;
	int64_t curStartMs;
	int64_t lastPtsMs;
	int curFrames;                /* 0 = 当前段为空 */
	int started;                  /* 已见到首个关键帧 */
	int frameErr;                 /* 已发过一次 UI_HLS_E_FRAME */
	int curCap;                   /* 单段字节硬上限 */

	int64_t framesIn;
	int64_t framesDrop;

	NetHls *next;
};

typedef struct NetHlsAccept {
	NetOp op;                     /* 必须首成员: ov */
	NetHls *srv;
	SOCKET sock;
	char addrbuf[2 * (sizeof(SOCKADDR_STORAGE) + 16)];
} NetHlsAccept;

/* 弱注册表入口 (hls_install_ 在定义之前引用) */
void net_hls_on_cmd(NetIo *io, NetCmd *c);
void net_hls_cmd_free(NetCmd *c);
void net_hls_on_completion(NetIo *io, NetOp *op, DWORD bytes, DWORD err);
void net_hls_cleanup_op(NetOp *op);
void net_hls_cancel_all(NetIo *io);
void net_hls_free_all(NetIo *io);
int  net_hls_gui_dispatch(UiNet *net, NetEv *ev);

/* ── 前向声明 ────────────────────────────────────────────────────────── */

static void hls_free_(NetHls *srv);
static void hls_maybe_stopped_(NetHls *srv);
static void hls_conn_close_(NetHlsConn *c);
static void hls_conn_release_(NetHlsConn *c);
static void hls_conn_addref_(NetHlsConn *c);
static void hls_timer_cancel_(NetHlsConn *c, int kind);
static void hls_timer_arm_(NetHlsConn *c, int kind, int ms);
static void hls_parse_(NetHlsConn *c);
static void hls_conn_write_fail_(NetHlsConn *c);
static void hls_conn_timer_fire_(NetHlsConn *c, int kind);

/* ── 小工具 ──────────────────────────────────────────────────────────── */

static char *hls_dupstr_(const char *s)
{
	char *p;
	int n;
	if (!s) return NULL;
	n = (int)strlen(s) + 1;
	p = (char *)malloc((size_t)n);
	if (p) memcpy(p, s, (size_t)n);
	return p;
}

static void hls_cfg_free_(UiHlsConfig *c)
{
	if (!c) return;
	if (c->bindHost) free((void *)c->bindHost);
	if (c->path) free((void *)c->path);
	if (c->extraHeaders) free((void *)c->extraHeaders);
	if (c->page) free((void *)c->page);
	c->bindHost = NULL;
	c->path = NULL;
	c->extraHeaders = NULL;
	c->page = NULL;
	c->pageLen = 0;
}

static void hls_install_(void)
{
	if (g_netHls.on_cmd) return;
	g_netHls.on_cmd = net_hls_on_cmd;
	g_netHls.cmd_free = net_hls_cmd_free;
	g_netHls.on_completion = net_hls_on_completion;
	g_netHls.cleanup_op = net_hls_cleanup_op;
	g_netHls.cancel_all = net_hls_cancel_all;
	g_netHls.free_all = net_hls_free_all;
	g_netHls.gui_dispatch = net_hls_gui_dispatch;
	g_netHls.conn_timer_fire = hls_conn_timer_fire_;
}

static NetHls *hls_by_id_(NetIo *io, uint64_t id)
{
	NetHls *s;
	if (!io) return NULL;
	for (s = io->hlsServers; s; s = s->next)
		if (s->id == id) return s;
	return NULL;
}

static UiHlsH *hls_find_gui_(UiNet *net, uint64_t id)
{
	UiHlsH *h;
	if (!net) return NULL;
	for (h = net->hlsList; h; h = h->next)
		if (h->id == id) return h;
	return NULL;
}

static void hls_unlink_gui_(UiNet *net, UiHlsH *h)
{
	UiHlsH **pp;
	if (!net || !h) return;
	for (pp = &net->hlsList; *pp; pp = &(*pp)->next) {
		if (*pp == h) { *pp = h->next; break; }
	}
	h->next = NULL;
}

static const char *hls_status_(int status)
{
	switch (status) {
	case 200: return "OK";
	case 204: return "No Content";
	case 302: return "Found";
	case 400: return "Bad Request";
	case 404: return "Not Found";
	case 405: return "Method Not Allowed";
	case 431: return "Request Header Fields Too Large";
	case 500: return "Internal Server Error";
	case 503: return "Service Unavailable";
	default: return "Error";
	}
}

static char *hls_chr_(char *s, int ch)
{
	for (; s && *s; s++)
		if (*s == (char)ch) return s;
	return NULL;
}

static char *hls_sub_(char *s, const char *needle)
{
	if (!s) return NULL;
	return Net_MemFind(s, (int)strlen(s), needle, (int)strlen(needle));
}

/* 在请求头区找 "Name:" (行首, 大小写不敏感), 返回值起点 */
static char *hls_hdr_value_(char *hdrLines, const char *name, int nlen)
{
	char *p;
	if (!hdrLines) return NULL;
	for (p = hdrLines; p && *p; p++) {
		if ((p == hdrLines || p[-1] == '\n') &&
		    Net_StrCaseCmpN(p, name, nlen) == 0)
			return p + nlen;
	}
	return NULL;
}

static void hls_peer_(const SOCKADDR *sa, char *out, int cap)
{
	char host[64];
	DWORD hlen = sizeof(host);
	int port = 0;

	out[0] = '\0';
	if (!sa) { Net_StrCopy(out, cap, "?"); return; }
	if (sa->sa_family == AF_INET) {
		InetNtopA(AF_INET, &((const SOCKADDR_IN *)sa)->sin_addr, host, hlen);
		port = ntohs(((const SOCKADDR_IN *)sa)->sin_port);
		sprintf(out, "%s:%d", host, port);
		return;
	}
	if (sa->sa_family == AF_INET6) {
		InetNtopA(AF_INET6, &((const SOCKADDR_IN6 *)sa)->sin6_addr, host, hlen);
		port = ntohs(((const SOCKADDR_IN6 *)sa)->sin6_port);
		sprintf(out, "[%s]:%d", host, port);
		return;
	}
	Net_StrCopy(out, cap, "?");
}

/* ── 事件 ────────────────────────────────────────────────────────────── */

static void hls_emit_listening_(NetHls *s)
{
	NetEv *ev;
	if (!s) return;
	ev = net_ev_new(s->io->owner, NET_EV_HLS_LISTENING, s->id);
	if (!ev) return;
	ev->srvId = s->id;
	ev->code = s->port;
	net_post(s->io, ev);
}

static void hls_emit_error_id_(NetIo *io, uint64_t id, int err, const char *msg)
{
	NetEv *ev;
	if (!io) return;
	ev = net_ev_new(io->owner, NET_EV_HLS_ERROR, id);
	if (!ev) return;
	ev->srvId = id;
	ev->code = err;
	Net_StrCopy(ev->reason, (int)sizeof(ev->reason), msg ? msg : "");
	net_post(io, ev);
}

static void hls_emit_open_(NetHlsConn *c, const char *path)
{
	NetHlsEvOpen *o;
	NetEv *ev;

	if (!c || !c->srv || c->opened) return;
	c->opened = 1;
	o = (NetHlsEvOpen *)calloc(1, sizeof(NetHlsEvOpen));
	ev = net_ev_new(c->srv->io->owner, NET_EV_HLS_CLIENT_OPEN, c->srv->id);
	if (!o || !ev) { if (o) free(o); if (ev) free(ev); return; }
	Net_StrCopy(o->peer, (int)sizeof(o->peer), c->peer);
	Net_StrCopy(o->path, (int)sizeof(o->path), path ? path : "");
	ev->srvId = c->srv->id;
	ev->connId = c->id;
	ev->p = o;
	net_post(c->srv->io, ev);
}

static void hls_emit_close_(NetHlsConn *c)
{
	NetEv *ev;
	if (!c || !c->srv || !c->opened || c->emittedClose) return;
	c->emittedClose = 1;
	ev = net_ev_new(c->srv->io->owner, NET_EV_HLS_CLIENT_CLOSE, c->srv->id);
	if (!ev) return;
	ev->srvId = c->srv->id;
	ev->connId = c->id;
	Net_StrCopy(ev->reason, (int)sizeof(ev->reason), c->peer);
	net_post(c->srv->io, ev);
}

static void hls_emit_segment_(NetHls *s, const NetHlsSeg *seg)
{
	NetHlsEvSeg *p;
	NetEv *ev;

	if (!s || !seg) return;
	p = (NetHlsEvSeg *)calloc(1, sizeof(NetHlsEvSeg));
	ev = net_ev_new(s->io->owner, NET_EV_HLS_SEGMENT, s->id);
	if (!p || !ev) { if (p) free(p); if (ev) free(ev); return; }
	p->seq = seg->seq;
	p->durMs = seg->durMs;
	p->bytes = seg->bytes;
	p->live = s->segLive;
	p->totalBytes = s->segBytes;
	ev->srvId = s->id;
	ev->p = p;
	net_post(s->io, ev);
}

static void hls_emit_stopped_(NetHls *s, HANDLE done)
{
	NetEv *ev;
	ev = net_ev_new(s->io->owner, NET_EV_HLS_STOPPED, s->id);
	if (!ev) { if (done) SetEvent(done); return; }
	ev->srvId = s->id;
	ev->done = done;
	if (!net_post(s->io, ev) && done) SetEvent(done);
}

/* ── 定时器 ──────────────────────────────────────────────────────────── */

static void hls_timer_cancel_(NetHlsConn *c, int kind)
{
	NetTimer *t;
	if (!c || kind < 1 || kind >= NET_T_HLS_MAX) return;
	t = c->timers[kind];
	if (!t) return;
	c->timers[kind] = NULL;
	if (c->srv && c->srv->io) UiHeap_Erase(&c->srv->io->timers, &t->hn);
	free(t);
}

static void hls_timer_cancel_all_(NetHlsConn *c)
{
	int i;
	if (!c) return;
	for (i = 1; i < NET_T_HLS_MAX; i++) hls_timer_cancel_(c, i);
}

static void hls_timer_arm_(NetHlsConn *c, int kind, int ms)
{
	NetIo *io;
	NetTimer *t;

	if (!c || !c->srv || !c->srv->io || c->dead) return;
	if (kind < 1 || kind >= NET_T_HLS_MAX) return;
	if (ms < 0) ms = 0;
	hls_timer_cancel_(c, kind);
	io = c->srv->io;
	t = (NetTimer *)calloc(1, sizeof(NetTimer));
	if (!t) return;
	t->hn.idx = -1;
	t->hn.deadline = Net_NowMs() + (uint64_t)ms;
	t->hn.seq = ++io->seq;
	t->hn.ptr = t;
	t->ownerKind = NET_TIMER_HLS;
	t->hconn = c;
	t->kind = kind;
	if (!UiHeap_Push(&io->timers, &t->hn)) { free(t); return; }
	c->timers[kind] = t;
}

static void hls_conn_timer_fire_(NetHlsConn *c, int kind)
{
	if (!c || c->dead) return;
	if (kind == NET_T_HLS_IDLE) {
		hls_conn_addref_(c);
		hls_conn_close_(c);
		hls_conn_release_(c);
	}
}

/* ── 连接生命周期 ────────────────────────────────────────────────────── */

static void hls_conn_free_(NetHlsConn *c)
{
	NetHls *s;

	if (!c) return;
	s = c->srv;
	hls_timer_cancel_all_(c);
	NetBuf_Free(&c->in);
	NetBuf_Free(&c->out);
	NetBuf_Free(&c->tx);
	if (c->s != INVALID_SOCKET) { closesocket(c->s); c->s = INVALID_SOCKET; }
	if (s) {
		NetHlsConn **pp;
		for (pp = &s->conns; *pp; pp = &(*pp)->next) {
			if (*pp == c) { *pp = c->next; break; }
		}
		if (s->connCount > 0) s->connCount--;
	}
	free(c);
	if (s) hls_maybe_stopped_(s);
}

static void hls_conn_addref_(NetHlsConn *c)
{
	if (c) c->refs++;
}

static void hls_conn_release_(NetHlsConn *c)
{
	if (!c) return;
	c->refs--;
	if (c->refs <= 0) hls_conn_free_(c);
}

static void hls_conn_close_(NetHlsConn *c)
{
	if (!c || c->dead) return;
	c->dead = 1;
	c->state = NET_HLS_C_DEAD;
	hls_timer_cancel_all_(c);
	hls_emit_close_(c);
	if (c->s != INVALID_SOCKET) {
		shutdown(c->s, SD_BOTH);
		CancelIoEx((HANDLE)c->s, NULL);
		closesocket(c->s);
		c->s = INVALID_SOCKET;
	}
	hls_conn_release_(c);       /* 注册表引用 */
}

/* ── 发送 ────────────────────────────────────────────────────────────── */

static void buf_swap_hls_(NetBuf *a, NetBuf *b)
{
	NetBuf t = *a;
	*a = *b;
	*b = t;
}

static void hls_maybe_close_after_send_(NetHlsConn *c)
{
	if (!c || c->dead || !c->closeAfterSend) return;
	if (!c->sending && c->tx.len <= 0 && c->out.len <= 0)
		hls_conn_close_(c);
}

static void hls_tx_flush_(NetHlsConn *c)
{
	NetOp *op;
	WSABUF ws;
	int r;

	if (!c || c->dead || c->sending || c->s == INVALID_SOCKET) return;
	if (c->tx.len <= 0) {
		if (c->out.len <= 0) return;
		buf_swap_hls_(&c->tx, &c->out);
		NetBuf_Clear(&c->out);
	}
	if (c->tx.len <= 0) return;

	op = (NetOp *)calloc(1, sizeof(NetOp));
	if (!op) { hls_conn_close_(c); return; }
	op->kind = NET_OP_HLS_SEND;
	op->hconn = c;
	ws.buf = c->tx.p;
	ws.len = (ULONG)c->tx.len;
	c->sending = 1;
	hls_conn_addref_(c);
	r = WSASend(c->s, &ws, 1, NULL, 0, &op->ov, NULL);
	if (r == SOCKET_ERROR && WSAGetLastError() != WSA_IO_PENDING) {
		c->sending = 0;
		free(op);
		hls_conn_release_(c);
		hls_conn_close_(c);
	}
}

/* 返回 1=已入队/已发; 0=拒绝 (积压超限或连接已关) */
static int hls_conn_write_(NetHlsConn *c, const void *data, int len)
{
	int cap;

	if (!c || c->dead || !c->srv) return 0;
	if (len <= 0) return 1;
	cap = c->srv->cfg.maxPendingBytes;
	if (c->out.len > 0 && c->out.len + len > cap) {
		/* 慢客户端: 已有积压还写不下, 直接断开 */
		hls_conn_close_(c);
		return 0;
	}
	if (!NetBuf_Append(&c->out, data, len)) {
		hls_conn_close_(c);
		return 0;
	}
	hls_tx_flush_(c);
	return !c->dead;
}

static void hls_conn_write_fail_(NetHlsConn *c)
{
	if (c && !c->dead) hls_conn_close_(c);
}

/* ── HTTP 回复 ───────────────────────────────────────────────────────── */

static int hls_append_extra_(NetBuf *b, const char *extra)
{
	if (!extra || !extra[0]) return 1;
	if (!NetBuf_AppendStr(b, extra)) return 0;
	{
		int n = (int)strlen(extra);
		if (extra[n - 1] != '\n') return NetBuf_AppendStr(b, "\r\n");
	}
	return 1;
}

static void hls_reply_(NetHlsConn *c, int status, const char *ctype,
	const char *cache, const char *extra, const void *body, int blen,
	int headOnly, int keepAlive)
{
	NetBuf b;

	if (!c || c->dead) return;
	if (blen < 0) blen = 0;
	NetBuf_Init(&b);
	NetBuf_AppendFmt(&b, "HTTP/1.1 %d %s\r\n", status, hls_status_(status));
	if (ctype) NetBuf_AppendFmt(&b, "Content-Type: %s\r\n", ctype);
	NetBuf_AppendFmt(&b, "Content-Length: %d\r\n", blen);
	if (cache) NetBuf_AppendFmt(&b, "Cache-Control: %s\r\n", cache);
	NetBuf_AppendFmt(&b, "Connection: %s\r\n",
		keepAlive ? "keep-alive" : "close");
	hls_append_extra_(&b, extra);
	hls_append_extra_(&b, c->srv->cfg.extraHeaders);
	NetBuf_AppendStr(&b, "\r\n");
	if (!headOnly && body && blen > 0) NetBuf_Append(&b, body, blen);
	if (!hls_conn_write_(c, b.p, b.len)) hls_conn_write_fail_(c);
	NetBuf_Free(&b);
}

static void hls_reply_204_(NetHlsConn *c, int keepAlive)
{
	NetBuf b;
	if (!c || c->dead) return;
	NetBuf_Init(&b);
	NetBuf_AppendStr(&b, "HTTP/1.1 204 No Content\r\n");
	NetBuf_AppendStr(&b, "Allow: GET, HEAD, OPTIONS\r\n");
	NetBuf_AppendFmt(&b, "Connection: %s\r\n",
		keepAlive ? "keep-alive" : "close");
	hls_append_extra_(&b, c->srv->cfg.extraHeaders);
	NetBuf_AppendStr(&b, "\r\n");
	if (!hls_conn_write_(c, b.p, b.len)) hls_conn_write_fail_(c);
	NetBuf_Free(&b);
}

static void hls_reply_302_(NetHlsConn *c, const char *loc, int keepAlive)
{
	NetBuf b;
	if (!c || c->dead) return;
	NetBuf_Init(&b);
	NetBuf_AppendStr(&b, "HTTP/1.1 302 Found\r\n");
	NetBuf_AppendFmt(&b, "Location: %s\r\n", loc);
	NetBuf_AppendStr(&b, "Content-Length: 0\r\n");
	NetBuf_AppendFmt(&b, "Connection: %s\r\n",
		keepAlive ? "keep-alive" : "close");
	hls_append_extra_(&b, c->srv->cfg.extraHeaders);
	NetBuf_AppendStr(&b, "\r\n");
	if (!hls_conn_write_(c, b.p, b.len)) hls_conn_write_fail_(c);
	NetBuf_Free(&b);
}

/* ── 段环 ────────────────────────────────────────────────────────────── */

static void hls_seg_unlink_head_(NetHls *s)
{
	NetHlsSeg *h = s->segsHead;
	if (!h) return;
	s->segsHead = h->next;
	if (!s->segsHead) s->segsTail = NULL;
	s->segLive--;
	s->segBytes -= h->bytes;
	free(h);
}

static void hls_evict_(NetHls *s)
{
	int keepMax = s->cfg.segCount + 2;

	/* 至少保留最新 segCount+2 段 (给正在下载的客户端一点余量) */
	while (s->segLive > keepMax && s->segsHead)
		hls_seg_unlink_head_(s);
	/* 超出字节上限时继续淘汰, 但不低于播放列表窗口 */
	while (s->segBytes > s->cfg.retentionBytes &&
	       s->segLive > s->cfg.segCount && s->segsHead)
		hls_seg_unlink_head_(s);
}

static void hls_clear_segs_(NetHls *s)
{
	while (s->segsHead) hls_seg_unlink_head_(s);
	s->targetDurMs = 0;
}

static void hls_frame_err_(NetHls *s)
{
	if (!s || s->frameErr) return;
	s->frameErr = 1;
	hls_emit_error_id_(s->io, s->id, UI_HLS_E_FRAME, "frame parse failed");
}

static void hls_close_seg_(NetHls *s, int64_t endPts)
{
	NetHlsSeg *seg;
	NetBuf b;
	int dur;

	if (!s || !s->mux || s->curFrames <= 0) return;
	NetBuf_Init(&b);
	if (!HlsMux_EndSeg(s->mux, endPts, (uint32_t)s->nextSeq, &b) ||
	    b.len <= 0) {
		NetBuf_Free(&b);
		HlsMux_ResetSeg(s->mux);
		s->curFrames = 0;
		s->framesDrop++;
		return;
	}
	dur = (int)(endPts - s->curStartMs);
	if (dur < 1) dur = 1;
	seg = (NetHlsSeg *)malloc(sizeof(NetHlsSeg) + (size_t)b.len);
	if (!seg) {
		NetBuf_Free(&b);
		s->curFrames = 0;
		s->framesDrop++;
		return;
	}
	seg->seq = s->nextSeq++;
	seg->ptsMs = s->curStartMs;
	seg->durMs = dur;
	seg->bytes = b.len;
	seg->next = NULL;
	memcpy(seg + 1, b.p, (size_t)b.len);
	NetBuf_Free(&b);
	if (s->segsTail) s->segsTail->next = seg;
	else s->segsHead = seg;
	s->segsTail = seg;
	s->segLive++;
	s->segBytes += seg->bytes;
	if (dur > s->targetDurMs) s->targetDurMs = dur;

	s->curFrames = 0;
	hls_evict_(s);
	hls_emit_segment_(s, seg);
	if (s->cfg.trace)
		Log_Write("[hls] %llu seg %lld %dms %d bytes",
			s->id, (long long)seg->seq, seg->durMs, seg->bytes);
}

static void hls_on_frame_(NetHls *s, NetHlsPush *p)
{
	int64_t pts;
	int64_t segMs;

	if (!s || !p || p->len <= 0 || !s->mux) return;
	pts = p->ptsMs >= 0 ? p->ptsMs : (int64_t)Net_NowMs();
	if (s->started && pts <= s->lastPtsMs) pts = s->lastPtsMs + 1;

	if (!s->started) {
		int obs;
		if (!p->key) { s->framesDrop++; return; }
		obs = HlsMux_Observe(s->mux, p->data, p->len);
		if (obs == HLS_MUX_BAD || obs == HLS_MUX_NO_PARAM ||
		    !HlsMux_Ready(s->mux)) {
			s->framesDrop++;
			hls_frame_err_(s);
			return;
		}
		s->started = 1;
		s->curStartMs = pts;
	} else if (p->key) {
		int obs = HlsMux_Observe(s->mux, p->data, p->len);
		if (obs == HLS_MUX_BAD) {
			s->framesDrop++;
			hls_frame_err_(s);
			return;
		}
		if (obs == HLS_MUX_CHANGED) {
			/* 参数集变化: 丢弃未完成段与旧 epoch 的分片,
			   播放列表切到新 init (epoch+1) */
			HlsMux_ResetSeg(s->mux);
			s->curFrames = 0;
			hls_clear_segs_(s);
			if (s->cfg.trace)
				Log_Write("[hls] %llu param change -> epoch %d",
					s->id, HlsMux_Epoch(s->mux));
		}
	}

	/* 关键帧且当前段已够长: 在此封段 (新帧归下一段) */
	segMs = (int64_t)s->cfg.segSeconds * 1000;
	if (p->key && s->curFrames > 0 && pts - s->curStartMs >= segMs)
		hls_close_seg_(s, pts);

	if (s->curFrames == 0) {
		if (p->len > s->curCap) { s->framesDrop++; return; }
		s->curStartMs = pts;
		if (!HlsMux_BeginSeg(s->mux, pts)) { s->framesDrop++; return; }
	} else if (HlsMux_SegBytes(s->mux) + p->len > s->curCap) {
		/* 单段硬上限: 防止无关键帧的流无限增长 */
		if (!p->key) { s->framesDrop++; return; }
		hls_close_seg_(s, pts);
		if (p->len > s->curCap) { s->framesDrop++; return; }
		s->curStartMs = pts;
		if (!HlsMux_BeginSeg(s->mux, pts)) { s->framesDrop++; return; }
	}

	if (!HlsMux_AddAu(s->mux, p->data, p->len, pts, p->key)) {
		s->framesDrop++;
		hls_frame_err_(s);
		return;
	}
	s->curFrames++;
	s->lastPtsMs = pts;
	s->framesIn++;
}

static NetHlsSeg *hls_find_seg_(NetHls *s, int64_t seq)
{
	NetHlsSeg *seg;
	for (seg = s->segsHead; seg; seg = seg->next)
		if (seg->seq == seq) return seg;
	return NULL;
}

static int hls_build_playlist_(NetHls *s, NetBuf *b)
{
	NetHlsSeg *seg;
	int skip, i, targetSec;

	if (!s || s->segLive <= 0) return 0;
	targetSec = (int)((s->targetDurMs + 999) / 1000);
	if (targetSec < 1) targetSec = 1;
	skip = s->segLive > s->cfg.segCount ? s->segLive - s->cfg.segCount : 0;
	seg = s->segsHead;
	for (i = 0; i < skip && seg; i++) seg = seg->next;
	if (!seg) return 0;

	NetBuf_AppendStr(b, "#EXTM3U\r\n");
	NetBuf_AppendStr(b, "#EXT-X-VERSION:7\r\n");
	NetBuf_AppendFmt(b, "#EXT-X-TARGETDURATION:%d\r\n", targetSec);
	NetBuf_AppendFmt(b, "#EXT-X-MEDIA-SEQUENCE:%lld\r\n", (long long)seg->seq);
	if (HlsMux_Ready(s->mux))
		NetBuf_AppendFmt(b, "#EXT-X-MAP:URI=\"init.mp4?e=%d\"\r\n",
			HlsMux_Epoch(s->mux));
	NetBuf_AppendStr(b, "#EXT-X-INDEPENDENT-SEGMENTS\r\n");
	for (; seg; seg = seg->next) {
		NetBuf_AppendFmt(b, "#EXTINF:%d.%03d,\r\nseg%lld.m4s\r\n",
			seg->durMs / 1000, seg->durMs % 1000, (long long)seg->seq);
	}
	return b->len > 0;
}

/* ── 路由 ────────────────────────────────────────────────────────────── */

static int hls_parse_seg_name_(const char *rest, int64_t *seq)
{
	const char *q = rest + 4;   /* 跳过 "/seg" */
	int64_t v = 0;
	int n = 0;

	if (*q < '0' || *q > '9') return 0;
	while (*q >= '0' && *q <= '9') {
		if (++n > 18) return 0;
		v = v * 10 + (*q - '0');
		q++;
	}
	if (strcmp(q, ".m4s") != 0) return 0;
	*seq = v;
	return 1;
}

/* 从 query 中取 e=N; 1=有值 */
static int hls_query_epoch_(const char *target, int *epoch)
{
	const char *q;

	for (q = target; q && *q; q++) {
		if ((*q == '?' || *q == '&') && q[1] == 'e' && q[2] == '=') {
			const char *v = q + 3;
			int n = 0, val = 0;
			while (*v >= '0' && *v <= '9' && n < 9) {
				val = val * 10 + (*v - '0');
				v++;
				n++;
			}
			if (n > 0) { *epoch = val; return 1; }
			return 0;
		}
	}
	return 0;
}

static void hls_route_(NetHlsConn *c, const char *method, const char *target,
	int keepAlive)
{
	NetHls *s = c->srv;
	const char *base = s->cfg.path;
	char path[NET_URL_MAX];
	int i = 0;
	int bl;
	int headOnly = 0;

	while (target[i] && target[i] != '?' && i < NET_URL_MAX - 1) {
		path[i] = target[i];
		i++;
	}
	path[i] = '\0';

	if (strcmp(method, "OPTIONS") == 0) {
		hls_reply_204_(c, keepAlive);
		goto done;
	}
	if (strcmp(method, "GET") != 0 && strcmp(method, "HEAD") != 0) {
		hls_reply_(c, 405, "text/plain", NULL, "Allow: GET, HEAD, OPTIONS\r\n",
			"method not allowed\n", 19, 0, keepAlive);
		goto done;
	}
	headOnly = strcmp(method, "HEAD") == 0;

	if (s->cfg.page && s->cfg.pageLen > 0 &&
	    (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0)) {
		hls_reply_(c, 200, "text/html; charset=utf-8", "no-cache", NULL,
			s->cfg.page, s->cfg.pageLen, headOnly, keepAlive);
		goto done;
	}

	bl = (int)strlen(base);
	if (bl <= 0 || strncmp(path, base, (size_t)bl) != 0) {
		hls_reply_(c, 404, "text/plain", NULL, NULL, "not found\n", 10,
			headOnly, keepAlive);
		goto done;
	}
	{
		const char *rest = path + bl;

		if (rest[0] == '\0' || (rest[0] == '/' && rest[1] == '\0')) {
			char loc[NET_URL_MAX];
			sprintf(loc, "%s/index.m3u8", base);
			hls_reply_302_(c, loc, keepAlive);
		} else if (strcmp(rest, "/index.m3u8") == 0) {
			NetBuf b;
			NetBuf_Init(&b);
			if (!hls_build_playlist_(s, &b)) {
				hls_reply_(c, 503, "text/plain", "no-cache",
					"Retry-After: 1\r\n", "not ready\n", 10,
					headOnly, keepAlive);
			} else {
				hls_reply_(c, 200, "application/vnd.apple.mpegurl",
					"no-cache", NULL, b.p, b.len, headOnly, keepAlive);
			}
			NetBuf_Free(&b);
		} else if (strcmp(rest, "/init.mp4") == 0) {
			int initLen = 0;
			int qe = -1;
			const void *init = HlsMux_Ready(s->mux)
				? HlsMux_InitData(s->mux, &initLen) : NULL;
			if (init && initLen > 0 &&
			    (!hls_query_epoch_(target, &qe) ||
			     qe == HlsMux_Epoch(s->mux))) {
				hls_reply_(c, 200, "video/mp4",
					"public, max-age=31536000, immutable", NULL,
					(const char *)init, initLen, headOnly,
					keepAlive);
			} else {
				hls_reply_(c, 404, "text/plain", NULL, NULL,
					"not found\n", 10, headOnly, keepAlive);
			}
		} else if (strncmp(rest, "/seg", 4) == 0) {
			int64_t seq = 0;
			NetHlsSeg *seg;
			if (hls_parse_seg_name_(rest, &seq) &&
			    (seg = hls_find_seg_(s, seq)) != NULL) {
				hls_reply_(c, 200, "video/mp4",
					"public, max-age=31536000, immutable", NULL,
					(const char *)(seg + 1), seg->bytes, headOnly,
					keepAlive);
			} else {
				hls_reply_(c, 404, "text/plain", NULL, NULL,
					"not found\n", 10, headOnly, keepAlive);
			}
		} else {
			hls_reply_(c, 404, "text/plain", NULL, NULL, "not found\n", 10,
				headOnly, keepAlive);
		}
	}

done:
	if (!keepAlive && !c->dead) {
		c->state = NET_HLS_C_CLOSING;
		c->closeAfterSend = 1;
		hls_maybe_close_after_send_(c);
	}
}

/* ── 请求解析 ────────────────────────────────────────────────────────── */

static void hls_reply_bad_(NetHlsConn *c, int status, const char *body)
{
	hls_reply_(c, status, "text/plain", NULL, NULL, body,
		(int)strlen(body), 0, 0);
	c->state = NET_HLS_C_CLOSING;
	c->closeAfterSend = 1;
	hls_maybe_close_after_send_(c);
}

static void hls_parse_(NetHlsConn *c)
{
	int guard = 0;

	while (!c->dead && c->state != NET_HLS_C_CLOSING && guard++ < 16) {
		char *he;
		char hdr[HLS_HDR_MAX + 1];
		int hlen;
		char *lineEnd;
		char *hdrLines;
		char *sp1, *sp2;
		char *method, *target, *ver;
		int keepAlive = 1;

		he = Net_MemFind(c->in.p, c->in.len, "\r\n\r\n", 4);
		if (!he) {
			if (c->in.len > HLS_HDR_MAX)
				hls_reply_bad_(c, 431, "header too large\n");
			return;
		}
		hlen = (int)(he - c->in.p) + 4;
		if (hlen <= 4 || hlen > HLS_HDR_MAX) {
			NetBuf_Consume(&c->in, hlen > 0 ? hlen : c->in.len);
			hls_reply_bad_(c, 431, "header too large\n");
			return;
		}
		memcpy(hdr, c->in.p, (size_t)hlen);
		hdr[hlen] = '\0';
		NetBuf_Consume(&c->in, hlen);

		lineEnd = Net_MemFind(hdr, hlen, "\r\n", 2);
		if (!lineEnd) { hls_reply_bad_(c, 400, "bad request\n"); return; }
		hdrLines = lineEnd + 2;
		*lineEnd = '\0';

		method = hdr;
		sp1 = hls_chr_(method, ' ');
		if (!sp1) { hls_reply_bad_(c, 400, "bad request\n"); return; }
		*sp1++ = '\0';
		sp2 = hls_chr_(sp1, ' ');
		if (sp2) { *sp2++ = '\0'; }
		if (!method[0] || !sp1[0]) {
			hls_reply_bad_(c, 400, "bad request\n");
			return;
		}
		target = sp1;
		ver = sp2 ? sp2 : "";

		if (Net_StrCaseCmpN(ver, "HTTP/1.0", 8) == 0) keepAlive = 0;
		{
			char *cv = hls_hdr_value_(hdrLines, "Connection:", 11);
			if (cv) {
				char cval[64];
				int i = 0;
				while (cv[i] && cv[i] != '\r' && cv[i] != '\n' &&
				       i < 63) {
					cval[i] = cv[i];
					i++;
				}
				cval[i] = '\0';
				if (Net_StrCaseStr(cval, "close")) keepAlive = 0;
				else if (Net_StrCaseStr(cval, "keep-alive")) keepAlive = 1;
			}
		}

		hls_emit_open_(c, target);
		hls_route_(c, method, target, keepAlive);
		if (c->dead) return;
		if (!keepAlive) return;
	}
}

/* ── 接收 ────────────────────────────────────────────────────────────── */

static void hls_recv_(NetHlsConn *c)
{
	NetOp *op;
	WSABUF ws;
	DWORD flags = 0;
	int r;

	if (!c || c->dead || c->rxPending || c->s == INVALID_SOCKET) return;
	op = (NetOp *)calloc(1, sizeof(NetOp));
	if (!op) return;
	op->buf = (char *)malloc(HLS_RECV_SIZE);
	if (!op->buf) { free(op); return; }
	op->bufCap = HLS_RECV_SIZE;
	op->kind = NET_OP_HLS_RECV;
	op->hconn = c;

	ws.buf = op->buf;
	ws.len = HLS_RECV_SIZE;
	c->rxPending = 1;
	hls_conn_addref_(c);
	r = WSARecv(c->s, &ws, 1, NULL, &flags, &op->ov, NULL);
	if (r == SOCKET_ERROR && WSAGetLastError() != WSA_IO_PENDING) {
		c->rxPending = 0;
		free(op->buf);
		free(op);
		hls_conn_release_(c);
		hls_conn_close_(c);
	}
}

/* ── Accept ──────────────────────────────────────────────────────────── */

static int hls_load_acceptex_(NetIo *io)
{
	GUID g1 = WSAID_ACCEPTEX;
	GUID g2 = WSAID_GETACCEPTEXSOCKADDRS;
	DWORD bytes = 0;
	SOCKET s;
	int ok = 1;

	if (io->acceptEx && io->getAcceptExSockaddrs) return 1;
	s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (s == INVALID_SOCKET) return 0;
	if (!io->acceptEx) {
		ok = WSAIoctl(s, SIO_GET_EXTENSION_FUNCTION_POINTER, &g1, sizeof(g1),
			&io->acceptEx, sizeof(io->acceptEx), &bytes, NULL, NULL) == 0;
	}
	if (ok && !io->getAcceptExSockaddrs) {
		ok = WSAIoctl(s, SIO_GET_EXTENSION_FUNCTION_POINTER, &g2, sizeof(g2),
			&io->getAcceptExSockaddrs, sizeof(io->getAcceptExSockaddrs),
			&bytes, NULL, NULL) == 0;
	}
	closesocket(s);
	return ok && io->acceptEx && io->getAcceptExSockaddrs;
}

static int hls_arm_accept_(NetHls *s)
{
	NetIo *io;
	NetHlsAccept *a;
	DWORD llen = (DWORD)(sizeof(SOCKADDR_STORAGE) + 16);
	int e;

	if (!s || s->stopping || s->listenSock == INVALID_SOCKET) return 0;
	if (s->acceptPending) return 1;
	io = s->io;
	a = (NetHlsAccept *)calloc(1, sizeof(NetHlsAccept));
	if (!a) return 0;
	a->srv = s;
	a->sock = WSASocketW(s->family, SOCK_STREAM, IPPROTO_TCP, NULL, 0,
		WSA_FLAG_OVERLAPPED);
	if (a->sock == INVALID_SOCKET) { free(a); return 0; }
	a->op.kind = NET_OP_HLS_ACCEPT;
	if (!io->acceptEx(s->listenSock, a->sock, a->addrbuf, 0, llen, llen,
			NULL, &a->op.ov)) {
		e = WSAGetLastError();
		if (e != WSA_IO_PENDING) {
			closesocket(a->sock);
			free(a);
			return 0;
		}
	}
	s->acceptPending = 1;
	return 1;
}

static void hls_reject_sock_(SOCKET s)
{
	const char *r = "HTTP/1.1 503 Service Unavailable\r\n"
		"Content-Length: 0\r\nConnection: close\r\n\r\n";
	send(s, r, (int)strlen(r), 0);
	closesocket(s);
}

static void hls_on_accept_(NetHls *s, NetHlsAccept *a, DWORD err)
{
	NetHlsConn *c;
	SOCKADDR *local = NULL, *remote = NULL;
	int llen = 0, rlen = 0;
	SOCKET sock = a->sock;

	s->acceptPending = 0;
	if (err != 0 || sock == INVALID_SOCKET) {
		if (sock != INVALID_SOCKET) closesocket(sock);
		free(a);
		if (!s->stopping) {
			if (!hls_arm_accept_(s))
				hls_emit_error_id_(s->io, s->id, UI_HLS_E_LISTEN,
					"re-arm accept failed");
		} else {
			hls_maybe_stopped_(s);
		}
		return;
	}

	{
		DWORD llenArg = (DWORD)(sizeof(SOCKADDR_STORAGE) + 16);
		s->io->getAcceptExSockaddrs(a->addrbuf, 0, llenArg, llenArg,
			&local, &llen, &remote, &rlen);
	}
	{
		SOCKET ls = s->listenSock;
		setsockopt(sock, SOL_SOCKET, SO_UPDATE_ACCEPT_CONTEXT,
			(const char *)&ls, sizeof(ls));
	}
	if (s->stopping || s->connCount >= s->cfg.maxClients) {
		hls_reject_sock_(sock);
		free(a);
		if (!s->stopping) {
			if (!hls_arm_accept_(s))
				hls_emit_error_id_(s->io, s->id, UI_HLS_E_LISTEN,
					"re-arm accept failed");
		} else {
			hls_maybe_stopped_(s);
		}
		return;
	}
	{
		BOOL nodelay = TRUE;
		setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, (const char *)&nodelay,
			sizeof(nodelay));
	}
	if (CreateIoCompletionPort((HANDLE)sock, s->io->iocp, 0, 0) == NULL) {
		closesocket(sock);
		free(a);
		if (!hls_arm_accept_(s))
			hls_emit_error_id_(s->io, s->id, UI_HLS_E_LISTEN,
				"re-arm accept failed");
		return;
	}
	c = (NetHlsConn *)calloc(1, sizeof(NetHlsConn));
	if (!c) {
		closesocket(sock);
		free(a);
		if (!hls_arm_accept_(s))
			hls_emit_error_id_(s->io, s->id, UI_HLS_E_LISTEN,
				"re-arm accept failed");
		return;
	}
	c->srv = s;
	c->s = sock;
	c->id = ++s->connSeq;
	c->refs = 1;                 /* 注册表引用 */
	c->state = NET_HLS_C_REQ;
	c->lastRecv = Net_NowMs();
	hls_peer_(remote, c->peer, (int)sizeof(c->peer));
	NetBuf_Init(&c->in);
	NetBuf_Init(&c->out);
	NetBuf_Init(&c->tx);
	c->next = s->conns;
	s->conns = c;
	s->connCount++;
	a->sock = INVALID_SOCKET;
	free(a);

	if (!hls_arm_accept_(s))
		hls_emit_error_id_(s->io, s->id, UI_HLS_E_LISTEN,
			"re-arm accept failed");

	if (s->cfg.idleTimeoutMs > 0)
		hls_timer_arm_(c, NET_T_HLS_IDLE, s->cfg.idleTimeoutMs);
	hls_conn_addref_(c);
	hls_recv_(c);
	hls_conn_release_(c);
	(void)local; (void)llen; (void)rlen;
}

/* ── 启停 ────────────────────────────────────────────────────────────── */

static void hls_free_(NetHls *srv)
{
	NetIo *io;
	NetHls **pp;
	NetHlsConn *c;
	NetHlsSeg *seg;

	if (!srv) return;
	io = srv->io;
	if (srv->listenSock != INVALID_SOCKET) {
		CancelIoEx((HANDLE)srv->listenSock, NULL);
		closesocket(srv->listenSock);
		srv->listenSock = INVALID_SOCKET;
	}
	HlsMux_Free(srv->mux);
	srv->mux = NULL;
	seg = srv->segsHead;
	while (seg) {
		NetHlsSeg *n = seg->next;
		free(seg);
		seg = n;
	}
	/* 兜底: 正常情况下 conns 已空 */
	c = srv->conns;
	while (c) {
		NetHlsConn *cn = c->next;
		hls_timer_cancel_all_(c);
		NetBuf_Free(&c->in);
		NetBuf_Free(&c->out);
		NetBuf_Free(&c->tx);
		if (c->s != INVALID_SOCKET) closesocket(c->s);
		free(c);
		c = cn;
	}
	srv->conns = NULL;
	hls_cfg_free_(&srv->cfg);
	if (io) {
		for (pp = &io->hlsServers; *pp; pp = &(*pp)->next) {
			if (*pp == srv) { *pp = srv->next; break; }
		}
	}
	free(srv);
}

static void hls_maybe_stopped_(NetHls *srv)
{
	HANDLE done;
	if (!srv || !srv->stopping || srv->state == NET_HLS_ST_STOPPED) return;
	if (srv->inStop) return;
	if (srv->io && srv->io->stopping) return;
	if (srv->acceptPending > 0 || srv->connCount > 0) return;
	srv->state = NET_HLS_ST_STOPPED;
	done = srv->stopDone;
	srv->stopDone = NULL;
	if (done) hls_emit_stopped_(srv, done);
	hls_free_(srv);
}

static void hls_start_fail_(NetHls *srv, int err, const char *msg)
{
	NetIo *io;
	if (!srv) return;
	io = srv->io;
	hls_emit_error_id_(io, srv->id, err, msg);
	hls_free_(srv);
}

static void hls_start_(NetIo *io, NetHlsStart *st)
{
	NetHls *srv;
	SOCKADDR_STORAGE addr;
	int alen = 0;
	int64_t cap;

	if (!io || !st) return;
	srv = (NetHls *)calloc(1, sizeof(NetHls));
	if (!srv) {
		uint64_t id = st->id;
		hls_cfg_free_(&st->cfg);
		free(st);
		hls_emit_error_id_(io, id, UI_HLS_E_MEM, "server alloc failed");
		return;
	}
	srv->io = io;
	srv->id = st->id;
	srv->cfg = st->cfg;
	memset(&st->cfg, 0, sizeof(st->cfg));
	free(st);
	srv->listenSock = INVALID_SOCKET;
	srv->state = NET_HLS_ST_STARTING;
	srv->mux = HlsMux_Create();
	if (!srv->mux) {
		hls_start_fail_(srv, UI_HLS_E_MEM, "mux alloc failed");
		return;
	}

	cap = srv->cfg.retentionBytes / 4;
	if (cap < 8 * 1024 * 1024) cap = 8 * 1024 * 1024;
	if (cap > 256 * 1024 * 1024) cap = 256 * 1024 * 1024;
	srv->curCap = (int)cap;

	srv->next = io->hlsServers;
	io->hlsServers = srv;

	if (!srv->cfg.path || srv->cfg.path[0] != '/') {
		hls_start_fail_(srv, UI_HLS_E_BADARG, "bad path");
		return;
	}
	if (!hls_load_acceptex_(io)) {
		hls_start_fail_(srv, UI_HLS_E_LISTEN, "AcceptEx unavailable");
		return;
	}

	memset(&addr, 0, sizeof(addr));
	if (srv->cfg.bindHost && srv->cfg.bindHost[0]) {
		if (InetPtonA(AF_INET, srv->cfg.bindHost,
				&((SOCKADDR_IN *)&addr)->sin_addr) == 1) {
			((SOCKADDR_IN *)&addr)->sin_family = AF_INET;
			alen = (int)sizeof(SOCKADDR_IN);
			srv->family = AF_INET;
		} else if (InetPtonA(AF_INET6, srv->cfg.bindHost,
				&((SOCKADDR_IN6 *)&addr)->sin6_addr) == 1) {
			((SOCKADDR_IN6 *)&addr)->sin6_family = AF_INET6;
			alen = (int)sizeof(SOCKADDR_IN6);
			srv->family = AF_INET6;
		} else {
			hls_start_fail_(srv, UI_HLS_E_BADARG, "bad bindHost");
			return;
		}
	} else {
		((SOCKADDR_IN *)&addr)->sin_family = AF_INET;
		((SOCKADDR_IN *)&addr)->sin_addr.s_addr = INADDR_ANY;
		alen = (int)sizeof(SOCKADDR_IN);
		srv->family = AF_INET;
	}
	if (srv->family == AF_INET)
		((SOCKADDR_IN *)&addr)->sin_port = htons((u_short)srv->cfg.port);
	else
		((SOCKADDR_IN6 *)&addr)->sin6_port = htons((u_short)srv->cfg.port);

	srv->listenSock = WSASocketW(srv->family, SOCK_STREAM, IPPROTO_TCP, NULL, 0,
		WSA_FLAG_OVERLAPPED);
	if (srv->listenSock == INVALID_SOCKET) {
		hls_start_fail_(srv, UI_HLS_E_LISTEN, "socket failed");
		return;
	}
	{
		BOOL ex = TRUE;
		setsockopt(srv->listenSock, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
			(const char *)&ex, sizeof(ex));
	}
	if (bind(srv->listenSock, (SOCKADDR *)&addr, alen) != 0 ||
	    listen(srv->listenSock, 128) != 0) {
		hls_start_fail_(srv, UI_HLS_E_LISTEN, "bind/listen failed");
		return;
	}
	{
		SOCKADDR_STORAGE local;
		int llen = (int)sizeof(local);
		if (getsockname(srv->listenSock, (SOCKADDR *)&local, &llen) == 0) {
			if (local.ss_family == AF_INET)
				srv->port = ntohs(((SOCKADDR_IN *)&local)->sin_port);
			else
				srv->port = ntohs(((SOCKADDR_IN6 *)&local)->sin6_port);
		}
	}
	if (CreateIoCompletionPort((HANDLE)srv->listenSock, io->iocp, 0, 0) == NULL) {
		hls_start_fail_(srv, UI_HLS_E_LISTEN, "iocp bind failed");
		return;
	}
	srv->state = NET_HLS_ST_LISTENING;
	if (!hls_arm_accept_(srv)) {
		hls_start_fail_(srv, UI_HLS_E_LISTEN, "AcceptEx failed");
		return;
	}
	hls_emit_listening_(srv);
	if (srv->cfg.trace)
		Log_Write("[hls] %llu listen %d path %s",
			srv->id, srv->port, srv->cfg.path);
}

static void hls_stop_(NetIo *io, uint64_t id, HANDLE done)
{
	NetHls *srv = hls_by_id_(io, id);
	NetHlsConn *c;

	if (!srv) {
		if (done) SetEvent(done);
		return;
	}
	if (srv->stopping) {
		if (done) {
			if (srv->stopDone) SetEvent(srv->stopDone);
			srv->stopDone = done;
		}
		return;
	}
	srv->stopping = 1;
	srv->state = NET_HLS_ST_STOPPING;
	srv->stopDone = done;
	if (srv->listenSock != INVALID_SOCKET) {
		CancelIoEx((HANDLE)srv->listenSock, NULL);
		closesocket(srv->listenSock);
		srv->listenSock = INVALID_SOCKET;
	}
	srv->inStop = 1;
	c = srv->conns;
	while (c) {
		NetHlsConn *next = c->next;
		hls_conn_addref_(c);
		hls_conn_close_(c);
		hls_conn_release_(c);
		c = next;
	}
	srv->inStop = 0;
	hls_maybe_stopped_(srv);
}

static void hls_stats_(NetIo *io, uint64_t id, HANDLE done)
{
	NetHls *srv = hls_by_id_(io, id);
	NetHlsEvStats *p;
	NetEv *ev;

	if (!srv) {
		if (done) SetEvent(done);
		return;
	}
	p = (NetHlsEvStats *)calloc(1, sizeof(NetHlsEvStats));
	ev = net_ev_new(io->owner, NET_EV_HLS_STATS, srv->id);
	if (!p || !ev) {
		if (p) free(p);
		if (ev) free(ev);
		if (done) SetEvent(done);
		return;
	}
	p->st.segSeq = srv->nextSeq > 0 ? srv->nextSeq - 1 : -1;
	p->st.segBytes = srv->segBytes;
	p->st.segLive = srv->segLive;
	p->st.clients = srv->connCount;
	p->st.framesIn = srv->framesIn;
	p->st.framesDrop = srv->framesDrop;
	ev->srvId = srv->id;
	ev->p = p;
	ev->done = done;
	if (!net_post(io, ev) && done) SetEvent(done);
}

static void hls_push_(NetIo *io, NetHlsPush *p)
{
	NetHls *srv;
	if (!io || !p) return;
	srv = hls_by_id_(io, p->srvId);
	if (srv && !srv->stopping) hls_on_frame_(srv, p);
	free(p);
}

/* ── 完成 / 命令 / 清理 ──────────────────────────────────────────────── */

void net_hls_on_completion(NetIo *io, NetOp *op, DWORD bytes, DWORD err);

void net_hls_on_completion(NetIo *io, NetOp *op, DWORD bytes, DWORD err)
{
	(void)io;
	if (!op) return;

	if (op->kind == NET_OP_HLS_ACCEPT) {
		NetHlsAccept *a = (NetHlsAccept *)op;
		hls_on_accept_(a->srv, a, err);
		return;
	}
	if (op->kind == NET_OP_HLS_RECV) {
		NetHlsConn *c = op->hconn;
		if (!c) { free(op->buf); free(op); return; }
		hls_conn_addref_(c);
		c->rxPending = 0;
		if (err == 0 && bytes > 0) {
			io->bytesIn += bytes;
			NetBuf_Append(&c->in, op->buf, (int)bytes);
			c->lastRecv = Net_NowMs();
			if (c->srv->cfg.idleTimeoutMs > 0)
				hls_timer_arm_(c, NET_T_HLS_IDLE,
					c->srv->cfg.idleTimeoutMs);
			hls_parse_(c);
			if (!c->dead) hls_recv_(c);
		} else {
			hls_conn_close_(c);
		}
		free(op->buf);
		free(op);
		hls_conn_release_(c);
		hls_conn_release_(c);
		return;
	}
	if (op->kind == NET_OP_HLS_SEND) {
		NetHlsConn *c = op->hconn;
		if (!c) { free(op); return; }
		hls_conn_addref_(c);
		c->sending = 0;
		if (err == 0) {
			io->bytesOut += bytes;
			if (bytes >= (DWORD)c->tx.len) {
				c->tx.len = 0;
				if (c->tx.p) c->tx.p[0] = '\0';
			} else {
				NetBuf_Consume(&c->tx, (int)bytes);
			}
			hls_tx_flush_(c);
			hls_maybe_close_after_send_(c);
		} else {
			hls_conn_close_(c);
		}
		free(op);
		hls_conn_release_(c);
		hls_conn_release_(c);
		return;
	}
	free(op);
}

void net_hls_on_cmd(NetIo *io, NetCmd *c);

void net_hls_on_cmd(NetIo *io, NetCmd *c)
{
	if (!c) return;
	switch (c->type) {
	case NET_CMD_HLS_START: {
		NetHlsStart *st = (NetHlsStart *)c->p;
		c->p = NULL;
		if (st) hls_start_(io, st);
		break;
	}
	case NET_CMD_HLS_STOP: {
		NetHlsStop *st = (NetHlsStop *)c->p;
		c->p = NULL;
		if (st) {
			hls_stop_(io, st->id, st->done);
			free(st);
		}
		break;
	}
	case NET_CMD_HLS_PUSH: {
		NetHlsPush *p = (NetHlsPush *)c->p;
		c->p = NULL;
		if (p) hls_push_(io, p);
		break;
	}
	case NET_CMD_HLS_STATS: {
		NetHlsStatsCmd *st = (NetHlsStatsCmd *)c->p;
		c->p = NULL;
		if (st) {
			hls_stats_(io, st->id, st->done);
			free(st);
		}
		break;
	}
	default:
		break;
	}
}

void net_hls_cmd_free(NetCmd *c);

void net_hls_cmd_free(NetCmd *c)
{
	if (!c) return;
	switch (c->type) {
	case NET_CMD_HLS_START: {
		NetHlsStart *st = (NetHlsStart *)c->p;
		if (st) {
			hls_cfg_free_(&st->cfg);
			free(st);
			c->p = NULL;
		}
		break;
	}
	case NET_CMD_HLS_STOP: {
		NetHlsStop *st = (NetHlsStop *)c->p;
		if (st) {
			if (st->done) SetEvent(st->done);
			free(st);
			c->p = NULL;
		}
		break;
	}
	case NET_CMD_HLS_STATS: {
		NetHlsStatsCmd *st = (NetHlsStatsCmd *)c->p;
		if (st) {
			if (st->done) SetEvent(st->done);
			free(st);
			c->p = NULL;
		}
		break;
	}
	default:
		if (c->p) { free(c->p); c->p = NULL; }
		break;
	}
}

void net_hls_cleanup_op(NetOp *op);

void net_hls_cleanup_op(NetOp *op)
{
	if (!op) return;
	if (op->kind == NET_OP_HLS_ACCEPT) {
		NetHlsAccept *a = (NetHlsAccept *)op;
		if (a->sock != INVALID_SOCKET) closesocket(a->sock);
		a->sock = INVALID_SOCKET;
	} else if (op->buf) {
		free(op->buf);
		op->buf = NULL;
	}
}

void net_hls_cancel_all(NetIo *io);

void net_hls_cancel_all(NetIo *io)
{
	NetHls *srv;
	if (!io) return;
	for (srv = io->hlsServers; srv; srv = srv->next) {
		NetHlsConn *c;
		srv->stopping = 1;
		srv->state = NET_HLS_ST_STOPPING;
		if (srv->listenSock != INVALID_SOCKET) {
			CancelIoEx((HANDLE)srv->listenSock, NULL);
			closesocket(srv->listenSock);
			srv->listenSock = INVALID_SOCKET;
		}
		for (c = srv->conns; c; c = c->next) {
			c->dead = 1;
			c->state = NET_HLS_C_DEAD;
			hls_timer_cancel_all_(c);
			if (c->s != INVALID_SOCKET) {
				shutdown(c->s, SD_BOTH);
				CancelIoEx((HANDLE)c->s, NULL);
				closesocket(c->s);
				c->s = INVALID_SOCKET;
			}
		}
	}
}

void net_hls_free_all(NetIo *io);

void net_hls_free_all(NetIo *io)
{
	NetHls *srv;
	if (!io) return;
	srv = io->hlsServers;
	io->hlsServers = NULL;
	while (srv) {
		NetHls *next = srv->next;
		NetHlsConn *c = srv->conns;
		NetHlsSeg *seg;
		srv->conns = NULL;
		while (c) {
			NetHlsConn *cn = c->next;
			hls_timer_cancel_all_(c);
			NetBuf_Free(&c->in);
			NetBuf_Free(&c->out);
			NetBuf_Free(&c->tx);
			if (c->s != INVALID_SOCKET) closesocket(c->s);
			free(c);
			c = cn;
		}
		HlsMux_Free(srv->mux);
		seg = srv->segsHead;
		while (seg) {
			NetHlsSeg *sn = seg->next;
			free(seg);
			seg = sn;
		}
		if (srv->listenSock != INVALID_SOCKET) closesocket(srv->listenSock);
		hls_cfg_free_(&srv->cfg);
		free(srv);
		srv = next;
	}
}

/* ── GUI 派发 ────────────────────────────────────────────────────────── */

static void hls_build_url_(UiHlsH *h)
{
	const char *host = h->bindHost[0] ? h->bindHost : "127.0.0.1";

	if (strcmp(host, "0.0.0.0") == 0) host = "127.0.0.1";
	else if (strcmp(host, "::") == 0) host = "::1";
	if (strchr(host, ':'))
		sprintf(h->url, "http://[%s]:%d%s/index.m3u8", host, h->port, h->path);
	else
		sprintf(h->url, "http://%s:%d%s/index.m3u8", host, h->port, h->path);
}

int net_hls_gui_dispatch(UiNet *net, NetEv *ev);

int net_hls_gui_dispatch(UiNet *net, NetEv *ev)
{
	UiHlsH *h = hls_find_gui_(net, ev->id);

	switch (ev->type) {
	case NET_EV_HLS_LISTENING:
		if (h) {
			h->port = ev->code;
			h->state = UI_HLS_LISTENING;
			hls_build_url_(h);
			if (!h->closed && h->cb.listening)
				h->cb.listening(h->user, h->port);
			if (h->ready) SetEvent(h->ready);
		}
		break;
	case NET_EV_HLS_ERROR:
		if (h) {
			h->error = ev->code;
			/* 帧解析失败可恢复: 不改变服务状态, 后续帧继续 */
			if (ev->code != UI_HLS_E_FRAME)
				h->state = UI_HLS_ERROR;
			if (!h->closed && h->cb.error)
				h->cb.error(h->user, ev->code, ev->reason);
			if (h->ready) SetEvent(h->ready);
		}
		break;
	case NET_EV_HLS_CLIENT_OPEN: {
		NetHlsEvOpen *o = (NetHlsEvOpen *)ev->p;
		if (h && o && !h->closed) {
			h->clients++;
			if (h->cb.clientOpen)
				h->cb.clientOpen(h->user, o->peer, o->path);
		}
		break;
	}
	case NET_EV_HLS_CLIENT_CLOSE:
		if (h && !h->closed) {
			if (h->clients > 0) h->clients--;
			if (h->cb.clientClose) h->cb.clientClose(h->user, ev->reason);
		}
		break;
	case NET_EV_HLS_SEGMENT: {
		NetHlsEvSeg *sg = (NetHlsEvSeg *)ev->p;
		if (h && sg) {
			h->stats.segSeq = sg->seq;
			h->stats.segLive = sg->live;
			h->stats.segBytes = sg->totalBytes;
			if (!h->closed && h->cb.segment)
				h->cb.segment(h->user, sg->seq, sg->durMs, sg->bytes);
		}
		break;
	}
	case NET_EV_HLS_STATS:
		if (h && ev->p) h->stats = ((NetHlsEvStats *)ev->p)->st;
		if (ev->done) SetEvent(ev->done);
		break;
	case NET_EV_HLS_STOPPED:
		if (h) h->state = UI_HLS_STOPPED;
		if (ev->done) SetEvent(ev->done);
		break;
	default:
		return 0;
	}
	return 1;
}

/* ── 公开 API (GUI 线程) ─────────────────────────────────────────────── */

static void hls_cfg_normalize_(UiHlsConfig *c, const UiHlsConfig *in)
{
	int plen;
	const char *p;

	memset(c, 0, sizeof(*c));
	c->bindHost = hls_dupstr_(in->bindHost);
	c->port = in->port;
	p = in->path && in->path[0] ? in->path : "/live";
	plen = (int)strlen(p);
	/* 去掉尾部 '/' (保留根 "/") */
	while (plen > 1 && p[plen - 1] == '/') plen--;
	{
		char *q = (char *)malloc((size_t)plen + 1);
		if (q) {
			memcpy(q, p, (size_t)plen);
			q[plen] = '\0';
			c->path = q;
		}
	}
	c->codec = in->codec;
	c->segSeconds = in->segSeconds > 0 ? in->segSeconds : 2;
	if (c->segSeconds > 10) c->segSeconds = 10;
	c->segCount = in->segCount > 0 ? in->segCount : 6;
	if (c->segCount < 2) c->segCount = 2;
	if (c->segCount > 60) c->segCount = 60;
	c->retentionBytes = in->retentionBytes > 0 ? in->retentionBytes
		: (int64_t)64 * 1024 * 1024;
	c->maxClients = in->maxClients > 0 ? in->maxClients : 256;
	if (c->maxClients > 4096) c->maxClients = 4096;
	c->maxPendingBytes = in->maxPendingBytes > 0 ? in->maxPendingBytes
		: 4 * 1024 * 1024;
	if (c->maxPendingBytes < 16 * 1024) c->maxPendingBytes = 16 * 1024;
	c->idleTimeoutMs = in->idleTimeoutMs;
	if (c->idleTimeoutMs <= 0) c->idleTimeoutMs = 30000;
	c->extraHeaders = hls_dupstr_(in->extraHeaders);
	if (in->page) {
		int n = in->pageLen > 0 ? in->pageLen : (int)strlen(in->page);
		char *q = (char *)malloc((size_t)n + 1);
		if (q) {
			memcpy(q, in->page, (size_t)n);
			q[n] = '\0';
			c->page = q;
			c->pageLen = n;
		}
	}
	c->trace = in->trace;
}

static int hls_path_valid_(const char *p)
{
	int i;
	if (!p || p[0] != '/' || p[1] == '\0') return 0;
	if ((int)strlen(p) >= 120) return 0;
	for (i = 0; p[i]; i++) {
		if (p[i] == ' ' || p[i] == '?' || p[i] == '\r' || p[i] == '\n' ||
		    p[i] == '#')
			return 0;
	}
	return 1;
}

UiHlsServer *UiHlsServer_Create(UiNet *net, const UiHlsConfig *cfg,
	const UiHlsCallbacks *cb, void *user)
{
	UiHlsH *h;
	NetCmd *cmd;
	NetHlsStart *st;
	UiHlsConfig c;
	uint64_t id;

	if (!net || !net->alive || !cfg || !cb) return NULL;
	if (cfg->codec != UI_HLS_CODEC_H264) return NULL;

	hls_install_();
	memset(&c, 0, sizeof(c));
	hls_cfg_normalize_(&c, cfg);
	if (!hls_path_valid_(c.path)) {
		hls_cfg_free_(&c);
		return NULL;
	}

	h = (UiHlsH *)calloc(1, sizeof(UiHlsH));
	cmd = (NetCmd *)calloc(1, sizeof(NetCmd));
	st = (NetHlsStart *)calloc(1, sizeof(NetHlsStart));
	if (!h || !cmd || !st) {
		if (h) free(h);
		if (cmd) free(cmd);
		if (st) free(st);
		hls_cfg_free_(&c);
		return NULL;
	}

	id = net->nextId++;
	if (net->nextId == 0) net->nextId = 1;
	h->id = id;
	h->net = net;
	h->cb = *cb;
	h->user = user;
	h->state = UI_HLS_STARTING;
	h->stats.segSeq = -1;
	h->ready = CreateEventW(NULL, FALSE, FALSE, NULL);
	Net_StrCopy(h->path, (int)sizeof(h->path), c.path ? c.path : "/live");
	Net_StrCopy(h->bindHost, (int)sizeof(h->bindHost),
		c.bindHost ? c.bindHost : "");

	st->id = id;
	st->cfg = c;                 /* 字符串所有权转移 */
	memset(&c, 0, sizeof(c));

	cmd->type = NET_CMD_HLS_START;
	cmd->p = st;
	h->next = net->hlsList;
	net->hlsList = h;
	net_cmd_post(net, cmd);

	if (h->ready) {
		net_wait_alertable(h->ready, INFINITE);
		CloseHandle(h->ready);
		h->ready = NULL;
	}
	if (h->state == UI_HLS_ERROR) {
		hls_unlink_gui_(net, h);
		free(h);
		return NULL;
	}
	return (UiHlsServer *)h;
}

void UiHlsServer_Destroy(UiHlsServer *srv)
{
	UiHlsH *h = (UiHlsH *)srv;
	HANDLE done = NULL;

	if (!h) return;
	InterlockedExchange(&h->closed, 1);
	if (h->net && h->net->alive && h->state != UI_HLS_STOPPED) {
		NetCmd *cmd = (NetCmd *)calloc(1, sizeof(NetCmd));
		NetHlsStop *st = (NetHlsStop *)calloc(1, sizeof(NetHlsStop));
		done = CreateEventW(NULL, FALSE, FALSE, NULL);
		if (cmd && st && done) {
			st->id = h->id;
			st->done = done;
			cmd->type = NET_CMD_HLS_STOP;
			cmd->p = st;
			net_cmd_post(h->net, cmd);
			net_wait_alertable(done, 20000);
		} else {
			if (cmd) free(cmd);
			if (st) free(st);
		}
	}
	if (done) CloseHandle(done);
	while (h->refs > 0) Sleep(1);   /* 在途 PushFrame 完成 */
	hls_unlink_gui_(h->net, h);
	if (h->ready) CloseHandle(h->ready);
	free(h);
}

int UiHlsServer_PushFrame(UiHlsServer *srv, const UiHlsFrame *frame)
{
	UiHlsH *h = (UiHlsH *)srv;
	NetCmd *cmd;
	NetHlsPush *p;

	if (!h || !frame || !frame->data || frame->len <= 0) return 0;
	if (frame->len > HLS_FRAME_MAX) return 0;
	if (h->closed) return 0;

	InterlockedIncrement(&h->refs);
	if (h->closed || !h->net || !h->net->alive) {
		InterlockedDecrement(&h->refs);
		return 0;
	}
	cmd = (NetCmd *)calloc(1, sizeof(NetCmd));
	p = (NetHlsPush *)malloc(sizeof(NetHlsPush) + (size_t)frame->len - 1);
	if (!cmd || !p) {
		if (cmd) free(cmd);
		if (p) free(p);
		InterlockedDecrement(&h->refs);
		return 0;
	}
	p->srvId = h->id;
	p->key = frame->key ? 1 : 0;
	p->ptsMs = frame->ptsMs;
	p->len = frame->len;
	memcpy(p->data, frame->data, (size_t)frame->len);
	cmd->type = NET_CMD_HLS_PUSH;
	cmd->p = p;
	net_cmd_post(h->net, cmd);
	InterlockedDecrement(&h->refs);
	return 1;
}

int UiHlsServer_Port(const UiHlsServer *srv)
{
	const UiHlsH *h = (const UiHlsH *)srv;
	return h ? h->port : 0;
}

int UiHlsServer_State(const UiHlsServer *srv)
{
	const UiHlsH *h = (const UiHlsH *)srv;
	return h ? h->state : UI_HLS_STOPPED;
}

int UiHlsServer_Clients(const UiHlsServer *srv)
{
	const UiHlsH *h = (const UiHlsH *)srv;
	return h ? h->clients : 0;
}

const char *UiHlsServer_PlaylistUrl(const UiHlsServer *srv)
{
	const UiHlsH *h = (const UiHlsH *)srv;
	if (!h || h->state != UI_HLS_LISTENING) return "";
	return h->url;
}

void UiHlsServer_Stats(const UiHlsServer *srv, UiHlsStats *out)
{
	const UiHlsH *h = (const UiHlsH *)srv;
	HANDLE done;
	NetCmd *cmd;
	NetHlsStatsCmd *st;

	if (!out) return;
	memset(out, 0, sizeof(*out));
	out->segSeq = -1;
	if (!h || h->closed || h->state != UI_HLS_LISTENING) return;
	if (!h->net || !h->net->alive) return;

	cmd = (NetCmd *)calloc(1, sizeof(NetCmd));
	st = (NetHlsStatsCmd *)calloc(1, sizeof(NetHlsStatsCmd));
	done = CreateEventW(NULL, FALSE, FALSE, NULL);
	if (!cmd || !st || !done) {
		if (cmd) free(cmd);
		if (st) free(st);
		if (done) CloseHandle(done);
		*out = h->stats;
		return;
	}
	st->id = h->id;
	st->done = done;
	cmd->type = NET_CMD_HLS_STATS;
	cmd->p = st;
	net_cmd_post(h->net, cmd);
	net_wait_alertable(done, 2000);
	CloseHandle(done);
	*out = h->stats;
}
