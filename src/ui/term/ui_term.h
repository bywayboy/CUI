/*
 * ui_term.h - 固定字符网格终端控件
 *
 * 前端只认字节流: Feed 写入 UTF-8 输出, InputFn 发出用户输入.
 *
 * 行模型: 环形数组 + 绝对行号.
 *   base      最旧一行的绝对行号, 淘汰行时自增, 永不回退
 *   count     当前行数 (<= cap)
 *   cursorAbs 光标绝对行号
 * 用绝对行号而不是"相对 head 的索引", 是因为淘汰行会让所有相对索引
 * 同时偏移, 极易出现"一加一减抵消"式的隐式约定; 绝对行号则只在 base
 * 自增时统一平移, 定位永远直观.
 *
 * Feed 只允许 GUI 线程调用; 后端读线程须自行归位 (APC / PostMessage).
 */
#ifndef CUI_UI_TERM_H
#define CUI_UI_TERM_H

#include <stdint.h>
#include "ui/ui_context.h"
#include "ui/ui_ime.h"
#include "ui/ui_scroll.h"
#include "ui/term/term_vt.h"

#define UI_TERM_DEFAULT_COLS 80
#define UI_TERM_DEFAULT_ROWS 24
#define UI_TERM_DEFAULT_SCROLLBACK 2000

/* 文本区相对控件外框的内缩 (DIP). 绘制与命中都由内部扣掉, 外部据此算
 * cols/rows, 否则满行会被边框压住或者多算一列挤出一条横向滚动条. */
#define UI_TERM_PAD_X 8.0f
#define UI_TERM_PAD_Y 6.0f

/* cell 打包: bits0-15 UTF-16 码元, bits16-23 属性, bits24-25 列宽.
 * 列宽 1 = 窄字符, 2 = 宽字符首 cell, 0 = 宽字符续 cell.
 * fg/bg 为 0xAARRGGBB; bg alpha = 0 表示该列不填底色 (透出控件背景). */
#define UTC_CHAR_MASK  0x0000FFFFu
#define UTC_ATTR_SHIFT 16
#define UTC_ATTR_MASK  0x00FF0000u
#define UTC_WIDTH_SHIFT 24
#define UTC_WIDTH_MASK 0x03000000u

enum {
	UTA_BOLD, UTA_DIM, UTA_ITALIC, UTA_UNDER,
	UTA_BLINK, UTA_REVERSE, UTA_CONCEAL
};
#define UTA_FLAG(i) (1u << (UTC_ATTR_SHIFT + (i)))

typedef struct UiTermCell {
	uint32_t content;
	uint32_t fg;
	uint32_t bg;
} UiTermCell;

/* 一行 = cols 个 cell, 每个 cell 3 个 uint32. 行独占自己的内存. */
typedef struct TermLine {
	uint32_t *cell;
	int cols;
	unsigned char dirty;
	unsigned char wrapped;
} TermLine;

typedef struct TermBuf {
	TermLine **lines;      /* 环形指针数组, 库分配/释放 */
	int cap;               /* 容量 */
	int count;             /* 当前行数 */
	int head;              /* lines[head] 是最旧行 */
	int base;              /* 最旧行的绝对行号 */
	int cursorAbs;         /* 光标绝对行号 */
	int cursorCol;
	int savedAbs, savedCol;
	int wrapPending;
} TermBuf;

typedef void (*UiTermInputFn)(const char *bytes, int len, void *user);
typedef void (*UiTermTitleFn)(const wchar_t *title, void *user);

typedef struct UiTerm {
	UiId id;
	UiScrollView sv;
	UiEdit imeEdit;
	UiIme *ime;
	UiContext *ui;        /* 首帧记下: Feed 在 GUI 线程据此失效文本区 */

	int cols, rows, scrollback;
	TermBuf main;
	TermBuf alt;
	TermBuf *buf;          /* 指向 main 或 alt */

	TermVt vt;
	uint32_t defFg, defBg, curFg, curBg, curAttr;

	/* GUI 线程字节队列: Feed 追加, 每帧按预算 drain */
	unsigned char *feed;
	int feedCap, feedLen, feedHead;

	UiTermInputFn inputFn;
	void *inputUser;
	UiTermTitleFn titleFn;
	void *titleUser;

	Gfx *gfx;
	GfxFont *font;
	wchar_t fontFamily[32];
	float fontSize;
	int fontWeight;
	float cellW, lineH;

	/* 选区: 绝对行 + 列, 与滚动位置解耦 */
	int selSet, selecting;
	int selAnchorAbs, selAnchorCol;
	int selHeadAbs, selHeadCol;

	int blinkOn, wasFocused, needBottom, hasNewOutput;
	int follow;            /* 上一帧是否贴底: 贴底才跟随新输出, 上翻后不抢滚动条 */

	/* 屏幕状态. 滚动区是 0 基屏幕行 (含两端), 缺省整屏.
	 * 全屏程序 (ncurses/dialog) 靠它做局部滚动, 没有它内容会整屏乱跑. */
	int regTop, regBot;
	int charsetG0, charsetG1, charsetShift;  /* 0 = ASCII, 1 = DEC 特殊图形 */
	int cursorVisible;     /* CSI ?25h/l */
	int appCursorKeys;     /* CSI ?1h/l: 方向键发 ESC O x */
	int autowrap;          /* CSI ?7h/l */
	int bracketedPaste;    /* CSI ?2004h/l: 粘贴要包 ESC[200~ */
	/* 鼠标上报 (CSI ?1000/1002/1003 位掩码: 1 按键, 2 拖动, 4 任意移动)
	 * + CSI ?1006 SGR 编码. 开着时本地选区让位, 事件报给子进程. */
	int mouseMode, mouseSgr;
	int mouseLastCol, mouseLastRow;
	int mouseBtnDown;      /* 已报过按下, 后续移动/抬起才成立 */
	int altSaveSet, altSaveAbs, altSaveCol;  /* CSI ?1049h/l 的光标保存 */
	UiRect rc;

	/* 逐字符绘制的 UTF-8 临时缓冲 */
	char *u8;
	int u8Cap;
} UiTerm;

void UiTerm_Init(UiTerm *t, UiId id, int cols, int rows, int scrollback);
void UiTerm_Shutdown(UiTerm *t);
void UiTerm_AttachIme(UiTerm *t, UiIme *ime);
void UiTerm_SetInputHandler(UiTerm *t, UiTermInputFn fn, void *user);
void UiTerm_SetTitleHandler(UiTerm *t, UiTermTitleFn fn, void *user);
void UiTerm_SetFont(UiTerm *t, const wchar_t *family, float sizeDip, int weight);

/* 仅 GUI 线程调用. 字节复制进内部队列, 下一帧解析. */
void UiTerm_Feed(UiTerm *t, const unsigned char *bytes, int len);
/* 立即解析队列中的一段 (上限 64 KiB); UiTerm_Ui 内部每帧自动调用.
 * headless 回放/测试可在无 Gfx 时直接调用. */
void UiTerm_Pump(UiTerm *t);
void UiTerm_Reset(UiTerm *t);
void UiTerm_Resize(UiTerm *t, int cols, int rows);

int  UiTerm_Ui(UiTerm *t, UiContext *ui, UiRect rc, int enabled);
void UiTerm_Tick(UiTerm *t, UiContext *ui, float dtMs);
int  UiTerm_Key(UiTerm *t, UiContext *ui, UINT vk);
int  UiTerm_Char(UiTerm *t, UiContext *ui, wchar_t ch);
/* 鼠标上报 (?1000/1002/1003 + ?1006): UiTerm_Ui 每帧调用. 单独导出便于
 * headless 断言; inner 是文本区, frac 是亚行滚动偏移. 返回 1 = 本帧事件
 * 已报给子进程 (含被去重的移动), 调用方不要再做本地选区. */
int  UiTerm_MouseEvents(UiTerm *t, UiContext *ui, UiRect inner, float frac);
void UiTerm_OnIme(UiTerm *t, UiContext *ui);
void UiTerm_Blink(UiTerm *t, UiContext *ui);
int  UiTerm_Busy(const UiTerm *t);

/* 测试/自动化: 绝对行号, 0 基列. 返回 0 = 越界.
 * 有效绝对行号区间是 [UiTerm_FirstRow, UiTerm_FirstRow + UiTerm_LineCount). */
int  UiTerm_CellAt(const UiTerm *t, int absRow, int col, UiTermCell *out);
int  UiTerm_LineCount(const UiTerm *t);
int  UiTerm_FirstRow(const UiTerm *t);

#endif /* CUI_UI_TERM_H */
