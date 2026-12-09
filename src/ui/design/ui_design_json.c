/*
 * ui_design_json.c - .cui v2 JSON 序列化与解析
 * 模型字段顺序与 ui_design_model.c 的结构定义一一对应.
 */
#include "ui/design/ui_design_internal.h"

/* ── JSON 写 ────────────────────────────────────────────────────────── */

static void ds_json_str(UiDStr *s, const char *text)
{
	int i;
	ds_add(s, "\"");
	if (text) {
		for (i = 0; text[i]; i++) {
			unsigned char c = (unsigned char)text[i];
			if (c == '"' || c == '\\') {
				char e[3] = { '\\', (char)c, 0 };
				ds_add(s, e);
			} else if (c == '\n') ds_add(s, "\\n");
			else if (c == '\r') ds_add(s, "\\r");
			else if (c == '\t') ds_add(s, "\\t");
			else if (c < 0x20) ds_addf(s, "\\u%04x", c);
			else {
				char e[2] = { (char)c, 0 };
				ds_add(s, e);
			}
		}
	}
	ds_add(s, "\"");
}

static void ds_num(UiDStr *s, float v)
{
	ds_addf(s, "%.3f", v);
}

static void ds_color(UiDStr *s, unsigned c)
{
	ds_addf(s, "\"#%08X\"", c);
}

static void ds_node(UiDStr *s, const UiFormDoc *doc, int index);

static void ds_node(UiDStr *s, const UiFormDoc *doc, int index)
{
	const UiFormNode *n = index >= 0 && index < doc->nodeCount
		? &doc->nodes[index] : NULL;
	int i;
	if (!n) {
		ds_add(s, "null");
		return;
	}
	ds_add(s, "{\"id\":");
	ds_json_str(s, n->id);
	ds_add(s, ",\"name\":");
	ds_json_str(s, n->name);
	ds_add(s, ",\"type\":");
	ds_json_str(s, UiForm_TypeName(n->type));
	ds_addf(s, ",\"visible\":%d,\"locked\":%d", n->visible, n->locked);
	ds_add(s, ",\"layout\":{");
	ds_addf(s, "\"wMode\":%d,\"hMode\":%d,\"w\":", n->wMode, n->hMode);
	ds_num(s, n->w);
	ds_add(s, ",\"h\":"); ds_num(s, n->h);
	ds_add(s, ",\"minW\":"); ds_num(s, n->minW);
	ds_add(s, ",\"minH\":"); ds_num(s, n->minH);
	ds_add(s, ",\"maxW\":"); ds_num(s, n->maxW);
	ds_add(s, ",\"maxH\":"); ds_num(s, n->maxH);
	ds_add(s, ",\"grow\":"); ds_num(s, n->grow);
	ds_addf(s, ",\"align\":%d", n->align);
	ds_addf(s, ",\"textAlign\":%d,\"textVAlign\":%d", n->textAlign, n->textVAlign);
	ds_add(s, ",\"margin\":[");
	for (i = 0; i < 4; i++) { if (i) ds_add(s, ","); ds_num(s, n->margin[i]); }
	ds_add(s, "],\"padding\":[");
	for (i = 0; i < 4; i++) { if (i) ds_add(s, ","); ds_num(s, n->padding[i]); }
	ds_add(s, "],\"gap\":"); ds_num(s, n->gap);
	if (n->type == UI_FN_PANEL || n->type == UI_FN_IMAGE) {
		ds_add(s, ",\"radius\":"); ds_num(s, n->radius);
	}
	ds_add(s, ",\"x\":"); ds_num(s, n->x);
	ds_add(s, ",\"y\":"); ds_num(s, n->y);
	ds_addf(s, ",\"anchors\":%u", n->anchors);
	ds_addf(s, ",\"gridRows\":%d,\"gridCols\":%d", n->gridRows, n->gridCols);
	ds_add(s, ",\"gridRowGap\":"); ds_num(s, n->gridRowGap);
	ds_add(s, ",\"gridColGap\":"); ds_num(s, n->gridColGap);
	ds_addf(s, ",\"gridRow\":%d,\"gridCol\":%d,\"rowSpan\":%d,\"colSpan\":%d",
		n->gridRow, n->gridCol, n->rowSpan, n->colSpan);
	ds_add(s, ",\"gridColTracks\":");
	ds_json_str(s, n->gridColTracks);
	ds_add(s, "},\"props\":{\"text\":");
	ds_json_str(s, n->text);
	ds_add(s, ",\"hint\":");
	ds_json_str(s, n->hint);
	ds_add(s, ",\"options\":");
	ds_json_str(s, n->options);
	ds_add(s, ",\"value\":"); ds_num(s, n->value);
	ds_addf(s, ",\"checked\":%d,\"enabled\":%d", n->checked, n->enabled);
	if (n->type == UI_FN_RADIO)
		ds_addf(s, ",\"radioGroupUid\":%u", n->radioGroupUid);
	ds_addf(s, ",\"selected\":%d,\"variant\":%d", n->selected, n->variant);
	ds_addf(s, ",\"mode\":%d,\"readonly\":%d,\"color\":", n->mode, n->readonly);
	ds_color(s, n->color);
	if (n->type == UI_FN_QRCODE) {
		ds_addf(s, ",\"ecc\":%d,\"bgColor\":", n->ecc);
		ds_color(s, n->bgColor);
		ds_add(s, ",\"src\":");
		ds_json_str(s, n->logoSrc);
		ds_add(s, ",\"logoRatio\":");
		ds_num(s, n->logoRatio);
		ds_add(s, ",\"qrPad\":");
		ds_num(s, n->qrPad);
	}
	if (n->type == UI_FN_RINGPROGRESS) {
		ds_add(s, ",\"ringMax\":");
		ds_num(s, n->ringMax);
		ds_add(s, ",\"ringWidth\":");
		ds_num(s, n->ringWidth);
	}
	if (n->type == UI_FN_IMAGE || n->type == UI_FN_WEBVIEW) {
		ds_add(s, ",\"src\":");
		ds_json_str(s, n->src);
	}
	if (n->type == UI_FN_IMAGE)
		ds_addf(s, ",\"fit\":%d", n->fit);
	if (n->type == UI_FN_SLIDER || n->type == UI_FN_PROGRESS) {
		ds_add(s, ",\"valueMin\":"); ds_num(s, n->valueMin);
		ds_add(s, ",\"valueMax\":"); ds_num(s, n->valueMax);
	}
	if (n->type == UI_FN_PAGINATION)
		ds_addf(s, ",\"pageTotal\":%d,\"pageSize\":%d", n->pageTotal, n->pageSize);
	if (n->type == UI_FN_CODEEDIT)
		ds_addf(s, ",\"syntax\":%d", n->syntax);
	if (n->type == UI_FN_TABS) {
		ds_addf(s, ",\"tabAnimAxis\":%d,\"tabAnimFade\":%d,\"tabAnimReverse\":%d,\"tabAnimMs\":",
			n->tabAnimAxis, n->tabAnimFade, n->tabAnimReverse);
		ds_num(s, n->tabAnimMs);
	}
	ds_add(s, ",\"tip\":");
	ds_json_str(s, n->tip);
	ds_add(s, "},\"onClick\":");
	ds_json_str(s, n->onClick);
	ds_add(s, ",\"onChange\":");
	ds_json_str(s, n->onChange);
	ds_add(s, ",\"children\":[");
	for (i = 0; i < n->childCount; i++) {
		if (i) ds_add(s, ",");
		ds_node(s, doc, n->children[i]);
	}
	ds_add(s, "]}");
}

char *UiDesign_ToJson(const UiFormDoc *doc)
{
	UiDStr s;
	int i;
	if (!doc) return NULL;
	ds_init(&s);
	ds_add(&s, "{\n  \"format\":\"cui-design\",\n  \"version\":4,\n  \"name\":");
	ds_json_str(&s, doc->name);
	ds_add(&s, ",\n  \"groups\":[");
	for (i = 0; i < doc->groupCount; i++) {
		const UiFormGroup *g = &doc->groups[i];
		if (i) ds_add(&s, ",");
		ds_add(&s, "\n    {\"id\":");
		ds_json_str(&s, g->id);
		ds_add(&s, ",\"name\":");
		ds_json_str(&s, g->name);
		ds_add(&s, ",\"outputC\":");
		ds_json_str(&s, g->outputC);
		ds_add(&s, ",\"outputH\":");
		ds_json_str(&s, g->outputH);
		ds_add(&s, ",\"symbolPrefix\":");
		ds_json_str(&s, g->symbolPrefix);
		ds_add(&s, "}");
	}
	ds_add(&s, "\n  ],\n  \"views\":[");
	for (i = 0; i < doc->viewCount; i++) {
		const UiFormView *v = &doc->views[i];
		if (i) ds_add(&s, ",");
		ds_add(&s, "\n    {\"id\":");
		ds_json_str(&s, v->id);
		ds_add(&s, ",\"name\":");
		ds_json_str(&s, v->name);
		ds_add(&s, ",\"width\":"); ds_num(&s, v->w);
		ds_add(&s, ",\"height\":"); ds_num(&s, v->h);
		ds_add(&s, ",\"group\":");
		if (v->group >= 0 && v->group < doc->groupCount)
			ds_json_str(&s, doc->groups[v->group].id);
		else ds_add(&s, "null");
		ds_add(&s, ",\"root\":");
		if (v->root >= 0) ds_node(&s, doc, v->root);
		else ds_add(&s, "null");
		ds_add(&s, "}");
	}
	ds_add(&s, "\n  ],\n  \"radioGroups\":[");
	for (i = 0; i < doc->radioGroupCount; i++) {
		const UiFormRadioGroup *rg = &doc->radioGroups[i];
		if (i) ds_add(&s, ",");
		ds_addf(&s, "\n    {\"uid\":%u,\"owner\":%d,\"id\":",
			rg->uid, rg->owner);
		ds_json_str(&s, rg->id);
		ds_add(&s, ",\"name\":");
		ds_json_str(&s, rg->name);
		ds_addf(&s, ",\"enabled\":%d,\"selectedRadioId\":", rg->enabled);
		ds_json_str(&s, rg->selectedRadioId);
		ds_add(&s, ",\"onChange\":");
		ds_json_str(&s, rg->onChange);
		ds_add(&s, "}");
	}
	ds_add(&s, "\n  ],\n  \"hosts\":[");
	for (i = 0; i < doc->hostCount; i++) {
		const UiFormHost *w = &doc->hosts[i];
		if (i) ds_add(&s, ",");
		ds_add(&s, "\n    {\"id\":");
		ds_json_str(&s, w->id);
		ds_add(&s, ",\"name\":");
		ds_json_str(&s, w->name);
		ds_add(&s, ",\"title\":");
		ds_json_str(&s, w->title);
		ds_addf(&s, ",\"kind\":%d,\"group\":", w->kind);
		if (w->group >= 0 && w->group < doc->groupCount)
			ds_json_str(&s, doc->groups[w->group].id);
		else ds_add(&s, "null");
		ds_add(&s, ",\"width\":"); ds_num(&s, w->w);
		ds_add(&s, ",\"height\":"); ds_num(&s, w->h);
		ds_add(&s, ",\"minWidth\":"); ds_num(&s, w->minW);
		ds_add(&s, ",\"minHeight\":"); ds_num(&s, w->minH);
		ds_addf(&s, ",\"theme\":%d,\"view\":", w->theme);
		if (w->view >= 0 && w->view < doc->viewCount)
			ds_json_str(&s, doc->views[w->view].id);
		else ds_add(&s, "null");
		ds_add(&s, "}");
	}
	ds_add(&s, "\n  ]\n}\n");
	if (s.failed) {
		ds_free(&s);
		return NULL;
	}
	return s.p;
}

/* ── JSON 解析 ──────────────────────────────────────────────────────── */

typedef struct JP { const char *p, *end; } JP;

static void jp_ws(JP *j)
{
	while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' ||
		*j->p == '\r' || *j->p == '\n')) j->p++;
}

static int jp_ch(JP *j, char c)
{
	jp_ws(j);
	if (j->p < j->end && *j->p == c) { j->p++; return 1; }
	return 0;
}

/* 空数组之后: 吃掉尾随逗号继续外层的键, 或吃掉文档结尾 '}'.
 * 返回 1 = 继续外层循环, 2 = 文档已结束, 0 = 语法错误. */
static int jp_empty_tail(JP *j)
{
	jp_ws(j);
	if (jp_ch(j, ',')) return 1;
	if (jp_ch(j, '}')) return 2;
	return 0;
}

static int jp_string(JP *j, char *out, int cap)
{
	int n = 0;
	jp_ws(j);
	if (j->p >= j->end || *j->p != '"') return 0;
	j->p++;
	while (j->p < j->end) {
		char c = *j->p++;
		if (c == '"') { if (out && cap > 0) out[n < cap ? n : cap - 1] = 0; return 1; }
		if (c == '\\') {
			if (j->p >= j->end) return 0;
			c = *j->p++;
			if (c == 'n') c = '\n';
			else if (c == 'r') c = '\r';
			else if (c == 't') c = '\t';
			else if (c == 'b') c = '\b';
			else if (c == 'f') c = '\f';
			else if (c == 'u') {
				unsigned v = 0;
				int k;
				for (k = 0; k < 4 && j->p < j->end; k++) {
					char h = *j->p++;
					v <<= 4;
					if (h >= '0' && h <= '9') v |= (unsigned)(h - '0');
					else if (h >= 'a' && h <= 'f') v |= (unsigned)(h - 'a' + 10);
					else if (h >= 'A' && h <= 'F') v |= (unsigned)(h - 'A' + 10);
				}
				if (v < 0x80) c = (char)v;
				else {
					if (out && n < cap - 1) out[n++] = '?';
					c = 0;
				}
			}
		}
		if (c && out && n < cap - 1) out[n++] = c;
	}
	return 0;
}

static int jp_string_dyn(JP *j, char **out)
{
	char *buf, *np;
	size_t cap = 64, n = 0;
	jp_ws(j);
	if (!out || j->p >= j->end || *j->p != '"') return 0;
	j->p++;
	buf = (char *)dn_alloc(cap);
	if (!buf) return 0;
	while (j->p < j->end) {
		char c = *j->p++;
		if (c == '"') {
			buf[n] = 0;
			dn_free(*out);
			*out = buf;
			return 1;
		}
		if (c == '\\') {
			if (j->p >= j->end) break;
			c = *j->p++;
			if (c == 'n') c = '\n';
			else if (c == 'r') c = '\r';
			else if (c == 't') c = '\t';
			else if (c == 'b') c = '\b';
			else if (c == 'f') c = '\f';
			else if (c == 'u') {
				unsigned v = 0;
				int k;
				for (k = 0; k < 4 && j->p < j->end; k++) {
					char h = *j->p++;
					v <<= 4;
					if (h >= '0' && h <= '9') v |= (unsigned)(h - '0');
					else if (h >= 'a' && h <= 'f') v |= (unsigned)(h - 'a' + 10);
					else if (h >= 'A' && h <= 'F') v |= (unsigned)(h - 'A' + 10);
				}
				if (v < 0x80) c = (char)v;
				else {
					c = '?';
				}
			}
		}
		if (c) {
			if (n + 1 >= cap) {
				cap *= 2;
				np = (char *)dn_realloc(buf, cap);
				if (!np) {
					dn_free(buf);
					return 0;
				}
				buf = np;
			}
			buf[n++] = c;
		}
	}
	dn_free(buf);
	return 0;
}

static int jp_number(JP *j, float *v)
{
	char b[64];
	int n = 0;
	jp_ws(j);
	while (j->p < j->end && n < (int)sizeof(b) - 1) {
		char c = *j->p;
		if ((c >= '0' && c <= '9') || c == '-' || c == '+' ||
		    c == '.' || c == 'e' || c == 'E') {
			b[n++] = c;
			j->p++;
		} else break;
	}
	b[n] = 0;
	if (!n) return 0;
	*v = (float)atof_local(b);
	return 1;
}

static int jp_int(JP *j, int *v)
{
	float f;
	if (!jp_number(j, &f)) return 0;
	*v = (int)(f >= 0 ? f + 0.5f : f - 0.5f);
	return 1;
}

static int jp_bool(JP *j, int *v)
{
	jp_ws(j);
	if (j->end - j->p >= 4 && memcmp(j->p, "true", 4) == 0) {
		j->p += 4; *v = 1; return 1;
	}
	if (j->end - j->p >= 5 && memcmp(j->p, "false", 5) == 0) {
		j->p += 5; *v = 0; return 1;
	}
	if (j->end - j->p >= 4 && memcmp(j->p, "null", 4) == 0) {
		j->p += 4; *v = 0; return 1;
	}
	if (j->p < j->end && (*j->p == '-' || (*j->p >= '0' && *j->p <= '9'))) {
		int n;
		if (!jp_int(j, &n)) return 0;
		*v = n != 0;
		return 1;
	}
	return 0;
}

static int jp_hexval(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

/* "#RRGGBB" 补 FF alpha; "#RRGGBBAA" 原样. 失败不改 *out. */
static int jp_color(JP *j, unsigned *out)
{
	char b[16];
	int i, n = 0;
	unsigned v = 0;
	jp_ws(j);
	if (j->p >= j->end || *j->p != '"') return 0;
	j->p++;
	while (j->p < j->end && *j->p != '"' && n < (int)sizeof(b) - 1)
		b[n++] = *j->p++;
	b[n] = 0;
	if (j->p >= j->end || *j->p != '"') return 0;
	j->p++;
	if (b[0] != '#' || (n != 7 && n != 9)) return 0;
	for (i = 1; i < n; i++) {
		int h = jp_hexval(b[i]);
		if (h < 0) return 0;
		v = (v << 4) | (unsigned)h;
	}
	if (n == 7) v |= 0xFF000000u;
	*out = v;
	return 1;
}

static int jp_skip(JP *j)
{
	char b[8];
	float f;
	int x;
	jp_ws(j);
	if (j->p >= j->end) return 0;
	if (*j->p == '"') return jp_string(j, NULL, 0);
	if (*j->p == '{') {
		j->p++;
		jp_ws(j);
		if (jp_ch(j, '}')) return 1;
		for (;;) {
			if (!jp_string(j, b, sizeof(b)) || !jp_ch(j, ':')) return 0;
			if (!jp_skip(j)) return 0;
			if (jp_ch(j, '}')) return 1;
			if (!jp_ch(j, ',')) return 0;
		}
	}
	if (*j->p == '[') {
		j->p++;
		jp_ws(j);
		if (jp_ch(j, ']')) return 1;
		for (;;) {
			if (!jp_skip(j)) return 0;
			if (jp_ch(j, ']')) return 1;
			if (!jp_ch(j, ',')) return 0;
		}
	}
	if (jp_bool(j, &x)) return 1;
	return jp_number(j, &f);
}

static int jp_key(JP *j, char *out, int cap)
{
	if (!jp_string(j, out, cap)) return 0;
	return jp_ch(j, ':');
}

static int jp_array_float(JP *j, float *out, int count)
{
	int i;
	if (!jp_ch(j, '[')) return 0;
	for (i = 0; i < count; i++) {
		if (i && !jp_ch(j, ',')) return 0;
		if (!jp_number(j, &out[i])) return 0;
	}
	return jp_ch(j, ']');
}

static int jp_node(JP *j, UiFormDoc *doc, int win, int parent, int *outIndex);

static int jp_node_type(JP *j, int *outType)
{
	JP scan = *j;
	char key[64];
	if (!jp_ch(&scan, '{')) return 0;
	for (;;) {
		jp_ws(&scan);
		if (jp_ch(&scan, '}')) {
			*outType = UI_FN_LABEL;
			return 1;
		}
		if (!jp_key(&scan, key, sizeof(key))) return 0;
		if (strcmp(key, "type") == 0) {
			char *value = NULL;
			int type;
			if (!jp_string_dyn(&scan, &value)) return 0;
			type = UiForm_TypeFromName(value);
			dn_free(value);
			if (type < 0) return 0;
			*outType = type;
			return 1;
		}
		if (!jp_skip(&scan)) return 0;
		jp_ws(&scan);
		if (jp_ch(&scan, ',')) continue;
	}
}

static int jp_node(JP *j, UiFormDoc *doc, int win, int parent, int *outIndex)
{
	char key[64];
	int idx, type = UI_FN_LABEL;
	int gotType = 0, gotRadius = 0, gotColor = 0, gotBg = 0, gotEcc = 0;
	int gotLogo = 0, gotLogoRatio = 0, gotQrPad = 0;
	int gotChecked = 0, gotRingMax = 0, gotRingWidth = 0;
	if (!jp_node_type(j, &type)) return 0;
	if (!jp_ch(j, '{')) return 0;
	idx = UiDesign_AddNode(doc, win, type, parent, "node", "组件");
	if (idx < 0) return 0;
	*outIndex = idx;
	for (;;) {
		jp_ws(j);
		if (jp_ch(j, '}')) break;
		if (!jp_key(j, key, sizeof(key))) return 0;
		if (strcmp(key, "id") == 0) {
			if (!jp_string_dyn(j, &doc->nodes[idx].id)) return 0;
		} else if (strcmp(key, "name") == 0) {
			if (!jp_string_dyn(j, &doc->nodes[idx].name)) return 0;
		} else if (strcmp(key, "type") == 0) {
			char *value = NULL;
			if (!jp_string_dyn(j, &value)) return 0;
			type = UiForm_TypeFromName(value);
			dn_free(value);
			if (type >= 0) doc->nodes[idx].type = type;
			gotType = 1;
		} else if (strcmp(key, "visible") == 0) jp_bool(j, &doc->nodes[idx].visible);
		else if (strcmp(key, "locked") == 0) jp_bool(j, &doc->nodes[idx].locked);
		else if (strcmp(key, "layout") == 0) {
			if (!jp_ch(j, '{')) return 0;
			for (;;) {
				char lk[48];
				jp_ws(j);
				if (jp_ch(j, '}')) break;
				if (!jp_key(j, lk, sizeof(lk))) return 0;
				if (strcmp(lk, "wMode") == 0) jp_int(j, &doc->nodes[idx].wMode);
				else if (strcmp(lk, "hMode") == 0) jp_int(j, &doc->nodes[idx].hMode);
				else if (strcmp(lk, "w") == 0) jp_number(j, &doc->nodes[idx].w);
				else if (strcmp(lk, "h") == 0) jp_number(j, &doc->nodes[idx].h);
				else if (strcmp(lk, "minW") == 0) jp_number(j, &doc->nodes[idx].minW);
				else if (strcmp(lk, "minH") == 0) jp_number(j, &doc->nodes[idx].minH);
				else if (strcmp(lk, "maxW") == 0) jp_number(j, &doc->nodes[idx].maxW);
				else if (strcmp(lk, "maxH") == 0) jp_number(j, &doc->nodes[idx].maxH);
				else if (strcmp(lk, "grow") == 0) jp_number(j, &doc->nodes[idx].grow);
				else if (strcmp(lk, "align") == 0) jp_int(j, &doc->nodes[idx].align);
				else if (strcmp(lk, "valign") == 0) jp_int(j, &doc->nodes[idx].textVAlign);
				else if (strcmp(lk, "textAlign") == 0) jp_int(j, &doc->nodes[idx].textAlign);
				else if (strcmp(lk, "textVAlign") == 0) jp_int(j, &doc->nodes[idx].textVAlign);
				else if (strcmp(lk, "margin") == 0) jp_array_float(j, doc->nodes[idx].margin, 4);
				else if (strcmp(lk, "padding") == 0) jp_array_float(j, doc->nodes[idx].padding, 4);
				else if (strcmp(lk, "gap") == 0) jp_number(j, &doc->nodes[idx].gap);
				else if (strcmp(lk, "radius") == 0) {
					jp_number(j, &doc->nodes[idx].radius);
					gotRadius = 1;
				}
				else if (strcmp(lk, "x") == 0) jp_number(j, &doc->nodes[idx].x);
				else if (strcmp(lk, "y") == 0) jp_number(j, &doc->nodes[idx].y);
				else if (strcmp(lk, "anchors") == 0) jp_int(j, (int *)&doc->nodes[idx].anchors);
				else if (strcmp(lk, "gridRows") == 0) jp_int(j, &doc->nodes[idx].gridRows);
				else if (strcmp(lk, "gridCols") == 0) jp_int(j, &doc->nodes[idx].gridCols);
				else if (strcmp(lk, "gridRowGap") == 0) jp_number(j, &doc->nodes[idx].gridRowGap);
				else if (strcmp(lk, "gridColGap") == 0) jp_number(j, &doc->nodes[idx].gridColGap);
				else if (strcmp(lk, "gridRow") == 0) jp_int(j, &doc->nodes[idx].gridRow);
				else if (strcmp(lk, "gridCol") == 0) jp_int(j, &doc->nodes[idx].gridCol);
				else if (strcmp(lk, "rowSpan") == 0) jp_int(j, &doc->nodes[idx].rowSpan);
				else if (strcmp(lk, "colSpan") == 0) jp_int(j, &doc->nodes[idx].colSpan);
				else if (strcmp(lk, "gridColTracks") == 0) {
					if (!jp_string_dyn(j, &doc->nodes[idx].gridColTracks)) return 0;
				}
				else if (!jp_skip(j)) return 0;
				jp_ws(j);
				if (jp_ch(j, ',')) continue;
			}
		} else if (strcmp(key, "props") == 0) {
			if (!jp_ch(j, '{')) return 0;
			for (;;) {
				char pk[48];
				jp_ws(j);
				if (jp_ch(j, '}')) break;
				if (!jp_key(j, pk, sizeof(pk))) return 0;
				if (strcmp(pk, "text") == 0) {
					if (!jp_string_dyn(j, &doc->nodes[idx].text)) return 0;
				} else if (strcmp(pk, "hint") == 0) {
					if (!jp_string_dyn(j, &doc->nodes[idx].hint)) return 0;
				} else if (strcmp(pk, "options") == 0) {
					if (!jp_string_dyn(j, &doc->nodes[idx].options)) return 0;
				}
				else if (strcmp(pk, "value") == 0) jp_number(j, &doc->nodes[idx].value);
				else if (strcmp(pk, "checked") == 0) {
					jp_bool(j, &doc->nodes[idx].checked);
					gotChecked = 1;
				}
				else if (strcmp(pk, "enabled") == 0) jp_bool(j, &doc->nodes[idx].enabled);
				else if (strcmp(pk, "selected") == 0) jp_int(j, &doc->nodes[idx].selected);
				else if (strcmp(pk, "radioGroupUid") == 0) {
					int uid = 0;
					jp_int(j, &uid);
					if (uid > 0)
						doc->nodes[idx].radioGroupUid = (unsigned)uid;
				}
				else if (strcmp(pk, "variant") == 0) jp_int(j, &doc->nodes[idx].variant);
				else if (strcmp(pk, "mode") == 0) jp_int(j, &doc->nodes[idx].mode);
				else if (strcmp(pk, "readonly") == 0) jp_bool(j, &doc->nodes[idx].readonly);
				else if (strcmp(pk, "color") == 0) {
					jp_color(j, &doc->nodes[idx].color);
					gotColor = 1;
				} else if (strcmp(pk, "bgColor") == 0) {
					jp_color(j, &doc->nodes[idx].bgColor);
					gotBg = 1;
				} else if (strcmp(pk, "ecc") == 0) {
					jp_int(j, &doc->nodes[idx].ecc);
					gotEcc = 1;
				} else if (strcmp(pk, "src") == 0) {
					if (type == UI_FN_QRCODE) {
						if (!jp_string_dyn(j, &doc->nodes[idx].logoSrc)) return 0;
						gotLogo = 1;
					} else {
						if (!jp_string_dyn(j, &doc->nodes[idx].src)) return 0;
					}
				} else if (strcmp(pk, "tip") == 0) {
					if (!jp_string_dyn(j, &doc->nodes[idx].tip)) return 0;
				} else if (strcmp(pk, "valueMin") == 0) {
					jp_number(j, &doc->nodes[idx].valueMin);
				} else if (strcmp(pk, "valueMax") == 0) {
					jp_number(j, &doc->nodes[idx].valueMax);
				} else if (strcmp(pk, "pageTotal") == 0) {
					jp_int(j, &doc->nodes[idx].pageTotal);
				} else if (strcmp(pk, "pageSize") == 0) {
					jp_int(j, &doc->nodes[idx].pageSize);
				} else if (strcmp(pk, "fit") == 0) {
					jp_int(j, &doc->nodes[idx].fit);
				} else if (strcmp(pk, "syntax") == 0) {
					jp_int(j, &doc->nodes[idx].syntax);
				} else if (strcmp(pk, "tabAnimAxis") == 0) {
					jp_int(j, &doc->nodes[idx].tabAnimAxis);
					if (doc->nodes[idx].tabAnimAxis < 0 ||
					    doc->nodes[idx].tabAnimAxis > UI_TAB_AXIS_VERTICAL)
						doc->nodes[idx].tabAnimAxis = 0;
				} else if (strcmp(pk, "tabAnimFade") == 0) {
					jp_bool(j, &doc->nodes[idx].tabAnimFade);
				} else if (strcmp(pk, "tabAnimReverse") == 0) {
					jp_bool(j, &doc->nodes[idx].tabAnimReverse);
				} else if (strcmp(pk, "tabAnimMs") == 0) {
					jp_number(j, &doc->nodes[idx].tabAnimMs);
					if (doc->nodes[idx].tabAnimMs < 0.0f ||
					    doc->nodes[idx].tabAnimMs > 2000.0f)
						doc->nodes[idx].tabAnimMs = 0.0f;
				} else if (strcmp(pk, "logoRatio") == 0) {
					jp_number(j, &doc->nodes[idx].logoRatio);
					gotLogoRatio = 1;
				} else if (strcmp(pk, "qrPad") == 0) {
					jp_number(j, &doc->nodes[idx].qrPad);
					gotQrPad = 1;
				} else if (strcmp(pk, "ringMax") == 0) {
					jp_number(j, &doc->nodes[idx].ringMax);
					gotRingMax = 1;
				} else if (strcmp(pk, "ringWidth") == 0) {
					jp_number(j, &doc->nodes[idx].ringWidth);
					gotRingWidth = 1;
				}
				else if (!jp_skip(j)) return 0;
				jp_ws(j);
				if (jp_ch(j, ',')) continue;
			}
		} else if (strcmp(key, "onClick") == 0) {
			if (!jp_string_dyn(j, &doc->nodes[idx].onClick)) return 0;
		} else if (strcmp(key, "onChange") == 0) {
			if (!jp_string_dyn(j, &doc->nodes[idx].onChange)) return 0;
		} else if (strcmp(key, "children") == 0) {
			if (!jp_ch(j, '[')) return 0;
			jp_ws(j);
			if (jp_ch(j, ']')) continue;
			for (;;) {
				int child;
				if (!jp_node(j, doc, win, idx, &child)) return 0;
				jp_ws(j);
				if (jp_ch(j, ']')) break;
				if (!jp_ch(j, ',')) return 0;
			}
		} else if (!jp_skip(j)) return 0;
		jp_ws(j);
		if (jp_ch(j, ',')) continue;
	}
	(void)gotType;
	if (!gotRadius)
		doc->nodes[idx].radius = doc->nodes[idx].type == UI_FN_IMAGE ? 6.0f : 8.0f;
	if (doc->nodes[idx].type == UI_FN_QRCODE) {
		if (!gotEcc) doc->nodes[idx].ecc = UI_QR_ECC_M;
		if (doc->nodes[idx].ecc < 0 || doc->nodes[idx].ecc > 3)
			doc->nodes[idx].ecc = UI_QR_ECC_M;
		if (!gotColor) doc->nodes[idx].color = 0xFF000000u;
		if (!gotBg) doc->nodes[idx].bgColor = 0xFFFFFFFFu;
		if (!gotLogo) doc->nodes[idx].logoSrc[0] = 0;
		if (!gotLogoRatio)
			doc->nodes[idx].logoRatio = UI_QR_LOGO_RATIO_DEFAULT;
		if (doc->nodes[idx].logoRatio < 0.0f)
			doc->nodes[idx].logoRatio = 0.0f;
		if (doc->nodes[idx].logoRatio > UI_QR_LOGO_RATIO_MAX)
			doc->nodes[idx].logoRatio = UI_QR_LOGO_RATIO_MAX;
		if (!gotQrPad) doc->nodes[idx].qrPad = UI_QR_PAD_DEFAULT;
		if (doc->nodes[idx].qrPad < 0.0f) doc->nodes[idx].qrPad = 0.0f;
		if (doc->nodes[idx].qrPad > UI_QR_PAD_MAX)
			doc->nodes[idx].qrPad = UI_QR_PAD_MAX;
	}
	if (doc->nodes[idx].type == UI_FN_RINGPROGRESS) {
		if (!gotColor) doc->nodes[idx].color = 0xFF4F6FF3u;
		if (!gotChecked) doc->nodes[idx].checked = 1;
		if (!gotRingMax || doc->nodes[idx].ringMax <= 0.0f)
			doc->nodes[idx].ringMax = 100.0f;
		if (!gotRingWidth) doc->nodes[idx].ringWidth = 14.0f;
		if (doc->nodes[idx].ringWidth < 2.0f) doc->nodes[idx].ringWidth = 2.0f;
		if (doc->nodes[idx].ringWidth > 64.0f) doc->nodes[idx].ringWidth = 64.0f;
	}
	if (doc->nodes[idx].valueMax <= doc->nodes[idx].valueMin)
		doc->nodes[idx].valueMax = doc->nodes[idx].valueMin + 1.0f;
	if (doc->nodes[idx].pageSize < 1) doc->nodes[idx].pageSize = 10;
	return 1;
}

int UiDesign_FromJson(UiFormDoc *doc, const char *text)
{
	JP j;
	char key[64];
	char *keepPath;
	int version = 1;
	if (!doc || !text) return 0;
	/* 撤销/重做靠整文档重建, 磁盘路径不属于 JSON 内容, 必须保留. */
	keepPath = doc->path;
	doc->path = NULL;
	UiDesign_Free(doc);
	UiDesign_Init(doc);
	doc->path = keepPath;
	j.p = text;
	j.end = text + strlen(text);
	if (!jp_ch(&j, '{')) return 0;
	for (;;) {
		jp_ws(&j);
		if (jp_ch(&j, '}')) break;
		if (!jp_key(&j, key, sizeof(key))) return 0;
		if (strcmp(key, "name") == 0) {
			if (!jp_string_dyn(&j, &doc->name)) return 0;
		} else if (strcmp(key, "version") == 0) {
			jp_int(&j, &version);
		} else if (strcmp(key, "groups") == 0) {
			if (!jp_ch(&j, '[')) return 0;
			jp_ws(&j);
			if (jp_ch(&j, ']')) {
				int t = jp_empty_tail(&j);
				if (t == 1) continue;
				if (t == 2) break;
				return 0;
			}
			for (;;) {
				int gi;
				jp_ws(&j);
				if (!jp_ch(&j, '{')) return 0;
				gi = UiDesign_AddGroup(doc, "group", "分组");
				if (gi < 0) return 0;
				for (;;) {
					char gk[48];
					jp_ws(&j);
					if (jp_ch(&j, '}')) break;
					if (!jp_key(&j, gk, sizeof(gk))) return 0;
					if (strcmp(gk, "id") == 0) {
						if (!jp_string_dyn(&j, &doc->groups[gi].id)) return 0;
					} else if (strcmp(gk, "name") == 0) {
						if (!jp_string_dyn(&j, &doc->groups[gi].name)) return 0;
					} else if (strcmp(gk, "outputC") == 0) {
						if (!jp_string_dyn(&j, &doc->groups[gi].outputC)) return 0;
					} else if (strcmp(gk, "outputH") == 0) {
						if (!jp_string_dyn(&j, &doc->groups[gi].outputH)) return 0;
					} else if (strcmp(gk, "symbolPrefix") == 0) {
						if (!jp_string_dyn(&j, &doc->groups[gi].symbolPrefix)) return 0;
					} else if (!jp_skip(&j)) return 0;
					jp_ws(&j);
					if (jp_ch(&j, ',')) continue;
				}
				if (!doc->groups[gi].symbolPrefix[0]) {
					char *symbol = UiDesign_SymbolAlloc(doc->groups[gi].id);
					if (!symbol) return 0;
					dn_free(doc->groups[gi].symbolPrefix);
					doc->groups[gi].symbolPrefix = symbol;
				}
				jp_ws(&j);
				if (jp_ch(&j, ']')) break;
				if (!jp_ch(&j, ',')) return 0;
			}
		} else if (strcmp(key, "radioGroups") == 0) {
				if (!jp_ch(&j, '[')) return 0;
				jp_ws(&j);
				if (jp_ch(&j, ']')) {
					int t = jp_empty_tail(&j);
					if (t == 1) continue;
					if (t == 2) break;
					return 0;
				}
				for (;;) {
					UiFormRadioGroup *rg;
					int gi;
					jp_ws(&j);
					if (!jp_ch(&j, '{')) return 0;
					if (!dn_reserve((void **)&doc->radioGroups,
						&doc->radioGroupCap, doc->radioGroupCount + 1,
						sizeof(UiFormRadioGroup))) return 0;
					gi = doc->radioGroupCount++;
					rg = &doc->radioGroups[gi];
					memset(rg, 0, sizeof(*rg));
					rg->owner = -1;
					rg->enabled = 1;
					if (!UiDesign_SetString(&rg->id, "") ||
					    !UiDesign_SetString(&rg->name, "") ||
					    !UiDesign_SetString(&rg->selectedRadioId, "") ||
					    !UiDesign_SetString(&rg->onChange, "")) {
						dn_free_radio_group_strings(rg);
						doc->radioGroupCount--;
						return 0;
					}
					for (;;) {
						char rk[48];
						jp_ws(&j);
						if (jp_ch(&j, '}')) break;
						if (!jp_key(&j, rk, sizeof(rk))) return 0;
						if (strcmp(rk, "uid") == 0) {
							int v = 0;
							jp_int(&j, &v);
							if (v > 0) rg->uid = (unsigned)v;
						} else if (strcmp(rk, "owner") == 0) {
							jp_int(&j, &rg->owner);
						} else if (strcmp(rk, "id") == 0) {
							if (!jp_string_dyn(&j, &rg->id)) return 0;
						} else if (strcmp(rk, "name") == 0) {
							if (!jp_string_dyn(&j, &rg->name)) return 0;
						} else if (strcmp(rk, "enabled") == 0) {
							jp_bool(&j, &rg->enabled);
						} else if (strcmp(rk, "selectedRadioId") == 0) {
							if (!jp_string_dyn(&j, &rg->selectedRadioId)) return 0;
						} else if (strcmp(rk, "onChange") == 0) {
							if (!jp_string_dyn(&j, &rg->onChange)) return 0;
						} else if (!jp_skip(&j)) return 0;
						jp_ws(&j);
						if (jp_ch(&j, ',')) continue;
					}
					jp_ws(&j);
					if (jp_ch(&j, ']')) break;
					if (!jp_ch(&j, ',')) return 0;
				}
			} else if (strcmp(key, "views") == 0) {
			if (!jp_ch(&j, '[')) return 0;
			jp_ws(&j);
			if (jp_ch(&j, ']')) {
				int t = jp_empty_tail(&j);
				if (t == 1) continue;
				if (t == 2) break;
				return 0;
			}
			for (;;) {
				int vi, gi = -1;
				char *group = NULL;
				UiFormView *v;
				jp_ws(&j);
				if (!jp_ch(&j, '{')) return 0;
				vi = UiDesign_AddView(doc, "view", "视图");
				if (vi < 0) return 0;
				v = UiDesign_View(doc, vi);
				for (;;) {
					char vk[48];
					jp_ws(&j);
					if (jp_ch(&j, '}')) break;
					if (!jp_key(&j, vk, sizeof(vk))) return 0;
					if (strcmp(vk, "id") == 0) {
						if (!jp_string_dyn(&j, &v->id)) return 0;
					} else if (strcmp(vk, "name") == 0) {
						if (!jp_string_dyn(&j, &v->name)) return 0;
					} else if (strcmp(vk, "width") == 0) jp_number(&j, &v->w);
					else if (strcmp(vk, "height") == 0) jp_number(&j, &v->h);
					else if (strcmp(vk, "group") == 0) {
						jp_ws(&j);
						if (j.p < j.end && *j.p == '"') {
							if (!jp_string_dyn(&j, &group)) return 0;
							gi = UiDesign_FindGroup(doc, group);
							dn_free(group);
							group = NULL;
						} else if (!jp_skip(&j)) return 0;
					} else if (strcmp(vk, "root") == 0) {
						int root = -1;
						jp_ws(&j);
						if (j.p < j.end && *j.p == 'n') {
							jp_skip(&j);
							root = -1;
						} else if (jp_node(&j, doc, vi, -1, &root)) {
							v->root = root;
						}
					} else if (!jp_skip(&j)) return 0;
					jp_ws(&j);
					if (jp_ch(&j, ',')) continue;
				}
				v->group = gi;
				jp_ws(&j);
				if (jp_ch(&j, ']')) break;
				if (!jp_ch(&j, ',')) return 0;
			}
		} else if (strcmp(key, "hosts") == 0) {
			if (!jp_ch(&j, '[')) return 0;
			jp_ws(&j);
			if (jp_ch(&j, ']')) {
				int t = jp_empty_tail(&j);
				if (t == 1) continue;
				if (t == 2) break;
				return 0;
			}
			for (;;) {
				int hi, gi = -1, vi = -1;
				char *group = NULL;
				char *viewId = NULL;
				UiFormHost *w;
				jp_ws(&j);
				if (!jp_ch(&j, '{')) return 0;
				hi = UiDesign_AddHost(doc, "host", "宿主", UI_FH_WINDOW, -1);
				if (hi < 0) return 0;
				w = UiDesign_Host(doc, hi);
				for (;;) {
					char hk[48];
					jp_ws(&j);
					if (jp_ch(&j, '}')) break;
					if (!jp_key(&j, hk, sizeof(hk))) return 0;
					if (strcmp(hk, "id") == 0) {
						if (!jp_string_dyn(&j, &w->id)) return 0;
					} else if (strcmp(hk, "name") == 0) {
						if (!jp_string_dyn(&j, &w->name)) return 0;
					} else if (strcmp(hk, "title") == 0) {
						if (!jp_string_dyn(&j, &w->title)) return 0;
					} else if (strcmp(hk, "kind") == 0) jp_int(&j, &w->kind);
					else if (strcmp(hk, "group") == 0) {
						jp_ws(&j);
						if (j.p < j.end && *j.p == '"') {
							if (!jp_string_dyn(&j, &group)) return 0;
							gi = UiDesign_FindGroup(doc, group);
							dn_free(group);
							group = NULL;
						} else if (!jp_skip(&j)) return 0;
					} else if (strcmp(hk, "view") == 0) {
						jp_ws(&j);
						if (j.p < j.end && *j.p == '"') {
							if (!jp_string_dyn(&j, &viewId)) return 0;
							vi = UiDesign_FindView(doc, viewId);
							dn_free(viewId);
							viewId = NULL;
						} else if (!jp_skip(&j)) return 0;
					} else if (strcmp(hk, "width") == 0) jp_number(&j, &w->w);
					else if (strcmp(hk, "height") == 0) jp_number(&j, &w->h);
					else if (strcmp(hk, "minWidth") == 0) jp_number(&j, &w->minW);
					else if (strcmp(hk, "minHeight") == 0) jp_number(&j, &w->minH);
					else if (strcmp(hk, "theme") == 0) jp_int(&j, &w->theme);
					else if (!jp_skip(&j)) return 0;
					jp_ws(&j);
					if (jp_ch(&j, ',')) continue;
				}
				w->group = gi;
				w->view = vi;
				if (w->kind < UI_FH_WINDOW || w->kind > UI_FH_PANEL)
					w->kind = UI_FH_WINDOW;
				jp_ws(&j);
				if (jp_ch(&j, ']')) break;
				if (!jp_ch(&j, ',')) return 0;
			}
		} else if (strcmp(key, "windows") == 0) {
			/* v1 迁移: 每个窗口生成一个同名视图 + 宿主. */
			if (!jp_ch(&j, '[')) return 0;
			jp_ws(&j);
			if (jp_ch(&j, ']')) {
				int t = jp_empty_tail(&j);
				if (t == 1) continue;
				if (t == 2) break;
				return 0;
			}
			for (;;) {
				int vi, wi, gi = -1;
				char *group = NULL;
				UiFormView *v;
				UiFormHost *w;
				jp_ws(&j);
				if (!jp_ch(&j, '{')) return 0;
				vi = UiDesign_AddView(doc, "view", "视图");
				wi = UiDesign_AddHost(doc, "window", "窗口", UI_FH_WINDOW, -1);
				if (vi < 0 || wi < 0) return 0;
				v = UiDesign_View(doc, vi);
				w = UiDesign_Host(doc, wi);
				w->view = vi;
				for (;;) {
					char wk[48];
					jp_ws(&j);
					if (jp_ch(&j, '}')) break;
					if (!jp_key(&j, wk, sizeof(wk))) return 0;
					if (strcmp(wk, "id") == 0) {
						if (!jp_string_dyn(&j, &v->id) ||
						    !UiDesign_SetString(&w->id, v->id)) return 0;
					} else if (strcmp(wk, "name") == 0) {
						if (!jp_string_dyn(&j, &v->name) ||
						    !UiDesign_SetString(&w->name, v->name)) return 0;
					} else if (strcmp(wk, "title") == 0) {
						if (!jp_string_dyn(&j, &w->title)) return 0;
					} else if (strcmp(wk, "kind") == 0) jp_int(&j, &w->kind);
					else if (strcmp(wk, "group") == 0) {
						jp_ws(&j);
						if (j.p < j.end && *j.p == '"') {
							if (!jp_string_dyn(&j, &group)) return 0;
							gi = UiDesign_FindGroup(doc, group);
							dn_free(group);
							group = NULL;
						} else if (!jp_skip(&j)) return 0;
					} else if (strcmp(wk, "width") == 0) {
						jp_number(&j, &w->w);
						v->w = w->w;
					} else if (strcmp(wk, "height") == 0) {
						jp_number(&j, &w->h);
						v->h = w->h;
					} else if (strcmp(wk, "minWidth") == 0) jp_number(&j, &w->minW);
					else if (strcmp(wk, "minHeight") == 0) jp_number(&j, &w->minH);
					else if (strcmp(wk, "theme") == 0) jp_int(&j, &w->theme);
					else if (strcmp(wk, "root") == 0) {
						int root = -1;
						jp_ws(&j);
						if (j.p < j.end && *j.p == 'n') {
							jp_skip(&j);
							root = -1;
						} else if (jp_node(&j, doc, vi, -1, &root)) {
							v->root = root;
						}
					} else if (!jp_skip(&j)) return 0;
					jp_ws(&j);
					if (jp_ch(&j, ',')) continue;
				}
				v->group = gi;
				w->group = gi;
				w->kind = w->kind == 1 ? UI_FH_DIALOG : UI_FH_WINDOW;
				if (v->id[0] == 0) {
					if (!UiDesign_SetString(&v->id, w->id)) return 0;
				}
				jp_ws(&j);
				if (jp_ch(&j, ']')) break;
				if (!jp_ch(&j, ',')) return 0;
			}
		} else if (!jp_skip(&j)) return 0;
		jp_ws(&j);
		if (jp_ch(&j, ',')) continue;
	}
	if (version != 4) return 0;
	/* RadioGroup 表校验: 丢弃无效 owner, 补齐 id/uid, 再校验节点引用. */
	for (int gi = doc->radioGroupCount - 1; gi >= 0; gi--) {
		UiFormRadioGroup *rg = &doc->radioGroups[gi];
		int k;
		if (rg->owner >= 0 && rg->owner < doc->viewCount) continue;
		dn_free_radio_group_strings(rg);
		for (k = gi + 1; k < doc->radioGroupCount; k++)
			doc->radioGroups[k - 1] = doc->radioGroups[k];
		doc->radioGroupCount--;
	}
	for (int gi = 0; gi < doc->radioGroupCount; gi++) {
		UiFormRadioGroup *rg = &doc->radioGroups[gi];
		unsigned uid;
		if (dn_group_id_taken(doc, rg->owner, rg->id, gi)) {
			char *id = dn_group_unique_id(doc, rg->owner, rg->id, gi);
			if (!id) return 0;
			dn_free(rg->id);
			rg->id = id;
		}
		if (rg->uid == 0 || UiDesign_RadioGroupFind(doc, rg->uid) != gi) {
			uid = doc->nextRadioGroupUid ? doc->nextRadioGroupUid : 1;
			while (UiDesign_RadioGroupFind(doc, uid) >= 0) uid++;
			rg->uid = uid;
		}
		if (doc->nextRadioGroupUid <= rg->uid)
			doc->nextRadioGroupUid = rg->uid + 1;
	}
	for (int ni = 0; ni < doc->nodeCount; ni++) {
		UiFormNode *n = &doc->nodes[ni];
		int gi;
		if (n->type != UI_FN_RADIO) {
			n->radioGroupUid = 0;
			continue;
		}
		if (!n->radioGroupUid) continue;
		gi = UiDesign_RadioGroupFind(doc, n->radioGroupUid);
		if (gi < 0 || doc->radioGroups[gi].owner != n->owner)
			n->radioGroupUid = 0;
	}
	for (int gi = 0; gi < doc->radioGroupCount; gi++)
		UiDesign_RadioGroupNormalize(doc, gi);
	for (int ni = 0; ni < doc->nodeCount; ni++) {
		if (doc->nodes[ni].type == UI_FN_TABS)
			UiDesign_TabsNormalize(doc, ni);
	}
	doc->dirty = 0;
	return 1;
}

/* atof 的 0CRT 替代 */
double atof_local(const char *s)
{
	int sign = 1;
	double v = 0, f = 0, div = 1;
	int e = 0, esign = 1;
	if (!s) return 0;
	while (*s == ' ' || *s == '\t') s++;
	if (*s == '-') { sign = -1; s++; }
	else if (*s == '+') s++;
	while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
	if (*s == '.') {
		s++;
		while (*s >= '0' && *s <= '9') { f = f * 10 + (*s - '0'); div *= 10; s++; }
	}
	v += f / div;
	if (*s == 'e' || *s == 'E') {
		s++;
		if (*s == '-') { esign = -1; s++; }
		else if (*s == '+') s++;
		while (*s >= '0' && *s <= '9') { e = e * 10 + (*s - '0'); s++; }
		while (e-- > 0) { if (esign > 0) v *= 10; else v /= 10; }
	}
	return sign * v;
}
