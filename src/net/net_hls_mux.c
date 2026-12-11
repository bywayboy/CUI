/*
 * net_hls_mux.c - HLS fMP4/CMAF 封装 (H.264)
 *
 * 输入: 访问单元 (一个关键帧/非关键帧的完整 NAL 集合)
 *       - Annex-B (00 00 01 / 00 00 00 01) 或 4 字节大端长度前缀
 *       - 两种混用容忍, 逐 NAL 探测
 * 输出:
 *       init: ftyp + moov (avc1/avcC 来自码流 SPS/PPS)
 *       段:   styp + moof (mfhd/tfhd/tfdt/trun) + mdat
 * 时间轴: timescale 90000; tfdt 相对流首帧连续累加。
 *
 * 所有状态只在 IO 线程使用 (由 net_hls.c 调用)。
 */
#include "net/net_hls_mux.h"

void *malloc(size_t sz);
void *calloc(size_t n, size_t sz);
void free(void *p);
void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
int memcmp(const void *a, const void *b, size_t n);

#define MUX_PS_MAX   512
#define MUX_TS       90000

typedef struct HlsMuxSample {
	int64_t ptsMs;
	uint32_t size;
	uint32_t flags;
} HlsMuxSample;

typedef struct HlsMuxSps {
	int profile, compat, level;
	int width, height;
} HlsMuxSps;

struct HlsMux {
	int ready;
	int epoch;
	unsigned char sps[MUX_PS_MAX];
	int spsLen;
	unsigned char pps[MUX_PS_MAX];
	int ppsLen;
	int profile, compat, level;
	int width, height;
	NetBuf init;

	int segActive;
	int streamStarted;
	int64_t streamStartMs;
	int64_t segStartMs;
	NetBuf data;
	HlsMuxSample *samples;
	int count, cap;
};

/* ── 大端写出 / box 工具 ─────────────────────────────────────────────── */

static void w8_(NetBuf *b, unsigned v)
{
	NetBuf_AppendChar(b, (char)(v & 0xFF));
}

static void w16_(NetBuf *b, unsigned v)
{
	w8_(b, (v >> 8) & 0xFF);
	w8_(b, v & 0xFF);
}

static void w32_(NetBuf *b, uint32_t v)
{
	w8_(b, (v >> 24) & 0xFF);
	w8_(b, (v >> 16) & 0xFF);
	w8_(b, (v >> 8) & 0xFF);
	w8_(b, v & 0xFF);
}

static void w64_(NetBuf *b, uint64_t v)
{
	w32_(b, (uint32_t)(v >> 32));
	w32_(b, (uint32_t)v);
}

static void w4cc_(NetBuf *b, const char *s)
{
	NetBuf_Append(b, s, 4);
}

static int box_open_(NetBuf *b, const char *type)
{
	int off = b->len;
	w32_(b, 0);
	w4cc_(b, type);
	return off;
}

static void box_close_(NetBuf *b, int off)
{
	uint32_t sz = (uint32_t)(b->len - off);

	if (off >= 0 && off + 4 <= b->len) {
		b->p[off] = (char)((sz >> 24) & 0xFF);
		b->p[off + 1] = (char)((sz >> 16) & 0xFF);
		b->p[off + 2] = (char)((sz >> 8) & 0xFF);
		b->p[off + 3] = (char)(sz & 0xFF);
	}
}

static void full_box_(NetBuf *b, const char *type, uint32_t vf)
{
	int o = box_open_(b, type);
	w32_(b, vf);
	box_close_(b, o);
}

static void identity_matrix_(NetBuf *b)
{
	w32_(b, 0x00010000u); w32_(b, 0); w32_(b, 0);
	w32_(b, 0); w32_(b, 0x00010000u); w32_(b, 0);
	w32_(b, 0); w32_(b, 0); w32_(b, 0x40000000u);
}

/* ── NAL 扫描 ────────────────────────────────────────────────────────── */

typedef int (*HlsNalCb)(const unsigned char *nal, int len, void *ctx);

/* 1 = Annex-B。长度前缀 AU 的前 4 字节常为 00 00 00 NN, 与起始码冲突时
   以 00 00 01 判定 (NN=01 的长度前缀属于退化输入)。 */
static int is_annexb_(const unsigned char *au, int len)
{
	if (len >= 3 && au[0] == 0 && au[1] == 0 && au[2] == 1) return 1;
	if (len >= 4 && au[0] == 0 && au[1] == 0 && au[2] == 0 && au[3] == 1)
		return 1;
	return 0;
}

static int scan_annexb_(const unsigned char *au, int len, HlsNalCb cb,
	void *ctx)
{
	int i = 0, start = -1, n = 0;

	while (i + 2 < len) {
		if (au[i] == 0 && au[i + 1] == 0 && au[i + 2] == 1) {
			if (start >= 0) {
				int end = i;
				while (end > start && au[end - 1] == 0) end--;
				if (end > start) {
					if (!cb(au + start, end - start, ctx)) return -1;
					n++;
				}
			}
			i += 3;
			start = i;
			continue;
		}
		i++;
	}
	if (start >= 0 && start < len) {
		int end = len;
		while (end > start && au[end - 1] == 0) end--;
		if (end > start) {
			if (!cb(au + start, end - start, ctx)) return -1;
			n++;
		}
	}
	return n > 0 ? n : -1;
}

static int scan_len4_(const unsigned char *au, int len, HlsNalCb cb, void *ctx)
{
	int i = 0, n = 0;

	while (i + 4 <= len) {
		uint32_t l = ((uint32_t)au[i] << 24) | ((uint32_t)au[i + 1] << 16) |
			((uint32_t)au[i + 2] << 8) | (uint32_t)au[i + 3];
		i += 4;
		if (l == 0 || l > (uint32_t)(len - i)) return -1;
		if (!cb(au + i, (int)l, ctx)) return -1;
		i += (int)l;
		n++;
	}
	return (i == len && n > 0) ? n : -1;
}

static int au_scan_(const unsigned char *au, int len, HlsNalCb cb, void *ctx)
{
	if (!au || len <= 0) return -1;
	if (is_annexb_(au, len)) return scan_annexb_(au, len, cb, ctx);
	return scan_len4_(au, len, cb, ctx);
}

typedef struct NalAppend {
	NetBuf *out;
	int count;
} NalAppend;

static int nal_append_cb_(const unsigned char *nal, int len, void *ctx)
{
	NalAppend *a = (NalAppend *)ctx;

	if (len <= 0 || len > 0xFFFFFF) return 0;
	if (!NetBuf_AppendChar(a->out, (char)((len >> 24) & 0xFF))) return 0;
	if (!NetBuf_AppendChar(a->out, (char)((len >> 16) & 0xFF))) return 0;
	if (!NetBuf_AppendChar(a->out, (char)((len >> 8) & 0xFF))) return 0;
	if (!NetBuf_AppendChar(a->out, (char)(len & 0xFF))) return 0;
	if (!NetBuf_Append(a->out, nal, len)) return 0;
	a->count++;
	return 1;
}

/* ── SPS 解析 ────────────────────────────────────────────────────────── */

typedef struct HlsBr {
	const unsigned char *p;
	int len;
	int bit;
	int err;
} HlsBr;

static int br_bit_(HlsBr *b)
{
	int byte, v;

	if (b->bit >= b->len * 8) { b->err = 1; return 0; }
	byte = b->p[b->bit >> 3];
	v = (byte >> (7 - (b->bit & 7))) & 1;
	b->bit++;
	return v;
}

static uint32_t br_bits_(HlsBr *b, int n)
{
	uint32_t v = 0;

	while (n-- > 0) v = (v << 1) | (uint32_t)br_bit_(b);
	return v;
}

static uint32_t br_ue_(HlsBr *b)
{
	int zeros = 0;

	while (br_bit_(b) == 0) {
		if (b->err) return 0;
		if (++zeros > 31) { b->err = 1; return 0; }
	}
	return ((1u << zeros) - 1u) + br_bits_(b, zeros);
}

static int32_t br_se_(HlsBr *b)
{
	uint32_t v = br_ue_(b);

	if (v & 1) return (int32_t)((v + 1) / 2);
	return -(int32_t)(v / 2);
}

static void sps_scaling_list_(HlsBr *b, int size)
{
	int last = 8, next = 8, j;

	for (j = 0; j < size; j++) {
		if (next != 0) {
			int d = br_se_(b);
			next = (last + d + 256) & 255;
		}
		last = (next == 0) ? last : next;
	}
}

static int sps_is_high_(int profile)
{
	switch (profile) {
	case 100: case 110: case 122: case 244: case 44:
	case 83: case 86: case 118: case 128: case 138:
	case 139: case 134: case 135:
		return 1;
	default:
		return 0;
	}
}

static int sps_parse_(const unsigned char *nal, int nlen, HlsMuxSps *out)
{
	unsigned char rb[512];
	int rl = 0, zeros = 0, i;
	int chroma = 1, fmo = 1;
	int cropL = 0, cropR = 0, cropT = 0, cropB = 0;
	uint32_t pw, ph;
	HlsBr br;

	if (nlen < 5 || (nal[0] & 0x1F) != 7) return 0;
	for (i = 1; i < nlen; i++) {
		unsigned char c = nal[i];
		if (zeros >= 2 && c == 3) { zeros = 0; continue; }
		if (rl >= (int)sizeof(rb)) return 0;
		rb[rl++] = c;
		if (c == 0) zeros++; else zeros = 0;
	}

	memset(&br, 0, sizeof(br));
	br.p = rb;
	br.len = rl;
	out->profile = (int)br_bits_(&br, 8);
	out->compat = (int)br_bits_(&br, 8);
	out->level = (int)br_bits_(&br, 8);
	(void)br_ue_(&br);                   /* seq_parameter_set_id */
	if (sps_is_high_(out->profile)) {
		chroma = (int)br_ue_(&br);
		if (chroma > 3) return 0;
		if (chroma == 3) (void)br_bit_(&br);
		(void)br_ue_(&br);           /* bit_depth_luma_minus8 */
		(void)br_ue_(&br);           /* bit_depth_chroma_minus8 */
		(void)br_bit_(&br);          /* qpprime_y_zero_transform_bypass */
		if (br_bit_(&br)) {
			int nl = (chroma != 3) ? 8 : 12;
			for (i = 0; i < nl; i++)
				if (br_bit_(&br)) sps_scaling_list_(&br, i < 6 ? 16 : 64);
		}
	}
	(void)br_ue_(&br);                   /* log2_max_frame_num_minus4 */
	{
		uint32_t poc = br_ue_(&br);
		if (poc == 0) {
			(void)br_ue_(&br);   /* log2_max_pic_order_cnt_lsb_minus4 */
		} else if (poc == 1) {
			uint32_t nr;
			(void)br_bit_(&br);
			(void)br_se_(&br);
			(void)br_se_(&br);
			nr = br_ue_(&br);
			if (nr > 255) return 0;
			for (i = 0; i < (int)nr; i++) (void)br_se_(&br);
		} else if (poc > 2) {
			return 0;
		}
	}
	(void)br_ue_(&br);                   /* max_num_ref_frames */
	(void)br_bit_(&br);                  /* gaps_in_frame_num_allowed */
	pw = br_ue_(&br);
	ph = br_ue_(&br);
	fmo = br_bit_(&br);
	if (!fmo) (void)br_bit_(&br);        /* mb_adaptive_frame_field */
	(void)br_bit_(&br);                  /* direct_8x8_inference */
	if (br_bit_(&br)) {                  /* frame_cropping */
		cropL = (int)br_ue_(&br);
		cropR = (int)br_ue_(&br);
		cropT = (int)br_ue_(&br);
		cropB = (int)br_ue_(&br);
	}
	if (br.err) return 0;
	if (pw > 1023 || ph > 1023) return 0;
	{
		int subW = 1, subH = 1;
		int cropX, cropY, w, h;

		if (chroma == 1) { subW = 2; subH = 2; }
		else if (chroma == 2) { subW = 2; subH = 1; }
		cropX = (chroma != 0) ? subW : 1;
		cropY = ((chroma != 0) ? subH : 1) * (2 - fmo);
		w = (int)(pw + 1) * 16 - (cropL + cropR) * cropX;
		h = (2 - fmo) * (int)(ph + 1) * 16 - (cropT + cropB) * cropY;
		if (w <= 0 || h <= 0 || w > 16384 || h > 16384) return 0;
		out->width = w;
		out->height = h;
	}
	return 1;
}

/* ── init (ftyp + moov) ──────────────────────────────────────────────── */

static void build_avc1_(NetBuf *b, const HlsMux *m)
{
	int avc1 = box_open_(b, "avc1");
	int avcC;
	int i;

	for (i = 0; i < 6; i++) w8_(b, 0);   /* reserved */
	w16_(b, 1);                          /* data_reference_index */
	w16_(b, 0);                          /* pre_defined */
	w16_(b, 0);                          /* reserved */
	w32_(b, 0); w32_(b, 0); w32_(b, 0);  /* pre_defined[3] */
	w16_(b, (unsigned)m->width);
	w16_(b, (unsigned)m->height);
	w32_(b, 0x00480000u);                /* 72 dpi */
	w32_(b, 0x00480000u);
	w32_(b, 0);
	w16_(b, 1);                          /* frame_count */
	for (i = 0; i < 32; i++) w8_(b, 0);  /* compressorname */
	w16_(b, 0x0018);                     /* depth */
	w16_(b, 0xFFFF);                     /* pre_defined */

	avcC = box_open_(b, "avcC");
	w8_(b, 1);                           /* configurationVersion */
	w8_(b, (unsigned)m->profile);
	w8_(b, (unsigned)m->compat);
	w8_(b, (unsigned)m->level);
	w8_(b, 0xFF);                        /* lengthSizeMinusOne = 3 */
	w8_(b, 0xE1);                        /* numOfSequenceParameterSets = 1 */
	w16_(b, (unsigned)m->spsLen);
	NetBuf_Append(b, m->sps, m->spsLen);
	w8_(b, 1);                           /* numOfPictureParameterSets */
	w16_(b, (unsigned)m->ppsLen);
	NetBuf_Append(b, m->pps, m->ppsLen);
	box_close_(b, avcC);

	box_close_(b, avc1);
}

static int mux_build_init_(HlsMux *m)
{
	NetBuf *b = &m->init;
	int o;

	if (!m->ready) return 0;
	NetBuf_Clear(b);

	o = box_open_(b, "ftyp");
	w4cc_(b, "iso5");
	w32_(b, 0);
	w4cc_(b, "iso5");
	w4cc_(b, "iso6");
	w4cc_(b, "cmfc");
	box_close_(b, o);

	o = box_open_(b, "moov");
	{
		int mvhd = box_open_(b, "mvhd");
		w32_(b, 0);
		w32_(b, 0); w32_(b, 0);      /* creation / modification */
		w32_(b, MUX_TS);             /* timescale */
		w32_(b, 0);                  /* duration */
		w32_(b, 0x00010000u);        /* rate */
		w16_(b, 0x0100);             /* volume */
		w16_(b, 0);                  /* reserved */
		w32_(b, 0); w32_(b, 0);      /* reserved */
		identity_matrix_(b);
		{ int i; for (i = 0; i < 6; i++) w32_(b, 0); } /* pre_defined */
		w32_(b, 2);                  /* next_track_ID */
		box_close_(b, mvhd);
	}
	{
		int trak = box_open_(b, "trak");
		int tkhd = box_open_(b, "tkhd");

		w32_(b, 0x00000003u);        /* enabled | in movie */
		w32_(b, 0); w32_(b, 0);
		w32_(b, 1); w32_(b, 0);      /* track_ID, reserved */
		w32_(b, 0);                  /* duration */
		w32_(b, 0); w32_(b, 0);      /* reserved */
		w16_(b, 0); w16_(b, 0);      /* layer, alternate_group */
		w16_(b, 0); w16_(b, 0);      /* volume, reserved */
		identity_matrix_(b);
		w32_(b, (uint32_t)m->width << 16);
		w32_(b, (uint32_t)m->height << 16);
		box_close_(b, tkhd);

		{
			int mdia = box_open_(b, "mdia");
			int mdhd = box_open_(b, "mdhd");
			w32_(b, 0);
			w32_(b, 0); w32_(b, 0);
			w32_(b, MUX_TS);
			w32_(b, 0);
			w16_(b, 0x55C4);     /* language "und" */
			w16_(b, 0);
			box_close_(b, mdhd);

			{
				int hdlr = box_open_(b, "hdlr");
				w32_(b, 0);
				w32_(b, 0);      /* pre_defined */
				w4cc_(b, "vide");
				w32_(b, 0); w32_(b, 0); w32_(b, 0); /* reserved */
				NetBuf_Append(b, "VideoHandler\0", 13);
				box_close_(b, hdlr);
			}
			{
				int minf = box_open_(b, "minf");
				full_box_(b, "vmhd", 0x00000001u);
				{
					int dinf = box_open_(b, "dinf");
					int dref = box_open_(b, "dref");
					w32_(b, 0);
					w32_(b, 1);
					full_box_(b, "url ", 0x00000001u);
					box_close_(b, dref);
					box_close_(b, dinf);
				}
				{
					int stbl = box_open_(b, "stbl");
					int stsd = box_open_(b, "stsd");
					w32_(b, 0);
					w32_(b, 1);
					build_avc1_(b, m);
					box_close_(b, stsd);
					full_box_(b, "stts", 0);
					full_box_(b, "stsc", 0);
					{
						int stsz = box_open_(b, "stsz");
						w32_(b, 0);
						w32_(b, 0);
						w32_(b, 0);
						box_close_(b, stsz);
					}
					full_box_(b, "stco", 0);
					box_close_(b, stbl);
				}
				box_close_(b, minf);
			}
			box_close_(b, mdia);
		}
		box_close_(b, trak);
	}
	{
		int mvex = box_open_(b, "mvex");
		int trex = box_open_(b, "trex");
		w32_(b, 0);
		w32_(b, 1);                  /* track_ID */
		w32_(b, 1);                  /* default_sample_description_index */
		w32_(b, 0);
		w32_(b, 0);
		w32_(b, 0);
		box_close_(b, trex);
		box_close_(b, mvex);
	}
	box_close_(b, o);

	return b->len > 0;
}

/* ── 生命周期 ────────────────────────────────────────────────────────── */

HlsMux *HlsMux_Create(void)
{
	HlsMux *m = (HlsMux *)calloc(1, sizeof(HlsMux));

	if (!m) return NULL;
	NetBuf_Init(&m->init);
	NetBuf_Init(&m->data);
	return m;
}

void HlsMux_Free(HlsMux *m)
{
	if (!m) return;
	NetBuf_Free(&m->init);
	NetBuf_Free(&m->data);
	if (m->samples) free(m->samples);
	free(m);
}

int HlsMux_Ready(const HlsMux *m)
{
	return m ? m->ready : 0;
}

int HlsMux_Epoch(const HlsMux *m)
{
	return m ? m->epoch : 0;
}

const void *HlsMux_InitData(const HlsMux *m, int *len)
{
	if (len) *len = 0;
	if (!m || !m->ready || m->init.len <= 0) return NULL;
	if (len) *len = m->init.len;
	return m->init.p;
}

int HlsMux_SegBytes(const HlsMux *m)
{
	return m ? m->data.len : 0;
}

/* ── 参数集 ──────────────────────────────────────────────────────────── */

typedef struct PsScan {
	const unsigned char *sps;
	int spsLen;
	const unsigned char *pps;
	int ppsLen;
} PsScan;

static int ps_cb_(const unsigned char *nal, int len, void *ctx)
{
	PsScan *s = (PsScan *)ctx;
	int t;

	if (len < 2) return 1;
	t = nal[0] & 0x1F;
	if (t == 7 && !s->sps) { s->sps = nal; s->spsLen = len; }
	else if (t == 8 && !s->pps) { s->pps = nal; s->ppsLen = len; }
	return 1;
}

int HlsMux_Observe(HlsMux *m, const void *au, int len)
{
	PsScan ps;
	HlsMuxSps info;
	int first;

	if (!m || !au || len <= 0) return HLS_MUX_BAD;
	memset(&ps, 0, sizeof(ps));
	if (au_scan_((const unsigned char *)au, len, ps_cb_, &ps) < 0)
		return HLS_MUX_BAD;
	if (!ps.sps || !ps.pps)
		return m->ready ? HLS_MUX_OK : HLS_MUX_NO_PARAM;
	if (ps.spsLen > MUX_PS_MAX || ps.ppsLen > MUX_PS_MAX)
		return HLS_MUX_BAD;
	if (m->ready && m->spsLen == ps.spsLen && m->ppsLen == ps.ppsLen &&
	    memcmp(m->sps, ps.sps, (size_t)ps.spsLen) == 0 &&
	    memcmp(m->pps, ps.pps, (size_t)ps.ppsLen) == 0)
		return HLS_MUX_OK;
	if (!sps_parse_(ps.sps, ps.spsLen, &info)) return HLS_MUX_BAD;

	first = !m->ready;
	memcpy(m->sps, ps.sps, (size_t)ps.spsLen);
	m->spsLen = ps.spsLen;
	memcpy(m->pps, ps.pps, (size_t)ps.ppsLen);
	m->ppsLen = ps.ppsLen;
	m->profile = info.profile;
	m->compat = info.compat;
	m->level = info.level;
	m->width = info.width;
	m->height = info.height;
	if (!first) m->epoch++;
	m->ready = 1;
	if (!mux_build_init_(m)) {
		m->ready = 0;
		return HLS_MUX_BAD;
	}
	return first ? HLS_MUX_FIRST : HLS_MUX_CHANGED;
}

/* ── 分段 ────────────────────────────────────────────────────────────── */

int HlsMux_BeginSeg(HlsMux *m, int64_t ptsMs)
{
	if (!m || !m->ready) return 0;
	NetBuf_Clear(&m->data);
	m->count = 0;
	m->segActive = 1;
	m->segStartMs = ptsMs;
	if (!m->streamStarted) {
		m->streamStarted = 1;
		m->streamStartMs = ptsMs;
	}
	return 1;
}

void HlsMux_ResetSeg(HlsMux *m)
{
	if (!m) return;
	NetBuf_Clear(&m->data);
	m->count = 0;
	m->segActive = 0;
}

int HlsMux_AddAu(HlsMux *m, const void *au, int len, int64_t ptsMs, int key)
{
	NalAppend ap;
	int start;
	int n;

	if (!m || !m->ready || !m->segActive || !au || len <= 0) return 0;
	start = m->data.len;
	ap.out = &m->data;
	ap.count = 0;
	n = au_scan_((const unsigned char *)au, len, nal_append_cb_, &ap);
	if (n < 0 || ap.count <= 0) {
		m->data.len = start;
		if (m->data.p) m->data.p[start] = '\0';
		return 0;
	}
	if (m->count >= m->cap) {
		int cap = m->cap ? m->cap * 2 : 64;
		HlsMuxSample *p = (HlsMuxSample *)malloc((size_t)cap *
			sizeof(HlsMuxSample));
		if (!p) {
			m->data.len = start;
			if (m->data.p) m->data.p[start] = '\0';
			return 0;
		}
		if (m->samples && m->count > 0)
			memcpy(p, m->samples,
				(size_t)m->count * sizeof(HlsMuxSample));
		if (m->samples) free(m->samples);
		m->samples = p;
		m->cap = cap;
	}
	m->samples[m->count].ptsMs = ptsMs;
	m->samples[m->count].size = (uint32_t)(m->data.len - start);
	m->samples[m->count].flags = key ? 0x02000000u : 0x01010000u;
	m->count++;
	return 1;
}

int HlsMux_EndSeg(HlsMux *m, int64_t endPtsMs, uint32_t seq, NetBuf *out)
{
	int moofOff, mfhd, traf, tfhd, tfdt, trun, doOff, i, o;
	int64_t baseMs;
	uint32_t dataOff;
	int32_t prevDur = 0;

	if (!m || !out || !m->ready || !m->segActive || m->count <= 0 ||
	    m->data.len <= 0)
		return 0;

	o = box_open_(out, "styp");
	w4cc_(out, "msdh");
	w32_(out, 0);
	w4cc_(out, "msdh");
	w4cc_(out, "msix");
	box_close_(out, o);

	baseMs = m->segStartMs - m->streamStartMs;
	if (baseMs < 0) baseMs = 0;

	moofOff = box_open_(out, "moof");
	mfhd = box_open_(out, "mfhd");
	w32_(out, 0);
	w32_(out, seq + 1);
	box_close_(out, mfhd);

	traf = box_open_(out, "traf");
	tfhd = box_open_(out, "tfhd");
	w32_(out, 0x020002u);                /* default-base-is-moof | sdi */
	w32_(out, 1);                        /* track_ID */
	w32_(out, 1);                        /* sample_description_index */
	box_close_(out, tfhd);

	tfdt = box_open_(out, "tfdt");
	w32_(out, 0x01000000u);              /* version 1 */
	w64_(out, (uint64_t)(baseMs * (MUX_TS / 1000)));
	box_close_(out, tfdt);

	trun = box_open_(out, "trun");
	w32_(out, 0x000701u);                /* offset+duration+size+flags */
	w32_(out, (uint32_t)m->count);
	doOff = out->len;
	w32_(out, 0);                        /* data_offset 占位 */
	for (i = 0; i < m->count; i++) {
		int64_t t = (m->samples[i].ptsMs - m->streamStartMs) *
			(MUX_TS / 1000);
		int64_t t2 = (i + 1 < m->count)
			? (m->samples[i + 1].ptsMs - m->streamStartMs) *
				(MUX_TS / 1000)
			: (endPtsMs - m->streamStartMs) * (MUX_TS / 1000);
		int64_t d = t2 - t;
		uint32_t du;

		if (d <= 0) d = prevDur > 0 ? prevDur : (MUX_TS / 1000);
		if (d > 0x7FFFFFFF) d = 0x7FFFFFFF;
		du = (uint32_t)d;
		prevDur = (int32_t)du;
		w32_(out, du);
		w32_(out, m->samples[i].size);
		w32_(out, m->samples[i].flags);
	}
	box_close_(out, trun);
	box_close_(out, traf);
	box_close_(out, moofOff);

	dataOff = (uint32_t)(out->len - moofOff) + 8;
	if (doOff >= 0 && doOff + 4 <= out->len) {
		out->p[doOff] = (char)((dataOff >> 24) & 0xFF);
		out->p[doOff + 1] = (char)((dataOff >> 16) & 0xFF);
		out->p[doOff + 2] = (char)((dataOff >> 8) & 0xFF);
		out->p[doOff + 3] = (char)(dataOff & 0xFF);
	}

	w32_(out, (uint32_t)(8 + m->data.len));
	w4cc_(out, "mdat");
	if (!NetBuf_Append(out, m->data.p, m->data.len)) {
		HlsMux_ResetSeg(m);
		return 0;
	}

	HlsMux_ResetSeg(m);
	return 1;
}
