/*
 * udp.c - UDP 服务端 + 客户端样例
 *
 * 服务端固定本机端口, 按源地址维护对端表, 可加入组播组/开广播/回显/踢对端。
 * 客户端 connect 一个固定对端 (本机端口临时, 网卡自动选路)。
 * 默认对端 127.0.0.1:<服务端端口>, 一台机器即可自发自收。
 * 所有回调都在 GUI 线程执行。
 */
#include <windows.h>
#include "ui/ui_app.h"
#include "ui/ui_input.h"
#include "ui/ui_layout.h"
#include "ui/ui_widgets.h"
#include "edit.h"
#include "net/ui_udp.h"

#define LOG_CAP   4096
#define PEER_ROWS 12

typedef struct App {
	UiApp *app;
	UiInput form;
	int fPort;
	int fGroup;
	int fPeer;
	int fMsg;
	UiNet *net;
	UiUdpServer *srv;
	UiUdpPeer *peers[PEER_ROWS];
	int peerN;
	int echo;
	int groupShown;
	void *cli;
	int cliPort;
	char log[LOG_CAP];
	int logLen;
} App;

static void log_add(App *a, const char *s)
{
	int n = (int)lstrlenA(s);
	if (n <= 0) return;
	if (a->logLen + n + 2 > LOG_CAP) {
		int cut = a->logLen / 2;
		while (cut < a->logLen && a->log[cut] != '\n') cut++;
		if (cut < a->logLen) cut++;
		memmove(a->log, a->log + cut, (size_t)(a->logLen - cut));
		a->logLen -= cut;
	}
	if (a->logLen + n + 1 > LOG_CAP) n = LOG_CAP - a->logLen - 1;
	memcpy(a->log + a->logLen, s, (size_t)n);
	a->logLen += n;
	a->log[a->logLen++] = '\n';
	a->log[a->logLen] = '\0';
	if (a->app) UiApp_Invalidate(a->app);
}

static void log_num(App *a, const char *fmt, const char *s, int v)
{
	char b[512];
	int k = 0;
	const char *p = fmt;
	while (*p && k < (int)sizeof(b) - 24) {
		if (p[0] == '%' && p[1] == 's') {
			int i;
			for (i = 0; s && s[i] && k < (int)sizeof(b) - 2; i++)
				b[k++] = s[i];
			p += 2;
		} else if (p[0] == '%' && p[1] == 'd') {
			char num[24];
			int j = 0, neg = 0, x = v;
			if (x < 0) { neg = 1; x = -x; }
			do { num[j++] = (char)('0' + x % 10); x /= 10; } while (x && j < 20);
			if (neg) b[k++] = '-';
			while (j > 0) b[k++] = num[--j];
			p += 2;
		} else {
			b[k++] = *p++;
		}
	}
	b[k] = '\0';
	log_add(a, b);
}

static int parse_port(const char *s)
{
	int v = 0;
	while (*s >= '0' && *s <= '9') {
		v = v * 10 + (*s++ - '0');
		if (v > 65535) return 0;
	}
	return v;
}

/* "1.2.3.4:5678" / "[::1]:5678" -> 就地拆成 host + port; 0 = 格式非法 */
static int split_peer_(char *s, int *port)
{
	int i, colons = 0, v = 0, k = 0;
	char *cp = NULL;
	*port = 0;
	for (i = 0; s[i]; i++) if (s[i] == ':') { colons++; cp = s + i; }
	if (s[0] == '[') {
		int en = 0;
		for (i = 1; s[i]; i++) if (s[i] == ']') { en = i; break; }
		if (!en || s[en + 1] != ':' || !s[en + 2]) return 0;
		for (i = 1; i < en; i++) s[k++] = s[i];
		s[k] = '\0';
		for (i = en + 2; s[i]; i++) {
			if (s[i] < '0' || s[i] > '9') return 0;
			v = v * 10 + (s[i] - '0');
			if (v > 65535) return 0;
		}
		*port = v;
		return k > 0 && v > 0;
	}
	if (colons != 1 || !cp[1]) return 0;
	*cp = '\0';
	for (i = 0; cp[i + 1]; i++) {
		char c = cp[i + 1];
		if (c < '0' || c > '9') return 0;
		v = v * 10 + (c - '0');
		if (v > 65535) return 0;
	}
	*port = v;
	return s[0] != '\0' && v > 0;
}

/* 日志区: 只显示最近能放下的一批行, 保证最新一条永远可见 */
static void log_draw(App *a, UiRect rc)
{
	char *starts[256];
	char *p_;
	char line[232];
	int n = 0, i, first, maxLines, ly;

	maxLines = ((int)rc.h - 8) / 18;
	if (maxLines > 256) maxLines = 256;
	for (p_ = a->log; *p_; ) {
		char *nl = p_;
		while (*nl && *nl != '\n') nl++;
		if (n >= 256) {
			int k;
			for (k = 0; k < 128; k++) starts[k] = starts[k + 128];
			n = 128;
		}
		starts[n++] = p_;
		p_ = (*nl == '\n') ? nl + 1 : nl;
	}
	first = n > maxLines ? n - maxLines : 0;
	ly = (int)rc.y;
	for (i = first; i < n; i++) {
		char *q = starts[i];
		int len = 0;
		while (q[len] && q[len] != '\n' && len < 220) len++;
		memcpy(line, q, (size_t)len);
		line[len] = '\0';
		Gfx_Text(a->app->gfx, a->app->theme.fSmall, line,
			Ui_Rect(rc.x, (float)ly, rc.w, 18), a->app->theme.text2,
			GFX_TEXT_VCENTER);
		ly += 18;
	}
}

static const char *close_reason_(int r)
{
	switch (r) {
	case 0: return "空闲过期";
	case 1: return "超上限驱逐";
	case 2: return "应用剔除";
	case 3: return "服务端停止";
	default: return "未知";
	}
}

/* ── 服务端回调 ──────────────────────────────────────────────────────── */

static void us_listening(void *user, int port)
{
	App *a = (App *)user;
	log_num(a, "[srv] 监听端口 %d", NULL, port);
}

static void us_open(void *user, UiUdpPeer *p, const char *peer)
{
	App *a = (App *)user;
	char line[320];
	int i;
	for (i = 0; i < a->peerN; i++) if (a->peers[i] == p) return;
	if (a->peerN < PEER_ROWS) a->peers[a->peerN++] = p;
	wsprintfA(line, "[srv] 对端接入 %s", peer ? peer : "?");
	log_add(a, line);
}

static void us_msg(void *user, UiUdpPeer *p, const void *data, int len)
{
	App *a = (App *)user;
	char head[160];
	char line[320];
	int n = len < 150 ? len : 150;
	int i;
	for (i = 0; i < n; i++) {
		char c = ((const char *)data)[i];
		head[i] = (c == '\r' || c == '\n') ? ' ' : c;
	}
	head[n] = '\0';
	wsprintfA(line, "[srv] 收到 %s %d 字节: %s",
		p ? UiUdpPeer_Addr(p) : "?", len, head);
	log_add(a, line);
	if (a->echo && p) {
		if (!UiUdpServer_Send(a->srv, p, data, len))
			log_add(a, "[srv] 回显失败 (对端已关闭或超上限)");
	}
}

static void us_close(void *user, UiUdpPeer *p, int reason)
{
	App *a = (App *)user;
	char line[320];
	int i;
	for (i = 0; i < a->peerN; i++) {
		if (a->peers[i] != p) continue;
		for (; i < a->peerN - 1; i++) a->peers[i] = a->peers[i + 1];
		a->peerN--;
		break;
	}
	wsprintfA(line, "[srv] 对端断开 %s (%s)",
		UiUdpPeer_Addr(p), close_reason_(reason));
	log_add(a, line);
}

static void us_err(void *user, int err, const char *msg)
{
	App *a = (App *)user;
	char line[256];
	wsprintfA(line, "[srv] 错误 %s: %s", UiNet_StrError(err), msg ? msg : "");
	log_add(a, line);
}

static UiUdpServerCallbacks g_srvCb = {
	us_listening, us_open, us_msg, us_close, us_err
};

/* ── 客户端回调 ──────────────────────────────────────────────────────── */

static void uc_ready(void *user, int localPort)
{
	App *a = (App *)user;
	a->cliPort = localPort;
	log_num(a, "[cli] 就绪, 本机端口 %d", NULL, localPort);
}

static void uc_msg(void *user, const void *data, int len)
{
	App *a = (App *)user;
	char head[160];
	char line[320];
	int n = len < 150 ? len : 150;
	int i;
	for (i = 0; i < n; i++) {
		char c = ((const char *)data)[i];
		head[i] = (c == '\r' || c == '\n') ? ' ' : c;
	}
	head[n] = '\0';
	wsprintfA(line, "[cli] 收到 %d 字节: %s", len, head);
	log_add(a, line);
}

static void uc_err(void *user, int err, const char *msg)
{
	App *a = (App *)user;
	char line[256];
	wsprintfA(line, "[cli] 错误 %s: %s", UiNet_StrError(err), msg ? msg : "");
	log_add(a, line);
}

static UiUdpCallbacks g_cliCb = { uc_ready, uc_msg, uc_err };

/* ── 动作 ────────────────────────────────────────────────────────────── */

static void srv_start(App *a)
{
	UiUdpServerConfig cfg;
	char portText[32];
	char groupText[96];
	int port;

	if (a->srv) { log_add(a, "[srv] 已在运行"); return; }
	Edit_TextUtf8(UiInput_Edit(&a->form, a->fPort), portText, sizeof(portText));
	Edit_TextUtf8(UiInput_Edit(&a->form, a->fGroup), groupText, sizeof(groupText));
	port = parse_port(portText);
	if (port < 0) { log_add(a, "[srv] 端口无效"); return; }

	ZeroMemory(&cfg, sizeof(cfg));
	cfg.bindHost = NULL;              /* 协议族交给组播地址 / 默认 v4 */
	cfg.port = port;
	cfg.maxPeers = 64;
	cfg.peerIdleMs = 30000;
	cfg.maxDatagram = 8192;
	cfg.multicast = groupText[0] ? groupText : NULL;
	cfg.multicastTtl = 2;
	cfg.broadcast = 1;
	cfg.reuseAddr = groupText[0] ? 1 : 0;
	a->srv = UiUdpServer_Create(a->net, &cfg, &g_srvCb, a);
	if (!a->srv) { log_add(a, "[srv] 启动失败, 原因见下方错误"); return; }
	a->groupShown = cfg.multicast ? 1 : 0;
	log_add(a, "[srv] 已启动");
	if (cfg.multicast) log_add(a, "[srv] 已加入组播组, 用同组地址+本端口对发");
}

static void srv_stop(App *a)
{
	if (!a->srv) return;
	UiUdpServer_Destroy(a->srv);
	a->srv = NULL;
	a->peerN = 0;
	ZeroMemory(a->peers, sizeof(a->peers));
	log_add(a, "[srv] 已停止");
}

static void srv_broadcast(App *a)
{
	char body[512];
	int n;
	if (!a->srv) { log_add(a, "[srv] 未启动"); return; }
	Edit_TextUtf8(UiInput_Edit(&a->form, a->fMsg), body, sizeof(body));
	n = (int)lstrlenA(body);
	if (n <= 0) return;
	n = UiUdpServer_Broadcast(a->srv, body, n);
	log_num(a, "[srv] 广播给 %d 个对端", NULL, n);
}

static void cli_connect(App *a)
{
	UiUdpOptions opt;
	char peerText[128];
	int port;
	void *h;

	if (!a->net) return;
	if (a->cli) { log_add(a, "[cli] 已连接, 先断开"); return; }
	Edit_TextUtf8(UiInput_Edit(&a->form, a->fPeer), peerText, sizeof(peerText));
	if (!split_peer_(peerText, &port)) {
		log_add(a, "[cli] 对端需写成 ip:port (IPv6 用 [::1]:port)");
		return;
	}
	ZeroMemory(&opt, sizeof(opt));
	opt.maxDatagram = 8192;
	opt.recvTimeoutMs = 0;
	h = UiUdp_Open(a->net, peerText, port, &opt, &g_cliCb, a);
	if (!h) { log_add(a, "[cli] 打开失败"); return; }
	a->cli = h;
	a->cliPort = 0;
	log_num(a, "[cli] 连接 %s:%d", peerText, port);
}

static void cli_send(App *a)
{
	char body[512];
	int n;
	if (!a->cli) { log_add(a, "[cli] 未连接"); return; }
	Edit_TextUtf8(UiInput_Edit(&a->form, a->fMsg), body, sizeof(body));
	n = (int)lstrlenA(body);
	if (!UiUdp_Send(a->cli, body, n)) {
		log_add(a, "[cli] 发送未入队 (未就绪/已结束)");
		return;
	}
	log_num(a, "[cli] 发送 %d 字节", NULL, n);
}

static void cli_close(App *a)
{
	if (!a->cli) return;
	UiUdp_Close(a->cli);
	a->cli = NULL;
	a->cliPort = 0;
	log_add(a, "[cli] 已断开");
}

/* ── UiApp 回调 ──────────────────────────────────────────────────────── */

static void on_init(UiApp *app, void *user)
{
	App *a = (App *)user;
	UiNetConfig cfg;

	a->app = app;
	UiInput_Init(&a->form, &app->ui, &app->ime);
	a->fPort = UiInput_Add(&a->form, Ui_Id("udp.port", 0, 0), 5, 0, NULL, L"端口");
	a->fGroup = UiInput_Add(&a->form, Ui_Id("udp.group", 0, 0), 63, 0, NULL, L"组播组 (可空)");
	a->fPeer = UiInput_Add(&a->form, Ui_Id("udp.peer", 0, 0), 120, 0, NULL, L"对端 ip:port");
	a->fMsg = UiInput_Add(&a->form, Ui_Id("udp.msg", 0, 0), 500, 0, NULL, L"内容");
	Edit_SetTextUtf8(UiInput_Edit(&a->form, a->fPort), "18083");
	Edit_SetTextUtf8(UiInput_Edit(&a->form, a->fPeer), "127.0.0.1:18083");
	Edit_SetTextUtf8(UiInput_Edit(&a->form, a->fMsg), "hello udp");

	ZeroMemory(&cfg, sizeof(cfg));
	a->net = UiNet_Create(&cfg);
	log_add(a, a->net ? "[net] 初始化完成" : "[net] 初始化失败");
	log_add(a, "提示: 先启动服务端, 再连接客户端; 两端同机即可回环自测。");
}

static void draw_side_head(App *a, UiRect rc, const char *title, const char *status)
{
	UiTheme *t = &a->app->theme;
	Gfx_Text(a->app->gfx, t->fBig, title, Ui_Rect(rc.x, rc.y, rc.w, 26),
		t->text, GFX_TEXT_VCENTER);
	Gfx_Text(a->app->gfx, t->fSmall, status, Ui_Rect(rc.x, rc.y + 26, rc.w, 18),
		t->hint, GFX_TEXT_VCENTER);
}

static void on_frame(UiApp *app, void *user)
{
	App *a = (App *)user;
	UiTheme *t = &app->theme;
	UiRect card, inner, logRc, tblRc, row, cells[6];
	UiRect vc[7], sc[2];
	UiFixedSize vf[7], fx[6];
	UiMeasureItem vit[7], it[6];
	char line[320];
	int ly, i, x;
	uint64_t rx = 0, tx = 0;

	Gfx_FillRoundRectGradV(app->gfx, Ui_Rect(0, 0, app->w, app->h),
		14.0f, t->page, t->page2);
	card = Ui_Rect(20, 20, app->w - 40, app->h - 40);
	Ui_Panel(&app->ui, card);

	inner = Ui_Rect(card.x + 22, card.y + 18, card.w - 44, card.h - 36);
	vf[0].w = 0.0f; vf[0].h = 30.0f;   /* 总标题 */
	vf[1].w = 0.0f; vf[1].h = 34.0f;   /* 服务端: 端口 + 组播组 */
	vf[2].w = 0.0f; vf[2].h = 34.0f;   /* 服务端: 按钮 */
	vf[3].w = 0.0f; vf[3].h = 34.0f;   /* 客户端: 对端 + 按钮 */
	vf[4].w = 0.0f; vf[4].h = 34.0f;   /* 客户端: 内容 + 按钮 */
	vf[5].w = 0.0f; vf[5].h = 1.0f;    /* 分隔线 */
	vf[6].w = 0.0f; vf[6].h = 0.0f;    /* 对端表 + 日志 */
	for (i = 0; i < 6; i++) vit[i] = Ui_FixedItem(&vf[i], 0.0f);
	vit[6] = Ui_FixedItem(&vf[6], 1.0f);
	vit[6].minSize = 130.0f;
	if (!Ui_FlexLayout(inner, UI_COLUMN, 10.0f, vit, 7, vc)) {
		float yy = inner.y;
		for (i = 0; i < 6; i++) {
			vc[i] = Ui_Rect(inner.x, yy, inner.w, vf[i].h);
			yy += vf[i].h + 10.0f;
		}
		vc[6] = Ui_Rect(inner.x, yy, inner.w, inner.y + inner.h - yy);
	}

	/* 会话被 IO 侧终止 (连接失败等): 收起客户端, 让按钮状态回到未连接 */
	if (a->cli && UiUdp_State(a->cli) == 2) {
		UiUdp_Close(a->cli);
		a->cli = NULL;
		a->cliPort = 0;
		log_add(a, "[cli] 会话已结束");
	}

	Gfx_Text(app->gfx, t->fBig, "CUI UDP 服务端 + 客户端", vc[0],
		t->text, GFX_TEXT_VCENTER);
	if (a->srv) {
		wsprintfA(line, "%s  :%d  对端 %d", a->groupShown ? "组播" : "监听",
			UiUdpServer_Port(a->srv), UiUdpServer_PeerCount(a->srv));
	} else {
		lstrcpyA(line, "服务端已停止");
	}
	Gfx_Text(app->gfx, t->fSmall, line, vc[0], t->hint,
		GFX_TEXT_RIGHT | GFX_TEXT_VCENTER);

	UiInput_BeginFrame(&a->form);

	/* 服务端: 端口 + 组播组 */
	row = vc[1];
	fx[0].w = 76.0f; fx[1].w = 92.0f; fx[2].w = 76.0f; fx[3].w = 0.0f;
	fx[4].w = 0.0f; fx[4].h = 0.0f; fx[5].w = 0.0f; fx[5].h = 0.0f;
	for (i = 0; i < 4; i++) fx[i].h = row.h;
	it[0] = Ui_FixedItem(&fx[0], 0.0f);
	it[1] = Ui_FixedItem(&fx[1], 0.0f);
	it[2] = Ui_FixedItem(&fx[2], 0.0f);
	it[3] = Ui_FixedItem(&fx[3], 1.0f);
	if (Ui_FlexLayout(row, UI_ROW, 8.0f, it, 4, cells)) {
		Gfx_Text(app->gfx, t->fBig, "服务端", cells[0], t->text, GFX_TEXT_VCENTER);
		Gfx_Text(app->gfx, t->fSmall, "端口", cells[1], t->text2, GFX_TEXT_VCENTER);
		UiInput_SetRect(&a->form, a->fPort, Ui_Rect(cells[1].x + 34, cells[1].y,
			cells[1].w - 34, cells[1].h));
		UiInput_Draw(&a->form, a->fPort);
		Gfx_Text(app->gfx, t->fSmall, "组播组", cells[2], t->text2, GFX_TEXT_VCENTER);
		UiInput_SetRect(&a->form, a->fGroup, Ui_Rect(cells[2].x + 48, cells[2].y,
			cells[3].x + cells[3].w - cells[2].x - 48, cells[2].h));
		UiInput_Draw(&a->form, a->fGroup);
	}

	/* 服务端: 按钮 */
	row = vc[2];
	fx[0].w = 116.0f; fx[1].w = 76.0f; fx[2].w = 76.0f; fx[3].w = 96.0f;
	for (i = 0; i < 4; i++) fx[i].h = row.h;
	it[0] = Ui_FixedItem(&fx[0], 0.0f);
	it[1] = Ui_FixedItem(&fx[1], 0.0f);
	it[2] = Ui_FixedItem(&fx[2], 0.0f);
	it[3] = Ui_FixedItem(&fx[3], 0.0f);
	if (Ui_FlexLayout(row, UI_ROW, 8.0f, it, 4, cells)) {
		if (Ui_Button(&app->ui, Ui_Id("udp.sstart", 0, 0), cells[0],
			"启动服务端", UI_BTN_PRIMARY, a->srv == NULL)) srv_start(a);
		if (Ui_Button(&app->ui, Ui_Id("udp.sstop", 0, 0), cells[1],
			"停止", UI_BTN_SECONDARY, a->srv != NULL)) srv_stop(a);
		if (Ui_Button(&app->ui, Ui_Id("udp.sbcast", 0, 0), cells[2],
			"广播", UI_BTN_SECONDARY, a->srv != NULL)) srv_broadcast(a);
		if (Ui_Button(&app->ui, Ui_Id("udp.secho", 0, 0), cells[3],
			a->echo ? "回显: 开" : "回显: 关",
			a->echo ? UI_BTN_SUCCESS : UI_BTN_SECONDARY, a->srv != NULL)) {
			a->echo = !a->echo;
			log_add(a, a->echo ? "[srv] 回显已开启" : "[srv] 回显已关闭");
		}
	}

	/* 客户端: 对端 + 连接/断开 */
	row = vc[3];
	fx[0].w = 76.0f; fx[1].w = 0.0f; fx[2].w = 76.0f; fx[3].w = 76.0f;
	for (i = 0; i < 4; i++) fx[i].h = row.h;
	it[0] = Ui_FixedItem(&fx[0], 0.0f);
	it[1] = Ui_FixedItem(&fx[1], 1.0f);
	it[2] = Ui_FixedItem(&fx[2], 0.0f);
	it[3] = Ui_FixedItem(&fx[3], 0.0f);
	if (Ui_FlexLayout(row, UI_ROW, 8.0f, it, 4, cells)) {
		Gfx_Text(app->gfx, t->fBig, "客户端", cells[0], t->text, GFX_TEXT_VCENTER);
		UiInput_SetRect(&a->form, a->fPeer, cells[1]);
		UiInput_Draw(&a->form, a->fPeer);
		if (Ui_Button(&app->ui, Ui_Id("udp.conn", 0, 0), cells[2],
			"连接", UI_BTN_PRIMARY, a->cli == NULL)) cli_connect(a);
		if (Ui_Button(&app->ui, Ui_Id("udp.disc", 0, 0), cells[3],
			"断开", UI_BTN_SECONDARY, a->cli != NULL)) cli_close(a);
	}

	/* 客户端: 内容 + 发送 */
	row = vc[4];
	fx[0].w = 0.0f; fx[1].w = 76.0f;
	fx[0].h = row.h; fx[1].h = row.h;
	it[0] = Ui_FixedItem(&fx[0], 1.0f);
	it[1] = Ui_FixedItem(&fx[1], 0.0f);
	if (Ui_FlexLayout(row, UI_ROW, 8.0f, it, 2, cells)) {
		UiInput_SetRect(&a->form, a->fMsg, cells[0]);
		UiInput_Draw(&a->form, a->fMsg);
		if (Ui_Button(&app->ui, Ui_Id("udp.send", 0, 0), cells[1],
			"发送", UI_BTN_PRIMARY, a->cli != NULL)) cli_send(a);
	}

	Gfx_FillRect(app->gfx, vc[5], t->border);

	/* 下方: 左对端表 / 右日志 */
	fx[0].w = 360.0f; fx[1].w = 0.0f;
	fx[0].h = vc[6].h; fx[1].h = vc[6].h;
	it[0] = Ui_FixedItem(&fx[0], 0.0f);
	it[1] = Ui_FixedItem(&fx[1], 1.0f);
	if (!Ui_FlexLayout(vc[6], UI_ROW, 16.0f, it, 2, sc)) {
		sc[0] = vc[6];
		sc[1] = Ui_Rect(vc[6].x, vc[6].y + 120, vc[6].w, vc[6].h - 120);
	}
	tblRc = sc[0];
	logRc = sc[1];
	if (logRc.w <= 0.0f) logRc = Ui_Rect(tblRc.x, tblRc.y + 120, tblRc.w,
		vc[6].h - 120);

	draw_side_head(a, tblRc, "服务端对端",
		a->srv ? "点 踢 可从表中移除该对端" : "未启动");
	x = (int)tblRc.x;
	ly = (int)(tblRc.y + 48);
	{
		UiRect hdr = Ui_Rect((float)x, (float)ly, tblRc.w, 20);
		Gfx_Text(app->gfx, t->fSmall, "地址", Ui_Rect(hdr.x, hdr.y, 190, hdr.h),
			t->hint, GFX_TEXT_VCENTER);
		Gfx_Text(app->gfx, t->fSmall, "收/发", Ui_Rect(hdr.x + 190, hdr.y, 96, hdr.h),
			t->hint, GFX_TEXT_VCENTER);
		ly += 22;
	}
	for (i = 0; i < a->peerN && ly + 24 <= (int)(tblRc.y + tblRc.h); i++) {
		UiUdpPeer *pe = a->peers[i];
		uint64_t prx = 0, ptx = 0, seen = 0;
		UiRect rr = Ui_Rect((float)x, (float)ly, tblRc.w, 24);
		UiRect idr;
		UiRect act = Ui_Rect(rr.x + rr.w - 52, rr.y + 2, 52, 20);
		UiUdpPeer_Stats(pe, &prx, &ptx, &seen);
		idr = Ui_Rect(rr.x + 24, rr.y, 166, rr.h);
		wsprintfA(line, "%d", i + 1);
		Gfx_Text(app->gfx, t->fSmall, line, Ui_Rect(rr.x, rr.y, 22, rr.h),
			t->hint, GFX_TEXT_VCENTER);
		Gfx_Text(app->gfx, t->fSmall, UiUdpPeer_Addr(pe), idr, t->text2,
			GFX_TEXT_VCENTER);
		wsprintfA(line, "%d / %d", (int)prx, (int)ptx);
		Gfx_Text(app->gfx, t->fSmall, line, Ui_Rect(rr.x + 190, rr.y, 100, rr.h),
			t->text2, GFX_TEXT_VCENTER);
		if (Ui_Button(&app->ui, Ui_Id("udp.drop", i, 0), act, "踢",
			UI_BTN_DANGER, a->srv != NULL)) {
			UiUdpServer_Drop(a->srv, pe);
		}
		ly += 26;
	}
	if (a->peerN == 0) {
		Gfx_Text(app->gfx, t->fSmall, "等待对端首个数据报…",
			Ui_Rect((float)x, (float)ly, tblRc.w, 20), t->hint, GFX_TEXT_VCENTER);
	}

	if (a->cli) {
		UiUdp_Stats(a->cli, &rx, &tx);
		wsprintfA(line, "客户端  :%d  收 %d 发 %d", a->cliPort, (int)rx, (int)tx);
	} else {
		lstrcpyA(line, "客户端  未连接");
	}
	draw_side_head(a, logRc, line, "运行日志");
	log_draw(a, Ui_Rect(logRc.x, logRc.y + 50, logRc.w, logRc.h - 54));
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
	if (vk == VK_RETURN) { cli_send(a); return 1; }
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
	(void)app;
	UiInput_Blink(&a->form);
	if (a->app) UiApp_Invalidate(a->app);
}

static void on_shutdown(UiApp *app, void *user)
{
	App *a = (App *)user;
	(void)app;
	cli_close(a);
	srv_stop(a);
	if (a->net) { UiNet_Destroy(a->net); a->net = NULL; }
	UiInput_Shutdown(&a->form);
}

static int on_nchittest(UiApp *app, int x, int y, LRESULT *hit, void *user)
{
	(void)x; (void)user;
	if (y < (int)(50.0f * app->scale)) { *hit = HTCAPTION; return 1; }
	return 0;
}

static void on_tick(UiApp *app, double dt, void *user)
{
	(void)app; (void)dt; (void)user;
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
	cb.tick = on_tick;
	return UiApp_Run(L"CUI UDP", 1020, 660, UI_THEME_LIGHT, &cb, &a);
}

#ifdef NO_CRT_NO_DEFAULTLIB
void __security_init_cookie(void);
void __stdcall startup(void)
{
	__security_init_cookie();
	ExitProcess((UINT)WinMain(GetModuleHandleW(NULL), NULL, NULL, SW_SHOW));
}
#endif
