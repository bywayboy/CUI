# CUI 设计器代码智能功能 - 设计方案

> 状态：已完成（2026-11-29）；100%/150% DPI 未做系统缩放实机切换，验收边界见第 9 节。
> 范围：仅 C，暂不支持 C++。
> 目标：设计器增加函数/结构体列表，代码窗口增加自动完成；不修改 `UiTextArea`，不把语言服务链入普通生成应用。

## 1. 已锁决策

| 决策 | 选择 |
| --- | --- |
| 语言范围 | 仅 C；C++ 类、模板、命名空间不在本期范围 |
| 符号范围 | 当前活动文件，不做跨工程索引 |
| 列表位置 | 左栏新增“符号”页，与“设计/文件”并存 |
| 补全触发 | 2 个标识符字符后 120ms；`Ctrl+Space` 立即触发 |
| 接受按键 | Enter / Tab；Shift+Enter 保留换行 |
| 关闭优先级 | Esc 先关补全；F7 关闭代码 dock |
| 参数提示 | 本期不做，只在候选第二行显示声明签名 |
| 成员补全 | 本期不做 `obj->member` 类型推导 |
| 刷新 | 普通编辑停止 120ms 后全量重建当前文件索引 |
| 交付 | M1 低层 API → M2 符号索引/列表 → M3 补全接线 → M4 验收 |

## 2. 非目标与边界

- 不修改 `src/ui/ui_textarea.c/.h`。
- 不引入 clangd、ctags、LSP、后台线程或外部进程。
- 不解析系统头文件，不做跨文件类型推导。
- 不预处理宏展开，不完整求值 `#if/#ifdef`。
- 不支持 C++ 类、模板、命名空间、重载解析。
- 不修改 codegen/scaffold 模板；生成代码不得出现设计器或语言服务痕迹。
- 补全与符号模块只链接设计器和专项测试，不加入 `CORE_OBJS` 或生成工程 vendoring 清单。

## 3. 功能设计

### 3.1 函数 / 结构体列表

左栏顶部增加“符号”页签。F7 打开代码窗口时自动切入该页。

- 两个过滤页：函数、结构体。
- 联合体、枚举、typedef 归入结构体页，行内显示具体类型。
- 搜索框按名称和签名过滤。
- 行内容：类型标记、名称、行号、截断签名。
- 使用 `UiScrollView` 虚拟化，只绘制可见行。
- 活动代码标签决定列表内容；标签切换、关闭、reload 同步刷新。

交互：

- 单击 / Enter：打开或复用标签，跳转并选中声明名，焦点回编辑器。
- F6：编辑器与符号列表切换焦点。
- 方向键、Home/End、PageUp/PageDown 移动。
- Esc 返回编辑器；搜索框聚焦时 `/` 可快速进入搜索。
- 列表获得焦点后，退格键返回搜索框。

索引生命周期：

- 每个 `DCodeTab` 持有独立索引。
- 普通编辑停止 120ms 后全量重建。
- 打开、保存、reload、切标签、跳转前强制刷新。
- 解析失败或内存不足保留上次有效索引，状态栏提示，不阻塞编辑。

### 3.2 自动完成

触发：

- 可编辑 C 代码中输入 2 个 ASCII 标识符字符后延迟 120ms。
- `Ctrl+Space` 立即触发，并先刷新当前文件索引。
- 注释、字符串、字符、预处理行、只读状态、IME 组合期间不弹出。

候选来源：

- C 关键字与内建类型；
- 当前文件函数、结构体/联合/枚举、typedef；
- 局部变量、函数参数；
- 对象宏与函数宏名称。

排序：

1. 精确匹配；
2. 前缀匹配；
3. 子串匹配；
4. 同级按局部/参数、声明距离、符号种类稳定排序。

候选最多保存 128 条，弹窗显示 8 行。第二行显示声明签名。函数首期只插入名称，不自动插入参数列表或括号。

替换与撤销：

- 替换光标所在完整标识符，不仅替换已输入前缀。
- 接受动作走 `UiCodeEdit_ReplaceRangeCompletion`，形成单条代码历史。
- 若前缀是刚输入的连续字符，合并该条连续输入记录，使一次撤销回到补全前。
- 不进入设计文档 JSON 撤销栈。

弹窗：

- 复用 `UiPopupManager`，owner 为代码编辑器。
- 锚定 caret，空间不足上翻并夹取到窗口内。
- 不抢编辑器焦点和 IME。
- ↑/↓ 选择，PageUp/PageDown 翻页。
- Enter/Tab 接受，Shift+Enter 保留换行。
- Esc 只关补全；F7 关代码 dock。
- 左右键关闭补全并交回编辑器。
- 鼠标悬停、点击、滚轮候选；弹窗外首次点击只关闭补全。
- 撤销/重做、切标签、焦点丢失、IME 组合开始时关闭补全。

## 4. 技术架构

```text
UiTextArea                         保持不变
  └─ UiCodeEdit                    文本、历史、光标几何、范围替换
       ├─ ui_c_symbols             当前文件 C 符号解析
       └─ ui_code_completion       provider、触发、排序、弹窗、输入
            └─ Designer            标签生命周期、符号页、事件路由
```

### 4.1 UiCodeEdit 低层扩展

只增加可被语言服务调用的能力：

- `UiCodeEdit_GotoOffset`：设置 caret/anchor，清除水平偏好，确保可见。
- `UiCodeEdit_ReplaceRange`：校验范围，捕获单条历史，替换文本，刷新布局和语法缓存。
- `UiCodeEdit_CaretRect`：根据已有 `lineStart/lineW/wrapW/textRc/lineH` 计算 caret 屏幕矩形；未绘制时返回 0。
- `UiCodeEdit_TextRevision`：文本每次实际变化时递增，供索引防抖和失效使用。

所有范围替换必须：

- 只读或 IME 活动时拒绝；
- 遵守 `maxLen`；
- 分配失败保持文档和历史不变；
- 设置 `ta.changed=1`、`ensureCaret=1`、`layoutMode=1`、`tokDirty=1`。

### 4.2 自动完成模块

新增 `ui_code_completion.h/.c`。

核心状态：

- provider 与 user；
- 当前前缀、替换起点、receiver 预留字段；
- 候选数组、选中项、滚动偏移；
- 弹窗矩形、行矩形、打开时间；
- 最近一次文本版本、caret、触发截止时间。

provider 返回借用字符串候选，模块在查询后复制为自身所有，避免索引刷新导致悬空。

公开接口只覆盖 Attach/Detach、Frame、Key、Char、IME、Mouse、Wheel、Draw、Dismiss，不把 C 语法塞进通用模块。

### 4.3 C 符号模块

新增 `ui_c_symbols.h/.c`。

符号记录：

- kind：函数、结构体、联合、枚举、typedef、变量、参数、宏；
- name、signature；
- declaration offset、name offset、end offset；
- 行号；
- scope parent、scope end；
- flags：定义/原型、局部/参数、静态。

名称与签名放入动态 UTF-16 池，符号数组动态扩容，不为每个符号分配固定大字符串缓冲。

词法扫描：

- 跳过注释、字符串、字符字面量；
- 预处理行只提取宏名称，不展开宏；
- 跟踪花括号、括号和语句边界；
- 使用“顶层声明 + 名称后跟 `(` + 参数后 `{` 或 `;`”识别函数，排除函数调用和控制语句；
- 识别 `struct/union/enum` tag、匿名结构体 typedef、普通 typedef；
- 识别函数参数和简单局部声明；
- 支持多行声明、指针返回类型、CRLF。

已知限制：

- 不完整求值预处理条件；
- 不解析复杂声明符的完整语义；
- 不支持 C++；
- 不跨文件解析类型。

### 4.4 Designer 接入

- `DCodeTab` 增加 `UiCSymbolIndex`、`UiCodeCompletion`、文本版本、索引刷新时间。
- `designer_code.c` 挂接 provider，打开/激活/关闭/reload 时管理生命周期。
- `designer_panels.c` 绘制符号页和虚拟列表。
- `designer_input.c` 处理 F6、列表键盘、补全鼠标优先级。
- `designer_app.c` 处理补全滚轮优先级。
- `designer_canvas.c` 在所有普通控件之后绘制补全 overlay。
- `build.mk` 增加 `CODE_INTEL_OBJS`，只链接设计器和专项测试。

当前代码焦点下 Esc/F7 会在 `UiCodeEdit_Key` 前关闭 dock，自动完成必须先消费 Esc；鼠标和滚轮也必须先识别补全弹窗。

## 5. 文件清单

新增：

- `src/ui/ui_code_completion.h/.c`
- `src/ui/ui_c_symbols.h/.c`
- `tests/code_intel_test.c`
- 本文档

修改：

- `src/ui/ui_code_edit.h/.c`
- `samples/design/designer_internal.h`
- `samples/design/designer_code.c`
- `samples/design/designer_panels.c`
- `samples/design/designer_input.c`
- `samples/design/designer_app.c`
- `samples/design/designer_canvas.c`
- `build.mk`
- `tests/code_edit_test.c`

明确不修改：

- `src/ui/ui_textarea.c/.h`
- codegen/scaffold 模板
- 生成工程链接集

## 6. 里程碑

### M1：UiCodeEdit 低层 API

- offset 跳转、范围替换、caret 几何、文本版本。
- headless 测试覆盖历史、只读、maxLen、选区、滚动确保、语法缓存失效。

### M2：C 符号索引与列表

- 完成 `ui_c_symbols`。
- 设计器符号页、搜索、虚拟滚动、标签生命周期。
- 声明/调用/注释/宏/嵌套/typedef/CRLF 测试。

### M3：自动完成接线

- 完成 `ui_code_completion`。
- 接入键盘、鼠标、滚轮、IME、撤销和标签关闭。
- 补全候选、替换、排序、弹窗几何测试。

### M4：真实窗口与质量验收

- 200% DPI 真实窗口完成操作验收；100%/150% 由逻辑坐标和几何单测覆盖，未切换系统缩放实机验证。
- F6/F7/Esc、外点关闭、八标签切换、关闭中间标签、列表与编辑器滚动。
- 全套回归与九个有效生成工程冒烟；两个刻意保留的负例夹具不计入有效工程。
- 记录 obj/exe 体积增量与查询延迟。

## 7. 验收标准

- `UiTextArea` 无改动。
- 函数/结构体列表可搜索、可滚动、可跳转并选中声明名。
- 自动完成支持 Ctrl+Space、Enter/Tab、Esc、方向键、鼠标和滚轮。
- 补全接受产生单条可撤销记录，redo 行为正确。
- 只读、IME、外部点击、标签关闭无残留弹窗。
- 生成代码及生成工程无新增设计器/语言服务痕迹。
- 设计器 EXE 增量预算 ≤64 KiB；补全查询 p95 <2ms，以实测为准。
- 当前 `cui_designer.exe` 基线：747,008 B。

## 8. 测试矩阵

| 类别 | 必测项 |
| --- | --- |
| 词法 | 注释、字符串、字符、转义、CRLF、多行声明 |
| 声明 | 函数定义/原型、调用排除、struct/union/enum、typedef、宏 |
| 作用域 | 参数、局部变量、嵌套大括号、声明距离 |
| 补全 | 精确/前缀/子串排序、去重、完整标识符替换 |
| 历史 | 单步撤销/重做、连续前缀合并、新编辑清空 redo |
| 状态 | 只读、IME、空候选、焦点丢失、reload |
| UI | 软换行 caret、弹窗翻转/裁切、鼠标、滚轮 |
| 设计器 | F6/F7/Esc、标签切换、符号跳转、外点关闭 |
| DPI | 200% 原生验收；100%/150% 逻辑坐标与几何单测，未实机切换 |
| 体积 | obj/exe 增量、CRT imports、生成工程无语言服务依赖 |

## 9. 验收结果（2026-11-29）

### 9.1 原生窗口

环境：Windows 10 19045、MSVC x64、200% DPI。验收窗口物理尺寸 3800×2080，对应逻辑客户区 1900×1040。

已通过：

- `app.c` 显示 57 个函数符号；搜索、函数/结构体筛选、声明跳转并选中名称。
- F6 切换编辑器/列表焦点，`/` 聚焦搜索。
- Enter/Tab 接受补全，Shift+Enter 保留换行，Ctrl+Space 立即触发。
- 单步撤销/重做；连续前缀与补全合并为一次撤销。
- 鼠标悬停改变选中项、点击接受；12 个候选滚轮滚动。
- 弹窗外首次点击只关闭补全，不接受候选、不改文本。
- 符号列表与代码编辑器分别响应滚轮。
- 八个文件标签依次激活；关闭中间标签后数组压缩、活动标签和编辑器焦点正确。
- 生成文件 `main.ui.c` 只读：输入探针文本后文件 SHA-256 不变，编辑器内容未变化。
- 修复首次 `HeapReAlloc(NULL, ...)` 导致的符号映射和 UTF-8 绘制缓存空文字问题；真实 Gfx 回归验证名称与签名均非空。

边界：

- 当前桌面为 200% DPI；未全局修改系统缩放，因此 100%/150% 未做原生实机切换，仅由逻辑坐标、弹窗几何和布局单测覆盖。
- IME 组合开始关闭补全由 headless 测试覆盖；未进行真实输入法组合态原生验收。
- 950×520 DIP 的窄窗口无法同时容纳八标签和两侧面板；八标签原生验收使用 1900×1040 DIP 逻辑窗口。

### 9.2 回归测试

26 个回归测试可执行文件全部通过，0 failed：

| 测试 | passed | 测试 | passed |
| --- | ---: | --- | ---: |
| cui_anim_test | 58 | cui_code_edit_test | 50269 |
| cui_code_intel_test | 133 | cui_color_test | 161 |
| cui_design_runtime_test | 132 | cui_designer_test | 989 |
| cui_feecard_test | 18 | cui_form_test | 205 |
| cui_gfx_math_test | 20 | cui_gfx_path_test | 32 |
| cui_gfx_rich_test | 34 | cui_grid_test | 89 |
| cui_layout_test | 4239 | cui_md_highlight_test | 71 |
| cui_md_math_test | 96 | cui_md_test | 541 |
| cui_md_ui_test | 295 | cui_nav_test | 158 |
| cui_net_test | 943 | cui_pagination_test | 320 |
| cui_qrcode_test | 377 | cui_ring_progress_test | 42 |
| cui_scaffold_test | 277 | cui_svg_edit_test | 72 |
| cui_svg_test | 223 | cui_theme_edit_test | 7574 |

`cui_net_test` 的 WSS 用例因缺少测试证书按既有规则跳过，不计失败。

### 9.3 生成工程与体积

- 九个有效生成工程全部构建成功，并确认 0CRT。
- 生成工程直接产物未发现设计器或语言服务模块痕迹。
- `scaf_ui/app.c`（刻意保留的 `/* USER */` 空壳）和 `scaf_title`（迁移负例夹具）按预期失败，未为凑绿修改负例。

| 产物 | 基线 | 实现后 | 增量 |
| --- | ---: | ---: | ---: |
| cui_designer.exe | 747,008 B | 777,728 B | +30,720 B |
| cui_gallery.exe | 965,632 B | 966,144 B | +512 B |
| ui_code_completion.obj | — | 22,881 B | — |
| ui_c_symbols.obj | — | 36,733 B | — |

设计器增量低于 64 KiB 预算；画廊不链接 `CODE_INTEL_OBJS`。

### 9.4 查询性能

夹具：生成工程 `app.c`，193 个符号；5000 次完整补全请求。测量包含 provider、符号查询、去重、排序和候选复制，不包含弹窗几何与绘制。

| p50 | p95 | max |
| ---: | ---: | ---: |
| 60 µs | 78 µs | 840 µs |

p95 低于 2 ms 验收门槛。
