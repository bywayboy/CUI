#ifndef CUI_UI_C_SYMBOLS_H
#define CUI_UI_C_SYMBOLS_H

#include <windows.h>

typedef enum UiCSymbolKind {
	UI_CSYM_FUNCTION = 0,
	UI_CSYM_STRUCT,
	UI_CSYM_UNION,
	UI_CSYM_ENUM,
	UI_CSYM_TYPEDEF,
	UI_CSYM_VARIABLE,
	UI_CSYM_PARAMETER,
	UI_CSYM_MACRO
} UiCSymbolKind;

#define UI_CSYM_F_DEFINITION 0x01u
#define UI_CSYM_F_LOCAL      0x02u
#define UI_CSYM_F_PARAMETER  0x04u
#define UI_CSYM_F_STATIC     0x08u
#define UI_CSYM_KIND_ALL     0xffu

typedef struct UiCSymbol {
	const wchar_t *name;
	const wchar_t *signature;
	int kind;
	unsigned flags;
	int line;
	int declOffset;
	int nameOffset;
	int endOffset;
	int parent;
	int scopeEnd;
} UiCSymbol;

typedef struct UiCSymbolIndex {
	UiCSymbol *symbols;
	int count;
	int cap;
	wchar_t *pool;
	int poolLen;
	int poolCap;
	unsigned revision;
} UiCSymbolIndex;

void UiCSymbolIndex_Init(UiCSymbolIndex *idx);
void UiCSymbolIndex_Shutdown(UiCSymbolIndex *idx);
void UiCSymbolIndex_Clear(UiCSymbolIndex *idx);
/* 全部解析在临时缓冲完成; 失败保留上次有效索引. 返回 1 = 成功. */
int UiCSymbolIndex_ParseWide(UiCSymbolIndex *idx, const wchar_t *text, int len);
int UiCSymbolIndex_ParseUtf8(UiCSymbolIndex *idx, const char *text);

const UiCSymbol *UiCSymbolIndex_At(const UiCSymbolIndex *idx, int ordinal);
/* 返回名称覆盖 offset 的声明; 多个声明时取最近的名称起点. */
const UiCSymbol *UiCSymbolIndex_FindAt(const UiCSymbolIndex *idx, int offset);
/* 精确 > 前缀 > 子串; 同级局部/参数优先, 再按距离与种类稳定排序.
 * caret < 0 时不按作用域过滤. 返回写入数量, 指针有效期至下次解析/清理. */
int UiCSymbolIndex_Query(const UiCSymbolIndex *idx, const wchar_t *prefix,
	int caret, unsigned kindMask, const UiCSymbol **out, int cap);

#endif
