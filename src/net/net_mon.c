/*
 * net_mon.c - raw socket 监听接入 UiNet IO 线程 IOCP
 *
 * 机制:
 *   1. IO 线程按命令打开: 枚举本机 Up 物理网卡 IPv4, 每地址建
 *      SOCK_RAW/IPPROTO_IP, bind + SIO_RCVALL, 挂到 io->iocp (key=0),
 *      投递 MON_INFLIGHT 个重叠 WSARecv;
 *   2. WSARecv 完成回到 IO 线程, 解析 IPv4/TCP, 端口匹配后把 TCP 负载
 *      拷贝进载荷事件, 经 net_post (QueueUserAPC) 归位 GUI 线程;
 *   3. 关闭命令/CancelIoEx/closesocket 后, 在途 recv 完成时只释放资源;
 *      NetMon 用 refs 计数, 最后一个在途 op 释放后才 free。
 *
 * 只读抓包, 不修改/注入任何进程。需要管理员权限 (SIO_RCVALL)。
 */
#include "net/net_internal.h"
#include "log.h"

#include <iphlpapi.h>
#include <mstcpip.h>

void *malloc(size_t sz);
void *calloc(size_t n, size_t sz);
void free(void *p);
void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);

#define MON_MAX_SOCKS 16
#define MON_INFLIGHT  2
#define MON_RECV_BUF  65536
#define MON_IFTYPE_LOOPBACK 24u
#define MON_IF_UP 1u

typedef struct NetMonCmd {
	uint16_t port;
} NetMonCmd;

enum {
	MON_PKT_OPENED = 1,
	MON_PKT_DATA,
	MON_PKT_ERROR
};

typedef struct NetMonPkt {
	uint64_t id;
	int type;
	int err;
	uint16_t src_port;
	uint16_t dst_port;
	unsigned char src_ip[4];
	unsigned char dst_ip[4];
	int len;
	unsigned char data[1];
} NetMonPkt;

struct NetMon {
	uint64_t id;
	NetIo *io;
	uint16_t port;
	SOCKET socks[MON_MAX_SOCKS];
	int sockCount;
	volatile LONG running;
	volatile LONG refs;
};

/* ── 释放 (IO 线程) ─────────────────────────────────────────────────── */

static void mon_release_(NetMon *m)
{
	if (!m) return;
	if (InterlockedDecrement(&m->refs) == 0) free(m);
}

static void mon_stop_(NetIo *io, NetMon *m)
{
	int i;

	if (!m) return;
	InterlockedExchange(&m->running, 0);
	if (io && io->mon == m) io->mon = NULL;
	for (i = 0; i < m->sockCount; i++) {
		if (m->socks[i] != INVALID_SOCKET) {
			CancelIoEx((HANDLE)m->socks[i], NULL);
			closesocket(m->socks[i]);
			m->socks[i] = INVALID_SOCKET;
		}
	}
	mon_release_(m);
}

/* ── 事件投递 (IO 线程 -> GUI) ──────────────────────────────────────── */

static void mon_emit_opened_(NetIo *io, uint64_t id)
{
	NetEv *ev = net_ev_new(io->owner, NET_EV_MON_OPENED, id);
	if (!ev) return;
	net_post(io, ev);
}

static void mon_emit_error_(NetIo *io, uint64_t id, int err, const char *msg)
{
	NetEv *ev = net_ev_new(io->owner, NET_EV_MON_ERROR, id);
	if (!ev) return;
	ev->code = err;
	ev->connId = 1;
	Net_StrCopy(ev->reason, (int)sizeof(ev->reason), msg ? msg : "");
	net_post(io, ev);
}

static void mon_emit_pkt_(NetIo *io, uint64_t id,
	const unsigned char *srcIp, const unsigned char *dstIp,
	uint16_t srcPort, uint16_t dstPort,
	const unsigned char *data, int len)
{
	NetEv *ev;
	NetMonPkt *p;
	size_t sz;

	if (len <= 0 || len > 65535) return;
	ev = net_ev_new(io->owner, NET_EV_MON_PKT, id);
	if (!ev) return;
	sz = sizeof(NetMonPkt) - 1 + (size_t)len;
	p = (NetMonPkt *)calloc(1, sz);
	if (!p) { net_ev_free(ev); return; }
	p->id = id;
	p->type = MON_PKT_DATA;
	p->src_port = srcPort;
	p->dst_port = dstPort;
	memcpy(p->src_ip, srcIp, 4);
	memcpy(p->dst_ip, dstIp, 4);
	p->len = len;
	memcpy(p->data, data, (size_t)len);
	ev->p = p;
	net_post(io, ev);
}

/* ── 抓包完成 (IO 线程) ─────────────────────────────────────────────── */

static void mon_parse_ipv4_(NetIo *io, uint64_t id, uint16_t port,
	const unsigned char *p, int n)
{
	int ihl, tot, frag, tlen, thl, plen;
	uint16_t sport, dport;
	const unsigned char *tcp;

	if (!p || n < 20) return;
	if ((p[0] >> 4) != 4) return;
	ihl = (p[0] & 0x0f) * 4;
	if (ihl < 20 || ihl > n) return;
	tot = ((int)p[2] << 8) | p[3];
	if (tot != 0 && tot < ihl) return;
	if (tot >= ihl && tot < n) n = tot;
	if (p[9] != 6) return;                       /* TCP */
	frag = (((int)p[6] << 8) | p[7]) & 0x3fff;
	if (frag) return;                            /* 分片跳过 */
	tlen = n - ihl;
	if (tlen < 20) return;
	tcp = p + ihl;
	thl = (tcp[12] >> 4) * 4;
	if (thl < 20 || thl > tlen) return;
	sport = (uint16_t)(((uint16_t)tcp[0] << 8) | tcp[1]);
	dport = (uint16_t)(((uint16_t)tcp[2] << 8) | tcp[3]);
	if (sport != port && dport != port) return;
	plen = tlen - thl;
	if (plen <= 0) return;
	mon_emit_pkt_(io, id, p + 12, p + 16, sport, dport, tcp + thl, plen);
}

static int mon_issue_(NetOp *op, SOCKET s)
{
	WSABUF wb;
	DWORD bytes = 0, flags = 0;
	int rc;

	if (!op || s == INVALID_SOCKET || !op->buf || op->bufCap <= 0) return 0;
	memset(&op->ov, 0, sizeof op->ov);
	wb.buf = op->buf;
	wb.len = (ULONG)op->bufCap;
	rc = WSARecv(s, &wb, 1, &bytes, &flags, &op->ov, NULL);
	if (rc == 0 || WSAGetLastError() == WSA_IO_PENDING) return 1;
	return 0;
}

static void mon_post_new_(NetMon *m, SOCKET s)
{
	NetOp *op;

	op = (NetOp *)calloc(1, sizeof(NetOp));
	if (!op) return;
	op->buf = (char *)malloc(MON_RECV_BUF);
	if (!op->buf) { free(op); return; }
	op->bufCap = MON_RECV_BUF;
	op->kind = NET_OP_MON_RECV;
	op->mon = m;
	op->monSock = s;
	InterlockedIncrement(&m->refs);
	if (!mon_issue_(op, s)) {
		free(op->buf);
		free(op);
		mon_release_(m);
	}
}

static void net_mon_on_completion(NetIo *io, NetOp *op, DWORD bytes, DWORD st)
{
	NetMon *m = op->mon;
	SOCKET s = op->monSock;

	if (m && io->mon == m &&
	    InterlockedCompareExchange(&m->running, 1, 1) &&
	    st == 0 && bytes > 0 && op->buf && op->bufCap > 0) {
		mon_parse_ipv4_(io, m->id, m->port,
			(const unsigned char *)op->buf, (int)bytes);
	}
	/* 仍在运行: 复用同一个 NetOp 继续投递 WSARecv */
	if (m && io->mon == m &&
	    InterlockedCompareExchange(&m->running, 1, 1) &&
	    mon_issue_(op, s)) {
		return;
	}
	if (op->buf) free(op->buf);
	free(op);
	if (m) mon_release_(m);
}

static void net_mon_cleanup_op(NetOp *op)
{
	if (!op) return;
	if (op->buf) { free(op->buf); op->buf = NULL; }
	if (op->mon) { mon_release_(op->mon); op->mon = NULL; }
}

static void net_mon_cancel_all(NetIo *io)
{
	if (io && io->mon) mon_stop_(io, io->mon);
}

static void net_mon_free_all(NetIo *io)
{
	if (io && io->mon) mon_stop_(io, io->mon);
}

/* ── 打开 (IO 线程) ─────────────────────────────────────────────────── */

static int mon_collect_addrs_(IN_ADDR *out, int max)
{
	ULONG size = 16 * 1024;
	unsigned char *buf = NULL;
	IP_ADAPTER_ADDRESSES *aa;
	int n = 0;
	ULONG rc;

	for (;;) {
		buf = (unsigned char *)malloc(size);
		if (!buf) return 0;
		rc = GetAdaptersAddresses(
			AF_INET,
			GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
				GAA_FLAG_SKIP_DNS_SERVER,
			NULL, (IP_ADAPTER_ADDRESSES *)buf, &size);
		if (rc == ERROR_SUCCESS) break;
		free(buf);
		buf = NULL;
		if (rc != ERROR_BUFFER_OVERFLOW) return 0;
	}
	for (aa = (IP_ADAPTER_ADDRESSES *)buf; aa && n < max; aa = aa->Next) {
		IP_ADAPTER_UNICAST_ADDRESS *ua;
		if (aa->IfType == MON_IFTYPE_LOOPBACK) continue;
		if (aa->OperStatus != MON_IF_UP) continue;
		for (ua = aa->FirstUnicastAddress; ua && n < max; ua = ua->Next) {
			struct sockaddr_in *sin =
				(struct sockaddr_in *)ua->Address.lpSockaddr;
			if (!sin || sin->sin_family != AF_INET) continue;
			if ((ntohl(sin->sin_addr.s_addr) >> 24) == 127) continue;
			out[n++] = sin->sin_addr;
		}
	}
	free(buf);
	return n;
}

static void mon_cmd_open_(NetIo *io, uint64_t id, NetMonCmd *a)
{
	NetMon *m;
	IN_ADDR addrs[MON_MAX_SOCKS];
	struct sockaddr_in sa;
	BOOL on = TRUE;
	DWORD bytes = 0;
	int n, i;

	if (io->mon) {
		mon_emit_error_(io, id, UI_NET_E_LIMIT, "monitor already open");
		return;
	}
	m = (NetMon *)calloc(1, sizeof(NetMon));
	if (!m) { mon_emit_error_(io, id, UI_NET_E_OOM, "oom"); return; }
	m->id = id;
	m->io = io;
	m->port = (a && a->port) ? a->port : UI_MON_DEFAULT_PORT;
	m->refs = 1;
	for (i = 0; i < MON_MAX_SOCKS; i++) m->socks[i] = INVALID_SOCKET;

	n = mon_collect_addrs_(addrs, MON_MAX_SOCKS);
	if (n <= 0) {
		mon_emit_error_(io, id, UI_NET_E_INTERNAL, "no local ipv4 address");
		free(m);
		return;
	}
	for (i = 0; i < n; i++) {
		SOCKET s = socket(AF_INET, SOCK_RAW, IPPROTO_IP);
		int rcvbuf = 262144;
		if (s == INVALID_SOCKET) continue;
		memset(&sa, 0, sizeof sa);
		sa.sin_family = AF_INET;
		sa.sin_port = 0;
		sa.sin_addr = addrs[i];
		if (bind(s, (struct sockaddr *)&sa, sizeof sa) != 0) {
			closesocket(s);
			continue;
		}
		if (WSAIoctl(s, SIO_RCVALL, &on, sizeof on, NULL, 0,
				&bytes, NULL, NULL) != 0) {
			closesocket(s);
			continue;
		}
		setsockopt(s, SOL_SOCKET, SO_RCVBUF,
			(const char *)&rcvbuf, sizeof rcvbuf);
		if (CreateIoCompletionPort((HANDLE)s, io->iocp, 0, 0) == NULL) {
			closesocket(s);
			continue;
		}
		m->socks[m->sockCount++] = s;
	}
	if (m->sockCount <= 0) {
		mon_emit_error_(io, id, UI_NET_E_INTERNAL, "raw socket open failed");
		free(m);
		return;
	}
	InterlockedExchange(&m->running, 1);
	io->mon = m;
	for (i = 0; i < m->sockCount; i++) {
		int j;
		for (j = 0; j < MON_INFLIGHT; j++)
			mon_post_new_(m, m->socks[i]);
	}
	mon_emit_opened_(io, id);
}

static void mon_cmd_close_(NetIo *io, uint64_t id)
{
	NetMon *m = io->mon;
	if (m && m->id == id) mon_stop_(io, m);
}

static void net_mon_on_cmd(NetIo *io, NetCmd *c)
{
	if (!io || !c) return;
	if (c->type == NET_CMD_MON_OPEN)
		mon_cmd_open_(io, c->id, (NetMonCmd *)c->p);
	else if (c->type == NET_CMD_MON_CLOSE)
		mon_cmd_close_(io, c->id);
}

static void net_mon_cmd_free(NetCmd *c)
{
	if (c && c->p) { free(c->p); c->p = NULL; }
}

/* ── GUI 侧 ─────────────────────────────────────────────────────────── */

static UiMonH *m_h_find_(UiNet *net, uint64_t id)
{
	UiMonH *h;
	for (h = net->monList; h; h = h->next)
		if (h->id == id) return h;
	return NULL;
}

static void m_h_unlink_(UiNet *net, UiMonH *h)
{
	UiMonH **pp;
	for (pp = &net->monList; *pp; pp = &(*pp)->next) {
		if (*pp == h) { *pp = h->next; return; }
	}
}

static int net_mon_gui_dispatch(UiNet *net, NetEv *ev)
{
	UiMonH *h = m_h_find_(net, ev->id);

	if (!h || h->state == 3) return 1;   /* 已关闭/无主: 吞掉 */
	switch (ev->type) {
	case NET_EV_MON_OPENED:
		h->state = 1;
		if (h->cb.opened) h->cb.opened(h->user);
		break;
	case NET_EV_MON_PKT: {
		NetMonPkt *p = (NetMonPkt *)ev->p;
		ev->p = NULL;
		if (p) {
			UiMonPacket pk;
			memcpy(pk.srcIp, p->src_ip, 4);
			memcpy(pk.dstIp, p->dst_ip, 4);
			pk.srcPort = p->src_port;
			pk.dstPort = p->dst_port;
			pk.data = p->data;
			pk.len = p->len;
			if (h->cb.packet) h->cb.packet(h->user, &pk);
			free(p);
		}
		break;
	}
	case NET_EV_MON_ERROR:
		h->state = 2;
		if (h->cb.error) h->cb.error(h->user, ev->code, ev->reason);
		break;
	default:
		break;
	}
	return 1;
}

/* 弱注册: 未使用 UiMon_* 的程序不会把本 obj 钉进可执行文件 */
static void m_install_(void)
{
	if (g_netMon.on_cmd) return;
	g_netMon.on_cmd = net_mon_on_cmd;
	g_netMon.cmd_free = net_mon_cmd_free;
	g_netMon.on_completion = net_mon_on_completion;
	g_netMon.cleanup_op = net_mon_cleanup_op;
	g_netMon.cancel_all = net_mon_cancel_all;
	g_netMon.free_all = net_mon_free_all;
	g_netMon.gui_dispatch = net_mon_gui_dispatch;
}

/* ── 公开 API (GUI 线程) ────────────────────────────────────────────── */

void *UiMon_Open(UiNet *net, const UiMonOptions *opt,
	const UiMonCallbacks *cb, void *user)
{
	UiMonH *h;
	NetCmd *cmd;
	NetMonCmd *a;
	uint64_t id;

	if (!net || !net->alive || !cb || !cb->packet) return NULL;
	m_install_();

	h = (UiMonH *)calloc(1, sizeof(UiMonH));
	cmd = (NetCmd *)calloc(1, sizeof(NetCmd));
	a = (NetMonCmd *)calloc(1, sizeof(NetMonCmd));
	if (!h || !cmd || !a) {
		free(h); free(cmd); free(a);
		return NULL;
	}
	a->port = (opt && opt->port) ? opt->port : UI_MON_DEFAULT_PORT;

	id = net->nextId++;
	if (net->nextId == 0) net->nextId = 1;
	h->id = id;
	h->net = net;
	h->cb = *cb;
	h->user = user;
	h->next = net->monList;
	net->monList = h;

	cmd->type = NET_CMD_MON_OPEN;
	cmd->id = id;
	cmd->p = a;
	net_cmd_post(net, cmd);
	return h;
}

void UiMon_Close(void *handle)
{
	UiMonH *h = (UiMonH *)handle;

	if (!h) return;
	if (h->state != 3 && h->net && h->net->alive) {
		NetCmd *cmd = (NetCmd *)calloc(1, sizeof(NetCmd));
		if (cmd) {
			cmd->type = NET_CMD_MON_CLOSE;
			cmd->id = h->id;
			net_cmd_post(h->net, cmd);
		}
	}
	h->state = 3;
	if (h->net) m_h_unlink_(h->net, h);
	free(h);
}

int UiMon_State(void *handle)
{
	UiMonH *h = (UiMonH *)handle;
	return h ? h->state : 3;
}
