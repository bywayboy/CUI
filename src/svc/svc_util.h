/*
 * svc_util.h - Windows 服务模块共享的 0CRT 宽字符/路径工具
 */
#ifndef CUI_SVC_UTIL_H
#define CUI_SVC_UTIL_H

#include <windows.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int  SvcW_Len(const wchar_t *s);
int  SvcW_Copy(wchar_t *dst, int cap, const wchar_t *src);
int  SvcW_Cat(wchar_t *dst, int cap, const wchar_t *src);
int  SvcW_CmpI(const wchar_t *a, const wchar_t *b);
int  SvcW_CmpNI(const wchar_t *a, const wchar_t *b, int n);
int  SvcW_Int(wchar_t *dst, int cap, int value);       /* 十进制，返回长度 */
int  SvcW_AppendInt(wchar_t *dst, int cap, int value);

const wchar_t *SvcW_FileName(const wchar_t *path);
const wchar_t *SvcW_Ext(const wchar_t *path);
int  Svc_ModuleDir(wchar_t *out, int cap);
int  Svc_ModuleBase(wchar_t *out, int cap, int stripExt);
int  Svc_SanitizeName(const wchar_t *src, wchar_t *out, int cap);
int  Svc_JoinPath(wchar_t *out, int cap, const wchar_t *dir, const wchar_t *leaf);
int  Svc_MakeDir(const wchar_t *path);                  /* 递归创建 */
int  Svc_FileExists(const wchar_t *path);
int  Svc_DirExists(const wchar_t *path);

int  Svc_Utf8(const wchar_t *src, char *out, int cap);
int  Svc_Wide(const char *src, wchar_t *out, int cap);
int  Svc_WideFromAnsi(const char *src, wchar_t *out, int cap);

uint64_t Svc_NowMs(void);

#ifdef __cplusplus
}
#endif

#endif /* CUI_SVC_UTIL_H */
