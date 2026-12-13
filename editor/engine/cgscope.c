// cgscope.c: names to their declarations in C and C² (see cgscope.h)
#include "cgscope.h"
#include <stdlib.h>
#include <string.h>

typedef struct cgs_tok { int pos, end; char c; } cgs_tok;   // c: 'i' a name, 'n' a number, 's' a string or char, else the punctuation
typedef struct cgs_frame { int mark, close_depth; int kind; } cgs_frame;   // kind: 0 a block, 1 params, 2 a for's
enum { CGS_BLOCK, CGS_PARAMS, CGS_FOR };

typedef struct cgs {
    const char *src; int len;
    cgs_tok *t; int nt, capt;
    cg_scope *s;
    int *active; int nactive, capactive;  // the declarations seen now, in order (a frame's are dropped with it)
    cgs_frame fr[256]; int nfr;
    char types[512][48]; int ntypes;      // typedef names and struct / union / enum tags
} cgs;

static bool cgs_isid(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || (c >= '0' && c <= '9') || (unsigned char)c >= 0x80; }

static void cgs_tokens(cgs *g) {
    const char *s = g->src;
    int n = g->len;
    bool line_start = true;
    for (int i = 0; i < n; ) {
        char c = s[i];
        if (c == '\n') { line_start = true; i++; continue; }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v') { i++; continue; }
        if (c == '/' && i + 1 < n && s[i + 1] == '/') { while (i < n && s[i] != '\n') i++; continue; }
        if (c == '/' && i + 1 < n && s[i + 1] == '*') { i += 2; while (i + 1 < n && !(s[i] == '*' && s[i + 1] == '/')) i++; i += 2; continue; }
        if (c == '#' && line_start) {     // a preprocessor line: a #define's name is a declaration (a token 'D'), the rest left out
            int j = i + 1;
            while (j < n && (s[j] == ' ' || s[j] == '\t')) j++;
            if (!strncmp(s + j, "define", 6) && j + 6 < n && (s[j + 6] == ' ' || s[j + 6] == '\t')) {
                j += 6;
                while (j < n && (s[j] == ' ' || s[j] == '\t')) j++;
                int a = j;
                while (j < n && cgs_isid(s[j])) j++;
                if (j > a) {
                    if (g->nt == g->capt) { g->capt = g->capt ? g->capt * 2 : 1024; g->t = realloc(g->t, sizeof *g->t * (size_t)g->capt); }
                    g->t[g->nt++] = (cgs_tok){ a, j, 'D' };
                }
            }
            while (i < n && s[i] != '\n') { if (s[i] == '\\' && i + 1 < n) i++; i++; }
            continue;
        }
        line_start = false;
        cgs_tok tk = { i, i + 1, c };
        if (cgs_isid(c) && !(c >= '0' && c <= '9')) { int j = i; while (j < n && cgs_isid(s[j])) j++; tk = (cgs_tok){ i, j, 'i' }; }
        else if (c >= '0' && c <= '9') { int j = i; while (j < n && (cgs_isid(s[j]) || s[j] == '.' || ((s[j] == '+' || s[j] == '-') && (s[j - 1] == 'e' || s[j - 1] == 'E' || s[j - 1] == 'p' || s[j - 1] == 'P')))) j++; tk = (cgs_tok){ i, j, 'n' }; }
        else if (c == '"' || c == '\'') { int j = i + 1; while (j < n && s[j] != c && s[j] != '\n') { if (s[j] == '\\') j++; j++; } tk = (cgs_tok){ i, j + 1 < n ? j + 1 : n, 's' }; }
        else if (c == '-' && i + 1 < n && s[i + 1] == '>') tk = (cgs_tok){ i, i + 2, '>' };   // -> (a member follows)
        if (g->nt == g->capt) { g->capt = g->capt ? g->capt * 2 : 1024; g->t = realloc(g->t, sizeof *g->t * (size_t)g->capt); }
        g->t[g->nt++] = tk;
        i = tk.end;
    }
}

static bool cgs_is(const cgs *g, int i, const char *w) {
    if (i < 0 || i >= g->nt || g->t[i].c != 'i') return false;
    int l = g->t[i].end - g->t[i].pos;
    return (int)strlen(w) == l && !strncmp(g->src + g->t[i].pos, w, (size_t)l);
}
static bool cgs_p(const cgs *g, int i, char c) { return i >= 0 && i < g->nt && g->t[i].c == c; }
static void cgs_name(const cgs *g, int i, char *out, int cap) {
    int l = g->t[i].end - g->t[i].pos;
    if (l >= cap) l = cap - 1;
    memcpy(out, g->src + g->t[i].pos, (size_t)l);
    out[l] = 0;
}

static const char *const KEYWORDS[] = { "if", "else", "for", "while", "do", "switch", "case", "default", "break", "continue",
    "return", "goto", "sizeof", "typedef", "struct", "union", "enum", "static", "extern", "const", "volatile", "register",
    "inline", "auto", "restrict", "_Alignof", "alignof", "_Static_assert", "static_assert", "true", "false", "NULL", "nullptr",
    "defer", "typeof", "__typeof__", "_Generic", "_Noreturn", "_Thread_local", "thread_local", "__attribute__", "asm", "__asm__" };
static const char *const TYPEWORDS[] = { "void", "char", "short", "int", "long", "float", "double", "signed", "unsigned",
    "_Bool", "bool", "size_t", "ptrdiff_t", "intptr_t", "uintptr_t", "va_list", "_Complex", "FILE" };
static const char *const QUALS[] = { "static", "extern", "const", "volatile", "register", "inline", "auto", "restrict", "_Noreturn", "_Thread_local", "thread_local" };
static bool cgs_in(const cgs *g, int i, const char *const *list, int n) { for (int k = 0; k < n; k++) if (cgs_is(g, i, list[k])) return true; return false; }
static bool cgs_keyword(const cgs *g, int i) { return cgs_in(g, i, KEYWORDS, (int)(sizeof KEYWORDS / sizeof *KEYWORDS)); }
static bool cgs_typeword(const cgs *g, int i) {
    if (cgs_in(g, i, TYPEWORDS, (int)(sizeof TYPEWORDS / sizeof *TYPEWORDS))) return true;
    if (i < 0 || i >= g->nt || g->t[i].c != 'i') return false;
    int l = g->t[i].end - g->t[i].pos;
    if (l > 2 && g->src[g->t[i].end - 2] == '_' && g->src[g->t[i].end - 1] == 't') return true;   // (int32_t, rp_world_t...)
    char nm[48];
    cgs_name(g, i, nm, sizeof nm);
    for (int k = 0; k < g->ntypes; k++) if (!strcmp(g->types[k], nm)) return true;
    return false;
}
static bool cgs_qual(const cgs *g, int i) { return cgs_in(g, i, QUALS, (int)(sizeof QUALS / sizeof *QUALS)); }

static int cgs_lookup(const cgs *g, const char *name) {   // the latest declaration of it seen now
    for (int k = g->nactive - 1; k >= 0; k--) if (!strcmp(g->s->decls[g->active[k]].name, name)) return g->active[k];
    return -1;
}
static int cgs_declare(cgs *g, int i, int kind) {
    char nm[64];
    cgs_name(g, i, nm, sizeof nm);
    int had = cgs_lookup(g, nm);
    if (had >= 0 && g->s->decls[had].depth == 0 && (kind == CGD_FUNC || kind == CGD_GLOBAL || kind == CGD_TYPE) &&
        (g->s->decls[had].kind == kind || g->s->decls[had].kind == CGD_FUNC)) return had;   // (a prototype then its definition: one)
    cg_scope *s = g->s;
    if (s->ndecls == s->capdecls) { s->capdecls = s->capdecls ? s->capdecls * 2 : 128; s->decls = realloc(s->decls, sizeof *s->decls * (size_t)s->capdecls); }
    cg_decl *d = &s->decls[s->ndecls];
    memset(d, 0, sizeof *d);
    memcpy(d->name, nm, sizeof d->name);
    d->pos = g->t[i].pos; d->end = g->t[i].end; d->kind = kind; d->shadows = had; d->scope_end = g->len;
    int depth = 0;
    for (int f = 0; f < g->nfr; f++) depth += g->fr[f].kind == CGS_BLOCK;
    d->depth = kind == CGD_PARAM && !depth ? 1 : depth;
    if (g->nactive == g->capactive) { g->capactive = g->capactive ? g->capactive * 2 : 128; g->active = realloc(g->active, sizeof *g->active * (size_t)g->capactive); }
    g->active[g->nactive++] = s->ndecls;
    if (kind == CGD_TYPE && g->ntypes < 512) { memcpy(g->types[g->ntypes], nm, 47); g->types[g->ntypes++][47] = 0; }
    return s->ndecls++;
}
static void cgs_use(cgs *g, int i) {
    char nm[64];
    cgs_name(g, i, nm, sizeof nm);
    int d = cgs_lookup(g, nm);
    cg_scope *s = g->s;
    if (s->nuses == s->capuses) { s->capuses = s->capuses ? s->capuses * 2 : 256; s->uses = realloc(s->uses, sizeof *s->uses * (size_t)s->capuses); }
    s->uses[s->nuses++] = (cg_use){ g->t[i].pos, g->t[i].end, d };
    if (d >= 0) s->decls[d].nrefs++;
}
static void cgs_push(cgs *g, int kind) { if (g->nfr < 256) g->fr[g->nfr++] = (cgs_frame){ g->nactive, 0, kind }; }
static void cgs_pop(cgs *g, int at) {   // a frame's declarations stop being seen at at
    if (!g->nfr) return;
    cgs_frame f = g->fr[--g->nfr];
    for (int k = f.mark; k < g->nactive; k++) g->s->decls[g->active[k]].scope_end = at;
    g->nactive = f.mark;
}

static int cgs_match(const cgs *g, int i) {   // the token closing the bracket at i
    char o = g->t[i].c, c = o == '(' ? ')' : o == '[' ? ']' : '}';
    int d = 0;
    for (int k = i; k < g->nt; k++) { if (g->t[k].c == o) d++; else if (g->t[k].c == c && --d == 0) return k; }
    return g->nt - 1;
}

// a declaration's start at i? -> the index of its (first) name, its base's end in *after_base; -1: not one.
// type: qualifiers, a type (words, struct X, a known or unknown type name), stars, a name, then = ; , [ ) : (
static int cgs_decl_at(const cgs *g, int i, bool in_params) {
    int k = i;
    while (cgs_qual(g, k)) k++;
    bool known = false;
    if (cgs_is(g, k, "struct") || cgs_is(g, k, "union") || cgs_is(g, k, "enum")) {
        k++;
        if (g->t[k].c == 'i' && !cgs_keyword(g, k)) k++;
        if (cgs_p(g, k, '{')) return -2;  // (a body: the caller reads it)
        known = true;
    } else if (cgs_typeword(g, k)) { while (cgs_typeword(g, k) || cgs_qual(g, k)) k++; known = true; }
    else if (k < g->nt && g->t[k].c == 'i' && !cgs_keyword(g, k)) k++;   // (a type name not seen: decided by what follows)
    else return -1;
    while (cgs_p(g, k, '*') || cgs_qual(g, k)) k++;
    if (cgs_p(g, k, '(') && cgs_p(g, k + 1, '*') && k + 2 < g->nt && g->t[k + 2].c == 'i') return k + 2;   // (a function pointer: (*name)(...))
    if (k >= g->nt || g->t[k].c != 'i' || cgs_keyword(g, k) || (!known && cgs_typeword(g, k) && !in_params)) return in_params && known ? -3 : -1;
    char f = k + 1 < g->nt ? g->t[k + 1].c : ';';
    if (f == '=' || f == ';' || f == ',' || f == '[' || f == ')' || f == ':' || f == '(') return k;
    return -1;
}

static void cgs_walk(cgs *g, int from, int to);

static void cgs_params(cgs *g, int open, int close) {   // a function's parameters: each a declaration
    int k = open + 1;
    while (k < close) {
        int e = k, d = 0;                 // this parameter's end (its comma at depth 0, or the close)
        while (e < close && !(d == 0 && g->t[e].c == ',')) { if (g->t[e].c == '(' || g->t[e].c == '[') d++; else if (g->t[e].c == ')' || g->t[e].c == ']') d--; e++; }
        int name = -1;
        for (int q = k; q < e; q++) if (g->t[q].c == 'i' && !cgs_keyword(g, q)) name = q;   // (its last name: the parameter's)
        bool only_type = name < 0 || (name == k && e == k + 1) || cgs_typeword(g, name) || cgs_qual(g, name);
        for (int q = k; q < e; q++) if (g->t[q].c == 'i' && q != name && !cgs_keyword(g, q)) {
            char nm[64]; cgs_name(g, q, nm, sizeof nm);
            if (!cgs_typeword(g, q) && !cgs_qual(g, q) && cgs_lookup(g, nm) >= 0) cgs_use(g, q);   // (an array's size, a type it knows)
        }
        if (name >= 0 && !only_type) cgs_declare(g, name, CGD_PARAM);
        k = e + 1;
    }
}

// a declaration statement from i (its first name at nm): each declarator declared, its initializer's names uses
static int cgs_declaration(cgs *g, int i, int nm, bool file, bool is_typedef) {
    (void)i;
    int k = nm;
    for (;;) {
        if (k >= g->nt) return k;
        bool fn = cgs_p(g, k + 1, '(') && file && !is_typedef;
        int kind = is_typedef ? CGD_TYPE : fn ? CGD_FUNC : file ? CGD_GLOBAL : CGD_LOCAL;
        cgs_declare(g, k, kind);
        k++;
        if (fn) {                         // a function: its parameters, then its body (or a prototype's ;)
            int close = cgs_match(g, k);
            cgs_push(g, CGS_PARAMS);
            cgs_params(g, k, close);
            k = close + 1;
            while (k < g->nt && g->t[k].c == 'i' && !cgs_is(g, k, "const")) k++;   // (attributes after it)
            if (cgs_p(g, k, '{')) {
                int end = cgs_match(g, k);
                cgs_push(g, CGS_BLOCK);
                cgs_walk(g, k + 1, end);
                cgs_pop(g, g->t[end].end);
                cgs_pop(g, g->t[end].end);
                return end + 1;
            }
            cgs_pop(g, g->t[k < g->nt ? k : g->nt - 1].pos);
            return cgs_p(g, k, ';') ? k + 1 : k;
        }
        while (cgs_p(g, k, '[')) { int c = cgs_match(g, k); for (int q = k + 1; q < c; q++) if (g->t[q].c == 'i' && !cgs_keyword(g, q)) cgs_use(g, q); k = c + 1; }
        if (cgs_p(g, k, '(') && is_typedef) k = cgs_match(g, k) + 1;   // (a function type's parameters)
        if (cgs_p(g, k, ':')) k += 2;     // (a bit field)
        if (cgs_p(g, k, '=')) {           // its initializer: names in it are uses, to its , or ; at this depth
            int d = 0;
            k++;
            while (k < g->nt && !(d == 0 && (g->t[k].c == ',' || g->t[k].c == ';'))) {
                char c = g->t[k].c;
                if (c == '(' || c == '[' || c == '{') d++;
                else if (c == ')' || c == ']' || c == '}') { if (d == 0) return k; d--; }
                else if (c == 'i' && !cgs_keyword(g, k) && !(k > 0 && (g->t[k - 1].c == '.' || g->t[k - 1].c == '>'))) cgs_use(g, k);
                k++;
            }
        }
        if (cgs_p(g, k, ',')) {           // the next declarator: stars, its name
            k++;
            while (cgs_p(g, k, '*') || cgs_qual(g, k)) k++;
            if (k < g->nt && g->t[k].c == 'i') continue;
            return k;
        }
        return cgs_p(g, k, ';') ? k + 1 : k;
    }
}

// a struct / union / enum's body at open: an enum's names declared where it is; a struct's members aren't names here
static int cgs_aggregate(cgs *g, int kw, int open, bool file) {
    int close = cgs_match(g, open);
    bool is_enum = cgs_is(g, kw, "enum");
    if (kw + 1 < open && g->t[kw + 1].c == 'i') cgs_declare(g, kw + 1, CGD_TYPE);   // its tag
    for (int k = open + 1; k < close; k++) {
        if (is_enum && g->t[k].c == 'i' && (g->t[k - 1].c == '{' || g->t[k - 1].c == ',')) cgs_declare(g, k, file ? CGD_GLOBAL : CGD_LOCAL);
        else if (g->t[k].c == 'i' && !cgs_keyword(g, k) && !(g->t[k - 1].c == '.' || g->t[k - 1].c == '>')) {
            char nm[64]; cgs_name(g, k, nm, sizeof nm);
            int d = cgs_lookup(g, nm);    // (a member's type, an array's size, an enum's value: names it knows are uses)
            if (d >= 0 && (is_enum || g->s->decls[d].kind == CGD_TYPE || g->s->decls[d].kind == CGD_GLOBAL)) cgs_use(g, k);
        }
    }
    return close;
}

static void cgs_walk(cgs *g, int from, int to) {
    bool start = true;                    // a statement starts here
    for (int i = from; i < to && i < g->nt; ) {
        cgs_tok *t = &g->t[i];
        bool file = g->nfr == 0;
        if (t->c == 'D') { cgs_declare(g, i, CGD_GLOBAL); i++; continue; }
        if (t->c == '[' && cgs_p(g, i + 1, '[')) { int c = cgs_match(g, i); i = c + 1; continue; }   // ([[export]]: an attribute)
        if (start && t->c == 'i') {
            if (cgs_is(g, i, "typedef")) {
                int k = i + 1, kw = -1;
                while (cgs_qual(g, k)) k++;
                if ((cgs_is(g, k, "struct") || cgs_is(g, k, "union") || cgs_is(g, k, "enum"))) { kw = k; k++; if (g->t[k].c == 'i') k++; }
                if (kw >= 0 && cgs_p(g, k, '{')) k = cgs_aggregate(g, kw, k, file) + 1;
                int semi = k, d = 0;
                while (semi < g->nt && !(d == 0 && g->t[semi].c == ';')) { if (g->t[semi].c == '(' || g->t[semi].c == '{') d++; else if (g->t[semi].c == ')' || g->t[semi].c == '}') d--; semi++; }
                int name = -1;            // its name: (*name) of a function type, else its last name
                for (int q = k; q < semi; q++) if (cgs_p(g, q, '(') && cgs_p(g, q + 1, '*') && q + 2 < semi && g->t[q + 2].c == 'i') { name = q + 2; break; }
                if (name < 0) for (int q = semi - 1; q >= k; q--) if (g->t[q].c == 'i' && !cgs_keyword(g, q)) {
                    if (q + 1 < semi && g->t[q + 1].c == '(') continue;   // (a function type: its name before its parameters)
                    name = q; break;
                }
                for (int q = k; q < semi; q++) if (q != name && g->t[q].c == 'i' && !cgs_keyword(g, q)) {
                    char nm[64]; cgs_name(g, q, nm, sizeof nm);
                    if (cgs_lookup(g, nm) >= 0) cgs_use(g, q);
                }
                if (name >= 0) cgs_declare(g, name, CGD_TYPE);
                i = semi + 1; start = true; continue;
            }
            int k = i;
            while (cgs_qual(g, k)) k++;
            if ((cgs_is(g, k, "struct") || cgs_is(g, k, "union") || cgs_is(g, k, "enum")) && (cgs_p(g, k + 1, '{') || (g->t[k + 1].c == 'i' && cgs_p(g, k + 2, '{')))) {
                int open = cgs_p(g, k + 1, '{') ? k + 1 : k + 2;
                int close = cgs_aggregate(g, k, open, file);
                int q = close + 1;        // then its declarators (struct x { } a, *b;)
                while (cgs_p(g, q, '*')) q++;
                if (q < g->nt && g->t[q].c == 'i') { i = cgs_declaration(g, i, q, file, false); start = true; continue; }
                i = cgs_p(g, q, ';') ? q + 1 : q; start = true; continue;
            }
            if (!cgs_keyword(g, i) || cgs_qual(g, i) || cgs_is(g, i, "struct") || cgs_is(g, i, "union") || cgs_is(g, i, "enum")) {
                int nm = cgs_decl_at(g, i, false);
                if (nm >= 0 && !(cgs_p(g, nm + 1, '(') && !file)) {   // (in a block, name(: a call)
                    for (int q = i; q < nm; q++) if (g->t[q].c == 'i' && !cgs_keyword(g, q) && !cgs_qual(g, q)) {   // (its type's name: a use, if it's ours)
                        char tn[64]; cgs_name(g, q, tn, sizeof tn);
                        if (cgs_lookup(g, tn) >= 0) cgs_use(g, q);
                    }
                    i = cgs_declaration(g, i, nm, file, false);
                    start = true;
                    continue;
                }
            }
            if (g->t[i].c == 'i' && cgs_p(g, i + 1, ':') && !cgs_keyword(g, i)) { i += 2; continue; }   // (a label)
        }
        start = false;
        switch (t->c) {
        case '{': {
            int end = cgs_match(g, i);
            cgs_push(g, CGS_BLOCK);
            cgs_walk(g, i + 1, end);
            cgs_pop(g, g->t[end].end);
            i = end + 1;
            start = true;
            if (g->nfr && g->fr[g->nfr - 1].kind == CGS_FOR && g->fr[g->nfr - 1].close_depth == 1) cgs_pop(g, g->t[end].end);   // (a for's body: its frame too)
            continue;
        }
        case ';':
            i++; start = true;
            if (g->nfr && g->fr[g->nfr - 1].kind == CGS_FOR && g->fr[g->nfr - 1].close_depth == 1) cgs_pop(g, g->t[i - 1].end);   // (a for's one statement)
            continue;
        case '}': i++; start = true; continue;
        case 'i':
            if (cgs_is(g, i, "for") && cgs_p(g, i + 1, '(')) {   // its parentheses: a scope (int i = 0) that its body ends
                int close = cgs_match(g, i + 1);
                cgs_push(g, CGS_FOR);
                g->fr[g->nfr - 1].close_depth = 0;
                int nm = cgs_decl_at(g, i + 2, false);
                int k = i + 2;
                if (nm >= 0) k = cgs_declaration(g, i + 2, nm, false, false);
                cgs_walk(g, k, close);
                g->fr[g->nfr - 1].close_depth = 1;   // (now its body: a block, or a statement to its ;)
                i = close + 1; start = true;
                continue;
            }
            if (cgs_is(g, i, "goto")) { i += 2; continue; }   // (its label: not a name)
            if (cgs_is(g, i, "else") || cgs_is(g, i, "do")) { i++; start = true; continue; }
            if (!cgs_keyword(g, i) && !(i > 0 && (g->t[i - 1].c == '.' || g->t[i - 1].c == '>'))) {
                if (i > 0 && (cgs_is(g, i - 1, "struct") || cgs_is(g, i - 1, "union") || cgs_is(g, i - 1, "enum"))) {
                    char nm[64]; cgs_name(g, i, nm, sizeof nm);
                    if (cgs_lookup(g, nm) >= 0) cgs_use(g, i);   // (a tag: a use when it's ours)
                } else if (!cgs_in(g, i, TYPEWORDS, (int)(sizeof TYPEWORDS / sizeof *TYPEWORDS))) cgs_use(g, i);   // (int, float: not names)
            }
            if ((cgs_is(g, i, "if") || cgs_is(g, i, "while") || cgs_is(g, i, "switch")) && cgs_p(g, i + 1, '(')) {
                int close = cgs_match(g, i + 1);
                cgs_walk(g, i + 2, close);
                i = close + 1; start = true;
                continue;
            }
            i++;
            continue;
        default: i++; continue;
        }
    }
}

bool cg_scope_build(cg_scope *s, const char *src, int len) {
    memset(s, 0, sizeof *s);
    if (!src || len < 0) return false;
    cgs *g = calloc(1, sizeof *g);
    if (!g) return false;
    g->src = src; g->len = len; g->s = s;
    cgs_tokens(g);
    cgs_walk(g, 0, g->nt);
    while (g->nfr) cgs_pop(g, len);
    free(g->t); free(g->active); free(g);
    return true;
}
void cg_scope_free(cg_scope *s) { free(s->decls); free(s->uses); memset(s, 0, sizeof *s); }

int cg_scope_at(const cg_scope *s, int pos) {
    for (int i = 0; i < s->ndecls; i++) if (pos >= s->decls[i].pos && pos < s->decls[i].end) return i;
    for (int i = 0; i < s->nuses; i++) if (pos >= s->uses[i].pos && pos < s->uses[i].end) return s->uses[i].decl;
    return -1;
}
int cg_scope_uses(const cg_scope *s, int decl, int *pos, int cap) {
    int n = 0;
    for (int i = 0; i < s->nuses; i++) if (s->uses[i].decl == decl && decl >= 0) { if (n < cap) pos[n] = s->uses[i].pos; n++; }
    return n;
}

void cg_posmap_splice(cg_posmap *m, int len, int at, int removed, int inserted) {
    memset(m, 0, sizeof *m);
    m->seg[m->n++] = (cg_seg){ 0, at, 0 };
    m->seg[m->n++] = (cg_seg){ at + removed, len + 1, inserted - removed };
}
void cg_posmap_move(cg_posmap *m, int len, int from, int to, int dest) {   // [from, to) cut, put at dest (an old position outside it)
    memset(m, 0, sizeof *m);
    int w = to - from;
    if (dest <= from) {                   // earlier: [dest, from) shifts right by w; [from, to) moves to dest
        m->seg[m->n++] = (cg_seg){ 0, dest, 0 };
        m->seg[m->n++] = (cg_seg){ dest, from, w };
        m->seg[m->n++] = (cg_seg){ from, to, dest - from };
        m->seg[m->n++] = (cg_seg){ to, len + 1, 0 };
    } else {                              // later: [to, dest) shifts left by w; [from, to) moves to dest - w
        m->seg[m->n++] = (cg_seg){ 0, from, 0 };
        m->seg[m->n++] = (cg_seg){ from, to, dest - to };
        m->seg[m->n++] = (cg_seg){ to, dest, -w };
        m->seg[m->n++] = (cg_seg){ dest, len + 1, 0 };
    }
}
static bool cgs_ws(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; }
bool cg_posmap_texts(cg_posmap *m, const char *a, int alen, const char *b, int blen) {
    memset(m, 0, sizeof *m);
    char *sa = malloc((size_t)alen + 1), *sb = malloc((size_t)blen + 1);   // their characters but spaces
    m->old_ix = malloc(sizeof(int) * ((size_t)alen + 1));   // an old byte -> its character's index (a space: the next's)
    m->new_at = malloc(sizeof(int) * ((size_t)blen + 1));   // a character's index -> its new byte
    if (!sa || !sb || !m->old_ix || !m->new_at) { free(sa); free(sb); cg_posmap_free(m); return false; }
    int na = 0, nb = 0;
    for (int i = 0; i < alen; i++) { m->old_ix[i] = na; if (!cgs_ws(a[i])) sa[na++] = a[i]; }
    m->old_ix[alen] = na;
    for (int i = 0; i < blen; i++) if (!cgs_ws(b[i])) { m->new_at[nb] = i; sb[nb++] = b[i]; }
    m->new_at[nb] = blen;
    int p = 0;                            // alike at the start, then at the end
    while (p < na && p < nb && sa[p] == sb[p]) p++;
    int q = 0;
    while (q < na - p && q < nb - p && sa[na - 1 - q] == sb[nb - 1 - q]) q++;
    int ma = na - p - q, mb = nb - p - q, rot = -1;
    if (ma == mb && ma > 0) {             // a move: the new middle is the old one rotated (X Y -> Y X)
        for (int k = 1; k < ma && rot < 0; k++)
            if (!memcmp(sb + p, sa + p + k, (size_t)(ma - k)) && !memcmp(sb + p + ma - k, sa + p, (size_t)k)) rot = k;
    }
    m->n = 0;                             // (segments in characters: map converts)
    m->seg[m->n++] = (cg_seg){ 0, p, 0 };
    if (rot > 0) {
        m->seg[m->n++] = (cg_seg){ p, p + rot, ma - rot };   // X: after Y now
        m->seg[m->n++] = (cg_seg){ p + rot, p + ma, -rot };  // Y: first now
    }
    m->seg[m->n++] = (cg_seg){ na - q, na + 1, nb - na };
    free(sa); free(sb);
    return true;
}
void cg_posmap_free(cg_posmap *m) { free(m->old_ix); free(m->new_at); m->old_ix = m->new_at = NULL; m->n = 0; }
int cg_posmap_map(const cg_posmap *m, int pos) {
    if (m->old_ix) {                      // (in characters: an old byte's, moved, then its new byte)
        if (pos < 0) return -1;
        int ix = m->old_ix[pos];
        for (int i = 0; i < m->n; i++) if (ix >= m->seg[i].from && ix < m->seg[i].to) return m->new_at[ix + m->seg[i].delta];
        return -1;
    }
    for (int i = 0; i < m->n; i++) if (pos >= m->seg[i].from && pos < m->seg[i].to) return pos + m->seg[i].delta;
    return -1;
}

static int cgs_use_at(const cg_scope *s, int pos) {   // (uses are in order: a binary search)
    int lo = 0, hi = s->nuses - 1;
    while (lo <= hi) { int m = (lo + hi) / 2; if (s->uses[m].pos == pos) return m; if (s->uses[m].pos < pos) lo = m + 1; else hi = m - 1; }
    for (int i = 0; i < s->nuses; i++) if (s->uses[i].pos == pos) return i;   // (out of order: walked)
    return -1;
}
bool cg_same_bindings(const cg_scope *a, const cg_scope *b, const cg_posmap *map, const int *except, int nexcept, int *bad_pos) {
    for (int i = 0; i < a->nuses; i++) {
        const cg_use *u = &a->uses[i];
        bool skip = false;
        for (int k = 0; k < nexcept && !skip; k++) skip = except[k] == u->pos;
        if (skip) continue;
        int np = cg_posmap_map(map, u->pos);
        if (np < 0) continue;             // (gone with the edit: nothing to keep)
        int j = cgs_use_at(b, np);
        int want = u->decl >= 0 ? cg_posmap_map(map, a->decls[u->decl].pos) : -1;
        if (u->decl >= 0 && want < 0) { if (bad_pos) *bad_pos = u->pos; return false; }   // (its declaration gone, the use left)
        int got = j >= 0 && b->uses[j].decl >= 0 ? b->decls[b->uses[j].decl].pos : -1;
        if (j < 0 || want != got) { if (bad_pos) *bad_pos = u->pos; return false; }
    }
    return true;
}
