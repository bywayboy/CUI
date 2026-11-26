/*
 * ui_design_heavy.c - UiDesign 可选重型组件 (Markdown/WebView2) 接线
 *
 * 只有链接本 obj (+ OPT_OBJS/WEBVIEW_OBJS) 并调用 UiDesign_AttachHeavy()
 * 的工程才付出这两类组件的体积; 其余工程的 Markdown/WebView 节点占位绘制.
 */
#include "ui/design/ui_design_internal.h"

static void *heavy_md_create(Gfx *g, UiId id)
{
	return UiMarkdown_Create(g, id, NULL);
}

static void heavy_md_destroy(void *md)
{
	UiMarkdown_Destroy((UiMarkdown *)md);
}

static void heavy_md_set_text(void *md, const char *utf8)
{
	UiMarkdown_SetText((UiMarkdown *)md, utf8);
}

static void heavy_md_set_base(void *md, const wchar_t *dir)
{
	UiMarkdown_SetBasePath((UiMarkdown *)md, dir);
}

static int heavy_md_draw(void *md, UiContext *ui, UiRect rc)
{
	return Ui_Markdown((UiMarkdown *)md, ui, rc);
}

static int heavy_md_busy(const void *md)
{
	return UiMarkdown_Busy((const UiMarkdown *)md);
}

static void *heavy_web_create(Gfx *g, UiId id)
{
	UiWebViewConfig cfg;
	UiWebViewConfig_Default(&cfg);
	return UiWebView_Create(g, id, &cfg, NULL);
}

static void heavy_web_destroy(void *web)
{
	UiWebView_Destroy((UiWebView *)web);
}

static void heavy_web_navigate(void *web, const wchar_t *url)
{
	UiWebView_Navigate((UiWebView *)web, url);
}

static int heavy_web_draw(void *web, UiContext *ui, UiRect rc)
{
	return Ui_WebView((UiWebView *)web, ui, rc);
}

static int heavy_web_input(void *web, UiContext *ui, UINT msg,
	WPARAM wp, LPARAM lp)
{
	return UiWebView_Input((UiWebView *)web, ui, msg, wp, lp);
}

static const DnHeavyApi kHeavyApi = {
	heavy_md_create, heavy_md_destroy, heavy_md_set_text, heavy_md_set_base,
	heavy_md_draw, heavy_md_busy,
	heavy_web_create, heavy_web_destroy, heavy_web_navigate,
	heavy_web_draw, heavy_web_input
};

void UiDesign_AttachHeavy(void)
{
	dn_set_heavy_api(&kHeavyApi);
}