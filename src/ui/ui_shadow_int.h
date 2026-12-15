/*
 * ui_shadow_int.h - UiApp 窗口阴影的内部接线
 *
 * 阴影实现整体放在 ui_shadow.obj, ui_app.obj 只持有这张函数表指针并间接调用。
 * 不 opt-in 的可执行文件既不引用 UiApp_EnableWindowShadow, 也不需要该 obj 的
 * 任何符号 (UiApp_GShadow 定义在 ui_app.c 的 BSS), 链接器 /OPT:REF 会把
 * ui_shadow.obj 连同它单独引用的 Gfx_WindowShadow* 一起剥掉, 体积不变。
 *
 * 表本身必须可写 (BSS/堆): 静态 const 函数指针表会进 .rdata, 引用即拉入。
 */
#ifndef CUI_UI_SHADOW_INT_H
#define CUI_UI_SHADOW_INT_H

#include "ui/ui_app.h"

typedef struct UiAppShadowHooks {
	/* WM_CREATE 末尾调用 (Gfx 已就绪): 按 UiApp_EnableWindowShadow 存下的
	 * 配置启用阴影并关掉 DWM 自带矩形阴影; 返回 1 = 生效。 */
	int  (*begin)(UiApp *app);
	/* 四周阴影边距 (物理像素): 内容区 = 客户区扣掉这四条。
	 * 最大化或阴影失效时全 0。 */
	void (*insets)(UiApp *app, int *l, int *t, int *r, int *b);
	/* 每帧重绘前调用: 同步阴影表面与内容视觉偏移 (内部去重)。 */
	void (*layout)(UiApp *app);
	/* 激活态变化: 失焦时阴影压暗。 */
	void (*active)(UiApp *app, int focused);
} UiAppShadowHooks;

/* 定义在 ui_app.c (BSS, 全 0 = 未接线) */
extern const UiAppShadowHooks *UiApp_GShadow;

/* 由阴影参数推导四周边距 (DIP, 向上取整); 纯函数, 测试直接断言。 */
void UiApp_ShadowInsetsDip(float blur, float dx, float dy,
	int *l, int *t, int *r, int *b);

#endif /* CUI_UI_SHADOW_INT_H */
