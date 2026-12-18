/*
 * ui_mon.h - 原始套接字只读监听 (IPv4/TCP 端口过滤)
 *
 * 线程规则与 ui_net.h 相同:
 *   - UiMon_* 只能在 GUI 线程调用;
 *   - 所有回调都在 GUI 线程执行 (IO 线程经 APC 归位);
 *   - GUI 线程必须进入 alertable 等待才能收到回调;
 *   - 回调里不得调用 UiNet_Destroy, 可调用 UiMon_Close.
 *
 * 机制: IO 线程枚举本机 Up 物理网卡 IPv4, 每地址 SOCK_RAW/IPPROTO_IP +
 *       bind + SIO_RCVALL, 绑定 UiNet 的 IO 完成端口; 完成包在 IO 线程
 *       解析 IPv4/TCP, 命中端口的负载拷贝后经 APC 投递 GUI 线程。
 *
 * 限制:
 *   - 需要管理员权限 (raw socket/RCVALL 失败会经 error 回调报告);
 *   - 只读抓包, 不发送任何数据; 只支持 IPv4/TCP;
 *   - 全进程同时间只允许一个 UiMon_Open, 第二个返回 error(UI_NET_E_LIMIT);
 *   - 不做 TCP 重组, 收到的是单个 IP 包内的 TCP 负载。
 */
#ifndef CUI_UI_MON_H
#define CUI_UI_MON_H

#include <stdint.h>
#include "net/ui_net.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UI_MON_DEFAULT_PORT 8104

typedef struct UiMonOptions {
	uint16_t port;   /* 0 = 默认 8104 */
} UiMonOptions;

typedef struct UiMonPacket {
	unsigned char srcIp[4];
	unsigned char dstIp[4];
	uint16_t srcPort;
	uint16_t dstPort;
	const unsigned char *data;   /* 借用: 回调返回即失效 */
	int len;
} UiMonPacket;

typedef struct UiMonCallbacks {
	void (*opened)(void *user);                            /* 监听就绪 */
	void (*packet)(void *user, const UiMonPacket *pkt);    /* TCP 负载 */
	void (*error)(void *user, int err, const char *msg);   /* 终态 */
} UiMonCallbacks;

/* 打开成功也会立即返回句柄; 失败经 error 回调 (与 UiWs_Open 一致)。 */
void *UiMon_Open(UiNet *net, const UiMonOptions *opt,
	const UiMonCallbacks *cb, void *user);

/* 幂等; 返回后该句柄不再有回调。 */
void UiMon_Close(void *handle);

/* 0=待打开 1=就绪 2=失败 3=已关闭 */
int UiMon_State(void *handle);

#ifdef __cplusplus
}
#endif

#endif /* CUI_UI_MON_H */
