/*
 * hls_live.c - DXGI 录屏 + NVENC 硬件编码 + HLS 直播样例
 *
 * 链路 (全程在显卡内, CPU 不接触任何像素):
 *   IDXGIOutputDuplication::AcquireNextFrame  桌面复制纹理 (GPU)
 *   ID3D11DeviceContext::CopyResource          拷到自有纹理 (GPU)
 *   NvEncRegisterResource / NvEncMapInputResource + NvEncEncodePicture
 *                                              NVENC 直接读显存纹理编码
 *   NvEncLockBitstream                         只有编码后的码流回到 CPU
 *   UiHlsServer_PushFrame                      交给 HLS 服务端切段分发
 *
 * 浏览器打开窗口里显示的地址即可观看: 页面是服务端内嵌的 MSE 播放器,
 * 不依赖任何外部脚本; 不支持 MSE 的浏览器退回原生 HLS。
 *
 * 采集线程独立于 GUI 线程: 桌面复制与 NVENC 会话都建在采集线程里,
 * 帧通过 UiHlsServer_PushFrame (任意线程可调) 投递给服务端。
 */
#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include "ui/ui_app.h"
#include "ui/ui_layout.h"
#include "ui/ui_widgets.h"
#include "net/ui_net.h"
#include "net/ui_hls.h"
#include "third_party/nvenc/nvEncodeAPI.h"

#define HLS_PATH   "/live"
#define CAP_FPS    30
#define GOP_FRAMES 60            /* 2 秒一个关键帧, 与默认段时长一致 */
#define LOG_CAP    4096

enum {
	CAP_IDLE = 0,
	CAP_STARTING,
	CAP_RUNNING,
	CAP_E_DLL,                   /* 没有 nvEncodeAPI64.dll */
	CAP_E_D3D,                   /* D3D11 设备/输出枚举失败 */
	CAP_E_DUP,                   /* 桌面复制不可用 */
	CAP_E_NVENC                  /* 编码器初始化/编码失败 */
};

/* ── 内嵌播放页 ──────────────────────────────────────────────────────── */

static const char kPage[] =
"<!doctype html>\n"
"<html lang='zh-CN'><head><meta charset='utf-8'>\n"
"<meta name='viewport' content='width=device-width,initial-scale=1'>\n"
"<title>CUI HLS 直播</title>\n"
"<style>\n"
"html,body{margin:0;height:100%;background:#0f1115;color:#d8dbe2;\n"
"font:13px/1.5 'Segoe UI',system-ui,sans-serif}\n"
".wrap{display:flex;flex-direction:column;height:100%}\n"
"video{flex:1;min-height:0;width:100%;background:#000}\n"
".bar{display:flex;gap:10px;align-items:center;padding:8px 12px;\n"
"background:#171a20;border-top:1px solid #252932}\n"
".dot{width:8px;height:8px;border-radius:50%;background:#5b6270;flex:none}\n"
".dot.on{background:#3fb950}\n"
"#info{margin-left:auto;color:#8b93a1;font-variant-numeric:tabular-nums}\n"
"</style></head><body>\n"
"<div class='wrap'><video id='v' playsinline muted autoplay controls></video>\n"
"<div class='bar'><span class='dot' id='dot'></span><span id='st'>连接中…</span>"
"<span id='info'></span></div></div>\n"
"<script>\n"
"const BASE='" HLS_PATH "';\n"
"const Q=String.fromCharCode(34);\n"
"const v=document.getElementById('v');\n"
"const stEl=document.getElementById('st');\n"
"const infoEl=document.getElementById('info');\n"
"const dot=document.getElementById('dot');\n"
"let ms=null,sb=null,epoch=-1,lastSeq=-1,queue=[],pumping=false;\n"
"let native=false,codec='';\n"
"function say(t,ok){stEl.textContent=t;dot.className=ok?'dot on':'dot';}\n"
"async function fetchBuf(u){\n"
"  const r=await fetch(u,{cache:'no-store'});\n"
"  if(!r.ok)throw new Error(u+' HTTP '+r.status);\n"
"  return await r.arrayBuffer();\n"
"}\n"
"function parsePlaylist(txt){\n"
"  const out={map:null,segs:[]};\n"
"  for(const raw of txt.split(/\\r?\\n/)){\n"
"    const ln=raw.trim();\n"
"    if(!ln)continue;\n"
"    if(ln.indexOf('#EXT-X-MAP:')===0){\n"
"      const i=ln.indexOf('URI=');\n"
"      if(i>=0)out.map=ln.substring(i+4).split(Q).join('').split(';')[0];\n"
"    }else if(ln.charAt(0)!=='#'){\n"
"      const m=ln.match(/^seg(\\d+)\\.m4s$/);\n"
"      if(m)out.segs.push({seq:+m[1],name:ln});\n"
"    }\n"
"  }\n"
"  return out;\n"
"}\n"
"/* 从 init.mp4 的 avcC 盒取 profile/compat/level 拼出 codec 串 */\n"
"function codecOfInit(buf){\n"
"  const u8=new Uint8Array(buf);\n"
"  for(let i=0;i+8<u8.length;i++){\n"
"    if(u8[i]===0x61&&u8[i+1]===0x76&&u8[i+2]===0x63&&u8[i+3]===0x43&&\n"
"       u8[i+4]===1){\n"
"      const h=n=>n.toString(16).padStart(2,'0');\n"
"      return 'avc1.'+h(u8[i+5])+h(u8[i+6])+h(u8[i+7]);\n"
"    }\n"
"  }\n"
"  return '';\n"
"}\n"
"function pump(){\n"
"  if(pumping||!sb||!queue.length)return;\n"
"  pumping=true;\n"
"  const buf=queue.shift();\n"
"  sb.addEventListener('updateend',()=>{pumping=false;pump();},{once:true});\n"
"  try{sb.appendBuffer(buf);}catch(e){pumping=false;say(String(e));}\n"
"}\n"
"function push(b){queue.push(b);pump();}\n"
"async function setup(mapUri,ep){\n"
"  const initBuf=await fetchBuf(BASE+'/'+mapUri);\n"
"  const c=codecOfInit(initBuf);\n"
"  if(!c)throw new Error('init.mp4 缺少 avcC');\n"
"  if(!window.MediaSource||!MediaSource.isTypeSupported(c))return false;\n"
"  if(ms){try{URL.revokeObjectURL(v.src);}catch(e){}}\n"
"  ms=new MediaSource();\n"
"  v.src=URL.createObjectURL(ms);\n"
"  await new Promise(r=>ms.addEventListener('sourceopen',r,{once:true}));\n"
"  sb=ms.addSourceBuffer(c);\n"
"  sb.mode='segments';\n"
"  codec=c;epoch=ep;lastSeq=-1;queue=[];pumping=false;\n"
"  push(initBuf);\n"
"  return true;\n"
"}\n"
"async function tick(){\n"
"  if(native)return;\n"
"  try{\n"
"    const r=await fetch(BASE+'/index.m3u8',{cache:'no-store'});\n"
"    if(r.status===503){say('等待首个关键帧…');return;}\n"
"    if(!r.ok)throw new Error('playlist HTTP '+r.status);\n"
"    const pl=parsePlaylist(await r.text());\n"
"    if(!pl.map||!pl.segs.length){say('等待首个分段…');return;}\n"
"    const em=pl.map.match(/e=(\\d+)/);\n"
"    const ep=em?+em[1]:0;\n"
"    if(!ms||ep!==epoch){\n"
"      const ok=await setup(pl.map,ep);\n"
"      if(!ok){native=true;v.src=BASE+'/index.m3u8';\n"
"        say('原生 HLS 播放',true);return;}\n"
"    }\n"
"    for(const s of pl.segs){\n"
"      if(s.seq<=lastSeq)continue;\n"
"      try{push(await fetchBuf(BASE+'/'+s.name));}catch(e){}\n"
"      lastSeq=s.seq;\n"
"    }\n"
"    if(v.buffered.length){\n"
"      const end=v.buffered.end(v.buffered.length-1);\n"
"      if(end-v.currentTime>4)v.currentTime=end-0.5;\n"
"      const start=v.buffered.start(0);\n"
"      if(v.currentTime-start>12&&!sb.updating){\n"
"        try{sb.remove(start,v.currentTime-6);}catch(e){}\n"
"      }\n"
"    }\n"
"    if(v.paused)v.play().catch(()=>{});\n"
"    infoEl.textContent=codec+' · seg '+lastSeq;\n"
"    say('直播中',true);\n"
"  }catch(e){say(String(e.message||e));}\n"
"}\n"
"tick();\n"
"setInterval(tick,500);\n"
"</script></body></html>\n";

/* ── 状态 ────────────────────────────────────────────────────────────── */

typedef struct App {
	UiApp *app;
	UiNet *net;
	UiHlsServer *srv;
	HANDLE th;
	volatile LONG stop;
	volatile LONG state;
	volatile LONG forceIdr;
	volatile LONG capW, capH;
	volatile LONG64 frames;
	volatile LONG64 bytes;
	int lastState;
	char lanIp[64];
	char log[LOG_CAP];
	int logLen;
} App;

/* 采集线程私有: D3D11 设备 + 桌面复制 + NVENC 会话 */
typedef struct Cap {
	ID3D11Device *dev;
	ID3D11DeviceContext *ctx;
	IDXGIOutput1 *out1;
	IDXGIOutputDuplication *dup;
	ID3D11Texture2D *tex;
	uint32_t w, h;
	void *enc;
	NV_ENC_REGISTERED_PTR reg;
	NV_ENC_INPUT_PTR mapped;
	NV_ENC_OUTPUT_PTR bs;
	NV_ENC_BUFFER_FORMAT fmt;
} Cap;

/* nvEncodeAPI64.dll 整个进程只加载一次, 重建会话时复用函数表 */
typedef struct NvApi {
	HMODULE lib;
	NV_ENCODE_API_FUNCTION_LIST fn;
} NvApi;

static void log_add(App *a, const char *s)
{
	int n = (int)lstrlenA(s);
	if (n <= 0) return;
	if (a->logLen + n + 2 > LOG_CAP) {
		int cut = a->logLen / 2;
		while (cut < a->logLen && a->log[cut] != '\n') cut++;
		if (cut < a->logLen) cut++;
		memmove(a->log, a->log + cut, (size_t)(a->logLen - cut));
		a->logLen -= cut;
	}
	if (a->logLen + n + 1 > LOG_CAP) n = LOG_CAP - a->logLen - 1;
	memcpy(a->log + a->logLen, s, (size_t)n);
	a->logLen += n;
	a->log[a->logLen++] = '\n';
	a->log[a->logLen] = '\0';
	if (a->app) UiApp_Invalidate(a->app);
}

static const char *cap_state_text(int s)
{
	switch (s) {
	case CAP_IDLE: return "已停止";
	case CAP_STARTING: return "正在初始化采集与编码器…";
	case CAP_RUNNING: return "采集中 (零拷贝)";
	case CAP_E_DLL: return "未找到 nvEncodeAPI64.dll (需要 NVIDIA 显卡)";
	case CAP_E_D3D: return "D3D11 设备或输出枚举失败";
	case CAP_E_DUP: return "桌面复制不可用 (无桌面会话?)";
	case CAP_E_NVENC: return "NVENC 初始化或编码失败";
	default: return "未知";
	}
}

/* ── 采集 + 编码 ─────────────────────────────────────────────────────── */

static void cap_free(Cap *c, NvApi *api)
{
	NV_ENCODE_API_FUNCTION_LIST *fn = &api->fn;

	if (fn->nvEncUnmapInputResource && c->mapped)
		fn->nvEncUnmapInputResource(c->enc, c->mapped);
	if (fn->nvEncUnregisterResource && c->reg)
		fn->nvEncUnregisterResource(c->enc, c->reg);
	if (fn->nvEncDestroyBitstreamBuffer && c->bs)
		fn->nvEncDestroyBitstreamBuffer(c->enc, c->bs);
	if (fn->nvEncDestroyEncoder && c->enc)
		fn->nvEncDestroyEncoder(c->enc);
	if (c->tex) c->tex->lpVtbl->Release(c->tex);
	if (c->dup) c->dup->lpVtbl->Release(c->dup);
	if (c->out1) c->out1->lpVtbl->Release(c->out1);
	if (c->ctx) c->ctx->lpVtbl->Release(c->ctx);
	if (c->dev) c->dev->lpVtbl->Release(c->dev);
	ZeroMemory(c, sizeof(*c));
}

static int nv_api_load(NvApi *api)
{
	NVENCSTATUS (NVENCAPI *pCreate)(NV_ENCODE_API_FUNCTION_LIST *);

	ZeroMemory(api, sizeof(*api));
	api->lib = LoadLibraryA("nvEncodeAPI64.dll");
	if (!api->lib) return 0;
	pCreate = (NVENCSTATUS (NVENCAPI *)(NV_ENCODE_API_FUNCTION_LIST *))
		(void *)GetProcAddress(api->lib, "NvEncodeAPICreateInstance");
	if (!pCreate) return 0;
	api->fn.version = NV_ENCODE_API_FUNCTION_LIST_VER;
	return pCreate(&api->fn) == NV_ENC_SUCCESS;
}

static int cap_setup(Cap *c, NvApi *api, App *a)
{
	IDXGIFactory1 *f = NULL;
	IDXGIAdapter1 *ad = NULL;
	IDXGIOutput *out = NULL;
	DXGI_OUTPUT_DESC od;
	D3D_FEATURE_LEVEL fl[2] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
	D3D11_TEXTURE2D_DESC td;
	NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS op;
	NV_ENC_INITIALIZE_PARAMS ip;
	NV_ENC_REGISTER_RESOURCE rr;
	NV_ENC_MAP_INPUT_RESOURCE mr;
	NV_ENC_CREATE_BITSTREAM_BUFFER cb;
	NVENCSTATUS st;
	int ok = 0;

	ZeroMemory(c, sizeof(*c));

	if (FAILED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&f)) ||
	    FAILED(f->lpVtbl->EnumAdapters1(f, 0, &ad)) ||
	    FAILED(D3D11CreateDevice(ad, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, fl, 2,
		D3D11_SDK_VERSION, &c->dev, NULL, &c->ctx)) ||
	    FAILED(ad->lpVtbl->EnumOutputs((IDXGIAdapter *)ad, 0, &out)) ||
	    FAILED(out->lpVtbl->QueryInterface(out, &IID_IDXGIOutput1,
		(void **)&c->out1))) {
		InterlockedExchange(&a->state, CAP_E_D3D);
		goto done;
	}
	if (FAILED(c->out1->lpVtbl->DuplicateOutput(c->out1, (IUnknown *)c->dev,
			&c->dup))) {
		InterlockedExchange(&a->state, CAP_E_DUP);
		goto done;
	}
	out->lpVtbl->GetDesc(out, &od);
	c->w = (uint32_t)(od.DesktopCoordinates.right - od.DesktopCoordinates.left);
	c->h = (uint32_t)(od.DesktopCoordinates.bottom - od.DesktopCoordinates.top);
	if (c->w == 0 || c->h == 0) {
		InterlockedExchange(&a->state, CAP_E_DUP);
		goto done;
	}

	ZeroMemory(&op, sizeof(op));
	op.version = NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS_VER;
	op.deviceType = NV_ENC_DEVICE_TYPE_DIRECTX;
	op.device = c->dev;
	op.apiVersion = NVENCAPI_VERSION;
	if (api->fn.nvEncOpenEncodeSessionEx(&op, &c->enc) != NV_ENC_SUCCESS) {
		InterlockedExchange(&a->state, CAP_E_NVENC);
		goto done;
	}

	/* encodeConfig 留空: 用 P4 + 低延迟预设的驱动默认值, 关键帧由
	 * 每帧的 NV_ENC_PIC_FLAG_FORCEIDR 控制 */
	ZeroMemory(&ip, sizeof(ip));
	ip.version = NV_ENC_INITIALIZE_PARAMS_VER;
	ip.encodeGUID = NV_ENC_CODEC_H264_GUID;
	ip.presetGUID = NV_ENC_PRESET_P4_GUID;
	ip.tuningInfo = NV_ENC_TUNING_INFO_LOW_LATENCY;
	ip.encodeWidth = c->w;
	ip.encodeHeight = c->h;
	ip.darWidth = c->w;
	ip.darHeight = c->h;
	ip.frameRateNum = CAP_FPS;
	ip.frameRateDen = 1;
	ip.enablePTD = 1;
	ip.encodeConfig = NULL;
	if (api->fn.nvEncInitializeEncoder(c->enc, &ip) != NV_ENC_SUCCESS) {
		InterlockedExchange(&a->state, CAP_E_NVENC);
		goto done;
	}

	ZeroMemory(&td, sizeof(td));
	td.Width = c->w;
	td.Height = c->h;
	td.MipLevels = 1;
	td.ArraySize = 1;
	td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
	td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_DEFAULT;
	td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	if (FAILED(c->dev->lpVtbl->CreateTexture2D(c->dev, &td, NULL, &c->tex))) {
		InterlockedExchange(&a->state, CAP_E_D3D);
		goto done;
	}

	ZeroMemory(&rr, sizeof(rr));
	rr.version = NV_ENC_REGISTER_RESOURCE_VER;
	rr.resourceType = NV_ENC_INPUT_RESOURCE_TYPE_DIRECTX;
	rr.width = c->w;
	rr.height = c->h;
	rr.pitch = 0;
	rr.subResourceIndex = 0;
	rr.resourceToRegister = c->tex;
	rr.bufferFormat = NV_ENC_BUFFER_FORMAT_ARGB;
	rr.bufferUsage = NV_ENC_INPUT_IMAGE;
	if (api->fn.nvEncRegisterResource(c->enc, &rr) != NV_ENC_SUCCESS) {
		InterlockedExchange(&a->state, CAP_E_NVENC);
		goto done;
	}
	c->reg = rr.registeredResource;

	ZeroMemory(&mr, sizeof(mr));
	mr.version = NV_ENC_MAP_INPUT_RESOURCE_VER;
	mr.registeredResource = c->reg;
	st = api->fn.nvEncMapInputResource(c->enc, &mr);
	if (st != NV_ENC_SUCCESS) {
		InterlockedExchange(&a->state, CAP_E_NVENC);
		goto done;
	}
	c->mapped = mr.mappedResource;
	c->fmt = mr.mappedBufferFmt;

	ZeroMemory(&cb, sizeof(cb));
	cb.version = NV_ENC_CREATE_BITSTREAM_BUFFER_VER;
	if (api->fn.nvEncCreateBitstreamBuffer(c->enc, &cb) != NV_ENC_SUCCESS) {
		InterlockedExchange(&a->state, CAP_E_NVENC);
		goto done;
	}
	c->bs = cb.bitstreamBuffer;
	ok = 1;

done:
	if (f) f->lpVtbl->Release(f);
	if (ad) ad->lpVtbl->Release(ad);
	if (out) out->lpVtbl->Release(out);
	if (!ok) cap_free(c, api);
	return ok;
}

static int cap_encode(Cap *c, NvApi *api, App *a, uint32_t frame)
{
	NV_ENC_PIC_PARAMS pp;
	NV_ENC_LOCK_BITSTREAM lb;
	UiHlsFrame f;
	int idr;

	idr = (frame % GOP_FRAMES == 0) ||
		InterlockedExchange(&a->forceIdr, 0) != 0;

	ZeroMemory(&pp, sizeof(pp));
	pp.version = NV_ENC_PIC_PARAMS_VER;
	pp.inputWidth = c->w;
	pp.inputHeight = c->h;
	pp.inputPitch = c->w;
	pp.inputBuffer = c->mapped;
	pp.outputBitstream = c->bs;
	pp.bufferFmt = c->fmt;
	pp.pictureStruct = NV_ENC_PIC_STRUCT_FRAME;
	pp.inputTimeStamp = frame;
	pp.inputDuration = 1;
	pp.frameIdx = frame;
	pp.encodePicFlags = idr
		? (NV_ENC_PIC_FLAG_FORCEIDR | NV_ENC_PIC_FLAG_OUTPUT_SPSPPS) : 0;

	if (api->fn.nvEncEncodePicture(c->enc, &pp) != NV_ENC_SUCCESS) return 0;

	ZeroMemory(&lb, sizeof(lb));
	lb.version = NV_ENC_LOCK_BITSTREAM_VER;
	lb.outputBitstream = c->bs;
	if (api->fn.nvEncLockBitstream(c->enc, &lb) != NV_ENC_SUCCESS) return 0;

	f.data = lb.bitstreamBufferPtr;
	f.len = (int)lb.bitstreamSizeInBytes;
	f.key = lb.pictureType == NV_ENC_PIC_TYPE_IDR;
	f.ptsMs = (int64_t)frame * 1000 / CAP_FPS;
	if (a->srv) UiHlsServer_PushFrame(a->srv, &f);
	InterlockedIncrement64(&a->frames);
	InterlockedAdd64(&a->bytes, (LONG64)f.len);
	api->fn.nvEncUnlockBitstream(c->enc, c->bs);
	return 1;
}

/* 采集循环: 返回 0 表示需要重建 (访问丢失/分辨率变化/编码失败) */
static int cap_run(Cap *c, NvApi *api, App *a)
{
	uint32_t frame = 0;
	int haveTex = 0;
	int64_t start = (int64_t)GetTickCount64();

	while (!InterlockedCompareExchange(&a->stop, 0, 0)) {
		DXGI_OUTDUPL_FRAME_INFO fi;
		IDXGIResource *res = NULL;
		HRESULT hr;
		int64_t due = start + (int64_t)frame * 1000 / CAP_FPS;
		int64_t now = (int64_t)GetTickCount64();

		if (due > now) Sleep((DWORD)(due - now));

		hr = c->dup->lpVtbl->AcquireNextFrame(c->dup, 20, &fi, &res);
		if (hr == DXGI_ERROR_ACCESS_LOST || hr == DXGI_ERROR_INVALID_CALL)
			return 0;
		if (SUCCEEDED(hr)) {
			ID3D11Texture2D *src = NULL;
			int bad = 0;
			if (SUCCEEDED(res->lpVtbl->QueryInterface(res,
					&IID_ID3D11Texture2D, (void **)&src))) {
				D3D11_TEXTURE2D_DESC d;
				src->lpVtbl->GetDesc(src, &d);
				if (d.Width != c->w || d.Height != c->h) bad = 1;
				else {
					c->ctx->lpVtbl->CopyResource(c->ctx,
						(ID3D11Resource *)c->tex,
						(ID3D11Resource *)src);
					haveTex = 1;
				}
				src->lpVtbl->Release(src);
			}
			res->lpVtbl->Release(res);
			c->dup->lpVtbl->ReleaseFrame(c->dup);
			if (bad) return 0;
		} else if (hr != DXGI_ERROR_WAIT_TIMEOUT) {
			return 0;
		}

		/* 画面静止时复制超时: 重复编码上一帧, 保证码流与分段不中断 */
		if (!haveTex) continue;
		if (!cap_encode(c, api, a, frame)) return 0;
		frame++;
	}
	return 1;
}

static DWORD WINAPI cap_thread(void *p)
{
	App *a = (App *)p;
	NvApi api;
	Cap c;

	CoInitializeEx(NULL, COINIT_MULTITHREADED);
	InterlockedExchange(&a->state, CAP_STARTING);
	if (!nv_api_load(&api)) {
		InterlockedExchange(&a->state, CAP_E_DLL);
		CoUninitialize();
		return 0;
	}
	while (!InterlockedCompareExchange(&a->stop, 0, 0)) {
		if (cap_setup(&c, &api, a)) {
			InterlockedExchange(&a->capW, (LONG)c.w);
			InterlockedExchange(&a->capH, (LONG)c.h);
			InterlockedExchange(&a->state, CAP_RUNNING);
			if (cap_run(&c, &api, a) == 0 && !a->stop)
				InterlockedExchange(&a->state, CAP_STARTING);
			cap_free(&c, &api);
		}
		if (InterlockedCompareExchange(&a->stop, 0, 0)) break;
		Sleep(500);
	}
	InterlockedExchange(&a->state, CAP_IDLE);
	CoUninitialize();
	return 0;
}

/* ── 启停 ────────────────────────────────────────────────────────────── */

/* 取第一个已启用网卡上的 IPv4 地址, 供局域网内其它设备访问; 失败留空串 */
static void lan_ipv4(char *out, int cap)
{
	ULONG size = 16384;
	ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
		GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_SKIP_FRIENDLY_NAME;
	IP_ADAPTER_ADDRESSES *buf, *ad;
	DWORD r;

	if (cap < 16) { out[0] = '\0'; return; }
	out[0] = '\0';
	buf = (IP_ADAPTER_ADDRESSES *)HeapAlloc(GetProcessHeap(), 0, size);
	if (!buf) return;
	r = GetAdaptersAddresses(AF_INET, flags, NULL, buf, &size);
	if (r == ERROR_BUFFER_OVERFLOW) {
		IP_ADAPTER_ADDRESSES *nb = (IP_ADAPTER_ADDRESSES *)
			HeapReAlloc(GetProcessHeap(), 0, buf, size);
		if (!nb) { HeapFree(GetProcessHeap(), 0, buf); return; }
		buf = nb;
		r = GetAdaptersAddresses(AF_INET, flags, NULL, buf, &size);
	}
	if (r == NO_ERROR) {
		for (ad = buf; ad && !out[0]; ad = ad->Next) {
			IP_ADAPTER_UNICAST_ADDRESS *ua;
			if (ad->OperStatus != IfOperStatusUp) continue;
			if (ad->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
			for (ua = ad->FirstUnicastAddress; ua; ua = ua->Next) {
				struct sockaddr_in *sa =
					(struct sockaddr_in *)ua->Address.lpSockaddr;
				unsigned char *b;
				if (!sa || sa->sin_family != AF_INET) continue;
				if (sa->sin_addr.s_addr == htonl(INADDR_LOOPBACK)) continue;
				b = (unsigned char *)&sa->sin_addr.s_addr;
				wsprintfA(out, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
				break;
			}
		}
	}
	HeapFree(GetProcessHeap(), 0, buf);
}

static void live_start(App *a)
{
	UiHlsConfig cfg;
	UiHlsCallbacks cb;

	if (a->srv) { log_add(a, "[live] 已在运行"); return; }
	if (!a->net) { log_add(a, "[live] 网络层未初始化"); return; }

	ZeroMemory(&cfg, sizeof(cfg));
	cfg.bindHost = "0.0.0.0";           /* 所有网卡, 局域网内其它设备可访问 */
	cfg.port = 0;                       /* 临时端口, 实际端口见窗口 */
	cfg.path = HLS_PATH;
	cfg.codec = UI_HLS_CODEC_H264;
	cfg.segSeconds = 2;
	cfg.segCount = 6;
	cfg.page = kPage;
	cfg.pageLen = 0;

	ZeroMemory(&cb, sizeof(cb));
	a->srv = UiHlsServer_Create(a->net, &cfg, &cb, a);
	if (!a->srv) { log_add(a, "[live] HLS 服务端启动失败"); return; }

	lan_ipv4(a->lanIp, (int)sizeof(a->lanIp));
	{
		char msg[160];
		wsprintfA(msg, "[live] 监听 0.0.0.0:%d  本机 %s",
			UiHlsServer_Port(a->srv), a->lanIp[0] ? a->lanIp : "127.0.0.1");
		log_add(a, msg);
	}

	InterlockedExchange(&a->stop, 0);
	InterlockedExchange(&a->frames, 0);
	InterlockedExchange64(&a->bytes, 0);
	a->th = CreateThread(NULL, 0, cap_thread, a, 0, NULL);
	if (!a->th) {
		log_add(a, "[live] 采集线程创建失败");
		UiHlsServer_Destroy(a->srv);
		a->srv = NULL;
		return;
	}
	log_add(a, "[live] 已启动: 桌面复制 -> NVENC -> HLS");
}

static void live_stop(App *a)
{
	if (!a->srv && !a->th) { log_add(a, "[live] 未在运行"); return; }
	InterlockedExchange(&a->stop, 1);
	if (a->th) {
		WaitForSingleObject(a->th, 5000);
		CloseHandle(a->th);
		a->th = NULL;
	}
	if (a->srv) {
		UiHlsServer_Destroy(a->srv);
		a->srv = NULL;
	}
	log_add(a, "[live] 已停止");
}

/* ── UiApp ───────────────────────────────────────────────────────────── */

static void on_init(UiApp *app, void *user)
{
	App *a = (App *)user;
	UiNetConfig cfg;

	a->app = app;
	ZeroMemory(&cfg, sizeof(cfg));
	a->net = UiNet_Create(&cfg);
	log_add(a, a->net ? "[net] 初始化完成" : "[net] 初始化失败");
	log_add(a, "零拷贝链路: 桌面复制纹理 -> GPU CopyResource -> NVENC 显存输入");
	live_start(a);
}

static void draw_kv(App *a, UiRect rc, const char *k, const char *v)
{
	UiTheme *t = &a->app->theme;
	Gfx_Text(a->app->gfx, t->fSmall, k, Ui_Rect(rc.x, rc.y, 110, rc.h),
		t->hint, GFX_TEXT_VCENTER);
	Gfx_Text(a->app->gfx, t->fBody, v, Ui_Rect(rc.x + 110, rc.y,
		rc.w - 110, rc.h), t->text, GFX_TEXT_VCENTER);
}

static void draw_log(App *a, UiRect rc)
{
	char *p = a->log;
	int maxLines = ((int)rc.h - 4) / 18;
	int lines = 0, skip, ly = (int)rc.y;

	for (; *p; ) {
		char *nl = p;
		while (*nl && *nl != '\n') nl++;
		lines++;
		p = *nl ? nl + 1 : nl;
	}
	skip = lines > maxLines ? lines - maxLines : 0;
	p = a->log;
	for (; *p && skip > 0; skip--) {
		while (*p && *p != '\n') p++;
		if (*p) p++;
	}
	for (; *p; ) {
		char line[240];
		int n = 0;
		while (p[n] && p[n] != '\n' && n < 230) { line[n] = p[n]; n++; }
		line[n] = '\0';
		Gfx_Text(a->app->gfx, a->app->theme.fSmall, line,
			Ui_Rect(rc.x, (float)ly, rc.w, 18), a->app->theme.text2,
			GFX_TEXT_VCENTER);
		ly += 18;
		p += n;
		if (*p == '\n') p++;
	}
}

/* 标题行右侧圆形关闭键的位置: 卡片内右上角, 与标题行同高 */
static UiRect close_rect(UiApp *app)
{
	return Ui_Rect(app->w - 72.0f, 38.0f, 30.0f, 30.0f);
}

/* 圆形关闭键: hover 渐入标准关闭红 + 白色对角线 (参考 markdown/advanced 样例) */
static void draw_close(App *a, UiRect rc)
{
	UiApp *app = a->app;
	UiTheme *t = &app->theme;
	UiId id = Ui_Id("live.close", 0, 0);
	UiWidgetState cs = Ui_State(&app->ui, id, rc, 1);
	UiColor c;
	float cx, cy, d;

	if (cs.hover > 0.01f)
		Gfx_FillRoundRect(app->gfx, rc, rc.w * 0.5f,
			Ui_ColorAlpha(0xFFE81123, (int)(cs.hover * 232.0f)));
	c = Ui_ColorMix(t->text2, 0xFFFFFFFF, cs.hover);
	cx = rc.x + rc.w * 0.5f;
	cy = rc.y + rc.h * 0.5f;
	d = 5.0f;
	Gfx_Line(app->gfx, cx - d, cy - d, cx + d, cy + d, c, 1.6f);
	Gfx_Line(app->gfx, cx - d, cy + d, cx + d, cy - d, c, 1.6f);
	if (cs.hovered) Ui_SetCursor(&app->ui, id, UI_CURSOR_HAND);
	if (app->ui.clicked == id) UiApp_Close(app);
}

static void on_frame(UiApp *app, void *user)
{
	App *a = (App *)user;
	UiTheme *t = &app->theme;
	UiRect card, inner, vc[6], cells[3];
	UiFixedSize vf[6], fx[3];
	UiMeasureItem vit[6], it[3];
	UiHlsStats st;
	char line[320];
	int i;

	Gfx_FillRoundRectGradV(app->gfx, Ui_Rect(0, 0, app->w, app->h),
		14.0f, t->page, t->page2);
	card = Ui_Rect(20, 20, app->w - 40, app->h - 40);
	Ui_Panel(&app->ui, card);
	inner = Ui_Rect(card.x + 22, card.y + 18, card.w - 44, card.h - 36);

	vf[0].w = 0.0f; vf[0].h = 30.0f;    /* 标题 */
	vf[1].w = 0.0f; vf[1].h = 22.0f;    /* 地址 */
	vf[2].w = 0.0f; vf[2].h = 22.0f;    /* 播放列表 */
	vf[3].w = 0.0f; vf[3].h = 22.0f;    /* 采集 */
	vf[4].w = 0.0f; vf[4].h = 34.0f;    /* 按钮 */
	vf[5].w = 0.0f; vf[5].h = 0.0f;     /* 日志 */
	for (i = 0; i < 5; i++) vit[i] = Ui_FixedItem(&vf[i], 0.0f);
	vit[5] = Ui_FixedItem(&vf[5], 1.0f);
	vit[5].minSize = 120.0f;
	if (!Ui_FlexLayout(inner, UI_COLUMN, 10.0f, vit, 6, vc)) {
		float yy = inner.y;
		for (i = 0; i < 5; i++) {
			vc[i] = Ui_Rect(inner.x, yy, inner.w, vf[i].h);
			yy += vf[i].h + 10.0f;
		}
		vc[5] = Ui_Rect(inner.x, yy, inner.w, inner.y + inner.h - yy);
	}

	{
		int s = InterlockedCompareExchange(&a->state, 0, 0);
		if (s != a->lastState) {
			char msg[160];
			wsprintfA(msg, "[cap] %s", cap_state_text(s));
			log_add(a, msg);
			a->lastState = s;
		}
	}

	Gfx_Text(app->gfx, t->fBig, "CUI HLS 直播 · DXGI 零拷贝 + NVENC",
		Ui_Rect(vc[0].x, vc[0].y, vc[0].w - 44.0f, vc[0].h),
		t->text, GFX_TEXT_VCENTER);
	draw_close(a, close_rect(app));
	if (a->srv) {
		const char *host = a->lanIp[0] ? a->lanIp : "127.0.0.1";
		wsprintfA(line, "http://%s:%d/   (本机 127.0.0.1 同端口)",
			host, UiHlsServer_Port(a->srv));
	} else {
		lstrcpyA(line, "未运行");
	}
	draw_kv(a, vc[1], "浏览器打开", line);
	if (a->srv) {
		const char *host = a->lanIp[0] ? a->lanIp : "127.0.0.1";
		wsprintfA(line, "http://%s:%d%s/index.m3u8",
			host, UiHlsServer_Port(a->srv), HLS_PATH);
	} else {
		lstrcpyA(line, "-");
	}
	draw_kv(a, vc[2], "播放列表", line);

	ZeroMemory(&st, sizeof(st));
	if (a->srv) UiHlsServer_Stats(a->srv, &st);
	{
		LONG64 fr = InterlockedCompareExchange64(&a->frames, 0, 0);
		LONG64 by = InterlockedCompareExchange64(&a->bytes, 0, 0);
		wsprintfA(line, "%dx%d  %d fps  已编码 %d 帧  %d KB  缓存 %d 段  客户端 %d  丢帧 %d",
			(int)a->capW, (int)a->capH, CAP_FPS, (int)fr, (int)(by / 1024),
			(int)st.segLive, st.clients, (int)st.framesDrop);
	}
	draw_kv(a, vc[3], "采集状态", line);

	fx[0].w = 116.0f; fx[1].w = 96.0f; fx[2].w = 120.0f;
	for (i = 0; i < 3; i++) fx[i].h = vc[4].h;
	it[0] = Ui_FixedItem(&fx[0], 0.0f);
	it[1] = Ui_FixedItem(&fx[1], 0.0f);
	it[2] = Ui_FixedItem(&fx[2], 0.0f);
	if (Ui_FlexLayout(vc[4], UI_ROW, 8.0f, it, 3, cells)) {
		if (Ui_Button(&app->ui, Ui_Id("live.start", 0, 0), cells[0],
			"开始直播", UI_BTN_PRIMARY, a->srv == NULL)) live_start(a);
		if (Ui_Button(&app->ui, Ui_Id("live.stop", 0, 0), cells[1],
			"停止", UI_BTN_SECONDARY, a->srv != NULL)) live_stop(a);
		if (Ui_Button(&app->ui, Ui_Id("live.idr", 0, 0), cells[2],
			"立即关键帧", UI_BTN_SECONDARY, a->srv != NULL))
			InterlockedExchange(&a->forceIdr, 1);
	}

	Gfx_FillRect(app->gfx, Ui_Rect(vc[5].x, vc[5].y - 5, vc[5].w, 1.0f),
		t->border);
	draw_log(a, vc[5]);
}

static void on_timer(UiApp *app, void *user)
{
	(void)user;
	UiApp_Invalidate(app);
}

static void on_shutdown(UiApp *app, void *user)
{
	App *a = (App *)user;
	(void)app;
	live_stop(a);
	if (a->net) { UiNet_Destroy(a->net); a->net = NULL; }
}

static int on_nchittest(UiApp *app, int x, int y, LRESULT *hit, void *user)
{
	float s = app->scale > 0.0f ? app->scale : 1.0f;
	UiRect cr = close_rect(app);
	float dx = (float)x / s, dy = (float)y / s;

	(void)user;
	/* 关闭键落在标题拖动带内, 命中它时不当作拖动 */
	if (dx >= cr.x && dx < cr.x + cr.w && dy >= cr.y && dy < cr.y + cr.h)
		return 0;
	if (y < (int)(50.0f * app->scale)) { *hit = HTCAPTION; return 1; }
	return 0;
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
	static App a;
	UiAppCallbacks cb;
	(void)inst; (void)prev; (void)cmd; (void)show;
	ZeroMemory(&cb, sizeof(cb));
	cb.init = on_init;
	cb.frame = on_frame;
	cb.timer = on_timer;
	cb.shutdown = on_shutdown;
	cb.nchittest = on_nchittest;
	return UiApp_Run(L"CUI HLS 直播", 900, 560, UI_THEME_LIGHT, &cb, &a);
}

#ifdef NO_CRT_NO_DEFAULTLIB
void __security_init_cookie(void);
void __stdcall startup(void)
{
	__security_init_cookie();
	ExitProcess((UINT)WinMain(GetModuleHandleW(NULL), NULL, NULL, SW_SHOW));
}
#endif
