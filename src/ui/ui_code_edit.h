/*
 * ui_code_edit.h - 带行号的代码编辑/查看组件
 *
 * 复用 UiTextArea (软换行 + 垂直滚动 + 选区 + 复制/粘贴);
 * 左侧行号沟槽通过滚动视口 padding 预留, 文本不会被行号覆盖.
 * 行号只在逻辑行首的视觉行绘制: 一个长行软换行后不会重复编号.
 *
 * 默认可编辑; 查看生成代码时调用 UiCodeEdit_SetReadonly(1).
 * 编辑习惯对齐代码编辑器: Tab 补到 4 字符制表位, Shift+Tab 反缩进,
 * Enter 保留当前行缩进, 行首缩进内左右键按 4 字符跳, Home 在
 * "首个非空白 / 行首"间切换. 载入文本中的 '\t' 按 4 空格展开.
 * Ctrl+Z/Ctrl+Y/Ctrl+Shift+Z 提供不限次数的撤销/重做; 连续输入合并,
 * 重新载入文本会清空历史. enabled=0 时不绘制行号 (UiTextArea 的禁用路径不读取滚动 padding).
 */
#ifndef CUI_UI_CODE_EDIT_H
#define CUI_UI_CODE_EDIT_H

#include "ui/ui_textarea.h"

/* 语法着色 token 类别; UI_CT_TEXT 用主题正文色. */
typedef enum UiCodeTokenKind {
	UI_CT_TEXT = 0,
	UI_CT_KEYWORD,
	UI_CT_TYPE,
	UI_CT_STRING,
	UI_CT_COMMENT,
	UI_CT_NUMBER,
	UI_CT_PREPROC,
	UI_CT_FUNCTION,   /* 标识符后跟 '(': 函数声明/调用 */
	UI_CT_CONSTANT,   /* 全大写标识符: 宏/常量 */
	UI_CT_ESCAPE,     /* 字符串/字符内的转义序列 */
	UI_CT_VARIABLE    /* 其余标识符 (变量/参数/成员) */
} UiCodeTokenKind;

typedef struct UiCodeSyntaxColors {
	UiColor keyword;
	UiColor type;     /* 内建类型与 PascalCase 自定义类型 */
	UiColor string;
	UiColor comment;
	UiColor number;
	UiColor preproc;
	UiColor function;
	UiColor constant;
	UiColor escape;
	UiColor variable;
} UiCodeSyntaxColors;

typedef struct UiCodeEdit {
	UiTextArea ta;
	int showGutter;       /* 默认 1 */
	int syntax;           /* 默认 1: C/C++ 语法着色 */
	float basePadLeft;    /* UiTextArea 原始内边距, 用于关闭行号时还原 */
	float basePadTop;

	unsigned char *tok;   /* 每个 wchar 的 UiCodeTokenKind 缓存 */
	int tokCap;
	int tokLen;
	int tokDirty;

	void *undoLog;
	void *redoLog;
	int undoCount, undoCap;
	int redoCount, redoCap;
	int historyGroup;
	int historyWatchValid;
	int historyWatchCaret, historyWatchAnchor;

	unsigned textRev;
	int caretGeomValid;
	int caretGeomCaret;
	unsigned caretGeomRev;
	float caretGeomX, caretGeomY, caretGeomH;

	char *drawU8;         /* 着色重绘的 UTF-8 临时缓冲 */
	int drawCap;

	int colorsSet;        /* 1 = 调用方自定义了调色板 */
	UiCodeSyntaxColors colors;   /* 绘制时解析成实际颜色 */
} UiCodeEdit;

void UiCodeEdit_Init(UiCodeEdit *ce, UiId id);
void UiCodeEdit_Shutdown(UiCodeEdit *ce);
void UiCodeEdit_AttachIme(UiCodeEdit *ce, UiIme *ime);
void UiCodeEdit_SetTextUtf8(UiCodeEdit *ce, const char *s);
void UiCodeEdit_SetReadonly(UiCodeEdit *ce, int readonly);
void UiCodeEdit_SetShowGutter(UiCodeEdit *ce, int show);
/* C/C++ 语法着色 (默认开). 关闭后整段用主题正文色. */
void UiCodeEdit_SetSyntax(UiCodeEdit *ce, int enabled);
int  UiCodeEdit_SyntaxEnabled(const UiCodeEdit *ce);
/* NULL = 恢复按主题计算的默认配色; 切换主题后默认配色自动跟随. */
void UiCodeEdit_SetSyntaxColors(UiCodeEdit *ce,
	const UiCodeSyntaxColors *colors);

/* 文本位置上的 token 类别; 编辑后缓存按需重建. -1 = 越界. */
int  UiCodeEdit_TokenAt(UiCodeEdit *ce, int pos);

/* 不限条数的撤销/重做; 返回 1 = 实际改变了文本. 只读模式不执行. */
int  UiCodeEdit_Undo(UiCodeEdit *ce);
int  UiCodeEdit_Redo(UiCodeEdit *ce);
int  UiCodeEdit_CanUndo(const UiCodeEdit *ce);
int  UiCodeEdit_CanRedo(const UiCodeEdit *ce);

/* 把光标处的标识符扩成选区 (双击选词; 光标在空白处时脱字符不动). */
void UiCodeEdit_SelectWordAtCaret(UiCodeEdit *ce);

void UiCodeEdit_GotoOffset(UiCodeEdit *ce, int pos);
/* 原子范围替换并记入撤销历史; 返回 1 = 文本改变. caret/anchor < 0 时置于新文本末尾. */
int UiCodeEdit_ReplaceRange(UiCodeEdit *ce, int start, int oldLen,
	const wchar_t *newText, int caret, int anchor);
/* 接受自动完成: 与紧邻的连续前缀输入合并为同一条撤销记录. */
int UiCodeEdit_ReplaceRangeCompletion(UiCodeEdit *ce, int start, int oldLen,
	const wchar_t *newText, int caret);
/* 最近一次绘制缓存的光标几何; 文本或光标变化后返回 0, 需先绘制一帧. */
int UiCodeEdit_CaretRect(UiCodeEdit *ce, UiRect *out);
/* 单调文本版本, 用于符号索引与补全缓存失效. 光标移动不改变版本. */
unsigned UiCodeEdit_TextRevision(const UiCodeEdit *ce);

/* 逻辑行数 (按 '\n' 计; 空文本为 1). */
int  UiCodeEdit_LineCount(const UiCodeEdit *ce);
/* 光标所在逻辑行 (1 基). */
int  UiCodeEdit_CaretLine(const UiCodeEdit *ce);
/* 跳转到行首 (1 基; 越界夹到首/末行), 下次绘制自动滚动到可见区. */
void UiCodeEdit_GotoLine(UiCodeEdit *ce, int line);

/* 画字段; 返回 1 = 本帧文本被修改. */
int  Ui_CodeEdit(UiCodeEdit *ce, UiContext *ui, UiRect rc, int enabled);
int  UiCodeEdit_Key(UiCodeEdit *ce, UiContext *ui, UINT vk);
int  UiCodeEdit_Char(UiCodeEdit *ce, UiContext *ui, wchar_t ch);
void UiCodeEdit_OnIme(UiCodeEdit *ce, UiContext *ui);
void UiCodeEdit_Blink(UiCodeEdit *ce, UiContext *ui);
int  UiCodeEdit_Busy(const UiCodeEdit *ce);

#endif /* CUI_UI_CODE_EDIT_H */