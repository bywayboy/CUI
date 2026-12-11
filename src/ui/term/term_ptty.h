/*
 * term_ptty.h - Windows ConPTY 后端 (可选用, UiTerm 本身不依赖它)
 *
 * 读线程把数据 PostMessage 给 GUI 窗口, GUI 侧解包后调 UiTerm_Feed.
 * 因此 UiTerm_Feed 始终在 GUI 线程执行, 组件内部不需要锁.
 */
#ifndef CUI_TERM_PTTY_H
#define CUI_TERM_PTTY_H

#include <windows.h>

typedef void (*UiTermPtyDataFn)(const unsigned char *bytes, int len, void *user);
typedef void (*UiTermPtyExitFn)(int code, void *user);

typedef struct UiTermPty {
	HPCON hpc;
	HANDLE inWrite;
	HANDLE outRead;
	HANDLE process;
	HANDLE readThread;
	HWND hwnd;
	UINT dataMsg;            /* WM_APP + n; lParam = 封包指针 */
	UINT exitMsg;            /* WM_APP + n + 1; wParam = 退出码 */
	UiTermPtyDataFn onData;
	UiTermPtyExitFn onExit;
	void *user;
	volatile int stopping;
} UiTermPty;

/* dataMsg/exitMsg 由应用分配 (建议 WM_APP+0x20 / +0x21).
 * cmdline 是完整命令行; cwd 可为 NULL. 返回 0 = 失败. */
int  UiTermPty_Start(UiTermPty *pty, const wchar_t *cmdline,
	const wchar_t *cwd, int cols, int rows,
	HWND hwnd, UINT dataMsg, UINT exitMsg,
	UiTermPtyDataFn onData, UiTermPtyExitFn onExit, void *user);
int  UiTermPty_Write(UiTermPty *pty, const char *bytes, int len);
int  UiTermPty_Resize(UiTermPty *pty, int cols, int rows);
void UiTermPty_Shutdown(UiTermPty *pty);

/* GUI 窗口过程里调用: 解包并派发, 返回 1 表示消息已处理. */
int  UiTermPty_OnMessage(UiTermPty *pty, UINT msg, WPARAM wp, LPARAM lp);

#endif /* CUI_TERM_PTTY_H */
