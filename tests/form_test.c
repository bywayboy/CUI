#include <windows.h>
#include <string.h>
#include "ui/ui_form.h"

int sprintf(char *buf, const char *fmt, ...);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
void __security_init_cookie(void);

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

#define FN_BASE \
	.visible=1, .enabled=1, .wMode=UI_FN_SIZE_FILL, .hMode=UI_FN_SIZE_FIXED, \
	.align=UI_FN_ALIGN_START, .textAlign=UI_FN_ALIGN_START, .textVAlign=UI_FN_VALIGN_CENTER, \
	.gap=8.0f, .gridRows=1, .gridCols=1, .gridRow=-1, .gridCol=-1, .rowSpan=1, .colSpan=1, \
	.valueMin=0.0f, .valueMax=1.0f, .pageSize=10, .fit=0, .syntax=1, \
	.ringMax=100.0f, .ringWidth=14.0f, .ecc=0, \
	.logoRatio=0.2f, .qrPad=1.0f, .bgColor=0xFFFFFFFFu

static int near_float(float a, float b)
{
	float d = a - b;
	if (d < 0.0f) d = -d;
	return d < 0.01f;
}

static void test_metadata(void)
{
	int i;
	for (i = 0; i < UI_FN_COUNT; i++) {
		const char *name = UiForm_TypeName(i);
		CHECK(name && name[0] && name[0] != '?');
		CHECK(UiForm_TypeFromName(name) == i);
		CHECK(UiForm_DefaultW(i) > 0.0f);
		CHECK(UiForm_DefaultH(i) > 0.0f);
	}
	CHECK(UiForm_TypeFromName(NULL) == -1);
	CHECK(UiForm_TypeFromName("unknown") == -1);
	CHECK(strcmp(UiForm_TypeName(-1), "?") == 0);
	CHECK(strcmp(UiForm_TypeName(UI_FN_COUNT), "?") == 0);
	CHECK(UiForm_DefaultW(-1) == 100.0f);
	CHECK(UiForm_DefaultH(UI_FN_COUNT) == 32.0f);
	CHECK(UiForm_IsContainer(UI_FN_COLUMN));
	CHECK(UiForm_IsContainer(UI_FN_TABS));
	CHECK(UiForm_IsContainer(UI_FN_SCROLL));
	CHECK(!UiForm_IsContainer(UI_FN_LABEL));
	CHECK(!UiForm_IsContainer(UI_FN_RADIO));
	CHECK(!UiForm_IsContainer(-1));
	CHECK(!UiForm_IsContainer(UI_FN_COUNT));
	CHECK(UiForm_IsLayoutContainer(UI_FN_GRID));
	CHECK(!UiForm_IsLayoutContainer(UI_FN_LOADING));
	CHECK(UiForm_CanParent(UI_FN_PANEL, UI_FN_RADIO));
	CHECK(!UiForm_CanParent(UI_FN_LABEL, UI_FN_RADIO));
	CHECK(near_float(dn_tabs_header_h(0), 38.0f));
	CHECK(near_float(dn_tabs_header_h(1), 34.0f));
	CHECK(near_float(dn_tabs_header_h(2), 36.0f));
	CHECK(near_float(dn_clampf(5.0f, 0.0f, 1.0f), 1.0f));
	CHECK(near_float(dn_clampf(-5.0f, 0.0f, 1.0f), 0.0f));
}

static void test_column_row_and_constraints(void)
{
	static int kids[] = { 1, 2, 3 };
	static UiFormNode nodes[] = {
		{ FN_BASE, .type=UI_FN_COLUMN, .owner=0, .parent=-1, .id="root", .name="Root", .w=320, .h=240, .padding={10, 10, 10, 10}, .gap=8, .children=kids, .childCount=3 },
		{ FN_BASE, .type=UI_FN_LABEL, .owner=0, .parent=0, .id="a", .name="A", .w=80, .h=20 },
		{ FN_BASE, .type=UI_FN_BUTTON, .owner=0, .parent=0, .id="b", .name="B", .w=80, .h=32, .visible=0 },
		{ FN_BASE, .type=UI_FN_LABEL, .owner=0, .parent=0, .id="c", .name="C", .w=80, .h=40, .minH=50, .maxH=60, .margin={5, 3, 7, 4} }
	};
	static UiFormView views[] = { { "main", "Main", 200, 100, 0, 0 } };
	static UiFormHost hosts[] = { { "main", "Main", "Main", UI_FH_WINDOW, 0, 200, 100, 0, 0, 0, 0 } };
	static UiFormDoc doc = { .nodes=nodes, .nodeCount=4, .views=views, .viewCount=1, .hosts=hosts, .hostCount=1 };
	UiRect rects[4];

	CHECK(UiForm_Layout(&doc, 0, Ui_Rect(0, 0, 200, 100), rects, 4) == 1);
	CHECK(near_float(rects[0].x, 0) && near_float(rects[0].w, 200));
	CHECK(near_float(rects[1].x, 10) && near_float(rects[1].y, 10));
	CHECK(near_float(rects[1].w, 180) && near_float(rects[1].h, 20));
	CHECK(near_float(rects[3].x, 15) && near_float(rects[3].y, 41));
	CHECK(near_float(rects[3].w, 168) && near_float(rects[3].h, 50));
	CHECK(UiForm_FindNodeAt(&doc, 0, rects, 12, 12) == 1);
	CHECK(UiForm_FindNodeAt(&doc, 0, rects, 20, 50) == 3);
	CHECK(UiForm_FindNodeAt(&doc, 0, rects, 250, 250) == -1);
	CHECK(UiForm_FindNodeAt(&doc, 1, rects, 12, 12) == -1);
	CHECK(UiForm_Layout(&doc, 0, Ui_Rect(0, 0, 200, 100), rects, 0) == 0);
	CHECK(UiForm_Layout(NULL, 0, Ui_Rect(0, 0, 200, 100), rects, 4) == 0);

	nodes[2].visible = 1;
	nodes[1].wMode = UI_FN_SIZE_FIXED;
	nodes[2].wMode = UI_FN_SIZE_GROW;
	nodes[3].visible = 0;
	nodes[2].hMode = UI_FN_SIZE_AUTO;
	nodes[2].h = 0;
	nodes[0].type = UI_FN_ROW;
	UiForm_NormalizeSizeModes(&doc);
	CHECK(nodes[2].wMode == UI_FN_SIZE_FILL);
	CHECK(nodes[2].hMode == UI_FN_SIZE_FIXED);
	CHECK(near_float(nodes[2].h, UiForm_DefaultH(UI_FN_BUTTON)));
	CHECK(UiForm_Layout(&doc, 0, Ui_Rect(0, 0, 200, 100), rects, 4) == 1);
	CHECK(near_float(rects[1].w, 80) && near_float(rects[1].h, 20));
	CHECK(near_float(rects[2].x, 98) && near_float(rects[2].w, 92));
}

static void test_absolute(void)
{
	static int kids[] = { 1, 2 };
	static UiFormNode nodes[] = {
		{ FN_BASE, .type=UI_FN_ABSOLUTE, .owner=0, .parent=-1, .id="root", .name="Root", .children=kids, .childCount=2 },
		{ FN_BASE, .type=UI_FN_LABEL, .owner=0, .parent=0, .id="fixed", .name="Fixed", .w=60, .h=20, .wMode=UI_FN_SIZE_FIXED, .hMode=UI_FN_SIZE_FIXED, .x=12, .y=7, .margin={2, 3, 0, 0}, .padding={10, 10, 10, 10} },
		{ FN_BASE, .type=UI_FN_LABEL, .owner=0, .parent=0, .id="stretch", .name="Stretch", .hMode=UI_FN_SIZE_FILL, .anchors=UI_FN_ANCHOR_RIGHT | UI_FN_ANCHOR_BOTTOM, .margin={0, 0, 8, 6} }
	};
	static UiFormView views[] = { { "main", "Main", 200, 100, 0, 0 } };
	static UiFormDoc doc = { .nodes=nodes, .nodeCount=3, .views=views, .viewCount=1 };
	UiRect rects[3], inner;

	CHECK(UiForm_Layout(&doc, 0, Ui_Rect(10, 20, 200, 100), rects, 3) == 1);
	CHECK(near_float(rects[1].x, 24) && near_float(rects[1].y, 30));
	CHECK(near_float(rects[1].w, 60) && near_float(rects[1].h, 20));
	CHECK(near_float(rects[2].x, 10) && near_float(rects[2].y, 20));
	CHECK(near_float(rects[2].w, 192) && near_float(rects[2].h, 94));
	dn_inset(Ui_Rect(10, 20, 200, 100), nodes[2].margin, &inner);
	CHECK(near_float(inner.x, 10) && near_float(inner.y, 20));
	CHECK(near_float(inner.w, 192) && near_float(inner.h, 94));
	dn_inset(Ui_Rect(0, 0, 2, 2), nodes[1].padding, &inner);
	CHECK(near_float(inner.w, 0) && near_float(inner.h, 0));
}

static void test_grid(void)
{
	static int kids[] = { 1, 2, 3, 4 };
	static UiFormNode nodes[] = {
		{ FN_BASE, .type=UI_FN_GRID, .owner=0, .parent=-1, .id="root", .name="Root", .gridCols=3, .gridColGap=10, .gridColTracks="100,1fr,auto", .children=kids, .childCount=4 },
		{ FN_BASE, .type=UI_FN_LABEL, .owner=0, .parent=0, .id="a", .name="A", .w=80, .h=20, .align=UI_FN_ALIGN_CENTER },
		{ FN_BASE, .type=UI_FN_LABEL, .owner=0, .parent=0, .id="b", .name="B", .w=80, .h=20, .textAlign=UI_FN_ALIGN_END },
		{ FN_BASE, .type=UI_FN_LABEL, .owner=0, .parent=0, .id="c", .name="C", .w=60, .h=20, .wMode=UI_FN_SIZE_FIXED },
		{ FN_BASE, .type=UI_FN_LABEL, .owner=0, .parent=0, .id="span", .name="Span", .w=80, .h=20, .gridCol=0, .colSpan=2 }
	};
	static UiFormView views[] = { { "main", "Main", 300, 100, 0, 0 } };
	static UiFormDoc doc = { .nodes=nodes, .nodeCount=5, .views=views, .viewCount=1 };
	UiRect rects[5];
	float xs[3], ws[3];

	CHECK(UiForm_GridColumns(&doc, &nodes[0], Ui_Rect(0, 0, 300, 100), xs, ws, 3) == 3);
	CHECK(near_float(xs[0], 0) && near_float(ws[0], 100));
	CHECK(near_float(xs[1], 110) && near_float(ws[1], 120));
	CHECK(near_float(xs[2], 240) && near_float(ws[2], 60));
	CHECK(UiForm_Layout(&doc, 0, Ui_Rect(0, 0, 300, 100), rects, 5) == 1);
	CHECK(near_float(rects[1].x, 0) && near_float(rects[1].w, 100));
	CHECK(near_float(rects[2].x, 110) && near_float(rects[2].w, 120));
	CHECK(near_float(rects[3].x, 240) && near_float(rects[3].w, 60));
	CHECK(near_float(rects[4].x, 0) && near_float(rects[4].w, 230));

	nodes[0].gridColTracks = "";
	CHECK(UiForm_Layout(&doc, 0, Ui_Rect(0, 0, 300, 100), rects, 5) == 1);
	CHECK(near_float(rects[1].w, 280.0f / 3.0f));
	nodes[0].gridColTracks = "bad,-4,2fr";
	CHECK(UiForm_GridColumns(&doc, &nodes[0], Ui_Rect(0, 0, 300, 100), xs, ws, 3) == 3);
	CHECK(near_float(ws[0] + ws[1] + ws[2], 280));
	CHECK(UiForm_GridColumns(&doc, &nodes[0], Ui_Rect(0, 0, 300, 100), xs, ws, 0) == 0);
}

static void test_tabs_scroll_and_live_state(void)
{
	static int rootKids[] = { 1 };
	static int tabKids[] = { 2, 3 };
	static int pageKids[] = { 4 };
	static int page2Kids[] = { 5 };
	static int scrollKids[] = { 6, 7 };
	static UiFormNode nodes[] = {
		{ FN_BASE, .type=UI_FN_COLUMN, .owner=0, .parent=-1, .id="root", .name="Root", .children=rootKids, .childCount=1 },
		{ FN_BASE, .type=UI_FN_TABS, .owner=0, .parent=0, .id="tabs", .name="Tabs", .h=220, .selected=0, .padding={10, 10, 10, 10}, .children=tabKids, .childCount=2 },
		{ FN_BASE, .type=UI_FN_PANEL, .owner=0, .parent=1, .id="page1", .name="Page 1", .children=pageKids, .childCount=1 },
		{ FN_BASE, .type=UI_FN_PANEL, .owner=0, .parent=1, .id="page2", .name="Page 2", .children=page2Kids, .childCount=1 },
		{ FN_BASE, .type=UI_FN_LABEL, .owner=0, .parent=2, .id="first", .name="First", .w=80, .h=20 },
		{ FN_BASE, .type=UI_FN_SCROLL, .owner=0, .parent=3, .id="scroll", .name="Scroll", .gap=6, .padding={0, 4, 0, 4}, .children=scrollKids, .childCount=2 },
		{ FN_BASE, .type=UI_FN_LABEL, .owner=0, .parent=5, .id="scroll-a", .name="A", .w=80, .h=30 },
		{ FN_BASE, .type=UI_FN_LABEL, .owner=0, .parent=5, .id="scroll-b", .name="B", .w=80, .h=40, .margin={0, 2, 0, 3} }
	};
	static UiFormView views[] = { { "main", "Main", 300, 300, 0, 0 } };
	static UiFormDoc doc = { .nodes=nodes, .nodeCount=8, .views=views, .viewCount=1 };
	UiRect rects[8];

	CHECK(UiForm_Layout(&doc, 0, Ui_Rect(0, 0, 300, 300), rects, 8) == 1);
	CHECK(near_float(rects[2].x, 10) && near_float(rects[2].y, 48));
	CHECK(near_float(rects[2].w, 280) && near_float(rects[2].h, 162));
	CHECK(UiForm_FindNodeAt(&doc, 0, rects, 20, 60) == 4);

	nodes[1].selected = 1;
	CHECK(UiForm_Layout(&doc, 0, Ui_Rect(0, 0, 300, 300), rects, 8) == 1);
	CHECK(near_float(rects[3].x, rects[2].x) && near_float(rects[3].y, rects[2].y));
	CHECK(near_float(rects[5].y, 48));
	CHECK(near_float(UiForm_ScrollContentH(&doc, 5), 89));
	CHECK(near_float(rects[7].y, 90) && near_float(rects[7].h, 40));
	CHECK(UiForm_FindNodeAt(&doc, 0, rects, 20, 60) == 6);

	nodes[3].visible = 0;
	CHECK(UiForm_Layout(&doc, 0, Ui_Rect(0, 0, 300, 300), rects, 8) == 1);
	CHECK(UiForm_FindNodeAt(&doc, 0, rects, 20, 60) == 1);
	CHECK(UiForm_LayoutParent(&doc, 6) == 5);
	CHECK(UiForm_LayoutParent(&doc, -1) == -1);
	CHECK(UiForm_LayoutParent(&doc, 7) == 5);
	CHECK(UiForm_LayoutParent(&doc, 8) == -1);
	CHECK(UiForm_LayoutParent(NULL, 0) == -1);
	CHECK(near_float(UiForm_ScrollContentH(NULL, 5), 0));
	CHECK(near_float(UiForm_ScrollContentH(&doc, -1), 0));
}

static int run_tests(void)
{
	test_metadata();
	test_column_row_and_constraints();
	test_absolute();
	test_grid();
	test_tabs_scroll_and_live_state();
	{
		char summary[128];
		sprintf(summary, "form_test: %d passed, %d failed\n", g_pass, g_fail);
		out_(summary);
	}
	return g_fail != 0;
}

#ifdef NO_CRT_NO_DEFAULTLIB
void __stdcall startup(void)
{
	__security_init_cookie();
	ExitProcess(run_tests());
}
#endif
