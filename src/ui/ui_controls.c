#include "ui/ui_controls.h"
#include "gfx/gfx_fx.h"
#include "log.h"

void *malloc(size_t sz);
void free(void *p);

static UINT ctrl_bit(int i)
{
	return (i >= 0 && i < 32) ? (1u << i) : 0u;
}

static UiId ctrl_child(UiId id, const char *scope, int i)
{
	return Ui_IdIndex(scope, (int)(uint32_t)(id >> 32),
		(int)(uint32_t)id, i);
}

static float ctrl_clamp01(float v)
{
	return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

/* hover/focus 底: 以 2 DIP 内缩的行底为基础, 并上字形(圆点/方框/开关轨道)
 * 外扩 1 DIP 的描边范围, 再夹回控件矩形. 字形描边中心在 rc.x 上, 只铺内缩
 * 矩形会让左缘描边露在底色外. 圆角 4 与方框描边圆角一致, 并集后不削角. */
static UiRect ctrl_bg_rect(UiRect rc, UiRect glyph)
{
	UiRect bg = Ui_RectInset(rc, 2.0f);
	float x0 = glyph.x - 1.0f, y0 = glyph.y - 1.0f;
	float x1 = glyph.x + glyph.w + 1.0f, y1 = glyph.y + glyph.h + 1.0f;
	if (x0 < rc.x) x0 = rc.x;
	if (y0 < rc.y) y0 = rc.y;
	if (x1 > rc.x + rc.w) x1 = rc.x + rc.w;
	if (y1 > rc.y + rc.h) y1 = rc.y + rc.h;
	if (x0 < bg.x) { bg.w += bg.x - x0; bg.x = x0; }
	if (y0 < bg.y) { bg.h += bg.y - y0; bg.y = y0; }
	if (x1 > bg.x + bg.w) bg.w = x1 - bg.x;
	if (y1 > bg.y + bg.h) bg.h = y1 - bg.y;
	return bg;
}

static void ctrl_fill_bg(UiContext *ui, UiRect bg, int alpha, float radius)
{
	if (alpha <= 0) return;
	Gfx_FillRoundRect(ui->gfx, bg, radius,
		Ui_ColorAlpha(ui->theme->primary.base, alpha));
}

/* 状态 0..1: 合成器路径直接取最终值 (过渡由 SnapshotFx 负责);
 * ULW/无合成器时用平滑通道。 */
static float ctrl_state_t(UiContext *ui, UiId id, int ch, int on)
{
	if (Ui_FxActive(ui)) return on ? 1.0f : 0.0f;
	Ui_AnimSmooth(ui, id, ch, on ? 1.0f : 0.0f);
	return Ui_AnimGet(ui, id, ch, on ? 1.0f : 0.0f);
}

/* ── 字形部件 (合成器路径) ───────────────────────────────────────────
 * 选中圆点是常驻 PartFx visual: 内容画一次, 之后只改 transform,
 * 缩放补间由合成器执行; 主表面不再画它 (否则快照会带上旧字形).
 * 部件按 (UiId, kind) 登记在 UiContext 私有表里, 页面离开 30 秒后回收;
 * 设备重建时旧部件已随 gfx 释放, 只丢指针. */

#define CTRL_KIND_DOT   1

#define CTRL_TOGGLE_MS     200   /* 选项底色/边框颜色交叉淡化 */
#define CTRL_POP_IN_MS     240   /* 圆点冒出 + 回弹 */
#define CTRL_POP_OUT_MS    180   /* 圆点缩回 */

#define CTRL_PART_IDLE_MS  30000

typedef struct CtrlPart {
	struct CtrlPart *next;
	UiId id;
	int kind;
	void *part;
	unsigned gen;      /* 创建时的 Gfx_DeviceGeneration */
	UiColor ink;
	int shown;         /* -1 = 未初始化; 否则为当前呈现状态 */
	DWORD seenAt;
} CtrlPart;

/* 圆点: 冒出轻微过冲再回落 (Q 弹); 缩回直接收敛. */
static const GfxScaleKey ctrl_pop_in[] = {
	{ 0.00f, 0.00f, 0.00f },
	{ 0.55f, 1.14f, 1.14f },
	{ 0.80f, 0.97f, 0.97f },
	{ 1.00f, 1.00f, 1.00f }
};
static const GfxScaleKey ctrl_pop_out[] = {
	{ 0.00f, 1.00f, 1.00f },
	{ 1.00f, 0.00f, 0.00f }
};

static void ctrl_glyph_draw(Gfx *g, void *user)
{
	CtrlPart *cp = (CtrlPart *)user;
	Gfx_FillEllipse(g, 5.0f, 5.0f, 4.0f, 4.0f, cp->ink);
}

static unsigned ctrl_part_ops;

static void ctrl_part_sweep(UiContext *ui)
{
	CtrlPart **pp = (CtrlPart **)&ui->ctrlParts;
	DWORD now = GetTickCount();
	while (*pp) {
		CtrlPart *cp = *pp;
		if ((int)(now - cp->seenAt) > CTRL_PART_IDLE_MS) {
			if (cp->part && ui->gfx &&
				cp->gen == Gfx_DeviceGeneration(ui->gfx))
				Gfx_PartDestroy((GfxPart *)cp->part);
			*pp = cp->next;
			free(cp);
			continue;
		}
		pp = &cp->next;
	}
}

void Ui_CtrlPartsFree(UiContext *ctx)
{
	CtrlPart *cp, *n;
	if (!ctx) return;
	cp = (CtrlPart *)ctx->ctrlParts;
	ctx->ctrlParts = NULL;
	while (cp) {
		n = cp->next;
		if (cp->part && ctx->gfx &&
			cp->gen == Gfx_DeviceGeneration(ctx->gfx))
			Gfx_PartDestroy((GfxPart *)cp->part);
		free(cp);
		cp = n;
	}
}

static CtrlPart *ctrl_part_get(UiContext *ui, UiId id, int kind,
	float w, float h)
{
	CtrlPart *cp;
	unsigned gen;
	if (!ui || !ui->gfx || !id) return NULL;
	gen = Gfx_DeviceGeneration(ui->gfx);
	if (++ctrl_part_ops >= 256) {
		ctrl_part_ops = 0;
		ctrl_part_sweep(ui);
	}
	for (cp = (CtrlPart *)ui->ctrlParts; cp; cp = cp->next)
		if (cp->id == id && cp->kind == kind) break;
	if (!cp) {
		cp = (CtrlPart *)malloc(sizeof(*cp));
		if (!cp) return NULL;
		ZeroMemory(cp, sizeof(*cp));
		cp->id = id;
		cp->kind = kind;
		cp->shown = -1;
		cp->next = (CtrlPart *)ui->ctrlParts;
		ui->ctrlParts = cp;
	}
	if (cp->part && cp->gen != gen) {
		/* 旧设备的部件已随 gfx 一起释放, 不能碰 */
		cp->part = NULL;
		cp->shown = -1;
	}
	if (!cp->part) {
		cp->part = Gfx_PartCreate(ui->gfx, w, h, ctrl_glyph_draw, cp);
		if (!cp->part) return NULL;
		cp->gen = gen;
		cp->shown = -1;
		cp->ink = 0;
	}
	cp->seenAt = GetTickCount();
	return cp;
}

static void ctrl_part_ink(CtrlPart *cp, UiColor ink)
{
	if (!cp || !cp->part || cp->ink == ink) return;
	cp->ink = ink;
	Gfx_PartUpdate((GfxPart *)cp->part);
}

/* 补间采样 (CPU 回退): 与 gfx 侧 PartScaleAxisNow 同一 smoothstep. */
static void ctrl_keys_sample(const GfxScaleKey *k, int n, float p,
	float *sx, float *sy)
{
	int i;
	if (p <= 0.0f) { *sx = k[0].sx; *sy = k[0].sy; return; }
	if (p >= 1.0f) { *sx = k[n - 1].sx; *sy = k[n - 1].sy; return; }
	for (i = 1; i < n; i++) {
		if (p <= k[i].t) {
			float t0 = k[i - 1].t, t1 = k[i].t;
			float u = t1 > t0 ? (p - t0) / (t1 - t0) : 1.0f;
			float w = u * u * (3.0f - 2.0f * u);
			*sx = k[i - 1].sx + (k[i].sx - k[i - 1].sx) * w;
			*sy = k[i - 1].sy + (k[i].sy - k[i - 1].sy) * w;
			return;
		}
	}
}

/* 幂等的 0..1 补间: 每帧声明"应处的状态", 目标不变不重启.
 * 合成器路径直接返回终点 (过渡由快照/部件负责). */
static float ctrl_tween01(UiContext *ui, UiId id, int ch, int on, int ms,
	int ease)
{
	float target = on ? 1.0f : 0.0f;
	if (Ui_FxActive(ui)) return target;
	Ui_AnimTweenTo(ui, id, ch, target, ms, ease);
	return Ui_AnimGet(ui, id, ch, target);
}

static void ctrl_dot_place(UiContext *ui, CtrlPart *cp, UiRect box, int on)
{
	GfxPart *p = (GfxPart *)cp->part;
	float cx = box.x + box.w * 0.5f, cy = box.y + box.h * 0.5f;
	if (!p) return;
	if (cp->shown < 0 || ui->animReduced) {
		cp->shown = on;
		Gfx_PartSetScale(p, on ? 1.0f : 0.0f, on ? 1.0f : 0.0f);
	} else if (cp->shown != on) {
		GfxScaleKey keys[GFX_PART_SCALE_KEYS];
		const GfxScaleKey *src = on ? ctrl_pop_in : ctrl_pop_out;
		int n = on ? 4 : 2, i;
		float sx, sy;
		for (i = 0; i < n; i++) keys[i] = src[i];
		Gfx_PartScale(p, &sx, &sy);
		keys[0].sx = sx;
		keys[0].sy = sy;
		Gfx_PartAnimateScaleKeys(p, keys, n,
			on ? CTRL_POP_IN_MS : CTRL_POP_OUT_MS);
		cp->shown = on;
	}
	Ui_PartPlace(ui, p, cx - 5.0f, cy - 5.0f, 10.0f, 10.0f);
}

static void draw_check_box(UiContext *ui, UiRect rc, int enabled,
	float hover, int focused, float checkT, float minusT)
{
	UiTheme *t = ui->theme;
	Gfx *g = ui->gfx;
	UiColor base, border, fill, ink;
	float fillT;
	int checkA, minusA, fillA;

	if (checkT < 0.0f) checkT = 0.0f;
	if (checkT > 1.0f) checkT = 1.0f;
	if (minusT < 0.0f) minusT = 0.0f;
	if (minusT > 1.0f) minusT = 1.0f;
	fillT = checkT > minusT ? checkT : minusT;
	checkA = (int)(checkT * 255.0f + 0.5f);
	minusA = (int)(minusT * 255.0f + 0.5f);
	fillA = (int)(fillT * 255.0f + 0.5f);

	base = enabled ? t->neutral.base : t->neutral.soft;
	Gfx_FillRoundRect(g, rc, 4.0f, base);

	if (enabled && fillA > 0) {
		/* 选中底: 在未选中底色上淡入; 取消选中时用残留 alpha 淡出. */
		fill = Ui_ColorMix(t->primary.base, t->primary.hover, hover * 0.25f);
		fill = Ui_ColorAlpha(fill, fillA);
		Gfx_FillRoundRect(g, rc, 4.0f, fill);
	}

	if (!enabled) {
		border = t->neutral.border;
	} else if (focused) {
		border = t->primary.base;
	} else if (fillT > 0.001f) {
		border = Ui_ColorMix(t->neutral.border, t->primary.base, fillT);
	} else {
		border = hover > 0.004f
			? Ui_ColorMix(t->neutral.border, t->primary.base, hover * 0.6f)
			: t->neutral.border;
	}
	Gfx_StrokeRoundRect(g, rc, 4.0f, border, 1.0f);

	/* 对勾/横线分别淡入淡出: indeterminate -> checked 时横线退、对勾进. */
	if (minusA > 0) {
		ink = enabled ? Ui_ColorAlpha(0xFFFFFFFFu, minusA)
			: t->btnDisabledText;
		Gfx_FillRoundRect(g, Ui_Rect(rc.x + 4.5f, rc.y + 8.0f,
			rc.w - 9.0f, 2.0f), 1.0f, ink);
	}
	if (checkA > 0) {
		float x = rc.x, y = rc.y;
		ink = enabled ? Ui_ColorAlpha(0xFFFFFFFFu, checkA)
			: t->btnDisabledText;
		Gfx_Line(g, x + 4.5f, y + 9.0f, x + 7.5f, y + 12.5f, ink, 2.0f);
		Gfx_Line(g, x + 7.5f, y + 12.5f, x + 13.5f, y + 5.5f, ink, 2.0f);
	}
}

static void draw_radio_dot(UiContext *ui, UiRect rc, int selected,
	int enabled, float hover, int focused, float on, float dotScale,
	int drawDot)
{
	UiTheme *t = ui->theme;
	Gfx *g = ui->gfx;
	float cx = rc.x + rc.w * 0.5f, cy = rc.y + rc.h * 0.5f, r = 8.0f;
	UiColor border, dot;
	int alpha;

	if (on < 0.0f) on = 0.0f;
	if (on > 1.0f) on = 1.0f;
	alpha = (int)(on * 255.0f + 0.5f);

	if (!enabled) border = t->neutral.border;
	else if (focused) border = t->primary.base;
	else if (on > 0.001f)
		border = Ui_ColorMix(t->neutral.border, t->primary.base, on);
	else border = hover > 0.004f
		? Ui_ColorMix(t->neutral.border, t->primary.base, hover * 0.6f)
		: t->neutral.border;
	Gfx_FillEllipse(g, cx, cy, r, r, enabled ? t->neutral.base : t->neutral.soft);
	Gfx_StrokeEllipse(g, cx, cy, r, border, 1.0f);
	if (drawDot && enabled) {
		dot = Ui_ColorAlpha(t->primary.base, alpha);
		if (alpha > 0)
			Gfx_FillEllipse(g, cx, cy, 4.0f * dotScale,
				4.0f * dotScale, dot);
	} else if (drawDot && !enabled && selected) {
		Gfx_FillEllipse(g, cx, cy, 4.0f * dotScale, 4.0f * dotScale,
			t->btnDisabledText);
	}
}

static int ctrl_item_enabled(const unsigned *mask, int i, int enabled)
{
	if (!enabled || i < 0) return 0;
	if (mask && (*mask & ctrl_bit(i))) return 0;
	return 1;
}

/* ── Checkbox ───────────────────────────────────────────────────────── */

void UiCheckbox_Init(UiCheckbox *c, UiId id, int checked)
{
	if (!c) return;
	ZeroMemory(c, sizeof(*c));
	c->id = id;
	c->checked = checked != 0;
}

static void checkbox_toggle(UiCheckbox *c)
{
	if (c->indeterminate) {
		c->indeterminate = 0;
		c->checked = 1;
	} else {
		c->checked = !c->checked;
	}
}

static void checkbox_click_cb(void *user, UiContext *ui, UiId id)
{
	UiCheckbox *c = (UiCheckbox *)user;
	(void)id;
	if (!c || !ui) return;
	checkbox_toggle(c);
	c->changed = 1;
	ui->navId = c->id;
	Ui_FxChange(ui, c->id, Ui_AnimFxMs(UI_AN_USER));
}

int Ui_Checkbox(UiCheckbox *c, UiContext *ui, UiRect rc,
	const char *label, int enabled)
{
	UiTheme *t;
	UiWidgetState st;
	UiRect box;
	UiColor col;
	float checkT, minusT;
	int focus, changed;
	if (!c || !ui || !ui->theme || !ui->gfx) return 0;
	t = ui->theme;
	changed = c->changed;
	c->changed = 0;
	if (rc.w <= 0.0f || rc.h <= 0.0f) return 0;
	box = Ui_Rect(rc.x, rc.y + (rc.h - 18.0f) * 0.5f, 18.0f, 18.0f);
	st = Ui_State(ui, c->id, rc, enabled);
	if (enabled) Ui_SetClickFn(ui, c->id, checkbox_click_cb, c);
	{
		UiRect bg = ctrl_bg_rect(rc, box);
		if (st.hover > 0.004f && enabled)
			ctrl_fill_bg(ui, bg, (int)(st.hover * 16.0f), 4.0f);
		focus = ui->navFocusVisible && ui->navId == c->id;
		if (focus) ctrl_fill_bg(ui, bg, 26, 4.0f);
	}
	/* indeterminate 优先于 checked: 两者同时为真时只画横线; 点击后
	 * indeterminate 清 0, 对勾再从 0 淡入. */
	checkT = ctrl_state_t(ui, c->id, UI_AN_USER,
		c->checked && !c->indeterminate);
	minusT = ctrl_state_t(ui, c->id, UI_AN_USER + 1, c->indeterminate);
	draw_check_box(ui, box, enabled, st.hover, focus, checkT, minusT);
	if (label && label[0]) {
		col = enabled ? (st.hover > 0.004f
			? Ui_ColorMix(t->text2, t->text, st.hover) : t->text2)
			: t->btnDisabledText;
		Gfx_Text(ui->gfx, t->fBody, label,
			Ui_Rect(box.x + 26.0f, rc.y, rc.w - 26.0f, rc.h), col,
			GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
	}
	return changed;
}

int UiCheckbox_Key(UiCheckbox *c, UiContext *ui, UINT vk)
{
	if (!c || !ui || ui->navId != c->id) return 0;
	ui->navFocusVisible = 1;
	if (vk == VK_SPACE || vk == VK_RETURN) {
		checkbox_toggle(c);
		c->changed = 1;
		Ui_FxChange(ui, c->id, Ui_AnimFxMs(UI_AN_USER));
		return 1;
	}
	return 0;
}

/* ── CheckboxGroup ─────────────────────────────────────────────────── */

void UiCheckboxGroup_Init(UiCheckboxGroup *g, UiId id, int count)
{
	if (!g) return;
	ZeroMemory(g, sizeof(*g));
	g->id = id;
	g->count = count > 0 ? count : 0;
	g->focus = g->count > 0 ? 0 : -1;
}

void UiCheckboxGroup_SetMask(UiCheckboxGroup *g, unsigned mask)
{
	if (!g) return;
	if (g->count < 32) mask &= (1u << g->count) - 1u;
	g->mask = mask;
}

void UiCheckboxGroup_SetDisabledMask(UiCheckboxGroup *g, unsigned mask)
{
	if (!g) return;
	if (g->count < 32) mask &= (1u << g->count) - 1u;
	g->disabledMask = mask;
}

static int group_find(const UiCheckboxGroup *g, int from, int dir)
{
	int i;
	for (i = 0; i < g->count; i++) {
		int idx = (from + dir * i) % g->count;
		if (idx < 0) idx += g->count;
		if (ctrl_item_enabled(&g->disabledMask, idx, 1)) return idx;
	}
	return -1;
}

static void chkgroup_click_cb(void *user, UiContext *ui, UiId id)
{
	UiCheckboxGroup *g = (UiCheckboxGroup *)user;
	int i;
	if (!g || !ui) return;
	for (i = 0; i < g->count; i++) {
		UiId rowId = ctrl_child(g->id, "ui.ctrl.chk", i);
		if (rowId != id) continue;
		if (!ctrl_item_enabled(&g->disabledMask, i, 1)) return;
		g->mask ^= ctrl_bit(i);
		g->focus = i;
		ui->navId = g->id;
		g->changed = 1;
		Ui_FxChange(ui, rowId, Ui_AnimFxMs(UI_AN_USER));
		return;
	}
}

int UiCheckboxGroup_Draw(UiCheckboxGroup *g, UiContext *ui, UiRect rc,
	const char *const *labels, float rowH, int enabled)
{
	UiTheme *t;
	int i, hitClip, changed;
	if (!g || !ui || !ui->theme || !ui->gfx || !labels || g->count <= 0) return 0;
	if (rc.w <= 0.0f || rc.h <= 0.0f) return 0;
	t = ui->theme;
	changed = g->changed;
	g->changed = 0;
	if (rowH <= 0.0f) rowH = 28.0f;
	/* 行内复选框描边中心在 rc.x 上, 左半像素/AA 会被 rc 边界裁掉,
	 * 与上方未裁剪的 Ui_Checkbox 比会少 1px. 绘制裁剪左右各放宽 1 DIP;
	 * 命中裁剪仍用 rc, 不影响点击范围. */
	Gfx_PushClip(ui->gfx,
		Ui_Rect(rc.x - 1.0f, rc.y, rc.w + 2.0f, rc.h));
	hitClip = Ui_PushClipRect(ui, rc);
	for (i = 0; i < g->count; i++) {
		UiRect row = Ui_Rect(rc.x, rc.y + (float)i * rowH, rc.w, rowH);
		UiId id = ctrl_child(g->id, "ui.ctrl.chk", i);
		UiWidgetState st;
		int en = ctrl_item_enabled(&g->disabledMask, i, enabled);
		UiRect box = Ui_Rect(row.x, row.y + (row.h - 18.0f) * 0.5f, 18, 18);
		UiColor col;
		float checkT;
		int focus;
		if (row.y >= rc.y + rc.h) break;
		st = Ui_State(ui, id, row, en);
		if (en) Ui_SetClickFn(ui, id, chkgroup_click_cb, g);
		checkT = ctrl_state_t(ui, id, UI_AN_USER,
			(g->mask & ctrl_bit(i)) != 0);
		if (st.hover > 0.004f && en)
			ctrl_fill_bg(ui, ctrl_bg_rect(row, box),
				(int)(st.hover * 16.0f), 4.0f);
		focus = ui->navFocusVisible && ui->navId == g->id && g->focus == i;
		if (focus) ctrl_fill_bg(ui, ctrl_bg_rect(row, box), 26, 4.0f);
		draw_check_box(ui, box, en, st.hover, focus, checkT, 0.0f);
		col = en ? t->text2 : t->btnDisabledText;
		if (en && st.hover > 0.004f) col = Ui_ColorMix(col, t->text, st.hover);
		Gfx_Text(ui->gfx, t->fBody, labels[i],
			Ui_Rect(box.x + 26.0f, row.y, row.w - 26.0f, row.h), col,
			GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
	}
	if (hitClip) Ui_PopClipRect(ui);
	Gfx_PopClip(ui->gfx);
	return changed;
}

int UiCheckboxGroup_Key(UiCheckboxGroup *g, UiContext *ui, UINT vk)
{
	int idx;
	if (!g || !ui || g->count <= 0 || ui->navId != g->id) return 0;
	ui->navFocusVisible = 1;
	if (g->focus < 0 || g->focus >= g->count) g->focus = 0;
	switch (vk) {
	case VK_UP: case VK_LEFT:
		idx = group_find(g, (g->focus + g->count - 1) % g->count, -1);
		if (idx >= 0) g->focus = idx;
		return 1;
	case VK_DOWN: case VK_RIGHT:
		idx = group_find(g, (g->focus + 1) % g->count, 1);
		if (idx >= 0) g->focus = idx;
		return 1;
	case VK_HOME:
		idx = group_find(g, 0, 1);
		if (idx >= 0) g->focus = idx;
		return 1;
	case VK_END:
		idx = group_find(g, g->count - 1, -1);
		if (idx >= 0) g->focus = idx;
		return 1;
	case VK_SPACE: case VK_RETURN:
		if (ctrl_item_enabled(&g->disabledMask, g->focus, 1)) {
			g->mask ^= ctrl_bit(g->focus);
			g->changed = 1;
			Ui_FxChange(ui, ctrl_child(g->id, "ui.ctrl.chk",
				g->focus), Ui_AnimFxMs(UI_AN_USER));
		}
		return 1;
	}
	return 0;
}

/* ── RadioGroup ────────────────────────────────────────────────────── */

static int radio_index(const UiRadioGroup *g, UiId id)
{
	int i;
	if (!g || !g->items || !id) return -1;
	for (i = 0; i < g->count; i++)
		if (g->items[i].id == id) return i;
	return -1;
}

static int radio_first_enabled(const UiRadioGroup *g)
{
	int i;
	if (!g || !g->items) return -1;
	for (i = 0; i < g->count; i++)
		if (g->items[i].enabled) return i;
	return -1;
}

static int radio_focus_valid(const UiRadioGroup *g)
{
	int i = radio_index(g, g->focusId);
	return i >= 0 && g->items[i].enabled;
}

static void radio_normalize_focus(UiRadioGroup *g)
{
	int i;
	if (radio_focus_valid(g)) return;
	i = radio_index(g, g->selectedId);
	if (i < 0 || !g->items[i].enabled) i = radio_first_enabled(g);
	g->focusId = i >= 0 ? g->items[i].id : 0;
}

void UiRadioGroup_Init(UiRadioGroup *g, UiId id)
{
	if (!g) return;
	ZeroMemory(g, sizeof(*g));
	g->id = id;
}

void UiRadioGroup_SetItems(UiRadioGroup *g, const UiRadio *items, int count)
{
	if (!g) return;
	g->items = items;
	g->count = items && count > 0 ? count : 0;
	radio_normalize_focus(g);
}

void UiRadioGroup_SetSelectedId(UiRadioGroup *g, UiId id)
{
	int i;
	if (!g) return;
	g->selectedId = id;
	i = radio_index(g, id);
	g->focusId = i >= 0 && g->items[i].enabled ? id : 0;
	radio_normalize_focus(g);
}

UiId UiRadioGroup_SelectedId(const UiRadioGroup *g)
{
	return g ? g->selectedId : 0;
}

int UiRadioGroup_TakeChanged(UiRadioGroup *g)
{
	int changed;
	if (!g) return 0;
	changed = g->changed;
	g->changed = 0;
	return changed;
}

static int radio_find(const UiRadioGroup *g, int from, int dir)
{
	int i;
	for (i = 0; i < g->count; i++) {
		int idx = (from + dir * i) % g->count;
		if (idx < 0) idx += g->count;
		if (g->items[idx].enabled) return idx;
	}
	return -1;
}

static int radio_select(UiRadioGroup *g, UiContext *ui, int index)
{
	UiId old;
	if (!g || !ui || !g->items || index < 0 || index >= g->count ||
		!g->items[index].enabled) return 0;
	g->focusId = g->items[index].id;
	ui->navId = g->id;
	ui->navFocusVisible = 1;
	if (g->selectedId == g->focusId) return 0;
	old = g->selectedId;
	g->selectedId = g->focusId;
	g->changed = 1;
	if (old) Ui_FxChange(ui, old, CTRL_TOGGLE_MS);
	Ui_FxChange(ui, g->selectedId, CTRL_TOGGLE_MS);
	return 1;
}

static void radio_click_cb(void *user, UiContext *ui, UiId id)
{
	UiRadioGroup *g = (UiRadioGroup *)user;
	int i;
	if (!g || !ui || !g->items) return;
	for (i = 0; i < g->count; i++) {
		if (g->items[i].id != id) continue;
		radio_select(g, ui, i);
		return;
	}
}

void Ui_Radio(UiRadio *item, UiRadioGroup *g, UiContext *ui, UiRect rc,
	const char *label)
{
	UiTheme *t;
	UiWidgetState st;
	UiRect dot;
	UiColor col;
	float onT, dotScale;
	int enabled, focus, on, drawDot;
	if (!item || !g || !ui || !ui->theme || !ui->gfx ||
		rc.w <= 0.0f || rc.h <= 0.0f) return;
	t = ui->theme;
	enabled = item->enabled != 0;
	on = g->selectedId == item->id;
	st = Ui_State(ui, item->id, rc, enabled);
	if (enabled) {
		/* 一个组只有一个 Tab 停靠点: 首个启用项的矩形. */
		if (radio_index(g, item->id) == radio_first_enabled(g))
			Ui_RegisterNavTarget(ui, g->id, rc);
		Ui_SetClickFn(ui, item->id, radio_click_cb, g);
	}
	onT = ctrl_state_t(ui, item->id, UI_AN_USER, on);
	dot = Ui_Rect(rc.x, rc.y + (rc.h - 18.0f) * 0.5f, 18.0f, 18.0f);
	focus = ui->navFocusVisible && ui->navId == g->id &&
		g->focusId == item->id;
	{
		float p = ctrl_tween01(ui, item->id, UI_AN_USER + 2, on,
			on ? CTRL_POP_IN_MS : CTRL_POP_OUT_MS, UI_AN_EASE_LINEAR);
		dotScale = 1.0f;
		ctrl_keys_sample(on ? ctrl_pop_in : ctrl_pop_out,
			on ? 4 : 2, p, &dotScale, &dotScale);
	}
	drawDot = 1;
	if (Ui_FxActive(ui)) {
		CtrlPart *cp = ctrl_part_get(ui, item->id, CTRL_KIND_DOT,
			10.0f, 10.0f);
		if (cp) {
			ctrl_part_ink(cp, enabled ? t->primary.base
				: t->btnDisabledText);
			ctrl_dot_place(ui, cp, dot, on);
			drawDot = 0;   /* 部件接管 */
		}
	}
	if (enabled && st.hover > 0.004f)
		ctrl_fill_bg(ui, ctrl_bg_rect(rc, dot),
			(int)(st.hover * 16.0f), 4.0f);
	if (focus) ctrl_fill_bg(ui, ctrl_bg_rect(rc, dot), 26, 4.0f);
	draw_radio_dot(ui, dot, on, enabled, st.hover, focus, onT, dotScale,
		drawDot);
	if (label && label[0]) {
		col = enabled ? t->text2 : t->btnDisabledText;
		if (enabled && st.hover > 0.004f)
			col = Ui_ColorMix(col, t->text, st.hover);
		Gfx_Text(ui->gfx, t->fBody, label,
			Ui_Rect(dot.x + 26.0f, rc.y, rc.w - 26.0f, rc.h), col,
			GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
	}
}

int UiRadioGroup_Key(UiRadioGroup *g, UiContext *ui, UINT vk)
{
	int idx;
	if (!g || !ui || !g->items || g->count <= 0 ||
		ui->navId != g->id) return 0;
	if (vk != VK_UP && vk != VK_LEFT && vk != VK_DOWN &&
		vk != VK_RIGHT && vk != VK_HOME && vk != VK_END &&
		vk != VK_SPACE && vk != VK_RETURN) return 0;
	idx = radio_index(g, g->focusId);
	if (idx < 0 || !g->items[idx].enabled) {
		radio_normalize_focus(g);
		idx = radio_index(g, g->focusId);
	}
	if (idx < 0) return 0;
	ui->navFocusVisible = 1;
	switch (vk) {
	case VK_UP: case VK_LEFT:
		idx = radio_find(g, (idx + g->count - 1) % g->count, -1);
		if (idx >= 0) g->focusId = g->items[idx].id;
		return 1;
	case VK_DOWN: case VK_RIGHT:
		idx = radio_find(g, (idx + 1) % g->count, 1);
		if (idx >= 0) g->focusId = g->items[idx].id;
		return 1;
	case VK_HOME:
		idx = radio_find(g, 0, 1);
		if (idx >= 0) g->focusId = g->items[idx].id;
		return 1;
	case VK_END:
		idx = radio_find(g, g->count - 1, -1);
		if (idx >= 0) g->focusId = g->items[idx].id;
		return 1;
	case VK_SPACE: case VK_RETURN:
		radio_select(g, ui, idx);
		return 1;
	default:
		return 0;
	}
}

/* ── Switch ────────────────────────────────────────────────────────── */

void UiSwitch_Init(UiSwitch *s, UiId id, int on)
{
	if (!s) return;
	ZeroMemory(s, sizeof(*s));
	s->id = id;
	s->on = on != 0;
}

#define SW_THUMB_R 7.0f
#define SW_THUMB_PAD 8.0f   /* 内容四周留 1 DIP 给抗锯齿 */

/* PartFx 内容: 滑块圆点 (透明底, 半径 7 DIP) */
static void switch_thumb_draw(Gfx *g, void *user)
{
	UiSwitch *s = (UiSwitch *)user;
	Gfx_FillEllipse(g, SW_THUMB_PAD, SW_THUMB_PAD, SW_THUMB_R, SW_THUMB_R,
		s->thumbColor);
}

static float switch_thumb_x(const UiSwitch *s)
{
	return s->thumbBase + (s->on ? s->thumbStep : 0.0f);
}

static void switch_click_cb(void *user, UiContext *ui, UiId id)
{
	UiSwitch *s = (UiSwitch *)user;
	(void)id;
	if (!s || !ui) return;
	s->on = !s->on;
	s->changed = 1;
	ui->navId = s->id;
	Ui_FxChange(ui, s->id, Ui_AnimFxMs(UI_AN_USER));
	if (s->thumbPart)
		Gfx_PartAnimateX((GfxPart *)s->thumbPart, switch_thumb_x(s),
			Ui_AnimFxMs(UI_AN_USER));
}

int Ui_Switch(UiSwitch *s, UiContext *ui, UiRect rc,
	const char *label, int enabled)
{
	UiTheme *t;
	UiWidgetState st;
	UiRect track;
	UiColor trackCol, thumb;
	float pos;
	int focus, changed;
	int fx;
	if (!s || !ui || !ui->theme || !ui->gfx) return 0;
	t = ui->theme;
	changed = s->changed;
	s->changed = 0;
	if (rc.w <= 0.0f || rc.h <= 0.0f) return 0;
	track = Ui_Rect(rc.x, rc.y + (rc.h - 20.0f) * 0.5f, 38.0f, 20.0f);
	st = Ui_State(ui, s->id, rc, enabled);
	if (enabled) Ui_SetClickFn(ui, s->id, switch_click_cb, s);
	focus = ui->navFocusVisible && ui->navId == s->id;
	if (focus) {
		UiRect bg = ctrl_bg_rect(rc, track);
		ctrl_fill_bg(ui, bg, 26, bg.h * 0.5f);
	}
	pos = ctrl_state_t(ui, s->id, UI_AN_USER, s->on);
	fx = Ui_FxActive(ui);
	trackCol = enabled ? Ui_ColorMix(t->switchOff, t->switchOn, pos)
		: t->neutral.soft;
	if (st.hover > 0.004f && enabled)
		trackCol = Ui_ColorMix(trackCol, t->primary.hover, st.hover * 0.12f);
	Gfx_FillRoundRect(ui->gfx, track, 10.0f, trackCol);
	thumb = t->neutral.base;
	s->thumbBase = track.x + 10.0f - SW_THUMB_PAD;
	s->thumbStep = 18.0f;
	if (fx) {
		/* 滑块单独放 visual, 位移由合成器补间; 主表面不画滑块 */
		if (!s->thumbPart) {
			s->thumbColor = thumb;
			s->thumbPart = Gfx_PartCreate(ui->gfx, SW_THUMB_PAD * 2.0f,
				SW_THUMB_PAD * 2.0f, switch_thumb_draw, s);
		} else if (s->thumbColor != thumb) {
			s->thumbColor = thumb;
			Gfx_PartUpdate((GfxPart *)s->thumbPart);
		}
		if (s->thumbPart)
			Ui_PartPlace(ui, s->thumbPart,
				s->thumbBase + pos * s->thumbStep,
				track.y + 10.0f - SW_THUMB_PAD,
				SW_THUMB_PAD * 2.0f, SW_THUMB_PAD * 2.0f);
	} else {
		Gfx_FillEllipse(ui->gfx, track.x + 10.0f + pos * 18.0f,
			track.y + 10.0f, 7.0f, 7.0f, thumb);
	}
	if (focus)
		Gfx_StrokeRoundRect(ui->gfx, track, 10.0f,
			Ui_ColorAlpha(t->primary.base, 180), 1.0f);
	if (label && label[0]) {
		UiColor col = enabled ? t->text2 : t->btnDisabledText;
		if (enabled && st.hover > 0.004f) col = Ui_ColorMix(col, t->text, st.hover);
		Gfx_Text(ui->gfx, t->fBody, label,
			Ui_Rect(track.x + 50.0f, rc.y, rc.w - 50.0f, rc.h), col,
			GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
	}
	return changed;
}

int UiSwitch_Key(UiSwitch *s, UiContext *ui, UINT vk)
{
	if (!s || !ui || ui->navId != s->id) return 0;
	ui->navFocusVisible = 1;
	if (vk == VK_SPACE || vk == VK_RETURN) {
		s->on = !s->on;
		s->changed = 1;
		Ui_FxChange(ui, s->id, Ui_AnimFxMs(UI_AN_USER));
		if (s->thumbPart)
			Gfx_PartAnimateX((GfxPart *)s->thumbPart,
				switch_thumb_x(s), Ui_AnimFxMs(UI_AN_USER));
		return 1;
	}
	return 0;
}

/* ── Slider ────────────────────────────────────────────────────────── */

/* 视觉拇指半径与映射内缩. 映射用固定值, 视觉半径可随 hover/press 变大. */
#define SLIDER_THUMB_R 7.0f
#define SLIDER_MAP_R   8.0f

void UiSlider_Init(UiSlider *s, UiId id, float value)
{
	if (!s) return;
	ZeroMemory(s, sizeof(*s));
	s->id = id;
	s->value = ctrl_clamp01(value);
}

void UiSlider_SetValue(UiSlider *s, float value)
{
	if (s) s->value = ctrl_clamp01(value);
}

static void slider_set(UiSlider *s, float value)
{
	float v = ctrl_clamp01(value);
	if (v != s->value) {
		s->value = v;
		s->changed = 1;
	}
}

int Ui_Slider(UiSlider *s, UiContext *ui, UiRect rc,
	const char *label, int enabled)
{
	UiTheme *t;
	UiWidgetState st;
	UiRect track, hit, lr, vr;
	float labelW = label && label[0] ? 96.0f : 0.0f;
	float valW = 46.0f;
	float x0, x1, cy, hov, prs, r, th, ux0, uw, vx;
	char text[16];
	int focus, held, wasDrag, onTrack;
	UiColor trackBg, fillBg, thumbBg, thumbBd, valFg;
	if (!s || !ui || !ui->theme || !ui->gfx) return 0;
	t = ui->theme;
	s->changed = 0;
	s->committed = 0;
	if (rc.w <= 0.0f || rc.h <= 0.0f) return 0;
	lr = Ui_Rect(rc.x, rc.y, labelW, rc.h);
	vr = Ui_Rect(rc.x + rc.w - valW, rc.y, valW, rc.h);
	x0 = rc.x + labelW;
	x1 = rc.x + rc.w - valW;
	if (x1 - x0 < 40.0f) x1 = x0 + 40.0f;
	cy = rc.y + rc.h * 0.5f;
	track = Ui_Rect(x0, cy - 2.0f, x1 - x0, 4.0f);
	/* 整行注册: hover/focus 动画的脏区要覆盖百分比文字与整行焦点底色;
	 * 真正的拖动入口另行限制在轨道上. */
	hit = rc;
	onTrack = ui->mouseX >= track.x - 12.0f &&
		ui->mouseX <= track.x + track.w + 12.0f;

	st = Ui_State(ui, s->id, hit, enabled);
	Ui_SetPressPoll(ui, s->id, 1);   /* 按住拖动需要跟随指针重绘 */
	hov = enabled ? st.hover : 0.0f;
	prs = enabled ? st.press : 0.0f;
	/* 点标签/百分比时不显示"按下" (不改变值); 拖动中即使 hover 被输入层
	 * 清掉, 也保持至少悬停强度, 避免控件变暗. */
	if (!onTrack && !s->dragging) prs = 0.0f;
	if (prs > hov) hov = prs;

	/* 值 -> 拇指中心映射固定按 SLIDER_MAP_R 内缩, 保证 0/1 时拇指完整落在
	 * 轨道内; 视觉半径随 hover/press 变化, 但不参与映射, 否则悬停会让拇指漂移. */
	ux0 = track.x + SLIDER_MAP_R;
	uw = track.w - SLIDER_MAP_R * 2.0f;
	wasDrag = s->dragging;
	if (enabled && ui->down == s->id && onTrack) {
		vx = ux0 + uw * s->value;
		/* 抓在拇指上: 保持抓取偏移 1:1 拖动; 抓在轨道上: 直接定位.
		 * 按下这一帧就落值: 快速单击可能 down/up 都发生在两次绘制之间. */
		s->dragOfs = (ui->mouseX >= vx - 13.0f && ui->mouseX <= vx + 13.0f)
			? ui->mouseX - vx : 0.0f;
		slider_set(s, (ui->mouseX - s->dragOfs - ux0) / uw);
		s->dragging = 1;
		wasDrag = 1;
		ui->navId = s->id;
	}
	held = enabled && s->dragging && ui->mouseDown && ui->pressed == s->id;
	if (held) {
		slider_set(s, (ui->mouseX - s->dragOfs - ux0) / uw);
		ui->navId = s->id;
	} else if (s->dragging) {
		s->dragging = 0;
		s->dragOfs = 0.0f;
	}
	if (enabled && ui->released == s->id && wasDrag) s->committed = 1;

	/* 无标签时轨道从 rc.x 起, 拇指悬停/拖动会向左溢出内缩底; 焦点底按拇指
	 * 实际外沿取并集, 保证整颗拇指落在底色内. */
	focus = ui->navFocusVisible && ui->navId == s->id;
	r = SLIDER_THUMB_R + hov * 1.1f + prs * 1.5f;
	vx = ux0 + uw * s->value;
	if (focus) {
		UiRect glyph = Ui_Rect(vx - r, cy - r, r * 2.0f, r * 2.0f);
		ctrl_fill_bg(ui, ctrl_bg_rect(rc, glyph), 26, 4.0f);
	}

	th = 4.0f + hov * 1.6f + prs * 1.2f;
	track.y = cy - th * 0.5f;
	track.h = th;
	vx = ux0 + uw * s->value;

	if (!enabled) {
		trackBg = t->neutral.soft;
		fillBg = t->btnDisabledText;
		thumbBg = t->neutral.soft;
		thumbBd = t->neutral.border;
		valFg = t->btnDisabledText;
	} else {
		trackBg = Ui_ColorMix(t->neutral.border, t->primary.base,
			hov * 0.30f + prs * 0.15f);
		fillBg = Ui_ColorMix(t->primary.base, t->primary.hover, hov * 0.55f);
		fillBg = Ui_ColorMix(fillBg, t->primary.press, prs * 0.65f);
		thumbBg = Ui_ColorMix(t->neutral.base, t->primary.base,
			hov * 0.05f + prs * 0.14f);
		thumbBd = prs > 0.0f
			? Ui_ColorMix(t->primary.base, t->primary.press, prs)
			: Ui_ColorMix(t->primary.base, t->primary.hover, hov);
		valFg = Ui_ColorMix(t->text3, t->primary.base, hov * 0.45f + prs * 0.35f);
	}

	/* 悬停/按下光晕: 先画在最底层, 只外扩不遮挡轨道与拇指. */
	if (enabled && (hov > 0.01f || prs > 0.01f)) {
		int ga = (int)(hov * 26.0f + prs * 26.0f + 0.5f);
		Gfx_FillEllipse(ui->gfx, vx, cy, r + 3.5f, r + 3.5f,
			Ui_ColorAlpha(t->primary.base, ga));
	}
	Gfx_FillRoundRect(ui->gfx, track, th * 0.5f, trackBg);
	if (vx > track.x + 0.01f)
		Gfx_FillRoundRect(ui->gfx, Ui_Rect(track.x, track.y,
			vx - track.x, th), th * 0.5f, fillBg);
	Gfx_FillEllipse(ui->gfx, vx, cy, r, r, thumbBg);
	Gfx_StrokeEllipse(ui->gfx, vx, cy, r, thumbBd,
		1.5f + prs * 0.5f);

	if (label && label[0])
		Gfx_Text(ui->gfx, t->fBody, label, lr,
			enabled ? t->text2 : t->btnDisabledText, GFX_TEXT_VCENTER);
	wsprintfA(text, "%d%%", (int)(s->value * 100.0f + 0.5f));
	Gfx_Text(ui->gfx, t->fSmall, text, vr, valFg,
		GFX_TEXT_VCENTER | GFX_TEXT_RIGHT);
	return s->changed;
}

int UiSlider_Key(UiSlider *s, UiContext *ui, UINT vk)
{
	float step = 0.05f;
	if (!s || !ui || ui->navId != s->id) return 0;
	ui->navFocusVisible = 1;
	switch (vk) {
	case VK_LEFT: case VK_DOWN:
		s->value = ctrl_clamp01(s->value - step);
		s->changed = 1;
		s->committed = 1;
		return 1;
	case VK_RIGHT: case VK_UP:
		s->value = ctrl_clamp01(s->value + step);
		s->changed = 1;
		s->committed = 1;
		return 1;
	case VK_HOME:
		s->value = 0.0f; s->changed = 1; s->committed = 1; return 1;
	case VK_END:
		s->value = 1.0f; s->changed = 1; s->committed = 1; return 1;
	}
	return 0;
}
