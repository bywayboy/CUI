/*
 * net_hls_mux.h - HLS fMP4/CMAF 封装器 (H.264, 内部)
 *
 * 只被 net_hls.c 使用。输入编码器访问单元 (Annex-B 或 4 字节长度前缀),
 * 输出 init 段 (ftyp/moov/avcC) 与分片段 (styp/moof/mdat)。
 * 参数集变化 (SPS/PPS 不同) 时 epoch 递增并重建 init。
 */
#ifndef CUI_NET_HLS_MUX_H
#define CUI_NET_HLS_MUX_H

#include "net/net_base.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct HlsMux HlsMux;

enum {
	HLS_MUX_OK = 0,       /* 无变化 / 成功 */
	HLS_MUX_FIRST,        /* 首次取得参数集, init 就绪 */
	HLS_MUX_CHANGED,      /* 参数集变化, epoch 已递增并重建 init */
	HLS_MUX_NO_PARAM,     /* 尚无 SPS/PPS */
	HLS_MUX_BAD           /* 帧无法解析 / SPS 非法 */
};

HlsMux *HlsMux_Create(void);
void    HlsMux_Free(HlsMux *m);

int         HlsMux_Ready(const HlsMux *m);
int         HlsMux_Epoch(const HlsMux *m);
const void *HlsMux_InitData(const HlsMux *m, int *len);

/* 扫描访问单元的 SPS/PPS; 关键帧调用。返回 HLS_MUX_* */
int HlsMux_Observe(HlsMux *m, const void *au, int len);

/* 新段 (ptsMs 为段首帧, streamStart 由首段建立) */
int HlsMux_BeginSeg(HlsMux *m, int64_t ptsMs);
/* 追加一个访问单元; 1=成功, 0=无法解析或状态不对 */
int HlsMux_AddAu(HlsMux *m, const void *au, int len, int64_t ptsMs, int key);
/* 关闭当前段, 生成 fMP4 到 out (追加); 成功返回 1 并清空段状态 */
int HlsMux_EndSeg(HlsMux *m, int64_t endPtsMs, uint32_t seq, NetBuf *out);
/* 丢弃未完成段 */
void HlsMux_ResetSeg(HlsMux *m);
int  HlsMux_SegBytes(const HlsMux *m);

#ifdef __cplusplus
}
#endif

#endif /* CUI_NET_HLS_MUX_H */
