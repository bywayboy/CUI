/*
 * gfx_video.cpp - 低延迟 H.264/HEVC 解码并直接显示到 CUI Gfx 窗口 (可选模块)
 *
 * 0CRT: 无 STL/new/异常/RTTI, 只用 HeapAlloc 与 Windows/Media Foundation API。
 * 依赖方向: gfx_video -> gfx 核心 (经 gfx_internal.h 取 D3D11 设备)。
 *
 * 解码路径:
 *   - 直接用 IMFTransform (CLSID_MSH264DecoderMFT / CLSID_MSH265DecoderMFT),
 *     输入 Annex-B 帧 (每个样本一帧, 起始码 + 帧内自带 SPS/PPS/VPS), 不做
 *     容器解析/不经过文件; 因此延迟低于 SourceReader。
 *   - 用 IMFDXGIDeviceManager 把 gfx 的 D3D11 设备交给解码器; 内建
 *     MS 解码器会在该设备上做 DXVA, 输出 DXGI NV12 纹理 (零拷贝)。
 *   - 解码器不支持 D3D (或没有视频设备) 时, 输出内存 NV12, 走 CPU 转 BGRA
 *     再上传纹理, 仍能显示 (色域近似 BT.709/601).
 *   - Submit 线程: MFT 解码 + ID3D11VideoProcessor NV12->BGRA 到自有纹理。
 *     输出被限制为最新一帧 (覆盖旧纹理), 天然丢弃积压。
 *   - Draw (GUI 线程): 把自有 BGRA 纹理 CopyResource 到 GfxTexture (D2D
 *     ID2D1Bitmap1 包装), 再 Gfx_DrawTexture。两线程共享同一 D3D11 设备,
 *     设备在 InitDcomp 时已打开多线程保护; 解码器资源全部在临界区内使用。
 *   - 设备代际: 每次 Draw 比较 Gfx_IntD3D 与缓存的设备指针; 变化即销毁全部
 *     解码/渲染资源并在新设备上重建 (需要新的关键帧)。GfxTexture 也按
 *     Gfx_DeviceGeneration 重建。
 */
#include <windows.h>
#include <objbase.h>
#include <d3d11.h>
#include <stdint.h>

#include <mfapi.h>
#include <mfidl.h>
#include <mfobjects.h>
#include <mftransform.h>
#include <mferror.h>

#include "gfx/gfx.h"
#include "gfx/gfx_video.h"
#include "gfx/gfx_internal.h"
#include "log.h"

#define SAFE_RELEASE(p) do { if (p) { (p)->Release(); (p) = NULL; } } while (0)

#ifndef MF_E_TRANSFORM_NEED_MORE_INPUT
#define MF_E_TRANSFORM_NEED_MORE_INPUT _HRESULT_TYPEDEF_(0xC00D6D72L)
#endif

/* MF 进程级引用计数: MFStartup/MFShutdown 必须成对。 */
static volatile LONG g_mfRefs = 0;

struct CvDec {
	Gfx *g;
	CRITICAL_SECTION lock;
	int lockInit;

	int codec;
	int fps;
	int lowLatency;
	int reqW, reqH;

	/* D3D11: 对 gfx 设备/上下文的独立引用 (gfx 回退 ULW 后仍可安全使用/释放) */
	ID3D11Device *d3d;
	ID3D11DeviceContext *ctx;

	/* 解码器 */
	IMFDXGIDeviceManager *mgr;
	UINT resetToken;
	IMFTransform *mft;
	int usingD3d;
	int forceMem;          /* VideoProcessor 不可用: 强制内存输出 + CPU 转换 */
	int needRebuild;       /* 解码输出路径失败, 下次 Submit 前重建解码器 */
	MFT_OUTPUT_STREAM_INFO osi;

	/* 码流/显示尺寸 (解码器协商后更新) */
	int inW, inH;          /* 编码尺寸 (可能含对齐填充) */
	int outW, outH;        /* 显示尺寸 (MINIMUM_DISPLAY_APERTURE 裁剪后) */
	int cropL, cropT;
	int haveSize;

	/* GPU 转换资源 */
	ID3D11VideoDevice *vdev;
	ID3D11VideoContext *vctx;
	ID3D11VideoProcessorEnumerator *vpe;
	ID3D11VideoProcessor *vp;
	int vpInW, vpInH, vpOutW, vpOutH;
	ID3D11Texture2D *nvTex;
	int nvW, nvH;
	ID3D11Texture2D *bgraTex;
	int bgraW, bgraH;
	ID3D11VideoProcessorInputView *inView;
	ID3D11VideoProcessorOutputView *outView;

	/* CPU 回退 (内存 NV12 输出 / VideoProcessor 不可用) */
	uint8_t *cpuBgra;
	int cpuW, cpuH;

	/* 交给 GUI 线程绘制 */
	GfxTexture *gfxTex;
	int gfxW, gfxH, gfxGen;
	GfxBitmap *cpuBmp;      /* ULW/无 GPU 纹理时的 CPU 位图回退 */
	uint8_t *readBgra;      /* GPU 转 BGRA 读回缓冲 (仅 CPU 位图回退用) */
	int readW, readH;
	int bmpGen, bmpW, bmpH;
	int haveFrame;
	unsigned long long frameSeq;

	LONGLONG lastSampleTime;
	int needFlush;

	/* CPU 位图回退 (ULW 路径没有 GPU 纹理): 从 bgraTex 读回到 staging */
	ID3D11Texture2D *stageTex;
	int stageW, stageH;
};

/* ── 小工具 ─────────────────────────────────────────────────────────── */

static int vd_codec_ok(int codec)
{
	return codec == CvDec_CODEC_H264 || codec == CvDec_CODEC_HEVC;
}

static GUID vd_input_subtype(int codec)
{
	return codec == CvDec_CODEC_HEVC ? MFVideoFormat_HEVC : MFVideoFormat_H264;
}

static void vd_free_gfx_tex(CvDec *d)
{
	if (d->gfxTex && d->g) Gfx_DestroyTexture(d->g, d->gfxTex);
	d->gfxTex = NULL;
	if (d->cpuBmp && d->g) Gfx_DestroyBitmap(d->g, d->cpuBmp);
	d->cpuBmp = NULL;
	if (d->readBgra) { HeapFree(GetProcessHeap(), 0, d->readBgra); d->readBgra = NULL; }
	d->gfxW = d->gfxH = 0;
	d->gfxGen = 0;
	d->readW = d->readH = 0;
	d->bmpW = d->bmpH = 0;
	d->bmpGen = 0;
}

/* 释放 GPU 转换资源 (纹理/view/vp), 保留 mft/d3d。 */
static void vd_free_outputs(CvDec *d)
{
	SAFE_RELEASE(d->inView);
	SAFE_RELEASE(d->outView);
	SAFE_RELEASE(d->vp);
	SAFE_RELEASE(d->vpe);
	SAFE_RELEASE(d->nvTex);
	SAFE_RELEASE(d->bgraTex);
	SAFE_RELEASE(d->stageTex);
	d->stageW = d->stageH = 0;
	d->nvW = d->nvH = 0;
	d->bgraW = d->bgraH = 0;
	d->vpInW = d->vpInH = d->vpOutW = d->vpOutH = 0;
	if (d->cpuBgra) { HeapFree(GetProcessHeap(), 0, d->cpuBgra); d->cpuBgra = NULL; }
	d->cpuW = d->cpuH = 0;
}

/* 释放全部解码/渲染资源 (GUI 线程: 会释放 GfxTexture)。 */
static void vd_teardown(CvDec *d)
{
	vd_free_gfx_tex(d);
	vd_free_outputs(d);
	SAFE_RELEASE(d->mft);
	SAFE_RELEASE(d->mgr);
	SAFE_RELEASE(d->vdev);
	SAFE_RELEASE(d->vctx);
	d->mgr = NULL;
	d->usingD3d = 0;
	d->haveSize = 0;
	d->haveFrame = 0;
	d->inW = d->inH = d->outW = d->outH = 0;
	d->cropL = d->cropT = 0;
	d->needFlush = 0;
	d->lastSampleTime = 0;
	SAFE_RELEASE(d->ctx);
	SAFE_RELEASE(d->d3d);
}

/* 释放解码器本身 (保留 GfxTexture/位图与尺寸状态; 可在非 GUI 线程调用)。 */
static void vd_free_decoder(CvDec *d)
{
	vd_free_outputs(d);
	SAFE_RELEASE(d->mft);
	SAFE_RELEASE(d->mgr);
	SAFE_RELEASE(d->vdev);
	SAFE_RELEASE(d->vctx);
	d->usingD3d = 0;
	d->needFlush = 0;
	d->needRebuild = 0;
	d->lastSampleTime = 0;
	d->haveFrame = 0;
}

/* ── 媒体类型协商 ───────────────────────────────────────────────────── */

static void vd_read_size(CvDec *d, IMFMediaType *t)
{
	UINT32 w = 0, h = 0;
	MFGetAttributeSize(t, MF_MT_FRAME_SIZE, &w, &h);
	if (w == 0 || h == 0) {
		w = (UINT32)(d->reqW > 0 ? d->reqW : 1280);
		h = (UINT32)(d->reqH > 0 ? d->reqH : 720);
	}
	d->inW = (int)w;
	d->inH = (int)h;
	if (d->haveSize && (d->outW != (int)w || d->outH != (int)h)) {
		/* 码流改变了输出尺寸: 旧帧/旧 BGRA 纹理不再匹配, 丢弃并重建。 */
		d->haveFrame = 0;
		SAFE_RELEASE(d->outView);
		SAFE_RELEASE(d->bgraTex);
		d->bgraW = d->bgraH = 0;
	}
	d->outW = (int)w;
	d->outH = (int)h;
	d->cropL = 0;
	d->cropT = 0;

	/* 有显示孔径时裁掉对齐填充 (SPS 指示的真实画面通常比编码尺寸小)。 */
	MFVideoArea area;
	UINT32 len = sizeof(area);
	ZeroMemory(&area, sizeof(area));
	if (SUCCEEDED(t->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE,
		(UINT8 *)&area, sizeof(area), &len)) && len >= sizeof(area)) {
		int aw = (int)area.Area.cx;
		int ah = (int)area.Area.cy;
		int ax = (int)area.OffsetX.value;
		int ay = (int)area.OffsetY.value;
		if (aw > 0 && ah > 0 && ax >= 0 && ay >= 0 &&
			ax + aw <= d->inW && ay + ah <= d->inH) {
			d->cropL = ax;
			d->cropT = ay;
			d->outW = aw;
			d->outH = ah;
		}
	}
	d->haveSize = 1;
}

static int vd_negotiate_output(CvDec *d)
{
	IMFMediaType *t = NULL;
	HRESULT hr = E_FAIL;
	int found = 0;

	/* 优先取解码器给的第一种 NV12 类型 (保留其实际尺寸/色彩属性)。 */
	for (DWORD i = 0; i < 32; i++) {
		IMFMediaType *cand = NULL;
		if (FAILED(d->mft->GetOutputAvailableType(0, i, &cand)) || !cand)
			break;
		GUID sub;
		ZeroMemory(&sub, sizeof(sub));
		if (SUCCEEDED(cand->GetGUID(MF_MT_SUBTYPE, &sub)) &&
			IsEqualGUID(sub, MFVideoFormat_NV12)) {
			t = cand;
			found = 1;
			break;
		}
		cand->Release();
	}
	if (!found) {
		/* 构造 NV12 类型 (部分 MFT 在收到 SPS 前只暴露占位类型)。 */
		hr = MFCreateMediaType(&t);
		if (FAILED(hr) || !t) return 0;
		t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
		t->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
		t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
		MFSetAttributeSize(t, MF_MT_FRAME_SIZE,
			(UINT32)(d->inW > 0 ? d->inW : (d->reqW > 0 ? d->reqW : 1280)),
			(UINT32)(d->inH > 0 ? d->inH : (d->reqH > 0 ? d->reqH : 720)));
		MFSetAttributeRatio(t, MF_MT_FRAME_RATE, (UINT32)d->fps, 1);
		MFSetAttributeRatio(t, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
	}
	hr = d->mft->SetOutputType(0, t, 0);
	if (FAILED(hr)) {
		Log_Write("[video] SetOutputType(NV12) failed 0x%08X", (unsigned)hr);
		t->Release();
		return 0;
	}
	vd_read_size(d, t);
	t->Release();
	ZeroMemory(&d->osi, sizeof(d->osi));
	d->mft->GetOutputStreamInfo(0, &d->osi);
	return 1;
}

/* ── GPU 输出资源 ───────────────────────────────────────────────────── */

static ID3D11Texture2D *vd_create_tex(ID3D11Device *dev, int w, int h,
	DXGI_FORMAT fmt, UINT bind)
{
	D3D11_TEXTURE2D_DESC td;
	ID3D11Texture2D *t = NULL;
	ZeroMemory(&td, sizeof(td));
	td.Width = (UINT)w;
	td.Height = (UINT)h;
	td.MipLevels = 1;
	td.ArraySize = 1;
	td.Format = fmt;
	td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_DEFAULT;
	td.BindFlags = bind;
	if (FAILED(dev->CreateTexture2D(&td, NULL, &t))) return NULL;
	return t;
}

static int vd_ensure_bgra(CvDec *d)
{
	if (!d->d3d || d->outW <= 0 || d->outH <= 0) return 0;
	if (d->bgraTex && d->bgraW == d->outW && d->bgraH == d->outH)
		return 1;
	SAFE_RELEASE(d->outView);
	SAFE_RELEASE(d->bgraTex);
	d->bgraW = d->bgraH = 0;
	d->bgraTex = vd_create_tex(d->d3d, d->outW, d->outH,
		DXGI_FORMAT_B8G8R8A8_UNORM,
		D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE);
	if (!d->bgraTex) return 0;
	d->bgraW = d->outW;
	d->bgraH = d->outH;
	return 1;
}

static int vd_ensure_vp(CvDec *d)
{
	if (!d->vdev || !d->vctx || d->inW <= 0 || d->inH <= 0 ||
		d->outW <= 0 || d->outH <= 0)
		return 0;
	if (d->vp && d->vpInW == d->inW && d->vpInH == d->inH &&
		d->vpOutW == d->outW && d->vpOutH == d->outH)
		return 1;
	SAFE_RELEASE(d->inView);
	SAFE_RELEASE(d->outView);
	SAFE_RELEASE(d->vp);
	SAFE_RELEASE(d->vpe);
	d->vpInW = d->vpInH = d->vpOutW = d->vpOutH = 0;
	if (!d->nvTex || d->nvW != d->inW || d->nvH != d->inH) {
		SAFE_RELEASE(d->nvTex);
		d->nvW = d->nvH = 0;
		d->nvTex = vd_create_tex(d->d3d, d->inW, d->inH, DXGI_FORMAT_NV12, 0);
		if (!d->nvTex) return 0;
		d->nvW = d->inW;
		d->nvH = d->inH;
	}
	if (!vd_ensure_bgra(d)) return 0;

	D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd;
	ZeroMemory(&cd, sizeof(cd));
	cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
	cd.InputWidth = (UINT)d->inW;
	cd.InputHeight = (UINT)d->inH;
	cd.OutputWidth = (UINT)d->outW;
	cd.OutputHeight = (UINT)d->outH;
	cd.InputFrameRate.Numerator = (UINT)(d->fps > 0 ? d->fps : 60);
	cd.InputFrameRate.Denominator = 1;
	cd.OutputFrameRate = cd.InputFrameRate;
	cd.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
	if (FAILED(d->vdev->CreateVideoProcessorEnumerator(&cd, &d->vpe)) || !d->vpe)
		return 0;
	if (FAILED(d->vdev->CreateVideoProcessor(d->vpe, 0, &d->vp)) || !d->vp) {
		SAFE_RELEASE(d->vpe);
		return 0;
	}
	D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivd;
	ZeroMemory(&ivd, sizeof(ivd));
	ivd.FourCC = 0;
	ivd.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
	ivd.Texture2D.ArraySlice = 0;
	if (FAILED(d->vdev->CreateVideoProcessorInputView(d->nvTex, d->vpe, &ivd,
		&d->inView)) || !d->inView) {
		SAFE_RELEASE(d->vp);
		SAFE_RELEASE(d->vpe);
		return 0;
	}
	D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ovd;
	ZeroMemory(&ovd, sizeof(ovd));
	ovd.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
	ovd.Texture2D.MipSlice = 0;
	if (FAILED(d->vdev->CreateVideoProcessorOutputView(d->bgraTex, d->vpe, &ovd,
		&d->outView)) || !d->outView) {
		SAFE_RELEASE(d->inView);
		SAFE_RELEASE(d->vp);
		SAFE_RELEASE(d->vpe);
		return 0;
	}
	d->vpInW = d->inW;
	d->vpInH = d->inH;
	d->vpOutW = d->outW;
	d->vpOutH = d->outH;
	return 1;
}

/* NV12 纹理 -> BGRA 纹理 (VideoProcessor, GPU 色彩空间转换)。 */
static int vd_blit(CvDec *d)
{
	RECT src, dst;
	if (!d->vp || !d->vctx || !d->inView || !d->outView) return 0;
	src.left = d->cropL;
	src.top = d->cropT;
	src.right = d->cropL + d->outW;
	src.bottom = d->cropT + d->outH;
	dst.left = 0;
	dst.top = 0;
	dst.right = d->outW;
	dst.bottom = d->outH;

	D3D11_VIDEO_PROCESSOR_COLOR_SPACE in;
	ZeroMemory(&in, sizeof(in));
	in.YCbCr_Matrix = 1;   /* BT.709 */
	in.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
	d->vctx->VideoProcessorSetStreamColorSpace(d->vp, 0, &in);
	D3D11_VIDEO_PROCESSOR_COLOR_SPACE out;
	ZeroMemory(&out, sizeof(out));
	out.RGB_Range = 1;     /* 全范围 RGB (0..255) */
	out.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255;
	d->vctx->VideoProcessorSetOutputColorSpace(d->vp, &out);
	d->vctx->VideoProcessorSetOutputAlphaFillMode(d->vp,
		D3D11_VIDEO_PROCESSOR_ALPHA_FILL_MODE_OPAQUE, 0);
	d->vctx->VideoProcessorSetStreamSourceRect(d->vp, 0, TRUE, &src);
	d->vctx->VideoProcessorSetStreamDestRect(d->vp, 0, TRUE, &dst);
	d->vctx->VideoProcessorSetOutputTargetRect(d->vp, TRUE, &dst);

	D3D11_VIDEO_PROCESSOR_STREAM stm;
	ZeroMemory(&stm, sizeof(stm));
	stm.Enable = TRUE;
	stm.pInputSurface = d->inView;
	if (FAILED(d->vctx->VideoProcessorBlt(d->vp, d->outView, 0, 1, &stm)))
		return 0;
	return 1;
}

/* ── CPU 回退: NV12 -> BGRA ─────────────────────────────────────────── */

/* 把 y/uv 平面上裁剪区转成预乘 BGRA (alpha=255)。色域按高度近似 709/601。 */
static void vd_nv12_to_bgra(const uint8_t *y, int yPitch,
	const uint8_t *uv, int uvPitch, int cropX, int cropY, int w, int h,
	uint8_t *dst, int dstPitch)
{
	int hd = h > 576;
	int x, yy;
	for (yy = 0; yy < h; yy++) {
		const uint8_t *py = y + (size_t)(yy + cropY) * (size_t)yPitch +
			(size_t)cropX;
		const uint8_t *puv = uv + (size_t)((yy + cropY) >> 1) * (size_t)uvPitch +
			(size_t)(cropX & ~1);
		uint8_t *pd = dst + (size_t)yy * (size_t)dstPitch;
		for (x = 0; x < w; x++) {
			int Y = (int)py[x];
			int U = (int)puv[(x >> 1) * 2] - 128;
			int V = (int)puv[(x >> 1) * 2 + 1] - 128;
			int c = (Y - 16) * 1164 / 1000;
			int r, g, b;
			if (hd) {
				r = c + (1575 * V) / 1000;
				g = c - (187 * U + 468 * V) / 1000;
				b = c + (1856 * U) / 1000;
			} else {
				r = c + (1596 * V) / 1000;
				g = c - (392 * U + 813 * V) / 1000;
				b = c + (2017 * U) / 1000;
			}
			if (r < 0) r = 0; else if (r > 255) r = 255;
			if (g < 0) g = 0; else if (g > 255) g = 255;
			if (b < 0) b = 0; else if (b > 255) b = 255;
			pd[x * 4 + 0] = (uint8_t)b;
			pd[x * 4 + 1] = (uint8_t)g;
			pd[x * 4 + 2] = (uint8_t)r;
			pd[x * 4 + 3] = 255;
		}
	}
}

static int vd_cpu_bgra(CvDec *d)
{
	if (d->outW <= 0 || d->outH <= 0 || !d->ctx) return 0;
	if (!d->cpuBgra || d->cpuW != d->outW || d->cpuH != d->outH) {
		if (d->cpuBgra) { HeapFree(GetProcessHeap(), 0, d->cpuBgra); d->cpuBgra = NULL; }
		d->cpuBgra = (uint8_t *)HeapAlloc(GetProcessHeap(), 0,
			(size_t)d->outW * (size_t)d->outH * 4);
		if (!d->cpuBgra) return 0;
		d->cpuW = d->outW;
		d->cpuH = d->outH;
	}
	if (!vd_ensure_bgra(d)) return 0;
	d->ctx->UpdateSubresource(d->bgraTex, 0, NULL, d->cpuBgra,
		(UINT)d->outW * 4, (UINT)d->outW * 4 * (UINT)d->outH);
	return 1;
}

/* ── 输出样本消费 ───────────────────────────────────────────────────── */

static int vd_consume_sample(CvDec *d, IMFSample *smp)
{
	IMFMediaBuffer *buf = NULL;
	int ok = 0;
	if (!smp) return 0;
	if (FAILED(smp->GetBufferByIndex(0, &buf)) || !buf) return 0;

	/* 1) DXGI NV12 纹理 (D3D 管理器已设置时常见) */
	if (d->vdev && d->vctx) {
		IMFDXGIBuffer *gib = NULL;
		if (SUCCEEDED(buf->QueryInterface(IID_PPV_ARGS(&gib))) && gib) {
			ID3D11Texture2D *src = NULL;
			UINT sub = 0;
			HRESULT hr = gib->GetResource(IID_PPV_ARGS(&src));
			if (SUCCEEDED(hr) && src && !d->needFlush) {
				if (vd_ensure_vp(d) && d->nvTex) {
					d->ctx->CopySubresourceRegion(d->nvTex, 0, 0, 0, 0,
						src, sub, NULL);
					ok = vd_blit(d);
					if (!ok) {
						/* VideoProcessor 失败: 放弃 GPU 路径, 下次重建为内存输出。 */
						d->forceMem = 1;
						d->needRebuild = 1;
					}
				} else {
					d->forceMem = 1;
					d->needRebuild = 1;
				}
			}
			if (src) src->Release();
			gib->Release();
			if (ok) {
				buf->Release();
				d->haveFrame = 1;
				d->frameSeq++;
				return 1;
			}
			/* DXGI 路径失败 (例如 VideoProcessor 创建失败): 尝试 CPU 回退 */
		}
	}

	/* 2) 内存 NV12: CPU 转 BGRA + 上传纹理 */
	{
		IMF2DBuffer *b2d = NULL;
		uint8_t *y = NULL, *uv = NULL;
		int yPitch = 0, uvPitch = 0;
		int locked = 0;
		if (SUCCEEDED(buf->QueryInterface(IID_PPV_ARGS(&b2d))) && b2d) {
			BYTE *p = NULL;
			LONG pitch = 0;
			if (SUCCEEDED(b2d->Lock2D(&p, &pitch)) && p) {
				y = (uint8_t *)p;
				yPitch = (int)pitch;
				uv = y + (size_t)yPitch * (size_t)d->inH;
				uvPitch = yPitch;
				locked = 1;
			}
		}
		if (!locked) {
			BYTE *p = NULL;
			DWORD len = 0;
			if (SUCCEEDED(buf->Lock(&p, NULL, &len)) && p) {
				y = (uint8_t *)p;
				yPitch = d->inW;
				uv = y + (size_t)yPitch * (size_t)d->inH;
				uvPitch = yPitch;
				locked = 2;
			}
		}
		if (y && d->outW > 0 && d->outH > 0) {
			if (!d->cpuBgra || d->cpuW != d->outW || d->cpuH != d->outH) {
				if (d->cpuBgra) HeapFree(GetProcessHeap(), 0, d->cpuBgra);
				d->cpuBgra = (uint8_t *)HeapAlloc(GetProcessHeap(), 0,
					(size_t)d->outW * (size_t)d->outH * 4);
				d->cpuW = d->outW;
				d->cpuH = d->outH;
			}
			if (d->cpuBgra) {
				vd_nv12_to_bgra(y, yPitch, uv, uvPitch, d->cropL, d->cropT,
					d->outW, d->outH, d->cpuBgra, d->outW * 4);
				ok = vd_cpu_bgra(d);
			}
		}
		if (locked == 1) b2d->Unlock2D();
		else if (locked == 2) buf->Unlock();
		if (b2d) b2d->Release();
	}
	buf->Release();
	if (ok) {
		d->haveFrame = 1;
		d->frameSeq++;
	}
	return ok;
}

/* 取出解码器当前所有可用输出 (每个输入可能产出 0..N 帧)。 */
static int vd_process_outputs(CvDec *d)
{
	int i;
	for (i = 0; i < 32; i++) {
		MFT_OUTPUT_DATA_BUFFER odb;
		DWORD status = 0;
		IMFSample *allocated = NULL;
		IMFMediaBuffer *memBuf = NULL;
		HRESULT hr;
		int provides = (d->osi.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) != 0;
		ZeroMemory(&odb, sizeof(odb));

		if (!provides) {
			DWORD size = d->osi.cbSize;
			if (size == 0) {
				size = (DWORD)((size_t)d->inW * (size_t)d->inH * 3 / 2 + 4096);
				if (size < 65536) size = 65536;
			}
			if (FAILED(MFCreateSample(&allocated)) || !allocated)
				return 0;
			if (FAILED(MFCreateMemoryBuffer(size, &memBuf)) || !memBuf) {
				allocated->Release();
				return 0;
			}
			allocated->AddBuffer(memBuf);
			memBuf->Release();
			odb.pSample = allocated;
		}

		hr = d->mft->ProcessOutput(0, 1, &odb, &status);
		if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) {
			if (allocated) allocated->Release();
			return 1;
		}
		if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
			if (allocated) allocated->Release();
			if (!vd_negotiate_output(d)) return 0;
			continue;
		}
		if (FAILED(hr)) {
			Log_Write("[video] ProcessOutput failed 0x%08X status 0x%X",
				(unsigned)hr, (unsigned)status);
			if (allocated) allocated->Release();
			d->needRebuild = 1;
			return 0;
		}
		if (odb.pSample) {
			vd_consume_sample(d, odb.pSample);
			odb.pSample->Release();
		} else if (allocated) {
			allocated->Release();
		}
		if (odb.pEvents) odb.pEvents->Release();
	}
	return 1;
}

static int vd_start_stream(CvDec *d)
{
	d->mft->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
	d->mft->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
	d->mft->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
	d->needFlush = 0;
	d->lastSampleTime = 0;
	return 1;
}

/* ── 初始化/重建 ────────────────────────────────────────────────────── */

static int vd_make_decoder(CvDec *d)
{
	IMFTransform *mft = NULL;
	HRESULT hr = E_FAIL;

	/* 上一次尝试留下的接口 (重试回退路径时) */
	SAFE_RELEASE(d->mgr);
	SAFE_RELEASE(d->vdev);
	SAFE_RELEASE(d->vctx);
	d->usingD3d = 0;

	hr = CoCreateInstance(d->codec == CvDec_CODEC_HEVC ? CLSID_MSH265DecoderMFT :
		CLSID_MSH264DecoderMFT, NULL, CLSCTX_INPROC_SERVER,
		IID_PPV_ARGS(&mft));
	if (FAILED(hr) || !mft) {
		/* 回退: 枚举同步视频解码 MFT (需要系统注册了解码器)。 */
		MFT_REGISTER_TYPE_INFO inInfo;
		IMFActivate **acts = NULL;
		UINT32 n = 0;
		inInfo.guidMajorType = MFMediaType_Video;
		inInfo.guidSubtype = vd_input_subtype(d->codec);
		hr = MFTEnumEx(MFT_CATEGORY_VIDEO_DECODER,
			MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_SORTANDFILTER,
			&inInfo, NULL, &acts, &n);
		if (SUCCEEDED(hr) && n > 0 && acts && acts[0]) {
			hr = acts[0]->ActivateObject(IID_IMFTransform, (void **)&mft);
		}
		if (acts) {
			for (UINT32 i = 0; i < n; i++) if (acts[i]) acts[i]->Release();
			CoTaskMemFree(acts);
		}
		if (FAILED(hr) || !mft) mft = NULL;
	}
	if (!mft) {
		Log_Write("[video] no decoder for codec %d (hr 0x%08X)",
			d->codec, (unsigned)hr);
		return 0;
	}

	IMFAttributes *attrs = NULL;
	if (SUCCEEDED(mft->GetAttributes(&attrs)) && attrs) {
		UINT32 async = 0;
		attrs->GetUINT32(MF_TRANSFORM_ASYNC, &async);
		if (async) {
			/* 本模块按同步模型驱动; 异步 MFT 需要事件循环, 不在此使用。 */
			Log_Write("[video] async MFT unsupported, codec %d", d->codec);
			attrs->Release();
			mft->Release();
			return 0;
		}
		if (d->lowLatency) {
			hr = attrs->SetUINT32(MF_LOW_LATENCY, TRUE);
			if (FAILED(hr))
				Log_Write("[video] MF_LOW_LATENCY failed 0x%08X", (unsigned)hr);
		}
		attrs->Release();
	}

	/* D3D 管理器 + VideoProcessor: 都可用才交给 MFT 做 DXVA 输出。 */
	if (d->forceMem) {
		d->usingD3d = 0;
	} else if (d->d3d && d->ctx) {
		if (SUCCEEDED(d->d3d->QueryInterface(IID_PPV_ARGS(&d->vdev))) &&
			SUCCEEDED(d->ctx->QueryInterface(IID_PPV_ARGS(&d->vctx))) &&
			d->vdev && d->vctx) {
			if (SUCCEEDED(MFCreateDXGIDeviceManager(&d->resetToken, &d->mgr)) &&
				d->mgr &&
				SUCCEEDED(d->mgr->ResetDevice((IUnknown *)d->d3d,
					d->resetToken))) {
				hr = mft->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER,
					(ULONG_PTR)d->mgr);
				if (SUCCEEDED(hr)) {
					d->usingD3d = 1;
				} else {
					Log_Write("[video] SET_D3D_MANAGER failed 0x%08X, use memory output",
						(unsigned)hr);
					SAFE_RELEASE(d->mgr);
					SAFE_RELEASE(d->vdev);
					SAFE_RELEASE(d->vctx);
					d->usingD3d = 0;
				}
			} else {
				SAFE_RELEASE(d->mgr);
			}
		} else {
			SAFE_RELEASE(d->vdev);
			SAFE_RELEASE(d->vctx);
		}
	}

	/* 输入类型: Annex-B, 每样本一帧。 */
	{
		IMFMediaType *inType = NULL;
		hr = MFCreateMediaType(&inType);
		if (FAILED(hr) || !inType) { mft->Release(); return 0; }
		inType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
		inType->SetGUID(MF_MT_SUBTYPE, vd_input_subtype(d->codec));
		if (d->reqW > 0 && d->reqH > 0)
			MFSetAttributeSize(inType, MF_MT_FRAME_SIZE,
				(UINT32)d->reqW, (UINT32)d->reqH);
		MFSetAttributeRatio(inType, MF_MT_FRAME_RATE, (UINT32)d->fps, 1);
		MFSetAttributeRatio(inType, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
		inType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
		hr = mft->SetInputType(0, inType, 0);
		inType->Release();
		if (FAILED(hr)) {
			Log_Write("[video] SetInputType failed 0x%08X", (unsigned)hr);
			mft->Release();
			return 0;
		}
	}

	d->mft = mft;
	if (!vd_negotiate_output(d)) {
		SAFE_RELEASE(d->mft);
		return 0;
	}
	vd_start_stream(d);
	return 1;
}

/* GUI 线程: 绑定 gfx 当前设备并建立解码器。设备未就绪时返回 0 且不报错
 * (留待后续 Draw 重试)。 */
static int vd_ensure(CvDec *d)
{
	int ok;
	int comInit;
	if (d->mft) return 1;
	if (!d->g) return 0;
	ID3D11Device *dev = Gfx_IntD3D(d->g);
	ID3D11DeviceContext *ctx = Gfx_IntD3DContext(d->g);
	if (!dev || !ctx) return 0;   /* DComp 路径尚未建立 */

	ID3D11Device *keepDev = dev;
	ID3D11DeviceContext *keepCtx = ctx;
	keepDev->AddRef();
	keepCtx->AddRef();
	d->d3d = keepDev;
	d->ctx = keepCtx;
	comInit = SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED)) ? 1 : 0;
	ok = vd_make_decoder(d);
	if (comInit) CoUninitialize();
	if (!ok) {
		vd_teardown(d);
		return 0;
	}
	return 1;
}

/* CPU 回退: 把 bgraTex 读回到 d->readBgra (行距读回时确定)。 */
static int vd_readback_bgra(CvDec *d)
{
	D3D11_TEXTURE2D_DESC sd;
	D3D11_MAPPED_SUBRESOURCE ms;
	HRESULT hr;
	if (!d->d3d || !d->ctx || !d->bgraTex) return 0;
	if (!d->readBgra || d->readW != d->bgraW || d->readH != d->bgraH) {
		if (d->readBgra) { HeapFree(GetProcessHeap(), 0, d->readBgra); d->readBgra = NULL; }
		d->readBgra = (uint8_t *)HeapAlloc(GetProcessHeap(), 0,
			(size_t)d->bgraW * (size_t)d->bgraH * 4);
		if (!d->readBgra) return 0;
		d->readW = d->bgraW;
		d->readH = d->bgraH;
	}
	if (!d->stageTex || d->stageW != d->bgraW || d->stageH != d->bgraH) {
		SAFE_RELEASE(d->stageTex);
		d->stageW = d->stageH = 0;
		ZeroMemory(&sd, sizeof(sd));
		sd.Width = (UINT)d->bgraW;
		sd.Height = (UINT)d->bgraH;
		sd.MipLevels = 1;
		sd.ArraySize = 1;
		sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
		sd.SampleDesc.Count = 1;
		sd.Usage = D3D11_USAGE_STAGING;
		sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		if (FAILED(d->d3d->CreateTexture2D(&sd, NULL, &d->stageTex)) || !d->stageTex)
			return 0;
		d->stageW = d->bgraW;
		d->stageH = d->bgraH;
	}
	d->ctx->CopyResource(d->stageTex, d->bgraTex);
	ZeroMemory(&ms, sizeof(ms));
	hr = d->ctx->Map(d->stageTex, 0, D3D11_MAP_READ, 0, &ms);
	if (FAILED(hr) || !ms.pData) return 0;
	{
		UINT row = (UINT)d->bgraW * 4;
		UINT y;
		for (y = 0; y < (UINT)d->bgraH; y++)
			memcpy(d->readBgra + (size_t)y * row,
				(const uint8_t *)ms.pData + (size_t)y * ms.RowPitch, row);
	}
	d->ctx->Unmap(d->stageTex, 0);
	return 1;
}

/* ── 公开 API ───────────────────────────────────────────────────────── */

CvDec *CvDec_Create(Gfx *g, int codec, int width, int height, int fps,
	int low_latency)
{
	CvDec *d;
	int hadDevice;
	int comInit;
	if (!g || !vd_codec_ok(codec)) return NULL;
	/* Create 在 GUI 线程调用; 若调用方线程上没有 COM 公寓, 临时补一个
	 * (CoCreateInstance 需要)。UiApp 线程已 CoInitializeEx 时本次为 no-op。 */
	comInit = SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED)) ? 1 : 0;
	d = (CvDec *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(CvDec));
	if (!d) { if (comInit) CoUninitialize(); return NULL; }
	d->g = g;
	d->codec = codec;
	d->reqW = width > 0 ? width : 1280;
	d->reqH = height > 0 ? height : 720;
	d->fps = fps > 0 ? fps : 60;
	d->lowLatency = low_latency ? 1 : 0;
	InitializeCriticalSection(&d->lock);
	d->lockInit = 1;

	if (InterlockedIncrement(&g_mfRefs) == 1) {
		HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
		if (FAILED(hr)) {
			InterlockedDecrement(&g_mfRefs);
			DeleteCriticalSection(&d->lock);
			HeapFree(GetProcessHeap(), 0, d);
			if (comInit) CoUninitialize();
			Log_Write("[video] MFStartup failed 0x%08X", (unsigned)hr);
			return NULL;
		}
	}

	hadDevice = Gfx_IntD3D(g) != NULL;
	if (!vd_ensure(d) && hadDevice) {
		/* 设备已在但没有可用解码器 (例如系统未安装 HEVC 扩展)。 */
		if (InterlockedDecrement(&g_mfRefs) == 0) MFShutdown();
		DeleteCriticalSection(&d->lock);
		HeapFree(GetProcessHeap(), 0, d);
		if (comInit) CoUninitialize();
		return NULL;
	}
	if (comInit) CoUninitialize();
	return d;
}

void CvDec_Destroy(CvDec *d)
{
	int comInit;
	if (!d) return;
	comInit = SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED)) ? 1 : 0;
	if (d->lockInit) EnterCriticalSection(&d->lock);
	vd_teardown(d);
	if (d->lockInit) LeaveCriticalSection(&d->lock);
	if (d->lockInit) DeleteCriticalSection(&d->lock);
	if (InterlockedDecrement(&g_mfRefs) == 0) MFShutdown();
	if (comInit) CoUninitialize();
	HeapFree(GetProcessHeap(), 0, d);
}

int CvDec_Submit(CvDec *d, const uint8_t *annexb_frame, size_t len,
	int keyframe, uint64_t pts_ms)
{
	IMFSample *smp = NULL;
	IMFMediaBuffer *buf = NULL;
	BYTE *p = NULL;
	HRESULT hr;
	LONGLONG t;
	int ok = 0;
	int comInit = 0;
	(void)keyframe;
	if (!d || !annexb_frame || len == 0) return -1;
	if (len > 0x7FFFFFF0u) return -1;
	if (!d->lockInit) return -1;

	/* Submit 可能在网络线程调用; 该线程未必初始化过 COM。MFT 是进程内
	 * 对象, 但构建/销毁内部组件仍需线程上有一个公寓。平衡初始化。 */
	if (SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED))) comInit = 1;

	EnterCriticalSection(&d->lock);
	if (!d->ctx) {
		LeaveCriticalSection(&d->lock);
		if (comInit) CoUninitialize();
		return 0;
	}
	if (d->needRebuild && d->mft) {
		/* 上次输出/解码失败: 释放旧解码器, 本次按同样设备/回退设置重建
		 * (保留 forceMem)。 */
		vd_free_decoder(d);
	}
	if (!d->mft) {
		if (!d->d3d || !vd_make_decoder(d)) {
			LeaveCriticalSection(&d->lock);
			if (comInit) CoUninitialize();
			return 0;
		}
	}

	if (d->needFlush) vd_start_stream(d);

	if (FAILED(MFCreateSample(&smp)) || !smp) goto done;
	if (FAILED(MFCreateMemoryBuffer((DWORD)len, &buf)) || !buf) goto done;
	if (FAILED(buf->Lock(&p, NULL, NULL)) || !p) goto done;
	memcpy(p, annexb_frame, len);
	buf->Unlock();
	buf->SetCurrentLength((DWORD)len);
	smp->AddBuffer(buf);
	buf->Release();
	buf = NULL;

	t = pts_ms > 0 ? (LONGLONG)pts_ms * 10000 : 0;
	if (t <= d->lastSampleTime)
		t = d->lastSampleTime + (LONGLONG)(10000000 / (d->fps > 0 ? d->fps : 60));
	smp->SetSampleTime(t);
	smp->SetSampleDuration((LONGLONG)(10000000 / (d->fps > 0 ? d->fps : 60)));
	d->lastSampleTime = t;

	hr = d->mft->ProcessInput(0, smp, 0);
	if (hr == MF_E_NOTACCEPTING) {
		/* 先取走积压输出, 再重试一次。 */
		vd_process_outputs(d);
		hr = d->mft->ProcessInput(0, smp, 0);
	}
	if (FAILED(hr)) {
		Log_Write("[video] ProcessInput failed 0x%08X", (unsigned)hr);
		d->needFlush = 1;
		d->needRebuild = 1;
		goto done;
	}
	if (!vd_process_outputs(d)) {
		d->needFlush = 1;
		d->needRebuild = 1;
		goto done;
	}
	ok = 1;

done:
	SAFE_RELEASE(buf);
	if (smp) smp->Release();
	LeaveCriticalSection(&d->lock);
	if (comInit) CoUninitialize();
	return ok ? 1 : -1;
}

int CvDec_Draw(CvDec *d, GfxRect dst)
{
	int ok = 0;
	int comInit;
	if (!d || !d->g || !d->lockInit) return 0;
	comInit = SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED)) ? 1 : 0;
	EnterCriticalSection(&d->lock);

	/* 设备代际: gfx 重建/回退 (换设备) 时在新设备上重建解码器; 设备在 Create
	 * 时尚未就绪 (DComp 尚未初始化) 时也在这里补建。gfx 回退到 ULW 后原
	 * 设备指针变 NULL, 但本模块自持引用仍可用 (走 CPU 位图回退绘制)。 */
	{
		ID3D11Device *cur = Gfx_IntD3D(d->g);
		if ((cur && cur != d->d3d) || (!d->mft && cur)) {
			vd_teardown(d);
			vd_ensure(d);
		}
	}

	if (d->needRebuild && d->mft) {
		/* 上次解码/输出路径失败: 释放旧解码器, 下次 Submit 重建。 */
		vd_free_decoder(d);
	}
	if (!d->mft || !d->haveFrame || d->outW <= 0 || d->outH <= 0 ||
		!d->bgraTex) {
		LeaveCriticalSection(&d->lock);
		if (comInit) CoUninitialize();
		return 0;
	}

	/* GfxTexture 必须由 GUI 线程创建; 尺寸或设备代际变化时重建。 */
	if (d->gfxTex && (d->gfxW != d->outW || d->gfxH != d->outH ||
		d->gfxGen != Gfx_DeviceGeneration(d->g))) {
		vd_free_gfx_tex(d);
	}
	/* 首选: GPU 纹理 + D2D Bitmap1 (仅 DComp 路径) */
	if (!d->gfxTex) {
		d->gfxTex = Gfx_CreateTexture(d->g, d->outW, d->outH);
		if (d->gfxTex) {
			d->gfxW = d->outW;
			d->gfxH = d->outH;
			d->gfxGen = Gfx_DeviceGeneration(d->g);
		}
	}
	if (d->gfxTex) {
		ID3D11Texture2D *gt = Gfx_IntTextureD3D(d->g, d->gfxTex);
		if (gt && d->ctx && d->bgraTex) {
			d->ctx->CopyResource(gt, d->bgraTex);
			ok = Gfx_DrawTexture(d->g, d->gfxTex, dst);
		}
	}
	if (!ok) {
		/* 回退: ULW 路径没有 GPU 纹理; 读回 BGRA 用普通 GfxBitmap 画。 */
		if (!d->cpuBmp || d->bmpW != d->outW || d->bmpH != d->outH ||
			d->bmpGen != Gfx_DeviceGeneration(d->g)) {
			if (d->cpuBmp) Gfx_DestroyBitmap(d->g, d->cpuBmp);
			d->cpuBmp = NULL;
			{
				/* CreateBitmap 需要初始像素: 用清零缓冲占位, 随后 Update。 */
				uint8_t *zero = (uint8_t *)HeapAlloc(GetProcessHeap(),
					HEAP_ZERO_MEMORY, (size_t)d->outW * (size_t)d->outH * 4);
				if (zero) {
					d->cpuBmp = Gfx_CreateBitmap(d->g, d->outW, d->outH, zero);
					HeapFree(GetProcessHeap(), 0, zero);
				}
			}
			if (d->cpuBmp) {
				d->bmpW = d->outW;
				d->bmpH = d->outH;
				d->bmpGen = Gfx_DeviceGeneration(d->g);
			}
		}
		if (d->cpuBmp && vd_readback_bgra(d) && d->readBgra) {
			Gfx_UpdateBitmap(d->g, d->cpuBmp, d->readBgra, d->readW * 4);
			Gfx_DrawBitmap(d->g, d->cpuBmp, dst);
			ok = 1;
		}
	}
	LeaveCriticalSection(&d->lock);
	if (comInit) CoUninitialize();
	return ok;
}

int CvDec_GetSize(CvDec *d, int *w, int *h)
{
	int ok = 0;
	if (w) *w = 0;
	if (h) *h = 0;
	if (!d || !w || !h || !d->lockInit) return 0;
	EnterCriticalSection(&d->lock);
	if (d->haveFrame && d->outW > 0 && d->outH > 0) {
		*w = d->outW;
		*h = d->outH;
		ok = 1;
	}
	LeaveCriticalSection(&d->lock);
	return ok;
}
