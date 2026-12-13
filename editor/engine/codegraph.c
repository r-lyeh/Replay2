// codegraph.c: C and C² code as a node graph (codegraph.h).
#include "codegraph.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

// ---- tokens -----------------------------------------------------------------------------------------------------

enum { T_ID, T_NUM, T_STR, T_CHR, T_PUNCT, T_PP, T_EOF };
typedef struct tok { int kind, pos, len, line; } tok;

typedef struct cvar { char name[32]; int node, line, depth, reads; bool param, closed; } cvar;
typedef struct cread { int decl, node; } cread;   // (a variable's declaration -> a node reading it: wired or not, later)
typedef struct cst { int node, kind, a, b, next; } cst;   // the statements' tree (a: then / body, b: else; next: the one after)

typedef struct cann { int line, pos, end; char text[256]; } cann;   // an //@ annotation (pos: its //, end: past its line)

typedef struct ctx {
    const char *src; int len;
    tok *t; int nt, capt;
    cg_graph *g;
    const cg_metrics *m;
    cvar *vars;
    int nvars, capvars, depth;
    cread *reads;
    int nreads, capreads;
    cst *st;
    cann *ann; int nann, capann;
    int nst, capst;
    float lead_bottom;                    // (lay: how far down what leads into the list, left of it, reaches)
} ctx;

static void *codegraph__grow(void *p, int *cap, int need, size_t size) {
    if (need <= *cap) return p;
    int c = *cap ? *cap * 2 : 64;
    while (c < need) c *= 2;
    *cap = c;
    return realloc(p, size * (size_t)c);
}

static void lex(ctx *c) {
    const char *s = c->src;
    int i = 0, n = c->len, line = 1;
    bool bol = true;                      // (at a line's start: # is a directive)
    while (i < n) {
        char ch = s[i];
        if (ch == '\n') { line++; i++; bol = true; continue; }
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\f' || ch == '\v') { i++; continue; }
        if (ch == '/' && i + 1 < n && s[i + 1] == '/') {
            int a = i;
            while (i < n && s[i] != '\n') i++;
            if (i - a > 3 && s[a + 2] == '@') {   // an annotation: kept
                c->ann = (cann *)codegraph__grow(c->ann, &c->capann, c->nann + 1, sizeof *c->ann);
                cann *A = &c->ann[c->nann++];
                A->line = line; A->pos = a; A->end = i < n ? i + 1 : i;
                int l = i - a;
                while (l > 0 && (s[a + l - 1] == '\r' || s[a + l - 1] == ' ')) l--;
                snprintf(A->text, sizeof A->text, "%.*s", l < 255 ? l : 255, s + a);
            }
            continue;
        }
        if (ch == '/' && i + 1 < n && s[i + 1] == '*') {
            i += 2;
            while (i + 1 < n && !(s[i] == '*' && s[i + 1] == '/')) { if (s[i] == '\n') line++; i++; }
            i += 2;
            continue;
        }
        c->t = (tok *)codegraph__grow(c->t, &c->capt, c->nt + 2, sizeof *c->t);
        tok t = { T_PUNCT, i, 1, line };
        if (ch == '#' && bol) {           // a directive: the whole line (and its continuations)
            int j = i;
            while (j < n && s[j] != '\n') { if (s[j] == '\\' && j + 1 < n && s[j + 1] == '\n') { j += 2; line++; continue; } j++; }
            t.kind = T_PP; t.len = j - i;
            i = j;
        } else if (isalpha((unsigned char)ch) || ch == '_') {
            int j = i;
            while (j < n && (isalnum((unsigned char)s[j]) || s[j] == '_')) j++;
            if (j < n && s[j] == '"' && j - i <= 2 && (s[i] == 'f' || s[i] == 'u' || s[i] == 'L' || s[i] == 'U')) {   // f"...", u8"..."
                int k = j + 1;
                while (k < n && s[k] != '"' && s[k] != '\n') { if (s[k] == '\\') k++; k++; }
                t.kind = T_STR; t.len = k + 1 - i; i = k + 1;
            } else { t.kind = T_ID; t.len = j - i; i = j; }
        } else if (isdigit((unsigned char)ch) || (ch == '.' && i + 1 < n && isdigit((unsigned char)s[i + 1]))) {
            int j = i;
            while (j < n && (isalnum((unsigned char)s[j]) || s[j] == '.' || s[j] == '_' || ((s[j] == '+' || s[j] == '-') && (s[j - 1] == 'e' || s[j - 1] == 'E' || s[j - 1] == 'p' || s[j - 1] == 'P')))) j++;
            t.kind = T_NUM; t.len = j - i; i = j;
        } else if (ch == '"' || ch == '\'') {
            int j = i + 1;
            while (j < n && s[j] != ch && s[j] != '\n') { if (s[j] == '\\') j++; j++; }
            t.kind = ch == '"' ? T_STR : T_CHR; t.len = j + 1 - i; i = j + 1;
        } else {
            static const char *P3[] = { "<<=", ">>=", "...", NULL }, *P2[] = { "->", "++", "--", "<<", ">>", "<=", ">=", "==", "!=", "&&", "||",
                                                                              "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "::", NULL };
            int l = 1;
            for (int k = 0; P3[k]; k++) if (i + 2 < n && !strncmp(s + i, P3[k], 3)) l = 3;
            if (l == 1) for (int k = 0; P2[k]; k++) if (i + 1 < n && !strncmp(s + i, P2[k], 2)) l = 2;
            t.len = l; i += l;
        }
        if (i > n) i = n;
        if (t.pos + t.len > n) t.len = n - t.pos;
        c->t[c->nt++] = t;
        bol = false;
    }
    c->t = (tok *)codegraph__grow(c->t, &c->capt, c->nt + 1, sizeof *c->t);
    c->t[c->nt] = (tok){ T_EOF, n, 0, line };
}

static bool is(const ctx *c, int i, const char *p) {
    if (i >= c->nt) return false;
    const tok *t = &c->t[i];
    int l = (int)strlen(p);
    return t->len == l && (t->kind == T_PUNCT || t->kind == T_ID) && !strncmp(c->src + t->pos, p, (size_t)l);
}
static int codegraph__match(const ctx *c, int i) {   // the bracket closing the one at i (or nt)
    int d = 0;
    for (; i < c->nt; i++) {
        if (c->t[i].kind != T_PUNCT) continue;
        char ch = c->src[c->t[i].pos];
        if (c->t[i].len != 1) continue;
        if (ch == '(' || ch == '[' || ch == '{') d++;
        else if (ch == ')' || ch == ']' || ch == '}') { if (--d == 0) return i; }
    }
    return c->nt;
}
static int stmt_end(const ctx *c, int i, int end) {   // the ';' ending a statement from i (at depth 0), or end
    for (; i < end; i++) {
        if (c->t[i].kind != T_PUNCT || c->t[i].len != 1) continue;
        char ch = c->src[c->t[i].pos];
        if (ch == '(' || ch == '[' || ch == '{') { i = codegraph__match(c, i); continue; }
        if (ch == ';') return i;
        if (ch == '}') return i - 1;      // (a block's end with no ';' before it)
    }
    return end - 1;
}

// ---- nodes ------------------------------------------------------------------------------------------------------

static const char *codegraph__KINDS[CG_KINDS] = { "file", "function", "statement", "declaration", "call", "if", "loop", "switch",
                                       "case", "return", "jump", "label", "directive", "global", "expression" };
const char *cg_kind_name(int k) { return k >= 0 && k < CG_KINDS ? codegraph__KINDS[k] : "?"; }

int cg_rows(const cg_node *n) { return n->nins + n->ntext + n->nports + n->nouts; }

static void set_text(ctx *c, cg_node *n, int from, int to) {   // the code of tokens from .. to: one line, spaces collapsed, wrapped
    char flat[1024];
    int k = 0;
    int a = c->t[from].pos, b = to < c->nt ? c->t[to].pos + c->t[to].len : c->len;
    if (b > a + 4000) b = a + 4000;
    bool sp = false;
    for (int i = a; i < b && k < (int)sizeof flat - 1; i++) {
        char ch = c->src[i];
        if (ch == '/' && i + 1 < b && c->src[i + 1] == '/') { while (i < b && c->src[i] != '\n') i++; sp = true; continue; }   // (its comments: not shown)
        if (ch == '/' && i + 1 < b && c->src[i + 1] == '*') { i += 2; while (i + 1 < b && !(c->src[i] == '*' && c->src[i + 1] == '/')) i++; i++; sp = true; continue; }
        if (ch == '\n' || ch == '\r' || ch == '\t' || ch == ' ') { sp = k > 0; continue; }
        if (sp) { flat[k++] = ' '; sp = false; }
        if (k < (int)sizeof flat - 1) flat[k++] = ch;
    }
    flat[k] = 0;
    int per = (int)sizeof n->text[0] - 2, at = 0;
    n->ntext = 0;
    while (flat[at] && n->ntext < CG_LINES) {
        int l = (int)strlen(flat + at);
        if (l <= per) { snprintf(n->text[n->ntext++], sizeof n->text[0], "%.*s", per, flat + at); break; }
        int cut = per;                    // (at a space or a comma if there's one near)
        for (int j = per; j > per / 2; j--) if (flat[at + j] == ' ' || flat[at + j] == ',') { cut = j + 1; break; }
        if (n->ntext == CG_LINES - 1) { snprintf(n->text[n->ntext++], sizeof n->text[0], "%.*s~", per - 1, flat + at); break; }
        snprintf(n->text[n->ntext++], sizeof n->text[0], "%.*s", cut, flat + at);
        at += cut;
        while (flat[at] == ' ') at++;
    }
}

static int add_node(ctx *c, int kind, int from, int to, const char *title) {
    cg_graph *g = c->g;
    g->nodes = (cg_node *)codegraph__grow(g->nodes, &g->capnodes, g->nnodes + 1, sizeof *g->nodes);
    cg_node *n = &g->nodes[g->nnodes];
    memset(n, 0, sizeof *n);
    n->kind = kind;
    n->frame = g->nframes - 1;
    n->line = c->t[from].line;
    n->end_line = c->t[to < c->nt ? to : c->nt - 1].line;
    n->pos = c->t[from].pos;
    n->end = to < c->nt ? c->t[to].pos + c->t[to].len : c->len;
    n->full_end = n->end;
    n->prev = n->next = -1;
    n->alpha = 1;
    n->tag_pos = n->tag_end = n->tags_pos = -1;
    n->parent = -1;
    snprintf(n->title, sizeof n->title, "%s", title);
    n->flow_in = n->flow_out = kind != CG_DIRECTIVE && kind != CG_GLOBAL && kind != CG_EXPR;
    if (kind == CG_FUNC) n->flow_in = false;
    if (kind == CG_RETURN || kind == CG_JUMP) n->flow_out = false;
    if (kind == CG_IF) { n->port[0] = CG_THEN; n->port[1] = CG_ELSE; n->nports = 2; }
    if (kind == CG_LOOP || kind == CG_SWITCH) { n->port[0] = CG_BODY; n->nports = 1; }
    set_text(c, n, from, to);
    if (kind != CG_FUNC && kind != CG_DIRECTIVE && kind != CG_GLOBAL && kind != CG_EXPR) g->statements++;
    return g->nnodes++;
}

static int add_st(ctx *c, int node, int kind) {
    c->st = (cst *)codegraph__grow(c->st, &c->capst, c->nst + 1, sizeof *c->st);
    c->st[c->nst] = (cst){ node, kind, -1, -1, -1 };
    return c->nst++;
}

// ---- variables: declared, read ----------------------------------------------------------------------------------

static bool keyword(const char *s, int l) {
    static const char *K[] = { "if", "else", "for", "while", "do", "switch", "case", "default", "return", "break", "continue",
                               "goto", "sizeof", "struct", "union", "enum", "typedef", "static", "const", "volatile", "extern",
                               "register", "inline", "signed", "unsigned", "true", "false", "NULL", "void", "char", "short",
                               "int", "long", "float", "double", "bool", "_Bool", "auto", "restrict", NULL };
    for (int i = 0; K[i]; i++) if ((int)strlen(K[i]) == l && !strncmp(K[i], s, (size_t)l)) return true;
    return false;
}

static void declare(ctx *c, int node, int tk, bool param) {
    const tok *t = &c->t[tk];
    if (t->len >= 32) return;
    c->vars = (cvar *)codegraph__grow(c->vars, &c->capvars, c->nvars + 1, sizeof *c->vars);
    cvar *v = &c->vars[c->nvars++];
    memset(v, 0, sizeof *v);
    memcpy(v->name, c->src + t->pos, (size_t)t->len);
    v->node = node; v->line = t->line; v->depth = c->depth; v->param = param;
}

static int find_var(const ctx *c, const char *s, int l) {
    for (int i = c->nvars - 1; i >= 0; i--) if (!c->vars[i].closed && (int)strlen(c->vars[i].name) == l && !strncmp(c->vars[i].name, s, (size_t)l)) return i;
    return -1;
}

static void close_from(ctx *c, int from) { for (int i = from; i < c->nvars; i++) c->vars[i].closed = true; }   // (a scope's end: its names kept for their wires)

// a declaration's names (tokens from .. to: a declaration, its initializers skipped): `rp_node *a = f(), b[4];`
static void decl_names(ctx *c, int node, int from, int to, bool param, int *names, int *nn, int max) {
    int i = from, d = 0;
    *nn = 0;
    int last_id = -1;
    for (; i <= to; i++) {
        const tok *t = &c->t[i];
        if (t->kind == T_PUNCT && t->len == 1) {
            char ch = c->src[t->pos];
            if (ch == '(' || ch == '[' || ch == '{') {
                if (ch == '(' && d == 0 && last_id >= 0 && !param) return;   // (a call: not a declaration)
                i = codegraph__match(c, i); continue;
            }
            if (ch == '=' || ch == ',' || ch == ';') {
                if (last_id >= 0 && *nn < max) names[(*nn)++] = last_id;
                last_id = -1;
                if (ch == '=') {          // (its initializer: to the next ',' at depth 0)
                    for (i++; i <= to; i++) {
                        const tok *u = &c->t[i];
                        if (u->kind != T_PUNCT || u->len != 1) continue;
                        char e = c->src[u->pos];
                        if (e == '(' || e == '[' || e == '{') { i = codegraph__match(c, i); continue; }
                        if (e == ',' || e == ';') { i--; break; }
                    }
                }
                continue;
            }
        }
        if (t->kind == T_ID && !keyword(c->src + t->pos, t->len)) last_id = i;
    }
    if (last_id >= 0 && *nn < max && i > to) names[(*nn)++] = last_id;
    (void)node;
}

// is the statement from .. to a declaration? (type words, then a name, then = , ; or [)
static bool is_decl(const ctx *c, int from, int to) {
    int ids = 0;
    for (int i = from; i <= to; i++) {
        const tok *t = &c->t[i];
        if (t->kind == T_ID) { ids++; continue; }
        if (t->kind == T_PUNCT && t->len == 1 && c->src[t->pos] == '*') continue;
        if (t->kind == T_PUNCT && t->len == 1 && strchr("=;,[", c->src[t->pos])) return ids >= 2;
        return false;
    }
    return ids >= 2;
}

// the names a node reads (tokens from .. to; skip: a member's name, a declared name)
static void reads(ctx *c, int node, int from, int to, const int *skip, int nskip) {
    for (int i = from; i <= to && i < c->nt; i++) {
        const tok *t = &c->t[i];
        if (t->kind != T_ID) continue;
        if (i > 0 && (is(c, i - 1, ".") || is(c, i - 1, "->"))) continue;
        bool s = false;
        for (int k = 0; k < nskip; k++) if (skip[k] == i) s = true;
        if (s) continue;
        int v = find_var(c, c->src + t->pos, t->len);
        if (v < 0 || c->vars[v].node == node) continue;
        bool had = false;
        for (int k = c->nreads - 1; k >= 0 && c->reads[k].node == node; k--) if (c->reads[k].decl == v) had = true;
        if (had) continue;
        c->reads = (cread *)codegraph__grow(c->reads, &c->capreads, c->nreads + 1, sizeof *c->reads);
        c->reads[c->nreads++] = (cread){ v, node };
        c->vars[v].reads++;
    }
}

// ---- statements -------------------------------------------------------------------------------------------------

static int parse_list(ctx *c, int *i, int end);

// a statement's expression nodes: the call it is (f(...)), sets (x = f(...)) or returns, each argument more than a name,
// a member, a literal or -number its own node (reading its variables: their tokens into skip, for the statement's reads)
static bool simple_arg(const ctx *c, int a0, int a1) {
    if (a0 == a1) return c->t[a0].kind != T_PUNCT;                       // (a name, a number, a string)
    if ((is(c, a0, "-") || is(c, a0, "&")) && a1 == a0 + 1) return c->t[a1].kind != T_PUNCT;
    if (c->t[a0].kind != T_ID) return false;
    for (int k = a0 + 1; k <= a1; k += 2)                                // (a.b->c)
        if (!(is(c, k, ".") || is(c, k, "->")) || k + 1 > a1 || c->t[k + 1].kind != T_ID) return false;
    return true;
}
static void exprs(ctx *c, int node, int s, int e, int *skip, int *nskip, int maxskip) {
    int k = s, close_at = is(c, e, ";") ? e - 1 : e;
    if (is(c, s, "return")) k = s + 1;
    else {
        for (int j = s; j <= e; j++) {    // (after an assignment at depth 0)
            if (is(c, j, "(") || is(c, j, "[") || is(c, j, "{")) { j = codegraph__match(c, j); continue; }
            const tok *t = &c->t[j];
            if (t->kind == T_PUNCT && (t->len == 1 ? c->src[t->pos] == '=' : (t->len == 2 && c->src[t->pos + 1] == '=' && strchr("+-*/%&|^", c->src[t->pos])))) { k = j + 1; break; }
        }
    }
    if (k + 1 > close_at || c->t[k].kind != T_ID || !is(c, k + 1, "(") || codegraph__match(c, k + 1) != close_at) return;   // (not a call, or more than one)
    int slot = 0;
    for (int a0 = k + 2; a0 < close_at; ) {
        int a1 = a0;
        while (a1 < close_at && !is(c, a1, ",")) { if (is(c, a1, "(") || is(c, a1, "[") || is(c, a1, "{")) a1 = codegraph__match(c, a1); a1++; }
        slot++;
        int last = a1 - 1;
        if (last >= a0 && !simple_arg(c, a0, last)) {
            char title[48] = "expression";
            if (c->t[a0].kind == T_ID && is(c, a0 + 1, "(")) snprintf(title, sizeof title, "%.*s", c->t[a0].len < 46 ? c->t[a0].len : 46, c->src + c->t[a0].pos);
            int x = add_node(c, CG_EXPR, a0, last, title);
            cg_node *xn = &c->g->nodes[x];
            xn->parent = node; xn->slot = slot;
            xn->frame = c->g->nodes[node].frame;
            reads(c, x, a0, last, NULL, 0);
            for (int j = a0; j <= last && *nskip < maxskip; j++) if (c->t[j].kind == T_ID) skip[(*nskip)++] = j;
        }
        a0 = a1 + 1;
    }
}

static void title_of(ctx *c, int from, int to, char *out, int cap, int *kind) {   // a plain statement's title: what it calls or sets
    if (c->t[from].kind == T_ID && is(c, from + 1, "(")) {
        snprintf(out, (size_t)cap, "%.*s", c->t[from].len, c->src + c->t[from].pos);
        *kind = CG_CALL;
        return;
    }
    for (int i = from; i <= to; i++) {   // an assignment: its target
        const tok *t = &c->t[i];
        if (t->kind == T_PUNCT && (t->len == 1 ? c->src[t->pos] == '=' : (t->len == 2 && c->src[t->pos + 1] == '=' && strchr("+-*/%&|^", c->src[t->pos])))) {
            int a = c->t[from].pos, b = c->t[i - 1 >= from ? i - 1 : from].pos + c->t[i - 1 >= from ? i - 1 : from].len;
            snprintf(out, (size_t)cap, "%.*s %.*s", b - a < 36 ? b - a : 36, c->src + a, t->len, c->src + t->pos);
            return;
        }
        if (t->kind == T_PUNCT && t->len == 1 && strchr("([{", c->src[t->pos])) i = codegraph__match(c, i);
    }
    if (is(c, to, "++") || is(c, to, "--") || (to > from && (is(c, to - 1, "++") || is(c, to - 1, "--")))) { snprintf(out, (size_t)cap, "%.*s", c->t[from].len, c->src + c->t[from].pos); return; }
    snprintf(out, (size_t)cap, "statement");
}

static int parse_stmt0(ctx *c, int *i, int end, int *tail);
static int parse_stmt(ctx *c, int *i, int end, int *tail) {   // (and where the whole statement ends: a compound's body too)
    int s = *i;
    int st = parse_stmt0(c, i, end, tail);
    if (st >= 0 && !is(c, s, "{") && *i - 1 < c->nt && *i > s) {
        const tok *t = &c->t[*i - 1];
        c->g->nodes[c->st[st].node].full_end = t->pos + t->len;
    }
    return st;
}

static int parse_stmt0(ctx *c, int *i, int end, int *tail) {   // a statement's tree (its first, and the list's last: *tail)
    int s = *i;
    *tail = -1;
    if (s >= end) return -1;
    if (is(c, s, ";")) { (*i)++; return -1; }
    if (is(c, s, "{")) {                  // a block: its statements, spliced in (its names end with it)
        int e = codegraph__match(c, s);
        int k = s + 1, nv = c->nvars;
        c->depth++;
        int first = parse_list(c, &k, e < end ? e : end);
        c->depth--;
        close_from(c, nv);
        *i = e + 1;
        int t = first;
        while (t >= 0 && c->st[t].next >= 0) t = c->st[t].next;
        *tail = t;
        return first;
    }
    if (is(c, s, "if") && is(c, s + 1, "(")) {
        int ce = codegraph__match(c, s + 1);
        char title[48] = "if";
        int n = add_node(c, CG_IF, s, ce, title);
        reads(c, n, s + 2, ce - 1, NULL, 0);
        int st = add_st(c, n, CG_IF), k = ce + 1, t;
        c->depth++; int nv = c->nvars;
        { int sub = parse_stmt(c, &k, end, &t); c->st[st].a = sub; }   // (c->st may move: set after)
        close_from(c, nv); c->depth--;
        if (is(c, k, "else")) {
            k++;
            c->depth++; nv = c->nvars;
            { int sub = parse_stmt(c, &k, end, &t); c->st[st].b = sub; }   // (c->st may move: set after)
            close_from(c, nv); c->depth--;
        }
        *i = k;
        *tail = st;
        return st;
    }
    if ((is(c, s, "for") || is(c, s, "while")) && is(c, s + 1, "(")) {
        int ce = codegraph__match(c, s + 1);
        int n = add_node(c, CG_LOOP, s, ce, is(c, s, "for") ? "for" : "while");
        int nv = c->nvars;
        c->depth++;
        if (is(c, s, "for")) {            // (its first part may declare: for (int i = 0; ...))
            int semi = stmt_end(c, s + 2, ce);
            int skip[8] = { 0 }, nn = 0;
            if (is_decl(c, s + 2, semi)) decl_names(c, n, s + 2, semi, false, skip, &nn, 8);
            reads(c, n, s + 2, ce - 1, skip, nn);
            for (int k = 0; k < nn; k++) declare(c, n, skip[k], false);
        } else reads(c, n, s + 2, ce - 1, NULL, 0);
        int st = add_st(c, n, CG_LOOP), k = ce + 1, t;
        { int sub = parse_stmt(c, &k, end, &t); c->st[st].a = sub; }   // (c->st may move: set after)
        c->depth--;
        close_from(c, nv);
        *i = k;
        *tail = st;
        return st;
    }
    if (is(c, s, "do")) {
        int k = s + 1, t;
        int n = add_node(c, CG_LOOP, s, s, "do");
        int st = add_st(c, n, CG_LOOP);
        c->depth++; int nv = c->nvars;
        { int sub = parse_stmt(c, &k, end, &t); c->st[st].a = sub; }   // (c->st may move: set after)
        close_from(c, nv); c->depth--;
        if (is(c, k, "while") && is(c, k + 1, "(")) {
            int ce = codegraph__match(c, k + 1);
            reads(c, n, k + 2, ce - 1, NULL, 0);
            char w[256];
            int a = c->t[k + 1].pos, b = c->t[ce].pos + 1;
            snprintf(w, sizeof w, "do ... while %.*s", b - a < 200 ? b - a : 200, c->src + a);
            cg_node *nd = &c->g->nodes[n];
            snprintf(nd->text[0], sizeof nd->text[0], "%.60s", w);
            nd->ntext = 1;
            k = ce + 1;
            if (is(c, k, ";")) k++;
        }
        *i = k;
        *tail = st;
        return st;
    }
    if (is(c, s, "switch") && is(c, s + 1, "(")) {
        int ce = codegraph__match(c, s + 1);
        int n = add_node(c, CG_SWITCH, s, ce, "switch");
        reads(c, n, s + 2, ce - 1, NULL, 0);
        int st = add_st(c, n, CG_SWITCH), k = ce + 1, t;
        c->depth++; int nv = c->nvars;
        { int sub = parse_stmt(c, &k, end, &t); c->st[st].a = sub; }   // (c->st may move: set after)
        close_from(c, nv); c->depth--;
        *i = k;
        *tail = st;
        return st;
    }
    if (is(c, s, "case") || is(c, s, "default")) {
        int k = s;
        while (k < end && !is(c, k, ":")) { if (is(c, k, "(")) k = codegraph__match(c, k); k++; }
        int n = add_node(c, CG_CASE, s, k, is(c, s, "case") ? "case" : "default");
        int st = add_st(c, n, CG_CASE);
        *i = k + 1;
        *tail = st;
        return st;
    }
    if (c->t[s].kind == T_ID && is(c, s + 1, ":") && !keyword(c->src + c->t[s].pos, c->t[s].len)) {
        char title[48];
        snprintf(title, sizeof title, "%.*s:", c->t[s].len < 40 ? c->t[s].len : 40, c->src + c->t[s].pos);
        int n = add_node(c, CG_LABEL, s, s + 1, title);
        int st = add_st(c, n, CG_LABEL);
        *i = s + 2;
        *tail = st;
        return st;
    }
    int e = stmt_end(c, s, end);
    if (is(c, s, "return") || is(c, s, "break") || is(c, s, "continue") || is(c, s, "goto")) {
        char title[48];
        snprintf(title, sizeof title, "%.*s", c->t[s].len, c->src + c->t[s].pos);
        int n = add_node(c, is(c, s, "return") ? CG_RETURN : CG_JUMP, s, e, title);
        if (is(c, s, "return")) {
            int skip[256], ns = 0;
            exprs(c, n, s, e, skip, &ns, 256);
            reads(c, n, s + 1, e, skip, ns);
        }
        int st = add_st(c, n, c->g->nodes[n].kind);
        *i = e + 1;
        *tail = st;
        return st;
    }
    // a declaration, or an expression (a call, an assignment...)
    int kind = CG_STMT, names[CG_PINS], nn = 0;
    char title[48];
    bool decl = is_decl(c, s, e);
    if (decl) {
        decl_names(c, -1, s, e, false, names, &nn, CG_PINS);
        if (!nn) decl = false;
    }
    if (decl) {
        kind = CG_DECL;
        int k = 0;
        title[0] = 0;
        for (int j = 0; j < nn; j++) k += snprintf(title + k, sizeof title - (size_t)k, "%s%.*s", j ? ", " : "", c->t[names[j]].len, c->src + c->t[names[j]].pos);
    } else title_of(c, s, e, title, sizeof title, &kind);
    int n = add_node(c, kind, s, e, title);
    int skip[256 + CG_PINS], ns = 0;
    if (decl) for (int j = 0; j < nn; j++) skip[ns++] = names[j];
    exprs(c, n, s, e, skip, &ns, 256 + CG_PINS);
    reads(c, n, s, e, skip, ns);
    if (decl) for (int j = 0; j < nn; j++) declare(c, n, names[j], false);
    int st = add_st(c, n, kind);
    *i = e + 1;
    *tail = st;
    return st;
}

static int parse_list(ctx *c, int *i, int end) {
    int first = -1, last = -1, prev = -1;
    while (*i < end) {
        int before = *i, t;
        int s = parse_stmt(c, i, end, &t);
        if (*i <= before) (*i) = before + 1;   // (never stuck)
        if (s < 0) continue;
        if (is(c, before, "{")) prev = -1;    // (a block's statements are siblings of each other, not of what's around it)
        else {
            int n = c->st[s].node;
            c->g->nodes[n].prev = prev;
            if (prev >= 0) c->g->nodes[prev].next = n;
            prev = n;
        }
        if (last >= 0) c->st[last].next = s; else first = s;
        last = t >= 0 ? t : s;
        while (c->st[last].next >= 0) last = c->st[last].next;
    }
    return first;
}

// ---- layout -----------------------------------------------------------------------------------------------------

typedef struct tails { int n; int node[64], port[64]; } tails;

static void size_node(ctx *c, cg_node *n) {
    const cg_metrics *m = c->m;
    float w = (float)strlen(n->title) * m->title_char_w + 40;
    for (int i = 0; i < n->ntext; i++) { float tw = (float)strlen(n->text[i]) * m->char_w + 24; if (tw > w) w = tw; }
    for (int i = 0; i < n->nins; i++) { float tw = (float)strlen(n->ins[i]) * m->char_w + 34; if (tw > w) w = tw; }
    for (int i = 0; i < n->nouts; i++) { float tw = (float)strlen(n->outs[i]) * m->char_w + 34; if (tw > w) w = tw; }
    n->w = w < m->min_w ? m->min_w : w > m->max_w ? m->max_w : w;
    n->h = m->header_h + m->pad + (float)cg_rows(n) * m->row_h;
}

static void edge(ctx *c, int from, int port, int to, bool back) {
    cg_graph *g = c->g;
    g->edges = (cg_edge *)codegraph__grow(g->edges, &g->capedges, g->nedges + 1, sizeof *g->edges);
    g->edges[g->nedges++] = (cg_edge){ from, port, to, back };
}
static void wire_in(ctx *c, tails *in, int to) { for (int k = 0; k < in->n; k++) edge(c, in->node[k], in->port[k], to, false); }
static void tail_add(tails *t, int node, int port) { if (t->n < 64) { t->node[t->n] = node; t->port[t->n] = port; t->n++; } }

// lays out a list from (x, y): what flows into it (in), what flows out of it (out); the room it took (maxx, maxy)
static void lay(ctx *c, int st, float x0, float y, tails *in, tails *out, float *maxx, float *maxy) {
    const cg_metrics *m = c->m;
    tails cur = *in;
    float x = x0, prev_right = x0 - m->gap_x, prev_bottom = c->lead_bottom > y ? c->lead_bottom : y;   // (the statement before: its whole column, for expressions left of the next)
    *maxx = x0; *maxy = y;
    for (; st >= 0; st = c->st[st].next) {
        cg_node *n = &c->g->nodes[c->st[st].node];
        int id = c->st[st].node;
        if (x > x0 && x - x0 > m->wrap_w) { x = x0; y = *maxy + m->gap_y * 2; }   // (too long: on a new row)
        n->x = x; n->y = y;
        if (n->flow_in) wire_in(c, &cur, id);
        cur.n = 0;
        float right = x + n->w, bottom = y + n->h;
        float ebottom = bottom;
        for (int k = id + 1, first = 1; k < c->g->nnodes && c->g->nodes[k].kind == CG_EXPR; k++) {   // (its expressions: under it, a little left:
            cg_node *xn = &c->g->nodes[k];                                                          //  their values flow right, up into it)
            if (xn->parent != id) continue;
            float ex = x - m->gap_x / 3 - xn->w;
            float ey = ebottom + (first ? m->gap_y / 2 : m->gap_y / 3);
            if (ex < prev_right + m->gap_x / 3 && ey < prev_bottom + m->gap_y / 3) ey = prev_bottom + m->gap_y / 3;   // (clear of the one before's)
            xn->x = ex; xn->y = ey;
            first = 0;
            ebottom = ey + xn->h;
            if (ebottom > bottom) bottom = ebottom;
        }
        int kind = c->st[st].kind;
        if (kind == CG_IF) {
            tails tin = { 0 }, t1 = { 0 }, t2 = { 0 };
            float mx1, my1, mx2, my2;
            tail_add(&tin, id, CG_THEN);
            c->lead_bottom = y + n->h;
            if (c->st[st].a >= 0) lay(c, c->st[st].a, x + n->w + m->gap_x, y, &tin, &t1, &mx1, &my1); else { t1 = tin; mx1 = right; my1 = bottom; }
            float ey = (my1 > bottom ? my1 : bottom) + m->gap_y;
            tails ein = { 0 };
            tail_add(&ein, id, CG_ELSE);
            c->lead_bottom = ey;
            if (c->st[st].b >= 0) lay(c, c->st[st].b, x + n->w + m->gap_x, ey, &ein, &t2, &mx2, &my2); else { t2 = ein; mx2 = right; my2 = bottom; }
            for (int k = 0; k < t1.n; k++) tail_add(&cur, t1.node[k], t1.port[k]);
            for (int k = 0; k < t2.n; k++) tail_add(&cur, t2.node[k], t2.port[k]);
            if (mx1 > right) right = mx1;
            if (mx2 > right) right = mx2;
            if (my1 > bottom) bottom = my1;
            if (my2 > bottom) bottom = my2;
        } else if (kind == CG_LOOP || kind == CG_SWITCH) {
            tails bin = { 0 }, bt = { 0 };
            float mx, my;
            tail_add(&bin, id, CG_BODY);
            if (c->st[st].a >= 0) {
                c->lead_bottom = y + n->h + m->gap_y;
                lay(c, c->st[st].a, x + m->gap_x / 2, y + n->h + m->gap_y, &bin, &bt, &mx, &my);
                if (kind == CG_LOOP) for (int k = 0; k < bt.n; k++) edge(c, bt.node[k], bt.port[k], id, true);   // (round again)
                if (mx > right) right = mx;
                if (my > bottom) bottom = my;
            }
            tail_add(&cur, id, CG_NEXT);
        } else if (n->flow_out) tail_add(&cur, id, CG_NEXT);
        if (right > *maxx) *maxx = right;
        if (bottom > *maxy) *maxy = bottom;
        prev_right = right; prev_bottom = bottom;
        x = right + m->gap_x;
    }
    *out = cur;
}

// ---- the file ---------------------------------------------------------------------------------------------------

static void add_frame(ctx *c, const char *title) {
    cg_graph *g = c->g;
    g->frames = (cg_frame *)codegraph__grow(g->frames, &g->capframes, g->nframes + 1, sizeof *g->frames);
    cg_frame *f = &g->frames[g->nframes++];
    memset(f, 0, sizeof *f);
    snprintf(f->title, sizeof f->title, "%s", title);
    f->head = -1;
    f->tag_pos = f->tag_end = -1;
}

void cg_frame_fit(cg_graph *g, int frame, float pad) {   // a frame made to hold its nodes, comments and ties, wherever they are
    cg_frame *f = &g->frames[frame];
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    for (int i = 0; i < g->nnodes; i++) {
        cg_node *n = &g->nodes[i];
        if (n->frame != frame) continue;
        if (n->x < x0) x0 = n->x;
        if (n->y < y0) y0 = n->y;
        if (n->x + n->w > x1) x1 = n->x + n->w;
        if (n->y + n->h > y1) y1 = n->y + n->h;
    }
    for (int k = 0; k < g->ncomments; k++) {
        cg_comment *m = &g->comments[k];
        if (m->frame != frame) continue;
        if (m->x < x0) x0 = m->x;
        if (m->y < y0) y0 = m->y;
        if (m->x + m->w > x1) x1 = m->x + m->w;
        if (m->y + m->h > y1) y1 = m->y + m->h;
    }
    for (int k = 0; k < g->nties; k++) {
        cg_tie *t = &g->ties[k];
        if (t->frame != frame) continue;
        if (t->x - 8 < x0) x0 = t->x - 8;
        if (t->y - 8 < y0) y0 = t->y - 8;
        if (t->x + 8 > x1) x1 = t->x + 8;
        if (t->y + 8 > y1) y1 = t->y + 8;
    }
    if (x1 < x0) { f->x = f->y = f->w = f->h = 0; return; }
    f->x = x0 - pad; f->y = y0 - pad - 22; f->w = x1 - x0 + pad * 2; f->h = y1 - y0 + pad * 2 + 22;
}

static void frame_bounds(ctx *c, int frame, float pad) {
    cg_frame *f = &c->g->frames[frame];
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    for (int i = 0; i < c->g->nnodes; i++) {
        cg_node *n = &c->g->nodes[i];
        if (n->frame != frame) continue;
        if (n->x < x0) x0 = n->x;
        if (n->y < y0) y0 = n->y;
        if (n->x + n->w > x1) x1 = n->x + n->w;
        if (n->y + n->h > y1) y1 = n->y + n->h;
    }
    if (x1 < x0) { f->x = f->y = f->w = f->h = 0; return; }
    f->x = x0 - pad; f->y = y0 - pad - 22; f->w = x1 - x0 + pad * 2; f->h = y1 - y0 + pad * 2 + 22;
}

void cg_metrics_default(cg_metrics *m) {
    m->header_h = 24; m->row_h = 20; m->pad = 6; m->char_w = 6.4f; m->title_char_w = 7.2f;
    m->gap_x = 46; m->gap_y = 26; m->min_w = 120; m->max_w = 420; m->wrap_w = 2600;
}

typedef struct fnrec { int head, body, frame, open, close; } fnrec;   // (open, close: its braces' bytes)

// a function's ///@param and ///@return lines (right above it): its header gets an output for each parameter named
// there ("speed: double", its type from the signature, or the line's), its returns an input for the value's name, and
// the expressions here that call it their output named so
static void types(ctx *c, const fnrec *fn, const fnrec *fns, int nfns) {
    cg_graph *g = c->g;
    cg_node *h = &g->nodes[fn->head];
    char ret[32] = "";
    bool any = false;
    int first = h->nouts, ls = h->pos;                      // (the lines above, while they're ///)
    while (ls > 0) {
        int pe = ls - 1, ps = pe;         // (the line before: ps .. pe)
        while (ps > 0 && c->src[ps - 1] != '\n') ps--;
        int k = ps;
        while (k < pe && (c->src[k] == ' ' || c->src[k] == '\t')) k++;
        if (pe - k < 3 || strncmp(c->src + k, "///", 3)) break;
        char line[200];
        snprintf(line, sizeof line, "%.*s", pe - k - 3 < 198 ? pe - k - 3 : 198, c->src + k + 3);
        char *r = strchr(line, '\r'); if (r) *r = 0;
        char a[64] = "", b[64] = "";
        if (sscanf(line, " @param %63s %63s", a, b) >= 1 && h->nouts < CG_PINS) {
            const char *sig = g->frames[fn->frame].title, *p = strchr(sig, '(');   // (its type in the signature: what's before its name)
            char type[48] = "";
            for (const char *q = p; q && *q && !type[0]; ) {
                const char *e = q + 1;
                while (*e && *e != ',' && *e != ')') e++;
                const char *nm = e;
                while (nm > q + 1 && (nm[-1] == ' ')) nm--;
                const char *ns = nm;
                while (ns > q + 1 && (isalnum((unsigned char)ns[-1]) || ns[-1] == '_')) ns--;
                if ((int)strlen(a) == (int)(nm - ns) && !strncmp(ns, a, (size_t)(nm - ns))) {
                    const char *ts = q + 1;
                    while (*ts == ' ') ts++;
                    const char *te = ns;
                    while (te > ts && te[-1] == ' ') te--;
                    snprintf(type, sizeof type, "%.*s", (int)(te - ts), ts);
                }
                q = *e == ',' ? e : NULL;
            }
            if (!type[0] && b[0]) snprintf(type, sizeof type, "%s", b);
            snprintf(h->outs[h->nouts++], sizeof h->outs[0], "%.12s%s%.17s", a, type[0] ? ": " : "", type);
            any = true;
        } else if (sscanf(line, " @return %63s", a) == 1) { snprintf(ret, sizeof ret, "%s", a); any = true; }
        ls = ps;
    }
    for (int i = first, j = h->nouts - 1; i < j; i++, j--) { char t[32]; memcpy(t, h->outs[i], 32); memcpy(h->outs[i], h->outs[j], 32); memcpy(h->outs[j], t, 32); }   // (read upwards: in their order)
    if (!any || !ret[0]) return;
    for (int i = 0; i < g->nnodes; i++) {
        cg_node *n = &g->nodes[i];
        if (n->kind == CG_RETURN && n->frame == fn->frame && n->pos > fn->open && n->pos < fn->close && n->nins < CG_PINS)   // (returns it: named)
            snprintf(n->ins[n->nins++], sizeof n->ins[0], "%s", ret);
        if (n->kind == CG_EXPR && n->nouts > 0 && !strcmp(n->title, h->title)) snprintf(n->outs[0], sizeof n->outs[0], "%s", ret);   // (calls it: its value so named)
    }
    (void)fns; (void)nfns;
}

void cg_tag_get(const char *line, const char *key, char *out, int cap) {   // "dx=40 title=a box" -> key's value
    out[0] = 0;
    int kl = (int)strlen(key);
    for (const char *p = line; *p; p++) {
        if ((p == line || p[-1] == ' ') && !strncmp(p, key, (size_t)kl) && p[kl] == '=') {
            const char *v = p + kl + 1, *e = v;
            if (!strcmp(key, "title")) e = v + strlen(v);   // (a title: to the line's end)
            else while (*e && *e != ' ') e++;
            snprintf(out, (size_t)cap, "%.*s", (int)(e - v), v);
            return;
        }
    }
}
static float tag_num(const char *line, const char *key, float def) {
    char v[64];
    cg_tag_get(line, key, v, sizeof v);
    return v[0] ? (float)atof(v) : def;
}
static unsigned tag_color(const char *line) {   // color=#rrggbb -> 0xRRGGBB + 1
    char v[16];
    cg_tag_get(line, "color", v, sizeof v);
    if (v[0] != '#' || strlen(v) != 7) return 0;
    return (unsigned)strtoul(v + 1, NULL, 16) + 1;
}
static bool tag_is(const char *text, const char *kind) {   // "//@node ..." is a node's
    int l = (int)strlen(kind);
    return !strncmp(text + 3, kind, (size_t)l) && (text[3 + l] == ' ' || !text[3 + l]);
}

static int codegraph__under(const ctx *c, int a) {   // the //@node and //@expr lines from a on, together: the last one's index
    while (a + 1 < c->nann && c->ann[a + 1].line == c->ann[a].line + 1 && c->ann[a + 1].pos == c->ann[a].end + (int)strspn(c->src + c->ann[a].end, " \t") &&
           (tag_is(c->ann[a + 1].text, "node") || tag_is(c->ann[a + 1].text, "expr"))) a++;
    return a;
}
static void tag_node(cg_node *n, const cann *A) {
    n->tag_pos = A->pos; n->tag_end = A->end;
    n->dx = tag_num(A->text, "dx", 0); n->dy = tag_num(A->text, "dy", 0);
    n->alpha = tag_num(A->text, "alpha", 1);
    n->color = tag_color(A->text);
    cg_tag_get(A->text, "via", n->via, sizeof n->via);
}

// the annotations, applied to the layout (offsets from it), and the frames made to hold what's theirs
static void annotate(ctx *c, const fnrec *fns, int nfns, float fpad) {
    cg_graph *g = c->g;
    for (int a = 0; a < c->nann; a++) {
        cann *A = &c->ann[a];
        int frame = 0;                    // (whose: the function it's in, else the file's)
        for (int f = 0; f < nfns; f++) if (A->pos > fns[f].open && A->pos < fns[f].close) frame = fns[f].frame;
        if (tag_is(A->text, "node") || tag_is(A->text, "expr")) {   // (the statements on the line right under them: //@node its, //@expr its expressions'; at=K: the K-th statement starting on it, 0 the first)
            int z = codegraph__under(c, a);
            const cann *Z = &c->ann[z];
            int first = -1;
            for (int i = 0; i < g->nnodes && first < 0; i++) {   // (the line's first statement: only spaces before it)
                cg_node *n = &g->nodes[i];
                if (n->line != Z->line + 1 || n->kind == CG_FUNC || n->kind == CG_EXPR || n->tags_pos >= 0) continue;
                bool between = true;
                for (int k = Z->end; k < n->pos; k++) if (c->src[k] != ' ' && c->src[k] != '\t') between = false;
                if (between) first = i;
            }
            if (first >= 0) {
                g->nodes[first].tags_pos = A->pos;   // (the lines go with the line's first statement)
                int on[32], non = 0;              // (the statements starting on that line, by place)
                for (int i = 0; i < g->nnodes && non < 32; i++) {
                    const cg_node *n = &g->nodes[i];
                    if (n->line == Z->line + 1 && n->kind != CG_FUNC && n->kind != CG_EXPR && n->pos >= g->nodes[first].pos) on[non++] = i;
                }
                for (int p = 1; p < non; p++) for (int q = p; q > 0 && g->nodes[on[q]].pos < g->nodes[on[q - 1]].pos; q--) { int t = on[q]; on[q] = on[q - 1]; on[q - 1] = t; }
                for (int b = a; b <= z; b++) {
                    const cann *B = &c->ann[b];
                    int at = (int)tag_num(B->text, "at", 0);
                    if (at < 0 || at >= non) continue;
                    int s = on[at];
                    if (tag_is(B->text, "node")) { if (g->nodes[s].tag_pos < 0) tag_node(&g->nodes[s], B); continue; }
                    char sl[16];
                    cg_tag_get(B->text, "slot", sl, sizeof sl);
                    int slot = atoi(sl);
                    for (int x = s + 1; x < g->nnodes; x++)
                        if (g->nodes[x].kind == CG_EXPR && g->nodes[x].parent == s && g->nodes[x].slot == slot && g->nodes[x].tag_pos < 0) tag_node(&g->nodes[x], B);
                }
            }
            a = z;
        } else if (tag_is(A->text, "frame")) {
            cg_frame *f = &g->frames[frame];
            f->dx = tag_num(A->text, "dx", 0); f->dy = tag_num(A->text, "dy", 0);
            f->tag_pos = A->pos; f->tag_end = A->end;
        } else if (tag_is(A->text, "comment")) {
            g->comments = (cg_comment *)codegraph__grow(g->comments, &g->capcomments, g->ncomments + 1, sizeof *g->comments);
            cg_comment *m = &g->comments[g->ncomments++];
            memset(m, 0, sizeof *m);
            m->frame = frame;
            m->dx = tag_num(A->text, "dx", 0); m->dy = tag_num(A->text, "dy", 0);
            m->w = tag_num(A->text, "w", 300); m->h = tag_num(A->text, "h", 120);
            m->color = tag_color(A->text);
            cg_tag_get(A->text, "title", m->title, sizeof m->title);
            m->tag_pos = A->pos; m->tag_end = A->end;
        } else if (tag_is(A->text, "tie")) {
            g->ties = (cg_tie *)codegraph__grow(g->ties, &g->capties, g->nties + 1, sizeof *g->ties);
            cg_tie *t = &g->ties[g->nties++];
            memset(t, 0, sizeof *t);
            t->frame = frame;
            cg_tag_get(A->text, "id", t->id, sizeof t->id);
            t->dx = tag_num(A->text, "dx", 0); t->dy = tag_num(A->text, "dy", 0);
            t->tag_pos = A->pos; t->tag_end = A->end;
        }
    }
    // a frame moves with all of it; then each node by its own; comments and ties from the function's header
    for (int i = 0; i < g->nnodes; i++) {
        cg_node *n = &g->nodes[i];
        cg_frame *f = n->frame >= 0 && n->frame < g->nframes ? &g->frames[n->frame] : NULL;
        if (f) { n->x += f->dx; n->y += f->dy; }
        n->x += n->dx; n->y += n->dy;
    }
    for (int k = 0; k < g->ncomments; k++) {
        cg_comment *m = &g->comments[k];
        cg_frame *f = &g->frames[m->frame];
        float ox = f->head >= 0 ? g->nodes[f->head].x - g->nodes[f->head].dx : f->x + fpad + f->dx;
        float oy = f->head >= 0 ? g->nodes[f->head].y - g->nodes[f->head].dy : f->y + fpad + 22 + f->dy;
        m->x = ox + m->dx; m->y = oy + m->dy;
    }
    for (int k = 0; k < g->nties; k++) {
        cg_tie *t = &g->ties[k];
        cg_frame *f = &g->frames[t->frame];
        float ox = f->head >= 0 ? g->nodes[f->head].x - g->nodes[f->head].dx : f->x + fpad + f->dx;
        float oy = f->head >= 0 ? g->nodes[f->head].y - g->nodes[f->head].dy : f->y + fpad + 22 + f->dy;
        t->x = ox + t->dx; t->y = oy + t->dy;
    }
    for (int f = 0; f < g->nframes; f++) cg_frame_fit(g, f, fpad);
}

bool cg_build(cg_graph *g, const char *src, int len, const cg_metrics *m) {
    memset(g, 0, sizeof *g);
    cg_metrics dm;
    if (!m) { cg_metrics_default(&dm); m = &dm; }
    if (!src) { snprintf(g->err, sizeof g->err, "no code"); return false; }
    ctx c;
    memset(&c, 0, sizeof c);
    c.src = src; c.len = len < 0 ? (int)strlen(src) : len; c.g = g; c.m = m;
    lex(&c);
    // the file's frame: directives, globals, types; then a frame for each function
    add_frame(&c, "file");
    int file_frame = 0;
    fnrec *fns = NULL;
    int nfns = 0, capfns = 0;
    int i = 0;
    while (i < c.nt) {
        const tok *t = &c.t[i];
        if (t->kind == T_PP) {
            char title[48];
            int l = 0;
            while (l < t->len && l < 46 && !isspace((unsigned char)src[t->pos + l])) l++;
            snprintf(title, sizeof title, "%.*s", l, src + t->pos);
            int n = add_node(&c, CG_DIRECTIVE, i, i, title);
            g->nodes[n].frame = file_frame;
            i++;
            continue;
        }
        // an item: to its ';', or a function: a ')' then a '{' at depth 0
        int k = i, body = -1, close = -1;
        while (k < c.nt) {
            if (is(&c, k, ";")) break;
            if (is(&c, k, "(") || is(&c, k, "[")) { int e = codegraph__match(&c, k); if (is(&c, k, "(")) close = e; k = e + 1; continue; }
            if (is(&c, k, "{")) {
                if (close == k - 1) { body = k; break; }
                k = codegraph__match(&c, k) + 1;     // (a struct's, an enum's, an initializer's braces)
                continue;
            }
            k++;
        }
        if (body >= 0) {                  // a function: its header (name and parameters), its body
            int open = close;
            for (int d = 0, j = close; j >= i; j--) { if (is(&c, j, ")")) d++; if (is(&c, j, "(")) { if (--d == 0) { open = j; break; } } }
            char name[48] = "function";
            if (open > i && c.t[open - 1].kind == T_ID) snprintf(name, sizeof name, "%.*s", c.t[open - 1].len < 46 ? c.t[open - 1].len : 46, src + c.t[open - 1].pos);
            add_frame(&c, name);
            int fr = g->nframes - 1;
            char sig[96];
            int a = c.t[i].pos, b = c.t[close].pos + 1;
            snprintf(sig, sizeof sig, "%.*s", b - a < 94 ? b - a : 94, src + a);
            for (char *p = sig; *p; p++) if (*p == '\n' || *p == '\t' || *p == '\r') *p = ' ';
            snprintf(g->frames[fr].title, sizeof g->frames[fr].title, "%s", sig);
            int head = add_node(&c, CG_FUNC, i, close, name);
            g->frames[fr].head = head;
            g->functions++;
            close_from(&c, 0); c.depth = 0;
            for (int p = open + 1; p < close;) {   // its parameters: each one's last name
                int e = p, last = -1;
                while (e < close && !is(&c, e, ",")) { if (is(&c, e, "(") || is(&c, e, "[")) { e = codegraph__match(&c, e) + 1; continue; } if (c.t[e].kind == T_ID && !keyword(src + c.t[e].pos, c.t[e].len)) last = e; e++; }
                if (last >= 0) declare(&c, head, last, true);
                p = e + 1;
            }
            int end = codegraph__match(&c, body), q = body + 1;
            if (end < c.nt) g->nodes[head].full_end = c.t[end].pos + 1;
            c.depth = 1;
            int first = parse_list(&c, &q, end);
            fns = (fnrec *)codegraph__grow(fns, &capfns, nfns + 1, sizeof *fns);
            fns[nfns++] = (fnrec){ head, first, fr, c.t[body].pos, end < c.nt ? c.t[end].pos : c.len };
            {                             // (its annotations go on the line after its '{')
                int b = c.t[body].pos;
                while (b < c.len && src[b] != '\n') b++;
                g->frames[fr].body = b < c.len ? b + 1 : b;
            }
            i = end + 1;
            continue;
        }
        if (k >= c.nt) k = c.nt - 1;
        if (k >= i) {
            int kind = CG_GLOBAL;
            char title[48] = "global";
            if (is(&c, i, "typedef")) snprintf(title, sizeof title, "typedef");
            else if (is(&c, i, "struct") || is(&c, i, "enum") || is(&c, i, "union")) snprintf(title, sizeof title, "%.*s", c.t[i].len, src + c.t[i].pos);
            else if (is_decl(&c, i, k)) {
                int names[CG_PINS], nn = 0, l = 0;
                decl_names(&c, -1, i, k, false, names, &nn, CG_PINS);
                title[0] = 0;
                for (int j = 0; j < nn && l < 40; j++) l += snprintf(title + l, sizeof title - (size_t)l, "%s%.*s", j ? ", " : "", c.t[names[j]].len, src + c.t[names[j]].pos);
                if (!nn) snprintf(title, sizeof title, "declaration");
            }
            int n = add_node(&c, kind, i, k, title);
            g->nodes[n].frame = file_frame;
        }
        i = k + 1;
    }
    // the reads worth a wire (Replay's chips: a parameter, a name read often, or far below, shows in the code alone)
    for (int r = 0; r < c.nreads; r++) {
        cvar *v = &c.vars[c.reads[r].decl];
        cg_node *to = &g->nodes[c.reads[r].node], *from = &g->nodes[v->node];
        if (v->param || v->reads >= CG_CHIP_READS || to->line - v->line >= CG_CHIP_LINES) continue;
        int out = -1, in = -1;
        for (int k = 0; k < from->nouts; k++) if (!strcmp(from->outs[k], v->name)) out = k;
        if (out < 0 && from->nouts < CG_PINS) { out = from->nouts++; snprintf(from->outs[out], sizeof from->outs[0], "%s", v->name); }
        for (int k = 0; k < to->nins; k++) if (!strcmp(to->ins[k], v->name)) in = k;
        if (in < 0 && to->nins < CG_PINS) { in = to->nins++; snprintf(to->ins[in], sizeof to->ins[0], "%s", v->name); }
        if (out < 0 || in < 0) continue;
        g->links = (cg_link *)codegraph__grow(g->links, &g->caplinks, g->nlinks + 1, sizeof *g->links);
        g->links[g->nlinks++] = (cg_link){ v->node, out, c.reads[r].node, in };
    }
    for (int x = 0; x < g->nnodes; x++) {   // an expression's value into its statement's input for that argument
        cg_node *xn = &g->nodes[x];
        if (xn->kind != CG_EXPR || xn->parent < 0) continue;
        cg_node *to = &g->nodes[xn->parent];
        if (xn->nouts >= CG_PINS || to->nins >= CG_PINS) continue;
        int out = xn->nouts++, in = to->nins++;
        snprintf(xn->outs[out], sizeof xn->outs[0], "value");
        snprintf(to->ins[in], sizeof to->ins[0], "arg %d", xn->slot);
        g->links = (cg_link *)codegraph__grow(g->links, &g->caplinks, g->nlinks + 1, sizeof *g->links);
        g->links[g->nlinks++] = (cg_link){ x, out, xn->parent, in };
    }
    for (int f = 0; f < nfns; f++) types(&c, &fns[f], fns, nfns);
    for (int n = 0; n < g->nnodes; n++) size_node(&c, &g->nodes[n]);
    // the layout: the file's frame on top (its nodes in rows), then each function's below the one before
    float y = 0, fpad = 16, width = 0;
    {
        float x = 0, rowh = 0;
        bool any = false;
        for (int n = 0; n < g->nnodes; n++) {
            cg_node *nd = &g->nodes[n];
            if (nd->frame != file_frame) continue;
            if (x > 0 && x + nd->w > m->wrap_w) { x = 0; y += rowh + m->gap_y; rowh = 0; }
            nd->x = x; nd->y = y;
            x += nd->w + m->gap_x / 2;
            if (nd->h > rowh) rowh = nd->h;
            any = true;
        }
        frame_bounds(&c, file_frame, fpad);
        if (any) y += rowh + fpad * 2 + 60;
    }
    for (int f = 0; f < nfns; f++) {
        cg_node *h = &g->nodes[fns[f].head];
        h->x = 0; h->y = y;
        tails in = { 0 }, out;
        tail_add(&in, fns[f].head, CG_NEXT);
        float mx = h->w, my = h->y + h->h;
        c.lead_bottom = h->y + h->h;
        if (fns[f].body >= 0) lay(&c, fns[f].body, h->w + m->gap_x, y, &in, &out, &mx, &my);
        if (my < h->y + h->h) my = h->y + h->h;
        frame_bounds(&c, fns[f].frame, fpad);
        if (mx > width) width = mx;
        y = my + fpad * 2 + 60;
    }
    annotate(&c, fns, nfns, fpad);
    width = 0;
    for (int f = 0; f < g->nframes; f++) if (g->frames[f].x + g->frames[f].w > width) width = g->frames[f].x + g->frames[f].w;
    free(fns);
    free(c.ann);
    free(c.st); free(c.t); free(c.vars); free(c.reads);
    g->w = width;
    g->h = y;
    return true;
}

void cg_free(cg_graph *g) {
    free(g->nodes); free(g->edges); free(g->links); free(g->frames); free(g->comments); free(g->ties);
    memset(g, 0, sizeof *g);
}

// ---- edits ------------------------------------------------------------------------------------------------------

static void span(const char *src, int len, int a, int b, int *la, int *lb) {   // whole lines, when the statement has them to itself
    int x = a;
    while (x > 0 && (src[x - 1] == ' ' || src[x - 1] == '\t')) x--;
    int y = b;
    while (y < len && (src[y] == ' ' || src[y] == '\t' || src[y] == '\r')) y++;
    if (y + 1 < len && src[y] == '/' && src[y + 1] == '/') while (y < len && src[y] != '\n') y++;   // (its comment goes with it)
    bool alone = (x == 0 || src[x - 1] == '\n') && (y >= len || src[y] == '\n');
    if (alone) { *la = x; *lb = y < len ? y + 1 : y; }
    else {                                 // (sharing its line: its bytes, and the spaces after them)
        *la = a; *lb = b;
        while (*lb < len && (src[*lb] == ' ' || src[*lb] == '\t')) (*lb)++;
    }
}

static char *splice(const char *src, int len, int a, int b, const char *text, int tl, int *out_len) {   // src with a .. b as text
    if (a < 0 || b < a || b > len) return NULL;
    char *o = (char *)malloc((size_t)(len - (b - a) + tl) + 1);
    memcpy(o, src, (size_t)a);
    memcpy(o + a, text, (size_t)tl);
    memcpy(o + a + tl, src + b, (size_t)(len - b));
    *out_len = len - (b - a) + tl;
    o[*out_len] = 0;
    return o;
}

char *cg_replace(const char *src, int len, const cg_node *n, const char *text, int *out_len) {
    if (!src || !n || !text) return NULL;
    return splice(src, len, n->pos, n->end, text, (int)strlen(text), out_len);
}

char *cg_delete(const char *src, int len, const cg_node *n, int *out_len) {
    if (!src || !n) return NULL;
    int a, b;
    span(src, len, n->tags_pos >= 0 ? n->tags_pos : n->pos, n->full_end, &a, &b);   // (its //@node line goes with it)
    return splice(src, len, a, b, "", 0, out_len);
}

char *cg_swap(const char *src, int len, const cg_node *a, const cg_node *b, int *out_len) {
    if (!src || !a || !b || a->full_end > b->pos) return NULL;
    int a0, a1, b0, b1;
    span(src, len, a->tags_pos >= 0 ? a->tags_pos : a->pos, a->full_end, &a0, &a1);   // (their //@node lines with them)
    span(src, len, b->tags_pos >= 0 ? b->tags_pos : b->pos, b->full_end, &b0, &b1);
    bool al = a1 > a->full_end, bl = b1 > b->full_end;   // (whole lines: both, or neither, else their bytes alone)
    if (al != bl) { a0 = a->pos; a1 = a->full_end; b0 = b->pos; b1 = b->full_end; }
    if (a1 > b0) return NULL;
    int n = len;
    char *o = (char *)malloc((size_t)n + 1);
    int k = 0;
    memcpy(o + k, src, (size_t)a0); k += a0;
    memcpy(o + k, src + b0, (size_t)(b1 - b0)); k += b1 - b0;
    memcpy(o + k, src + a1, (size_t)(b0 - a1)); k += b0 - a1;
    memcpy(o + k, src + a0, (size_t)(a1 - a0)); k += a1 - a0;
    memcpy(o + k, src + b1, (size_t)(len - b1)); k += len - b1;
    o[k] = 0;
    *out_len = k;
    return o;
}

char *cg_insert_after(const char *src, int len, const cg_node *n, const char *text, int *out_len) {
    if (!src || !n || !text) return NULL;
    int ls = n->pos;                      // (its indent: its line's)
    while (ls > 0 && src[ls - 1] != '\n') ls--;
    int ie = ls;
    while (ie < len && (src[ie] == ' ' || src[ie] == '\t')) ie++;
    int at = n->full_end;                 // (after its line)
    while (at < len && src[at] != '\n') at++;
    char t[1100];
    const char *p = text;
    while (*p == ' ' || *p == '\t') p++;
    int tl = (int)strlen(p);
    while (tl > 0 && (p[tl - 1] == ' ' || p[tl - 1] == '\t' || p[tl - 1] == '\n')) tl--;
    if (!tl || tl > 1000) return NULL;
    bool semi = p[tl - 1] == ';' || p[tl - 1] == '}' || p[0] == '#' || memchr(p, '{', (size_t)tl);   // (a statement's ';', when it has none)
    int k = snprintf(t, sizeof t, "\n%.*s%.*s%s", ie - ls, src + ls, tl, p, semi ? "" : ";");
    return splice(src, len, at, at, t, k, out_len);
}

char *cg_insert_first(const char *src, int len, const cg_node *head, const char *text, int *out_len) {
    if (!src || !head || head->kind != CG_FUNC || !text) return NULL;
    int at = head->end;                   // (its body's '{', then that line's end)
    while (at < len && src[at] != '{') at++;
    if (at >= len) return NULL;
    while (at < len && src[at] != '\n') at++;
    int ls = head->pos;                   // (the function's indent, and 4 more)
    while (ls > 0 && src[ls - 1] != '\n') ls--;
    int ie = ls;
    while (ie < len && (src[ie] == ' ' || src[ie] == '\t')) ie++;
    const char *p = text;
    while (*p == ' ' || *p == '\t') p++;
    int tl = (int)strlen(p);
    while (tl > 0 && (p[tl - 1] == ' ' || p[tl - 1] == '\t' || p[tl - 1] == '\n')) tl--;
    if (!tl || tl > 1000) return NULL;
    bool semi = p[tl - 1] == ';' || p[tl - 1] == '}' || memchr(p, '{', (size_t)tl);
    char t[1100];
    int k = snprintf(t, sizeof t, "\n%.*s    %.*s%s", ie - ls, src + ls, tl, p, semi ? "" : ";");
    return splice(src, len, at, at, t, k, out_len);
}

char *cg_move_after(const char *src, int len, const cg_node *what, const cg_node *after, int *out_len) {
    if (!src || !what || !after || what == after) return NULL;
    if (after->pos >= what->pos && after->pos < what->full_end) return NULL;   // (not into itself)
    int w0, w1;
    span(src, len, what->tags_pos >= 0 ? what->tags_pos : what->pos, what->full_end, &w0, &w1);   // (its //@node line with it)
    bool lines = w1 > what->full_end && (w0 == 0 || src[w0 - 1] == '\n');
    if (!lines) return NULL;              // (one that shares its line: not moved whole)
    int at = after->full_end;             // (after the other one's line)
    while (at < len && src[at] != '\n') at++;
    at = at < len ? at + 1 : len;
    if (at > w0 && at <= w1) return NULL; // (already right after it)
    // its lines, re-indented to the other's indent
    int ls = after->pos;
    while (ls > 0 && src[ls - 1] != '\n') ls--;
    int ie = ls;
    while (ie < len && (src[ie] == ' ' || src[ie] == '\t')) ie++;
    int old_in = 0;
    while (w0 + old_in < w1 && (src[w0 + old_in] == ' ' || src[w0 + old_in] == '\t')) old_in++;
    char *moved = (char *)malloc((size_t)(w1 - w0) * 2 + (size_t)(ie - ls) * 64 + 16);
    int k = 0;
    for (int i = w0; i < w1;) {           // (each line: its old indent off, the new one on)
        int e = i;
        while (e < w1 && src[e] != '\n') e++;
        int cut = 0;
        while (cut < old_in && i + cut < e && (src[i + cut] == ' ' || src[i + cut] == '\t')) cut++;
        if (e > i + cut) { memcpy(moved + k, src + ls, (size_t)(ie - ls)); k += ie - ls; }
        memcpy(moved + k, src + i + cut, (size_t)(e - i - cut)); k += e - i - cut;
        if (e < w1) moved[k++] = '\n';
        i = e + 1;
    }
    if (k == 0 || moved[k - 1] != '\n') moved[k++] = '\n';
    // the text without it, then it put in at its new place (counted in the text without it)
    int nl = len - (w1 - w0);
    char *o = (char *)malloc((size_t)(nl + k) + 1);
    int at2 = at > w0 ? at - (w1 - w0) : at;
    int j = 0;
    for (int i = 0; i < len; i++) {
        if (i == w0) i = w1;
        if (i >= len) break;
        if (j == at2) { memcpy(o + j, moved, (size_t)k); j += k; at2 = -1; }
        o[j++] = src[i];
    }
    if (at2 == j) { memcpy(o + j, moved, (size_t)k); j += k; }
    o[j] = 0;
    free(moved);
    *out_len = j;
    return o;
}

char *cg_tag_line(const char *src, int len, int tag_pos, int tag_end, int insert_before, const char *line, int *out_len) {
    if (!src || !line) return NULL;
    char t[600];
    if (tag_pos >= 0) {                   // (that line: its indent kept)
        int ls = tag_pos;
        while (ls > 0 && src[ls - 1] != '\n') ls--;
        if (!line[0]) return splice(src, len, ls, tag_end, "", 0, out_len);
        int k = snprintf(t, sizeof t, "%.*s%s\n", tag_pos - ls, src + ls, line);
        return splice(src, len, ls, tag_end, t, k, out_len);
    }
    if (!line[0]) return NULL;
    int ls = insert_before < len ? insert_before : len;
    while (ls > 0 && src[ls - 1] != '\n') ls--;
    int ie = ls;
    while (ie < len && (src[ie] == ' ' || src[ie] == '\t')) ie++;
    int k = snprintf(t, sizeof t, "%.*s%s\n", ie - ls, src + ls, line);
    return splice(src, len, ls, ls, t, k, out_len);
}

int cg_sizeof(int which) {
    switch (which) {
    case 0: return (int)sizeof(cg_node);
    case 1: return (int)sizeof(cg_frame);
    case 2: return (int)sizeof(cg_comment);
    case 3: return (int)sizeof(cg_tie);
    case 4: return (int)sizeof(cg_graph);
    }
    return 0;
}
