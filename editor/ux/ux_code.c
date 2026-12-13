// ux_code.c: a code editor on ux (ux_code.h)
#include "ux_code.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct ucode_edit {               // one change: at, what was there (del) and what is now (ins); carets before, after
    int at, ndel, nins;
    char *del, *ins;
    int c0, a0, c1, a1;
    int group;                            // (undone together: a word typed, a paste, an indent)
} ucode_edit;

struct ux_code {
    char *buf; int cap, len;
    bool ro; int tab; bool clang, plain;   // (plain: lang "plain": a text area, no gutter, no minimap, nothing completed)
    int caret, anchor;
    int mc[64][2], nmc;                   // more carets (Ctrl+D, Alt+click): each its caret and anchor, the keys done at each
    float want_x;                         // (up, down: the column it came from; -1 none)
    float sx, sy, sx_to, sy_to;
    int *ls, nls, capls;                  // where each line starts
    int widest;                           // the longest line (columns)
    ucode_edit *u; int nu, capu, top;     // the changes; top: how many are done (the rest: redo)
    int group, last_kind; double last_t;
    bool changed, refused, to_caret;
    bool pend_goto, pend_sel; int pend_line, pend_col, pend_a, pend_c;
    double moved;                         // (the caret's blink starts again when it moves)
    int clicks; double click_t; int click_at; bool dragging; int drag_mode, drag_a, drag_b;
    bool find_open, goto_open, find_focus, goto_focus; char find[128], gotot[16];
    bool f9, f12, menu_def; int toggle_line, definition;
    int view_lines;
    Uint32 buttons;
    bool had;                             // (it had the keys: a click elsewhere takes them)
    // Replay's (lite's plugins): what it shows, what it completes, its bookmarks and macro, its indentation and zoom
    bool show_ws, no_guides, no_rainbow, no_occur, no_autoclose;
    int line_guide;                       // (a faint line at this column: 120)
    bool ac_open; int ac_n, ac_sel, ac_start; char ac[12][48];   // (completion: the words that start as the one typed)
    int bm[64], nbm;                      // bookmarks (lines, 0 based): Ctrl+F2 one, F2 / Shift+F2 the next / the last
    SDL_Event rec[512]; int nrec; bool recording, playing;   // a macro: Ctrl+Shift+; records / stops, Ctrl+; plays
    bool detect; bool tabs; int det_tab;  // (its indentation, read from it when it's new: tabs or spaces, how many)
    float zoom;                           // (Ctrl+wheel, Ctrl+= / Ctrl+-, Ctrl+0: its text's size)
};

ux_code *ux_code_new(void) {
    ux_code *c = calloc(1, sizeof *c);
    c->want_x = -1; c->definition = -1;
    c->line_guide = 120; c->detect = true; c->zoom = 1;
    return c;
}
static void uc_clear_undo(ux_code *c) {
    for (int i = 0; i < c->nu; i++) { free(c->u[i].del); free(c->u[i].ins); }
    c->nu = c->top = 0;
}
void ux_code_free(ux_code *c) { if (!c) return; uc_clear_undo(c); free(c->u); free(c->ls); free(c); }
void ux_code_forget(ux_code *c) { uc_clear_undo(c); c->caret = c->anchor = 0; c->nmc = 0; c->sy = c->sy_to = c->sx = c->sx_to = 0; c->nbm = 0; c->ac_open = false; c->detect = true; }
void ux_code_goto(ux_code *c, int line, int col) { c->nmc = 0; c->pend_goto = true; c->pend_line = line; c->pend_col = col; }
void ux_code_select(ux_code *c, int anchor, int caret) { c->nmc = 0; c->pend_sel = true; c->pend_a = anchor; c->pend_c = caret; }

// ---- the text: lines, columns ----------------------------------------------------------------------------------------

static int uc_next(const char *s, int i, int n) { if (i >= n) return n; i++; while (i < n && ((unsigned char)s[i] & 0xC0) == 0x80) i++; return i; }
static int uc_prev(const char *s, int i) { if (i <= 0) return 0; i--; while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80) i--; return i; }
static void uc_index(ux_code *c) {
    c->len = (int)strlen(c->buf);
    c->nls = 0;
    int col = 0;
    c->widest = 0;
    for (int i = 0; i <= c->len; i++) {
        if (i == 0 || c->buf[i - 1] == '\n') {
            if (c->nls == c->capls) { c->capls = c->capls ? c->capls * 2 : 1024; c->ls = realloc(c->ls, sizeof *c->ls * (size_t)c->capls); }
            c->ls[c->nls++] = i;
            col = 0;
        }
        if (i < c->len && c->buf[i] != '\n') {
            if (c->buf[i] == '\t') col = (col / c->tab + 1) * c->tab;
            else if (((unsigned char)c->buf[i] & 0xC0) != 0x80) col++;
            if (col > c->widest) c->widest = col;
        }
    }
}
static int uc_line(const ux_code *c, int pos) {   // (0 based)
    int lo = 0, hi = c->nls - 1;
    while (lo < hi) { int m = (lo + hi + 1) / 2; if (c->ls[m] <= pos) lo = m; else hi = m - 1; }
    return lo;
}
static int uc_end(const ux_code *c, int line) { return line + 1 < c->nls ? c->ls[line + 1] - 1 : c->len; }
static int uc_col(const ux_code *c, int pos) {    // (its column: tabs to their stop)
    int l = uc_line(c, pos), col = 0;
    for (int i = c->ls[l]; i < pos; i = uc_next(c->buf, i, c->len)) col = c->buf[i] == '\t' ? (col / c->tab + 1) * c->tab : col + 1;
    return col;
}
static int uc_at_col(const ux_code *c, int line, float col) {   // the place nearest that column on the line
    int i = c->ls[line], e = uc_end(c, line), cc = 0;
    while (i < e) {
        int nc = c->buf[i] == '\t' ? (cc / c->tab + 1) * c->tab : cc + 1;
        if ((cc + nc) * 0.5f >= col) break;
        cc = nc; i = uc_next(c->buf, i, c->len);
    }
    return i;
}
static bool uc_word(char ch) { return ch == '_' || SDL_isalnum((unsigned char)ch) || ((unsigned char)ch & 0x80); }
static int uc_word_left(const ux_code *c, int i) {
    while (i > 0 && SDL_isspace((unsigned char)c->buf[i - 1]) && c->buf[i - 1] != '\n') i--;
    if (i > 0 && uc_word(c->buf[i - 1])) { while (i > 0 && uc_word(c->buf[i - 1])) i--; }
    else if (i > 0) i = uc_prev(c->buf, i);
    return i;
}
static int uc_word_right(const ux_code *c, int i) {
    if (i < c->len && uc_word(c->buf[i])) { while (i < c->len && uc_word(c->buf[i])) i++; }
    else if (i < c->len) i = uc_next(c->buf, i, c->len);
    while (i < c->len && SDL_isspace((unsigned char)c->buf[i]) && c->buf[i] != '\n') i++;
    return i;
}
static int uc_lo(const ux_code *c) { return c->caret < c->anchor ? c->caret : c->anchor; }
static int uc_hi(const ux_code *c) { return c->caret < c->anchor ? c->anchor : c->caret; }

// ---- changes, undone and done again --------------------------------------------------------------------------------

static void uc_raw(ux_code *c, int a, int b, const char *s, int n) {
    memmove(c->buf + a + n, c->buf + b, (size_t)(c->len - b + 1));
    if (n) memcpy(c->buf + a, s, (size_t)n);
    c->len += n - (b - a);
    c->changed = true;
}
// [a, b) replaced by s (n bytes); kind: 1 typing, 2 deleting, 0 anything else (its own step); false: read only, or no room
static bool uc_replace(ux_code *c, int a, int b, const char *s, int n, int kind) {
    if (c->ro || (a == b && n == 0)) return false;
    if (c->len - (b - a) + n >= c->cap) { c->refused = true; return false; }
    double now = SDL_GetTicks() / 1000.0;
    bool join = false;
    if (kind && kind == c->last_kind && now - c->last_t < 1.0 && c->top > 0 && c->top == c->nu) {
        const ucode_edit *p = &c->u[c->top - 1];
        bool nl = memchr(s, '\n', (size_t)n) != NULL;
        if (kind == 1 && a == b && p->at + p->nins == a && !nl && !(n == 1 && s[0] == ' ' && p->nins && p->ins[p->nins - 1] != ' ')) join = true;
        if (kind == 2 && n == 0 && (b == p->at || a == p->at)) join = true;
    }
    if (!join) c->group++;
    c->last_kind = kind; c->last_t = now;
    for (int i = c->top; i < c->nu; i++) { free(c->u[i].del); free(c->u[i].ins); }
    c->nu = c->top;
    if (c->nu == c->capu) { c->capu = c->capu ? c->capu * 2 : 256; c->u = realloc(c->u, sizeof *c->u * (size_t)c->capu); }
    ucode_edit *e = &c->u[c->nu++];
    c->top = c->nu;
    e->at = a; e->ndel = b - a; e->nins = n;
    e->del = malloc((size_t)(b - a) + 1); memcpy(e->del, c->buf + a, (size_t)(b - a));
    e->ins = malloc((size_t)n + 1); memcpy(e->ins, s, (size_t)n);
    e->c0 = c->caret; e->a0 = c->anchor; e->group = c->group;
    uc_raw(c, a, b, s, n);
    c->caret = c->anchor = a + n;
    e->c1 = e->a1 = c->caret;
    c->to_caret = true; c->want_x = -1;
    return true;
}
static void uc_set_after(ux_code *c) { if (c->top > 0) { c->u[c->top - 1].c1 = c->caret; c->u[c->top - 1].a1 = c->anchor; } }
static void uc_undo(ux_code *c) {
    if (!c->top || c->ro) return;
    int g = c->u[c->top - 1].group;
    while (c->top > 0 && c->u[c->top - 1].group == g) {
        ucode_edit *e = &c->u[--c->top];
        uc_raw(c, e->at, e->at + e->nins, e->del, e->ndel);
        c->caret = e->c0; c->anchor = e->a0;
    }
    c->last_kind = 0; c->to_caret = true;
}
static void uc_redo(ux_code *c) {
    if (c->top >= c->nu || c->ro) return;
    int g = c->u[c->top].group;
    while (c->top < c->nu && c->u[c->top].group == g) {
        ucode_edit *e = &c->u[c->top++];
        uc_raw(c, e->at, e->at + e->ndel, e->ins, e->nins);
        c->caret = e->c1; c->anchor = e->a1;
    }
    c->last_kind = 0; c->to_caret = true;
}
static void uc_type(ux_code *c, const char *s, int n, int kind) { uc_replace(c, uc_lo(c), uc_hi(c), s, n, kind); }

// the lines from a to b (offsets): each one's start, through fn; one step
static void uc_lines_do(ux_code *c, bool (*fn)(ux_code *c, int at)) {
    int la = uc_line(c, uc_lo(c)), lb = uc_line(c, uc_hi(c));
    if (lb > la && c->ls[lb] == uc_hi(c)) lb--;   // (a selection ending at a line's start: not that line)
    bool sel = c->caret != c->anchor;
    int g = ++c->group, kind = c->last_kind;
    int a_line = la, b_line = lb;
    for (int l = lb; l >= la; l--) {
        uc_index(c);
        int before = c->nu;
        fn(c, c->ls[l]);
        if (c->nu > before) c->u[c->nu - 1].group = g;
    }
    c->group = g; c->last_kind = kind == 0 ? 0 : -1;
    uc_index(c);
    if (sel) { c->anchor = c->ls[a_line]; c->caret = uc_end(c, b_line); }
    uc_set_after(c);
}
static bool uc_indent_at(ux_code *c, int at) { char sp[16]; int n = c->tab < 16 ? c->tab : 15; memset(sp, ' ', (size_t)n); int ca = c->caret, an = c->anchor; bool ok = uc_replace(c, at, at, sp, n, 0); c->caret = ca >= at ? ca + n : ca; c->anchor = an >= at ? an + n : an; return ok; }
static bool uc_outdent_at(ux_code *c, int at) {
    int n = 0;
    if (c->buf[at] == '\t') n = 1;
    else while (n < c->tab && c->buf[at + n] == ' ') n++;
    if (!n) return false;
    int ca = c->caret, an = c->anchor;
    bool ok = uc_replace(c, at, at + n, "", 0, 0);
    c->caret = ca > at ? (ca - n > at ? ca - n : at) : ca; c->anchor = an > at ? (an - n > at ? an - n : at) : an;
    return ok;
}
static bool uc_comment_on;
static bool uc_comment_at(ux_code *c, int at) {
    int i = at;
    while (c->buf[i] == ' ' || c->buf[i] == '\t') i++;
    if (c->buf[i] == '\n' || !c->buf[i]) return false;
    int ca = c->caret, an = c->anchor;
    if (uc_comment_on) {
        bool ok = uc_replace(c, i, i, "// ", 3, 0);
        c->caret = ca >= i ? ca + 3 : ca; c->anchor = an >= i ? an + 3 : an;
        return ok;
    }
    if (strncmp(c->buf + i, "//", 2)) return false;
    int n = c->buf[i + 2] == ' ' ? 3 : 2;
    bool ok = uc_replace(c, i, i + n, "", 0, 0);
    c->caret = ca > i ? (ca - n > i ? ca - n : i) : ca; c->anchor = an > i ? (an - n > i ? an - n : i) : an;
    return ok;
}
static void uc_toggle_comment(ux_code *c) {
    int la = uc_line(c, uc_lo(c)), lb = uc_line(c, uc_hi(c));
    if (lb > la && c->ls[lb] == uc_hi(c)) lb--;
    uc_comment_on = false;                // (any line not commented: all of them commented)
    for (int l = la; l <= lb; l++) {
        int i = c->ls[l];
        while (c->buf[i] == ' ' || c->buf[i] == '\t') i++;
        if (c->buf[i] != '\n' && c->buf[i] && strncmp(c->buf + i, "//", 2)) uc_comment_on = true;
    }
    uc_lines_do(c, uc_comment_at);
}

static int uc_match(const ux_code *c, int at) {   // the bracket at `at`'s partner, or -1
    static const char open[] = "([{", close[] = ")]}";
    char ch = c->buf[at];
    const char *o = strchr(open, ch), *cl = strchr(close, ch);
    if (!ch || (!o && !cl)) return -1;
    char want = o ? close[o - open] : open[cl - close];
    int dir = o ? 1 : -1, depth = 0;
    for (int i = at, steps = 0; i >= 0 && i < c->len && steps < 200000; i += dir, steps++) {
        if (c->buf[i] == ch) depth++;
        else if (c->buf[i] == want && --depth == 0) return i;
    }
    return -1;
}
static void uc_copy(ux_code *c, bool cut) {
    if (c->nmc && !cut) {                 // (several chosen: each, a line apart, in the text's order)
        int n = c->nmc + 1, sel[65][2], tot = 0;
        sel[0][0] = uc_lo(c); sel[0][1] = uc_hi(c);
        for (int i = 0; i < c->nmc; i++) { int x0 = c->mc[i][0], x1 = c->mc[i][1]; sel[i + 1][0] = x0 < x1 ? x0 : x1; sel[i + 1][1] = x0 < x1 ? x1 : x0; }
        for (int i = 1; i < n; i++) for (int j = i; j > 0 && sel[j][0] < sel[j - 1][0]; j--) { int t0 = sel[j][0], t1 = sel[j][1]; sel[j][0] = sel[j - 1][0]; sel[j][1] = sel[j - 1][1]; sel[j - 1][0] = t0; sel[j - 1][1] = t1; }
        for (int i = 0; i < n; i++) tot += sel[i][1] - sel[i][0] + 1;
        char *t = malloc((size_t)tot + 1), *o = t;
        for (int i = 0; i < n; i++) { memcpy(o, c->buf + sel[i][0], (size_t)(sel[i][1] - sel[i][0])); o += sel[i][1] - sel[i][0]; if (i + 1 < n) *o++ = '\n'; }
        *o = 0;
        SDL_SetClipboardText(t);
        free(t);
        return;
    }
    int a = uc_lo(c), b = uc_hi(c);
    if (a == b) { int l = uc_line(c, c->caret); a = c->ls[l]; b = l + 1 < c->nls ? c->ls[l + 1] : c->len; }   // (nothing chosen: its line)
    char *t = malloc((size_t)(b - a) + 1);
    memcpy(t, c->buf + a, (size_t)(b - a)); t[b - a] = 0;
    SDL_SetClipboardText(t);
    free(t);
    if (cut && !c->ro) { c->anchor = a; c->caret = b; uc_type(c, "", 0, 0); }
}
static void uc_paste(ux_code *c) {
    char *t = SDL_GetClipboardText();
    if (!t) return;
    int n = 0;                            // (\r\n: \n)
    for (int i = 0; t[i]; i++) if (t[i] != '\r') t[n++] = t[i];
    t[n] = 0;
    uc_type(c, t, n, 0);
    SDL_free(t);
}
static bool uc_find_next(ux_code *c, bool back) {
    int n = (int)strlen(c->find);
    if (!n || !c->len) return false;
    int from = back ? uc_lo(c) - 1 : uc_hi(c);
    for (int k = 0; k < 2; k++) {         // (to the end, then from the start: around)
        if (!back) {
            for (int i = from; i + n <= c->len; i++) if (!SDL_strncasecmp(c->buf + i, c->find, (size_t)n)) { c->anchor = i; c->caret = i + n; c->to_caret = true; return true; }
            from = 0;
        } else {
            for (int i = from; i >= 0; i--) if (i + n <= c->len && !SDL_strncasecmp(c->buf + i, c->find, (size_t)n)) { c->anchor = i; c->caret = i + n; c->to_caret = true; return true; }
            from = c->len - n;
        }
    }
    return false;
}

// ---- keys ---------------------------------------------------------------------------------------------------------

static void uc_move(ux_code *c, int to, bool shift) { c->caret = to < 0 ? 0 : to > c->len ? c->len : to; if (!shift) c->anchor = c->caret; c->to_caret = true; c->moved = SDL_GetTicks() / 1000.0; c->last_kind = 0; }
static void uc_vert(ux_code *c, int dl, bool shift) {
    int l = uc_line(c, c->caret);
    if (c->want_x < 0) c->want_x = (float)uc_col(c, c->caret);
    int nl = l + dl;
    float wx = c->want_x;
    if (nl < 0) uc_move(c, 0, shift);
    else if (nl >= c->nls) uc_move(c, c->len, shift);
    else uc_move(c, uc_at_col(c, nl, wx), shift);
    c->want_x = wx;
}
static void uc_enter(ux_code *c) {
    int l = uc_line(c, uc_lo(c)), s = c->ls[l], i = s;
    char ind[256];
    int n = 0;
    ind[n++] = '\n';
    while ((c->buf[i] == ' ' || c->buf[i] == '\t') && i < uc_lo(c) && n < 200) ind[n++] = c->buf[i++];
    int p = uc_lo(c) - 1;
    while (p >= s && (c->buf[p] == ' ' || c->buf[p] == '\t')) p--;
    bool deeper = c->clang && p >= s && strchr("{([", c->buf[p]);
    int base = n;
    if (deeper) for (int k = 0; k < c->tab && n < 250; k++) ind[n++] = ' ';
    int q = uc_hi(c);
    bool closing = deeper && q < c->len && strchr("})]", c->buf[q]);
    if (closing) {                        // ({|} Enter: the } on a line of its own, the caret between)
        int caret_at = n;
        memcpy(ind + n, ind, (size_t)base); n += base;
        uc_type(c, ind, n, 0);
        c->caret = c->anchor = uc_lo(c) - n + caret_at;
        if (c->caret < 0) c->caret = c->anchor = 0;
        uc_set_after(c);
        return;
    }
    uc_type(c, ind, n, 0);
}
static void uc_backspace(ux_code *c, bool ctrl) {
    if (c->caret != c->anchor) { uc_type(c, "", 0, 2); return; }
    int i = c->caret, l = uc_line(c, i), s = c->ls[l];
    if (!i) return;
    if (!ctrl && !c->no_autoclose && c->clang && i < c->len) {   // (between a pair just typed: both gone)
        char a = c->buf[i - 1], b = c->buf[i];
        if ((a == '(' && b == ')') || (a == '[' && b == ']') || (a == '{' && b == '}') || (a == '"' && b == '"') || (a == '\'' && b == '\'')) { c->anchor = i - 1; c->caret = i + 1; uc_type(c, "", 0, 2); return; }
    }
    int to = uc_prev(c->buf, i);
    if (ctrl) to = uc_word_left(c, i);
    else {                                // (in the indentation: back to the last stop)
        bool blank = true;
        for (int k = s; k < i; k++) if (c->buf[k] != ' ') { blank = false; break; }
        if (blank && i > s) { int col = i - s, back = col % c->tab ? col % c->tab : c->tab; to = i - back < s ? s : i - back; }
    }
    c->anchor = to; uc_type(c, "", 0, 2);
}
static void uc_delete(ux_code *c, bool ctrl) {
    if (c->caret != c->anchor) { uc_type(c, "", 0, 2); return; }
    if (c->caret >= c->len) return;
    c->anchor = ctrl ? uc_word_right(c, c->caret) : uc_next(c->buf, c->caret, c->len);
    uc_type(c, "", 0, 2);
}
static void uc_ac_update(ux_code *c);
static bool uc_closer(char ch) { return ch == ')' || ch == ']' || ch == '}' || ch == '"' || ch == '\''; }
static void uc_text(ux_code *c, const char *t) {
    int n = (int)strlen(t);
    if (n == 1 && !c->no_autoclose && c->clang) {   // brackets and quotes in pairs (Replay's autoinsert): typed over the closing one
        char ch = t[0], nx = c->caret < c->len ? c->buf[c->caret] : 0, pv = c->caret > 0 ? c->buf[c->caret - 1] : 0;
        if (c->caret == c->anchor && uc_closer(ch) && nx == ch) { c->caret = c->anchor = c->caret + 1; c->last_kind = 0; return; }
        const char *open = "([{\"'", *close = ")]}\"'";
        const char *w = strchr(open, ch);
        if (w && ch) {
            char pair[2] = { ch, close[w - open] };
            bool quote = ch == '"' || ch == '\'';
            if (c->caret != c->anchor && !memchr(c->buf + uc_lo(c), '\n', (size_t)(uc_hi(c) - uc_lo(c)))) {   // (what's chosen: wrapped)
                int a = uc_lo(c), b = uc_hi(c), g = c->group + 1;
                uc_replace(c, b, b, pair + 1, 1, 0); c->u[c->top - 1].group = g;
                uc_replace(c, a, a, pair, 1, 0); c->u[c->top - 1].group = g; c->group = g;
                c->anchor = a + 1; c->caret = b + 1;
                return;
            }
            bool room = !nx || nx == ' ' || nx == '\t' || nx == '\n' || nx == ';' || nx == ',' || strchr(")]}", nx);
            if (room && (!quote || !uc_word(pv))) {
                uc_type(c, pair, 2, 1);
                c->caret = c->anchor = c->caret - 1;
                uc_set_after(c);
                return;
            }
        }
    }
    if (n == 1 && t[0] == '}' && c->caret == c->anchor && c->clang) {   // (} on a blank line: a level back)
        int l = uc_line(c, c->caret), s = c->ls[l];
        bool blank = true;
        for (int k = s; k < c->caret; k++) if (c->buf[k] != ' ' && c->buf[k] != '\t') { blank = false; break; }
        if (blank && c->caret - s >= c->tab) {
            int g = c->group + 1;
            c->anchor = c->caret - c->tab;
            uc_replace(c, c->anchor, c->caret, "}", 1, 0);
            c->u[c->top - 1].group = g; c->group = g;
            return;
        }
    }
    uc_type(c, t, n, 1);
    if (n >= 1 && uc_word(t[n - 1]) && !c->plain) uc_ac_update(c); else c->ac_open = false;
}
// completion (Replay's autocomplete): the words of the text, and C's, that start as the one being typed (2 letters on)
static void uc_ac_update(ux_code *c) {
    int b = c->caret, a = b;
    while (a > 0 && uc_word(c->buf[a - 1])) a--;
    c->ac_open = false; c->ac_n = 0;
    if (b - a < 2 || b - a > 40 || (c->buf[a] >= '0' && c->buf[a] <= '9')) return;
    if (b < c->len && uc_word(c->buf[b])) return;   // (in the middle of a word: none)
    int n = b - a;
    c->ac_start = a;
    static const char *const extra[] = { "return", "continue", "default", "typedef", "unsigned", "static", "struct", "switch", "double", "float", "while", "const",
        "rp_world", "rp_node", "rp_num", "rp_set_num", "rp_int", "rp_set_int", "rp_bool", "rp_set_bool", "rp_text", "rp_log", "rp_sound", "rp_node_at", "rp_pressed", "rp_action", NULL };
    for (int pass = 0; pass < 2 && c->ac_n < 12; pass++) {
        if (pass == 0) {
            for (int i = 0; i < c->len && c->ac_n < 12;) {
                if (!uc_word(c->buf[i]) || (i > 0 && uc_word(c->buf[i - 1]))) { i++; continue; }
                int e = i;
                while (e < c->len && uc_word(c->buf[e])) e++;
                if (i != a && e - i > n && e - i < 48 && !memcmp(c->buf + i, c->buf + a, (size_t)n)) {
                    bool dup = false;
                    for (int k = 0; k < c->ac_n && !dup; k++) dup = (int)strlen(c->ac[k]) == e - i && !memcmp(c->ac[k], c->buf + i, (size_t)(e - i));
                    if (!dup) { memcpy(c->ac[c->ac_n], c->buf + i, (size_t)(e - i)); c->ac[c->ac_n][e - i] = 0; c->ac_n++; }
                }
                i = e;
            }
        } else if (c->clang) {
            for (int k = 0; extra[k] && c->ac_n < 12; k++) {
                int l = (int)strlen(extra[k]);
                if (l <= n || memcmp(extra[k], c->buf + a, (size_t)n)) continue;
                bool dup = false;
                for (int q = 0; q < c->ac_n && !dup; q++) dup = !strcmp(c->ac[q], extra[k]);
                if (!dup) SDL_strlcpy(c->ac[c->ac_n++], extra[k], sizeof c->ac[0]);
            }
        }
    }
    for (int i = 1; i < c->ac_n; i++) for (int j = i; j > 0 && strlen(c->ac[j]) < strlen(c->ac[j - 1]); j--) { char t[48]; memcpy(t, c->ac[j], 48); memcpy(c->ac[j], c->ac[j - 1], 48); memcpy(c->ac[j - 1], t, 48); }   // (shortest first)
    c->ac_sel = 0;
    c->ac_open = c->ac_n > 0;
}
static void uc_ac_take(ux_code *c) {     // the one picked, in place of what was typed of it
    if (!c->ac_open || c->ac_sel < 0 || c->ac_sel >= c->ac_n) return;
    c->anchor = c->ac_start;
    uc_type(c, c->ac[c->ac_sel], (int)strlen(c->ac[c->ac_sel]), 0);
    c->ac_open = false;
}
static void uc_ribbon(ui2d_ctx *u, float x0, float y0, float w, float h, ui2d_color c) {   // a bookmark's ribbon: two halves, overlapping a little (no seam down its middle)
    float m = x0 + w * 0.5f, ny = y0 + h - w * 0.45f, o = 0.6f;
    ui2d_vec2 l[4] = { { x0, y0 }, { m + o, y0 }, { m + o, ny + o * 0.9f }, { x0, y0 + h } };
    ui2d_vec2 r[4] = { { m - o, y0 }, { x0 + w, y0 }, { x0 + w, y0 + h }, { m - o, ny + o * 0.9f } };
    ui2d_convex_fill(u, l, 4, c);
    ui2d_convex_fill(u, r, 4, c);
}
static void uc_bookmark_at(ux_code *c, int l) {   // that line's bookmark on or off
    for (int i = 0; i < c->nbm; i++) if (c->bm[i] == l) { c->bm[i] = c->bm[--c->nbm]; return; }
    if (c->nbm < 64) c->bm[c->nbm++] = l;
}
static void uc_bookmark(ux_code *c, int how) {   // 0 its line's on or off, 1 the next, -1 the last (round)
    int l = uc_line(c, c->caret);
    if (!how) { uc_bookmark_at(c, l); return; }
    int best = -1;
    for (int i = 0; i < c->nbm; i++) {
        int b = c->bm[i];
        if (how > 0 ? b > l && (best < 0 || b < best) : b < l && (best < 0 || b > best)) best = b;
    }
    if (best < 0) for (int i = 0; i < c->nbm; i++) { int b = c->bm[i]; if (best < 0 || (how > 0 ? b < best : b > best)) best = b; }   // (round)
    if (best >= 0 && best < c->nls) uc_move(c, c->ls[best], false);
}
static bool uc_key1(void *user, const SDL_Event *ev) {
    ux_code *c = user;
    if (!c->buf) return false;
    if (ev->type == SDL_EVENT_TEXT_INPUT) { if (!c->ro) uc_text(c, ev->text.text); uc_index(c); return true; }
    if (ev->type == SDL_EVENT_KEY_UP) return true;
    SDL_Keymod m = ev->key.mod;
    bool shift = (m & SDL_KMOD_SHIFT) != 0, ctrl = (m & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
    SDL_Keycode k = ev->key.key;
    bool took = true;
    if (c->ac_open) {                     // (completing: Up / Down pick, Tab / Enter take it, Escape drops it; other keys: on, it closes)
        if (k == SDLK_UP) { c->ac_sel = (c->ac_sel + c->ac_n - 1) % c->ac_n; return true; }
        if (k == SDLK_DOWN) { c->ac_sel = (c->ac_sel + 1) % c->ac_n; return true; }
        if ((k == SDLK_TAB || k == SDLK_RETURN || k == SDLK_KP_ENTER) && !shift && !ctrl) { if (!c->ro) uc_ac_take(c); uc_index(c); return true; }
        if (k == SDLK_ESCAPE) { c->ac_open = false; return true; }
        if (k != SDLK_BACKSPACE && k != SDLK_LSHIFT && k != SDLK_RSHIFT) c->ac_open = false;
    }
    if (k != SDLK_UP && k != SDLK_DOWN && k != SDLK_PAGEUP && k != SDLK_PAGEDOWN) c->want_x = -1;
    switch (k) {
    case SDLK_F2: uc_bookmark(c, ctrl ? 0 : shift ? -1 : 1); break;
    case SDLK_LEFT:
        if (c->caret != c->anchor && !shift && !ctrl) uc_move(c, uc_lo(c), false);
        else uc_move(c, ctrl ? uc_word_left(c, c->caret) : uc_prev(c->buf, c->caret), shift);
        break;
    case SDLK_RIGHT:
        if (c->caret != c->anchor && !shift && !ctrl) uc_move(c, uc_hi(c), false);
        else uc_move(c, ctrl ? uc_word_right(c, c->caret) : uc_next(c->buf, c->caret, c->len), shift);
        break;
    case SDLK_UP: if (ctrl) { c->sy_to -= 20; break; } uc_vert(c, -1, shift); break;
    case SDLK_DOWN: if (ctrl) { c->sy_to += 20; break; } uc_vert(c, 1, shift); break;
    case SDLK_PAGEUP: uc_vert(c, -(c->view_lines > 2 ? c->view_lines - 1 : 1), shift); break;
    case SDLK_PAGEDOWN: uc_vert(c, c->view_lines > 2 ? c->view_lines - 1 : 1, shift); break;
    case SDLK_HOME: {
        if (ctrl) { uc_move(c, 0, shift); break; }
        int l = uc_line(c, c->caret), s = c->ls[l], f = s;
        while (f < c->len && (c->buf[f] == ' ' || c->buf[f] == '\t')) f++;
        uc_move(c, c->caret == f ? s : f, shift);
        break;
    }
    case SDLK_END: uc_move(c, ctrl ? c->len : uc_end(c, uc_line(c, c->caret)), shift); break;
    case SDLK_BACKSPACE: if (!c->ro) { uc_backspace(c, ctrl); if (c->ac_open) { uc_index(c); uc_ac_update(c); } } break;
    case SDLK_DELETE: if (!c->ro) uc_delete(c, ctrl); break;
    case SDLK_RETURN: case SDLK_KP_ENTER: if (!c->ro) uc_enter(c); break;
    case SDLK_TAB:
        if (c->ro) break;
        if (shift || uc_line(c, uc_lo(c)) != uc_line(c, uc_hi(c))) uc_lines_do(c, shift ? uc_outdent_at : uc_indent_at);
        else if (c->tabs) uc_type(c, "\t", 1, 1);   // (a file indented with tabs: a tab)
        else { int col = uc_col(c, c->caret), n = c->tab - col % c->tab; char sp[16]; memset(sp, ' ', (size_t)n); uc_type(c, sp, n, 1); }
        break;
    case SDLK_ESCAPE:
        if (c->find_open || c->goto_open) { c->find_open = c->goto_open = false; break; }
        if (c->caret != c->anchor) c->anchor = c->caret; else took = false;
        break;
    case SDLK_F3: uc_find_next(c, shift); break;
    case SDLK_F9: c->f9 = true; took = false; break;
    case SDLK_F12: c->f12 = true; break;
    default:
        took = false;
        if (!ctrl) break;
        took = true;
        switch (k) {
        case SDLK_A: c->anchor = 0; c->caret = c->len; break;
        case SDLK_C: uc_copy(c, false); break;
        case SDLK_X: uc_copy(c, true); break;
        case SDLK_V: if (!c->ro) uc_paste(c); break;
        case SDLK_Z: if (shift) uc_redo(c); else uc_undo(c); break;
        case SDLK_Y: uc_redo(c); break;
        case SDLK_F: {
            c->find_open = true; c->goto_open = false; c->find_focus = true;
            int a = uc_lo(c), b = uc_hi(c);   // (what's chosen, on one line: what's looked for)
            if (b > a && b - a < (int)sizeof c->find && !memchr(c->buf + a, '\n', (size_t)(b - a))) { memcpy(c->find, c->buf + a, (size_t)(b - a)); c->find[b - a] = 0; }
            break;
        }
        case SDLK_G: c->goto_open = true; c->find_open = false; c->goto_focus = true; c->gotot[0] = 0; break;
        case SDLK_M: {
            int at = c->caret, m2 = uc_match(c, at);
            if (m2 < 0 && at > 0) { at--; m2 = uc_match(c, at); }
            if (m2 >= 0) uc_move(c, m2 > at ? m2 : m2 + 1, shift);
            break;
        }
        case SDLK_SLASH: if (!c->ro && c->clang) uc_toggle_comment(c); break;
        case SDLK_EQUALS: case SDLK_PLUS: case SDLK_KP_PLUS: c->zoom = SDL_min(3.0f, c->zoom * 1.1f); break;   // (its text larger, smaller, as it was)
        case SDLK_MINUS: case SDLK_KP_MINUS: c->zoom = SDL_max(0.5f, c->zoom / 1.1f); break;
        case SDLK_0: case SDLK_KP_0: c->zoom = 1; break;
        case SDLK_SPACE: if (!c->ro && !c->plain) uc_ac_update(c); break;   // (Ctrl+Space: what completes the word here)
        case SDLK_S: case SDLK_N: case SDLK_O: case SDLK_W: case SDLK_Q: took = false; break;   // (the editor's)
        default: took = false; break;
        }
    }
    uc_index(c);
    if (c->caret > c->len) c->caret = c->len;
    if (c->anchor > c->len) c->anchor = c->len;
    c->moved = SDL_GetTicks() / 1000.0;
    return took;
}

// ---- more carets: Ctrl+D (the next of what's chosen), Alt+click; typing, deleting, moving done at each ------------------

static void uc_carets_tidy(ux_code *c) {   // (inside the text; none twice, none on the main one)
    int n = 0;
    for (int i = 0; i < c->nmc; i++) {
        int ca = SDL_clamp(c->mc[i][0], 0, c->len), an = SDL_clamp(c->mc[i][1], 0, c->len);
        bool dup = ca == c->caret;
        for (int k = 0; k < n && !dup; k++) if (c->mc[k][0] == ca) dup = true;
        if (!dup) { c->mc[n][0] = ca; c->mc[n][1] = an; n++; }
    }
    c->nmc = n;
}
static void uc_add_next(ux_code *c) {   // Ctrl+D: nothing chosen, its word; else the next of it (round), a caret more
    if (c->caret == c->anchor) {
        int a = c->caret, b = c->caret;
        while (a > 0 && uc_word(c->buf[a - 1])) a--;
        while (b < c->len && uc_word(c->buf[b])) b++;
        c->anchor = a; c->caret = b;
        return;
    }
    int a = uc_lo(c), n = uc_hi(c) - a;
    char *w = malloc((size_t)n + 1);
    memcpy(w, c->buf + a, (size_t)n); w[n] = 0;
    int from = uc_hi(c);                  // (after the last one chosen)
    for (int i = 0; i < c->nmc; i++) { int h = c->mc[i][0] > c->mc[i][1] ? c->mc[i][0] : c->mc[i][1]; if (h > from) from = h; }
    int found = -1;
    for (int k = 0; k < 2 && found < 0; k++, from = 0)
        for (int i = from; i + n <= c->len; i++) {
            if (memcmp(c->buf + i, w, (size_t)n)) continue;
            bool taken = i == a;
            for (int q = 0; q < c->nmc && !taken; q++) if ((c->mc[q][0] < c->mc[q][1] ? c->mc[q][0] : c->mc[q][1]) == i) taken = true;
            if (!taken) { found = i; break; }
        }
    free(w);
    if (found < 0 || c->nmc >= 64) return;
    c->mc[c->nmc][0] = c->caret; c->mc[c->nmc][1] = c->anchor; c->nmc++;
    c->anchor = found; c->caret = found + n; c->to_caret = true;
}
static bool uc_key2(void *user, const SDL_Event *ev);
static int uc_cmp_lines(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }
// the lines chosen (none: all): 0 sorted, 1 sorted backwards, 2 aligned on their first =, 3 reflowed to the line guide
// (a comment's // kept at each line's start), 4 their ends' spaces trimmed; one step
static void uc_lines_tool(ux_code *c, int how) {
    int la = uc_line(c, uc_lo(c)), lb = uc_line(c, uc_hi(c));
    if (c->caret == c->anchor) { la = 0; lb = c->nls - 1; }
    else if (lb > la && uc_hi(c) == c->ls[lb]) lb--;   // (chosen up to a line's start: not that line)
    int a = c->ls[la], b = uc_end(c, lb), n = lb - la + 1;
    char **lines = malloc(sizeof *lines * (size_t)n);
    for (int l = la; l <= lb; l++) { int s0 = c->ls[l], e0 = uc_end(c, l); lines[l - la] = malloc((size_t)(e0 - s0) + 1); memcpy(lines[l - la], c->buf + s0, (size_t)(e0 - s0)); lines[l - la][e0 - s0] = 0; }
    size_t cap = (size_t)(b - a) * 2 + (size_t)n * 64 + 64, k = 0;
    char *out = malloc(cap);
    if (how == 0 || how == 1) {
        qsort(lines, (size_t)n, sizeof *lines, uc_cmp_lines);
        for (int i = 0; i < n; i++) { const char *t = lines[how ? n - 1 - i : i]; size_t l = strlen(t); memcpy(out + k, t, l); k += l; if (i < n - 1) out[k++] = '\n'; }
    } else if (how == 2) {
        int at = 0;
        for (int i = 0; i < n; i++) { char *q = strchr(lines[i], '='); if (q) { int p = (int)(q - lines[i]); while (p > 0 && lines[i][p - 1] == ' ') p--; if (p > at) at = p; } }
        for (int i = 0; i < n; i++) {
            char *q = strchr(lines[i], '=');
            if (!q) { size_t l = strlen(lines[i]); memcpy(out + k, lines[i], l); k += l; }
            else {
                int p = (int)(q - lines[i]), e0 = p;
                while (e0 > 0 && lines[i][e0 - 1] == ' ') e0--;
                memcpy(out + k, lines[i], (size_t)e0); k += (size_t)e0;
                for (int s0 = e0; s0 < at; s0++) out[k++] = ' ';
                out[k++] = ' ';
                const char *rest = q; size_t l = strlen(rest); memcpy(out + k, rest, l); k += l;
            }
            if (i < n - 1) out[k++] = '\n';
        }
    } else if (how == 3) {
        int lim = c->line_guide > 20 ? c->line_guide : 80, ind = 0;
        while (lines[0][ind] == ' ' || lines[0][ind] == '\t') ind++;
        char lead[64] = { 0 };
        int ll = ind;
        if (!strncmp(lines[0] + ind, "//", 2)) { ll = ind + 2; while (lines[0][ll] == ' ') ll++; }
        if (ll > 60) ll = 60;
        memcpy(lead, lines[0], (size_t)ll); lead[ll] = 0;
        bool comment = ll > ind;
        int col = 0;
        memcpy(out + k, lead, (size_t)ll); k += (size_t)ll; col = ll;
        bool first = true;
        for (int i = 0; i < n; i++) {
            char *p = lines[i];
            while (*p == ' ' || *p == '\t') p++;
            if (comment && !strncmp(p, "//", 2)) { p += 2; while (*p == ' ') p++; }
            while (*p) {
                char *w = p; while (*p && *p != ' ') p++;
                int wl = (int)(p - w);
                while (*p == ' ') p++;
                if (!first && col + 1 + wl > lim) { out[k++] = '\n'; memcpy(out + k, lead, (size_t)ll); k += (size_t)ll; col = ll; first = true; }
                if (!first) { out[k++] = ' '; col++; }
                if (k + (size_t)wl + 80 > cap) { cap *= 2; out = realloc(out, cap); }
                memcpy(out + k, w, (size_t)wl); k += (size_t)wl; col += wl; first = false;
            }
        }
    } else {
        for (int i = 0; i < n; i++) { size_t l = strlen(lines[i]); while (l && (lines[i][l - 1] == ' ' || lines[i][l - 1] == '\t')) l--; memcpy(out + k, lines[i], l); k += l; if (i < n - 1) out[k++] = '\n'; }
    }
    if ((int)k != b - a || memcmp(out, c->buf + a, k)) { c->anchor = a; c->caret = b; uc_type(c, out, (int)k, 0); c->anchor = a; c->caret = a + (int)k; }
    for (int i = 0; i < n; i++) free(lines[i]);
    free(lines); free(out);
}
int ux_code_tidy(ux_code *c, bool final_newline) {   // before a save (Replay's trimwhitespace, eofnewline): its lines' end spaces gone, a last newline; -> changes
    if (!c->buf || c->ro) return 0;
    uc_index(c);
    int ca = c->caret, an = c->anchor, top = c->top, changes = 0;
    for (int l = c->nls - 1; l >= 0; l--) {
        int s0 = c->ls[l], e0 = uc_end(c, l), t = e0;
        while (t > s0 && (c->buf[t - 1] == ' ' || c->buf[t - 1] == '\t')) t--;
        if (t < e0 && !(ca > t && ca <= e0 && uc_line(c, ca) == l)) { c->anchor = t; c->caret = e0; uc_type(c, "", 0, 0); changes++; if (ca > e0) ca -= e0 - t; if (an > e0) an -= e0 - t; }   // (not where the caret is: typing there)
    }
    uc_index(c);
    if (final_newline && c->len && c->buf[c->len - 1] != '\n') { c->anchor = c->caret = c->len; uc_type(c, "\n", 1, 0); changes++; }
    int g = c->group + 1;
    for (int e = top; e < c->top; e++) c->u[e].group = g;
    if (c->top > top) c->group = g;
    c->caret = SDL_min(ca, c->len); c->anchor = SDL_min(an, c->len);
    uc_index(c);
    return changes;
}
void ux_code_status(const ux_code *c, ux_code_status_info *si) {   // for a status bar
    si->zoom = c->zoom; si->tabs = c->tabs; si->tab = c->det_tab ? c->det_tab : c->tab; si->recording = c->recording; si->bookmarks = c->nbm; si->carets = c->nmc + 1;
}
static bool uc_key(void *user, const SDL_Event *ev) {   // a macro (Replay's): Ctrl+Shift+; records the keys typed (again: stops), Ctrl+; plays them
    ux_code *c = user;
    if (!c->buf) return false;
    if (ev->type == SDL_EVENT_KEY_DOWN && (ev->key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) && ev->key.key == SDLK_SEMICOLON) {
        if (ev->key.mod & SDL_KMOD_SHIFT) { c->recording = !c->recording; if (c->recording) c->nrec = 0; }
        else if (!c->recording && c->nrec && !c->playing) {
            c->playing = true;
            int g = c->group + 1, nu0 = c->nu;
            for (int i = 0; i < c->nrec; i++) uc_key2(c, &c->rec[i]);
            for (int e = nu0; e < c->nu; e++) c->u[e].group = g;   // (undone in one go)
            if (c->nu > nu0) c->group = g;
            c->playing = false;
        }
        return true;
    }
    if (c->recording && (ev->type == SDL_EVENT_KEY_DOWN || ev->type == SDL_EVENT_TEXT_INPUT) && c->nrec < 512) {
        c->rec[c->nrec] = *ev;
        if (ev->type == SDL_EVENT_TEXT_INPUT) {   // (its text: kept, the event's pointer won't be)
            static char texts[512][16];
            SDL_strlcpy(texts[c->nrec], ev->text.text, sizeof texts[0]);
            c->rec[c->nrec].text.text = texts[c->nrec];
        }
        c->nrec++;
    }
    return uc_key2(user, ev);
}
static bool uc_key2(void *user, const SDL_Event *ev) {
    ux_code *c = user;
    bool each = false;                    // (done at every caret)
    if (ev->type == SDL_EVENT_KEY_DOWN) {
        SDL_Keycode k = ev->key.key;
        bool ctrl = (ev->key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0, shift = (ev->key.mod & SDL_KMOD_SHIFT) != 0;
        if (ctrl && k == SDLK_D) { uc_add_next(c); c->moved = SDL_GetTicks() / 1000.0; return true; }
        if (!c->nmc) return uc_key1(user, ev);
        if (k == SDLK_ESCAPE && !c->find_open && !c->goto_open) { c->nmc = 0; return true; }
        each = k == SDLK_LEFT || k == SDLK_RIGHT || k == SDLK_UP || k == SDLK_DOWN || k == SDLK_HOME || k == SDLK_END
            || k == SDLK_BACKSPACE || k == SDLK_DELETE || k == SDLK_RETURN || k == SDLK_KP_ENTER || (k == SDLK_TAB && !shift)
            || (ctrl && k == SDLK_V);
        if (ctrl && (k == SDLK_UP || k == SDLK_DOWN || k == SDLK_HOME || k == SDLK_END)) each = false;
        if (k == SDLK_TAB && uc_line(c, uc_lo(c)) != uc_line(c, uc_hi(c))) each = false;
        if (!each && ((ctrl && k != SDLK_C && k != SDLK_LCTRL && k != SDLK_RCTRL) || k == SDLK_PAGEUP || k == SDLK_PAGEDOWN || k == SDLK_TAB)) c->nmc = 0;   // (one caret again; typed keys: their text comes next)
    } else if (ev->type == SDL_EVENT_TEXT_INPUT) each = c->nmc > 0;
    if (!each) return uc_key1(user, ev);
    // each caret, from the last in the text to the first: a change moves only those after it (done already: shifted)
    int n = c->nmc + 1, ord[65], sel[65][2];
    sel[0][0] = c->caret; sel[0][1] = c->anchor;
    for (int i = 0; i < c->nmc; i++) { sel[i + 1][0] = c->mc[i][0]; sel[i + 1][1] = c->mc[i][1]; }
    for (int i = 0; i < n; i++) ord[i] = i;
    for (int i = 1; i < n; i++) for (int j = i; j > 0; j--) {
        int a = sel[ord[j]][0] < sel[ord[j]][1] ? sel[ord[j]][0] : sel[ord[j]][1], b = sel[ord[j - 1]][0] < sel[ord[j - 1]][1] ? sel[ord[j - 1]][0] : sel[ord[j - 1]][1];
        if (a > b) { int t = ord[j]; ord[j] = ord[j - 1]; ord[j - 1] = t; } else break;
    }
    int g = c->group + 1;
    bool took = true;
    for (int q = 0; q < n; q++) {
        int i = ord[q], len0 = c->len, nu0 = c->nu;
        c->caret = sel[i][0]; c->anchor = sel[i][1]; c->want_x = -1; c->last_kind = 0;
        took = uc_key1(user, ev) && took;
        for (int e = nu0; e < c->nu; e++) c->u[e].group = g;
        sel[i][0] = c->caret; sel[i][1] = c->anchor;
        int d = c->len - len0;
        if (d) for (int p = 0; p < q; p++) { sel[ord[p]][0] += d; sel[ord[p]][1] += d; }
    }
    if (c->nu && c->u[c->nu - 1].group == g) c->group = g;
    c->caret = sel[0][0]; c->anchor = sel[0][1];
    for (int i = 0; i < c->nmc; i++) { c->mc[i][0] = sel[i + 1][0]; c->mc[i][1] = sel[i + 1][1]; }
    uc_carets_tidy(c);
    c->to_caret = true;
    return took;
}

// ---- colours --------------------------------------------------------------------------------------------------------

enum { UCT_TEXT, UCT_KEY, UCT_TYPE, UCT_FUNC, UCT_STR, UCT_NUM, UCT_COMMENT, UCT_PRE, UCT_PUNCT, UCT_COUNT };
static const char *const uc_keys[] = { "if", "else", "for", "while", "do", "switch", "case", "default", "break", "continue", "return", "goto",
    "sizeof", "typedef", "struct", "union", "enum", "static", "const", "extern", "inline", "volatile", "register", "auto", "restrict",
    "true", "false", "NULL", "nullptr", "defer", "countof", "alignof", "_Alignof", "_Static_assert", "static_assert", "typeof", NULL };
static const char *const uc_types[] = { "void", "char", "short", "int", "long", "float", "double", "signed", "unsigned", "bool", "_Bool",
    "size_t", "int8_t", "int16_t", "int32_t", "int64_t", "uint8_t", "uint16_t", "uint32_t", "uint64_t", "intptr_t", "uintptr_t", NULL };
static bool uc_in(const char *const *list, const char *s, int n) {
    for (int i = 0; list[i]; i++) if ((int)strlen(list[i]) == n && !memcmp(list[i], s, (size_t)n)) return true;
    return false;
}
static void uc_palette(const ux_theme *th, ui2d_color *p) {
    ui2d_color bg = th->c[UX_BG];
    bool dark = bg.r * 0.3f + bg.g * 0.59f + bg.b * 0.11f < 128;
    if (dark) {
        p[UCT_TEXT] = th->c[UX_TEXT]; p[UCT_KEY] = (ui2d_color){ 198, 146, 233, 255 }; p[UCT_TYPE] = (ui2d_color){ 86, 182, 194, 255 };
        p[UCT_FUNC] = (ui2d_color){ 120, 170, 240, 255 }; p[UCT_STR] = (ui2d_color){ 152, 195, 121, 255 }; p[UCT_NUM] = (ui2d_color){ 222, 160, 100, 255 };
        p[UCT_COMMENT] = (ui2d_color){ 120, 128, 140, 255 }; p[UCT_PRE] = (ui2d_color){ 224, 108, 117, 255 }; p[UCT_PUNCT] = th->c[UX_TEXT2];
    } else {
        p[UCT_TEXT] = th->c[UX_TEXT]; p[UCT_KEY] = (ui2d_color){ 150, 40, 170, 255 }; p[UCT_TYPE] = (ui2d_color){ 0, 120, 140, 255 };
        p[UCT_FUNC] = (ui2d_color){ 30, 90, 190, 255 }; p[UCT_STR] = (ui2d_color){ 60, 130, 40, 255 }; p[UCT_NUM] = (ui2d_color){ 180, 90, 20, 255 };
        p[UCT_COMMENT] = (ui2d_color){ 120, 125, 130, 255 }; p[UCT_PRE] = (ui2d_color){ 190, 40, 60, 255 }; p[UCT_PUNCT] = th->c[UX_TEXT2];
    }
}
// the next token of a line from i (e: its end): its kind, its end; *block: inside /* */ (carried line to line)
static int uc_token(const char *s, int i, int e, bool clang, bool json, bool *block, int *kind) {
    if (*block) {
        int j = i;
        while (j < e && !(s[j] == '*' && j + 1 < e && s[j + 1] == '/')) j++;
        if (j < e) { j += 2; *block = false; }
        *kind = UCT_COMMENT; return j;
    }
    char ch = s[i];
    if (ch == ' ' || ch == '\t') { int j = i; while (j < e && (s[j] == ' ' || s[j] == '\t')) j++; *kind = UCT_TEXT; return j; }
    if (!clang && !json) { *kind = UCT_TEXT; return e; }   // (plain text: the rest as it is)
    if ((clang || json) && ch == '/' && i + 1 < e && s[i + 1] == '/') { *kind = UCT_COMMENT; return e; }
    if ((clang || json) && ch == '/' && i + 1 < e && s[i + 1] == '*') { *block = true; return uc_token(s, i + 2, e, clang, json, block, kind) ; }
    if (ch == '"' || ch == '\'' || (ch == 'f' && i + 1 < e && s[i + 1] == '"')) {
        int j = i + (ch == 'f' ? 2 : 1);
        char q = ch == 'f' ? '"' : ch;
        while (j < e && s[j] != q) { if (s[j] == '\\') j++; j++; }
        *kind = UCT_STR; return j < e ? j + 1 : e;
    }
    if (clang && ch == '#') {             // (#include, #import, #define: its word)
        int j = i + 1;
        while (j < e && (s[j] == ' ')) j++;
        while (j < e && uc_word(s[j])) j++;
        *kind = UCT_PRE; return j;
    }
    if (SDL_isdigit((unsigned char)ch) || (ch == '.' && i + 1 < e && SDL_isdigit((unsigned char)s[i + 1]))) {
        int j = i + 1;
        while (j < e && (SDL_isalnum((unsigned char)s[j]) || s[j] == '.' || s[j] == '_')) j++;
        *kind = UCT_NUM; return j;
    }
    if (uc_word(ch)) {
        int j = i;
        while (j < e && uc_word(s[j])) j++;
        int n = j - i;
        if (json) *kind = (n == 4 && (!memcmp(s + i, "true", 4) || !memcmp(s + i, "null", 4))) || (n == 5 && !memcmp(s + i, "false", 5)) ? UCT_KEY : UCT_TEXT;
        else if (!clang) *kind = UCT_TEXT;
        else if (uc_in(uc_keys, s + i, n)) *kind = UCT_KEY;
        else if (uc_in(uc_types, s + i, n) || (n > 2 && s[j - 2] == '_' && s[j - 1] == 't')) *kind = UCT_TYPE;
        else {
            int k = j;
            while (k < e && s[k] == ' ') k++;
            *kind = k < e && s[k] == '(' ? UCT_FUNC : UCT_TEXT;
        }
        return j;
    }
    *kind = clang || json ? UCT_PUNCT : UCT_TEXT;
    return uc_next(s, i, e);
}

// a tip of C (a declaration, its comments), coloured as the code is, on top, opaque: shown after the mouse rests on r
void ux_code_tip(ux *x, ui2d_rect r, const char *id, const char *text) {
    static uint64_t tid; static double since;
    const ui2d_input *in = ui2d_get_input(ux_ui2d(x));
    uint64_t h = ux_id(x, id);
    if (!ux_mouse_over(x, r) || in->down[0] || !text || !*text) { if (tid == h) tid = 0; return; }
    if (tid != h) { tid = h; since = in->time; }
    if (in->time - since < 0.45) return;
    const ux_theme *th = ux_get_theme(x);
    ui2d_ctx *u = ux_ui2d(x);
    ui2d_color pal[UCT_COUNT];
    uc_palette(th, pal);
    float fs = th->text_sm, lh = fs * 1.45f, w = 0;
    int nl = 0;
    for (const char *p = text; p && *p; nl++) {
        const char *e = strchr(p, '\n');
        int n = e ? (int)(e - p) : (int)strlen(p);
        char line[512];
        snprintf(line, sizeof line, "%.*s", n, p);
        w = fmaxf(w, ux_text_w(x, UX_MONO, fs, line));
        p = e ? e + 1 : NULL;
    }
    ui2d_vec2 m = ui2d_mouse(u);
    ui2d_rect a = ux_area(x), tr = { m.x + 12, m.y + 18, fminf(w + 20, 640), nl * lh + 10 };
    if (tr.x + tr.w > a.x + a.w) tr.x = a.x + a.w - tr.w;
    if (tr.y + tr.h > a.y + a.h) tr.y = m.y - tr.h - 6;
    ui2d_layer(u, 7);
    ui2d_push_clip(u, a);
    ui2d_color bg = th->c[UX_RAISED];
    bg.a = 255;
    ui2d_rect_fill(u, tr, th->radius, bg);
    ui2d_rect_stroke(u, tr, th->radius, 1, th->c[UX_BORDER]);
    float y = tr.y + 5;
    bool block = false;
    for (const char *p = text; p && *p; y += lh) {
        const char *e = strchr(p, '\n');
        int n = e ? (int)(e - p) : (int)strlen(p), at = 0;
        float xx = tr.x + 10;
        while (at < n) {
            int kind = UCT_TEXT, end = uc_token(p, at, n, true, false, &block, &kind);
            if (end <= at) end = at + 1;
            if (kind == UCT_TEXT) {       // (a word before '(': a function)
                int q = end;
                while (q < n && p[q] == ' ') q++;
                if (q < n && p[q] == '(' && (isalpha((unsigned char)p[at]) || p[at] == '_')) kind = UCT_FUNC;
            }
            char tok[512];
            snprintf(tok, sizeof tok, "%.*s", end - at, p + at);
            ux_text_in(x, (ui2d_rect){ xx, y, tr.x + tr.w - xx, lh }, tok, UX_MONO, fs, pal[kind], -1);
            xx += ux_text_w(x, UX_MONO, fs, tok);
            at = end;
        }
        p = e ? e + 1 : NULL;
    }
    ui2d_pop_clip(u);
    ui2d_layer(u, 0);
}

// ---- drawn ----------------------------------------------------------------------------------------------------------

static ui2d_color uc_alpha(ui2d_color c, float a) { c.a = (uint8_t)(c.a * a); return c; }
static ui2d_color uc_mix(ui2d_color a, ui2d_color b, float k) {
    return (ui2d_color){ (uint8_t)(a.r + (b.r - a.r) * k), (uint8_t)(a.g + (b.g - a.g) * k), (uint8_t)(a.b + (b.b - a.b) * k), (uint8_t)(a.a + (b.a - a.a) * k) };
}
#define UC_I_ARROW "\xee\x81\x89"         /* arrow-right */
#define UC_I_UP    "\xee\x81\x8a"
#define UC_I_DOWN  "\xee\x81\x82"
#define UC_I_X     "\xee\x86\xb2"
#define UC_I_SEARCH "\xee\x85\x91"
#define UC_I_HASH  "\xee\x83\xaf"

ux_code_result ux_code_show(ux *x, ux_code *c, ui2d_rect r, char *buf, int cap, const ux_code_opts *o) {
    ux_code_result res;
    memset(&res, 0, sizeof res);
    res.definition = -1;
    res.hover = res.hover_end = -1;
    const ux_theme *th = ux_get_theme(x);
    ui2d_ctx *u = ux_ui2d(x);
    double now = SDL_GetTicks() / 1000.0;
    float dt = ux_dt(x);
    c->buf = buf; c->cap = cap;
    c->ro = o && o->read_only;
    c->tab = o && o->tab > 0 ? o->tab : 4;
    const char *lang = o && o->lang ? o->lang : "c";
    c->clang = !strcmp(lang, "c");
    c->plain = !strcmp(lang, "plain");
    bool json = !strcmp(lang, "json");
    if (c->detect) {                      // its indentation, read from it (Replay's detectindent): tabs, or the spaces a level is
        c->detect = false; c->tabs = false; c->det_tab = 0;
        int ntab = 0, nsp = 0, hist[9] = { 0 }, prev = 0;
        for (int i = 0, ln = 0; i < (int)strlen(buf) && ln < 2000; ln++) {
            int sp = 0; bool t = false;
            while (buf[i] == ' ' || buf[i] == '\t') { if (buf[i] == '\t') t = true; else sp++; i++; }
            if (buf[i] && buf[i] != '\n' && buf[i] != '\r') {
                if (t) ntab++; else if (sp) nsp++;
                int dlt = sp - prev; if (dlt > 0 && dlt <= 8 && !t) hist[dlt]++;
                prev = sp;
            }
            while (buf[i] && buf[i] != '\n') i++;
            if (buf[i]) i++;
        }
        if (ntab > nsp) c->tabs = true;
        else { int best = 0; for (int w = 2; w <= 8; w++) if (hist[w] > hist[best]) best = w; if (best && hist[best] >= 3) c->det_tab = best; }
    }
    if (c->det_tab) c->tab = c->det_tab;
    uc_index(c);
    if (c->caret > c->len) c->caret = c->len;
    if (c->anchor > c->len) c->anchor = c->len;
    if (c->nmc) uc_carets_tidy(c);
    ux_push_id(x, "code");
    uint64_t tid = ux_id(x, "text"), gid = ux_id(x, "gutter");
    float size = (o && o->size > 0 ? o->size : th->text) * (c->zoom > 0 ? c->zoom : 1);
    const ui2d_font *f = ux_face_font(x, UX_MONO, size);
    float cw = f ? ui2d_text_size(f, size, "M", 1).x : size * 0.6f;
    float lh = roundf(size * 1.6f);
    // pending: a line, a selection (from the editor: go to, a definition found)
    if (c->pend_goto) {
        int l = c->pend_line - 1;
        l = l < 0 ? 0 : l >= c->nls ? c->nls - 1 : l;
        int p = c->ls[l], e = uc_end(c, l);
        for (int k = 1; k < c->pend_col && p < e; k++) p = uc_next(c->buf, p, c->len);
        c->caret = c->anchor = p; c->to_caret = true; c->pend_goto = false; c->want_x = -1;
        ux_keys_take(x, uc_key, c);
        c->sy_to = fmaxf(0, l * lh - r.h * 0.35f);   // (the line a third down, not at the edge)
    }
    if (c->pend_sel) {
        c->anchor = c->pend_a < 0 ? 0 : c->pend_a > c->len ? c->len : c->pend_a;
        c->caret = c->pend_c < 0 ? 0 : c->pend_c > c->len ? c->len : c->pend_c;
        c->pend_sel = false; c->to_caret = true;
        ux_keys_take(x, uc_key, c);
        c->sy_to = fmaxf(0, uc_line(c, c->caret) * lh - r.h * 0.35f);
    }
    // the bars on top: find, go to line
    ui2d_rect area = r;
    if (c->find_open || c->goto_open) {
        float bh = th->row + 8;
        ui2d_rect bar = { r.x, r.y, r.w, bh };
        ui2d_rect_fill(u, bar, 0, th->c[UX_SURFACE]);
        ui2d_rect_fill(u, (ui2d_rect){ r.x, r.y + bh - 1, r.w, 1 }, 0, th->c[UX_BORDER_SUBTLE]);
        ui2d_rect lr = { r.x + 6, r.y + 4, fmaxf(80, fminf(320, r.w - 12 - 82 - th->row * 3 - 16)), th->row };
        if (c->find_open) {
            if (c->find_focus) { ux_focus(x, "find", c->find); c->find_focus = false; }
            int got = ux_line(x, "find", lr, c->find, sizeof c->find, "Find (Enter: the next)", UC_I_SEARCH);
            if (got == UX_LINE_ENTER) { uc_find_next(c, false); ux_focus(x, "find", c->find); }
            if (got == UX_LINE_ESCAPE) { c->find_open = false; ux_keys_take(x, uc_key, c); }
            int n = (int)strlen(c->find), total = 0, at = 0;
            for (int i = 0; n && i + n <= c->len; i++) if (!SDL_strncasecmp(c->buf + i, c->find, (size_t)n)) { total++; if (i == uc_lo(c) && uc_hi(c) - uc_lo(c) == n) at = total; i += n - 1; }
            char cnt[32];
            if (n) snprintf(cnt, sizeof cnt, total ? "%d of %d" : "none", at, total); else cnt[0] = 0;
            float bx = lr.x + lr.w + 8;
            ux_text_in(x, (ui2d_rect){ bx, lr.y, 70, lr.h }, cnt, UX_REGULAR, th->text_sm, th->c[UX_TEXT3], -1);
            bx += 74;
            if (ux_icon_button(x, (ui2d_rect){ bx, lr.y, lr.h, lr.h }, "prev", UC_I_UP, UX_TEXT2)) uc_find_next(c, true);
            if (ux_icon_button(x, (ui2d_rect){ bx + lr.h + 2, lr.y, lr.h, lr.h }, "next", UC_I_DOWN, UX_TEXT2)) uc_find_next(c, false);
        } else {
            if (c->goto_focus) { ux_focus(x, "goto", c->gotot); c->goto_focus = false; }
            int got = ux_line(x, "goto", (ui2d_rect){ lr.x, lr.y, 180, lr.h }, c->gotot, sizeof c->gotot, "Go to line", UC_I_HASH);
            if (got == UX_LINE_ENTER) { int l = SDL_atoi(c->gotot); c->goto_open = false; if (l > 0) ux_code_goto(c, l, 1); else ux_keys_take(x, uc_key, c); }
            if (got == UX_LINE_ESCAPE) { c->goto_open = false; ux_keys_take(x, uc_key, c); }
        }
        if (ux_icon_button(x, (ui2d_rect){ r.x + r.w - lr.h - 6, lr.y, lr.h, lr.h }, "closebar", UC_I_X, UX_TEXT3)) { c->find_open = c->goto_open = false; ux_keys_take(x, uc_key, c); }
        area.y += bh; area.h -= bh;
    }
    // the gutter: its numbers' width, a breakpoint's edge
    char nb[16];
    snprintf(nb, sizeof nb, "%d", c->nls);
    float bpw = 18, gw = c->plain ? 0 : bpw + cw * (float)(strlen(nb) > 2 ? strlen(nb) : 2) + 14;
    ui2d_rect gut = { area.x, area.y, gw, area.h }, text = { area.x + gw, area.y, area.w - gw, area.h };
    float mmw = text.w > 320 && !c->plain ? 64 : 0;    // the minimap: the whole file, small, over the text's right edge (see-through)
    ui2d_rect mm = { text.x + text.w - mmw - 10, text.y, mmw, text.h };   // (its right: the scroll bar's)
    float pad = 6;
    c->view_lines = (int)(text.h / lh);
    const ui2d_input *in = ui2d_get_input(u);
    ui2d_vec2 mouse = ui2d_mouse(u);
    bool over = ux_mouse_over(x, area);
    // the keyboard: taken by a click in it, given back by a click anywhere else (any panel's)
    Uint32 b = SDL_GetGlobalMouseState(NULL, NULL);
    bool pressed_any = (b & ~c->buttons) != 0;
    c->buttons = b;
    if (pressed_any && !ux_mouse_over(x, r) && (ux_keys_have(x, c) || c->had)) { ux_keys_drop(x, c); c->had = false; }
    bool focused = ux_keys_have(x, c) || ((c->find_open || c->goto_open) && ux_wants_keyboard(x) && c->had);
    if (ux_keys_have(x, c)) { ux_keys_keep(x, c); c->had = true; }
    else if (c->had && (c->find_open || c->goto_open) && ux_wants_keyboard(x)) ux_keys_keep(x, c);
    // scrolling: the wheel, the caret kept in view
    if (over && in->wheel_y != 0 && (SDL_GetModState() & (SDL_KMOD_CTRL | SDL_KMOD_GUI))) c->zoom = SDL_clamp(c->zoom * SDL_powf(1.1f, in->wheel_y), 0.5f, 3.0f);   // (Ctrl+wheel: its text larger, smaller)
    else if (over && in->wheel_y != 0 && !(SDL_GetModState() & SDL_KMOD_SHIFT)) c->sy_to -= in->wheel_y * lh * 3;
    if (over && (in->wheel_x != 0 || (in->wheel_y != 0 && (SDL_GetModState() & SDL_KMOD_SHIFT)))) c->sx_to -= (in->wheel_x ? -in->wheel_x : in->wheel_y) * cw * 6;
    int cl = uc_line(c, c->caret);
    float caret_x = uc_col(c, c->caret) * cw;
    if (c->to_caret) {
        float cy = cl * lh;
        if (cy < c->sy_to) c->sy_to = cy;
        if (cy + lh > c->sy_to + text.h) c->sy_to = cy + lh - text.h;
        float vw = text.w - pad * 2 - cw * 2;
        if (caret_x < c->sx_to) c->sx_to = fmaxf(0, caret_x - cw * 4);
        if (caret_x > c->sx_to + vw) c->sx_to = caret_x - vw + cw * 4;
        c->to_caret = false;
    }
    float max_y = fmaxf(0, c->nls * lh - text.h * 0.5f), max_x = fmaxf(0, (c->widest + 4) * cw - (text.w - pad * 2));
    c->sy_to = fminf(fmaxf(c->sy_to, 0), max_y);
    c->sx_to = fminf(fmaxf(c->sx_to, 0), max_x);
    float k = fminf(1, dt * 18);
    c->sy += (c->sy_to - c->sy) * k; if (fabsf(c->sy - c->sy_to) < 0.5f) c->sy = c->sy_to;
    c->sx += (c->sx_to - c->sx) * k; if (fabsf(c->sx - c->sx_to) < 0.5f) c->sx = c->sx_to;
    float sy = roundf(c->sy), sx = roundf(c->sx);
    // the mouse: in the text (a place, a word, a line; dragged: a selection), in the gutter (a line; its edge: a breakpoint)
    float tx0 = text.x + pad - sx;
    #define UC_AT(mx, my) uc_at_col(c, SDL_clamp((int)floorf(((my) - text.y + sy) / lh), 0, c->nls - 1), ((mx) - tx0) / cw)
    ui2d_item it = ui2d_interact(u, tid, text);
    if (it.pressed && it.button == 0) {
        int p = UC_AT(mouse.x, mouse.y);
        bool shift = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0, ctrl = (SDL_GetModState() & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
        c->clicks = now - c->click_t < 0.4 && abs(p - c->click_at) < 3 ? c->clicks % 3 + 1 : 1;
        c->click_t = now; c->click_at = p;
        ux_keys_take(x, uc_key, c); c->had = true; focused = true;
        c->drag_mode = c->clicks;
        bool alt = (SDL_GetModState() & SDL_KMOD_ALT) != 0;
        if (alt && c->clicks == 1 && c->nmc < 64) { c->mc[c->nmc][0] = c->caret; c->mc[c->nmc][1] = c->anchor; c->nmc++; shift = false; }   // (Alt: a caret more)
        else c->nmc = 0;
        if (c->clicks == 1) { c->caret = p; if (!shift) c->anchor = p; c->drag_a = c->drag_b = c->anchor; }
        else if (c->clicks == 2) { int a = p, e = p; while (a > 0 && uc_word(c->buf[a - 1])) a--; while (e < c->len && uc_word(c->buf[e])) e++; c->anchor = a; c->caret = e; c->drag_a = a; c->drag_b = e; }
        else { int l = uc_line(c, p); c->anchor = c->ls[l]; c->caret = l + 1 < c->nls ? c->ls[l + 1] : c->len; c->drag_a = c->anchor; c->drag_b = c->caret; }
        if (ctrl && c->clicks == 1) { res.definition = p; c->anchor = c->caret = p; }
        c->moved = now; c->want_x = -1; c->dragging = true;
    }
    if (it.hovered && !c->dragging) {   // the word under the mouse (a debugger shows its value)
        int p = UC_AT(mouse.x - cw * 0.5f, mouse.y);   // (the character under it: UC_AT rounds to the nearest caret place)
        if (p < c->len && uc_word(c->buf[p]) && !(c->buf[p] >= '0' && c->buf[p] <= '9')) {
            int a = p, b = p;
            while (a > 0 && uc_word(c->buf[a - 1])) a--;
            while (b < c->len && uc_word(c->buf[b])) b++;
            int l = uc_line(c, a);
            res.hover = a; res.hover_end = b;
            res.hover_rect = (ui2d_rect){ tx0 + (float)(a - c->ls[l]) * cw, text.y + l * lh - sy, (float)(b - a) * cw, lh };
        }
    }
    if (c->dragging && it.dragging) {
        float my = mouse.y;
        if (my < text.y) c->sy_to -= (text.y - my) * dt * 12;   // (past the edge: it scrolls)
        if (my > text.y + text.h) c->sy_to += (my - text.y - text.h) * dt * 12;
        int p = UC_AT(mouse.x, fminf(fmaxf(my, text.y), text.y + text.h - 1));
        if (c->drag_mode == 1) c->caret = p;
        else if (c->drag_mode == 2) {
            int a = p, e = p;
            while (a > 0 && uc_word(c->buf[a - 1])) a--;
            while (e < c->len && uc_word(c->buf[e])) e++;
            if (p < c->drag_a) { c->anchor = c->drag_b; c->caret = a; } else { c->anchor = c->drag_a; c->caret = e > c->drag_b ? e : c->drag_b; }
        } else {
            int l = uc_line(c, p), a = c->ls[l], e = l + 1 < c->nls ? c->ls[l + 1] : c->len;
            if (a < c->drag_a) { c->anchor = c->drag_b; c->caret = a; } else { c->anchor = c->drag_a; c->caret = e; }
        }
        c->moved = now;
    }
    if (!it.dragging && !it.pressed) c->dragging = false;
    if (it.hovered || it.dragging) ux_set_mouse_look(x, UX_CURSOR_TEXT);   // (the caret over the text; the gutter: the arrow)
    if (it.released && it.button == 1 && it.hovered) {   // a right click: its menu (the caret there, if not in what's chosen)
        int p = UC_AT(mouse.x, mouse.y);
        if (p < uc_lo(c) || p > uc_hi(c) || c->caret == c->anchor) c->caret = c->anchor = p;
        ux_keys_take(x, uc_key, c); c->had = true;
        ux_menu_open(x, "menu");
    }
    ui2d_item gi = ui2d_interact(u, gid, gut);
    if (gi.clicked && gi.button == 0) {
        int l = SDL_clamp((int)floorf((mouse.y - gut.y + sy) / lh), 0, c->nls - 1);
        if (mouse.x < gut.x + bpw + 2) res.toggle_line = l + 1;
        else if (mouse.x >= gut.x + gw - 11) uc_bookmark_at(c, l);   // (its right edge, the ribbon's place: a bookmark on or off)
        else { c->anchor = c->ls[l]; c->caret = l + 1 < c->nls ? c->ls[l + 1] : c->len; ux_keys_take(x, uc_key, c); c->had = true; }
    }
    #undef UC_AT
    // painted: the background, the gutter, the lines in view
    ui2d_color pal[UCT_COUNT];
    uc_palette(th, pal);
    ui2d_rect_fill(u, area, 0, th->c[UX_BG]);
    ui2d_rect_fill(u, gut, 0, uc_mix(th->c[UX_BG], th->c[UX_SURFACE], 0.6f));
    int first = (int)floorf(sy / lh), last = (int)ceilf((sy + text.h) / lh);
    if (first < 0) first = 0;
    if (last > c->nls - 1) last = c->nls - 1;
    bool block = false;                   // (/* from above: still open at the first line shown)
    int depth = 0;                        // (brackets open above it: their colours, Replay's rainbowparen)
    if (c->clang || json) {
        int stop = c->ls[first];
        for (int i = 0; i < stop; i++) {
            char ch = c->buf[i];
            if (block) { if (ch == '*' && c->buf[i + 1] == '/') { block = false; i++; } continue; }
            if (ch == '/' && c->buf[i + 1] == '/') { while (i < stop && c->buf[i] != '\n') i++; continue; }
            if (ch == '/' && c->buf[i + 1] == '*') { block = true; i++; continue; }
            if (ch == '"' || ch == '\'') { char q = ch; i++; while (i < stop && c->buf[i] != q && c->buf[i] != '\n') { if (c->buf[i] == '\\') i++; i++; } continue; }
            if (ch == '(' || ch == '[' || ch == '{') depth++;
            else if ((ch == ')' || ch == ']' || ch == '}') && depth > 0) depth--;
        }
    }
    int sa = uc_lo(c), sb = uc_hi(c), fl = (int)strlen(c->find);
    int br = -1, bm = -1;                 // (the caret's bracket and its partner)
    if (focused && c->caret == c->anchor) {
        br = c->caret; bm = uc_match(c, br);
        if (bm < 0 && br > 0) { br = br - 1; bm = uc_match(c, br); }
        if (bm < 0) br = -1;
    }
    int oa = -1, on = 0;                  // the word at the caret, or what's chosen (a word): its others lit (Replay's selectionhighlight)
    if (focused && !c->no_occur) {
        if (sb > sa && sb - sa < 64) { bool w = true; for (int i = sa; i < sb && w; i++) w = uc_word(c->buf[i]); if (w) { oa = sa; on = sb - sa; } }
        else if (sa == sb) { int a = sa, b = sa; while (a > 0 && uc_word(c->buf[a - 1])) a--; while (b < c->len && uc_word(c->buf[b])) b++; if (b - a >= 2 && b - a < 64) { oa = a; on = b - a; } }
    }
    static const ui2d_color rainbow[6] = { { 255, 215, 0, 255 }, { 218, 112, 214, 255 }, { 23, 159, 255, 255 }, { 120, 200, 120, 255 }, { 255, 140, 90, 255 }, { 100, 220, 220, 255 } };
    int guide = 0;                        // (the indentation carried over blank lines: the guides go on through them)
    ui2d_push_clip(u, area);
    for (int l = first; l <= last; l++) {
        float y = text.y + l * lh - sy;
        int s = c->ls[l], e = uc_end(c, l);
        int mark = 0;
        for (int i = 0; o && i < o->nmarks; i++) if (o->marks[i].line == l + 1 && (o->marks[i].kind != UX_CODE_BREAK || !mark)) mark = o->marks[i].kind == UX_CODE_BREAK ? (mark ? mark : UX_CODE_BREAK) : o->marks[i].kind;
        bool bp = false;
        for (int i = 0; o && i < o->nmarks; i++) if (o->marks[i].line == l + 1 && o->marks[i].kind == UX_CODE_BREAK) bp = true;
        if (mark == UX_CODE_ERROR) ui2d_rect_fill(u, (ui2d_rect){ text.x, y, text.w, lh }, 0, uc_alpha(th->c[UX_DANGER], 0.16f));
        else if (mark == UX_CODE_STOP) ui2d_rect_fill(u, (ui2d_rect){ text.x, y, text.w, lh }, 0, uc_alpha(th->c[UX_WARNING], 0.2f));
        else if (focused && l == cl && sa == sb) ui2d_rect_fill(u, (ui2d_rect){ text.x, y, text.w, lh }, 0, uc_alpha(th->c[UX_TEXT], 0.04f));
        // the gutter: its number, a breakpoint's dot, where it stopped
        if (gw > 0) {
        char num[16];
        snprintf(num, sizeof num, "%d", l + 1);
        ux_text_in(x, (ui2d_rect){ gut.x + bpw, y, gw - bpw - 8, lh }, num, UX_MONO, size * 0.92f, l == cl ? th->c[UX_TEXT2] : uc_alpha(th->c[UX_TEXT3], 0.8f), 1);
        if (bp) ui2d_circle_fill(u, (ui2d_vec2){ gut.x + bpw * 0.5f + 2, y + lh * 0.5f }, 4.5f, th->c[UX_DANGER]);
        else if (gi.hovered && mouse.x < gut.x + bpw + 2 && (int)floorf((mouse.y - gut.y + sy) / lh) == l)
            ui2d_circle_fill(u, (ui2d_vec2){ gut.x + bpw * 0.5f + 2, y + lh * 0.5f }, 4.5f, uc_alpha(th->c[UX_DANGER], 0.35f));
        if (mark == UX_CODE_STOP) {           // (where it stopped: a bright arrow, ringed dark, standing out over a breakpoint's dot)
            float cx = gut.x + bpw * 0.5f + 2, cy = y + lh * 0.5f, r = SDL_min(6.5f, lh * 0.42f);
            ui2d_vec2 a = { cx - r * 0.75f, cy - r }, b = { cx + r, cy }, c2 = { cx - r * 0.75f, cy + r };
            ui2d_vec2 a1 = { a.x - 1.6f, a.y - 2.0f }, b1 = { b.x + 2.2f, b.y }, c1 = { c2.x - 1.6f, c2.y + 2.0f };
            ui2d_triangle_fill(u, a1, b1, c1, (ui2d_color){ 20, 20, 24, 255 });
            ui2d_triangle_fill(u, a, b, c2, (ui2d_color){ 255, 214, 64, 255 });
        }
        for (int i = 0; i < c->nbm; i++) if (c->bm[i] == l) {   // (a bookmark, Ctrl+F2: a ribbon hanging by its number, as the node graph's; its line tinted)
            ui2d_color bc = { 205, 130, 255, 255 };
            float w = SDL_min(7.0f, lh * 0.45f), x0 = gut.x + gw - w - 0.5f, y0 = y, h = lh - 1;
            uc_ribbon(u, x0, y0, w, h, bc);
            ui2d_rect_fill(u, (ui2d_rect){ text.x, y, text.w, lh }, 0, uc_alpha(bc, 0.07f));
        }
        if (gi.hovered && mouse.x >= gut.x + gw - 11 && (int)floorf((mouse.y - gut.y + sy) / lh) == l) {   // (hovered there: a faint one, where a click puts it)
            bool on = false;
            for (int i = 0; i < c->nbm; i++) on = on || c->bm[i] == l;
            if (!on) {
                ui2d_color bc = { 205, 130, 255, 110 };
                float w = SDL_min(7.0f, lh * 0.45f), x0 = gut.x + gw - w - 0.5f, y0 = y, h = lh - 1;
                uc_ribbon(u, x0, y0, w, h, bc);
            }
            ux_set_mouse_look(x, UX_CURSOR_HAND);
        }
        if (mark == UX_CODE_ERROR) ui2d_rect_fill(u, (ui2d_rect){ gut.x + gw - 3, y + 1, 2, lh - 2 }, 1, th->c[UX_DANGER]);
        }
        ui2d_push_clip(u, text);
        // what's chosen, what's found, the brackets
        for (int k = -1; k < c->nmc; k++) {   // (the main one, then the others)
            int ka = k < 0 ? sa : SDL_min(c->mc[k][0], c->mc[k][1]), kb = k < 0 ? sb : SDL_max(c->mc[k][0], c->mc[k][1]);
            if (!(kb > ka && ka <= e && kb >= s)) continue;
            int a = ka > s ? ka : s, bb = kb < e ? kb : e;
            float x0 = tx0 + uc_col(c, a) * cw, x1 = tx0 + uc_col(c, bb) * cw + (kb > e ? cw * 0.6f : 0);
            ui2d_rect_fill(u, (ui2d_rect){ x0, y, x1 - x0, lh }, 2, uc_alpha(th->c[UX_ACCENT], focused ? 0.32f : 0.18f));
        }
        if (fl && (c->find_open || sb > sa))
            for (int i = s; i + fl <= e; i++)
                if (!SDL_strncasecmp(c->buf + i, c->find, (size_t)fl)) {
                    float x0 = tx0 + uc_col(c, i) * cw;
                    ui2d_rect_stroke(u, (ui2d_rect){ x0, y + 1, fl * cw, lh - 2 }, 2, 1, uc_alpha(th->c[UX_WARNING], 0.8f));
                    i += fl - 1;
                }
        {                                 // indent guides: a faint line at each level of its indentation (blank lines: the one above's)
            int ind = 0, i = s;
            while (i < e && (c->buf[i] == ' ' || c->buf[i] == '\t')) { ind = c->buf[i] == '\t' ? (ind / c->tab + 1) * c->tab : ind + 1; i++; }
            if (i >= e) ind = guide; else guide = ind;
            for (int g = c->tab; !c->no_guides && g < ind; g += c->tab) ui2d_rect_fill(u, (ui2d_rect){ tx0 + g * cw, y, 1, lh }, 0, uc_alpha(th->c[UX_TEXT], 0.07f));
        }
        if (c->line_guide > 0 && !c->no_guides) ui2d_rect_fill(u, (ui2d_rect){ tx0 + c->line_guide * cw, y, 1, lh }, 0, uc_alpha(th->c[UX_TEXT], 0.05f));   // (Replay's lineguide)
        if (on > 0)
            for (int i = s; i + on <= e; i++) {
                if (memcmp(c->buf + i, c->buf + oa, (size_t)on) || (i > 0 && uc_word(c->buf[i - 1])) || (i + on < c->len && uc_word(c->buf[i + on]))) continue;
                if (i != oa) ui2d_rect_fill(u, (ui2d_rect){ tx0 + uc_col(c, i) * cw, y + 1, on * cw, lh - 2 }, 2, uc_alpha(th->c[UX_TEXT], 0.09f));
                i += on - 1;
            }
        for (int i = s; i + 7 <= e; i++)   // #rrggbb (or #rrggbbaa): its colour under it (Replay's colorpreview)
            if (c->buf[i] == '#' && (i == s || !uc_word(c->buf[i - 1]))) {
                int h = 0;
                while (i + 1 + h < e && h < 8 && SDL_isxdigit((unsigned char)c->buf[i + 1 + h])) h++;
                if ((h == 6 || h == 8) && (i + 1 + h >= e || !uc_word(c->buf[i + 1 + h]))) {
                    char hx[9]; memcpy(hx, c->buf + i + 1, (size_t)h); hx[h] = 0;
                    unsigned long v = strtoul(hx, NULL, 16);
                    ui2d_color col = h == 6 ? (ui2d_color){ (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v, 255 } : (ui2d_color){ (uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v };
                    ui2d_rect_fill(u, (ui2d_rect){ tx0 + uc_col(c, i) * cw, y + lh - 4, (h + 1) * cw, 3 }, 1, col);
                }
            }
        for (int q = 0; q < 2; q++) {
            int at = q ? bm : br;
            if (at >= s && at < e && at >= 0) ui2d_rect_stroke(u, (ui2d_rect){ tx0 + uc_col(c, at) * cw, y + 1, cw, lh - 2 }, 2, 1, uc_alpha(th->c[UX_TEXT2], 0.7f));
        }
        // its text: token by token, at its columns
        int col = 0;
        for (int i = s; i < e;) {
            int kind;
            int j = uc_token(c->buf, i, e, c->clang, json, &block, &kind);
            if (j <= i) j = uc_next(c->buf, i, e);
            int c0 = col;
            for (int q = i; q < j; q = uc_next(c->buf, q, e)) col = c->buf[q] == '\t' ? (col / c->tab + 1) * c->tab : col + 1;
            if (c->show_ws && f && (c->buf[i] == ' ' || c->buf[i] == '\t')) {   // (Replay's drawwhitespace: a dot a space, an arrow a tab)
                int cc = c0;
                for (int q = i; q < j; q++) {
                    float px = tx0 + cc * cw + cw * 0.5f, py = y + lh * 0.5f;
                    if (c->buf[q] == ' ') { ui2d_circle_fill(u, (ui2d_vec2){ px, py }, 1.2f, uc_alpha(th->c[UX_TEXT3], 0.45f)); cc++; }
                    else { int nc = (cc / c->tab + 1) * c->tab; ui2d_line(u, (ui2d_vec2){ tx0 + cc * cw + 2, py }, (ui2d_vec2){ tx0 + nc * cw - 3, py }, 1, uc_alpha(th->c[UX_TEXT3], 0.4f)); cc = nc; }
                }
            }
            bool bracket_tok = (c->clang || json) && kind == UCT_PUNCT;
            if (bracket_tok) {                // (brackets: each its depth's colour, the rest as punctuation)
                for (int q = i; q < j; q++) {
                    char ch = c->buf[q];
                    bool opn = ch == '(' || ch == '[' || ch == '{', cls = ch == ')' || ch == ']' || ch == '}';
                    if (cls && depth > 0) depth--;
                    if (f && c->buf[q] != ' ') {
                        float px = tx0 + (c0 + (q - i)) * cw;
                        ui2d_color colr = (opn || cls) && !c->no_rainbow ? rainbow[depth % 6] : pal[kind];
                        if (px < text.x + text.w && px + cw > text.x) ui2d_text(u, f, (ui2d_vec2){ px, y + (lh - f->line * size / f->px) / 2 }, size, colr, c->buf + q, 1);
                    }
                    if (opn) depth++;
                }
                i = j;
                continue;
            }
            if (c->buf[i] != ' ' && c->buf[i] != '\t' && f) {
                float px = tx0 + c0 * cw;
                if (px < text.x + text.w && px + (col - c0) * cw > text.x) {
                    if (memchr(c->buf + i, '\t', (size_t)(j - i))) {   // (a tab inside: in pieces)
                        int cc = c0, q = i;
                        while (q < j) {
                            int r2 = q;
                            while (r2 < j && c->buf[r2] != '\t') r2++;
                            if (r2 > q) { int n2 = 0; for (int z = q; z < r2; z = uc_next(c->buf, z, r2)) n2++; ui2d_text(u, f, (ui2d_vec2){ tx0 + cc * cw, y + (lh - f->line * size / f->px) / 2 }, size, pal[kind], c->buf + q, r2 - q); cc += n2; }
                            if (r2 < j) { cc = (cc / c->tab + 1) * c->tab; r2++; }
                            q = r2;
                        }
                    } else ui2d_text(u, f, (ui2d_vec2){ px, y + (lh - f->line * size / f->px) / 2 }, size, pal[kind], c->buf + i, j - i);
                }
            }
            i = j;
        }
        if (block && e == s) {}           // (an empty line in a comment: stays in it)
        // the caret: blinking, still while it moves
        if (focused) {
            double t = now - c->moved;
            bool on = t < 0.5 || fmod(t - 0.5, 1.06) < 0.53;
            if (on && l == cl) ui2d_rect_fill(u, (ui2d_rect){ tx0 + caret_x - 1, y + 2, 2, lh - 4 }, 0, th->c[UX_TEXT]);
            for (int k = 0; on && k < c->nmc; k++)
                if (c->mc[k][0] >= s && c->mc[k][0] <= e) ui2d_rect_fill(u, (ui2d_rect){ tx0 + uc_col(c, c->mc[k][0]) * cw - 1, y + 2, 2, lh - 4 }, 0, th->c[UX_TEXT]);
        }
        ui2d_pop_clip(u);
    }
    if (!c->len && o && o->placeholder) ux_text_in(x, (ui2d_rect){ text.x + pad, text.y, text.w - pad, lh }, o->placeholder, UX_REGULAR, th->text, th->c[UX_TEXT3], -1);
    if (c->ac_open && focused && c->ac_start <= c->caret && f) {   // completion: under the word, the words that finish it (Tab / Enter)
        float wmax = 0;
        for (int i = 0; i < c->ac_n; i++) wmax = fmaxf(wmax, ui2d_text_size(f, size, c->ac[i], -1).x);
        ui2d_rect box = { tx0 + uc_col(c, c->ac_start) * cw - 4, text.y + (cl + 1) * lh - sy + 2, wmax + 16, c->ac_n * lh + 4 };
        if (box.y + box.h > area.y + area.h) box.y = text.y + cl * lh - sy - box.h - 2;   // (no room under it: over it)
        if (box.x + box.w > area.x + area.w) box.x = area.x + area.w - box.w - 2;
        ui2d_layer(u, 7);
        ui2d_push_clip(u, (ui2d_rect){ 0, 0, 1e6f, 1e6f });
        ui2d_rect_fill(u, (ui2d_rect){ box.x + 1, box.y + 3, box.w, box.h }, th->radius + 1, (ui2d_color){ 0, 0, 0, 90 });
        ui2d_rect_fill(u, box, th->radius + 1, th->c[UX_RAISED]);
        ui2d_rect_stroke(u, box, th->radius + 1, 1, th->c[UX_BORDER]);
        int typed = c->caret - c->ac_start;
        for (int i = 0; i < c->ac_n; i++) {
            ui2d_rect ir = { box.x + 2, box.y + 2 + i * lh, box.w - 4, lh };
            ui2d_item ii = ui2d_interact(u, ux_id(x, "ac") + (uint64_t)i, ir);
            if (ii.hovered) c->ac_sel = i;
            if (ii.clicked && ii.button == 0 && !c->ro) { c->ac_sel = i; uc_ac_take(c); uc_index(c); break; }
            if (i == c->ac_sel) ui2d_rect_fill(u, ir, th->radius, th->c[UX_ACCENT_SUBTLE]);
            float ty = ir.y + (lh - f->line * size / f->px) / 2;
            ui2d_text(u, f, (ui2d_vec2){ ir.x + 6, ty }, size, th->c[UX_ACCENT], c->ac[i], typed);   // (what's typed of it, lit)
            ui2d_text(u, f, (ui2d_vec2){ ir.x + 6 + typed * cw, ty }, size, th->c[UX_TEXT], c->ac[i] + typed, -1);
        }
        ui2d_pop_clip(u);
        ui2d_layer(u, 0);
    }
    // where the view is: thin bars
    ux_vbar(x, ux_id(x, "vbar"), text, max_y + text.h, &c->sy, &c->sy_to);   // (dragged: the view there)
    if (mmw > 0) {                        // the minimap: each line a bar from its indentation (comments dimmer), the view's
        float ml = SDL_min(3.0f, mm.h / (float)SDL_max(1, c->nls)), top = 0;   //  part lit; a click or a drag: the view there
        float total = c->nls * ml;
        if (total > mm.h) top = (total - mm.h) * SDL_clamp(sy / SDL_max(1.0f, max_y), 0, 1);
        bool mover = mouse.x >= mm.x && mouse.x < mm.x + mm.w && mouse.y >= mm.y && mouse.y < mm.y + mm.h;
        float ma = mover ? 0.8f : 0.38f;      // (dim; the mouse over it: clearer)
        ui2d_rect_fill(u, mm, 3, uc_alpha(th->c[UX_BG], mover ? 0.55f : 0.3f));
        ui2d_push_clip(u, mm);
        float kx = (mm.w - 6) / 80.0f;        // (80 columns across)
        int l0 = SDL_max(0, (int)(top / ml)), l1 = SDL_min(c->nls - 1, (int)((top + mm.h) / ml) + 1);
        bool mblock = false;                  // (a comment's /* */ carried from line to line, from the first shown)
        for (int l = l0; l <= l1; l++) {
            int s0 = c->ls[l], e0 = uc_end(c, l), col = 0;
            float y0 = mm.y + l * ml - top, hh = SDL_max(1.0f, ml - 1);
            ui2d_color mark = { 0 };
            for (int q = 0; o && q < o->nmarks; q++) if (o->marks[q].line == l + 1 && o->marks[q].kind != UX_CODE_BREAK) mark = th->c[o->marks[q].kind == UX_CODE_ERROR ? UX_DANGER : UX_WARNING];
            if (mark.a) ui2d_rect_fill(u, (ui2d_rect){ mm.x, y0, mm.w, hh }, 0, uc_alpha(mark, 0.35f * ma));
            for (int i = s0; i < e0 && col < 80;) {   // (its tokens, in their colours)
                int kind, j = uc_token(c->buf, i, e0, c->clang, json, &mblock, &kind);
                if (j <= i) j = uc_next(c->buf, i, e0);
                int c0 = col;
                for (int q = i; q < j; q = uc_next(c->buf, q, e0)) col = c->buf[q] == '\t' ? (col / c->tab + 1) * c->tab : col + 1;
                if (c->buf[i] != ' ' && c->buf[i] != '\t')
                    ui2d_rect_fill(u, (ui2d_rect){ mm.x + 3 + c0 * kx, y0, SDL_max(1.0f, (SDL_min(col, 80) - c0) * kx), hh }, 0, uc_alpha(pal[kind], 0.85f * ma));
                i = j;
            }
        }
        float vy = mm.y + sy / lh * ml - top, vh = SDL_max(6.0f, text.h / lh * ml);
        ui2d_rect_fill(u, (ui2d_rect){ mm.x, vy, mm.w, vh }, 0, uc_alpha(th->c[UX_TEXT], 0.07f));
        ui2d_pop_clip(u);
        ui2d_item mi = ui2d_interact(u, ux_id(x, "minimap"), mm);
        if ((mi.pressed || mi.dragging) && mi.button == 0) {
            float at = (mouse.y - mm.y + top) / ml - text.h / lh * 0.5f;   // (that line in the middle of the view)
            c->sy = c->sy_to = SDL_clamp(at * lh, 0, max_y);
        }
    }
    if (max_x > 0) {
        float bw2 = fmaxf(16, text.w * text.w / (text.w + max_x)), bx = text.x + (text.w - bw2) * (sx / max_x);
        ui2d_rect_fill(u, (ui2d_rect){ bx, text.y + text.h - 5, bw2, 4 }, 2, uc_alpha(th->c[UX_TEXT], 0.16f));
    }
    ui2d_pop_clip(u);
    // its menu
    if (ux_menu_begin(x, "menu")) {
        bool sel = c->caret != c->anchor;
        if (ux_menu_item_ex(x, "Cut", "\xee\x85\x8e", "Ctrl X", !c->ro, false)) { uc_copy(c, true); uc_index(c); }
        if (ux_menu_item_ex(x, "Copy", "\xee\x82\x9e", "Ctrl C", true, false)) uc_copy(c, false);
        if (ux_menu_item_ex(x, "Paste", "\xee\x82\x85", "Ctrl V", !c->ro, false)) { uc_paste(c); uc_index(c); }
        ux_menu_separator(x);
        if (ux_menu_item_ex(x, "Select all", NULL, "Ctrl A", true, false)) { c->anchor = 0; c->caret = c->len; }
        if (ux_menu_item_ex(x, "Find", UC_I_SEARCH, "Ctrl F", true, false)) {
            c->find_open = true; c->find_focus = true; c->goto_open = false;
            if (sel && uc_hi(c) - uc_lo(c) < (int)sizeof c->find && !memchr(c->buf + uc_lo(c), '\n', (size_t)(uc_hi(c) - uc_lo(c)))) { memcpy(c->find, c->buf + uc_lo(c), (size_t)(uc_hi(c) - uc_lo(c))); c->find[uc_hi(c) - uc_lo(c)] = 0; }
        }
        if (ux_menu_item_ex(x, "Go to line", UC_I_HASH, "Ctrl G", true, false)) { c->goto_open = true; c->goto_focus = true; c->find_open = false; c->gotot[0] = 0; }
        if (c->clang && ux_menu_item_ex(x, "Comment the lines", NULL, "Ctrl /", !c->ro, false)) { uc_toggle_comment(c); uc_index(c); }
        if (ux_menu_sub_begin(x, "Lines")) {   // (Replay's sort, tabularize, reflow, trimwhitespace: the lines chosen, or all)
            if (ux_menu_item_ex(x, "Sort them", NULL, NULL, !c->ro, false)) uc_lines_tool(c, 0);
            if (ux_menu_item_ex(x, "Sort them, backwards", NULL, NULL, !c->ro, false)) uc_lines_tool(c, 1);
            if (ux_menu_item_ex(x, "Align them on =", NULL, NULL, !c->ro, false)) uc_lines_tool(c, 2);
            if (ux_menu_item_ex(x, "Reflow (to the line guide)", NULL, NULL, !c->ro, false)) uc_lines_tool(c, 3);
            if (ux_menu_item_ex(x, "Trim their ends' spaces", NULL, NULL, !c->ro, false)) uc_lines_tool(c, 4);
            ux_menu_sub_end(x);
        }
        if (ux_menu_sub_begin(x, "Show")) {
            if (ux_menu_check(x, "Whitespace", NULL, NULL, c->show_ws, true)) c->show_ws = !c->show_ws;
            if (ux_menu_check(x, "Indent guides, line guide", NULL, NULL, !c->no_guides, true)) c->no_guides = !c->no_guides;
            if (ux_menu_check(x, "Brackets in colours", NULL, NULL, !c->no_rainbow, true)) c->no_rainbow = !c->no_rainbow;
            if (ux_menu_check(x, "The word's others", NULL, NULL, !c->no_occur, true)) c->no_occur = !c->no_occur;
            if (ux_menu_check(x, "Brackets and quotes in pairs", NULL, NULL, !c->no_autoclose, true)) c->no_autoclose = !c->no_autoclose;
            ux_menu_separator(x);
            if (ux_menu_item_ex(x, "Text larger", NULL, "Ctrl +", true, false)) c->zoom = SDL_min(3.0f, c->zoom * 1.1f);
            if (ux_menu_item_ex(x, "Text smaller", NULL, "Ctrl -", true, false)) c->zoom = SDL_max(0.5f, c->zoom / 1.1f);
            if (ux_menu_item_ex(x, "Text as it was", NULL, "Ctrl 0", c->zoom != 1, false)) c->zoom = 1;
            ux_menu_sub_end(x);
        }
        if (ux_menu_sub_begin(x, "Bookmarks")) {
            if (ux_menu_item_ex(x, "This line's", NULL, "Ctrl F2", true, false)) uc_bookmark(c, 0);
            if (ux_menu_item_ex(x, "The next", NULL, "F2", c->nbm > 0, false)) uc_bookmark(c, 1);
            if (ux_menu_item_ex(x, "The last", NULL, "Shift F2", c->nbm > 0, false)) uc_bookmark(c, -1);
            if (ux_menu_item_ex(x, "None", NULL, NULL, c->nbm > 0, false)) c->nbm = 0;
            ux_menu_sub_end(x);
        }
        if (ux_menu_item_ex(x, c->recording ? "Stop recording the macro" : "Record a macro", NULL, "Ctrl Shift ;", !c->ro, false)) { c->recording = !c->recording; if (c->recording) c->nrec = 0; }
        if (ux_menu_item_ex(x, "Play the macro", NULL, "Ctrl ;", !c->ro && c->nrec > 0 && !c->recording, false)) {
            SDL_Event pe; memset(&pe, 0, sizeof pe); pe.type = SDL_EVENT_KEY_DOWN; pe.key.key = SDLK_SEMICOLON; pe.key.mod = SDL_KMOD_CTRL;
            uc_key(c, &pe); uc_index(c);
        }
        if (o && o->definitions) {
            ux_menu_separator(x);
            if (ux_menu_item_ex(x, "Go to definition", NULL, "F12", true, false)) res.definition = c->caret;
            if (ux_menu_item_ex(x, "Go to graph", NULL, NULL, true, false)) res.goto_graph = uc_line(c, c->caret) + 1;   // (its node, in the node graph)
        }
        ux_menu_end(x);
    }
    ux_pop_id(x);
    if (c->f12) { res.definition = c->caret; c->f12 = false; }
    res.f9 = c->f9; c->f9 = false;
    res.changed = c->changed; c->changed = false;
    res.refused = c->refused; c->refused = false;
    res.focused = focused;
    res.caret = c->caret; res.anchor = c->anchor;
    res.line = cl + 1; res.column = uc_col(c, c->caret) + 1; res.lines = c->nls;
    return res;
}
#undef UC_I_ARROW
#undef UC_I_UP
#undef UC_I_DOWN
#undef UC_I_X
#undef UC_I_SEARCH
#undef UC_I_HASH
