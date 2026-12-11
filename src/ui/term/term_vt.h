/*
 * term_vt.h - 终端转义序列解析器（无窗口/无绘制依赖）
 *
 * 表驱动状态机: index = (state << 8) | byte, value = action | (next << 8).
 * params/collect 分离, ZDM (空主参数 = 0, 空子参数 = -1), OSC/字符串流式回调.
 * 状态跨 Feed 调用保留: 一帧只喂部分字节也能续解析, 只有 Reset 才同步.
 * 输入是 UTF-8 字节; print 回调给出 UTF-16 码元 (代理对保留).
 */
#ifndef CUI_TERM_VT_H
#define CUI_TERM_VT_H

#include <stdint.h>

#define TERM_VT_MAX_PARAMS 24
#define TERM_VT_MAX_VALUES 48
#define TERM_VT_MAX_COLLECT 3
#define TERM_VT_OSC_CAP 256

typedef struct TermVtParams {
	int v[TERM_VT_MAX_VALUES];       /* 展平值: 主参数 + 其后的子参数 */
	unsigned char start[TERM_VT_MAX_PARAMS];
	unsigned char count[TERM_VT_MAX_PARAMS];
	int n;                           /* 主参数个数 */
	int nv;                          /* 展平值个数 */
} TermVtParams;

typedef struct TermVt {
	int state;
	unsigned int collect;            /* prefix + 最多 2 个 intermediate */
	TermVtParams params;

	/* UTF-8 增量解码: 跨 chunk 保留 */
	unsigned int cp;
	int need;
	int have;
	unsigned int minCp;

	/* OSC 累积 */
	int oscId;
	int oscHeadDone;                 /* 0 = 还在读 "数字;" */
	unsigned short osc[TERM_VT_OSC_CAP];
	int oscLen;
} TermVt;

typedef void (*TermVtPrintFn)(void *user, const unsigned short *chars, int len);
typedef void (*TermVtExecuteFn)(void *user, unsigned char c);
typedef void (*TermVtCsiFn)(void *user, unsigned int ident, const TermVtParams *p);
typedef void (*TermVtEscFn)(void *user, unsigned int ident);
typedef void (*TermVtOscFn)(void *user, int id, const unsigned short *data, int len);

typedef struct TermVtSink {
	TermVtPrintFn print;
	TermVtExecuteFn execute;
	TermVtCsiFn csi;
	TermVtEscFn esc;
	TermVtOscFn osc;
	void *user;
} TermVtSink;

void TermVt_Init(TermVt *vt);
void TermVt_Reset(TermVt *vt);
void TermVt_Parse(TermVt *vt, const TermVtSink *sink,
	const unsigned char *bytes, int len);

/* 参数读取助手: 第 i 个主参数, 缺参时返回 def. */
int TermVt_Param(const TermVtParams *p, int i, int def);
/* 第 i 个主参数的第 j 个子参数, 缺失返回 def. */
int TermVt_Sub(const TermVtParams *p, int i, int j, int def);

#endif /* CUI_TERM_VT_H */
