#include "ui/ui_code_edit.h"
#include <windows.h>
#include <string.h>
#include <limits.h>

#define CODE_PAD_MIN 40.0f
#define CODE_GUTTER_L 8.0f
#define CODE_GUTTER_R 12.0f
/* 分隔线与正文之间的留白: 只加在滚动视口 padding 上, 不属于沟槽底色. */
#define CODE_TEXT_GAP 6.0f

static void code_itoa(int v, char *out, int cap)
{
	char tmp[16];
	int n = 0, i;
	if (!out || cap <= 0) return;
	if (v < 0) v = 0;
	do {
		tmp[n++] = (char)('0' + v % 10);
		v /= 10;
	} while (v > 0 && n < (int)sizeof(tmp));
	if (n > cap - 1) n = cap - 1;
	for (i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
	out[n] = 0;
}

/* ── C/C++ 词法着色 ─────────────────────────────────────────────────── */

static const char *const kCodeKeywords[] = {
	"auto", "break", "case", "const", "continue", "default", "do", "else",
	"enum", "extern", "for", "goto", "if", "inline", "register", "restrict",
	"return", "sizeof", "static", "struct", "switch", "typedef", "union",
	"volatile", "while", "_Alignas", "_Alignof", "_Atomic", "_Generic",
	"_Noreturn", "_Static_assert", "_Thread_local",
	"alignas", "alignof", "and", "and_eq", "asm", "bitand", "bitor", "catch",
	"class", "compl", "concept", "constexpr", "consteval", "constinit",
	"const_cast", "co_await", "co_return", "co_yield", "decltype", "delete",
	"dynamic_cast", "explicit", "export", "false", "friend", "mutable",
	"namespace", "new", "noexcept", "not", "not_eq", "nullptr", "operator",
	"or", "or_eq", "private", "protected", "public", "reinterpret_cast",
	"requires", "static_assert", "static_cast", "template", "this",
	"thread_local", "throw", "true", "try", "typeid", "typename", "using",
	"virtual", "xor", "xor_eq", "override", "final", "import", "module"
};

static const char *const kCodeTypes[] = {
	"void", "char", "short", "int", "long", "float", "double", "signed",
	"unsigned", "bool", "_Bool", "wchar_t", "char8_t", "char16_t", "char32_t",
	"size_t", "ssize_t", "ptrdiff_t", "intptr_t", "uintptr_t",
	"int8_t", "int16_t", "int32_t", "int64_t",
	"uint8_t", "uint16_t", "uint32_t", "uint64_t",
	"intmax_t", "uintmax_t", "FILE"
};

static int code_word_is(const wchar_t *s, int n, const char *w)
{
	int i;
	for (i = 0; i < n; i++) {
		unsigned char c = (unsigned char)w[i];
		if (!c || (wchar_t)c != s[i]) return 0;
	}
	return w[n] == 0;
}

static int code_ident_start(wchar_t c)
{
	return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || c == L'_';
}

static int code_ident_char(wchar_t c)
{
	return code_ident_start(c) || (c >= L'0' && c <= L'9');
}

static int code_digit(wchar_t c)
{
	return c >= L'0' && c <= L'9';
}

static int code_keyword_kind(const wchar_t *s, int n)
{
	int i;
	for (i = 0; i < (int)(sizeof(kCodeKeywords) / sizeof(kCodeKeywords[0])); i++)
		if (code_word_is(s, n, kCodeKeywords[i])) return UI_CT_KEYWORD;
	for (i = 0; i < (int)(sizeof(kCodeTypes) / sizeof(kCodeTypes[0])); i++)
		if (code_word_is(s, n, kCodeTypes[i])) return UI_CT_TYPE;
	return UI_CT_TEXT;
}

/* 全大写标识符 (至少 2 字符): 宏/常量, 用单独颜色区分. */
static int code_allcaps(const wchar_t *s, int n)
{
	int i, letters = 0;
	if (n < 2) return 0;
	for (i = 0; i < n; i++) {
		wchar_t c = s[i];
		if (c >= L'A' && c <= L'Z') letters++;
		else if (!((c >= L'0' && c <= L'9') || c == L'_')) return 0;
	}
	return letters > 0;
}

/* PascalCase (首字母大写): C 里约定俗成的自定义类型名, 如 App/UiNet/Node. */
static int code_pascal_case(const wchar_t *s, int n)
{
	return n > 0 && s[0] >= L'A' && s[0] <= L'Z' && !code_allcaps(s, n);
}

/* i 指向引号; 标记字符串/字符字面量, 转义序列单独着色. 返回扫描结束位置. */
static int code_scan_string(UiTextArea *ta, unsigned char *t, int i, int len)
{
	wchar_t q = ta->text[i];
	t[i++] = UI_CT_STRING;
	while (i < len) {
		wchar_t c = ta->text[i];
		if (c == L'\\' && i + 1 < len) {
			t[i] = UI_CT_ESCAPE;
			t[i + 1] = UI_CT_ESCAPE;
			i += 2;
			continue;
		}
		t[i] = UI_CT_STRING;
		if (c == q) { i++; break; }
		if (c == L'\n') break;
		i++;
	}
	return i;
}

/* i 指向 '/' (后随 '*'); 标记块注释, 可跨行. 返回扫描结束位置. */
static int code_scan_block_comment(UiTextArea *ta, unsigned char *t,
	int i, int len)
{
	t[i] = UI_CT_COMMENT;
	t[i + 1] = UI_CT_COMMENT;
	i += 2;
	while (i < len) {
		t[i] = UI_CT_COMMENT;
		if (ta->text[i] == L'*' && i + 1 < len &&
		    ta->text[i + 1] == L'/') {
			t[i + 1] = UI_CT_COMMENT;
			return i + 2;
		}
		i++;
	}
	return i;
}

/* 数字字面量: 十六进制/小数/指数/数字分隔符/后缀. */
static int code_scan_number(UiTextArea *ta, unsigned char *t, int i, int len)
{
	int j = i;
	while (j < len) {
		wchar_t d = ta->text[j];
		if (code_ident_char(d) || d == L'.' || d == L'\'') { j++; continue; }
		if (d == L'+' || d == L'-') {
			wchar_t p = ta->text[j - 1];
			if (p == L'e' || p == L'E' || p == L'p' || p == L'P') {
				j++;
				continue;
			}
		}
		break;
	}
	while (i < j) t[i++] = UI_CT_NUMBER;
	return i;
}

/* 预处理指令行 (含 '\' 续行). 指令名/宏名与正文分开, 字面量/注释/数字
 * 按普通 token 着色, #include 的 <...> 视作字符串. */
static int code_scan_preproc(UiTextArea *ta, unsigned char *t,
	int i, int len)
{
	const wchar_t *s = ta->text;
	int ds, de, angle = 0;
	ds = i + 1;
	while (ds < len && (s[ds] == L' ' || s[ds] == L'\t')) ds++;
	de = ds;
	while (de < len && code_ident_char(s[de])) de++;
	while (i < de) t[i++] = UI_CT_PREPROC;
	if (code_word_is(s + ds, de - ds, "include") ||
	    code_word_is(s + ds, de - ds, "include_next") ||
	    code_word_is(s + ds, de - ds, "import"))
		angle = 1;
	while (i < len) {
		wchar_t c = s[i];
		if (c == L'\n') {
			if (i > 0 && s[i - 1] == L'\\') { t[i++] = UI_CT_PREPROC; continue; }
			break;
		}
		if (c == L'/' && i + 1 < len && s[i + 1] == L'/') {
			while (i < len && s[i] != L'\n') t[i++] = UI_CT_COMMENT;
			break;
		}
		if (c == L'/' && i + 1 < len && s[i + 1] == L'*') {
			int st = i, k, crossed = 0;
			i = code_scan_block_comment(ta, t, i, len);
			for (k = st; k < i; k++)
				if (s[k] == L'\n') crossed = 1;
			if (crossed) return i;
			continue;
		}
		if (c == L'"' || c == L'\'') {
			i = code_scan_string(ta, t, i, len);
			continue;
		}
		if (angle && c == L'<') {
			t[i++] = UI_CT_STRING;
			while (i < len && s[i] != L'\n' && s[i] != L'>')
				t[i++] = UI_CT_STRING;
			if (i < len && s[i] == L'>') t[i++] = UI_CT_STRING;
			continue;
		}
		if (code_digit(c)) {
			i = code_scan_number(ta, t, i, len);
			continue;
		}
		if (code_ident_start(c)) {
			int st = i, k;
			while (i < len && code_ident_char(s[i])) i++;
			if (code_allcaps(s + st, i - st)) {
				for (k = st; k < i; k++) t[k] = UI_CT_CONSTANT;
			} else {
				for (k = st; k < i; k++) t[k] = UI_CT_PREPROC;
			}
			continue;
		}
		t[i++] = UI_CT_PREPROC;
	}
	return i;
}

static int code_build_tokens(UiCodeEdit *ce)
{
	UiTextArea *ta = &ce->ta;
	unsigned char *t;
	int len, i, lineHead = 1;

	if (!ta->text) ta->len = 0;
	len = ta->len;
	if (len <= 0) {
		ce->tokLen = 0;
		ce->tokDirty = 0;
		return 0;
	}
	if (ce->tokCap < len) {
		unsigned char *np;
		int cap = ce->tokCap > 0 ? ce->tokCap : 512;
		while (cap < len) cap *= 2;
		if (ce->tok)
			np = (unsigned char *)HeapReAlloc(GetProcessHeap(),
				HEAP_ZERO_MEMORY, ce->tok, (SIZE_T)cap);
		else
			np = (unsigned char *)HeapAlloc(GetProcessHeap(),
				HEAP_ZERO_MEMORY, (SIZE_T)cap);
		if (!np) return 0;
		ce->tok = np;
		ce->tokCap = cap;
	}
	t = ce->tok;
	memset(t, UI_CT_TEXT, (size_t)len);

	i = 0;
	while (i < len) {
		wchar_t c = ta->text[i];
		if (c == L'\n') { lineHead = 1; i++; continue; }
		if (lineHead) {
			if (c == L' ' || c == L'\t' || c == L'\r') { i++; continue; }
			lineHead = 0;
			if (c == L'#') {
				i = code_scan_preproc(ta, t, i, len);
				continue;
			}
		}
		if (c == L'/' && i + 1 < len && ta->text[i + 1] == L'/') {
			while (i < len && ta->text[i] != L'\n') t[i++] = UI_CT_COMMENT;
			continue;
		}
		if (c == L'/' && i + 1 < len && ta->text[i + 1] == L'*') {
			i = code_scan_block_comment(ta, t, i, len);
			continue;
		}
		if (c == L'R' && i + 1 < len && ta->text[i + 1] == L'"' &&
		    (i == 0 || !code_ident_char(ta->text[i - 1]))) {
			int d0 = i + 2, j = d0, dn, k, end = -1;
			while (j < len && j - d0 <= 16 && ta->text[j] != L'(' &&
			       ta->text[j] != L'\n' && ta->text[j] != L'"')
				j++;
			dn = j - d0;
			if (j < len && ta->text[j] == L'(') {
				for (k = j + 1; k < len; k++) {
					if (ta->text[k] != L')') continue;
					if (k + 1 + dn < len &&
					    ta->text[k + 1 + dn] == L'"') {
						int q, ok = 1;
						for (q = 0; q < dn; q++)
							if (ta->text[k + 1 + q] != ta->text[d0 + q]) {
								ok = 0;
								break;
							}
						if (ok) {
							end = k + 1 + dn + 1;
							break;
						}
					}
				}
				if (end < 0) end = len;
				for (k = i; k < end; k++) t[k] = UI_CT_STRING;
				i = end;
				continue;
			}
		}
		if (c == L'"' || c == L'\'') {
			i = code_scan_string(ta, t, i, len);
			continue;
		}
		if (code_digit(c) ||
		    (c == L'.' && i + 1 < len && code_digit(ta->text[i + 1]))) {
			i = code_scan_number(ta, t, i, len);
			continue;
		}
		if (code_ident_start(c)) {
			int s = i, kind, j;
			while (i < len && code_ident_char(ta->text[i])) i++;
			kind = code_keyword_kind(ta->text + s, i - s);
			if (kind == UI_CT_TEXT && code_allcaps(ta->text + s, i - s))
				kind = UI_CT_CONSTANT;
			if (kind == UI_CT_TEXT) {
				j = i;
				while (j < len && (ta->text[j] == L' ' ||
				    ta->text[j] == L'\t')) j++;
				if (j < len && ta->text[j] == L'(')
					kind = UI_CT_FUNCTION;
			}
			if (kind == UI_CT_TEXT && code_pascal_case(ta->text + s,
			    i - s))
				kind = UI_CT_TYPE;          /* 自定义类型 */
			if (kind == UI_CT_TEXT)
				kind = UI_CT_VARIABLE;
			{
				int k;
				for (k = s; k < i; k++) t[k] = (unsigned char)kind;
			}
			continue;
		}
		i++;
	}
	ce->tokLen = len;
	ce->tokDirty = 0;
	return 1;
}

static int code_ensure_tokens(UiCodeEdit *ce)
{
	if (!ce) return 0;
	if (ce->tokDirty || ce->tokLen != ce->ta.len)
		return code_build_tokens(ce);
	return ce->tok != NULL && ce->tokLen > 0;
}

static void code_sync_colors(UiCodeEdit *ce, UiTheme *t)
{
	int dark;
	if (ce->colorsSet) return;
	dark = t->themeId == UI_THEME_DARK;
	ce->colors.keyword = dark ? 0xFFC586C0u : 0xFF0000FFu;
	ce->colors.type = dark ? 0xFF4EC9B0u : 0xFF267F99u;
	ce->colors.string = dark ? 0xFFCE9178u : 0xFFA31515u;
	ce->colors.comment = dark ? 0xFF6A9955u : 0xFF008000u;
	ce->colors.number = dark ? 0xFFB5CEA8u : 0xFF098658u;
	ce->colors.preproc = dark ? 0xFFD7BA7Du : 0xFFAF00DBu;
	ce->colors.function = dark ? 0xFFDCDCAAu : 0xFF795E26u;
	ce->colors.constant = dark ? 0xFF4FC1FFu : 0xFF0070C1u;
	ce->colors.escape = dark ? 0xFFD7BA7Du : 0xFFEE0000u;
	ce->colors.variable = dark ? 0xFF9CDCFEu : 0xFF001080u;
}

static UiColor code_color_for(const UiCodeEdit *ce, UiColor textColor, int kind)
{
	switch (kind) {
	case UI_CT_KEYWORD: return ce->colors.keyword;
	case UI_CT_TYPE: return ce->colors.type;
	case UI_CT_STRING: return ce->colors.string;
	case UI_CT_COMMENT: return ce->colors.comment;
	case UI_CT_NUMBER: return ce->colors.number;
	case UI_CT_PREPROC: return ce->colors.preproc;
	case UI_CT_FUNCTION: return ce->colors.function;
	case UI_CT_CONSTANT: return ce->colors.constant;
	case UI_CT_ESCAPE: return ce->colors.escape;
	case UI_CT_VARIABLE: return ce->colors.variable;
	default: return textColor;
	}
}

/* ── 增量撤销历史 ───────────────────────────────────────────────────── */

#define CODE_HIST_TEXT 1
#define CODE_HIST_BACK 2
#define CODE_HIST_DELETE 3
#define CODE_HIST_SINGLE 4
#define CODE_HIST_COMPLETE 5

typedef struct UiCodeUndoRecord {
	int start, oldLen, newLen;
	int preCaret, preAnchor, postCaret, postAnchor;
	wchar_t *oldText, *newText;
	unsigned char kind;
} UiCodeUndoRecord;

typedef struct UiCodeCapture {
	UiCodeEdit *ce;
	UiCodeUndoRecord rec;
	int oldDocLen;
	int active;
} UiCodeCapture;

static void code_record_free(UiCodeUndoRecord *rec)
{
	if (!rec) return;
	if (rec->oldText) HeapFree(GetProcessHeap(), 0, rec->oldText);
	if (rec->newText) HeapFree(GetProcessHeap(), 0, rec->newText);
	ZeroMemory(rec, sizeof(*rec));
}

static void code_history_clear(UiCodeEdit *ce)
{
	int i;
	if (!ce) return;
	for (i = 0; i < ce->undoCount; i++)
		code_record_free(&((UiCodeUndoRecord *)ce->undoLog)[i]);
	for (i = 0; i < ce->redoCount; i++)
		code_record_free(&((UiCodeUndoRecord *)ce->redoLog)[i]);
	ce->undoCount = ce->redoCount = 0;
	ce->historyGroup = 0;
	ce->historyWatchValid = 0;
}

static int code_history_reserve(UiCodeEdit *ce, int redo)
{
	void **log = redo ? (void **)&ce->redoLog : (void **)&ce->undoLog;
	int *count = redo ? &ce->redoCount : &ce->undoCount;
	int *cap = redo ? &ce->redoCap : &ce->undoCap;
	int next;
	UiCodeUndoRecord *p;
	if (*cap > *count) return 1;
	if (*count == INT_MAX) return 0;
	next = *cap > 0 ? *cap : 32;
	while (next <= *count) {
		if (next > INT_MAX / 2) { next = *count + 1; break; }
		next *= 2;
	}
	if ((SIZE_T)next > SIZE_MAX / sizeof(UiCodeUndoRecord)) return 0;
	if (*log) {
		p = (UiCodeUndoRecord *)HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
			*log, (SIZE_T)next * sizeof(UiCodeUndoRecord));
	} else {
		p = (UiCodeUndoRecord *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
			(SIZE_T)next * sizeof(UiCodeUndoRecord));
	}
	if (!p) return 0;
	*log = p;
	*cap = next;
	return 1;
}

static void code_history_break(UiCodeEdit *ce)
{
	if (ce) ce->historyGroup = 0;
}

static void code_history_watch(UiCodeEdit *ce)
{
	if (!ce) return;
	ce->historyWatchCaret = ce->ta.caret;
	ce->historyWatchAnchor = ce->ta.anchor;
	ce->historyWatchValid = 1;
}

static wchar_t *code_wcsdup_n(const wchar_t *s, int n)
{
	wchar_t *p;
	if (n <= 0) return NULL;
	if ((SIZE_T)n > SIZE_MAX / sizeof(wchar_t)) return NULL;
	p = (wchar_t *)HeapAlloc(GetProcessHeap(), 0,
		(SIZE_T)n * sizeof(wchar_t));
	if (p && n > 0) memcpy(p, s, (SIZE_T)n * sizeof(wchar_t));
	return p;
}

static int code_capture_begin_range(UiCodeCapture *cap, UiCodeEdit *ce,
	unsigned char kind, int a, int b)
{
	UiTextArea *ta;
	if (!cap || !ce) return 0;
	ZeroMemory(cap, sizeof(*cap));
	ta = &ce->ta;
	if (a < 0) a = 0;
	if (b > ta->len) b = ta->len;
	if (b < a) b = a;
	cap->rec.start = a;
	cap->rec.oldLen = b - a;
	cap->rec.preCaret = ta->caret;
	cap->rec.preAnchor = ta->anchor;
	cap->rec.kind = kind;
	cap->oldDocLen = ta->len;
	cap->ce = ce;
	if (cap->rec.oldLen > 0) {
		cap->rec.oldText = code_wcsdup_n(ta->text + a, cap->rec.oldLen);
		if (!cap->rec.oldText) return 0;
	}
	if (!code_history_reserve(ce, 0)) {
		code_record_free(&cap->rec);
		return 0;
	}
	cap->active = 1;
	return 1;
}

static int code_capture_begin(UiCodeCapture *cap, UiCodeEdit *ce,
	unsigned char kind)
{
	UiTextArea *ta;
	int a, b;
	if (!cap || !ce) return 0;
	ta = &ce->ta;
	a = ta->caret < ta->anchor ? ta->caret : ta->anchor;
	b = ta->caret > ta->anchor ? ta->caret : ta->anchor;
	if (a == b && ta->caret == ta->anchor && ta->text) {
		if (kind == CODE_HIST_BACK && a > 0) {
			b = a;
			a--;
			if (a > 0 && ta->text[a] >= 0xDC00 && ta->text[a] <= 0xDFFF &&
				ta->text[a - 1] >= 0xD800 && ta->text[a - 1] <= 0xDBFF)
				a--;
		} else if (kind == CODE_HIST_DELETE && a < ta->len) {
			b = a + 1;
			if (b < ta->len && ta->text[a] >= 0xD800 && ta->text[a] <= 0xDBFF &&
				ta->text[b] >= 0xDC00 && ta->text[b] <= 0xDFFF)
				b++;
		}
	}
	return code_capture_begin_range(cap, ce, kind, a, b);
}

static void code_capture_abort(UiCodeCapture *cap)
{
	if (cap && cap->active) code_record_free(&cap->rec);
	if (cap) cap->active = 0;
}

static void code_capture_rollback(UiCodeCapture *cap)
{
	UiCodeEdit *ce;
	UiTextArea *ta;
	UiCodeUndoRecord *r;
	int tail;
	if (!cap || !cap->active) return;
	ce = cap->ce;
	ta = &ce->ta;
	r = &cap->rec;
	if (r->start < 0 || r->start > ta->len ||
	    r->newLen < 0 || r->start + r->newLen > ta->len) return;
	tail = ta->len - r->start - r->newLen;
	memmove(ta->text + r->start + r->oldLen,
		ta->text + r->start + r->newLen,
		(SIZE_T)(tail + 1) * sizeof(wchar_t));
	if (r->oldLen > 0)
		memcpy(ta->text + r->start, r->oldText,
			(SIZE_T)r->oldLen * sizeof(wchar_t));
	ta->len += r->oldLen - r->newLen;
	ta->text[ta->len] = 0;
	ta->caret = r->preCaret;
	ta->anchor = r->preAnchor;
	ta->layoutMode = 1; /* UiTextArea 的全文重排模式 */
	ta->changed = 1;
	ta->ensureCaret = 1;
	ta->hasXPref = 0;
	ce->tokDirty = 1;
	ce->textRev++;
	ce->caretGeomValid = 0;
}

static int code_history_merge(UiCodeEdit *ce, UiCodeCapture *cap)
{
	UiCodeUndoRecord *top, *r = &cap->rec;
	if (ce->undoCount <= 0 ||
	    (ce->historyGroup != r->kind &&
	     !(r->kind == CODE_HIST_COMPLETE && ce->historyGroup == CODE_HIST_TEXT)))
		return 0;
	top = &((UiCodeUndoRecord *)ce->undoLog)[ce->undoCount - 1];
	if (top->postCaret != r->preCaret || top->postAnchor != r->preAnchor)
		return 0;
	if (r->kind == CODE_HIST_TEXT) {
		wchar_t *p;
		int total;
		if (r->oldLen != 0 || top->oldLen != 0 || r->newLen <= 0 ||
		    top->start + top->newLen != r->start) return 0;
		total = top->newLen + r->newLen;
		if (total < top->newLen) return 0;
		p = (wchar_t *)HeapAlloc(GetProcessHeap(), 0,
			(SIZE_T)total * sizeof(wchar_t));
		if (!p) return 0;
		if (top->newLen > 0)
			memcpy(p, top->newText, (SIZE_T)top->newLen * sizeof(wchar_t));
		memcpy(p + top->newLen, r->newText,
			(SIZE_T)r->newLen * sizeof(wchar_t));
		if (top->newText) HeapFree(GetProcessHeap(), 0, top->newText);
		top->newText = p;
		top->newLen = total;
	} else if (r->kind == CODE_HIST_BACK) {
		wchar_t *p;
		int total;
		if (r->oldLen <= 0 || top->newLen != 0 ||
		    top->start != r->start + r->oldLen) return 0;
		total = top->oldLen + r->oldLen;
		if (total < top->oldLen) return 0;
		p = (wchar_t *)HeapAlloc(GetProcessHeap(), 0,
			(SIZE_T)total * sizeof(wchar_t));
		if (!p) return 0;
		if (r->oldLen > 0)
			memcpy(p, r->oldText, (SIZE_T)r->oldLen * sizeof(wchar_t));
		if (top->oldLen > 0)
			memcpy(p + r->oldLen, top->oldText,
				(SIZE_T)top->oldLen * sizeof(wchar_t));
		if (top->oldText) HeapFree(GetProcessHeap(), 0, top->oldText);
		top->oldText = p;
		top->oldLen = total;
		top->start = r->start;
	} else if (r->kind == CODE_HIST_DELETE) {
		wchar_t *p;
		int total;
		if (r->oldLen <= 0 || top->newLen != 0 || top->start != r->start)
			return 0;
		total = top->oldLen + r->oldLen;
		if (total < top->oldLen) return 0;
		p = (wchar_t *)HeapAlloc(GetProcessHeap(), 0,
			(SIZE_T)total * sizeof(wchar_t));
		if (!p) return 0;
		if (top->oldLen > 0)
			memcpy(p, top->oldText, (SIZE_T)top->oldLen * sizeof(wchar_t));
		memcpy(p + top->oldLen, r->oldText,
			(SIZE_T)r->oldLen * sizeof(wchar_t));
		if (top->oldText) HeapFree(GetProcessHeap(), 0, top->oldText);
		top->oldText = p;
		top->oldLen = total;
	} else if (r->kind == CODE_HIST_COMPLETE) {
		wchar_t *oldText, *newText;
		int extra, newLen;
		if (top->oldLen != 0 || top->start != r->start ||
		    top->newLen <= 0 || r->oldLen < top->newLen ||
		    memcmp(top->newText, r->oldText,
				(SIZE_T)top->newLen * sizeof(wchar_t)) != 0)
			return 0;
		extra = r->oldLen - top->newLen;
		if (extra > 0) {
			if (top->oldLen > INT_MAX - extra) return 0;
			oldText = (wchar_t *)HeapAlloc(GetProcessHeap(), 0,
				(SIZE_T)(top->oldLen + extra) * sizeof(wchar_t));
			if (!oldText) return 0;
			if (top->oldLen > 0)
				memcpy(oldText, top->oldText,
					(SIZE_T)top->oldLen * sizeof(wchar_t));
			memcpy(oldText + top->oldLen, r->oldText + top->newLen,
				(SIZE_T)extra * sizeof(wchar_t));
		} else {
			oldText = top->oldText;
			top->oldText = NULL;
		}
		newLen = r->newLen;
		newText = newLen > 0 ? code_wcsdup_n(r->newText, newLen) : NULL;
		if (newLen > 0 && !newText) {
			if (oldText) HeapFree(GetProcessHeap(), 0, oldText);
			return 0;
		}
		if (top->oldText) HeapFree(GetProcessHeap(), 0, top->oldText);
		top->oldText = oldText;
		top->oldLen += extra;
		if (top->newText) HeapFree(GetProcessHeap(), 0, top->newText);
		top->newText = newText;
		top->newLen = newLen;
	} else {
		return 0;
	}
	top->postCaret = r->postCaret;
	top->postAnchor = r->postAnchor;
	return 1;
}

static void code_capture_commit(UiCodeCapture *cap)
{
	UiCodeEdit *ce;
	UiTextArea *ta;
	UiCodeUndoRecord *r;
	int newLen, same;
	if (!cap || !cap->active) return;
	ce = cap->ce;
	ta = &ce->ta;
	r = &cap->rec;
	newLen = ta->len - cap->oldDocLen + r->oldLen;
	if (newLen < 0 || r->start > ta->len || newLen > ta->len - r->start) {
		code_capture_rollback(cap);
		code_capture_abort(cap);
		return;
	}
	r->newLen = newLen;
	r->postCaret = ta->caret;
	r->postAnchor = ta->anchor;
	if (newLen > 0) {
		r->newText = code_wcsdup_n(ta->text + r->start, newLen);
		if (!r->newText) {
			code_capture_rollback(cap);
			code_capture_abort(cap);
			return;
		}
	}
	same = r->oldLen == r->newLen &&
		(!r->oldLen || memcmp(r->oldText, r->newText,
			(SIZE_T)r->oldLen * sizeof(wchar_t)) == 0);
	if (same) {
		code_capture_abort(cap);
		return;
	}
	if (!code_history_merge(ce, cap)) {
		UiCodeUndoRecord *dst;
		int i;
		unsigned char kind = r->kind;
		for (i = 0; i < ce->redoCount; i++)
			code_record_free(&((UiCodeUndoRecord *)ce->redoLog)[i]);
		ce->redoCount = 0;
		dst = &((UiCodeUndoRecord *)ce->undoLog)[ce->undoCount++];
		*dst = *r;
		ZeroMemory(r, sizeof(*r));
		ce->historyGroup = kind;
	} else {
		ce->historyGroup = r->kind;
	}
	code_history_watch(ce);
	code_capture_abort(cap);
}

static int code_apply_patch(UiCodeEdit *ce, int start, int oldLen,
	int newLen, const wchar_t *newText, int caret, int anchor)
{
	UiTextArea *ta = &ce->ta;
	wchar_t *doc;
	int total, prefix, suffix;
	if (start < 0 || start > ta->len || oldLen < 0 || newLen < 0 ||
	    oldLen > ta->len - start || newLen > INT_MAX - oldLen)
		return 0;
	total = ta->len - oldLen + newLen;
	if (total < 0 || total == INT_MAX) return 0;
	doc = (wchar_t *)HeapAlloc(GetProcessHeap(), 0,
		(SIZE_T)(total + 1) * sizeof(wchar_t));
	if (!doc) return 0;
	prefix = start;
	suffix = ta->len - start - oldLen;
	if (prefix > 0)
		memcpy(doc, ta->text, (SIZE_T)prefix * sizeof(wchar_t));
	if (newLen > 0)
		memcpy(doc + prefix, newText, (SIZE_T)newLen * sizeof(wchar_t));
	if (suffix > 0)
		memcpy(doc + prefix + newLen, ta->text + start + oldLen,
			(SIZE_T)suffix * sizeof(wchar_t));
	doc[total] = 0;
	if (ta->text) HeapFree(GetProcessHeap(), 0, ta->text);
	ta->text = doc;
	ta->cap = total + 1;
	ta->len = total;
	ta->layoutMode = 1; /* UiTextArea 的全文重排模式 */
	ta->changed = 1;
	ta->ensureCaret = 1;
	ta->hasXPref = 0;
	if (caret < 0) caret = 0;
	if (caret > ta->len) caret = ta->len;
	if (anchor < 0) anchor = 0;
	if (anchor > ta->len) anchor = ta->len;
	ta->caret = caret;
	ta->anchor = anchor;
	ce->tokDirty = 1;
	ce->textRev++;
	ce->caretGeomValid = 0;
	return 1;
}

static int code_history_step(UiCodeEdit *ce, int redo)
{
	UiCodeUndoRecord *srcLog, *dstLog, *rec;
	int *srcCount, *dstCount;
	if (!ce || ce->ta.readonly) return 0;
	srcLog = redo ? (UiCodeUndoRecord *)ce->redoLog
		: (UiCodeUndoRecord *)ce->undoLog;
	srcCount = redo ? &ce->redoCount : &ce->undoCount;
	dstCount = redo ? &ce->undoCount : &ce->redoCount;
	if (*srcCount <= 0) return 0;
	if (!code_history_reserve(ce, !redo)) return 0;
	dstLog = redo ? (UiCodeUndoRecord *)ce->undoLog
		: (UiCodeUndoRecord *)ce->redoLog;
	rec = &srcLog[*srcCount - 1];
	if (!code_apply_patch(ce, rec->start,
		redo ? rec->oldLen : rec->newLen,
		redo ? rec->newLen : rec->oldLen,
		redo ? rec->newText : rec->oldText,
		redo ? rec->postCaret : rec->preCaret,
		redo ? rec->postAnchor : rec->preAnchor))
		return 0;
	dstLog[(*dstCount)++] = *rec;
	ZeroMemory(rec, sizeof(*rec));
	(*srcCount)--;
	code_history_break(ce);
	code_history_watch(ce);
	return 1;
}

static int code_history_blocked(const UiCodeEdit *ce)
{
	return ce && (ce->ta.readonly || ce->ta.imeEdit.len > 0 ||
		Edit_HasComposition(&ce->ta.imeEdit));
}

int UiCodeEdit_Undo(UiCodeEdit *ce)
{
	if (code_history_blocked(ce)) return 0;
	return code_history_step(ce, 0);
}

int UiCodeEdit_Redo(UiCodeEdit *ce)
{
	if (code_history_blocked(ce)) return 0;
	return code_history_step(ce, 1);
}

int UiCodeEdit_CanUndo(const UiCodeEdit *ce)
{
	return !code_history_blocked(ce) && ce->undoCount > 0;
}

int UiCodeEdit_CanRedo(const UiCodeEdit *ce)
{
	return !code_history_blocked(ce) && ce->redoCount > 0;
}

static void code_clear_ime(UiCodeEdit *ce)
{
	Edit_SetText(&ce->ta.imeEdit, L"");
	Edit_ClearComposition(&ce->ta.imeEdit);
}

static int code_flush_ime(UiCodeEdit *ce, UiContext *ui)
{
	UiCodeCapture cap;
	if (!ce) return 1;
	if (ce->ta.readonly) {
		code_clear_ime(ce);
		return 1;
	}
	if (ce->ta.imeEdit.len <= 0) return 1;
	if (!ui || !code_capture_begin(&cap, ce, CODE_HIST_SINGLE)) return 0;
	UiTextArea_OnIme(&ce->ta, ui);
	code_capture_commit(&cap);
	return 1;
}

void UiCodeEdit_Init(UiCodeEdit *ce, UiId id)
{
	if (!ce) return;
	ZeroMemory(ce, sizeof(*ce));
	ce->showGutter = 1;
	ce->syntax = 1;
	UiTextArea_Init(&ce->ta, id, 0);
	ce->basePadLeft = ce->ta.sv.pad.left;
	ce->basePadTop = ce->ta.sv.pad.top;
}

void UiCodeEdit_Shutdown(UiCodeEdit *ce)
{
	if (!ce) return;
	code_history_clear(ce);
	if (ce->undoLog) HeapFree(GetProcessHeap(), 0, ce->undoLog);
	if (ce->redoLog) HeapFree(GetProcessHeap(), 0, ce->redoLog);
	ce->undoLog = ce->redoLog = NULL;
	ce->undoCap = ce->redoCap = 0;
	UiTextArea_Shutdown(&ce->ta);
	if (ce->tok) HeapFree(GetProcessHeap(), 0, ce->tok);
	if (ce->drawU8) HeapFree(GetProcessHeap(), 0, ce->drawU8);
	ce->tok = NULL;
	ce->drawU8 = NULL;
	ce->tokCap = ce->tokLen = ce->drawCap = 0;
}

void UiCodeEdit_AttachIme(UiCodeEdit *ce, UiIme *ime)
{
	if (ce) UiTextArea_AttachIme(&ce->ta, ime);
}

/* 载入文本里的 '\t' 统一展开成 4 个空格: TextArea 按字符测宽, 不认制表位. */
static char *code_tabs_to_spaces(const char *s)
{
	const char *p;
	char *out, *q;
	size_t n, tabs = 0;
	if (!s) return NULL;
	n = strlen(s);
	for (p = s; *p; p++)
		if (*p == '\t') tabs++;
	if (!tabs) return NULL;
	out = (char *)HeapAlloc(GetProcessHeap(), 0, n + tabs * 3 + 1);
	if (!out) return NULL;
	for (p = s, q = out; *p; p++) {
		if (*p == '\t') {
			*q++ = ' '; *q++ = ' '; *q++ = ' '; *q++ = ' ';
		} else {
			*q++ = *p;
		}
	}
	*q = 0;
	return out;
}

void UiCodeEdit_SetTextUtf8(UiCodeEdit *ce, const char *s)
{
	char *expanded;
	if (!ce) return;
	code_history_clear(ce);
	code_clear_ime(ce);
	expanded = code_tabs_to_spaces(s);
	UiTextArea_SetTextUtf8(&ce->ta, expanded ? expanded : s);
	if (expanded) HeapFree(GetProcessHeap(), 0, expanded);
	ce->tokDirty = 1;
	ce->textRev++;
	ce->caretGeomValid = 0;
	code_history_watch(ce);
}

void UiCodeEdit_SetReadonly(UiCodeEdit *ce, int readonly)
{
	if (!ce) return;
	code_history_break(ce);
	if (readonly) code_clear_ime(ce);
	UiTextArea_SetReadonly(&ce->ta, readonly);
}

void UiCodeEdit_SetShowGutter(UiCodeEdit *ce, int show)
{
	if (ce) ce->showGutter = show != 0;
}

void UiCodeEdit_SetSyntax(UiCodeEdit *ce, int enabled)
{
	if (ce) ce->syntax = enabled != 0;
}

int UiCodeEdit_SyntaxEnabled(const UiCodeEdit *ce)
{
	return ce ? ce->syntax : 0;
}

void UiCodeEdit_SetSyntaxColors(UiCodeEdit *ce, const UiCodeSyntaxColors *colors)
{
	if (!ce) return;
	if (colors) {
		ce->colors = *colors;
		ce->colorsSet = 1;
	} else {
		ce->colorsSet = 0;
	}
}

int UiCodeEdit_TokenAt(UiCodeEdit *ce, int pos)
{
	if (!ce || pos < 0 || pos >= ce->ta.len) return -1;
	if (!code_ensure_tokens(ce)) return UI_CT_TEXT;
	return ce->tok[pos];
}

int UiCodeEdit_LineCount(const UiCodeEdit *ce)
{
	int i, n = 1;
	if (!ce) return 0;
	if (!ce->ta.text || ce->ta.len <= 0) return 1;
	for (i = 0; i < ce->ta.len; i++)
		if (ce->ta.text[i] == L'\n') n++;
	return n;
}

int UiCodeEdit_CaretLine(const UiCodeEdit *ce)
{
	int i, line = 1, caret;
	if (!ce) return 0;
	caret = ce->ta.caret;
	if (caret > ce->ta.len) caret = ce->ta.len;
	for (i = 0; i < caret; i++)
		if (ce->ta.text[i] == L'\n') line++;
	return line;
}

void UiCodeEdit_GotoLine(UiCodeEdit *ce, int line)
{
	int i, pos = 0, cur = 1;
	if (!ce) return;
	code_history_break(ce);
	if (line < 1) line = 1;
	for (i = 0; i < ce->ta.len && cur < line; i++) {
		if (ce->ta.text[i] == L'\n') {
			cur++;
			pos = i + 1;
		}
	}
	UiTextArea_SetCaret(&ce->ta, pos);
}

/* ── 绘制 ───────────────────────────────────────────────────────────── */

static float code_gutter_width(const UiCodeEdit *ce, UiContext *ui)
{
	char digits[16];
	float w;
	int n = UiCodeEdit_LineCount(ce);
	if (n < 1) n = 1;
	code_itoa(n, digits, sizeof(digits));
	w = Gfx_TextWidth(ui->gfx, ui->theme->fSmall, digits) +
		CODE_GUTTER_L + CODE_GUTTER_R;
	if (w < CODE_PAD_MIN) w = CODE_PAD_MIN;
	return Ui_PxSnap(ui, w);
}

static void code_draw_gutter(UiCodeEdit *ce, UiContext *ui, UiRect rc, float gw)
{
	UiTextArea *ta = &ce->ta;
	UiTheme *t = ui->theme;
	Gfx *g = ui->gfx;
	float lineH = ta->lineH;
	int i, first, last, logical = 0;
	int caretStart = -1;

	if (lineH <= 0.0f || !ta->text || ta->lineCount <= 0) return;
	if (ta->lineStart) {
		int vis = 0;
		for (i = 1; i < ta->lineCount; i++) {
			if (ta->lineStart[i] <= ta->caret) vis = i;
			else break;
		}
		caretStart = vis;
		while (caretStart > 0 &&
		       ta->text[ta->lineStart[caretStart] - 1] != L'\n')
			caretStart--;
	}

	Gfx_PushClip(g, rc);
	Gfx_FillRoundRectCorners(g, Ui_Rect(rc.x, rc.y, gw, rc.h),
		Gfx_Corners(6.0f, 0.0f, 0.0f, 6.0f),
		Ui_ColorShift(t->inputBg, t->themeId == UI_THEME_DARK ? 10 : -8));
	Gfx_FillRect(g, Ui_Rect(rc.x + gw - 1.0f, rc.y + 6.0f, 1.0f,
		rc.h - 12.0f), t->inputBorder);

	first = (int)(ta->sv.offset / lineH);
	if (first < 0) first = 0;
	last = (int)((ta->sv.offset + ta->textRc.h) / lineH) + 1;
	if (last >= ta->lineCount) last = ta->lineCount - 1;

	for (i = 0; i <= last && i < ta->lineCount; i++) {
		int logicalStart = i == 0 ||
			ta->text[ta->lineStart[i] - 1] == L'\n';
		char num[16];
		float y;
		if (logicalStart) logical++;
		if (i < first || !logicalStart) continue;
		y = ta->textRc.y + (float)i * lineH - ta->drawOffset;
		code_itoa(logical, num, sizeof(num));
		Gfx_Text(g, t->fSmall, num,
			Ui_Rect(rc.x + CODE_GUTTER_L, y,
				gw - CODE_GUTTER_L - CODE_GUTTER_R, lineH),
			i == caretStart ? t->primary.base : t->text3,
			GFX_TEXT_RIGHT | GFX_TEXT_VCENTER);
	}
	Gfx_PopClip(g);
}

static int code_u8_range(UiCodeEdit *ce, int start, int n)
{
	int need;
	if (!ce || n <= 0) return 0;
	need = WideCharToMultiByte(CP_UTF8, 0, ce->ta.text + start, n,
		NULL, 0, NULL, NULL);
	if (need <= 0) return 0;
	if (ce->drawCap < need + 1) {
		char *np;
		int cap = need * 2 + 64;
		if (ce->drawU8)
			np = (char *)HeapReAlloc(GetProcessHeap(), 0, ce->drawU8,
				(SIZE_T)cap);
		else
			np = (char *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)cap);
		if (!np) return 0;
		ce->drawU8 = np;
		ce->drawCap = cap;
	}
	WideCharToMultiByte(CP_UTF8, 0, ce->ta.text + start, n,
		ce->drawU8, ce->drawCap - 1, NULL, NULL);
	ce->drawU8[need] = 0;
	return need;
}

static float code_prefix_w(UiCodeEdit *ce, UiContext *ui, int line, int col)
{
	UiTextArea *ta = &ce->ta;
	if (col <= 0) return 0.0f;
	if (col >= ta->lineLen[line]) return ta->lineW[line];
	if (!code_u8_range(ce, ta->lineStart[line], col)) return 0.0f;
	return Gfx_TextWidth(ui->gfx, ui->theme->fInput, ce->drawU8);
}

static int code_visible_back(UiTextArea *ta, int *first, int *last, float lineH)
{
	if (!ta || lineH <= 0.0f || ta->lineCount <= 0) return 0;
	*first = (int)(ta->sv.offset / lineH);
	if (*first < 0) *first = 0;
	if (*first >= ta->lineCount) *first = ta->lineCount - 1;
	*last = (int)((ta->sv.offset + ta->textRc.h) / lineH) + 1;
	if (*last >= ta->lineCount) *last = ta->lineCount - 1;
	return 1;
}

/* UiTextArea 先以单色绘完整文本; 这里用不透明背景盖掉文本区后按 token
 * 重绘 (含选区/光标), 不修改 UiTextArea 内部. 只在可见行上工作. */
static void code_draw_colored(UiCodeEdit *ce, UiContext *ui)
{
	UiTextArea *ta = &ce->ta;
	UiTheme *t = ui->theme;
	Gfx *g = ui->gfx;
	UiRect tr = ta->textRc;
	float lineH = ta->lineH;
	int first, last, i, a, b;
	UiColor textCol = t->text;
	UiColor selCol = Ui_ColorAlpha(t->primary.base, 60);

	if (tr.w <= 0.0f || tr.h <= 0.0f || lineH <= 0.0f) return;
	if (!code_ensure_tokens(ce)) return;
	code_sync_colors(ce, t);
	if (!code_visible_back(ta, &first, &last, lineH)) return;

	Gfx_PushClip(g, tr);
	Gfx_FillRect(g, tr, t->inputBg);

	a = ta->caret < ta->anchor ? ta->caret : ta->anchor;
	b = ta->caret < ta->anchor ? ta->anchor : ta->caret;
	if (a < b) {
		for (i = first; i <= last; i++) {
			int ls = ta->lineStart[i];
			int le = ls + ta->lineLen[i];
			int x0i = a > ls ? a : ls;
			int x1i = b < le ? b : le;
			float y = tr.y + (float)i * lineH - ta->drawOffset;
			if (x1i > x0i) {
				float x0 = x0i == ls ? 0.0f
					: code_prefix_w(ce, ui, i, x0i - ls);
				float x1 = x1i == le ? ta->lineW[i]
					: code_prefix_w(ce, ui, i, x1i - ls);
				if (x1 < x0) x1 = x0;
				Gfx_FillRect(g, Ui_Rect(tr.x + x0, y + 1.0f,
					x1 - x0, lineH - 2.0f), selCol);
			}
			if (b > le && a <= le && le < ta->len &&
			    ta->text[le] == L'\n') {
				float x = tr.x + ta->lineW[i];
				Gfx_FillRect(g, Ui_Rect(x, y + 1.0f, 4.0f,
					lineH - 2.0f), selCol);
			}
		}
	}

	for (i = first; i <= last; i++) {
		int base = ta->lineStart[i];
		int n = ta->lineLen[i];
		int j = 0;
		float y = tr.y + (float)i * lineH - ta->drawOffset;
		while (j < n) {
			int kind = ce->tok[base + j];
			int run = 1;
			float x0, x1;
			while (j + run < n && ce->tok[base + j + run] == kind) run++;
			x0 = code_prefix_w(ce, ui, i, j);
			x1 = code_prefix_w(ce, ui, i, j + run);
			if (x1 <= x0) { j += run; continue; }
			if (code_u8_range(ce, base + j, run)) {
				Gfx_Text(g, t->fInput, ce->drawU8,
					Ui_Rect(tr.x + x0, y, x1 - x0, lineH),
					code_color_for(ce, textCol, kind),
					GFX_TEXT_VCENTER);
			}
			j += run;
		}
	}

	if (ui->focusId == ta->id && ta->blinkOn) {
		int line = 0, col;
		float cx, cy;
		for (i = 1; i < ta->lineCount; i++) {
			if (ta->lineStart[i] <= ta->caret) line = i;
			else break;
		}
		col = ta->caret - ta->lineStart[line];
		cx = tr.x + code_prefix_w(ce, ui, line, col);
		cy = tr.y + (float)line * lineH - ta->drawOffset;
		Gfx_Line(g, cx, cy + 2.0f, cx, cy + lineH - 2.0f, t->text, 1.4f);
	}
	Gfx_PopClip(g);
}

/* 双击选词: UiTextArea 已完成光标定位, 这里只把选区扩到标识符边界.
 * 词字符与着色用的标识符一致 (字母/数字/下划线).
 * 双击判定在 Ui_OnMouseDown 完成 (见 ui->dblDown): 两次按下可能落在
 * 同一绘制帧, 在绘制期比较时间会漏掉第一次. */
void UiCodeEdit_SelectWordAtCaret(UiCodeEdit *ce)
{
	UiTextArea *ta;
	int p, s, e;
	if (!ce) return;
	code_history_break(ce);
	ta = &ce->ta;
	if (!ta->text || ta->len <= 0) return;
	p = ta->caret;
	if (p < 0) p = 0;
	if (p >= ta->len) p = ta->len - 1;
	if (!code_ident_char(ta->text[p])) {
		if (p > 0 && code_ident_char(ta->text[p - 1])) p--;
		else { ta->anchor = ta->caret; return; }
	}
	s = p;
	e = p + 1;
	while (s > 0 && code_ident_char(ta->text[s - 1])) s--;
	while (e < ta->len && code_ident_char(ta->text[e])) e++;
	ta->anchor = s;
	ta->caret = e;
	ce->caretGeomValid = 0;
}

void UiCodeEdit_GotoOffset(UiCodeEdit *ce, int pos)
{
	if (!ce) return;
	if (pos < 0) pos = 0;
	if (pos > ce->ta.len) pos = ce->ta.len;
	if (ce->ta.caret != pos || ce->ta.anchor != pos)
		code_history_break(ce);
	UiTextArea_SetCaret(&ce->ta, pos);
	ce->caretGeomValid = 0;
}

static int code_replace_range(UiCodeEdit *ce, int start, int oldLen,
	const wchar_t *newText, int caret, int anchor, unsigned char historyKind)
{
	UiTextArea *ta;
	UiCodeCapture cap;
	wchar_t *replacement = NULL;
	int newLen, total, same = 0;
	size_t textLen;
	if (!ce) return 0;
	ta = &ce->ta;
	if (code_history_blocked(ce) || start < 0 || start > ta->len || oldLen < 0 ||
		oldLen > ta->len - start)
		return 0;
	textLen = newText ? lstrlenW(newText) : 0;
	if (textLen > INT_MAX || textLen > INT_MAX - ta->len + oldLen) return 0;
	newLen = (int)textLen;
	total = ta->len - oldLen + newLen;
	if (total < 0 || total == INT_MAX ||
		(ta->maxLen > 0 && total > ta->maxLen))
		return 0;
	if (oldLen == newLen && (!oldLen ||
		memcmp(ta->text + start, newText, (SIZE_T)oldLen * sizeof(wchar_t)) == 0))
		same = 1;
	if (caret < 0) caret = start + newLen;
	if (anchor < 0) anchor = caret;
	if (caret < 0) caret = 0;
	if (caret > total) caret = total;
	if (anchor < 0) anchor = 0;
	if (anchor > total) anchor = total;
	if (same) {
		code_history_break(ce);
		UiTextArea_SetCaret(ta, caret);
		ta->anchor = anchor;
		ce->caretGeomValid = 0;
		return 0;
	}
	if (historyKind == CODE_HIST_SINGLE) code_history_break(ce);
	if (newLen > 0) {
		replacement = code_wcsdup_n(newText, newLen);
		if (!replacement) return 0;
	}
	if (!code_capture_begin_range(&cap, ce, historyKind, start, start + oldLen)) {
		if (replacement) HeapFree(GetProcessHeap(), 0, replacement);
		return 0;
	}
	if (!code_apply_patch(ce, start, oldLen, newLen, replacement, caret, anchor)) {
		code_capture_abort(&cap);
		if (replacement) HeapFree(GetProcessHeap(), 0, replacement);
		return 0;
	}
	code_capture_commit(&cap);
	if (replacement) HeapFree(GetProcessHeap(), 0, replacement);
	return 1;
}

int UiCodeEdit_ReplaceRange(UiCodeEdit *ce, int start, int oldLen,
	const wchar_t *newText, int caret, int anchor)
{
	return code_replace_range(ce, start, oldLen, newText, caret, anchor,
		CODE_HIST_SINGLE);
}

int UiCodeEdit_ReplaceRangeCompletion(UiCodeEdit *ce, int start, int oldLen,
	const wchar_t *newText, int caret)
{
	return code_replace_range(ce, start, oldLen, newText, caret, caret,
		CODE_HIST_COMPLETE);
}

int UiCodeEdit_CaretRect(UiCodeEdit *ce, UiRect *out)
{
	UiTextArea *ta;
	if (!out) return 0;
	out->x = out->y = out->w = out->h = 0.0f;
	if (!ce || !ce->caretGeomValid) return 0;
	ta = &ce->ta;
	if (ce->caretGeomCaret != ta->caret || ce->caretGeomRev != ce->textRev)
		return 0;
	out->x = ce->caretGeomX;
	out->y = ce->caretGeomY;
	out->w = 1.4f;
	out->h = ce->caretGeomH;
	return out->w > 0.0f && out->h > 0.0f;
}

unsigned UiCodeEdit_TextRevision(const UiCodeEdit *ce)
{
	return ce ? ce->textRev : 0;
}

int Ui_CodeEdit(UiCodeEdit *ce, UiContext *ui, UiRect rc, int enabled)
{
	UiScrollPadding pad;
	int changed;
	float gw = 0.0f;
	if (!ce || !ui || !ui->theme || !ui->gfx) return 0;
	if (rc.w <= 0.0f || rc.h <= 0.0f) return 0;
	if (!code_flush_ime(ce, ui)) return 0;
	if (ui->focusId != ce->ta.id) {
		code_history_break(ce);
		ce->historyWatchValid = 0;
	} else if (ce->historyWatchValid &&
		(ce->historyWatchCaret != ce->ta.caret ||
		 ce->historyWatchAnchor != ce->ta.anchor)) {
		code_history_break(ce);
	}

	pad = ce->ta.sv.pad;
	pad.top = ce->basePadTop;
	if (ce->showGutter) {
		gw = code_gutter_width(ce, ui);
		pad.left = gw + CODE_TEXT_GAP;
	} else {
		pad.left = ce->basePadLeft;
	}
	UiScrollView_SetPadding(&ce->ta.sv, pad);

	changed = Ui_TextArea(&ce->ta, ui, rc, enabled);
	/* 双击选词. 判定在 Ui_OnMouseDown (ui->dblDown): 两次按下常落在同一
	 * 绘制帧, 在绘制期比较时间会漏掉第一次.
	 * 结束本次拖选跟随: 否则按住键的后续帧里 UiTextArea 会把 caret 放回
	 * 按下点, 刚选中的词被压成零宽. */
	if (ui->dblDown == ce->ta.id) {
		code_history_break(ce);
		UiCodeEdit_SelectWordAtCaret(ce);
		ce->ta.dragging = 0;
	}
	if (changed) {
		ce->tokDirty = 1;
		ce->textRev++;
	}
	ce->caretGeomValid = 0;
	if (ce->ta.imeEdit.hasRect && ce->ta.lineCount > 0 && ce->ta.lineH > 0.0f) {
		ce->caretGeomValid = 1;
		ce->caretGeomCaret = ce->ta.caret;
		ce->caretGeomRev = ce->textRev;
		ce->caretGeomX = ce->ta.imeEdit.caretDipX;
		ce->caretGeomY = ce->ta.imeEdit.textTopDip;
		ce->caretGeomH = ce->ta.imeEdit.textHDip;
	}
	if (ui->focusId == ce->ta.id) code_history_watch(ce);
	if (ce->syntax && enabled && ce->ta.len > 0 &&
	    ce->ta.imeEdit.compLen == 0)
		code_draw_colored(ce, ui);
	if (ce->showGutter && enabled)
		code_draw_gutter(ce, ui, rc, gw);
	return changed;
}

static int code_line_start(const UiTextArea *ta, int pos)
{
	while (pos > 0 && ta->text[pos - 1] != L'\n') pos--;
	return pos;
}

static int code_indent_end(const UiTextArea *ta, int ls)
{
	int p = ls;
	while (p < ta->len && (ta->text[p] == L' ' || ta->text[p] == L'\t'))
		p++;
	return p;
}

static int code_indent_cols(const UiTextArea *ta, int ls, int end)
{
	int p, cols = 0;
	for (p = ls; p < end; p++)
		cols += ta->text[p] == L'\t' ? 4 : 1;
	return cols;
}

static void code_insert_spaces(UiTextArea *ta, UiContext *ui, int n)
{
	int i;
	for (i = 0; i < n; i++)
		UiTextArea_Char(ta, ui, L' ');
}

int UiCodeEdit_Key(UiCodeEdit *ce, UiContext *ui, UINT vk)
{
	UiTextArea *ta;
	UiCodeCapture cap;
	int shift, ctrl, ls, end, col, p, editKind = 0, capture = 0, custom = 0;
	if (!ce || !ui) return 0;
	if (!code_flush_ime(ce, ui)) return 1;
	ta = &ce->ta;
	if (ui->focusId != ta->id) return UiTextArea_Key(ta, ui, vk);

	shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
	ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
	if (ctrl && (vk == 'Z' || vk == 'Y')) {
		int changed;
		if (ta->readonly) return 1;
		if (vk == 'Y' || shift) changed = UiCodeEdit_Redo(ce);
		else changed = UiCodeEdit_Undo(ce);
		if (changed) Ui_InvalidateRectPad(ui, ta->rc, 4.0f);
		return 1;
	}
	if (ctrl) {
		if (vk == 'X' || vk == 'V') {
			if (!ta->readonly) editKind = CODE_HIST_SINGLE;
			else code_history_break(ce);
		} else {
			code_history_break(ce);
		}
	} else if (vk == VK_BACK) {
		if (!ta->readonly) editKind = CODE_HIST_BACK;
	} else if (vk == VK_DELETE) {
		if (!ta->readonly) editKind = CODE_HIST_DELETE;
	} else if (vk == VK_RETURN) {
		if (!ta->readonly) editKind = CODE_HIST_SINGLE;
	} else if (vk != VK_TAB) {
		code_history_break(ce);
	}

	switch (vk) {
	case VK_TAB:
		if (Edit_HasComposition(&ta->imeEdit)) return 1;
		if (shift) {
			/* Shift+Tab: 当前行去掉最多 4 列前导缩进 */
			int rm = 0, cols = 0, oldCaret, nc;
			if (ta->readonly || ta->caret != ta->anchor) return 1;
			ls = code_line_start(ta, ta->caret);
			while (ls + rm < ta->len && cols < 4) {
				wchar_t c = ta->text[ls + rm];
				if (c == L' ') { cols++; rm++; }
				else if (c == L'\t') { cols += 4; rm++; break; }
				else break;
			}
			if (rm == 0) return 1;
			if (!code_capture_begin_range(&cap, ce, CODE_HIST_SINGLE,
				ls, ls + rm)) return 1;
			capture = 1;
			custom = 1;
			oldCaret = ta->caret;
			UiTextArea_SetCaret(ta, ls + rm);
			for (p = 0; p < rm; p++)
				UiTextArea_Key(ta, ui, VK_BACK);
			nc = oldCaret - rm;
			if (nc < ls) nc = ls;
			UiTextArea_SetCaret(ta, nc);
			break;
		}
		if (ta->readonly) return 1;
		/* Tab: 补到下一个 4 字符宽的制表位, 而不是固定插 4 个 */
		if (!code_capture_begin(&cap, ce, CODE_HIST_SINGLE)) return 1;
		capture = 1;
		custom = 1;
		ls = code_line_start(ta, ta->caret);
		col = ta->caret - ls;
		code_insert_spaces(ta, ui, 4 - col % 4);
		break;
	case VK_RETURN:
		if (ta->readonly || Edit_HasComposition(&ta->imeEdit))
			return UiTextArea_Key(ta, ui, vk);
		/* 回车保留当前行缩进 */
		if (!code_capture_begin(&cap, ce, CODE_HIST_SINGLE)) return 1;
		capture = 1;
		custom = 1;
		ls = code_line_start(ta, ta->caret);
		end = code_indent_end(ta, ls);
		col = code_indent_cols(ta, ls, end);
		UiTextArea_Key(ta, ui, VK_RETURN);
		code_insert_spaces(ta, ui, col);
		break;
	case VK_LEFT:
		if (!shift && !ctrl && ta->caret == ta->anchor) {
			ls = code_line_start(ta, ta->caret);
			end = code_indent_end(ta, ls);
			if (ta->caret > ls && ta->caret <= end) {
				p = ta->caret - 4;
				if (p < ls) p = ls;
				UiTextArea_SetCaret(ta, p);
				code_history_watch(ce);
				return 1;
			}
		}
		break;
	case VK_RIGHT:
		if (!shift && !ctrl && ta->caret == ta->anchor) {
			ls = code_line_start(ta, ta->caret);
			end = code_indent_end(ta, ls);
			if (ta->caret >= ls && ta->caret < end) {
				p = ta->caret + 4;
				if (p > end) p = end;
				UiTextArea_SetCaret(ta, p);
				code_history_watch(ce);
				return 1;
			}
		}
		break;
	case VK_HOME:
		if (!shift && !ctrl && ta->caret == ta->anchor) {
			ls = code_line_start(ta, ta->caret);
			end = code_indent_end(ta, ls);
			if (end > ls) {
				UiTextArea_SetCaret(ta, ta->caret == end ? ls : end);
				code_history_watch(ce);
				return 1;
			}
		}
		break;
	default:
		break;
	}
	if (editKind && !capture) {
		if (!code_capture_begin(&cap, ce, (unsigned char)editKind)) return 1;
		capture = 1;
	}
	if (capture) {
		if (!custom) UiTextArea_Key(ta, ui, vk);
		code_capture_commit(&cap);
		return 1;
	}
	return UiTextArea_Key(ta, ui, vk);
}

int UiCodeEdit_Char(UiCodeEdit *ce, UiContext *ui, wchar_t ch)
{
	UiCodeCapture cap;
	if (!ce || !ui) return 0;
	if (!code_flush_ime(ce, ui)) return 1;
	if (ui->focusId != ce->ta.id || ce->ta.readonly ||
	    Edit_HasComposition(&ce->ta.imeEdit) || ch == L'\r' || ch == L'\n' ||
	    ch == L'\t' || ch < 32)
		return UiTextArea_Char(&ce->ta, ui, ch);
	if (!code_capture_begin(&cap, ce, CODE_HIST_TEXT)) return 1;
	UiTextArea_Char(&ce->ta, ui, ch);
	code_capture_commit(&cap);
	return 1;
}

void UiCodeEdit_OnIme(UiCodeEdit *ce, UiContext *ui)
{
	if (ce) code_flush_ime(ce, ui);
}

void UiCodeEdit_Blink(UiCodeEdit *ce, UiContext *ui)
{
	if (ce) UiTextArea_Blink(&ce->ta, ui);
}

int UiCodeEdit_Busy(const UiCodeEdit *ce)
{
	return ce ? UiTextArea_Busy(&ce->ta) : 0;
}