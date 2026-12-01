#include "ui/ui_icon.h"

static int icon_utf8(uint32_t cp, char out[5])
{
	if (cp <= 0x7Fu) {
		out[0] = (char)cp;
		out[1] = 0;
		return 1;
	}
	if (cp <= 0x7FFu) {
		out[0] = (char)(0xC0u | (cp >> 6));
		out[1] = (char)(0x80u | (cp & 0x3Fu));
		out[2] = 0;
		return 2;
	}
	if (cp <= 0xFFFFu) {
		out[0] = (char)(0xE0u | (cp >> 12));
		out[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
		out[2] = (char)(0x80u | (cp & 0x3Fu));
		out[3] = 0;
		return 3;
	}
	if (cp <= 0x10FFFFu) {
		out[0] = (char)(0xF0u | (cp >> 18));
		out[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
		out[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
		out[3] = (char)(0x80u | (cp & 0x3Fu));
		out[4] = 0;
		return 4;
	}
	out[0] = 0;
	return 0;
}

int UiIcon_Ready(const UiIcon *icon)
{
	if (!icon) return 0;
	if (icon->kind == UI_ICON_GLYPH) return icon->font != NULL;
	if (icon->kind == UI_ICON_SVG) return Gfx_SvgReady(icon->svg);
	return 0;
}

void UiIcon_Draw(UiContext *ui, const UiIcon *icon, UiRect rc,
	UiColor tint, int enabled)
{
	char utf8[5];
	UiTheme *t;
	if (!ui || !ui->gfx || !icon) return;
	if (rc.w <= 0.0f || rc.h <= 0.0f) return;
	t = ui->theme;
	if (icon->kind == UI_ICON_SVG) {
		GfxRect dst = rc;
		float sw = 0.0f, sh = 0.0f;
		if (!icon->svg || !Gfx_SvgReady(icon->svg)) return;
		Gfx_SvgSize(icon->svg, &sw, &sh);
		if (sw > 0.0f && sh > 0.0f) {
			float s = rc.w / sw;
			float sy = rc.h / sh;
			if (sy < s) s = sy;
			dst.w = sw * s;
			dst.h = sh * s;
			dst.x = rc.x + (rc.w - dst.w) * 0.5f;
			dst.y = rc.y + (rc.h - dst.h) * 0.5f;
		}
		if (!enabled && t) tint = t->btnDisabledText;
		else if (!tint && t) tint = t->text;
		if (tint) Gfx_SvgSetTint(ui->gfx, icon->svg, tint);
		Gfx_SvgDraw(ui->gfx, icon->svg, dst);
		return;
	}
	if (icon->kind != UI_ICON_GLYPH || !icon->font) return;
	if (!icon_utf8(icon->codepoint, utf8)) return;
	if (!enabled && t) tint = t->btnDisabledText;
	else if (!tint && t) tint = t->text;
	Gfx_Text(ui->gfx, icon->font, utf8, rc, tint,
		GFX_TEXT_CENTER | GFX_TEXT_VCENTER);
}
