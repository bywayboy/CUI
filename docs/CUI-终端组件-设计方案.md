# CUI 终端组件设计方案

> 状态：已实现（M1–M3，2026-12-11 按本设计重写落地）
> 目标：在 0CRT、0 第三方依赖约束下，为 CUI 增加「字符网格终端显示控件」，
> 并给出本地 ConPTY 后端的最小接线。前端与后端分离，前端不绑定任何进程模型。
> 关联：`src/ui/ui_scroll.*`、`src/ui/ui_ime.*`、`src/edit.*`、`src/gfx/gfx.h`、
> `src/svc/svc_process.c`（CreateProcess 先例）、`docs/CUI-网络层-设计方案.md`
> 参考：`xtermjs/xterm.js` 的 Buffer / EscapeSequenceParser / 渲染设计，取舍见 §12
>
> 落地时相对初稿有三处改动，§2 已按实现改写，原因见 §12 末尾「重写记录」：
> 行号改成绝对行号、去掉 `combined` 稀疏组合字符、绘制改逐 cell 定位。

## 1. 目标与非目标

### 1.1 目标

| 能力 | 说明 |
| --- | --- |
| 固定网格显示 | 等宽字体，`cols × rows` 字符单元；CJK 宽字符与代理对按列处理 |
| 文本属性 | SGR 前景/背景、粗体/暗色/斜体/下划线/反显/闪烁/隐藏，主题色可映射 |
| VT 解析 | 常用 CSI / OSC / ESC 序列，覆盖普通命令输出与 vim/htop 类全屏程序的最小集 |
| 回滚 | scrollback 环形缓冲（默认 2000 行），滚轮/滚动条回看；跟随底部时可自动滚动 |
| 输入 | 键盘/功能键序列映射、UTF-8 输出、IME 中文、剪贴板粘贴（含 bracketed paste） |
| 选区 | 鼠标拖选（跨行）、双击选词、复制为 `CF_UNICODETEXT` |
| 本地后端 | ConPTY 启动进程、读写、窗口尺寸变化同步；回调归位 GUI 线程 |
| 测试 | VT 状态机与网格纯函数 headless 断言，样例跑本地 shell |

### 1.2 非目标（v1 明确不做）

- **xterm 全兼容**：DCS / APC / Sixel / 图片协议 / 完整 DEC 私有模式不实现；未知序列一律安全忽略。
- **GPU 自定义字形渲染**：沿用 `Gfx_Text`（Direct2D + DirectWrite，ULW 回退走同一抽象），不写字体 shader。
- **终端复用器**：不内置 tab/分屏/session 管理；应用可自行开多个 `UiTerm`。
- **SSH / 远程协议**：不作为组件职责；远程字节流由应用经 `UiWs`/`UiNet` 喂入 `UiTerm_Feed`。
- **撤销历史**：终端输出/输入历史不可撤销；选区复制除外。
- **辅助功能自动化 / 屏幕阅读器 UIA**：v1 不接。

### 1.3 已确认的技术决定

1. **前端纯字节流驱动**：`UiTerm_Feed(bytes, len)` 是唯一内容入口，
   `UiTerm_SetInputHandler(fn, user)` 是唯一输入出口。前端不知道 PTY、管道或 socket。
2. **Feed 只在 GUI 线程调用**：后端读线程必须像 `UiNet` 一样用 APC / `PostMessage`
   归位后再 Feed；组件内部因此不需要锁，符合现有「App 侧零锁」惯例。
3. **VT 状态机纯函数化**：解析结果与 Gfx/窗口无关，headless 直接喂字节断言网格、
   属性与光标位置；不连终端也能测。
4. **复用 `UiScrollView` 而非 `UiTextArea`**：只借用视口、裁剪、滚轮、滚动条与惯性；
   文本布局必须自写——代码编辑器是软换行变高模型，终端是固定行网格。
5. **IME 走 `UiEdit` 代理**：与 `UiTextArea` 同一条路径，避免 `UiIme_SetFocus(NULL)`
   导致中文无法上屏；终端的输入行只是一段待发送缓冲，不做行编辑历史。
6. **内存统一 `HeapAlloc(GetProcessHeap(), ...)`**，与 `ui_textarea.c`/`ui_code_edit.c` 一致；
   不引入 CRT、STL、`new`。
7. **脏区节流**：Feed 的字节先入缓冲，帧开始按预算 drain；绘制中不做大批量解析，
   `WM_PAINT` 内不 `InvalidateRect`，只登记动画脏区。
8. **参考 xterm.js 的两处核心设计**（详见 §12）：cell 用固定 stride 的紧凑数组
   （不做稀疏附加数据，见 §2.1）；VT 解析用表驱动状态机 + handler 表，
   协议与语义彻底分离。
9. **ConPTY 下 resize 不 reflow**：Windows ConPTY 会按自己的行列数重绘整屏，
   我们只同步 PTY 尺寸并补/裁空行；reflow 只用于无 PTY 的回放/纯显示场景。

## 2. 数据模型

### 2.1 字符单元与行

照 xterm.js `BufferLine` 的做法，cell 不用逐字段 struct，而是每行一块
`uint32_t[]`，固定 3 个 slot（借鉴其 `CELL_INDICES = 3`）：

```
slot 0 CONTENT : wchar(16) | attr(8) | width(2)
slot 1 FG      : 0xAARRGGBB
slot 2 BG      : 0xAARRGGBB
```

- `CONTENT`：项目文本是 UTF-16，不能直接塞 21 位 codepoint；改为
  `wchar(16) | attr(8) | width(2)`，代理对拆成两个 16 位码元存入
  两个 slot（首 `width=2`，次 `width=0`），绘制时按连续 cell 拼回 UTF-8。
- `attr` 只有 7 个有效位（bold/dim/italic/underline/blink/reverse/conceal）。
  256 色与 true color 直接吃进 `FG/BG` 的 24 位色值，**不另设扩展属性数组**：
  属性位宽预算够用，多一层稀疏数组等于给最常见的彩色输出加一次间接寻址。
- **不做 `combined` 稀疏组合字符**（初稿有，落地去掉）。理由：`Gfx_Text` 走
  DirectWrite，把基础字符与组合字符拼成一段 UTF-8 交给它排版即可，单独存一份
  稀疏数组只在自绘字形时才有收益；而稀疏数组一旦引入，每处写 cell 都要维护
  它的存活期，是纯粹的风险面。
- `width`：1 = 窄，2 = CJK/全角，0 = 宽字符的续 cell。
  所有插入/删除/替换/缩窄操作都要修补宽字符边界（否则会把一个字形劈成两半）。
- 宽度判定用静态东亚宽度区间表（0CRT 下无 ICU），按 Unicode 版本可整体替换；
  拿不准时按 1 列处理，宁可留白也不错误换行。
- `TermLine`：`uint32_t *cell`（stride = 3*cols）+ `cols` + `dirty` + `wrapped`。
  改列数时**新分配 + 逐 cell 搬运后释放旧块**，不做原地 `HeapReAlloc`：
  缩列分支一旦沿用旧 `cols` 回写就会越界写坏相邻堆块（这一版真踩过，见
  §12「重写记录」）。不缓存整行文本串——逐 cell 绘制用不上，缓存只会多一份
  要手工失效的状态。

### 2.2 网格、备用屏与 scrollback

**scrollback 与视口行放在同一个环形数组**里，用绝对行号开窗，而不是维护两个
独立容器：

```
lines : TermLine*[]           -- 环形, 容量 rows + scrollback（默认 2000）
base  : 最旧一行的绝对行号    -- 淘汰行时自增, 永不回退
count : 当前行数 (<= cap)
cursorAbs / cursorCol         -- 光标绝对行号、列
```

不变量（逐条写进断言）：

```
有效行区间        [base, base + count)
光标在缓冲内      base <= cursorAbs < base + count
视口首行          topAbs = base + (int)(offset / lineH)
0 <= offset <= max(0, contentH - inner.h)
count <= cap = rows + scrollback
```

- **绝对行号而非「相对 head 的索引」**：淘汰行会让所有相对索引同时偏移，
  极易出现「一加一减抵消」式的隐式约定；绝对行号只在 `base` 自增时统一平移，
  定位永远直观。`UiTerm_CellAt(t, absRow, col, &cell)` 的 `absRow` 就是绝对行号，
  测试据此断言，不受淘汰影响。
- **滚动不搬行**：换行只移动 `base`（淘汰最旧行时自增），绝不 memmove 行数组。
  视口位置交由 `UiScrollView.offset` 单独维护，与行号解耦。
- **新输出到达**：`needBottom` 置位，下一帧把 `offset` 夹到底部；用户滚上去后
  再来的输出只记录 `hasNewOutput`，右下角提示「有新输出」，不抢走阅读位置。
- **两个 Buffer**：normal 带 scrollback，alt（`?1049h/l`）不带 scrollback。
  切换时各自保存/恢复光标，alt 内容退出即丢弃。
- **resize**：ConPTY 模式直接补/裁空行并同步 PTY 尺寸，不做 reflow；
  列数变化时每行按新宽度重新分配，末列被截断的宽字符退化为窄字符。
  只有纯显示/回放模式才需要 reflow——按 `wrapped` 收集 wrap 链，反向复制 cell，
  批量插入新行。宽字符跨行处要补一个空 cell。
- **marker（可选，M4）**：若以后加搜索/链接高亮，行引用必须监听 trim/insert/delete
  事件同步绝对索引，否则历史一滚动就失效（xterm.js 用 `onTrim/onInsert/onDelete`）。


### 2.3 光标与解析状态

- 光标：`row/col`（0 基）、`visible`、`shape`（block/underline/bar）、blink 相位。
- 保存态：`ESC 7` / `ESC 8` 单槽；`CSI s/u` 不实现。
- 模式：`autoWrap`（默认开）、`insert`（`CSI @`）、`origin`、`bracketedPaste`
  （`?2004h/l`）、`altScreen`（`?1049h/l`）、`cursorKey`（`?1h/l`，决定方向键序列）。
- 属性暂存：当前 SGR、最后一次前景/背景颜色（256 色/RGB 扩展）；`savedX/savedY`
  为 `ESC 7/8` 单槽。
- `tabs[]`：位图式制表位（默认每 8 列），`nextStop/prevStop` 供 `TAB`/`BS` 使用；
  resize 时按新列数重建。
- pending wrap：写到最后一列后不立即换行，下一个可打印字符触发换行；
  光标停在该列的「待换行」标记必须跨帧保留（xterm.js 同样由 InputHandler 维护）。

## 3. VT 解析范围

照 xterm.js `EscapeSequenceParser` 做成**表驱动状态机**，不在主循环里堆 if/else：

```
index = (state << 8) | normalized_byte      -- byte >= 0xA0 归为 0xA0
value = action | (next_state << 8)          -- uint16 表项
```

- 状态：`ground / escapeIntermediate / csiEntry / csiParam / csiIntermediate /
  csiIgnore / oscString / dcsIgnore / sosPmString`（DCS/APC 载荷只透传丢弃）。
- 动作：`print / execute / clear / collect / param / csiDispatch / escDispatch /
  oscPut / oscEnd / ignore / error`。非法组合默认 `error → ground`，
  未知 CSI/ESC/OSC 走 fallback 安全忽略，绝不写进网格。
- `params` 与 `collect` 分离：参数走 ZDM（空主参数 = 0，空子参数 = -1，
  支持 `1:2:3;4`），prefix/intermediate 累积到 `collect`，
  分发键 = `collect << 8 | final_byte`。参数数组固定容量，溢出进 ignore 状态。
- **跨 chunk 保留状态**：一帧只 feed 一部分字节也要能续解析，不能每帧 reset；
  只有 RIS/重新同步时才 `TermVt_Reset`。这是帧预算节流能成立的前提。
- OSC 终止符兼容 `BEL` / `ESC \` / `ST`；字符串内容流式回调，不整体缓冲。
- handler 全部同步（xterm.js 的 Promise 异步 handler 不适用于 0CRT，
  也不需要在绘制线程引入 continuation）。

| 分组 | v1 支持 |
| --- | --- |
| 控制字符 | `CR LF BS TAB BEL FF`；`SI/SO` 忽略 |
| CSI 光标 | `A/B/C/D/E/F/G/H/f`（CUU/CUD/CUF/CUB/CNL/CPL/CHA/CUP/HVP），越界夹取 |
| CSI 擦除 | `J`（0/1/2）、`K`（0/1/2）、`X`（0） |
| CSI 行/列 | `L/M`（插删行）、`@/P`（插删字符）、`S/T`（上下滚） |
| CSI 模式 | `?1049h/l`（备用屏）、`?2004h/l`（bracketed paste）、`?1h/l`（方向键）、`?25h/l`（光标显隐） |
| CSI 属性 | `m`：0/1/2/3/4/5/7/8、30-37/40-47、90-97/100-107、`38;5;n`/`48;5;n`、`38;2;r;g;b`/`48;2;...`、`39/49` |
| OSC | `0`/`2` 标题回调给应用；`8` 超链接 v1 只忽略 |
| ESC | `c`（RIS 复位）、`7`/`8`（保存/恢复光标）、`D`（IND）、`M`（RI）、`=` / `>`（keypad 模式标记） |
| 主动忽略 | DCS / APC / PM / Sixel / 鼠标报告序列 / 设备状态查询应答 |

解析器接口（纯函数，状态留在 `vt` 内以支持跨 chunk）：

```c
void TermVt_Parse(TermVt *vt, TermSink *sink,
                  const unsigned char *bytes, int len);
void TermVt_Reset(TermVt *vt);
```

`TermSink` 是函数表（`print/execute/csi/esc/osc/move/erase/scroll/...`），
`UiTerm` 实现一份把操作落到网格；测试实现一份把操作记成文本断言。
`print` 一次给连续区间而不是逐字符回调，减少调用与 UTF-8 转换开销。

## 4. 输入、IME 与剪贴板

- 键位映射表：`Up/Down/Left/Right` → `CSI A/B/C/D`（或 `ESC O A/B/C/D`，
  由 `?1h/l` 决定）；`Home/End` → `CSI H/F`；`PgUp/PgDn` → `CSI 5~/6~`；
  `Del/Ins` → `CSI 3~/2~`；F1–F12 与 Shift/Ctrl/Alt 组合按 xterm 常见序列。
- 可打印字符：UTF-16 → UTF-8 后经 `UiTermInputFn` 发出；代理对合并成一个 UTF-8 序列。
- Ctrl+C / Ctrl+V / Shift+Insert：复制走 `OpenClipboard` + `CF_UNICODETEXT`
  （照 `ui_textarea.c:697-754`）；粘贴在 `bracketedPaste` 开启时包 `CSI 200~ ... CSI 201~`。
- 鼠标：左键拖选登记 `Ui_SetPressPoll(ctx, id, 1)`，双击选词；中键粘贴。
  v1 不向进程发送鼠标报告序列（`?1000h` 等一律忽略）。
- IME：`UiTerm` 持一个 `UiEdit imeEdit` 作为组合串宿主；
  `UiTerm_OnIme` 把上屏文本 UTF-8 发到输入口，组合串在光标块位置自绘。

## 5. 渲染与滚动

- 字体：`Gfx_CreateFontFamily(g, L"Cascadia Mono", sizeDip, 400)`，
  不可用时依次回退 `Consolas` / 主题字体；`cellW = Gfx_TextWidth(g, f, "M")`，
  `lineH = Gfx_TextHeight(g, f) * 1.15f`（可配置）。等宽性由字体族选择保证，
  不做逐字形宽度检测。
- 绘制：`UiScrollView_Begin/End` 压裁剪；`UiScrollView_Cull` 跳过不可见行；
  每行按「连续相同 attr」合批成 run，转 UTF-8 后一次 `Gfx_Text`
  （与 `ui_code_edit.c` 同色 run 合批同一思路）。
- 脏行：每行带 `dirty`/`rev` 标记，写操作只标记受影响行；整帧只重绘可见且
  变更过的行（xterm.js 的 dirty row 思路）。我们的字形缓存交给 DirectWrite，
  不自建 glyph atlas——0CRT 下不值得为纹理图集引入一套缓存失效机制。
- 亚像素：`Ui_PxSnap` 只对滚动原点取整一次，精确 offset 不回写（沿用现有约束）。
- 光标：块光标用 `Gfx_FillRect` + 反色文字；underline/bar 画在单元底部/左侧；
  blink 由 `UiTerm_Tick` 驱动，只在状态翻转时登记脏区。
- 选中区：以 `row/col` 区间判定，绘制时用半透明覆盖层，不改 cell 属性。
- 滚动：`contentH = (scrollbackCount + rows) * lineH`；
  滚轮经 `UiScrollView_Wheel`；`UiTerm_Tick` 转调 `UiScrollView_Tick`；
  `UiTerm_Busy` 合并滚动惯性 + 光标闪烁 + 输出 drain。
- 帧预算：每帧最多 drain `64 KiB` 或 `2 ms` 解析时间，剩余留到下一帧；
  防止 `cat` 大文件卡死 UI。

## 6. 本地后端（ConPTY）

`src/ui/term/term_ptty.c`，`CreatePseudoConsole` + `STARTUPINFOEX` +
`CreateProcessW`（`src/svc/svc_process.c:252` 已有 CreateProcess 先例）。

```c
typedef void (*UiTermPtyDataFn)(const unsigned char *bytes, int len, void *user);
typedef void (*UiTermPtyExitFn)(int code, void *user);

int  UiTermPty_Start(UiTermPty *pty, const wchar_t *cmdline,
                     const wchar_t *cwd, int cols, int rows,
                     UiTermPtyDataFn onData, UiTermPtyExitFn onExit, void *user);
int  UiTermPty_Write(UiTermPty *pty, const char *bytes, int len);
int  UiTermPty_Resize(UiTermPty *pty, int cols, int rows);
void UiTermPty_Shutdown(UiTermPty *pty);
```

- 读线程 `ReadFile` → `PostMessage(WM_APP+n, ...)` 把数据封包归位 GUI 线程，
  GUI 侧解包后调 `UiTerm_Feed`；不使用 CRT 线程 API。
- 写直接 `WriteFile`（GUI 线程同步写小包，足够 v1）；退出/错误由 `onExit` 回报。
- 尺寸变化：`UiTerm_Resize` 后调 `UiTermPty_Resize` 同步 PTY，等价于 SIGWINCH。
- 失败路径：系统 < 1809 / ConPTY 不可用 → `Start` 返回明确错误码，
  样例显示提示，不崩溃；终端控件本身仍可用于展示/回放。

## 7. 公开 API 草案

```c
typedef void (*UiTermInputFn)(const char *bytes, int len, void *user);
typedef void (*UiTermTitleFn)(const wchar_t *title, void *user);

void UiTerm_Init(UiTerm *t, UiId id, int cols, int rows, int scrollbackLines);
void UiTerm_Shutdown(UiTerm *t);
void UiTerm_AttachIme(UiTerm *t, UiIme *ime);
void UiTerm_SetFont(UiTerm *t, const wchar_t *family, float sizeDip, int weight);
void UiTerm_SetTitleHandler(UiTerm *t, UiTermTitleFn fn, void *user);

void UiTerm_Feed(UiTerm *t, const unsigned char *bytes, int len);   /* 仅 GUI 线程 */
void UiTerm_SetInputHandler(UiTerm *t, UiTermInputFn fn, void *user);

void UiTerm_Resize(UiTerm *t, int cols, int rows);
void UiTerm_Reset(UiTerm *t);
int  UiTerm_Ui(UiTerm *t, UiContext *ui, UiRect rc, int enabled);
void UiTerm_Tick(UiTerm *t, UiContext *ui, float dtMs);
int  UiTerm_Key(UiTerm *t, UiContext *ui, UINT vk);
int  UiTerm_Char(UiTerm *t, UiContext *ui, wchar_t ch);
void UiTerm_OnIme(UiTerm *t, UiContext *ui);
int  UiTerm_Busy(const UiTerm *t);

/* headless 用: 取第 row 行 cell（row 含回滚偏移时先转索引） */
int UiTerm_CellAt(const UiTerm *t, int row, int col, UiTermCell *out);
```

`UiTerm_CellAt` 只为测试与自动化暴露；应用一般只读。

## 8. 分阶段实施

| 阶段 | 内容 | 完成判据 |
| --- | --- | --- |
| M1 显示内核 | 网格/scrollback/VT 状态机/SGR/基础 CSI/渲染/滚动 | headless 测试通过；样例能显示彩色文本与长输出回滚 |
| M2 交互 | 焦点/键位映射/IME/选区/复制/光标闪烁/帧预算 | 中文输入、跨行复制、滚轮回看可用；0 warning |
| M3 本地后端 | ConPTY 启停/读写/resize/错误路径 | `samples/terminal.c` 可交互运行 cmd/powershell |
| M4 增强 | 备用屏完善、256 色细调、OSC 8、搜索、主题色映射 | vim/htop 显示无明显错位；全量 CTest 通过 |

M1 是关键路径；M2 之前不做 UI 接线，保证解析器可独立验证。

## 9. 文件与构建接线

| 文件 | 职责 |
| --- | --- |
| `src/ui/term/ui_term.h/.c` | 控件本体：网格、滚动、输入、渲染 |
| `src/ui/term/term_vt.h/.c` | VT 状态机与 sink（纯函数） |
| `src/ui/term/term_ptty.h/.c` | ConPTY 后端（M3） |
| `samples/terminal.c` | 样例：ConPTY 启动 shell，演示颜色/回滚/输入 |
| `tests/terminal_test.c` | headless 解析与网格断言 |
| `CMakeLists.txt` / `build.mk` / `build\headers.mk` | 源文件登记（新增 3 个 .c + 3 个 .h） |
| `cui.mk` / `tests/CMakeLists.txt` / `samples/CMakeLists.txt` | 测试与样例目标 |

不新增第三方头文件；`windows.h` / `imm.h` / `shellapi.h` 已是现有依赖。

## 10. 测试计划

- VT：`CSI H/V` 越界夹取、SGR 组合与 reset、ED/EL 擦除范围、IL/DL/ICH/DCH、
  未知序列忽略后能继续解析、OSC 标题回调、`CSI 1:2;3::4 m` 的 ZDM/子参数、
  同一个序列拆成 3 个 chunk 喂入仍能解析、非法字节后恢复到 ground。
- 网格：CJK 双列与代理对、宽字符边界上的 ICH/DCH/缩窄、自动换行 pending wrap、
  scrollback 环绕覆盖（淘汰后绝对行号仍可定位）、`[base, base+count)` 不变量、
  备用屏进出恢复主屏、ConPTY resize 只补空行与纯显示 reflow 两条路径。
  `tests/terminal_test.c` 现为 11 个用例 / 59 条断言，含 UTF-8 续字节整段解码。
- 输入：键位映射表逐项断言、UTF-16→UTF-8 代理对、bracketed paste 包裹。
- 渲染/集成：样例人工验证（输入回显、SGR 分段着色、中文宽字符对齐、滚轮回看、
  缩放到最小尺寸重排）；`UiTerm_Busy` 与 `animating` 回调联动，检查空闲不持续出帧。
- 回归：`ctest -C Debug/Release`，`dumpbin /symbols` 0CRT 校验，GUI 子系统检查。

## 11. 风险与取舍

| 风险 | 处理 |
| --- | --- |
| 0CRT 下 ConPTY 的 `InitializeProcThreadAttributeList` 等 API | 均为 kernel32/advapi32，非 CRT；`svc_process.c` 已验证 CreateProcess 路径，链接时显式列库 |
| 高频输出压垮 UI | 帧预算 + 缓冲 drain；不逐字节 InvalidateRect |
| 字体不等宽导致网格错位 | 固定 Cascadia Mono/Consolas 回退链，不逐字形测宽 |
| CJK/emoji 宽度误差 | 静态宽度表 + 代理对合并；拿不准按 1 列，避免错误换行 |
| scrollback 内存 | 固定 stride 环形缓冲，容量可配；超大历史由应用限制 |
| ULW 回退路径 | 终端只依赖 Gfx 抽象，回退下功能完整、字重可能退化 |
| 全屏程序兼容性 | v1 覆盖 vim/htop 常用序列；不支持的直接忽略并在文档列明 |

## 12. 参考 xterm.js 的取舍对照

参考对象：`xtermjs/xterm.js`，重点读了 `BufferLine.ts`、`Buffer.ts`、
`EscapeSequenceParser.ts`，以及 5.1.0 的渲染性能说明。它不是 CUI 的直接模板
（浏览器/DOM/TS 的约束完全不同），但终端语义层的几处设计经受住了 VS Code 等
大规模使用，值得照搬；UI 层则按 CUI 的 0CRT + Gfx 约束另做。

| 技术点 | xterm.js 做法 | CUI 采纳情况 |
| --- | --- | --- |
| cell 存储 | `Uint32Array`，每 cell 3 个 uint32（content/fg/bg），稀疏 map 存组合字符与扩展属性 | **采纳前半**：固定 3 slot，UTF-16 码元替代 21 位 codepoint；**不采纳**稀疏组合字符/扩展属性（见 §2.1 理由） |
| scrollback | 视口行与历史同处 `CircularList`，靠 `ybase/ydisp/y` 开窗；trim 时同步下调索引 | **采纳思路**：同一环形数组 + 绝对行号 `base`，滚动不搬行；视口位置改由 `UiScrollView.offset` 承担 |
| reflow | wrap 链反向复制、批量插入、marker 跟随 trim/insert/delete | **部分**：纯显示模式采纳；ConPTY 模式不 reflow（它会重绘整屏）；marker 留到 M4 |
| VT 解析 | `(state<<8)\|byte → action+next` 转移表；params/collect 分离；ZDM + 子参数；fallback + error | **采纳**：C 静态表、同步 handler、跨 chunk 保留状态 |
| 异步 handler | handler 返回 Promise 时用解析栈暂停/恢复 | **不采纳**：0CRT 无此需求，绘制线程不做 continuation |
| 渲染 | DOM / canvas / WebGL 三后端，512×512 多页 glyph atlas，按 dirty row 重绘 | **只采纳 dirty row**：字形缓存交给 DirectWrite，不自建 atlas；定位方式相反——**逐 cell 钉在 col*cellW**，不交给整行排版（见 §12 重写记录） |
| Unicode 宽度 | 内建宽度表 + `addon-unicode11` 可切换版本；grapheme clustering | **简化**：静态东亚宽度表可整体替换；emoji 聚类按基础 cell 处理 |
| 前后端 | 纯前端，进程由 `node-pty` + addon-attach 提供 | **一致**：`UiTerm` 不碰进程，ConPTY 后端独立成 `term_ptty.c` |
| 键鼠协议 | 鼠标报告 X10/VT200/SGR、WebLinks、搜索 addon | **延后**：v1 只做选区/复制/粘贴，鼠标报告与链接检测列 M4/非目标 |

一句话：语义层照搬（网格、回滚、解析、脏行），渲染与异步按 0CRT 约束做减法。

### 12.1 重写记录（2026-12-11）

首版实现按初稿写完后实测「渲染是错的、根本跑不起来」，于是按同一份设计重写了一遍。
三处改动都来自实测踩到的坑，不是偏好问题：

| 现象 | 根因 | 结论 |
| --- | --- | --- |
| 整行文字越画越歪，中英混排后段整体右移 | 把整行串交给 `Gfx_Text`（`IDWriteTextLayout`），按字形 advance 排版；advance 与 `cellW` 的差值逐字累加 | 逐 cell 把字形钉在 `col*cellW`，位置只由列号决定，与字体 advance 无关。背景仍按连续同色合批成矩形——矩形边界由列号算，不会漂 |
| CTest 稳定 `0xc0000374`（堆损坏） | `line_resize()` 用 `HeapReAlloc` 缩到新列数后，缩小分支仍按旧列数回写越界 | 改成新分配 + 逐 cell 搬运后释放旧块，彻底不做原地 realloc |
| 双击连窗口都不出现 | `CreateProcessW(NULL, L"cmd.exe /Q", ...)` 传字符串字面量，API 会改写 `lpCommandLine` → 写只读段；因为发生在 `WM_CREATE` 里，窗口来不及显示 | 先 `CopyMemory` 到可写缓冲再传；读线程用 `GetExitCodeProcess` 报真实退出码 |
| 中文丢字（`一`/`こ` 整字消失） | VT 转移表 GROUND 态只把 `0xA0` 放行给 UTF-8 解码器，`0x80–0x9F` 落到 `ACT_ERROR`，而它们都是合法 UTF-8 续字节 | GROUND 下 `0x80–0xBF` 整体交给解码器 |
| 首行被顶掉一截、顶上多出 7 行空白 | 样例按默认 80×24 起 ConPTY，首帧量出真字号后又 resize 到 118×28，子进程先渲染一屏再重排 | pty 推迟到 `cellW/lineH` 就绪后再起，一次成型；样例同时用 `UI_TERM_PAD_X/Y` 算列行数，否则整行会压住边框 |

