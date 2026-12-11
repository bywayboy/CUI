/*
 * net_hls_test.c - HLS 服务端 headless 断言 (0CRT 控制台)
 *
 * 覆盖: Create/Destroy 握手 / PlaylistUrl / 推帧分段 / 播放列表 /
 *       302/404/405/OPTIONS/HEAD / 窗口淘汰 / keep-alive 与空闲断开 /
 *       多线程 PushFrame / Stats.
 * M2: 真实 H.264 AU (SPS/PPS+IDR / 非关键帧), fMP4 init 与分片结构断言,
 *     参数集变化 epoch 切换, 4 字节长度前缀输入, 坏帧丢弃.
 * 构建: build.cmd 产出 bin\cui_hls_test.exe; 退出码 0=全通过。
 */
#include "net/net_base.h"
#include "net/ui_hls.h"
#include "log.h"

int sprintf(char *buf, const char *fmt, ...);
size_t strlen(const char *s);
void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
int memcmp(const void *a, const void *b, size_t n);
int strcmp(const char *a, const char *b);
char *strstr(const char *hay, const char *needle);

static int raw_get_(int port, const char *path, char *buf, int cap, int ms);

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

static int has_(const char *s, const char *sub)
{
	return strstr(s, sub) != NULL;
}

/* ── 可提醒消息泵与等待 ─────────────────────────────────────────────── */

static void pump_ms_(int ms)
{
	uint64_t end = GetTickCount64() + (uint64_t)ms;

	for (;;) {
		MsgWaitForMultipleObjectsEx(0, NULL, 25, QS_ALLINPUT,
			MWMO_ALERTABLE);
		if (GetTickCount64() >= end) break;
	}
}

static int wait_long_(volatile LONG *v, int ms)
{
	uint64_t end = GetTickCount64() + (uint64_t)ms;

	while (InterlockedCompareExchange(v, 1, 1) == 0) {
		if (GetTickCount64() >= end) return 0;
		MsgWaitForMultipleObjectsEx(0, NULL, 20, QS_ALLINPUT,
			MWMO_ALERTABLE);
	}
	return 1;
}

/* ── HTTP 回环抓取 ──────────────────────────────────────────────────── */

typedef struct Grab {
	volatile LONG done;
	int status;
	int error;
	int bodyLen;
	char body[8192];
	char ctype[128];
	char ctlen[64];
	char loc[256];
	char retry[64];
	char allow[128];
	char cors[128];
} Grab;

static void grab_hdr_(const UiHttpResponse *r, const char *name,
	char *dst, int cap)
{
	dst[0] = '\0';
	UiHttp_Header(r, name, dst, cap);
}

static void grab_cb_(void *u, const UiHttpResponse *r)
{
	Grab *g = (Grab *)u;

	g->status = r->status;
	g->error = r->error;
	g->bodyLen = r->bodyLen;
	if (r->body && r->bodyLen > 0) {
		int n = r->bodyLen < (int)sizeof(g->body) - 1
			? r->bodyLen : (int)sizeof(g->body) - 1;
		memcpy(g->body, r->body, (size_t)n);
		g->body[n] = '\0';
	} else {
		g->body[0] = '\0';
	}
	grab_hdr_(r, "Content-Type", g->ctype, (int)sizeof(g->ctype));
	grab_hdr_(r, "Content-Length", g->ctlen, (int)sizeof(g->ctlen));
	grab_hdr_(r, "Location", g->loc, (int)sizeof(g->loc));
	grab_hdr_(r, "Retry-After", g->retry, (int)sizeof(g->retry));
	grab_hdr_(r, "Allow", g->allow, (int)sizeof(g->allow));
	grab_hdr_(r, "Access-Control-Allow-Origin", g->cors,
		(int)sizeof(g->cors));
	InterlockedExchange(&g->done, 1);
}

static int http_do_(UiNet *net, const char *method, const char *url,
	Grab *g, int ms)
{
	UiHttpRequest req;
	uint64_t id;

	memset(g, 0, sizeof(*g));
	memset(&req, 0, sizeof(req));
	req.method = method;
	req.url = url;
	id = UiHttp_Send(net, &req, grab_cb_, g);
	if (!id) return 0;
	if (!wait_long_(&g->done, ms)) {
		UiHttp_Cancel(net, id);
		return 0;
	}
	return 1;
}

/* ── 服务端回调 ─────────────────────────────────────────────────────── */

typedef struct Sink {
	volatile LONG port;
	volatile LONG opens;
	volatile LONG closes;
	volatile LONG segs;
	volatile LONG errors;
	int errCode;
	char errMsg[160];
	volatile LONG lastSeq;
	volatile LONG lastDur;
	volatile LONG lastBytes;
} Sink;

static void cb_listening_(void *u, int port)
{
	Sink *s = (Sink *)u;
	s->port = port;
}

static void cb_open_(void *u, const char *peer, const char *path)
{
	Sink *s = (Sink *)u;
	(void)peer; (void)path;
	InterlockedIncrement(&s->opens);
}

static void cb_close_(void *u, const char *peer)
{
	Sink *s = (Sink *)u;
	(void)peer;
	InterlockedIncrement(&s->closes);
}

static void cb_segment_(void *u, int64_t seq, int durMs, int bytes)
{
	Sink *s = (Sink *)u;
	s->lastSeq = (LONG)seq;
	s->lastDur = durMs;
	s->lastBytes = bytes;
	InterlockedIncrement(&s->segs);
}

static void cb_error_(void *u, int err, const char *msg)
{
	Sink *s = (Sink *)u;
	s->errCode = err;
	if (msg) {
		int i = 0;
		while (msg[i] && i < (int)sizeof(s->errMsg) - 1) {
			s->errMsg[i] = msg[i];
			i++;
		}
		s->errMsg[i] = '\0';
	}
	InterlockedIncrement(&s->errors);
}

static const UiHlsCallbacks kCb = {
	cb_listening_, cb_open_, cb_close_, cb_segment_, cb_error_
};

static int wait_segs_(Sink *s, int n, int ms)
{
	uint64_t end = GetTickCount64() + (uint64_t)ms;

	while (s->segs < n) {
		if (GetTickCount64() >= end) return 0;
		MsgWaitForMultipleObjectsEx(0, NULL, 20, QS_ALLINPUT,
			MWMO_ALERTABLE);
	}
	return 1;
}

/* ── 推帧 ───────────────────────────────────────────────────────────── */

/* ── 合成 H.264 码流 ─────────────────────────────────────────────────── */

static int g_pushFail;

typedef struct Bw {
	unsigned char b[64];
	int len;
	int bit;
} Bw;

static void bw_bit_(Bw *w, int v)
{
	if (w->bit == 0) w->b[w->len] = 0;
	if (v) w->b[w->len] |= (unsigned char)(0x80 >> w->bit);
	w->bit++;
	if (w->bit == 8) { w->bit = 0; w->len++; }
}

static void bw_u8_(Bw *w, unsigned v)
{
	int i;
	for (i = 7; i >= 0; i--) bw_bit_(w, (int)((v >> i) & 1));
}

static void bw_ue_(Bw *w, unsigned v)
{
	unsigned t = v + 1;
	int n = 0, i;

	while ((t >> (n + 1)) != 0) n++;
	for (i = 0; i < n; i++) bw_bit_(w, 0);
	for (i = n; i >= 0; i--) bw_bit_(w, (int)((t >> i) & 1));
}

/* RBSP -> NAL (补 0x03 防竞争), 返回 NAL 总长 */
static int nal_escape_(const unsigned char *rbsp, int rl, unsigned char hdr,
	unsigned char *out, int cap)
{
	int o = 0, zeros = 0, i;

	if (o >= cap) return 0;
	out[o++] = hdr;
	for (i = 0; i < rl; i++) {
		if (zeros >= 2 && rbsp[i] <= 3) {
			if (o >= cap) return 0;
			out[o++] = 3;
			zeros = 0;
		}
		if (o >= cap) return 0;
		out[o++] = rbsp[i];
		if (rbsp[i] == 0) zeros++; else zeros = 0;
	}
	return o;
}

/* 最小 baseline SPS: poc type 2, 无裁剪, 无 VUI */
static int build_sps_(unsigned char *out, int cap, int widthMbs, int heightMbs)
{
	Bw w;

	memset(&w, 0, sizeof(w));
	bw_u8_(&w, 66);
	bw_u8_(&w, 0);
	bw_u8_(&w, 30);
	bw_ue_(&w, 0);                    /* sps_id */
	bw_ue_(&w, 0);                    /* log2_max_frame_num_minus4 */
	bw_ue_(&w, 2);                    /* pic_order_cnt_type */
	bw_ue_(&w, 1);                    /* max_num_ref_frames */
	bw_bit_(&w, 0);                   /* gaps */
	bw_ue_(&w, (unsigned)(widthMbs - 1));
	bw_ue_(&w, (unsigned)(heightMbs - 1));
	bw_bit_(&w, 1);                   /* frame_mbs_only */
	bw_bit_(&w, 1);                   /* direct_8x8_inference */
	bw_bit_(&w, 0);                   /* frame_cropping */
	bw_bit_(&w, 0);                   /* vui */
	bw_bit_(&w, 1);                   /* rbsp_stop_one_bit */
	while (w.bit != 0) bw_bit_(&w, 0);
	return nal_escape_(w.b, w.len, 0x67, out, cap);
}

static const unsigned char g_pps[] = { 0x68, 0xEE, 0x3C, 0xB0 };
static unsigned char g_sps32[64];
static int g_sps32Len;
static unsigned char g_sps64[64];
static int g_sps64Len;

static void init_stream_(void)
{
	g_sps32Len = build_sps_(g_sps32, (int)sizeof(g_sps32), 2, 2);
	g_sps64Len = build_sps_(g_sps64, (int)sizeof(g_sps64), 4, 2);
}

static int put_sc_(unsigned char *o, int pos)
{
	o[pos] = 0; o[pos + 1] = 0; o[pos + 2] = 0; o[pos + 3] = 1;
	return pos + 4;
}

static int put_len_(unsigned char *o, int pos, int n)
{
	o[pos] = (unsigned char)((n >> 24) & 0xFF);
	o[pos + 1] = (unsigned char)((n >> 16) & 0xFF);
	o[pos + 2] = (unsigned char)((n >> 8) & 0xFF);
	o[pos + 3] = (unsigned char)(n & 0xFF);
	return pos + 4;
}

/* 生成一个访问单元: 关键帧 = SPS+PPS+IDR, 否则单个非 IDR NAL */
static int au_build_(unsigned char *out, int cap, int key, int widthMbs,
	int idx, int lenPrefix)
{
	const unsigned char *sps = widthMbs > 2 ? g_sps64 : g_sps32;
	int sl = widthMbs > 2 ? g_sps64Len : g_sps32Len;
	int o = 0, i;

	if (key) {
		if (lenPrefix) {
			o = put_len_(out, o, sl);
			memcpy(out + o, sps, (size_t)sl); o += sl;
			o = put_len_(out, o, (int)sizeof(g_pps));
			memcpy(out + o, g_pps, sizeof(g_pps)); o += (int)sizeof(g_pps);
			o = put_len_(out, o, 49);
			out[o++] = 0x65;
		} else {
			o = put_sc_(out, o);
			memcpy(out + o, sps, (size_t)sl); o += sl;
			o = put_sc_(out, o);
			memcpy(out + o, g_pps, sizeof(g_pps)); o += (int)sizeof(g_pps);
			o = put_sc_(out, o);
			out[o++] = 0x65;
		}
		for (i = 0; i < 48; i++)
			out[o++] = (unsigned char)(0x80 + ((idx * 13 + i) & 0x3F));
	} else {
		if (lenPrefix) {
			o = put_len_(out, o, 49);
			out[o++] = 0x41;
		} else {
			o = put_sc_(out, o);
			out[o++] = 0x41;
		}
		for (i = 0; i < 48; i++)
			out[o++] = (unsigned char)(0x80 + ((idx * 7 + i) & 0x3F));
	}
	(void)cap;
	return o;
}

static void push_frames_(UiHlsServer *h, int count, int msPer, int keyEvery,
	int idxBase, int64_t *pts, int widthMbs, int lenPrefix)
{
	unsigned char buf[512];
	int i;

	for (i = 0; i < count; i++) {
		UiHlsFrame f;
		int idx = idxBase + i;
		int key = keyEvery > 0 && (idx % keyEvery) == 0;

		f.data = buf;
		f.len = au_build_(buf, (int)sizeof(buf), key, widthMbs, idx,
			lenPrefix);
		f.key = key;
		f.ptsMs = *pts;
		*pts += msPer;
		if (!UiHlsServer_PushFrame(h, &f)) g_pushFail++;
	}
}

/* ── 二进制结构查找 ─────────────────────────────────────────────────── */

static int mem_find_(const char *p, int len, const char *needle, int nl)
{
	int i;

	for (i = 0; i + nl <= len; i++)
		if (memcmp(p + i, needle, (size_t)nl) == 0) return i;
	return -1;
}

/* ── 用例: 参数校验 ─────────────────────────────────────────────────── */

static void test_bad_create(void)
{
	UiNet *net;
	UiHlsConfig cfg;
	Sink S;

	memset(&S, 0, sizeof(S));
	memset(&cfg, 0, sizeof(cfg));
	cfg.port = 0;
	cfg.path = "/live";

	CHECK(UiHlsServer_Create(NULL, &cfg, &kCb, &S) == NULL);

	net = UiNet_Create(NULL);
	CHECK(net != NULL);
	if (!net) return;

	cfg.codec = UI_HLS_CODEC_HEVC;
	CHECK(UiHlsServer_Create(net, &cfg, &kCb, &S) == NULL);

	cfg.codec = UI_HLS_CODEC_H264;
	cfg.path = "live";
	CHECK(UiHlsServer_Create(net, &cfg, &kCb, &S) == NULL);

	cfg.path = "/";
	CHECK(UiHlsServer_Create(net, &cfg, &kCb, &S) == NULL);

	cfg.path = "/has space";
	CHECK(UiHlsServer_Create(net, &cfg, &kCb, &S) == NULL);

	CHECK(S.errors == 0);
	UiNet_Destroy(net);
}

/* ── 用例: M1 主流程 (HTTP 分发 + 分段) ─────────────────────────────── */

static void test_main_http(void)
{
	UiNet *net;
	UiHlsServer *h;
	UiHlsConfig cfg;
	UiHlsStats st;
	Sink S;
	Grab g;
	char base[256], url[320];
	int64_t pts = 0;

	memset(&S, 0, sizeof(S));
	memset(&cfg, 0, sizeof(cfg));
	cfg.port = 0;
	cfg.path = "/live";
	cfg.segSeconds = 1;
	cfg.segCount = 4;
	cfg.idleTimeoutMs = 30000;
	cfg.extraHeaders = "Access-Control-Allow-Origin: *\r\n";

	net = UiNet_Create(NULL);
	CHECK(net != NULL);
	if (!net) return;

	h = UiHlsServer_Create(net, &cfg, &kCb, &S);
	CHECK(h != NULL);
	if (!h) { UiNet_Destroy(net); return; }

	CHECK(S.port > 0);
	CHECK(UiHlsServer_Port(h) == S.port);
	CHECK(UiHlsServer_State(h) == UI_HLS_LISTENING);

	sprintf(url, "http://127.0.0.1:%d/live/index.m3u8", (int)S.port);
	CHECK(strcmp(UiHlsServer_PlaylistUrl(h), url) == 0);
	sprintf(base, "http://127.0.0.1:%d/live", (int)S.port);

	/* 未起流: 503 + Retry-After + CORS 透传 */
	CHECK(http_do_(net, NULL, url, &g, 5000));
	CHECK(g.status == 503);
	CHECK(strcmp(g.retry, "1") == 0);
	CHECK(strcmp(g.cors, "*") == 0);

	/* 路由: 302 / 404 / 405 / OPTIONS / HEAD */
	{
		char rb[2048];
		CHECK(raw_get_((int)S.port, "/live", rb, (int)sizeof(rb), 2000));
		CHECK(has_(rb, "HTTP/1.1 302"));
		CHECK(has_(rb, "Location: /live/index.m3u8"));
		CHECK(raw_get_((int)S.port, "/live/", rb, (int)sizeof(rb), 2000));
		CHECK(has_(rb, "HTTP/1.1 302"));
	}

	sprintf(url, "%s/init.mp4", base);
	CHECK(http_do_(net, NULL, url, &g, 5000));
	CHECK(g.status == 404);

	sprintf(url, "http://127.0.0.1:%d/elsewhere", (int)S.port);
	CHECK(http_do_(net, NULL, url, &g, 5000));
	CHECK(g.status == 404);

	sprintf(url, "%s/index.m3u8", base);
	CHECK(http_do_(net, "POST", url, &g, 5000));
	CHECK(g.status == 405);
	CHECK(has_(g.allow, "GET"));

	CHECK(http_do_(net, "OPTIONS", url, &g, 5000));
	CHECK(g.status == 204);
	CHECK(strcmp(g.cors, "*") == 0);

	/* 第一批 61 帧: 段 0 在 pts 1980 封出 */
	push_frames_(h, 61, 33, 30, 0, &pts, 2, 0);
	CHECK(wait_segs_(&S, 1, 5000));
	CHECK(g_pushFail == 0);
	CHECK(S.errors == 0);
	CHECK(S.lastSeq == 0);
	CHECK(S.lastDur == 1980);
	CHECK(S.lastBytes > 32);

	CHECK(http_do_(net, NULL, url, &g, 5000));
	CHECK(g.status == 200);
	CHECK(has_(g.ctype, "mpegurl"));
	CHECK(has_(g.body, "#EXTM3U"));
	CHECK(has_(g.body, "#EXT-X-VERSION:7"));
	CHECK(has_(g.body, "#EXT-X-TARGETDURATION:2"));
	CHECK(has_(g.body, "#EXT-X-MEDIA-SEQUENCE:0"));
	CHECK(has_(g.body, "#EXT-X-MAP:URI=\"init.mp4?e=0\""));
	CHECK(has_(g.body, "#EXTINF:1.980,"));
	CHECK(has_(g.body, "seg0.m4s"));
	CHECK(strcmp(g.cors, "*") == 0);

	/* init.mp4: ftyp + moov + avc1/avcC (32x32) */
	sprintf(url, "%s/init.mp4", base);
	CHECK(http_do_(net, NULL, url, &g, 5000));
	CHECK(g.status == 200);
	CHECK(strcmp(g.ctype, "video/mp4") == 0);
	CHECK(g.bodyLen > 200);
	CHECK(memcmp(g.body + 4, "ftyp", 4) == 0);
	CHECK(mem_find_(g.body, g.bodyLen, "moov", 4) > 0);
	CHECK(mem_find_(g.body, g.bodyLen, "avc1", 4) > 0);
	CHECK(mem_find_(g.body, g.bodyLen, "avcC", 4) > 0);
	CHECK(mem_find_(g.body, g.bodyLen, "mvex", 4) > 0);

	sprintf(url, "%s/init.mp4?e=0", base);
	CHECK(http_do_(net, NULL, url, &g, 5000));
	CHECK(g.status == 200);
	sprintf(url, "%s/init.mp4?e=1", base);
	CHECK(http_do_(net, NULL, url, &g, 5000));
	CHECK(g.status == 404);

	/* seg0: styp + moof(tfdt v1/trun 同步标记) + mdat */
	sprintf(url, "%s/seg0.m4s", base);
	CHECK(http_do_(net, NULL, url, &g, 5000));
	CHECK(g.status == 200);
	CHECK(g.bodyLen > 100);
	CHECK(strcmp(g.ctype, "video/mp4") == 0);
	CHECK(memcmp(g.body + 4, "styp", 4) == 0);
	{
		int moof = mem_find_(g.body, g.bodyLen, "moof", 4);
		int tfdt = mem_find_(g.body, g.bodyLen, "tfdt", 4);
		int trun = mem_find_(g.body, g.bodyLen, "trun", 4);
		int mdat = mem_find_(g.body, g.bodyLen, "mdat", 4);

		CHECK(moof > 0);
		CHECK(tfdt > 0);
		CHECK(trun > 0);
		CHECK(mdat > trun);
		if (tfdt > 0 && tfdt + 8 <= g.bodyLen)
			CHECK((unsigned char)g.body[tfdt + 4] == 1); /* tfdt v1 */
		if (trun > 0 && trun + 32 <= g.bodyLen) {
			int sc = ((unsigned char)g.body[trun + 8]) << 24 |
				((unsigned char)g.body[trun + 9]) << 16 |
				((unsigned char)g.body[trun + 10]) << 8 |
				(unsigned char)g.body[trun + 11];
			int fl = ((unsigned char)g.body[trun + 24]) << 24 |
				((unsigned char)g.body[trun + 25]) << 16 |
				((unsigned char)g.body[trun + 26]) << 8 |
				(unsigned char)g.body[trun + 27];
			CHECK(sc == 60);          /* 段 0 共 60 个样本 */
			CHECK(fl == 0x02000000);  /* 首样本同步标记 */
		}
	}

	sprintf(url, "%s/index.m3u8", base);
	CHECK(http_do_(net, "HEAD", url, &g, 5000));
	CHECK(g.status == 200);
	CHECK(g.bodyLen == 0);
	CHECK(g.ctlen[0] != '\0');

	UiHlsServer_Stats(h, &st);
	CHECK(st.segSeq == 0);
	CHECK(st.segLive == 1);
	CHECK(st.segBytes > 0);
	CHECK(st.framesIn == 61);
	CHECK(st.framesDrop == 0);

	/* 第二批 360 帧: 累计 7 段, 淘汰 seg0, 窗口内 3..6 */
	push_frames_(h, 360, 33, 30, 61, &pts, 2, 0);
	CHECK(wait_segs_(&S, 7, 8000));
	CHECK(S.lastSeq == 6);
	CHECK(g_pushFail == 0);

	CHECK(http_do_(net, NULL, url, &g, 5000));
	CHECK(g.status == 200);
	CHECK(has_(g.body, "#EXT-X-MEDIA-SEQUENCE:3"));
	CHECK(has_(g.body, "seg6.m4s"));
	CHECK(!has_(g.body, "seg0.m4s"));
	CHECK(!has_(g.body, "seg2.m4s"));

	sprintf(url, "%s/seg0.m4s", base);
	CHECK(http_do_(net, NULL, url, &g, 5000));
	CHECK(g.status == 404);
	sprintf(url, "%s/seg6.m4s", base);
	CHECK(http_do_(net, NULL, url, &g, 5000));
	CHECK(g.status == 200);
	CHECK(g.bodyLen > 0);
	CHECK(memcmp(g.body + 4, "styp", 4) == 0);

	UiHlsServer_Stats(h, &st);
	CHECK(st.segSeq == 6);
	CHECK(st.segLive == 6);
	CHECK(st.segBytes > 0);
	CHECK(st.framesIn == 421);
	CHECK(st.framesDrop == 0);

	CHECK(S.opens >= 1);
	UiHlsServer_Destroy(h);
	CHECK(S.closes >= 1);
	UiNet_Destroy(net);
}

/* ── 用例: keep-alive + 空闲断开 (原始 socket) ─────────────────────── */

static void sock_timeout_(SOCKET s, int ms)
{
	DWORD t = (DWORD)ms;
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&t, sizeof(t));
}

static SOCKET sock_connect_(int port, SOCKADDR_IN *out)
{
	SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);

	if (s == INVALID_SOCKET) return INVALID_SOCKET;
	memset(out, 0, sizeof(*out));
	out->sin_family = AF_INET;
	out->sin_port = htons((u_short)port);
	out->sin_addr.s_addr = htonl(0x7F000001u);
	if (connect(s, (const struct sockaddr *)out, sizeof(*out)) != 0) {
		closesocket(s);
		return INVALID_SOCKET;
	}
	return s;
}

/* 累计接收直到 needle 出现 want 次; 1=达到, 0=超时, -1=连接关闭/错误 */
static int sock_wait_(SOCKET s, char *acc, int cap, const char *needle,
	int want, int ms)
{
	uint64_t end = GetTickCount64() + (uint64_t)ms;
	int have = (int)strlen(acc);

	for (;;) {
		int n;
		int cnt = 0;
		const char *p;

		if (have >= cap - 1) {
			if (GetTickCount64() >= end) return 0;
			MsgWaitForMultipleObjectsEx(0, NULL, 10, QS_ALLINPUT,
				MWMO_ALERTABLE);
			continue;
		}
		n = recv(s, acc + have, cap - 1 - have, 0);
		if (n > 0) {
			have += n;
			acc[have] = '\0';
			p = acc;
			while ((p = strstr(p, needle)) != NULL) { cnt++; p++; }
			if (cnt >= want) return 1;
			continue;
		}
		if (n == 0) return -1;
		if (WSAGetLastError() != WSAETIMEDOUT) return -1;
		if (GetTickCount64() >= end) return 0;
		MsgWaitForMultipleObjectsEx(0, NULL, 10, QS_ALLINPUT,
			MWMO_ALERTABLE);
	}
}

/* 一次性原始请求 (Connection: close), 供观察 302 等被 UiHttp 自动跟随的响应 */
static int raw_get_(int port, const char *path, char *buf, int cap, int ms)
{
	SOCKADDR_IN a;
	SOCKET s;
	char req[320];
	int n;

	buf[0] = '\0';
	s = sock_connect_(port, &a);
	if (s == INVALID_SOCKET) return 0;
	sock_timeout_(s, 200);
	sprintf(req, "GET %s HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n",
		path);
	if (send(s, req, (int)strlen(req), 0) != (int)strlen(req)) {
		closesocket(s);
		return 0;
	}
	n = sock_wait_(s, buf, cap, "\r\n\r\n", 1, ms);
	closesocket(s);
	return n == 1;
}

static void test_keepalive_idle(void)
{
	UiNet *net;
	UiHlsServer *h;
	UiHlsConfig cfg;
	Sink S;
	SOCKADDR_IN a;
	SOCKET s;
	char buf[4096];
	const char *req = "GET /live/index.m3u8 HTTP/1.1\r\nHost: x\r\n\r\n";
	int r;

	memset(&S, 0, sizeof(S));
	memset(&cfg, 0, sizeof(cfg));
	cfg.port = 0;
	cfg.path = "/live";
	cfg.segSeconds = 1;
	cfg.segCount = 2;
	cfg.idleTimeoutMs = 400;

	net = UiNet_Create(NULL);
	CHECK(net != NULL);
	if (!net) return;

	h = UiHlsServer_Create(net, &cfg, &kCb, &S);
	CHECK(h != NULL);
	if (!h) { UiNet_Destroy(net); return; }
	CHECK(S.port > 0);

	s = sock_connect_((int)S.port, &a);
	CHECK(s != INVALID_SOCKET);
	if (s == INVALID_SOCKET) { UiHlsServer_Destroy(h); UiNet_Destroy(net); return; }
	sock_timeout_(s, 2000);
	buf[0] = '\0';

	CHECK(send(s, req, (int)strlen(req), 0) == (int)strlen(req));
	r = sock_wait_(s, buf, (int)sizeof(buf), "HTTP/1.1 503", 1, 2000);
	CHECK(r == 1);
	CHECK(has_(buf, "Connection: keep-alive"));

	/* 同连接第二个请求 */
	CHECK(send(s, req, (int)strlen(req), 0) == (int)strlen(req));
	pump_ms_(50);
	r = sock_wait_(s, buf, (int)sizeof(buf), "HTTP/1.1 503", 2, 2000);
	CHECK(r == 1);
	pump_ms_(50);
	CHECK(S.opens == 1);      /* clientOpen 每连接一次 */

	/* 空闲超时后服务端主动断开: recv 返回 0 */
	pump_ms_(900);
	{
		char one;
		int n = recv(s, &one, 1, 0);
		CHECK(n == 0);
	}
	closesocket(s);
	pump_ms_(200);
	CHECK(S.closes >= 1);

	UiHlsServer_Destroy(h);
	UiNet_Destroy(net);
}

/* ── 用例: 多线程 PushFrame ─────────────────────────────────────────── */

typedef struct PushJob {
	UiHlsServer *h;
	int idxBase;
	int64_t pts;
} PushJob;

static DWORD WINAPI push_thread_(LPVOID p)
{
	PushJob *j = (PushJob *)p;
	push_frames_(j->h, 300, 33, 10, j->idxBase, &j->pts, 2, 0);
	return 0;
}

static void test_concurrent_push(void)
{
	UiNet *net;
	UiHlsServer *h;
	UiHlsConfig cfg;
	UiHlsStats st;
	Sink S;
	PushJob j1, j2;
	HANDLE t1, t2;
	int i;

	memset(&S, 0, sizeof(S));
	memset(&cfg, 0, sizeof(cfg));
	cfg.port = 0;
	cfg.path = "/live";
	cfg.segSeconds = 1;
	cfg.segCount = 6;

	net = UiNet_Create(NULL);
	CHECK(net != NULL);
	if (!net) return;

	h = UiHlsServer_Create(net, &cfg, &kCb, &S);
	CHECK(h != NULL);
	if (!h) { UiNet_Destroy(net); return; }

	j1.h = h; j1.idxBase = 0; j1.pts = 0;
	j2.h = h; j2.idxBase = 0; j2.pts = 0;
	t1 = CreateThread(NULL, 0, push_thread_, &j1, 0, NULL);
	t2 = CreateThread(NULL, 0, push_thread_, &j2, 0, NULL);
	CHECK(t1 != NULL && t2 != NULL);
	if (t1) WaitForSingleObject(t1, 15000);
	if (t2) WaitForSingleObject(t2, 15000);

	for (i = 0; i < 40; i++) {
		UiHlsServer_Stats(h, &st);
		if (st.framesIn + st.framesDrop >= 600) break;
		pump_ms_(50);
	}
	CHECK(g_pushFail == 0);
	CHECK(st.framesIn == 600);
	CHECK(st.framesDrop == 0);
	CHECK(st.segSeq >= 0);
	CHECK(S.errors == 0);

	if (t1) CloseHandle(t1);
	if (t2) CloseHandle(t2);
	UiHlsServer_Destroy(h);
	UiNet_Destroy(net);
}

/* ── 用例: 参数集变化 (epoch 切换) ──────────────────────────────────── */

static void test_epoch_change(void)
{
	UiNet *net;
	UiHlsServer *h;
	UiHlsConfig cfg;
	Sink S;
	Grab g;
	char base[256], url[320];
	int64_t pts = 0;

	memset(&S, 0, sizeof(S));
	memset(&cfg, 0, sizeof(cfg));
	cfg.port = 0;
	cfg.path = "/live";
	cfg.segSeconds = 1;
	cfg.segCount = 4;

	net = UiNet_Create(NULL);
	CHECK(net != NULL);
	if (!net) return;
	h = UiHlsServer_Create(net, &cfg, &kCb, &S);
	CHECK(h != NULL);
	if (!h) { UiNet_Destroy(net); return; }
	sprintf(base, "http://127.0.0.1:%d/live", (int)S.port);

	/* epoch 0 (32x32): 段 0 */
	push_frames_(h, 61, 33, 30, 0, &pts, 2, 0);
	CHECK(wait_segs_(&S, 1, 5000));
	CHECK(S.errors == 0);

	/* 换 64x32 SPS: 首个新关键帧起 epoch 1, 旧段与旧分片清空 */
	push_frames_(h, 91, 33, 30, 61, &pts, 4, 0);
	CHECK(wait_segs_(&S, 2, 8000));
	CHECK(S.errors == 0);

	sprintf(url, "%s/index.m3u8", base);
	CHECK(http_do_(net, NULL, url, &g, 5000));
	CHECK(g.status == 200);
	CHECK(has_(g.body, "#EXT-X-MAP:URI=\"init.mp4?e=1\""));
	CHECK(has_(g.body, "#EXT-X-MEDIA-SEQUENCE:1"));
	CHECK(has_(g.body, "seg1.m4s"));
	CHECK(!has_(g.body, "seg0.m4s"));

	sprintf(url, "%s/seg0.m4s", base);
	CHECK(http_do_(net, NULL, url, &g, 5000));
	CHECK(g.status == 404);
	sprintf(url, "%s/init.mp4?e=0", base);
	CHECK(http_do_(net, NULL, url, &g, 5000));
	CHECK(g.status == 404);
	sprintf(url, "%s/init.mp4?e=1", base);
	CHECK(http_do_(net, NULL, url, &g, 5000));
	CHECK(g.status == 200);
	CHECK(memcmp(g.body + 4, "ftyp", 4) == 0);

	UiHlsServer_Destroy(h);
	UiNet_Destroy(net);
}

/* ── 用例: 4 字节长度前缀输入 ───────────────────────────────────────── */

static void test_lenprefixed(void)
{
	UiNet *net;
	UiHlsServer *h;
	UiHlsConfig cfg;
	Sink S;
	Grab g;
	char url[320];
	int64_t pts = 0;

	memset(&S, 0, sizeof(S));
	memset(&cfg, 0, sizeof(cfg));
	cfg.port = 0;
	cfg.path = "/live";
	cfg.segSeconds = 1;
	cfg.segCount = 4;

	net = UiNet_Create(NULL);
	CHECK(net != NULL);
	if (!net) return;
	h = UiHlsServer_Create(net, &cfg, &kCb, &S);
	CHECK(h != NULL);
	if (!h) { UiNet_Destroy(net); return; }

	push_frames_(h, 61, 33, 30, 0, &pts, 2, 1);
	CHECK(wait_segs_(&S, 1, 5000));
	CHECK(S.errors == 0);

	sprintf(url, "http://127.0.0.1:%d/live/index.m3u8", (int)S.port);
	CHECK(http_do_(net, NULL, url, &g, 5000));
	CHECK(g.status == 200);
	sprintf(url, "http://127.0.0.1:%d/live/seg0.m4s", (int)S.port);
	CHECK(http_do_(net, NULL, url, &g, 5000));
	CHECK(g.status == 200);
	CHECK(memcmp(g.body + 4, "styp", 4) == 0);

	UiHlsServer_Destroy(h);
	UiNet_Destroy(net);
}

/* ── 用例: 坏帧丢弃与一次性错误 ─────────────────────────────────────── */

static void test_bad_frame(void)
{
	UiNet *net;
	UiHlsServer *h;
	UiHlsConfig cfg;
	UiHlsStats st;
	Sink S;
	unsigned char junk[100];
	UiHlsFrame f;
	int64_t pts = 0;
	int i;

	memset(&S, 0, sizeof(S));
	memset(&cfg, 0, sizeof(cfg));
	cfg.port = 0;
	cfg.path = "/live";
	cfg.segSeconds = 1;
	cfg.segCount = 4;

	net = UiNet_Create(NULL);
	CHECK(net != NULL);
	if (!net) return;
	h = UiHlsServer_Create(net, &cfg, &kCb, &S);
	CHECK(h != NULL);
	if (!h) { UiNet_Destroy(net); return; }

	memset(junk, 0x5A, sizeof(junk));
	f.data = junk;
	f.len = (int)sizeof(junk);
	f.key = 1;
	for (i = 0; i < 3; i++) {
		f.ptsMs = pts;
		pts += 33;
		CHECK(UiHlsServer_PushFrame(h, &f) == 1);
	}
	for (i = 0; i < 40 && S.errors == 0; i++) pump_ms_(50);
	CHECK(S.errors == 1);
	CHECK(S.errCode == UI_HLS_E_FRAME);

	f.ptsMs = pts;
	pts += 33;
	CHECK(UiHlsServer_PushFrame(h, &f) == 1);
	pump_ms_(150);
	CHECK(S.errors == 1);          /* 只报一次 */

	/* 之后正常码流仍可起播 */
	push_frames_(h, 61, 33, 30, 0, &pts, 2, 0);
	CHECK(wait_segs_(&S, 1, 5000));
	CHECK(S.errors == 1);
	UiHlsServer_Stats(h, &st);
	CHECK(st.framesIn == 61);
	CHECK(st.framesDrop >= 4);

	UiHlsServer_Destroy(h);
	UiNet_Destroy(net);
}

/* ── 入口 ───────────────────────────────────────────────────────────── */

void __stdcall startup(void)
{
	char line[160];

	Log_Init();
	init_stream_();
	out_("cui hls test (M2)\n");

	test_bad_create();
	test_main_http();
	test_keepalive_idle();
	test_concurrent_push();
	test_epoch_change();
	test_lenprefixed();
	test_bad_frame();

	sprintf(line, "hls test: %d passed, %d failed\n", g_pass, g_fail);
	out_(line);
	Log_Close();
	ExitProcess(g_fail ? 1u : 0u);
}
