/*
 * ui_res.h - 内嵌资源包 (ZIP) 挂载与读取
 *
 * 典型用法:
 *   1) 资源目录 res\app 由构建期打包为 build\app_res.zip, rc 以 RCDATA 嵌入;
 *   2) 启动时 UiRes_AttachResource(NULL, UI_RES_RCDATA_ID);
 *   3) 任何 URL 写 "res://icons/logo.svg", UiImage_LoadUrl 自动走资源回调。
 *
 * 开发期可用环境变量 CUI_RES_FILE=<zip 路径> 覆盖内嵌包 (热替换)。
 * 只读; Attach/Detach 仅限 GUI 线程, 读取 API 可多线程 (各自独立 UiResFile)。
 */
#ifndef CUI_UI_RES_H
#define CUI_UI_RES_H

#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UI_RES_RCDATA_ID 101

enum {
	UI_RES_E_ATTACHED = -10,     /* 已挂载 */
	UI_RES_E_NOTATTACHED = -11,  /* 未挂载 */
	UI_RES_E_NOTFOUND = -12,
	UI_RES_E_INVALID = -13
};

/* 返回 0 成功, 负值为 UI_RES_E_* / RES_ZIP_E_* */
int UiRes_AttachResource(HMODULE module, int rsrcId);  /* NULL = 主 exe */
int UiRes_AttachMemory(const void *zip, int len);      /* 不拷贝, 调用方保活 */
int UiRes_AttachFile(const wchar_t *path);             /* 开发期/热替换 */
void UiRes_Detach(void);

int UiRes_Attached(void);
int UiRes_LastError(void);                             /* 0 = 无错误 */
int UiRes_Count(void);
const char *UiRes_PathAt(int index);

/* uri 接受 "res://a/b", "res:/a/b", "/a/b", "a/b"; '\' 等价 '/'
 * Load 返回 malloc 缓冲 (调用方 free); 失败返回 NULL。 */
int UiRes_Has(const char *uri);
void *UiRes_Load(const char *uri, int *outLen);
int UiRes_Read(const char *uri, void *buf, int cap);

typedef struct UiResFile UiResFile;
UiResFile *UiRes_Open(const char *uri);
int UiRes_ReadChunk(UiResFile *f, void *buf, int cap);
int UiRes_Size(UiResFile *f);
void UiRes_Close(UiResFile *f);

#ifdef __cplusplus
}
#endif

#endif /* CUI_UI_RES_H */
