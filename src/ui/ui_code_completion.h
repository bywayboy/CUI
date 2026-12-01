/*
 * ui_code_completion.h - 代码编辑器自动完成弹层 (C, 0CRT)
 *
 * provider 返回借用候选; 本模块复制并排序, 不拥有编辑器文本或 provider 数据.
 * 调用顺序: Frame (绘制后) / Key / Char / MouseDown / MouseUp / Wheel / Draw.
 */
#ifndef CUI_UI_CODE_COMPLETION_H
#define CUI_UI_CODE_COMPLETION_H

#include <windows.h>
#include "ui/ui_code_edit.h"
#include "ui/ui_popup.h"

typedef struct UiCodeCandidate {
	const wchar_t *name;
	const wchar_t *signature;
	int kind;
	unsigned flags;
} UiCodeCandidate;

typedef int (*UiCodeProviderFn)(void *user, UiCodeEdit *ce,
	const wchar_t *prefix, int caret, const UiCodeCandidate **out, int cap);

#define UI_CODE_COMPLETION_MAX 128
#define UI_CODE_COMPLETION_VISIBLE 8

typedef struct UiCodeCompletion {
	UiId id, popupId;
	UiPopupManager *pm;
	UiCodeProviderFn provider;
	void *user;
	UiCodeCandidate items[UI_CODE_COMPLETION_MAX];
	wchar_t *name[UI_CODE_COMPLETION_MAX];
	wchar_t *signature[UI_CODE_COMPLETION_MAX];
	int count, selected, scroll;
	UiRect popup, rows[UI_CODE_COMPLETION_VISIBLE];
	int prefixStart, prefixEnd, caret;
	unsigned revision;
	double deadline;
	int pending, force, open, pressedRow;
	char *drawName, *drawSig;
	int drawNameCap, drawSigCap;
} UiCodeCompletion;

void UiCodeCompletion_Init(UiCodeCompletion *cc, UiId id);
void UiCodeCompletion_Shutdown(UiCodeCompletion *cc);
void UiCodeCompletion_Attach(UiCodeCompletion *cc, UiPopupManager *pm,
	UiCodeProviderFn provider, void *user);
void UiCodeCompletion_Detach(UiCodeCompletion *cc);
/* nowMs 使用单调时钟; 应紧接 Ui_CodeEdit 绘制后调用. */
void UiCodeCompletion_Frame(UiCodeCompletion *cc, UiContext *ui,
	UiCodeEdit *ce, double nowMs);
void UiCodeCompletion_Request(UiCodeCompletion *cc, UiContext *ui,
	UiCodeEdit *ce, double nowMs);
int UiCodeCompletion_Key(UiCodeCompletion *cc, UiContext *ui,
	UiCodeEdit *ce, UINT vk, int shift, double nowMs);
int UiCodeCompletion_Char(UiCodeCompletion *cc, UiContext *ui,
	UiCodeEdit *ce, wchar_t ch, double nowMs);
void UiCodeCompletion_Ime(UiCodeCompletion *cc);
int UiCodeCompletion_MouseDown(UiCodeCompletion *cc, UiContext *ui);
void UiCodeCompletion_Hover(UiCodeCompletion *cc, UiContext *ui);
int UiCodeCompletion_MouseUp(UiCodeCompletion *cc, UiContext *ui,
	UiCodeEdit *ce);
int UiCodeCompletion_Wheel(UiCodeCompletion *cc, UiContext *ui,
	float delta);
void UiCodeCompletion_Draw(UiCodeCompletion *cc, UiContext *ui);
void UiCodeCompletion_Dismiss(UiCodeCompletion *cc, UiContext *ui);
int UiCodeCompletion_Open(const UiCodeCompletion *cc);
int UiCodeCompletion_Count(const UiCodeCompletion *cc);
const wchar_t *UiCodeCompletion_Name(const UiCodeCompletion *cc, int index);

#endif
