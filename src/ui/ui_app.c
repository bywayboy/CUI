#include <windows.h>
#include <imm.h>
#include <string.h>
#include "ui/ui_app.h"
#include "ui/ui_shadow_int.h"
#include "gfx/gfx_fx.h"
#include "log.h"

static int g_classReady;

/* 阴影接线表 (定义在 ui_shadow.c); 未 opt-in 的程序这里是 NULL, 该 obj 不会被链接 */
const UiAppShadowHooks *UiApp_GShadow;

/* 阴影边距: 内容区 = 客户区扣掉这四条 (物理像素)。未启用/最大化时全 0。 */
static void app_insets_px(UiApp *app, int *l, int *t, int *r, int *b)
{
	if (app && app->shadowOn && UiApp_GShadow && UiApp_GShadow->insets) {
		UiApp_GShadow->insets(app, l, t, r, b);
		return;
	}
	*l = *t = *r = *b = 0;
}

/* 客户区物理像素 -> 内容区 DIP (鼠标消息坐标转换) */
static void app_pt_dip(UiApp *app, POINT pt, float *x, float *y)
{
	int l, t, r, b;
	float s = app->scale > 0.0f ? app->scale : 1.0f;
	app_insets_px(app, &l, &t, &r, &b);
	*x = (float)(pt.x - l) / s;
	*y = (float)(pt.y - t) / s;
}

static void app_apply_dpi(UiApp *app)
{
	UINT dpi = 96;
	HMODULE u32 = GetModuleHandleW(L"user32.dll");
	if (u32) {
		typedef UINT(WINAPI *FnGetDpiForWindow)(HWND);
		FnGetDpiForWindow f = (FnGetDpiForWindow)GetProcAddress(u32, "GetDpiForWindow");
		if (app->hwnd && f) {
			UINT d = f(app->hwnd);
			if (d > 0) dpi = d;
		}
	}
	app->scale = (float)dpi / 96.0f;
}

static void app_place_window(UiApp *app, int widthDip, int heightDip)
{
	RECT wa;
	int l, t, r, b, wwan, whan, cw, ch, w, h, x, y;
	SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
	wwan = wa.right - wa.left;
	whan = wa.bottom - wa.top;
	cw = (int)(widthDip * app->scale + 0.5f);
	ch = (int)(heightDip * app->scale + 0.5f);
	app_insets_px(app, &l, &t, &r, &b);
	/* 低分辨率/高缩放下请求尺寸可能大于显示器工作区: 先夹内容尺寸,
	 * 再补阴影边距, 否则窗口初始位置和右下部分会直接跑到屏幕外. */
	if (cw + l + r > wwan) cw = wwan - l - r;
	if (ch + t + b > whan) ch = whan - t - b;
	if (cw < 1) cw = 1;
	if (ch < 1) ch = 1;
	w = cw + l + r;
	h = ch + t + b;
	x = wa.left + (wwan - w) / 2;
	y = wa.top + (whan - h) / 2;
	SetWindowPos(app->hwnd, NULL, x, y, w, h,
		SWP_NOZORDER | SWP_NOACTIVATE);
}

static void app_invalidate_rect(UiApp *app, UiRect rc, float pad)
{
	RECT r;
	float s;
	int l, t, rr, b;
	if (!app || !app->hwnd || rc.w <= 0.0f || rc.h <= 0.0f) return;
	s = app->scale > 0.0f ? app->scale : 1.0f;
	app_insets_px(app, &l, &t, &rr, &b);
	r.left = l + (LONG)((rc.x - pad) * s);
	r.top = t + (LONG)((rc.y - pad) * s);
	r.right = l + (LONG)((rc.x + rc.w + pad) * s + 1.0f);
	r.bottom = t + (LONG)((rc.y + rc.h + pad) * s + 1.0f);
	InvalidateRect(app->hwnd, &r, FALSE);
}

void UiApp_InvalidateRect(UiApp *app, UiRect rc, float pad)
{
	app_invalidate_rect(app, rc, pad);
}

void UiApp_Invalidate(UiApp *app)
{
	if (!app || !app->hwnd) return;
	app->fullRedraw = 1;
	InvalidateRect(app->hwnd, NULL, FALSE);
}

void UiApp_Close(UiApp *app)
{
	if (app && app->hwnd) PostMessageW(app->hwnd, WM_CLOSE, 0, 0);
}

/* 空闲后第一次动画: dt 不能带空闲期的巨大间隔 (会被夹到 100ms, 第一帧
 * 就把 CPU 过渡推到中后段)。只在空闲 -> 动画时调用。 */
static void app_kick_anim_clock(UiApp *app)
{
	double period;
	if (!app) return;
	period = app->clock.periodMs > 1.0 ? app->clock.periodMs : 16.6667;
	app->clock.lastMs = UiFrame_Now() - period;
}

/* 光标由 UI 每帧声明: WM_SETCURSOR 负责指针移动时, 这里负责 UI 状态
 * 变化 (弹层关闭/控件禁用/布局移动) 后不用等下一次移动就能换形状. */
static void app_apply_cursor(UiApp *app)
{
	HCURSOR cur;
	if (!app || !app->hwnd || !app->ui.mouseOver) return;
	cur = Ui_CursorHandle(Ui_CursorAt(&app->ui, app->ui.mouseX, app->ui.mouseY));
	if (cur && GetCursor() != cur) SetCursor(cur);
}

static void app_render(UiApp *app, const RECT *dirty)
{
	RECT rc;
	int l, t, r, b, cw, ch;
	if (!app || !app->gfx) return;
	GetClientRect(app->hwnd, &rc);
	app_insets_px(app, &l, &t, &r, &b);
	if (!app->shadowOn) l = t = r = b = 0;
	/* 主交换链只覆盖内容区: 四周边距归阴影表面 */
	cw = (int)rc.right - l - r;
	ch = (int)rc.bottom - t - b;
	if (cw < 1) cw = 1;
	if (ch < 1) ch = 1;
	Gfx_Resize(app->gfx, cw, ch, app->scale);
	app->w = (float)cw / app->scale;
	app->h = (float)ch / app->scale;
	if (app->shadowOn && UiApp_GShadow && UiApp_GShadow->layout)
		UiApp_GShadow->layout(app);
	Ui_SetViewport(&app->ui, app->w, app->h, app->scale);
	/* IME 候选/组合窗用客户区坐标, 而编辑框插入点是内容区坐标 */
	UiIme_SetOrigin(&app->ime, l, t);

	if (app->fullRedraw || !dirty) {
		Gfx_SetDirtyRect(app->gfx, NULL);
	} else {
		RECT d;
		d.left = dirty->left - l;
		d.top = dirty->top - t;
		d.right = dirty->right - l;
		d.bottom = dirty->bottom - t;
		if (d.left < 0) d.left = 0;
		if (d.top < 0) d.top = 0;
		if (d.right > cw) d.right = cw;
		if (d.bottom > ch) d.bottom = ch;
		if (d.left >= d.right || d.top >= d.bottom) {
			Gfx_SetDirtyRect(app->gfx, NULL);
		} else {
			Gfx_SetDirtyRect(app->gfx, &d);
		}
	}
	/* 输入事件里登记的视觉变化在此一次性交给 gfx:
	 * 旧快照来自上一帧副本, 之后绘制出的新帧会被抓成新快照。 */
	Ui_FxFlush(&app->ui);
	Gfx_Begin(app->gfx);
	Gfx_Clear(app->gfx, 0x00000000);

	Ui_BeginFrame(&app->ui);
	if (app->cb && app->cb->frame) app->cb->frame(app, app->user);
	Ui_EndFrame(&app->ui);
	app_apply_cursor(app);

	Gfx_End(app->gfx);
	app->fullRedraw = 0;
	if (app->cb && app->cb->after_frame) app->cb->after_frame(app, app->user);
}

static void app_enable_dpi_awareness(void)
{
	HMODULE u32 = GetModuleHandleW(L"user32.dll");
	if (u32) {
		typedef BOOL(WINAPI *FnSetCtx)(HANDLE);
		FnSetCtx f = (FnSetCtx)GetProcAddress(u32, "SetProcessDpiAwarenessContext");
		if (f && f((HANDLE)(INT_PTR)-4)) return;   /* PER_MONITOR_AWARE_V2 */
	}
	SetProcessDPIAware();
}

/* 缩放热区: 内容区四边 ±6 DIP. 有阴影时窗口边缘和内容边缘之间隔着透明
 * 边距, 热区必须跟着内容走, 否则用户按在可见边框外一截才能拖动.
 * 返回 0 表示不在热区, 继续走 DefWindowProc/应用回调. */
static int app_resize_edge(UiApp *app, HWND hwnd, LPARAM lp)
{
	RECT cr;
	POINT pt;
	int l, t, r, b, band, cw, ch;
	int left, right, top, bottom;
	if (!app || !GetClientRect(hwnd, &cr)) return 0;
	pt.x = (short)LOWORD(lp);
	pt.y = (short)HIWORD(lp);
	ScreenToClient(hwnd, &pt);
	app_insets_px(app, &l, &t, &r, &b);
	cw = (int)(cr.right - cr.left);
	ch = (int)(cr.bottom - cr.top);
	band = (int)(6.0f * app->scale + 0.5f);
	if (band < 4) band = 4;
	left = pt.x >= l - band && pt.x <= l + band;
	right = pt.x >= cw - r - band && pt.x <= cw - r + band;
	top = pt.y >= t - band && pt.y <= t + band;
	bottom = pt.y >= ch - b - band && pt.y <= ch - b + band;
	if (top && left) return HTTOPLEFT;
	if (top && right) return HTTOPRIGHT;
	if (bottom && left) return HTBOTTOMLEFT;
	if (bottom && right) return HTBOTTOMRIGHT;
	if (left) return HTLEFT;
	if (right) return HTRIGHT;
	if (top) return HTTOP;
	if (bottom) return HTBOTTOM;
	return 0;
}

/* 点落在阴影透明边距里 (内容区之外): 命中测试返回 HTTRANSPARENT 点穿 */
static int app_in_margin(UiApp *app, HWND hwnd, POINT pt)
{
	RECT cr;
	int l, t, r, b;
	if (!app || !app->shadowOn) return 0;
	if (!GetClientRect(hwnd, &cr)) return 0;
	app_insets_px(app, &l, &t, &r, &b);
	if (l == 0 && t == 0 && r == 0 && b == 0) return 0;
	return pt.x < l || pt.y < t ||
		pt.x >= cr.right - r || pt.y >= cr.bottom - b;
}

static void app_timer_tick(void *user, uint64_t id)
{
	UiApp *app = (UiApp *)user;
	(void)id;
	if (app && app->cb && app->cb->timer)
		app->cb->timer(app, app->user);
}

static LRESULT CALLBACK AppWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
	UiApp *app = (UiApp *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
	if (app && app->cb && app->cb->input) {
		LRESULT result = 0;
		if (app->cb->input(app, msg, wp, lp, &result, app->user))
			return result;
	}
	switch (msg) {
	case WM_NCCREATE:
		app = (UiApp *)((CREATESTRUCTW *)lp)->lpCreateParams;
		if (app) {
			app->hwnd = hwnd;
			SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)app);
		}
		/* 让默认处理保存 CREATESTRUCT 的窗口标题; 直接 return TRUE 会丢标题. */
		DefWindowProcW(hwnd, msg, wp, lp);
		return TRUE;

	case WM_CREATE:
		if (!app) return -1;
		app->hwnd = hwnd;
		if (!Gfx_Init(&app->gfx, hwnd) || !app->gfx) return -1;
		UiTheme_Init(&app->theme, app->gfx);
		UiTheme_SetTheme(&app->theme, app->themeId);
		Ui_ContextInit(&app->ui, hwnd, app->gfx, &app->theme);
		UiIme_Init(&app->ime, hwnd);
		UiFrame_Init(&app->clock, hwnd);
		app_apply_dpi(app);
		UiTimer_Every(app->timer, 530, app_timer_tick, app);
		if (app->cb && app->cb->init) app->cb->init(app, app->user);
		/* 阴影在首次 Gfx_Resize 之后才能判定 (DComp 路径此时才确定),
		 * 由 UiApp_Run 的初始布局统一启用, 不在这里做. */
		return 0;

	case WM_PAINT: {
		PAINTSTRUCT ps;
		BeginPaint(hwnd, &ps);
		EndPaint(hwnd, &ps);
		app_render(app, &ps.rcPaint);
		return 0;
	}
	case WM_ERASEBKGND:
		return 1;

	case WM_NCHITTEST: {
		LRESULT hit;
		POINT pt;
		LRESULT custom;
		int edge = app_resize_edge(app, hwnd, lp);
		if (edge) return edge;
		pt.x = (short)LOWORD(lp);
		pt.y = (short)HIWORD(lp);
		ScreenToClient(hwnd, &pt);
		if (app_in_margin(app, hwnd, pt)) return HTTRANSPARENT;
		hit = DefWindowProcW(hwnd, msg, wp, lp);
		custom = hit;
		{
			int l, t, r, b;
			app_insets_px(app, &l, &t, &r, &b);
			pt.x -= l;
			pt.y -= t;
		}
		if (app && app->cb && app->cb->nchittest &&
			app->cb->nchittest(app, pt.x, pt.y, &custom, app->user))
			return custom;
		return hit;
	}

	case WM_NCCALCSIZE:
		/* 无客户区边框: 客户区铺满整个窗口, 圆角/阴影由我们自己的绘制负责. */
		if (wp) return 0;
		break;

	case WM_GETMINMAXINFO:
		if (app) {
			MINMAXINFO *mm = (MINMAXINFO *)lp;
			float s = app->scale > 0.0f ? app->scale : 1.0f;
			float mw = app->minW > 0.0f ? app->minW : 320.0f;
			float mh = app->minH > 0.0f ? app->minH : 240.0f;
			int l, t, r, b;
			MONITORINFO mi;
			app_insets_px(app, &l, &t, &r, &b);
			mm->ptMinTrackSize.x = (LONG)(mw * s + 0.5f) + l + r;
			mm->ptMinTrackSize.y = (LONG)(mh * s + 0.5f) + t + b;
			/* NCCALCSIZE 返回 0 后最大化会铺满整个监视器 (连任务栏一起
			 * 盖住); 显式按工作区给最大尺寸与位置. */
			mi.cbSize = sizeof(mi);
			if (GetMonitorInfoW(MonitorFromWindow(hwnd,
				MONITOR_DEFAULTTONEAREST), &mi)) {
				mm->ptMaxPosition.x = mi.rcWork.left - mi.rcMonitor.left;
				mm->ptMaxPosition.y = mi.rcWork.top - mi.rcMonitor.top;
				mm->ptMaxSize.x = mi.rcWork.right - mi.rcWork.left;
				mm->ptMaxSize.y = mi.rcWork.bottom - mi.rcWork.top;
			}
		}
		return 0;

	case WM_MOUSEWHEEL: {
		POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
		float d = (float)GET_WHEEL_DELTA_WPARAM(wp) / (float)WHEEL_DELTA;
		float x, y;
		if (!app) return 0;
		ScreenToClient(hwnd, &pt);
		app_pt_dip(app, pt, &x, &y);
		{
			int was = Ui_AnimBusy(&app->ui);
			Ui_OnMouseWheel(&app->ui, x, y, d);
			if (!was) app_kick_anim_clock(app);
		}
		if (app->cb && app->cb->wheel)
			app->cb->wheel(app, x, y, d, app->user);
		return 0;
	}

	case WM_SETCURSOR:
		if (LOWORD(lp) == HTCLIENT && app && app->ui.scale > 0.0f) {
			HCURSOR cur;
			POINT pt;
			float x, y;
			GetCursorPos(&pt);
			ScreenToClient(hwnd, &pt);
			app_pt_dip(app, pt, &x, &y);
			cur = Ui_CursorHandle(Ui_CursorAt(&app->ui, x, y));
			/* 只在需要时改光标: WM_SETCURSOR 每次移动都会来 */
			if (cur && GetCursor() != cur) SetCursor(cur);
			return TRUE;
		}
		break;

	/* 文件拖放: 应用没接 dropfiles 时窗口根本不注册接受拖放, 这里只是兜底 */
	case WM_DROPFILES: {
		HDROP drop = (HDROP)wp;
		UINT i, n = DragQueryFileW(drop, 0xFFFFFFFFu, NULL, 0);
		int done = 0;

		if (app && app->cb && app->cb->dropfiles) {
			for (i = 0; i < n && !done; i++) {
				wchar_t path[1024];
				if (DragQueryFileW(drop, i, path,
					(int)(sizeof(path) / sizeof(path[0]))) == 0)
					continue;
				done = app->cb->dropfiles(app, path, app->user);
			}
		}
		DragFinish(drop);
		return 0;
	}

	case WM_MOUSEMOVE: {
		POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
		float x, y;
		if (!app) return 0;
		if (!app->tracking) {
			TRACKMOUSEEVENT tme;
			tme.cbSize = sizeof(tme);
			tme.dwFlags = TME_LEAVE;
			tme.hwndTrack = hwnd;
			tme.dwHoverTime = 0;
			if (TrackMouseEvent(&tme)) app->tracking = 1;
		}
		app_pt_dip(app, pt, &x, &y);
		if (app->cb && app->cb->mouse)
			app->cb->mouse(app, UI_APP_MOUSE_MOVE, x, y, app->user);
		{
			int was = Ui_AnimBusy(&app->ui);
			Ui_OnMouseMove(&app->ui, x, y);
			if (!was) app_kick_anim_clock(app);
		}
		/* 悬停回调已同步更新控件光标: 立即应用, 不等重绘 */
		app_apply_cursor(app);
		/* 按住鼠标拖动时同步出帧: WM_PAINT 优先级低于持续到来的
		 * WM_MOUSEMOVE, 高回报率鼠标下窗口更新区可能一直得不到绘制
		 * (选区能慢半秒). 限制到 ~8ms 一次, 既跟手又不过度占用 GPU. */
		if (app->ui.mouseDown) {
			static ULONGLONG lastForced;
			ULONGLONG now = GetTickCount64();
			if (now - lastForced >= 8) {
				lastForced = now;
				UpdateWindow(hwnd);
			}
		}
		return 0;
	}
	case WM_MOUSELEAVE:
		if (app) {
			app->tracking = 0;
			Ui_OnMouseLeave(&app->ui);
			if (app->cb && app->cb->mouse)
				app->cb->mouse(app, UI_APP_MOUSE_LEAVE, 0.0f, 0.0f, app->user);
		}
		return 0;

	case WM_LBUTTONDOWN: {
		POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
		float x, y;
		if (!app) return 0;
		SetCapture(hwnd);
		SetFocus(hwnd);
		Gfx_SetLowLatency(app->gfx, 1);
		app_pt_dip(app, pt, &x, &y);
		{
			int was = Ui_AnimBusy(&app->ui);
			Ui_OnMouseDown(&app->ui, x, y);
			if (!was) app_kick_anim_clock(app);
		}
		if (app->cb && app->cb->mouse)
			app->cb->mouse(app, UI_APP_MOUSE_DOWN, x, y, app->user);
		return 0;
	}
	case WM_LBUTTONUP: {
		POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
		float x, y;
		if (!app) return 0;
		app_pt_dip(app, pt, &x, &y);
		if (app->cb && app->cb->mouse)
			app->cb->mouse(app, UI_APP_MOUSE_UP, x, y, app->user);
		{
			int was = Ui_AnimBusy(&app->ui);
			Ui_OnMouseUp(&app->ui, x, y);
			if (!was) app_kick_anim_clock(app);
		}
		ReleaseCapture();
		Gfx_SetLowLatency(app->gfx, 0);
		return 0;
	}
	case WM_RBUTTONDOWN: {
		POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
		float x, y;
		if (!app) return 0;
		SetFocus(hwnd);
		app_pt_dip(app, pt, &x, &y);
		if (app->cb && app->cb->mouse)
			app->cb->mouse(app, UI_APP_MOUSE_RDOWN, x, y, app->user);
		return 0;
	}
	case WM_RBUTTONUP: {
		POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
		float x, y;
		if (!app) return 0;
		app_pt_dip(app, pt, &x, &y);
		if (app->cb && app->cb->mouse)
			app->cb->mouse(app, UI_APP_MOUSE_RUP, x, y, app->user);
		return 0;
	}

	case WM_CAPTURECHANGED:
		if (app) {
			Ui_OnCaptureChanged(&app->ui);
			Gfx_SetLowLatency(app->gfx, 0);
		}
		return 0;

	case WM_KEYDOWN:
		if (app) {
			int was = Ui_AnimBusy(&app->ui);
			if (app->cb && app->cb->key)
				app->cb->key(app, (UINT)wp, app->user);
			if (!was) app_kick_anim_clock(app);
		}
		return 0;
	case WM_SYSKEYDOWN:
		/* Alt 组合键也走 key 回调: 不路由的话 Alt+M 之类的 Meta 键全被
		 * 系统吞掉 (ncurses 程序的 M- 快捷键就废了). 回调不认才交回
		 * DefWindowProc, Alt+F4/Alt+Space 照常. */
		if (app) {
			int was = Ui_AnimBusy(&app->ui);
			int handled = 0;
			if (app->cb && app->cb->key)
				handled = app->cb->key(app, (UINT)wp, app->user);
			if (!was) app_kick_anim_clock(app);
			app->sysKeyHandled = handled;
			if (handled) return 0;
		}
		break;
	case WM_SYSCHAR:
		/* 已消费的 Alt 组合键会再派一个 WM_SYSCHAR, 放给系统就当菜单
		 * 助记符处理: 提示音 + 丢焦点 */
		if (app && app->sysKeyHandled) {
			app->sysKeyHandled = 0;
			return 0;
		}
		break;
	case WM_SYSKEYUP:
		if (app) app->sysKeyHandled = 0;
		break;
	case WM_CHAR:
		if (app) {
			int was = Ui_AnimBusy(&app->ui);
			if (app->cb && app->cb->chr)
				app->cb->chr(app, (wchar_t)wp, app->user);
			if (!was) app_kick_anim_clock(app);
		}
		return 0;

	case WM_ACTIVATE:
		if (app && UiApp_GShadow && UiApp_GShadow->active)
			UiApp_GShadow->active(app, LOWORD(wp) != WA_INACTIVE);
		break;
	case WM_SETFOCUS:
		if (app) UiIme_Apply(&app->ime);
		return 0;
	case WM_KILLFOCUS:
		if (app) UiIme_Cancel(&app->ime);
		return 0;
	case WM_IME_SETCONTEXT:
		if (app) UiIme_Pos(&app->ime, app->scale);
		return DefWindowProcW(hwnd, msg, wp,
			(LPARAM)((DWORD)lp & ~(DWORD)ISC_SHOWUICOMPOSITIONWINDOW));
	case WM_IME_STARTCOMPOSITION:
		if (app) {
			UiIme_Start(&app->ime);
			UiIme_Pos(&app->ime, app->scale);
			if (app->cb && app->cb->ime) app->cb->ime(app, app->user);
		}
		return 0;
	case WM_IME_COMPOSITION:
		if (app) {
			UiIme_Comp(&app->ime, lp);
			UiIme_Pos(&app->ime, app->scale);
			if (app->cb && app->cb->ime) app->cb->ime(app, app->user);
		}
		return 0;
	case WM_IME_ENDCOMPOSITION:
		if (app) {
			UiIme_End(&app->ime);
			if (app->cb && app->cb->ime) app->cb->ime(app, app->user);
		}
		return 0;
	case WM_IME_CHAR:
		if (app) {
			UiIme_Char(&app->ime, (wchar_t)wp);
			if (app->cb && app->cb->ime) app->cb->ime(app, app->user);
		}
		return 0;

	case WM_TIMER:
		return 0;

	case WM_SIZE:
		if (app) {
			app->minimized = (wp == SIZE_MINIMIZED) ? 1 : 0;
			if (!app->minimized) {
				UiFrame_ResetTick(&app->clock);
				InvalidateRect(hwnd, NULL, FALSE);
			}
		}
		return 0;

	case WM_DPICHANGED: {
		const RECT *sugg = (const RECT *)lp;
		if (app) {
			RECT rc = *sugg;
			MONITORINFO mi;
			app_apply_dpi(app);
			/* 小屏 + 大 DPI 时建议尺寸/位置也可能越界, 按新监视器
			 * 工作区夹一次, 保证整个窗口仍可见. */
			mi.cbSize = sizeof(mi);
			if (GetMonitorInfoW(MonitorFromWindow(hwnd,
			    MONITOR_DEFAULTTONEAREST), &mi)) {
				int ww = mi.rcWork.right - mi.rcWork.left;
				int wh = mi.rcWork.bottom - mi.rcWork.top;
				if (rc.right - rc.left > ww) rc.right = rc.left + ww;
				if (rc.bottom - rc.top > wh) rc.bottom = rc.top + wh;
				if (rc.left < mi.rcWork.left) rc.left = mi.rcWork.left;
				if (rc.top < mi.rcWork.top) rc.top = mi.rcWork.top;
				if (rc.right > mi.rcWork.right)
					rc.right = mi.rcWork.right;
				if (rc.bottom > mi.rcWork.bottom)
					rc.bottom = mi.rcWork.bottom;
			}
			SetWindowPos(hwnd, NULL, rc.left, rc.top,
				rc.right - rc.left, rc.bottom - rc.top,
				SWP_NOZORDER | SWP_NOACTIVATE);
			InvalidateRect(hwnd, NULL, FALSE);
		}
		return 0;
	}

	case WM_CLOSE:
		DestroyWindow(hwnd);
		return 0;
	case WM_DESTROY:
		if (app) {
			if (app->cb && app->cb->shutdown) app->cb->shutdown(app, app->user);
			UiFrame_Shutdown(&app->clock);
			Ui_ContextShutdown(&app->ui);
			UiTheme_Shutdown(&app->theme, app->gfx);
			if (app->gfx) {
				Gfx_Shutdown(app->gfx);
				app->gfx = NULL;
			}
		}
		PostQuitMessage(0);
		return 0;
	case WM_NCDESTROY:
		SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
		return DefWindowProcW(hwnd, msg, wp, lp);
	}
	return DefWindowProcW(hwnd, msg, wp, lp);
}

int UiApp_Run(const wchar_t *title, int widthDip, int heightDip,
	UiThemeId theme, const UiAppCallbacks *cb, void *user)
{
	UiApp *app;
	MSG msg;
	HWND hwnd;
	int quit = 0;
	HINSTANCE inst = GetModuleHandleW(NULL);

	/* UiApp 含 UiContext (控件表/动画池), 放栈上会触发 0CRT 的 __chkstk */
	app = (UiApp *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(UiApp));
	if (!app) return 1;
	app->cb = cb;
	app->user = user;
	app->themeId = theme;
	app->scale = 1.0f;
	app->minW = 320.0f;
	app->minH = 240.0f;

	app_enable_dpi_awareness();
	CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
	Log_Init();

	if (!g_classReady) {
		WNDCLASSEXW wc;
		ZeroMemory(&wc, sizeof(wc));
		wc.cbSize = sizeof(wc);
		wc.lpfnWndProc = AppWndProc;
		wc.hInstance = inst;
		wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
		wc.lpszClassName = L"CuiAppWnd";
		/* 窗口类图标: 应用把图标放在 exe 的资源 ID 1 上即可, 任务栏/
		 * Alt-Tab 拿的就是这一个 (运行时 WM_SETICON 也能改, 但没有
		 * 类图标时窗口首次显示会先用系统默认图标). */
		{
			/* 变量别叫 small/big: rpcndr.h 把 small 定义成 char 宏 */
			HICON icoBig = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1),
				IMAGE_ICON, GetSystemMetrics(SM_CXICON),
				GetSystemMetrics(SM_CYICON), LR_SHARED);
			HICON icoSmall = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1),
				IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
				GetSystemMetrics(SM_CYSMICON), LR_SHARED);
			wc.hIcon = icoBig ? icoBig : LoadIconW(NULL, IDI_APPLICATION);
			wc.hIconSm = icoSmall ? icoSmall : wc.hIcon;
		}
		if (!RegisterClassExW(&wc)) {
			Log_Write("[app] RegisterClass failed");
			Log_Close();
			CoUninitialize();
			HeapFree(GetProcessHeap(), 0, app);
			return 1;
		}
		g_classReady = 1;
	}

	app->timer = UiTimer_Create();
	if (!app->timer) {
		Log_Write("[app] UiTimer_Create failed");
		Log_Close();
		CoUninitialize();
		HeapFree(GetProcessHeap(), 0, app);
		return 1;
	}

	/* 保留 DWM 状态切换动画所需的样式: 缺 WS_MINIMIZEBOX/WS_SYSMENU 时
	 * Explorer 点任务栏不下发 SC_MINIMIZE (实测只收到 WM_ACTIVATE);
	 * 缺 WS_CAPTION 时 DWM 不播放最小化/还原过渡 (实测瞬间消失/出现).
	 * WM_NCCALCSIZE 返回 0 把非客户区压没, 标题栏/边框仍全自绘. */
	hwnd = CreateWindowExW(WS_EX_APPWINDOW | WS_EX_NOREDIRECTIONBITMAP,
		L"CuiAppWnd", title ? title : L"CUI",
		WS_POPUP | WS_THICKFRAME | WS_CAPTION |
			WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU,
		0, 0, 0, 0, NULL, NULL, inst, app);
	app->hwnd = hwnd;
	if (!hwnd) {
		Log_Write("[app] CreateWindow failed");
		UiTimer_Destroy(app->timer);
		Log_Close();
		CoUninitialize();
		HeapFree(GetProcessHeap(), 0, app);
		return 1;
	}
	/* 类图标已用于创建, 再显式挂到窗口上: 任务栏/Alt-Tab 部分路径优先
	 * 读 WM_GETICON, 只设类图标时个别环境会退回默认图标. */
	{
		HICON bi = (HICON)GetClassLongPtrW(hwnd, GCLP_HICON);
		HICON si = (HICON)GetClassLongPtrW(hwnd, GCLP_HICONSM);
		if (bi) SendMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM)bi);
		if (si) SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)si);
	}

	app_apply_dpi(app);
	app_place_window(app, widthDip, heightDip);
	/* 阴影边距要参与初始定位: Gfx_Resize 第一调用才会确定 DComp/ULW 路径,
	 * 先按客户区尺寸探一次, 启用成功后再把窗口按内容尺寸 + 边距放一次
	 * (窗口还没 Show, 两次定位不可见). */
	if (!app->shadowOn && UiApp_GShadow && UiApp_GShadow->begin) {
		RECT r0;
		GetClientRect(app->hwnd, &r0);
		Gfx_Resize(app->gfx, (int)(r0.right > 0 ? r0.right : 1),
			(int)(r0.bottom > 0 ? r0.bottom : 1), app->scale);
		app->shadowOn = UiApp_GShadow->begin(app);
		if (app->shadowOn) app_place_window(app, widthDip, heightDip);
	}
	/* 只有接了 dropfiles 的应用才注册接受拖放: 否则拖到窗口上连提示光标都没有 */
	DragAcceptFiles(app->hwnd,
		(app->cb && app->cb->dropfiles) ? TRUE : FALSE);
	ShowWindow(app->hwnd, SW_SHOW);
	UpdateWindow(app->hwnd);
	UiFrame_ResetTick(&app->clock);

	while (!quit) {
		int anim = !app->minimized &&
			(Ui_AnimBusy(&app->ui) ||
				(app->cb && app->cb->animating && app->cb->animating(app, app->user)));
		int fx = !app->minimized && app->gfx && Gfx_FxBusy(app->gfx);
		if (anim) {
			double t0 = UiFrame_Now();
			double dt = UiFrame_Tick(&app->clock);
			Ui_AnimAdvance(&app->ui, (float)dt);
			if (app->cb && app->cb->tick) app->cb->tick(app, dt, app->user);
			{
				UiRect d;
				int kind = Ui_AnimTakeDirty(&app->ui, &d);
				if (kind == 2) InvalidateRect(app->hwnd, NULL, FALSE);
				else if (kind == 1) app_invalidate_rect(app, d, 0.0f);
			}
			if (app->hwnd) {
				UpdateWindow(app->hwnd);
				UiFrame_Delay(&app->clock,
					app->clock.periodMs - (UiFrame_Now() - t0));
			}
		} else if (fx) {
			/* 合成器过渡进行中: UI 线程不做动画计算也不重绘,
			 * 只按最早结束时间休眠并在结束时回收覆盖层。 */
			int ms = Gfx_FxIdleMs(app->gfx);
			HANDLE th = UiTimer_WaitHandle(app->timer);
			if (ms < 1) ms = 1;
			if (ms > 200) ms = 200;
			MsgWaitForMultipleObjectsEx(th ? 1 : 0, th ? &th : NULL,
				(DWORD)ms, QS_ALLINPUT,
				MWMO_INPUTAVAILABLE | MWMO_ALERTABLE);
			Gfx_FxTick(app->gfx);
		} else {
			HANDLE th = UiTimer_WaitHandle(app->timer);
			/* MWMO_ALERTABLE: 网络层的 APC 归位依赖 alertable 等待 */
			MsgWaitForMultipleObjectsEx(th ? 1 : 0, th ? &th : NULL,
				INFINITE, QS_ALLINPUT,
				MWMO_INPUTAVAILABLE | MWMO_ALERTABLE);
		}

		UiTimer_Dispatch(app->timer);

		while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
			if (msg.message == WM_QUIT) { quit = 1; break; }
			TranslateMessage(&msg);
			DispatchMessageW(&msg);
		}
	}

	UiTimer_Destroy(app->timer);
	app->timer = NULL;
	Log_Close();
	CoUninitialize();
	HeapFree(GetProcessHeap(), 0, app);
	return 0;
}
