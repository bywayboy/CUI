/*
 * ui_icon.h - 图标后端 (字体 glyph / SVG)
 *
 * GLYPH: 使用 Segoe MDL2 Assets 等图标字体的 PUA 码点, 用文字色直接 tint,
 *        支持主题/禁用/DPI; 绘制就是一次 Gfx_Text.
 * SVG:   借用调用方的 GfxSvg (D2D 矢量), 按 rc 等比 contain 绘制;
 *        文档生命周期由调用方管理.
 */
#ifndef CUI_UI_ICON_H
#define CUI_UI_ICON_H

#include "ui/ui_context.h"

typedef enum {
	UI_ICON_GLYPH = 0,
	UI_ICON_SVG
} UiIconKind;

typedef struct UiIcon {
	int kind;            /* UiIconKind */
	GfxFont *font;       /* GLYPH: 字体 */
	uint32_t codepoint;  /* GLYPH: Unicode 码点 (MDL2 通常在 E000..F8FF) */
	const void *data;    /* 预留: 矢量路径 */
	float viewW, viewH;  /* 预留: viewBox */
	GfxSvg *svg;         /* SVG: 借用, 不拥有 (置于末尾保持旧初始化兼容) */
} UiIcon;

static __inline UiIcon UiIcon_Glyph(GfxFont *font, uint32_t codepoint)
{
	UiIcon i;
	i.kind = UI_ICON_GLYPH;
	i.font = font;
	i.codepoint = codepoint;
	i.svg = 0;
	i.data = 0;
	i.viewW = i.viewH = 0.0f;
	return i;
}

static __inline UiIcon UiIcon_Svg(GfxSvg *svg)
{
	UiIcon i;
	i.kind = UI_ICON_SVG;
	i.font = 0;
	i.codepoint = 0;
	i.svg = svg;
	i.data = 0;
	i.viewW = i.viewH = 0.0f;
	return i;
}

int UiIcon_Ready(const UiIcon *icon);

/* tint=0 用 theme.text; enabled=0 用 btnDisabledText. */
void UiIcon_Draw(UiContext *ui, const UiIcon *icon, UiRect rc,
	UiColor tint, int enabled);

#endif /* CUI_UI_ICON_H */
