# CUI HLS 直播服务器设计方案

> 状态：设计已确认，待开工（M1–M3，2026-12-10）
> 关联：`src/net/ui_hls.h`（新增）、`src/net/net_hls.c`（新增）、`src/net/net_hls_mux.c`（新增）、
> `src/net/net_internal.h`（追加枚举与弱注册表）、`src/net/ui_net.c`（句柄与 Create/Destroy）、
> `tests/net_hls_test.c`（新增）、`samples/hls_server.c`（新增）
> 上游：编码器（DXGI 抓屏 + 硬编，独立模块）通过 `UiHlsServer_PushFrame` 喂帧；
> 本模块**只做封装与分发，不做编码**
> 参考：`docs/CUI-网络层-设计方案.md` §2 线程不变量、§10.1 WS 服务端；`net_ws_server.c`、
> `net_tls_server.c`（v2 复用）

## 1. 目标与非目标

为 CUI 网络层补一个 **HLS 直播分发服务端**：接收编码后的视频访问单元（H.264 v1，
HEVC 预留），切成 fMP4/CMAF 分片，维护内存段环，对外提供播放列表 + 分片下载。

| 能力 | v1 范围 |
| --- | --- |
| 容器 | fMP4/CMAF（`init.mp4` + `seg{N}.m4s`，moof/mdat） |
| 编码 | H.264（Annex-B 或 4 字节长度前缀 NAL，模块内部解析）；HEVC 预留 |
| 分片 | 关键帧对齐、目标段长可配（默认 2s） |
| 分发 | 极简 HTTP/1.1：GET/HEAD/OPTIONS、keep-alive、无鉴权、CORS 可配 |
| 播放列表 | 滑动窗口（无 ENDLIST），`EXT-X-MAP` 引用 init |
| 线程 | 所有服务端状态在共享 IO 线程；`PushFrame` 任意线程可调 |
| 内存 | 段环按字节上限淘汰，窗口内最旧段优先淘汰 |

非目标（v1 明确不做）：

- 视频编码、转码、多码率（ABR）；DXGI 抓屏与硬编是独立上游模块；
- TLS/HTTPS（复用 `net_tls_server.c` 能力，留 v2）；
- 鉴权、防盗链、token（先用 `extraHeaders` + 绑定内网/本机兜底）；
- LL-HLS（blocking playlist reload、partial segment）、CMAF chunked；
- HTTP Range、分块传输编码（分片是完整小文件，播放器不需要）；
- 多流：一个 `UiHlsServer` 实例一条流；多流 = 多实例（后续可再包一层）。

## 2. 已确认的产品决定

| 决定 | 选择 | 理由 |
| --- | --- | --- |
| 容器格式 | **fMP4/CMAF** | 编码器可换（H.264→HEVC/AV1）；TS 锁死 H.264/HEVC 且无 LL-HLS 路径 |
| 喂帧线程 | **任意线程可调 PushFrame** | 编码线程不必切到 GUI 线程；深拷贝入命令队列 |
| 流数量 | **单流** | 接口最简；多流即多实例 |
| 访问控制 | **无鉴权 + CORS 配置** | v1 面向内网/本机；`extraHeaders` 透传任意响应头 |

## 3. 线程模型与句柄归属

沿用网络层三条不变量，HLS 是其中第 4 个弱注册子系统（同 `g_netUdp/g_netFile/g_netEtw`）：

```
编码线程(任意)                      GUI 线程                          IO 线程(唯一)
UiHlsServer_PushFrame ──深拷贝──▶ SLIST 命令队列 + wake ──▶ 段环 + muxer + HTTP 状态机
                                  Create/Destroy 同步握手           AcceptEx/RECV/SEND (IOCP)
播放器 ◀── GET index.m3u8 / init.mp4 / segN.m4s ◀──────────────────┘
```

规则：

1. **服务端状态只在 IO 线程**：连接表、段环、muxer、playlist 文本缓存全部属于 `NetHlsSrv`。
2. **GUI 只持句柄**：`UiHlsServer` 是 GUI 侧句柄（回调表、端口、状态、客户端计数副本），
   与 `UiWsSrvH` 同构。
3. **PushFrame 不落锁**：调用方任意线程，深拷贝帧数据后 `net_cmd_post`；返回 1 即已入队
   （不代表已封入段）。IO 线程按命令顺序消费。
4. **回调都在 GUI 线程**（APC 归位），与 HTTP/WS/UDP 一致。

### 3.1 PushFrame 与 Destroy 的竞争

句柄带**引用计数**，解决"编码线程 push 与 GUI 线程 Destroy 并发"的 UAF：

```c
int UiHlsServer_PushFrame(UiHlsServer *h, const UiHlsFrame *f)
{
    if (!hls_acquire(h)) return 0;      /* InterlockedIncrement；closed 则失败 */
    ... 深拷贝入命令 ...
    hls_release(h);                     /* InterlockedDecrement */
    return 1;
}

void UiHlsServer_Destroy(UiHlsServer *h)
{
    InterlockedExchange(&h->closed, 1);   /* 先关门，再发 STOP */
    发 NET_CMD_HLS_STOP，alertable 等待 stopped 事件（≤20s，同 WS 服务端）；
    自旋等 refcnt==0（有超时兜底）；free(h);
}
```

- STOP 之后的迟到 PUSH 命令按 id 查不到 `NetHlsSrv`，直接丢弃释放。
- 规则与网络层一致：**先 `UiHlsServer_Destroy` 再 `UiNet_Destroy`**；禁止在回调里
  Destroy（回调里可以调用，但必须延后到帧边界外——同现有文档约定）。

## 4. 模块划分与构建接入

| 文件 | 内容 | 规模预估 |
| --- | --- | --- |
| `src/net/ui_hls.h` | 公共 API（唯一对用户暴露的头） | ~80 行 |
| `src/net/net_hls.c` | 弱注册表、AcceptEx、HTTP 状态机、段环、playlist、命令/事件/完成包 | ~1200 行 |
| `src/net/net_hls_mux.c` | NAL 解析（Annex-B / 长度前缀）、SPS/PPS→avcC、init、moof/mdat | ~700 行 |
| `src/net/net_internal.h` | 追加 `NET_CMD_HLS_*`、`NET_EV_HLS_*`、`NET_OP_HLS_*`、`NetHlsVtbl g_netHls`、`UiHlsH` | 追加 |

枚举追加方式（全部排在现有 LAST 之后，保持区间连续）：

```c
/* 命令 */
NET_CMD_HLS_START, NET_CMD_HLS_STOP, NET_CMD_HLS_PUSH, NET_CMD_HLS_CLOSE_CONN,
NET_CMD_HLS_LAST = NET_CMD_HLS_CLOSE_CONN
#define NET_CMD_HLS_FIRST NET_CMD_HLS_START
/* 事件 */
NET_EV_HLS_LISTENING, NET_EV_HLS_ERROR, NET_EV_HLS_CLIENT_OPEN, NET_EV_HLS_CLIENT_CLOSE,
NET_EV_HLS_SEGMENT,   /* 诊断/测试用：每封一段发一次 */
NET_EV_HLS_LAST = NET_EV_HLS_SEGMENT
#define NET_EV_HLS_FIRST NET_EV_HLS_LISTENING
/* 完成包 */
NET_OP_HLS_ACCEPT, NET_OP_HLS_RECV, NET_OP_HLS_SEND,
NET_OP_HLS_LAST = NET_OP_HLS_SEND
#define NET_OP_HLS_FIRST NET_OP_HLS_ACCEPT
```

弱注册表（与 ETW 同构，零初始化的可变全局，`/OPT:REF` 下未使用者不进链接）：

```c
typedef struct NetHlsVtbl {
    void (*on_cmd)(NetIo *io, NetCmd *c);
    void (*cmd_free)(NetCmd *c);
    void (*on_completion)(NetIo *io, NetOp *op, DWORD bytes, DWORD st);
    void (*cleanup_op)(NetOp *op);
    void (*cancel_all)(NetIo *io);
    void (*free_all)(NetIo *io);
    int  (*gui_dispatch)(UiNet *net, NetEv *ev);
} NetHlsVtbl;
extern NetHlsVtbl g_netHls;
```

`ui_net.c` 的分发点全部按 `if (g_netHls.on_cmd)` 判空——不用 HLS 的二进制零体积零代价。
`net_internal.h` 里 `NetIo` 追加 `struct NetHlsSrv *hls;` 指针（未用为 NULL）。

构建双注册（缺一不可）：

- `build.mk` CORE_OBJS 追加 `obj/net_hls.obj obj/net_hls_mux.obj`；
- `CMakeLists.txt` `cui_src` 追加两个源文件。

体积验证：构建 `cui_gallery.exe` 后确认二进制中**不出现** `EXTM3U` / `avcC` 等字符串
（`Select-String -Encoding Byte` 或 `strings`），并与改动前 exe 大小对比。

## 5. 公共 API（`ui_hls.h`）

```c
#ifndef CUI_UI_HLS_H
#define CUI_UI_HLS_H

#include "ui_net.h"

typedef struct UiHlsServer UiHlsServer;

typedef enum UiHlsState {
    UI_HLS_STOPPED = 0,
    UI_HLS_STARTING,
    UI_HLS_LISTENING,
    UI_HLS_ERROR
} UiHlsState;

typedef enum UiHlsCodec {
    UI_HLS_CODEC_H264 = 0,   /* v1 */
    UI_HLS_CODEC_HEVC = 1    /* 预留，Create 返回 NULL */
} UiHlsCodec;

typedef struct UiHlsConfig {
    const char *bindHost;      /* NULL = 0.0.0.0；建议内网场景显式 "127.0.0.1" */
    int port;                  /* 0 = 临时端口，listening 回调/Port() 给出实际值 */
    const char *path;          /* URL 前缀，NULL = "/live"；播放地址 = path + "/index.m3u8" */
    int codec;                 /* UiHlsCodec，默认 H264 */
    int segSeconds;            /* 目标段长，默认 2（1..10） */
    int segCount;              /* playlist 窗口段数，默认 6 */
    int retentionBytes;        /* 段环内存上限，默认 64 MiB；不足保窗口时以窗口为准 */
    int maxClients;            /* 并发连接上限，默认 256 */
    int maxPendingBytes;       /* 单连接发送积压上限，默认 4 MiB，超过即断开（慢客户端） */
    int idleTimeoutMs;         /* keep-alive 空闲超时，默认 30000 */
    const char *extraHeaders;  /* 附加响应头（CORS 等），可 NULL */
    int trace;                 /* 1 = 输出诊断日志 */
} UiHlsConfig;

typedef struct UiHlsFrame {
    const void *data;   /* 一个访问单元（Annex-B 或 4 字节长度前缀 NAL），模块内部解析 */
    int len;
    int key;            /* 1 = IDR/随机访问点（切段依据） */
    int64_t ptsMs;      /* 呈现时间（毫秒）；-1 = 用服务器接收时刻 */
} UiHlsFrame;

typedef struct UiHlsCallbacks {
    void (*listening)(void *user, int port);                       /* 必需 */
    void (*clientOpen)(void *user, const char *peer, const char *path);  /* 可 NULL */
    void (*clientClose)(void *user, const char *peer);             /* 可 NULL */
    void (*segment)(void *user, int64_t seq, int durMs, int bytes);/* 可 NULL，诊断用 */
    void (*error)(void *user, int err, const char *msg);           /* 必需 */
} UiHlsCallbacks;

typedef enum UiHlsErr {
    UI_HLS_E_BADARG = 1,
    UI_HLS_E_LISTEN,
    UI_HLS_E_MEM,
    UI_HLS_E_FRAME,     /* 帧无法解析（非 Annex-B/长度前缀、无 SPS/PPS） */
    UI_HLS_E_STATE      /* 未监听/已关闭 */
} UiHlsErr;

typedef struct UiHlsStats {
    int64_t segSeq;         /* 最近封出的段序号（-1 未封段） */
    int64_t segBytes;       /* 段环当前占用 */
    int  segLive;           /* 段环段数 */
    int  clients;           /* 当前 HTTP 连接数 */
    int64_t framesIn;       /* 已入段帧数 */
    int64_t framesDrop;     /* 丢弃帧数（未起流前非关键帧 / 内存不足） */
} UiHlsStats;

/* GUI 线程；失败返回 NULL 并调用 error 回调（若已监听失败前无法回调则静默返回） */
UiHlsServer *UiHlsServer_Create(UiNet *net, const UiHlsConfig *cfg,
                                const UiHlsCallbacks *cb, void *user);
void         UiHlsServer_Destroy(UiHlsServer *h);   /* 同步，禁止在回调里直接调用后继续用 h */

/* 任意线程；1 = 已入队，0 = 已关闭/参数非法 */
int UiHlsServer_PushFrame(UiHlsServer *h, const UiHlsFrame *f);

int UiHlsServer_Port(const UiHlsServer *h);
int UiHlsServer_State(const UiHlsServer *h);
int UiHlsServer_Clients(const UiHlsServer *h);
const char *UiHlsServer_PlaylistUrl(const UiHlsServer *h);  /* "http://host:port/live/index.m3u8" */
void UiHlsServer_Stats(const UiHlsServer *h, UiHlsStats *out); /* GUI 读副本 */

#endif
```

命名与语义对齐 `UiWsServer_*`：Create 用 ready 事件 alertable 等待监听结果；
Destroy 用 stopped 事件同步等待（20s 兜底）。

## 6. HTTP 服务行为

不建独立监听栈：AcceptEx 循环与 `net_ws_server.c` 同构（`SO_EXCLUSIVEADDRUSE`、
`listen(128)`、`SO_UPDATE_ACCEPT_CONTEXT`），但状态机比 WS 简单得多——
`NET_HLS_C_REQ → NET_HLS_C_SEND → NET_HLS_C_CLOSE?`，无协议升级、无 TLS。

### 6.1 路由表（path 前缀默认 `/live`）

| 方法 | 路径 | 行为 |
| --- | --- | --- |
| GET/HEAD | `{path}/index.m3u8` | 200 播放列表文本；尚无完整段时 **503 + Retry-After: 1** |
| GET/HEAD | `{path}/init.mp4[?e=N]` | 200 当前 epoch 的 init 段；未就绪 404 |
| GET/HEAD | `{path}/seg{N}.m4s` | 200 或 404（不存在/已淘汰） |
| GET | `{path}` 或 `{path}/` | 302 → `index.m3u8` |
| OPTIONS | 任意 `{path}/*` | 204 + `extraHeaders`（CORS 预检） |
| 其他方法 | — | 405 + `Allow: GET, HEAD, OPTIONS` |
| 其他路径 | — | 404 |

- 查询串：`index.m3u8`/段请求忽略查询串（为将来 token 留位）；`init.mp4?e=N` 取 epoch。
- 不做 Range/分块；发 200 + 完整 `Content-Length`。
- 响应头默认：

```
Content-Type: application/vnd.apple.mpegurl   (playlist)
Content-Type: video/mp4                       (init/segment)
Cache-Control: no-cache                       (playlist)
Cache-Control: public, max-age=31536000, immutable   (init/segment)
Access-Control-Allow-Origin / Allow-Methods / Allow-Headers   ← extraHeaders 透传
Connection: keep-alive | close
```

### 6.2 解析与背压

- 请求头上限 8 KiB（超限 431 + close）；请求行 ≤ 2 KiB；只接受 origin-form。
- keep-alive 串行处理，空闲 `idleTimeoutMs` 关闭；连接建立时 `TCP_NODELAY`。
- 发送队列（`NetBuf out`）超过 `maxPendingBytes` **直接断连**——慢客户端 404 只影响自己，
  绝不拖累段环。
- 连接数超 `maxClients`：accept 后立即 `503` 关闭。
- 404 是正常路径（段已淘汰），不产生 error 回调。

## 7. fMP4/CMAF 封装

### 7.1 时间轴

- timescale 固定 **90000**；`tfdt.baseMediaDecodeTime` 连续累加。
- 段起始时间 = 段首帧 PTS；样本时长 = 相邻 PTS 差；末帧补平均帧间隔。
- 首帧必须 `key=1` 才开始起流；之前的关键帧前帧计入 `framesDrop`。
- `ptsMs = -1` 时用 IO 线程接收时刻，首帧时建立基准。

### 7.2 init 段（epoch 0）

```
ftyp  (major 'iso5', compatible 'iso5','iso6','cmfc')
moov
  mvhd(timescale 90000, duration 0)
  trak / tkhd(track 1)
    mdia / mdhd(timescale 90000, lang und)
         / hdlr('vide')
         / minf / vmhd / dinf / dref / "url " (self-contained)
                / stbl / stsd / avc1(+avcC)      ← SPS/PPS 来自码流
                       / stts,stsc,stsz,stco（空表）
  mvex / trex(track 1, default_sample_desc 1)
```

`avcC` 由首个 IDR 访问单元中的 SPS(7)/PPS(8) 生成（`AVCDecoderConfigurationRecord`，
4 字节长度前缀）。

### 7.3 分片（每段一个 moof + mdat）

```
styp (major 'msdh', compatible 'msdh','msix')
moof
  mfhd(seq)
  traf
    tfhd(track 1, default-base-is-moof, sample-desc 1)
    tfdt(v1, baseMediaDecodeTime)
    trun(sample_count, data_offset, per-sample: duration|size|flags)
mdat (样本数据：段内全部访问单元的 NAL 按 4 字节长度前缀拼接)
```

- 逐样本写 flags（同步样本 `0x02000000`，非同步 `0x01010000`），30fps 下约 12 B/帧，开销可忽略。
- 访问单元 = 一帧的完整 NAL 集合（模块不拆帧内 NAL，交给解码器）。

### 7.4 NAL 解析与参数集变化

- 输入自适应 Annex-B（`00 00 01` / `00 00 00 01`）或 4 字节长度前缀；
  两种混用容忍（逐 NAL 探测）。
- 每个 AU 内若含 AUD(9) 保留；SPS/PPS 从 IDR 前提取（首个 IDR 必需，缺失报
  `UI_HLS_E_FRAME` 并丢弃该帧）。
- **参数集变化（分辨率/编码参数）**：v1 处理 = 开新 epoch：
  丢弃未完成段 → 用新 SPS/PPS 重建 init → playlist 的 `EXT-X-MAP` 改为
  `init.mp4?e=N`（URI 变化强制播放器重拉 init）→ 段序号继续递增。
  变化后的数据必须等下一个关键帧才开始新段。trace 输出一次警告。
- 关键帧间隔 > 3×`segSeconds` 时 trace 警告（切段被迫拉长，播放延迟不可控）——
  GOP 控制属于编码侧责任，文档给出建议：GOP = `segSeconds`。

## 8. 段环与播放列表

### 8.1 段环

```c
typedef struct HlsSeg {
    int64_t seq;
    int64_t ptsMs;      /* 段首帧 PTS，用于 EXTINF 与 tfdt 校验 */
    int     durMs;      /* 实测时长 */
    int     epoch;      /* 参数集代次 */
    int     bytes;
    struct HlsSeg *next;
    /* data 紧随结构体分配：单块内存，free 一次 */
} HlsSeg;
```

- 单向链表挂 `NetHlsSrv`，头进尾出；`segLive` 与 `segBytes` 维护总量。
- **淘汰规则**：始终保持最新 `segCount + 2` 段；超出 `retentionBytes` 时淘汰最旧段，
  直到满足预算。若窗口本身超预算，保窗口 + 一次性 trace 警告（宁可超内存也不给坏
  playlist）。被淘汰段请求返回 404——播放器会跳过，不产生错误。
- 无磁盘落盘（v1）；DVR 落盘属于后续。

### 8.2 播放列表（每次请求时生成，`NetBuf` 拼接）

```
#EXTM3U
#EXT-X-VERSION:7
#EXT-X-TARGETDURATION:3
#EXT-X-MEDIA-SEQUENCE:41
#EXT-X-MAP:URI="init.mp4?e=0"
#EXT-X-INDEPENDENT-SEGMENTS
#EXTINF:2.000,
seg41.m4s
#EXTINF:1.967,
seg42.m4s
...
```

- `TARGETDURATION` = max(观察到的段时长) 向上取整，**只增不减**（规范要求窗口内恒定）。
- 无 `EXT-X-ENDLIST`（纯直播）；`MEDIA-SEQUENCE` = 窗口最旧段序号。
- 就绪门槛：至少 1 个完整段才返回 playlist，之前 503 + `Retry-After: 1`
  （hls.js/Safari 都会自动重试）。
- 相对 URI（`seg41.m4s`/`init.mp4?e=0`），自动跟随 playlist 所在 URL。

### 8.3 延迟

| 参数 | 典型值 | 直播端到端延迟（估算） |
| --- | --- | --- |
| segSeconds=2, segCount=6 | 默认 | ~3 段窗口，播放器起播约 4–7s |
| segSeconds=1, segCount=6 | 低延迟档 | ~3–5s（受 GOP 约束） |

低延迟建议在文档与样例中写清：`segSeconds` 不应小于 GOP 时长太多；
真正 <2s 需要 LL-HLS（v2）。

## 9. 错误与事件

| 场景 | 行为 |
| --- | --- |
| 监听失败（端口占用等） | Create 返回 NULL；`error(UI_HLS_E_LISTEN)` |
| OOM（深拷贝/段缓冲） | PushFrame 返回 0 / 丢段并 trace；`framesDrop++` |
| 帧无法解析 / 无 SPS/PPS | 丢帧；每流首次 `error(UI_HLS_E_FRAME)`，之后仅计数 |
| 客户端异常断开 | `clientClose`（正常路径，不算错误） |
| STOP 超时 | Destroy 超时后强制释放句柄，trace |

事件只在 GUI 线程投递，载荷定义在 `net_internal.h`（`NetEv` 按现网约定追加字段，
peer/path 定长拷贝）。

## 10. 关闭时序

```
GUI: UiHlsServer_Destroy
  ├─ InterlockedExchange(closed, 1)              ← 阻断新 PushFrame 入队
  ├─ 发 NET_CMD_HLS_STOP（附 stopped 事件句柄）
  ├─ alertable 等待 stopped（≤20s）
  │     IO 线程：关闭监听 socket、cancel 所有 ACCEPT/RECV/SEND、
  │               释放连接表、段环、muxer、NetHlsSrv 本体
  ├─ 自旋等 refcnt==0（在途 PushFrame 出清，带超时兜底）
  └─ free 句柄
```

- IO 线程上残留的 PUSH 命令按 id 查不到服务端 → 直接释放。
- `io_cleanup`（`UiNet_Destroy` 路径）走 `g_netHls.free_all` 兜底释放一切。
- 与网络层文档一致：**Destroy 顺序 HLS → UiNet**；回调内不得同步 Destroy。

## 11. 测试计划（`tests/net_hls_test.c`）

沿用现有测试程序风格（0CRT、自建断言、退出码 = 失败数），起真实 loopback 服务端，
用现有 `UiHttp` 客户端请求断言：

| 用例 | 断言 |
| --- | --- |
| 监听与 URL | `Port()` 非 0；`PlaylistUrl()` 格式正确 |
| 未起流 | `index.m3u8` → 503 |
| 首段就绪 | Push 一个最小 GOP（嵌入码流）→ playlist 200，含 `EXT-X-MAP`/`EXTINF`/`seg0.m4s` |
| 窗口滑动 | 推 N 段后 `MEDIA-SEQUENCE` 前移、窗口段数 ≤ segCount |
| 淘汰 404 | 推超过 retention 的段 → 最旧段 404 |
| 关键帧对齐 | 非关键帧不起段；段首样本带 sync flag |
| init 段 | `init.mp4` 200 且 ftyp/moov 结构合法（魔数断言） |
| 302/404/405/OPTIONS | 状态码与 `Allow`/CORS 头 |
| keep-alive | 同连接连发两个请求；空闲超时断开 |
| 慢客户端 | 不发已发数据的连接不影响其他客户端（配置小 `maxPendingBytes`） |
| 并发 Push | 两线程同时 PushFrame，帧数守恒、无崩溃 |
| 参数集变化 | epoch 递增、`EXT-X-MAP` URI 带 `?e=1` |
| 关闭 | Destroy 后 Port=0、句柄释放；期间 Push 返回 0 不崩 |

手测：嵌入小 H.264 码流由样例推送，用 `ffplay http://127.0.0.1:PORT/live/index.m3u8`
与浏览器 hls.js 页面播放；`ffprobe` 校验分片结构。

## 12. 样例（`samples/hls_server.c`）

- 内嵌一段小 H.264 Annex-B 码流（几十 KB，循环推送，模拟 30fps 时间轴）；
- 命令行：端口、`segSeconds`、CORS 开关；页参数直接进入运行；
- 运行中打印客户端数/段序号/内存占用；
- 为后续 DXGI 抓屏样例预留"编码器回调 = UiHlsServer_PushFrame"的接线位。

## 13. 里程碑

| 阶段 | 内容 | 验收 |
| --- | --- | --- |
| **M1** 骨架与分发 | 枚举/弱注册/句柄、AcceptEx + 请求解析 + 路由、段环（先存原始帧字节）、playlist 生成、302/404/405/OPTIONS、build 双注册 | `net_hls_test` HTTP 层用例全绿；未用 HLS 的 exe 体积零增长（字符串与 dumpbin 对拍） |
| **M2** fMP4 封装 | NAL 解析、SPS/PPS→avcC、init/moof/mdat、时间轴、关键帧切段、epoch 变化 | 嵌入码流端到端；ffprobe 结构合法；ffplay/VLC 正常播放；测试用例补全 |
| **M3** 样例与收尾 | `hls_server.c`、背压/超时/淘汰边界、trace、文档落盘（本节 + 网络层文档补一节） | 浏览器 hls.js 与 ffplay 双端播放；内存曲线稳定；全量回归 |

## 14. 风险与取舍

| 风险 | 对策 |
| --- | --- |
| 手写 fMP4 出错难定位 | 结构断言 + ffprobe/MP4Box 对拍；muxer 单独可测（喂合成 AU 输出可解析文件） |
| 浏览器兼容 | Safari 原生 HLS；Chrome/Firefox 需 hls.js（样例给一页）；CORS 头配齐 |
| 无鉴权暴露公网 | 文档警示：默认建议绑定 127.0.0.1/内网；token/防盗链 v2（查询串已预留） |
| 关键帧间隔不受控 | 编码侧建议 GOP=segSeconds；超 3× 段长时 trace 警告 |
| 分辨率中途变化 | epoch 机制 + `?e=N` 强制重拉 init；不做无缝转码 |
| 慢客户端拖垮 IO 线程 | 发送积压上限断连；段请求量小（秒级 1 个请求） |
| 体积/依赖 | 全部手写（无 ffmpeg/libav），弱注册保证未使用者零增长 |

## 15. 修订记录

| 日期 | 内容 |
| --- | --- |
| 2026-12-10 | 初版：四项产品决定确认（fMP4/CMAF、任意线程 PushFrame、单流、无鉴权+CORS），接口与里程碑定稿 |
