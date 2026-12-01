#include "ui/ui_code_completion.h"
#include <string.h>
#include <limits.h>

#define CC_MAX UI_CODE_COMPLETION_MAX
#define CC_ROW_H 26.0f
#define CC_VISIBLE UI_CODE_COMPLETION_VISIBLE
#define CC_DELAY_MS 120.0

static int cc_ident_start(wchar_t c)
{
	return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || c == L'_';
}

static int cc_ident_char(wchar_t c)
{
	return cc_ident_start(c) || (c >= L'0' && c <= L'9');
}

static wchar_t cc_lower(wchar_t c)
{
	return c >= L'A' && c <= L'Z' ? (wchar_t)(c + ('a' - 'A')) : c;
}

static int cc_equal(const wchar_t *a, const wchar_t *b)
{
	while (*a && *b && cc_lower(*a) == cc_lower(*b)) { a++; b++; }
	return cc_lower(*a) == cc_lower(*b);
}

static int cc_match(const wchar_t *name, const wchar_t *prefix, int *rank)
{
	int i = 0;
	while (name[i] && prefix[i] && cc_lower(name[i]) == cc_lower(prefix[i])) i++;
	if (!prefix[i]) { *rank = name[i] ? 1 : 0; return 1; }
	if (!name[i]) return 0;
	for (i = 0; name[i]; i++)
		if (cc_lower(name[i]) == cc_lower(prefix[0])) {
			int j = 0;
			while (prefix[j] && name[i + j] &&
				cc_lower(prefix[j]) == cc_lower(name[i + j])) j++;
			if (!prefix[j]) { *rank = 2; return 1; }
		}
	return 0;
}

static wchar_t *cc_dup(const wchar_t *s)
{
	int n = s ? (int)lstrlenW(s) : 0;
	wchar_t *p;
	if (n <= 0 || n == INT_MAX) return NULL;
	p = (wchar_t *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)(n + 1) * sizeof(wchar_t));
	if (p) {
		if (n > 0) memcpy(p, s, (SIZE_T)n * sizeof(wchar_t));
		p[n] = 0;
	}
	return p;
}

static const char *cc_utf8(const wchar_t *s, char **cache, int *cap)
{
	int n;
	if (!s) return "";
	if (!*s) return "";
	n = WideCharToMultiByte(CP_UTF8, 0, s, -1, NULL, 0, NULL, NULL);
	if (n <= 0) return "";
	if (!*cache || *cap < n) {
		char *p = *cache
			? (char *)HeapReAlloc(GetProcessHeap(), 0, *cache, (SIZE_T)n)
			: (char *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)n);
		if (!p) return "";
		*cache = p;
		*cap = n;
	}
	if (!WideCharToMultiByte(CP_UTF8, 0, s, -1, *cache, *cap, NULL, NULL))
		return "";
	return *cache;
}

static void cc_clear_items(UiCodeCompletion *cc)
{
	int i;
	for (i = 0; i < CC_MAX; i++) {
		if (cc->name[i]) HeapFree(GetProcessHeap(), 0, cc->name[i]);
		if (cc->signature[i]) HeapFree(GetProcessHeap(), 0, cc->signature[i]);
		cc->name[i] = cc->signature[i] = NULL;
	}
	ZeroMemory(cc->items, sizeof(cc->items));
	cc->count = 0;
	cc->selected = cc->scroll = 0;
}

void UiCodeCompletion_Init(UiCodeCompletion *cc, UiId id)
{
	if (!cc) return;
	ZeroMemory(cc, sizeof(*cc));
	cc->id = id;
	cc->popupId = Ui_Id("cui.code-completion", (int)(id & 0x7fffffff),
		(int)(id >> 32));
	cc->selected = -1;
	cc->pressedRow = -1;
}

void UiCodeCompletion_Shutdown(UiCodeCompletion *cc)
{
	if (!cc) return;
	cc_clear_items(cc);
	if (cc->drawName) HeapFree(GetProcessHeap(), 0, cc->drawName);
	if (cc->drawSig) HeapFree(GetProcessHeap(), 0, cc->drawSig);
	ZeroMemory(cc, sizeof(*cc));
}

void UiCodeCompletion_Attach(UiCodeCompletion *cc, UiPopupManager *pm,
	UiCodeProviderFn provider, void *user)
{
	if (!cc) return;
	UiCodeCompletion_Detach(cc);
	cc->pm = pm;
	cc->provider = provider;
	cc->user = user;
}

void UiCodeCompletion_Detach(UiCodeCompletion *cc)
{
	if (!cc) return;
	cc->pm = NULL;
	cc->provider = NULL;
	cc->user = NULL;
	cc->pending = cc->open = cc->force = 0;
	cc_clear_items(cc);
}

int UiCodeCompletion_Open(const UiCodeCompletion *cc)
{
	return cc && cc->open;
}

int UiCodeCompletion_Count(const UiCodeCompletion *cc)
{
	return cc ? cc->count : 0;
}

const wchar_t *UiCodeCompletion_Name(const UiCodeCompletion *cc, int index)
{
	return cc && index >= 0 && index < cc->count ? cc->name[index] : NULL;
}

void UiCodeCompletion_Dismiss(UiCodeCompletion *cc, UiContext *ui)
{
	if (!cc) return;
	if (cc->open && cc->pm && UiPopupManager_IsOpen(cc->pm, cc->popupId))
		UiPopupManager_Close(cc->pm, ui);
	cc->pending = cc->force = cc->open = 0;
	cc->pressedRow = -1;
	cc->deadline = 0.0;
}

void UiCodeCompletion_Ime(UiCodeCompletion *cc)
{
	UiCodeCompletion_Dismiss(cc, NULL);
}

static int cc_context_allowed(const UiCodeEdit *ce, int caret)
{
	const wchar_t *s = ce->ta.text;
	int i = 0, block = 0, lineStart = 0;
	wchar_t quote = 0;
	if (!s || caret < 0 || caret > ce->ta.len) return 0;
	while (i < caret) {
		if (block == 1) {
			if (s[i] == L'*' && i + 1 < caret && s[i + 1] == L'/') {
				block = 0;
				i += 2;
				continue;
			}
			i++;
			continue;
		}
		if (block == 2) {
			if (s[i] == L'\n') {
				block = 0;
				lineStart = i + 1;
			}
			i++;
			continue;
		}
		if (quote) {
			if (s[i] == L'\\') { i += i + 1 < caret ? 2 : 1; continue; }
			if (s[i] == quote) quote = 0;
			else if (s[i] == L'\n') {
				quote = 0;
				lineStart = i + 1;
			}
			i++;
			continue;
		}
		if (s[i] == L'\n') {
			lineStart = i + 1;
			i++;
			continue;
		}
		if (s[i] == L'/' && i + 1 < caret && s[i + 1] == L'/') {
			block = 2;
			i += 2;
			continue;
		}
		if (s[i] == L'/' && i + 1 < caret && s[i + 1] == L'*') {
			block = 1;
			i += 2;
			continue;
		}
		if (s[i] == L'"' || s[i] == L'\'') quote = s[i];
		i++;
	}
	if (block || quote) return 0;
	while (lineStart < caret && (s[lineStart] == L' ' || s[lineStart] == L'\t')) lineStart++;
	return s[lineStart] != L'#';
}

static int cc_prefix(UiCodeCompletion *cc, UiCodeEdit *ce, int force, double nowMs)
{
	int caret = ce->ta.caret;
	int a = caret, b = caret;
	if (!ce->ta.text || !cc_context_allowed(ce, caret)) {
		UiCodeCompletion_Dismiss(cc, NULL);
		return 0;
	}
	while (a > 0 && cc_ident_char(ce->ta.text[a - 1])) a--;
	while (b < ce->ta.len && cc_ident_char(ce->ta.text[b])) b++;
	cc->prefixStart = a;
	cc->prefixEnd = b;
	cc->caret = caret;
	cc->revision = UiCodeEdit_TextRevision(ce);
	cc->pending = force || caret - a >= 2;
	cc->force = force;
	if (!cc->pending) {
		UiCodeCompletion_Dismiss(cc, NULL);
		return 0;
	}
	cc->deadline = force ? nowMs : nowMs + CC_DELAY_MS;
	return 1;
}

static int cc_candidate_cmp(const UiCodeCandidate *a, const UiCodeCandidate *b,
	int ar, int br)
{
	if (ar != br) return ar - br;
	if (a->kind != b->kind) return a->kind - b->kind;
	return 0;
}

static int cc_query(UiCodeCompletion *cc, UiContext *ui, UiCodeEdit *ce)
{
	const UiCodeCandidate *src[CC_MAX];
	wchar_t prefix[256];
	const char *text;
	UiCodeCandidate sorted[CC_MAX];
	int ranks[CC_MAX], i, j, k, n, len, plen;
	if (!cc->provider || !ce->ta.text ||
	    (cc->pm && cc->pm->openId && !UiPopupManager_IsOpen(cc->pm, cc->popupId)))
		return 0;
	len = cc->caret - cc->prefixStart;
	plen = len < 255 ? len : 255;
	if (plen > 0) memcpy(prefix, ce->ta.text + cc->prefixStart,
		(SIZE_T)plen * sizeof(wchar_t));
	prefix[plen] = 0;
	n = cc->provider(cc->user, ce, prefix, cc->caret, src, CC_MAX);
	if (n <= 0) return 0;
	if (n > CC_MAX) n = CC_MAX;
	cc_clear_items(cc);
	j = 0;
	for (i = 0; i < n; i++) {
		int rank, duplicate = 0, k;
		if (!src[i] || !src[i]->name) continue;
		if (!cc_match(src[i]->name, prefix, &rank)) continue;
		for (k = 0; k < j; k++) if (cc_equal(sorted[k].name, src[i]->name)) {
			duplicate = 1;
			break;
		}
		if (duplicate) continue;
		cc->name[j] = cc_dup(src[i]->name);
		if (!cc->name[j]) { cc_clear_items(cc); return 0; }
		cc->signature[j] = src[i]->signature ? cc_dup(src[i]->signature) : NULL;
		if (src[i]->signature && !cc->signature[j]) { cc_clear_items(cc); return 0; }
		sorted[j] = *src[i];
		sorted[j].name = cc->name[j];
		sorted[j].signature = cc->signature[j];
		ranks[j++] = rank;
	}
	for (i = 1; i < j; i++) {
		UiCodeCandidate item = sorted[i];
		int rank = ranks[i];
		k = i - 1;		while (k >= 0 && cc_candidate_cmp(&sorted[k], &item, ranks[k], rank) > 0) {
			sorted[k + 1] = sorted[k];
			ranks[k + 1] = ranks[k];
			k--;
		}
		sorted[k + 1] = item;
		ranks[k + 1] = rank;
	}
	for (i = 0; i < j; i++) {
		cc->items[i] = sorted[i];
		cc->name[i] = sorted[i].name;
		cc->signature[i] = sorted[i].signature;
	}
	cc->count = j;
	cc->selected = j > 0 ? 0 : -1;
	if (!j) return 0;
	if (cc->pm) {
		UiRect caretRc;
		float w = 320.0f, h;
		text = cc_utf8(cc->name[0], &cc->drawName, &cc->drawNameCap);
		if (ui && ui->gfx && ui->theme) {
			float tw = Gfx_TextWidth(ui->gfx, ui->theme->fSmall, text);
			if (cc->signature[0] && *cc->signature[0]) {
				const char *sig = cc_utf8(cc->signature[0], &cc->drawSig, &cc->drawSigCap);
				float sw = Gfx_TextWidth(ui->gfx, ui->theme->fSmall, sig);
				if (sw > tw) tw = sw;
			}
			if (tw > 460.0f) tw = 460.0f;
			if (tw + 28.0f > w) w = tw + 28.0f;
		}
		h = (float)(j < CC_VISIBLE ? j : CC_VISIBLE) * CC_ROW_H + 8.0f;
		if (UiCodeEdit_CaretRect(ce, &caretRc))
			cc->popup = UiPopup_Place(ui, Ui_Rect(caretRc.x, caretRc.y,
				caretRc.w, caretRc.h), w, h, UI_POPUP_BELOW,
				UI_POPUP_ALIGN_START, 3.0f);
		else
			cc->popup = UiPopup_Place(ui, Ui_Rect(0.0f, 0.0f, 0.0f, 0.0f),
				w, h, UI_POPUP_BELOW, UI_POPUP_ALIGN_START, 3.0f);
		UiPopupManager_Open(cc->pm, ui, cc->popupId, ce->ta.id, 0);
	}
	cc->open = 1;
	cc->pending = cc->force = 0;
	return 1;
}

void UiCodeCompletion_Frame(UiCodeCompletion *cc, UiContext *ui,
	UiCodeEdit *ce, double nowMs)
{
	if (!cc || !ui || !ce) return;
	if (cc->open && cc->pm && !UiPopupManager_IsOpen(cc->pm, cc->popupId))
		UiCodeCompletion_Dismiss(cc, ui);
	if (!cc->provider || ui->focusId != ce->ta.id || ce->ta.readonly ||
	    ce->ta.imeEdit.len > 0) {
		UiCodeCompletion_Dismiss(cc, ui);
		return;
	}
	if (cc->open || cc->pending) {
		if (cc->revision != UiCodeEdit_TextRevision(ce) || cc->caret != ce->ta.caret) {
			UiCodeCompletion_Dismiss(cc, ui);
			cc_prefix(cc, ce, 0, nowMs);
		}
	}
	if (cc->pending && (cc->force || nowMs >= cc->deadline))
		cc_query(cc, ui, ce);
}

void UiCodeCompletion_Request(UiCodeCompletion *cc, UiContext *ui,
	UiCodeEdit *ce, double nowMs)
{
	if (!cc || !ui || !ce || !cc->provider || ce->ta.readonly ||
	    ce->ta.imeEdit.len > 0) return;
	UiCodeCompletion_Dismiss(cc, ui);
	if (cc_prefix(cc, ce, 1, nowMs)) cc_query(cc, ui, ce);
}

int UiCodeCompletion_Key(UiCodeCompletion *cc, UiContext *ui,
	UiCodeEdit *ce, UINT vk, int shift, double nowMs)
{
	int visible, page;
	if (!cc || !ui || !ce || !cc->provider) return 0;
	if (GetKeyState(VK_CONTROL) < 0 && vk == VK_SPACE) {
		UiCodeCompletion_Request(cc, ui, ce, nowMs);
		return 1;
	}
	if (!cc->open) return 0;
	if (vk == VK_ESCAPE) { UiCodeCompletion_Dismiss(cc, ui); return 1; }
	if (vk == VK_RETURN && !shift) {
		if (cc->selected >= 0)
			UiCodeEdit_ReplaceRangeCompletion(ce, cc->prefixStart,
				cc->prefixEnd - cc->prefixStart, cc->name[cc->selected],
				cc->prefixStart + (int)lstrlenW(cc->name[cc->selected]));
		UiCodeCompletion_Dismiss(cc, ui);
		return 1;
	}
	if (vk == VK_TAB && !shift) {
		if (cc->selected >= 0)
			UiCodeEdit_ReplaceRangeCompletion(ce, cc->prefixStart,
				cc->prefixEnd - cc->prefixStart, cc->name[cc->selected],
				cc->prefixStart + (int)lstrlenW(cc->name[cc->selected]));
		UiCodeCompletion_Dismiss(cc, ui);
		return 1;
	}
	visible = cc->count < CC_VISIBLE ? cc->count : CC_VISIBLE;
	page = visible > 1 ? visible - 1 : 1;
	if (vk == VK_DOWN && cc->selected + 1 < cc->count) cc->selected++;
	else if (vk == VK_UP && cc->selected > 0) cc->selected--;
	else if (vk == VK_NEXT && cc->selected < cc->count) cc->selected += page;
	else if (vk == VK_PRIOR && cc->selected >= 0) cc->selected -= page;
	else if (vk == VK_HOME) cc->selected = 0;
	else if (vk == VK_END) cc->selected = cc->count - 1;
	else if (vk == VK_LEFT || vk == VK_RIGHT || vk == 'Z' || vk == 'Y') {
		UiCodeCompletion_Dismiss(cc, ui);
		return 0;
	} else return 0;
	if (cc->selected >= cc->count) cc->selected = cc->count - 1;
	if (cc->selected < 0) cc->selected = 0;
	if (cc->selected < cc->scroll) cc->scroll = cc->selected;
	if (cc->selected >= cc->scroll + visible) cc->scroll = cc->selected - visible + 1;
	if (ui->hwnd) InvalidateRect(ui->hwnd, NULL, FALSE);
	return 1;
}

int UiCodeCompletion_Char(UiCodeCompletion *cc, UiContext *ui,
	UiCodeEdit *ce, wchar_t ch, double nowMs)
{
	if (!cc || !ui || !ce || !cc->provider) return 0;
	if (ce->ta.readonly || ce->ta.imeEdit.len > 0 || !cc_ident_char(ch)) {
		UiCodeCompletion_Dismiss(cc, ui);
		return 0;
	}
	cc_prefix(cc, ce, 0, nowMs);
	return 0;
}

static int cc_row_at(const UiCodeCompletion *cc, float x, float y)
{
	int i;
	for (i = 0; i < CC_VISIBLE; i++)
		if (Ui_RectContains(cc->rows[i], x, y)) return cc->scroll + i;
	return -1;
}

int UiCodeCompletion_MouseDown(UiCodeCompletion *cc, UiContext *ui)
{
	int row;
	if (!cc || !cc->open || !ui) return 0;
	row = cc_row_at(cc, ui->mouseX, ui->mouseY);
	if (row < 0 || row >= cc->count) return 0;
	if (row != cc->selected) {
		cc->selected = row;
		cc->pressedRow = row;
		if (ui->hwnd) InvalidateRect(ui->hwnd, NULL, FALSE);
	} else cc->pressedRow = row;
	return 1;
}

void UiCodeCompletion_Hover(UiCodeCompletion *cc, UiContext *ui)
{
	int row;
	if (!cc || !cc->open || !ui) return;
	row = cc_row_at(cc, ui->mouseX, ui->mouseY);
	if (row >= 0 && row < cc->count && row != cc->selected) {
		cc->selected = row;
		if (ui->hwnd) InvalidateRect(ui->hwnd, NULL, FALSE);
	}
}

int UiCodeCompletion_MouseUp(UiCodeCompletion *cc, UiContext *ui,
	UiCodeEdit *ce)
{
	int row;
	if (!cc || !cc->open || !ui || !ce) return 0;
	row = cc_row_at(cc, ui->mouseX, ui->mouseY);
	if (row < 0 || row >= cc->count || row != cc->pressedRow) return 0;
	UiCodeEdit_ReplaceRangeCompletion(ce, cc->prefixStart,
		cc->prefixEnd - cc->prefixStart, cc->name[row],
		cc->prefixStart + (int)lstrlenW(cc->name[row]));
	cc->pressedRow = -1;
	UiCodeCompletion_Dismiss(cc, ui);
	return 1;
}

int UiCodeCompletion_Wheel(UiCodeCompletion *cc, UiContext *ui, float delta)
{
	int visible, old;
	if (!cc || !cc->open || !ui || !Ui_RectContains(cc->popup, ui->mouseX, ui->mouseY))
		return 0;
	visible = cc->count < CC_VISIBLE ? cc->count : CC_VISIBLE;
	old = cc->scroll;
	if (delta > 0.0f) cc->scroll -= 1;
	else if (delta < 0.0f) cc->scroll += 1;
	if (cc->scroll < 0) cc->scroll = 0;
	if (cc->scroll > cc->count - visible) cc->scroll = cc->count - visible;
	if (cc->scroll != old && ui->hwnd) InvalidateRect(ui->hwnd, NULL, FALSE);
	return 1;
}

void UiCodeCompletion_Draw(UiCodeCompletion *cc, UiContext *ui)
{
	UiTheme *t;
	int i, visible;
	if (!cc || !ui || !cc->open || !ui->theme || !ui->gfx ||
	    !cc->pm || !UiPopupManager_IsOpen(cc->pm, cc->popupId)) return;
	t = ui->theme;
	visible = cc->count < CC_VISIBLE ? cc->count : CC_VISIBLE;
	if (cc->selected < cc->scroll) cc->scroll = cc->selected;
	if (cc->selected >= cc->scroll + visible)
		cc->scroll = cc->selected - visible + 1;
	if (cc->scroll < 0) cc->scroll = 0;
	if (cc->scroll > cc->count - visible) cc->scroll = cc->count - visible;
	UiPopupManager_SetVisualRect(cc->pm, cc->popup);
	UiPopupManager_BeginDraw(cc->pm, ui);
	Ui_PushLayer(ui, UI_Z_OVERLAY);
	Gfx_PushClip(ui->gfx, cc->popup);
	Gfx_FillRoundRect(ui->gfx, cc->popup, t->toastRadius, t->toastBg);
	Gfx_StrokeRoundRect(ui->gfx, cc->popup, t->toastRadius, t->toastBorder, 1.0f);
	for (i = 0; i < visible; i++) {
		int index = cc->scroll + i;
		UiId id = Ui_IdIndex("cui.code-completion.row", (int)cc->id, 0, index);
		UiRect row = Ui_Rect(cc->popup.x + 4.0f, cc->popup.y + 4.0f +
			(float)i * CC_ROW_H, cc->popup.w - 8.0f, CC_ROW_H);
		UiRect nameRc, sigRc;
		cc->rows[i] = row;
		Ui_StateInstant(ui, id, row, 1);
		if (index == cc->selected) {
			Gfx_FillRoundRect(ui->gfx, row, 4.0f, t->primary.soft);
			Gfx_StrokeRoundRect(ui->gfx, row, 4.0f, t->primary.base, 1.0f);
		}
		nameRc = Ui_Rect(row.x + 8.0f, row.y, row.w * 0.45f, row.h);
		sigRc = Ui_Rect(nameRc.x + nameRc.w, row.y, row.x + row.w - 8.0f -
			(nameRc.x + nameRc.w), row.h);
		Gfx_Text(ui->gfx, t->fSmall,
			cc_utf8(cc->name[index], &cc->drawName, &cc->drawNameCap), nameRc,
			index == cc->selected ? t->primary.base : t->toastText,
			GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
		if (cc->signature[index])
			Gfx_Text(ui->gfx, t->fSmall,
				cc_utf8(cc->signature[index], &cc->drawSig, &cc->drawSigCap),
				sigRc, index == cc->selected ? t->text2 : t->text3,
				GFX_TEXT_VCENTER | GFX_TEXT_ELLIPSIS);
	}
	Gfx_PopClip(ui->gfx);
	Ui_PopLayer(ui);
	UiPopupManager_EndDraw(cc->pm, ui);
}
