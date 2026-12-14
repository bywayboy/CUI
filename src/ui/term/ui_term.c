/*
 * ui_term.c - 固定字符网格终端控件
 *
 * 行模型: 环形数组 + 绝对行号 (base / count / cursorAbs).
 * 渲染: 逐 cell 把字形钉在 col*cellW 上, 不依赖字体 advance, 不会累积漂移.
 * 只依赖 Gfx / UiScrollView / UiIme, 不接触进程或 socket.
 */
#include <windows.h>
#include "ui/term/ui_term.h"
#include "ui/ui_paint.h"
#include "ui/ui_widgets.h"

#define CELL_SLOTS 3

/* ── 内存小工具 (0CRT: 只用 GetProcessHeap) ───────────────────────── */

static void *term_mem(void *p, SIZE_T cb)
{
	if (cb == 0) { if (p) HeapFree(GetProcessHeap(), 0, p); return NULL; }
	if (p) return HeapReAlloc(GetProcessHeap(), 0, p, cb);
	return HeapAlloc(GetProcessHeap(), 0, cb);
}

static int term_strlen(const char *s)
{
	int n = 0;
	while (s && s[n]) n++;
	return n;
}

static void term_bytes(void *dst, const void *src, int n)
{
	if (n > 0) CopyMemory(dst, src, (SIZE_T)n);
}

/* ── 行 ───────────────────────────────────────────────────────────── */

static TermLine *line_new(int cols)
{
	TermLine *ln;
	int c;
	if (cols <= 0) return NULL;
	ln = (TermLine *)term_mem(NULL, sizeof(TermLine));
	if (!ln) return NULL;
	ln->cell = (uint32_t *)term_mem(NULL, (SIZE_T)cols * CELL_SLOTS * sizeof(uint32_t));
	if (!ln->cell) { term_mem(ln, 0); return NULL; }
	for (c = 0; c < cols; c++) {
		ln->cell[c * CELL_SLOTS] = 1u << UTC_WIDTH_SHIFT;   /* 空 cell 占 1 列 */
		ln->cell[c * CELL_SLOTS + 1] = 0;
		ln->cell[c * CELL_SLOTS + 2] = 0;
	}
	ln->cols = cols;
	ln->dirty = 1;
	ln->wrapped = 0;
	return ln;
}

static void line_free(TermLine *ln)
{
	if (!ln) return;
	term_mem(ln->cell, 0);
	term_mem(ln, 0);
}

/* 改列数: 新建一块再逐 cell 搬, 不做原地 realloc.
 * 原地扩容/缩容后再按旧列数回写, 是上一版越界写坏堆的根源. */
static int line_resize(TermLine *ln, int cols)
{
	uint32_t *p;
	int c, n;
	if (!ln || cols <= 0) return 0;
	if (ln->cols == cols) return 1;
	p = (uint32_t *)term_mem(NULL, (SIZE_T)cols * CELL_SLOTS * sizeof(uint32_t));
	if (!p) return 0;
	n = ln->cols < cols ? ln->cols : cols;
	for (c = 0; c < cols; c++) {
		if (c < n) {
			p[c * CELL_SLOTS] = ln->cell[c * CELL_SLOTS];
			p[c * CELL_SLOTS + 1] = ln->cell[c * CELL_SLOTS + 1];
			p[c * CELL_SLOTS + 2] = ln->cell[c * CELL_SLOTS + 2];
		} else {
			p[c * CELL_SLOTS] = 1u << UTC_WIDTH_SHIFT;
			p[c * CELL_SLOTS + 1] = 0;
			p[c * CELL_SLOTS + 2] = 0;
		}
	}
	if (n == cols && (p[(cols - 1) * CELL_SLOTS] & UTC_WIDTH_MASK)
		== (2u << UTC_WIDTH_SHIFT))
		p[(cols - 1) * CELL_SLOTS] = 1u << UTC_WIDTH_SHIFT;
	term_mem(ln->cell, 0);
	ln->cell = p;
	ln->cols = cols;
	ln->dirty = 1;
	return 1;
}

static void line_copy(TermLine *dst, const TermLine *src)
{
	int n;
	if (!dst || !src) return;
	n = dst->cols < src->cols ? dst->cols : src->cols;
	CopyMemory(dst->cell, src->cell, (SIZE_T)n * CELL_SLOTS * sizeof(uint32_t));
	dst->dirty = 1;
	dst->wrapped = src->wrapped;
}

/* ── 行缓冲 ───────────────────────────────────────────────────────── */

static TermLine *buf_at(const TermBuf *b, int abs)
{
	int i;
	if (!b || !b->lines || b->count <= 0) return NULL;
	if (abs < b->base || abs >= b->base + b->count) return NULL;
	i = abs - b->base;
	return b->lines[(b->head + i) % b->cap];
}

static TermLine *buf_cursor(const TermBuf *b)
{
	return b ? buf_at(b, b->cursorAbs) : NULL;
}

static void buf_init(TermBuf *b, int cap, int cols, int rows)
{
	int i;
	ZeroMemory(b, sizeof(*b));
	if (cap < rows) cap = rows;
	if (cap < 1) cap = 1;
	b->cap = cap;
	b->lines = (TermLine **)term_mem(NULL, (SIZE_T)cap * sizeof(TermLine *));
	if (!b->lines) { b->cap = 0; return; }
	for (i = 0; i < cap; i++) b->lines[i] = NULL;
	for (i = 0; i < rows; i++) {
		TermLine *ln = line_new(cols);
		if (!ln) break;
		b->lines[b->count++] = ln;
	}
	b->base = 0;
	b->cursorAbs = b->count > 0 ? b->count - 1 : 0;
	b->cursorCol = 0;
}

static void buf_shutdown(TermBuf *b)
{
	int i;
	if (!b || !b->lines) return;
	for (i = 0; i < b->count; i++)
		line_free(b->lines[(b->head + i) % b->cap]);
	term_mem(b->lines, 0);
	ZeroMemory(b, sizeof(*b));
}

/* 追加一行; 满时淘汰最旧行并把 base 前移. 返回新行绝对号, -1 = 失败. */
static int buf_append(TermBuf *b, int cols)
{
	TermLine *ln;
	if (!b || !b->lines || b->cap <= 0) return -1;
	if (b->count >= b->cap) {
		if (b->count <= 1) return -1;
		line_free(b->lines[b->head]);
		b->lines[b->head] = NULL;
		b->head = (b->head + 1) % b->cap;
		b->base++;
		b->count--;
	}
	ln = line_new(cols);
	if (!ln) return -1;
	b->lines[(b->head + b->count) % b->cap] = ln;
	b->count++;
	return b->base + b->count - 1;
}

/* 扩容指针数组 (只增不减), 环形顺序线性化到 head=0.
 * 缩行数时不能只改 rows 就完: 旧行要留在 scrollback 里, 容量不够就得丢, 所以
 * 变高时先把容量补上, 新行才不会被误当成"满了"而把历史行挤出去. */
static int buf_reserve(TermBuf *b, int cap)
{
	TermLine **p;
	int i;
	if (!b || !b->lines || cap <= b->cap) return 1;
	p = (TermLine **)term_mem(NULL, (SIZE_T)cap * sizeof(TermLine *));
	if (!p) return 0;
	for (i = 0; i < cap; i++) p[i] = NULL;
	for (i = 0; i < b->count; i++) p[i] = b->lines[(b->head + i) % b->cap];
	term_mem(b->lines, 0);
	b->lines = p;
	b->cap = cap;
	b->head = 0;
	return 1;
}

static void buf_clamp_cursor(TermBuf *b)
{
	int last;
	if (!b || !b->lines || b->count <= 0) return;
	last = b->base + b->count - 1;
	if (b->cursorAbs > last) b->cursorAbs = last;
	if (b->cursorAbs < b->base) b->cursorAbs = b->base;
	if (b->savedAbs > last) b->savedAbs = last;
	if (b->savedAbs < b->base) b->savedAbs = b->base;
	b->wrapPending = 0;
}

/* 只保留最后一屏, 丢弃 scrollback. */
static void buf_drop_scrollback(UiTerm *t)
{
	TermBuf *b = t->buf;
	int keep = t->rows;
	if (!b || !b->lines) return;
	if (keep < 1) keep = 1;
	while (b->count > keep) {
		int idx = b->head;
		line_free(b->lines[idx]);
		b->lines[idx] = NULL;
		b->head = (b->head + 1) % b->cap;
		b->base++;
		b->count--;
	}
	if (b->cursorAbs < b->base) b->cursorAbs = b->base;
}

/* ── 网格写入 ─────────────────────────────────────────────────────── */

/* 清掉 col 所在宽字符的整对 cell (保留属性/底色).
 * 只盖一半会留下半截 2 格字形压住新写的字; 续格单独留着还会被当字符再画一次. */
static void term_wide_cell_blank(TermLine *ln, int col)
{
	uint32_t *d;
	if (!ln || col < 0 || col >= ln->cols) return;
	d = &ln->cell[col * CELL_SLOTS];
	d[0] = (d[0] & ~(UTC_CHAR_MASK | UTC_WIDTH_MASK)) | (1u << UTC_WIDTH_SHIFT);
}

static void term_erase_wide(TermLine *ln, int col)
{
	uint32_t d0;
	int w;
	if (!ln || col < 0 || col >= ln->cols) return;
	d0 = ln->cell[col * CELL_SLOTS];
	w = (int)((d0 & UTC_WIDTH_MASK) >> UTC_WIDTH_SHIFT);
	if (w == 2) {
		term_wide_cell_blank(ln, col);
		if (col + 1 < ln->cols
			&& (ln->cell[(col + 1) * CELL_SLOTS] & UTC_WIDTH_MASK) == 0)
			term_wide_cell_blank(ln, col + 1);
	} else if (w == 0) {
		term_wide_cell_blank(ln, col);
		if (col > 0
			&& (ln->cell[(col - 1) * CELL_SLOTS] & UTC_WIDTH_MASK)
				== (2u << UTC_WIDTH_SHIFT))
			term_wide_cell_blank(ln, col - 1);
	}
	ln->dirty = 1;
}

static void term_put_narrow(UiTerm *t, unsigned short ch)
{
	TermBuf *b = t->buf;
	TermLine *ln = buf_cursor(b);
	uint32_t *d;
	if (!ln || b->cursorCol < 0 || b->cursorCol >= ln->cols) return;
	term_erase_wide(ln, b->cursorCol);
	d = &ln->cell[b->cursorCol * CELL_SLOTS];
	d[0] = (uint32_t)ch | (1u << UTC_WIDTH_SHIFT) | t->curAttr;
	d[1] = t->curFg;
	d[2] = t->curBg;
	ln->dirty = 1;
	b->cursorCol++;
}

static void term_put_wide(UiTerm *t, unsigned short hi, unsigned short lo)
{
	TermBuf *b = t->buf;
	TermLine *ln = buf_cursor(b);
	uint32_t *d;
	int c = b->cursorCol;
	if (!ln || c < 0 || c + 1 >= ln->cols) return;
	term_erase_wide(ln, c);
	term_erase_wide(ln, c + 1);
	d = &ln->cell[c * CELL_SLOTS];
	d[0] = (uint32_t)hi | (2u << UTC_WIDTH_SHIFT) | t->curAttr;
	d[1] = t->curFg;
	d[2] = t->curBg;
	d = &ln->cell[(c + 1) * CELL_SLOTS];
	d[0] = (uint32_t)lo | t->curAttr;          /* 续 cell: 列宽 0 */
	d[1] = t->curFg;
	d[2] = t->curBg;
	ln->dirty = 1;
	b->cursorCol = c + 2;
}

static void term_blank_cell(UiTerm *t, int absRow, int col)
{
	TermLine *ln = buf_at(t->buf, absRow);
	uint32_t *d;
	if (!ln || col < 0 || col >= ln->cols) return;
	term_erase_wide(ln, col);
	d = &ln->cell[col * CELL_SLOTS];
	d[0] = (1u << UTC_WIDTH_SHIFT) | t->curAttr;
	d[1] = t->curFg;
	d[2] = t->curBg;
	ln->dirty = 1;
}

static void term_scroll_up(UiTerm *t, int topAbs, int botAbs, int n);
static void term_scroll_down(UiTerm *t, int topAbs, int botAbs, int n);
static int term_top_abs(const TermBuf *b, int rows);

static void term_lf(UiTerm *t, int wrapped)
{
	TermBuf *b = t->buf;
	int top, regTop, regBot, bottom, na;
	if (!b) return;
	top = term_top_abs(b, t->rows);
	regTop = top + t->regTop;
	regBot = top + t->regBot;
	bottom = b->base + b->count - 1;
	if (regBot > bottom) regBot = bottom;
	if (b->cursorAbs >= regTop && b->cursorAbs <= regBot) {
		if (b->cursorAbs < regBot) {
			b->cursorAbs++;
		} else if (regTop == top && regBot == bottom && b == &t->main) {
			/* 整屏滚动: 追加一行, 顶行自然落进 scrollback */
			na = buf_append(b, t->cols);
			if (na < 0) return;
			b->cursorAbs = na;
		} else {
			term_scroll_up(t, regTop, regBot, 1);
		}
	} else if (b->cursorAbs < bottom) {
		b->cursorAbs++;
	} else {
		na = buf_append(b, t->cols);
		if (na < 0) return;
		b->cursorAbs = na;
	}
	if (wrapped) {
		TermLine *ln = buf_at(b, b->cursorAbs);
		if (ln) ln->wrapped = 1;
	}
}

static void term_cr(UiTerm *t)
{
	if (!t->buf) return;
	t->buf->cursorCol = 0;
	t->buf->wrapPending = 0;
}

static void term_tab(UiTerm *t)
{
	TermBuf *b = t->buf;
	int x;
	if (!b) return;
	x = (b->cursorCol / 8 + 1) * 8;
	if (x >= t->cols) x = t->cols - 1;
	b->cursorCol = x;
	b->wrapPending = 0;
}

static void term_erase_line(UiTerm *t, int absRow, int from, int to)
{
	TermLine *ln = buf_at(t->buf, absRow);
	int i;
	if (!ln) return;
	if (from < 0) from = 0;
	if (to > ln->cols) to = ln->cols;
	if (from < to) {
		/* 擦除区间切在宽字符中间时, 区间外的另一半也得清: 留着会画到擦掉的位置.
		 * to 处只清"首格在区内"的续格, 整个在区外的宽字符不能碰. */
		term_erase_wide(ln, from);
		if (to > 0 && to < ln->cols
			&& (ln->cell[to * CELL_SLOTS] & UTC_WIDTH_MASK) == 0
			&& (ln->cell[(to - 1) * CELL_SLOTS] & UTC_WIDTH_MASK)
				== (2u << UTC_WIDTH_SHIFT))
			term_wide_cell_blank(ln, to);
	}
	for (i = from; i < to; i++) {
		uint32_t *d = &ln->cell[i * CELL_SLOTS];
		d[0] = (1u << UTC_WIDTH_SHIFT) | t->curAttr;
		d[1] = t->curFg;
		d[2] = t->curBg;
	}
	ln->dirty = 1;
}

/* 区域内滚动: 只搬行内容, 不增删行, 所以不会把内容挤进 scrollback. */
static void term_scroll_up(UiTerm *t, int topAbs, int botAbs, int n)
{
	TermBuf *b = t->buf;
	int i, k;
	if (!b || n <= 0 || botAbs <= topAbs) return;
	if (n > botAbs - topAbs + 1) n = botAbs - topAbs + 1;
	for (i = topAbs; i + n <= botAbs; i++) {
		TermLine *dst = buf_at(b, i), *src = buf_at(b, i + n);
		if (dst && src) line_copy(dst, src);
	}
	for (k = botAbs - n + 1; k <= botAbs; k++)
		term_erase_line(t, k, 0, t->cols);
}

static void term_scroll_down(UiTerm *t, int topAbs, int botAbs, int n)
{
	TermBuf *b = t->buf;
	int i, k;
	if (!b || n <= 0 || botAbs <= topAbs) return;
	if (n > botAbs - topAbs + 1) n = botAbs - topAbs + 1;
	for (i = botAbs; i - n >= topAbs; i--) {
		TermLine *dst = buf_at(b, i), *src = buf_at(b, i - n);
		if (dst && src) line_copy(dst, src);
	}
	for (k = topAbs; k < topAbs + n; k++)
		term_erase_line(t, k, 0, t->cols);
}

static void term_erase_display(UiTerm *t, int mode)
{
	TermBuf *b = t->buf;
	int i, top, last;
	if (!b) return;
	if (mode == 3) { buf_drop_scrollback(t); return; }
	/* 只擦可见屏幕: 擦整块缓冲会把 scrollback 一起清掉, 与 xterm 不符 */
	top = term_top_abs(b, t->rows);
	last = b->base + b->count - 1;
	if (mode == 2) {
		for (i = top; i <= last; i++)
			term_erase_line(t, i, 0, t->cols);
		return;
	}
	if (mode == 0) {
		term_erase_line(t, b->cursorAbs, b->cursorCol, t->cols);
		for (i = b->cursorAbs + 1; i <= last; i++)
			term_erase_line(t, i, 0, t->cols);
	} else if (mode == 1) {
		for (i = top; i < b->cursorAbs; i++)
			term_erase_line(t, i, 0, t->cols);
		term_erase_line(t, b->cursorAbs, 0, b->cursorCol + 1);
	}
}

/* ── SGR / 调色板 ─────────────────────────────────────────────────── */

static const uint32_t kAnsi16[16] = {
	0xFF000000u, 0xFFB00035u, 0xFF328C38u, 0xFFB8860Bu,
	0xFF2A5DBCu, 0xFF833C9Eu, 0xFF2A9D9Du, 0xFFC0C0C0u,
	0xFF666666u, 0xFFF0556Au, 0xFF6ABE6Au, 0xFFE8C86Au,
	0xFF6E9CE8u, 0xFFC486D8u, 0xFF6ED6D6u, 0xFFFFFFFFu
};

static uint32_t palette256(int n)
{
	int r, g, b;
	if (n < 0 || n > 255) return kAnsi16[7];
	if (n < 16) return kAnsi16[n];
	if (n < 232) {
		n -= 16;
		r = n / 36; n %= 36;
		g = n / 6; b = n % 6;
		return Ui_ColorRGB(r ? r * 40 + 55 : 0, g ? g * 40 + 55 : 0,
			b ? b * 40 + 55 : 0);
	}
	n = (n - 232) * 10 + 8;
	return Ui_ColorRGB(n, n, n);
}

static void term_sgr(UiTerm *t, const TermVtParams *p)
{
	int i, v;
	for (i = 0; i < p->n; i++) {
		v = TermVt_Param(p, i, 0);
		switch (v) {
		case 0: t->curFg = t->defFg; t->curBg = t->defBg; t->curAttr = 0; break;
		case 1: t->curAttr |= UTA_FLAG(UTA_BOLD); break;
		case 2: t->curAttr |= UTA_FLAG(UTA_DIM); break;
		case 3: t->curAttr |= UTA_FLAG(UTA_ITALIC); break;
		case 4: t->curAttr |= UTA_FLAG(UTA_UNDER); break;
		case 5: case 6: t->curAttr |= UTA_FLAG(UTA_BLINK); break;
		case 7: t->curAttr |= UTA_FLAG(UTA_REVERSE); break;
		case 8: t->curAttr |= UTA_FLAG(UTA_CONCEAL); break;
		case 22: t->curAttr &= ~(UTA_FLAG(UTA_BOLD) | UTA_FLAG(UTA_DIM)); break;
		case 23: t->curAttr &= ~UTA_FLAG(UTA_ITALIC); break;
		case 24: t->curAttr &= ~UTA_FLAG(UTA_UNDER); break;
		case 25: t->curAttr &= ~UTA_FLAG(UTA_BLINK); break;
		case 27: t->curAttr &= ~UTA_FLAG(UTA_REVERSE); break;
		case 28: t->curAttr &= ~UTA_FLAG(UTA_CONCEAL); break;
		case 39: t->curFg = t->defFg; break;
		case 49: t->curBg = t->defBg; break;
		case 38: case 48: {
			int mode = TermVt_Sub(p, i, 0, -1);
			uint32_t c;
			if (mode == 5) {
				c = palette256(TermVt_Sub(p, i, 1, 0));
			} else if (mode == 2) {
				c = Ui_ColorRGB(TermVt_Sub(p, i, 1, 0),
					TermVt_Sub(p, i, 2, 0), TermVt_Sub(p, i, 3, 0));
			} else if (i + 1 < p->n) {
				/* xterm 主流写法是分号: 38;5;n / 38;2;r;g;b, 颜色是独立
				 * 主参数. 不往后吃掉它们的话 5/196 会被当普通 SGR 处理,
				 * TERM=xterm-256color 下 git/ls/htop 的彩色全部失效. */
				int m2 = TermVt_Param(p, i + 1, -1);
				if (m2 == 5 && i + 2 < p->n) {
					c = palette256(TermVt_Param(p, i + 2, 0));
					i += 2;
				} else if (m2 == 2 && i + 4 < p->n) {
					c = Ui_ColorRGB(TermVt_Param(p, i + 2, 0),
						TermVt_Param(p, i + 3, 0),
						TermVt_Param(p, i + 4, 0));
					i += 4;
				} else continue;
			} else continue;
			if (v == 38) t->curFg = c; else t->curBg = c;
			break;
		}
		default:
			if (v >= 30 && v <= 37) t->curFg = kAnsi16[v - 30];
			else if (v >= 90 && v <= 97) t->curFg = kAnsi16[v - 90 + 8];
			else if (v >= 40 && v <= 47) t->curBg = kAnsi16[v - 40];
			else if (v >= 100 && v <= 107) t->curBg = kAnsi16[v - 100 + 8];
			break;
		}
	}
}

/* ── VT sink ──────────────────────────────────────────────────────── */

static int term_width(unsigned short ch)
{
	if ((ch >= 0x1100 && ch <= 0x115F) || ch == 0x2329 || ch == 0x232A ||
		(ch >= 0x2E80 && ch <= 0xA4CF && ch != 0x303F) ||
		(ch >= 0xAC00 && ch <= 0xD7A3) ||
		(ch >= 0xF900 && ch <= 0xFAFF) ||
		(ch >= 0xFE10 && ch <= 0xFE19) ||
		(ch >= 0xFE30 && ch <= 0xFE6F) ||
		(ch >= 0xFF00 && ch <= 0xFF60) ||
		(ch >= 0xFFE0 && ch <= 0xFFE6)) return 2;
	return 1;
}

static void term_send(UiTerm *t, const char *s, int n);

/* DEC 特殊图形 (ESC ( 0): ncurses 的边框全靠它, 不映射就是一屏乱字母 */
static unsigned short term_acs(unsigned short ch)
{
	switch (ch) {
	case '`': return 0x25C6;   /* ◆ */
	case 'a': return 0x2592;   /* ▒ */
	case 'f': return 0x00B0;   /* ° */
	case 'g': return 0x00B1;   /* ± */
	case 'j': return 0x2518;   /* ┘ */
	case 'k': return 0x2510;   /* ┐ */
	case 'l': return 0x250C;   /* ┌ */
	case 'm': return 0x2514;   /* └ */
	case 'n': return 0x253C;   /* ┼ */
	case 'o': return 0x23BA;   /* ⎺ */
	case 'p': return 0x23BB;   /* ⎻ */
	case 'q': return 0x2500;   /* ─ */
	case 'r': return 0x23BC;   /* ⎼ */
	case 's': return 0x23BD;   /* ⎽ */
	case 't': return 0x251C;   /* ├ */
	case 'u': return 0x2524;   /* ┤ */
	case 'v': return 0x2534;   /* ┴ */
	case 'w': return 0x252C;   /* ┬ */
	case 'x': return 0x2502;   /* │ */
	case 'y': return 0x2264;   /* ≤ */
	case 'z': return 0x2265;   /* ≥ */
	case '{': return 0x03C0;   /* π */
	case '|': return 0x2260;   /* ≠ */
	case '}': return 0x00A3;   /* £ */
	case '~': return 0x00B7;   /* · */
	default: return ch;
	}
}

static void sink_print(void *user, const unsigned short *chars, int len)
{
	UiTerm *t = (UiTerm *)user;
	TermBuf *b = t->buf;
	int i;
	if (!b) return;
	for (i = 0; i < len; i++) {
		unsigned short ch = chars[i];
		int wide = 0;
		unsigned short lo = 0;
		if (ch >= 0xD800 && ch <= 0xDBFF && i + 1 < len &&
			chars[i + 1] >= 0xDC00 && chars[i + 1] <= 0xDFFF) {
			wide = 1;
			lo = chars[++i];
		} else if (term_width(ch) == 2) {
			wide = 1;
		}
		if (!wide && (t->charsetShift ? t->charsetG1 : t->charsetG0))
			ch = term_acs(ch);
		if (b->wrapPending) {
			term_lf(t, 1);
			b->cursorCol = 0;
			b->wrapPending = 0;
		}
		if (wide && b->cursorCol + 2 > t->cols) {
			if (b->cursorCol < t->cols) term_blank_cell(t, b->cursorAbs, b->cursorCol);
			term_lf(t, 0);
			b->cursorCol = 0;
		}
		if (wide) term_put_wide(t, ch, lo);
		else term_put_narrow(t, ch);
		if (b->cursorCol >= t->cols) {
			/* 关掉自动换行 (CSI ?7l) 时停在末列原地覆盖 */
			if (t->autowrap) {
				b->cursorCol = t->cols;
				b->wrapPending = 1;
			} else {
				b->cursorCol = t->cols - 1;
			}
		}
	}
}

static void sink_execute(void *user, unsigned char c)
{
	UiTerm *t = (UiTerm *)user;
	if (!t->buf) return;
	switch (c) {
	case 0x08: if (t->buf->cursorCol > 0) t->buf->cursorCol--; t->buf->wrapPending = 0; break;
	case 0x09: term_tab(t); break;
	case 0x0A: case 0x0B: case 0x0C: term_lf(t, 0); break;
	case 0x0D: term_cr(t); break;
	case 0x0E: t->charsetShift = 1; break;   /* SO: 切到 G1 */
	case 0x0F: t->charsetShift = 0; break;   /* SI: 回到 G0 */
	default: break;
	}
}

static void sink_esc(void *user, unsigned int ident)
{
	UiTerm *t = (UiTerm *)user;
	TermBuf *b = t->buf;
	unsigned int pre = ident >> 8;
	int c = ident & 0xFF;
	if (!b) return;
	/* 字符集指定: ESC ( 0 / ESC ( B (G0), ESC ) 0 / ESC ) B (G1) */
	if (pre == '(' || pre == ')') {
		int v = (c == '0') ? 1 : 0;
		if (pre == '(') t->charsetG0 = v;
		else t->charsetG1 = v;
		return;
	}
	switch (c) {
	case 'c':
		t->curFg = t->defFg; t->curBg = t->defBg; t->curAttr = 0;
		t->regTop = 0; t->regBot = t->rows - 1;
		t->charsetG0 = t->charsetG1 = t->charsetShift = 0;
		t->cursorVisible = 1; t->appCursorKeys = 0;
		t->autowrap = 1; t->bracketedPaste = 0;
		/* RIS 连屏幕模式一起回主屏: 停在 alt 屏时, shell 的 reset 之后
		 * 提示符会写进没有 scrollback 的 alt 屏 */
		if (t->buf != &t->main) { t->buf = &t->main; b = t->buf; }
		b->savedAbs = b->savedCol = 0;
		b->wrapPending = 0;
		term_erase_display(t, 2);
		b->cursorAbs = b->base + b->count - 1;
		if (b->cursorAbs < b->base) b->cursorAbs = b->base;
		term_cr(t);
		break;
	case '7': b->savedAbs = b->cursorAbs; b->savedCol = b->cursorCol; break;
	case '8': {
		int t8 = term_top_abs(b, t->rows);
		int l8 = b->base + b->count - 1;
		b->cursorAbs = b->savedAbs;
		b->cursorCol = b->savedCol;
		if (b->cursorAbs < t8) b->cursorAbs = t8;
		if (b->cursorAbs > l8) b->cursorAbs = l8;
		if (b->cursorCol < 0) b->cursorCol = 0;
		if (b->cursorCol >= t->cols) b->cursorCol = t->cols - 1;
		b->wrapPending = 0;
		break;
	}
	case 'D': term_lf(t, 0); break;
	case 'E': term_lf(t, 0); term_cr(t); break;   /* NEL */
	case 'M': {
		int top = term_top_abs(b, t->rows);
		int regTop = top + t->regTop, regBot = top + t->regBot;
		if (regBot > b->base + b->count - 1) regBot = b->base + b->count - 1;
		if (b->cursorAbs >= regTop && b->cursorAbs <= regBot) {
			if (b->cursorAbs > regTop) b->cursorAbs--;
			else term_scroll_down(t, regTop, regBot, 1);
		} else if (b->cursorAbs > top) {
			b->cursorAbs--;
		}
		b->wrapPending = 0;
		break;
	}
	default: break;
	}
}

static void set_alt_screen(UiTerm *t, int on, int clearAlt)
{
	TermBuf *want = on ? &t->alt : &t->main;
	int i, last;
	if (t->buf == want) return;
	t->buf = want;
	/* 新屏幕按整屏滚动区起步: ncurses 进 alt 后会自己设区, 但先按整屏才安全 */
	t->regTop = 0;
	t->regBot = t->rows - 1;
	if (clearAlt) {
		last = want->base + want->count - 1;
		for (i = want->base; i <= last; i++)
			term_erase_line(t, i, 0, t->cols);
		want->cursorAbs = term_top_abs(want, t->rows);
		want->cursorCol = 0;
		want->wrapPending = 0;
	}
	t->needBottom = 1;
	t->follow = 1;
}

static int term_top_abs(const TermBuf *b, int rows)
{
	int top = b->base + b->count - rows;
	if (top < b->base) top = b->base;
	return top;
}

static int term_put_num(char *buf, int v)
{
	char tmp[12];
	int n = 0, i, k = 0;
	if (v < 0) v = 0;
	do { tmp[n++] = (char)('0' + v % 10); v /= 10; } while (v > 0);
	for (i = n - 1; i >= 0; i--) buf[k++] = tmp[i];
	return k;
}

static void sink_csi(void *user, unsigned int ident, const TermVtParams *p)
{
	UiTerm *t = (UiTerm *)user;
	TermBuf *b = t->buf;
	int c = ident & 0xFF;
	int a = TermVt_Param(p, 0, 0);
	int n = TermVt_Param(p, 1, 0);
	int i, top, last, regTop, regBot;
	if (!b) return;
	top = term_top_abs(b, t->rows);
	last = b->base + b->count - 1;
	regTop = top + t->regTop;
	regBot = top + t->regBot;
	if (regBot > last) regBot = last;
	switch (c) {
	case 'A': case 'F': {          /* CUU / CPL: 区内的不许越过区顶 */
		int lim = (b->cursorAbs >= regTop) ? regTop : top;
		b->cursorAbs -= a ? a : 1;
		if (b->cursorAbs < lim) b->cursorAbs = lim;
		if (c == 'F') term_cr(t);
		else b->wrapPending = 0;
		break;
	}
	case 'B': case 'E': {          /* CUD / CNL: 区内的不许越过区底 */
		int lim = (b->cursorAbs <= regBot) ? regBot : last;
		b->cursorAbs += a ? a : 1;
		if (b->cursorAbs > lim) b->cursorAbs = lim;
		if (c == 'E') term_cr(t);
		else b->wrapPending = 0;
		break;
	}
	case 'C':
		b->cursorCol += a ? a : 1;
		if (b->cursorCol >= t->cols) b->cursorCol = t->cols - 1;
		b->wrapPending = 0;
		break;
	case 'D':
		b->cursorCol -= a ? a : 1;
		if (b->cursorCol < 0) b->cursorCol = 0;
		b->wrapPending = 0;
		break;
	case 'G': case '`':
		b->cursorCol = (a ? a : 1) - 1;
		if (b->cursorCol < 0) b->cursorCol = 0;
		if (b->cursorCol >= t->cols) b->cursorCol = t->cols - 1;
		b->wrapPending = 0;
		break;
	case 'H': case 'f':
		b->cursorAbs = top + (a ? a : 1) - 1;
		if (b->cursorAbs < b->base) b->cursorAbs = b->base;
		if (b->cursorAbs > last) b->cursorAbs = last;
		b->cursorCol = (n ? n : 1) - 1;
		if (b->cursorCol < 0) b->cursorCol = 0;
		if (b->cursorCol >= t->cols) b->cursorCol = t->cols - 1;
		b->wrapPending = 0;
		break;
	case 'J': term_erase_display(t, a); break;
	case 'K':
		if (a == 0) term_erase_line(t, b->cursorAbs, b->cursorCol, t->cols);
		else if (a == 1) term_erase_line(t, b->cursorAbs, 0, b->cursorCol + 1);
		else if (a == 2) term_erase_line(t, b->cursorAbs, 0, t->cols);
		break;
	case 'X':
		term_erase_line(t, b->cursorAbs, b->cursorCol, b->cursorCol + (a ? a : 1));
		break;
	case '@': {
		TermLine *ln = buf_cursor(b);
		int cnt = a ? a : 1;
		if (!ln) break;
		if (cnt > t->cols - b->cursorCol) cnt = t->cols - b->cursorCol;
		for (i = t->cols - 1; i >= b->cursorCol + cnt; i--) {
			ln->cell[i * CELL_SLOTS] = ln->cell[(i - cnt) * CELL_SLOTS];
			ln->cell[i * CELL_SLOTS + 1] = ln->cell[(i - cnt) * CELL_SLOTS + 1];
			ln->cell[i * CELL_SLOTS + 2] = ln->cell[(i - cnt) * CELL_SLOTS + 2];
		}
		term_erase_line(t, b->cursorAbs, b->cursorCol, b->cursorCol + cnt);
		break;
	}
	case 'P': {
		TermLine *ln = buf_cursor(b);
		int cnt = a ? a : 1;
		if (!ln) break;
		if (cnt > t->cols - b->cursorCol) cnt = t->cols - b->cursorCol;
		for (i = b->cursorCol; i + cnt < t->cols; i++) {
			ln->cell[i * CELL_SLOTS] = ln->cell[(i + cnt) * CELL_SLOTS];
			ln->cell[i * CELL_SLOTS + 1] = ln->cell[(i + cnt) * CELL_SLOTS + 1];
			ln->cell[i * CELL_SLOTS + 2] = ln->cell[(i + cnt) * CELL_SLOTS + 2];
		}
		term_erase_line(t, b->cursorAbs, t->cols - cnt, t->cols);
		break;
	}
	case 'L':
		/* 插行/删行只在滚动区内生效: 越过区底会把区外内容一起搬走 */
		if (b->cursorAbs >= regTop && b->cursorAbs <= regBot)
			term_scroll_down(t, b->cursorAbs, regBot, a ? a : 1);
		break;
	case 'M':
		if (b->cursorAbs >= regTop && b->cursorAbs <= regBot)
			term_scroll_up(t, b->cursorAbs, regBot, a ? a : 1);
		break;
	case 'S': term_scroll_up(t, regTop, regBot, a ? a : 1); break;
	case 'T': term_scroll_down(t, regTop, regBot, a ? a : 1); break;
	case 'r': {
		int rt = a ? a : 1;
		int rb = n ? n : t->rows;
		if (rt < 1) rt = 1;
		if (rb > t->rows) rb = t->rows;
		if (rb <= rt) break;      /* top >= bottom: xterm 直接忽略 */
		t->regTop = rt - 1;
		t->regBot = rb - 1;
		/* xterm: DECSTBM 把光标归到滚动区左上角, 不是屏顶. 归屏顶会落进
		 * 区外, 之后程序按区内坐标画, 状态行就被覆盖了. */
		b->cursorAbs = top + t->regTop;
		b->cursorCol = 0;
		b->wrapPending = 0;
		break;
	}
	case 's': b->savedAbs = b->cursorAbs; b->savedCol = b->cursorCol; break;
	case 'u':
		b->cursorAbs = b->savedAbs;
		b->cursorCol = b->savedCol;
		/* 恢复位置夹到屏幕内: 保存之后可能滚过屏/改过尺寸,
		 * 落到 scrollback 里会让后面的 ED 擦掉历史 */
		if (b->cursorAbs < top) b->cursorAbs = top;
		if (b->cursorAbs > last) b->cursorAbs = last;
		if (b->cursorCol < 0) b->cursorCol = 0;
		if (b->cursorCol >= t->cols) b->cursorCol = t->cols - 1;
		b->wrapPending = 0;
		break;
	case 'd':
		b->cursorAbs = top + (a ? a : 1) - 1;
		if (b->cursorAbs < top) b->cursorAbs = top;
		if (b->cursorAbs > last) b->cursorAbs = last;
		b->wrapPending = 0;
		break;
	case 'n':
		/* DSR: 不应答的话, 靠查询光标/状态的程序会一直等 */
		if ((ident >> 8) == 0) {
			if (a == 5) {
				term_send(t, "\x1B[0n", 4);
			} else if (a == 6) {
				char buf[32];
				int k = 0;
				buf[k++] = '\x1B';
				buf[k++] = '[';
				k += term_put_num(buf + k, b->cursorAbs - top + 1);
				buf[k++] = ';';
				k += term_put_num(buf + k, b->cursorCol + 1);
				buf[k++] = 'R';
				term_send(t, buf, k);
			}
		}
		break;
	case 'c':
		if ((ident >> 8) == 0) term_send(t, "\x1B[?1;2c", 7);
		else if ((ident >> 8) == '>') term_send(t, "\x1B[>0;10;0c", 10);
		break;
	case 'm': term_sgr(t, p); break;
	case 'h': case 'l': {
		int on = (c == 'h');
		int k, np;
		if ((ident >> 8) != '?') break;
		/* 一个序列可以带多个模式 (tmux 发 ?1000;1002;1006h), 逐个处理 */
		np = p->n > 0 ? p->n : 1;
		for (k = 0; k < np; k++) {
			switch (TermVt_Param(p, k, 0)) {
			case 1: t->appCursorKeys = on; break;
			case 7: t->autowrap = on; break;
			case 25: t->cursorVisible = on; break;
			case 2004: t->bracketedPaste = on; break;
			case 47: case 1047: set_alt_screen(t, on, 0); break;
			case 1000:
				if (on) t->mouseMode |= 1; else t->mouseMode &= ~1;
				break;
			case 1002:
				if (on) t->mouseMode |= 2; else t->mouseMode &= ~2;
				break;
			case 1003:
				if (on) t->mouseMode |= 4; else t->mouseMode &= ~4;
				break;
			case 1006: t->mouseSgr = on; break;
			case 1048:
				if (on) {
					t->altSaveAbs = b->cursorAbs;
					t->altSaveCol = b->cursorCol;
					t->altSaveSet = 1;
				} else if (t->altSaveSet) {
					b->cursorAbs = t->altSaveAbs;
					b->cursorCol = t->altSaveCol;
					if (b->cursorAbs < b->base) b->cursorAbs = b->base;
					if (b->cursorAbs > last) b->cursorAbs = last;
					b->wrapPending = 0;
				}
				break;
			case 1049:
				if (on) {
					t->altSaveAbs = b->cursorAbs;
					t->altSaveCol = b->cursorCol;
					t->altSaveSet = 1;
					set_alt_screen(t, 1, 1);
				} else {
					set_alt_screen(t, 0, 0);
					b = t->buf;  /* 切回主屏后 b/top/last 都得重取 */
					top = term_top_abs(b, t->rows);
					last = b->base + b->count - 1;
					if (t->altSaveSet) {
						b->cursorAbs = t->altSaveAbs;
						b->cursorCol = t->altSaveCol;
						if (b->cursorAbs < b->base)
							b->cursorAbs = b->base;
						if (b->cursorAbs > last) b->cursorAbs = last;
						b->wrapPending = 0;
					}
				}
				break;
			default: break;
			}
		}
		if (!t->mouseMode) t->mouseBtnDown = 0;
		break;
	}
	default: break;
	}
}

static void sink_osc(void *user, int id, const unsigned short *data, int len)
{
	UiTerm *t = (UiTerm *)user;
	unsigned short tmp[256];
	int i, n = len < 255 ? len : 255;
	if (!t->titleFn || len <= 0) return;
	if (id != 0 && id != 2) return;
	/* 解析器已把 UTF-8 解成 UTF-16, wchar_t 在 Windows 上就是 16 位,
	 * 直接透传: 非 ASCII 标题不该被换成 '?' */
	for (i = 0; i < n; i++) tmp[i] = data[i];
	tmp[n] = 0;
	t->titleFn((const wchar_t *)tmp, t->titleUser);
}

static const TermVtSink g_sink = {
	sink_print, sink_execute, sink_csi, sink_esc, sink_osc, NULL
};

/* ── 字节队列 ─────────────────────────────────────────────────────── */

/* 队列硬上限. 每帧只 drain 64 KiB, 读线程灌得更快 (cat 大文件) 时
 * 无界扩容就是内存泄漏. 满了整块丢弃: 屏上缺一段但后续字节仍能接上;
 * 逐字节丢会把 UTF-8/VT 序列截断, 乱码比缺内容更难用. */
#define UI_TERM_FEED_MAX (4 * 1024 * 1024)

void UiTerm_Feed(UiTerm *t, const unsigned char *bytes, int len)
{
	int i;
	if (!t || !bytes || len <= 0) return;
	if (t->feedLen + len > UI_TERM_FEED_MAX) return;
	if (t->feedLen + len > t->feedCap) {
		int keep = t->feedLen;
		int cap = t->feedCap > 0 ? t->feedCap + 65536 : 65536;
		unsigned char *p;
		if (cap < keep + len) cap = ((keep + len + 65535) / 65536) * 65536;
		/* 环形队列扩容必须线性化: 未消费数据可能从 feedHead 绕回开头,
		 * 直接换指针会整段错位. */
		p = (unsigned char *)term_mem(NULL, (SIZE_T)cap);
		if (!p) return;
		if (keep > 0 && t->feed && t->feedCap > 0) {
			int a = t->feedCap - t->feedHead;
			if (keep <= a) term_bytes(p, t->feed + t->feedHead, keep);
			else {
				term_bytes(p, t->feed + t->feedHead, a);
				term_bytes(p + a, t->feed, keep - a);
			}
		}
		if (t->feed) term_mem(t->feed, 0);
		t->feed = p;
		t->feedCap = cap;
		t->feedHead = 0;
	}
	if (t->feedCap <= 0) return;
	for (i = 0; i < len; i++) {
		t->feed[(t->feedHead + t->feedLen) % t->feedCap] = bytes[i];
		t->feedLen++;
	}
	/* 队列只在渲染时消费, 不失效就只能等下一次光标闪烁 (530ms) 才上屏 */
	if (t->ui) Ui_InvalidateRectPad(t->ui, t->rc, 4.0f);
}

static void term_drain(UiTerm *t)
{
	TermVtSink sink = g_sink;
	unsigned char chunk[2048];
	int budget = 65536;
	int a, n;
	if (!t || t->feedLen <= 0 || !t->feed || t->feedCap <= 0) return;
	sink.user = t;
	while (t->feedLen > 0 && budget > 0) {
		n = t->feedLen < 2048 ? t->feedLen : 2048;
		if (n > budget) n = budget;
		a = t->feedCap - t->feedHead;
		if (n <= a) {
			term_bytes(chunk, t->feed + t->feedHead, n);
		} else {
			term_bytes(chunk, t->feed + t->feedHead, a);
			term_bytes(chunk + a, t->feed, n - a);
		}
		TermVt_Parse(&t->vt, &sink, chunk, n);
		t->feedHead = (t->feedHead + n) % t->feedCap;
		t->feedLen -= n;
		budget -= n;
	}
}

void UiTerm_Pump(UiTerm *t)
{
	term_drain(t);
}

/* ── UTF-8 输出 ───────────────────────────────────────────────────── */

static void term_reserve_u8(UiTerm *t, int need)
{
	char *p;
	if (t->u8Cap >= need) return;
	p = (char *)term_mem(t->u8, (SIZE_T)need);
	if (!p) return;
	t->u8 = p;
	t->u8Cap = need;
}

/* 单码点 -> UTF-8. 返回字节数, 0 = 失败. */
static int term_u8_cp(UiTerm *t, unsigned int cp)
{
	term_reserve_u8(t, 8);
	if (!t->u8) return 0;
	if (cp < 0x80) { t->u8[0] = (char)cp; t->u8[1] = 0; return 1; }
	if (cp < 0x800) {
		t->u8[0] = (char)(0xC0 | (cp >> 6));
		t->u8[1] = (char)(0x80 | (cp & 0x3F));
		t->u8[2] = 0;
		return 2;
	}
	if (cp < 0x10000) {
		t->u8[0] = (char)(0xE0 | (cp >> 12));
		t->u8[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
		t->u8[2] = (char)(0x80 | (cp & 0x3F));
		t->u8[3] = 0;
		return 3;
	}
	t->u8[0] = (char)(0xF0 | (cp >> 18));
	t->u8[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
	t->u8[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
	t->u8[3] = (char)(0x80 | (cp & 0x3F));
	t->u8[4] = 0;
	return 4;
}

/* UTF-16 串 -> UTF-8 (输入路径) */
static int term_to_u8(UiTerm *t, const unsigned short *s, int n)
{
	int k = 0, i;
	term_reserve_u8(t, n * 4 + 1);
	if (!t->u8) return 0;
	for (i = 0; i < n; i++) {
		unsigned int cp = s[i];
		if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < n &&
			s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
			cp = 0x10000 + ((cp - 0xD800) << 10) + (s[++i] - 0xDC00);
		}
		if (cp < 0x80) t->u8[k++] = (char)cp;
		else if (cp < 0x800) {
			t->u8[k++] = (char)(0xC0 | (cp >> 6));
			t->u8[k++] = (char)(0x80 | (cp & 0x3F));
		} else if (cp < 0x10000) {
			t->u8[k++] = (char)(0xE0 | (cp >> 12));
			t->u8[k++] = (char)(0x80 | ((cp >> 6) & 0x3F));
			t->u8[k++] = (char)(0x80 | (cp & 0x3F));
		} else {
			t->u8[k++] = (char)(0xF0 | (cp >> 18));
			t->u8[k++] = (char)(0x80 | ((cp >> 12) & 0x3F));
			t->u8[k++] = (char)(0x80 | ((cp >> 6) & 0x3F));
			t->u8[k++] = (char)(0x80 | (cp & 0x3F));
		}
	}
	t->u8[k] = 0;
	return k;
}

static void term_send(UiTerm *t, const char *s, int n)
{
	if (t && t->inputFn && n > 0) t->inputFn(s, n, t->inputUser);
}

static void term_send_wtext(UiTerm *t, const unsigned short *s, int n)
{
	int k = term_to_u8(t, s, n);
	term_send(t, t->u8, k);
}

/* ── 渲染 ─────────────────────────────────────────────────────────── */

static uint32_t term_fg_of(const UiTerm *t, uint32_t fg, uint32_t bg, uint32_t attr)
{
	if (attr & UTA_FLAG(UTA_REVERSE))
		return (bg & 0xFF000000u) ? bg : 0xFF000000u;
	return (fg & 0xFF000000u) ? fg : t->defFg;
}

static uint32_t term_bg_of(uint32_t fg, uint32_t bg, uint32_t attr)
{
	if (attr & UTA_FLAG(UTA_REVERSE))
		return (fg & 0xFF000000u) ? fg : 0xFFFFFFFFu;
	return bg;
}

/* 该 cell 是否什么都不画: 无字形 (空/空格)、无底色、无下划线. */
static int term_cell_blank(const TermLine *ln, int col)
{
	uint32_t d0 = ln->cell[col * CELL_SLOTS];
	uint32_t attr = d0 & UTC_ATTR_MASK;
	unsigned short ch = (unsigned short)(d0 & UTC_CHAR_MASK);
	if (ch && ch != 0x20) return 0;
	if (attr & UTA_FLAG(UTA_UNDER)) return 0;
	if (term_bg_of(ln->cell[col * CELL_SLOTS + 1],
			ln->cell[col * CELL_SLOTS + 2], attr) & 0xFF000000u) return 0;
	return 1;
}

/* 逐 cell 定位. 底色按连续同色合批成矩形 (矩形本身精确, 不会错位);
 * 前景逐字符画在 col*cellW 上, 位置只由列号决定, 与字形宽度无关.
 * 底色必须整行先铺完再画字形: 合批矩形是在一段 cell 走完时才填, 放在
 * 字形之后会把这一段的文字全部盖掉 —— 有底色的行 (ncurses 的标题栏、
 * 状态条、对话框) 文字整片消失就是这么来的. */
static void term_paint_line(UiTerm *t, Gfx *g, GfxFont *f, TermLine *ln,
	float y, float cellW, float lineH, float x0)
{
	int col, runStart, lastCol;
	uint32_t runColor;
	if (!ln) return;
	/* 行尾裁剪: 右侧连续空白既无字形也无底色, 逐个进 Gfx_Text 只是白跑 */
	lastCol = ln->cols - 1;
	while (lastCol >= 0 && term_cell_blank(ln, lastCol)) lastCol--;

	runStart = -1;
	runColor = 0;
	for (col = 0; col <= lastCol; col++) {
		uint32_t d0 = ln->cell[col * CELL_SLOTS];
		uint32_t attr = d0 & UTC_ATTR_MASK;
		uint32_t bg = term_bg_of(ln->cell[col * CELL_SLOTS + 1],
			ln->cell[col * CELL_SLOTS + 2], attr);
		if (bg & 0xFF000000u) {
			if (runStart < 0) { runStart = col; runColor = bg; }
			else if (bg != runColor) {
				Gfx_FillRect(g, Ui_Rect(x0 + (float)runStart * cellW, y,
					(float)(col - runStart) * cellW, lineH), runColor);
				runStart = col;
				runColor = bg;
			}
		} else if (runStart >= 0) {
			Gfx_FillRect(g, Ui_Rect(x0 + (float)runStart * cellW, y,
				(float)(col - runStart) * cellW, lineH), runColor);
			runStart = -1;
		}
	}
	if (runStart >= 0)
		Gfx_FillRect(g, Ui_Rect(x0 + (float)runStart * cellW, y,
			(float)(lastCol + 1 - runStart) * cellW, lineH), runColor);

	for (col = 0; col <= lastCol; col++) {
		uint32_t d0 = ln->cell[col * CELL_SLOTS];
		uint32_t d1 = ln->cell[col * CELL_SLOTS + 1];
		uint32_t d2 = ln->cell[col * CELL_SLOTS + 2];
		uint32_t attr = d0 & UTC_ATTR_MASK;
		int w = (int)((d0 & UTC_WIDTH_MASK) >> UTC_WIDTH_SHIFT);
		unsigned short ch = (unsigned short)(d0 & UTC_CHAR_MASK);
		uint32_t fg;
		float cx, cw;

		if (w == 0 && !ch) continue;      /* 宽字符续 cell: 随首 cell 一起画 */
		if (attr & UTA_FLAG(UTA_CONCEAL)) continue;
		fg = term_fg_of(t, d1, d2, attr);
		cx = x0 + (float)col * cellW;
		cw = cellW * (float)(w == 2 ? 2 : 1);
		if (w == 2 && col + 1 < ln->cols) {
			uint32_t nx = ln->cell[(col + 1) * CELL_SLOTS];
			unsigned short lo = (unsigned short)(nx & UTC_CHAR_MASK);
			if (lo >= 0xDC00 && lo <= 0xDFFF) {
				unsigned int cp = 0x10000u
					+ (((unsigned int)ch - 0xD800u) << 10)
					+ ((unsigned int)lo - 0xDC00u);
				if (term_u8_cp(t, cp) > 0)
					Gfx_Text(g, f, t->u8, Ui_Rect(cx, y, cw + 1.0f, lineH),
						fg, GFX_TEXT_VCENTER);
				if (attr & UTA_FLAG(UTA_UNDER))
					Gfx_Line(g, cx, y + lineH - 1.0f, cx + cw,
						y + lineH - 1.0f, fg, 1.0f);
				col++;
				continue;
			}
		}
		if (ch && ch != 0x20 && term_u8_cp(t, ch) > 0)
			Gfx_Text(g, f, t->u8, Ui_Rect(cx, y, cw + 1.0f, lineH),
				fg, GFX_TEXT_VCENTER);
		if (attr & UTA_FLAG(UTA_UNDER))
			Gfx_Line(g, cx, y + lineH - 1.0f, cx + cw, y + lineH - 1.0f, fg, 1.0f);
		if (w == 2 && col + 1 < ln->cols) col++;
	}
}

static void term_ensure_font(UiTerm *t, UiContext *ui)
{
	if (t->gfx != ui->gfx) {
		if (t->font && t->gfx) Gfx_DestroyFont(t->gfx, t->font);
		t->font = NULL;
		t->gfx = ui->gfx;
		t->cellW = 0.0f;
		t->lineH = 0.0f;
	}
	if (!t->font) {
		t->font = Gfx_CreateFontFamily(ui->gfx, t->fontFamily, t->fontSize, t->fontWeight);
		if (!t->font)
			t->font = Gfx_CreateFontFamily(ui->gfx, L"Consolas", t->fontSize, t->fontWeight);
		if (!t->font) t->font = ui->theme->fInput;
		t->cellW = 0.0f;
		t->lineH = 0.0f;
	}
	if (t->cellW <= 0.0f) {
		/* 用 10 个 '0' 的平均宽度, 比单个字形更接近真实网格步进 */
		t->cellW = Gfx_TextWidth(ui->gfx, t->font, "0000000000") / 10.0f;
		if (t->cellW < 1.0f) t->cellW = 8.0f;
	}
	if (t->lineH <= 0.0f) {
		t->lineH = Ui_PxSnap(ui, Gfx_TextHeight(ui->gfx, t->font) * 1.2f);
		if (t->lineH < 12.0f) t->lineH = 12.0f;
	}
}

/* ── 生命周期 ─────────────────────────────────────────────────────── */

void UiTerm_Init(UiTerm *t, UiId id, int cols, int rows, int scrollback)
{
	if (!t) return;
	ZeroMemory(t, sizeof(*t));
	t->id = id;
	t->cols = cols > 0 ? cols : UI_TERM_DEFAULT_COLS;
	t->rows = rows > 0 ? rows : UI_TERM_DEFAULT_ROWS;
	t->scrollback = scrollback >= 0 ? scrollback : UI_TERM_DEFAULT_SCROLLBACK;
	term_bytes(t->fontFamily, L"Cascadia Mono", (int)sizeof(L"Cascadia Mono"));
	t->fontSize = 13.0f;
	t->fontWeight = 400;
	t->defFg = 0xFFD0D0D0u;
	t->defBg = 0;
	t->curFg = t->defFg;
	t->curBg = t->defBg;
	t->needBottom = 1;
	t->follow = 1;
	t->regTop = 0;
	t->regBot = t->rows - 1;
	t->cursorVisible = 1;
	t->autowrap = 1;
	buf_init(&t->main, t->rows + t->scrollback, t->cols, t->rows);
	buf_init(&t->alt, t->rows, t->cols, t->rows);
	t->buf = &t->main;
	Edit_Init(&t->imeEdit, 0, 0, NULL);
	UiScrollView_Init(&t->sv, id, NULL, NULL);
	TermVt_Init(&t->vt);
	t->feedCap = 65536;
	t->feed = (unsigned char *)term_mem(NULL, (SIZE_T)t->feedCap);
}

void UiTerm_Shutdown(UiTerm *t)
{
	if (!t) return;
	buf_shutdown(&t->main);
	buf_shutdown(&t->alt);
	Edit_Shutdown(&t->imeEdit);
	term_mem(t->feed, 0);
	term_mem(t->u8, 0);
	if (t->font && t->gfx) Gfx_DestroyFont(t->gfx, t->font);
	ZeroMemory(t, sizeof(*t));
}

void UiTerm_AttachIme(UiTerm *t, UiIme *ime) { if (t) t->ime = ime; }

void UiTerm_SetInputHandler(UiTerm *t, UiTermInputFn fn, void *user)
{
	if (!t) return;
	t->inputFn = fn;
	t->inputUser = user;
}

void UiTerm_SetTitleHandler(UiTerm *t, UiTermTitleFn fn, void *user)
{
	if (!t) return;
	t->titleFn = fn;
	t->titleUser = user;
}

void UiTerm_SetFont(UiTerm *t, const wchar_t *family, float sizeDip, int weight)
{
	int i;
	if (!t || !family) return;
	for (i = 0; i < 31 && family[i]; i++) t->fontFamily[i] = family[i];
	t->fontFamily[i] = 0;
	t->fontSize = sizeDip > 0.0f ? sizeDip : 13.0f;
	t->fontWeight = weight ? weight : 400;
	if (t->font && t->gfx) { Gfx_DestroyFont(t->gfx, t->font); t->font = NULL; }
	t->cellW = 0.0f;
	t->lineH = 0.0f;
}

void UiTerm_Reset(UiTerm *t)
{
	if (!t) return;
	TermVt_Reset(&t->vt);
	t->curFg = t->defFg;
	t->curBg = t->defBg;
	t->curAttr = 0;
	term_erase_display(t, 2);
	t->buf->cursorAbs = t->buf->base + t->buf->count - 1;
	if (t->buf->cursorAbs < t->buf->base) t->buf->cursorAbs = t->buf->base;
	term_cr(t);
	t->feedLen = 0;
	t->feedHead = 0;
	t->needBottom = 1;
	t->follow = 1;
	t->regTop = 0;
	t->regBot = t->rows - 1;
	t->charsetG0 = t->charsetG1 = t->charsetShift = 0;
	t->cursorVisible = 1;
	t->appCursorKeys = 0;
	t->autowrap = 1;
	t->bracketedPaste = 0;
}

void UiTerm_Resize(UiTerm *t, int cols, int rows)
{
	int i;
	if (!t || cols <= 0 || rows <= 0) return;
	if (cols != t->cols) {
		for (i = 0; i < t->main.count; i++)
			line_resize(buf_at(&t->main, t->main.base + i), cols);
		for (i = 0; i < t->alt.count; i++)
			line_resize(buf_at(&t->alt, t->alt.base + i), cols);
		t->cols = cols;
		/* 两块屏的列游标都要夹: 只夹当前屏, 切回去时旧列号会越界 */
		if (t->main.cursorCol >= cols) t->main.cursorCol = cols - 1;
		if (t->alt.cursorCol >= cols) t->alt.cursorCol = cols - 1;
		if (t->main.savedCol >= cols) t->main.savedCol = cols - 1;
		if (t->alt.savedCol >= cols) t->alt.savedCol = cols - 1;
	}
	if (rows != t->rows) {
		/* 行数变化只改"可见窗口"大小:
		 * 变矮时多出来的行自然落到 top 之上, 变成 scrollback (xterm 语义),
		 * 不能删 — 删了窗口拉回原高度时就找不回来了.
		 * 变高时可见窗口会往上多吃 scrollback; 只有行数不够时才补空白行. */
		if (t->main.cap < rows + t->scrollback)
			buf_reserve(&t->main, rows + t->scrollback);
		buf_reserve(&t->alt, rows);
		while (t->main.count < rows) {
			if (buf_append(&t->main, t->cols) < 0) break;
		}
		while (t->alt.count < rows) {
			if (buf_append(&t->alt, t->cols) < 0) break;
		}
		buf_clamp_cursor(&t->main);
		buf_clamp_cursor(&t->alt);
		/* 滚动区用屏幕行号记, 行数一变旧区就落在屏幕外: 必须整屏重置,
		 * 否则整屏换行会走"区内滚动"分支 — 内容整体上移且不落 scrollback,
		 * 全屏程序 (nano/menuconfig) 一 resize 就丢标题行. */
		t->regTop = 0;
		t->regBot = rows - 1;
		t->rows = rows;
	}
	if (t->buf->cursorCol >= t->cols) t->buf->cursorCol = t->cols - 1;
	if (t->buf->cursorCol < 0) t->buf->cursorCol = 0;
	t->needBottom = 1;
	t->cellW = 0.0f;
}

/* ── 输入 ─────────────────────────────────────────────────────────── */

static void term_drain_ime(UiTerm *t)
{
	if (!t || !t->imeEdit.text || t->imeEdit.len <= 0) return;
	term_send_wtext(t, t->imeEdit.text, t->imeEdit.len);
	Edit_SetText(&t->imeEdit, L"");
	t->needBottom = 1;
}

int UiTerm_Char(UiTerm *t, UiContext *ui, wchar_t ch)
{
	if (!t || !ui || ui->focusId != t->id) return 0;
	term_drain_ime(t);
	/* 控制字符 (回车/退格/Tab/Ctrl+字母) 已由 UiTerm_Key 发过: TranslateMessage
	 * 对同一个按键会再派一次 WM_CHAR, 这里再发就是双份输入. */
	if (ch < 0x20) return 1;
	term_send_wtext(t, (const unsigned short *)&ch, 1);
	t->needBottom = 1;
	return 1;
}

static void term_send_seq(UiTerm *t, const char *s)
{
	term_send(t, s, term_strlen(s));
	t->needBottom = 1;
}

static void copy_selection(UiTerm *t, UiContext *ui);
static void paste_clipboard(UiTerm *t, UiContext *ui);

int UiTerm_Key(UiTerm *t, UiContext *ui, UINT vk)
{
	int ctrl, alt, shift;
	if (!t || !ui || ui->focusId != t->id) return 0;
	term_drain_ime(t);
	ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
	alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
	shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

	if (ctrl && (vk == 'C' || vk == 'V')) {
		if (vk == 'C') {
			if (t->selSet) {
				copy_selection(t, ui);
				t->selSet = 0;
				t->selecting = 0;
			} else {
				term_send_seq(t, "\x03");
			}
		} else {
			paste_clipboard(t, ui);
		}
		return 1;
	}
	if (ctrl) {
		unsigned char c = 0;
		if (vk >= 'A' && vk <= 'Z') c = (unsigned char)(vk - 'A' + 1);
		else if (vk >= '0' && vk <= '9') c = (unsigned char)(vk - '0');
		if (c) { term_send(t, (const char *)&c, 1); return 1; }
	}
	if (alt) {
		/* Alt = Meta: xterm 发 ESC 前缀. 方向/Home/End 走修饰键形式,
		 * 字母数字标点发 ESC + 字符; 其它键不拦截, Alt+F4 关窗、
		 * Alt+Space 系统菜单还得留给系统. */
		unsigned int ch;
		switch (vk) {
		case VK_UP: term_send_seq(t, "\x1B[1;3A"); return 1;
		case VK_DOWN: term_send_seq(t, "\x1B[1;3B"); return 1;
		case VK_RIGHT: term_send_seq(t, "\x1B[1;3C"); return 1;
		case VK_LEFT: term_send_seq(t, "\x1B[1;3D"); return 1;
		case VK_HOME: term_send_seq(t, "\x1B[1;3H"); return 1;
		case VK_END: term_send_seq(t, "\x1B[1;3F"); return 1;
		case VK_SPACE: return 0;   /* Alt+Space 是系统菜单, 不能吃 */
		default: break;
		}
		ch = MapVirtualKeyW(vk, MAPVK_VK_TO_CHAR);
		if (ch && !(ch & 0x80000000u) &&
			(ch & 0xFF) >= 0x20 && (ch & 0xFF) < 0x7F) {
			char seq[2];
			seq[0] = '\x1B';
			seq[1] = (char)(ch & 0xFF);
			if (!shift && seq[1] >= 'A' && seq[1] <= 'Z') seq[1] += 32;
			term_send(t, seq, 2);
			t->needBottom = 1;
			return 1;
		}
		return 0;
	}
	switch (vk) {
	case VK_UP: term_send_seq(t, t->appCursorKeys ? "\x1BOA" : "\x1B[A"); return 1;
	case VK_DOWN: term_send_seq(t, t->appCursorKeys ? "\x1BOB" : "\x1B[B"); return 1;
	case VK_RIGHT: term_send_seq(t, t->appCursorKeys ? "\x1BOC" : "\x1B[C"); return 1;
	case VK_LEFT: term_send_seq(t, t->appCursorKeys ? "\x1BOD" : "\x1B[D"); return 1;
	case VK_HOME: term_send_seq(t, t->appCursorKeys ? "\x1BOH" : "\x1B[H"); return 1;
	case VK_END: term_send_seq(t, t->appCursorKeys ? "\x1BOF" : "\x1B[F"); return 1;
	case VK_PRIOR: term_send_seq(t, "\x1B[5~"); return 1;
	case VK_NEXT: term_send_seq(t, "\x1B[6~"); return 1;
	case VK_DELETE: term_send_seq(t, "\x1B[3~"); return 1;
	case VK_INSERT: term_send_seq(t, "\x1B[2~"); return 1;
	case VK_ESCAPE: term_send_seq(t, "\x1B"); return 1;
	case VK_TAB: term_send_seq(t, shift ? "\x1B[Z" : "\t"); return 1;
	case VK_BACK: term_send_seq(t, "\x7F"); return 1;
	case VK_RETURN: term_send_seq(t, "\r"); return 1;
	default: break;
	}
	if (vk >= VK_F1 && vk <= VK_F12) {
		char buf[8];
		int f = vk - VK_F1 + 1;
		buf[0] = '\x1B';
		buf[1] = '[';
		if (f <= 4) {
			buf[2] = (char)('0' + 10 + f - 1);
			buf[3] = '~';
			term_send(t, buf, 4);
		} else {
			buf[2] = (char)('0' + f / 10);
			buf[3] = (char)('0' + f % 10);
			buf[4] = '~';
			term_send(t, buf, 5);
		}
		t->needBottom = 1;
		return 1;
	}
	return 0;
}

void UiTerm_OnIme(UiTerm *t, UiContext *ui)
{
	if (!t || !ui) return;
	term_drain_ime(t);
	Ui_InvalidateRectPad(ui, t->rc, 4.0f);
}

void UiTerm_Blink(UiTerm *t, UiContext *ui)
{
	if (!t || !ui || ui->focusId != t->id) return;
	t->blinkOn = !t->blinkOn;
	Ui_InvalidateRectPad(ui, t->rc, 4.0f);
}

void UiTerm_Tick(UiTerm *t, UiContext *ui, float dtMs)
{
	if (!t || !ui) return;
	UiScrollView_Tick(&t->sv, ui, dtMs);
}

int UiTerm_Busy(const UiTerm *t)
{
	return t && (UiScrollView_Busy(&t->sv) || t->feedLen > 0);
}

/* ── 选区与剪贴板 ─────────────────────────────────────────────────── */

static void selection_text(UiTerm *t, unsigned short *out, int cap)
{
	int aAbs, aCol, hAbs, hCol, r, n = 0;
	if (!t->selSet) return;
	aAbs = t->selAnchorAbs;
	aCol = t->selAnchorCol;
	hAbs = t->selHeadAbs;
	hCol = t->selHeadCol;
	if (hAbs < aAbs || (hAbs == aAbs && hCol < aCol)) {
		int ti = aAbs; aAbs = hAbs; hAbs = ti;
		ti = aCol; aCol = hCol; hCol = ti;
	}
	for (r = aAbs; r <= hAbs && n < cap - 2; r++) {
		TermLine *ln = buf_at(t->buf, r);
		int from = (r == aAbs) ? aCol : 0;
		int to = (r == hAbs) ? hCol : (ln ? ln->cols : 0);
		int c;
		if (!ln) continue;
		for (c = from; c < to && n < cap - 2; c++) {
			uint32_t d0 = ln->cell[c * CELL_SLOTS];
			int w = (int)((d0 & UTC_WIDTH_MASK) >> UTC_WIDTH_SHIFT);
			unsigned short ch = (unsigned short)(d0 & UTC_CHAR_MASK);
			if (w == 0 && !ch) continue;
			out[n++] = ch ? ch : L' ';
			if (w == 2 && c + 1 < ln->cols) c++;
		}
		if (r < hAbs && n < cap - 2) out[n++] = L'\n';
	}
	out[n] = 0;
}

static void copy_selection(UiTerm *t, UiContext *ui)
{
	static unsigned short buf[4096];
	HGLOBAL h;
	unsigned short *p;
	int n;
	if (!t->selSet || !ui->hwnd) return;
	selection_text(t, buf, 4096);
	n = 0;
	while (n < 4095 && buf[n]) n++;
	if (n == 0) return;
	if (!OpenClipboard(ui->hwnd)) return;
	EmptyClipboard();
	h = GlobalAlloc(GMEM_MOVEABLE, (SIZE_T)(n + 1) * sizeof(unsigned short));
	if (h) {
		p = (unsigned short *)GlobalLock(h);
		if (p) {
			CopyMemory(p, buf, (SIZE_T)n * sizeof(unsigned short));
			p[n] = 0;
			GlobalUnlock(h);
		}
		SetClipboardData(CF_UNICODETEXT, h);
	}
	CloseClipboard();
}

static void paste_clipboard(UiTerm *t, UiContext *ui)
{
	HANDLE h;
	wchar_t *p;
	int n, i;
	unsigned short tmp[4096];
	if (!ui->hwnd || !OpenClipboard(ui->hwnd)) return;
	h = GetClipboardData(CF_UNICODETEXT);
	p = h ? (wchar_t *)GlobalLock(h) : NULL;
	if (p) {
		n = 0;
		while (n < 4095 && p[n]) { tmp[n] = (unsigned short)p[n]; n++; }
		GlobalUnlock(h);
		for (i = 0; i < n; i++) if (tmp[i] == L'\r') tmp[i] = L'\n';
		/* 只有程序自己开了 bracketed paste 才包标记, 否则 vim 之类会把
		 * 标记当正文插进去 */
		if (t->bracketedPaste) term_send_seq(t, "\x1B[200~");
		term_send_wtext(t, tmp, n);
		if (t->bracketedPaste) term_send_seq(t, "\x1B[201~");
	}
	CloseClipboard();
}

/* ── 鼠标上报 (CSI ?1000/1002/1003/1006) ──────────────────────────── */

/* btn 域: 0/1/2 按键, +32 拖动标志, 64/65 滚轮; 滚动/拖动沿 xterm 编码 */
static void term_mouse_emit(UiTerm *t, int btn, int col, int row, int release)
{
	char buf[32];
	int k = 0;
	int x = col + 1, y = row + 1;
	if (x < 1) x = 1;
	if (y < 1) y = 1;
	if (t->mouseSgr) {
		buf[k++] = '\x1B';
		buf[k++] = '[';
		buf[k++] = '<';
		k += term_put_num(buf + k, btn);
		buf[k++] = ';';
		k += term_put_num(buf + k, x);
		buf[k++] = ';';
		k += term_put_num(buf + k, y);
		buf[k++] = release ? 'm' : 'M';
	} else {
		/* X10: 单字节坐标, 超过 223 列没有编码可言, 截到上界 */
		if (x > 223) x = 223;
		if (y > 223) y = 223;
		buf[k++] = '\x1B';
		buf[k++] = '[';
		buf[k++] = 'M';
		buf[k++] = (char)(32 + (release ? 3 : btn));
		buf[k++] = (char)(32 + x);
		buf[k++] = (char)(32 + y);
	}
	term_send(t, buf, k);
}

static void term_mouse_cell(UiTerm *t, UiContext *ui, UiRect inner,
	float frac, int *col, int *row)
{
	int c = (int)((ui->mouseX - inner.x) / t->cellW);
	int rr = (int)((ui->mouseY - inner.y + frac) / t->lineH);
	if (c < 0) c = 0;
	if (c >= t->cols) c = t->cols - 1;
	if (rr < 0) rr = 0;
	if (rr >= t->rows) rr = t->rows - 1;
	*col = c;
	*row = rr;
}

/* 一格滚轮报一次事件; 连续快速滚动可能叠了几格, 上限防止一次洪泛 */
static void term_mouse_wheel(UiTerm *t, int col, int row, float delta)
{
	int n = (int)delta;
	int btn = delta > 0 ? 64 : 65;
	if (n < 0) n = -n;
	if (n < 1) n = 1;
	if (n > 5) n = 5;
	while (n-- > 0) term_mouse_emit(t, btn, col, row, 0);
}

int UiTerm_MouseEvents(UiTerm *t, UiContext *ui, UiRect inner, float frac)
{
	int c, rr, moved;
	if (!t || !ui) return 0;
	/* 没开上报, 或按住 Shift (xterm 惯例回到选中复制): 交给本地选区 */
	if (!t->mouseMode || (GetKeyState(VK_SHIFT) & 0x8000)) return 0;
	term_mouse_cell(t, ui, inner, frac, &c, &rr);
	moved = (c != t->mouseLastCol || rr != t->mouseLastRow);
	if (ui->down == t->id && !t->mouseBtnDown) {
		t->mouseLastCol = c;
		t->mouseLastRow = rr;
		if (ui->focusId != t->id) Ui_SetFocusId(ui, t->id);
		term_mouse_emit(t, 0, c, rr, 0);
		/* 同一帧内按下又抬起 (快速单击): 配对补发, 否则子进程以为
		 * 按钮一直按着, 之后每次移动都算拖动 */
		if (ui->released == t->id) term_mouse_emit(t, 0, c, rr, 1);
		else t->mouseBtnDown = 1;
	} else if (t->mouseBtnDown && ui->released == t->id) {
		t->mouseBtnDown = 0;
		t->mouseLastCol = c;
		t->mouseLastRow = rr;
		term_mouse_emit(t, 0, c, rr, 1);
	} else if (t->mouseBtnDown && moved && (t->mouseMode & 6)) {
		t->mouseLastCol = c;
		t->mouseLastRow = rr;
		term_mouse_emit(t, 32, c, rr, 0);
	} else if (!t->mouseBtnDown && moved && (t->mouseMode & 4)) {
		/* 1003: 无按键移动, 键值 3 = 无按钮 */
		t->mouseLastCol = c;
		t->mouseLastRow = rr;
		term_mouse_emit(t, 35, c, rr, 0);
	}
	t->selecting = 0;
	return 1;
}

/* ── 控件绘制 ─────────────────────────────────────────────────────── */

int UiTerm_Ui(UiTerm *t, UiContext *ui, UiRect rc, int enabled)
{
	UiTheme *th;
	Gfx *g;
	UiSurfaceStyle ss;
	UiRect inner;
	float contentH, lineH, cellW, offset, frac, wheelDelta = 0.0f;
	int topAbs, r, rows, paintRows, focused, base, count, lastAbs;

	if (!t || !ui || !ui->gfx || !ui->theme || rc.w <= 0 || rc.h <= 0) return 0;
	t->ui = ui;
	t->rc = rc;
	term_drain(t);
	term_drain_ime(t);
	/* 本帧预算没吃完: 再要一帧, 否则剩下的字节要等下一次外部失效 */
	if (t->feedLen > 0) Ui_InvalidateRectPad(ui, rc, 4.0f);
	/* 新输出到达: 上一帧贴底才继续跟随; 本帧有滚轮手势就把滚动条让给用户.
	 * 应用开了鼠标上报则滚轮属于子进程 (64/65 号): 拦下来不让 ScrollView
	 * 消费, 等屏内坐标算好再报. */
	if (ui->wheelTarget == t->sv.id && ui->wheelDelta != 0.0f) {
		if (t->mouseMode) {
			wheelDelta = ui->wheelDelta;
			ui->wheelTarget = UI_ID_NONE;
			ui->wheelDelta = 0.0f;
		} else {
			t->follow = 0;
		}
	}
	if (t->follow) t->needBottom = 1;
	if (!t->buf || !t->buf->lines || t->buf->count <= 0) return 0;
	th = ui->theme;
	g = ui->gfx;

	if (!enabled && ui->focusId == t->id) Ui_SetFocusId(ui, UI_ID_NONE);
	focused = enabled && ui->focusId == t->id;
	if (focused && !t->wasFocused) {
		Edit_SetText(&t->imeEdit, L"");
		t->blinkOn = 1;
		if (t->ime) UiIme_SetFocus(t->ime, &t->imeEdit);
	} else if (!focused && t->wasFocused) {
		if (t->ime && t->ime->edit == &t->imeEdit) UiIme_SetFocus(t->ime, NULL);
		t->selecting = 0;
	}
	t->wasFocused = focused;

	term_ensure_font(t, ui);
	cellW = t->cellW;
	lineH = t->lineH;
	rows = t->rows;
	base = t->buf->base;
	count = t->buf->count;

	ZeroMemory(&ss, sizeof(ss));
	ss.bg = th->page;
	ss.border = th->border;
	ss.focusBorder = th->inputFocus;
	ss.radius = 6.0f;
	ss.borderW = 1.0f;
	ss.glow = th->inputFocus;
	ss.glowW = 3.0f;
	ss.glowMask = UI_GLOW_FOCUS;
	Ui_DrawSurface(ui, t->id, rc, &ss, enabled);

	contentH = (float)count * lineH;
	if (contentH < (float)rows * lineH) contentH = (float)rows * lineH;
	{
		/* 文本区从边框往里缩: 贴边画会让首列字形压住 1px 边框, 视觉上像
		 * 被裁掉一角. 行/列数由调用方按同样常量算, 保证整行整列放得下. */
		UiScrollPadding sp;
		sp.left = UI_TERM_PAD_X;
		sp.right = UI_TERM_PAD_X;
		sp.top = UI_TERM_PAD_Y;
		sp.bottom = UI_TERM_PAD_Y;
		UiScrollView_SetPadding(&t->sv, sp);
	}
	UiScrollView_Begin(&t->sv, ui, rc, (float)t->cols * cellW, contentH);
	inner = t->sv.inner;
	if (inner.w <= 0 || inner.h <= 0) { UiScrollView_End(&t->sv, ui); return 0; }
	Ui_SetPressPoll(ui, t->id, 1);
	Ui_SetCursor(ui, t->id, UI_CURSOR_IBEAM);

	if (t->needBottom) {
		float want = contentH - inner.h;
		if (want < 0) want = 0;
		t->sv.offset = want;
		t->sv.target = want;
		t->sv.velocity = 0;
		t->needBottom = 0;
		t->hasNewOutput = 0;
	}
	offset = t->sv.offset;
	if (offset < 0) offset = 0;
	if (offset > contentH - inner.h) offset = contentH - inner.h;
	t->follow = (t->sv.target >= contentH - inner.h - 0.5f) ? 1 : 0;
	topAbs = base + (int)(offset / lineH + 0.0001f);
	if (topAbs > base + count - rows) topAbs = base + count - rows;
	if (topAbs < base) topAbs = base;
	frac = offset - (float)(topAbs - base) * lineH;
	if (frac < 0) frac = 0;

	if (wheelDelta != 0.0f) {
		int c, rr;
		term_mouse_cell(t, ui, inner, frac, &c, &rr);
		term_mouse_wheel(t, c, rr, wheelDelta);
	}

	{
		int reporting = enabled ? UiTerm_MouseEvents(t, ui, inner, frac) : 0;
		if (!reporting && enabled && ui->down == t->id) {
			int c = (int)((ui->mouseX - inner.x) / cellW);
			int rr = (int)((ui->mouseY - inner.y + frac) / lineH);
			if (c < 0) c = 0;
			if (c >= t->cols) c = t->cols - 1;
			if (rr < 0) rr = 0;
			if (rr >= rows) rr = rows - 1;
			t->selAnchorAbs = t->selHeadAbs = topAbs + rr;
			t->selAnchorCol = t->selHeadCol = c;
			t->selSet = 1;
			t->selecting = 1;
			if (ui->focusId != t->id) Ui_SetFocusId(ui, t->id);
		} else if (!reporting && enabled && t->selecting && ui->mouseDown) {
			int c = (int)((ui->mouseX - inner.x) / cellW);
			int rr = (int)((ui->mouseY - inner.y + frac) / lineH);
			if (c < 0) c = 0;
			if (c >= t->cols) c = t->cols - 1;
			if (rr < 0) rr = 0;
			t->selHeadAbs = topAbs + rr;
			t->selHeadCol = c;
		} else if (!reporting) {
			t->selecting = 0;
		}
	}

	Gfx_PushClip(g, inner);
	lastAbs = base + count - 1;
	/* 带小数偏移时底部会露出半行, 少画一行就把最后一行 (提示符所在行) 丢了 */
	paintRows = rows + (frac > 0.0f ? 1 : 0);
	for (r = 0; r < paintRows; r++) {
		int abs = topAbs + r;
		if (abs > lastAbs) break;
		term_paint_line(t, g, t->font, buf_at(t->buf, abs),
			inner.y + (float)r * lineH - frac, cellW, lineH, inner.x);
	}

	if (t->selSet) {
		int aAbs = t->selAnchorAbs, hAbs = t->selHeadAbs;
		int aCol = t->selAnchorCol, hCol = t->selHeadCol;
		if (hAbs < aAbs || (hAbs == aAbs && hCol < aCol)) {
			int ti = aAbs; aAbs = hAbs; hAbs = ti;
			ti = aCol; aCol = hCol; hCol = ti;
		}
		for (r = aAbs; r <= hAbs; r++) {
			float ya = inner.y + (float)(r - topAbs) * lineH - frac;
			int from = (r == aAbs) ? aCol : 0;
			int to = (r == hAbs) ? hCol : t->cols;
			if (ya + lineH < inner.y || ya > inner.y + inner.h) continue;
			if (to > from)
				Gfx_FillRect(g, Ui_Rect(inner.x + (float)from * cellW, ya,
					(float)(to - from) * cellW, lineH),
					Ui_ColorAlpha(th->blue, 90));
		}
	}

	if (focused && t->blinkOn && t->cursorVisible) {
		int crow = t->buf->cursorAbs - topAbs;
		if (crow >= 0 && crow < paintRows && t->buf->cursorCol < t->cols) {
			float cx = inner.x + (float)t->buf->cursorCol * cellW;
			float cy = inner.y + (float)crow * lineH - frac;
			Gfx_FillRect(g, Ui_Rect(cx, cy, 2.0f, lineH), th->text);
		}
	}
	Gfx_PopClip(g);

	if (t->hasNewOutput)
		Gfx_Text(g, th->fSmall, "有新输出",
			Ui_Rect(inner.x + inner.w - 72, inner.y + inner.h - 18, 68, 16),
			th->gold, GFX_TEXT_RIGHT | GFX_TEXT_VCENTER);

	UiScrollView_End(&t->sv, ui);
	return 0;
}

/* ── 查询 ─────────────────────────────────────────────────────────── */

int UiTerm_CellAt(const UiTerm *t, int absRow, int col, UiTermCell *out)
{
	TermLine *ln;
	if (!t || !out) return 0;
	ln = buf_at(t->buf, absRow);
	if (!ln || col < 0 || col >= ln->cols) return 0;
	out->content = ln->cell[col * CELL_SLOTS];
	out->fg = ln->cell[col * CELL_SLOTS + 1];
	out->bg = ln->cell[col * CELL_SLOTS + 2];
	return 1;
}

int UiTerm_LineCount(const UiTerm *t)
{
	return (t && t->buf) ? t->buf->count : 0;
}

int UiTerm_FirstRow(const UiTerm *t)
{
	return (t && t->buf) ? t->buf->base : 0;
}
