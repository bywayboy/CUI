# CUI 文件读取与监控设计方案

> 状态：已实现
> 关联：`src/net/ui_file.h`（新增）、`src/net/net_file.c`（新增）、
> `src/net/net_internal.h`（扩展命令/事件/完成包区间与弱注册表）、
> `src/net/ui_net.c` / `src/net/net_tcp.c`（区间派发）、
> `samples/filetail.c`（演示）、`tests/file_test.c`（测试）
> 前置：`docs/CUI-网络层-设计方案.md`（IOCP + APC 归位模型）

## 1. 目标与非目标

在既有 `UiNet`（单 IO 线程 + IOCP + APC 归位）之上补一个**文件句柄能力**：

| 能力 | 说明 |
| --- | --- |
| 打开 | 指定路径，默认从文件头定位，可选从文件尾 |
| 读取 | 拉模式 `UiFile_Read`，按字节预算增量读取，事件携带绝对偏移 |
| 定位 | `UiFile_Seek`，丢弃在途读取，从新位置继续 |
| 监控 | `UiFile_Watch`（或打开选项），文件变化时自动增量读取并通知 |
| 透明换文件 | 删除/改名重建后只收到 `changed(REPLACED)`，用户无需关闭重开 |

非目标：

- 不提供写入 API（写入请另开句柄；监控对写入方无要求）；
- 不做目录树递归监控（只盯目标文件所在的**一级目录**）；
- 不做跨平台抽象（`ReadDirectoryChangesW` 是 Windows 方案）；
- 不内置轮询兜底（见 §7「代价与边界」）。

## 2. 线程模型与不变量

完全复用网络层的三条不变量：

1. `UiNet` / `UiFileH` 只在 GUI 线程读写；
2. `NetFile` / `NetFileWatch` / 文件句柄只在 IO 线程读写；
3. 句柄命令经 SLIST + `PostQueuedCompletionStatus` 进 IO 线程，结果经
   `NetEv` + `QueueUserAPC` 归位到 GUI 线程。

因此回调执行条件与网络层完全一致：GUI 线程必须进入 alertable 等待
（`UiApp_Run` 已内置；自建循环用 `MsgWaitForMultipleObjectsEx(..., MWMO_ALERTABLE)`）。
回调里禁止 `UiNet_Destroy`，可以 `UiFile_Close`。

## 3. 模块定位与可剥离性

文件能力不能因为网络层存在就钉进所有可执行文件。沿用 UDP 的**弱注册表**：

```c
typedef struct NetFileVtbl {
    void (*on_cmd)(NetIo *io, NetCmd *c);
    void (*cmd_free)(NetCmd *c);
    void (*on_completion)(NetIo *io, NetOp *op, DWORD bytes, DWORD st);
    void (*cleanup_op)(NetOp *op);
    void (*cancel_all)(NetIo *io);
    void (*free_all)(NetIo *io);
    int  (*gui_dispatch)(UiNet *net, NetEv *ev);
} NetFileVtbl;

extern NetFileVtbl g_netFile;   /* 零初始化即"未安装" */
```

- `g_netFile` 定义在 `ui_net.c`（必须），`net_file.c` 在首个 `UiFile_Open` 时逐项赋值；
- 通用层所有入口都先判空：未使用文件能力的应用，`net_file.obj` 不被引用，
  `/Gy + /OPT:REF` 会把整个 COMDAT 剔除，只留下 `ui_net.obj` 里 7 个空指针字段；
- 不用 `static const` vtable，避免 `.rdata` 引用把函数钉进非用户程序。

## 4. 监控机制：为什么必须看父目录

Windows 没有"监听单个文件"的内核原语。唯一可靠方案是
`ReadDirectoryChangesW` 监控**父目录**，再按文件名过滤：

```
NetFileWatch（每个目录一份，refs 共享）
  HANDLE dir   FILE_LIST_DIRECTORY + FILE_FLAG_BACKUP_SEMANTICS + FILE_FLAG_OVERLAPPED
  NetOp  op    64KB 缓冲，ReadDirectoryChangesW( subtree=FALSE,
               LAST_WRITE|SIZE|FILE_NAME|CREATION ) 常驻在途
```

一次通知到达后的处理顺序（**先重挂、后对账**）：

1. 从完成包缓冲里解析 `FILE_NOTIFY_INFORMATION` 链，按名字匹配本目录下的 `NetFile`，
   去重后得到待对账列表；
2. 立即用同一个 `NetOp` 重新挂起 `ReadDirectoryChangesW`（把漏窗口压到微秒级）；
3. 对每个待对账文件执行 §6 的对账流程。

溢出（`STATUS_NOTIFY_ENUM_DIR`，缓冲不够）时：重挂后对**该目录下所有** `NetFile`
做一次全量对账，并在 `lifecycle=1` 时追加 `RESYNC` 标志。由于对账不依赖通知内容
（见 §6 只信文件大小与身份），溢出不会丢数据。

多文件共享：同一目录只开一个 `dir` 句柄；打开第二个文件时 `refs++` 复用，
最后一个句柄关闭时 `CancelIoEx + CloseHandle` 并释放 watcher。

## 5. 状态与完成包

### 5.1 新增区间（必须带 LAST 哨兵，通用层按区间判定）

| 区间 | 成员 |
| --- | --- |
| `NET_CMD_FILE_OPEN/CLOSE/READ/SEEK/WATCH` | 命令，排在 `NET_CMD_UDP_LAST` 之后 |
| `NET_EV_FILE_OPENED/DATA/CHANGED/ERROR` | 事件，排在 `NET_EV_UDP_LAST` 之后 |
| `NET_OP_FILE_READ/NOTIFY` | 完成包，排在 `NET_OP_UDP_LAST` 之后 |

派发点共五处，全部在既有的 UDP 分支旁加一条对称分支：

- `net_io_on_completion`（`net_tcp.c`）：FILE 区间必须在 `op->kind >= NET_OP_SRV_ACCEPT`
  之前判掉（SRV 判定是开区间）；
- `io_handle_cmd` default 分支、`cmd_free_`、`gui_dispatch_`、`io_cleanup` 的抽取循环。

### 5.2 NetOp / NetIo 扩展

```c
struct NetOp    { ... NetFile *file; NetFileWatch *fwatch; };   /* 文件读 / 目录通知 */
struct NetIo    { ... NetFile *files; NetFileWatch *watches; };
struct NetTimer { ... }                                          /* 不需要：见 §6.4 */
struct UiNet    { ... UiFileH *fileList; };
```

### 5.3 事件载荷

| 事件 | `ev->p` | 说明 |
| --- | --- | --- |
| `FILE_OPENED` | `NetFileChange{ size, flags }` | 打开成功 |
| `FILE_CHANGED` | `NetFileChange{ size, flags }` | flags 见 §8 `UI_FILE_F_*` |
| `FILE_DATA` | `NetFileMsg{ offset, len, data[] }` | `len=0` 表示拉模式已到当前末尾 |
| `FILE_ERROR` | NULL | `ev->code` = `UiNetErr`，`ev->reason` 原因为文本 |

`net_ev_free` 对 FILE 整族统一 `free(ev->p)`（ERROR 的 `p` 为 NULL）。

## 6. 对账算法（核心）

### 6.1 只信两样东西

通知里除了"该文件有动静"之外**一字节都不信**。真正的状态由对账决定：

```c
nh = CreateFileW(path, GENERIC_READ, SHARE_READ|WRITE|DELETE, OPEN_EXISTING,
                 FILE_FLAG_OVERLAPPED | FILE_FLAG_SEQUENTIAL_SCAN);
if (失败) { 文件消失分支（§6.5）; return; }
GetFileInformationByHandle(nh) -> volume serial + file index
GetFileSizeEx(nh)              -> newSize
```

- `FILE_SHARE_DELETE` 是本方案能"透明换文件"的前提：删除/改名时旧句柄不挡路；
- `FILE_FLAG_OVERLAPPED` 让新句柄可直接接管作为数据句柄，不必二次打开。

### 6.2 三种对账结果

| 条件 | 处理 |
| --- | --- |
| 身份相同（volume+index 相等）且 `newSize == size` | 无变化，关掉 `nh` |
| 身份相同且 `newSize > size` | 更新 `size`，`changed(APPEND)`，泵读 |
| 身份相同且 `newSize < size` | copytruncate 轮转：`readPos=0`，`changed(TRUNCATED)`，从头上重新读 |
| 身份不同 | 换文件：走 §6.3 |

### 6.3 换文件不丢尾巴（延迟切换）

目录通知只能告诉我们"出现了新文件"，此刻旧文件往往还有已写未读的尾巴。
直接切换会丢日志尾部，所以替换是**延迟**的：

1. 记录 `replacing=1` 和新句柄/身份/大小（`newH/newVol/newIdx/newSize`）；
2. 先把旧句柄读到 `readPos >= size`（沿用普通泵读路径，尾字节照常以 `DATA` 送达）；
3. 读完成回调里检测到 `replacing && readPos >= size` 才真正切换：
   `CloseHandle(旧)`、接管新句柄、`readPos=0`、`size=newSize`、`changed(REPLACED)`、泵读新文件。

期间若有新通知，对账会再次触发，但 `replacing=1` 时只更新 `newSize`，不重复切换。

### 6.4 不需要去抖定时器

网络层的 `UiNet` 定时器这里**完全不用**：

- 通知是"脏标记"，真正的读取由 `readPos < size` 驱动，天然合并突发写入；
- 换文件的解码基于延迟切换（§6.3），不依赖时间窗口；
- 溢出走全量对账，不依赖时间窗口。

少一个定时器 owner 类型，就少一处 `io_run_timers`/`io_timer_fire` 的分支。

### 6.5 文件消失

`CreateFileW` 返回 `ERROR_FILE_NOT_FOUND` / `ERROR_PATH_NOT_FOUND`：

- **保留旧句柄**（文件已删，但内容还读得到），`readPos` 不动，watcher 继续转；
- `lifecycle=1` 时首次消失发一次 `changed(GONE, 0)`；
- 目录里再次出现同名文件时，对账走"身份不同"或 `gone` 分支，发 `changed(REPLACED)`。
  用户视角仍是"一条 changed"，不需要关闭重开。

### 6.6 读取泵

```
f_pump_(f):
  while (!dead && !reading && readPos < size):
      want = min(chunk, size - readPos)；拉模式再按 pullLeft 截断
      投递 ReadFile(ov.Offset=readPos, want)；return
  pull 结束标记（拉模式且本轮 0 字节才发 DATA(len=0)）
```

- 单文件同时只有 1 个在途读，完成回调再续下一个；
- 完成回调先 `GetFileSizeEx` 刷新 `size`，既能继续追增长，也能发现截断；
- 读失败（`ERROR_OPERATION_ABORTED` 除外）直接触发对账，由对账决定截断/换文件。

## 7. 代价与边界

| 项 | 代价 | 说明 |
| --- | --- | --- |
| 目录句柄 | 每目录 1 个句柄 + 64KB 通知缓冲 | 同目录多文件共享 |
| 文件句柄 | 每文件 1 个（换文件瞬间 2 个） | `SHARE_DELETE`，不阻塞轮转方 |
| 对账 | 每次通知 1 次 `CreateFileW + 查询` | 微秒级；不轮询、不扫描目录 |
| 删除未重开 | 旧句柄持续占用磁盘空间 | Windows 语义；`UiFile_Close` 立即释放 |
| 身份判定 | NTFS 可靠；FAT/部分网络盘可能快速复用索引 | 复用索引时按"同文件 + 大小变化"处理，至少不丢数据 |
| 通知延迟 | 等于系统文件通知延迟（通常毫秒级） | 无轮询间隔参数可调 |
| 目录噪声 | 同目录其它文件的写也会唤醒对账 | 按文件名过滤，未命中直接丢弃 |
| 路径 | API 收 UTF-8，内部转 UTF-16；监控名比较 ASCII 大小写不敏感 | 非 ASCII 文件名按精确匹配 |
| 快速连续轮转 | 只有最后一次替换的旧文件尾巴能被完整读完 | 中间代文件需另开句柄补读（文档明确不做） |

## 8. 公开 API

```c
enum {
    UI_FILE_F_APPEND    = 1 << 0,  /* 文件增长 */
    UI_FILE_F_TRUNCATED = 1 << 1,  /* 同文件被截断，已从头重读 */
    UI_FILE_F_REPLACED  = 1 << 2,  /* 删除/改名重建，已切到新文件 */
    UI_FILE_F_GONE      = 1 << 3,  /* 文件消失（句柄仍持有） */
    UI_FILE_F_RESYNC    = 1 << 4   /* 通知溢出，已按大小全量对账 */
};

typedef struct UiFileCallbacks {
    void (*opened)(void *user, uint64_t size);
    void (*data)(void *user, const void *buf, int len, uint64_t offset);
    void (*changed)(void *user, int flags, uint64_t size);
    void (*error)(void *user, int err, const char *msg);
} UiFileCallbacks;

typedef struct UiFileOptions {
    int fromEnd;    /* 1=定位到文件尾，只关注之后追加 */
    int watch;      /* 1=打开即监控（默认 0，可用 UiFile_Watch 后开） */
    int chunk;      /* 单次读取上限，默认 64KB，夹在 4KB..1MB */
    int lifecycle;  /* 1=报告 GONE/RESYNC（默认 0，只发数据类事件） */
} UiFileOptions;

void *UiFile_Open(UiNet *net, const char *path, const UiFileOptions *opt,
                  const UiFileCallbacks *cb, void *user);
int   UiFile_Read(void *h, int maxBytes);     /* 拉模式：最多读 maxBytes（0=chunk） */
int   UiFile_Seek(void *h, uint64_t offset);  /* 丢弃在途读，从 offset 继续 */
int   UiFile_Watch(void *h, int enable);      /* 运行期开关监控 */
void  UiFile_Close(void *h);                  /* 幂等；返回后不再回调 */
int   UiFile_State(void *h);                  /* 0 待打开 1 就绪 2 失败 3 已关闭 */
```

事件顺序约定：**先 `changed` 后 `data`**（一个通知批次内）；拉模式读完当前可用
字节后补一个 `data(len=0, offset=readPos)` 作为"到末尾"标记；`error` 是终态。

## 9. 构建与验证

- `build.mk`：`CORE_OBJS` 加 `net_file.obj`；新增 `cui_filetail.exe`（CONSOLE）、
  `cui_file_test.exe`（CONSOLE）规则；`CMakeLists.txt` 的 `cui_src(...)` 加 `net_file`；
  `samples/CMakeLists.txt` / `tests/CMakeLists.txt` 注册目标与 CTest。
- 测试 `tests/file_test.c`：临时目录内完成
  打开 → 追加（DATA/APPEND）→ 截断（TRUNCATED + 从头 DATA）→
  删除重建（REPLACED + 新内容）→ `Seek(0)+Read`（拉模式）→ 关闭清理；
  每步用 `MsgWaitForMultipleObjectsEx(MWMO_ALERTABLE)` 等待，5s 硬超时。
- 演示 `samples/filetail.c`：`--demo` 自造日志（定时追加 + 每 10 行改名重建），
  控制台实时打印 `DATA/CHANGED`，用于直观看轮转透明性；带路径参数时只跟该文件。
- 剥离验证：`bin\cui_demo.exe` 等不调用 `UiFile_*` 的程序里不应出现
  `net_file` 的符号/字符串，且体积与改动前持平（±1KB）。
