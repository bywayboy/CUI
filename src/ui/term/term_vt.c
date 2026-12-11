/*
 * term_vt.c - 表驱动 VT 解析器
 *
 * 状态/动作编码参考 xterm.js EscapeSequenceParser; 去掉 Promise 异步 handler
 * 和 JS 对象表, 全部用同步函数指针与静态 uint16 转移表 (0CRT 友好).
 */
#include <windows.h>
#include "ui/term/term_vt.h"

enum {
	ST_GROUND = 0, ST_ESC, ST_ESC_INT,
	ST_CSI_ENTRY, ST_CSI_PARAM, ST_CSI_INT, ST_CSI_IGNORE,
	ST_OSC_STRING, ST_SOS_PM, ST_DCS_IGNORE, ST_APC_IGNORE,
	ST_MAX
};

enum {
	ACT_NONE = 0, ACT_PRINT, ACT_EXECUTE, ACT_CLEAR, ACT_COLLECT,
	ACT_PARAM, ACT_CSI_DISPATCH, ACT_ESC_DISPATCH,
	ACT_OSC_START, ACT_OSC_PUT, ACT_OSC_END,
	ACT_IGNORE, ACT_ERROR
};

#define MK(a, n) ((unsigned short)((a) | ((n) << 8)))
#define ACT_OF(t) ((int)((t) & 0xFF))
#define NEXT_OF(t) ((int)((t) >> 8))

static unsigned short g_vtTable[ST_MAX * 256];
static int g_vtTableReady;

static void params_reset(TermVtParams *p);

static void vt_set(int st, int b, int action, int next)
{
	g_vtTable[st * 256 + b] = MK(action, next);
}

static void vt_build_table(void)
{
	int s, b;
	if (g_vtTableReady) return;
	for (s = 0; s < ST_MAX * 256; s++) g_vtTable[s] = MK(ACT_ERROR, ST_GROUND);

	/* GROUND */
	for (b = 0x20; b < 0x7F; b++) vt_set(ST_GROUND, b, ACT_PRINT, ST_GROUND);
	/* 0x80-0xBF 是 UTF-8 续字节, 必须整体交给 vt_utf8_byte 解码.
	 * 之前只覆盖 0xA0, 低区间续字节落到 ACT_ERROR, 导致 "一"(E4 B8 80)、
	 * "こ"(E3 81 93) 这类字符在中途被截断 —— 直接丢字/乱码.
	 * 输入约定是 UTF-8, 裸 C1 控制符 (0x9B 等) 不会单独出现, 不再单独映射. */
	for (b = 0x80; b < 0xC0; b++) vt_set(ST_GROUND, b, ACT_PRINT, ST_GROUND);
	vt_set(ST_GROUND, 0xA0, ACT_PRINT, ST_GROUND);       /* >=0xA0 归一化 */
	for (b = 0x00; b < 0x18; b++) vt_set(ST_GROUND, b, ACT_EXECUTE, ST_GROUND);
	vt_set(ST_GROUND, 0x18, ACT_EXECUTE, ST_GROUND);
	vt_set(ST_GROUND, 0x19, ACT_EXECUTE, ST_GROUND);
	vt_set(ST_GROUND, 0x1A, ACT_EXECUTE, ST_GROUND);
	for (b = 0x1C; b < 0x20; b++) vt_set(ST_GROUND, b, ACT_EXECUTE, ST_GROUND);
	vt_set(ST_GROUND, 0x7F, ACT_IGNORE, ST_GROUND);
	vt_set(ST_GROUND, 0x1B, ACT_CLEAR, ST_ESC);

	/* ESC / ESC intermediate */
	for (b = 0x20; b < 0x30; b++) {
		vt_set(ST_ESC, b, ACT_COLLECT, ST_ESC_INT);
		vt_set(ST_ESC_INT, b, ACT_COLLECT, ST_ESC_INT);
	}
	for (b = 0x30; b < 0x7F; b++) {
		vt_set(ST_ESC, b, ACT_ESC_DISPATCH, ST_GROUND);
		vt_set(ST_ESC_INT, b, ACT_ESC_DISPATCH, ST_GROUND);
	}
	/* 这几个必须覆盖上面 ESC final-byte 的通用规则 */
	vt_set(ST_ESC, '[', ACT_CLEAR, ST_CSI_ENTRY);
	vt_set(ST_ESC, ']', ACT_OSC_START, ST_OSC_STRING);
	vt_set(ST_ESC, 'P', ACT_IGNORE, ST_DCS_IGNORE);
	vt_set(ST_ESC, 'X', ACT_IGNORE, ST_SOS_PM);
	vt_set(ST_ESC, '^', ACT_IGNORE, ST_SOS_PM);
	vt_set(ST_ESC, '_', ACT_IGNORE, ST_APC_IGNORE);
	vt_set(ST_ESC, 0x1B, ACT_CLEAR, ST_ESC);
	vt_set(ST_ESC, 0x7F, ACT_IGNORE, ST_GROUND);
	vt_set(ST_ESC_INT, 0x1B, ACT_CLEAR, ST_ESC);

	/* CSI */
	for (b = 0x20; b < 0x30; b++) {
		vt_set(ST_CSI_ENTRY, b, ACT_COLLECT, ST_CSI_INT);
		vt_set(ST_CSI_PARAM, b, ACT_COLLECT, ST_CSI_INT);
		vt_set(ST_CSI_INT, b, ACT_COLLECT, ST_CSI_INT);
	}
	for (b = 0x30; b < 0x3C; b++) {
		vt_set(ST_CSI_ENTRY, b, ACT_PARAM, ST_CSI_PARAM);
		vt_set(ST_CSI_PARAM, b, ACT_PARAM, ST_CSI_PARAM);
	}
	for (b = 0x3C; b < 0x40; b++) {
		vt_set(ST_CSI_ENTRY, b, ACT_COLLECT, ST_CSI_PARAM);
		vt_set(ST_CSI_PARAM, b, ACT_IGNORE, ST_CSI_IGNORE);
	}
	for (b = 0x40; b < 0x7F; b++) {
		vt_set(ST_CSI_ENTRY, b, ACT_CSI_DISPATCH, ST_GROUND);
		vt_set(ST_CSI_PARAM, b, ACT_CSI_DISPATCH, ST_GROUND);
		vt_set(ST_CSI_INT, b, ACT_CSI_DISPATCH, ST_GROUND);
		vt_set(ST_CSI_IGNORE, b, ACT_IGNORE, ST_GROUND);
	}
	vt_set(ST_CSI_ENTRY, 0x1B, ACT_CLEAR, ST_ESC);
	vt_set(ST_CSI_PARAM, 0x1B, ACT_CLEAR, ST_ESC);
	vt_set(ST_CSI_INT, 0x1B, ACT_CLEAR, ST_ESC);
	vt_set(ST_CSI_IGNORE, 0x1B, ACT_CLEAR, ST_ESC);
	vt_set(ST_CSI_ENTRY, 0x18, ACT_IGNORE, ST_GROUND);
	vt_set(ST_CSI_ENTRY, 0x1A, ACT_IGNORE, ST_GROUND);

	/* OSC: BEL / ST / ESC 终止; 0x1B 结束后继续按 ESC 解析 */
	for (b = 0x20; b < 0x7F; b++) vt_set(ST_OSC_STRING, b, ACT_OSC_PUT, ST_OSC_STRING);
	vt_set(ST_OSC_STRING, 0xA0, ACT_OSC_PUT, ST_OSC_STRING);
	vt_set(ST_OSC_STRING, 0x07, ACT_OSC_END, ST_GROUND);
	vt_set(ST_OSC_STRING, 0x9C, ACT_OSC_END, ST_GROUND);
	vt_set(ST_OSC_STRING, 0x1B, ACT_OSC_END, ST_ESC);
	vt_set(ST_OSC_STRING, 0x18, ACT_OSC_END, ST_GROUND);
	vt_set(ST_OSC_STRING, 0x1A, ACT_OSC_END, ST_GROUND);

	/* 字符串类序列: 只用到末尾, 载荷丢弃 */
	for (b = 0x00; b < 0x100; b++) {
		vt_set(ST_SOS_PM, b, ACT_IGNORE, ST_SOS_PM);
		vt_set(ST_DCS_IGNORE, b, ACT_IGNORE, ST_DCS_IGNORE);
		vt_set(ST_APC_IGNORE, b, ACT_IGNORE, ST_APC_IGNORE);
	}
	vt_set(ST_SOS_PM, 0x9C, ACT_IGNORE, ST_GROUND);
	vt_set(ST_SOS_PM, 0x1B, ACT_IGNORE, ST_ESC);
	vt_set(ST_SOS_PM, 0x07, ACT_IGNORE, ST_GROUND);
	vt_set(ST_DCS_IGNORE, 0x9C, ACT_IGNORE, ST_GROUND);
	vt_set(ST_DCS_IGNORE, 0x1B, ACT_IGNORE, ST_ESC);
	vt_set(ST_APC_IGNORE, 0x9C, ACT_IGNORE, ST_GROUND);
	vt_set(ST_APC_IGNORE, 0x1B, ACT_IGNORE, ST_ESC);
	g_vtTableReady = 1;
}

void TermVt_Init(TermVt *vt)
{
	if (!vt) return;
	vt_build_table();
	TermVt_Reset(vt);
}

void TermVt_Reset(TermVt *vt)
{
	if (!vt) return;
	vt->state = ST_GROUND;
	vt->collect = 0;
	vt->cp = 0;
	vt->need = 0;
	vt->have = 0;
	vt->minCp = 0;
	vt->oscId = 0;
	vt->oscHeadDone = 0;
	vt->oscLen = 0;
	params_reset(&vt->params);
}

static void params_reset(TermVtParams *p)
{
	int i;
	p->n = 1;
	p->nv = 1;
	p->v[0] = 0;
	for (i = 0; i < TERM_VT_MAX_PARAMS; i++) { p->start[i] = 0; p->count[i] = 0; }
}

static void param_add(TermVtParams *p, int value)
{
	if (p->n >= TERM_VT_MAX_PARAMS || p->nv >= TERM_VT_MAX_VALUES) return;
	p->start[p->n] = (unsigned char)p->nv;
	p->count[p->n] = 0;
	p->v[p->nv++] = value;
	p->n++;
}

static void sub_add(TermVtParams *p, int value)
{
	if (p->n <= 0 || p->nv >= TERM_VT_MAX_VALUES) return;
	p->count[p->n - 1]++;
	p->v[p->nv++] = value;
}

static void param_digit(TermVtParams *p, int d)
{
	int *v;
	if (p->nv <= 0 || p->nv >= TERM_VT_MAX_VALUES) return;
	v = &p->v[p->nv - 1];
	if (*v < 0) *v = d;
	else if (*v < 100000000) *v = *v * 10 + d;
}

int TermVt_Param(const TermVtParams *p, int i, int def)
{
	if (!p || i < 0 || i >= p->n) return def;
	return p->v[p->start[i]];
}

int TermVt_Sub(const TermVtParams *p, int i, int j, int def)
{
	int k;
	if (!p || i < 0 || i >= p->n || j < 0 || j >= p->count[i]) return def;
	k = p->start[i] + 1 + j;
	if (k >= p->nv || p->v[k] < 0) return def;
	return p->v[k];
}

/* ── UTF-8 -> UTF-16 ──────────────────────────────────────────────── */

typedef struct VtOut {
	unsigned short *buf;
	int n;
	int cap;
	TermVtPrintFn fn;
	void *user;
} VtOut;

static void out_flush(VtOut *o)
{
	if (o->n > 0 && o->fn) o->fn(o->user, o->buf, o->n);
	o->n = 0;
}

static void out_one(void *user, unsigned int cp)
{
	VtOut *o = (VtOut *)user;
	if (cp > 0xFFFF) {
		cp -= 0x10000;
		if (o->n + 2 > o->cap) out_flush(o);
		o->buf[o->n++] = (unsigned short)(0xD800 + (cp >> 10));
		o->buf[o->n++] = (unsigned short)(0xDC00 + (cp & 0x3FF));
	} else {
		if (o->n + 1 > o->cap) out_flush(o);
		o->buf[o->n++] = (unsigned short)cp;
	}
}

static void osc_one(void *user, unsigned int cp)
{
	TermVt *vt = (TermVt *)user;
	if (cp > 0xFFFF) cp = 0xFFFD;
	if (vt->oscLen + 1 < TERM_VT_OSC_CAP)
		vt->osc[vt->oscLen++] = (unsigned short)cp;
}

/* byte 为序列字节; user 是 VtOut* (print) 或 TermVt* (OSC) */
static void vt_utf8_byte(TermVt *vt, unsigned char b, void (*emit)(void *, unsigned int), void *user)
{
	unsigned int cp;
	if (vt->need == 0) {
		if (b < 0x80) { emit(user, b); return; }
		if (b >= 0xC2 && b <= 0xDF) {
			vt->cp = b & 0x1F; vt->need = 1; vt->have = 0; vt->minCp = 0x80;
		} else if (b >= 0xE0 && b <= 0xEF) {
			vt->cp = b & 0x0F; vt->need = 2; vt->have = 0; vt->minCp = 0x800;
		} else if (b >= 0xF0 && b <= 0xF4) {
			vt->cp = b & 0x07; vt->need = 3; vt->have = 0; vt->minCp = 0x10000;
		} else {
			emit(user, 0xFFFD);
		}
		return;
	}
	if ((b & 0xC0) != 0x80) {
		vt->need = 0;
		emit(user, 0xFFFD);
		vt_utf8_byte(vt, b, emit, user);
		return;
	}
	vt->cp = (vt->cp << 6) | (b & 0x3F);
	vt->have++;
	if (vt->have < vt->need) return;
	cp = vt->cp;
	vt->need = 0;
	if (cp < vt->minCp || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
		cp = 0xFFFD;
	emit(user, cp);
}

static void osc_start(TermVt *vt)
{
	vt->oscId = 0;
	vt->oscHeadDone = 0;
	vt->oscLen = 0;
	vt->need = 0;
	vt->have = 0;
}

static void osc_put(TermVt *vt, unsigned char b)
{
	/* OSC 头不进入文本: "数字;" 解析成 id, 之后才是载荷 */
	if (!vt->oscHeadDone) {
		if (b == ';') { vt->oscHeadDone = 1; return; }
		if (b >= '0' && b <= '9') {
			vt->oscId = vt->oscId * 10 + (b - '0');
			return;
		}
		vt->oscHeadDone = 1;
	}
	vt_utf8_byte(vt, b, osc_one, vt);
}

void TermVt_Parse(TermVt *vt, const TermVtSink *sink,
	const unsigned char *bytes, int len)
{
	int i = 0;
	unsigned short outBuf[128];
	VtOut out;
	if (!vt || !sink || !bytes || len <= 0) return;
	vt_build_table();
	out.buf = outBuf; out.n = 0; out.cap = 128;
	out.fn = sink->print; out.user = sink->user;

	while (i < len) {
		unsigned char b = bytes[i];
		unsigned char key = b >= 0xA0 ? 0xA0 : b;
		unsigned short tr = g_vtTable[vt->state * 256 + key];
		int action = ACT_OF(tr);
		int next = NEXT_OF(tr);

		if (action == ACT_PRINT) {
			/* 连续可打印区间合并成一次回调 */
			while (i < len) {
				unsigned char c = bytes[i];
				unsigned char k = c >= 0xA0 ? 0xA0 : c;
				unsigned short t = g_vtTable[vt->state * 256 + k];
				if (ACT_OF(t) != ACT_PRINT || NEXT_OF(t) != vt->state) break;
				vt_utf8_byte(vt, c, out_one, &out);
				i++;
			}
			vt->state = next;
			continue;
		}

		/* 累积的文本必须在任何改变光标/状态的动作之前落地, 否则
		 * CSI H 这类动作会把先前攒下的字符写到错误位置. */
		out_flush(&out);
		switch (action) {
		case ACT_EXECUTE:
			if (sink->execute) sink->execute(sink->user, b);
			break;
		case ACT_CLEAR:
			params_reset(&vt->params);
			vt->collect = 0;
			break;
		case ACT_COLLECT:
			if (vt->collect >> 24 == 0) vt->collect = (vt->collect << 8) | b;
			break;
		case ACT_PARAM:
			if (b == ';') param_add(&vt->params, 0);
			else if (b == ':') sub_add(&vt->params, -1);
			else if (b >= '0' && b <= '9') param_digit(&vt->params, b - '0');
			break;
		case ACT_CSI_DISPATCH:
			if (sink->csi) sink->csi(sink->user, (vt->collect << 8) | b, &vt->params);
			break;
		case ACT_ESC_DISPATCH:
			if (sink->esc) sink->esc(sink->user, (vt->collect << 8) | b);
			break;
		case ACT_OSC_START:
			osc_start(vt);
			break;
		case ACT_OSC_PUT:
			osc_put(vt, b);
			break;
		case ACT_OSC_END:
			if (sink->osc)
				sink->osc(sink->user, vt->oscId, vt->osc, vt->oscLen);
			break;
		case ACT_IGNORE:
		case ACT_ERROR:
		case ACT_NONE:
		default:
			break;
		}
		vt->state = next;
		i++;
	}
	out_flush(&out);
}
