# CUI SVG 运行时支持方案

> 目标：运行时使用 Direct2D SVG 渲染 Panel/Image 背景与 Icon，不引入第三方依赖；
> SVG 编辑器保持独立，不依赖 D2D SVG。
>
> 本期范围：组件能力 + Gallery 演示。设计器接入放下一期。

---

## 1. 结论

- 使用 Windows 10 1703+ 的 `ID2D1DeviceContext5` / `ID2D1SvgDocument`。
- 新增低层 `GfxSvg`，封装文档创建、尺寸解析、视口更新、绘制、tint。
- `UiImage` 自动识别 SVG，对位图路径完全兼容；新增 `UI_IMG_FIT_TILE`、圆角裁剪、关闭占位 chrome。
- `UiIcon` 新增 `UI_ICON_SVG`，按钮、TabBar、NavBar 统一使用 `UiIcon_Ready`。
- **SVG 不做固定分辨率的持久位图缓存**。目标视区尺寸变化时，更新 SVG 文档
  viewport 与 root 尺寸，再按新尺寸矢量绘制。窗口拉伸、布局变化、DPI 变化
  都会得到新的栅格化结果，而不是放大旧位图。
- 本期不改 `src/svg/svg_doc.*`、`src/ui/ui_svg_edit.*`，也不改设计器。
- 无新增构建模块、无新增链接库；`ole32.lib`、`d2d1.lib` 已存在。

当前环境：

- SDK `10.0.26100.0`
- OS Windows 10 19045，支持 D2D SVG
- 项目 `_WIN32_WINNT=0x0A00`；`d2d1svg.h` 接口受
  `NTDDI_VERSION >= NTDDI_WIN10_RS2` 门控，实施时需定义
  `NTDDI_VERSION=0x0A000002`（或更高），否则 `ID2D1DeviceContext5` 不可见。

---

## 2. D2D SVG 能力边界

| 能力 | 支持情况 |
|---|---|
| `svg` / `g` / `defs` / `use` / `clipPath` | 支持 |
| `rect` / `circle` / `ellipse` / `line` / `path` / `polygon` / `polyline` | 支持 |
| `linearGradient` / `radialGradient` / `stop` | 支持 |
| `image` | 仅内嵌 data URI；不支持外部资源 |
| `text` | 不支持 |
| `style` / CSS class 级联 | 不支持 |
| `filter` / `mask` / `pattern` / `marker` | 不支持 |
| 动画 / 脚本 | 不支持 |
| 单位 | 仅 number / percentage，无 `em` / `ex` |
| 不支持元素 | 静默忽略 |

运行时约定：

- 图标与背景使用路径、形状、渐变。
- 单色图标使用 tintable 模式；多色图标保持原色。
- 编辑器导入/保存仍使用自己的 SVG 文档模型，不把 D2D SVG 当解析后端。

---

## 3. 视口尺寸与重新栅格化（关键约束）

### 3.1 不缓存固定分辨率

`GfxSvg` 只保存解析后的 `ID2D1SvgDocument` 和内在尺寸，不保存“按某个尺寸
栅格化好的位图”。常规 `UiImage` / `UiIcon` 绘制路径每帧直接矢量绘制。

如果后续为 `TILE` 增加内部位图缓存，缓存键必须至少包含：

```
物理像素宽, 物理像素高, DPI 缩放, 设备代际, tint
```

任一变化都必须销毁并重新栅格化。禁止跨尺寸复用位图缓存。

### 3.2 目标尺寸变化时更新文档视口

`Gfx_SvgDraw(g, svg, dst)` 的流程：

1. 计算目标矩形 `dst`（DIP）。
2. 如果 `dst.w/h` 与文档当前 root 尺寸不同：
   - `ID2D1SvgDocument::SetViewportSize(dst.w, dst.h)`
   - 设置 root `width` / `height` 为 `dst.w/h` 的 number 长度
3. 在当前 transform 下把文档绘制到 `dst.x/dst.y`。
4. 不调用任何“缩放已有位图”的路径。

这样：

- `CONTAIN`：先算等比目标矩形，再以该矩形尺寸作为新视口。
- `COVER`：先算铺满目标矩形（可超出组件），以该尺寸作为新视口并裁剪。
- `STRETCH`：以组件矩形作为新视口；root `preserveAspectRatio` 设为 `none`。
- `NONE`：SVG 以内在尺寸（1 SVG 单位 = 1 DIP）作为视口。
- `TILE`：以内在尺寸作为每个 tile 的视口。

### 3.3 root 尺寸归一化

加载时：

- 优先从 `viewBox` 取内在尺寸。
- 没有 `viewBox` 时使用可解析的 `width/height`。
- 都没有时使用默认尺寸。
- 若没有 `viewBox`，补一个 `viewBox="0 0 intrinsicW intrinsicH"`，确保后续
  root width/height 变化时内容可以缩放。
- root `width/height` 归一化为 number，避免 mm/in 等物理单位导致
  D2D 内在尺寸与 viewBox 不一致。
- root `preserveAspectRatio` 设为 `none`；fit 语义统一由 `UiImage` 控制。

### 3.4 DPI

`Gfx` 的当前 transform 已包含 DPI 缩放。`Gfx_SvgDraw` 只叠加目标矩形平移
和非 DPI 缩放；视口尺寸使用 DIP。DPI 变化会让 `Gfx` 重建表面并提高
`Gfx_DeviceGeneration`，`UiImage` 会重建 SVG 文档。

---

## 4. 低层 Gfx API

```c
typedef struct GfxSvg GfxSvg;

int      Gfx_SvgAvailable(Gfx *g);
GfxSvg  *Gfx_SvgCreate(Gfx *g, const void *xml, int len, int tintable);
void     Gfx_SvgDestroy(Gfx *g, GfxSvg *svg);
int      Gfx_SvgReady(const GfxSvg *svg);
void     Gfx_SvgSize(const GfxSvg *svg, float *w, float *h);
int      Gfx_SvgSetTint(Gfx *g, GfxSvg *svg, GfxColor color);
void     Gfx_SvgDraw(Gfx *g, GfxSvg *svg, GfxRect dst);

void     Gfx_PushRoundClip(Gfx *g, GfxRect r, float radius);
void     Gfx_PopRoundClip(Gfx *g);
```

实现：

- DComp 路径：`gfx_d2d.cpp` 在 `InitDcomp` 后 QI `ID2D1DeviceContext5 *dc5`，
  矢量直绘。
- ULW 路径：`DCRenderTarget` 没有 DC5，因此按需另建一套独立设备
  （D3D11 → WARP、`ID2D1Device` → `CreateDeviceContext` → QI DC5），
  把 SVG 按实际像素尺寸栅格化到离屏 B8G8R8A8 纹理并 `DrawBitmap`；
  结果按 (svg, rev, 像素尺寸) 走 LRU 缓存，尺寸/tint 变化才重画。
- `GfxSvg` 保存 `doc`、内在尺寸、当前 root 尺寸、设备代际、tint 状态与
  可 tint 的 paint 元素列表。
- 流使用 `CreateStreamOnHGlobal`，已有 `ole32.lib`。
- 设备上下文按呈现路径二选一；`Gfx_SvgAvailable()` 在路径未定（首帧前）
  时返回 0，解码推迟到 Gfx 就绪后由 `UiImage` 重试。
- 圆角裁剪使用 layer + rounded geometry mask；单独维护 `roundClipDepth`，
  不复用 `alphaLayer`。
- 所有 Gfx 帧重置路径都要清理 round clip 层。

---

## 5. UiImage

### 5.1 API

```c
enum {
    UI_IMG_FIT_CONTAIN = 0,
    UI_IMG_FIT_COVER,
    UI_IMG_FIT_STRETCH,
    UI_IMG_FIT_NONE,
    UI_IMG_FIT_TILE
};

void  UiImage_SetRadius(UiImage *img, float radius);
void  UiImage_SetChrome(UiImage *img, int on);
int   UiImage_IsVector(const UiImage *img);
float UiImage_IntrinsicWidth(const UiImage *img);
float UiImage_IntrinsicHeight(const UiImage *img);
```

### 5.2 加载

- 读取字节后先探测 SVG：跳过 BOM/空白，找 `<svg`。
- SVG 走 `Gfx_SvgCreate(..., tintable=0)`；位图继续走 WIC。
- 保留编码字节，设备丢失/DPI 变化时重建。
- `UiImage_PixelWidth/Height` 对 SVG 返回 0；内在尺寸用 `Intrinsic*`。
- 新增 `UI_IMG_E_SVG` 区分 SVG 解析失败/后端不可用。

### 5.3 绘制

- READY：
  - 位图：沿用现有 `GfxBitmap`。
  - SVG：`Gfx_SvgDraw`，不使用固定位图。
- `radius > 0` 时用 `Gfx_PushRoundClip`。
- `chrome == 0` 时不画 loading spinner / 占位文字 / 错误提示。
- `TILE`：
  - 平铺原点为组件左上角。
  - 位图 tile 尺寸 = 原始像素尺寸按 DPI 折算成 DIP。
  - SVG tile 尺寸 = 内在尺寸。
  - 统一裁剪到组件矩形。
  - 限制单帧 tile 数量，避免异常尺寸拖死帧。
- 组件矩形尺寸变化时，`Gfx_SvgDraw` 自动更新 viewport，按新尺寸重绘。

---

## 6. UiIcon

```c
typedef enum {
    UI_ICON_GLYPH = 0,
    UI_ICON_SVG
} UiIconKind;

typedef struct UiIcon {
    int kind;
    GfxFont *font;
    uint32_t codepoint;
    GfxSvg *svg;          /* 借用，不拥有 */
    float viewW, viewH;
    const void *data;     /* 保留 */
} UiIcon;

UiIcon UiIcon_Svg(GfxSvg *svg);
int    UiIcon_Ready(const UiIcon *icon);
```

- `UiIcon_Draw`：
  - GLYPH：原逻辑。
  - SVG：解析 tint/禁用色，`Gfx_SvgSetTint`，在 `rc` 内等比 contain
    计算目标矩形，`Gfx_SvgDraw`。
- 按钮：`UiIcon_Ready` 判断；16 DIP 图标盒不变。
- TabBar：SVG 图标同样按 16 DIP 盒布局。
- NavBar：`icon.codepoint` 判断改为 `UiIcon_Ready`。
- 文档生命周期由调用方管理；`UiIcon` 只借用。
- 共享 `GfxSvg` 的 tint 是绘制前状态，必须 set 后立即 draw，仅 GUI 线程。

---

## 7. 圆角裁剪与性能

### 7.1 圆角裁剪

- `Gfx_PushRoundClip` 使用 layer + rounded geometry mask。
- DComp 路径使用 `ID2D1DeviceContext` 的 layer 参数；ULW 使用
  `ID2D1RenderTarget` 的 layer 参数。
- 圆角 geometry 按量化尺寸/半径缓存，稳态不产生每帧 geometry 创建。
- `roundClipDepth` 进入帧重置、快速路径判断和 `Gfx_End` 清理。
- 需要验证 DPI/transform 下 mask 坐标空间；如果 mask 不跟随 transform，
  则在实现层做变换补偿。

### 7.2 性能约束

- SVG 文档只在加载/重建时解析，不逐帧解析 XML。
- 常规绘制不创建固定位图，不重新创建 SVG 文档。
- 视口尺寸未变化时不调用 `SetViewportSize` / 改 root 尺寸。
- tint 状态未变化时不遍历 paint 元素。
- tile 有数量上限；极小 tile 不允许无限循环。
- 稳态绘制不分配堆内存，不创建 D2D 几何/画刷（圆角裁剪除外，需缓存）。
- 设备丢失/DPI 变化才重建 `GfxSvg`。

---

## 8. Gallery 本期演示

- Image 页：
  - 位图 / SVG 源切换。
  - CONTAIN / COVER / STRETCH / NONE / TILE 五种 fit。
  - 组件尺寸缩放滑块，实时验证 SVG 视口变化后重新栅格化。
  - SVG 圆角裁剪。
- Icon 页：
  - 单色 SVG 图标按钮（主题色、禁用色）。
  - SVG 图标 TabBar。
  - 多色 SVG 保持原色（Image 页矢量样例）。
  - `GfxSvg` 在页面首次绘制时懒创建；页面 init 早于 Gfx 设备就绪时不可调用 `Gfx_SvgCreate`。
- 文档页同步更新 API 说明。

设计器接入（Panel 背景属性、生成代码、JSON、设计器属性面板）放下一期。

---

## 9. 验收

1. `build.cmd` 通过，0CRT 依赖不增加。
2. 位图 PNG/JPG 行为不回归。
3. SVG 文件/内存字节/URL 均可加载。
4. 窗口拉伸或组件尺寸变化时 SVG 轮廓保持清晰；不出现固定位图放大。
5. TILE 五种模式视觉正确，性能可接受。
6. 按钮、TabBar、NavBar SVG 图标 tint/禁用/DPI 正确。
7. ULW 回退时 SVG 正常渲染（独立 DC5 栅格化），尺寸变化清晰。
8. Gallery 可运行，相关页面可交互。
9. SVG 编辑器源码未改动。
