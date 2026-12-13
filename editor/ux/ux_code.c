// ux_code.c: a code editor on ux (ux_code.h)
#include "ux_code.h"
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
    bool ro; int tab; bool clang;
    int caret, anchor;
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
};

ux_code *ux_code_new(void) {
    ux_code *c = calloc(1, sizeof *c);
    c->want_x = -1; c->definition = -1;
    return c;
}
static void uc_clear_undo(ux_code *c) {
    for (int i = 0; i < c->nu; i++) { free(c->u[i].del); free(c->u[i].ins); }
    c->nu = c->top = 0;
}
void ux_code_free(ux_code *c) { if (!c) return; uc_clear_undo(c); free(c->u); free(c->ls); free(c); }
void ux_code_forget(ux_code *c) { uc_clear_undo(c); c->caret = c->anchor = 0; c->sy = c->sy_to = c->sx = c->sx_to = 0; }
void ux_code_goto(ux_code *c, int line, int col) { c->pend_goto = true; c->pend_line = line; c->pend_col = col; }
void ux_code_select(ux_code *c, int anchor, int caret) { c->pend_sel = true; c->pend_a = anchor; c->pend_c = caret; }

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
static void uc_text(ux_code *c, const char *t) {
    int n = (int)strlen(t);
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
}
static bool uc_key(void *user, const SDL_Event *ev) {
    ux_code *c = user;
    if (!c->buf) return false;
    if (ev->type == SDL_EVENT_TEXT_INPUT) { if (!c->ro) uc_text(c, ev->text.text); uc_index(c); return true; }
    if (ev->type == SDL_EVENT_KEY_UP) return true;
    SDL_Keymod m = ev->key.mod;
    bool shift = (m & SDL_KMOD_SHIFT) != 0, ctrl = (m & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
    SDL_Keycode k = ev->key.key;
    bool took = true;
    if (k != SDLK_UP && k != SDLK_DOWN && k != SDLK_PAGEUP && k != SDLK_PAGEDOWN) c->want_x = -1;
    switch (k) {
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
    case SDLK_BACKSPACE: if (!c->ro) uc_backspace(c, ctrl); break;
    case SDLK_DELETE: if (!c->ro) uc_delete(c, ctrl); break;
    case SDLK_RETURN: case SDLK_KP_ENTER: if (!c->ro) uc_enter(c); break;
    case SDLK_TAB:
        if (c->ro) break;
        if (shift || uc_line(c, uc_lo(c)) != uc_line(c, uc_hi(c))) uc_lines_do(c, shift ? uc_outdent_at : uc_indent_at);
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
        case SDLK_D: {
            int a = c->caret, b = c->caret;
            while (a > 0 && uc_word(c->buf[a - 1])) a--;
            while (b < c->len && uc_word(c->buf[b])) b++;
            c->anchor = a; c->caret = b;
            break;
        }
        case SDLK_M: {
            int at = c->caret, m2 = uc_match(c, at);
            if (m2 < 0 && at > 0) { at--; m2 = uc_match(c, at); }
            if (m2 >= 0) uc_move(c, m2 > at ? m2 : m2 + 1, shift);
            break;
        }
        case SDLK_SLASH: if (!c->ro && c->clang) uc_toggle_comment(c); break;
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
    const ux_theme *th = ux_get_theme(x);
    ui2d_ctx *u = ux_ui2d(x);
    double now = SDL_GetTicks() / 1000.0;
    float dt = ux_dt(x);
    c->buf = buf; c->cap = cap;
    c->ro = o && o->read_only;
    c->tab = o && o->tab > 0 ? o->tab : 4;
    const char *lang = o && o->lang ? o->lang : "c";
    c->clang = !strcmp(lang, "c");
    bool json = !strcmp(lang, "json");
    uc_index(c);
    if (c->caret > c->len) c->caret = c->len;
    if (c->anchor > c->len) c->anchor = c->len;
    ux_push_id(x, "code");
    uint64_t tid = ux_id(x, "text"), gid = ux_id(x, "gutter");
    float size = o && o->size > 0 ? o->size : th->text;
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
    float bpw = 18, gw = bpw + cw * (float)(strlen(nb) > 2 ? strlen(nb) : 2) + 14;
    ui2d_rect gut = { area.x, area.y, gw, area.h }, text = { area.x + gw, area.y, area.w - gw, area.h };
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
    if (over && in->wheel_y != 0 && !(SDL_GetModState() & SDL_KMOD_SHIFT)) c->sy_to -= in->wheel_y * lh * 3;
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
        if (c->clicks == 1) { c->caret = p; if (!shift) c->anchor = p; c->drag_a = c->drag_b = c->anchor; }
        else if (c->clicks == 2) { int a = p, e = p; while (a > 0 && uc_word(c->buf[a - 1])) a--; while (e < c->len && uc_word(c->buf[e])) e++; c->anchor = a; c->caret = e; c->drag_a = a; c->drag_b = e; }
        else { int l = uc_line(c, p); c->anchor = c->ls[l]; c->caret = l + 1 < c->nls ? c->ls[l + 1] : c->len; c->drag_a = c->anchor; c->drag_b = c->caret; }
        if (ctrl && c->clicks == 1) { res.definition = p; c->anchor = c->caret = p; }
        c->moved = now; c->want_x = -1; c->dragging = true;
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
    if (c->clang || json) {
        int stop = c->ls[first];
        for (int i = 0; i < stop; i++) {
            char ch = c->buf[i];
            if (block) { if (ch == '*' && c->buf[i + 1] == '/') { block = false; i++; } continue; }
            if (ch == '/' && c->buf[i + 1] == '/') { while (i < stop && c->buf[i] != '\n') i++; continue; }
            if (ch == '/' && c->buf[i + 1] == '*') { block = true; i++; continue; }
            if (ch == '"' || ch == '\'') { char q = ch; i++; while (i < stop && c->buf[i] != q && c->buf[i] != '\n') { if (c->buf[i] == '\\') i++; i++; } }
        }
    }
    int sa = uc_lo(c), sb = uc_hi(c), fl = (int)strlen(c->find);
    int br = -1, bm = -1;                 // (the caret's bracket and its partner)
    if (focused && c->caret == c->anchor) {
        br = c->caret; bm = uc_match(c, br);
        if (bm < 0 && br > 0) { br = br - 1; bm = uc_match(c, br); }
        if (bm < 0) br = -1;
    }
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
        char num[16];
        snprintf(num, sizeof num, "%d", l + 1);
        ux_text_in(x, (ui2d_rect){ gut.x + bpw, y, gw - bpw - 8, lh }, num, UX_MONO, size * 0.92f, l == cl ? th->c[UX_TEXT2] : uc_alpha(th->c[UX_TEXT3], 0.8f), 1);
        if (bp) ui2d_circle_fill(u, (ui2d_vec2){ gut.x + bpw * 0.5f + 2, y + lh * 0.5f }, 4.5f, th->c[UX_DANGER]);
        else if (gi.hovered && mouse.x < gut.x + bpw + 2 && (int)floorf((mouse.y - gut.y + sy) / lh) == l)
            ui2d_circle_fill(u, (ui2d_vec2){ gut.x + bpw * 0.5f + 2, y + lh * 0.5f }, 4.5f, uc_alpha(th->c[UX_DANGER], 0.35f));
        if (mark == UX_CODE_STOP) ux_text_in(x, (ui2d_rect){ gut.x, y, bpw + 4, lh }, UC_I_ARROW, UX_ICONS, 12, th->c[UX_WARNING], 0);
        if (mark == UX_CODE_ERROR) ui2d_rect_fill(u, (ui2d_rect){ gut.x + gw - 3, y + 1, 2, lh - 2 }, 1, th->c[UX_DANGER]);
        ui2d_push_clip(u, text);
        // what's chosen, what's found, the brackets
        if (sb > sa && sa <= e && sb >= s) {
            int a = sa > s ? sa : s, bb = sb < e ? sb : e;
            float x0 = tx0 + uc_col(c, a) * cw, x1 = tx0 + uc_col(c, bb) * cw + (sb > e ? cw * 0.6f : 0);
            ui2d_rect_fill(u, (ui2d_rect){ x0, y, x1 - x0, lh }, 2, uc_alpha(th->c[UX_ACCENT], focused ? 0.32f : 0.18f));
        }
        if (fl && (c->find_open || sb > sa))
            for (int i = s; i + fl <= e; i++)
                if (!SDL_strncasecmp(c->buf + i, c->find, (size_t)fl)) {
                    float x0 = tx0 + uc_col(c, i) * cw;
                    ui2d_rect_stroke(u, (ui2d_rect){ x0, y + 1, fl * cw, lh - 2 }, 2, 1, uc_alpha(th->c[UX_WARNING], 0.8f));
                    i += fl - 1;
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
        if (focused && l == cl) {
            double t = now - c->moved;
            if (t < 0.5 || fmod(t - 0.5, 1.06) < 0.53) ui2d_rect_fill(u, (ui2d_rect){ tx0 + caret_x - 1, y + 2, 2, lh - 4 }, 0, th->c[UX_TEXT]);
        }
        ui2d_pop_clip(u);
    }
    if (!c->len && o && o->placeholder) ux_text_in(x, (ui2d_rect){ text.x + pad, text.y, text.w - pad, lh }, o->placeholder, UX_REGULAR, th->text, th->c[UX_TEXT3], -1);
    // where the view is: thin bars
    float total = c->nls * lh + text.h * 0.5f;
    if (total > text.h + 1) {
        float bh2 = fmaxf(16, text.h * text.h / total), by = text.y + (text.h - bh2) * (sy / fmaxf(1, max_y));
        ui2d_rect_fill(u, (ui2d_rect){ text.x + text.w - 5, by, 4, bh2 }, 2, uc_alpha(th->c[UX_TEXT], 0.16f));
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
        if (o && o->definitions) { ux_menu_separator(x); if (ux_menu_item_ex(x, "Go to definition", NULL, "F12", true, false)) res.definition = c->caret; }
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
