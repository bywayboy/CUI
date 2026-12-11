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
	test_wide();
	test_scrollback();
	test_resize();
	test_erase();
	sprintf(buf, "terminal: %d passed, %d failed\n", g_pass, g_fail);
	out_(buf);
	ExitProcess(g_fail ? 1u : 0u);
}
