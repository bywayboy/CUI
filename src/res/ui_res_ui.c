/*
 * ui_res_ui.c - 资源包与 Gfx/UI 适配
 *
 * res:// 与 UiImage 的桥接在 ui_res.c (注册 UiImage_SetResHandler),
 * 这里只提供需要 GfxSvg 的便捷入口。
 */
#include <string.h>
#include "res/ui_res_ui.h"
#include "res/ui_res.h"

void free(void *p);

GfxSvg *UiRes_Svg(Gfx *gfx, const char *uri)
{
	void *bytes;
	int len = 0;
	GfxSvg *svg;

	if (!gfx || !uri) return NULL;
	bytes = UiRes_Load(uri, &len);
	if (!bytes) return NULL;
	svg = (len > 0) ? Gfx_SvgCreate(gfx, bytes, len, 0) : NULL;
	free(bytes);
	return svg;
}
