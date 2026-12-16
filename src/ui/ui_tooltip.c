#include "ui/ui_tooltip.h"
#include "ui/ui_anim.h"
#include "ui/ui_popup.h"
#include "gfx/gfx_fx.h"

#define TOOLTIP_SLIDE_IN_DIP  8.0f
#define TOOLTIP_SLIDE_OUT_DIP 6.0f

static int tooltip_px_ceil(float v)
{
	int i;
	if (v <= 0.0f) return 0;
	i = (int)v;
	return (float)i < v ? i + 1 : i;
}

static int tooltip_same_anchor(UiRect a, UiRect b)
{
	return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

/* 收起的合成层离场: 淡出 + 缩回锚点方向 6 DIP, 到期由动画时钟回收. */
static void tooltip_close_layer(UiTooltip *tt, UiContext *ui)
{
	GfxLayer *l = tt ? tt->layer : NULL;
	float dx, dy;
	if (!l) return;
	tt->layer = NULL;
	tt->layerFresh = 0;
	if (!ui || !ui->gfx || ui->animReduced || !Gfx_LayerAlive(l)) {
		Gfx_LayerDestroy(l);
		return;
	}
	UiPopup_SlideDir(tt->layerSide, TOOLTIP_SLIDE_OUT_DIP, &dx, &dy);
	Gfx_LayerCloseAnimate(l, tt->layerRc.x + dx, tt->layerRc.y + dy,
		Ui_AnimTweenMs(UI_AN_TWEEN_PANEL_OUT), GFX_EASE_IN);
}

void UiTooltip_Init(UiTooltip *tt, UiId id)
{
	if (!tt) return;
	ZeroMemory(tt, sizeof(*tt));
	tt->id = id;
	tt->delayMs = 400;
	tt->side = UI_POPUP_BELOW;
	tt->align = UI_POPUP_ALIGN_CENTER;
}

void UiTooltip_SetDelay(UiTooltip *tt, int delayMs)
{
	if (!tt) return;
	tt->delayMs = delayMs < 0 ? 0 : delayMs;
}

void UiTooltip_Update(UiTooltip *tt, UiContext *ui, UiId target,
	UiRect anchor, const char *text, double nowMs)
{
	int changed;
	if (!tt || !ui) return;
	if (ui->modal || !target || !text || !text[0] || ui->hover != target) {
		tooltip_close_layer(tt, ui);
		tt->open = 0;
		tt->target = UI_ID_NONE;
		tt->hoverStartMs = 0.0;
		return;
	}
	changed = tt->target != target || !tooltip_same_anchor(tt->anchor, anchor) ||
		lstrcmpA(tt->text, text) != 0;
	if (changed) {
		tooltip_close_layer(tt, ui);
		tt->target = target;
		tt->anchor = anchor;
		lstrcpynA(tt->text, text, (int)sizeof(tt->text));
		tt->hoverStartMs = nowMs;
		tt->open = 0;
	}
	if (!tt->open && nowMs - tt->hoverStartMs >= (double)tt->delayMs)
		tt->open = 1;
	if (!tt->open) {
		/* 等延迟到期: 登记锚点脏区让动画循环保持出帧。窗口静止后不会
		 * 再有 WM_PAINT, 否则提示要等下一次输入 (例如按下鼠标) 才弹出。 */
		Ui_AnimDirtyRect(ui, anchor);
	}
}

int UiTooltip_Pending(const UiTooltip *tt)
{
	return tt && tt->target && !tt->open;
}

void UiTooltip_Draw(UiTooltip *tt, UiContext *ui)
{
	UiTheme *t;
	Gfx *g;
	GfxLayer *l;
	float tw, w, h, scale;
	UiRect rc, textRc;
	int side, cap = 0, moved;

	if (!tt || !tt->open || !ui || !ui->theme || !ui->gfx) return;
	t = ui->theme;
	g = ui->gfx;
	tw = Gfx_TextWidth(g, t->fSmall, tt->text);
	w = tw + 20.0f;
	if (w < 60.0f) w = 60.0f;
	if (w > 340.0f) w = 340.0f;
	h = 28.0f;
	rc = UiPopup_Place(ui, tt->anchor, w, h, tt->side, tt->align, 6.0f);
	textRc = Ui_Rect(rc.x + 10.0f, rc.y, rc.w - 20.0f, rc.h);
	side = UiPopup_SideOf(tt->anchor, rc);

	l = tt->layer;
	if (l && !Gfx_LayerAlive(l)) {
		Gfx_LayerDestroy(l);
		tt->layer = NULL;
		l = NULL;
		tt->layerFresh = 0;
	}
	if (Gfx_FxEnabled(g)) {
		int pxw, pxh;
		scale = ui->scale > 0.0f ? ui->scale : 1.0f;
		pxw = tooltip_px_ceil(rc.w * scale);
		pxh = tooltip_px_ceil(rc.h * scale);
		moved = !tooltip_same_anchor(tt->layerRc, rc);
		if (!l && pxw > 0 && pxh > 0) {
			l = Gfx_CreateLayer(g, pxw, pxh);
			if (l) {
				float dx, dy;
				tt->layer = l;
				tt->layerPxW = pxw;
				tt->layerPxH = pxh;
				tt->layerRc = rc;
				tt->layerSide = side;
				tt->layerFresh = 1;
				if (ui->animReduced) {
					Gfx_LayerSetPos(l, rc.x, rc.y);
					Gfx_LayerSetOpacity(l, 1.0f, 0, GFX_EASE_LINEAR);
				} else {
					UiPopup_SlideDir(side, TOOLTIP_SLIDE_IN_DIP,
						&dx, &dy);
					Gfx_LayerSetPos(l, rc.x + dx, rc.y + dy);
				}
			}
		} else if (l) {
			if (tt->layerPxW != pxw || tt->layerPxH != pxh) {
				if (Gfx_LayerResize(l, pxw, pxh)) {
					tt->layerPxW = pxw;
					tt->layerPxH = pxh;
				} else {
					Gfx_LayerDestroy(l);
					tt->layer = NULL;
					tt->layerFresh = 0;
					l = NULL;
				}
			}
			if (l && moved) {
				tt->layerRc = rc;
				tt->layerSide = side;
				Gfx_LayerSetPos(l, rc.x, rc.y);
			}
		}
		if (l) {
			cap = Gfx_LayerBeginInlineAt(g, l, rc.x, rc.y);
			if (!cap) {
				Gfx_LayerDestroy(l);
				tt->layer = NULL;
				tt->layerFresh = 0;
			}
		}
	}

	Ui_PushLayer(ui, UI_Z_OVERLAY);
	Gfx_FillRoundRect(g, rc, 6.0f, t->toastBg);
	Gfx_StrokeRoundRect(g, rc, 6.0f, t->toastBorder, 1.0f);
	Gfx_Text(g, t->fSmall, tt->text, textRc, t->toastText,
		GFX_TEXT_CENTER | GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
	if (cap) {
		if (!Gfx_LayerEndInline(g) || !Gfx_LayerAlive(l)) {
			if (tt->layer == l) {
				Gfx_LayerDestroy(l);
				tt->layer = NULL;
				tt->layerFresh = 0;
			}
		} else if (tt->layerFresh) {
			tt->layerFresh = 0;
			if (ui->animReduced) {
				Gfx_LayerSetPos(l, rc.x, rc.y);
				Gfx_LayerSetOpacity(l, 1.0f, 0, GFX_EASE_LINEAR);
			} else {
				int ms = Ui_AnimTweenMs(UI_AN_TWEEN_PANEL);
				Gfx_LayerSetOpacity(l, 1.0f, ms, GFX_EASE_OUT);
				Gfx_LayerSetOffsetX(l, rc.x, ms, GFX_EASE_OUT);
				Gfx_LayerSetOffsetY(l, rc.y, ms, GFX_EASE_OUT);
			}
		}
	}
	Ui_PopLayer(ui);
}
