/*
 * ui_res_ui.h - 资源包与 UI 组件的适配
 */
#ifndef CUI_UI_RES_UI_H
#define CUI_UI_RES_UI_H

#include "gfx/gfx.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 从资源包创建 SVG (uri 可带或不带 res://); 失败返回 NULL。
 * 返回的 GfxSvg 归调用方, 用 Gfx_SvgDestroy 释放。 */
GfxSvg *UiRes_Svg(Gfx *gfx, const char *uri);

#ifdef __cplusplus
}
#endif

#endif /* CUI_UI_RES_UI_H */
