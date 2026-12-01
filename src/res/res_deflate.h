/*
 * res_deflate.h - DEFLATE 压缩 (RFC1951)
 *
 * 算法移植自 RemoteCtrl/agent/zip.c (LZ77 两趟 + 固定/动态 Huffman),
 * 输出是完整的 deflate 流 (末块 BFINAL=1, 尾位补零), 供 ZIP 的
 * 方法 8 使用。调用方为整条流准备输出缓冲; 放不下返回 -1,
 * 由上层退化为 store。
 */
#ifndef CUI_RES_DEFLATE_H
#define CUI_RES_DEFLATE_H

#ifdef __cplusplus
extern "C" {
#endif

/* 返回 0 成功, *outLen 为压缩后字节数; -1 参数/内存不足/输出溢出 */
int Res_Deflate(const void *in, int inLen, void *out, int outCap, int *outLen);

#ifdef __cplusplus
}
#endif

#endif /* CUI_RES_DEFLATE_H */
