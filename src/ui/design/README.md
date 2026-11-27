# ui_design 模块

设计器的框架侧实现（`.cui` 文档模型、运行时预览、JSON、代码生成）。
应用外壳在 `samples/designer.c`，不属于本目录。

中性表单内核（schema + 类型元数据 + 布局求解）已抽到 `src/ui/form/`
（`ui/ui_form.h` + `ui_form_layout.c`），设计器与编译式生成代码共享，
不依赖本目录。详见 `src/ui/form/README.md`。

公共 API 仍然只有 `src/ui/ui_design.h`（它 include `ui/ui_form.h`）；
外部（samples / tests）只包含它。
本目录内的 `ui_design_internal.h` 是跨模块私有声明，不对外。

## 模块划分

| 文件 | 职责 |
| --- | --- |
| `ui_design_internal.h` | 0CRT shim、`UiDStr`、跨模块私有 helper 声明 |
| `ui_design_util.c` | `dn_alloc` / `dn_realloc` / `dn_free` / `dn_strdup`，`ds_*` 动态字符串 |
| `ui_design_model.c` | 视图/宿主/节点增删改、单选项组、Tabs 页、默认文档 |
| `ui_design_json.c` | `.cui` v2 JSON 读写（`UiDesign_ToJson` / `FromJson`） |
| `ui_design_io.c` | 符号名表、`LoadFile` / `SaveFile`（UTF-8，去 BOM） |
| `ui_design_runtime.c` | `UiDesignInstance`：组件映射、绘制、鼠标/键盘/IME、对话框、单选同步 |
| `ui_design_codegen.c` | C 代码生成、落盘、逐行 diff、`PreviewAll` |

依赖方向（箭头表示“被使用”）：

```
ui_form (中性内核, 独立)  <- model / json / runtime / codegen
internal.h
   |-- util        <- json / model / runtime / codegen
   |-- model       <- json / runtime / codegen
   |-- json        <- io
   `-- io          <- codegen
```

`util` 与 `model` 不得反向依赖 `json/runtime/codegen`。
新增跨模块 helper 时，在本文件内保持 `static`；确需共享才写进
`ui_design_internal.h` 并去掉 `static`。

## 不变量

- **uid 绑定**：引用型属性存 uid，不存名字；改 uid 时同步所有引用，
  删除节点前先解绑（`UiDesign_FindNodeAt` 等查询返回索引，不返回指针）。
- **View / Host 分离**：View 是可复用内容，不直接入树；Host 持有
  `viewUid` 引用，重复 host 各自独立布局。
- **尺寸模式**：设计器只暴露 Fixed / Fill；加载旧的 AUTO / GROW 时由
  `UiForm_NormalizeSizeModes` 归一化，模型枚举保留仅为兼容。
- **RadioGroup**：以 `owner`（分组所在宿主/视图）为作用域，选项 id 在
  作用域内唯一（`dn_group_id_taken` / `dn_group_unique_id`）。
- **JSON 对称**：模型新增字段必须同时改 `ui_design_json.c` 的读和写，
  否则 `designer_test` 的往返用例会失败。字段顺序与模型结构定义一致。
- **代码生成最小化**：只输出非默认值；类型/模式必须合法，默认值变化要
  同步 `cg_preview_one` 的 diff 基准。

## 新增一种组件

1. `src/ui/form/ui_form_layout.c` 的 `kTypes` 增加名称、默认宽高、容器标志；
2. 模型侧：`AddNode` / 复制 / 释放路径处理该类型的私有字符串或数组；
3. `ui_design_json.c`：写读两侧同时加字段；
4. 若为容器：`src/ui/form/ui_form_layout.c` 的布局分发与 `dn_natural_w/h`；
5. `ui_design_runtime.c`：实例化、绘制、鼠标命中、键盘路由；
6. `ui_design_codegen.c`：生成输出；外壳调色板加条目；
7. 在 `tests/designer_test.c` 补用例（模型/往返/布局至少各一条）。

## 构建

`build.mk` 已把本目录加入包含路径与对象列表：

```
CFLAGS ... /Isrc\ui\design ...
CORE_OBJS ... $(OBJ)\ui_design_util.obj ... $(OBJ)\ui_design_codegen.obj
{src\ui\design}.c{$(OBJ)}.obj:
```

`tools/pcompile.ps1` 递归扫描 `src`，新文件自动并行编译；对象名必须全局唯一。
验证：`build.cmd` 后运行 `bin\cui_designer_test.exe`（基线 989 passed）；
中性布局另由 `bin\cui_form_test.exe` 独立验证（205 passed）。