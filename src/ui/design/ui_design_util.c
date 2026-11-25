/*
 * ui_design_util.c - 设计器内部: 0CRT 分配器与动态字符串
 * 供 JSON 写/解析与代码生成共用, 不感知模型语义.
 */
#include "ui/design/ui_design_internal.h"

void *dn_alloc(size_t n)
{
	return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n);
}

void *dn_realloc(void *p, size_t n)
{
	if (p) return HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, p, n);
	return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n);
}

void dn_free(void *p)
{
	if (p) HeapFree(GetProcessHeap(), 0, p);
}

char *dn_strdup(const char *s)
{
	size_t n;
	char *p;
	if (!s) s = "";
	n = strlen(s) + 1;
	p = (char *)dn_alloc(n);
	if (p) memcpy(p, s, n);
	return p;
}

void ds_init(UiDStr *s)
{
	memset(s, 0, sizeof(*s));
}

void ds_free(UiDStr *s)
{
	dn_free(s->p);
	memset(s, 0, sizeof(*s));
}

static int ds_reserve(UiDStr *s, int need)
{
	int nc;
	char *np;
	if (s->failed) return 0;
	if (need <= s->cap) return 1;
	nc = s->cap > 0 ? s->cap : 512;
	while (nc < need) {
		if (nc > 0x3FFFFFFF) { s->failed = 1; return 0; }
		nc *= 2;
	}
	np = (char *)dn_realloc(s->p, (size_t)nc);
	if (!np) { s->failed = 1; return 0; }
	s->p = np;
	s->cap = nc;
	return 1;
}

void ds_add(UiDStr *s, const char *text)
{
	int n;
	if (!s || !text || s->failed) return;
	n = (int)strlen(text);
	if (!ds_reserve(s, s->n + n + 1)) return;
	memcpy(s->p + s->n, text, (size_t)n);
	s->n += n;
	s->p[s->n] = 0;
}

void ds_addf(UiDStr *s, const char *fmt, ...)
{
	char b[256], *text = b;
	va_list ap;
	size_t cap = sizeof(b);
	int n;
	if (!s || !fmt || s->failed) return;
	for (;;) {
		va_start(ap, fmt);
		n = vsnprintf(text, cap, fmt, ap);
		va_end(ap);
		if (n < 0) { s->failed = 1; break; }
		if ((size_t)n < cap - 1) break;
		if (cap > 0x3FFFFFFF) { s->failed = 1; break; }
		{
			char *next = (char *)dn_alloc(cap * 2);
			if (!next) { s->failed = 1; break; }
			if (text != b) dn_free(text);
			text = next;
			cap *= 2;
		}
	}
	if (!s->failed) {
		if (!ds_reserve(s, s->n + n + 1)) n = -1;
		else {
			memcpy(s->p + s->n, text, (size_t)n);
			s->n += n;
			s->p[s->n] = 0;
		}
	}
	if (text != b) dn_free(text);
}
