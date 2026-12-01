/*
 * res_zip.h - ZIP32 只读解析 (内嵌资源/内存包)
 *
 * 只支持: 方法 0 (store) / 8 (deflate), UTF-8 条目名, 无加密, 无 ZIP64。
 * 打开时不拷贝包数据 (调用方保活), 仅解析中央目录并复制条目名。
 * 只读接口可被多个线程同时使用 (各自独立的 ResZipFile)。
 */
#ifndef CUI_RES_ZIP_H
#define CUI_RES_ZIP_H

#ifdef __cplusplus
extern "C" {
#endif

enum {
	RES_ZIP_E_ARG = -1,
	RES_ZIP_E_FORMAT = -2,       /* 非 ZIP / 结构损坏 */
	RES_ZIP_E_UNSUPPORTED = -3,  /* 加密 / ZIP64 / 未知方法 */
	RES_ZIP_E_NOMEM = -4
};

typedef struct ResZip ResZip;
typedef struct ResZipEntry ResZipEntry;

ResZip *ResZip_Open(const void *data, int len);
void ResZip_Close(ResZip *z);

int ResZip_Count(const ResZip *z);
const char *ResZip_NameAt(const ResZip *z, int index);
/* 名字按 '/' 分隔, ASCII 大小写不敏感, '\' 等价 '/', 忽略前导 '/' */
const ResZipEntry *ResZip_Find(const ResZip *z, const char *name);

int ResZip_EntrySize(const ResZipEntry *e);       /* 声明解压后长度 */
int ResZip_EntryMethod(const ResZipEntry *e);     /* 0 / 8 */
unsigned int ResZip_EntryCrc(const ResZipEntry *e);

/* 一次性解压: 返回 malloc 缓冲 (调用方 free), *outLen 为长度;
 * 校验声明长度与 CRC, 失败返回 NULL。零长度条目返回 1 字节缓冲。 */
void *ResZip_Load(ResZip *z, const ResZipEntry *e, int *outLen);

/* 流式读取: 适合大条目, 不必整块驻留 */
typedef struct ResZipFile ResZipFile;
ResZipFile *ResZip_OpenEntry(ResZip *z, const ResZipEntry *e);
/* >0 读取字节数; 0 = 正常结束; <0 = 解压/CRC/参数错误 */
int ResZip_Read(ResZipFile *f, void *buf, int cap);
int ResZip_Size(ResZipFile *f);
void ResZip_CloseFile(ResZipFile *f);

#ifdef __cplusplus
}
#endif

#endif /* CUI_RES_ZIP_H */
