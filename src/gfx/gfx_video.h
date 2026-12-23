/*
 * gfx_video.h - 低延迟 H.264/HEVC 硬解并直接显示到 CUI Gfx 窗口 (可选模块)
 *
 * 0CRT / 纯 C11 接口, 不暴露 D2D/D3D/MF 类型。实现见 gfx_video.cpp。
 *
 * 线程规则:
 *   - CvDec_Create / CvDec_Destroy / CvDec_Draw / CvDec_GetSize 只能在 GUI
 *     线程调用 (CvDec_GetSize 只读计数器, 但请保持同一线程)。
 *   - CvDec_Submit 可在任意线程调用 (网络/解码线程); 内部只做 Annex-B
 *     入队与 MFT 解码, 绝不接触 Gfx/D2D 对象。与 GUI 线程的 CvDec_Draw
 *     之间用临界区同步, 只保留最新已解码帧。
 *   - Gfx_Shutdown 之前必须 Destroy 所有 CvDec; 创建时 Gfx 尚未完成首帧
 *     设备初始化也没关系, 首次 Draw 会补建解码器。
 *
 * 解码路径: IMFTransform (CLSID_MSH264DecoderMFT / CLSID_MSH265DecoderMFT),
 * 输入 Annex-B (起始码 + 每帧样本自带 SPS/PPS/VPS), 优先 DXVA (D3D11)
 * 输出纹理, 否则回退软件 NV12。绘制时用 ID3D11VideoProcessor 转 BGRA
 * 并包装成 GfxTexture (D2D Bitmap1); 视频处理器不可用时回退 CPU 转 BGRA
 * 再走普通位图。设备代际变化 (Gfx_DeviceGeneration) 会自动重建渲染资源。
 *
 * 已知限制:
 *   - 只使用同步模型解码器; 异步 MFT (MF_TRANSFORM_ASYNC=TRUE) 不启用。
 *   - HEVC 依赖系统已安装的 HEVC 解码器 (Microsoft Store "HEVC Video
 *     Extensions" 或显卡驱动自带 MFT); 未安装时 CvDec_Create 返回 NULL。
 *   - 分辨率/颜色属性变化只在解码器协商输出类型时更新; 不保证无缝切换。
 *   - 本模块按需输出每帧, 不按 pts 做显示节拍 (丢旧帧由调用方只保留
 *     最新提交的输入/内部只保存最新解码帧实现)。
 */
#ifndef CUI_GFX_VIDEO_H
#define CUI_GFX_VIDEO_H

#include <stdint.h>
#include "gfx/gfx.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CvDec CvDec;

/* 编解码器编号 */
enum {
	CvDec_CODEC_H264 = 0,
	CvDec_CODEC_HEVC = 1
};

/* 创建:
 *   codec: CvDec_CODEC_H264 / CvDec_CODEC_HEVC
 *   width/height/fps: 预期显示尺寸/帧率 (提示值, 实际以码流为准)
 *   low_latency: 非 0 时尝试开启低延迟模式 (MF_LOW_LATENCY)
 * 返回 NULL 表示参数无效或解码器不可用 (含设备尚未就绪、系统无 HEVC 扩展)。 */
CvDec *CvDec_Create(Gfx *g, int codec, int width, int height, int fps,
	int low_latency);
void CvDec_Destroy(CvDec *d);

/* 提交一帧完整 Annex-B 字节流 (可含 SPS/PPS/VPS)。keyframe 表示 IDR。
 * 可在非 GUI 线程调用。返回 1 = 已接收, <=0 = 失败 (下一帧可恢复)。 */
int CvDec_Submit(CvDec *d, const uint8_t *annexb_frame, size_t len,
	int keyframe, uint64_t pts_ms);

/* 在 GUI 线程的 frame 回调内绘制最近一帧到 dst (DIP, 裁剪到 dst)。
 * 返回 1 = 已绘制, 0 = 暂无画面或尚未解码。 */
int CvDec_Draw(CvDec *d, GfxRect dst);

/* 取当前解码尺寸 (以码流为准), 未解码过返回 0 并置 *w/*h = 0。 */
int CvDec_GetSize(CvDec *d, int *w, int *h);

#ifdef __cplusplus
}
#endif

#endif /* CUI_GFX_VIDEO_H */
