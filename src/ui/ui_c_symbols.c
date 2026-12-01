#include "ui/ui_c_symbols.h"
#include <windows.h>
#include <string.h>
#include <limits.h>

enum {
	CT_EOF = 0,
	CT_IDENT,
	CT_NUMBER,
	CT_LITERAL,
	CT_PUNCT,
	CT_PP
};

typedef struct CSymToken {
	int start, end, line;
	int match;
	int braceDepth, parenDepth;
	unsigned char kind;
} CSymToken;

typedef struct CSymRec {
	int nameOff, sigOff;
	int kind, line;
	unsigned flags;
	int declOffset, nameOffset, endOffset, parent, scopeEnd;
} CSymRec;

typedef struct CSymBuild {
	CSymToken *tokens;
	int tokenCount, tokenCap;
	CSymRec *recs;
	int count, cap;
	wchar_t *pool;
	int poolLen, poolCap;
	int sourceLen;
	int failed;
} CSymBuild;

static int cs_ident_start(wchar_t c)
{
	return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || c == L'_';
}

static int cs_ident_char(wchar_t c)
{
	return cs_ident_start(c) || (c >= L'0' && c <= L'9');
}

static wchar_t cs_fold(wchar_t c)
{
	return c >= L'A' && c <= L'Z' ? (wchar_t)(c + L'a' - L'A') : c;
}

static int cs_word_is(const wchar_t *s, int n, const wchar_t *word)
{
	int i;
	for (i = 0; i < n; i++)
		if (cs_fold(s[i]) != cs_fold(word[i])) return 0;
	return word[n] == 0;
}

static int cs_token_word_is(const CSymToken *t, const wchar_t *s,
	const wchar_t *word)
{
	return t && t->kind == CT_IDENT &&
		cs_word_is(s + t->start, t->end - t->start, word);
}

static int cs_push_token(CSymBuild *b, int kind, int start, int end, int line)
{
	CSymToken *t;
	if (b->tokenCount == b->tokenCap) {
		int cap = b->tokenCap ? b->tokenCap * 2 : 512;
		CSymToken *p;
		if (cap < b->tokenCap || (SIZE_T)cap > SIZE_MAX / sizeof(*p)) {
			b->failed = 1;
			return 0;
		}
		p = b->tokens ? (CSymToken *)HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
			b->tokens, (SIZE_T)cap * sizeof(*p)) : (CSymToken *)HeapAlloc(
			GetProcessHeap(), HEAP_ZERO_MEMORY, (SIZE_T)cap * sizeof(*p));
		if (!p) { b->failed = 1; return 0; }
		b->tokens = p;
		b->tokenCap = cap;
	}
	t = &b->tokens[b->tokenCount++];
	t->kind = (unsigned char)kind;
	t->start = start;
	t->end = end;
	t->line = line;
	t->match = -1;
	t->braceDepth = t->parenDepth = 0;
	return 1;
}

static int cs_pool_add(CSymBuild *b, const wchar_t *s, int n)
{
	int at, need;
	wchar_t *p;
	if (n < 0 || n > INT_MAX - b->poolLen - 1) {
		b->failed = 1;
		return -1;
	}
	need = b->poolLen + n + 1;
	if (need > b->poolCap) {
		int cap = b->poolCap ? b->poolCap : 1024;
		while (cap < need) {
			if (cap > INT_MAX / 2) { cap = need; break; }
			cap *= 2;
		}
		p = b->pool ? (wchar_t *)HeapReAlloc(GetProcessHeap(), 0, b->pool,
			(SIZE_T)cap * sizeof(*p)) : (wchar_t *)HeapAlloc(GetProcessHeap(), 0,
			(SIZE_T)cap * sizeof(*p));
		if (!p) { b->failed = 1; return -1; }
		b->pool = p;
		b->poolCap = cap;
	}
	at = b->poolLen;
	if (n > 0) memcpy(b->pool + at, s, (SIZE_T)n * sizeof(*s));
	b->pool[at + n] = 0;
	b->poolLen = need;
	return at;
}

static int cs_pool_normalize(CSymBuild *b, const wchar_t *s, int start, int end)
{
	int i, at, n = 0, pending = 0;
	int begin = start;
	while (begin < end && (s[begin] == L' ' || s[begin] == L'\t' ||
		s[begin] == L'\r' || s[begin] == L'\n')) begin++;
	while (end > begin && (s[end - 1] == L' ' || s[end - 1] == L'\t' ||
		s[end - 1] == L'\r' || s[end - 1] == L'\n')) end--;
	if (begin == end) return cs_pool_add(b, L"", 0);
	for (i = begin; i < end; i++)
		if (s[i] == L' ' || s[i] == L'\t' || s[i] == L'\r' || s[i] == L'\n') {
			if (n) pending = 1;
		} else {
			if (pending) n++;
			n++;
			pending = 0;
		}
	at = cs_pool_add(b, L"", n);
	if (at < 0) return -1;
	n = 0;
	pending = 0;
	for (i = begin; i < end; i++) {
		if (s[i] == L' ' || s[i] == L'\t' || s[i] == L'\r' || s[i] == L'\n') {
			if (n) pending = 1;
		} else {
			if (pending) b->pool[at + n++] = L' ';
			b->pool[at + n++] = s[i];
			pending = 0;
		}
	}
	b->pool[at + n] = 0;
	return at;
}

static int cs_line_at(const CSymBuild *b, int offset)
{
	int lo = 0, hi = b->tokenCount - 1, line = 1;
	while (lo <= hi) {
		int mid = lo + (hi - lo) / 2;
		if (b->tokens[mid].start <= offset) {
			line = b->tokens[mid].line;
			lo = mid + 1;
		} else hi = mid - 1;
	}
	return line;
}

static int cs_add_rec(CSymBuild *b, const wchar_t *s, int kind,
	unsigned flags, int decl, int name, int end, int sigStart, int sigEnd,
	int parent, int scopeEnd)
{
	CSymRec *r;
	int nameOff, sigOff, nameLen = 0;
	if (b->failed) return -1;
	while (name + nameLen < b->sourceLen && cs_ident_char(s[name + nameLen])) nameLen++;
	nameOff = cs_pool_add(b, s + name, nameLen);
	if (nameOff < 0) return -1;
	sigOff = cs_pool_normalize(b, s, sigStart, sigEnd);
	if (sigOff < 0) return -1;
	if (b->count == b->cap) {
		int cap = b->cap ? b->cap * 2 : 64;
		CSymRec *p;
		if (cap < b->cap || (SIZE_T)cap > SIZE_MAX / sizeof(*p)) {
			b->failed = 1;
			return -1;
		}
		p = b->recs ? (CSymRec *)HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
			b->recs, (SIZE_T)cap * sizeof(*p)) : (CSymRec *)HeapAlloc(
			GetProcessHeap(), HEAP_ZERO_MEMORY, (SIZE_T)cap * sizeof(*p));
		if (!p) { b->failed = 1; return -1; }
		b->recs = p;
		b->cap = cap;
	}
	r = &b->recs[b->count];
	r->nameOff = nameOff;
	r->sigOff = sigOff;
	r->kind = kind;
	r->line = cs_line_at(b, name);
	r->flags = flags;
	r->declOffset = decl;
	r->nameOffset = name;
	r->endOffset = end;
	r->parent = parent;
	r->scopeEnd = scopeEnd;
	return b->count++;
}

static void cs_lex(CSymBuild *b, const wchar_t *s, int len)
{
	int i = 0, line = 1, lineHead = 1;
	while (i < len) {
		wchar_t c = s[i];
		int start = i, ln = line;
		if (c == L' ' || c == L'\t' || c == L'\r' || c == L'\n') {
			if (c == L'\n') { line++; lineHead = 1; }
			i++;
			continue;
		}
		if (c == L'/' && i + 1 < len && s[i + 1] == L'/') {
			i += 2;
			while (i < len && s[i] != L'\n') i++;
			continue;
		}
		if (c == L'/' && i + 1 < len && s[i + 1] == L'*') {
			i += 2;
			while (i + 1 < len && !(s[i] == L'*' && s[i + 1] == L'/')) {
				if (s[i] == L'\n') { line++; lineHead = 1; }
				i++;
			}
			if (i + 1 < len) i += 2;
			continue;
		}
		if (lineHead && c == L'#') {
			i++;
			while (i < len) {
				if (s[i] == L'\\' && i + 1 < len && s[i + 1] == L'\n') {
					i += 2;
					line++;
					continue;
				}
				if (s[i] == L'\\' && i + 2 < len && s[i + 1] == L'\r' &&
					s[i + 2] == L'\n') {
					i += 3;
					line++;
					continue;
				}
				if (s[i] == L'\n') break;
				if (s[i] == L'"' || s[i] == L'\'') {
					wchar_t q = s[i++];
					while (i < len && s[i] != q) {
						if (s[i] == L'\\' && i + 1 < len) i++;
						i++;
					}
					if (i < len) i++;
					continue;
				}
				if (s[i] == L'/' && i + 1 < len && s[i + 1] == L'*') {
					i += 2;
					while (i + 1 < len && !(s[i] == L'*' && s[i + 1] == L'/')) {
						if (s[i] == L'\n') line++;
						i++;
					}
					if (i + 1 < len) i += 2;
					continue;
				}
				i++;
			}
			cs_push_token(b, CT_PP, start, i, ln);
			lineHead = 0;
			continue;
		}
		lineHead = 0;
		if (cs_ident_start(c)) {
			i++;
			while (i < len && cs_ident_char(s[i])) i++;
			cs_push_token(b, CT_IDENT, start, i, ln);
			continue;
		}
		if (c >= L'0' && c <= L'9') {
			i++;
			while (i < len && (cs_ident_char(s[i]) || s[i] == L'.')) i++;
			cs_push_token(b, CT_NUMBER, start, i, ln);
			continue;
		}
		if (c == L'"' || c == L'\'') {
			wchar_t q = c;
			i++;
			while (i < len) {
				if (s[i] == L'\\' && i + 1 < len) { i += 2; continue; }
				if (s[i++] == q) break;
			}
			cs_push_token(b, CT_LITERAL, start, i, ln);
			continue;
		}
		i++;
		cs_push_token(b, CT_PUNCT, start, i, ln);
	}
}

static void cs_compute_depths(CSymBuild *b, const wchar_t *s)
{
	int *stack = NULL;
	int cap = 0, top = 0, brace = 0, paren = 0, i;
	for (i = 0; i < b->tokenCount; i++) {
		CSymToken *t = &b->tokens[i];
		int close = 0, open = 0;
		wchar_t c = 0;
		t->braceDepth = brace;
		t->parenDepth = paren;
		if (t->kind != CT_PUNCT) continue;
		if (t->end == t->start + 1) {
			c = s[t->start];
			if (c == L'(' || c == L'{' || c == L'[') open = 1;
			else if (c == L')' || c == L'}' || c == L']') close = 1;
		}
		if (open) {
			if (top == cap) {
				int nc = cap ? cap * 2 : 64;
				int *p;
				if (nc < cap || (SIZE_T)nc > SIZE_MAX / sizeof(*p)) {
					b->failed = 1;
					break;
				}
				p = stack ? (int *)HeapReAlloc(GetProcessHeap(), 0, stack,
					(SIZE_T)nc * sizeof(*p)) : (int *)HeapAlloc(GetProcessHeap(), 0,
					(SIZE_T)nc * sizeof(*p));
				if (!p) { b->failed = 1; break; }
				stack = p;
				cap = nc;
			}
			stack[top++] = i;
			if (c == L'{') brace++;
			else if (c == L'(') paren++;
		} else if (close && top > 0) {
			int j = top - 1, oi = stack[j];
			wchar_t oc = s[b->tokens[oi].start];
			if ((c == L')' && oc == L'(') || (c == L'}' && oc == L'{') ||
				(c == L']' && oc == L'[')) {
				b->tokens[oi].match = i;
				t->match = oi;
				top = j;
				if (c == L'}') brace--;
				else if (c == L')') paren--;
			}
		}
	}
	if (stack) HeapFree(GetProcessHeap(), 0, stack);
}

static int cs_is_space(wchar_t c)
{
	return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n';
}

static void cs_macro(CSymBuild *b, const wchar_t *s, const CSymToken *t)
{
	int p = t->start + 1, name, end, sigEnd;
	while (p < t->end && cs_is_space(s[p])) p++;
	if (p + 6 > t->end || !cs_word_is(s + p, 6, L"define")) return;
	p += 6;
	if (p >= t->end || !cs_is_space(s[p])) return;
	while (p < t->end && cs_is_space(s[p])) p++;
	name = p;
	if (p >= t->end || !cs_ident_start(s[p])) return;
	p++;
	while (p < t->end && cs_ident_char(s[p])) p++;
	end = p;
	sigEnd = end;
	if (p < t->end && s[p] == L'(') {
		int depth = 1;
		sigEnd = ++p;
		while (p < t->end && depth > 0) {
			if (s[p] == L'(') depth++;
			else if (s[p] == L')') depth--;
			sigEnd = ++p;
		}
	}
	cs_add_rec(b, s, UI_CSYM_MACRO, 0, t->start, name, t->end,
		t->start, sigEnd, -1, t->end);
}

static int cs_type_word(const CSymToken *t, const wchar_t *s)
{
	static const wchar_t *const words[] = {
		L"void", L"char", L"short", L"int", L"long", L"float", L"double",
		L"signed", L"unsigned", L"_Bool", L"bool", L"const", L"volatile",
		L"restrict", L"_Atomic", L"static", L"extern", L"register", L"auto",
		L"inline", L"_Noreturn", L"struct", L"union", L"enum", L"typedef",
		L"__attribute__", L"__declspec", L"alignas", L"_Alignas"
	};
	int i;
	for (i = 0; i < (int)(sizeof(words) / sizeof(words[0])); i++)
		if (cs_token_word_is(t, s, words[i])) return 1;
	return 0;
}

static int cs_control_word(const CSymToken *t, const wchar_t *s)
{
	static const wchar_t *const words[] = {
		L"if", L"else", L"for", L"while", L"do", L"switch", L"case",
		L"default", L"return", L"goto", L"break", L"continue", L"sizeof",
		L"_Alignof", L"alignof"
	};
	int i;
	for (i = 0; i < (int)(sizeof(words) / sizeof(words[0])); i++)
		if (cs_token_word_is(t, s, words[i])) return 1;
	return 0;
}

static int cs_find_function(const CSymBuild *b, const wchar_t *s,
	int start, int end, int *nameOut, int *openOut, int *closeOut)
{
	int i, baseParen = b->tokens[start].parenDepth;
	for (i = start; i < end; i++) {
		const CSymToken *t = &b->tokens[i];
		if (s[t->start] == L'=' && t->parenDepth == baseParen) break;
		if (t->kind != CT_IDENT || t->parenDepth != baseParen ||
		    i + 1 >= end || cs_control_word(t, s) || cs_type_word(t, s))
			continue;
		if (b->tokens[i + 1].kind == CT_PUNCT &&
			s[b->tokens[i + 1].start] == L'(') {
			int open = i + 1, close = b->tokens[open].match, j;
			if (close < 0 || close >= end) continue;
			for (j = close + 1; j < end; j++) {
				const CSymToken *q = &b->tokens[j];
				if (q->parenDepth != baseParen) continue;
				if (q->kind == CT_PUNCT && s[q->start] == L'=') break;
				if (q->kind == CT_IDENT && !cs_type_word(q, s) &&
					!cs_token_word_is(q, s, L"attribute") &&
					!cs_token_word_is(q, s, L"__attribute"))
					break;
			}
			if (j >= end) {
				*nameOut = i;
				*openOut = open;
				*closeOut = close;
				return 1;
			}
		}
	}
	return 0;
}

static int cs_declarator_name(const CSymBuild *b, const wchar_t *s,
	int start, int end)
{
	int i, base = b->tokens[start].parenDepth, candidate = -1;
	for (i = start; i < end; i++) {
		const CSymToken *t = &b->tokens[i];
		if (t->kind == CT_PUNCT && t->match > i) {
			int close = t->match;
			if (close >= end) close = end - 1;
			if (s[t->start] == L'(') {
				int j = i + 1, id = -1, sawStar = 0;
				while (j < close) {
					if (b->tokens[j].kind == CT_PUNCT &&
						s[b->tokens[j].start] == L'*') sawStar = 1;
					if (sawStar && b->tokens[j].kind == CT_IDENT &&
						!cs_type_word(&b->tokens[j], s) &&
						!cs_token_word_is(&b->tokens[j], s, L"const") &&
						!cs_token_word_is(&b->tokens[j], s, L"volatile")) {
						id = j;
						break;
					}
					j++;
				}
				if (id >= 0) return id;
			}
			i = close;
			continue;
		}
		if (t->kind == CT_PUNCT && t->parenDepth == base &&
			t->braceDepth == b->tokens[start].braceDepth && s[t->start] == L'=')
			return candidate;
		if (t->kind != CT_IDENT || t->parenDepth != base || cs_type_word(t, s) ||
			cs_control_word(t, s))
			continue;
		if (i + 1 < end && b->tokens[i + 1].kind == CT_PUNCT &&
			s[b->tokens[i + 1].start] == L'(' &&
			(cs_token_word_is(t, s, L"__attribute__") ||
			 cs_token_word_is(t, s, L"__declspec")))
			continue;
		candidate = i;
		if (i + 1 < end && b->tokens[i + 1].kind == CT_PUNCT &&
			(s[b->tokens[i + 1].start] == L'[' ||
			 s[b->tokens[i + 1].start] == L'='))
			break;
	}
	return candidate;
}

static void cs_each_part(CSymBuild *b, const wchar_t *s,
	int start, int end, void (*fn)(CSymBuild *, const wchar_t *, int, int, void *),
	void *user)
{
	int i, part = start;
	int baseParen = b->tokens[start].parenDepth;
	int baseBrace = b->tokens[start].braceDepth;
	for (i = start; i <= end; i++) {
		int split = i == end;
		if (!split && b->tokens[i].parenDepth == baseParen &&
			b->tokens[i].braceDepth == baseBrace &&
			b->tokens[i].kind == CT_PUNCT && s[b->tokens[i].start] == L',')
			split = 1;
		if (split) {
			int a = part, z = i;
			while (a < z && b->tokens[a].kind == CT_PUNCT &&
				s[b->tokens[a].start] == L',') a++;
			if (a < z) fn(b, s, a, z, user);
			part = i + 1;
		}
	}
}

static int cs_known_type(const CSymBuild *b, const wchar_t *s, int tok)
{
	int i;
	for (i = 0; i < b->count; i++) {
		const CSymRec *r = &b->recs[i];
		if ((r->kind == UI_CSYM_STRUCT || r->kind == UI_CSYM_UNION ||
			r->kind == UI_CSYM_ENUM || r->kind == UI_CSYM_TYPEDEF) &&
			r->nameOff >= 0 && r->nameOff < b->poolLen &&
			cs_token_word_is(&b->tokens[tok], s, b->pool + r->nameOff))
			return 1;
	}
	return 0;
}

static int cs_declaration_like(const CSymBuild *b, const wchar_t *s,
	int start, int end)
{
	int i = start, name;
	if (start >= end || cs_control_word(&b->tokens[start], s)) return 0;
	if (cs_type_word(&b->tokens[start], s)) return 1;
	if (b->tokens[start].kind == CT_IDENT && cs_known_type(b, s, start)) return 1;
	if (b->tokens[start].kind != CT_IDENT) return 0;
	if (start + 1 >= end) return 0;
	if (b->tokens[start + 1].kind == CT_PUNCT &&
		s[b->tokens[start + 1].start] == L'(') return 0;
	name = cs_declarator_name(b, s, start, end);
	if (name <= start) return 0;
	for (i = start; i < name; i++) {
		const CSymToken *t = &b->tokens[i];
		if (t->kind == CT_PUNCT && t->parenDepth == b->tokens[start].parenDepth &&
			t->braceDepth == b->tokens[start].braceDepth && s[t->start] != L'*')
			return 0;
	}
	return 1;
}

static int cs_end_offset(const CSymBuild *b, int start, int end)
{
	return end > start ? b->tokens[end - 1].end : b->tokens[start].start;
}

static void cs_record_tags(CSymBuild *b, const wchar_t *s,
	int start, int end, int parent, int scopeEnd, unsigned flags)
{
	int i;
	for (i = start; i + 1 < end; i++) {
		const CSymToken *t = &b->tokens[i];
		int kind = -1;
		if (cs_token_word_is(t, s, L"struct")) kind = UI_CSYM_STRUCT;
		else if (cs_token_word_is(t, s, L"union")) kind = UI_CSYM_UNION;
		else if (cs_token_word_is(t, s, L"enum")) kind = UI_CSYM_ENUM;
		if (kind >= 0 && b->tokens[i + 1].kind == CT_IDENT &&
			!cs_type_word(&b->tokens[i + 1], s) && i + 2 < end) {
			const CSymToken *after = &b->tokens[i + 2];
			if (after->kind != CT_PUNCT ||
				(s[after->start] != L'{' && s[after->start] != L';' &&
				 s[after->start] != L',')) continue;
			int j;
			for (j = 0; j < b->count; j++)
				if (b->recs[j].kind == kind &&
					cs_token_word_is(&b->tokens[i + 1], s, b->pool + b->recs[j].nameOff)) break;
			if (j == b->count)
				cs_add_rec(b, s, kind, flags, b->tokens[start].start,
					b->tokens[i + 1].start, cs_end_offset(b, start, end),
					b->tokens[start].start, cs_end_offset(b, start, end),
					parent, scopeEnd);
		}
	}
}

typedef struct CSymDeclContext {
	CSymBuild *b;
	const wchar_t *s;
	int start, end, parent, scopeEnd;
	unsigned flags;
	int isTypedef;
} CSymDeclContext;

static int cs_prefix_assignment(const CSymBuild *b, const wchar_t *s,
	int start, int end);

static void cs_record_part(CSymBuild *b, const wchar_t *s,
	int start, int end, void *user)
{
	CSymDeclContext *ctx = (CSymDeclContext *)user;
	int name, sigEnd, i, hasBody = 0, bodyClose = -1, tagName = -1;
	(void)b;
	for (i = start; i < end; i++) {
		if (b->tokens[i].kind == CT_PUNCT && s[b->tokens[i].start] == L'{' &&
			b->tokens[i].match > i) {
			hasBody = 1;
			bodyClose = b->tokens[i].match;
		}
		if (tagName < 0 && i + 1 < end &&
			(cs_token_word_is(&b->tokens[i], s, L"struct") ||
			 cs_token_word_is(&b->tokens[i], s, L"union") ||
			 cs_token_word_is(&b->tokens[i], s, L"enum")) &&
			b->tokens[i + 1].kind == CT_IDENT) tagName = i + 1;
	}
	name = cs_declarator_name(b, s, start, end);
	if (name < 0) return;
	if (!ctx->isTypedef && tagName >= 0 && name == tagName && !hasBody) return;
	if (hasBody && name < bodyClose &&
		!cs_prefix_assignment(b, s, start, bodyClose)) {
		int after = bodyClose + 1;
		while (after < end && cs_type_word(&b->tokens[after], s)) after++;
		if (after >= end || b->tokens[after].kind != CT_IDENT) return;
	}
	if (!ctx->isTypedef && name == start && !hasBody && start == ctx->start) return;
	sigEnd = end;
	for (i = start; i < end; i++)
		if (b->tokens[i].parenDepth == b->tokens[start].parenDepth &&
			b->tokens[i].braceDepth == b->tokens[start].braceDepth &&
			b->tokens[i].kind == CT_PUNCT && s[b->tokens[i].start] == L'=') {
			sigEnd = i;
			break;
		}
	cs_add_rec(ctx->b, s, ctx->isTypedef ? UI_CSYM_TYPEDEF :
		(ctx->flags & UI_CSYM_F_PARAMETER ? UI_CSYM_PARAMETER : UI_CSYM_VARIABLE),
		ctx->flags, b->tokens[ctx->start].start, b->tokens[name].start,
		b->tokens[ctx->end].end, b->tokens[start].start,
		cs_end_offset(b, start, sigEnd), ctx->parent, ctx->scopeEnd);
}

static void cs_record_decl(CSymBuild *b, const wchar_t *s, int start, int end,
	int parent, int scopeEnd, unsigned flags)
{
	CSymDeclContext ctx;
	int i, name, open, close, isTypedef = 0, hasStatic = 0;
	if (start >= end) return;
	for (i = start; i < end; i++) {
		if (cs_token_word_is(&b->tokens[i], s, L"typedef")) isTypedef = 1;
		if (cs_token_word_is(&b->tokens[i], s, L"static")) hasStatic = 1;
	}
	if (hasStatic) flags |= UI_CSYM_F_STATIC;
	if (cs_find_function(b, s, start, end, &name, &open, &close)) {
		int idx = cs_add_rec(b, s, UI_CSYM_FUNCTION, flags,
			b->tokens[start].start, b->tokens[name].start,
			b->tokens[close].end, b->tokens[start].start,
			b->tokens[open].start, parent, scopeEnd);
		if (idx < 0) return;
		if (close > open + 1 && !(close == open + 2 &&
			cs_token_word_is(&b->tokens[open + 1], s, L"void"))) {
			CSymDeclContext pc;
			pc.b = b; pc.s = s; pc.start = open + 1; pc.end = close;
			pc.parent = idx; pc.scopeEnd = scopeEnd;
			pc.flags = UI_CSYM_F_PARAMETER; pc.isTypedef = 0;
			cs_each_part(b, s, open + 1, close, cs_record_part, &pc);
		}
		return;
	}
	cs_record_tags(b, s, start, end, parent, scopeEnd, flags);
	ctx.b = b; ctx.s = s; ctx.start = start; ctx.end = end;
	ctx.parent = parent; ctx.scopeEnd = scopeEnd; ctx.flags = flags;
	ctx.isTypedef = isTypedef;
	cs_each_part(b, s, start, end, cs_record_part, &ctx);
}

static int cs_aggregate_body(const CSymBuild *b, const wchar_t *s,
	int start, int open)
{
	int i;
	for (i = start; i < open; i++) {
		const CSymToken *t = &b->tokens[i];
		if (t->parenDepth != b->tokens[start].parenDepth) continue;
		if (t->kind == CT_PUNCT && s[t->start] == L'=') return 0;
		if (cs_token_word_is(t, s, L"struct") || cs_token_word_is(t, s, L"union") ||
			cs_token_word_is(t, s, L"enum")) return 1;
	}
	return 0;
}

static int cs_prefix_assignment(const CSymBuild *b, const wchar_t *s,
	int start, int end)
{
	int i;
	for (i = start; i < end; i++) {
		const CSymToken *t = &b->tokens[i];
		if (t->kind == CT_PUNCT && t->parenDepth == b->tokens[start].parenDepth &&
			t->braceDepth == b->tokens[start].braceDepth && s[t->start] == L'=')
			return 1;
	}
	return 0;
}

static void cs_parse_block(CSymBuild *b, const wchar_t *s,
	int start, int end, int parent, int scopeEnd)
{
	int i = start, stmt = start;
	while (i < end && !b->failed) {
		CSymToken *t = &b->tokens[i];
		if (t->kind == CT_PUNCT && t->match > i && t->match < end &&
			s[t->start] == L'{') {
			int close = t->match;
			if (cs_aggregate_body(b, s, stmt, i)) {
				i = close + 1;
				continue;
			}
			if (cs_prefix_assignment(b, s, stmt, i)) {
				cs_parse_block(b, s, i + 1, close, parent, scopeEnd);
				i = close + 1;
				continue;
			}
			cs_parse_block(b, s, i + 1, close, parent, b->tokens[close].end);
			i = close + 1;
			stmt = i;
			continue;
		}
		if (t->kind == CT_PUNCT && s[t->start] == L';' &&
			t->parenDepth == b->tokens[start].parenDepth) {
			if (cs_declaration_like(b, s, stmt, i))
				cs_record_decl(b, s, stmt, i, parent, scopeEnd,
					UI_CSYM_F_LOCAL);
			stmt = i + 1;
		}
		i++;
	}
}

static void cs_parse_top(CSymBuild *b, const wchar_t *s)
{
	int i = 0, stmt = 0;
	while (i < b->tokenCount && !b->failed) {
		CSymToken *t = &b->tokens[i];
		if (t->kind == CT_PP) {
			if (t->braceDepth == 0) cs_macro(b, s, t);
			i++;
			stmt = i;
			continue;
		}
		if (t->braceDepth != 0) { i++; continue; }
		if (t->kind == CT_PUNCT && s[t->start] == L';') {
			if (cs_declaration_like(b, s, stmt, i))
				cs_record_decl(b, s, stmt, i, -1, 0, 0);
			i++;
			stmt = i;
			continue;
		}
		if (t->kind == CT_PUNCT && s[t->start] == L'{' && t->match > i) {
			int name, open, close, body = t->match;
			if (body < b->tokenCount && cs_find_function(b, s, stmt, i,
				&name, &open, &close) && close == i - 1) {
				int idx = cs_add_rec(b, s, UI_CSYM_FUNCTION,
					UI_CSYM_F_DEFINITION, b->tokens[stmt].start,
					b->tokens[name].start, b->tokens[body].end,
					b->tokens[stmt].start, b->tokens[open].start,
					-1, b->tokens[body].end);
				if (idx < 0) return;
				if (close > open + 1 && !(close == open + 2 &&
					cs_token_word_is(&b->tokens[open + 1], s, L"void"))) {
					CSymDeclContext pc;
					pc.b = b; pc.s = s; pc.start = open + 1; pc.end = close;
					pc.parent = idx; pc.scopeEnd = b->tokens[body].end;
					pc.flags = UI_CSYM_F_PARAMETER; pc.isTypedef = 0;
					cs_each_part(b, s, open + 1, close, cs_record_part, &pc);
				}
				{
					int j, hasStatic = 0;
					for (j = stmt; j < open; j++)
						if (cs_token_word_is(&b->tokens[j], s, L"static"))
							hasStatic = 1;
					if (hasStatic) b->recs[idx].flags |= UI_CSYM_F_STATIC;
				}
				cs_parse_block(b, s, i + 1, body, idx, b->tokens[body].end);
				i = body + 1;
				stmt = i;
				continue;
			}
			if (cs_aggregate_body(b, s, stmt, i)) {
				i = body + 1;
				continue;
			}
			i = body + 1;
			continue;
		}
		i++;
	}
	if (stmt < b->tokenCount && cs_declaration_like(b, s, stmt, b->tokenCount))
		cs_record_decl(b, s, stmt, b->tokenCount, -1, 0, 0);
}

static int cs_symbol_rank(const UiCSymbolIndex *idx, const UiCSymbol *s,
	const wchar_t *prefix, int caret)
{
	int i, n = 0, match = 3, scope = 1;
	while (prefix[n]) n++;
	if (n == 0) match = 1;
	else {
		int pref = 1, sub = 0;
		for (i = 0; i < n; i++) {
			wchar_t c = s->name[i];
			if (!c) { pref = 0; break; }
			if (cs_fold(c) != cs_fold(prefix[i])) pref = 0;
		}
		if (pref && s->name[n] == 0) match = 0;
		else if (pref) match = 1;
		else {
			for (i = 0; s->name[i]; i++) {
				int j = 0;
				while (prefix[j] && s->name[i + j] &&
					cs_fold(s->name[i + j]) == cs_fold(prefix[j])) j++;
				if (!prefix[j]) { sub = 1; break; }
			}
			if (sub) match = 2;
			else return -1;
		}
	}
	if (caret >= 0 && s->parent >= 0) {
		const UiCSymbol *p = &idx->symbols[s->parent];
		if (caret < p->declOffset || caret >= p->scopeEnd) return -1;
		if (caret < s->declOffset || caret >= s->scopeEnd) return -1;
		scope = 0;
	}
	return match * 2 + scope;
}

static int cs_query_better(const UiCSymbol *a, const UiCSymbol *b,
	const UiCSymbolIndex *idx, const wchar_t *prefix, int caret)
{
	int ra = cs_symbol_rank(idx, a, prefix, caret);
	int rb = cs_symbol_rank(idx, b, prefix, caret);
	int da, db;
	if (ra != rb) return ra < rb;
	da = caret >= 0 ? caret - a->declOffset : a->declOffset;
	db = caret >= 0 ? caret - b->declOffset : b->declOffset;
	if (da < 0) da = -da;
	if (db < 0) db = -db;
	if (da != db) return da < db;
	if (a->kind != b->kind) return a->kind < b->kind;
	return a->declOffset < b->declOffset;
}

int UiCSymbolIndex_Query(const UiCSymbolIndex *idx, const wchar_t *prefix,
	int caret, unsigned kindMask, const UiCSymbol **out, int cap)
{
	const UiCSymbol **best;
	int i, n = 0;
	if (!idx || !prefix || !out || cap <= 0) return 0;
	if (cap > 128) cap = 128;
	best = (const UiCSymbol **)HeapAlloc(GetProcessHeap(), 0,
		(SIZE_T)cap * sizeof(*best));
	if (!best) return 0;
	for (i = 0; i < idx->count; i++) {
		const UiCSymbol *s = &idx->symbols[i];
		int j;
		if (!(kindMask & (1u << s->kind)) ||
			cs_symbol_rank(idx, s, prefix, caret) < 0) continue;
		for (j = 0; j < n; j++) {
			int k;
			for (k = 0; best[j]->name[k] && s->name[k] &&
				cs_fold(best[j]->name[k]) == cs_fold(s->name[k]); k++);
			if (!best[j]->name[k] && !s->name[k]) break;
		}
		if (j < n) {
			if (cs_query_better(s, best[j], idx, prefix, caret)) best[j] = s;
			continue;
		}
		if (n < cap) {
			j = n++;
		} else {
			if (!cs_query_better(s, best[n - 1], idx, prefix, caret)) continue;
			j = n - 1;
		}
		while (j > 0 && cs_query_better(s, best[j - 1], idx, prefix, caret)) {
			best[j] = best[j - 1];
			j--;
		}
		best[j] = s;
	}
	for (i = 0; i < n; i++) out[i] = best[i];
	HeapFree(GetProcessHeap(), 0, best);
	return n;
}

void UiCSymbolIndex_Init(UiCSymbolIndex *idx)
{
	if (idx) ZeroMemory(idx, sizeof(*idx));
}

void UiCSymbolIndex_Clear(UiCSymbolIndex *idx)
{
	if (!idx) return;
	if (idx->symbols) HeapFree(GetProcessHeap(), 0, idx->symbols);
	if (idx->pool) HeapFree(GetProcessHeap(), 0, idx->pool);
	ZeroMemory(idx, sizeof(*idx));
}

void UiCSymbolIndex_Shutdown(UiCSymbolIndex *idx)
{
	UiCSymbolIndex_Clear(idx);
}

int UiCSymbolIndex_ParseWide(UiCSymbolIndex *idx, const wchar_t *text, int len)
{
	CSymBuild b;
	UiCSymbolIndex next;
	unsigned revision;
	int i;
	if (!idx || (!text && len > 0) || len < 0) return 0;
	ZeroMemory(&b, sizeof(b));
	ZeroMemory(&next, sizeof(next));
	revision = idx->revision;
	b.sourceLen = len;
	cs_lex(&b, text, len);
	cs_compute_depths(&b, text);
	if (!b.failed) cs_parse_top(&b, text);
	if (b.failed || b.tokenCount < 0) goto fail;
	if (b.count > 0) {
		next.symbols = (UiCSymbol *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
			(SIZE_T)b.count * sizeof(*next.symbols));
		if (!next.symbols) goto fail;
	}
	next.pool = b.pool;
	next.poolLen = b.poolLen;
	next.poolCap = b.poolCap;
	next.count = next.cap = b.count;
	for (i = 0; i < b.count; i++) {
		CSymRec *r = &b.recs[i];
		UiCSymbol *s = &next.symbols[i];
		s->name = next.pool + r->nameOff;
		s->signature = next.pool + r->sigOff;
		s->kind = r->kind;
		s->flags = r->flags;
		s->line = r->line;
		s->declOffset = r->declOffset;
		s->nameOffset = r->nameOffset;
		s->endOffset = r->endOffset;
		s->parent = r->parent;
		s->scopeEnd = r->scopeEnd;
	}
	b.pool = NULL;
	UiCSymbolIndex_Clear(idx);
	*idx = next;
	idx->revision = revision + 1;
	if (b.tokens) HeapFree(GetProcessHeap(), 0, b.tokens);
	if (b.recs) HeapFree(GetProcessHeap(), 0, b.recs);
	return 1;
fail:
	if (b.tokens) HeapFree(GetProcessHeap(), 0, b.tokens);
	if (b.recs) HeapFree(GetProcessHeap(), 0, b.recs);
	if (b.pool) HeapFree(GetProcessHeap(), 0, b.pool);
	if (next.symbols) HeapFree(GetProcessHeap(), 0, next.symbols);
	if (next.pool) HeapFree(GetProcessHeap(), 0, next.pool);
	return 0;
}

int UiCSymbolIndex_ParseUtf8(UiCSymbolIndex *idx, const char *text)
{
	int len, need, ok;
	wchar_t *wide;
	if (!idx || !text) return 0;
	len = lstrlenA(text);
	if (len == 0) return UiCSymbolIndex_ParseWide(idx, L"", 0);
	need = MultiByteToWideChar(CP_UTF8, 0, text, len, NULL, 0);
	if (need <= 0) return 0;
	wide = (wchar_t *)HeapAlloc(GetProcessHeap(), 0,
		(SIZE_T)(need + 1) * sizeof(*wide));
	if (!wide) return 0;
	need = MultiByteToWideChar(CP_UTF8, 0, text, len, wide, need);
	if (need <= 0) {
		HeapFree(GetProcessHeap(), 0, wide);
		return 0;
	}
	wide[need] = 0;
	ok = UiCSymbolIndex_ParseWide(idx, wide, need);
	HeapFree(GetProcessHeap(), 0, wide);
	return ok;
}

const UiCSymbol *UiCSymbolIndex_At(const UiCSymbolIndex *idx, int ordinal)
{
	return idx && ordinal >= 0 && ordinal < idx->count ? &idx->symbols[ordinal] : NULL;
}

const UiCSymbol *UiCSymbolIndex_FindAt(const UiCSymbolIndex *idx, int offset)
{
	const UiCSymbol *best = NULL;
	int i;
	if (!idx) return NULL;
	for (i = 0; i < idx->count; i++) {
		const UiCSymbol *s = &idx->symbols[i];
		int n = 0;
		while (s->name[n]) n++;
		if (offset >= s->nameOffset && offset < s->nameOffset + n &&
			(!best || s->nameOffset > best->nameOffset)) best = s;
	}
	return best;
}
