# CUI — 即时模式自绘 UI 库（从 RMControl 安装器抽出）

CUI 是安装器界面层（`installer/src/ui` + `gfx` + 自绘 `UiEdit`）的独立工程：
纯 C/C++、零 CRT、Direct2D + DirectComposition 渲染，自带一套"hover/press/focus
平滑 + 转场补间"的轻动画内核，以及支持中文输入法（IMM32）的单行编辑框
`UiEdit` 与多行 `UiTextArea`（动态容量）；上层组件覆盖 Markdown 渲染
（含 GFM、`:::` 容器、数学公式与多 run 富文本层）、滚动虚拟列表、Tab、
弹层/菜单/对话框、日期选择、分页、导航、图片、网络（HTTP/WS/WSS，含服务端）
与 WebView2 宿主（纯 C COM、DComp 视觉托管 / ULW 窗口模式回退）。

工程包含多个样例，公共代码在 `src/ui`：

- `src/demo.c`：**标准样例（约 340 行）**。基于 `UiApp` 壳 + `UiInput` 表单 +
  `UiButton/Panel/ProgressBar` + `UITheme` + 合成器 `UiToast`（`GfxLayer`），
  只写业务 UI。
- `samples/minimal.c`：最小接入（约 150 行，含注释），一个输入框 + 提交/退出。
- `samples/advanced.c`：完整高级样例，保留手写 WndProc、合成器进度 overlay、
  原生 Toast 层级/重绘隔离与全部输入法细节。
- `samples/multiwindow.c`：多窗口样例。两个 HWND 各自拥有 Gfx / UiTheme /
  UiContext / UiProgress / UiToast，共享一个帧时钟和消息循环；主题全局同步，
  进度/Toast 独立；支持禁用父窗口的模态对话框，关闭主窗会连带退出。
- `samples/mvvm.c`：ButtonGroup + MVVM-lite。普通/单选/多选融合按钮组，
  selected/mask/focus 存在 ViewModel 字段，命令在 after_frame 执行；顶部
  样式条演示 `Ui_ButtonEx` 的 solid/plain/text/dashed/round。
- `samples/scrollview.c`：ScrollView 样例。10,000 行固定高度虚拟列表 +
  40 个变高卡片（measure 缓存/展开收起）；滚轮平滑、甩动惯性、触摸回弹、
  el-scrollbar 风格自动隐藏滚动条。
- `samples/grid.c`：Grid + ScrollView 仪表盘。固定/auto/1fr 三列、跨行跨列、
  隐式行、dense 回填空洞；点击卡片展开后内容高度与滚动范围即时更新。
- `samples/markdown.c`：**Markdown 阅读器 + 编辑器**。分级标题目录（折叠/
  跟随高亮）、前进后退、地址栏（本地文件与 http/https）、源码编辑实时预览、
  亮暗切换、远程图片；自带一份覆盖 GFM 表格、代码块、任务列表、图片对齐、
  `:::` 容器、数学公式（行内/行间/matrix/aligned/cases）与 `div/p/center`
  排版标签的演示文档；无边框标题栏可拖动、双击最大化。
- `samples/tabs.c`：TabBar + TabPager。LINE/PILL/CARD header、指示条滑动、
  横向/纵向/仅淡入转场、reverse、转场输入锁和键盘导航；概览页带
  Segoe MDL2 Assets glyph 图标示例。
- `samples/icons.c`：图标组件样例。按钮 + 图标、Toast 按 kind 自动图标、
  TabBar 图标 + 页面大图标；触发信息/成功/错误 Toast。
- `samples/controls.c`：表单控件样例。Checkbox/Group、RadioGroup、Switch、
  Slider、IconButton + Tooltip；键盘导航和 disabled 状态。
- `samples/overlays.c`：弹层样例。`UiPopupManager` + 单选/多选 Select、
  可搜索多选标签（内嵌 `UiEdit` + IME）+ 下拉菜单 + 右键上下文菜单；
  长列表滚动、点击外部/Esc 关闭、焦点回归；窗内 Dialog 与危险操作确认框，
  支持开合动画、Tab 焦点循环、嵌套 Select 和背景输入阻断；自定义 Dialog
  包含可编辑备注 TextArea。
- `samples/textarea.c`：多行编辑器样例。软换行、垂直滚动、选区、剪贴板、
  IME、readonly/disabled；7000+ 字符动态追加与中段编辑。
- `samples/webview.c`：WebView2 宿主样例。CUI 顶栏 + 内容区网页；
  DComp 视觉托管（无 DComp 时窗口模式回退）；鼠标/滚轮转发、键盘键入、
  虚拟主机映射、Host↔页面双向消息（按钮发 JSON，页面回执）、新窗口/下载/
  脚本对话框/标题/历史事件；底栏实时显示 P0 事件计数。网页资源在
  `samples/webview_test.html`。
- `samples/nav.c`：多级导航菜单样例。水平/垂直切换、图标 rail、水平尾部
  `>>` 收起、垂直高度不足时的底部 `>>`、多级子菜单、选中路径面包屑；
  子菜单超高时用"更多 >>"续页，不出现滚动条。
- `samples/theme_editor.c`：主题编辑器（CUI Theme Studio）。基础/高级两档令牌
  列表（15 个常用项带中文短名，可一键展开全量 73 项）；点选右侧预览元素即可
  定位令牌（悬停显示令牌名，点到高级令牌自动切高级视图）；Light/Dark 双模式
  全量 68 色 + 5 圆角编辑，HSV/透明度拾取、HEX 键入、对比度提示、另一模式
  对照色块；右侧组件预览实时换肤；**抽卡**一键生成 3 套候选配色（同种子驱动
  Light/Dark、模板受控变换、对比度自动校验），可分别锁定主色/中性色/语义色
  后重抽，单步撤销；工程自动保存到 exe 旁 `theme_editor.palette`，一键生成
  可回贴 `ui_theme.c` 的 `theme_apply_preset()` 并保存/复制。
- `samples/zipres.c`：**内嵌资源包样例**。启动挂载 RCDATA(101) 里的 ZIP，
  左侧用 `UiImage_LoadUrl("res://icons/logo.svg")` 渲染矢量图标（改窗口或
  切换 fit 时按新视区重栅格化）；中间列出包内条目，点击右侧预览文本；
  “流式读取”以 17 字节分片验证 `UiRes_Open/UiRes_ReadChunk`；
  “负例读取”验证缺失条目返回 `UI_RES_E_NOTFOUND` 而不崩溃。
  开发期设 `CUI_RES_FILE=<zip>` 可热替换内嵌包，无需重编。
- `samples/gallery.c` + `samples/gallery_docs.c` + `samples/gallery_icons.c`：**综合组件画廊（约 12000 行）**。
  左侧导航列出全部 32 页（31 个组件/能力页 + 欢迎页），每页六个标签：**演示**（真实可
  操作组件）、**属性**（改参数右侧预览实时变化，**右下角同步生成可复制的创建
  代码**，Consolas 深色代码面板随属性逐项刷新）、**文档 / API / 最佳实践**（由
  内置 `UiMarkdown` 组件渲染的 GFM 文档）、**事件**（该组件的事件模型 + 接线
  代码示例，底部是**实时事件日志**——去「演示」页操作组件，每次事件响应都
  会写入状态栏并出现在这里）。
  侧边导航本身是自绘控件示范（ScrollView + `Ui_State` 即时注册）；顶栏主题切换、
  弹层统一走一个 `UiPopupManager`；覆盖 Button/ButtonGroup/Icon（**1386 个
  MDL2 glyph 官方档案全量**，按名称/码点搜索 + PUA 分区过滤 + 虚拟滚动 +
  点击复制码点并显示用法代码，且与属性页代码联动）/Input/TextArea/Checkbox/Radio/Switch/Slider/
  Select/DatePicker/Tabs/Nav/Pagination/ScrollView/Layout/Dialog/Menu/Toast/
  Tooltip/Progress/Image/Markdown/Theme/网络与定时器/**WebSocket 客户端与
  服务端（本机 18082 回显联调，广播）**/**WebView2 网页（默认百度，DComp
  视觉托管/ULW 回退）**/**App 框架（壳回调实时监视器）**。
- `samples/gallery_docs.c` 的四段文档（doc/api/events/best，共 112+ 段 Markdown）
  都是纯 UTF-8 常量数组，可作为「怎么写组件文档」的模板；事件段统一按
  「事件怎么产生 → 接线示例 → 本页怎么接的」三段式组织。

> 来源：RMControl `installer/src`（提交 `1bc6929` 时的实现）。
> 安装器目前仍保留自己的副本；CUI 是**独立可复用**版本，后续可让安装器切到它。
>
> 完整白皮书（架构、接入步骤、API、IME、0CRT、排错与配方）：[docs/CUI-使用白皮书.md](docs/CUI-使用白皮书.md)。

---

## 1. 目录结构

```
CUI/
├─ build.cmd              MSVC x64 构建入口（载入 VS 环境 / 头文件清单 / 0CRT 校验）
├─ build.mk               NMAKE 增量构建图（编译、着色器、链接）
├─ README.md              本文档
├─ docs/
│  ├─ CUI-使用白皮书.md   详尽的使用/接入/排错文档
│  ├─ CUI-ScrollView-设计方案.md  ScrollView 架构/缓存/物理/取舍
│  ├─ CUI-Tab-设计方案.md  TabBar/TabPager 结构与转场设计（含 CARD 计划）
│  ├─ CUI-弹层与选择控件-设计方案.md  弹层管理器 + Select/Menu 状态与命中路由
│  ├─ CUI-TextArea-设计方案.md  动态文本/增量布局/IME 代理/滚动设计
│  ├─ CUI-导航菜单-设计方案.md  多级导航/溢出分页/无滚动弹层/选中路径
│  ├─ CUI-分页-设计方案.md  行内分页：页码窗口/宽度退化/保持首条位置
│  ├─ CUI-日期选择-设计方案.md  DatePicker 四模式/双联动范围/时间列/键入校验
│  ├─ CUI-网络层-设计方案.md  IOCP+SChannel/自研 DNS/APC 归位/定时器/验证判据
│  ├─ CUI-图片-设计方案.md   UiImage：WIC 解码/URL-文件-内存/GPU loading/失效
│  ├─ CUI-Markdown-设计方案.md  块/行模型/懒测量/富文本层/容器标签/锚点与性能
│  ├─ CUI-WebView2-设计方案.md  纯 C COM / 共享环境 / 视觉托管 / 输入与回退
│  └─ CUI-主题编辑器-设计方案.md  令牌快照/双模式编辑/拾取器/代码生成/持久化
├─ samples/
│  ├─ minimal.c           最小接入样例
│  ├─ advanced.c          高级样例（overlay/Toast/IME 全细节）
│  ├─ multiwindow.c       多窗口样例（全局主题/独立进度/模态对话框）
│  ├─ mvvm.c              ButtonGroup + MVVM-lite 表单
│  ├─ scrollview.c        ScrollView：10k 行 + 变高卡片 + 惯性/回弹/滚动条
│  ├─ grid.c              Grid + ScrollView：20 卡片仪表盘 / span / dense / 展开
│  ├─ markdown.c          Markdown 阅读器 + 编辑器：目录树/历史/本地与远程文档
│  ├─ tabs.c              TabBar/TabPager：LINE/PILL/CARD + 四向转场 + 输入锁
│  ├─ icons.c             按钮/Toast/TabBar 图标样例（MDL2 glyph）
│  ├─ controls.c          Checkbox/Radio/Switch/Slider + Tooltip
│  ├─ overlays.c          Select/Menu + Dialog/ConfirmDialog（含 TextArea 测试）
│  ├─ textarea.c          多行文本：软换行/滚动/选择/IME/readonly
│  ├─ datepicker.c        DatePicker 四模式 + ±30 天边界演示
│  ├─ pagination.c        行内分页：数字/紧凑/极简三态 + 每页条数 + 键盘
│  ├─ net.c               网络层：HTTP(S) / WebSocket(wss) / UiTimer
│  ├─ ws_server.c         WebSocket 服务端：ws/wss / 回显 / 广播 / 连接日志
│  ├─ image.c             图片：URL / 本地文件 / 内存 + GPU loading
│  ├─ zipres.c            内嵌资源包：RCDATA 挂载 / 条目列表 / res:// SVG / 流式
│  ├─ webview.c           WebView2：视觉托管 / 窗口回退 / 输入 / 虚拟主机
│  └─ theme_editor.c      主题编辑器：双模式 68 色 + 5 圆角 / 预览 / 导出预设
├─ tests/
│  ├─ net_test.c          headless + 实网断言（CUI_NET_LIVE=1）
│  ├─ ui_theme_edit_test.c 主题令牌/工程文件/导出/HEX/对比度断言
│  ├─ md_test.c           解析器金样断言（块/行内/表格/容器/锚点/性能上限）
│  ├─ md_ui_test.c        渲染断言（盒模型/高度收敛/跳转落点/当前章节）
│  ├─ md_math_test.c      数学公式：LaTeX 子集排版与尺寸断言
│  ├─ gfx_rich_test.c     多 run 富文本层（布局/颜色/装饰/命中/范围矩形）
│  ├─ net_server_http.ps1 本机 HTTP 测试服务器（18080，含 keep-alive）
│  ├─ net_server_ws.ps1   本机 WS 回显（18081）
│  ├─ net_server_wss.ps1  本机 WSS 回显（18082，自签证书）
│  └─ gen_test_cert.ps1   生成 build\test_wss.pfx（WSS 服务端自测，用完即移出证书库）
└─ src/
   ├─ demo.c              标准样例（UiApp 壳 + 组件，约 340 行）
   ├─ edit.c / edit.h     自绘单行编辑框 UiEdit（选区/剪贴板/滚动/IME 组合）
   ├─ log.c / log.h       调试日志（默认 SC_LOG_ENABLE=0 全关；开发加 /DSC_LOG_ENABLE=1，文件落盘再加 /DSC_LOG_FILE）
   ├─ lib/crtstub.c       0CRT 存根（mem*/str*/sprintf/malloc/浮点等）
   ├─ lib/heap.*          通用侵入式最小堆（IO 定时器 + UiTimer 共用）
   ├─ net/
   │  ├─ ui_net.h         公开 API：UiNet / UiHttp / UiWs / 错误码 / 配置
   │  ├─ ui_ws_server.h   公开 API：UiWsServer / UiWsConn（ws/wss 服务端）
   │  ├─ ui_net.c         IO 线程 + IOCP + 命令队列 + APC 归位 + 关闭哨兵
   │  ├─ net_tcp.c        ConnectEx / 重叠收发 / 引用计数释放
   │  ├─ net_dns.c        自研 DNS：服务器发现 / hosts / A+AAAA / TC→TCP / 缓存
   │  ├─ net_tls.c        SChannel 握手 / 就地加解密 / 证书链+主机名校验 / pinning
   │  ├─ net_tls_server.c SChannel 服务端：PFX/证书库凭据 + AcceptSecurityContext
   │  ├─ net_http.c       HTTP/1.1 / chunked / keep-alive 池 / 重定向 / 代理隧道
   │  ├─ net_ws.c         WS 握手 / 帧编解码 / 心跳 / 退避重连
   │  ├─ net_ws_server.c  AcceptEx / Upgrade / 帧会话 / ping-pong / 广播 / 关闭握手
   │  └─ net_internal.h   内部结构（NetIo/NetConn/NetSrv/命令/事件）
   ├─ gfx/
   │  ├─ gfx.h            后端无关 2D 接口（DIP 坐标 / 0xAARRGGBB）
   │  ├─ gfx_d2d.cpp      Direct2D + DWrite + D3D11/DComp 实现（ULW 回退）
   │  ├─ gfx_rich.cpp     多 run 富文本布局（颜色/粗斜体/下划线/字体/对齐/行距）
   │  └─ grain.hlsl       自定义 D2D 颗粒像素着色器（fxc 离线编译）
   └─ ui/
      ├─ ui_types.h       矩形/颜色/稳定 ID（FNV）
      ├─ ui_context.*     即时模式上下文：注册/命中/z-index/拖动/单帧事件
      ├─ ui_layout.*      UiStack / measure 协议（UiFlex 兼容）：矩形、min/pref 尺寸与两遍求解
      ├─ ui_grid.*        Grid 布局：fixed/auto/fr、minmax、span、隐式轨道、dense
      ├─ ui_button_group.* 融合按钮组管理器（NORMAL/SINGLE/MULTI + 键盘）
      ├─ ui_scroll.*       滚动容器 + 高度 measure 缓存/可见区间/滚动条
      ├─ ui_tab.*          TabBar（LINE/PILL/CARD）+ TabPager 转场
      ├─ ui_icon.*         图标 GLYPH 后端（Segoe MDL2 Assets）
      ├─ ui_controls.*     Checkbox/Radio/RadioGroup/Switch/Slider
      ├─ ui_popup.*        弹层定位 + UiPopupManager（外部点击/Esc/焦点回归）
      ├─ ui_dialog.*       窗内 Dialog / ConfirmDialog（动画/焦点循环/输入隔离）
      ├─ ui_select.*       Select 下拉（长列表滚动/禁用项/键盘）
      ├─ ui_textarea.*     多行文本：动态缓冲/增量布局/IME/选择
      ├─ ui_datepicker.*   DatePicker：四模式触发器/月历/范围/时间列/键入
      ├─ ui_image.*        Image：WIC 解码/URL-文件-内存/GPU loading/fit/淡入
      ├─ ui_datetime.*     0CRT 日期数学：civil↔day-number/格式化/解析
      ├─ ui_menu.*         Menu / 右键上下文菜单（分隔/禁用/危险项）
      ├─ ui_nav.*          多级导航菜单：水平/垂直/rail、>> 溢出、无滚动分页
      ├─ ui_md_parse.*     Markdown 解析：块/行内/表格/容器标签/锚点索引
      ├─ ui_md.*           渲染：块→行模型/懒测量/富文本 draw/滚动跳转与当前章节
      ├─ md_math.*         数学公式排版（LaTeX 子集：分式/根式/矩阵/cases）
      ├─ ui_pagination.*   行内分页：页码窗口/宽度退化/保持首条/键盘
      ├─ ui_tooltip.*      悬停延迟提示
      ├─ ui_theme.*       颜色/字体令牌（亮/暗 + 自定义 5 语义色）
      ├─ ui_theme_edit.*  令牌表/工程文件/HEX/对比度/预设代码生成
      ├─ ui_paint.*       Ui_DrawSurface：填充/描边/光晕的统一外观
      ├─ ui_anim.*        动画内核（指数平滑 + 显式补间，固定池零分配）
      ├─ ui_frame.*       vsync 对齐的帧时钟（合成器时钟 / 高精度定时器）
      ├─ ui_timer.*       GUI 定时器（最小堆 + waitable timer，After/Every/Cancel）
      ├─ ui_ime.c/h       输入法适配（组合串/候选窗/密码框禁用）
      ├─ ui_widgets.*     Button / Panel / ProgressBar 组件
      ├─ ui_toast.*       渐变 Toast（GfxLayer 画一次 + DWM 补间；ULW 回退）
      ├─ ui_input.*       表单输入（焦点/光标/拖选/键盘/IME）
      ├─ ui_progress.*    进度条（6 秒循环 + GfxOverlay + 回退 + 暂停）
      └─ ui_app.*         可选窗口壳（消息/DPI/IME/动画节拍）
```

---

## 2. 构建与运行

要求：Windows 10 1809+，Visual Studio 2019/2022/2026（C++ 桌面工作负载，
含 Windows SDK `fxc.exe`，用于离线编译自定义效果着色器）。

```bat
cd C:\Users\Administrator\CUI
build.cmd
bin\cui_minimal.exe     REM 最小样例
bin\cui_demo.exe        REM 标准样例 (UiApp + 组件)
bin\cui_advanced.exe    REM 高级样例 (overlay/Toast/IME 细节)
bin\cui_multi.exe       REM 多窗口样例
bin\cui_mvvm.exe        REM ButtonGroup + MVVM-lite
bin\cui_scroll.exe      REM ScrollView（10k 行 / 变高卡片 / 惯性/回弹）
bin\cui_tabs.exe        REM TabBar + TabPager（LINE/PILL/CARD / 四向转场）
bin\cui_icons.exe       REM 按钮 / Toast / TabBar 图标（MDL2 glyph）
bin\cui_grid.exe        REM Grid + ScrollView：20 卡片仪表盘 / span / dense / 展开
bin\cui_controls.exe    REM Checkbox / Radio / Switch / Slider / Tooltip
bin\cui_overlays.exe    REM Select/Menu + Dialog/ConfirmDialog（含 TextArea 测试）
bin\cui_textarea.exe    REM 多行文本：软换行 / 滚动 / 选择 / IME
bin\cui_nav.exe         REM 导航菜单：水平/垂直/rail / >> 溢出 / 多级子菜单
bin\cui_datepicker.exe  REM DatePicker：日期 / 日期+时间 / 范围 / 范围+时间
bin\cui_pagination.exe  REM 分页：数字/紧凑/极简三态 + 每页条数 + 键盘翻页
bin\cui_net.exe         REM 网络层：HTTP(S) / WS / WSS / UiTimer
bin\cui_ws_server.exe   REM WebSocket 服务端：WS/WSS / 回显 / 广播
bin\cui_net_test.exe    REM 网络层断言（CUI_NET_LIVE=1 跑实网，需先起 tests\net_server_*.ps1）
bin\cui_image.exe       REM 图片：URL / 文件 / 内存 + GPU loading 动画
bin\cui_zipres.exe      REM 内嵌资源包：RCDATA ZIP / 条目预览 / res:// SVG / 流式读取
bin\cui_webview.exe     REM WebView2：DComp 视觉托管 / ULW 窗口回退 / 输入
bin\cui_markdown.exe    REM Markdown 阅读器 + 编辑器：目录树 / 历史 / 本地与远程
bin\cui_md_test.exe     REM Markdown 解析器断言（金样 / 性能上限）
bin\cui_md_ui_test.exe  REM Markdown 渲染断言（盒模型 / 跳转落点 / 当前章节）
bin\cui_md_math_test.exe REM 数学公式排版断言
bin\cui_gfx_rich_test.exe REM 多 run 富文本层断言
bin\cui_theme_editor.exe  REM 主题编辑器：基础/高级令牌 / 预览点选 / 导出预设
bin\cui_theme_edit_test.exe REM 主题令牌与代码生成断言
bin\cui_gallery.exe     REM 组件画廊：32 页 / 演示+属性+实时代码+文档+API+事件日志+最佳实践 / WebView2 网页 / WS 联调
```

构建是 **增量** 的：`build.cmd` 生成头文件清单后调用 `nmake`，只重编比
`.obj` 新的源文件；任一 `src/**/*.h` 或 `build.mk`（编译/链接参数）变化会
重编全部对象。首次构建或需要彻底重来用 `build.cmd clean`。构建是 **0CRT**：
`/NODEFAULTLIB` + `/ENTRY:startup`，由 `crtstub.c` 提供
`startup -> WinMain`、/GS/SEH 运行时、SSE2/AVX2/ERMSB 内存与字符串、完整
printf（flags/宽度/精度/length）和分配器；`mem_avx2.c` 单独 `/arch:AVX2`。
脚本用 `/Oi- /GS- /Gs32768`，最后用 `dumpbin` 检查导入表里没有
`msvcrt/ucrtbase/api-ms-win-crt-*`，有就直接判失败。

`cui_webview.exe` 额外需要：系统安装 **WebView2 Evergreen Runtime**，且
`WebView2Loader.dll` 与 exe 同目录。构建不再自动复制 Loader，发布/安装阶段
需从 `third_party/webview2/x64/` 取对应架构文件放到 exe 旁；SDK 头文件只
参与编译，不随程序分发。

---

## 3. 分层

```
应用 (demo.c / installer)
   │  布局 + 业务状态 + 消息分发
   ▼
ui_paint / ui_theme        控件表面与设计令牌
ui_context / ui_anim      交互状态机 + 动画
ui_layout / ui_grid       measure 协议 / Flex / Grid 矩形求解
ui_scroll                 视口 / measure 缓存 / 滚动物理 / el-scrollbar
ui_ime + edit             编辑控件与输入法
   ▼
gfx (gfx.h → gfx_d2d.cpp) 形状/文本/裁剪/位图/脏区/透明度
   ▼
Direct2D / DWrite / D3D11 / DirectComposition（失败回退 UpdateLayeredWindow）
```

**即时模式**：没有控件对象树。每帧按顺序"画 + 注册"，`Ui_State()` 用稳定 `UiId`
读取本帧交互；`Ui_EndFrame()` 清空单帧事件（`clicked/released/down`）。

---

## 4. 最小接入（10 步）

```c
#include "gfx/gfx.h"
#include "ui/ui_context.h"
#include "ui/ui_theme.h"
#include "ui/ui_paint.h"
#include "ui/ui_frame.h"
#include "ui/ui_ime.h"
#include "edit.h"

static Gfx *gfx; static UiTheme theme; static UiContext ui;
static UiFrameClock clock; static UiIme ime; static UiEdit ed;

/* WM_CREATE */
Gfx_Init(&gfx, hwnd);
UiTheme_Init(&theme, gfx);
Ui_ContextInit(&ui, hwnd, gfx, &theme);
UiIme_Init(&ime, hwnd);
Edit_Init(&ed, 63, 0, NULL);
UiFrame_Init(&clock, hwnd);

/* WM_PAINT（先 EndPaint，再自己渲染） */
Gfx_Resize(gfx, wPx, hPx, scale);
Ui_SetViewport(&ui, wPx / scale, hPx / scale, scale);
Ui_SetFocusId(&ui, focused_edit_id);
Gfx_SetDirtyRect(gfx, &ps.rcPaint);        /* 脏区，可按帧增量 */
Gfx_Begin(gfx);
Ui_BeginFrame(&ui);
/* ... Uicontrols ... */
Ui_EndFrame(&ui);
Gfx_End(gfx);                              /* Present，内部等 vsync */

/* 鼠标 */
Ui_OnMouseMove(&ui, x / scale, y / scale);
Ui_OnMouseDown(&ui, x / scale, y / scale);
Ui_OnMouseUp(&ui, x / scale, y / scale);
Ui_OnMouseLeave(&ui);  Ui_OnCaptureChanged(&ui);

/* 动画主循环 */
if (Ui_AnimBusy(&ui)) {
    double t0 = UiFrame_Now();
    Ui_AnimAdvance(&ui, (float)UiFrame_Tick(&clock));
    InvalidateRect(hwnd, NULL, FALSE); UpdateWindow(hwnd);
    UiFrame_Delay(&clock, clock.periodMs - (UiFrame_Now() - t0));
} else {
    MsgWaitForMultipleObjectsEx(0, NULL, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
}
```

按钮/关闭键统一用 `Ui_DrawSurface()`：

```c
UiSurfaceStyle ss = {0};
ss.bg = 0xFFFFFFFF; ss.hoverBg = 0xFFF1F3FA; ss.pressBg = 0xFFE4E8F5;
ss.radius = 7; ss.borderW = 1; ss.border = 0xFFDEE5F2;
ss.glow = Ui_ColorAlpha(theme.blue2, 110);
ss.glowW = 4; ss.glowMask = UI_GLOW_HOVER;
UiWidgetState st = Ui_DrawSurface(&ui, Ui_Id("btn", 0, 0), rc, &ss, 1);
if (ui.clicked == Ui_Id("btn", 0, 0)) { /* 动作推迟到帧结束后执行 */ }
```

---

## 5. API 速查

| 模块 | 关键函数 | 说明 |
|---|---|---|
| `Gfx` | `Gfx_Init/Shutdown/Resize` | D2D 设备与绘制表面；resize 按 DPI 重建 |
| | `Gfx_Begin/End/Clear` | 一帧；`End` 提交并在内部等 vsync |
| | `Gfx_FillRoundRect[GradV/H/MultiGrad]` `Gfx_StrokeRoundRect` | 圆角矩形/渐变/描边 |
| | `Gfx_Corners/CornersAll` `Gfx_FillRoundRectCorners[GradV]` `Gfx_StrokeRoundRectCorners[Dashed]` | 每角独立圆角（0.25 DIP 几何缓存）+ 虚线描边 |
| | `Gfx_DrawGlowRect` | 预烘焙柔光纹理 + 一次 DrawBitmap；按尺寸/圆角/颜色/DPI 缓存 |
| | `Gfx_Text/TextWidth/TextHeight` | UTF-8 文本，DirectWrite 排版 |
| | `Gfx_RichCreate/Destroy` `Gfx_RichColor/Bold/Italic/Underline/Strike/FontFamily` | 多 run 富文本（UTF-16 码元范围）：逐范围颜色/粗斜体/下划线/删除线/等宽字体；布局与设备无关 |
| | `Gfx_RichSetAlign/Width/Height/Draw/HitTest/RangeRects` | 段落对齐、尺寸、绘制、点→码元偏移、范围矩形（选区/链接高亮）；`RichInlineImage/Custom` 挂行内对象 |
| | `Gfx_CreateFont/Gfx_CreateFontFamily` | 字体创建；后者校验字体族，用于 MDL2 icon font |
| | `Gfx_PushClip/PopClip` `Gfx_PushRotate/PopTransform` `Gfx_SetDirtyRect` `Gfx_IsVisible` `Gfx_PushAlpha/PopAlpha` | 裁剪/绕点旋转/脏区/可见性/整帧透明度 |
| | `Gfx_CreateOverlay/OverlaySetReveal/OverlaySetRect/OverlaySetOpacity/OverlayAlive/OverlayDestroy` | 合成器动画 overlay（仅 DComp；ULW 返回 NULL） |
| | `Gfx_CreateLayer/LayerDraw/LayerSetOpacity/LayerResize/LayerAlive/LayerDestroy` | 通用合成器图层：独立 swapchain + 绘制回调 + DWM opacity 补间 |
| | `Gfx_CreateBlur/Shadow/ColorMatrix/Grain` `Gfx_DrawWithEffects` | D2D 内置效果 + 自定义 HLSL（离线 fxc）；离屏内容→效果链→合成 |
| | `Gfx_SetFrameEffects` `Gfx_EffectSetColorMatrix` | 整帧后处理（颜色矩阵/无障碍）；只覆盖主窗 uiTarget |
| `UiLayout` | `Ui_StackBegin/Take/TakeFill/TakeRight/TakeAligned` | 游标布局：padding/gap、固定+Fill |
| | `Ui_FlexRow/Ui_FlexCol` | basis+grow 权重、min/max；零分配 |
| | `UiMeasure` + `Ui_MeasureNormalize` | 控件按 `maxW` 报告 `minW/prefW/minH/prefH/baseline`；宽度受限时 `prefH` 为换行后高度 |
| | `Ui_FlexMeasure` | 自然尺寸：行 = min/pref 宽度之和 + gap，列 = 高度之和 + gap；交叉轴夹 `minCross/maxCross` |
| | `Ui_FlexLayout` | 两遍求解：`min~pref` 等比压缩、富余按 grow 扩张、低于 min 允许溢出；行支持基线对齐；≤32 项零堆分配 |
| | `Ui_GridMeasure` `Ui_GridLayout` | 显式/隐式轨道、fixed/auto/fr、minmax、span、dense；fr 以内容 min 为基再分配富余；≤24 轨道/项、512 格零堆分配 |
| | `UiFixedSize` + `Ui_MeasureFixed/Ui_FixedItem` | 固定/弹簧项适配器：固定宽 `{w,0}`、弹簧 `{0,0}+grow`；交叉轴默认铺满 |
| `UiContext` | `Ui_BeginFrame/EndFrame` | 一帧的注册周期；EndFrame 清单帧事件 |
| | `Ui_State` `Ui_StateInstant` `Ui_DrawSurface` | 平滑交互状态 / 列表项瞬时状态 / 统一表面 |
| | `Ui_PushLayer/Ui_PopLayer` | z-index 注册层；命中取最高 z |
| | `Ui_PushClipRect/Ui_PopClipRect` | 输入命中裁剪（与 Gfx clip 配套） |
| | `Ui_RegisterWheelTarget/Ui_OnMouseWheel` | 滚轮目标路由；`UiApp` 已接 `WM_MOUSEWHEEL` |
| | `Ui_SetModal` `Ui_SetNavId` | 模态 blocker / 非文本控件键盘导航焦点 |
| | `Ui_OnMouse*` `Ui_SetFocusId` | 输入与键盘焦点 |
| | `Ui_SetCursor` `Ui_CursorAt` `Ui_CursorHandle` | 控件声明光标形状（IBEAM/HAND/SIZE_NS/SIZE_WE）；`UiApp` 已接 `WM_SETCURSOR` + 帧末应用 |
| `UiButtonGroup` | `Init/SetSelected/SetMask/SetFocusVisible/Draw/Key` | 融合按钮组：NORMAL/SINGLE/MULTI、selected/mask/focus |
| `UiScrollView` | `Init/Begin/End/Tick/Busy/Cull/ContentRect` | 视口/offset/裁剪/滚动条；内容尺寸由应用 measure |
| | `SetPadding/ContentWidth` `UiScrollPadding` | 四向内边距 + 滚动条预留槽，thumb 不遮挡内容 |
| | `ScrollTo/EnsureVisible/Fling/Wheel` | 平滑定位/滚入视口/惯性/手动滚轮 |
| `UiScrollLayout` | `Init/SetFixed/SetCount/SetWidth/ItemNeedsMeasure` | 高度缓存 + 前缀 y + contentH；固定/变高 |
| | `SetItemHeight/Commit/VisibleRange/ItemRect` | 失效项重测、布局提交、可见区间和项矩形 |
| `UiTabBar` | `Init/SetSelected/SetDisabledMask/SetFocusVisible/Draw/DrawEx/DrawActive/DrawActiveEx/ActiveRect/Key` | LINE/PILL/CARD header、图标 tab、指示条滑动、禁用/键盘 |
| `UiTabPager` | `Init/GoTo/Tick/Busy/Draw` | 横/纵/淡入转场、reverse、页面输入锁 |
| | `UiTabStyle_Line/Pill/Card` | header 样式 token（提示：CARD 需 DrawActive 两阶段） |
| `UiIcon` | `UiIcon_Glyph/UiIcon_Draw` `Gfx_CreateFontFamily` | 图标字体 glyph（Segoe MDL2 Assets），主题 tint/禁用/DPI |
| `UiControls` | `Checkbox/CheckboxGroup/Radio/RadioGroup/Switch/Slider` | 表单控件；RadioGroup 为透明语义组，Radio 几何由调用方布局；应用持有状态、键盘/禁用、Slider hover/press 反馈 + 抓取偏移跟手拖动 |
| `UiPopup` | `UiPopup_Place` | below/above/right/left 翻转 + 视口夹取 |
| `UiPopupManager` | `Init/BeginFrame/IsOpen/AnyOpen/Open/Close/Key` | 单弹层、点击外部/Esc 关闭、焦点回归、弹层打开时底层不参与命中 |
| `UiSelect` | `Init/Shutdown/SetItems/SetSelected/SetDisabledMask/SetScrollSmoothing/Busy` | 单选/多选下拉；列表复用 `UiScrollView`（平滑滚轮/thumb 拖动/轨道翻页）、禁用项、键盘 |
| | `SetMultiple/SetMask/GetMask` | 多选（32 位 mask）；触发器摘要 `A, B +N` |
| | `SetFilterable/AttachIme/SearchActive/Char/OnIme/Blink` | 顶部搜索框（UiEdit + IME），ASCII 大小写不敏感过滤 |
| | `SetPlaceholder/SetSearchHint` | 持久 placeholder（`Ui_Select` 参数优先）与搜索框提示 |
| | `Ui_Select/UiSelect_DrawPopup/UiSelect_Key` | 触发器与帧末列表分离绘制；右侧矢量 chevron 180ms 旋转 |
| `UiMenu` | `Init/SetItems/OpenAt/UiMenu_Draw/UiMenu_Key` | 下拉/右键菜单；分隔/禁用/危险/快捷键提示 |
| `UiDialog` | `Init/AttachIme/SetFocusOrder/Open/Close/IsOpen` | 窗内模态；焦点保存/恢复、Tab 循环、背景输入隔离 |
| | `Begin/End/Key/Tick/Busy/TakeResult` | body 仅布局；开合动画、Esc 取消、淡出后一次性结果 |
| | `Ui_ConfirmDialog` | 标题/换行正文/取消/确认；危险操作样式 |
| `UiTextArea` | `Init/Shutdown/SetText/SetTextUtf8/SetCaret/TextUtf8/SetScrollSmoothing/Busy` | 多行动态缓冲、软换行、增量行布局、平滑滚动/选择/IME |
| | `SetPlaceholder/SetReadonly/AttachIme` | placeholder / 只读 / 输入法接线 |
| | `Ui_TextArea/Key/Char/OnIme/Blink` | 绘制、键盘、字符、IME、光标闪烁 |
| `UiMarkdown` | `Create/Destroy/SetText/Append/SetStyle/SetDocumentUrl/SetLinkFn/SetCopyFn` | 块→行模型：一个叶子块 = 一个滚动项；懒测量只测可见行，单帧成本与文档规模解耦；文档地址用于相对链接/图片解析；`Append` 保留已实测高度 |
| | `Ui_Markdown/ContentHeight/Busy` | 绘制（可见行 + 粘性行）、内容高度、平滑滚动中 |
| | `HeadingCount/HeadingAt/ActiveHeading/FirstVisibleRow` | 分级标题（目录树）、当前章节（跳转锁定优先，滚到底取视口内最后一节）、上一帧首行 |
| | `ScrollToRow/ScrollToAnchor/ScrollToTop/ScrollToOffset/ResolveUrl` | 粘性跳转：钉住目标行直到实测高度收敛；锚点（GitHub slug）跳转；相对地址解析 |
| `UiDatePicker` | `Init/SetMode/SetValue/SetRange/SetBounds/SetDisabledFn` | 四模式：日期/日期+时间/范围/范围+时间；应用持有状态 |
| | `SetFormat/SetWeekStart/SetShowSeconds/SetPlaceholder/AttachIme` | token `YYYY MM DD HH mm ss`；默认到分；键入段 IME |
| | `Ui_DatePicker/DrawPopup/Key/Char/OnIme/Blink` | 触发器（可编辑键入+glyph）与帧末弹层分离；双联动范围+悬停预览；范围+时间每端点一套滚动列（复用 ScrollView） |
| `UiDateTime` | `UiDate_Now/Valid/DayNumber/FromDayNumber/Weekday` | 0CRT 日期数学（Hinnant civil↔day-number）；headless 1164 断言 |
| | `AddMonths/AddDays/Compare/CompareDay/Format/Parse` | 月加夹取日、全字段/只日期比较、token 格式化与宽容分隔符解析 |
| `UiTooltip` | `Init/SetDelay/Update/Pending/Draw` | 悬停延迟提示，不注册命中 |
| `UiIconButton` | `Ui_IconButton` | 纯图标按钮（tooltip 由应用绑定同 id） |
| `UiTheme` | `UiTheme_SetTheme/SetColors/Touch` | 进程级全局换肤：所有窗口同步并自动重绘；5 语义色自定义 |
| `UiWidgets` | `Ui_Button/Ui_ButtonEx/Ui_ButtonExIcon/Ui_Panel/Ui_ProgressBar` | 主题化组件；按钮支持 Element-Plus 风格与图标 + 文本 / disabled |
| `UiToast` | `UiToast_Init/Attach/Show/Hide/Tick/Draw/EndFrame` | 渐变 Toast；按 kind 自动 MDL2 图标；layer 模式主窗零重绘 |
| | `UiToast_UsingLayer/Shutdown` | 判断当前是否合成器路径 / 释放 layer |
| `UiInput` | `UiInput_Init/Shutdown/Add/Draw/BeginFrame/Key/Char/Mouse*` | 表单焦点/光标/拖选/IME 封装 |
| `UiProgress` | `UiProgress_Init/Tick/Draw/EndFrame/SetPaused` | 循环进度 + GfxOverlay + 回退 |
| `UiApp` | `UiApp_Run/Invalidate/InvalidateRect/Close` | 可选窗口壳：消息/DPI/IME/帧循环；默认 6 DIP 拖边缩放 + `minW/minH`；任务栏最小化/还原走 DWM 原生动画 |
| `UiAnim` | `Ui_AnimSmooth/To/Set/Get/Advance/Busy` | 通道式动画（`UI_AN_*`） |
| `UiFrame` | `UiFrame_Init/Tick/Delay/ResetTick` | 合成器时钟优先，失败退高精度定时器 |
| `UiEdit` | `Edit_Init/Shutdown/SetText/TextUtf8/Draw/Key/Char` | 单行编辑框（UTF-16 存储）；maxLen=0 不限长、动态倍增 |
| | `Edit_PlaceCaret/DragTo/StopDrag` | 鼠标定位与拖选 |
| `UiIme` | `UiIme_Init/SetFocus/Apply/Cancel/Start/Comp/End/Char/Pos` | 输入法接线 |
| `UiNet` | `UiNet_Create/Destroy` | App 持有；1 IO 线程 + IOCP + SChannel；GUI↔IO 用队列/APC，零锁 |
| `UiHttp` | `UiHttp_Send/Cancel/Header` | HTTP/1.1 + HTTPS；chunked/重定向/keep-alive 池/代理；回调在 GUI 线程 |
| `UiWs` | `UiWs_Open/Send/Close/State` | ws/wss；分片/心跳/指数退避重连；事件回调在 GUI 线程 |
| `UiWsServer` | `UiWsServer_Create/Destroy/Port/State/ConnCount/Send/Broadcast/Close/CloseAll` | ws/wss 服务端；复用同一 IO 线程；回调在 GUI 线程；路径/子协议/证书(PFX 或证书库) |
| `UiWsConn` | `UiWsConn_Path/Peer/Protocol` | 单连接元信息；close/error 回调返回后句柄失效 |
| `UiTimer` | `UiTimer_Create/Destroy/After/Every/Cancel/WaitHandle/Dispatch` | GUI 定时器；`UiApp` 内嵌 `app->timer`，回调可安全失效 |
| `UiNetConfig` | `connect/request/dns/timeout/idle/redirect/proxy/insecure/pinSha256/trace` | 0 字段用默认；`insecure` 仅调试 |
| `UiImage` | `UiImage_Create/Destroy/SetContext/SetRect/SetFit/SetAnchor/SetBackground/SetProvider` | 应用持有；URL 走 `UiNet`，WIC 解码；留白/剪裁/拉伸/原始像素 + 3×3 锚点 + 留白底色；越界一律裁剪 |
| | `UiImage_LoadUrl/LoadFile/SetBytes/Clear/State/Busy/Draw` | 三源 + 自定义 provider；GPU spinner/180ms 淡入/设备丢失重建 |
| `UiContext` | `Ui_ContextInvalidate/Ui_AnimDirtyRect` | 组件异步完成/逐帧自绘的失效入口（避免 WM_PAINT 内 InvalidateRect） |

`UiId` 是"作用域字符串 + 两个整数"的稳定哈希；**同一帧内必须唯一**，且跨帧保持
不变（不要用地址/序号做 ID，否则动画与命中都会错位）。

Dialog 的 body **仅是布局矩形**，不推入 Gfx/Ui 裁剪；控件命中仍用自身矩形，
背景由 `inputOwner/inputScope` 隔离。正文控件与嵌套 Popup 都画在 Begin/End 内，
Popup 自行提升层级；仅真实视口才使用显式裁剪或 ScrollView。鼠标编辑焦点保留，Tab 循环已注册目标，不每帧重写 `focusId`。
详见白皮书 [8.18](docs/CUI-使用白皮书.md#818-dialog--confirmdialog)。

---

## 6. 消息接线（窗口过程）

```c
WM_PAINT          -> BeginPaint/EndPaint; render(&ps.rcPaint)
WM_SETCURSOR      -> HTCLIENT 时 SetCursor(Ui_CursorHandle(Ui_CursorAt(&ui, x/scale, y/scale))); return TRUE
WM_MOUSEMOVE      -> Ui_OnMouseMove(x/scale, y/scale)   /* 记得 TrackMouseEvent(TME_LEAVE) */
WM_MOUSELEAVE     -> Ui_OnMouseLeave
WM_LBUTTONDOWN/UP -> Ui_OnMouseDown/Up（按下时 SetCapture+SetFocus）
WM_CAPTURECHANGED -> Ui_OnCaptureChanged
WM_KEYDOWN        -> Edit_Key(&ed, hwnd, vk)      /* 组合期间回车/ESC/Tab 先给输入法 */
WM_CHAR           -> Edit_Char(&ed, ch)
WM_SETFOCUS       -> UiIme_Apply(&ime)
WM_KILLFOCUS      -> UiIme_Cancel(&ime)
WM_IME_SETCONTEXT -> UiIme_Pos(); DefWindowProc(lp 去掉 ISC_SHOWUICOMPOSITIONWINDOW)
WM_IME_STARTCOMP. -> UiIme_Start(); UiIme_Pos()
WM_IME_COMPOSITION-> UiIme_Comp(lp); UiIme_Pos()
WM_IME_ENDCOMPOS. -> UiIme_End()
WM_IME_CHAR       -> UiIme_Char(wp)
WM_DPICHANGED     -> 更新 scale；SetWindowPos(建议矩形)；InvalidateRect
WM_TIMER(530ms)   -> 编辑框光标闪烁 caretOn = !caretOn
```

**动作要推迟到帧结束后**：`Ui_EndFrame()` 会清零 `clicked/down/released`。
必须先快照再结束帧（`UiId clicked = ui.clicked; Ui_EndFrame(&ui);`），否则之后
永远读到 0（demo 的关闭键/按钮曾因此全部无响应）。如果在绘制中途弹模态框
（文件选择、MessageBox），模态循环会重入 `WM_PAINT`，此时 `clicked` 仍是同一条
→ 再次弹窗 → 无限嵌套。demo 用 `pending` 标志在 `Gfx_End()` 之后处理。

---

## 7. 编辑框与输入法（重点）

- 文本用 **UTF-16** 存储；绘制时转 UTF-8 交给 DirectWrite。
- 支持选区/拖选、Home/End、Ctrl+A/C/X/V、字符过滤、最大长度、密码掩码、水平滚动。
- **IME 组合串只就地绘制**（光标后 + 下划线），不插入正文；上屏（`GCS_RESULTSTR`）
  才 `Edit_InsertString()`，并清组合串。
- **密码框禁用输入法**：`Edit_SetImeEnabled(&ed, 0)` 之后，应用需在聚焦切换时
  `ImmAssociateContext(hwnd, NULL)`（`UiIme_Apply` 已封装）。组合期间的回车/ESC/Tab
  必须先交给输入法收尾，不能直接当"提交/跳字段"。
- **`WM_IME_CHAR` 不能无条件再插一次**：上屏后部分输入法会补发它，导致双字。
  `UiIme` 用 `seen` 标志规避。
- 候选窗/组合窗跟随插入点：`UiIme_Pos()`（`CANDIDATEFORM` + `COMPOSITIONFORM`）。

---

## 8. 0CRT 与 DPI

- 所有单元统一 `/DNO_CRT_NO_DEFAULTLIB`；入口是 `startup()`（`crtstub.c` +
  `/ENTRY:startup`）。
- `crtstub.c` 的 `vsprintf` 只实现常用格式（宽度/`%x`/`%g`）；**不要**依赖
  `%ls/%S/%f` 等宽字符或浮点格式。
- DPI：demo 用 `SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)`（动态取符号，
  失败退 `SetProcessDPIAware`），每帧 `Gfx_Resize(wPx,hPx,scale)`；布局全部写成 DIP。
- 窗口用 `WS_POPUP | WS_THICKFRAME | WS_CAPTION | WS_MINIMIZEBOX | WS_MAXIMIZEBOX |
  WS_SYSMENU` + `WS_EX_NOREDIRECTIONBITMAP`（DComp 直出）；`WM_NCCALCSIZE` 返回 0
  压掉非客户区，标题栏自绘。保留 caption/boxes 是为了让任务栏下发 `SC_MINIMIZE`
  且 DWM 播放原生最小化/还原动画；Gfx 失败会自动回退
  `UpdateLayeredWindow`，无需应用改代码。

---

## 9. 已知限制

- 布局是矩形层：`UiStack/UiFlex` 管游标与弹性、`UiGrid` 管网格（fixed/auto/fr、
  minmax、span、dense），但不提供百分比或容器内自动换行；measure 协议只负责
  控件的 min/pref 尺寸与主轴伸缩，文本换行仍由控件自身完成，滚动由
  `UiScrollView` 承担。
- `UiEdit` 是单行；`UiTextArea` 是纯文本多行（无撤销栈/富文本）。
  菜单无子菜单；Select 已支持搜索/多选（≤32 项，无拼音匹配/自由输入值）。
- Markdown 只覆盖 GFM + 常用扩展：无 HTML 实体解码、无 percent 编码锚点
  （`%E7%AC%AC…`）；数学公式是 LaTeX 子集（分式/根式/上下标/矩阵/aligned/
  cases，无宏包与自动编号）；行内图片按行内对象排版，超宽时按可用宽缩小。
- DatePicker 无农历/节假日/重复规则/时区；时间精度到分或秒；小窗上下都放不下
  时弹层夹取进视口、可能盖住触发器（内容仍完整可操作）。
- TextArea 末尾追加 O(新增字符)，段落内编辑只重排当前段；插入/删除换行或
  宽度变化会全文重排，单一超长段落中段编辑仍与该段剩余长度线性相关。
- 主题是进程级全局的：同一进程的多个窗口共享一套主题，不能各自独立换肤。
- 动画通道固定 64 项、16 通道；超出按最近最少使用回收（见 `ui_anim.c`）。
- `UiFrame` 的合成器时钟需要 Win10 1809+，旧系统自动退回定时器（帧率仍可用）。

---

## 10. 与安装器的关系

- 安装器 `installer/src/{ui,gfx,edit.c,log.c,lib}` 是同一套代码的副本，另有大量
  安装业务逻辑（enroll/解包/WJZ1 载荷）。
- 本工程删除了安装器专属依赖（安装流程、资源、`app.c`），新增 `ui_ime.c` 把
  输入法接线从 `app.c` 抽成可复用模块，另加 `demo.c`。
- 后续若让安装器改用 CUI：把 `installer/src/{ui,gfx,edit.*,log.*,lib}` 替换为对
  CUI 的引用即可；业务代码依赖的 `UiContext/UiTheme/Edit` API 未改签名。

---

## 11. 验证记录

- 在 Windows（MSVC 2026，x64）上 `build.cmd` 通过，导入表无 CRT 依赖。
- demo 可执行：标题栏拖动、按钮悬停/按下动画、编辑框选字/拖选/剪贴板、
  中文输入法组合串与候选窗、密码框禁用输入法、进度条自动动画、DPI 缩放。
- 关闭键/按钮回归：高 DPI（200%）下模拟 `WM_LBUTTONDOWN/UP`，`WM_NCHITTEST`
  返回 `HTCLIENT`，关闭键与“退出”按钮均能正常结束进程（exit code 0）。
- 动画脏区回归：状态/按钮等只失效变化矩形；输入、密码掩码、焦点、提交/重置、
  按钮文案、悬停动画均正确，无残影。`Gfx_IsVisible` 跳过脏区外的文本转换/排版。
- 合成器 overlay 回归：进度条填充改为独立小 swapchain + DComp clip 补间；
  前台 1440×1120@60Hz 播放时应用进程 CPU 约 **0.00%**，暂停/恢复/6 秒回卷正常；
  输入/提交时主窗局部重绘；`SCV2_ULW=1` 回退自动改为主窗局部绘制。
- 主题/组件回归：Button/Panel/ProgressBar 只读主题令牌，亮/暗切换即时生效；
  `UiTheme_SetColors` 的品牌色（primary/warning/success/error/default）同步刷新
  主按钮、标题条、进度条、Toast；`themeRev` 让 overlay/layer 自动重建。
  Toast 渐变遮罩 + 底部卡片、点击遮罩/Esc 关闭均通过。
- 采样/壳回归：`cui_minimal.exe` 输入/回车提交/退出正常；`cui_demo.exe` 已改为
  `UiApp` 壳 + `UiInput` + `UiProgress`，**340 行**（原 893 行），前台 60Hz
  无 Toast 时应用进程 CPU 约 **0.00%**；十一份 exe 均为 0CRT。
- 合成器 Toast（`GfxLayer`）回归：渐变/卡片只画一次，淡入淡出由 DWM 补间；
  Toast 显示/停留/淡出期间应用进程 CPU **0.00%**、主窗 0 次 `WM_PAINT`；
  下方进度 overlay 持续移动；点击/Esc 关闭、重复显示、Toast 中 resize 均正常。
  本机 Win10 19045 无 `IDCompositionVisual3`，透明度自动走
  `IDCompositionEffectGroup`。`SCV2_ULW=1` 自动回退主窗渐变 + 进度让位。
- 布局回归：`UiStack` 的 padding/gap/固定/Fill/Right/对齐与 `UiFlex`
  的 basis+grow/min-max 通过纯矩形数学测试；新增 measure 协议与
  `Ui_FlexLayout` 的宽度/高度扫描黄金测试（`cui_layout_test` 4239 断言：
  min 溢出、min~pref 压缩、grow 扩张、gap、交叉轴对齐与 min/max、
  基线对齐）；demo 表单改用 `UiStack`，
  按钮行及所有样例的横向 flex 行改用 `Ui_FlexLayout`（固定项 `Ui_FixedItem`，
  主题按钮右对齐）；Markdown 表格列宽在总宽超出时按 `nat-min` 容量走协议压缩
  （`md_ui_test` 142 断言覆盖自然宽/压缩/极窄等分）；100%/200% DPI、Toast/进度
  overlay 均正常，≤32 项布局零堆分配。
- Grid 回归：`cui_grid.exe` 是 Grid + ScrollView 的 20 卡片仪表盘，200% DPI 下
  fixed 112 / auto(min 150/max 260) / 1fr(min 200) 三列、跨 3 列标题、
  rowSpan=2 高卡与 colSpan=2 宽卡、6 条隐式 auto 行均正确；`Ui_GridMeasure`
  的 prefH 作为 ScrollView 内容高，滚动/裁剪后 dense 回填空洞、sparse 保留空洞，
  切换 dense、间距 12/6、明暗主题后无残留或文字裁剪；点击卡片展开使
  contentH 从 894 增至 946（tall +96），滚动上限同步变化，状态栏可见项数随之更新；
  `cui_grid_test` 74 断言覆盖黄金矩形、minmax、fr 权重与 min 基、span、隐式行列、
  dense/sparse、压缩溢出、measure 换行与堆回退路径。
- ButtonGroup/MVVM 回归：`cui_mvvm.exe` 普通/单选/多选三组按钮融合显示；单选组
  点击切全局主题，多选组 mask 状态更新，普通组命令提交/重置/退出；Tab/方向键/
  Space 导航正常；selected/mask/focus 全部在 `FormVM`，无隐藏状态；样式条
  新增 disabled 按钮，灰底灰字、无 hover/click。
- 光晕/disabled 回归：Solid/Plain hover 光晕为预烘焙柔光纹理，一次
  `DrawBitmap`，无 3 圈描边带；尺寸/颜色/DPI 相同则缓存命中，主题切换后
  按新角色色重建；`Ui_ButtonEx(..., enabled=0)` 不注册命中、不发光、
  返回 false；9 个 exe 0CRT。
- ScrollView 回归：`cui_scroll.exe` 10,000 行列表只绘制 16~17 行；滚轮/甩动/
  滚动条拖拽（offset≈172482）与“返回顶部”正常；40 个变高卡片展开/收起只重测
  该项，contentH/可见区间/thumb 同步；触摸回弹出现 offset=-17 后弹回 0；
  四向 padding `{4,4,6,6}` + `reserveSpace=1` 时行尾文字不被 thumb 遮挡；
  底部展开/收起最后卡片导致 contentH 变小时 offset 立即夹到新底部，
  滚轮和 thumb 回滚正常、Busy=0；滚动条离开视口后自动淡出；静止 2 秒 CPU 0ms。
- Tab 回归：`cui_tabs.exe` LINE/PILL/CARD 切换；CARD 活动 tab 与内容面板
  连通、无 2px 双线；指示条滑动、横向/纵向/仅淡入转场、reverse、转场期间
  页面输入锁、Tab+方向键+Space 键盘导航均正常；顶部工具栏按钮 hover 为
  明显浅底 + primary 混合描边，TabBar LINE/PILL/CARD 悬停为 primary.soft
  底 + primary alpha 描边；转场结束 progress=100%，静止 CPU 0；`cui_tabs`
  为 0CRT。
- 图标回归：`UiTheme.fIcon` 成功加载 Segoe MDL2 Assets；`cui_icons.exe`
  的按钮图标 / Toast kind 图标 / TabBar 图标 / 40 DIP 页面大图标正常，
  禁用图标使用 disabled 色；浅深主题与 200% DPI 清晰；`Gfx_CreateFontFamily`
  对不存在的字体族返回 NULL。
- 控件回归：`cui_controls.exe` 的 Checkbox（含 indeterminate/disabled）、
  CheckboxGroup mask、RadioGroup、Switch、Slider 点击/拖动、IconButton +
  Tooltip 延迟提示均正常；Slider hover 时轨道 8→12 px、按下 14 px（200% DPI），
  抓住拇指边缘按下不跳位、拖动 1:1 跟手，拖出控件仍跟随、快速单击立即落值，
  点标签/百分比不改值；Group 内复选项与上方单项 Checkbox 左边缘像素对齐
  （组绘制裁剪放宽 1 DIP，修复此前少 1px）；勾选/取消、RadioGroup 换项有
  约 140ms 淡入淡出，indeterminate→checked 横线退/对勾进，初始“部分应用”
  只显示横线（不叠对勾）；键盘焦点为 `primary.soft` 行底色 +
  控件描边，鼠标点击不再留下蓝色圆角外框；Tab/方向键/空格导航和深色主题通过；
  静止 CPU 0。
- 弹层回归：`cui_overlays.exe` 三个 Select 向下展开、选中勾/禁用项正常；
  多选点击保持展开，摘要变为“杭州, 南京 +1”；可搜索多选输入 `in` 过滤出
  Rendering/Input，Backspace 回退为 `i` 恢复 7 项，点击/Enter 切换，`zz`
  显示“无匹配项”；初始主题 Select 显示 placeholder“选择主题”；展开时右侧
  chevron 中间帧约 60°、180ms 后向上并转 primary 色，关闭回落到向下灰色；
  搜索框提示“搜索标签…”；下拉/菜单项 hover 在 30ms 与 330ms 截图颜色一致
  （`Ui_StateInstant`，无淡变滞后）；长列表滚轮 3 格偏移 288px（9 行）、thumb 同步；
  thumb 可拖动、点击轨道按 0.9 页翻页；打开时自动滚入选中项；
  下拉菜单 Down×2+Enter 提交“保存”；右键点打开上下文菜单（分隔/禁用/危险）；
  Esc 与点击外部均关闭并把焦点还给触发器；弹层打开时底层按钮不响应；
  静止 CPU 0；`cui_overlays` 为 0CRT。
- TextArea/动态容量回归：`cui_textarea.exe` 软换行、滚动条、拖选、只读/禁用
  外观正常；末尾追加 7000+ 字符（超过旧 4096 上限）无截断，只续排新字符；
  长段落中间插入 `QQ` 后 Ctrl+A/C 回读，长度 +2 且移除 `QQ` 后与原文逐字
  一致；Backspace 回退后文本/行数一致；单独拖选含行尾空格的英文行可完整
  选中到 “dog.”，鼠标行内移动不再跳行末；拖选靠近/越出文本框上下边缘时
  自动滚动并继续扩展选区（上/下两向均验证）；`UiEdit` 在 maxLen=0 时接受
  2550 字符不截断；`UiEdit`/可编辑 TextArea（含 readonly）悬停显示 I 形光标，
  禁用 TextArea、按钮与空白区保持箭头（`WM_SETCURSOR` 实测）；
  静止 CPU 0；`cui_textarea` 为 0CRT。
- 按钮样式/每角圆角回归：样式条同时显示 SOLID(primary)、PLAIN(success)、
  TEXT(warning)、PLAIN+DASHED(error)、ROUND(default)；ButtonGroup 首/中/尾段
  为左圆-全直-右圆，选中色铺满到外轮廓、外边框不被覆盖；每角几何按 0.25 DIP
  量化缓存复用，hover 动画不产生新几何。
- ButtonGroup 选中边框/焦点环回归：鼠标选中不再显示额外蓝色边框和相邻边界
  双线；与选中段相邻的分隔线省略；外框内缩 0.5 DIP 保持统一 1px；键盘焦点环
  内缩 2 DIP 且仅键盘可见；多选连续选中无抗锯齿接缝。
- 多窗口回归：`cui_multi.exe` 两个 HWND 各自 Gfx/Theme/UiContext/Progress/Toast；
  切主题时两个窗口同步换肤并自动重绘；二级窗独立弹 Toast 不阻塞主窗；模态对话框
  打开后 `EnableWindow` 禁用两个父窗，关闭后恢复焦点；两窗口同时动画 CPU
  **0.00%**；关闭主窗后二级窗/对话框一并销毁。
- 窗口缩放回归：`UiApp` 默认 `WS_THICKFRAME` + `WM_NCCALCSIZE`；200% DPI 下
  左右/上/右下命中 `HTLEFT/HTTOP/HTBOTTOMRIGHT`，实际拖拽 1440×1120 →
  1600×1220；600×480/800×600/1000×700 三档布局截图正常，客户区=窗口。
- 任务栏最小化/还原回归：真实点击任务栏按钮，最小化朝任务栏缩小淡出、
  还原放大淡入（DWM 原生过渡，逐帧截图确认）；中途再点可反向；窗口顶部
  无系统 caption 残留；过渡与静态期间应用 0 CPU。
- 合成器 z 次序回归：修正 DComp `AddVisual(insertAbove, reference=NULL)` 的反直觉
  语义（FALSE=置顶，TRUE=置底）；最小 600×480 下 Toast 卡片与进度条重叠时卡片
  在上。Toast 遮罩使用 `theme.windowRadius`，底部左右圆角不再被方角遮罩覆盖。
- GPU 效果回归：D2D 内置 Blur/Shadow/ColorMatrix 与本机自定义 `Grain` HLSL
  全部走通；Toast 卡片=软阴影+颗粒，只画一次，CPU 仍 **0.00%**；12 次连续
  显示/关闭无崩溃；`Gfx_DrawWithEffects` 的离屏/恢复/效果链正常。
  整帧 `Gfx_SetFrameEffects` 灰度矩阵对主窗 UI 生效（CPU 0.00%）；进度
  overlay/Toast layer 是独立 DComp visual，不受整帧矩阵影响（已记录限制）。
  DComp `IDCompositionDevice2/3`、`Visual3` 本机 `E_NOINTERFACE`，未依赖。
- 0CRT 自测：printf 格式/边界、SIMD 内存分档（0…10000B）、字符串、分配器、
  qsort/bsearch 全部通过；十一份 exe 在新 crtstub 下正常启动/输入/关闭。
- DatePicker 回归：`cui_datepicker.exe` 200% DPI 真实输入验证四模式点选/提交/
  重开选中、范围两阶段+悬停预览带+预设、范围双时间列端点隔离（点击/滚轮/
  键盘跨组）、键入非法红框回退/合法提交、键盘焦点环（含选中格）与翻月、
  ±30 天越界禁用、小窗夹取、暗色主题；
  `ui_datetime` headless 1164 断言 0 失败；controls/textarea/scroll/overlays
  冒烟回归干净；12 个 exe 0CRT。
- 网络层回归：`cui_net_test.exe` headless 945 断言 + `CUI_NET_LIVE=1` 实网 52
  断言全部通过：HTTP 200/chunked/302 重定向/POST、keep-alive 同连接复用
  （`X-Conn-Req` 第 2 次）、400ms 超时、取消后不回调、hosts、自研 DNS（A/AAAA、
  缓存、TC 未触发）+ HTTPS `www.example.com` 577B、自签证书被拒
  `UI_NET_E_TLS`、ws 回显、wss（自签 + `insecure`）回显；服务端覆盖
  路径/版本拒绝、分片重组、ping-pong、二进制含 NUL、广播、双向 close、
  服务端主动关闭的连接计数回收、WSS（PFX 证书 + TLS 握手 + 回显）。
  `cui_net.exe` 200% DPI 真实鼠标/键盘验证 GET/POST、WS 连接/发送/断开、键入
  `https://www.example.com/` 返回 200/577B、`UiTimer` 每秒递增；
  `cui_ws_server.exe` 提供 WS/WSS 启停、连接日志、回显与广播；22 个 exe 0CRT。
  测试服务器见 `tests/net_server_{http,ws,wss}.ps1`；WSS 自测证书由
  `tests/gen_test_cert.ps1` 生成（导出后即从证书库移除）。
- Image 回归：`cui_image.exe` 200% DPI 真实鼠标验证 **Bing 每日图**（先取
  `HPImageArchive` JSON、再加载当日 1920×1080 JPEG，spinner → 180ms 淡入，
  状态行显示版权）、`%TEMP%` BMP 文件、内存字节三源；留白/剪裁/拉伸/原始
  四模式与 9 个取景锚点逐项截图（留白余量与裁剪方向随锚点变化），重载/清除正常；
  `on_init` 首帧前加载走延迟解码不误报失败；`cui_image.exe` 与 15 个 exe 0CRT。
- 主题编辑器回归：`cui_theme_edit_test.exe` 7574 断言全过（令牌表唯一性/偏移、
  读写往返、工程文件容错与截断、导出结构与 136 条色值逐项匹配、HEX 6/8 位、
  对比度、字段修改判定、内置预设可原样复现、基础视图 15 项映射与中文标签、
  抽卡生成器确定性/可复现/锁组/双模式色相联动/语义色分离/200 种子对比度下限）；
  `cui_theme_editor.exe` 在 3840×2160 @200% 下逐帧截图验证基础/高级视图、
  预览悬停提示与点选定位（含点到高级令牌自动展开）、Light/Dark、搜索过滤、
  圆角编辑、HSV/透明度拖动、HEX 键入、另一模式对照、滚轮/滚动条拖动、组件
  预览换肤、抽卡面板（3 卡 Light/Dark 缩略图、锁组重抽、使用/撤销/关闭）、
  导出对话框与回贴文件（`theme_apply_preset()`，两模式颜色/圆角各一份）；
  工程文件自动保存/恢复；全量 28 个 exe 0CRT。
- Markdown 回归：`cui_md_test.exe` 解析金样（块/行内/表格/容器标签/锚点 slug，
  含 `<div/p/center>` 的 align/padding/margin/line-height 与嵌套深度上限）、
  `cui_md_ui_test.exe` 渲染（盒模型高度、跨盒同文本行不复用旧高度、懒测量只测
  可见行、逐标题跳转后「当前章节」锁定与首行落点、滚到底仍能高亮末节、滚轮解锁）、
  `cui_md_math_test.exe` 公式排版、`cui_gfx_rich_test.exe` 多 run 富文本，
  四套合计 1000+ 断言 0 失败；`cui_markdown.exe` 200% DPI 验证目录折叠/跟随
  高亮、前进后退、本地与 http(s) 文档、`#锚点` 跳转、源码实时预览、亮暗切换、
  远程图片异步加载；全仓 30 个 exe 0CRT。
- 无桌面环境（SSH/Session 0）不能目视验证，但编译与链接判据（0CRT/无未解析符号）
  可在 CI 里跑。

> AI生成
