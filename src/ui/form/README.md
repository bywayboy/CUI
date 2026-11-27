# ui_form 中性表单内核

设计器与编译式生成代码共享的最小公共层：schema、类型元数据、布局求解。
生成应用只链接 `ui_form_layout.obj`（加控件 / gfx），不依赖任何 design 层
（editor / runtime / json / codegen）。

公共 API：`src/ui/ui_form.h`。

## 文件

| 文件 | 职责 |
| --- | --- |
| `ui_form_layout.c` | 类型表 `kTypes` + 纯查询、`NormalizeSizeModes`、绝对/线性/网格/Scroll/Tabs 布局、画布命中 `FindNodeAt`、Grid 列轨道求解 |

## 约束

- **纯计算、零堆分配**：Grid 轨道用栈缓冲（`MAX_COLS = 128`，超出截断），
  不引用 `dn_alloc` / `dn_free`（那是 design/util 的）。0CRT `strcmp` 由
  `crtstub` 提供，本文件只声明原型。
- **链接中性**：本 obj 不得反向依赖 `ui_design_*`。`ui_form.h` 只 include
  `ui/ui_types.h`；布局用到的 `UI_TAB_*` 由 `ui/ui_tab.h` 提供。
- **rects 一致**：设计器预览与生成代码共用这一份布局实现，矩形按构造相同，
  无需像素级 parity。

## UiFormDoc 两种所有权

- 编辑器：堆分配，`UiDesign_Init` / `Free` 管理。
- 生成代码：静态数组 + 字面量初始化，永不 `Free`，内核只读。
  影响布局/命中的活字段（`selected` / `visible` / `enabled` / `value`）由
  类型化 setter 直接写静态表条目；控件交互态在控件 static 里。

## 构建

```
CORE_OBJS ... $(OBJ)\ui_form_layout.obj ...
{src\ui\form}.c{$(OBJ)}.obj:
```

对象名全局唯一；`tools/pcompile.ps1` 递归扫描 `src` 自动并行编译。