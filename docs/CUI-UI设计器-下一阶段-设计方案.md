# CUI UI 设计器 - 下一阶段设计方案

> 状态：已实现（2026-11-26）。范围四主线一次到位：运行时保真与数据面、
> 设计器编辑效率、组件扩展、多宿主与工程自包含。
> 基线：`cui_designer.exe` 474,624 B；designer_test 963/0；scaffold_test 163/0。
> 验收：`cui_designer.exe` 687,104 B；designer_test 973/0；scaffold_test 252/0；
> design_runtime_test 132/0；code_edit_test 102/0；全量 `=== BUILD OK ===`。

## 0. 已锁决策

| 决策 | 选择 |
| --- | --- |
| 工程自包含 | 生成时把所需 CUI 源/头/着色器拷入工程 `cui/`，build.mk 不再依赖外部 CUI_ROOT |
| 组件扩展 | Scroll 容器 + 导航类 + 反馈类 + 重型内容类 |
| 值/事件 API | 统一值 API（SetValue/Checked/Selected/Visible/Enabled），回调仍只带 nodeId |
| 交付节奏 | 一次到位，不分批验收 |

两处由 API 事实驱动的调整（不再单独询问）：

1. **Toast 不做节点**。`UiToast` 是全窗 overlay（`Attach/Show/Tick/Draw/EndFrame`），
   没有矩形内语义。改为宿主级 API `UiDesign_Toast(inst, text, kind)`，
   实例自持一个 `UiToast`，`DrawOverlay/EndFrame` 接线；生成代码的事件桩里可直接调用。
2. **Tooltip 不做节点**。`UiTooltip_Update` 需要目标矩形，天然是"任意节点的提示"。
   改为全类型新增 `tip` 字段（UTF-8），实例自持一个 `UiTooltip`，
   每帧对悬停节点注册；属性页"内容"节增加"提示"行。

`UiWebView` 的 DComp 视觉不随画布 zoom/pan 变换，输入走原始消息钩子：
**设计态只画占位框，预览态（1:1）与生成应用真实托管**；新增
`UiDesign_Input(inst, msg, wp, lp)` 供宿主 `cb.input` 转发。

`UiApp_Run` 是单窗口壳（`samples/multiwindow.c` 已注明）。多 Window 宿主的
生成应用改用低层多窗口壳（每窗口独立 Gfx/Theme/Context + 共享帧时钟 +
手写消息循环），模板取自 `samples/multiwindow.c` 的结构。

## 1. 模型与 JSON

`UiDesignNode` 新增字段（全部堆分配字符串深拷贝，JSON 键同名）：

| 字段 | 类型 | 适用 | 说明 |
| --- | --- | --- | --- |
| `src` | `char *` | Image / WebView | 图片路径或 URL；Image 支持本地文件与 http(s) |
| `tip` | `char *` | 全类型 | 悬停提示 |
| `valueMin` / `valueMax` | `float` | Slider / Progress | 数值范围，默认 0/1；Ring 继续用 `ringMax` |
| `pageTotal` / `pageSize` | `int` | Pagination | 总条数 / 每页条数；`value` 即当前页 |
| `fit` | `int` | Image | `UiImageFit`；默认 contain |
| `syntax` | `int` | CodeEdit | 语法着色开关（0=off,1=C/C++） |

`locked` 语义定为**设计态只读**：禁止拖动/缩放/属性编辑/删除，运行时忽略。
`visible/enabled/minW/minH/maxW/maxH/grow/margin` 全部参与布局或运行时（见 §2）。

类型按名字持久化（`kTypes`），追加类型不破坏旧 `.cui`。新增 9 类：

```
UI_DN_SCROLL        容器: 子节点按列排布, 内容超出视口可滚动
UI_DN_MENU          菜单按钮: 点击弹出 UiMenu, 项来自 options
UI_DN_NAVBAR        行内导航条: UiNavBar, 项来自 options
UI_DN_BUTTONGROUP   按钮组: 项来自 options, variant 区分单选/多选
UI_DN_PAGINATION    分页条
UI_DN_LOADING       父容器级遮罩: visible 控制显示
UI_DN_CODEEDIT      代码编辑器 (UiCodeEdit 包装 UiTextArea)
UI_DN_MARKDOWN      Markdown 渲染 (自带滚动)
UI_DN_WEBVIEW       WebView2 托管 (设计态占位)
```

`kTypes` 默认尺寸：scroll 320×240(容器)、menu 120×32、navbar 200×160(容器?否,行内)、
buttongroup 240×32、pagination 240×32、loading 240×160、codeedit 320×200、
markdown 320×240、webview 480×320。`IsContainer` 仅 scroll 为真。

## 2. 布局与运行时保真

布局（`ui_design_layout.c`）：

- `dn_layout_margin` 改为全类型返回 `n->margin`（不再只 Radio）。
- 新增 `dn_constrain(n, &w, &h)`：按 min/max 夹取，Absolute/线性/Grid 三处统一调用。
- 线性 FILL 分配按 `grow` 权重（`grow>0?grow:1`），不再等分。
- Scroll：子节点按 Column 规则在**内容矩形**内排布，内容高 = 子项自然高之和 +
  gap + padding；视口矩形即节点矩形。设计态与运行态共用同一内容布局结果。

运行时（`ui_design_runtime.c`）：

- Image：每节点一个 `UiImage`（仿 QR slot），`src` 变化时 `LoadFile/LoadUrl`；
  路径解析：设计态相对 `.cui` 目录，生成应用相对 exe 目录（`UiDesign_SetResourceDir`）。
- Input：`hint` 传入 `UiInput_Add`，`enabled` 传入绘制。
- Slider/Progress：值域改用 `valueMin/valueMax`；Ring 用 `ringMax`。
- Checkbox/Switch/Slider：新增 setter 同步控件状态；初始化仍读 doc。
- click 扩展：Label/Image/Panel/Menu 等未被控件消费的命中，在 MouseUp 时
  若绑定了 click 则触发（Button 保持原路径）。
- Panel 宿主：`_Draw` 改调 `UiDesign_Draw`（不画窗口背景/边框）；
  Window 宿主继续 `UiDesign_DrawWindow`。
- 新控件接线：`dn_state_init/dn_draw_node/DrawOverlay/EndFrame/Mouse*/Key/Char/
  OnIme/Blink/Busy` 各 switch 增加分支；Scroll 需要 wheel（新增
  `UiDesign_Wheel(inst, x, y, delta)`）与 `UiScrollView_Tick`。

值/状态 API（`ui_design.h`）：

```c
int   UiDesign_SetValue(UiDesignInstance *, const char *nodeId, float v);
float UiDesign_GetValue(UiDesignInstance *, const char *nodeId);
int   UiDesign_SetChecked(UiDesignInstance *, const char *nodeId, int on);
int   UiDesign_GetChecked(UiDesignInstance *, const char *nodeId);
int   UiDesign_SetSelected(UiDesignInstance *, const char *nodeId, int index);
int   UiDesign_GetSelected(UiDesignInstance *, const char *nodeId);
int   UiDesign_SetVisible(UiDesignInstance *, const char *nodeId, int on);
int   UiDesign_SetEnabled(UiDesignInstance *, const char *nodeId, int on);
void  UiDesign_Toast(UiDesignInstance *, const char *text, int kind);
void  UiDesign_SetResourceDir(UiDesignInstance *, const wchar_t *dir);
int   UiDesign_Wheel(UiDesignInstance *, float x, float y, float delta);
int   UiDesign_Input(UiDesignInstance *, UINT msg, WPARAM wp, LPARAM lp);
```

setter 同时写 doc 与控件状态，返回 1；节点不存在或类型不适用返回 0。
回调签名不变（`void (*)(void *user, const char *nodeId)`），业务用 Get* 取值。

## 3. 代码生成

- 新字段按类型裁剪输出（延续"只输出非默认且类型/模式有效"的规则）：
  `src/tip/valueMin/valueMax/pageTotal/pageSize/fit/syntax`。
- `locked` 不输出（设计态语义）。
- Panel 宿主 `_Draw` 输出 `UiDesign_Draw`；Window 输出 `UiDesign_DrawWindow`。
- 新控件的 `build_doc` 字段与现有控件同风格。

## 4. 设计器编辑效率

- **剪贴板**：`Ctrl+C/X/V` 复制/剪切/粘贴子树（内部 JSON 序列化，跨视图可用；
  粘贴到当前选中容器或根，ID 重新唯一化）。`Ctrl+A` 选中当前视图全部节点。
- **F2 重命名**：树/画布选中节点后就地编辑 `name`（复用 propForm 覆盖层）。
- **双击就地编辑**：画布双击 Label/Button/Input 等文本控件，直接在节点矩形上
  覆盖编辑框，Enter 提交 / Esc 取消。
- **树滚动与折叠**：去掉宿主/视图/组 4 行硬上限，树行按实际数量扩容 + 滚轮滚动 +
  容器折叠箭头；`treeScroll` 死字段启用。
- **多选批量属性**：多选时属性页显示交集字段，编辑一次应用到全部选中节点。
- **吸附增强**：除同父兄弟边外，增加父容器内边/中线参考线与 4px 吸附。
- **可调面板宽度**：左右面板分隔条拖动（200–480 / 260–560），持久到配置。
- **撤销保留选择**：快照同时记录 selKind/selNode/selSet，恢复后不丢选择。
- **最近文件**：文件菜单"最近打开"子菜单（最多 8 条），存
  `%APPDATA%\cui_designer\recent.txt`。
- 属性行上限 48 → 动态扩容（`d_reserve`），不再静默丢弃。

## 5. 多宿主与工程自包含

脚手架（`designer_scaffold.c`）：

- **多 Window**：>1 个挂视图的 Window 宿主时，app.c 改用低层多窗口壳
  （每窗口 Gfx/Theme/Context + 共享帧时钟 + 手写消息循环，结构取自
  `samples/multiwindow.c`）；每窗口一个 `UiDesignInstance`，事件桩按宿主归属绑定。
  单 Window 保持现有 `UiApp_Run` 模板不变。
- **Dialog 宿主**：生成真实实例与 `UiDesign_DialogOpen/Draw` 调用点
  （在所属 Window 的 frame 里），不再只给注释。
- **Panel 宿主**：生成 `<prefix>_<host>_Draw` 嵌入函数与调用示例注释。
- **自包含**：生成时把 build.mk 引用的 CUI 源/头 + `src/gfx/grain.hlsl` +
  FXC 产物规则拷入工程 `cui/`；build.mk 的 `CUI_ROOT` 默认指向工程内 `cui`，
  环境变量与 `cui_root.txt` 仍可覆盖。`cui/` 已存在时按文件 mtime 同步更新。
- **资源重定位**：Image `src` 与 QR `logoSrc` 指向的本地文件拷入工程 `res/`，
  生成代码里的路径改写为相对 exe 目录；运行时 `UiDesign_SetResourceDir`
  在 `on_init` 里用 `GetModuleFileNameW` 推导。

## 6. 测试与验收

headless 新增断言：

1. 值 API：SetValue/Checked/Selected/Visible/Enabled 往返 + 类型不适用返回 0。
2. 事件触发：Button click、Label/Image click、Input/Checkbox/Switch/Slider/
   Select/Tabs/TextArea/DatePicker/ColorSel change（真实 Draw/Mouse/Key）。
3. 布局：min/max 夹取、grow 权重、全类型 margin、Scroll 内容高度。
4. 新组件：JSON 往返 + codegen 字段 + 运行时 Draw 不崩溃。
5. Panel 宿主 `_Draw` 不含 `DrawWindow`；Window 含。
6. 脚手架：多 Window 壳、Dialog 实例化、`cui/` 源清单存在性、资源拷贝与路径改写。
7. 剪贴板/重命名/批量属性/撤销选择保留（设计器层 headless 可测部分）。

验收：全量 `build.cmd` `=== BUILD OK ===`；designer_test / scaffold_test /
code_edit_test 全绿；生成工程（单窗口、多窗口、自包含）编译冒烟通过且 0CRT；
记录 obj/exe 尺寸增量。

## 7. 尺寸与效率约定

- 延续尺寸优先：新组件优先复用现有控件，不引入新抽象层。
- 每个主线完成后跑一次相关测试；全部完成后一次全量构建。
- 禁止用"启动窗口 + 截图"作为常规验收；编译 + 文件/字符串断言为准。