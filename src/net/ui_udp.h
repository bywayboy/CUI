/*
 * ui_udp.h - CUI UDP 公开 API (客户端 + 服务端)
 *
 * 分工:
 *   UiUdp_*       固定对端: connect 一个 ip:port, 本机端口临时, 网卡自动选.
 *                 Windows 上 connect 后不能再发往别处, 所以本侧没有 SendTo.
 *   UiUdpServer_* 固定本机端口: 永不 connect, 按源地址维护 peer 表,
 *                 也用来做广播/组播 (port=0 即临时源端口).
 *
 * 线程规则与 ui_net.h 相同: 全部函数在 GUI 线程调用, 全部回调在 GUI 线程执行,
 * 消息循环必须 alertable (UiApp_Run 已内置). 回调里不得调用 Destroy.
 *
 * UDP 不保证可靠与有序, 也不分片: 超过 maxDatagram 的收包判截断后丢弃 (并回调
 * error), 超过 maxDatagram 的发送直接拒绝入队.
 *
 * 详细设计见 docs/CUI-网络层-设计方案.md 第 10.2 节。
 */
#ifndef CUI_UI_UDP_H
#define CUI_UI_UDP_H

#include <stdint.h>
#include "net/ui_net.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ── 客户端 (connected) ─────────────────────────────────────────────── */

typedef struct UiUdpOptions {
	int maxDatagram;     /* 收包缓冲, 默认 8192, 上限 65507 */
	int recvTimeoutMs;   /* 0=不限; 到期投一次 error(UI_NET_E_TIMEOUT) */
	const char *localIp; /* NULL=connect 自动选路; 只接受具体地址字面量 */
	int maxSendPending;  /* 在途发送上限, 默认 64; 满则丢弃该包并回调 error(LIMIT) */
} UiUdpOptions;

typedef struct UiUdpCallbacks {
	void (*ready)(void *user, int localPort);            /* socket 就绪 (端口已定) */
	void (*message)(void *user, const void *data, int len); /* 一包一回调, 可 len==0 */
	void (*error)(void *user, int err, const char *msg);
	/* 致命错误 (DNS/CONNECT/CLOSED/OOM/PARAM, 或未就绪时的 TIMEOUT) 之后
	   会话结束: State()→2, Send()→0; 其余错误 (收包超时/截断/背压) 非致命。 */
} UiUdpCallbacks;

/* host 可为 IP 字面量或域名 (域名复用既有 DNS 状态机)。失败经 error 回调。 */
void *UiUdp_Open(UiNet *net, const char *host, int port, const UiUdpOptions *opt,
	const UiUdpCallbacks *cb, void *user);

/* 1=已交 IO 线程 (调用返回后 data 可释放); 0=未就绪/参数非法/超限.
   在途已满时该包被丢弃, 经 error(UI_NET_E_LIMIT) 上报 (1 秒限流)。 */
int  UiUdp_Send(void *h, const void *data, int len);

/* 幂等; 不等远端确认, 返回后句柄失效。 */
void UiUdp_Close(void *h);

int  UiUdp_Port(const void *h);   /* 0 = 尚未就绪 */
int  UiUdp_State(const void *h);  /* 0=未就绪 1=已就绪 2=已关闭 */

/* 递交量 (GUI 侧统计): rx=已回调的数据报数, tx=已入队的发送请求数。 */
void UiUdp_Stats(const void *h, uint64_t *rx, uint64_t *tx);

/* ── 服务端 (监听式, 多对端) ────────────────────────────────────────── */

typedef enum UiUdpSrvState {
	UI_UDP_STARTING = 0,
	UI_UDP_LISTENING,
	UI_UDP_STOPPING,
	UI_UDP_STOPPED,
	UI_UDP_ERROR
} UiUdpSrvState;

typedef struct UiUdpServerConfig {
	const char *bindHost;     /* NULL=0.0.0.0; 字面量决定 v4/v6 */
	int port;                 /* 0=临时端口; listening 回调给出实际值 */
	int maxPeers;             /* 默认 64 */
	int peerIdleMs;           /* 默认 30000; 0=取默认; <0=不过期 */
	int maxDatagram;          /* 默认 8192, 上限 65507 */
	int recvPending;          /* 在途 RecvFrom 槽, 默认 4 */
	int maxSendPending;       /* 在途发送上限, 默认 64 */
	const char *multicast;    /* 组播组字面量, NULL=不加入 */
	const char *allowPeers;   /* "ip[,ip:port]..." 白名单 (只收 IP 字面量), NULL=全部接受 */
	int multicastTtl;         /* 组播发送 TTL, 0=系统默认 (1, 仅本子网) */
	int broadcast;            /* 1=开 SO_BROADCAST */
	int reuseAddr;            /* 1=SO_REUSEADDR (多实例同收组播) */
} UiUdpServerConfig;

typedef struct UiUdpSrvH  UiUdpServer;
typedef struct UiUdpPeerH UiUdpPeer;   /* 首个数据报即出现; peer_close 之后句柄失效 */

typedef struct UiUdpServerCallbacks {
	void (*listening)(void *user, int port);
	void (*peer_open)(void *user, UiUdpPeer *p, const char *peer);
	void (*message)(void *user, UiUdpPeer *p, const void *data, int len);
	/* reason: 0=空闲过期 1=超上限驱逐 2=应用 Drop 3=服务端停止 */
	void (*peer_close)(void *user, UiUdpPeer *p, int reason);
	void (*error)(void *user, int err, const char *msg);
} UiUdpServerCallbacks;

/* 同步等到 listening/error (端口 0 时立刻拿到实际端口); 失败返回 NULL。 */
UiUdpServer *UiUdpServer_Create(UiNet *net, const UiUdpServerConfig *cfg,
	const UiUdpServerCallbacks *cb, void *user);

/* 停收 + 关闭全部 peer + 等待清理; 句柄随后失效。 */
void UiUdpServer_Destroy(UiUdpServer *srv);

int UiUdpServer_Port(const UiUdpServer *srv);
int UiUdpServer_State(const UiUdpServer *srv);
int UiUdpServer_PeerCount(const UiUdpServer *srv);

int  UiUdpServer_Send(UiUdpServer *srv, UiUdpPeer *p, const void *data, int len);
/* peer="ip:port" / "[v6]:port"; 不建表项, 用于无状态回包。 */
int  UiUdpServer_SendTo(UiUdpServer *srv, const char *peer, const void *data, int len);
/* 向当前全部已知 peer 发送; 返回入队时的 peer 数。 */
int  UiUdpServer_Broadcast(UiUdpServer *srv, const void *data, int len);
/* 从 peer 表移除, 触发 peer_close(reason=2); 幂等。 */
void UiUdpServer_Drop(UiUdpServer *srv, UiUdpPeer *p);

const char *UiUdpPeer_Addr(const UiUdpPeer *p);
void UiUdpPeer_Stats(const UiUdpPeer *p, uint64_t *rx, uint64_t *tx,
	uint64_t *lastSeenMs);

#ifdef __cplusplus
}
#endif

#endif /* CUI_UI_UDP_H */
