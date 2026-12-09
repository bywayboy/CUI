/*
 * gallery_index.c - 画廊全局 API 搜索: 查询实现 + 页面别名表
 *
 * 符号表由 tools\gen_api_index.c 生成在 gallery_index_data.c, 本文件不解析
 * 头文件, 只做打分与排序。页面别名让中文关键词也能直达组件页。
 *
 * 0CRT: 只用 windows.h 与 crtstub 提供的字符串函数。
 */
#include "gallery_index.h"
#include "gallery_docs.h"

#include <windows.h>

/* ── 页面别名 ─────────────────────────────────────────────────────────── */

typedef struct PageAlias {
	const char *key;
	int page;
} PageAlias;

static const PageAlias kPageAliases[] = {
	{ "欢迎",         PG_WELCOME },     { "welcome",     PG_WELCOME },
	{ "按钮",         PG_BUTTON },      { "button",      PG_BUTTON },
	{ "按钮组",       PG_BGROUP },      { "buttongroup", PG_BGROUP },
	{ "图标",         PG_ICON },        { "icon",        PG_ICON },
	{ "输入框",       PG_INPUT },       { "input",       PG_INPUT },
	{ "多行文本",     PG_TEXTAREA },    { "textarea",    PG_TEXTAREA },
	{ "代码编辑器",   PG_CODEEDIT },    { "codeedit",    PG_CODEEDIT },
	{ "复选框",       PG_CHECKBOX },    { "checkbox",    PG_CHECKBOX },
	{ "单选",         PG_RADIO },       { "radio",       PG_RADIO },
	{ "开关",         PG_SWITCH },      { "switch",      PG_SWITCH },
	{ "滑块",         PG_SLIDER },      { "slider",      PG_SLIDER },
	{ "下拉",         PG_SELECT },      { "select",      PG_SELECT },
	{ "日期",         PG_DATEPICKER },  { "datepicker",  PG_DATEPICKER },
	{ "标签页",       PG_TABS },        { "tabs",        PG_TABS },
	{ "导航",         PG_NAV },         { "nav",         PG_NAV },
	{ "分页",         PG_PAGINATION },  { "pagination",  PG_PAGINATION },
	{ "取色",         PG_COLORSEL },    { "colorsel",    PG_COLORSEL },
	{ "滚动",         PG_SCROLL },      { "scroll",      PG_SCROLL },
	{ "布局",         PG_LAYOUT },      { "layout",      PG_LAYOUT },
	{ "弹性",         PG_FLEX },        { "flex",        PG_FLEX },
	{ "网格",         PG_GRID },        { "grid",        PG_GRID },
	{ "对话框",       PG_DIALOG },      { "dialog",      PG_DIALOG },
	{ "菜单",         PG_MENU },        { "menu",        PG_MENU },
	{ "轻提示",       PG_TOAST },       { "toast",       PG_TOAST },
	{ "加载",         PG_LOADING },     { "loading",     PG_LOADING },
	{ "气泡",         PG_TOOLTIP },     { "tooltip",     PG_TOOLTIP },
	{ "进度条",       PG_PROGRESS },    { "progress",    PG_PROGRESS },
	{ "环形进度",     PG_RINGPROGRESS },{ "ringprogress", PG_RINGPROGRESS },
	{ "图片",         PG_IMAGE },       { "image",       PG_IMAGE },
	{ "二维码",       PG_QRCODE },      { "qrcode",      PG_QRCODE },
	{ "文档渲染",     PG_MARKDOWN },    { "markdown",    PG_MARKDOWN },
	{ "主题",         PG_THEME },       { "theme",       PG_THEME },
	{ "网络",         PG_NET },         { "http",        PG_NET },
	{ "长连接",       PG_WS },          { "websocket",   PG_WS },
	{ "服务端",       PG_WSSRV },       { "wssrv",       PG_WSSRV },
	{ "数据报",       PG_UDP },         { "udp",         PG_UDP },
	{ "内嵌网页",     PG_WEBVIEW },     { "webview",     PG_WEBVIEW },
	{ "矢量图",       PG_SVGEDIT },     { "svg",         PG_SVGEDIT },
	{ "费用卡片",     PG_FEECARD },     { "feecard",     PG_FEECARD },
	{ "应用框架",     PG_APP },         { "app",         PG_APP },
};

#define ALIAS_N ((int)(sizeof(kPageAliases) / sizeof(kPageAliases[0])))

/* ── 匹配原语 (ASCII 不区分大小写; UTF-8 字节序对中文同样成立) ───────── */

static int fold(int c)
{
	return (c >= 'A' && c <= 'Z') ? c + 32 : c;
}

static int eq_ci(const char *a, const char *b)
{
	while (*a && *b) {
		if (fold((unsigned char)*a) != fold((unsigned char)*b)) return 0;
		a++; b++;
	}
	return *a == 0 && *b == 0;
}

static int prefix_ci(const char *s, const char *p)
{
	int i = 0;
	while (p[i]) {
		if (fold((unsigned char)s[i]) != fold((unsigned char)p[i])) return -1;
		i++;
	}
	return 0;
}

static int find_ci(const char *hay, const char *needle)
{
	int i, j, nl = 0;
	while (needle[nl]) nl++;
	if (nl == 0) return -1;
	for (i = 0; hay[i]; i++) {
		if (fold((unsigned char)hay[i]) != fold((unsigned char)needle[0]))
			continue;
		for (j = 1; j < nl; j++)
			if (fold((unsigned char)hay[i + j]) != fold((unsigned char)needle[j]))
				break;
		if (j == nl) return i;
	}
	return -1;
}

/* ── 打分 ─────────────────────────────────────────────────────────────── */

/* 符号: 名字全等 > 名字前缀 > 名字包含 > 声明原文包含 > 头文件包含 */
static int sym_score(const char *q, const GalleryApiSym *s)
{
	int at;
	if (eq_ci(s->name, q)) return 1000;
	at = prefix_ci(s->name, q);
	if (at == 0) return 800;
	if (at > 0) return 600 - at;
	if (find_ci(s->name, q) >= 0) return 400;
	if (find_ci(s->sig, q) >= 0) return 200;
	if (find_ci(s->header, q) >= 0) return 120;
	return 0;
}

/* 别名: 全等 > 查询是别名前缀 > 别名包含查询 > 别名是查询前缀 */
static int alias_score(const char *q, const PageAlias *al)
{
	if (eq_ci(al->key, q)) return 900;
	if (prefix_ci(al->key, q) == 0) return 800;
	if (find_ci(al->key, q) >= 0) return 600;
	if (prefix_ci(q, al->key) == 0) return 500;
	return 0;
}

/* ── 查询 ─────────────────────────────────────────────────────────────── */

/* 单次扫描的候选上限: 846 条符号里通常只有几十条命中, 这个值只用于栈缓冲 */
#define CAND_MAX 192

static int cand_less(const GalleryApiHit *a, const GalleryApiHit *b)
{
	if (a->score != b->score) return a->score > b->score;
	/* 同分: 符号命中排在页面别名前面, 再按页码与行号稳定 */
	if ((a->sym == NULL) != (b->sym == NULL)) return a->sym != NULL;
	if (!a->sym || !b->sym) return a->page < b->page;
	if (a->sym->page != b->sym->page) return a->sym->page < b->sym->page;
	return a->sym->line < b->sym->line;
}

/* 插入排序: 候选量小, 不值得引入 qsort 的比较函数间接层 */
static void cand_sort(GalleryApiHit *c, int n)
{
	int i, j;
	for (i = 1; i < n; i++) {
		GalleryApiHit v = c[i];
		for (j = i - 1; j >= 0 && cand_less(&v, &c[j]); j--)
			c[j + 1] = c[j];
		c[j + 1] = v;
	}
}

static void trim(char *s)
{
	int start = 0, end;
	while (s[start] == ' ' || s[start] == '\t') start++;
	end = (int)lstrlenA(s);
	while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' ||
	    s[end - 1] == '\r' || s[end - 1] == '\n')) end--;
	if (start > 0) memmove(s, s + start, (size_t)(end - start + 1));
	else s[end] = 0;
}

int GalleryApi_Search(const char *q, GalleryApiHit *out, int cap)
{
	char buf[128];
	GalleryApiHit cand[CAND_MAX];
	int pageSeen[PG_COUNT];
	int n = 0, i, kept;
	const GalleryApiSym *syms = kGalleryApiSyms;
	int symN = kGalleryApiSymCount;

	if (!q || !out || cap <= 0) return 0;
	lstrcpynA(buf, q, (int)sizeof(buf));
	trim(buf);
	if (!buf[0]) return 0;

	ZeroMemory(pageSeen, sizeof(pageSeen));
	for (i = 0; i < symN && n < CAND_MAX; i++) {
		int sc = sym_score(buf, &syms[i]);
		if (sc <= 0) continue;
		cand[n].sym = &syms[i];
		cand[n].page = syms[i].page;
		cand[n].score = sc;
		n++;
	}

	/* 已有符号命中的页面不再重复出页面别名行 */
	for (i = 0; i < n; i++) {
		int p = cand[i].page;
		if (p >= 0 && p < PG_COUNT) pageSeen[p] = 1;
	}
	for (i = 0; i < ALIAS_N && n < CAND_MAX; i++) {
		int sc = alias_score(buf, &kPageAliases[i]);
		if (sc <= 0) continue;
		if (kPageAliases[i].page >= 0 && kPageAliases[i].page < PG_COUNT &&
			pageSeen[kPageAliases[i].page]) continue;
		cand[n].sym = NULL;
		cand[n].page = kPageAliases[i].page;
		cand[n].score = sc;
		n++;
	}

	cand_sort(cand, n);
	kept = n < cap ? n : cap;
	for (i = 0; i < kept; i++) out[i] = cand[i];
	return kept;
}