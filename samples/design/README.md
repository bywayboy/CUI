# 设计器应用外壳

`samples/design/` 是 CUI 可视化设计器的应用层（原 `samples/designer.c`，6379 行）。
框架侧（文档模型/布局/运行时/代码生成）在 `src/ui/design/`，这里只负责界面编排、
交互和编辑操作。

`designer_internal.h` 是本目录唯一的共享头，不对外；`Designer` 状态与跨模块
函数都在其中声明。

## 模块划分

| 文件 | 职责 |
| --- | --- |
| `designer_util.c` | 状态栏/错误、数字与颜色格式化、宽窄字符串、临时分配 |
| `designer_undo.c` | 撤销栈、编辑框提交、尺寸模式归一化、视图根查询 |
| `designer_file.c` | 打开/保存/生成、预览快照（Tabs / 单选组）与 `UiDesignInstance` 生命周期 |
| `designer_props.c` | 属性行模型、单选组下拉、属性修改与内联编辑 |
| `designer_ops.c` | 节点/宿主/视图/生成组增删改、单选组操作、选择与拖拽辅助 |
| `designer_paint.c` | 设计期静态预览绘制、Tabs 命中、二维码/圆环等特殊节点、选择把手 |
| `designer_canvas.c` | 画布、工具栏（`kToolbarItems`）、导航栏、顶栏、`d_draw_all` |
| `designer_panels.c` | 左侧项目/组件树、校验、约束与对齐、属性面板、状态栏、生成预览 |
| `designer_input.c` | 鼠标/键盘/IME/滚动/定时、命中测试、插入与拖拽移动 |
| `designer_app.c` | `UiApp` 回调、全局 `g_d` 定义、`WinMain` / `startup` |

## 依赖方向

```
util <- undo <- file
            <- props <-> ops      (单选组/节点操作互相调用)
paint <- ops / panels
panels <- canvas <- input <- app
```

允许存在回边（例如 `file` 调 `d_rg`，`props` 调 `d_tabs_add_page`），但只能通过
`designer_internal.h` 的声明。新增函数先在本文件内保持 `static`；确认被其他模块
调用后再去 `static` 并加声明（与 `src/ui/design/README.md` 同一规则）。

## 不变量

- **单一状态**：整个外壳只有 `g_d`，由 `WinMain` 清零；模块间不传上下文结构。
- **预览切换**：进入/退出预览时用 `d_preview_capture_*` / `d_preview_restore_*`
  保存并还原 Tabs 选中页与单选组选中项；任何可能重建文档的路径都要先
  `d_preview_shutdown()`。
- **Tabs 转场**：属性页的切换动画/淡入淡出/反向/时长只写节点模型；设计态即时切页，
  动画只在预览与生成代码里由 `UiTabPager` 执行。
- **布局缓存**：`g_d.layoutReady` 为唯一失效位；改节点几何/文本/边距后必须
  `g_d.layoutReady = 0` 并 `UiApp_Invalidate`，画布与属性面板都依赖它。
- **选择一致**：`selKind` 与 `selWin/selView/selGroup/selNode/selRadioGroup`
  同步更新，统一走 `d_sel_single` / `d_sel_toggle` / `d_sel_radio_group`；
  单选组是元数据行（`DSEL_RADIOGROUP`），没有节点索引。
- **工具栏表单源**：`kToolbarItems` 是图标/动作的唯一来源，`D_TOOL_ITEM_N`
  由 `sizeof` 推导；新增工具只改这一张表与 `d_toolbar_activate`。
- **撤销**：写操作前 `d_undo_push()`（内部做 JSON 快照），拖拽/内联编辑结束
  再提交，避免每帧入栈。

## 加一个可编辑属性

1. `designer_internal.h` 的 `DK_*` 增加 key；
2. `d_build_props` 添加行（标签、类型、初值）；
3. `d_prop_cycle`（枚举/布尔）或 `d_prop_apply_text`（文本）处理新 key；
4. 若值来自模型新字段，先在 `src/ui/design/ui_design_model.c` 与
   `ui_design_json.c` 同时加字段，再回到这里接属性行。

## 构建

`build.mk` 已把本目录加入包含路径与对象列表：

```
CFLAGS ... /Isamples ...
DESIGNER_OBJS = $(OBJ)\designer_util.obj ... $(OBJ)\designer_app.obj
{samples\design}.c{$(OBJ)}.obj:
```

`build.cmd` 的 `build\headers.mk` 同时扫描 `src` 和 `samples`，
`tools/pcompile.ps1` 递归扫描 `samples`；对象名需全局唯一。
验证：`build.cmd` 后运行 `bin\cui_designer_test.exe`（基线 948 passed）并启动
`bin\cui_designer.exe` 冒烟。