/*
 * gfx.h - 后端无关的 2D 绘制接口（组件只依赖本文件，不接触 D2D/DWrite）
 *
 * 坐标: DIP(float)。后端在 Begin 时按 DPI 设置缩放，组件无需关心物理像素。
 * 颜色: 0xAARRGGBB（直通 alpha，类似 CSS rgba）。
 * 文本: UTF-8 输入，后端负责转 UTF-16 与 DirectWrite 排版。
 */
#ifndef SCV2_GFX_H
#define SCV2_GFX_H

#include <windows.h>
#include <stdint.h>

typedef struct Gfx Gfx;
typedef struct GfxFont GfxFont;
typedef struct GfxBitmap GfxBitmap;
typedef struct GfxTexture GfxTexture;
typedef struct GfxOverlay GfxOverlay;
typedef struct GfxRing GfxRing;
typedef struct GfxLayer GfxLayer;
typedef struct GfxEffect GfxEffect;
typedef struct GfxPath GfxPath;
typedef struct GfxBrush GfxBrush;
typedef struct GfxSvg GfxSvg;

/* 描边样式; dashes 以 DIP(世界单位) 给出, 空 = 实线.
 * cap/join 用 GFX_CAP_* / GFX_JOIN_*, miterLimit<=0 取 4. */
enum { GFX_CAP_BUTT = 0, GFX_CAP_ROUND, GFX_CAP_SQUARE };
enum { GFX_JOIN_MITER = 0, GFX_JOIN_ROUND, GFX_JOIN_BEVEL };

typedef struct GfxStrokeStyle {
	int cap, join;
	float miterLimit;
	const float *dashes;
	int dashCount;
} GfxStrokeStyle;
/* 效果内容的绘制回调. 和普通绘制一样用 Gfx_* (DIP); 不要调用 Begin/End. */
typedef void (*GfxEffectDrawFn)(Gfx *g, void *user);

/* 通用 DComp 子 visual 内容绘制回调。回调里用 Gfx_* 画 (DIP 坐标),
 * 不要调用 Gfx_Begin/Gfx_End; 透明度由 Gfx_LayerSetOpacity 控制。 */
typedef void (*GfxLayerDrawFn)(Gfx *g, void *user);

typedef struct { float x, y, w, h; } GfxRect;
typedef uint32_t GfxColor;

typedef struct { float offset; GfxColor color; } GfxGradStop;

/* 四角独立圆角: tl/tr/br/bl 均为 DIP; 0 = 直角. */
typedef struct GfxCorners {
	float tl, tr, br, bl;
} GfxCorners;

static __inline GfxCorners Gfx_Corners(float tl, float tr, float br, float bl)
{
	GfxCorners c;
	c.tl = tl; c.tr = tr; c.br = br; c.bl = bl;
	return c;
}

static __inline GfxCorners Gfx_CornersAll(float r)
{
	return Gfx_Corners(r, r, r, r);
}

enum {
	GFX_TEXT_CENTER   = 1u << 0,
	GFX_TEXT_RIGHT    = 1u << 1,
	GFX_TEXT_VCENTER  = 1u << 2,
	GFX_TEXT_ELLIPSIS = 1u << 3,
	GFX_TEXT_WRAP     = 1u << 4
};

#ifdef __cplusplus
extern "C" {
#endif

/* 生命周期 */
int  Gfx_Init(Gfx **out, HWND hwnd);
void Gfx_Shutdown(Gfx *g);
int  Gfx_Resize(Gfx *g, int pixelW, int pixelH, float scale);
int  Gfx_Generation(Gfx *g);   /* 每次重建绘制表面 +1，供表面相关缓存失效 */
/* 设备级资源代际: 仅设备级位图资源失效时 +1 (D3D 新设备 / ULW DC RT 完整重建);
 * DComp ResizeBuffers 与 ULW 复用 DC RT 仅重绑 DIB 都不改变它。
 * 位图/解码缓存应以它为准。 */
int  Gfx_DeviceGeneration(Gfx *g);
int  Gfx_Ready(Gfx *g);        /* 绘制表面已就绪 (首帧前为 0) */
int  Gfx_GradientCreates(Gfx *g);  /* 取走累计的渐变画刷新建次数 (诊断用) */

/* 帧 */
void Gfx_Begin(Gfx *g);
int  Gfx_End(Gfx *g);          /* 提交一帧；DComp 失败会自动回退 ULW，成功返回 1 */
void Gfx_Clear(Gfx *g, GfxColor c);

/* 全帧透明度 (淡入淡出): 压一个 D2D 图层, 影响其后所有绘制; 必须成对。
 * 返回 1 = 真的压了图层 (Pop 一次); 0 = 未压 (alpha≈1 时优化掉)。 */
int  Gfx_PushAlpha(Gfx *g, float alpha);
void Gfx_PopAlpha(Gfx *g);

/* 脏区: 物理像素; 在 Gfx_Begin 前调用。rc=NULL 或空 => 整帧重绘。
 * 未变化的像素保留上一帧内容；resize/设备恢复会自动强制整帧。 */
void Gfx_SetDirtyRect(Gfx *g, const RECT *rcPx);
/* 拖动/跟踪指针时使用 Present(0): 合成器仍按刷新率上屏, 但 UI 线程
 * 不再阻塞等 vblank, 鼠标消息不会被 16ms 的 Present 节流. */
void Gfx_SetLowLatency(Gfx *g, int on);
/* 当前帧脏区是否与 r 相交。用于在脏区外跳过昂贵的文本排版/UTF-8 转换；
 * 未 Begin 或整帧重绘时返回 1。 */
int Gfx_IsVisible(Gfx *g, GfxRect r);

/* 形状 */
void Gfx_FillRect(Gfx *g, GfxRect r, GfxColor c);
void Gfx_FillRoundRect(Gfx *g, GfxRect r, float radius, GfxColor c);
void Gfx_FillRoundRectGradV(Gfx *g, GfxRect r, float radius, GfxColor top, GfxColor bottom);
void Gfx_FillRoundRectGradH(Gfx *g, GfxRect r, float radius, GfxColor left, GfxColor right);
void Gfx_FillRoundRectMultiGrad(Gfx *g, GfxRect r, float radius,
	const GfxColor *colors, const float *positions, int count, int horizontal);

/* 四角独立圆角 (path geometry). 半径自动 clamp 到 min(w,h)/2.
 * 内部按量化尺寸/半径缓存几何, 固定尺寸控件不应产生每帧 geometry 创建. */
void Gfx_FillRoundRectCorners(Gfx *g, GfxRect r, GfxCorners corners, GfxColor c);
void Gfx_FillRoundRectCornersGradV(Gfx *g, GfxRect r, GfxCorners corners,
	GfxColor top, GfxColor bottom);
void Gfx_StrokeRoundRectCorners(Gfx *g, GfxRect r, GfxCorners corners,
	GfxColor c, float width);
void Gfx_StrokeRoundRectCornersDashed(Gfx *g, GfxRect r, GfxCorners corners,
	GfxColor c, float width);

/* 缺边描边: edgeMask bit0=上, bit1=右, bit2=下, bit3=左; 0 = 全部.
 * 用于 Card Tab 的活动项 (上/左/右, 底边留给内容面板). */
void Gfx_StrokeRoundRectOpen(Gfx *g, GfxRect r, GfxCorners corners,
	unsigned edgeMask, GfxColor c, float width);
void Gfx_FillEllipse(Gfx *g, float cx, float cy, float rx, float ry, GfxColor c);
void Gfx_FillEllipseGradV(Gfx *g, float cx, float cy, float r, GfxColor top, GfxColor bottom);
void Gfx_StrokeRoundRect(Gfx *g, GfxRect r, float radius, GfxColor c, float width);
void Gfx_StrokeEllipse(Gfx *g, float cx, float cy, float r, GfxColor c, float width);
void Gfx_Line(Gfx *g, float x1, float y1, float x2, float y2, GfxColor c, float width);
/* 圆弧: start/sweep 为角度，屏幕坐标系顺时针；圆头线帽 */
void Gfx_StrokeArc(Gfx *g, float cx, float cy, float r, float startDeg, float sweepDeg,
	GfxColor c, float width);
/* st=NULL 为圆头; 否则按给定 cap/join 绘制。 */
void Gfx_StrokeArcStyle(Gfx *g, float cx, float cy, float r, float startDeg,
	float sweepDeg, GfxColor c, float width, const GfxStrokeStyle *st);
void Gfx_FillTriangle(Gfx *g, float x1, float y1, float x2, float y2, float x3, float y3,
	GfxColor c);

/* ── 路径 (矢量几何) ────────────────────────────────────────────────
 * GfxPath 归调用方所有: 创建后追加命令, 绘制时惰性构建 D2D 几何并缓存,
 * 只有命令变化 (Reset/追加) 后下一次绘制才重建. 必须在 Gfx_Shutdown 前
 * Destroy. 所有坐标为 DIP; 受当前变换栈影响.
 * 弧段语义同 SVG A (端点参数化): 从当前点画到 (x,y), radii 为 rx/ry,
 * rotDeg 为 x 轴旋转角, large/sweep 为 SVG 标志位 (sweep=1 = 屏幕顺时针).
 * 半径退化 (≤0) 按直线处理, 端点与当前点重合的弧被忽略. */
GfxPath *Gfx_PathCreate(Gfx *g);
void Gfx_PathReset(GfxPath *p);
void Gfx_PathDestroy(Gfx *g, GfxPath *p);
void Gfx_PathMoveTo(GfxPath *p, float x, float y);
void Gfx_PathLineTo(GfxPath *p, float x, float y);
void Gfx_PathCubicTo(GfxPath *p, float x1, float y1, float x2, float y2,
	float x, float y);
void Gfx_PathQuadTo(GfxPath *p, float x1, float y1, float x, float y);
void Gfx_PathArcTo(GfxPath *p, float rx, float ry, float rotDeg,
	int largeArc, int sweep, float x, float y);
void Gfx_PathClose(GfxPath *p);

/* 几何包围盒 (D2D 结果, 不含描边). 注意: D2D 对圆弧返回整椭圆包围盒,
 * 需要紧包围盒的调用方 (SVG 编辑器) 自行按展平点计算. 空路径返回全 0. */
GfxRect Gfx_PathBounds(Gfx *g, GfxPath *p);

/* 文本轮廓提取: 用 DWrite 字形轮廓喂给回调 (坐标为元素局部 DIP,
 * (x,y) 为文本布局左上角). 每个闭合轮廓回调一次 move/line/cubic/close.
 * 返回轮廓数; 无字形或失败返回 0. */
typedef struct GfxPathSink {
	void *user;
	void (*move_to)(void *user, float x, float y);
	void (*line_to)(void *user, float x, float y);
	void (*cubic_to)(void *user, float x1, float y1, float x2, float y2,
		float x, float y);
	void (*close)(void *user);
} GfxPathSink;
int Gfx_TextOutline(Gfx *g, GfxFont *f, const char *utf8, float x, float y,
	GfxPathSink *sink);

/* 画刷: 纯描述对象 (不含设备资源), 可在设备重建后继续使用.
 * 渐变为线性, 起点/终点由 box + angleDeg 决定 (0° = 左→右, 90° = 上→下),
 * 坐标属于 box 所在空间 (元素局部); 与几何一起受变换栈影响. */
enum { GFX_BRUSH_SOLID = 0, GFX_BRUSH_LINEAR, GFX_BRUSH_RADIAL };
GfxBrush *Gfx_SolidBrush(Gfx *g, GfxColor c);
GfxBrush *Gfx_LinearGradientBrush(Gfx *g, GfxRect boxLocal, float angleDeg,
	const GfxGradStop *stops, int count);
/* 径向渐变: (cx,cy,r) 在包围盒归一化空间 [0,1]; r=0.5 内切椭圆. */
GfxBrush *Gfx_RadialGradientBrush(Gfx *g, GfxRect boxLocal,
	float cx, float cy, float r, const GfxGradStop *stops, int count);
void Gfx_BrushDestroy(Gfx *g, GfxBrush *b);

void Gfx_FillPath(Gfx *g, GfxPath *p, GfxColor c);
void Gfx_FillPathBrush(Gfx *g, GfxPath *p, GfxBrush *brush);
/* 填充规则: evenOdd=0 非零(winding), 1 奇偶. 变更后下一次绘制重建几何. */
void Gfx_PathSetFillRule(GfxPath *p, int evenOdd);
/* 描边: st=NULL 用圆头/圆角实线; brush=NULL 不画. */
void Gfx_StrokePath(Gfx *g, GfxPath *p, GfxBrush *brush, float width,
	const GfxStrokeStyle *st);

/* 裁剪（必须成对） */
void Gfx_PushClip(Gfx *g, GfxRect r);
void Gfx_PopClip(Gfx *g);

/* 圆角裁剪（必须成对; 最多 8 层）。radius<=0 退化为矩形裁剪。 */
void Gfx_PushRoundClip(Gfx *g, GfxRect r, float radius);
void Gfx_PopRoundClip(Gfx *g);

/* 旋转变换（必须成对; 最多 8 层）。deg 为角度, 正方向在屏幕坐标系顺时针;
 * (cx,cy) 是 DIP 旋转中心. 仅影响之后的绘制, 不影响已压入的裁剪/脏区. */
void Gfx_PushRotate(Gfx *g, float cx, float cy, float deg);
/* 等比缩放 + 平移 (视口变换): 世界坐标 → DIP, screen = world*scale + t.
 * 与 Gfx_PushRotate 共用栈与 Gfx_PopTransform. */
void Gfx_PushScaleTranslate(Gfx *g, float scale, float tx, float ty);
/* 2×3 仿射 (a b c d e f): x'=a*x+c*y+e, y'=b*x+d*y+f; 共用变换栈 */
void Gfx_PushMatrix(Gfx *g, const float m[6]);
void Gfx_PopTransform(Gfx *g);

/* 文本 */
GfxFont *Gfx_CreateFont(Gfx *g, float sizeDip, int weight);
/* 指定字体族 (如 L"Segoe MDL2 Assets"); 族不存在返回 NULL, 不静默 fallback. */
GfxFont *Gfx_CreateFontFamily(Gfx *g, const wchar_t *family,
	float sizeDip, int weight);
void Gfx_DestroyFont(Gfx *g, GfxFont *f);
float Gfx_TextWidth(Gfx *g, GfxFont *f, const char *utf8);
float Gfx_TextHeight(Gfx *g, GfxFont *f);
void Gfx_Text(Gfx *g, GfxFont *f, const char *utf8, GfxRect rc, GfxColor color, uint32_t flags);

/* 位图（BGRA，预乘 alpha；用于色板等静态图像） */
GfxBitmap *Gfx_CreateBitmap(Gfx *g, int w, int h, const uint8_t *bgra);
void Gfx_DestroyBitmap(Gfx *g, GfxBitmap *b);
void Gfx_DrawBitmap(Gfx *g, GfxBitmap *b, GfxRect dst);
/* 原地更新位图内容 (尺寸不变), stride 为源行字节数, 0 = w*4。返回 1 成功。
 * 设备代际变化后旧位图失效, 需销毁重建。 */
int  Gfx_UpdateBitmap(Gfx *g, GfxBitmap *b, const uint8_t *bgra, int stride);

/* GPU 纹理 (BGRA, 设备资源; 供视频解码等可选模块直接写入/绘制, 避免 CPU 读回)。
 * 仅 DComp 路径可用 (ULW 回退时 Create 返回 NULL)。创建/销毁/更新/绘制都在
 * GUI 线程操作; 创建后绑定设备代际, 设备代际变化后失效 (Update/Draw 返回 0),
 * 需自行重建并重传内容。底层 ID3D11Texture2D 通过 gfx_internal.h 的
 * Gfx_IntTextureD3D 取得 (借用, 不要 Release), 可交给 ID3D11VideoProcessor
 * 等直接写入, 再由 Gfx_DrawTexture 绘制。 */
GfxTexture *Gfx_CreateTexture(Gfx *g, int w, int h);
void Gfx_DestroyTexture(Gfx *g, GfxTexture *t);
int  Gfx_UpdateTexture(Gfx *g, GfxTexture *t, const uint8_t *bgra, int stride);
int  Gfx_DrawTexture(Gfx *g, GfxTexture *t, GfxRect dst);

/* SVG (Direct2D 矢量; Windows 10 1703+ / DComp 路径可用, ULW 回退不可用)。
 * GfxSvg 只保存解析结果与内在尺寸, 不做固定分辨率位图缓存: Gfx_SvgDraw
 * 会按目标矩形尺寸更新 viewport/root 尺寸后重新矢量栅格化。
 * tintable=1 时, Gfx_SvgSetTint 改写文档中显式 fill/stroke 纯色。 */
int      Gfx_SvgAvailable(Gfx *g);
GfxSvg  *Gfx_SvgCreate(Gfx *g, const void *xml, int len, int tintable);
void     Gfx_SvgDestroy(Gfx *g, GfxSvg *svg);
int      Gfx_SvgReady(const GfxSvg *svg);
void     Gfx_SvgSize(const GfxSvg *svg, float *w, float *h);
int      Gfx_SvgSetTint(Gfx *g, GfxSvg *svg, GfxColor color);
int      Gfx_SvgDraw(Gfx *g, GfxSvg *svg, GfxRect dst);

/* 预烘焙柔光: 内部按 (尺寸/圆角/glowW/颜色/DPI) 缓存一张 9-slice 不可见,
 * 直接拉伸的 RGBA 柔光纹理, 一次 DrawBitmap 完成; 纹理在小/中按钮尺寸下
 * 缩放误差不可见. 返回 1 = 已绘制 (intensity<=0 或不可见也返回 1);
 * 0 = 纹理创建失败, 调用方可退回描边光晕. */
int Gfx_DrawGlowRect(Gfx *g, GfxRect rc, float radius, float glowW,
	GfxColor color, float intensity);

/* 合成器动画 overlay: 一条静态渐变条画在独立的小 swapchain 上, 由 DComp
 * 子 visual 显示; 只有 reveal (0..1) 变化时才 Commit, 由 DWM 做补间。
 * 用于"静态窗口 + 一个持续动的进度条"这类场景: 主窗口不需要每帧 Present。
 * 仅 DComp 路径可用; ULW 回退返回 NULL, 应用应退回普通绘制。
 *
 * rect 是窗口客户区 DIP 坐标; radius/left/right 是条的圆角与左右渐变色。
 * 创建/改尺寸必须在 Gfx_End 之后调用 (不要在一帧中间)。 */
GfxOverlay *Gfx_CreateOverlay(Gfx *g, GfxRect rect, float radius,
	GfxColor left, GfxColor right);

/* 设置显示比例: p=0 全隐藏, p=1 全显示。
 * animateMs > 0 时由合成器在指定时长内线性补间; 0 立即到位。
 * 返回 1 成功, 0 失败/overlay 已失效。 */
int  Gfx_OverlaySetReveal(GfxOverlay *o, float p, int animateMs);

/* 更新位置/尺寸 (DIP)。返回 1=未变, 2=已重建, 0=失败。
 * 重建后应用需重新调用 Gfx_OverlaySetReveal 恢复当前比例。 */
int  Gfx_OverlaySetRect(GfxOverlay *o, GfxRect rect);

/* 整体透明度 0..1 (用于让 overlay 暂时让位给主窗内的模态遮罩, 动画继续跑). */
int  Gfx_OverlaySetOpacity(GfxOverlay *o, float opacity);

/* overlay 是否仍然可用 (DComp 设备存活)。运行期回退 ULW 后会变成 0,
 * 应用应销毁它并退回主窗绘制。 */
int  Gfx_OverlayAlive(GfxOverlay *o);

void Gfx_OverlayDestroy(GfxOverlay *o);

/* 圆环合成器: rect 是含描边的外接正方形, value 为 0..1。
 * 一张完整圆环纹理 + 固定/旋转半平面相交, DWM 补间两个角度; ULW 返回 NULL。
 * 创建必须在 Gfx_End 之后调用。动画结束由 Gfx_FxTick 通知主窗重绘。
 * 资源可跨多次动画复用: SetVisible(0) 只摘除 visual, 不销毁纹理。 */
GfxRing *Gfx_CreateRing(Gfx *g, GfxRect rect, float width, GfxColor color,
	int roundCaps, float initialValue);
int  Gfx_RingSetValue(GfxRing *r, float value, int animateMs, int ease);
int  Gfx_RingSetVisible(GfxRing *r, int visible);
int  Gfx_RingVisible(GfxRing *r);
int  Gfx_RingAlive(GfxRing *r);
int  Gfx_RingAnimating(GfxRing *r);
float Gfx_RingValue(GfxRing *r);
void Gfx_RingDestroy(GfxRing *r);

/* 等已 Present 的主帧与已 Commit 的合成器改动进入同一次合成。
 * 合成器视觉与主表面交接 (挂上/换新) 必须用它定序, 否则两条异步
 * 路径先后错位会闪一帧。ULW 路径空操作。 */
void Gfx_WaitComposited(Gfx *g);

/* 通用合成器 layer: 独立 swapchain 的 DComp 子 visual, 默认加在所有
 * 已有 overlay/layer 之上; 内容用回调画一次, opacity 可交给 DWM 补间
 * (新系统用 IDCompositionVisual3, 老系统自动退回 effect group)。
 * 仅 DComp 路径可用; ULW 返回 NULL。创建/绘制/改尺寸必须在 Gfx_End 之后。
 * 主窗内的输入拦截由应用调用 Ui_SetModal 注册不可见全窗 blocker。 */
GfxLayer *Gfx_CreateLayer(Gfx *g, int pixelW, int pixelH);
int  Gfx_LayerDraw(GfxLayer *l, GfxLayerDrawFn fn, void *user);
/* 补间曲线 (合成器关键帧): */
#define GFX_EASE_LINEAR 0 /* 匀速 */
#define GFX_EASE_OUT    1 /* cubic-out: 快起慢收 (减速) */
#define GFX_EASE_IN     2 /* cubic-in: 慢起快收 (加速) */
int  Gfx_LayerSetOpacity(GfxLayer *l, float opacity, int animateMs, int ease);
/* 静态定位 (DIP): 父容器原点; 取代进行中的位移动画. */
void Gfx_LayerSetPos(GfxLayer *l, float xDip, float yDip);
int  Gfx_LayerSetOffsetX(GfxLayer *l, float dipX, int animateMs, int ease);
int  Gfx_LayerSetOffsetY(GfxLayer *l, float dipY, int animateMs, int ease);
/* 离场: 淡出并滑到 (toX, toY), 到期后由动画时钟自动销毁. */
void Gfx_LayerCloseAnimate(GfxLayer *l, float toXDip, float toYDip,
	int durMs, int ease);
int  Gfx_LayerResize(GfxLayer *l, int pixelW, int pixelH);
int  Gfx_LayerAlive(GfxLayer *l);
void Gfx_LayerDestroy(GfxLayer *l);

/* 帧内把绘制重定向到 layer 表面: 应用在 Gfx_Begin/End 之间内联绘制的整块
 * 内容 (对话框等) 改画到独立 swapchain, 之后由合成器动画. 调用点不能有
 * 未闭合的 clip/alpha/transform 栈. 成功返回 1, 必须配对 EndInline;
 * 失败返回 0, 调用方应在主表面直接绘制.
 * BeginInlineAt 把 screen DIP 坐标 (ox, oy) 映射到 layer 左上角,
 * 供偏移/尺寸与主表面不同的局部弹层使用. */
int  Gfx_LayerBeginInline(Gfx *g, GfxLayer *l);
int  Gfx_LayerBeginInlineAt(Gfx *g, GfxLayer *l, float oxDip, float oyDip);
int  Gfx_LayerEndInline(Gfx *g);

/* ── 顶层窗口阴影 ────────────────────────────────────────────────────
 * 为自绘圆角窗口垫软阴影: 主交换链保持内容尺寸, 由视觉偏移放到窗口内缩
 * 位置; 窗口四周透明边距里渲染一块独立阴影表面 (DComp surface, GPU 端
 * D2D 圆角剪影 + 内置 Shadow 效果落边), 只在布局变化时重绘. 仅 DComp 路径可用,
 * ULW 返回 0. 窗口矩形扩边、边距区命中测试 (点穿/贴边缩放) 由调用方负责. */
typedef struct GfxWindowShadow {
	float radius;     /* 内容轮廓圆角 (DIP) */
	float blur;       /* 落边宽度, 近似高斯 sigma (DIP); 0 = 硬边 */
	float dx, dy;     /* 阴影偏移 (DIP), 光从上方来则 dy > 0 */
	GfxColor color;   /* 0xAARRGGBB */
} GfxWindowShadow;

/* 安装视觉树 root -> [阴影 | 主内容]; 在 Gfx_Resize 之后调用一次, 1 = 成功.
 * 阴影是 GPU 渲染的固定表面 (DComp 滤镜在部分 Win10 运行时不可用),
 * 只有尺寸/DPI 变化才重绘. 设备丢失回退 ULW 后自动失效 (OK 变 0). */
int  Gfx_WindowShadowEnable(Gfx *g, const GfxWindowShadow *ws);
int  Gfx_WindowShadowOK(Gfx *g);
/* 每次 Gfx_Resize(内容 px) 之后调用: 内容区四边边距 px, 全 0 = 隐藏
 * (最大化/全屏). 参数与上次相同时是 no-op. */
void Gfx_WindowShadowLayout(Gfx *g, int l, int t, int r, int b);
/* 失焦淡化 (0..1), 只改合成透明度, 不重画阴影表面. */
void Gfx_WindowShadowSetOpacity(Gfx *g, float mul);

/* ── GPU 效果 (D2D effect) ──────────────────────────────────────────
 * 先支持 D2D 内置效果 + 一个自定义 HLSL (Grain). 仅 DComp 路径可用;
 * ULW 回退时创建失败, 应用应跳过效果直接绘制.
 * 生命周期: 创建后可复用; 必须在 Gfx_Shutdown 之前 Destroy. */

GfxEffect *Gfx_CreateBlur(Gfx *g, float stdDev, int borderMode);
GfxEffect *Gfx_CreateShadow(Gfx *g, float stdDev, GfxColor color);
GfxEffect *Gfx_CreateColorMatrix(Gfx *g, const float *matrix20);
GfxEffect *Gfx_CreateGrain(Gfx *g, float intensity);
int  Gfx_EffectAlive(GfxEffect *fx);
void Gfx_EffectDestroy(GfxEffect *fx);

/* 把 fn 画到离屏内容, 依次应用 effects, 再把结果合成回当前目标.
 * bounds 是 fn 内容在 DIP 下的包围盒 (也是离屏内容/阴影的基准).
 * 必须在 Gfx_Begin/End 或 Gfx_LayerDraw 回调内调用, 且调用点不能有
 * 未闭合的 clip/alpha 层 (内部会 EndDraw -> 离屏 -> 恢复并重新 BeginDraw).
 * 返回 1 成功; 0 表示效果不可用/状态不允许, 调用方应直接绘制. */
int  Gfx_DrawWithEffects(Gfx *g, GfxEffect *const *effects, int count,
	GfxEffectDrawFn fn, void *user, GfxRect bounds);

/* 更新 ColorMatrix 效果的 20 个系数 (D2D 行主序 5x4, 含 alpha). */
int  Gfx_EffectSetColorMatrix(GfxEffect *fx, const float *matrix20);

/* 整帧后处理: UI 画完后、Present 前把效果链作用到整个 uiTarget.
 * 适合颜色矩阵/无障碍/整窗滤镜; 仅 DComp 路径生效. effects 由应用持有,
 * 必须比 Gfx 活得久 (至少到下一次 SetFrameEffects 或 Gfx_Shutdown).
 * count=0 清除; 返回 1 成功. */
#define GFX_MAX_FRAME_EFFECTS 4
int  Gfx_SetFrameEffects(Gfx *g, GfxEffect *const *effects, int count);

#ifdef __cplusplus
}
#endif

#endif /* SCV2_GFX_H */
