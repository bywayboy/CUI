/*
 * sniffer.c - CUI 抓包监听: Raw Socket 端口过滤 + 实时负载查看
 *
 * 演示 UiMon 能力:
 *   - 按 IPv4/TCP 端口过滤抓包, 回调经 APC 归位 GUI 线程;
 *   - 实时列出源/目的地址、方向、长度与时间;
 *   - 选中任一数据包查看 TCP 负载的 HEX + ASCII 转储。
 *
 * 仅监听非回环物理网卡的 IPv4/TCP, 需要管理员权限 (SIO_RCVALL)。
 * 默认端口 80: 点击「测试流量」会向 http://example.com/ 发一次 GET,
 * 流量经过网卡即可被抓到; 也可在浏览器打开任意 http 页面观察。
 */
#include <windows.h>
#include "ui/ui_app.h"
#include "ui/ui_input.h"
#include "ui/ui_layout.h"
#include "ui/ui_widgets.h"
#include "edit.h"
#include "net/ui_net.h"
#include "net/ui_mon.h"

#define PKT_KEEP     256
#define PKT_DATA_CAP 512

enum {
	ST_IDLE = 0,
	ST_OPENING,
	ST_RUN,
	ST_FAILED
};

typedef struct Pkt {
	uint32_t seq;
	uint32_t todMs;
	unsigned char src[4];
	unsigned char dst[4];
	uint16_t sport;
	uint16_t dport;
	int len;                 /* 完整 TCP 负载长度 */
	int kept;                /* 实际拷贝进 data 的长度 */
	unsigned char data[PKT_DATA_CAP];
} Pkt;

typedef struct App {
	UiApp *app;
	UiInput form;
	int fPort;
	UiNet *net;

	void *mon;
	int state;
	uint16_t port;
	uint64_t reqId;

	Pkt pkts[PKT_KEEP];
	int pktStart;
	int pktCount;
	uint32_t nextSeq;
	uint32_t selSeq;
	int follow;
	uint32_t totalPkts;
	uint32_t totalBytes;
	uint32_t lastLen;

	char msg[220];
	int msgKind;             /* 0 普通 1 错误 */
} App;

/* ── 状态与事件 ──────────────────────────────────────────────────────── */

static void set_msg(App *a, const char *s, int kind)
{
	lstrcpynA(a->msg, s ? s : "", (int)sizeof(a->msg));
	a->msgKind = kind;
	if (a->app) UiApp_Invalidate(a->app);
}

static void clear_packets(App *a)
{
	a->pktStart = 0;
	a->pktCount = 0;
	a->nextSeq = 0;
	a->selSeq = 0;
	a->follow = 1;
	a->totalPkts = 0;
	a->totalBytes = 0;
	a->lastLen = 0;
}

static Pkt *pkt_at(App *a, int i)
{
	return &a->pkts[(a->pktStart + i) % PKT_KEEP];
}

static Pkt *pkt_find(App *a, uint32_t seq)
{
	int i;
	for (i = 0; i < a->pktCount; i++) {
		Pkt *p = pkt_at(a, i);
		if (p->seq == seq) return p;
	}
	return NULL;
}

static int parse_port_(const char *s)
{
	int v = 0, any = 0;
	while (*s == ' ' || *s == '\t') s++;
	while (*s >= '0' && *s <= '9') {
		v = v * 10 + (*s++ - '0');
		if (v > 65535) return 0;
		any = 1;
	}
	while (*s == ' ' || *s == '\t') s++;
	return (*s == '\0' && any && v > 0) ? v : 0;
}

static void on_mon_opened(void *user)
{
	App *a = (App *)user;
	char b[180];
	a->state = ST_RUN;
	wsprintfA(b, "监听中就绪 · 在端口 %u 上产生 TCP 流量即可看到实时数据包",
		(unsigned)a->port);
	set_msg(a, b, 0);
}

static void on_mon_packet(void *user, const UiMonPacket *pkt)
{
	App *a = (App *)user;
	Pkt *p;
	SYSTEMTIME st;
	uint32_t seq;
	int idx, kept;

	if (!pkt || pkt->len <= 0) return;
	seq = ++a->nextSeq;
	if (a->pktCount < PKT_KEEP) {
		idx = (a->pktStart + a->pktCount) % PKT_KEEP;
		a->pktCount++;
	} else {
		idx = a->pktStart;
		a->pktStart = (a->pktStart + 1) % PKT_KEEP;
	}
	p = &a->pkts[idx];
	p->seq = seq;
	GetLocalTime(&st);
	p->todMs = ((uint32_t)st.wHour * 3600u + (uint32_t)st.wMinute * 60u +
		(uint32_t)st.wSecond) * 1000u + (uint32_t)st.wMilliseconds;
	memcpy(p->src, pkt->srcIp, 4);
	memcpy(p->dst, pkt->dstIp, 4);
	p->sport = pkt->srcPort;
	p->dport = pkt->dstPort;
	p->len = pkt->len;
	kept = pkt->len < PKT_DATA_CAP ? pkt->len : PKT_DATA_CAP;
	p->kept = kept;
	if (kept > 0) memcpy(p->data, pkt->data, (size_t)kept);

	a->totalPkts++;
	a->totalBytes += (uint32_t)pkt->len;
	a->lastLen = (uint32_t)pkt->len;
	if (a->follow || !a->selSeq) a->selSeq = seq;
	if (a->app) UiApp_Invalidate(a->app);
}

static void on_mon_error(void *user, int err, const char *msg)
{
	App *a = (App *)user;
	char b[240];
	char why[120];
	(void)err;
	lstrcpynA(why, msg ? msg : "open failed", (int)sizeof(why));
	if (a->mon) {
		void *h = a->mon;
		a->mon = NULL;
		UiMon_Close(h);
	}
	a->state = ST_FAILED;
	wsprintfA(b, "无法开始抓包: %s · 请以管理员身份运行", why);
	set_msg(a, b, 1);
}

static void capture_start(App *a)
{
	UiMonOptions opt;
	UiMonCallbacks cb;
	char text[32];
	int port;

	if (!a->net) { set_msg(a, "网络层未初始化", 1); return; }
	if (a->mon) return;
	Edit_TextUtf8(UiInput_Edit(&a->form, a->fPort), text, sizeof(text));
	port = parse_port_(text);
	if (!port) {
		set_msg(a, "端口无效: 请输入 1-65535", 1);
		return;
	}
	clear_packets(a);
	a->port = (uint16_t)port;

	ZeroMemory(&opt, sizeof(opt));
	opt.port = (uint16_t)port;
	ZeroMemory(&cb, sizeof(cb));
	cb.opened = on_mon_opened;
	cb.packet = on_mon_packet;
	cb.error = on_mon_error;
	a->mon = UiMon_Open(a->net, &opt, &cb, a);
	if (!a->mon) {
		a->state = ST_FAILED;
		set_msg(a, "无法创建抓包句柄", 1);
		return;
	}
	a->state = ST_OPENING;
	set_msg(a, "正在打开原始套接字…", 0);
}

static void capture_stop(App *a)
{
	if (a->mon) {
		void *h = a->mon;
		a->mon = NULL;
		UiMon_Close(h);
	}
	if (a->state != ST_FAILED) a->state = ST_IDLE;
	if (a->state == ST_IDLE)
		set_msg(a, "已停止 · 本次捕获结果已保留", 0);
}

static void on_http_done(void *user, const UiHttpResponse *r)
{
	App *a = (App *)user;
	char b[220];
	a->reqId = 0;
	if (r->error) {
		wsprintfA(b, "测试请求失败: %s", UiNet_StrError(r->error));
		set_msg(a, b, 1);
		return;
	}
	wsprintfA(b, "测试请求完成: HTTP %d · 响应 %d 字节",
		r->status, r->bodyLen);
	set_msg(a, b, 0);
}

static void test_traffic(App *a)
{
	UiHttpRequest r;

	if (!a->net) { set_msg(a, "网络层未初始化", 1); return; }
	if (a->reqId) { set_msg(a, "测试请求仍在进行…", 0); return; }
	ZeroMemory(&r, sizeof(r));
	r.url = "http://example.com/";
	r.extraHeaders = "User-Agent: CUI-Sniffer/1.0\r\n"
		"Accept: */*\r\nConnection: close\r\n";
	r.timeoutMs = 10000;
	a->reqId = UiHttp_Send(a->net, &r, on_http_done, a);
	if (!a->reqId) {
		set_msg(a, "测试请求发送失败", 1);
		return;
	}
	if (a->port != 80)
		set_msg(a, "已发出测试 HTTP 请求 (端口 80) · 请将抓包端口设为 80", 0);
	else
		set_msg(a, "已发出测试 HTTP 请求 · 观察数据包列表", 0);
}

/* ── 绘制辅助 ────────────────────────────────────────────────────────── */

static void draw_pill(App *a, UiRect rc, const char *text, UiColor bg, UiColor fg,
	GfxFont *font)
{
	UiApp *app = a->app;
	Gfx_FillRoundRect(app->gfx, rc, rc.h * 0.5f, bg);
	Gfx_Text(app->gfx, font, text, rc, fg,
		GFX_TEXT_CENTER | GFX_TEXT_VCENTER);
}

static void fmt_addr(char *buf, const unsigned char ip[4], uint16_t port)
{
	wsprintfA(buf, "%u.%u.%u.%u:%u", ip[0], ip[1], ip[2], ip[3],
		(unsigned)port);
}

static void fmt_bytes(char *buf, uint32_t v)
{
	if (v < 1024) {
		wsprintfA(buf, "%u B", v);
	} else if (v < 1024u * 1024u) {
		wsprintfA(buf, "%u.%u KB", v / 1024u, (v % 1024u) * 10u / 1024u);
	} else {
		wsprintfA(buf, "%u.%u MB", v / (1024u * 1024u),
			(v % (1024u * 1024u)) * 10u / (1024u * 1024u));
	}
}

static void fmt_time(char *buf, uint32_t todMs)
{
	uint32_t ms = todMs % 1000u;
	uint32_t sec = (todMs / 1000u) % 60u;
	uint32_t min = (todMs / 60000u) % 60u;
	uint32_t hr = todMs / 3600000u;
	wsprintfA(buf, "%02u:%02u:%02u.%03u", hr, min, sec, ms);
}

static const char *state_text(const App *a)
{
	switch (a->state) {
	case ST_OPENING: return "打开中…";
	case ST_RUN:     return "监听中";
	case ST_FAILED:  return "打开失败";
	default:         return "待机";
	}
}

static void state_colors(const App *a, UiColor *bg, UiColor *fg, UiColor *dot)
{
	UiTheme *t = &a->app->theme;
	if (a->state == ST_RUN) {
		*bg = t->success.soft;
		*fg = t->success.base;
		*dot = t->success.base;
	} else if (a->state == ST_FAILED) {
		*bg = t->error.soft;
		*fg = t->error.base;
		*dot = t->error.base;
	} else if (a->state == ST_OPENING) {
		*bg = t->warning.soft;
		*fg = t->warning.text;
		*dot = t->warning.base;
	} else {
		*bg = t->rowOff;
		*fg = t->hint;
		*dot = t->text3;
	}
}

/* ── 界面绘制 ────────────────────────────────────────────────────────── */

static void draw_close_circle(App *a, UiRect rc)
{
	UiApp *app = a->app;
	UiTheme *t = &app->theme;
	UiContext *ui = &app->ui;
	UiId id = Ui_Id("sniff.close", 0, 0);
	UiWidgetState st = Ui_State(ui, id, rc, 1);
	UiColor red = 0xFFE81123;
	UiColor bg = Ui_ColorMix(t->rowOff, red, st.hover);
	UiColor bd = Ui_ColorMix(t->rowOffBorder, red, st.hover);
	UiColor xc = Ui_ColorMix(t->text3, 0xFFFFFFFF, st.hover);
	float cx = rc.x + rc.w * 0.5f;
	float cy = rc.y + rc.h * 0.5f;
	float d = 4.5f;

	if (st.pressed) {
		bg = Ui_ColorMix(bg, 0xFF000000, 0.12f);
		bd = Ui_ColorMix(bd, 0xFF000000, 0.12f);
	}
	Gfx_FillRoundRect(app->gfx, rc, rc.w * 0.5f, bg);
	Gfx_StrokeRoundRect(app->gfx, rc, rc.w * 0.5f, bd, 1.0f);
	Gfx_Line(app->gfx, cx - d, cy - d, cx + d, cy + d, xc, 1.6f);
	Gfx_Line(app->gfx, cx - d, cy + d, cx + d, cy - d, xc, 1.6f);
	if (st.hovered) Ui_SetCursor(ui, id, UI_CURSOR_HAND);
	if (ui->clicked == id) UiApp_Close(app);
}

static void draw_header(App *a, UiRect rc)
{
	UiApp *app = a->app;
	UiTheme *t = &app->theme;
	Gfx *g = app->gfx;
	const char *title = "CUI 抓包监听";
	float tw = Gfx_TextWidth(g, t->fBig, title);
	const char *tag = "Raw Socket · IOCP";
	float tagW = Gfx_TextWidth(g, t->fMini, tag) + 18.0f;
	UiRect tagRc;
	char buf[64];
	UiColor bg, fg, dot;
	float stW, rightEdge;

	Gfx_Text(g, t->fBig, title, Ui_Rect(rc.x, rc.y, tw + 4.0f, rc.h),
		t->text, GFX_TEXT_VCENTER);
	tagRc = Ui_Rect(rc.x + tw + 12.0f, rc.y + (rc.h - 20.0f) * 0.5f,
		tagW, 20.0f);
	Gfx_FillRoundRect(g, tagRc, 10.0f, t->rowOn);
	Gfx_Text(g, t->fMini, tag, tagRc, t->primary.base,
		GFX_TEXT_CENTER | GFX_TEXT_VCENTER);

	if (a->state == ST_RUN || a->state == ST_OPENING)
		wsprintfA(buf, "%s :%u", state_text(a), (unsigned)a->port);
	else
		lstrcpynA(buf, state_text(a), (int)sizeof(buf));
	stW = Gfx_TextWidth(g, t->fSmall, buf) + 30.0f;
	if (stW < 62.0f) stW = 62.0f;
	state_colors(a, &bg, &fg, &dot);
	{
		const float cs = 28.0f;
		UiRect cr = Ui_Rect(rc.x + rc.w - cs, rc.y + (rc.h - cs) * 0.5f,
			cs, cs);
		UiRect pr;
		rightEdge = cr.x - 8.0f;
		pr = Ui_Rect(rightEdge - stW, rc.y + (rc.h - 24.0f) * 0.5f,
			stW, 24.0f);
		Gfx_FillRoundRect(g, pr, 12.0f, bg);
		Gfx_FillRoundRect(g, Ui_Rect(pr.x + 10.0f, pr.y + 9.0f, 6.0f, 6.0f),
			3.0f, dot);
		Gfx_Text(g, t->fSmall, buf,
			Ui_Rect(pr.x + 21.0f, pr.y, pr.w - 27.0f, pr.h),
			fg, GFX_TEXT_VCENTER);
		draw_close_circle(a, cr);
	}
}

static void draw_stat(App *a, UiRect rc, const char *label, const char *value,
	UiColor dot, UiColor valueColor)
{
	UiApp *app = a->app;
	UiTheme *t = &app->theme;
	Gfx *g = app->gfx;

	Gfx_FillRoundRect(g, rc, 10.0f, t->rowOff);
	Gfx_StrokeRoundRect(g, rc, 10.0f, t->rowOffBorder, 1.0f);
	Gfx_FillRoundRect(g, Ui_Rect(rc.x + 12.0f, rc.y + 13.0f, 6.0f, 6.0f),
		3.0f, dot);
	Gfx_Text(g, t->fSmall, label,
		Ui_Rect(rc.x + 24.0f, rc.y + 6.0f, rc.w - 34.0f, 18.0f),
		t->hint, GFX_TEXT_VCENTER);
	Gfx_Text(g, t->fBig, value,
		Ui_Rect(rc.x + 12.0f, rc.y + 24.0f, rc.w - 24.0f, 30.0f),
		valueColor, GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
}

static void draw_stats(App *a, UiRect rc)
{
	UiApp *app = a->app;
	UiTheme *t = &app->theme;
	UiFixedSize fs[4];
	UiMeasureItem it[4];
	UiRect cells[4];
	char port[24], pkts[24], bytes[24], last[24];
	int i;

	for (i = 0; i < 4; i++) {
		fs[i].w = 0.0f;
		fs[i].h = rc.h;
		it[i] = Ui_FixedItem(&fs[i], 1.0f);
	}
	if (!Ui_FlexLayout(rc, UI_ROW, 10.0f, it, 4, cells)) {
		for (i = 0; i < 4; i++)
			cells[i] = Ui_Rect(rc.x + i * (rc.w + 10.0f) / 4.0f, rc.y,
				(rc.w - 30.0f) / 4.0f, rc.h);
	}
	if (a->port) wsprintfA(port, "%u", (unsigned)a->port);
	else lstrcpynA(port, "—", (int)sizeof(port));
	wsprintfA(pkts, "%u", a->totalPkts);
	fmt_bytes(bytes, a->totalBytes);
	if (a->lastLen) wsprintfA(last, "%u B", a->lastLen);
	else lstrcpynA(last, "—", (int)sizeof(last));

	draw_stat(a, cells[0], "监听端口 · TCP 过滤", port, t->primary.base, t->text);
	draw_stat(a, cells[1], "已捕获数据包", pkts, t->primary.base, t->text);
	draw_stat(a, cells[2], "TCP 负载总量", bytes, t->success.base, t->text);
	draw_stat(a, cells[3], "最近数据包", last, t->warning.base, t->text);
}

static void draw_list(App *a, UiRect rc, Pkt **selp)
{
	UiApp *app = a->app;
	UiTheme *t = &app->theme;
	Gfx *g = app->gfx;
	Pkt *sel = selp ? *selp : NULL;
	float pad = 12.0f;
	float headY, colY, rowY;
	float colLenW = 56.0f;
	float colDirW = 38.0f;
	float colTimeW = 80.0f;
	float lenX, dirX, timeX, epX, epW;
	int maxRows, rowH = 28, first, i;
	char buf[220];

	Gfx_FillRoundRect(g, rc, 10.0f, t->rowOff);
	Gfx_StrokeRoundRect(g, rc, 10.0f, t->rowOffBorder, 1.0f);

	headY = rc.y + 10.0f;
	Gfx_Text(g, t->fHead, "实时数据包",
		Ui_Rect(rc.x + pad, headY, 180.0f, 22.0f), t->text,
		GFX_TEXT_VCENTER);
	if (a->totalPkts)
		wsprintfA(buf, "共 %u 条", a->totalPkts);
	else
		lstrcpynA(buf, "共 0 条", (int)sizeof(buf));
	Gfx_Text(g, t->fSmall, buf,
		Ui_Rect(rc.x + rc.w - pad - 140.0f, headY, 140.0f, 22.0f),
		t->hint, GFX_TEXT_RIGHT | GFX_TEXT_VCENTER);

	colY = headY + 28.0f;
	lenX = rc.x + rc.w - pad - colLenW;
	dirX = lenX - 8.0f - colDirW;
	timeX = dirX - 6.0f - colTimeW;
	epX = rc.x + pad + 28.0f + 4.0f;
	epW = timeX - 8.0f - epX;

	Gfx_Text(g, t->fSmall, "#",
		Ui_Rect(rc.x + pad, colY, 28.0f, 18.0f), t->hint, GFX_TEXT_VCENTER);
	Gfx_Text(g, t->fSmall, "时间",
		Ui_Rect(timeX, colY, colTimeW, 18.0f), t->hint, GFX_TEXT_VCENTER);
	Gfx_Text(g, t->fSmall, "方向",
		Ui_Rect(dirX, colY, colDirW, 18.0f), t->hint, GFX_TEXT_VCENTER);
	Gfx_Text(g, t->fSmall, "源 → 目的",
		Ui_Rect(epX, colY, epW, 18.0f), t->hint, GFX_TEXT_VCENTER);
	Gfx_Text(g, t->fSmall, "长度",
		Ui_Rect(lenX, colY, colLenW, 18.0f), t->hint,
		GFX_TEXT_RIGHT | GFX_TEXT_VCENTER);
	Gfx_FillRect(g, Ui_Rect(rc.x + pad, colY + 22.0f, rc.w - pad * 2.0f, 1.0f),
		t->rowOffBorder);

	rowY = colY + 28.0f;
	maxRows = (int)((rc.y + rc.h - pad - rowY) / (float)rowH);
	if (maxRows < 1) maxRows = 1;
	first = a->pktCount > maxRows ? a->pktCount - maxRows : 0;

	for (i = first; i < a->pktCount; i++) {
		Pkt *p = pkt_at(a, i);
		UiRect rr = Ui_Rect(rc.x + 6.0f, rowY,
			rc.w - 12.0f, (float)rowH - 2.0f);
		UiId id = Ui_Id("sniff.row", (int)p->seq, 0);
		UiWidgetState st = Ui_State(&app->ui, id, rr, 1);
		int out = p->dport == a->port;
		int isSel;

		if (app->ui.clicked == id) {
			a->selSeq = p->seq;
			a->follow = 0;
			sel = p;
			if (selp) *selp = sel;
		}
		isSel = sel && p->seq == sel->seq;
		if (isSel) {
			Gfx_FillRoundRect(g, rr, 6.0f, t->rowOn);
			Gfx_StrokeRoundRect(g, rr, 6.0f, t->rowOnBorder, 1.0f);
		} else if (st.hover > 0.01f) {
			Gfx_FillRoundRect(g, rr, 6.0f,
				Ui_ColorMix(t->rowOff, t->rowOn, st.hover * 0.75f));
		}

		wsprintfA(buf, "%u", p->seq);
		Gfx_Text(g, t->fSmall, buf,
			Ui_Rect(rr.x + 6.0f, rr.y, 28.0f, rr.h), t->hint,
			GFX_TEXT_VCENTER);
		fmt_time(buf, p->todMs);
		Gfx_Text(g, t->fSmall, buf,
			Ui_Rect(timeX, rr.y, colTimeW, rr.h), t->text3,
			GFX_TEXT_VCENTER);
		{
			UiRect pr = Ui_Rect(dirX, rr.y + (rr.h - 18.0f) * 0.5f,
				colDirW, 18.0f);
			if (out)
				draw_pill(a, pr, "出站", t->warning.soft, t->warning.text,
					t->fMini);
			else
				draw_pill(a, pr, "入站", t->primary.soft, t->primary.base,
					t->fMini);
		}
		{
			char src[32], dst[32];
			fmt_addr(src, p->src, p->sport);
			fmt_addr(dst, p->dst, p->dport);
			wsprintfA(buf, "%s  →  %s", src, dst);
		}
		Gfx_Text(g, t->fSmall, buf,
			Ui_Rect(epX, rr.y, epW, rr.h), t->text,
			GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		wsprintfA(buf, "%u B", (unsigned)p->len);
		Gfx_Text(g, t->fSmall, buf,
			Ui_Rect(lenX, rr.y, colLenW, rr.h), t->text2,
			GFX_TEXT_RIGHT | GFX_TEXT_VCENTER);
		rowY += (float)rowH;
	}

	if (a->pktCount == 0) {
		float cy = rc.y + rc.h * 0.52f;
		Gfx_Text(g, t->fLabel, "暂无数据包",
			Ui_Rect(rc.x, cy - 22.0f, rc.w, 22.0f), t->text2,
			GFX_TEXT_CENTER | GFX_TEXT_VCENTER);
		Gfx_Text(g, t->fSmall,
			"开始抓包后，该端口的 TCP 负载会实时汇聚到这里",
			Ui_Rect(rc.x + 20.0f, cy, rc.w - 40.0f, 20.0f), t->hint,
			GFX_TEXT_CENTER | GFX_TEXT_VCENTER);
	}
}

static void draw_detail(App *a, UiRect rc, Pkt *p)
{
	UiApp *app = a->app;
	UiTheme *t = &app->theme;
	Gfx *g = app->gfx;
	float pad = 12.0f;
	float x = rc.x + pad;
	float w = rc.w - pad * 2.0f;
	float ty = rc.y + 10.0f;
	float ey, my, hy, boxY, boxH;
	int rows, cols, total;
	char buf[240];

	Gfx_FillRoundRect(g, rc, 10.0f, t->rowOff);
	Gfx_StrokeRoundRect(g, rc, 10.0f, t->rowOffBorder, 1.0f);

	Gfx_Text(g, t->fHead, "数据包详情",
		Ui_Rect(x, ty, 130.0f, 22.0f), t->text, GFX_TEXT_VCENTER);
	if (p) {
		char tm[20];
		fmt_time(tm, p->todMs);
		wsprintfA(buf, "#%u  ·  %s", p->seq, tm);
		Gfx_Text(g, t->fSmall, buf,
			Ui_Rect(x + w - 190.0f, ty, 190.0f, 22.0f), t->hint,
			GFX_TEXT_RIGHT | GFX_TEXT_VCENTER);
	}

	if (!p) {
		float cy = rc.y + rc.h * 0.48f;
		Gfx_Text(g, t->fLabel, "未选中数据包",
			Ui_Rect(rc.x, cy - 22.0f, rc.w, 22.0f), t->text2,
			GFX_TEXT_CENTER | GFX_TEXT_VCENTER);
		Gfx_Text(g, t->fSmall, "点击左侧任意一行查看 TCP 负载",
			Ui_Rect(rc.x + 20.0f, cy, rc.w - 40.0f, 20.0f), t->hint,
			GFX_TEXT_CENTER | GFX_TEXT_VCENTER);
		return;
	}

	ey = ty + 27.0f;
	{
		char addr[32];
		fmt_addr(addr, p->src, p->sport);
		Gfx_Text(g, t->fSmall, "源",
			Ui_Rect(x, ey, 28.0f, 18.0f), t->hint, GFX_TEXT_VCENTER);
		Gfx_Text(g, t->fSmall, addr,
			Ui_Rect(x + 30.0f, ey, w - 30.0f, 18.0f), t->text,
			GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		fmt_addr(addr, p->dst, p->dport);
		Gfx_Text(g, t->fSmall, "目的",
			Ui_Rect(x, ey + 18.0f, 28.0f, 18.0f), t->hint,
			GFX_TEXT_VCENTER);
		Gfx_Text(g, t->fSmall, addr,
			Ui_Rect(x + 30.0f, ey + 18.0f, w - 30.0f, 18.0f), t->text,
			GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
	}

	my = ey + 42.0f;
	{
		int out = p->dport == a->port;
		UiRect pr = Ui_Rect(x, my, 38.0f, 18.0f);
		if (out)
			draw_pill(a, pr, "出站", t->warning.soft, t->warning.text,
				t->fMini);
		else
			draw_pill(a, pr, "入站", t->primary.soft, t->primary.base,
				t->fMini);
		if (p->len > p->kept)
			wsprintfA(buf, "%u 字节 · 已截取前 %u 字节",
				(unsigned)p->len, (unsigned)p->kept);
		else
			wsprintfA(buf, "%u 字节 · TCP 负载",
				(unsigned)p->len);
		Gfx_Text(g, t->fSmall, buf,
			Ui_Rect(x + 46.0f, my, w - 46.0f, 18.0f), t->text2,
			GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
	}

	hy = my + 26.0f;
	boxY = hy + 24.0f;
	boxH = rc.y + rc.h - pad - boxY;
	if (boxH < 30.0f) boxH = 30.0f;
	rows = (int)((boxH - 12.0f) / 17.0f);
	if (rows < 1) rows = 1;
	cols = w >= 356.0f ? 16 : 8;

	Gfx_Text(g, t->fSmall, "TCP 负载 (HEX + ASCII)",
		Ui_Rect(x, hy, 200.0f, 18.0f), t->text2, GFX_TEXT_VCENTER);
	{
		int capBytes = rows * cols;
		if (p->len > capBytes)
			wsprintfA(buf, "显示前 %d / %u 字节", capBytes,
				(unsigned)p->len);
		else if (p->kept < p->len)
			wsprintfA(buf, "已截取前 %u 字节", (unsigned)p->kept);
		else
			lstrcpynA(buf, "UTF-8 / 二进制原始负载", (int)sizeof(buf));
		Gfx_Text(g, t->fSmall, buf,
			Ui_Rect(x + w - 190.0f, hy, 190.0f, 18.0f), t->hint,
			GFX_TEXT_RIGHT | GFX_TEXT_VCENTER);
	}

	Gfx_FillRoundRect(g, Ui_Rect(x, boxY, w, boxH), 8.0f, t->inputBg);
	Gfx_StrokeRoundRect(g, Ui_Rect(x, boxY, w, boxH), 8.0f,
		t->rowOffBorder, 1.0f);

	total = rows * cols;
	if (total > p->kept) total = p->kept;
	{
		float bx = x + 9.0f;
		float by = boxY + 6.0f;
		float offW = 25.0f;
		float cell = 14.2f;
		float hexX = bx + offW;
		float ascX = hexX + (float)cols * cell + 6.0f;
		int row, col;

		for (row = 0; row * cols < total && row < rows; row++) {
			int base = row * cols;
			float ry = by + (float)row * 17.0f;
			char asc[24];
			int k = 0;

			wsprintfA(buf, "%04X", (unsigned)base);
			Gfx_Text(g, t->fSmall, buf,
				Ui_Rect(bx, ry, offW, 17.0f), t->text3,
				GFX_TEXT_VCENTER);
			for (col = 0; col < cols; col++) {
				int idx = base + col;
				unsigned char b;
				if (idx >= total) break;
				b = p->data[idx];
				wsprintfA(buf, "%02X", (unsigned)b);
				Gfx_Text(g, t->fSmall, buf,
					Ui_Rect(hexX + (float)col * cell, ry,
						cell + 1.0f, 17.0f),
					b == 0 ? t->text4 : t->text,
					GFX_TEXT_VCENTER);
				asc[k++] = (b >= 32 && b <= 126) ? (char)b : '.';
			}
			asc[k] = '\0';
			if (k > 0)
				Gfx_Text(g, t->fSmall, asc,
					Ui_Rect(ascX, ry, 120.0f, 17.0f), t->text2,
					GFX_TEXT_VCENTER);
		}
	}
}

static void draw_footer(App *a, UiRect rc)
{
	UiApp *app = a->app;
	UiTheme *t = &app->theme;
	Gfx *g = app->gfx;
	const char *right = "仅 IPv4/TCP · Raw Socket 需管理员权限";
	float rw = Gfx_TextWidth(g, t->fSmall, right);
	UiColor bg, fg, dot;
	UiColor mc;
	float mw = rc.w - rw - 18.0f;
	UiRect dr = Ui_Rect(rc.x + 2.0f, rc.y + (rc.h - 6.0f) * 0.5f, 6.0f, 6.0f);

	state_colors(a, &bg, &fg, &dot);
	if (a->msgKind == 1) {
		dot = t->error.base;
		mc = t->error.base;
	} else {
		if (a->state == ST_FAILED) dot = t->text3;
		mc = t->text2;
	}
	Gfx_FillRoundRect(g, dr, 3.0f, dot);
	Gfx_Text(g, t->fSmall, a->msg[0] ? a->msg : "就绪",
		Ui_Rect(rc.x + 14.0f, rc.y, mw, rc.h), mc,
		GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
	Gfx_Text(g, t->fSmall, right,
		Ui_Rect(rc.x + rc.w - rw, rc.y, rw, rc.h), t->hint,
		GFX_TEXT_RIGHT | GFX_TEXT_VCENTER);
}

static void on_frame(UiApp *app, void *user)
{
	App *a = (App *)user;
	UiTheme *t = &app->theme;
	UiRect card, inner, body[2];
	UiRect vc[5];
	UiFixedSize vf[5];
	UiMeasureItem vit[5];
	UiFixedSize fx[2];
	UiMeasureItem it[2];
	float yy;
	int i;
	Pkt *sel = NULL;

	Gfx_FillRoundRectGradV(app->gfx, Ui_Rect(0.0f, 0.0f, app->w, app->h),
		14.0f, t->page, t->page2);
	card = Ui_Rect(18.0f, 18.0f, app->w - 36.0f, app->h - 36.0f);
	Ui_Panel(&app->ui, card);
	inner = Ui_Rect(card.x + 22.0f, card.y + 16.0f,
		card.w - 44.0f, card.h - 32.0f);

	vf[0].w = 0.0f; vf[0].h = 30.0f;
	vf[1].w = 0.0f; vf[1].h = 34.0f;
	vf[2].w = 0.0f; vf[2].h = 60.0f;
	vf[3].w = 0.0f; vf[3].h = 0.0f;
	vf[4].w = 0.0f; vf[4].h = 18.0f;
	for (i = 0; i < 4; i++) vit[i] = Ui_FixedItem(&vf[i], 0.0f);
	vit[4] = Ui_FixedItem(&vf[4], 0.0f);
	vit[3] = Ui_FixedItem(&vf[3], 1.0f);
	vit[3].minSize = 120.0f;
	if (Ui_FlexLayout(inner, UI_COLUMN, 10.0f, vit, 5, vc)) {
		/* ok */
	} else {
		yy = inner.y;
		for (i = 0; i < 4; i++) {
			vc[i] = Ui_Rect(inner.x, yy, inner.w, vf[i].h);
			yy += vf[i].h + 10.0f;
		}
		vc[4] = Ui_Rect(inner.x, inner.y + inner.h - 18.0f, inner.w, 18.0f);
		vc[3].h = vc[4].y - 10.0f - vc[3].y;
		if (vc[3].h < 40.0f) vc[3].h = 40.0f;
	}

	if (sel == NULL && a->pktCount > 0) {
		if (a->selSeq) sel = pkt_find(a, a->selSeq);
		if (!sel) {
			sel = pkt_at(a, a->pktCount - 1);
			a->selSeq = sel->seq;
			a->follow = 1;
		}
	}

	draw_header(a, vc[0]);
	UiInput_BeginFrame(&a->form);
	{
		UiRect row = vc[1];
		UiFixedSize f[6];
		UiMeasureItem m[6];
		UiRect c[6];
		int n = 6;
		f[0].w = 32.0f; f[0].h = row.h;
		f[1].w = 72.0f; f[1].h = row.h;
		f[2].w = 96.0f; f[2].h = row.h;
		f[3].w = 66.0f; f[3].h = row.h;
		f[4].w = 92.0f; f[4].h = row.h;
		f[5].w = 66.0f; f[5].h = row.h;
		for (i = 0; i < n; i++) m[i] = Ui_FixedItem(&f[i], 0.0f);
		if (Ui_FlexLayout(row, UI_ROW, 8.0f, m, n, c)) {
			Gfx_Text(app->gfx, t->fSmall, "端口",
				Ui_Rect(c[0].x, c[0].y, c[0].w, c[0].h), t->text2,
				GFX_TEXT_VCENTER);
			UiInput_SetRect(&a->form, a->fPort, c[1]);
			UiInput_Draw(&a->form, a->fPort);
			if (Ui_Button(&app->ui, Ui_Id("sniff.start", 0, 0), c[2],
					"开始抓包", UI_BTN_PRIMARY, !a->mon)) capture_start(a);
			if (Ui_Button(&app->ui, Ui_Id("sniff.stop", 0, 0), c[3],
					"停止", UI_BTN_SECONDARY, a->mon != NULL)) capture_stop(a);
			if (Ui_Button(&app->ui, Ui_Id("sniff.test", 0, 0), c[4],
					"测试流量", UI_BTN_SECONDARY, a->net != NULL))
				test_traffic(a);
			if (Ui_Button(&app->ui, Ui_Id("sniff.clear", 0, 0), c[5],
					"清空", UI_BTN_SECONDARY, 1)) {
				clear_packets(a);
				set_msg(a, a->mon ? "已清空捕获记录 · 继续监听中"
					: "已清空捕获记录", 0);
			}
		}
	}

	draw_stats(a, vc[2]);

	/* 主体: 左侧数据包列表 + 右侧详情, 列表弹性吃掉剩余宽度 */
	fx[0].w = 0.0f; fx[0].h = vc[3].h;
	fx[1].w = 404.0f; fx[1].h = vc[3].h;
	it[0] = Ui_FixedItem(&fx[0], 1.0f);
	it[0].minSize = 300.0f;
	it[1] = Ui_FixedItem(&fx[1], 0.0f);
	it[1].minSize = 300.0f;
	if (!Ui_FlexLayout(vc[3], UI_ROW, 12.0f, it, 2, body)) {
		float rw = vc[3].w * 0.42f;
		if (rw < 300.0f) rw = 300.0f;
		body[0] = Ui_Rect(vc[3].x, vc[3].y, vc[3].w - 12.0f - rw, vc[3].h);
		body[1] = Ui_Rect(vc[3].x + body[0].w + 12.0f, vc[3].y, rw,
			vc[3].h);
	}
	draw_list(a, body[0], &sel);
	draw_detail(a, body[1], sel);
	draw_footer(a, vc[4]);
}

/* ── 输入与生命周期 ──────────────────────────────────────────────────── */

static void on_init(UiApp *app, void *user)
{
	App *a = (App *)user;
	UiNetConfig cfg;

	a->app = app;
	UiInput_Init(&a->form, &app->ui, &app->ime);
	a->fPort = UiInput_Add(&a->form, Ui_Id("sniff.port", 0, 0), 5, 0, NULL,
		L"端口");
	Edit_SetTextUtf8(UiInput_Edit(&a->form, a->fPort), "80");
	a->state = ST_IDLE;
	a->follow = 1;
	a->pktStart = 0;
	a->pktCount = 0;
	a->nextSeq = 0;
	a->selSeq = 0;
	ZeroMemory(&cfg, sizeof(cfg));
	a->net = UiNet_Create(&cfg);
	clear_packets(a);
	if (a->net)
		lstrcpynA(a->msg,
			"就绪 · 输入端口后点击「开始抓包」，或先点「测试流量」产生 HTTP 流量",
			(int)sizeof(a->msg));
	else
		lstrcpynA(a->msg, "网络层初始化失败", (int)sizeof(a->msg));
}

static void on_mouse(UiApp *app, int msg, float x, float y, void *user)
{
	App *a = (App *)user;
	if (msg == UI_APP_MOUSE_DOWN)
		UiInput_MouseDown(&a->form, Ui_HitTest(&app->ui, x, y), x);
	else if (msg == UI_APP_MOUSE_MOVE)
		UiInput_MouseMove(&a->form, x);
	else if (msg == UI_APP_MOUSE_UP)
		UiInput_MouseUp(&a->form);
}

static int on_key(UiApp *app, UINT vk, void *user)
{
	App *a = (App *)user;
	if (UiInput_Key(&a->form, app->hwnd, vk)) return 1;
	if (vk == VK_RETURN) { capture_start(a); return 1; }
	return 0;
}

static int on_char(UiApp *app, wchar_t ch, void *user)
{
	App *a = (App *)user;
	(void)app;
	return UiInput_Char(&a->form, ch);
}

static void on_ime(UiApp *app, void *user)
{
	App *a = (App *)user;
	UiInput_OnIme(&a->form);
}

static void on_timer(UiApp *app, void *user)
{
	App *a = (App *)user;
	UiInput_Blink(&a->form);
	if (a->app) UiApp_Invalidate(a->app);
}

static void on_shutdown(UiApp *app, void *user)
{
	App *a = (App *)user;
	(void)app;
	if (a->mon) {
		void *h = a->mon;
		a->mon = NULL;
		UiMon_Close(h);
	}
	if (a->net) { UiNet_Destroy(a->net); a->net = NULL; }
	UiInput_Shutdown(&a->form);
}

static int on_nchittest(UiApp *app, int x, int y, LRESULT *hit, void *user)
{
	(void)user;
	if (y >= 0 && y < (int)(46.0f * app->scale) &&
	    x >= 0 && x < (int)((app->w - 76.0f) * app->scale)) {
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
	ZeroMemory(&cb, sizeof(cb));
	cb.init = on_init;
	cb.frame = on_frame;
	cb.mouse = on_mouse;
	cb.key = on_key;
	cb.chr = on_char;
	cb.ime = on_ime;
	cb.timer = on_timer;
	cb.shutdown = on_shutdown;
	cb.nchittest = on_nchittest;
	return UiApp_Run(L"CUI 抓包监听", 1120, 700, UI_THEME_LIGHT, &cb, &a);
}

#ifdef NO_CRT_NO_DEFAULTLIB
void __security_init_cookie(void);
void __stdcall startup(void)
{
	__security_init_cookie();
	ExitProcess((UINT)WinMain(GetModuleHandleW(NULL), NULL, NULL, SW_SHOW));
}
#endif
