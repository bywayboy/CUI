/*
 * net_udp.c - UDP 客户端与监听服务端 (0CRT)
 *
 * 客户端: connected UDP (本机临时端口, 网卡由路由表自动选), 一包一回调,
 *         复用 NetConn 的 DNS / 定时器 / 注册表 (kind = NET_K_UDP)。
 * 服务端: 固定本机端口, 永不 connect, 按源地址维护 peer 表 (上限驱逐 + 空闲过期)。
 *
 * Windows connected-UDP 铁律 (设计方案 §10.2):
 *   1) connect 前不得 bind(INADDR_ANY), 否则收不到回包 —— 源地址交给 connect 选;
 *   2) connect 后再发往其它地址得 WSAEISCONN —— 客户端因此没有 SendTo;
 *   3) connect 不能换对端也不能可靠断开 —— 换地址只能重建句柄;
 *   4) ICMP 端口不可达会毒化后续调用 —— 建 socket 后立刻关 SIO_UDP_CONNRESET;
 *   5) 组播/广播与 connect 组合不可靠 —— v1 只在服务端侧支持。
 *
 * 数据报语义: 一包一回调 (含 len==0); 收包截断宁可丢整包也不交半包;
 * 发送侧不排队, 用在途上限做背压 (满则 Send 返回 0)。
 */
#include "net/net_internal.h"
#include "log.h"

void *malloc(size_t sz);
void *calloc(size_t n, size_t sz);
void *realloc(void *p, size_t sz);
void free(void *p);
void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
size_t strlen(const char *s);
char *strchr(const char *s, int c);
int sprintf(char *buf, const char *fmt, ...);

#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET 0x9800000CU   /* _WSAIOW(IOC_VENDOR, 12) */
#endif

#define UDP_DGRAM_DEF     8192      /* 默认收包缓冲 */
#define UDP_DGRAM_MAX     65507     /* 单个 UDP 数据报上限 */
#define UDP_SEND_PENDING  64
#define UDP_SEND_PENDING_MAX 4096   /* maxSendPending 上限, 防止单句柄吃光内存 */
#define UDP_RECV_PENDING  4
#define UDP_RECV_PEND_MAX 256
#define UDP_PEERS_MAX     64
#define UDP_PEER_IDLE_MS  30000
#define UDP_REPORT_MS     1000      /* 截断/发送失败的限流窗口 */
#define UDP_PEER_CAP      64

static void udp_srv_release_(NetUdpSrv *srv);
static void udp_peer_close_(NetUdpSrv *srv, NetUdpPeer *p, int reason);
static void udp_peer_timer_cancel_(NetUdpPeer *p);
static void udp_srv_maybe_stopped_(NetUdpSrv *srv);

/* 弱注册表: 通用层只经 g_netUdp 调进来; 未使用 UDP 的应用不会链接本模块。
   逐项赋值而非静态 vtable, 避免 .rdata 引用把函数钉进非 UDP 应用。 */
static void udp_install_(void)
{
	if (g_netUdp.on_cmd) return;
	g_netUdp.connect = net_udp_connect;
	g_netUdp.on_timeout = net_udp_on_timeout;
	g_netUdp.on_fail = net_udp_on_fail;
	g_netUdp.conn_free = net_udp_conn_free;
	g_netUdp.on_cmd = net_udp_on_cmd;
	g_netUdp.cmd_free = net_udp_cmd_free;
	g_netUdp.on_completion = net_udp_on_completion;
	g_netUdp.cleanup_op = net_udp_cleanup_op;
	g_netUdp.peer_timer_fire = net_udp_peer_timer_fire;
	g_netUdp.cancel_all = net_udp_cancel_all;
	g_netUdp.free_all = net_udp_free_all;
	g_netUdp.gui_dispatch = net_udp_gui_dispatch;
}

/* ── 小工具 ──────────────────────────────────────────────────────────── */

static char *udp_dup_(const char *s)
{
	size_t n;
	char *d;
	if (!s) return NULL;
	n = strlen(s) + 1;
	d = (char *)malloc(n);
	if (d) memcpy(d, s, n);
	return d;
}

static int udp_alen_(const SOCKADDR *sa)
{
	if (!sa) return 0;
	if (sa->sa_family == AF_INET) return (int)sizeof(struct sockaddr_in);
	if (sa->sa_family == AF_INET6) return (int)sizeof(struct sockaddr_in6);
	return 0;
}

static void udp_sa_port_(SOCKADDR_STORAGE *sa, int port)
{
	if (sa->ss_family == AF_INET)
		((struct sockaddr_in *)sa)->sin_port = htons((u_short)port);
	else if (sa->ss_family == AF_INET6)
		((struct sockaddr_in6 *)sa)->sin6_port = htons((u_short)port);
}

/* IP 字面量 -> 地址 (端口 0); "0.0.0.0"/"::" 一律拒绝, 它们该走服务端 bind */
static int udp_dup_str_(char *dst, int cap, const char *src)
{
	int i = 0;
	if (!dst || cap <= 0 || !src) return 0;
	for (; src[i] && i < cap - 1; i++) dst[i] = src[i];
	dst[i] = '\0';
	return 1;
}

static int udp_port_(const char *s)
{
	int n = 0;
	if (!s || !*s) return -1;
	while (*s == ' ') s++;
	if (!*s) return -1;
	while (*s >= '0' && *s <= '9') {
		n = n * 10 + (*s - '0');
		if (n > 65535) return -1;
		s++;
	}
	if (*s) return -1;
	return n;
}

static int udp_is_zero6_(const IN6_ADDR *a)
{
	int i;
	for (i = 0; i < 16; i++) if (a->u.Byte[i]) return 0;
	return 1;
}

/* IP 字面量 -> 地址 (端口 0)。allowAny=0 时拒绝 "0.0.0.0"/"::" (通配只该用于服务端 bind)。 */
static int udp_lit_(const char *s, SOCKADDR_STORAGE *out, int allowAny)
{
	IN_ADDR v4;
	IN6_ADDR v6;
	if (!s || !out) return 0;
	if (InetPtonA(AF_INET, s, &v4) == 1) {
		if (!allowAny && v4.S_un.S_addr == 0) return 0;
		memset(out, 0, sizeof(*out));
		((struct sockaddr_in *)out)->sin_family = AF_INET;
		((struct sockaddr_in *)out)->sin_addr = v4;
		return 1;
	}
	if (InetPtonA(AF_INET6, s, &v6) == 1) {
		if (!allowAny && udp_is_zero6_(&v6)) return 0;
		memset(out, 0, sizeof(*out));
		((struct sockaddr_in6 *)out)->sin6_family = AF_INET6;
		((struct sockaddr_in6 *)out)->sin6_addr = v6;
		return 1;
	}
	return 0;
}

/* 组播组: v4 需 224.0.0.0/4, v6 需 ff00::/12 */
static int udp_group_lit_(const char *s, SOCKADDR_STORAGE *out)
{
	if (!udp_lit_(s, out, 0)) return 0;
	if (out->ss_family == AF_INET) {
		BYTE b = (BYTE)(((struct sockaddr_in *)out)->sin_addr.s_addr & 0xFF);
		if (b < 224 || b > 239) return 0;
	} else {
		BYTE *b = (BYTE *)&((struct sockaddr_in6 *)out)->sin6_addr;
		if (b[0] != 0xff) return 0;
	}
	return 1;
}

/* "ip:port" / "[v6]:port" -> host 文本 + 端口 (无端口时 *port=-1); 0=格式非法 */
static int udp_split_peer_(const char *s, char *host, int hcap, int *port)
{
	int hl;
	const char *t;
	int colons = 0;

	if (!s || !host || hcap <= 0 || !port) return 0;
	*port = -1;
	host[0] = '\0';
	if (s[0] == '[') {
		const char *end = strchr(s, ']');
		if (!end) return 0;
		hl = (int)(end - s - 1);
		if (hl <= 0 || hl >= hcap) return 0;
		memcpy(host, s + 1, (size_t)hl);
		host[hl] = '\0';
		if (end[1] != ':' || !end[2]) return 0;
		*port = udp_port_(end + 2);
		return *port >= 0 ? 1 : 0;
	}
	for (t = s; *t; t++) if (*t == ':') colons++;
	if (colons == 1) {
		for (t = s; *t; t++) if (*t == ':') break;
		hl = (int)(t - s);
		if (hl <= 0 || hl >= hcap) return 0;
		memcpy(host, s, (size_t)hl);
		host[hl] = '\0';
		*port = udp_port_(t + 1);
		return *port >= 0 ? 1 : 0;
	}
	if (colons > 1) {                  /* 裸 v6: 带不了端口 */
		udp_dup_str_(host, hcap, s);
		return host[0] ? 1 : 0;
	}
	udp_dup_str_(host, hcap, s);
	return host[0] ? 1 : 0;
}

/* "ip:port" / "[v6]:port" -> 带端口地址 */
static int udp_parse_peer_(const char *s, SOCKADDR_STORAGE *out)
{
	char host[64];
	int port;

	if (!out) return 0;
	memset(out, 0, sizeof(*out));
	if (!udp_split_peer_(s, host, (int)sizeof(host), &port)) return 0;
	if (port <= 0 || port > 65535) return 0;
	if (!udp_lit_(host, out, 0)) return 0;
	udp_sa_port_(out, port);
	return 1;
}

static void udp_peer_str_(const SOCKADDR *sa, char *out, int cap)
{
	char host[64];
	DWORD hlen = sizeof(host);
	int port;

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

static int udp_same_addr_(const SOCKADDR_STORAGE *a, const SOCKADDR *b)
{
	if (!a || !b || a->ss_family != b->sa_family) return 0;
	if (a->ss_family == AF_INET) {
		const struct sockaddr_in *x = (const struct sockaddr_in *)a;
		const struct sockaddr_in *y = (const struct sockaddr_in *)b;
		return x->sin_port == y->sin_port &&
			x->sin_addr.S_un.S_addr == y->sin_addr.S_un.S_addr;
	}
	if (a->ss_family == AF_INET6) {
		const struct sockaddr_in6 *x = (const struct sockaddr_in6 *)a;
		const struct sockaddr_in6 *y = (const struct sockaddr_in6 *)b;
		return x->sin6_port == y->sin6_port &&
			memcmp(&x->sin6_addr, &y->sin6_addr, 16) == 0;
	}
	return 0;
}

/* 白名单: "ip[,ip:port]..."。条目不带端口则只比地址; NULL/空表示全收。
   创建时解析成二进制地址, 收包路径不做字符串比较, 也避免 IPv6 书写差异。 */
static int udp_same_ip_(const SOCKADDR_STORAGE *a, const SOCKADDR *b)
{
	if (!a || !b || a->ss_family != b->sa_family) return 0;
	if (a->ss_family == AF_INET)
		return ((const struct sockaddr_in *)a)->sin_addr.S_un.S_addr ==
			((const struct sockaddr_in *)b)->sin_addr.S_un.S_addr;
	if (a->ss_family == AF_INET6)
		return memcmp(&((const struct sockaddr_in6 *)a)->sin6_addr,
			&((const struct sockaddr_in6 *)b)->sin6_addr, 16) == 0;
	return 0;
}

static int udp_allow_(const NetUdpSrv *srv, const SOCKADDR *from)
{
	int i, port;

	if (srv->allowCount <= 0) return 1;
	if (!from) return 0;
	if (from->sa_family == AF_INET)
		port = ntohs(((const struct sockaddr_in *)from)->sin_port);
	else if (from->sa_family == AF_INET6)
		port = ntohs(((const struct sockaddr_in6 *)from)->sin6_port);
	else
		return 0;
	for (i = 0; i < srv->allowCount; i++) {
		if (!udp_same_ip_(&srv->allowAddrs[i], from)) continue;
		if (srv->allowPorts[i] < 0 || srv->allowPorts[i] == port) return 1;
	}
	return 0;
}

static void udp_allow_free_(NetUdpSrv *srv)
{
	if (!srv) return;
	if (srv->allowAddrs) free(srv->allowAddrs);
	if (srv->allowPorts) free(srv->allowPorts);
	srv->allowAddrs = NULL;
	srv->allowPorts = NULL;
	srv->allowCount = 0;
}

/* 0 = 条目非法/内存不足 (启动失败, 不做静默放行) */
static int udp_allow_parse_(NetUdpSrv *srv)
{
	const char *p;
	int n = 0, i = 0;
	char tok[128];

	if (!srv->cfg.allowPeers || !srv->cfg.allowPeers[0]) return 1;
	for (p = srv->cfg.allowPeers; *p; ) {
		while (*p == ' ' || *p == '\t' || *p == ',') p++;
		if (!*p) break;
		n++;
		while (*p && *p != ',') p++;
	}
	if (n <= 0) return 1;
	srv->allowAddrs = (SOCKADDR_STORAGE *)calloc((size_t)n, sizeof(SOCKADDR_STORAGE));
	srv->allowPorts = (int *)calloc((size_t)n, sizeof(int));
	if (!srv->allowAddrs || !srv->allowPorts) { udp_allow_free_(srv); return 0; }
	for (p = srv->cfg.allowPeers; *p && i < n; ) {
		const char *b, *comma;
		int el, port = -1;
		char host[64];

		while (*p == ' ' || *p == '\t' || *p == ',') p++;
		if (!*p) break;
		comma = strchr(p, ',');
		b = comma ? comma : p + strlen(p);
		while (b > p && (b[-1] == ' ' || b[-1] == '\t')) b--;
		el = (int)(b - p);
		if (el <= 0 || el >= (int)sizeof(tok)) { udp_allow_free_(srv); return 0; }
		memcpy(tok, p, (size_t)el);
		tok[el] = '\0';
		if (!udp_split_peer_(tok, host, (int)sizeof(host), &port) ||
		    !udp_lit_(host, &srv->allowAddrs[i], 0)) {
			udp_allow_free_(srv);
			return 0;
		}
		srv->allowPorts[i] = port;
		i++;
		p = comma ? comma + 1 : b;
	}
	srv->allowCount = i;
	return 1;
}

static void udp_cfg_free_(UiUdpServerConfig *c)
{
	if (!c) return;
	if (c->bindHost) free((void *)c->bindHost);
	if (c->multicast) free((void *)c->multicast);
	if (c->allowPeers) free((void *)c->allowPeers);
	memset(c, 0, sizeof(*c));
}

/* ── 事件 ────────────────────────────────────────────────────────────── */

static void udp_emit_(NetIo *io, int type, uint64_t id, int code, const char *msg)
{
	NetEv *ev = net_ev_new(io->owner, type, id);
	if (!ev) return;
	ev->code = code;
	Net_StrCopy(ev->reason, (int)sizeof(ev->reason), msg ? msg : "");
	net_post(io, ev);
}

static void udp_emit_dgram_(NetIo *io, uint64_t id, const void *data, int len)
{
	NetEv *ev = net_ev_new(io->owner, NET_EV_UDP_MSG, id);
	NetDgram *m;
	if (!ev) return;
	m = (NetDgram *)malloc(sizeof(NetDgram) + (size_t)(len > 0 ? len : 0));
	if (!m) { free(ev); return; }
	m->opcode = 0;
	m->len = len;
	if (len > 0) memcpy(m->data, data, (size_t)len);
	ev->p = m;
	net_post(io, ev);
}

static void udp_srv_emit_(NetIo *io, int type, uint64_t srvId, uint64_t peerId,
	int code, const char *msg)
{
	NetEv *ev = net_ev_new(io->owner, type, srvId);
	if (!ev) return;
	ev->srvId = srvId;
	ev->connId = peerId;
	ev->code = code;
	Net_StrCopy(ev->reason, (int)sizeof(ev->reason), msg ? msg : "");
	net_post(io, ev);
}

static void udp_srv_emit_dgram_(NetIo *io, uint64_t srvId, uint64_t peerId,
	const void *data, int len)
{
	NetEv *ev = net_ev_new(io->owner, NET_EV_UDP_SRV_MSG, srvId);
	NetDgram *m;
	if (!ev) return;
	m = (NetDgram *)malloc(sizeof(NetDgram) + (size_t)(len > 0 ? len : 0));
	if (!m) { free(ev); return; }
	m->opcode = 0;
	m->len = len;
	if (len > 0) memcpy(m->data, data, (size_t)len);
	ev->srvId = srvId;
	ev->connId = peerId;
	ev->p = m;
	net_post(io, ev);
}

/* ── 客户端 ──────────────────────────────────────────────────────────── */

static void udp_recv_(NetConn *conn)
{
	NetUdp *u = conn->udp;
	NetOp *op;
	WSABUF ws;
	DWORD flags = 0;
	int r;

	if (conn->dead || conn->rxPending || conn->s == INVALID_SOCKET || !u) return;
	op = (NetOp *)calloc(1, sizeof(NetOp));
	if (!op) { net_conn_fail(conn, UI_NET_E_OOM); return; }
	op->buf = (char *)malloc((size_t)u->maxDatagram);
	if (!op->buf) { free(op); net_conn_fail(conn, UI_NET_E_OOM); return; }
	op->bufCap = u->maxDatagram;
	op->kind = NET_OP_UDP_RECV;
	op->conn = conn;
	ws.buf = op->buf;
	ws.len = (ULONG)u->maxDatagram;
	conn->rxPending = 1;
	net_conn_addref(conn);
	r = WSARecv(conn->s, &ws, 1, NULL, &flags, &op->ov, NULL);
	if (r == SOCKET_ERROR && WSAGetLastError() != WSA_IO_PENDING) {
		conn->rxPending = 0;
		free(op->buf);
		free(op);
		net_conn_release(conn);
		net_conn_fail(conn, UI_NET_E_CLOSED);
	}
}

void net_udp_on_fail(NetConn *conn, int err)
{
	if (!conn) return;
	udp_emit_(conn->io, NET_EV_UDP_ERROR, conn->id, err,
		err == UI_NET_E_DNS ? "resolve failed" :
		err == UI_NET_E_TIMEOUT ? "connect timeout" : "connect failed");
}

void net_udp_connect(NetConn *conn)
{
	NetIo *io = conn->io;
	NetUdp *u = conn->udp;
	int i;

	if (!conn || conn->dead || !u) return;
	for (i = conn->addrIdx; i < conn->addrCount; i++) {
		SOCKADDR_STORAGE *a = &conn->addrs[i];
		int alen = udp_alen_((const SOCKADDR *)a);
		SOCKET s;
		BOOL noReset = FALSE;
		DWORD ret = 0;

		if (alen <= 0) continue;
		s = WSASocketW(a->ss_family, SOCK_DGRAM, IPPROTO_UDP, NULL, 0,
			WSA_FLAG_OVERLAPPED);
		if (s == INVALID_SOCKET) continue;
		/* 铁律 4: 关 ICMP 端口不可达, 否则一次丢包毒化整条会话 */
		WSAIoctl(s, SIO_UDP_CONNRESET, &noReset, sizeof(noReset), NULL, 0,
			&ret, NULL, NULL);
		if (u->localSet) {
			int llen = udp_alen_((const SOCKADDR *)&u->local);
			if (llen <= 0 || ((const SOCKADDR *)&u->local)->sa_family != a->ss_family ||
			    bind(s, (const struct sockaddr *)&u->local, llen) != 0) {
				closesocket(s);
				continue;
			}
		}
		if (CreateIoCompletionPort((HANDLE)s, io->iocp, 0, 0) == NULL) {
			closesocket(s);
			continue;
		}
		/* 铁律 1: 未指定本机地址时绝不 bind, 让 connect 按路由选源地址 */
		if (connect(s, (const struct sockaddr *)a, alen) != 0) {
			closesocket(s);
			continue;
		}
		conn->s = s;
		conn->family = a->ss_family;
		conn->addrIdx = i;
		conn->state = NET_S_TRANSPORT;
		net_timer_cancel(conn, NET_T_CONNECT);
		u->ready = 1;
		u->timedOut = 0;
		{
			SOCKADDR_STORAGE ln;
			int llen = (int)sizeof(ln);
			int port = 0;
			memset(&ln, 0, sizeof(ln));
			if (getsockname(s, (struct sockaddr *)&ln, &llen) == 0) {
				if (ln.ss_family == AF_INET)
					port = ntohs(((struct sockaddr_in *)&ln)->sin_port);
				else if (ln.ss_family == AF_INET6)
					port = ntohs(((struct sockaddr_in6 *)&ln)->sin6_port);
			}
			udp_emit_(io, NET_EV_UDP_READY, conn->id, port, "");
		}
		if (u->recvTimeoutMs > 0)
			net_timer_arm(conn, NET_T_UDP_TIMEOUT, u->recvTimeoutMs);
		udp_recv_(conn);
		return;
	}
	Log_Write("[udp] all %d addrs failed for %s", conn->addrCount, conn->host);
	net_conn_fail(conn, UI_NET_E_CONNECT);
}

void net_udp_on_timeout(NetConn *conn)
{
	NetUdp *u;
	if (!conn || conn->dead) return;
	u = conn->udp;
	if (!u || !u->ready || u->timedOut) return;
	u->timedOut = 1;            /* 一次性: 收到包后自动重新武装 */
	udp_emit_(conn->io, NET_EV_UDP_ERROR, conn->id, UI_NET_E_TIMEOUT,
		"recv timeout");
}

void net_udp_conn_free(NetConn *conn)
{
	if (!conn || !conn->udp) return;
	free(conn->udp);
	conn->udp = NULL;
}

/* ── 服务端: 生命周期 ────────────────────────────────────────────────── */

static void udp_srv_addref_(NetUdpSrv *srv)
{
	if (srv) srv->refs++;
}

static void udp_srv_unlink_free_(NetUdpSrv *srv)
{
	NetIo *io;
	NetUdpSrv **pp;

	if (!srv) return;
	io = srv->io;
	if (srv->s != INVALID_SOCKET) {
		CancelIoEx((HANDLE)srv->s, NULL);
		closesocket(srv->s);
		srv->s = INVALID_SOCKET;
	}
	if (io) {
		for (pp = &io->udpServers; *pp; pp = &(*pp)->next) {
			if (*pp == srv) { *pp = srv->next; break; }
		}
	}
	udp_allow_free_(srv);
	udp_cfg_free_(&srv->cfg);
	free(srv);
}

static void udp_srv_release_(NetUdpSrv *srv)
{
	if (!srv) return;
	if (srv->refs > 0) srv->refs--;
	if (srv->refs <= 0) udp_srv_unlink_free_(srv);
}

static void udp_srv_maybe_stopped_(NetUdpSrv *srv)
{
	HANDLE done;

	if (!srv || !srv->stopping || srv->inStop) return;
	if (srv->io && srv->io->stopping) return;   /* 交给 cancel_all/free_all 收尾 */
	if (srv->recvPending > 0 || srv->sendPending > 0 || srv->peerCount > 0) return;
	srv->inStop = 1;
	srv->state = NET_SRV_ST_STOPPED;
	done = srv->stopDone;
	srv->stopDone = NULL;
	if (done) {
		NetEv *ev = net_ev_new(srv->io->owner, NET_EV_UDP_SRV_STOPPED, srv->id);
		if (ev) {
			ev->srvId = srv->id;
			ev->done = done;
			net_post(srv->io, ev);
		} else {
			SetEvent(done);
		}
	}
	udp_srv_release_(srv);          /* 注册表引用 */
}

static NetUdpSrv *udp_srv_by_id_(NetIo *io, uint64_t id)
{
	NetUdpSrv *s;
	if (!io) return NULL;
	for (s = io->udpServers; s; s = s->next)
		if (s->id == id) return s;
	return NULL;
}

/* ── 服务端: peer 表 ─────────────────────────────────────────────────── */

static void udp_peer_addref_(NetUdpPeer *p)
{
	if (p) p->refs++;
}

static void udp_peer_release_(NetUdpPeer *p)
{
	NetUdpSrv *srv;
	if (!p) return;
	if (p->refs > 0) p->refs--;
	if (p->refs > 0) return;
	srv = p->srv;
	udp_peer_timer_cancel_(p);
	p->srv = NULL;
	free(p);
	if (srv) udp_srv_release_(srv);
}

static void udp_peer_timer_cancel_(NetUdpPeer *p)
{
	NetTimer *t;
	if (!p || !p->idleTimer) return;
	t = p->idleTimer;
	p->idleTimer = NULL;
	if (p->srv && p->srv->io) UiHeap_Erase(&p->srv->io->timers, &t->hn);
	free(t);
}

static void udp_peer_timer_arm_(NetUdpPeer *p, int ms)
{
	NetIo *io;
	NetTimer *t;

	if (!p || p->dead || !p->srv || !p->srv->io || ms <= 0) return;
	io = p->srv->io;
	/* 热路径: 复用已有节点, 只改 deadline (省掉每包一次 malloc/free) */
	t = p->idleTimer;
	if (t) {
		UiHeap_Erase(&io->timers, &t->hn);
		p->idleTimer = NULL;
	} else {
		t = (NetTimer *)calloc(1, sizeof(NetTimer));
		if (!t) return;
		t->hn.idx = -1;
		t->ownerKind = NET_TIMER_PEER;
		t->upeer = p;
		t->kind = NET_TIMER_PEER;
	}
	t->hn.deadline = Net_NowMs() + (uint64_t)ms;
	t->hn.seq = ++io->seq;
	t->hn.ptr = t;
	if (!UiHeap_Push(&io->timers, &t->hn)) { free(t); return; }
	p->idleTimer = t;
}

static NetUdpPeer *udp_peer_find_(NetUdpSrv *srv, const SOCKADDR *from)
{
	NetUdpPeer *p;
	if (!srv || !from) return NULL;
	for (p = srv->peers; p; p = p->next)
		if (!p->dead && udp_same_addr_(&p->addr, from)) return p;
	return NULL;
}

static NetUdpPeer *udp_peer_by_id_(NetUdpSrv *srv, uint64_t id)
{
	NetUdpPeer *p;
	if (!srv) return NULL;
	for (p = srv->peers; p; p = p->next)
		if (!p->dead && p->id == id) return p;
	return NULL;
}

static void udp_peer_close_(NetUdpSrv *srv, NetUdpPeer *p, int reason)
{
	NetUdpPeer **pp;

	if (!srv || !p || p->dead) return;
	p->dead = 1;
	udp_peer_timer_cancel_(p);
	for (pp = &srv->peers; *pp; pp = &(*pp)->next) {
		if (*pp == p) { *pp = p->next; break; }
	}
	if (srv->peerCount > 0) srv->peerCount--;
	udp_srv_emit_(srv->io, NET_EV_UDP_SRV_PEER_CLOSE, srv->id, p->id, reason, "");
	udp_peer_release_(p);          /* 表引用 */
	udp_srv_maybe_stopped_(srv);
}

/* 表满: 驱逐最久未见的 peer 腾位 */
static void udp_peer_evict_(NetUdpSrv *srv)
{
	NetUdpPeer *p, *oldest = NULL;
	for (p = srv->peers; p; p = p->next) {
		if (p->dead) continue;
		if (!oldest || p->lastSeen < oldest->lastSeen) oldest = p;
	}
	if (oldest) udp_peer_close_(srv, oldest, 1);
}

void net_udp_peer_timer_fire(NetUdpPeer *p)
{
	if (!p || p->dead || !p->srv) return;
	udp_peer_close_(p->srv, p, 0);
}

/* ── 服务端: 收发 ────────────────────────────────────────────────────── */

static void udp_srv_report_(NetUdpSrv *srv, int type, int err, const char *msg,
	ULONGLONG *at)
{
	ULONGLONG now = Net_NowMs();
	if (*at && now - *at < UDP_REPORT_MS) return;
	*at = now;
	udp_srv_emit_(srv->io, type, srv->id, 0, err, msg);
}

static int udp_srv_recv_(NetUdpSrv *srv)
{
	NetOp *op;
	WSABUF ws;
	DWORD flags = 0, got = 0;
	int r;

	if (!srv || srv->stopping || srv->io->stopping || srv->s == INVALID_SOCKET)
		return 0;
	op = (NetOp *)calloc(1, sizeof(NetOp));
	if (!op) return 0;
	op->buf = (char *)malloc((size_t)srv->cfg.maxDatagram);
	if (!op->buf) { free(op); return 0; }
	op->bufCap = srv->cfg.maxDatagram;
	op->kind = NET_OP_UDP_SRV_RECV;
	op->usrv = srv;
	op->addrLen = (int)sizeof(op->addr);
	ws.buf = op->buf;
	ws.len = (ULONG)srv->cfg.maxDatagram;
	udp_srv_addref_(srv);
	srv->recvPending++;
	r = WSARecvFrom(srv->s, &ws, 1, &got, &flags, (struct sockaddr *)&op->addr,
		&op->addrLen, &op->ov, NULL);
	if (r == SOCKET_ERROR && WSAGetLastError() != WSA_IO_PENDING) {
		srv->recvPending--;
		udp_srv_release_(srv);
		free(op->buf);
		free(op);
		return 0;
	}
	return 1;
}

static void udp_srv_on_data_(NetUdpSrv *srv, const SOCKADDR *from, int alen,
	const char *buf, int len)
{
	NetIo *io = srv->io;
	NetUdpPeer *p = udp_peer_find_(srv, from);
	char peer[UDP_PEER_CAP];

	if (!p) {
		udp_peer_str_(from, peer, (int)sizeof(peer));
		/* 白名单在 IO 侧判定: 不接受的对端静默忽略, 不产 APC */
		if (!udp_allow_(srv, from)) return;
		if (srv->peerCount >= srv->cfg.maxPeers) udp_peer_evict_(srv);
		if (srv->peerCount >= srv->cfg.maxPeers) return;
		p = (NetUdpPeer *)calloc(1, sizeof(NetUdpPeer));
		if (!p) return;
		udp_srv_addref_(srv);            /* peer 引用 srv */
		p->srv = srv;
		if (alen > 0 && alen <= (int)sizeof(p->addr)) {
			memcpy(&p->addr, from, (size_t)alen);
			p->alen = alen;
		}
		p->id = ++srv->peerSeq;
		p->refs = 1;
		p->lastSeen = Net_NowMs();
		p->next = srv->peers;
		srv->peers = p;
		srv->peerCount++;
		udp_srv_emit_(io, NET_EV_UDP_SRV_PEER_OPEN, srv->id, p->id, 0, peer);
	}
	p->lastSeen = Net_NowMs();
	if (srv->cfg.peerIdleMs > 0) udp_peer_timer_arm_(p, srv->cfg.peerIdleMs);
	udp_srv_emit_dgram_(io, srv->id, p->id, buf, len);
}

static int udp_srv_send_(NetUdpSrv *srv, const SOCKADDR *to, int alen,
	const void *data, int len)
{
	NetOp *op;
	WSABUF ws;
	DWORD flags = 0, sent = 0;
	int r;

	if (!srv || srv->stopping || srv->s == INVALID_SOCKET) return 0;
	if (srv->sendPending >= srv->cfg.maxSendPending) {
		udp_srv_report_(srv, NET_EV_UDP_SRV_ERROR, UI_NET_E_LIMIT,
			"send pending full", &srv->dropAt);
		return 0;
	}
	if (len > srv->cfg.maxDatagram) return 0;
	op = (NetOp *)calloc(1, sizeof(NetOp));
	if (!op) return 0;
	op->buf = (char *)malloc((size_t)(len > 0 ? len : 1));
	if (!op->buf) { free(op); return 0; }
	if (len > 0) memcpy(op->buf, data, (size_t)len);
	op->kind = NET_OP_UDP_SRV_SEND;
	op->usrv = srv;
	ws.buf = op->buf;
	ws.len = (ULONG)(len > 0 ? len : 0);
	if (to && alen > 0 && alen <= (int)sizeof(op->addr)) {
		memcpy(&op->addr, to, (size_t)alen);
		op->addrLen = alen;
	} else if (alen <= 0) {
		free(op->buf);
		free(op);
		return 0;
	}
	udp_srv_addref_(srv);
	srv->sendPending++;
	r = WSASendTo(srv->s, &ws, 1, &sent, flags, (struct sockaddr *)&op->addr,
		op->addrLen, &op->ov, NULL);
	if (r == SOCKET_ERROR && WSAGetLastError() != WSA_IO_PENDING) {
		int we = WSAGetLastError();
		srv->sendPending--;
		udp_srv_release_(srv);
		free(op->buf);
		free(op);
		Log_Write("[udp-srv] sendto failed wsa=%d", we);
		return 0;
	}
	return 1;
}

static void udp_srv_close_socket_(NetUdpSrv *srv)
{
	if (!srv || srv->s == INVALID_SOCKET) return;
	CancelIoEx((HANDLE)srv->s, NULL);
	closesocket(srv->s);
	srv->s = INVALID_SOCKET;
}

static void udp_srv_stop_(NetUdpSrv *srv, HANDLE done)
{
	NetUdpPeer *p;

	if (!srv) {
		if (done) SetEvent(done);
		return;
	}
	if (srv->stopping) {
		if (done && !srv->stopDone) srv->stopDone = done;
		udp_srv_maybe_stopped_(srv);
		return;
	}
	if (done) srv->stopDone = done;
	srv->stopping = 1;
	srv->state = NET_SRV_ST_STOPPING;
	udp_srv_close_socket_(srv);
	p = srv->peers;
	while (p) {
		NetUdpPeer *next = p->next;
		udp_peer_close_(srv, p, 3);
		p = next;
	}
	udp_srv_maybe_stopped_(srv);
}

static void udp_srv_fail_(NetUdpSrv *srv, int err, const char *msg)
{
	NetIo *io;
	uint64_t id;

	if (!srv) return;
	io = srv->io;
	id = srv->id;
	udp_srv_emit_(io, NET_EV_UDP_SRV_ERROR, id, 0, err, msg);
	if (!srv->stopping) udp_srv_stop_(srv, srv->stopDone);
	else udp_srv_maybe_stopped_(srv);
}

static int udp_join_multicast_(NetUdpSrv *srv, const SOCKADDR_STORAGE *group)
{
	if (group->ss_family == AF_INET) {
		struct ip_mreq mr;
		int ttl;
		memset(&mr, 0, sizeof(mr));
		mr.imr_multiaddr = ((const struct sockaddr_in *)group)->sin_addr;
		mr.imr_interface.s_addr = htonl(INADDR_ANY);
		if (setsockopt(srv->s, IPPROTO_IP, IP_ADD_MEMBERSHIP, (const char *)&mr,
			(int)sizeof(mr)) != 0) return 0;
		ttl = srv->cfg.multicastTtl;
		if (ttl > 0) setsockopt(srv->s, IPPROTO_IP, IP_MULTICAST_TTL,
			(const char *)&ttl, sizeof(ttl));
		return 1;
	}
	if (group->ss_family == AF_INET6) {
		struct ipv6_mreq mr;
		int ttl;
		memset(&mr, 0, sizeof(mr));
		mr.ipv6mr_multiaddr = ((const struct sockaddr_in6 *)group)->sin6_addr;
		mr.ipv6mr_interface = 0;
		if (setsockopt(srv->s, IPPROTO_IPV6, IPV6_JOIN_GROUP, (const char *)&mr,
			(int)sizeof(mr)) != 0) return 0;
		ttl = srv->cfg.multicastTtl;
		if (ttl > 0) setsockopt(srv->s, IPPROTO_IPV6, IPV6_MULTICAST_HOPS,
			(const char *)&ttl, sizeof(ttl));
		return 1;
	}
	return 0;
}

static void udp_srv_start_(NetIo *io, NetUdpSrvStart *st)
{
	NetUdpSrv *srv;
	UiUdpServerConfig *cfg;
	SOCKADDR_STORAGE bindAddr;
	SOCKADDR_STORAGE group;
	int alen, haveGroup = 0, reuse = 0, bcast = 0, ttl = 0, i;
	const char *msg = "";
	int err = UI_NET_E_INTERNAL;

	if (!io || !st) return;
	srv = (NetUdpSrv *)calloc(1, sizeof(NetUdpSrv));
	if (!srv) {
		NetEv *ev = net_ev_new(io->owner, NET_EV_UDP_SRV_ERROR, st->id);
		udp_cfg_free_(&st->cfg);
		if (ev) { ev->srvId = st->id; ev->code = UI_NET_E_OOM; net_post(io, ev); }
		return;
	}
	srv->io = io;
	srv->id = st->id;
	srv->cfg = st->cfg;
	srv->s = INVALID_SOCKET;
	srv->refs = 1;
	srv->state = NET_SRV_ST_STARTING;
	cfg = &srv->cfg;
	srv->next = io->udpServers;
	io->udpServers = srv;
	if (!udp_allow_parse_(srv)) {
		err = UI_NET_E_PARAM; msg = "allowPeers entries must be IP literals";
		goto fail;
	}

	memset(&bindAddr, 0, sizeof(bindAddr));
	if (cfg->bindHost && cfg->bindHost[0]) {
		if (!udp_lit_(cfg->bindHost, &bindAddr, 1)) {
			err = UI_NET_E_PARAM; msg = "bindHost must be an IP literal";
			goto fail;
		}
	} else {
		bindAddr.ss_family = AF_INET;
	}
	if (!cfg->multicast || !cfg->multicast[0]) {
		memset(&group, 0, sizeof(group));
	} else if (!udp_group_lit_(cfg->multicast, &group)) {
		err = UI_NET_E_PARAM; msg = "multicast must be an IP literal";
		goto fail;
	} else {
		haveGroup = 1;
		if (group.ss_family != bindAddr.ss_family) {
			/* 组播地址决定协议族 (bindHost 未显式指定时) */
			if (cfg->bindHost && cfg->bindHost[0]) {
				err = UI_NET_E_PARAM; msg = "multicast family mismatch";
				goto fail;
			}
			memset(&bindAddr, 0, sizeof(bindAddr));
			bindAddr.ss_family = group.ss_family;
		}
	}
	alen = udp_alen_((const SOCKADDR *)&bindAddr);
	if (alen <= 0) { err = UI_NET_E_PARAM; msg = "unsupported family"; goto fail; }
	udp_sa_port_(&bindAddr, cfg->port);

	srv->s = WSASocketW(bindAddr.ss_family, SOCK_DGRAM, IPPROTO_UDP, NULL, 0,
		WSA_FLAG_OVERLAPPED);
	if (srv->s == INVALID_SOCKET) {
		err = UI_NET_E_LISTEN; msg = "socket failed"; goto fail;
	}
	{
		BOOL noReset = FALSE;
		DWORD ret = 0;
		WSAIoctl(srv->s, SIO_UDP_CONNRESET, &noReset, sizeof(noReset), NULL, 0,
			&ret, NULL, NULL);
	}
	if (cfg->reuseAddr) {
		reuse = 1;
		setsockopt(srv->s, SOL_SOCKET, SO_REUSEADDR, (const char *)&reuse,
			sizeof(reuse));
	}
	if (cfg->broadcast && bindAddr.ss_family == AF_INET) {
		bcast = 1;
		setsockopt(srv->s, SOL_SOCKET, SO_BROADCAST, (const char *)&bcast,
			sizeof(bcast));
	}
	ttl = cfg->multicastTtl;
	if (ttl > 0 && !haveGroup) {
		if (bindAddr.ss_family == AF_INET)
			setsockopt(srv->s, IPPROTO_IP, IP_MULTICAST_TTL,
				(const char *)&ttl, sizeof(ttl));
		else
			setsockopt(srv->s, IPPROTO_IPV6, IPV6_MULTICAST_HOPS,
				(const char *)&ttl, sizeof(ttl));
	}
	if (bind(srv->s, (struct sockaddr *)&bindAddr, alen) != 0) {
		err = UI_NET_E_LISTEN; msg = "bind failed"; goto fail;
	}
	{
		SOCKADDR_STORAGE ln;
		int llen = (int)sizeof(ln);
		memset(&ln, 0, sizeof(ln));
		if (getsockname(srv->s, (struct sockaddr *)&ln, &llen) == 0) {
			if (ln.ss_family == AF_INET)
				srv->port = ntohs(((struct sockaddr_in *)&ln)->sin_port);
			else if (ln.ss_family == AF_INET6)
				srv->port = ntohs(((struct sockaddr_in6 *)&ln)->sin6_port);
		}
	}
	if (haveGroup && !udp_join_multicast_(srv, &group)) {
		err = UI_NET_E_LISTEN; msg = "multicast join failed"; goto fail;
	}
	if (CreateIoCompletionPort((HANDLE)srv->s, io->iocp, 0, 0) == NULL) {
		err = UI_NET_E_INTERNAL; msg = "iocp attach failed"; goto fail;
	}
	srv->family = bindAddr.ss_family;
	srv->state = NET_SRV_ST_LISTENING;
	for (i = 0; i < cfg->recvPending; i++) {
		if (!udp_srv_recv_(srv)) break;
	}
	if (srv->recvPending <= 0) {
		err = UI_NET_E_INTERNAL; msg = "no recv slot"; goto fail;
	}
	udp_srv_emit_(io, NET_EV_UDP_SRV_LISTENING, srv->id, 0, srv->port, "");
	return;

fail:
	(void)msg;
	udp_srv_emit_(io, NET_EV_UDP_SRV_ERROR, srv->id, 0, err, msg);
	udp_srv_close_socket_(srv);
	udp_srv_unlink_free_(srv);
}

/* ── 命令 / 完成派发 ─────────────────────────────────────────────────── */

void net_udp_cmd_free(NetCmd *c)
{
	if (!c) return;
	if (c->type == NET_CMD_UDP_OPEN) {
		NetUdpOpen *o = (NetUdpOpen *)c->p;
		if (o) {
			if (o->host) free(o->host);
			if (o->localIp) free(o->localIp);
			free(o);
		}
	} else if (c->type == NET_CMD_UDP_SRV_START) {
		NetUdpSrvStart *s = (NetUdpSrvStart *)c->p;
		if (s) {
			udp_cfg_free_(&s->cfg);
			free(s);
		}
	} else if (c->type == NET_CMD_UDP_SRV_STOP) {
		NetUdpSrvStop *s = (NetUdpSrvStop *)c->p;
		if (s) {
			if (s->done) SetEvent(s->done);
			free(s);
		}
	} else if (c->p) {
		free(c->p);
	}
	c->p = NULL;
}

static void udp_on_open_cmd_(NetIo *io, uint64_t id, NetUdpOpen *o)
{
	NetConn *conn;
	NetUdp *u;

	conn = net_conn_new(io, NET_K_UDP, id);
	if (!conn) {
		udp_emit_(io, NET_EV_UDP_ERROR, id, UI_NET_E_OOM, "out of memory");
		return;
	}
	u = (NetUdp *)calloc(1, sizeof(NetUdp));
	if (!u) {
		net_conn_close(conn);
		udp_emit_(io, NET_EV_UDP_ERROR, id, UI_NET_E_OOM, "out of memory");
		return;
	}
	conn->udp = u;
	u->id = id;
	u->maxDatagram = o->opt.maxDatagram > 0 ? o->opt.maxDatagram : UDP_DGRAM_DEF;
	if (u->maxDatagram > UDP_DGRAM_MAX) u->maxDatagram = UDP_DGRAM_MAX;
	u->recvTimeoutMs = o->opt.recvTimeoutMs > 0 ? o->opt.recvTimeoutMs : 0;
	u->maxSendPending = o->opt.maxSendPending > 0 ? o->opt.maxSendPending
		: UDP_SEND_PENDING;
	if (u->maxSendPending > UDP_SEND_PENDING_MAX)
		u->maxSendPending = UDP_SEND_PENDING_MAX;
	Net_StrCopy(conn->host, (int)sizeof(conn->host), o->host ? o->host : "");
	conn->port = o->port;
	if (o->localIp && o->localIp[0] && udp_lit_(o->localIp, &u->local, 0))
		u->localSet = 1;
	else if (o->localIp && o->localIp[0])
		Log_Write("[udp] localIp ignored: %s", o->localIp);
	if (!conn->host[0] || conn->port < 1 || conn->port > 65535) {
		net_conn_close(conn);
		udp_emit_(io, NET_EV_UDP_ERROR, id, UI_NET_E_PARAM, "bad host or port");
		return;
	}
	net_conn_start(conn);
}

static void udp_on_send_cmd_(NetIo *io, uint64_t id, NetUdpSend *d)
{
	NetConn *conn = net_conn_by_id(io, id, NET_K_UDP);
	NetUdp *u;
	NetOp *op;
	WSABUF ws;
	DWORD flags = 0, sent = 0;
	int len;

	if (!conn || !conn->udp) return;
	u = conn->udp;
	len = d ? d->len : 0;
	if (!u->ready || conn->s == INVALID_SOCKET) {
		udp_emit_(io, NET_EV_UDP_ERROR, conn->id, UI_NET_E_CLOSED, "not ready");
		return;
	}
	if (u->pendingSend >= u->maxSendPending) {
		ULONGLONG now = Net_NowMs();
		/* 在途满: 丢这一包, 限流上报, 不无界排队 */
		if (!u->dropAt || now - u->dropAt >= UDP_REPORT_MS) {
			u->dropAt = now;
			udp_emit_(io, NET_EV_UDP_ERROR, conn->id, UI_NET_E_LIMIT,
				"send pending full");
		}
		return;
	}
	if (len > u->maxDatagram) return;

	op = (NetOp *)calloc(1, sizeof(NetOp));
	if (!op) return;
	op->buf = (char *)malloc((size_t)(len > 0 ? len : 1));
	if (!op->buf) { free(op); return; }
	if (len > 0) memcpy(op->buf, d->data, (size_t)len);
	op->kind = NET_OP_UDP_SEND;
	op->conn = conn;
	ws.buf = op->buf;
	ws.len = (ULONG)(len > 0 ? len : 0);
	u->pendingSend++;
	net_conn_addref(conn);
	if (WSASend(conn->s, &ws, 1, &sent, flags, &op->ov, NULL) == SOCKET_ERROR &&
	    WSAGetLastError() != WSA_IO_PENDING) {
		u->pendingSend--;
		free(op->buf);
		free(op);
		net_conn_release(conn);
		Log_Write("[udp] send failed wsa=%d", WSAGetLastError());
	}
}

static void udp_on_srv_send_(NetIo *io, NetUdpSrvSend *s)
{
	NetUdpSrv *srv = udp_srv_by_id_(io, s->srvId);
	if (!srv || srv->stopping) return;
	if (s->peerId) {
		NetUdpPeer *p = udp_peer_by_id_(srv, s->peerId);
		if (p) udp_srv_send_(srv, (const SOCKADDR *)&p->addr, p->alen, s->data, s->len);
		return;
	}
	{
		SOCKADDR_STORAGE to;
		if (udp_parse_peer_(s->peer, &to))
			udp_srv_send_(srv, (const SOCKADDR *)&to,
				udp_alen_((const SOCKADDR *)&to), s->data, s->len);
		else
			udp_srv_emit_(io, NET_EV_UDP_SRV_ERROR, srv->id, 0, UI_NET_E_PARAM,
				"bad peer address");
	}
}

void net_udp_on_cmd(NetIo *io, NetCmd *c)
{
	switch (c->type) {
	case NET_CMD_UDP_OPEN:
		udp_on_open_cmd_(io, c->id, (NetUdpOpen *)c->p);
		break;
	case NET_CMD_UDP_SEND:
		udp_on_send_cmd_(io, c->id, (NetUdpSend *)c->p);
		break;
	case NET_CMD_UDP_CLOSE: {
		NetConn *conn = net_conn_by_id(io, c->id, NET_K_UDP);
		if (conn) net_conn_close(conn);
		break;
	}
	case NET_CMD_UDP_SRV_START: {
		NetUdpSrvStart *st = (NetUdpSrvStart *)c->p;
		c->p = NULL;
		if (st) {
			udp_srv_start_(io, st);
			free(st);
		}
		break;
	}
	case NET_CMD_UDP_SRV_STOP: {
		NetUdpSrvStop *st = (NetUdpSrvStop *)c->p;
		NetUdpSrv *srv;
		c->p = NULL;
		if (!st) break;
		srv = udp_srv_by_id_(io, st->id);
		if (srv) udp_srv_stop_(srv, st->done);
		else if (st->done) SetEvent(st->done);
		free(st);
		break;
	}
	case NET_CMD_UDP_SRV_SEND:
	case NET_CMD_UDP_SRV_SENDTO:
		udp_on_srv_send_(io, (NetUdpSrvSend *)c->p);
		break;
	case NET_CMD_UDP_SRV_BROADCAST: {
		NetUdpSrvSend *s = (NetUdpSrvSend *)c->p;
		NetUdpSrv *srv = udp_srv_by_id_(io, s ? s->srvId : 0);
		if (srv && !srv->stopping) {
			NetUdpPeer *p = srv->peers;
			while (p) {
				NetUdpPeer *next = p->next;
				if (!p->dead) udp_srv_send_(srv, (const SOCKADDR *)&p->addr,
					p->alen, s->data, s->len);
				p = next;
			}
		}
		break;
	}
	case NET_CMD_UDP_SRV_DROP: {
		NetUdpSrvSend *s = (NetUdpSrvSend *)c->p;
		NetUdpSrv *srv = udp_srv_by_id_(io, s ? s->srvId : 0);
		if (srv) {
			NetUdpPeer *p = udp_peer_by_id_(srv, s->peerId);
			if (p) udp_peer_close_(srv, p, 2);
		}
		break;
	}
	default:
		break;
	}
}

/* 完成码是否表示"数据报被缓冲区截断" (IOCP 侧可能是 NTSTATUS 也可能是 WSA 码) */
static int udp_err_truncated_(DWORD err)
{
	if (err == (DWORD)WSAEMSGSIZE) return 1;
	if (err == (DWORD)ERROR_MORE_DATA) return 1;
	/* STATUS_BUFFER_OVERFLOW / STATUS_BUFFER_TOO_SMALL (IOCP 透传 NTSTATUS) */
	if (err == 0x80000005UL || err == 0xC0000023UL) return 1;
	return 0;
}

static void udp_on_recv_(NetIo *io, NetOp *op, DWORD bytes, DWORD err)
{
	NetConn *conn = op->conn;
	NetUdp *u;

	if (!conn) { free(op->buf); free(op); return; }
	u = conn->udp;
	conn->rxPending = 0;
	if (!conn->dead && u) {
		if (err == 0) {
			u->timedOut = 0;
			udp_emit_dgram_(io, conn->id, op->buf, (int)bytes);
		} else if (bytes > 0 || udp_err_truncated_(err)) {
			/* STATUS_BUFFER_OVERFLOW: 宁可丢整包也不交半包 */
			udp_emit_(io, NET_EV_UDP_ERROR, conn->id, UI_NET_E_LIMIT,
				"datagram truncated");
		} else {
			free(op->buf);
			free(op);
			net_conn_fail(conn, UI_NET_E_CLOSED);
			net_conn_release(conn);
			return;
		}
		if (!conn->dead && u->recvTimeoutMs > 0)
			net_timer_arm(conn, NET_T_UDP_TIMEOUT, u->recvTimeoutMs);
		if (!conn->dead) udp_recv_(conn);
	}
	free(op->buf);
	free(op);
	net_conn_release(conn);
}

static void udp_srv_on_recv_(NetIo *io, NetOp *op, DWORD bytes, DWORD err)
{
	NetUdpSrv *srv = op->usrv;

	if (!srv) { free(op->buf); free(op); return; }
	if (srv->recvPending > 0) srv->recvPending--;
	if (!srv->stopping && !io->stopping) {
		if (err == 0) {
			udp_srv_on_data_(srv, (const SOCKADDR *)&op->addr, op->addrLen,
				op->buf, (int)bytes);
		} else if (bytes > 0 || udp_err_truncated_(err)) {
			udp_srv_report_(srv, NET_EV_UDP_SRV_ERROR, UI_NET_E_LIMIT,
				"datagram truncated", &srv->truncAt);
		} else {
			udp_srv_report_(srv, NET_EV_UDP_SRV_ERROR, UI_NET_E_CLOSED,
				"recv failed", &srv->errAt);
		}
		if (!udp_srv_recv_(srv) && !srv->recvPending) {
			udp_srv_fail_(srv, UI_NET_E_INTERNAL, "recv slots lost");
		}
	}
	free(op->buf);
	free(op);
	udp_srv_release_(srv);
	udp_srv_maybe_stopped_(srv);
}

static void udp_srv_on_send_(NetIo *io, NetOp *op, DWORD bytes, DWORD err)
{
	NetUdpSrv *srv = op->usrv;
	(void)io;
	if (srv) {
		if (srv->sendPending > 0) srv->sendPending--;
		if (err != 0)
			udp_srv_report_(srv, NET_EV_UDP_SRV_ERROR, UI_NET_E_CLOSED,
				"send failed", &srv->errAt);
	}
	free(op->buf);
	free(op);
	if (srv) {
		udp_srv_release_(srv);
		udp_srv_maybe_stopped_(srv);
	}
}

void net_udp_on_completion(NetIo *io, NetOp *op, DWORD bytes, DWORD err)
{
	switch (op->kind) {
	case NET_OP_UDP_RECV:
		udp_on_recv_(io, op, bytes, err);
		break;
	case NET_OP_UDP_SEND: {
		NetConn *conn = op->conn;
		if (conn && conn->udp && conn->udp->pendingSend > 0)
			conn->udp->pendingSend--;
		if (err == 0) io->bytesOut += bytes;
		else Log_Write("[udp] send completion err=0x%x", (unsigned)err);
		free(op->buf);
		free(op);
		if (conn) net_conn_release(conn);
		break;
	}
	case NET_OP_UDP_SRV_RECV:
		udp_srv_on_recv_(io, op, bytes, err);
		break;
	case NET_OP_UDP_SRV_SEND:
		udp_srv_on_send_(io, op, bytes, err);
		break;
	default:
		if (op->buf) free(op->buf);
		free(op);
		break;
	}
}

void net_udp_cleanup_op(NetOp *op)
{
	if (!op) return;
	if (op->buf) free(op->buf);
	op->buf = NULL;
}

/* 实例销毁: 只停收发, 不投事件 (GUI 句柄由 UiNet_Destroy 自行释放), 结构留给 free_all */
void net_udp_cancel_all(NetIo *io)
{
	NetUdpSrv *srv;
	if (!io) return;
	for (srv = io->udpServers; srv; srv = srv->next) {
		NetUdpPeer *p;
		if (srv->stopping) continue;
		srv->stopping = 1;
		srv->state = NET_SRV_ST_STOPPING;
		udp_srv_close_socket_(srv);
		for (p = srv->peers; p; p = p->next) {
			p->dead = 1;
			udp_peer_timer_cancel_(p);
		}
	}
}

void net_udp_free_all(NetIo *io)
{
	NetUdpSrv *srv;

	if (!io) return;
	srv = io->udpServers;
	io->udpServers = NULL;
	while (srv) {
		NetUdpPeer *p = srv->peers;
		NetUdpSrv *next = srv->next;
		srv->peers = NULL;
		while (p) {
			NetUdpPeer *pn = p->next;
			udp_peer_timer_cancel_(p);
			p->refs = 0;
			p->srv = NULL;
			free(p);
			p = pn;
		}
		if (srv->s != INVALID_SOCKET) closesocket(srv->s);
		udp_allow_free_(srv);
		udp_cfg_free_(&srv->cfg);
		free(srv);
		srv = next;
	}
}

/* ── GUI 事件派发 ────────────────────────────────────────────────────── */

static UiUdpH *udp_h_find_(UiNet *net, uint64_t id)
{
	UiUdpH *h;
	for (h = net->udpList; h; h = h->next)
		if (h->id == id) return h;
	return NULL;
}

static void udp_h_unlink_(UiNet *net, UiUdpH *h)
{
	UiUdpH **pp;
	for (pp = &net->udpList; *pp; pp = &(*pp)->next) {
		if (*pp == h) { *pp = h->next; return; }
	}
}

static UiUdpSrvH *udp_srv_find_(UiNet *net, uint64_t id)
{
	UiUdpSrvH *s;
	for (s = net->udpSrvList; s; s = s->next)
		if (s->id == id) return s;
	return NULL;
}

static void udp_srv_unlink_(UiNet *net, UiUdpSrvH *srv)
{
	UiUdpSrvH **pp;
	for (pp = &net->udpSrvList; *pp; pp = &(*pp)->next) {
		if (*pp == srv) { *pp = srv->next; return; }
	}
}

static UiUdpPeerH *udp_peer_find_h_(UiUdpSrvH *srv, uint64_t id)
{
	UiUdpPeerH *p;
	if (!srv) return NULL;
	for (p = srv->peers; p; p = p->next)
		if (p->id == id) return p;
	return NULL;
}

static void udp_peer_unlink_(UiUdpSrvH *srv, UiUdpPeerH *p)
{
	UiUdpPeerH **pp;
	for (pp = &srv->peers; *pp; pp = &(*pp)->next) {
		if (*pp == p) { *pp = p->next; return; }
	}
}

static void udp_peer_handles_free_(UiUdpSrvH *srv)
{
	UiUdpPeerH *p = srv ? srv->peers : NULL;
	if (srv) srv->peers = NULL;
	while (p) {
		UiUdpPeerH *n = p->next;
		free(p);
		p = n;
	}
}

static int udp_post_drop_(UiNet *net, uint64_t srvId, uint64_t peerId)
{
	NetCmd *cmd = (NetCmd *)calloc(1, sizeof(NetCmd));
	NetUdpSrvSend *s = (NetUdpSrvSend *)calloc(1, sizeof(NetUdpSrvSend));
	if (!cmd || !s) {
		if (cmd) free(cmd);
		if (s) free(s);
		return 0;
	}
	s->srvId = srvId;
	s->peerId = peerId;
	cmd->type = NET_CMD_UDP_SRV_DROP;
	cmd->p = s;
	net_cmd_post(net, cmd);
	return 1;
}

int net_udp_gui_dispatch(UiNet *net, NetEv *ev)
{
	switch (ev->type) {
	case NET_EV_UDP_READY: {
		UiUdpH *h = udp_h_find_(net, ev->id);
		if (!h) return 1;
		h->ready = 1;
		h->port = ev->code;
		if (!h->closed && h->cb.ready) h->cb.ready(h->user, ev->code);
		return 1;
	}
	case NET_EV_UDP_MSG: {
		UiUdpH *h = udp_h_find_(net, ev->id);
		NetDgram *m = (NetDgram *)ev->p;
		ev->p = NULL;
		if (h && m && !h->closed) {
			h->rx++;
			if (h->cb.message) h->cb.message(h->user, m->data, m->len);
		}
		if (m) free(m);
		return 1;
	}
	case NET_EV_UDP_ERROR: {
		UiUdpH *h = udp_h_find_(net, ev->id);
		int fatal = 0, muted;
		if (!h) return 1;
		switch (ev->code) {
		case UI_NET_E_DNS:
		case UI_NET_E_CONNECT:
		case UI_NET_E_CLOSED:
		case UI_NET_E_OOM:
		case UI_NET_E_PARAM:
			fatal = 1;
			break;
		case UI_NET_E_TIMEOUT:
			fatal = !h->ready;   /* 连接超时致命; 收包超时只是提示 */
			break;
		default:
			break;
		}
		muted = h->closed;
		if (fatal) {             /* 会话已结束: State→2, Send→0 */
			h->closed = 1;
			h->ready = 0;
		}
		/* 回调里可能 Close 句柄, 之后不得再访问 h */
		if (!muted && h->cb.error) h->cb.error(h->user, ev->code, ev->reason);
		return 1;
	}
	case NET_EV_UDP_SRV_LISTENING: {
		UiUdpSrvH *s = udp_srv_find_(net, ev->srvId);
		if (s) {
			s->port = ev->code;
			s->state = UI_UDP_LISTENING;
			if (!s->closed && s->cb.listening) s->cb.listening(s->user, s->port);
			if (s->ready) SetEvent(s->ready);
		}
		return 1;
	}
	case NET_EV_UDP_SRV_ERROR: {
		UiUdpSrvH *s = udp_srv_find_(net, ev->srvId);
		if (s) {
			/* 只有致命错误 (启动失败/内部错误) 才终结状态; 截断、背压、
			   单次收包失败都只是提示, 服务端仍在运行 */
			int fatal = ev->code == UI_NET_E_INTERNAL ||
				ev->code == UI_NET_E_OOM || ev->code == UI_NET_E_PARAM ||
				s->state == UI_UDP_STARTING;
			if (fatal && s->state != UI_UDP_STOPPED && s->state != UI_UDP_STOPPING)
				s->state = UI_UDP_ERROR;
			s->error = ev->code;
			if (!s->closed && s->cb.error)
				s->cb.error(s->user, ev->code, ev->reason);
			if (s->ready) SetEvent(s->ready);
		}
		return 1;
	}
	case NET_EV_UDP_SRV_PEER_OPEN: {
		UiUdpSrvH *s = udp_srv_find_(net, ev->srvId);
		UiUdpPeerH *p = NULL;
		if (!s || s->closed) return 1;
		p = (UiUdpPeerH *)calloc(1, sizeof(UiUdpPeerH));
		if (p) {
			p->id = ev->connId;
			p->srv = s;
			p->lastSeen = (uint64_t)Net_NowMs();
			Net_StrCopy(p->peer, (int)sizeof(p->peer), ev->reason);
			p->next = s->peers;
			s->peers = p;
			if (s->cb.peer_open) s->cb.peer_open(s->user, p, p->peer);
		} else {
			udp_post_drop_(net, ev->srvId, ev->connId);
		}
		return 1;
	}
	case NET_EV_UDP_SRV_MSG: {
		UiUdpSrvH *s = udp_srv_find_(net, ev->srvId);
		UiUdpPeerH *p = udp_peer_find_h_(s, ev->connId);
		NetDgram *m = (NetDgram *)ev->p;
		ev->p = NULL;
		if (p && m) {
			p->rx++;
			p->lastSeen = (uint64_t)Net_NowMs();
			if (!p->closed && s && !s->closed && s->cb.message)
				s->cb.message(s->user, p, m->data, m->len);
		}
		if (m) free(m);
		return 1;
	}
	case NET_EV_UDP_SRV_PEER_CLOSE: {
		UiUdpSrvH *s = udp_srv_find_(net, ev->srvId);
		UiUdpPeerH *p = udp_peer_find_h_(s, ev->connId);
		if (p) {
			udp_peer_unlink_(s, p);
			p->closed = 1;
			if (!s->closed && s->cb.peer_close)
				s->cb.peer_close(s->user, p, ev->code);
			free(p);
		}
		return 1;
	}
	case NET_EV_UDP_SRV_STOPPED: {
		UiUdpSrvH *s = udp_srv_find_(net, ev->srvId);
		if (s) {
			s->state = UI_UDP_STOPPED;
			s->closed = 1;
		}
		if (ev->done) SetEvent(ev->done);
		return 1;
	}
	default:
		return 0;
	}
}

/* ── 公开 API: 客户端 ────────────────────────────────────────────────── */

void *UiUdp_Open(UiNet *net, const char *host, int port, const UiUdpOptions *opt,
	const UiUdpCallbacks *cb, void *user)
{
	UiUdpH *h;
	NetCmd *cmd;
	NetUdpOpen *o;
	UiUdpOptions d;
	uint64_t id;
	SOCKADDR_STORAGE probe;

	if (!net || !net->alive || !host || !host[0] || port < 1 || port > 65535)
		return NULL;
	memset(&d, 0, sizeof(d));
	if (opt) d = *opt;
	if (d.maxDatagram <= 0) d.maxDatagram = UDP_DGRAM_DEF;
	if (d.maxDatagram > UDP_DGRAM_MAX) d.maxDatagram = UDP_DGRAM_MAX;
	if (d.maxSendPending <= 0) d.maxSendPending = UDP_SEND_PENDING;
	if (d.maxSendPending > UDP_SEND_PENDING_MAX)
		d.maxSendPending = UDP_SEND_PENDING_MAX;
	if (d.recvTimeoutMs < 0) d.recvTimeoutMs = 0;
	if (d.localIp && d.localIp[0] && !udp_lit_(d.localIp, &probe, 0)) return NULL;
	udp_install_();

	h = (UiUdpH *)calloc(1, sizeof(UiUdpH));
	cmd = (NetCmd *)calloc(1, sizeof(NetCmd));
	o = (NetUdpOpen *)calloc(1, sizeof(NetUdpOpen));
	if (!h || !cmd || !o) {
		if (h) free(h);
		if (cmd) free(cmd);
		if (o) free(o);
		return NULL;
	}
	o->host = udp_dup_(host);
	o->localIp = (d.localIp && d.localIp[0]) ? udp_dup_(d.localIp) : NULL;
	if (!o->host || (d.localIp && d.localIp[0] && !o->localIp)) {
		if (o->host) free(o->host);
		free(o);
		free(h);
		free(cmd);
		return NULL;
	}
	o->port = port;
	o->opt = d;

	id = net->nextId++;
	if (net->nextId == 0) net->nextId = 1;
	h->id = id;
	h->net = net;
	if (cb) h->cb = *cb;
	h->user = user;
	h->maxDatagram = d.maxDatagram;
	h->next = net->udpList;
	net->udpList = h;

	cmd->type = NET_CMD_UDP_OPEN;
	cmd->id = id;
	cmd->p = o;
	net_cmd_post(net, cmd);
	return h;
}

int UiUdp_Send(void *handle, const void *data, int len)
{
	UiUdpH *h = (UiUdpH *)handle;
	NetCmd *cmd;
	NetUdpSend *d;

	if (!h || h->closed || !h->net || !h->net->alive) return 0;
	if (!h->ready) return 0;
	if (len < 0 || (len > 0 && !data)) return 0;
	if (len > h->maxDatagram) return 0;
	cmd = (NetCmd *)calloc(1, sizeof(NetCmd));
	d = (NetUdpSend *)calloc(1, sizeof(NetUdpSend) + (size_t)(len > 0 ? len : 0));
	if (!cmd || !d) {
		if (cmd) free(cmd);
		if (d) free(d);
		return 0;
	}
	d->len = len;
	if (len > 0) memcpy(d->data, data, (size_t)len);
	cmd->type = NET_CMD_UDP_SEND;
	cmd->id = h->id;
	cmd->p = d;
	net_cmd_post(h->net, cmd);
	h->tx++;
	return 1;
}

void UiUdp_Close(void *handle)
{
	UiUdpH *h = (UiUdpH *)handle;
	NetCmd *cmd;

	if (!h) return;
	if (!h->closed && h->net && h->net->alive) {
		cmd = (NetCmd *)calloc(1, sizeof(NetCmd));
		if (cmd) {
			cmd->type = NET_CMD_UDP_CLOSE;
			cmd->id = h->id;
			net_cmd_post(h->net, cmd);
		} else {
			/* 分配失败也必须告知 IO 别再往这个 id 投事件 */
			Log_Write("[udp] close cmd oom");
		}
	}
	h->closed = 1;
	if (h->net) udp_h_unlink_(h->net, h);
	free(h);
}

int UiUdp_Port(const void *handle)
{
	const UiUdpH *h = (const UiUdpH *)handle;
	return h ? h->port : 0;
}

int UiUdp_State(const void *handle)
{
	const UiUdpH *h = (const UiUdpH *)handle;
	if (!h) return 2;
	if (h->closed) return 2;
	return h->ready ? 1 : 0;
}

void UiUdp_Stats(const void *handle, uint64_t *rx, uint64_t *tx)
{
	const UiUdpH *h = (const UiUdpH *)handle;
	if (rx) *rx = h ? h->rx : 0;
	if (tx) *tx = h ? h->tx : 0;
}

/* ── 公开 API: 服务端 ────────────────────────────────────────────────── */

static void udp_srv_cfg_defaults_(UiUdpServerConfig *c)
{
	if (c->maxPeers <= 0) c->maxPeers = UDP_PEERS_MAX;
	if (c->maxPeers > 4096) c->maxPeers = 4096;
	if (c->peerIdleMs == 0) c->peerIdleMs = UDP_PEER_IDLE_MS;
	if (c->peerIdleMs < 0) c->peerIdleMs = 0;
	if (c->maxDatagram <= 0) c->maxDatagram = UDP_DGRAM_DEF;
	if (c->maxDatagram > UDP_DGRAM_MAX) c->maxDatagram = UDP_DGRAM_MAX;
	if (c->recvPending <= 0) c->recvPending = UDP_RECV_PENDING;
	if (c->recvPending > UDP_RECV_PEND_MAX) c->recvPending = UDP_RECV_PEND_MAX;
	if (c->maxSendPending <= 0) c->maxSendPending = UDP_SEND_PENDING;
	if (c->maxSendPending > UDP_SEND_PENDING_MAX)
		c->maxSendPending = UDP_SEND_PENDING_MAX;
}

static int udp_srv_cfg_copy_(UiUdpServerConfig *dst, const UiUdpServerConfig *src)
{
	memset(dst, 0, sizeof(*dst));
	if (src) *dst = *src;
	udp_srv_cfg_defaults_(dst);
	if (src && src->bindHost && src->bindHost[0]) {
		dst->bindHost = udp_dup_(src->bindHost);
		if (!dst->bindHost) goto oom;
	} else {
		dst->bindHost = NULL;
	}
	if (src && src->multicast && src->multicast[0]) {
		dst->multicast = udp_dup_(src->multicast);
		if (!dst->multicast) goto oom;
	} else {
		dst->multicast = NULL;
	}
	if (src && src->allowPeers && src->allowPeers[0]) {
		dst->allowPeers = udp_dup_(src->allowPeers);
		if (!dst->allowPeers) goto oom;
	} else {
		dst->allowPeers = NULL;
	}
	return 1;
oom:
	udp_cfg_free_(dst);
	return 0;
}

UiUdpServer *UiUdpServer_Create(UiNet *net, const UiUdpServerConfig *cfg,
	const UiUdpServerCallbacks *cb, void *user)
{
	UiUdpSrvH *h;
	NetCmd *cmd;
	NetUdpSrvStart *st;
	uint64_t id;
	SOCKADDR_STORAGE probe;

	if (!net || !net->alive) return NULL;
	if (cfg) {
		if (cfg->port < 0 || cfg->port > 65535) return NULL;
		if (cfg->bindHost && cfg->bindHost[0] && !udp_lit_(cfg->bindHost, &probe, 1))
			return NULL;
		if (cfg->multicast && cfg->multicast[0] &&
		    !udp_group_lit_(cfg->multicast, &probe))
			return NULL;
	}
	udp_install_();
	h = (UiUdpSrvH *)calloc(1, sizeof(UiUdpSrvH));
	cmd = (NetCmd *)calloc(1, sizeof(NetCmd));
	st = (NetUdpSrvStart *)calloc(1, sizeof(NetUdpSrvStart));
	if (!h || !cmd || !st) {
		if (h) free(h);
		if (cmd) free(cmd);
		if (st) free(st);
		return NULL;
	}
	if (!udp_srv_cfg_copy_(&st->cfg, cfg)) {
		free(h);
		free(cmd);
		free(st);
		return NULL;
	}

	id = net->nextId++;
	if (net->nextId == 0) net->nextId = 1;
	h->id = id;
	h->net = net;
	if (cb) h->cb = *cb;
	h->user = user;
	h->state = UI_UDP_STARTING;
	h->maxDatagram = st->cfg.maxDatagram;
	h->maxSendPending = st->cfg.maxSendPending;
	h->ready = CreateEventW(NULL, FALSE, FALSE, NULL);
	h->next = net->udpSrvList;
	net->udpSrvList = h;

	st->id = id;
	cmd->type = NET_CMD_UDP_SRV_START;
	cmd->p = st;
	net_cmd_post(net, cmd);

	if (h->ready) {
		int signaled = net_wait_alertable(h->ready, INFINITE);
		CloseHandle(h->ready);
		h->ready = NULL;
		if (!signaled && h->state == UI_UDP_STARTING) h->state = UI_UDP_ERROR;
	}
	if (h->state == UI_UDP_ERROR) {
		udp_srv_unlink_(net, h);
		udp_peer_handles_free_(h);
		free(h);
		return NULL;
	}
	return h;
}

void UiUdpServer_Destroy(UiUdpServer *srv)
{
	UiUdpSrvH *h = (UiUdpSrvH *)srv;
	HANDLE done = NULL;

	if (!h) return;
	if (!h->closed && h->net && h->net->alive) {
		NetCmd *cmd = (NetCmd *)calloc(1, sizeof(NetCmd));
		NetUdpSrvStop *st = (NetUdpSrvStop *)calloc(1, sizeof(NetUdpSrvStop));
		done = CreateEventW(NULL, FALSE, FALSE, NULL);
		if (cmd && st && done) {
			st->id = h->id;
			st->done = done;
			cmd->type = NET_CMD_UDP_SRV_STOP;
			cmd->p = st;
			net_cmd_post(h->net, cmd);
			if (!net_wait_alertable(done, 20000)) Log_Write("[udp] stop wait timeout");
		} else {
			if (cmd) free(cmd);
			if (st) free(st);
		}
	}
	if (done) CloseHandle(done);
	if (h->net) udp_srv_unlink_(h->net, h);
	udp_peer_handles_free_(h);
	if (h->ready) CloseHandle(h->ready);
	free(h);
}

int UiUdpServer_Port(const UiUdpServer *srv)
{
	const UiUdpSrvH *h = (const UiUdpSrvH *)srv;
	return h ? h->port : 0;
}

int UiUdpServer_State(const UiUdpServer *srv)
{
	const UiUdpSrvH *h = (const UiUdpSrvH *)srv;
	return h ? h->state : UI_UDP_STOPPED;
}

int UiUdpServer_PeerCount(const UiUdpServer *srv)
{
	const UiUdpSrvH *h = (const UiUdpSrvH *)srv;
	const UiUdpPeerH *p;
	int n = 0;
	if (!h) return 0;
	for (p = h->peers; p; p = p->next) n++;
	return n;
}

static int udp_srv_send_post_(UiUdpSrvH *h, UiUdpPeerH *p, const char *peer,
	const void *data, int len, int broadcast)
{
	NetCmd *cmd;
	NetUdpSrvSend *m;

	if (!h || h->closed || !h->net || !h->net->alive) return 0;
	if (h->state != UI_UDP_LISTENING) return 0;
	if (len < 0 || (len > 0 && !data)) return 0;
	if (len > h->maxDatagram) return 0;
	if (!broadcast) {
		if (p && p->closed) return 0;
		if (!p && (!peer || !peer[0])) return 0;
		if (!p) {
			SOCKADDR_STORAGE probe;
			if (!udp_parse_peer_(peer, &probe)) return 0;   /* 同步拒绝非法对端 */
		}
	}
	cmd = (NetCmd *)calloc(1, sizeof(NetCmd));
	m = (NetUdpSrvSend *)calloc(1, sizeof(NetUdpSrvSend) +
		(size_t)(len > 0 ? len : 0));
	if (!cmd || !m) {
		if (cmd) free(cmd);
		if (m) free(m);
		return 0;
	}
	m->srvId = h->id;
	m->peerId = p ? p->id : 0;
	m->len = len;
	if (peer) Net_StrCopy(m->peer, (int)sizeof(m->peer), peer);
	if (len > 0) memcpy(m->data, data, (size_t)len);
	cmd->type = broadcast ? NET_CMD_UDP_SRV_BROADCAST
		: (p ? NET_CMD_UDP_SRV_SEND : NET_CMD_UDP_SRV_SENDTO);
	if (!p && peer) Net_StrCopy(m->peer, (int)sizeof(m->peer), peer);
	cmd->p = m;
	net_cmd_post(h->net, cmd);
	if (p) p->tx++;
	return 1;
}

int UiUdpServer_Send(UiUdpServer *srv, UiUdpPeer *p, const void *data, int len)
{
	return udp_srv_send_post_((UiUdpSrvH *)srv, (UiUdpPeerH *)p, NULL, data, len, 0);
}

int UiUdpServer_SendTo(UiUdpServer *srv, const char *peer, const void *data, int len)
{
	return udp_srv_send_post_((UiUdpSrvH *)srv, NULL, peer, data, len, 0);
}

int UiUdpServer_Broadcast(UiUdpServer *srv, const void *data, int len)
{
	UiUdpSrvH *h = (UiUdpSrvH *)srv;
	if (!udp_srv_send_post_(h, NULL, NULL, data, len, 1)) return 0;
	return UiUdpServer_PeerCount(srv);
}

void UiUdpServer_Drop(UiUdpServer *srv, UiUdpPeer *p)
{
	UiUdpSrvH *h = (UiUdpSrvH *)srv;
	UiUdpPeerH *ph = (UiUdpPeerH *)p;

	if (!h || !ph || ph->closed) return;
	ph->closed = 1;
	udp_post_drop_(h->net, h->id, ph->id);
}

const char *UiUdpPeer_Addr(const UiUdpPeer *p)
{
	const UiUdpPeerH *h = (const UiUdpPeerH *)p;
	return h ? h->peer : "";
}

void UiUdpPeer_Stats(const UiUdpPeer *p, uint64_t *rx, uint64_t *tx,
	uint64_t *lastSeenMs)
{
	const UiUdpPeerH *h = (const UiUdpPeerH *)p;
	if (rx) *rx = h ? h->rx : 0;
	if (tx) *tx = h ? h->tx : 0;
	if (lastSeenMs) *lastSeenMs = h ? h->lastSeen : 0;
}
