/*
 * terminal_test.c - VT 解析与终端网格 headless 断言
 */
#include <windows.h>
#include <string.h>
#include "ui/term/ui_term.h"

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
		static char b_[320]; \
		g_fail++; \
		sprintf(b_, "FAIL line %d: %s\n", __LINE__, #c); \
		out_(b_); \
	} \
} while (0)

/* ── VT sink 记录 ─────────────────────────────────────────────────── */

typedef struct VtRec {
	unsigned short text[512];
	int n;
	int prints, execs, csis, escs, oscs;
	unsigned char lastExec;
	unsigned int lastCsi, lastEsc;
	int lastOscId;
	unsigned short oscText[256];
	int oscLen;
	TermVtParams lastParams;
} VtRec;

static void rec_print(void *user, const unsigned short *s, int len)
{
	VtRec *r = (VtRec *)user;
	int i;
	r->prints++;
	for (i = 0; i < len && r->n < 511; i++) r->text[r->n++] = s[i];
}

static void rec_exec(void *user, unsigned char c)
{
	VtRec *r = (VtRec *)user;
	r->execs++;
	r->lastExec = c;
}

static void rec_csi(void *user, unsigned int ident, const TermVtParams *p)
{
	VtRec *r = (VtRec *)user;
	r->csis++;
	r->lastCsi = ident;
	r->lastParams = *p;
}

static void rec_esc(void *user, unsigned int ident)
{
	VtRec *r = (VtRec *)user;
	r->escs++;
	r->lastEsc = ident;
}

static void rec_osc(void *user, int id, const unsigned short *s, int len)
{
	VtRec *r = (VtRec *)user;
	int i;
	r->oscs++;
	r->lastOscId = id;
	r->oscLen = len < 255 ? len : 255;
	for (i = 0; i < r->oscLen; i++) r->oscText[i] = s[i];
}

static void rec_init(TermVt *vt, VtRec *r, TermVtSink *sink)
{
	ZeroMemory(r, sizeof(*r));
	TermVt_Init(vt);
	ZeroMemory(sink, sizeof(*sink));
	sink->print = rec_print;
	sink->execute = rec_exec;
	sink->csi = rec_csi;
	sink->esc = rec_esc;
	sink->osc = rec_osc;
	sink->user = r;
}

static void feed(TermVt *vt, TermVtSink *sink, const char *s)
{
	TermVt_Parse(vt, sink, (const unsigned char *)s, (int)strlen(s));
}

/* ── 解析器 ───────────────────────────────────────────────────────── */

static void test_vt_basic(void)
{
	TermVt vt;
	VtRec rec;
	TermVtSink sink;
	rec_init(&vt, &rec, &sink);
	feed(&vt, &sink, "AB\x1B[2;3HX\n");
	CHECK(rec.n == 3 && rec.text[0] == 'A' && rec.text[1] == 'B' && rec.text[2] == 'X');
	CHECK(rec.csis == 1 && rec.lastCsi == 'H');
	CHECK(TermVt_Param(&rec.lastParams, 0, -1) == 2);
	CHECK(TermVt_Param(&rec.lastParams, 1, -1) == 3);
	CHECK(rec.execs == 1 && rec.lastExec == 0x0A);
	feed(&vt, &sink, "\x1B]2;title\x07");
	CHECK(rec.oscs == 1 && rec.lastOscId == 2);
	CHECK(rec.oscLen == 5 && rec.oscText[0] == 't');
	feed(&vt, &sink, "\0337\0338");
	CHECK(rec.escs == 2 && rec.lastEsc == '8');
}

static void test_vt_params(void)
{
	TermVt vt;
	VtRec rec;
	TermVtSink sink;
	rec_init(&vt, &rec, &sink);
	feed(&vt, &sink, "\x1B[1:2;3::4m");
	CHECK(rec.csis == 1 && rec.lastCsi == 'm');
	CHECK(rec.lastParams.n == 2);
	CHECK(TermVt_Param(&rec.lastParams, 0, 0) == 1);
	CHECK(TermVt_Sub(&rec.lastParams, 0, 0, -1) == 2);
	CHECK(TermVt_Param(&rec.lastParams, 1, 0) == 3);
	CHECK(TermVt_Sub(&rec.lastParams, 1, 0, -1) == -1);
	CHECK(TermVt_Sub(&rec.lastParams, 1, 1, -1) == 4);
}

static void test_vt_stream(void)
{
	TermVt vt;
	VtRec a, b;
	TermVtSink sink;
	const char *s = "hi\x1B[38;5;196m\xE4\xBD\xA0\xE5\xA5\xBD\x1B[0m!";
	int len = (int)strlen(s);
	rec_init(&vt, &a, &sink);
	feed(&vt, &sink, s);
	rec_init(&vt, &b, &sink);
	{
		int i;
		for (i = 0; i < len; i++)
			TermVt_Parse(&vt, &sink, (const unsigned char *)s + i, 1);
	}
	CHECK(a.n == b.n);
	CHECK(a.csis == b.csis);
	CHECK(a.n == 5 && a.text[0] == 'h' && a.text[1] == 'i');
	CHECK(a.text[2] == 0x4F60 && a.text[3] == 0x597D && a.text[4] == '!');
}

static void test_vt_recover(void)
{
	TermVt vt;
	VtRec rec;
	TermVtSink sink;
	rec_init(&vt, &rec, &sink);
	feed(&vt, &sink, "\x1B[1;2\x18Z");
	CHECK(rec.n == 1 && rec.text[0] == 'Z');
	CHECK(rec.csis == 0);
	feed(&vt, &sink, "\x1B[99999999999999999999;1H");
	CHECK(rec.csis == 1);
	feed(&vt, &sink, "ok");
	CHECK(rec.n == 3 && rec.text[1] == 'o');
}

static void test_vt_utf8(void)
{
	TermVt vt;
	VtRec rec;
	TermVtSink sink;
	/* 一 = E4 B8 80, こ = E3 81 93: 续字节落在 0x80-0x9F, 曾被 GROUND
	 * 当真 C1 控制符截断. 😀 = F0 9F 98 80 走 4 字节 -> 代理对. */
	rec_init(&vt, &rec, &sink);
	feed(&vt, &sink, "\xE4\xB8\x80\xE3\x81\x93\xF0\x9F\x98\x80");
	CHECK(rec.n == 4);
	CHECK(rec.text[0] == 0x4E00);
	CHECK(rec.text[1] == 0x3053);
	CHECK(rec.text[2] == 0xD83D && rec.text[3] == 0xDE00);
}

/* ── 网格 ─────────────────────────────────────────────────────────── */

static void test_grid(void)
{
	UiTerm t;
	UiTermCell c;
	int base;
	UiTerm_Init(&t, 1, 10, 4, 20);
	base = UiTerm_FirstRow(&t);
	UiTerm_Feed(&t, (const unsigned char *)"AB\x1B[2;3HX", 9);
	UiTerm_Pump(&t);
	CHECK(UiTerm_LineCount(&t) == 4);
	/* 初始光标在最后一行; "AB" 落在 base+3, CSI 2;3H 回到顶行第 3 列 */
	CHECK(UiTerm_CellAt(&t, base + 3, 0, &c) && (c.content & 0xFFFF) == 'A');
	CHECK(UiTerm_CellAt(&t, base + 3, 1, &c) && (c.content & 0xFFFF) == 'B');
	CHECK(UiTerm_CellAt(&t, base + 1, 2, &c) && (c.content & 0xFFFF) == 'X');
	UiTerm_Shutdown(&t);
}

static void test_sgr(void)
{
	UiTerm t;
	UiTermCell c;
	int base;
	UiTerm_Init(&t, 2, 10, 4, 20);
	base = UiTerm_FirstRow(&t);
	UiTerm_Feed(&t, (const unsigned char *)"\x1B[31mR\x1B[0mN", 11);
	UiTerm_Pump(&t);
	CHECK(UiTerm_CellAt(&t, base + 3, 0, &c) && (c.content & 0xFFFF) == 'R');
	CHECK((c.fg & 0xFFFFFF) == 0xB00035u);
	CHECK(UiTerm_CellAt(&t, base + 3, 1, &c) && (c.content & 0xFFFF) == 'N');
	CHECK((c.fg & 0xFFFFFF) == 0xD0D0D0u);
	UiTerm_Shutdown(&t);
}

static void test_sgr_ext(void)
{
	UiTerm t;
	UiTermCell c;
	int base;
	UiTerm_Init(&t, 12, 10, 4, 20);
	base = UiTerm_FirstRow(&t);
	/* 分号形式: 38;5;196 = 5,0,0 -> 255,0,0; 48;2;r;g;b 同理.
	 * 颜色参数是独立主参数, 吃掉之后 1 仍要按粗体生效. */
	UiTerm_Feed(&t, (const unsigned char *)
		"\x1B[38;5;196;1mA\x1B[48;2;1;2;3mB\x1B[0m", 32);
	UiTerm_Pump(&t);
	CHECK(UiTerm_CellAt(&t, base + 3, 0, &c) && (c.content & 0xFFFF) == 'A');
	CHECK((c.fg & 0xFFFFFF) == 0xFF0000u);
	CHECK(c.content & UTA_FLAG(UTA_BOLD));
	CHECK(UiTerm_CellAt(&t, base + 3, 1, &c) && (c.content & 0xFFFF) == 'B');
	CHECK((c.bg & 0xFFFFFF) == 0x010203u);
	/* 冒号子参数形式继续可用 */
	UiTerm_Feed(&t, (const unsigned char *)"\x1B[38:5:46mC", 12);
	UiTerm_Pump(&t);
	CHECK(UiTerm_CellAt(&t, base + 3, 2, &c) && (c.content & 0xFFFF) == 'C');
	CHECK((c.fg & 0xFFFFFF) == 0x00FF00u);
	UiTerm_Shutdown(&t);
}

static void test_wide(void)
{
	UiTerm t;
	UiTermCell a, b;
	int base;
	const char *s = "\xE4\xBD\xA0";   /* 你 */
	UiTerm_Init(&t, 3, 8, 4, 20);
	base = UiTerm_FirstRow(&t);
	UiTerm_Feed(&t, (const unsigned char *)s, 3);
	UiTerm_Pump(&t);
	CHECK(UiTerm_CellAt(&t, base + 3, 0, &a));
	CHECK(UiTerm_CellAt(&t, base + 3, 1, &b));
	CHECK((a.content & 0xFFFF) == 0x4F60);
	CHECK((a.content & UTC_WIDTH_MASK) == (2u << UTC_WIDTH_SHIFT));
	CHECK((b.content & UTC_WIDTH_MASK) == 0);
	UiTerm_Shutdown(&t);
}

static void test_wide_overwrite(void)
{
	UiTerm t;
	UiTermCell a, b;
	int base;
	UiTerm_Init(&t, 14, 8, 3, 20);
	base = UiTerm_FirstRow(&t);
	/* 你 占 0-1 列; 只盖续格: 首格必须一并清掉, 否则会留半截 2 格字形 */
	UiTerm_Feed(&t, (const unsigned char *)"\xE4\xBD\xA0\x1B[3;2HZ", 10);
	UiTerm_Pump(&t);
	CHECK(UiTerm_CellAt(&t, base + 2, 0, &a));
	CHECK(UiTerm_CellAt(&t, base + 2, 1, &b));
	CHECK((a.content & 0xFFFF) == 0);
	CHECK((a.content & UTC_WIDTH_MASK) == (1u << UTC_WIDTH_SHIFT));
	CHECK((b.content & 0xFFFF) == 'Z');
	UiTerm_Shutdown(&t);
}

static void test_scrollback(void)
{
	UiTerm t;
	UiTermCell c;
	int i, count, base;
	char line[8];
	UiTerm_Init(&t, 4, 4, 3, 8);     /* cols=4, rows=3, scrollback=8, cap=11 */
	for (i = 0; i < 12; i++) {
		line[0] = (char)('a' + i);
		line[1] = '\r';
		line[2] = '\n';
		UiTerm_Feed(&t, (const unsigned char *)line, 3);
	}
	UiTerm_Pump(&t);
	count = UiTerm_LineCount(&t);
	base = UiTerm_FirstRow(&t);
	CHECK(count == 11);
	CHECK(base > 0);
	CHECK(UiTerm_CellAt(&t, base + count - 2, 0, &c) && (c.content & 0xFFFF) == 'l');
	CHECK(UiTerm_CellAt(&t, base + count - 1, 0, &c) && (c.content & 0xFFFF) == 0);
	UiTerm_Shutdown(&t);
}

static void test_resize(void)
{
	UiTerm t;
	UiTermCell c;
	int base;
	UiTerm_Init(&t, 5, 10, 4, 20);
	base = UiTerm_FirstRow(&t);
	UiTerm_Feed(&t, (const unsigned char *)"ABCD", 4);
	UiTerm_Pump(&t);
	UiTerm_Resize(&t, 6, 6);
	CHECK(t.cols == 6 && t.rows == 6);
	CHECK(UiTerm_LineCount(&t) == 6);
	base = UiTerm_FirstRow(&t);
	CHECK(UiTerm_CellAt(&t, base + 3, 3, &c) && (c.content & 0xFFFF) == 'D');
	CHECK(UiTerm_CellAt(&t, base + 3, 5, &c)
		&& (c.content & UTC_WIDTH_MASK) == (1u << UTC_WIDTH_SHIFT));
	/* 缩窄: 不能越界, 且保留前 4 列 */
	UiTerm_Resize(&t, 4, 6);
	CHECK(t.cols == 4);
	base = UiTerm_FirstRow(&t);
	CHECK(UiTerm_CellAt(&t, base + 3, 3, &c) && (c.content & 0xFFFF) == 'D');
	/* 行数变化后滚动区必须回到整屏: 旧区留在屏幕上会让整屏换行走"区内
	 * 滚动", 内容整体上移且不落 scrollback (全屏程序丢标题行). */
	UiTerm_Feed(&t, (const unsigned char *)"\x1B[1;3r", 6);
	UiTerm_Pump(&t);
	CHECK(t.regTop == 0 && t.regBot == 2);
	UiTerm_Resize(&t, 4, 5);
	CHECK(t.regTop == 0 && t.regBot == 4);
	CHECK(UiTerm_LineCount(&t) == 6);          /* 变矮不删行, 多出的落 scrollback */
	CHECK(UiTerm_CellAt(&t, base + 3, 3, &c) && (c.content & 0xFFFF) == 'D');
	UiTerm_Feed(&t, (const unsigned char *)"\x1B[5;1H\n", 8);
	UiTerm_Pump(&t);
	CHECK(UiTerm_LineCount(&t) == 7);          /* 底部换行追加行, 不是区内滚动 */
	CHECK(UiTerm_CellAt(&t, base + 3, 3, &c) && (c.content & 0xFFFF) == 'D');
	UiTerm_Shutdown(&t);
}

static void test_erase(void)
{
	UiTerm t;
	UiTermCell c;
	int base, i;
	UiTerm_Init(&t, 6, 8, 4, 20);
	base = UiTerm_FirstRow(&t);
	UiTerm_Feed(&t, (const unsigned char *)"hello", 5);
	UiTerm_Pump(&t);
	CHECK(UiTerm_CellAt(&t, base + 3, 0, &c) && (c.content & 0xFFFF) == 'h');
	UiTerm_Feed(&t, (const unsigned char *)"\x1B[2J", 4);
	UiTerm_Pump(&t);
	for (i = 0; i < 8; i++)
		CHECK(UiTerm_CellAt(&t, base + 3, i, &c) && (c.content & 0xFFFF) == 0);
	UiTerm_Shutdown(&t);
}

/* ── 全屏程序要的序列 ─────────────────────────────────────────────── */

static char g_reply[128];
static int g_replyLen;

static void on_input(const char *bytes, int len, void *user)
{
	int i;
	(void)user;
	for (i = 0; i < len && g_replyLen < 127; i++) g_reply[g_replyLen++] = bytes[i];
	g_reply[g_replyLen] = 0;
}

static void test_region(void)
{
	UiTerm t;
	UiTermCell c;
	int base;
	UiTerm_Init(&t, 7, 6, 4, 20);
	base = UiTerm_FirstRow(&t);
	UiTerm_Feed(&t, (const unsigned char *)
		"\x1B[1;1H1\x1B[2;1H2\x1B[3;1H3\x1B[4;1H4", 28);
	UiTerm_Pump(&t);
	/* 滚动区 = 第 2..3 行, 之后光标回左上 */
	UiTerm_Feed(&t, (const unsigned char *)"\x1B[2;3r\x1B[3;1H\n", 13);
	UiTerm_Pump(&t);
	/* 区底换行只滚区内: 行2 <- 行3, 行3 清空; 区外的行1/行4 不动 */
	CHECK(UiTerm_LineCount(&t) == 4);
	CHECK(UiTerm_CellAt(&t, base + 0, 0, &c) && (c.content & 0xFFFF) == '1');
	CHECK(UiTerm_CellAt(&t, base + 1, 0, &c) && (c.content & 0xFFFF) == '3');
	CHECK(UiTerm_CellAt(&t, base + 2, 0, &c) && (c.content & 0xFFFF) == 0);
	CHECK(UiTerm_CellAt(&t, base + 3, 0, &c) && (c.content & 0xFFFF) == '4');
	/* 区顶反向换行 (ESC M): 行2 <- 行3(空), 行3 <- 行2 */
	UiTerm_Feed(&t, (const unsigned char *)"\x1B[2;1H\x1BM", 8);
	UiTerm_Pump(&t);
	CHECK(UiTerm_CellAt(&t, base + 1, 0, &c) && (c.content & 0xFFFF) == 0);
	CHECK(UiTerm_CellAt(&t, base + 2, 0, &c) && (c.content & 0xFFFF) == '3');
	CHECK(UiTerm_CellAt(&t, base + 3, 0, &c) && (c.content & 0xFFFF) == '4');
	/* 删行同样不出区 */
	UiTerm_Feed(&t, (const unsigned char *)"\x1B[2;1H\x1B[M", 9);
	UiTerm_Pump(&t);
	CHECK(UiTerm_CellAt(&t, base + 1, 0, &c) && (c.content & 0xFFFF) == '3');
	CHECK(UiTerm_CellAt(&t, base + 2, 0, &c) && (c.content & 0xFFFF) == 0);
	CHECK(UiTerm_CellAt(&t, base + 3, 0, &c) && (c.content & 0xFFFF) == '4');
	UiTerm_Shutdown(&t);
}

static void test_region_cursor(void)
{
	UiTerm t;
	UiTermCell c;
	int base;
	UiTerm_Init(&t, 13, 6, 5, 20);
	base = UiTerm_FirstRow(&t);
	/* DECSTBM 要把光标归到滚动区左上角; 之后 CUU 不许越过区顶.
	 * 归屏顶或者放开区界, 全屏程序的状态行就被覆盖. */
	UiTerm_Feed(&t, (const unsigned char *)"\x1B[3;5rX\x1B[5AY", 12);
	UiTerm_Pump(&t);
	CHECK(UiTerm_CellAt(&t, base + 0, 0, &c) && (c.content & 0xFFFF) == 0);
	CHECK(UiTerm_CellAt(&t, base + 2, 0, &c) && (c.content & 0xFFFF) == 'X');
	CHECK(UiTerm_CellAt(&t, base + 2, 1, &c) && (c.content & 0xFFFF) == 'Y');
	UiTerm_Shutdown(&t);
}

static void test_acs(void)
{
	UiTerm t;
	UiTermCell c;
	int base;
	UiTerm_Init(&t, 8, 6, 4, 20);
	base = UiTerm_FirstRow(&t);
	UiTerm_Feed(&t, (const unsigned char *)"\x1B[1;1H\x1B(0lqk\x1B(BA", 18);
	UiTerm_Pump(&t);
	CHECK(UiTerm_CellAt(&t, base + 0, 0, &c) && (c.content & 0xFFFF) == 0x250C);
	CHECK(UiTerm_CellAt(&t, base + 0, 1, &c) && (c.content & 0xFFFF) == 0x2500);
	CHECK(UiTerm_CellAt(&t, base + 0, 2, &c) && (c.content & 0xFFFF) == 0x2510);
	CHECK(UiTerm_CellAt(&t, base + 0, 3, &c) && (c.content & 0xFFFF) == 'A');
	UiTerm_Shutdown(&t);
}

static void test_dsr(void)
{
	UiTerm t;
	UiTerm_Init(&t, 9, 8, 4, 20);
	UiTerm_SetInputHandler(&t, on_input, NULL);
	g_replyLen = 0;
	UiTerm_Feed(&t, (const unsigned char *)"\x1B[2;3H\x1B[6n", 10);
	UiTerm_Pump(&t);
	CHECK(g_replyLen == 6 && memcmp(g_reply, "\x1B[2;3R", 6) == 0);
	g_replyLen = 0;
	UiTerm_Feed(&t, (const unsigned char *)"\x1B[c", 3);
	UiTerm_Pump(&t);
	CHECK(g_replyLen > 0 && g_reply[0] == '\x1B' && g_reply[1] == '[');
	UiTerm_Shutdown(&t);
}

static void test_alt_screen(void)
{
	UiTerm t;
	UiTermCell c;
	UiTerm_Init(&t, 10, 6, 4, 20);
	UiTerm_Feed(&t, (const unsigned char *)"\x1B[1;1Hmain", 10);
	UiTerm_Pump(&t);
	UiTerm_Feed(&t, (const unsigned char *)"\x1B[?1049h", 8);
	UiTerm_Pump(&t);
	/* 进 alt 屏幕要先清屏 */
	CHECK(UiTerm_CellAt(&t, UiTerm_FirstRow(&t) + 0, 0, &c)
		&& (c.content & 0xFFFF) == 0);
	UiTerm_Feed(&t, (const unsigned char *)"\x1B[1;1Halt", 9);
	UiTerm_Pump(&t);
	CHECK(UiTerm_CellAt(&t, UiTerm_FirstRow(&t) + 0, 0, &c)
		&& (c.content & 0xFFFF) == 'a');
	UiTerm_Feed(&t, (const unsigned char *)"\x1B[?1049l", 8);
	UiTerm_Pump(&t);
	/* 回主屏: 原内容还在 */
	CHECK(UiTerm_CellAt(&t, UiTerm_FirstRow(&t) + 0, 0, &c)
		&& (c.content & 0xFFFF) == 'm');
	/* 在 alt 屏里收到 RIS: 必须回主屏, 否则 reset 之后的 shell 输出写进 alt */
	UiTerm_Feed(&t, (const unsigned char *)"\x1B[?1049h", 8);
	UiTerm_Pump(&t);
	UiTerm_Feed(&t, (const unsigned char *)"\x1B" "cz", 3);
	UiTerm_Pump(&t);
	CHECK(UiTerm_CellAt(&t, UiTerm_FirstRow(&t) + 3, 0, &c)
		&& (c.content & 0xFFFF) == 'z');
	UiTerm_Shutdown(&t);
}

static void test_nowrap(void)
{
	UiTerm t;
	UiTermCell c;
	int base;
	UiTerm_Init(&t, 11, 4, 3, 20);
	base = UiTerm_FirstRow(&t);
	UiTerm_Feed(&t, (const unsigned char *)"\x1B[?7lABCDE", 10);
	UiTerm_Pump(&t);
	/* 关自动换行: 末列原地覆盖, 不产生新行 */
	CHECK(UiTerm_LineCount(&t) == 3);
	CHECK(UiTerm_CellAt(&t, base + 2, 0, &c) && (c.content & 0xFFFF) == 'A');
	CHECK(UiTerm_CellAt(&t, base + 2, 3, &c) && (c.content & 0xFFFF) == 'E');
	UiTerm_Shutdown(&t);
}

/* ── 输入侧: Alt 组合键 / 队列上限 ────────────────────────────────── */

static void test_alt_keys(void)
{
	UiTerm t;
	UiContext ui;
	BYTE ks[256];

	ZeroMemory(&ui, sizeof(ui));
	UiTerm_Init(&t, 16, 10, 4, 20);
	UiTerm_SetInputHandler(&t, on_input, NULL);
	ui.focusId = t.id;
	ZeroMemory(ks, sizeof(ks));
	ks[VK_MENU] = 0x80;
	SetKeyboardState(ks);
	g_replyLen = 0;
	CHECK(UiTerm_Key(&t, &ui, 'M') == 1);
	CHECK(g_replyLen == 2 && g_reply[0] == '\x1B' && g_reply[1] == 'm');
	/* Shift+Alt: Meta 序列保持大写 */
	ks[VK_SHIFT] = 0x80;
	SetKeyboardState(ks);
	g_replyLen = 0;
	CHECK(UiTerm_Key(&t, &ui, 'M') == 1);
	CHECK(g_replyLen == 2 && g_reply[0] == '\x1B' && g_reply[1] == 'M');
	/* Alt+方向: 修饰键形式, 不受 appCursorKeys 影响 */
	ks[VK_SHIFT] = 0;
	ks[VK_MENU] = 0x80;
	SetKeyboardState(ks);
	g_replyLen = 0;
	CHECK(UiTerm_Key(&t, &ui, VK_LEFT) == 1);
	CHECK(g_replyLen == 6 && memcmp(g_reply, "\x1B[1;3D", 6) == 0);
	/* Alt+Space 留给系统菜单: 不消费 */
	g_replyLen = 0;
	CHECK(UiTerm_Key(&t, &ui, VK_SPACE) == 0 && g_replyLen == 0);
	ZeroMemory(ks, sizeof(ks));
	SetKeyboardState(ks);
	UiTerm_Shutdown(&t);
}

static void test_mouse_modes(void)
{
	UiTerm t;
	UiTerm_Init(&t, 18, 10, 4, 20);
	/* tmux/vim 常把几个模式串在一个序列里发 */
	UiTerm_Feed(&t, (const unsigned char *)"\x1B[?1000;1002;1006h",
		(int)strlen("\x1B[?1000;1002;1006h"));
	UiTerm_Pump(&t);
	CHECK(t.mouseMode == 3 && t.mouseSgr == 1);
	UiTerm_Feed(&t, (const unsigned char *)"\x1B[?1002l",
		(int)strlen("\x1B[?1002l"));
	UiTerm_Pump(&t);
	CHECK(t.mouseMode == 1);
	UiTerm_Feed(&t, (const unsigned char *)"\x1B[?1003h\x1B[?1000l\x1B[?1003l\x1B[?1006l",
		(int)strlen("\x1B[?1003h\x1B[?1000l\x1B[?1003l\x1B[?1006l"));
	UiTerm_Pump(&t);
	CHECK(t.mouseMode == 0 && t.mouseSgr == 0);
	UiTerm_Shutdown(&t);
}

static void test_mouse_events(void)
{
	UiTerm t;
	UiContext ui;
	UiRect inner = Ui_Rect(0, 0, 80, 64);
	BYTE ks[256];

	UiTerm_Init(&t, 19, 10, 4, 20);
	UiTerm_SetInputHandler(&t, on_input, NULL);
	ZeroMemory(&ui, sizeof(ui));
	ZeroMemory(ks, sizeof(ks));
	SetKeyboardState(ks);
	ui.focusId = t.id;
	t.cellW = 8.0f;
	t.lineH = 16.0f;
	t.mouseMode = 1;
	t.mouseSgr = 1;
	/* 按下 / 抬起: 坐标 1 基, 格子按 cellW/lineH 折算 */
	ui.mouseX = 20; ui.mouseY = 20;
	ui.down = t.id;
	g_replyLen = 0;
	CHECK(UiTerm_MouseEvents(&t, &ui, inner, 0) == 1);
	CHECK(g_replyLen == (int)strlen("\x1B[<0;3;2M") &&
		memcmp(g_reply, "\x1B[<0;3;2M", (size_t)g_replyLen) == 0);
	ui.down = UI_ID_NONE;
	ui.released = t.id;
	ui.mouseX = 28;
	g_replyLen = 0;
	UiTerm_MouseEvents(&t, &ui, inner, 0);
	CHECK(g_replyLen == (int)strlen("\x1B[<0;4;2m") &&
		memcmp(g_reply, "\x1B[<0;4;2m", (size_t)g_replyLen) == 0);
	/* 同一帧按下又抬起: 配对补发, 状态不能停在按下 */
	ui.down = t.id;
	g_replyLen = 0;
	UiTerm_MouseEvents(&t, &ui, inner, 0);
	CHECK(g_replyLen == (int)strlen("\x1B[<0;4;2M\x1B[<0;4;2m") &&
		memcmp(g_reply, "\x1B[<0;4;2M\x1B[<0;4;2m",
			(size_t)g_replyLen) == 0);
	CHECK(t.mouseBtnDown == 0);
	ui.down = UI_ID_NONE;
	ui.released = UI_ID_NONE;
	/* 1002: 按住拖动带 32 标志 */
	t.mouseMode = 2;
	ui.mouseX = 20;
	ui.down = t.id;
	UiTerm_MouseEvents(&t, &ui, inner, 0);
	ui.down = UI_ID_NONE;
	ui.mouseDown = 1;
	ui.mouseX = 36;
	g_replyLen = 0;
	UiTerm_MouseEvents(&t, &ui, inner, 0);
	CHECK(g_replyLen == (int)strlen("\x1B[<32;5;2M") &&
		memcmp(g_reply, "\x1B[<32;5;2M", (size_t)g_replyLen) == 0);
	/* 未移动不重复上报 */
	g_replyLen = 0;
	UiTerm_MouseEvents(&t, &ui, inner, 0);
	CHECK(g_replyLen == 0);
	ui.released = t.id;
	ui.mouseDown = 0;
	UiTerm_MouseEvents(&t, &ui, inner, 0);
	ui.released = UI_ID_NONE;
	/* 1003: 无按键移动, 键值 3 */
	t.mouseMode = 4;
	ui.mouseX = 44;
	g_replyLen = 0;
	UiTerm_MouseEvents(&t, &ui, inner, 0);
	CHECK(g_replyLen == (int)strlen("\x1B[<35;6;2M") &&
		memcmp(g_reply, "\x1B[<35;6;2M", (size_t)g_replyLen) == 0);
	/* X10 编码: 坐标各 +32, 无扩展 */
	t.mouseMode = 1;
	t.mouseSgr = 0;
	ui.mouseX = 20;
	ui.down = t.id;
	g_replyLen = 0;
	UiTerm_MouseEvents(&t, &ui, inner, 0);
	CHECK(g_replyLen == 6 && memcmp(g_reply, "\x1B[M\x20\x23\x22", 6) == 0);
	ui.down = UI_ID_NONE;
	/* Shift 让位给本地选区; 关模式同理 */
	ks[VK_SHIFT] = 0x80;
	SetKeyboardState(ks);
	g_replyLen = 0;
	CHECK(UiTerm_MouseEvents(&t, &ui, inner, 0) == 0 && g_replyLen == 0);
	ZeroMemory(ks, sizeof(ks));
	SetKeyboardState(ks);
	t.mouseMode = 0;
	CHECK(UiTerm_MouseEvents(&t, &ui, inner, 0) == 0);
	UiTerm_Shutdown(&t);
}

static unsigned char g_bulk[128 * 1024];

static void test_feed_cap(void)
{
	UiTerm t;
	int i;
	UiTerm_Init(&t, 17, 10, 4, 20);
	for (i = 0; i < (int)sizeof(g_bulk); i++)
		g_bulk[i] = (unsigned char)('a' + i % 26);
	/* 32 块正好顶满 4 MiB; 之后整块丢弃, 队列不得继续膨胀 */
	for (i = 0; i < 40; i++) UiTerm_Feed(&t, g_bulk, (int)sizeof(g_bulk));
	CHECK(t.feedLen == 4 * 1024 * 1024);
	UiTerm_Pump(&t);
	CHECK(t.feedLen == 4 * 1024 * 1024 - 65536);
	UiTerm_Shutdown(&t);
}

void __stdcall startup(void)
{
	static char buf[96];
	test_vt_basic();
	test_vt_params();
	test_vt_stream();
	test_vt_recover();
	test_vt_utf8();
	test_grid();
	test_sgr();
	test_sgr_ext();
	test_wide();
	test_wide_overwrite();
	test_scrollback();
	test_resize();
	test_erase();
	test_region();
	test_region_cursor();
	test_acs();
	test_dsr();
	test_alt_screen();
	test_nowrap();
	test_alt_keys();
	test_mouse_modes();
	test_mouse_events();
	test_feed_cap();
	sprintf(buf, "terminal: %d passed, %d failed\n", g_pass, g_fail);
	out_(buf);
	ExitProcess(g_fail ? 1u : 0u);
}
