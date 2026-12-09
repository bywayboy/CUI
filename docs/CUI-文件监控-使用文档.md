# CUI 文件监控 (UiFile) 使用文档

`net/ui_file.h` 在 IOCP 网络层之上提供"打开文件 + 增量读取 + 变化监控"的能力。
所有回调都在 **GUI 线程** 上、通过 alertable 等待期间投递的 APC 执行，
与 `UiHttp` 等网络接口的使用方式完全一致。

设计细节（目录监控、身份校验、透明换文件算法、代价表）见
`docs/CUI-文件监控-设计方案.md`，本文只讲怎么用。

---

## 1. 最小示例

```c
#include "net/ui_net.h"
#include "net/ui_file.h"

static void on_opened(void *u, uint64_t size)                       { /* 文件已打开, 已有 size 字节 */ }
static void on_data(void *u, const void *buf, int len, uint64_t off) {
    if (len == 0) { /* 拉模式: 已到达末尾, ASCII 位置 = off */ return; }
    /* buf[0..len) 是从 off 开始的增量内容, 可以直接追加到 UI */
}
static void on_changed(void *u, int flags, uint64_t size)           { /* flags 见 §3 */ }
static void on_error(void *u, int err, const char *msg)             { /* 致命错误: err 为 UI_NET_E_* */ }

static const UiFileCallbacks kCb = { on_opened, on_data, on_changed, on_error };

void demo(const char *path)
{
    UiNet *net = UiNet_Create(NULL);
    UiFileOptions opt;
    memset(&opt, 0, sizeof(opt));
    opt.watch = 1;        /* 自动增量读取 + 变化监控 */
    opt.lifecycle = 1;    /* 额外接收 GONE 通知 (可选) */

    void *h = UiFile_Open(net, path, &opt, &kCb, NULL);
    /* ... 进入 GUI 消息循环 ... */
    UiFile_Close(h);
    UiNet_Destroy(net);
}
```

`UiFile_Open` 立即返回句柄（可能还处于 pending 状态），真正的打开结果
通过 `opened` / `error` 回调异步送达。打开失败（路径不存在、是目录、被占用等）
会触发一次致命 `error`，此时 `UiFile_State(h) == 2`。

---

## 2. 模式：监控 (watch) 还是拉取 (pull)

| 模式 | 打开选项 | 行为 |
|---|---|---|
| 监控 | `opt.watch = 1` | 打开后自动把已有内容按块推送；之后每次检测到追加/截断/替换，自动继续推送。**无需调用 `UiFile_Read`。** |
| 拉取 | 默认 (`watch = 0`) | 只有调用 `UiFile_Read` 才会读取，读多少由调用方控制。 |

两种模式共享同一个读位置（`readPos`），`UiFile_Seek` 对两者都有效。

### 从文件尾打开

```c
opt.watch = 1;
opt.fromEnd = 1;     /* readPos = 当前文件末尾, 已有内容不推送 */
```

典型用途：`tail -f`。`opened` 回调仍会给出完整 `size`，方便先展示"已有 N 字节"。

---

## 3. 变化事件

`changed` 回调的 `flags` 是位掩码：

| 位 | 含义 | 触发时机 |
|---|---|---|
| `UI_FILE_F_APPEND` | 文件尾部增长 | 重新读取后确认有新数据 |
| `UI_FILE_F_TRUNCATED` | 文件被截断 | 新 size < 上次 size，`readPos` 归零重读 |
| `UI_FILE_F_REPLACED` | 文件被替换 | 删除重建 / 改名换文件：卷序列号或文件索引变化 |
| `UI_FILE_F_GONE` | 路径暂时不存在 | 仅当 `opt.lifecycle = 1`；**旧句柄保持可用**，等待重建 |
| `UI_FILE_F_RESYNC` | 通知缓冲溢出 | `ReadDirectoryChangesW` 溢出，对目录内所有被监控文件做一次完整对账 |

**事件顺序约定：先 `changed`，后 `data`。** 一次变化可能产生多条：

```
[changed] APPEND          -> 多块 data (每块 ≤ chunk 字节)
[changed] TRUNCATED       -> 从头重读的 data
[changed] REPLACED        -> 新文件的 data (从 offset 0 开始)
```

### 透明换文件（删除重建 / 日志轮转）

不需要用户关闭再打开。实现方式是：

1. 目录通知到达后，用 `GetFileInformationByHandle` + `GetFileSizeEx` 对账；
2. 发现身份变化时，**先把旧文件的尾部读完**（避免丢日志行）；
3. 再切换到新句柄、`readPos = 0`，推送 `REPLACED`，随后正常推送新内容。

轮转场景（写满改名 + 新建同名文件）下会看到 `APPEND ... GONE (可选) ... REPLACED`：

```
[changed] APPEND size=1024
...
[changed] GONE size=0
[changed] REPLACED size=0
[data] ...
```

不需要 `GONE` 时不要打开 `lifecycle`（默认关闭），用户只会看到 `REPLACED`，
对上层完全透明。

代价：旧文件在切换到新句柄之前不能放下句柄（要读完尾部），
所以如果旧文件末尾正在被大量写入，切换会被推迟到读完为止。
正常情况下延迟是一个读块（默认 64 KB），可忽略。

---

## 4. 拉模式 API

```c
UiFile_Read(h, maxBytes);   /* 请求最多 maxBytes 字节; maxBytes=0 表示不限 (受 chunk 上限) */
UiFile_Seek(h, offset);     /* 移动读位置; 若此时有在途读, 结果会被丢弃 */
int st = UiFile_State(h);   /* 0 pending, 1 ready, 2 failed, 3 closed */
```

拉模式下：

- `UiFile_Read` 按剩余预算分块读取，读满 `maxBytes` 停止；
- 到达文件末尾时有 **两种结果**：
  - 本次读到了数据但已耗尽 → 只推一次 `data(len>0)`，不推 EOF 标记；
  - 再要一次（预算没变、位置没动）→ 推一次 `data(len=0, offset=EOF)` 作为末尾标记；
- 想在末尾持续跟随，可以 `Read` 一次后打开 `UiFile_Watch(h, 1)`，
  也可以直接用 `watch = 1` 打开。

`UiFile_Watch(h, 1/0)` 可以在运行中开关监控；重复打开 `1` 是幂等的。

---

## 5. 错误处理

- `opened` / `error` 二者其一必然先到；
- `error` 中 `err` 为 `UI_NET_E_*`（如 `UI_NET_E_PARAM` 表示句柄参数非法 / 是目录）；
- `error` 回调**只针对致命错误**（打开失败、无法创建监控句柄）。运行中的可恢复异常
  （如目标目录整体消失）不会走 `error`，而是通过 `GONE` / `REPLACED` 表达；
- 致命错误后句柄状态变为 `2`，后续 `Read`/`Seek` 返回失败，需要 `Close`。

---

## 6. 生命周期与线程

- 句柄只能在同一 `UiNet` 上使用；`UiFile_Close` 之后不能再调用其它接口；
- `UiFile_Close` 是异步的：内部会 `CancelIoEx` 并等待在途读完成，然后释放。
  已提交但尚未派发的回调（例如同一轮 pump 里最后一块 data）**可能仍会在 Close 后
  到达**，回调实现里要容忍 `user` 对象仍存在；
- `UiNet_Destroy` 会自动关闭所有句柄；如果先 `Destroy` 再 `Close` 句柄是不合法的，
  顺序应为：所有 `UiFile_Close` → `UiNet_Destroy`；
- 监控用的目录句柄按 **父目录共享**：同一目录下监控多个文件时只开一个
  `ReadDirectoryChangesW`，`UiFile_Close` 会做引用计数，最后一个关闭才释放。

---

## 7. 构建期剥离

`net_file.obj` 与 `net_udp.obj` 一样是弱注册模块：只有引用了 `UiFile_*`
符号的程序才会把 `net_file.obj` 链进来。不使用的程序（如 `cui_demo.exe`）二进制
大小不变。验证方法见 `build.mk` 中 `cui_filetail` / `cui_file_test` 的链接规则，
以及设计文档 §"构建期剥离"。

---

## 8. 测试与演示

```bat
build.cmd                          :: 完整构建, 产出 bin\cui_file_test.exe / bin\cui_filetail.exe
bin\cui_file_test.exe              :: headless 断言 (38 项), 退出码 0 = 全通过
bin\cui_filetail.exe --demo        :: 自造日志, 每 300ms 追加一行, 每 10 行轮转一次
bin\cui_filetail.exe <path>        :: 跟随任意文件 (Ctrl+C 退出)
```

`--demo` 输出示例（轮转处会看到 GONE + REPLACED）：

```
[demo] watching C:\Users\...\Temp\cui_filetail_demo.log
[opened] size=25
[data] +25B @0
line 001 tick=637402657
[changed] APPEND size=50
[data] +25B @25
line 002 tick=637402954
...
[changed] APPEND size=250
[changed] GONE size=0
[changed] REPLACED size=0
[data] +25B @0
line 011 tick=...
...
[summary] data=750B events=30 changed=32 replaced=2
```

测试覆盖：打开 / 从尾打开 / 追加 / 截断 / 删除重建（REPLACED）/
拉模式 Read + EOF 标记 / Seek / 打开目录报错，共 38 项断言。

---

## 9. 选项与常量

```c
typedef struct UiFileOptions {
    int fromEnd;    /* 打开位置: 1 = 文件末尾, 默认 0 = 文件头 */
    int watch;      /* 1 = 自动增量读取 + 监控 */
    int chunk;      /* 读块大小, 0 = 默认 64 KB; 范围 4 KB ~ 1 MB */
    int lifecycle;  /* 1 = 额外发送 GONE 通知 (默认关) */
} UiFileOptions;
```

| 内部常量 | 值 | 说明 |
|---|---|---|
| `FILE_CHUNK_DEF` | 65536 | 默认读块 |
| `FILE_NOTIFY_CAP` | 65536 | 目录通知缓冲; 溢出发 `RESYNC` |
| `FILE_READ_FAIL_MAX` | 4 | 连续读失败上限, 超过后转 GONE/等待重建 |

---

## 10. 已知限制

- **单个文件**：一个句柄只监控一个文件；多文件请开多个句柄（同目录共享一个监控）；
- **父目录必须存在**：监控打开时要求目标文件的父目录存在；目录被删无法感知文件重建；
- **不是事件流**：`ReadDirectoryChangesW` 的通知只当作"脏标记"，真实差异靠
  `GetFileInformationByHandle` 对账；因此对"原地修改中间字节"这类操作只能感知 size 变化；
- **无法区分同名替换的写入者**：只能依据身份（卷序列号 + 文件索引）判断是否换了文件；
- 大文件从头打开会立即把已有内容全部推送（watch 模式），注意首屏流量。
