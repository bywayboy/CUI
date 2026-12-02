/*
 * zipres.c - 内嵌资源包样例: RCDATA 挂载 / 条目列表 / 预览 / 流式读取 / res:// SVG
 *
 * 构建期把 res\app 打成 build\app_res.zip, 由 rc.exe 以 RCDATA(101) 嵌入本 exe。
 * 运行期 UiRes_AttachResource 只解析中央目录, 读取时按需 INFLATE:
 *   - res://icons/logo.svg 直接交给 UiImage (矢量, 随视区尺寸重栅格化);
 *   - 左下列表来自包内条目, 点击在右侧预览文本;
 *   - "流式读取" 用 17 字节分片验证 UiRes_Open/UiRes_ReadChunk;
 *   - "负例" 读取不存在的条目, 验证错误码而不会崩溃。
 * 开发期设置 CUI_RES_FILE=<zip 路径> 可热替换内嵌包。
 */
#include <windows.h>
#include <stdarg.h>
#include "ui/ui_app.h"
#include "ui/ui_layout.h"
#include "ui/ui_widgets.h"
#include "ui/ui_image.h"
#include "res/ui_res.h"

void *malloc(size_t n);
void free(void *p);
void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
int vsnprintf(char *buf, size_t cap, const char *fmt, va_list ap);
int snprintf(char *buf, size_t cap, const char *fmt, ...);

#define MAX_ENTRIES 64
#define PREVIEW_CAP 8192
#define ROW_H       26.0f

typedef struct Entry {
	const char *path;
	int size;
} Entry;

typedef struct App {
	UiApp *app;
	UiImage *img;
	int fit;
	int count;
	int sel;
	int overrideEnv;
	int statusKind;          /* 0 中性 / 1 成功 / 2 错误 */
	Entry entries[MAX_ENTRIES];
	UiRect rowRc[MAX_ENTRIES];
	int rowDrawn;
	char preview[PREVIEW_CAP];
	int previewLen;
	int previewTrunc;
	char status[256];
} App;

static void status_(App *a, int kind, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(a->status, sizeof(a->status), fmt, ap);
	va_end(ap);
	a->statusKind = kind;
	if (a->app) UiApp_Invalidate(a->app);
}

static void refresh_entries(App *a)
{
	int i, n = UiRes_Count();

	if (n > MAX_ENTRIES) n = MAX_ENTRIES;
	a->count = n;
	for (i = 0; i < n; i++) {
		UiResFile *f;
		a->entries[i].path = UiRes_PathAt(i);
		a->entries[i].size = -1;
		f = a->entries[i].path ? UiRes_Open(a->entries[i].path) : NULL;
		if (f) {
			a->entries[i].size = UiRes_Size(f);
			UiRes_Close(f);
		}
	}
	if (a->sel >= a->count) a->sel = a->count > 0 ? 0 : -1;
}

static void preview_(App *a, int idx)
{
	void *data;
	int len = 0, n;

	if (idx < 0 || idx >= a->count) {
		a->sel = -1;
		return;
	}
	a->sel = idx;
	a->preview[0] = 0;
	a->previewLen = 0;
	a->previewTrunc = 0;
	data = UiRes_Load(a->entries[idx].path, &len);
	if (!data) {
		status_(a, 2, "读取 %s 失败 (LastError=%d)",
			a->entries[idx].path, UiRes_LastError());
		return;
	}
	n = len;
	if (n > PREVIEW_CAP - 1) {
		n = PREVIEW_CAP - 1;
		a->previewTrunc = 1;
	}
	if (n > 0) memcpy(a->preview, data, (size_t)n);
	a->preview[n] = 0;
	a->previewLen = n;
	free(data);
	status_(a, 0, "预览 %s: %d 字节%s", a->entries[idx].path, len,
		a->previewTrunc ? " (已截断)" : "");
}

static void mount_(App *a)
{
	int rc;

	UiRes_Detach();
	rc = UiRes_AttachResource(NULL, UI_RES_RCDATA_ID);
	if (rc != 0) {
		a->count = 0;
		a->sel = -1;
		status_(a, 2, "挂载失败 rc=%d (LastError=%d)", rc, UiRes_LastError());
		return;
	}
	refresh_entries(a);
	UiImage_LoadUrl(a->img, "res://icons/logo.svg");
	if (a->count > 0) preview_(a, a->sel = 0);
	status_(a, 1, "已挂载 %d 个条目%s", a->count,
		a->overrideEnv ? " (CUI_RES_FILE 覆盖)" : "");
}

static void stream_(App *a)
{
	unsigned char buf[64];
	int total = 0, n, declared;
	UiResFile *f;

	if (a->sel < 0) {
		status_(a, 0, "先在中间列表选择一个条目");
		return;
	}
	f = UiRes_Open(a->entries[a->sel].path);
	if (!f) {
		status_(a, 2, "打开流失败 (LastError=%d)", UiRes_LastError());
		return;
	}
	declared = UiRes_Size(f);
	while ((n = UiRes_ReadChunk(f, buf, 17)) > 0) total += n;
	UiRes_Close(f);
	if (n < 0)
		status_(a, 2, "流式读取出错 (LastError=%d)", UiRes_LastError());
	else if (total == declared)
		status_(a, 1, "流式读取 %s: %d/%d 字节 (17B 分片)",
			a->entries[a->sel].path, total, declared);
	else
		status_(a, 2, "流式读取长度不符: %d/%d", total, declared);
}

static void negative_(App *a)
{
	void *p;
	int len = 0;

	p = UiRes_Load("res://no/such/file.txt", &len);
	if (!p && UiRes_LastError() == UI_RES_E_NOTFOUND)
		status_(a, 1, "负例: missing 返回 UI_RES_E_NOTFOUND, 未崩溃");
	else if (!p)
		status_(a, 2, "负例: 返回 NULL 但 LastError=%d", UiRes_LastError());
	else {
		free(p);
		status_(a, 2, "负例: 不应读到的条目返回了 %d 字节", len);
	}
}

static void on_init(UiApp *app, void *user)
{
	App *a = (App *)user;

	a->app = app;
	a->sel = -1;
	a->fit = UI_IMG_FIT_CONTAIN;
	a->overrideEnv =
		GetEnvironmentVariableW(L"CUI_RES_FILE", NULL, 0) > 0;
	a->img = UiImage_Create(app->gfx, NULL);
	UiImage_SetContext(a->img, &app->ui);
	UiImage_SetBackground(a->img, 0xFFE9EFF7u);
	UiImage_SetRadius(a->img, 12.0f);
	UiImage_SetFit(a->img, a->fit);
	mount_(a);
}

static const char *fit_text(int fit)
{
	switch (fit) {
	case UI_IMG_FIT_COVER: return "剪裁";
	case UI_IMG_FIT_STRETCH: return "拉伸";
	default: return "留白";
	}
}

static void draw_row(App *a, UiTheme *t, int i, float x, float y, float w)
{
	const Entry *e = &a->entries[i];
	char buf[32];
	int sel = (i == a->sel);

	a->rowRc[i] = Ui_Rect(x, y, w, ROW_H - 2);
	if (sel) Gfx_FillRoundRect(a->app->gfx, a->rowRc[i], 6.0f, t->card);
	Gfx_Text(a->app->gfx, t->fSmall, e->path ? e->path : "?",
		Ui_Rect(x + 8, y, w - 70, ROW_H - 2),
		sel ? t->blue : t->text2, GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
	if (e->size >= 0) {
		snprintf(buf, sizeof(buf), "%d B", e->size);
		Gfx_Text(a->app->gfx, t->fMini, buf,
			Ui_Rect(x + w - 62, y, 54, ROW_H - 2),
			sel ? t->blue : t->hint, GFX_TEXT_RIGHT | GFX_TEXT_VCENTER);
	}
}

static void draw_preview(App *a, UiTheme *t, UiRect rc)
{
	char line[256];
	float y = rc.y + 44;
	int pos = 0, row = 0, maxLines;

	maxLines = (int)((rc.h - 52) / 17.0f);
	while (pos < a->previewLen && row < maxLines) {
		int end = pos, n;
		while (end < a->previewLen && a->preview[end] != '\n' &&
			a->preview[end] != '\r')
			end++;
		n = end - pos;
		if (n > (int)sizeof(line) - 1) n = (int)sizeof(line) - 1;
		if (n > 0) memcpy(line, a->preview + pos, (size_t)n);
		line[n] = 0;
		Gfx_Text(a->app->gfx, t->fSmall, line,
			Ui_Rect(rc.x + 10, y, rc.w - 20, 17.0f),
			t->text2, GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		row++;
		y += 17.0f;
		while (end < a->previewLen && (a->preview[end] == '\n' ||
			a->preview[end] == '\r'))
			end++;
		pos = end;
	}
}

static void on_frame(UiApp *app, void *user)
{
	App *a = (App *)user;
	UiTheme *t = &app->theme;
	UiRect card = Ui_Rect(20, 20, app->w - 40, app->h - 40);
	UiStack left;
	UiRect body, cols[3], barcells[5], titleRc, barRc;
	UiFixedSize cfx[3], bfx[5];
	UiMeasureItem cit[3], bit[5];
	float x1, w1, x2, w2, x3, w3, top, h;
	char buf[160];
	int i, maxRows;

	Gfx_FillRoundRectGradV(app->gfx, Ui_Rect(0, 0, app->w, app->h),
		14.0f, t->page, t->page2);
	Ui_Panel(&app->ui, card);

	/* 纵向骨架: 标题 34 / 三栏主体(grow) / 底部操作栏 36 */
	{
		UiRect inner = Ui_Rect(card.x + 22, card.y + 18,
			card.w - 44, card.h - 36);
		UiRect vc[3];
		UiFixedSize vf[3];
		UiMeasureItem vit[3];
		vf[0].w = 0.0f; vf[0].h = 34.0f;
		vf[1].w = 0.0f; vf[1].h = 0.0f;
		vf[2].w = 0.0f; vf[2].h = 36.0f;
		vit[0] = Ui_FixedItem(&vf[0], 0.0f);
		vit[1] = Ui_FixedItem(&vf[1], 1.0f);
		vit[1].minSize = 160.0f;
		vit[2] = Ui_FixedItem(&vf[2], 0.0f);
		if (!Ui_FlexLayout(inner, UI_COLUMN, 12.0f, vit, 3, vc)) {
			vc[0] = Ui_Rect(inner.x, inner.y, inner.w, 34);
			vc[1] = Ui_Rect(inner.x, inner.y + 46, inner.w, inner.h - 94);
			vc[2] = Ui_Rect(inner.x, inner.y + inner.h - 36, inner.w, 36);
		}
		titleRc = vc[0];
		body = vc[1];
		barRc = vc[2];
	}

	Gfx_Text(app->gfx, t->fBig, "CUI ZipRes", titleRc,
		t->text, GFX_TEXT_VCENTER);
	Gfx_Text(app->gfx, t->fSmall,
		"RCDATA(101) → ZIP32 → 按需 INFLATE · res:// 分派给 UiImage",
		Ui_Rect(titleRc.x + 340, titleRc.y, titleRc.w - 362, titleRc.h),
		t->hint, GFX_TEXT_RIGHT | GFX_TEXT_VCENTER);
	cfx[0].w = 300.0f; cfx[1].w = 280.0f; cfx[2].w = 0.0f;
	for (i = 0; i < 3; i++) cfx[i].h = body.h;
	cit[0] = Ui_FixedItem(&cfx[0], 0.0f);
	cit[1] = Ui_FixedItem(&cfx[1], 0.0f);
	cit[2] = Ui_FixedItem(&cfx[2], 1.0f);
	if (!Ui_FlexLayout(body, UI_ROW, 16.0f, cit, 3, cols)) {
		cols[0] = Ui_Rect(body.x, body.y, 300, body.h);
		cols[1] = Ui_Rect(body.x + 316, body.y, 280, body.h);
		cols[2] = Ui_Rect(body.x + 612, body.y, body.w - 612, body.h);
	}
	top = body.y;
	h = body.h;
	x1 = cols[0].x; w1 = cols[0].w;
	x2 = cols[1].x; w2 = cols[1].w;
	x3 = cols[2].x; w3 = cols[2].w;

	/* 左: 矢量图标 + fit 控件 */
	Gfx_FillRoundRect(app->gfx, cols[0], 12.0f, t->frame);
	Ui_StackBeginPad(&left, cols[0], UI_COLUMN, 0.0f, 16, 12, 16, 12);
	Gfx_Text(app->gfx, t->fLabel, "矢量图标  res://icons/logo.svg",
		Ui_StackTake(&left, 22), t->text, GFX_TEXT_VCENTER);
	Ui_StackSkip(&left, 6);
	{
		/* 图片保持 300 高的原始视区, 不随窗口拉伸 */
		UiRect img = Ui_StackTake(&left, 300);
		UiImage_SetRect(a->img, img);
	}
	UiImage_Draw(a->img, t);
	Ui_StackSkip(&left, 8);
	if (UiImage_State(a->img) == UI_IMG_ERROR) {
		snprintf(buf, sizeof(buf), "%s (err=%d)",
			UiImage_StrError(UiImage_LastError(a->img)),
			UiImage_LastError(a->img));
	} else {
		snprintf(buf, sizeof(buf), "%s  内在 %d x %d",
			UiImage_IsVector(a->img) ? "SVG 矢量" : "位图",
			(int)UiImage_IntrinsicWidth(a->img),
			(int)UiImage_IntrinsicHeight(a->img));
	}
	Gfx_Text(app->gfx, t->fSmall, buf, Ui_StackTake(&left, 20),
		UiImage_State(a->img) == UI_IMG_ERROR ? t->red : t->hint,
		GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
	Ui_StackSkip(&left, 2);
	Gfx_Text(app->gfx, t->fMini,
		"调整窗口或切换 fit: 按新视区重新栅格化, 不放大小位图。",
		Ui_StackTake(&left, 34), t->hint,
		GFX_TEXT_WRAP | GFX_TEXT_VCENTER);
	{
		/* 弹簧把按钮行压到底部 */
		float gap = Ui_StackRemaining(&left) - 32.0f;
		UiRect row;
		UiRect bc[3];
		UiFixedSize f[3];
		UiMeasureItem it[3];
		if (gap > 0.0f) Ui_StackSkip(&left, gap);
		row = Ui_StackTake(&left, 32);
		f[0].w = 84.0f; f[1].w = 84.0f; f[2].w = 84.0f;
		for (i = 0; i < 3; i++) f[i].h = row.h;
		it[0] = Ui_FixedItem(&f[0], 0.0f);
		it[1] = Ui_FixedItem(&f[1], 0.0f);
		it[2] = Ui_FixedItem(&f[2], 0.0f);
		if (Ui_FlexLayout(row, UI_ROW, 8.0f, it, 3, bc)) {
			if (Ui_Button(&app->ui, Ui_Id("zr.fit.c", 0, 0),
					bc[0], "留白",
					a->fit == UI_IMG_FIT_CONTAIN ? UI_BTN_PRIMARY : UI_BTN_SECONDARY, 1)) {
				a->fit = UI_IMG_FIT_CONTAIN;
				UiImage_SetFit(a->img, a->fit);
			}
			if (Ui_Button(&app->ui, Ui_Id("zr.fit.k", 0, 0),
					bc[1], "剪裁",
					a->fit == UI_IMG_FIT_COVER ? UI_BTN_PRIMARY : UI_BTN_SECONDARY, 1)) {
				a->fit = UI_IMG_FIT_COVER;
				UiImage_SetFit(a->img, a->fit);
			}
			if (Ui_Button(&app->ui, Ui_Id("zr.fit.s", 0, 0),
					bc[2], "拉伸",
					a->fit == UI_IMG_FIT_STRETCH ? UI_BTN_PRIMARY : UI_BTN_SECONDARY, 1)) {
				a->fit = UI_IMG_FIT_STRETCH;
				UiImage_SetFit(a->img, a->fit);
			}
		}
	}

	/* 中: 包内条目 */
	Gfx_FillRoundRect(app->gfx, cols[1], 12.0f, t->frame);
	snprintf(buf, sizeof(buf), "包内条目 (%d)", a->count);
	Gfx_Text(app->gfx, t->fLabel, buf, Ui_Rect(x2 + 14, top + 12, w2 - 28, 22),
		t->text, GFX_TEXT_VCENTER);
	maxRows = (int)((h - 48) / ROW_H);
	a->rowDrawn = 0;
	for (i = 0; i < a->count && i < maxRows; i++) {
		draw_row(a, t, i, x2 + 8, top + 40 + i * ROW_H, w2 - 16);
		a->rowDrawn = i + 1;
	}
	if (a->count > maxRows)
		Gfx_Text(app->gfx, t->fMini, "…",
			Ui_Rect(x2 + 14, top + 40 + maxRows * ROW_H, w2 - 28, 18),
			t->hint, GFX_TEXT_VCENTER);

	/* 右: 文本预览 */
	Gfx_FillRoundRect(app->gfx, cols[2], 12.0f, t->frame);
	Gfx_Text(app->gfx, t->fLabel, "预览", Ui_Rect(x3 + 14, top + 12, 80, 22),
		t->text, GFX_TEXT_VCENTER);
	Gfx_Text(app->gfx, t->fSmall,
		a->sel >= 0 ? a->entries[a->sel].path : "(未选择)",
		Ui_Rect(x3 + 90, top + 12, w3 - 104, 22),
		a->sel >= 0 ? t->blue : t->hint,
		GFX_TEXT_RIGHT | GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
	draw_preview(a, t, Ui_Rect(x3, top, w3, h));

	/* 底部: 操作 + 状态 */
	{
		UiRect row = barRc;
		bfx[0].w = 118.0f; bfx[1].w = 118.0f; bfx[2].w = 118.0f; bfx[3].w = 0.0f;
		for (i = 0; i < 4; i++) bfx[i].h = row.h;
		for (i = 0; i < 3; i++) bit[i] = Ui_FixedItem(&bfx[i], 0.0f);
		bit[3] = Ui_FixedItem(&bfx[3], 1.0f);
		if (Ui_FlexLayout(row, UI_ROW, 8.0f, bit, 4, barcells)) {
			if (Ui_Button(&app->ui, Ui_Id("zr.mount", 0, 0),
					barcells[0], "重新挂载", UI_BTN_PRIMARY, 1))
				mount_(a);
			if (Ui_Button(&app->ui, Ui_Id("zr.stream", 0, 0),
					barcells[1], "流式读取", UI_BTN_SECONDARY, 1))
				stream_(a);
			if (Ui_Button(&app->ui, Ui_Id("zr.none", 0, 0),
					barcells[2], "负例读取", UI_BTN_SECONDARY, 1))
				negative_(a);
			Gfx_Text(app->gfx, t->fSmall, a->status, barcells[3],
				a->statusKind == 2 ? t->red :
				(a->statusKind == 1 ? t->green : t->text2),
				GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		}
	}
}

static void on_mouse(UiApp *app, int msg, float mx, float my, void *user)
{
	App *a = (App *)user;
	int i;

	if (msg != UI_APP_MOUSE_DOWN) return;
	for (i = 0; i < a->rowDrawn; i++) {
		if (Ui_RectContains(a->rowRc[i], mx, my)) {
			preview_(a, i);
			UiApp_Invalidate(app);
			return;
		}
	}
}

static int on_animating(UiApp *app, void *user)
{
	App *a = (App *)user;
	(void)app;
	return UiImage_Busy(a->img);
}

static void on_shutdown(UiApp *app, void *user)
{
	App *a = (App *)user;
	(void)app;
	if (a->img) {
		UiImage_Destroy(a->img);
		a->img = NULL;
	}
	UiRes_Detach();
}

static int on_nchittest(UiApp *app, int x, int y, LRESULT *hit, void *user)
{
	(void)x; (void)user;
	if (y < (int)(50.0f * app->scale)) {
		*hit = HTCAPTION;
		return 1;
	}
	return 0;
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
	static App a;
	UiAppCallbacks cb;
	(void)inst; (void)prev; (void)cmd; (void)show;
	memset(&cb, 0, sizeof(cb));
	cb.init = on_init;
	cb.frame = on_frame;
	cb.mouse = on_mouse;
	cb.animating = on_animating;
	cb.shutdown = on_shutdown;
	cb.nchittest = on_nchittest;
	return UiApp_Run(L"CUI ZipRes", 1000, 680, UI_THEME_LIGHT, &cb, &a);
}

#ifdef NO_CRT_NO_DEFAULTLIB
void __security_init_cookie(void);
void __stdcall startup(void)
{
	__security_init_cookie();
	ExitProcess((UINT)WinMain(GetModuleHandleW(NULL), NULL, NULL, SW_SHOW));
}
#endif
