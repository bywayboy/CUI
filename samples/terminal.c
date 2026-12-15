/*
 * terminal.c - 终端组件样例: ConPTY + cmd.exe
 *
 * 窗口没有系统标题栏: UiApp 在 WM_NCCALCSIZE 里把非客户区压成 0, 标题、
 * 关闭按钮、圆角背景都得自绘, 与 net/markdown 等样例保持一致。
 *
 * 状态行左侧给 ConPTY 状态与子进程退出码, 右侧给网格尺寸, 便于排查
 * 环境问题。文案用 ASCII, 避免 wsprintfA(ANSI/GBK) 与 Gfx_Text(UTF-8)
 * 的编码错配。
 */
#include <windows.h>
#include "ui/ui_app.h"
#include "ui/ui_widgets.h"
#include "ui/term/ui_term.h"
#include "ui/term/term_ptty.h"

#define TERM_DATA_MSG (WM_APP + 0x20)
#define TERM_EXIT_MSG (WM_APP + 0x21)

/* 自绘窗口框体。标题栏高度、内边距、状态行高度这三个数同时决定终端矩形、
 * 拖动区与按钮位置: 绘制和 WM_NCHITTEST 必须共用同一个来源, 否则两边各自
 * 累加坐标, 迟早出现「点按钮却在拖窗口」。 */
#define CHROME_PAD   16.0f
#define CHROME_TOP   10.0f
#define CHROME_H     30.0f
#define CHROME_GAP   10.0f
#define STATUS_H     24.0f
#define BTN_CLOSE    30.0f   /* 圆形关闭键直径 */
#define CHROME_RADIUS 14.0f

typedef struct TermDemo {
	UiApp *app;
	UiTerm term;
	UiTermPty pty;
	int ptyOk;
	int ptyTried;
	int cols, rows;
	char title[128];
	char status[192];
} TermDemo;

static TermDemo g_demo;

/* ── 框体几何 ─────────────────────────────────────────────────────── */

static UiRect chrome_panel(UiApp *app)
{
	float y = CHROME_TOP + CHROME_H + CHROME_GAP;
	return Ui_Rect(CHROME_PAD, y, app->w - 2.0f * CHROME_PAD,
		app->h - y - CHROME_PAD - STATUS_H);
}

static UiRect chrome_close(UiApp *app)
{
	float y = CHROME_TOP + (CHROME_H - BTN_CLOSE) * 0.5f;
	return Ui_Rect(app->w - CHROME_PAD - BTN_CLOSE, y, BTN_CLOSE, BTN_CLOSE);
}

/* ── 回调 ─────────────────────────────────────────────────────────── */

static void on_data(const unsigned char *bytes, int len, void *user)
{
	TermDemo *d = (TermDemo *)user;
	UiTerm_Feed(&d->term, bytes, len);
}

static void on_exit(int code, void *user)
{
	TermDemo *d = (TermDemo *)user;
	wsprintfA(d->status, "process exited, code %d", code);
	UiApp_Invalidate(d->app);
}

static void on_input(const char *bytes, int len, void *user)
{
	TermDemo *d = (TermDemo *)user;
	if (d->ptyOk) UiTermPty_Write(&d->pty, bytes, len);
}

/* OSC 0/2 设标题: 子进程改标题时标题栏跟着变, 顺手把 UTF-16 转成 Gfx_Text
 * 要的 UTF-8。回调发生在 Feed 内部, 也就是 GUI 线程。 */
static void on_title(const wchar_t *title, void *user)
{
	TermDemo *d = (TermDemo *)user;
	if (!title || !title[0]) return;
	if (WideCharToMultiByte(CP_UTF8, 0, title, -1, d->title,
			(int)sizeof(d->title), NULL, NULL) <= 0)
		return;
	if (d->app) UiApp_Invalidate(d->app);
}

static int term_length(const char *s)
{
	int n = 0;
	while (s[n]) n++;
	return n;
}

static void on_init(UiApp *app, void *user)
{
	TermDemo *d = (TermDemo *)user;
	d->app = app;
	app->minW = 640.0f;
	app->minH = 420.0f;
	lstrcpyA(d->title, "CUI Terminal");
	d->cols = UI_TERM_DEFAULT_COLS;
	d->rows = UI_TERM_DEFAULT_ROWS;
	UiTerm_Init(&d->term, Ui_Id("term.main", 0, 0), d->cols, d->rows, 2000);
	UiTerm_AttachIme(&d->term, &app->ime);
	UiTerm_SetInputHandler(&d->term, on_input, d);
	UiTerm_SetTitleHandler(&d->term, on_title, d);
	lstrcpyA(d->status, "starting cmd.exe ...");
	Ui_SetFocusId(&app->ui, d->term.id);
	/* pty 不在这里起: 此时字号还没量出来, 列行数只能按默认 80x24 估,
	 * 首帧量出真字号后又得 resize, 子进程会先渲染一屏再重排. 改到
	 * on_frame 里等 cellW/lineH 就绪后再起, 一次成型. */
}

static void on_frame(UiApp *app, void *user)
{
	TermDemo *d = (TermDemo *)user;
	UiTheme *t = &app->theme;
	UiId cid = Ui_Id("term.close", 0, 0);
	UiRect rc, bar;
	char grid[32];
	int cols, rows;

	/* 圆角只在非最大化时给: 最大化铺满工作区, 圆角会把页底色漏到四角 */
	Gfx_FillRoundRectGradV(app->gfx, Ui_Rect(0, 0, app->w, app->h),
		IsZoomed(app->hwnd) ? 0.0f : CHROME_RADIUS, t->page, t->page2);

	/* 标题栏: 除关闭按钮外整条都是拖动区 (见 on_nchittest) */
	Gfx_Text(app->gfx, t->fHead, d->title,
		Ui_Rect(CHROME_PAD, CHROME_TOP,
			app->w - 2.0f * CHROME_PAD - BTN_CLOSE - 12.0f, CHROME_H),
		t->text, GFX_TEXT_VCENTER);

	/* 关闭: 自绘 ✕, hover 渐入标准关闭红 */
	{
		UiRect close = chrome_close(app);
		UiWidgetState cs = Ui_State(&app->ui, cid, close, 1);
		float mx = close.x + close.w * 0.5f;
		float my = close.y + close.h * 0.5f;
		float r = close.w * 0.5f;
		float k = 5.0f;
		UiColor xc = Ui_ColorMix(t->text3, 0xFFFFFFFF, cs.hover);

		if (cs.hover > 0.01f)
			Gfx_FillEllipse(app->gfx, mx, my, r, r,
				Ui_ColorAlpha(0xFFE81123, (int)(cs.hover * 232.0f)));
		Gfx_Line(app->gfx, mx - k, my - k, mx + k, my + k, xc, 1.5f);
		Gfx_Line(app->gfx, mx - k, my + k, mx + k, my - k, xc, 1.5f);
		if (cs.hovered) Ui_SetCursor(&app->ui, cid, UI_CURSOR_HAND);
		if (app->ui.clicked == cid) UiApp_Close(app);
	}

	rc = chrome_panel(app);
	{
		/* 列/行按控件的文本区 (外框扣掉内缩) 算, 否则整行压住边框 */
		float cw = d->term.cellW > 1.0f ? d->term.cellW : 8.0f;
		float lh = d->term.lineH > 1.0f ? d->term.lineH : 16.0f;
		cols = (int)((rc.w - 2.0f * UI_TERM_PAD_X) / cw);
		rows = (int)((rc.h - 2.0f * UI_TERM_PAD_Y) / lh);
	}
	if (cols < 20) cols = 20;
	if (rows < 4) rows = 4;
	if (cols != d->cols || rows != d->rows) {
		d->cols = cols;
		d->rows = rows;
		UiTerm_Resize(&d->term, cols, rows);
		if (d->ptyOk) UiTermPty_Resize(&d->pty, cols, rows);
	}
	/* 字号就绪后第一次起 pty: 此时 cols/rows 才是按真字号算出来的,
	 * 子进程一次成型, 不会先按 80x24 渲染一屏再重排. */
	if (!d->ptyTried && d->term.cellW > 1.0f && d->term.lineH > 1.0f) {
		static const char banner[] =
			"\x1B[1;36mCUI Terminal\x1B[0m - ConPTY demo\r\n"
			"\x1B[90marrows/pgup: history; wheel: scroll; "
			"Ctrl+C/V: copy/paste\x1B[0m\r\n";
		d->ptyTried = 1;
		/* 顺带给子进程一个像样的控制台标题: 否则 cmd 默认把
		 * "C:\WINDOWS\SYSTEM32\cmd.exe" 当 OSC 标题发上来, 标题栏就成了
		 * 一条全大写路径. */
		d->ptyOk = UiTermPty_Start(&d->pty,
			L"cmd.exe /Q /K title CUI Terminal", NULL,
			d->cols, d->rows, app->hwnd, TERM_DATA_MSG, TERM_EXIT_MSG,
			on_data, on_exit, d);
		if (d->ptyOk) {
			lstrcpyA(d->status, "cmd.exe via ConPTY");
		} else {
			/* 没有子进程时屏幕归自己, 写点提示才有东西看. */
			lstrcpyA(d->status,
				"ConPTY unavailable (needs Windows 10 1809+)");
			UiTerm_Feed(&d->term, (const unsigned char *)banner,
				(int)term_length(banner));
		}
	}
	UiTerm_Ui(&d->term, &app->ui, rc, 1);

	/* 状态行: 左 = ConPTY 状态, 右 = 网格尺寸 */
	bar = Ui_Rect(CHROME_PAD, rc.y + rc.h + 3.0f,
		app->w - 2.0f * CHROME_PAD, STATUS_H - 6.0f);
	Gfx_Text(app->gfx, t->fSmall, d->status, bar, t->hint, GFX_TEXT_VCENTER);
	wsprintfA(grid, "%dx%d", d->cols, d->rows);
	Gfx_Text(app->gfx, t->fSmall, grid, bar, t->hint,
		GFX_TEXT_RIGHT | GFX_TEXT_VCENTER);
}

/* 标题栏当拖动条, 双击走系统最大化/还原; 落在关闭按钮上返回 0, 交回
 * 客户区让控件自己处理点击。 */
static int on_nchittest(UiApp *app, int px, int py, LRESULT *hit, void *user)
{
	float x, y;
	(void)user;
	if (!app || app->scale <= 0.0f) return 0;
	x = (float)px / app->scale;
	y = (float)py / app->scale;
	if (y < 0.0f || y > CHROME_TOP + CHROME_H + CHROME_GAP * 0.5f) return 0;
	if (Ui_RectContains(chrome_close(app), x, y)) return 0;
	/* 指针进了非客户区, 控件 hover 不会再收到移动消息, 手动清掉 */
	Ui_OnMouseLeave(&app->ui);
	*hit = HTCAPTION;
	return 1;
}

static int on_input_msg(UiApp *app, UINT msg, WPARAM wp, LPARAM lp,
	LRESULT *result, void *user)
{
	TermDemo *d = (TermDemo *)user;
	(void)app;
	if (UiTermPty_OnMessage(&d->pty, msg, wp, lp)) {
		*result = 0;
		return 1;
	}
	return 0;
}

static int on_key(UiApp *app, UINT vk, void *user)
{
	TermDemo *d = (TermDemo *)user;
	return UiTerm_Key(&d->term, &app->ui, vk);
}

static int on_chr(UiApp *app, wchar_t ch, void *user)
{
	TermDemo *d = (TermDemo *)user;
	return UiTerm_Char(&d->term, &app->ui, ch);
}

static void on_ime(UiApp *app, void *user)
{
	TermDemo *d = (TermDemo *)user;
	UiTerm_OnIme(&d->term, &app->ui);
}

static void on_timer(UiApp *app, void *user)
{
	TermDemo *d = (TermDemo *)user;
	UiTerm_Blink(&d->term, &app->ui);
}

static void on_tick(UiApp *app, double dtMs, void *user)
{
	TermDemo *d = (TermDemo *)user;
	UiTerm_Tick(&d->term, &app->ui, (float)dtMs);
}

static int on_animating(UiApp *app, void *user)
{
	TermDemo *d = (TermDemo *)user;
	(void)app;
	return UiTerm_Busy(&d->term);
}

static void on_shutdown(UiApp *app, void *user)
{
	TermDemo *d = (TermDemo *)user;
	(void)app;
	if (d->ptyOk) UiTermPty_Shutdown(&d->pty);
	UiTerm_Shutdown(&d->term);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
	UiAppCallbacks cb;
	(void)inst; (void)prev; (void)cmd; (void)show;
	ZeroMemory(&cb, sizeof(cb));
	cb.input = on_input_msg;
	cb.init = on_init;
	cb.frame = on_frame;
	cb.tick = on_tick;
	cb.animating = on_animating;
	cb.key = on_key;
	cb.chr = on_chr;
	cb.ime = on_ime;
	cb.timer = on_timer;
	cb.nchittest = on_nchittest;
	cb.shutdown = on_shutdown;
	{
		UiAppShadow sh = UiApp_ShadowDefault();   /* 圆角 14 与 CHROME_RADIUS 一致 */
		UiApp_EnableWindowShadow(&sh);
	}
	return UiApp_Run(L"CUI Terminal", 960, 640, UI_THEME_DARK, &cb, &g_demo);
}

#ifdef NO_CRT_NO_DEFAULTLIB
void __security_init_cookie(void);
void __stdcall startup(void)
{
	__security_init_cookie();
	ExitProcess(WinMain(GetModuleHandleW(NULL), NULL, GetCommandLineA(), SW_SHOWDEFAULT));
}
#endif
