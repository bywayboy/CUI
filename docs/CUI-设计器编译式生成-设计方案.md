# CUI 设计器编译式生成 - 设计方案

> 状态：已实施并通过验收（2026-11-27）。
> 目标：设计器预览继续走解释式 runtime；**生成代码不再依赖任何 design 层**，
> 改为吐直调控件的 C 代码 + 共享布局内核。生成工程只链控件 + gfx + 内核。
> 基线：生成工程链接 7 个 design obj（util/model/json/io/layout/runtime/codegen）；
> 冒烟 exe Dlg_Demo 310,784 / Ev_Demo 307,712 / Md_Demo 439,296 / Web_Demo 439,296 B。

## 0. 已锁决策

| 决策 | 选择 |
| --- | --- |
| 解释/编译分界 | 设计器预览 = 解释（runtime 不动）；生成应用 = 编译（直调控件） |
| 值/事件 API | 类型化访问函数 `<View>_SetValue_<node>()` + 内联事件，零字符串查找 |
| 数据结构命名 | 共享 schema 全量改名 `UiForm*` / `UI_FN_*`，生成代码不见 design 字样 |
| 交付节奏 | 一次到位 |

两处由 API 事实驱动的调整（不再单独询问）：

1. **parity 不做像素级**。gfx 无离屏渲染+读回 API（`Gfx_CreateBitmap` 只进不出），
   新建该 API 超出本主线。保真门 = 共享内核（矩形构造性相等）+ 逐类型调用/参数
   字符串断言 + 编译冒烟 + 现有运行时行为测试。
2. **重型组件直链**。生成器已知 hasMd/hasWeb，编译式直接吐 `UiMarkdown_Create`/
   `UiWebView_Create` 并链对应源；`UiDesign_AttachHeavy` 间接层只留给设计器预览。

## 1. 架构分界

```
设计器 cui_designer.exe                 生成应用
┌──────────────────────────┐           ┌──────────────────────────┐
│ editor (samples/design)  │           │ scaffold shell (app.c)     │
│ ui_design_runtime 解释器 │           │  UiToast/UiTooltip/UiDialog│
│ ui_design_model/json/io  │           │  事件桩 on_<ident>         │
│ ui_design_codegen 编译器 │           ├──────────────────────────┤
│ ui_design_util           │           │ <group>.ui.c 编译产物      │
├──────────────────────────┤           │  静态节点表 + 控件 static  │
│ ui_form 内核 (共享)      │◄─────────►│  直调绘制 + 类型化访问函数 │
│  schema + Layout/HitTest │           ├──────────────────────────┤
└──────────────────────────┘           │ ui_form 内核 + 控件 + gfx  │
                                       └──────────────────────────┘
```

- 解释器（runtime）的 `dn_draw_node`/`dn_state_init` switch 是编译器的**规格书**：
  每类型的控件调用、参数、状态、事件检测逐条镜像成吐出规则。
- 布局只有一份实现（内核），预览与运行构造性同矩形；漂移面只剩参数映射，可断言。

## 2. 共享内核 ui_form

**模块布置**（沿用模块目录约定）：

- `src/ui/ui_form.h` — 公共 schema + 内核 API。从 `ui_design.h` 抽出：
  类型枚举、`UiFormNode/View/Host/Group/RadioGroup/Doc/Options` 结构、
  `UiForm_Layout/FindNodeAt/GridColumns/ScrollContentH`。
- `src/ui/form/ui_form_layout.c` — 现 `ui_design_layout.c` 整体搬移 + 改名。
- `src/ui/form/README.md` — 内核边界说明（纯计算，无编辑器/控件依赖）。
- `ui_design.h` `#include "ui_form.h"`，保留编辑器 API 与解释器 API
  （`UiDesignNodeState/Instance`、Bind/值 API/Draw/Mouse/Key 等仍 `UiDesign_*`）。

**改名映射**（纯标识符替换，编译器兜底，src/samples/tests 全量）：

| 旧 | 新 |
| --- | --- |
| `UiDesignNode/Doc/View/Host/Group/RadioGroup/Options` | `UiForm*` |
| `UI_DN_*` | `UI_FN_*` |
| `UiDesign_Layout/FindNodeAt/GridColumns/ScrollContentH` | `UiForm_*` |
| `UiDesign_NormalizeSizeModes/TypeName/DefaultW/H/IsContainer/CanParent` 等纯 schema 查询 | `UiForm_*` |

编辑器操作（AddNode/NodeRemove/FromJson/SaveFile…）与解释器 API 保持 `UiDesign_*`。

**静态表所有权**：`UiFormDoc` 结构不变（POD + 指针），两种所有权模式：

- 编辑器：堆分配，`UiDesign_Init/Free` 管理（现状）。
- 生成代码：静态数组 + 字面量初始化，**永不 Free**；内核只读。
  字符串字段直接指向字面量（C 合法）；options 由生成代码内的 `fopt_*`
  中性 helper 在 Init 时解析，不依赖 design 层。

**布局相关活字段在表里**：`selected`（Tabs/ButtonGroup/NavBar）、`visible`、
`enabled`、Pagination 的 `value` 等影响布局/命中的字段，类型化 setter 直接写
静态表条目（表是 static 非 const），内核下一帧即见；控件交互态（输入文本、
滚动偏移、popup 开合）在控件 static 里。setter 同时写两处，镜像 runtime
"同时写模型与控件状态" 语义。

## 3. 生成代码形态

`<group>.ui.c` 每视图吐出（命名沿用现有 ident 规则）：

```c
/* 静态节点表 (字面量, 永不 Free) */
static UiFormNode kNodes[] = {
    { "root", UI_FN_COLUMN, 0, 400, 300, ... },
    { "save", UI_FN_BUTTON, 0, 96, 32, .text = "保存", ... },
    ...
};
static const int kKids_root[] = { 1, 2 };
static UiFormView kViews[] = { { "main", "主视图", 400, 300, 0 } };
static UiFormDoc kDoc = { kNodes, N, kViews, 1, ... };

/* 控件状态: 按类型只声明用到的 */
static UiInput s_input_name;
static UiId s_ids[N];               /* Init 时 Ui_IdIndex 填充 */

void main_Init(UiContext *ui, UiPopupManager *pm, UiIme *ime)
{
    int i;
    for (i = 0; i < N; i++)
        s_ids[i] = Ui_IdIndex("cui.form", 0, i, 0);
    UiInput_Init(&s_input_name, s_ids[1]);
    ...
}

void main_Draw(UiContext *ui, UiRect rc)
{
    UiForm_Layout(&kDoc, 0, rc, s_rects, N);
    /* 容器背景/边框按 runtime 同参数直调 */
    if (Ui_Button(ui, s_ids[1], s_rects[1], "保存", &st, kNodes[1].enabled))
        on_save(user, "save");          /* 内联事件, 无绑定表 */
    Ui_Input(ui, s_ids[2], s_rects[2], &s_input_name, ...);
    ...
}

/* 类型化访问函数: 只按类型适用性吐出 */
void main_SetValue_slider1(float v) { kNodes[3].value = v; UiSlider_SetValue(&s_slider1, v); }
float main_GetValue_slider1(void) { return UiSlider_GetValue(&s_slider1); }
```

**每视图函数面**（替代 `UiDesignInstance` 全家桶）：

| 函数 | 内容 |
| --- | --- |
| `<V>_Init` | id 表填充 + 控件 Init + Image 加载 |
| `<V>_Draw` | 内核布局 + 直调绘制 + 内联事件 |
| `<V>_DrawOverlay` | Tooltip 悬停注册（shell 持 UiTooltip） |
| `<V>_EndFrame` | ColorSelect 合成器同步 + UiToast_EndFrame（shell 持 UiToast） |
| `<V>_Key/Char` | 按 `ui->focus == s_ids[i]` 路由到控件 key/char 处理 |
| `<V>_Wheel` | `UiForm_FindNodeAt` 命中 Scroll → `UiScrollView_Wheel` |
| `<V>_Input` | 原始消息转发 WebView（有 web 节点才吐） |
| `<V>_Blink/Busy` | 光标闪烁 / 控件 busy 或（scroll/md/web/image） |
| `<V>_SetResourceDir` | Image/QR 本地路径基准目录 |
| 访问函数 | Value/Checked/Selected/Visible/Enabled 按类型适用性 |

**非控件 click 路由**（Label/Image/Panel 绑 click）：吐出 press 索引 static +
MouseDown/Up 里 `UiForm_FindNodeAt` 命中判定，同点抬起触发；控件节点走自身返回值，
镜像 runtime 的 pressNode 语义。

**宿主包装**（沿用现有三宿主形态）：

- Window：`<host>_Draw` = 主题窗口背景边框（现 `DrawWindow` 的直调版）+ `<V>_Draw`。
- Dialog：shell 持 `UiDialog`；`<host>_DialogDraw` = `UiDialog_Begin` → `<V>_Draw`
  → `UiDialog_End`；`DialogOpen` 调 `UiDialog_Open`。
- Panel：`<host>_Draw(inst 无)` 嵌入函数 + 调用示例注释（现状）。

**逐类型吐出规则**以 runtime switch 为规格，覆盖全部 26+ 类型；代表性条目：

| 类型 | 控件 static | 事件检测 | 访问函数 |
| --- | --- | --- | --- |
| Button | 无 | 返回值 clicked | Enabled/Visible |
| Input/TextArea | UiInput/UiTextArea | 提交/变更镜像 runtime | Text/Enabled |
| Checkbox/Switch | UiCheckbox/UiSwitch | 状态翻转 | Checked |
| Slider/Progress/Ring | UiSlider/… | 拖动提交 | Value |
| Select/Tabs/ButtonGroup/NavBar | 对应控件 | 选中变更 | Selected |
| Pagination | UiPagination | 翻页 | Value(页) |
| Scroll | UiScrollView | — | Wheel 路由 |
| Image/QR | UiImage*/UiQrCode | click 路由 | src 重载 |
| Menu | UiMenu + 静态项表 | 项选择 | — |
| Loading | UiLoading | — | Visible |
| CodeEdit | UiCodeEdit | change | Text |
| Markdown/WebView | UiMarkdown*/UiWebView* | — | Busy/Input(web) |

## 4. 脚手架与链接集

- `kUiSources` design 条目 **7 → 1**：只留 `ui\form\ui_form_layout`；
  util/model/json/io/runtime/codegen 全部退出链接集与 `cui/` vendoring 清单。
  vendoring 同时排除 `ui_design.h` 与 `src/ui/design/`，并清理旧工程里的残留副本。
- shell（单窗 `UiApp_Run` / 多窗低层壳）自持 `UiToast`/`UiTooltip`/每 Dialog 一个
  `UiDialog`；`App_Toast(text,kind)` 包装；DrawOverlay/EndFrame/Blink/Busy 接线
  改调视图函数。多窗壳结构不变（共享帧时钟 + UiTimer + MWMO_ALERTABLE）。
- 事件桩 `on_<ident>(void *user, const char *nodeId)` 签名不变；app.c 迁移规则
  （已存在则不覆盖、补桩注释行）不变。
- 重型：hasMd||hasWeb 链 kMdSources+kWebSources（捆绑事实不变），WebView2 头/DLL
  规则不变；生成代码直调 Create，无 AttachHeavy。
- 资源重定位（`../res/<basename>` + exe 目录推导）不变。
- 生成工程保持 0CRT；`CUI_ROOT=cui` 自包含规则不变。

## 5. 设计器侧

- `ui_design_codegen.c`：`cg_node`（吐 build_doc 字段）替换为编译式吐出器
  （静态表 + 逐类型绘制/状态/访问函数）；`build_doc` 路径**删除**，无解释式回退。
- 预览（Ctrl+G 行数统计、校验阻断）机制不变，统计对象换成新产物。
- 设计器预览继续走解释器，行为不变；`.cui` 格式不变。
- 改名波及 src/samples/tests 全量，单独一步完成，全量构建验证后再动生成器。

## 6. 测试与验收

headless 断言（编译 + 文件/字符串断言为准，不用窗口截图做常规验收）：

1. **form_test（新）**：静态表初始化 + `UiForm_Layout` 语料矩形；内核中立性
   （form obj 不依赖 editor/runtime 符号）。
2. **codegen parity**：语料视图逐类型断言生成代码含期望控件调用与参数；
   **生成产物 grep 不到 `UiDesign_`/`build_doc`**（目标硬守卫）；访问函数按
   类型适用性出现/不出现；非默认参数裁剪规则延续。
3. **scaffold_test**：链接集断言（无 runtime/model/json/io/codegen/util obj，
   有 ui_form_layout.obj）；`cui/` 清单更新；单窗/多窗/Dialog/资源/重型冒烟
   编译通过且 0CRT。
4. **行为回归**：designer_test / design_runtime_test / code_edit_test 全绿
   （解释器未动，改名后重建）；生成工程冒烟运行期断言沿用现有手段。
5. **体积实测**：退出链接的 7 个 obj 尺寸；4 个冒烟 exe 前后对比（基线见头部）；
   cui_designer.exe 增量；记录"吐出代码 ∝ 节点数 vs runtime 固定成本"的交叉
   阈值 N（文档化，不做回退模式）。

验收：全量 `build.cmd` `=== BUILD OK ===`；全部测试套件绿；≥4 个生成工程
（单窗、多窗+Dialog、Markdown、WebView、资源重定位）编译冒烟 0CRT；体积表入档。

### 6.1 验收结果（2026-11-27）

- 全量构建：`=== BUILD OK ===`，包括 `cui_form_test.exe` 在内全部 0CRT。
- 25 套 headless 测试全部退出 0；关键计数：
  `form_test 205`、`scaffold_test 277`、`designer_test 989`、
  `design_runtime_test 132`。
- 生成工程：单窗、多窗+Dialog、Markdown、WebView、资源重定位共 5 个样例
  均编译通过、`dumpbin /imports` 无 CRT 依赖，并逐个启动存活检查通过。
- 生成面硬守卫：`.ui.c/.ui.h`、`app.c/app.h`、构建脚本与 vendoring 均不含
  `UiDesign`/`ui_design`/`Designer`；节点绘制无 `switch(n->type)` 解释器。

### 6.2 体积实测

| 产物 | 旧（runtime 生成） | 新（编译式） | 变化 |
| --- | ---: | ---: | ---: |
| Dlg_Demo.exe | 310,784 B | 113,152 B | -197,632 B (-63.6%) |
| Ev_Demo.exe | 307,712 B | 124,928 B | -182,784 B (-59.4%) |
| Md_Demo.exe | 439,296 B | 240,128 B | -199,168 B (-45.3%) |
| Web_Demo.exe | 439,296 B | 119,296 B | -320,000 B (-72.8%) |
| cui_designer.exe | 687,104 B | 741,376 B | +54,272 B (+7.9%) |

退出生成工程链接集的 6 个 design obj 合计 382,048 B（layout 已改为共享内核，
不在退出集合）：util 5,520 / model 46,191 / json 60,222 / io 6,179 /
runtime 67,683 / codegen 209,253。

### 6.3 交叉阈值

同一单窗、单 Column + N 个 Label 语料，用旧提交与当前实现分别生成并链接：

| Label 节点数 N | 旧 exe | 新 exe | 新旧差 |
| ---: | ---: | ---: | ---: |
| 16 | 303,616 B | 101,376 B | -202,240 B |
| 64 | 305,664 B | 132,608 B | -173,056 B |
| 256 | 315,392 B | 262,656 B | -52,736 B |
| 320 | 318,976 B | 305,152 B | -13,824 B |
| 352 | 326,656 B | 326,656 B | 0 B |
| 384 | 328,192 B | 348,672 B | +20,480 B |

**实测交叉点：N = 352 个 Label 节点（另有 1 个根容器）**。在该点两代 exe
均为 326,656 B；超过后编译式产物反超。该阈值只针对此语料与当前编译器/链接
选项，不作为回退开关；超大 UI 仍按已锁目标生成直调代码。

## 7. 尺寸与效率约定

- 延续尺寸优先：吐出代码只含非默认参数（沿用与 `UiForm_AddNode` 默认值比较的
  裁剪规则）；不引入新抽象层；内核即现有布局代码搬移，不重写。
- 性能预期管理：收益主要是**去掉 design 层依赖与 switch/doc 间接层**；布局算术
  省不掉（与手写立即模式同量级），帧时间仍由控件绘制主导。交叉阈值实测入档。
- 每阶段跑相关测试；全部完成后一次全量构建 + 冒烟 + 体积测量。

## 8. 风险

| 风险 | 缓解 |
| --- | --- |
| 改名波及面大 | 纯标识符替换，编译器兜底；独立一步，全量绿后再进生成器 |
| 解释/编译两路漂移 | 布局共享内核（构造性相等）；吐出规则镜像 runtime switch；逐类型 parity 断言 |
| 静态表误 Free | 生成代码不调 Init/Free；内核只读；文档 + 断言守住 |
| 活字段同步遗漏 | setter 双写（表 + 控件）镜像 runtime；parity 语料含 Tabs 换页/Visible 切换后布局断言 |
| 超大 UI 吐出代码反超 runtime | 实测交叉阈值入档；不做回退模式（已锁目标） |