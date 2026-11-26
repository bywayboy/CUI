/*
 * designer_util.c - 通用辅助: 状态/格式化/颜色/宽窄字符串/分配
 */
#include "design/designer_internal.h"

int d_reserve(void **ptr, int *cap, int need, size_t elem)
{
	int next;
	void *p;
	if (need <= *cap) return 1;
	next = *cap > 0 ? *cap : 16;
	while (next < need) {
		if (next > 0x3FFFFFFF) { next = need; break; }
		next *= 2;
	}
	p = *ptr ? HeapReAlloc(GetProcessHeap(), 0, *ptr, (SIZE_T)next * elem)
		: HeapAlloc(GetProcessHeap(), 0, (SIZE_T)next * elem);
	if (!p) return 0;
	*ptr = p;
	*cap = next;
	return 1;
}

int d_sel_add(int idx)
{
	if (!d_reserve((void **)&g_d.selSet, &g_d.selSetCap,
	    g_d.selSetN + 1, sizeof(*g_d.selSet))) return 0;
	g_d.selSet[g_d.selSetN++] = idx;
	return 1;
}

/* ── 通用辅助 ───────────────────────────────────────────────────────── */

void d_status(const char *s)
{
	UiDesign_SetText(g_d.status, sizeof(g_d.status), s);
	if (g_d.app) UiApp_Invalidate(g_d.app);
}

void d_error(const char *s)
{
	UiDesign_SetText(g_d.error, sizeof(g_d.error), s);
	d_status(s);
}

int d_atoi(const char *s)
{
	int v = 0, sign = 1;
	if (!s) return 0;
	while (*s == ' ' || *s == '\t') s++;
	if (*s == '-') { sign = -1; s++; }
	while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
	return v * sign;
}

double d_atof(const char *s)
{
	int sign = 1;
	double v = 0, f = 0, div = 1;
	if (!s) return 0;
	while (*s == ' ' || *s == '\t') s++;
	if (*s == '-') { sign = -1; s++; }
	else if (*s == '+') s++;
	while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
	if (*s == '.') {
		s++;
		while (*s >= '0' && *s <= '9') { f = f * 10 + (*s++ - '0'); div *= 10; }
	}
	return sign * (v + f / div);
}

void d_fmt(char *b, int cap, float v)
{
	if (v == (float)(int)v) snprintf(b, (size_t)cap, "%d", (int)v);
	else snprintf(b, (size_t)cap, "%.2f", v);
}

float d_clampf(float v, float lo, float hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

void d_fmt_color(char *b, int cap, unsigned c)
{
	snprintf(b, (size_t)cap, "#%02X%02X%02X%02X",
		(c >> 16) & 0xFFu, (c >> 8) & 0xFFu, c & 0xFFu, (c >> 24) & 0xFFu);
}

unsigned d_parse_color(const char *s, unsigned fallback)
{
	unsigned v = 0;
	int n = 0, i;
	if (!s || s[0] != '#') return fallback;
	for (i = 1; s[i] && n < 8; i++, n++) {
		char c = s[i];
		int h;
		if (c >= '0' && c <= '9') h = c - '0';
		else if (c >= 'a' && c <= 'f') h = c - 'a' + 10;
		else if (c >= 'A' && c <= 'F') h = c - 'A' + 10;
		else return fallback;
		v = (v << 4) | (unsigned)h;
	}
	if (n == 6) v |= 0xFF000000u;
	else if (n != 8) return fallback;
	return v;
}

int d_option_count(const char *s)
{
	return UiDesign_OptionCount(s);
}

int d_track_count(const char *s)
{
	int n = 0;
	if (!s) return 0;
	while (*s) {
		while (*s == ',' || *s == ' ' || *s == '\t') s++;
		if (!*s) break;
		n++;
		while (*s && *s != ',') s++;
	}
	return n;
}

const char *d_dp_mode_name(int m)
{
	switch (m) {
	case UI_DP_DATETIME: return "DateTime";
	case UI_DP_RANGE_DATE: return "Range Date";
	case UI_DP_RANGE_DATETIME: return "Range DateTime";
	default: return "Date";
	}
}

float d_tabs_header_h(int variant)
{
	if (variant == UI_TAB_PILL) return 34.0f;
	if (variant == UI_TAB_CARD) return 36.0f;
	return 38.0f;
}

void d_inset(UiRect r, const float *pad, UiRect *out)
{
	out->x = r.x + pad[0];
	out->y = r.y + pad[1];
	out->w = r.w - pad[0] - pad[2];
	out->h = r.h - pad[1] - pad[3];
	if (out->w < 0) out->w = 0;
	if (out->h < 0) out->h = 0;
}

static void d_wide(const char *utf8, WCHAR *out, int cap)
{
	if (!out || cap <= 0) return;
	out[0] = 0;
	if (utf8) MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out, cap);
}

static void d_utf8(const WCHAR *w, char *out, int cap)
{
	if (!out || cap <= 0) return;
	out[0] = 0;
	if (w) WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL);
}

char *d_strdup(const char *s)
{
	size_t n;
	char *p;
	if (!s) s = "";
	n = strlen(s) + 1;
	p = (char *)HeapAlloc(GetProcessHeap(), 0, n);
	if (p) memcpy(p, s, n);
	return p;
}

static int d_file_exists(const WCHAR *path)
{
	return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

wchar_t *d_wstrdup(const WCHAR *s)
{
	size_t n;
	wchar_t *p;
	if (!s) s = L"";
	n = (lstrlenW(s) + 1) * sizeof(*p);
	p = (wchar_t *)HeapAlloc(GetProcessHeap(), 0, n);
	if (p) memcpy(p, s, n);
	return p;
}

WCHAR *d_wide_alloc(const char *utf8)
{
	int len;
	WCHAR *out;
	if (!utf8) utf8 = "";
	len = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, NULL, 0);
	if (len <= 0) return NULL;
	out = (WCHAR *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)len * sizeof(*out));
	if (out) MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out, len);
	return out;
}

void d_set_dir(WCHAR **dst, const WCHAR *file)
{
	WCHAR *next;
	int i, cut = -1, len;
	if (!file) return;
	for (i = 0; file[i]; i++) if (file[i] == L'\\' || file[i] == L'/') cut = i;
	len = cut >= 0 ? cut + 1 : 0;
	next = (WCHAR *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)(len + 1) * sizeof(*next));
	if (!next) return;
	for (i = 0; i < len; i++) next[i] = file[i];
	next[len] = 0;
	HeapFree(GetProcessHeap(), 0, *dst);
	*dst = next;
}

void d_dir_of(const WCHAR *file, WCHAR *out, int cap)
{
	int i, cut = -1;
	if (!out || cap <= 0) return;
	out[0] = 0;
	if (!file) return;
	for (i = 0; file[i]; i++) if (file[i] == L'\\' || file[i] == L'/') cut = i;
	for (i = 0; i <= cut && i < cap - 1; i++) out[i] = file[i];
	out[i] = 0;
}

static void d_doc_path_wide(WCHAR *out, int cap)
{
	d_wide(g_d.doc.path, out, cap);
}

void d_autosize_window(UiDesignHost *w)
{
	if (!w) return;
	if (w->w < 120) w->w = 800;
	if (w->h < 80) w->h = 540;
}

