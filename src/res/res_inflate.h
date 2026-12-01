/*
 * res_inflate.h - DEFLATE 解压 (RFC1951)
 *
 * 支持 stored / 固定 Huffman / 动态 Huffman, 32KB 回看窗口。
 * 流式接口: 反复 Pull 直到返回 0 (流结束); 每次可任意分片,
 * 输出长度由调用方限制 (防止 zip bomb)。
 */
#ifndef CUI_RES_INFLATE_H
#define CUI_RES_INFLATE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ResInflate ResInflate;

/* in 在销毁前必须保持有效; 返回 NULL = 内存不足/参数非法 */
ResInflate *ResInflate_Create(const void *in, int inLen);

/* >0: 本次写入字节数; 0: 已结束 (或 cap<=0); <0: 数据错误 */
int ResInflate_Pull(ResInflate *inf, void *out, int cap);

int ResInflate_Done(const ResInflate *inf);
int ResInflate_Error(const ResInflate *inf);   /* 0 = 无错误 */

void ResInflate_Destroy(ResInflate *inf);

/* 一次性解压: 返回 0 成功且 *outLen 为实际长度;
 * -1 数据/参数错误, -2 内存不足, -3 输出超过 outCap */
int Res_Inflate(const void *in, int inLen, void *out, int outCap, int *outLen);

#ifdef __cplusplus
}
#endif

#endif /* CUI_RES_INFLATE_H */
