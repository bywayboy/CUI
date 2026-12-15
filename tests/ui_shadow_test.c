/*
 * ui_shadow_test.c - 窗口阴影 headless 自检
 * 覆盖默认参数、边距推导 (3σ+1 外扩 + 偏移) 与接线表挂接。
 */
#include <windows.h>
#include <stdint.h>
#include "ui/ui_shadow_int.h"

int sprintf(char *buf, const char *fmt, ...);
size_t strlen(const char *s);
void *memset(void *d, int c, size_t n);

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

void __stdcall startup(void)
{
	UiAppShadow d;
	int l, t, r, b;

	d = UiApp_ShadowDefault();
	CHECK(d.radius == 14.0f);
	CHECK(d.blur == 5.0f);
	CHECK(d.dx == 0.0f && d.dy == 4.0f);
	CHECK(d.color == 0x66000000u);
	CHECK(d.inactiveMul == 0.6f);

	/* 默认参数: ext = 3*5+1 = 16; 下偏 4 -> 上 12 / 下 20 */
	UiApp_ShadowInsetsDip(d.blur, d.dx, d.dy, &l, &t, &r, &b);
	CHECK(l == 16 && t == 12 && r == 16 && b == 20);

	/* 无模糊: ext = 1; 上边被偏移吃掉归 0 */
	UiApp_ShadowInsetsDip(0.0f, 0.0f, 4.0f, &l, &t, &r, &b);
	CHECK(l == 1 && t == 0 && r == 1 && b == 5);

	/* 右偏: 左侧收窄右侧加宽 */
	UiApp_ShadowInsetsDip(10.0f, 6.0f, 4.0f, &l, &t, &r, &b);
	CHECK(l == 25 && t == 27 && r == 37 && b == 35);

	/* 偏移大于外扩: 对应边归 0 而不出现负边距 */
	UiApp_ShadowInsetsDip(0.0f, -12.0f, 10.0f, &l, &t, &r, &b);
	CHECK(l == 13 && t == 0 && r == 0 && b == 11);

	/* 小数向上取整: ext = 8.5, 上下 4.5/12.5 */
	UiApp_ShadowInsetsDip(2.5f, 0.0f, 4.0f, &l, &t, &r, &b);
	CHECK(l == 9 && t == 5 && r == 9 && b == 13);

	/* 负 sigma 按 0 处理, 不进负边距 */
	UiApp_ShadowInsetsDip(-3.0f, 0.0f, 0.0f, &l, &t, &r, &b);
	CHECK(l == 1 && t == 1 && r == 1 && b == 1);

	/* 接线: 未调用时不挂接, 调用后四钩全齐, NULL 撤销 */
	CHECK(UiApp_GShadow == NULL);
	UiApp_EnableWindowShadow(&d);
	CHECK(UiApp_GShadow != NULL);
	CHECK(UiApp_GShadow->begin != NULL);
	CHECK(UiApp_GShadow->insets != NULL);
	CHECK(UiApp_GShadow->layout != NULL);
	CHECK(UiApp_GShadow->active != NULL);
	UiApp_EnableWindowShadow(NULL);
	CHECK(UiApp_GShadow == NULL);

	out_(g_fail ? "ui_shadow: FAILED\n" : "ui_shadow: all passed\n");
	{
		char summary[80];
		sprintf(summary, "passed=%d failed=%d\n", g_pass, g_fail);
		out_(summary);
	}
	ExitProcess(g_fail ? 1u : 0u);
}
