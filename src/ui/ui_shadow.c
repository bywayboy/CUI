/*
 * ui_shadow.c - UiApp 顶层窗口软阴影 (DComp surface + GPU D2D 落边)
 *
 * 内容交换链保持内容尺寸, 由视觉偏移放到窗口内缩位置; 窗口四周扩出的透明
 * 边距里放一块独立阴影表面 (GPU: D2D 圆角剪影 + 内置 Shadow 效果落边),
 * 垫在内容下面。窗口矩形的外扩、边距区的命中测试 (点穿/贴边缩放) 都在
 * ui_app.c, 这里只管:
 *   - 参数与边距推算;
 *   - 启用 (Gfx_WindowShadowEnable + 关掉 DWM 矩形阴影);
 *   - 每帧布局同步与激活态调暗。
 *
 * 见 ui_shadow_int.h: 整个 obj 只在应用调用 UiApp_EnableWindowShadow 时被
 * 链接进来, 其余可执行文件体积不受影响。
 */
#include <windows.h>
#include <dwmapi.h>
#include "ui/ui_shadow_int.h"
#include "log.h"

static UiAppShadow g_cfg;
static int g_armed;

static int dip_ceil(float v)
{
	int i;
	if (v <= 0.0f) return 0;
	i = (int)v;
	return (float)i < v ? i + 1 : i;
}

UiAppShadow UiApp_ShadowDefault(void)
{
	UiAppShadow s;
	s.radius = 14.0f;
	s.blur = 5.0f;
	s.dx = 0.0f;
	s.dy = 4.0f;
	s.color = 0x66000000u;
	s.inactiveMul = 0.6f;
	return s;
}

void UiApp_ShadowInsetsDip(float blur, float dx, float dy,
	int *l, int *t, int *r, int *b)
{
	float ext = 3.0f * (blur > 0.0f ? blur : 0.0f) + 1.0f;
	if (l) *l = dip_ceil(ext - dx);
	if (t) *t = dip_ceil(ext - dy);
	if (r) *r = dip_ceil(ext + dx);
	if (b) *b = dip_ceil(ext + dy);
}

static void sh_insets(UiApp *app, int *l, int *t, int *r, int *b)
{
	float s, ext;
	if (!app || !app->shadowOn || !app->hwnd || IsZoomed(app->hwnd) ||
		!Gfx_WindowShadowOK(app->gfx)) {
		*l = *t = *r = *b = 0;
		return;
	}
	s = app->scale > 0.0f ? app->scale : 1.0f;
	ext = 3.0f * g_cfg.blur + 1.0f;
	*l = dip_ceil((ext - g_cfg.dx) * s);
	*t = dip_ceil((ext - g_cfg.dy) * s);
	*r = dip_ceil((ext + g_cfg.dx) * s);
	*b = dip_ceil((ext + g_cfg.dy) * s);
}

static int sh_begin(UiApp *app)
{
	GfxWindowShadow ws;
	enum DWMNCRENDERINGPOLICY pol = DWMNCRP_DISABLED;
	if (!app || !app->gfx || !g_armed) return 0;
	ws.radius = g_cfg.radius;
	ws.blur = g_cfg.blur;
	ws.dx = g_cfg.dx;
	ws.dy = g_cfg.dy;
	ws.color = g_cfg.color;
	if (!Gfx_WindowShadowEnable(app->gfx, &ws)) {
		Log_Write("[app] window shadow unsupported (ulw?)");
		return 0;
	}
	/* DWM 只能给矩形阴影/细边, 和自绘圆角对不上; 关掉后窗口外露的
	 * 就只有我们的软阴影。最小化/还原过渡不受影响。 */
	DwmSetWindowAttribute(app->hwnd, DWMWA_NCRENDERING_POLICY,
		&pol, sizeof(pol));
	return 1;
}

static void sh_layout(UiApp *app)
{
	int l, t, r, b;
	if (!app || !app->gfx) return;
	sh_insets(app, &l, &t, &r, &b);
	Gfx_WindowShadowLayout(app->gfx, l, t, r, b);
}

static void sh_active(UiApp *app, int focused)
{
	if (!app || !app->gfx) return;
	Gfx_WindowShadowSetOpacity(app->gfx, focused ? 1.0f : g_cfg.inactiveMul);
}

/* BSS 函数表: 首次接线时填。const 表会进 .rdata, 引用即把本 obj 拉进来。 */
static UiAppShadowHooks g_hooks;

void UiApp_EnableWindowShadow(const UiAppShadow *cfg)
{
	if (!cfg) {
		g_armed = 0;
		UiApp_GShadow = NULL;
		return;
	}
	g_cfg = *cfg;
	if (g_cfg.radius < 0.0f) g_cfg.radius = 0.0f;
	if (g_cfg.blur < 0.0f) g_cfg.blur = 0.0f;
	if (g_cfg.inactiveMul < 0.0f) g_cfg.inactiveMul = 0.0f;
	if (g_cfg.inactiveMul > 1.0f) g_cfg.inactiveMul = 1.0f;
	g_armed = 1;
	g_hooks.begin = sh_begin;
	g_hooks.insets = sh_insets;
	g_hooks.layout = sh_layout;
	g_hooks.active = sh_active;
	UiApp_GShadow = &g_hooks;
}
