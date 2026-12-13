// codegraph.c: C and C² code as a node graph (codegraph.h).
#include "codegraph.h"
#include "cgscope.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <math.h>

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
    n->floating = -1;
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
static void read_name(ctx *c, int node, const char *s, int l) {
    int v = find_var(c, s, l);
    if (v < 0 || c->vars[v].node == node) return;
    for (int k = c->nreads - 1; k >= 0 && c->reads[k].node == node; k--) if (c->reads[k].decl == v) return;
    c->reads = (cread *)codegraph__grow(c->reads, &c->capreads, c->nreads + 1, sizeof *c->reads);
    c->reads[c->nreads++] = (cread){ v, node };
    c->vars[v].reads++;
}
static void reads(ctx *c, int node, int from, int to, const int *skip, int nskip) {
    for (int i = from; i <= to && i < c->nt; i++) {
        const tok *t = &c->t[i];
        bool fs = t->kind == T_STR && c->src[t->pos] == 'f';   // (f"{x}": reads x)
        if (t->kind != T_ID && !fs) continue;
        if (i > 0 && (is(c, i - 1, ".") || is(c, i - 1, "->"))) continue;
        bool s = false;
        for (int k = 0; k < nskip; k++) if (skip[k] == i) s = true;
        if (s) continue;
        if (!fs) { read_name(c, node, c->src + t->pos, t->len); continue; }
        int at[64][2], n = cg_fstring_names(c->src, t->pos, t->pos + t->len, at, 64);
        for (int k = 0; k < n; k++) read_name(c, node, c->src + at[k][0], at[k][1] - at[k][0]);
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
// an argument's expression node; a call's arguments that are more than simple get nodes of their own in turn
// (expression trees: Replay's Call nodes; //@expr slot=2.1: argument 1 of the call in argument 2), wired into
// its "arg N" inputs. Its reads: its tokens but its children's.
static void expr_tree(ctx *c, int parent, int slot, int a0, int last, int depth) {
    char title[48] = "expression";
    bool call = c->t[a0].kind == T_ID && is(c, a0 + 1, "(") && codegraph__match(c, a0 + 1) == last;
    if (c->t[a0].kind == T_ID && is(c, a0 + 1, "(")) snprintf(title, sizeof title, "%.*s", c->t[a0].len < 46 ? c->t[a0].len : 46, c->src + c->t[a0].pos);
    int x = add_node(c, CG_EXPR, a0, last, title);
    cg_node *xn = &c->g->nodes[x];
    xn->parent = parent; xn->slot = slot;
    xn->frame = c->g->nodes[parent].frame;
    int skip[256], nskip = 0;
    if (call && depth < 8) {              // (a call: its own arguments' nodes)
        int close_at = last, k = 0;
        for (int b0 = a0 + 2; b0 < close_at; ) {
            int b1 = b0;
            while (b1 < close_at && !is(c, b1, ",")) { if (is(c, b1, "(") || is(c, b1, "[") || is(c, b1, "{")) b1 = codegraph__match(c, b1); b1++; }
            k++;
            int bl = b1 - 1;
            if (bl >= b0 && !simple_arg(c, b0, bl)) {
                expr_tree(c, x, k, b0, bl, depth + 1);
                for (int j = b0; j <= bl && nskip < 256; j++) if (c->t[j].kind == T_ID || c->t[j].kind == T_STR) skip[nskip++] = j;
            }
            b0 = b1 + 1;
        }
    }
    reads(c, x, a0, last, skip, nskip);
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
            expr_tree(c, node, slot, a0, last, 0);
            for (int j = a0; j <= last && *nskip < maxskip; j++) if (c->t[j].kind == T_ID || c->t[j].kind == T_STR) skip[(*nskip)++] = j;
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
        int np = 0, pidx[64];
        float pnext[64];
        for (int k = id + 1, first = 1; k < c->g->nnodes && c->g->nodes[k].kind == CG_EXPR; k++) {   // (its expressions: under it, a little left:
            cg_node *xn = &c->g->nodes[k];                                                          //  their values flow right, up into it)
            if (xn->parent != id) {       // (an argument's of an expression node: left of that one, stacked down from its top)
                if (xn->parent <= id || xn->parent >= k) continue;
                cg_node *pn = &c->g->nodes[xn->parent];
                int q = 0;
                while (q < np && pidx[q] != xn->parent) q++;
                if (q == np && np < 64) { pidx[np] = xn->parent; pnext[np] = pn->y; np++; }
                float ny = q < np ? pnext[q] : pn->y;
                xn->x = pn->x - m->gap_x / 3 - xn->w;
                xn->y = ny;
                if (q < np) pnext[q] = ny + xn->h + m->gap_y / 3;
                if (xn->y + xn->h > ebottom) ebottom = xn->y + xn->h;
                if (ebottom > bottom) bottom = ebottom;
                continue;
            }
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
            for (int i = 0; i < g->nnodes; i++) {   // (the line's first statement, whatever's before it: "} else x;", "int f() { return 1; }")
                const cg_node *n = &g->nodes[i];
                if (n->line != Z->line + 1 || n->kind == CG_FUNC || n->kind == CG_EXPR || n->tag_pos >= 0) continue;
                if (first < 0 || n->pos < g->nodes[first].pos) first = i;
            }
            if (first >= 0) {
                bool between = true;      // (the lines go with it when only spaces are before it)
                for (int k = Z->end; k < g->nodes[first].pos; k++) if (c->src[k] != ' ' && c->src[k] != '\t') between = false;
                if (between && g->nodes[first].tags_pos < 0) g->nodes[first].tags_pos = A->pos;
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
                    char sl[32];
                    cg_tag_get(B->text, "slot", sl, sizeof sl);
                    int cur = s;              // (a path: 2.1, argument 1 of the call in argument 2)
                    for (const char *p = sl; *p && cur >= 0;) {
                        int slot = atoi(p), found = -1;
                        for (int x = cur + 1; x < g->nnodes && found < 0; x++)
                            if (g->nodes[x].kind == CG_EXPR && g->nodes[x].parent == cur && g->nodes[x].slot == slot) found = x;
                        cur = found;
                        while (*p && *p != '.') p++;
                        if (*p == '.') p++;
                    }
                    if (cur > s && g->nodes[cur].tag_pos < 0) tag_node(&g->nodes[cur], B);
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

// ---- floating code: /*@float dx= dy= ... */ (see codegraph.h) -----------------------------------------------------

static int float_next(const char *src, int len, int from, int *end) {   // the next /*@float comment from `from` (its '/'; -1: none), *end past its */
    for (int i = from; i < len; i++) {
        char ch = src[i];
        if (ch == '"' || ch == '\'') { for (i++; i < len && src[i] != ch; i++) if (src[i] == '\\') i++; continue; }
        if (ch == '/' && i + 1 < len && src[i + 1] == '/') { while (i < len && src[i] != '\n') i++; continue; }
        if (ch == '/' && i + 1 < len && src[i + 1] == '*') {
            int e = i + 2;
            while (e + 1 < len && !(src[e] == '*' && src[e + 1] == '/')) e++;
            if (e + 1 >= len) return -1;
            if (len - i >= 8 && !strncmp(src + i, "/*@float", 8) && (i + 8 >= len || src[i + 8] == ' ' || src[i + 8] == '\n' || src[i + 8] == '\r')) { *end = e + 2; return i; }
            i = e + 1;
        }
    }
    return -1;
}

static void floats(ctx *c, const fnrec *fns, int nfns, float fpad) {   // each one: its statements, built on their own, placed
    cg_graph *g = c->g;
    const char *src = c->src;
    int len = c->len;
    char *shadow = NULL;
    for (int at = 0, end = 0, p; (p = float_next(src, len, at, &end)) >= 0; at = end) {
        int he = p;                           // (its header: to its line's end)
        while (he < end - 2 && src[he] != '\n') he++;
        if (he >= end - 2) continue;          // (all on one line: nothing in it)
        cg_float F;
        memset(&F, 0, sizeof F);
        F.pos = p; F.end = end; F.head_end = he; F.inner = he + 1; F.inner_end = end - 2; F.first = -1;
        F.frame = 0;
        for (int f = 0; f < nfns; f++) if (p > fns[f].open && p < fns[f].close) F.frame = fns[f].frame;
        char head[200], v[32];
        snprintf(head, sizeof head, "%.*s", he - p - 8 < 190 ? he - p - 8 : 190, src + p + 8);
        cg_tag_get(head, "dx", v, sizeof v); F.dx = (float)atof(v);
        cg_tag_get(head, "dy", v, sizeof v); F.dy = (float)atof(v);
        // its statements, read as a function's body: the rest of the text blanked (lines kept, so lines and bytes match)
        if (!shadow) shadow = (char *)malloc((size_t)len + 1);
        for (int i = 0; i < len; i++) shadow[i] = (i >= F.inner && i < F.inner_end) || src[i] == '\n' ? src[i] : ' ';
        shadow[len] = 0;
        memcpy(shadow + p, "_(){", 4);
        shadow[F.inner_end] = '}';
        cg_graph sub;
        if (!cg_build(&sub, shadow, len, c->m) || sub.nframes < 2) { cg_free(&sub); continue; }
        int fi = g->nfloats;
        int *map = (int *)malloc(sizeof(int) * (size_t)(sub.nnodes + 1));
        int shead = sub.frames[1].head;
        float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
        for (int i = 0; i < sub.nnodes; i++) {
            map[i] = -1;
            if (i == shead || sub.nodes[i].kind == CG_FUNC) continue;
            const cg_node *n = &sub.nodes[i];
            if (n->x < x0) x0 = n->x;
            if (n->y < y0) y0 = n->y;
            if (n->x + n->w > x1) x1 = n->x + n->w;
            if (n->y + n->h > y1) y1 = n->y + n->h;
        }
        if (x1 < x0) { free(map); cg_free(&sub); continue; }   // (empty)
        float bx = 0, by = 0;                 // (from its function's header; the file's: the origin)
        if (F.frame > 0 && g->frames[F.frame].head >= 0) { bx = g->nodes[g->frames[F.frame].head].x; by = g->nodes[g->frames[F.frame].head].y; }
        F.x = bx + F.dx; F.y = by + F.dy; F.w = x1 - x0; F.h = y1 - y0;
        for (int i = 0; i < sub.nnodes; i++) {
            if (i == shead || sub.nodes[i].kind == CG_FUNC) continue;
            g->nodes = (cg_node *)codegraph__grow(g->nodes, &g->capnodes, g->nnodes + 1, sizeof *g->nodes);
            map[i] = g->nnodes;
            cg_node *n = &g->nodes[g->nnodes++];
            *n = sub.nodes[i];
            n->floating = fi; n->frame = F.frame;
            n->x = F.x + (n->x - x0); n->y = F.y + (n->y - y0);
            g->statements++;
        }
        for (int i = 0; i < sub.nnodes; i++) if (map[i] >= 0) {   // (its links among its own)
            cg_node *n = &g->nodes[map[i]];
            n->prev = n->prev >= 0 ? map[n->prev] : -1;
            n->next = n->next >= 0 ? map[n->next] : -1;
            n->parent = n->parent >= 0 ? map[n->parent] : -1;
        }
        for (int e = 0; e < sub.nedges; e++) {
            const cg_edge *E = &sub.edges[e];
            if (E->from == shead) { if (F.first < 0) F.first = map[E->to]; continue; }   // (the first statement: wired from nothing)
            if (map[E->from] < 0 || map[E->to] < 0) continue;
            g->edges = (cg_edge *)codegraph__grow(g->edges, &g->capedges, g->nedges + 1, sizeof *g->edges);
            g->edges[g->nedges++] = (cg_edge){ map[E->from], E->port, map[E->to], E->back };
        }
        for (int k = 0; k < sub.nlinks; k++) {
            const cg_link *L = &sub.links[k];
            if (map[L->from] < 0 || map[L->to] < 0) continue;
            g->links = (cg_link *)codegraph__grow(g->links, &g->caplinks, g->nlinks + 1, sizeof *g->links);
            g->links[g->nlinks++] = (cg_link){ map[L->from], L->out, map[L->to], L->in };
        }
        if (F.first < 0) for (int i = 0; i < sub.nnodes && F.first < 0; i++) if (map[i] >= 0 && sub.nodes[i].kind != CG_EXPR) F.first = map[i];
        g->floats = (cg_float *)codegraph__grow(g->floats, &g->capfloats, g->nfloats + 1, sizeof *g->floats);
        g->floats[g->nfloats++] = F;
        free(map);
        cg_free(&sub);
        cg_frame_fit(g, F.frame, fpad);
    }
    free(shadow);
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
    float *was_end = (float *)malloc(sizeof(float) * (size_t)(g->nframes + 1));   // (each function's bottom without what floats in it)
    for (int f = 0; f < g->nframes; f++) was_end[f] = g->frames[f].y + g->frames[f].h;
    floats(&c, fns, nfns, fpad);
    float push = 0;                       // (what floats made it taller: the ones under it make room, else they'd be drawn over it)
    for (int f = 0; f < g->nframes; f++) {
        cg_frame *F = &g->frames[f];
        float grew = F->y + F->h - was_end[f];
        if (push > 0) {
            F->y += push;
            for (int i = 0; i < g->nnodes; i++) if (g->nodes[i].frame == f) g->nodes[i].y += push;
            for (int k = 0; k < g->ncomments; k++) if (g->comments[k].frame == f) g->comments[k].y += push;
            for (int k = 0; k < g->nties; k++) if (g->ties[k].frame == f) g->ties[k].y += push;
            for (int k = 0; k < g->nfloats; k++) if (g->floats[k].frame == f) g->floats[k].y += push;
        }
        if (f > 0 && grew > 0) push += grew;
    }
    free(was_end);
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
    free(g->nodes); free(g->edges); free(g->links); free(g->frames); free(g->comments); free(g->ties); free(g->floats);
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
    case 5: return (int)sizeof(cg_float);
    }
    return 0;
}

// ---- floating code's edits (see codegraph.h) ---------------------------------------------------------------------

static int line_start(const char *src, int p) { while (p > 0 && src[p - 1] != '\n') p--; return p; }
static int line_after(const char *src, int len, int p) { while (p < len && src[p] != '\n') p++; return p < len ? p + 1 : len; }
static int indent_end(const char *src, int len, int ls) { while (ls < len && (src[ls] == ' ' || src[ls] == '\t')) ls++; return ls; }

// the lines a .. b (whole lines) re-indented: their common indent off, ind on (blank lines kept blank)
static char *reindent(const char *src, int a, int b, const char *ind, int il, int *out_len) {
    int common = 1 << 30;
    for (int i = a; i < b;) {
        int e = i;
        while (e < b && src[e] != '\n') e++;
        int k = 0;
        while (i + k < e && (src[i + k] == ' ' || src[i + k] == '\t')) k++;
        if (i + k < e && k < common) common = k;
        i = e + 1;
    }
    if (common == 1 << 30) common = 0;
    char *o = (char *)malloc((size_t)(b - a) + (size_t)il * (size_t)(b - a + 1) + 2);
    int k = 0;
    for (int i = a; i < b;) {
        int e = i;
        while (e < b && src[e] != '\n') e++;
        int cut = 0;
        while (cut < common && i + cut < e && (src[i + cut] == ' ' || src[i + cut] == '\t')) cut++;
        if (e > i + cut) { memcpy(o + k, ind, (size_t)il); k += il; memcpy(o + k, src + i + cut, (size_t)(e - i - cut)); k += e - i - cut; }
        o[k++] = '\n';
        i = e + 1;
    }
    o[k] = 0;
    *out_len = k;
    return o;
}

// src with r0 .. r1 taken out and text put in at `at` (both in src's bytes; at outside r0 .. r1)
static char *cut_put(const char *src, int len, int r0, int r1, int at, const char *text, int tl, int *out_len) {
    if (r0 < 0 || r1 < r0 || r1 > len || at < 0 || at > len || (at > r0 && at < r1)) return NULL;
    char *o = (char *)malloc((size_t)(len - (r1 - r0) + tl) + 1);
    int k = 0;
    for (int i = 0; i <= len; i++) {
        if (i == at) { memcpy(o + k, text, (size_t)tl); k += tl; }
        if (i == len) break;
        if (i >= r0 && i < r1) continue;
        o[k++] = src[i];
    }
    o[k] = 0;
    *out_len = k;
    return o;
}

static void float_lines(const char *src, int len, const cg_float *f, int *r0, int *r1) {   // the comment's lines, whole when it has them to itself
    int a = line_start(src, f->pos), b = f->end;
    *r0 = indent_end(src, len, a) == f->pos ? a : f->pos;
    int e = b;
    while (e < len && (src[e] == ' ' || src[e] == '\t' || src[e] == '\r')) e++;
    *r1 = e >= len || src[e] == '\n' ? (e < len ? e + 1 : e) : b;
}

char *cg_float_in(const char *src, int len, const cg_float *f, const cg_node *after, int *out_len) {
    if (!src || !f || !after) return NULL;
    int at, ls;
    char ind[128];
    if (after->kind == CG_FUNC) {         // (a function's first statements: after its '{' line, its indent and 4 more)
        at = after->end;
        while (at < len && src[at] != '{') at++;
        if (at >= len) return NULL;
        at = line_after(src, len, at);
        ls = line_start(src, after->pos);
        snprintf(ind, sizeof ind, "%.*s    ", indent_end(src, len, ls) - ls < 100 ? indent_end(src, len, ls) - ls : 100, src + ls);
    } else {
        if (after->floating >= 0) return NULL;
        at = line_after(src, len, after->full_end);
        ls = line_start(src, after->pos);
        snprintf(ind, sizeof ind, "%.*s", indent_end(src, len, ls) - ls < 100 ? indent_end(src, len, ls) - ls : 100, src + ls);
    }
    int a = f->inner, b = line_start(src, f->inner_end);   // (its lines: the */ line's own text too, when it has some)
    if (indent_end(src, len, b) < f->inner_end) b = f->inner_end;
    if (b <= a) return NULL;
    int tl = 0;
    char *t = reindent(src, a, b, ind, (int)strlen(ind), &tl);
    if (tl && t[tl - 1] != '\n') t[tl++] = '\n';
    int r0, r1;
    float_lines(src, len, f, &r0, &r1);
    char *o = cut_put(src, len, r0, r1, at, t, tl, out_len);
    free(t);
    return o;
}

char *cg_float_out(const char *src, int len, const cg_graph *g, int first, float dx, float dy, int *out_len) {
    if (!src || !g || first < 0 || first >= g->nnodes) return NULL;
    const cg_node *A = &g->nodes[first];
    if (A->kind == CG_FUNC || A->kind == CG_EXPR || A->floating >= 0 || A->frame < 1) return NULL;
    int last = first, guard = 0;
    while (g->nodes[last].next >= 0 && guard++ < 100000) last = g->nodes[last].next;
    const cg_node *Z = &g->nodes[last];
    int w0 = line_start(src, A->tags_pos >= 0 ? A->tags_pos : A->pos), w1 = line_after(src, len, Z->full_end);
    if (indent_end(src, len, w0) != (A->tags_pos >= 0 ? A->tags_pos : A->pos)) return NULL;   // (not whole lines)
    {
        int e = Z->full_end;
        while (e < len && (src[e] == ' ' || src[e] == '\t' || src[e] == '\r')) e++;
        if (e < len && src[e] != '\n' && !(e + 1 < len && src[e] == '/' && src[e + 1] == '/')) return NULL;
    }
    for (int i = w0; i + 1 < w1; i++) if (src[i] == '*' && src[i + 1] == '/') return NULL;   // (a comment's end inside: it would end the float)
    const cg_frame *F = &g->frames[A->frame];
    if (F->head < 0) return NULL;
    const cg_node *H = &g->nodes[F->head];
    int close = H->full_end - 1;          // (its '}': the float goes on the lines right before it)
    if (close < w1 || close >= len || src[close] != '}') return NULL;
    int at = line_start(src, close);
    int hs = line_start(src, H->pos);
    char ind[128], head[160];
    snprintf(ind, sizeof ind, "%.*s    ", indent_end(src, len, hs) - hs < 100 ? indent_end(src, len, hs) - hs : 100, src + hs);
    int il = (int)strlen(ind), tl = 0;
    char *body = reindent(src, w0, w1, ind, il, &tl);
    int hl = snprintf(head, sizeof head, "%s/*@float dx=%g dy=%g\n", ind, floor(dx + 0.5), floor(dy + 0.5));
    char *t = (char *)malloc((size_t)(hl + tl + il) + 8);
    memcpy(t, head, (size_t)hl);
    memcpy(t + hl, body, (size_t)tl);
    int k = hl + tl;
    memcpy(t + k, ind, (size_t)il); k += il;
    memcpy(t + k, "*/\n", 3); k += 3;
    free(body);
    char *o = cut_put(src, len, w0, w1, at, t, k, out_len);
    free(t);
    return o;
}

// what an edit left floating, kept where it was on screen: a float's place (dx, dy) puts its corner, and each of its
// statements brought its own //@node offset along (and the layout they had among the others isn't the one they have
// alone), so they jumped. Each is matched to the node it was (its code; several alike: in order, the last ones), and
// what's left to move goes into its float's header and its //@node (an expression's: its //@expr)
static int still_key(const char *src, const cg_node *n, char *out, int cap) {   // its code, no spaces, no ';' at its end
    int k = 0;
    for (int i = n->pos; i < n->end && k < cap - 1; i++) if (!isspace((unsigned char)src[i])) out[k++] = src[i];
    while (k > 0 && out[k - 1] == ';') k--;
    out[k] = 0;
    return k;
}
static void still_line(const cg_graph *g, const cg_node *n, float dx, float dy, char *out, int cap) {   // (the plugin's node_line)
    out[0] = 0;
    if (fabsf(dx) < 0.5f && fabsf(dy) < 0.5f && !n->color && n->alpha >= 1 && !n->via[0]) return;
    int at = 0;
    for (int i = 0; i < g->nnodes; i++) {
        const cg_node *o = &g->nodes[i];
        if (o != n && o->line == n->line && o->kind != CG_FUNC && o->kind != CG_EXPR && o->pos < n->pos) at++;
    }
    char path[48] = "";
    if (n->kind == CG_EXPR) {
        at = 0;
        int chain[8], nc = 0;
        const cg_node *q = n;
        for (; q->kind == CG_EXPR && nc < 8 && q->parent >= 0; q = &g->nodes[q->parent]) chain[nc++] = q->slot;
        for (int i = 0; i < g->nnodes; i++) {   // (its statement's place on its line)
            const cg_node *o = &g->nodes[i];
            if (o != q && o->line == q->line && o->kind != CG_FUNC && o->kind != CG_EXPR && o->pos < q->pos) at++;
        }
        for (int i = nc - 1, l = 0; i >= 0 && l < 40; i--) l += snprintf(path + l, sizeof path - (size_t)l, "%s%d", i == nc - 1 ? "" : ".", chain[i]);
    }
    int k = n->kind == CG_EXPR ? snprintf(out, (size_t)cap, "//@expr slot=%s dx=%g dy=%g", path, floor(dx + 0.5), floor(dy + 0.5))
                               : snprintf(out, (size_t)cap, "//@node dx=%g dy=%g", floor(dx + 0.5), floor(dy + 0.5));
    if (at > 0) k += snprintf(out + k, (size_t)(cap - k), " at=%d", at);
    if (n->color) k += snprintf(out + k, (size_t)(cap - k), " color=#%06x", n->color - 1);
    if (n->alpha < 1) k += snprintf(out + k, (size_t)(cap - k), " alpha=%g", n->alpha);
    if (n->via[0]) snprintf(out + k, (size_t)(cap - k), " via=%s", n->via);
}
char *cg_node_move(const char *src, int len, const cg_graph *g, int node, float dx, float dy, int *out_len) {   // its //@node (//@expr) with this offset
    if (!src || !g || node < 0 || node >= g->nnodes || g->nodes[node].kind == CG_FUNC) return NULL;
    const cg_node *n = &g->nodes[node], *st = n;
    while (st->kind == CG_EXPR && st->parent >= 0) st = &g->nodes[st->parent];
    char line[400];
    still_line(g, n, dx, dy, line, sizeof line);
    if (n->tag_pos < 0 && !line[0]) return splice(src, len, 0, 0, "", 0, out_len);
    return cg_tag_line(src, len, n->tag_pos, n->tag_end, st->pos, line, out_len);
}
typedef struct still_want { float x, y; bool on; } still_want;
char *cg_float_still(const char *was, const cg_graph *old, int from, int to, const char *src, int len, int *out_len) {
    if (!was || !old || !src) return NULL;
    char *t = splice(src, len, 0, 0, "", 0, out_len);
    int tl = *out_len;
    enum { KEY = 512 };
    char ka[KEY], kb[KEY];
    cg_graph g;
    if (!cg_build(&g, t, tl, NULL)) { cg_free(&g); return t; }
    int nn = g.nnodes, nf = g.nfloats;
    still_want *w = (still_want *)calloc((size_t)nn + 1, sizeof *w);
    bool *fresh = (bool *)calloc((size_t)nf + 1, sizeof *fresh);
    for (int i = 0; i < nn; i++) if (g.nodes[i].floating >= 0) fresh[g.nodes[i].floating] = true;
    for (int f = 0; f < nf; f++)          // (one that was there before: its text the same: left as it is)
        for (int o = 0; o < old->nfloats; o++)
            if (old->floats[o].end - old->floats[o].pos == g.floats[f].end - g.floats[f].pos && !memcmp(was + old->floats[o].pos, t + g.floats[f].pos, (size_t)(g.floats[f].end - g.floats[f].pos))) fresh[f] = false;
    for (int i = 0; i < nn; i++) {
        const cg_node *n = &g.nodes[i];
        if (n->floating < 0 || !fresh[n->floating]) continue;
        still_key(t, n, ka, KEY);
        int after = 0, seen = 0;          // (how many alike float from here on: this one is that many from the last)
        for (int k = 0; k < nn; k++) if (g.nodes[k].floating >= 0 && fresh[g.nodes[k].floating] && g.nodes[k].pos >= n->pos && k != i) { still_key(t, &g.nodes[k], kb, KEY); after += !strcmp(ka, kb) && g.nodes[k].pos > n->pos; }
        int best = -1, bp = -1;
        for (int skip = after; ; skip--) {
            int top = -1, tp = -1;
            for (int k = 0; k < old->nnodes; k++) {
                const cg_node *o = &old->nodes[k];
                if (o->floating >= 0 || o->kind == CG_FUNC || o->pos < from || o->pos >= to || o->pos <= tp || (bp >= 0 && o->pos >= bp)) continue;
                still_key(was, o, kb, KEY);
                if (!strcmp(ka, kb)) { top = k; tp = o->pos; }
            }
            if (top < 0) break;
            best = top; bp = tp; seen++;
            if (skip <= 0) break;
        }
        (void)seen;
        if (best >= 0) w[i] = (still_want){ old->nodes[best].x, old->nodes[best].y, true };
    }
    // each float's nodes keep their layout but for their own offsets, and the float's place is their corner: so whatever
    // most of them moved by is the float's (its header), and what's left of each its own
    typedef struct { int tag_pos, tag_end, before; char line[400]; } ed;
    for (int pass = 0; pass < 6; pass++) {   // (again while it changes: the lines written part a read from its variable, CG_CHIP_LINES, and a node's pins with it)
        ed *es = (ed *)malloc(sizeof(ed) * (size_t)(nn + nf + 1));
        int ne = 0;
        for (int f = 0; f < nf; f++) {
            const cg_float *F = &g.floats[f];
            if (!fresh[f] || F->frame < 1 || g.frames[F->frame].head < 0) continue;
            const cg_node *H = &g.nodes[g.frames[F->frame].head];
            float mx = 0, my = 0;
            int most = 0;
            for (int i = 0; i < nn; i++) {    // (the commonest move)
                if (g.nodes[i].floating != f || !w[i].on) continue;
                float ax = w[i].x - g.nodes[i].x, ay = w[i].y - g.nodes[i].y;
                int same = 0;
                for (int k = i; k < nn; k++) if (g.nodes[k].floating == f && w[k].on && fabsf(w[k].x - g.nodes[k].x - ax) < 0.5f && fabsf(w[k].y - g.nodes[k].y - ay) < 0.5f) same++;
                if (same > most) { most = same; mx = ax; my = ay; }
            }
            if (!most) continue;
            float cx = 1e30f, cy = 1e30f;
            for (int i = 0; i < nn; i++) {
                const cg_node *n = &g.nodes[i];
                if (n->floating != f) continue;
                float ox = w[i].on ? w[i].x - n->x - mx : 0, oy = w[i].on ? w[i].y - n->y - my : 0;
                ox = (float)floor(ox + 0.5); oy = (float)floor(oy + 0.5);
                cx = fminf(cx, n->x + mx + ox); cy = fminf(cy, n->y + my + oy);
                if (ox == 0 && oy == 0) continue;
                const cg_node *st = n;
                while (st->kind == CG_EXPR && st->parent >= 0) st = &g.nodes[st->parent];
                es[ne].tag_pos = n->tag_pos; es[ne].tag_end = n->tag_end; es[ne].before = st->pos;
                still_line(&g, n, n->dx + ox, n->dy + oy, es[ne].line, (int)sizeof es[ne].line);
                if (n->tag_pos >= 0 || es[ne].line[0]) ne++;
            }
            es[ne].tag_pos = F->pos; es[ne].tag_end = F->head_end + 1; es[ne].before = -1;
            snprintf(es[ne].line, sizeof es[ne].line, "/*@float dx=%g dy=%g", floor(cx - H->x + 0.5), floor(cy - H->y + 0.5));
            ne++;
        }
        for (int a = 1; a < ne; a++) {        // (the last in the text first; at one place, in order)
            ed x = es[a];
            int px = x.tag_pos >= 0 ? x.tag_pos : x.before, b = a;
            for (; b > 0 && (es[b - 1].tag_pos >= 0 ? es[b - 1].tag_pos : es[b - 1].before) < px; b--) es[b] = es[b - 1];
            es[b] = x;
        }
        char *t0 = splice(t, tl, 0, 0, "", 0, out_len);
        int tl0 = tl;
        for (int e = 0; e < ne; e++) {
            int ol = 0;
            char *o = cg_tag_line(t, tl, es[e].tag_pos, es[e].tag_end, es[e].before, es[e].line, &ol);
            if (o) { free(t); t = o; tl = ol; }
        }
        free(es);
        bool same = tl == tl0 && !memcmp(t, t0, (size_t)tl);
        free(t0);
        if (same) break;
        cg_free(&g);
        if (!cg_build(&g, t, tl, NULL) || g.nnodes != nn || g.nfloats != nf) break;
    }
    cg_free(&g);
    free(w); free(fresh);
    *out_len = tl;
    return t;
}
char *cg_float_move(const char *src, int len, const cg_float *f, float dx, float dy, int *out_len) {
    if (!src || !f) return NULL;
    char rest[200] = "", t[260];          // (its other keys kept, after dx and dy)
    int l = 0;
    for (int i = f->pos + 8; i < f->head_end;) {
        while (i < f->head_end && (src[i] == ' ' || src[i] == '\t' || src[i] == '\r')) i++;
        int e = i;
        while (e < f->head_end && src[e] != ' ' && src[e] != '\t' && src[e] != '\r') e++;
        if (e > i && strncmp(src + i, "dx=", 3) && strncmp(src + i, "dy=", 3) && l + (e - i) + 2 < (int)sizeof rest)
            l += snprintf(rest + l, sizeof rest - (size_t)l, " %.*s", e - i, src + i);
        i = e;
    }
    int k = snprintf(t, sizeof t, "/*@float dx=%g dy=%g%s", floor(dx + 0.5), floor(dy + 0.5), rest);
    return splice(src, len, f->pos, f->head_end, t, k, out_len);
}

char *cg_float_add(const char *src, int len, const cg_graph *g, int frame, const char *text, float dx, float dy, int *out_len) {
    if (!src || !g || !text || frame < 1 || frame >= g->nframes || g->frames[frame].head < 0) return NULL;
    if (strstr(text, "*/")) return NULL;
    const cg_node *H = &g->nodes[g->frames[frame].head];
    int close = H->full_end - 1;
    if (close <= 0 || close >= len || src[close] != '}') return NULL;
    int at = line_start(src, close), hs = line_start(src, H->pos);
    const char *p = text;
    while (*p == ' ' || *p == '\t' || *p == '\n') p++;
    int pl = (int)strlen(p);
    while (pl > 0 && (p[pl - 1] == ' ' || p[pl - 1] == '\t' || p[pl - 1] == '\n')) pl--;
    if (!pl) return NULL;
    bool semi = p[pl - 1] == ';' || p[pl - 1] == '}' || memchr(p, '{', (size_t)pl);
    int il = indent_end(src, len, hs) - hs;
    int lines = 1;
    for (int i = 0; i < pl; i++) lines += p[i] == '\n';
    char *t = (char *)malloc((size_t)pl + (size_t)(il + 6) * (size_t)(lines + 2) + 128);
    int k = sprintf(t, "%.*s    /*@float dx=%g dy=%g\n", il, src + hs, floor(dx + 0.5), floor(dy + 0.5));
    for (int i = 0; i < pl;) {            // (each of its lines, indented as the function's body)
        int e = i;
        while (e < pl && p[e] != '\n') e++;
        k += sprintf(t + k, "%.*s    %.*s", il, src + hs, e - i, p + i);
        if (e >= pl && !semi) t[k++] = ';';
        t[k++] = '\n';
        i = e + 1;
    }
    k += sprintf(t + k, "%.*s    */\n", il, src + hs);
    char *o = splice(src, len, at, at, t, k, out_len);
    free(t);
    return o;
}

// ---- deletes as Unreal's (NODEGRAPH_PARITY 6, Replay's edits.lua delete) -----------------------------------------
// a statement deleted takes only itself: the statements after it in its block float (they ran after it: now nothing
// runs them), an if's or a loop's bodies float where they were drawn, the expressions feeding it float (wire them
// elsewhere). What it declared is read only there (its scope: its block), so nothing left refers to it.

typedef struct ue_float { char *text; float x, y; } ue_float;

static char *ue_grab(const char *src, int len, int a, int b) {   // a .. b as lines, their common indent off ("\n" ended)
    int la = line_start(src, a), lb = b;
    bool whole = indent_end(src, len, la) == a;
    int e = b;
    while (e < len && (src[e] == ' ' || src[e] == '\t' || src[e] == '\r')) e++;
    if (whole && (e >= len || src[e] == '\n')) { a = la; lb = e < len ? e + 1 : e; }
    int tl = 0;
    char *t = reindent(src, a, lb, "", 0, &tl);
    if (!tl || t[tl - 1] != '\n') { t = (char *)realloc(t, (size_t)tl + 2); t[tl++] = '\n'; t[tl] = 0; }
    return t;
}
static int ue_last(const cg_graph *g, int first) { int guard = 0; while (g->nodes[first].next >= 0 && guard++ < 100000) first = g->nodes[first].next; return first; }
static int ue_start(const cg_node *n) { return n->tags_pos >= 0 ? n->tags_pos : n->pos; }

static char *ue_one(const char *src, int len, const cg_graph *g, int node, int *out_len, char *why, int whycap) {
    #define UE_WHY(...) do { if (why && whycap) snprintf(why, (size_t)whycap, __VA_ARGS__); } while (0)
    const cg_node *N = &g->nodes[node];
    if (N->kind == CG_FUNC || N->kind == CG_EXPR) { UE_WHY("a function or an expression: not a statement"); return NULL; }
    if (N->floating >= 0) {               // (in floating code: just it; the last one: the comment too)
        int left = 0;
        for (int i = 0; i < g->nnodes; i++) if (g->nodes[i].floating == N->floating && g->nodes[i].kind != CG_EXPR && (g->nodes[i].pos < N->pos || g->nodes[i].pos >= N->full_end)) left++;
        if (!left) { int r0, r1; float_lines(src, len, &g->floats[N->floating], &r0, &r1); return splice(src, len, r0, r1, "", 0, out_len); }
        return cg_delete(src, len, N, out_len);
    }
    if (N->frame < 1 || g->frames[N->frame].head < 0) return cg_delete(src, len, N, out_len);
    {                                     // (the body of an if, an else, a loop with no braces: an empty one in its place, else the next statement would become it)
        int b = N->pos - 1;
        while (b >= 0 && (src[b] == ' ' || src[b] == '\t' || src[b] == '\n' || src[b] == '\r')) b--;
        bool body = b >= 0 && src[b] == ')';
        if (!body && b >= 3 && !strncmp(src + b - 3, "else", 4) && (b < 4 || (!isalnum((unsigned char)src[b - 4]) && src[b - 4] != '_'))) body = true;
        if (!body && b >= 1 && !strncmp(src + b - 1, "do", 2) && (b < 2 || (!isalnum((unsigned char)src[b - 2]) && src[b - 2] != '_'))) body = true;
        if (body && N->prev < 0 && N->next < 0) return splice(src, len, N->pos, N->full_end, "{}", 2, out_len);
    }
    int a0 = ue_start(N), la = line_start(src, a0);
    int last = N->next >= 0 ? ue_last(g, N->next) : node;
    const cg_node *Z = &g->nodes[last];
    int e = Z->full_end;
    while (e < len && (src[e] == ' ' || src[e] == '\t' || src[e] == '\r')) e++;
    bool lines = indent_end(src, len, la) == a0 && (e >= len || src[e] == '\n' || (e + 1 < len && src[e] == '/' && src[e + 1] == '/'));
    int r0 = lines ? la : a0, r1 = lines ? line_after(src, len, Z->full_end) : e;   // (sharing lines: their bytes)
    const cg_node *H = &g->nodes[g->frames[N->frame].head];
    int close = H->full_end - 1;
    if (close < r1 || close >= len || src[close] != '}') return cg_delete(src, len, N, out_len);
    ue_float fl[64];
    int nf = 0;
    if (N->kind == CG_IF || N->kind == CG_LOOP)   // (its bodies: floating where they were)
        for (int k = 0; k < g->nedges && nf < 60; k++) {
            const cg_edge *E = &g->edges[k];
            if (E->from != node || E->back || (E->port != CG_THEN && E->port != CG_ELSE && E->port != CG_BODY)) continue;
            const cg_node *B = &g->nodes[E->to];
            if (B->pos < N->pos || B->pos >= N->full_end) continue;
            const cg_node *BZ = &g->nodes[ue_last(g, E->to)];
            fl[nf++] = (ue_float){ ue_grab(src, len, ue_start(B), BZ->full_end), B->x, B->y };
        }
    for (int i = 0; i < g->nnodes && nf < 60; i++) {   // (the expressions feeding it: floating, ready to wire elsewhere)
        const cg_node *X = &g->nodes[i];
        if (X->kind != CG_EXPR || X->parent != node) continue;
        char *t = (char *)malloc((size_t)(X->end - X->pos) + 4);
        int k = snprintf(t, (size_t)(X->end - X->pos) + 4, "%.*s;\n", X->end - X->pos, src + X->pos);
        (void)k;
        fl[nf++] = (ue_float){ t, X->x, X->y };
    }
    if (N->next >= 0 && nf < 60) {        // (the statements after it: they don't run now)
        const cg_node *F = &g->nodes[N->next];
        fl[nf++] = (ue_float){ ue_grab(src, len, ue_start(F), Z->full_end), F->x, F->y };
    }
    for (int i = 0; i < nf; i++) if (strstr(fl[i].text, "*/")) {
        for (int j = 0; j < nf; j++) free(fl[j].text);
        UE_WHY("what would float holds a */ (it would end the comment)");
        return NULL;
    }
    int hs = line_start(src, H->pos), il = indent_end(src, len, hs) - hs;
    size_t cap = 64;
    for (int i = 0; i < nf; i++) {
        size_t lines = 2;
        for (const char *p = fl[i].text; *p; p++) lines += *p == '\n';
        cap += strlen(fl[i].text) + (size_t)(il + 8) * (lines + 2) + 64;
    }
    char *T = (char *)malloc(cap);
    int k = 0;
    for (int i = 0; i < nf; i++) {
        k += sprintf(T + k, "%.*s    /*@float dx=%g dy=%g\n", il, src + hs, floor(fl[i].x - H->x + 0.5), floor(fl[i].y - H->y + 0.5));
        for (const char *p = fl[i].text; *p;) {
            const char *q = strchr(p, '\n');
            int n = q ? (int)(q - p) : (int)strlen(p);
            if (n) k += sprintf(T + k, "%.*s    %.*s", il, src + hs, n, p);
            T[k++] = '\n';
            p += n + (q ? 1 : 0);
        }
        k += sprintf(T + k, "%.*s    */\n", il, src + hs);
        free(fl[i].text);
    }
    T[k] = 0;
    int at = line_start(src, close);
    if (indent_end(src, len, at) != close) {   // (the function's } shares its line: the floats go right before it, on lines of their own)
        char *T2 = (char *)malloc((size_t)k + (size_t)il + 4);
        int k2 = 0;
        T2[k2++] = '\n';
        memcpy(T2 + k2, T, (size_t)k); k2 += k;
        memcpy(T2 + k2, src + hs, (size_t)il); k2 += il;
        T2[k2] = 0;
        free(T); T = T2; k = k2;
        at = close;
        while (at > r1 && (src[at - 1] == ' ' || src[at - 1] == '\t')) at--;
    }
    char *o = cut_put(src, len, r0, r1, at, T, k, out_len);
    free(T);
    return o;
    #undef UE_WHY
}

char *cg_delete_ue(const char *src, int len, const int *pos, int n, int *out_len, char *why, int whycap) {
    if (!src || !pos || n <= 0) return NULL;
    int *ps = (int *)malloc(sizeof(int) * (size_t)n);
    memcpy(ps, pos, sizeof(int) * (size_t)n);
    for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) if (ps[j] > ps[i]) { int t = ps[i]; ps[i] = ps[j]; ps[j] = t; }   // (the last first: earlier ones keep their place)
    char *cur = (char *)malloc((size_t)len + 1);
    memcpy(cur, src, (size_t)len); cur[len] = 0;
    int cl = len;
    for (int i = 0; i < n; i++) {
        cg_graph g;
        if (!cg_build(&g, cur, cl, NULL)) { free(cur); free(ps); return NULL; }
        int node = -1;
        for (int j = 0; j < g.nnodes; j++) if (g.nodes[j].pos == ps[i] && g.nodes[j].kind != CG_EXPR && g.nodes[j].kind != CG_FUNC) { node = j; break; }
        if (node < 0) { cg_free(&g); continue; }   // (gone with one deleted before: inside it)
        int ol = 0;
        char *o = ue_one(cur, cl, &g, node, &ol, why, whycap);
        cg_free(&g);
        if (!o) { free(cur); free(ps); return NULL; }
        free(cur);
        cur = o; cl = ol;
    }
    free(ps);
    *out_len = cl;
    return cur;
}

// ---- functions: collapsed to, their parameters (see codegraph.h) --------------------------------------------------

#define CGF_WHY(...) do { if (why && whycap) snprintf(why, (size_t)whycap, __VA_ARGS__); } while (0)
static bool cgf_id(char c) { return isalnum((unsigned char)c) || c == '_'; }
static int cgf_skip(const char *s, int len, int i) {   // past a string, a character or a comment starting at i (else i)
    if (i >= len) return i;
    if (s[i] == '"' || s[i] == '\'') {
        char q = s[i++];
        while (i < len && s[i] != q && s[i] != '\n') i += s[i] == '\\' ? 2 : 1;
        return i < len ? i + 1 : len;
    }
    if (s[i] == '/' && i + 1 < len && s[i + 1] == '/') { while (i < len && s[i] != '\n') i++; return i; }
    if (s[i] == '/' && i + 1 < len && s[i + 1] == '*') { i += 2; while (i + 1 < len && !(s[i] == '*' && s[i + 1] == '/')) i++; return i + 2 < len ? i + 2 : len; }
    return i;
}
static int cgf_close(const char *s, int len, int open) {   // the bracket closing the one at open (-1: none)
    int d = 0;
    for (int i = open; i < len; ) {
        int j = cgf_skip(s, len, i);
        if (j != i) { i = j; continue; }
        if (strchr("([{", s[i]) && s[i]) d++;
        if (strchr(")]}", s[i]) && s[i] && --d == 0) return i;
        i++;
    }
    return -1;
}
// a variable's type from its declaration: "const char *", "double" (without static and the like); an array's: a
// pointer to its elements. false: can't tell (auto, a function pointer, an array of arrays, a type with brackets)
static bool cgf_type(const char *s, int len, const cg_scope *sc, int decl, char *out, int cap, bool *indirect) {
    const cg_decl *D = &sc->decls[decl];
    int a = D->pos, d = 0;                // (back to where its declaration starts: a statement's, or a parameter's)
    while (a > 0) {
        char c = s[a - 1];
        if (c == ')' || c == ']') d++;
        else if (c == '(' || c == '[') { if (!d) break; d--; }
        else if (!d && (c == ';' || c == '{' || c == '}' || (c == ',' && D->kind == CGD_PARAM))) {
            if (c != '}') break;
            int k = a - 1, e = 0;         // ("{ 1, 2 }, b": a part of the declaration still)
            for (; k > 0; k--) { if (s[k] == '}') e++; else if (s[k] == '{' && --e == 0) break; }
            int q = k - 1;
            while (q > 0 && isspace((unsigned char)s[q])) q--;
            if (s[q] != '=') break;
            a = k; continue;
        }
        a--;
    }
    char words[8][64]; int nw = 0, stars = 0;
    int i = a;
    while (i < D->pos) {                  // (its words, up to the first declarator's name)
        int j = cgf_skip(s, len, i);
        if (j != i) { i = j; continue; }
        if (s[i] == '#') { while (i < D->pos && s[i] != '\n') i++; continue; }
        if (cgf_id(s[i])) {
            int e = i;
            while (e < len && cgf_id(s[e])) e++;
            int q = e;
            while (q < len && isspace((unsigned char)s[q])) q++;
            if (nw && (s[q] == '=' || s[q] == ',' || s[q] == ';' || s[q] == '[' || s[q] == ')')) break;   // (the first one's name)
            if (nw < 8 && e - i < 63) { memcpy(words[nw], s + i, (size_t)(e - i)); words[nw++][e - i] = 0; } else return false;
            i = e;
        } else if (s[i] == '*' || isspace((unsigned char)s[i])) i++;
        else return false;
    }
    for (int k = D->pos - 1; k >= a && (s[k] == '*' || isspace((unsigned char)s[k])); k--) stars += s[k] == '*';
    int q = D->end, dims = 0;
    while (q < len) {
        while (q < len && isspace((unsigned char)s[q])) q++;
        if (q >= len || s[q] != '[') break;
        dims++; q = cgf_close(s, len, q);
        if (q < 0) return false;
        q++;
    }
    if (dims > 1 || (dims && stars > 2) || (q < len && s[q] == '(')) return false;
    int k = 0, real = 0;
    for (int w = 0; w < nw; w++) {
        if (!strcmp(words[w], "static") || !strcmp(words[w], "register") || !strcmp(words[w], "extern") || !strcmp(words[w], "inline") || !strcmp(words[w], "_Thread_local")) continue;
        if (!strcmp(words[w], "auto") || !strcmp(words[w], "typeof") || !strcmp(words[w], "return") || !strcmp(words[w], "for") || !strcmp(words[w], "case")) return false;
        if (strcmp(words[w], "const") && strcmp(words[w], "volatile")) real++;
        k += snprintf(out + k, (size_t)(cap - k), "%s%s", k ? " " : "", words[w]);
        if (k >= cap - 8) return false;
    }
    if (!real) return false;
    if (stars + dims) out[k++] = ' ';
    for (int w = 0; w < stars + dims; w++) out[k++] = '*';
    out[k] = 0;
    *indirect = stars + dims > 0;
    return true;
}
static void cgf_join(char *out, size_t cap, const char *type, const char *name) {   // "double x", "char *s"
    size_t l = strlen(type);
    snprintf(out, cap, "%s%s%s", type, l && type[l - 1] == '*' ? "" : " ", name);
}
static bool cgf_written(const char *s, int len, int pos, int end, bool indirect) {   // is it changed there? x = , x += , x++, &x, x.y = (not p->y =, p[i] =)
    int b = pos - 1;
    while (b >= 0 && (s[b] == ' ' || s[b] == '\t')) b--;
    if (b >= 0 && s[b] == '&' && !(b > 0 && s[b - 1] == '&')) {   // (its address; a & x: an and)
        int c = b - 1;
        while (c >= 0 && isspace((unsigned char)s[c])) c--;
        if (c < 0 || !(cgf_id(s[c]) || s[c] == ')' || s[c] == ']')) return true;
    }
    if (b > 0 && ((s[b] == '+' && s[b - 1] == '+') || (s[b] == '-' && s[b - 1] == '-'))) return true;
    int i = end;
    for (;;) {                            // (past .field and [index] of the value itself)
        while (i < len && isspace((unsigned char)s[i])) i++;
        if (indirect || i >= len) break;
        if (s[i] == '.' && i + 1 < len && s[i + 1] != '.') { i++; while (i < len && (cgf_id(s[i]) || isspace((unsigned char)s[i]))) i++; continue; }
        if (s[i] == '[') { i = cgf_close(s, len, i); if (i < 0) return true; i++; continue; }
        break;
    }
    if (i >= len) return false;
    if (s[i] == '=' && (i + 1 >= len || s[i + 1] != '=')) return true;
    if (i + 1 < len && ((s[i] == '+' && s[i + 1] == '+') || (s[i] == '-' && s[i + 1] == '-'))) return true;
    if (i + 1 < len && strchr("+-*/%&|^", s[i]) && s[i + 1] == '=') return true;
    if (i + 2 < len && ((s[i] == '<' && s[i + 1] == '<') || (s[i] == '>' && s[i + 1] == '>')) && s[i + 2] == '=') return true;
    return !indirect && s[i] == '(' && i > end;   // (v.push(x): a method may change it)
}
char *cg_collapse(const char *src, int len, const cg_graph *g, const int *nodes, int n, int *name_pos, int *out_len, char *why, int whycap) {
    enum { VARS = 24 };
    int st[256], ns = 0;
    for (int i = 0; i < n; i++) {         // (an expression: its statement; each once)
        int k = nodes[i];
        while (k >= 0 && k < g->nnodes && g->nodes[k].kind == CG_EXPR) k = g->nodes[k].parent;
        if (k < 0 || k >= g->nnodes) continue;
        if (g->nodes[k].kind == CG_FUNC || g->nodes[k].frame < 1) { CGF_WHY("pick statements in a function"); return NULL; }
        if (g->nodes[k].floating >= 0) { CGF_WHY("floating code can't go into a function: wire it in first"); return NULL; }
        bool dup = false;
        for (int j = 0; j < ns; j++) dup |= st[j] == k;
        if (!dup) { if (ns == 256) { CGF_WHY("too many statements at once"); return NULL; } st[ns++] = k; }
    }
    int m = 0;
    for (int i = 0; i < ns; i++) {        // (one inside another picked: with it)
        bool in = false;
        const cg_node *a = &g->nodes[st[i]];
        for (int j = 0; j < ns; j++) { const cg_node *b = &g->nodes[st[j]]; if (j != i && b->pos <= a->pos && a->full_end <= b->full_end && b->full_end - b->pos > a->full_end - a->pos) in = true; }
        if (!in) st[m++] = st[i];
    }
    ns = m;
    if (!ns) { CGF_WHY("pick the statements to put in a function"); return NULL; }
    for (int i = 1; i < ns; i++) for (int j = i; j > 0 && g->nodes[st[j]].pos < g->nodes[st[j - 1]].pos; j--) { int t = st[j]; st[j] = st[j - 1]; st[j - 1] = t; }
    for (int i = 0; i + 1 < ns; i++) if (g->nodes[st[i]].next != st[i + 1]) { CGF_WHY("pick statements of one block that follow one another"); return NULL; }
    const cg_node *A = &g->nodes[st[0]], *Z = &g->nodes[st[ns - 1]], *H = &g->nodes[g->frames[A->frame].head];
    int a = A->pos, b = Z->full_end;
    int ta = A->tags_pos >= 0 ? A->tags_pos : a, w0 = line_start(src, ta), w1 = line_after(src, len, b), e = b;
    while (e < len && (src[e] == ' ' || src[e] == '\t' || src[e] == '\r')) e++;
    if (indent_end(src, len, w0) != ta || (e < len && src[e] != '\n' && !(e + 1 < len && src[e] == '/' && src[e + 1] == '/'))) { CGF_WHY("they share a line with others: put them on lines of their own first"); return NULL; }
    for (int i = 0; i < g->nnodes; i++) { // control leaving them
        const cg_node *q = &g->nodes[i];
        if (q->pos < a || q->pos >= b || q->floating >= 0) continue;
        if (q->kind == CG_RETURN) { CGF_WHY("a return would leave it"); return NULL; }
        if (q->kind == CG_LABEL) { CGF_WHY("there's a label in it"); return NULL; }
        if (q->kind != CG_JUMP) continue;
        bool cont = !strncmp(src + q->pos, "continue", 8), brk = !strncmp(src + q->pos, "break", 5), held = false;
        if (!cont && !brk) { CGF_WHY("a goto would leave it"); return NULL; }
        for (int k = 0; k < g->nnodes; k++) {
            const cg_node *o = &g->nodes[k];
            if ((o->kind == CG_LOOP || (brk && o->kind == CG_SWITCH)) && o->pos >= a && o->pos < q->pos && o->full_end >= q->full_end) held = true;
        }
        if (!held) { CGF_WHY("a %s of a loop round them would leave it", cont ? "continue" : "break"); return NULL; }
    }
    cg_scope sc;
    if (!cg_scope_build(&sc, src, len)) { cg_scope_free(&sc); CGF_WHY("the code can't be read"); return NULL; }
    int par[VARS], np = 0, ret = -1;
    bool ret_in = false, ok = true, ind;
    char ty[VARS][96], rty[96] = "", tmp[96];
    for (int d = 0; d < sc.ndecls && ok; d++) {
        const cg_decl *D = &sc.decls[d];
        if (D->kind != CGD_LOCAL && D->kind != CGD_PARAM) continue;
        if (D->pos < H->pos || D->pos >= H->full_end) continue;
        bool inside = D->pos >= a && D->pos < b, used_in = false, used_out = false, changed = false;
        bool typed = cgf_type(src, len, &sc, d, tmp, sizeof tmp, &ind);
        for (int u = 0; u < sc.nuses; u++) {
            const cg_use *U = &sc.uses[u];
            if (U->decl != d) continue;
            if (U->pos >= a && U->pos < b) { used_in = true; if (!inside) changed |= cgf_written(src, len, U->pos, U->end, typed && ind); }
            else used_out = true;
        }
        if (inside ? !used_out : !used_in) continue;
        if (!typed) { CGF_WHY("can't tell %s's type", D->name); ok = false; break; }
        if (!inside) {
            for (int k = 0; k < np; k++) if (!strcmp(sc.decls[par[k]].name, D->name)) { CGF_WHY("two variables named %s are used: rename one first", D->name); ok = false; }
            if (np == VARS) { CGF_WHY("more than %d variables are used", VARS); ok = false; }
            if (!ok) break;
            par[np] = d; snprintf(ty[np++], sizeof ty[0], "%s", tmp);
        }
        if (inside || (changed && used_out)) {
            if (ret >= 0) { CGF_WHY("C returns one value: they change %s and %s", sc.decls[ret].name, D->name); ok = false; break; }
            const char *br = src + D->end;
            while (*br == ' ') br++;
            if (*br == '[') { CGF_WHY("%s is an array: it can't be returned", D->name); ok = false; break; }
            ret = d; ret_in = inside; snprintf(rty, sizeof rty, "%s", tmp);
        }
    }
    if (!ok) { cg_scope_free(&sc); return NULL; }
    char name[32] = "new_function";
    for (int k = 2; ; k++) {              // (a name of its own)
        bool used = false;
        for (int i = 0; i + (int)strlen(name) <= len && !used; i++) used = !strncmp(src + i, name, strlen(name)) && !cgf_id(src[i + (int)strlen(name)]) && (!i || !cgf_id(src[i - 1]));
        if (!used) break;
        snprintf(name, sizeof name, "new_function%d", k);
    }
    int at = line_start(src, H->pos);     // (above its function, and the comment lines on top of it)
    while (at > 0) {
        int pl = line_start(src, at - 1), t = indent_end(src, len, pl);
        if (!(src[t] == '/' && src[t + 1] == '/')) break;
        at = pl;
    }
    char hi[64];
    int hs = line_start(src, H->pos), hl = indent_end(src, len, hs) - hs;
    snprintf(hi, sizeof hi, "%.*s", hl < 60 ? hl : 60, src + hs);
    char ind4[72];
    snprintf(ind4, sizeof ind4, "%s    ", hi);
    char *plain = (char *)malloc((size_t)(w1 - w0) + 2);   // (its statements without their layout lines)
    int pl = 0;
    for (int i = w0; i < w1; ) {
        int nx = line_after(src, len, i), t = indent_end(src, len, i);
        if (!(src[t] == '/' && src[t + 1] == '/' && src[t + 2] == '@')) { memcpy(plain + pl, src + i, (size_t)(nx - i)); pl += nx - i; }
        i = nx;
    }
    if (pl && plain[pl - 1] != '\n') plain[pl++] = '\n';
    int bl = 0;
    char *body = reindent(plain, 0, pl, ind4, (int)strlen(ind4), &bl);
    free(plain);
    size_t cap = (size_t)bl + 256 + VARS * 200;
    char *fn = (char *)malloc(cap), call[VARS * 80 + 200], decl[200];
    int k = snprintf(fn, cap, "%sstatic %s%s", hi, ret >= 0 ? rty : "void", ret >= 0 && rty[strlen(rty) - 1] == '*' ? "" : " ");
    int name_at = at + k;
    k += snprintf(fn + k, cap - (size_t)k, "%s(", name);
    int ck = 0;
    if (ret >= 0) {
        if (ret_in) { cgf_join(decl, sizeof decl, rty, sc.decls[ret].name); ck = snprintf(call, sizeof call, "%s = ", decl); }
        else ck = snprintf(call, sizeof call, "%s = ", sc.decls[ret].name);
    }
    ck += snprintf(call + ck, sizeof call - (size_t)ck, "%s(", name);
    for (int i = 0; i < np; i++) {
        cgf_join(decl, sizeof decl, ty[i], sc.decls[par[i]].name);
        k += snprintf(fn + k, cap - (size_t)k, "%s%s", i ? ", " : "", decl);
        ck += snprintf(call + ck, sizeof call - (size_t)ck, "%s%s", i ? ", " : "", sc.decls[par[i]].name);
    }
    k += snprintf(fn + k, cap - (size_t)k, "%s) {\n", np ? "" : "void");
    memcpy(fn + k, body, (size_t)bl); k += bl;
    if (ret >= 0) k += snprintf(fn + k, cap - (size_t)k, "%sreturn %s;\n", ind4, sc.decls[ret].name);
    k += snprintf(fn + k, cap - (size_t)k, "%s}\n\n", hi);
    free(body);
    char line[VARS * 80 + 400];
    int ai = line_start(src, a);
    int ll = snprintf(line, sizeof line, "%.*s%s);\n", a - ai < 120 ? a - ai : 120, src + ai, call);
    cg_scope_free(&sc);
    int l1 = 0;
    char *t1 = splice(src, len, w0, w1, line, ll, &l1);   // (the call where they were; then the function above)
    char *t2 = splice(t1, l1, at, at, fn, k, out_len);
    free(t1); free(fn);
    if (name_pos) *name_pos = name_at;
    return t2;
}
static int cgf_open(const char *src, int len, const cg_node *head) {   // a function's '(' (-1: none)
    for (int i = head->pos; i < head->full_end && i < len; ) {
        int j = cgf_skip(src, len, i);
        if (j != i) { i = j; continue; }
        if (src[i] == '(') return i;
        if (src[i] == '{') return -1;
        i++;
    }
    return -1;
}
int cg_params(const char *src, int len, const cg_node *head, int *pos, int max) {
    int o = cgf_open(src, len, head), c = o >= 0 ? cgf_close(src, len, o) : -1, n = 0;
    if (c < 0) return 0;
    cg_scope sc;
    if (cg_scope_build(&sc, src, len))
        for (int d = 0; d < sc.ndecls && n < max; d++) if (sc.decls[d].kind == CGD_PARAM && sc.decls[d].pos > o && sc.decls[d].pos < c) pos[n++] = sc.decls[d].pos;
    cg_scope_free(&sc);
    for (int i = 1; i < n; i++) for (int j = i; j > 0 && pos[j] < pos[j - 1]; j--) { int t = pos[j]; pos[j] = pos[j - 1]; pos[j - 1] = t; }
    return n;
}
// the function's own list and every call of it in the file: item which (-1: one more at the end, text) taken off or added
static char *cgf_lists(const char *src, int len, const cg_node *head, int which, const char *decl, const char *value, int *out_len, char *why, int whycap) {
    int o = cgf_open(src, len, head);
    if (o < 0) { CGF_WHY("its parameters can't be found"); return NULL; }
    int ne = o;
    while (ne > 0 && isspace((unsigned char)src[ne - 1])) ne--;
    int nb = ne;
    while (nb > 0 && cgf_id(src[nb - 1])) nb--;
    cg_scope sc;
    int opens[512], no = 0;
    opens[no++] = o;
    if (cg_scope_build(&sc, src, len)) {
        int fd = cg_scope_at(&sc, nb);
        for (int u = 0; fd >= 0 && u < sc.nuses; u++) {
            if (sc.uses[u].decl != fd || sc.uses[u].pos == nb) continue;
            int q = sc.uses[u].end;
            while (q < len && isspace((unsigned char)src[q])) q++;
            if (q >= len || src[q] != '(') { int l = 1; for (int i = 0; i < sc.uses[u].pos; i++) l += src[i] == '\n'; CGF_WHY("it's used without being called (line %d): change that by hand", l); cg_scope_free(&sc); return NULL; }
            if (no == 512) { CGF_WHY("more than 511 calls of it"); cg_scope_free(&sc); return NULL; }
            opens[no++] = q;
        }
    }
    cg_scope_free(&sc);
    if (no == 1 && strncmp(src + head->pos, "static", 6)) { CGF_WHY("nothing here calls it, and it isn't static: the engine or another file does, with the parameters it has"); return NULL; }
    for (int i = 1; i < no; i++) for (int j = i; j > 0 && opens[j] > opens[j - 1]; j--) { int t = opens[j]; opens[j] = opens[j - 1]; opens[j - 1] = t; }   // (the last first)
    int tl = len;
    char *t = splice(src, len, 0, 0, "", 0, &tl);
    for (int i = 0; i < no; i++) {
        int op = opens[i], c = cgf_close(t, tl, op), ol = 0;
        if (c < 0) { free(t); CGF_WHY("a call of it can't be read"); return NULL; }
        char *r = NULL;
        int f = op + 1, l = c;
        while (f < c && isspace((unsigned char)t[f])) f++;
        while (l > f && isspace((unsigned char)t[l - 1])) l--;
        bool none = f == l || (l - f == 4 && !strncmp(t + f, "void", 4) && op == o);
        if (which < 0) {
            char add[300];
            int al = snprintf(add, sizeof add, "%s%s", none ? "" : ", ", op == o ? decl : value);
            r = splice(t, tl, none ? f : l, l, add, al, &ol);
        } else {
            int at = f, k = 0, d = 0, s0 = f, s1 = -1;
            for (; at < c; ) {
                int j = cgf_skip(t, tl, at);
                if (j != at) { at = j; continue; }
                if (strchr("([{", t[at])) d++; else if (strchr(")]}", t[at])) d--;
                else if (t[at] == ',' && !d) { if (k == which) { s1 = at; break; } k++; s0 = at + 1; }
                at++;
            }
            if (k == which && s1 < 0) s1 = l;
            if (s1 < 0) r = splice(t, tl, 0, 0, "", 0, &ol);   // (a call that leaves it out: a default)
            else if (which == 0) {        // (the first: with the comma after it)
                int e = s1;
                if (e < c && t[e] == ',') { e++; while (e < c && t[e] == ' ') e++; }
                r = splice(t, tl, f, e, "", 0, &ol);
            } else r = splice(t, tl, s0 - 1, s1, "", 0, &ol);
        }
        free(t); t = r; tl = ol;
    }
    *out_len = tl;
    return t;
}
char *cg_param_add(const char *src, int len, const cg_graph *g, int head, const char *decl, const char *value, int *out_len, char *why, int whycap) {
    if (head < 0 || head >= g->nnodes || g->nodes[head].kind != CG_FUNC) { CGF_WHY("not a function"); return NULL; }
    return cgf_lists(src, len, &g->nodes[head], -1, decl, value, out_len, why, whycap);
}
char *cg_param_remove(const char *src, int len, const cg_graph *g, int head, int which, int *out_len, char *why, int whycap) {
    if (head < 0 || head >= g->nnodes || g->nodes[head].kind != CG_FUNC) { CGF_WHY("not a function"); return NULL; }
    int pos[64], n = cg_params(src, len, &g->nodes[head], pos, 64), uses = 0;
    if (which < 0 || which >= n) { CGF_WHY("no such parameter"); return NULL; }
    cg_scope sc;
    if (cg_scope_build(&sc, src, len)) { int d = cg_scope_at(&sc, pos[which]); for (int u = 0; d >= 0 && u < sc.nuses; u++) uses += sc.uses[u].decl == d && sc.uses[u].pos != pos[which]; }
    cg_scope_free(&sc);
    if (uses) { CGF_WHY("it's read %d time%s: disconnect it first", uses, uses == 1 ? "" : "s"); return NULL; }
    return cgf_lists(src, len, &g->nodes[head], which, NULL, NULL, out_len, why, whycap);
}
#undef CGF_WHY

// ---- the values in a node's code: numbers, yes / no, text, edited where they're drawn ------------------------------

int cg_values(const char *src, int len, const cg_node *n, cg_value *out, int max) {
    char flat[1024];
    int map[1024], k = 0, count = 0, a = n->pos, b = n->end < len ? n->end : len;
    bool sp = false;
    for (int i = a; i < b && k < (int)sizeof flat - 1; ) {   // (as set_text: one line, no comments, spaces collapsed; strings too)
        char ch = src[i];
        if (ch == '/' && i + 1 < b && src[i + 1] == '/') { while (i < b && src[i] != '\n') i++; sp = true; continue; }
        if (ch == '/' && i + 1 < b && src[i + 1] == '*') { i += 2; while (i + 1 < b && !(src[i] == '*' && src[i + 1] == '/')) i++; i += 2; sp = true; continue; }
        if (ch == '\n' || ch == '\r' || ch == '\t' || ch == ' ') { sp = k > 0; i++; continue; }
        if (sp) { map[k] = i; flat[k++] = ' '; sp = false; }
        if (k < (int)sizeof flat - 1) { map[k] = i; flat[k++] = ch; }
        i++;
    }
    flat[k] = 0;
    int ra[CG_LINES], rl[CG_LINES], at = 0;   // (each row's place in it)
    for (int r = 0; r < n->ntext; r++) {
        int l = (int)strlen(n->text[r]);
        if (l && r == n->ntext - 1 && n->text[r][l - 1] == '~') l--;
        ra[r] = -1; rl[r] = l;
        for (int q = at; q + l <= k; q++) if (!memcmp(flat + q, n->text[r], (size_t)l)) { ra[r] = q; at = q + l; break; }
    }
    for (int i = 0; i < k && count < max; ) {
        char ch = flat[i];
        int s = i, kind = -1;
        if (ch == '"' || ch == '\'') {
            i++;
            while (i < k && flat[i] != ch) { if (flat[i] == '\\') i++; i++; }
            i++;
            if (ch == '"') kind = CGV_TEXT;
        } else if (isdigit((unsigned char)ch) || (ch == '.' && isdigit((unsigned char)flat[i + 1]))) {
            while (i < k && (isalnum((unsigned char)flat[i]) || flat[i] == '.' || flat[i] == '_' || ((flat[i] == '+' || flat[i] == '-') && (flat[i - 1] == 'e' || flat[i - 1] == 'E')))) i++;
            kind = CGV_NUM;
            if (s > 0 && flat[s - 1] == '-') {   // (its sign, when it's one: nothing to take away from before it)
                int q = s - 2;
                while (q >= 0 && flat[q] == ' ') q--;
                bool ret = q >= 5 && !strncmp(flat + q - 5, "return", 6);
                if (q < 0 || ret || strchr("=(,[{?:<>+-*/%&|!", flat[q])) s--;
            }
        } else if (isalpha((unsigned char)ch) || ch == '_') {
            while (i < k && (isalnum((unsigned char)flat[i]) || flat[i] == '_')) i++;
            if ((i - s == 4 && !strncmp(flat + s, "true", 4)) || (i - s == 5 && !strncmp(flat + s, "false", 5))) kind = CGV_BOOL;
        } else { i++; continue; }
        if (kind < 0 || i > k) continue;
        for (int r = 0; r < n->ntext; r++) {
            if (ra[r] < 0 || s < ra[r] || s >= ra[r] + rl[r]) continue;
            cg_value *v = &out[count++];
            v->kind = kind; v->pos = map[s]; v->end = map[i - 1] + 1; v->row = r; v->col = s - ra[r];
            v->ncol = i - s;
            if (v->col + v->ncol > rl[r]) v->ncol = rl[r] - v->col;   // (the rest: on the next row)
            break;
        }
    }
    return count;
}

// ---- an expression's value, its variables' known ("a=1.5;b=2;"): numbers, comparisons, C's maths; nothing that could do something

typedef struct cgev { const char *p, *end, *vars; bool ok; int deep; } cgev;
static double cgev_tern(cgev *e, bool *whole);
static void cgev_sp(cgev *e) { while (e->p < e->end && isspace((unsigned char)*e->p)) e->p++; }
static bool cgev_op(cgev *e, const char *op) {
    cgev_sp(e);
    size_t l = strlen(op);
    if ((size_t)(e->end - e->p) < l || strncmp(e->p, op, l)) return false;
    char nx = e->p + l < e->end ? e->p[l] : 0;
    if (l == 1 && (nx == '=' || ((op[0] == '<' || op[0] == '>' || op[0] == '+' || op[0] == '-') && nx == op[0]))) return false;   // (<=, <<, ++: not it)
    e->p += l;
    return true;
}
static bool cgev_var(cgev *e, const char *name, int n, double *v, bool *whole) {
    for (const char *q = e->vars; q && *q; ) {
        const char *eq = strchr(q, '='), *sc = eq ? strchr(eq, ';') : NULL;
        if (!sc) return false;
        if (eq - q == n && !strncmp(q, name, (size_t)n)) {
            if (sc - eq == 5 && !strncmp(eq + 1, "true", 4)) { *v = 1; *whole = true; return true; }
            if (sc - eq == 6 && !strncmp(eq + 1, "false", 5)) { *v = 0; *whole = true; return true; }
            char *stop;
            *v = strtod(eq + 1, &stop);
            *whole = !memchr(eq + 1, '.', (size_t)(sc - eq - 1));
            return stop == sc && stop > eq + 1;
        }
        q = sc + 1;
    }
    return false;
}
static double cgev_unary(cgev *e, bool *whole) {
    *whole = false;
    cgev_sp(e);
    if (++e->deep > 64 || e->p >= e->end) { e->ok = false; return 0; }
    double v = 0;
    if (cgev_op(e, "-")) v = -cgev_unary(e, whole);
    else if (cgev_op(e, "+")) v = cgev_unary(e, whole);
    else if (*e->p == '!' && (e->p + 1 >= e->end || e->p[1] != '=')) { e->p++; v = cgev_unary(e, whole) == 0; *whole = true; }
    else if (*e->p == '(') {
        const char *q = e->p + 1;         // (a cast?)
        static const char *const casts[] = { "double", "float", "int" };
        int cast = -1;
        for (int i = 0; i < 3; i++) { size_t l = strlen(casts[i]); if ((size_t)(e->end - q) > l && !strncmp(q, casts[i], l) && q[l] == ')') { cast = i; e->p = q + l + 1; } }
        if (cast >= 0) { v = cgev_unary(e, whole); *whole = cast == 2; if (cast == 2) v = trunc(v); }
        else { e->p++; v = cgev_tern(e, whole); if (!cgev_op(e, ")")) e->ok = false; }
    } else if (isdigit((unsigned char)*e->p) || *e->p == '.') {
        char *stop, buf[64];
        int n = 0;
        while (e->p + n < e->end && n < 63 && (isalnum((unsigned char)e->p[n]) || e->p[n] == '.' || ((e->p[n] == '+' || e->p[n] == '-') && n && (e->p[n - 1] == 'e' || e->p[n - 1] == 'E')))) { buf[n] = e->p[n]; n++; }
        buf[n] = 0;
        v = strtod(buf, &stop);
        *whole = !strchr(buf, '.') && !(strchr(buf, 'e') && buf[1] != 'x');
        if (*stop && strcmp(stop, "f")) e->ok = false;
        e->p += n;
    } else if (isalpha((unsigned char)*e->p) || *e->p == '_') {
        int n = 0;
        while (e->p + n < e->end && (isalnum((unsigned char)e->p[n]) || e->p[n] == '_')) n++;
        const char *name = e->p;
        e->p += n;
        cgev_sp(e);
        if (e->p < e->end && *e->p == '(') {
            e->p++;
            double a[3] = { 0 };
            bool w[3] = { 0 };
            int na = 0;
            if (!cgev_op(e, ")")) do { if (na == 3) { e->ok = false; break; } a[na] = cgev_tern(e, &w[na]); na++; } while (e->ok && cgev_op(e, ","));
            if (na && !cgev_op(e, ")")) e->ok = false;
            static const struct { const char *n; double (*f)(double); } f1[] = { { "sin", sin }, { "cos", cos }, { "tan", tan }, { "asin", asin }, { "acos", acos }, { "atan", atan }, { "sqrt", sqrt },
                { "fabs", fabs }, { "floor", floor }, { "ceil", ceil }, { "round", round }, { "exp", exp }, { "log2", log2 }, { "trunc", trunc } };
            static const struct { const char *n; double (*f)(double, double); } f2[] = { { "atan2", atan2 }, { "pow", pow }, { "fmod", fmod }, { "fmin", fmin }, { "fmax", fmax }, { "hypot", hypot } };
            bool found = false;
            for (int i = 0; i < 14 && na == 1; i++) if ((int)strlen(f1[i].n) == n && !strncmp(f1[i].n, name, (size_t)n)) { v = f1[i].f(a[0]); found = true; }
            for (int i = 0; i < 6 && na == 2; i++) if ((int)strlen(f2[i].n) == n && !strncmp(f2[i].n, name, (size_t)n)) { v = f2[i].f(a[0], a[1]); found = true; }
            if (na == 1 && n == 3 && !strncmp(name, "abs", 3)) { v = fabs(a[0]); *whole = w[0]; found = true; }
            if (!found) e->ok = false;
        } else if (n == 4 && !strncmp(name, "true", 4)) { v = 1; *whole = true; }
        else if (n == 5 && !strncmp(name, "false", 5)) { v = 0; *whole = true; }
        else if (!cgev_var(e, name, n, &v, whole)) e->ok = false;
        if (e->p < e->end && (*e->p == '.' || *e->p == '[' || *e->p == '(' || (*e->p == '-' && e->p + 1 < e->end && e->p[1] == '>'))) e->ok = false;   // (into a struct, an array)
    } else e->ok = false;
    e->deep--;
    return v;
}
static double cgev_mul(cgev *e, bool *whole) {
    double v = cgev_unary(e, whole);
    while (e->ok) {
        bool w;
        if (cgev_op(e, "*")) { double b = cgev_unary(e, &w); v *= b; *whole = *whole && w; }
        else if (cgev_op(e, "/")) { double b = cgev_unary(e, &w); if (b == 0 || (*whole && w && fmod(v, b) != 0)) e->ok = false; else v /= b; *whole = *whole && w; }   // (two whole ones that don't divide: C's or not, it can't tell)
        else if (cgev_op(e, "%")) { double b = cgev_unary(e, &w); if (b == 0) e->ok = false; else v = fmod(v, b); }
        else break;
    }
    return v;
}
static double cgev_add(cgev *e, bool *whole) {
    double v = cgev_mul(e, whole);
    while (e->ok) {
        bool w;
        if (cgev_op(e, "+")) { v += cgev_mul(e, &w); *whole = *whole && w; }
        else if (cgev_op(e, "-")) { v -= cgev_mul(e, &w); *whole = *whole && w; }
        else break;
    }
    return v;
}
static double cgev_cmp(cgev *e, bool *whole) {
    double v = cgev_add(e, whole);
    static const char *const ops[] = { "==", "!=", "<=", ">=", "<", ">" };
    while (e->ok) {
        int o = -1;
        for (int i = 0; i < 6 && o < 0; i++) if (cgev_op(e, ops[i])) o = i;
        if (o < 0) break;
        bool w;
        double b = cgev_add(e, &w);
        v = o == 0 ? v == b : o == 1 ? v != b : o == 2 ? v <= b : o == 3 ? v >= b : o == 4 ? v < b : v > b;
        *whole = true;
    }
    return v;
}
static double cgev_and(cgev *e, bool *whole) { double v = cgev_cmp(e, whole); while (e->ok && cgev_op(e, "&&")) { bool w; double b = cgev_cmp(e, &w); v = v != 0 && b != 0; *whole = true; } return v; }
static double cgev_or(cgev *e, bool *whole) { double v = cgev_and(e, whole); while (e->ok && cgev_op(e, "||")) { bool w; double b = cgev_and(e, &w); v = v != 0 || b != 0; *whole = true; } return v; }
static double cgev_tern(cgev *e, bool *whole) {
    double v = cgev_or(e, whole);
    if (e->ok && cgev_op(e, "?")) {
        bool wa, wb;
        double a = cgev_tern(e, &wa);
        if (!cgev_op(e, ":")) { e->ok = false; return 0; }
        double b = cgev_tern(e, &wb);
        *whole = wa && wb;
        return v != 0 ? a : b;
    }
    return v;
}
bool cg_eval(const char *text, int len, const char *vars, double *out) {
    cgev e = { text, text + len, vars, true, 0 };
    bool whole;
    double v = cgev_tern(&e, &whole);
    cgev_sp(&e);
    if (!e.ok || e.p != e.end || !isfinite(v)) return false;
    *out = v;
    return true;
}

// ---- what a function gives back, a struct's fields --------------------------------------------------------------------

#define CGF_WHY(...) snprintf(why, (size_t)whycap, __VA_ARGS__)
static void cgf_type_span(const char *src, int len, const cg_node *head, int *a, int *b) {   // (its return type: after static, inline..., up to its name)
    int o = cgf_open(src, len, head), e = o;
    *a = *b = -1;
    if (o < 0) return;
    while (e > head->pos && isspace((unsigned char)src[e - 1])) e--;
    while (e > head->pos && cgf_id(src[e - 1])) e--;
    int s = head->pos;
    for (;;) {
        while (s < e && isspace((unsigned char)src[s])) s++;
        static const char *const pre[] = { "static", "inline", "extern" };
        bool any = false;
        for (int i = 0; i < 3; i++) { int l = (int)strlen(pre[i]); if (s + l < e && !strncmp(src + s, pre[i], (size_t)l) && !cgf_id(src[s + l])) { s += l; any = true; break; } }
        if (!any) break;
    }
    *a = s; *b = e;
}
void cg_return_get(const char *src, int len, const cg_node *head, char *out, int cap) {
    int a, b;
    cgf_type_span(src, len, head, &a, &b);
    while (b > a && isspace((unsigned char)src[b - 1])) b--;
    snprintf(out, (size_t)cap, "%.*s", b > a ? b - a : 0, b > a ? src + a : "");
}
char *cg_return_set(const char *src, int len, const cg_graph *g, int head, const char *type, const char *value, int *out_len, char *why, int whycap) {
    if (head < 0 || head >= g->nnodes || g->nodes[head].kind != CG_FUNC) { CGF_WHY("not a function"); return NULL; }
    const cg_node *H = &g->nodes[head];
    int a, b;
    char was[80];
    cgf_type_span(src, len, H, &a, &b);
    cg_return_get(src, len, H, was, sizeof was);
    if (a < 0 || b <= a) { CGF_WHY("its type can't be found"); return NULL; }
    if (!strcmp(was, type)) { CGF_WHY("it gives back %s already", type); return NULL; }
    bool from_void = !strcmp(was, "void"), to_void = !strcmp(type, "void");
    int brace = cgf_open(src, len, H);
    brace = brace >= 0 ? cgf_close(src, len, brace) : -1;
    while (brace >= 0 && brace < len && src[brace] != '{') brace++;
    int end = brace >= 0 && brace < len ? cgf_close(src, len, brace) : -1;
    if (end < 0) { CGF_WHY("its body can't be found"); return NULL; }
    int ns = b;
    while (ns < len && cgf_id(src[ns])) ns++;
    if (to_void) {                        // (its value read somewhere: refused)
        cg_scope sc;
        if (cg_scope_build(&sc, src, len)) {
            int fd = cg_scope_at(&sc, b);
            for (int u = 0; fd >= 0 && u < sc.nuses; u++) {
                if (sc.uses[u].decl != fd || sc.uses[u].pos == b) continue;
                int q = sc.uses[u].pos - 1;
                while (q >= 0 && isspace((unsigned char)src[q])) q--;
                if (q >= 0 && !strchr(";{})", src[q])) { int l = 1; for (int i = 0; i < sc.uses[u].pos; i++) l += src[i] == '\n'; CGF_WHY("what it gives back is used (line %d)", l); cg_scope_free(&sc); return NULL; }
            }
        }
        cg_scope_free(&sc);
    }
    int last_ret = -1;                    // (its last statement a return: nothing to add)
    size_t cap = (size_t)len + 512, k = 0;
    for (int i = brace; i < end; i++) cap += (!strncmp(src + i, "return", 6)) * (strlen(value) + 4);
    char *t = (char *)malloc(cap);
    memcpy(t, src, (size_t)a); k = (size_t)a;
    k += (size_t)snprintf(t + k, cap - k, "%s%s", type, type[0] && type[strlen(type) - 1] == '*' ? "" : " ");
    for (int i = b; i < end; ) {
        int j = i > brace ? cgf_skip(src, len, i) : i;
        if (j != i) { if (j > end) j = end; memcpy(t + k, src + i, (size_t)(j - i)); k += (size_t)(j - i); i = j; continue; }
        if (i > brace && !strncmp(src + i, "return", 6) && !cgf_id(src[i - 1]) && !cgf_id(src[i + 6])) {
            int q = i + 6;
            while (q < end && src[q] != ';') { int z = cgf_skip(src, len, q); q = z != q ? z : q + 1; }
            int f = i + 6;
            while (f < q && isspace((unsigned char)src[f])) f++;
            if (from_void && f == q) k += (size_t)snprintf(t + k, cap - k, "return %s", value);
            else if (to_void) k += (size_t)snprintf(t + k, cap - k, "return");
            else { memcpy(t + k, src + i, (size_t)(q - i)); k += (size_t)(q - i); }
            last_ret = q;
            i = q;
            continue;
        }
        t[k++] = src[i++];
    }
    if (from_void) {                      // (its end reached: what it gives back there)
        bool done = false;
        if (last_ret >= 0) {
            int q = last_ret + 1, d = 0;
            while (q < end && isspace((unsigned char)src[q])) q++;
            for (int i = brace + 1; i < last_ret; i++) { int z = cgf_skip(src, len, i); if (z != i) { i = z - 1; continue; } if (src[i] == '{') d++; else if (src[i] == '}') d--; }
            int p = last_ret;             // (an if's: not the end's)
            while (p > brace && !(src[p] == 'r' && !strncmp(src + p, "return", 6))) p--;
            p--;
            while (p > brace && isspace((unsigned char)src[p])) p--;
            done = q == end && d == 0 && strchr(";{}", src[p]);
        }
        if (!done) {
            while (k > 0 && (t[k - 1] == ' ' || t[k - 1] == '\t')) k--;
            bool nl = k > 0 && t[k - 1] == '\n';
            k += (size_t)snprintf(t + k, cap - k, nl ? "    return %s;\n" : " return %s; ", value);
        }
    }
    cap = k + (size_t)(len - end) + 1;
    t = (char *)realloc(t, cap);
    memcpy(t + k, src + end, (size_t)(len - end)); k += (size_t)(len - end);
    t[k] = 0;
    *out_len = (int)k;
    return t;
}
static bool cgf_struct(const char *src, int len, const cg_node *n, int *open, int *close) {
    int i = n->pos, e = n->full_end < len ? n->full_end : len;
    bool is = false;
    for (; i < e; ) {
        int j = cgf_skip(src, len, i);
        if (j != i) { i = j; continue; }
        if (src[i] == '{') break;
        if (src[i] == '(' || src[i] == '=' || src[i] == ';') return false;
        if (!strncmp(src + i, "struct", 6) && (i == 0 || !cgf_id(src[i - 1])) && !cgf_id(src[i + 6])) is = true;
        i++;
    }
    if (!is || i >= e) return false;
    *open = i; *close = cgf_close(src, len, i);
    return *close > i;
}
int cg_fields(const char *src, int len, const cg_node *n, cg_field *out, int max) {
    int o, c, count = 0;
    if (!cgf_struct(src, len, n, &o, &c)) return 0;
    for (int i = o + 1; i < c; ) {        // (each declaration, up to its ';': the names before a , a [ or the ;)
        while (i < c && isspace((unsigned char)src[i])) i++;
        int j = cgf_skip(src, len, i);
        if (j != i) { i = j; continue; }
        if (i >= c) break;
        int s = i, d = 0, name = -1, nend = -1, first = count;
        bool closed = false;
        for (; i < c; ) {
            j = cgf_skip(src, len, i);
            if (j != i) { i = j; continue; }
            char ch = src[i];
            if (cgf_id(ch) && !d && !closed) { name = i; while (i < c && cgf_id(src[i])) i++; nend = i; continue; }
            if (strchr("([{", ch)) { d++; if (ch == '[' && d == 1) closed = true; }
            else if (strchr(")]}", ch)) d--;
            else if (!d && (ch == ',' || ch == ';')) {
                if (name >= 0 && count < max) { cg_field *F = &out[count++]; snprintf(F->name, sizeof F->name, "%.*s", nend - name, src + name); F->pos = s; F->end = i + 1; F->alone = true; }
                name = -1; closed = false;
                if (ch == ';') { i++; break; }
            }
            i++;
        }
        for (int k = first; k < count; k++) { out[k].end = i; out[k].alone = count - first == 1; }
    }
    return count;
}
char *cg_field_add(const char *src, int len, const cg_node *n, const char *decl, int *out_len, char *why, int whycap) {
    int o, c;
    if (!cgf_struct(src, len, n, &o, &c)) { CGF_WHY("not a struct with its fields here"); return NULL; }
    int q = c;
    while (q > o && (src[q - 1] == ' ' || src[q - 1] == '\t')) q--;
    char add[300], ind[64] = "    ";
    int al;
    if (src[q - 1] == '\n') {             // (its } on a line of its own: a line before it, as the last field's)
        int l = q - 1;
        while (l > o && src[l - 1] != '\n') l--;
        int k = 0;
        while (k < 63 && (src[l + k] == ' ' || src[l + k] == '\t')) { ind[k] = src[l + k]; k++; }
        if (k && l > o) ind[k] = 0; else snprintf(ind, sizeof ind, "    ");
        al = snprintf(add, sizeof add, "%s%s;\n", ind, decl);
        return splice(src, len, q, q, add, al, out_len);
    }
    al = snprintf(add, sizeof add, " %s; ", decl);
    return splice(src, len, q, c, add, al, out_len);
}
char *cg_field_remove(const char *src, int len, const cg_node *n, int which, int *out_len, char *why, int whycap) {
    cg_field f[64];
    int nf = cg_fields(src, len, n, f, 64);
    if (which < 0 || which >= nf) { CGF_WHY("no such field"); return NULL; }
    if (!f[which].alone) { CGF_WHY("it's declared with others (%.60s): change that line by hand", f[which].name); return NULL; }
    int l = (int)strlen(f[which].name), uses = 0, line = 0;
    for (int i = 0, ln = 1; i < len; ) {
        int j = cgf_skip(src, len, i);
        if (j != i) { for (; i < j && i < len; i++) ln += src[i] == '\n'; continue; }
        if (src[i] == '\n') ln++;
        if ((src[i] == '.' || (src[i] == '>' && i && src[i - 1] == '-')) && i + 1 + l <= len && !strncmp(src + i + 1, f[which].name, (size_t)l) && !cgf_id(i + 1 + l < len ? src[i + 1 + l] : 0)) { if (!uses++) line = ln; }
        i++;
    }
    if (uses) { CGF_WHY("%s is used %d time%s (line %d first)", f[which].name, uses, uses == 1 ? "" : "s", line); return NULL; }
    int a = f[which].pos, b = f[which].end, s = a;
    while (s > 0 && (src[s - 1] == ' ' || src[s - 1] == '\t')) s--;
    int e = b;
    while (e < len && (src[e] == ' ' || src[e] == '\t' || src[e] == '\r')) e++;
    if (src[e] == '/' && src[e + 1] == '/' && s > 0 && src[s - 1] == '\n') while (e < len && src[e] != '\n') e++;   // (its comment, on its line)
    if (s > 0 && src[s - 1] == '\n' && e < len && src[e] == '\n') return splice(src, len, s, e + 1, "", 0, out_len);
    return splice(src, len, a, e, "", 0, out_len);
}
#undef CGF_WHY
