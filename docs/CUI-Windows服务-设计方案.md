# CUI Windows 服务开发方案

CUI 可以作为纯网络型 Windows 服务的完整技术栈：IOCP 网络层（HTTP/HTTPS、
WS/WSS 客户端与服务端、Schannel TLS）、`UiTimer` 定时器、APC 回调模型，
0CRT 零依赖。本方案补齐服务落地所需的四块：

| 模块 | 文件 | 职责 |
|------|------|------|
| 日志 | `src/svc/svc_log.c` | 异步生产日志，目录选择、轮转、优雅关闭 |
| 宿主 | `src/svc/svc_host.c` | SCM 注册/安装/卸载、无窗口 alertable 事件循环 |
| 进程 | `src/svc/svc_process.c` | 子进程创建/监管，支持在登录用户桌面运行 UI 进程 |
| 进程池 | `src/svc/svc_pool.c` | 固定 worker 进程池，退出检测与自动重启 |

共享的 0CRT 宽字符/路径工具在 `src/svc/svc_util.c`。

## 1. 日志 (svc_log)

```c
SvcLogConfig cfg = {0};
cfg.serviceName = L"MyService";
cfg.dir = SVC_LOG_DIR_PROGRAMDATA;  /* 或 SVC_LOG_DIR_EXE / SVC_LOG_DIR_CUSTOM */
cfg.level = SVC_LOG_INFO;
cfg.maxBytes = 16 * 1024 * 1024;
cfg.maxFiles = 7;
SvcLog_Init(&cfg);

SvcLog_Write(SVC_LOG_INFO, "net", "listening on port %d", port);
SvcLog_Flush(2000);   /* 退出前确保落盘 */
SvcLog_Shutdown();
```

* 目录规则：
  * `SVC_LOG_DIR_EXE` → `<exe目录>\logs`
  * `SVC_LOG_DIR_PROGRAMDATA` → `%ProgramData%\<ServiceName>\logs`
  * `SVC_LOG_DIR_CUSTOM` → 指定目录
  * 目录创建失败且 `fallbackToExe=1` 时回退到 `<exe目录>\logs`
* 写入由后台线程完成（`WriteFile` 在锁外），调用方仅入队；队列满时丢弃
  并计数，不阻塞业务线程。
* 单文件超过 `maxBytes` 轮转为 `<base>-YYYYMMDD-HHMMSS.log`，只保留
  `maxFiles` 个。
* 行格式：`YYYY-MM-DD HH:MM:SS.mmm [LVL] [tag] message`。
* `console`/`debugOutput` 可同时输出到 stdout / OutputDebugString。

## 2. 宿主 (svc_host)

```c
static int  on_start(void *u);          /* 0 = 成功 */
static void on_stop(void *u, DWORD r);
static void on_tick(void *u, uint64_t ms);
static void on_session(void *u, DWORD event, DWORD sessionId);
static void on_power(void *u, DWORD event);

int wmain(int argc, wchar_t **argv) {
    SvcHostConfig cfg = {0};
    cfg.serviceName = L"MyService";
    cfg.displayName = L"My Service";
    cfg.onStart = on_start;
    cfg.onStop = on_stop;
    cfg.onTick = on_tick;
    cfg.tickMs = 1000;              /* 周期驱动池监管 */
    cfg.onSession = on_session;
    cfg.onPower = on_power;
    return SvcHost_Main(argc, argv, &cfg);
}
```

命令行约定：

| 参数 | 行为 |
|------|------|
| `install` | `CreateServiceW`（自启动、失败重启、`SERVICE_SID_TYPE_UNRESTRICTED`） |
| `uninstall` | 停止并 `DeleteService` |
| `query` | 打印当前状态 |
| `console` | 前台运行（调试）；双击启动自动转前台 |
| 无参数 | `StartServiceCtrlDispatcherW`；若不在 SCM 下调起则退化为 console |

主循环使用 `WaitForMultipleObjectsEx(..., bAlertable=TRUE)` 等待
stop/wake/`UiTimer` 句柄，因此：

* 可以在此线程创建 `UiNet` / `UiWsServer`，APC 回调直接在宿主线程执行；
* 可以 `SvcHost_Timer()` 拿到内嵌 `UiTimer` 安排定时任务；
* `SvcHost_Wake()` 从任意线程唤醒循环；
* 控制事件（STOP / SHUTDOWN / PRESHUTDOWN / SESSIONCHANGE / POWEREVENT）
  由控制线程入队，主循环串行派发。

## 3. 进程 (svc_process)

```c
SvcProcOptions o;
SvcProcOptions_Init(&o);
o.exe = L"C:\\App\\Worker.exe";
o.launch = SVC_PROC_ACTIVE_USER;   /* 登录用户桌面 */
int err;
SvcProc *p = SvcProc_Start(&o, &err);
```

启动模式：

* `SVC_PROC_CURRENT`：与宿主同会话，普通 `CreateProcessW`。
* `SVC_PROC_SESSION`：指定 `sessionId`。
* `SVC_PROC_ACTIVE_USER`：自动寻找活动会话（先
  `WTSGetActiveConsoleSessionId`，再 `WTSEnumerateSessions` 中 `WTSActive`）。

用户桌面启动流程（参照 WJClientService）：

1. 启用 `SeTcbPrivilege` / `SeAssignPrimaryTokenPrivilege` /
   `SeIncreaseQuotaPrivilege`；
2. `WTSQueryUserToken` 取会话用户令牌，优先使用 `TokenLinkedToken`（提权）；
3. `DuplicateTokenEx(TokenPrimary)`，可选 `TokenUIAccess`；
4. `CreateEnvironmentBlock`；
5. `CreateProcessAsUserW`，`lpDesktop = L"winsta0\\default"`；
6. `CREATE_SUSPENDED` 创建 → 挂入 Job（`KILL_ON_JOB_CLOSE`）→ `ResumeThread`。

Job 保证服务退出/崩溃时 worker 进程树一并终止；`SvcProc_Detach` 可解除
kill-on-close 后交出控制权。

## 4. 进程池 (svc_pool)

```c
SvcPoolOptions po;
SvcPoolOptions_Init(&po);
po.proc.exe = L"C:\\App\\Worker.exe";
po.proc.launch = SVC_PROC_ACTIVE_USER;
po.workers = 4;
po.restartDelayMs = 5000;
SvcPool *pool = SvcPool_Create(&po);
SvcPool_Start(pool);

/* 宿主 onTick 里驱动 */
SvcPool_Poll(pool);

SvcPool_Stop(pool, 5000);
SvcPool_Destroy(pool);
```

* `SvcPool_Poll` 检测退出、按延迟重启；`maxRestarts` 限制连续重启。
* 启动失败同样计入重启次数并延后重试，避免忙等。

worker 与服务的通信推荐 WebSocket（`ws://127.0.0.1:<port>`），
`UiWsServer` 在宿主线程即可回显/下发消息，无需管道。

## 5. 样例与测试

* `samples/service.c` → `bin\cui_service.exe`
  日志 + WS 回显服务器 + 心跳 + 可选工作进程池：
  ```
  set CUI_SVC_PORT=8899
  set CUI_SVC_CHILD=C:\Path\Worker.exe
  cui_service.exe install
  sc start CuiDemoService
  cui_service.exe console      REM 前台调试
  cui_service.exe uninstall
  ```
* `tests/svc_test.c` → `bin\cui_svc_test.exe`
  覆盖宽字符工具、路径拼接、日志写入/轮询落盘、子进程退出码、
  进程池退出回调。

## 6. 构建

`build.mk` 新增 `SVC_OBJS`、`{src\svc}` 编译规则与两个目标；链接额外需要
`wtsapi32.lib userenv.lib`。0CRT 校验同样覆盖新增可执行文件。
