/*
 * term_ptty.c - ConPTY 启停/读写/resize
 *
 * 只依赖 kernel32, 无 CRT. 读线程只做 ReadFile + PostMessage, 不碰 UiTerm;
 * 数据统一在 GUI 线程解包, 因此 UiTerm_Feed 始终单线程访问.
 */
#include <windows.h>
#include "ui/term/term_ptty.h"

typedef struct PtyPacket {
	int len;
	unsigned char data[1];
} PtyPacket;

static DWORD WINAPI pty_read_thread(LPVOID param)
{
	UiTermPty *p = (UiTermPty *)param;
	unsigned char buf[2048];
	DWORD got = 0;
	DWORD code = 0;
	if (!p) return 0;
	for (;;) {
		if (p->stopping) break;
		got = 0;
		if (!ReadFile(p->outRead, buf, (DWORD)sizeof(buf), &got, NULL) || got == 0)
			break;
		if (p->stopping) break;
		{
			SIZE_T cb = sizeof(PtyPacket) + got;
			PtyPacket *pkt = (PtyPacket *)HeapAlloc(GetProcessHeap(), 0, cb);
			if (!pkt) continue;
			pkt->len = (int)got;
			CopyMemory(pkt->data, buf, got);
			if (!PostMessageW(p->hwnd, p->dataMsg, (WPARAM)pkt, 0))
				HeapFree(GetProcessHeap(), 0, pkt);
		}
	}
	/* 不是主动关闭才报退出; 顺便带上真实退出码, 便于界面显示原因 */
	if (!p->stopping) {
		if (p->process) GetExitCodeProcess(p->process, &code);
		PostMessageW(p->hwnd, p->exitMsg, (WPARAM)code, 0);
	}
	return 0;
}

int UiTermPty_Start(UiTermPty *pty, const wchar_t *cmdline,
	const wchar_t *cwd, int cols, int rows,
	HWND hwnd, UINT dataMsg, UINT exitMsg,
	UiTermPtyDataFn onData, UiTermPtyExitFn onExit, void *user)
{
	SECURITY_ATTRIBUTES sa;
	HANDLE inRead = NULL, outWrite = NULL;
	STARTUPINFOEXW si;
	PROCESS_INFORMATION pi;
	SIZE_T attrSize = 0;
	COORD size;
	wchar_t cmdBuf[512];
	int n = 0, ok = 0;

	if (!pty || !cmdline || !hwnd) return 0;

	/* CreateProcessW 会改写 lpCommandLine; 直接传字符串字面量等于写只读段,
	 * 会访问冲突. 而这个调用发生在窗口创建的 WM_CREATE 回调里, 崩在这里
	 * 的表现就是"双击连窗口都不出现". 先拷到可写缓冲再传. */
	while (cmdline[n] && n < 510) n++;
	if (n >= 510) return 0;
	CopyMemory(cmdBuf, cmdline, (SIZE_T)(n + 1) * sizeof(wchar_t));

	ZeroMemory(pty, sizeof(*pty));
	ZeroMemory(&si, sizeof(si));
	ZeroMemory(&pi, sizeof(pi));
	pty->hwnd = hwnd;
	pty->dataMsg = dataMsg;
	pty->exitMsg = exitMsg;
	pty->onData = onData;
	pty->onExit = onExit;
	pty->user = user;

	if (cols < 2) cols = 2;
	if (rows < 2) rows = 2;

	ZeroMemory(&sa, sizeof(sa));
	sa.nLength = sizeof(sa);
	sa.bInheritHandle = TRUE;
	if (!CreatePipe(&inRead, &pty->inWrite, &sa, 0)) goto done;
	if (!CreatePipe(&pty->outRead, &outWrite, &sa, 0)) goto done;
	SetHandleInformation(pty->inWrite, HANDLE_FLAG_INHERIT, 0);
	SetHandleInformation(pty->outRead, HANDLE_FLAG_INHERIT, 0);

	size.X = (SHORT)cols;
	size.Y = (SHORT)rows;
	if (FAILED(CreatePseudoConsole(size, inRead, outWrite, 0, &pty->hpc))) goto done;
	CloseHandle(inRead);
	inRead = NULL;
	CloseHandle(outWrite);
	outWrite = NULL;

	si.StartupInfo.cb = sizeof(si);
	if (!InitializeProcThreadAttributeList(NULL, 1, 0, &attrSize) &&
		GetLastError() != ERROR_INSUFFICIENT_BUFFER) goto done;
	si.lpAttributeList = (PPROC_THREAD_ATTRIBUTE_LIST)HeapAlloc(
		GetProcessHeap(), 0, attrSize);
	if (!si.lpAttributeList) goto done;
	if (!InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &attrSize))
		goto done;
	if (!UpdateProcThreadAttribute(si.lpAttributeList, 0,
		PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, pty->hpc, sizeof(pty->hpc),
		NULL, NULL))
		goto done;

	/* 终端仿真器必须给子进程 TERM. 没有它, ssh 到远端后 ncurses 直接报
	 * "Error opening terminal", make menuconfig / vim / nano 一个都起不来.
	 * lpEnvironment 传 NULL 即继承本进程环境, 所以在这里设就够. */
	SetEnvironmentVariableW(L"TERM", L"xterm-256color");
	SetEnvironmentVariableW(L"COLORTERM", L"truecolor");

	if (!CreateProcessW(NULL, cmdBuf, NULL, NULL, TRUE,
		EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT,
		NULL, cwd, &si.StartupInfo, &pi))
		goto done;

	DeleteProcThreadAttributeList(si.lpAttributeList);
	HeapFree(GetProcessHeap(), 0, si.lpAttributeList);
	si.lpAttributeList = NULL;
	CloseHandle(pi.hThread);
	pty->process = pi.hProcess;

	pty->readThread = CreateThread(NULL, 0, pty_read_thread, pty, 0, NULL);
	if (!pty->readThread) goto done;
	ok = 1;

done:
	if (inRead) CloseHandle(inRead);
	if (outWrite) CloseHandle(outWrite);
	if (!ok) {
		if (si.lpAttributeList) {
			DeleteProcThreadAttributeList(si.lpAttributeList);
			HeapFree(GetProcessHeap(), 0, si.lpAttributeList);
		}
		if (pty->readThread) { CloseHandle(pty->readThread); pty->readThread = NULL; }
		if (pty->hpc) { ClosePseudoConsole(pty->hpc); pty->hpc = NULL; }
		if (pty->process) { CloseHandle(pty->process); pty->process = NULL; }
		if (pty->inWrite) { CloseHandle(pty->inWrite); pty->inWrite = NULL; }
		if (pty->outRead) { CloseHandle(pty->outRead); pty->outRead = NULL; }
	}
	return ok;
}

int UiTermPty_Write(UiTermPty *pty, const char *bytes, int len)
{
	DWORD written = 0;
	if (!pty || !pty->inWrite || !bytes || len <= 0) return 0;
	if (!WriteFile(pty->inWrite, bytes, (DWORD)len, &written, NULL)) return 0;
	return (int)written;
}

int UiTermPty_Resize(UiTermPty *pty, int cols, int rows)
{
	COORD c;
	if (!pty || !pty->hpc) return 0;
	if (cols < 2) cols = 2;
	if (rows < 2) rows = 2;
	c.X = (SHORT)cols;
	c.Y = (SHORT)rows;
	return SUCCEEDED(ResizePseudoConsole(pty->hpc, c));
}

void UiTermPty_Shutdown(UiTermPty *pty)
{
	if (!pty) return;
	pty->stopping = 1;
	/* 先关 ConPTY 与本端读句柄, 让阻塞在 ReadFile 的读线程尽快返回 */
	if (pty->hpc) { ClosePseudoConsole(pty->hpc); pty->hpc = NULL; }
	if (pty->outRead) { CloseHandle(pty->outRead); pty->outRead = NULL; }
	if (pty->readThread) {
		WaitForSingleObject(pty->readThread, 1000);
		CloseHandle(pty->readThread);
		pty->readThread = NULL;
	}
	if (pty->process) {
		WaitForSingleObject(pty->process, 500);
		CloseHandle(pty->process);
		pty->process = NULL;
	}
	if (pty->inWrite) { CloseHandle(pty->inWrite); pty->inWrite = NULL; }
}

int UiTermPty_OnMessage(UiTermPty *pty, UINT msg, WPARAM wp, LPARAM lp)
{
	PtyPacket *pkt;
	(void)lp;
	if (!pty) return 0;
	if (msg == pty->dataMsg && wp) {
		pkt = (PtyPacket *)wp;
		if (pty->onData) pty->onData(pkt->data, pkt->len, pty->user);
		HeapFree(GetProcessHeap(), 0, pkt);
		return 1;
	}
	if (msg == pty->exitMsg) {
		if (pty->onExit) pty->onExit((int)wp, pty->user);
		return 1;
	}
	return 0;
}
