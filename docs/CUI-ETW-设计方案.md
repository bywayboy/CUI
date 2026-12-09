# CUI ETW 接入 IOCP 设计方案

`net/ui_etw.h` 在 IOCP 网络层之上提供"全系统进程启动/退出事件"能力。
回调与 HTTP/WS/UDP/File 一样在 **GUI 线程** 执行（alertable 等待期间 APC 归位）。

## 1. 为什么需要第二个线程

ETW 实时消费只有一种模型：`OpenTrace` + `ProcessTrace`，后者阻塞到会话结束。
若放进 IO 线程，整个 IOCP 泵（HTTP/WS/File 完成包）都会停摆。
因此每个 ETW 会话配一个**专用消费线程**，但该线程只做三件事：

1. 在经典回调里按 GUID + `Class.Type` 过滤进程事件；
2. 打包 `NetEtwPkt`（pid/parent/start/时间戳）；
3. `PostQueuedCompletionStatus` 回投 IOCP。

所有涉及 `UiNet` 的共享状态仍只由 IO 线程触碰，事件再走 `net_post`（APC）到 GUI，
与其余模块完全一致。

## 2. 会话

- 只使用系统唯一的 **NT Kernel Logger**：
  `StartTraceW("NT Kernel Logger", EnableFlags=EVENT_TRACE_FLAG_PROCESS)`；
- 返回 `ERROR_ALREADY_EXISTS`（183）时转为"搭车"：只 `OpenTrace` 消费，
  退出时**不停**别人建的会话；并查询 `EnableFlags`，对方没开进程事件则报错；
- `opt.ownStop=1` 时允许先停掉既有会话再按本进程标志重建；
- KLogger 全系统唯一，`UiEtw_Open` 同时只允许一个（进程内第二份报
  `UI_NET_E_LIMIT`），跨进程通过 183 共存；
- 需要管理员：`StartTrace` 失败（5/1314）经 `error` 回调报告
  `UI_NET_E_ETW` + "need administrator rights"。

## 3. 线程与关闭时序

```
GUI 线程                 IO 线程                        ETW 消费线程
UiEtw_Open ─cmd─> StartTrace + CreateThread ────────> OpenTrace -> opened
                                                        SetEvent -> post OPENED -> ProcessTrace
                GQCS 收到 NET_OP_ETW_EVENT
                转 NetEv -> APC ──> proc/opened/error 回调
UiEtw_Close ─cmd─> running=0
                  WaitForSingleObject(opened)      // 防 OpenTrace 未完成的竞态
                  ControlTrace(STOP)（自建时）
                  CloseTrace                       // 解除 ProcessTrace 阻塞
                  join 消费线程
```

- 原 GameParty 实现中 `EtwStop` 可能在 `OpenTrace` 完成前跳过 `CloseTrace`，
  导致 `ProcessTrace` 永久阻塞；这里用 `opened` 握手事件修复；
- `io_cleanup` 先 `cancel_all`（join 线程）再排空完成包，保证队列收敛；
- join 超时（病态）时选择泄漏该会话而不 free，避免消费线程使用已释放内存。

## 4. 事件与解析

- 经典 Process 事件 GUID `{3D6FA8D0-FE05-11D0-9DDA-00C04FD7BA7C}`，
  `Class.Type` 1=启动 2=退出；
- PID 取 `MofData[8]`（x64 布局），`MofData[12]` 为父 PID（仅启动事件有效）；
  不用 `Header.ProcessId`——启动事件里它是父进程；长度不足 12 时退回 Header；
- 时间戳取 `Header.TimeStamp`（FILETIME 100ns）。

## 5. 公共 API

```c
typedef struct UiEtwProc {
    uint32_t pid, parentPid;   /* parent 仅启动事件 */
    int      start;
    uint64_t time100ns;
} UiEtwProc;

typedef struct UiEtwCallbacks {
    void (*opened)(void *user, int mode, int attached);
    void (*proc)(void *user, const UiEtwProc *p);
    void (*error)(void *user, int err, const char *msg);   /* 终态 */
} UiEtwCallbacks;

void *UiEtw_Open(UiNet*, const UiEtwOptions*, const UiEtwCallbacks*, void *user);
void  UiEtw_Close(void *h);
int   UiEtw_State(void *h);   /* 0 待打开 1 就绪 2 失败 3 已关闭 */
```

`opened` 总是先于 `proc`；会话被宿主停止（搭车场景）或 `OpenTrace` 失败时
收到 `error`，IO 线程随即收掉会话，用户可重新 `UiEtw_Open`。

## 6. 代价与限制

| 项 | 说明 |
|---|---|
| 线程 | 多一个消费线程，仅会话存在期间 |
| 权限 | 需要管理员，否则明确报错而非静默零事件 |
| 全局资源 | KLogger 唯一；搭车依赖宿主的 EnableFlags |
| 事件丢失 | 逐事件 `NetOp` 堆块 + APC；极端 churn 有 `dropped` 计数，不保证零丢 |
| 架构 | PID 偏移按 x64 经典布局，不支持 x86/ARM64 |
| 体积 | `net_etw.obj` 弱注册可剥离；`cui_net.exe` 170496B（+512B 接线分支） |

## 7. 验证

- `bin\cui_etw_test.exe`（管理员）：18 项断言全过——会话建立、回调线程、
  子进程 start/stop、父 PID、关闭重开、带活动会话销毁；无权限时打印 skip 并退出 0；
- `bin\cui_procevents.exe`（管理员）：实时打印 `[start]/[stop]`，启动事件附进程名；
- 回归：`cui_file_test` 38/38、`cui_net_test` 1094/1094；
- 剥离：`cui_net.exe` / `cui_demo.exe` 中无 `NT Kernel Logger` 字符串。
