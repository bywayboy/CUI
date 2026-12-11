/*
 * ui_hls.h - CUI HLS 直播服务端公开 API (fMP4/CMAF, 单流)
 *
 * 本模块只做封装与分发, 不做编码: 上游 (DXGI 采集 + Media Foundation
 * 编码等) 通过 UiHlsServer_PushFrame 把编码后的帧推给服务端, 服务端
 * 负责切段、生成播放列表并通过内置 HTTP 服务分发。
 *
 * 线程规则:
 *   - Create / Destroy / Port / State / Clients / PlaylistUrl / Stats
 *     只能在 GUI 线程调用, 回调也都在 GUI 线程执行;
 *   - PushFrame 允许任意线程调用 (内部投递到 IO 线程), 但 Destroy
 *     开始后不得再发起新的 PushFrame; 返回 0 表示未入队;
 *   - Destroy 会等待已在途的 PushFrame 返回后释放句柄;
 *   - GUI 消息循环必须 alertable (UiApp_Run 已满足).
 *
 * 生命周期:
 *   Create 返回时监听已就绪 (端口已知); 失败返回 NULL 并已给出 error
 *   回调。Destroy 停止监听、关闭全部客户端并等待清理完成后返回。
 */
#ifndef CUI_UI_HLS_H
#define CUI_UI_HLS_H

#include <stdint.h>
#include "net/ui_net.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum UiHlsState {
	UI_HLS_STOPPED = 0,
	UI_HLS_STARTING,
	UI_HLS_LISTENING,
	UI_HLS_ERROR
} UiHlsState;

typedef enum UiHlsCodec {
	UI_HLS_CODEC_H264 = 0,   /* M1 仅支持 H.264 */
	UI_HLS_CODEC_HEVC = 1
} UiHlsCodec;

typedef struct UiHlsConfig {
	const char *bindHost;      /* NULL = 0.0.0.0; 支持 IPv4/IPv6 字面量 */
	int port;                  /* 0 = 临时端口 */
	const char *path;          /* 播放路径前缀, 默认 "/live"; 须以 '/' 开头 */
	UiHlsCodec codec;          /* 帧编码格式, 默认 H264 */

	int segSeconds;            /* 目标段时长, 默认 2 (1..10) */
	int segCount;              /* 播放列表窗口段数, 默认 6 (2..60) */
	int64_t retentionBytes;    /* 段缓存上限, 默认 64 MiB */
	int maxClients;            /* 最大并发连接, 默认 256 */
	int maxPendingBytes;       /* 单连接待发送上限, 默认 4 MiB */
	int idleTimeoutMs;         /* keep-alive 空闲断开, 默认 30000, 0=关闭 */
	const char *extraHeaders;  /* 所有响应的附加 header, "K: V\r\n..."; 可 NULL */
	const char *page;          /* 内嵌网页 (HTML), 服务端拷贝一份; NULL = 不提供.
	                            * 提供时 "/" 与 "/index.html" 返回该页面 */
	int pageLen;               /* 0 = 按 C 字符串长度 */
	int trace;                 /* 1=写 Log */
} UiHlsConfig;

typedef struct UiHlsFrame {
	const void *data;          /* 编码后的帧 (Annex-B 或长度前缀均可, M2 起解析) */
	int len;
	int key;                   /* 1 = 关键帧 (IDR); 分段只能从关键帧开始 */
	int64_t ptsMs;             /* 显示时间戳(毫秒); -1 = 用服务端接收时刻 */
} UiHlsFrame;

typedef struct UiHlsCallbacks {
	void (*listening)(void *user, int port);
	void (*clientOpen)(void *user, const char *peer, const char *path);
	void (*clientClose)(void *user, const char *peer);
	void (*segment)(void *user, int64_t seq, int durMs, int bytes);
	void (*error)(void *user, int err, const char *message);
} UiHlsCallbacks;

typedef enum UiHlsErr {
	UI_HLS_E_BADARG = 1,       /* 致命: 参数非法 */
	UI_HLS_E_LISTEN,           /* 致命: 监听失败 */
	UI_HLS_E_MEM,              /* 致命: 内存不足 */
	UI_HLS_E_FRAME,            /* 可恢复: 单帧解析失败, 服务继续 */
	UI_HLS_E_STATE             /* 致命: 状态不允许该操作 */
} UiHlsErr;

typedef struct UiHlsStats {
	int64_t segSeq;            /* 最近封出的段序号, -1 = 尚未封段 */
	int64_t segBytes;          /* 段缓存当前字节数 */
	int64_t segLive;           /* 段缓存当前段数 */
	int clients;               /* 当前已打开客户端数 */
	int64_t framesIn;          /* 已接受的帧数 */
	int64_t framesDrop;        /* 被丢弃的帧数 (非关键帧起流/超限/内存不足) */
} UiHlsStats;

typedef struct UiHlsSrv UiHlsServer;

/* 返回句柄; net=NULL 或参数非法返回 NULL. 监听失败同样返回 NULL. */
UiHlsServer *UiHlsServer_Create(UiNet *net, const UiHlsConfig *cfg,
	const UiHlsCallbacks *cb, void *user);

/* 停止监听、关闭全部客户端并等待清理; 句柄随后失效. */
void UiHlsServer_Destroy(UiHlsServer *srv);

/* 任意线程可调; 1=已入队 (data 可立即释放); 0=失败/已关闭/参数非法.
 * 首帧之前到达的非关键帧会被丢弃 (framesDrop++). */
int UiHlsServer_PushFrame(UiHlsServer *srv, const UiHlsFrame *frame);

int  UiHlsServer_Port(const UiHlsServer *srv);       /* 0 = 未监听 */
int  UiHlsServer_State(const UiHlsServer *srv);      /* UiHlsState */
int  UiHlsServer_Clients(const UiHlsServer *srv);

/* "http://<host>:<port><path>/index.m3u8"; 未监听返回空串 */
const char *UiHlsServer_PlaylistUrl(const UiHlsServer *srv);

/* GUI 线程同步查询; 非监听状态返回全零 */
void UiHlsServer_Stats(const UiHlsServer *srv, UiHlsStats *out);

#ifdef __cplusplus
}
#endif

#endif /* CUI_UI_HLS_H */
