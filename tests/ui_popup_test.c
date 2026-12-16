/*
 * ui_popup_test.c - 弹层几何/位移方向/时长常量 headless 自检
 */
#include <windows.h>
#include <stdint.h>
#include "ui/ui_popup.h"

int sprintf(char *buf, const char *fmt, ...);
size_t strlen(const char *s);

static int g_pass, g_fail;

static void out_(const char *s)
{
	DWORD n = 0;
	WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)strlen(s), &n, NULL);
}

#define CHECK(c) do { \
	if (c) g_pass++; \
	else { \
		char b_[320]; \
		g_fail++; \
		sprintf(b_, "FAIL line %d: %s\n", __LINE__, #c); \
		out_(b_); \
	} \
} while (0)

static int near_(float a, float b)
{
	float d = a - b;
	return d <= 0.001f && d >= -0.001f;
}

void __stdcall startup(void)
{
	UiRect anchor = Ui_Rect(100.0f, 100.0f, 80.0f, 30.0f);
	UiRect panel;
	float dx, dy;

	/* 面板在锚点下方 -> 入场起点在面板上方 (指向锚点) */
	panel = Ui_Rect(100.0f, 136.0f, 120.0f, 200.0f);
	CHECK(UiPopup_SideOf(anchor, panel) == UI_POPUP_BELOW);
	UiPopup_SlideDir(UI_POPUP_BELOW, 8.0f, &dx, &dy);
	CHECK(near_(dx, 0.0f) && near_(dy, -8.0f));
	UiPopup_SlideDir(UI_POPUP_BELOW, 6.0f, &dx, &dy);
	CHECK(near_(dx, 0.0f) && near_(dy, -6.0f));

	/* 上方翻转 */
	panel = Ui_Rect(100.0f, -80.0f, 120.0f, 70.0f);
	CHECK(UiPopup_SideOf(anchor, panel) == UI_POPUP_ABOVE);
	UiPopup_SlideDir(UI_POPUP_ABOVE, 8.0f, &dx, &dy);
	CHECK(near_(dx, 0.0f) && near_(dy, 8.0f));

	/* 左右侧落位 */
	panel = Ui_Rect(190.0f, 100.0f, 120.0f, 40.0f);
	CHECK(UiPopup_SideOf(anchor, panel) == UI_POPUP_RIGHT);
	UiPopup_SlideDir(UI_POPUP_RIGHT, 8.0f, &dx, &dy);
	CHECK(near_(dx, -8.0f) && near_(dy, 0.0f));

	panel = Ui_Rect(-30.0f, 100.0f, 120.0f, 40.0f);
	CHECK(UiPopup_SideOf(anchor, panel) == UI_POPUP_LEFT);
	UiPopup_SlideDir(UI_POPUP_LEFT, 8.0f, &dx, &dy);
	CHECK(near_(dx, 8.0f) && near_(dy, 0.0f));

	/* 主轴判定: 横向偏移更大时判左右, 即使纵向也有偏移 */
	panel = Ui_Rect(300.0f, 150.0f, 60.0f, 40.0f);
	CHECK(UiPopup_SideOf(anchor, panel) == UI_POPUP_RIGHT);
	panel = Ui_Rect(90.0f, 260.0f, 60.0f, 40.0f);
	CHECK(UiPopup_SideOf(anchor, panel) == UI_POPUP_BELOW);

	/* 未知方向不位移 */
	UiPopup_SlideDir(99, 8.0f, &dx, &dy);
	CHECK(near_(dx, 0.0f) && near_(dy, 0.0f));

	/* 定位: 下方空间够则放下方, 不够翻到上方, 四周留 8 */
	anchor = Ui_Rect(100.0f, 100.0f, 80.0f, 30.0f);
	panel = UiPopup_Place(NULL, anchor, 120.0f, 100.0f,
		UI_POPUP_BELOW, UI_POPUP_ALIGN_START, 6.0f);
	CHECK(near_(panel.x, 100.0f) && near_(panel.y, 136.0f));
	CHECK(near_(panel.w, 120.0f) && near_(panel.h, 100.0f));

	/* 入场/离场时长与 Dialog 对齐 (180ms / 140ms) */
	CHECK(Ui_AnimTweenMs(UI_AN_TWEEN_PANEL) == 180);
	CHECK(Ui_AnimTweenMs(UI_AN_TWEEN_PANEL_OUT) == 140);

	out_(g_fail ? "ui_popup: FAILED\n" : "ui_popup: all passed\n");
	{
		char summary[80];
		sprintf(summary, "passed=%d failed=%d\n", g_pass, g_fail);
		out_(summary);
	}
	ExitProcess(g_fail ? 1u : 0u);
}
