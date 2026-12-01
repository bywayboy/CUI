/*
 * res_zipwrite.h - ZIP32 确定性写出 (构建工具/测试用)
 *
 * 条目按 Add 顺序写出; 调用方负责排序与固定时间戳以保证可复现。
 * 单条上限 64MB, 压缩不缩小则自动 store, 不做 ZIP64/加密。
 */
#ifndef CUI_RES_ZIPWRITE_H
#define CUI_RES_ZIPWRITE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef int (*ResZipSink)(void *user, const void *data, int len); /* 0 = 中止 */

typedef struct ResZipWriter ResZipWriter;

ResZipWriter *ResZipWriter_Create(ResZipSink sink, void *user);

/* dosDateTime = (DOS 日期 << 16) | DOS 时间; 传 0 使用 1980-01-01 00:00。
 * 名字自动把 '\' 归一为 '/', 拒绝绝对路径与 ".." 组件。 */
int ResZipWriter_Add(ResZipWriter *w, const char *name,
	const void *data, int len, unsigned int dosDateTime);

int ResZipWriter_Finish(ResZipWriter *w);   /* 写中央目录 + EOCD */
int ResZipWriter_Count(const ResZipWriter *w);
void ResZipWriter_Destroy(ResZipWriter *w);

#ifdef __cplusplus
}
#endif

#endif /* CUI_RES_ZIPWRITE_H */
