/*
 * res_crc.h - ZIP 用的 CRC32 (IEEE 802.3, 多项式 0xEDB88320)
 *
 * 分段累计: 多次调用时把上一次返回值作为 crc 传入, 初值 0。
 * 结果与 zlib crc32 / ZIP 中央目录里的 CRC 字段一致。
 */
#ifndef CUI_RES_CRC_H
#define CUI_RES_CRC_H

#ifdef __cplusplus
extern "C" {
#endif

/* 返回 crc 与 data[0..len) 拼接后的 CRC32; 初值 0, 可链式调用 */
unsigned int Res_Crc32(unsigned int crc, const void *data, int len);

#ifdef __cplusplus
}
#endif

#endif /* CUI_RES_CRC_H */
