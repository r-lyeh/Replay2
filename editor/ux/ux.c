// ux.c: Replay²'s own widgets on ui2d (ux.h)
#include "ux.h"
#include "../strings.h"
#include <ctype.h>
#include <math.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---- a widget's state, by id -------------------------------------------------------------------------------------

typedef struct ux__val { int kind; double n[4]; char s[256]; } ux__val;   // (kind: 0 none, 1..4 numbers, 5 text, 6 text shown only: never changed)

typedef struct ux__state {
    uint64_t id;
    int seen;                             // the last frame it was drawn
    double born;                          // when it was first drawn (its t)
    float hot, open;                      // a hover's fade, a group's opening (0..1)
    float h;                              // a group's height, or a menu's width, last frame
    unsigned epoch;                       // the save its base is from
    bool has_base;
    ux__val base;                         // its value then
    float scroll, scroll_to;              // a scroll area's
    float mh;                             // a menu's height, last frame
    int shown;                            // (a menu's, a window's: the last frame it was drawn: fresh, it fades in)
    bool hit;                             // (a property's tool: clicked, told at its next ux_prop_tool)
} ux__state;

#define UX__IDS 16
#define UX__MENUS 6
#define UX__TCOLS 16
typedef struct ux__group { uint64_t id; float x, w, y0; bool open, clipped; } ux__group;
typedef struct ux__scroll { uint64_t id; ui2d_rect area; float y0, w; } ux__scroll;
typedef struct ux__mwin { uint64_t id; float x, y, w, y0, wmax, vh, scroll, alpha, was_alpha; bool shown, bar; } ux__mwin;   // (vh: its box's height shown; scroll: its items')
typedef struct ux__col ux__col;
typedef struct { char text[256]; int caret, anchor; } ux__esnap;   // (a field's text, a step of its undo)
struct ux {
    char prop_tip[256];                   // (the next property's: its label's tooltip, ux_prop_tip)
    struct { const char *icon; char tip[96]; uint64_t id; } ptools[4];   // (its tools: icons between its label and field)
    int nptools;
    ux_font_fn font; void *font_user;
    ux_theme th;
    ui2d_ctx *u;
    ui2d_rect area;
    double now, last;
    float dt;
    int frame;
    unsigned epoch;
    ux__state *st; int cap, n;            // (open addressing, by id)
    uint64_t ids[UX__IDS]; int nids;
    // layout
    float x0, w, y, indent;
    struct ux__col { float x0, w, y, indent; } cols[16]; int ncols;   // (ux_column_begin's: the ones outside)
    ui2d_rect last_row;
    ux__group groups[8]; int ngroups;
    ux__scroll scrolls[4]; int nscrolls;
    // the field with the keyboard (one at a time): its text being edited
    uint64_t edit_id;
    char edit[1024]; int caret, anchor;
    ux__esnap eundo[24], eredo[24];   // (the field typed in: its undo, Ctrl+Z; its redo, Ctrl+Y)
    int neundo, neredo, eundo_kind; uint64_t eundo_for; double eundo_t;
    bool edit_commit, edit_cancel, edit_started;
    bool edit_seen;                       // (drawn this frame: else its edit ends)
    uint64_t drag_id; float drag_start;   // a number scrubbed: its value when pressed
    // menus: the chain open (a menu, its open submenu...); each frame's walk
    uint64_t menu[UX__MENUS]; int nmenu;
    ui2d_vec2 menu_at[UX__MENUS];
    int menu_depth;                       // (in a menu's items: which level; -1 none)
    ux__mwin mw[UX__MENUS];
    bool menu_clicked_inside, menu_mouse_in;
    int menu_drawn; unsigned menu_age;    // (an open menu: the frame it was last drawn; when it opened, among all ux's)
    char mfilter[64];                     // an open menu's filter: what's typed while it's open (its items holding it shown)
    struct { char text[160]; const char *icon; int tone; double t0; float shown; } toast[6]; int ntoast;   // corner notices
    uint64_t pick_id; bool pick_open, pick_changed; int pick_frame;   // a colour's picker (ux_prop_color's swatch clicked)
    float pick_h, pick_s, pick_v; uint8_t pick_rgba[4], pick_old[4]; ui2d_rect pick_at;
    int pick_mode;                        // (0: hue across, saturation down, lightness beside (the default); 1: saturation and value, the hue under)
    float pick_hl, pick_sl, pick_l;       // (the default view's: hue, saturation, lightness)
    char mpath[256];                      // (while filtering: the submenus' items are in the root's, "sub > item")
    int mpath_at[8], mpath_n;
    int menu_best, menu_best_next, mscore, mbest_score; bool menu_best_filtered;   // (filtering: the item that matches best, picked by Enter first)
    int menu_sel, menu_items;             // the keys' item (Up, Down; Enter picks it), and how many were shown last frame
    int menu_item_i;                      // (counting them this frame)
    bool menu_enter, menu_keys;           // (Enter pressed; the keys moved the item, not the mouse)
    float menu_mx, menu_my;               // (the mouse last frame: moved, it picks the item under it)
    struct { float x, y; double t; } trail[16]; int ntrail;   // (where the mouse was lately, the oldest first, while a menu's open)
    double aim_until;                     // (heading for the open submenu: until then the rows it crosses leave it open)
    // a toolbar being drawn (ux_tools_begin .. end)
    struct { uint64_t id; float x, x0, y, h; int k, over, now_over; bool in, fresh; ui2d_rect tip_r, last; const char *tip; } tb;
    bool clicked_away;
    // keys pressed since the last frame (none of a field's): ux_key
    struct { SDL_Keycode key; SDL_Keymod mod; } keys[16]; int nkeys;
    SDL_Keycode edit_key;                 // an arrow up or down while typing (a command line's history)
    bool drag_digits;                     // (a number's press on its digits: a click types it)
    double drag_dbl, drag_t0;             // (a range's value before a click: a double-click types that, not where the clicks put it)
    SDL_Keycode edit_chord;               // a Ctrl + letter the field doesn't use (its caller's: Ctrl+F closing a find box); ux_edit_chord
    int edit_enter_mods;                  // the modifiers with the last Enter (1 Ctrl, 2 Shift): ux_edit_enter_mods
    // a widget of its own with the keyboard (a code editor): its keys and text, until dropped or not drawn
    ux_keys_fn kb_fn; void *kb_user; int kb_seen;
    // a table being drawn: its columns' left edges (cx[n]: its right), the row and cell now
    struct { uint64_t id; int ncols, row, cell; float cx[UX__TCOLS + 1], rh; ui2d_rect area, rr; bool on; } tbl;
    int cursor;                           // the mouse's look this frame (UX_CURSOR_*: a widget under it asks; ux_mouse_look)
    uint64_t seed;                        // its ids' root (ux_set_seed: several ux in one ui2d, their ids apart)
    // a window being drawn (ux_window_begin .. end): where, the layout it interrupted
    struct { uint64_t id; ui2d_rect box, foot; float x0, w, y, indent, was_alpha; int was_base; bool *open, on, body; } win;
    int modal_frame;                      // (the frame a window was shown in: its picker drawn over it)
    struct { float alpha; int inert; } dis[8]; int ndis;   // (ux_disabled_begin's: what to go back to)
    int tab_icon;                         // (... whose icon was clicked: ux_tabs_icon)
    int tab_menu; ui2d_vec2 tab_menu_at;  // (the last ux_tabs' tab right-clicked: ux_tabs_menu)
};

static uint64_t ux__hash(uint64_t h, const char *s) { for (; *s; s++) h = (h ^ (uint8_t)*s) * 1099511628211ull; return h; }
static uint64_t ux__mix(uint64_t h, uint64_t k) { h ^= k + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2); return h * 1099511628211ull; }

static ux__state *ux__find(ux *x, uint64_t id) {
    if (!id) id = 1;
    if (x->n * 2 >= x->cap) {             // (grown: twice, every state placed again)
        int oc = x->cap;
        ux__state *old = x->st;
        x->cap = oc ? oc * 2 : 512;
        x->st = calloc((size_t)x->cap, sizeof *x->st);
        x->n = 0;
        for (int i = 0; i < oc; i++) if (old[i].id) {
            unsigned k = (unsigned)(old[i].id % (uint64_t)x->cap);
            while (x->st[k].id) k = (k + 1) % (unsigned)x->cap;
            x->st[k] = old[i];
            x->n++;
        }
        free(old);
    }
    unsigned k = (unsigned)(id % (uint64_t)x->cap);
    while (x->st[k].id && x->st[k].id != id) k = (k + 1) % (unsigned)x->cap;
    ux__state *s = &x->st[k];
    if (!s->id) { memset(s, 0, sizeof *s); s->id = id; s->born = x->now; x->n++; }
    s->seen = x->frame;
    return s;
}

// ---- the theme ---------------------------------------------------------------------------------------------------

void ux_theme_default(ux_theme *t) {
    static const ui2d_color c[UX_TOKENS] = {
        [UX_BG] = { 22, 23, 26, 255 }, [UX_SURFACE] = { 30, 31, 35, 255 }, [UX_RAISED] = { 40, 42, 47, 255 },
        [UX_FIELD] = { 18, 19, 22, 255 }, [UX_TEXT] = { 232, 234, 238, 255 }, [UX_TEXT2] = { 168, 172, 182, 255 },
        [UX_TEXT3] = { 112, 116, 126, 255 }, [UX_BORDER] = { 58, 61, 68, 255 }, [UX_BORDER_SUBTLE] = { 42, 44, 50, 255 },
        [UX_ACCENT] = { 249, 115, 22, 255 }, [UX_ACCENT_SUBTLE] = { 249, 115, 22, 40 }, [UX_ACCENT_FG] = { 255, 255, 255, 255 },
        [UX_SUCCESS] = { 74, 196, 120, 255 }, [UX_WARNING] = { 236, 178, 60, 255 }, [UX_DANGER] = { 236, 80, 88, 255 },
        [UX_HOVER] = { 255, 255, 255, 14 }, [UX_ACTIVE] = { 255, 255, 255, 24 }, [UX_FOCUS] = { 249, 115, 22, 255 },
        [UX_AXIS_X] = { 232, 72, 92, 255 }, [UX_AXIS_Y] = { 108, 200, 72, 255 }, [UX_AXIS_Z] = { 72, 140, 240, 255 },
        [UX_DIRTY] = { 236, 64, 122, 255 },
    };
    memcpy(t->c, c, sizeof c);
    t->radius = 4; t->row = 22; t->gap = 2; t->pad = 8; t->text = 12.5f; t->text_sm = 11.5f; t->label = 0.34f; t->motion = 1;
}

ux *ux_new(ux_font_fn font, void *font_user) {
    ux *x = calloc(1, sizeof *x);
    x->font = font; x->font_user = font_user;
    ux_theme_default(&x->th);
    x->menu_depth = -1;
    x->seed = 1469598103934665603ull;
    return x;
}
void ux_free(ux *x) { if (x) { free(x->st); free(x); } }
ux_theme *ux_get_theme(ux *x) { return &x->th; }
ui2d_ctx *ux_ui2d(ux *x) { return x->u; }
float ux_dt(const ux *x) { return x->dt; }
float ux_t(ux *x, uint64_t id) { return (float)(x->now - ux__find(x, id)->born); }
void ux_saved(ux *x) { x->epoch++; }
void ux_keys_take(ux *x, ux_keys_fn fn, void *user) {
    x->kb_fn = fn; x->kb_user = user; x->kb_seen = x->frame;
    x->edit_id = 0;                       // (a field typing: done)
    SDL_StartTextInput(SDL_GetKeyboardFocus());
}
void ux_keys_drop(ux *x, void *user) { if (x->kb_user == user) { x->kb_fn = NULL; x->kb_user = NULL; } }
bool ux_keys_have(const ux *x, void *user) { return x->kb_fn && x->kb_user == user && !x->edit_id; }
void ux_keys_keep(ux *x, void *user) { if (x->kb_user == user) x->kb_seen = x->frame; }
void ux_unfocus(ux *x) { if (!x) return; if (x->edit_id) x->edit_commit = true; x->kb_fn = NULL; x->kb_user = NULL; }
bool ux_wants_keyboard(const ux *x) { return x->edit_id != 0 || x->kb_fn != NULL; }

static ui2d_color ux__c(ux *x, ux_token t) { return x->th.c[t]; }
static ui2d_color ux__mixc(ui2d_color a, ui2d_color b, float k) {
    k = k < 0 ? 0 : k > 1 ? 1 : k;
    return (ui2d_color){ (uint8_t)(a.r + (b.r - a.r) * k), (uint8_t)(a.g + (b.g - a.g) * k), (uint8_t)(a.b + (b.b - a.b) * k), (uint8_t)(a.a + (b.a - a.a) * k) };
}
static float ux__ease(ux *x, float v, float to, float speed) {   // (toward to, frame rate free; motion 0: at once)
    if (x->th.motion <= 0) return to;
    float k = 1 - expf(-speed * x->dt / x->th.motion);
    return v + (to - v) * k;
}
static const ui2d_font *ux__font(ux *x, ux_face f, float size) { return x->font ? x->font(x->font_user, f, size) : NULL; }
const ui2d_font *ux_face_font(ux *x, ux_face face, float size) { return ux__font(x, face, size); }

// ---- ids ---------------------------------------------------------------------------------------------------------

static uint64_t ux__top(ux *x) { return x->nids ? x->ids[x->nids - 1] : x->seed; }
void ux_set_seed(ux *x, const char *name) { x->seed = 1469598103934665603ull; for (const char *c = name; c && *c; c++) x->seed = (x->seed ^ (unsigned char)*c) * 1099511628211ull; }
void ux_push_id(ux *x, const char *s) { uint64_t h = ux__hash(ux__top(x), s); if (x->nids < UX__IDS) x->ids[x->nids++] = h; }
void ux_push_idi(ux *x, int i) { uint64_t h = ux__mix(ux__top(x), (uint64_t)(int64_t)i + 77); if (x->nids < UX__IDS) x->ids[x->nids++] = h; }
void ux_pop_id(ux *x) { if (x->nids) x->nids--; }
uint64_t ux_id(ux *x, const char *s) { return ux__hash(ux__top(x), s); }

// ---- keys and text -----------------------------------------------------------------------------------------------

static int ux__utf8_prev(const char *s, int i) { while (i > 0 && (s[--i] & 0xC0) == 0x80) {} return i; }
static int ux__utf8_next(const char *s, int i) { int n = (int)strlen(s); if (i >= n) return n; i++; while (i < n && (s[i] & 0xC0) == 0x80) i++; return i; }
static void ux__edit_del(ux *x) {         // (the selection, gone)
    int a = x->anchor < x->caret ? x->anchor : x->caret, b = x->anchor < x->caret ? x->caret : x->anchor;
    if (a == b) return;
    memmove(x->edit + a, x->edit + b, strlen(x->edit + b) + 1);
    x->caret = x->anchor = a;
}
static void ux__edit_snap(ux *x, int kind) {   // (before a change: one step back, typing in a run one step)
    if (x->eundo_for != x->edit_id) { x->neundo = x->neredo = 0; x->eundo_for = x->edit_id; x->eundo_kind = 0; }
    if (kind && kind == x->eundo_kind && x->now - x->eundo_t < 1.0) { x->eundo_t = x->now; return; }
    x->eundo_kind = kind; x->eundo_t = x->now;
    if (x->neundo == 24) { memmove(&x->eundo[0], &x->eundo[1], sizeof x->eundo[0] * 23); x->neundo--; }
    SDL_strlcpy(x->eundo[x->neundo].text, x->edit, sizeof x->eundo[0].text);
    x->eundo[x->neundo].caret = x->caret; x->eundo[x->neundo].anchor = x->anchor;
    x->neundo++; x->neredo = 0;
}
static void ux__edit_swap(ux *x, bool redo) {   // Ctrl+Z / Ctrl+Y
    if (x->eundo_for != x->edit_id) return;
    int *n = redo ? &x->neredo : &x->neundo, *o = redo ? &x->neundo : &x->neredo;
    if (!*n) return;
    ux__esnap *from = redo ? x->eredo : x->eundo, *to = redo ? x->eundo : x->eredo;
    if (*o == 24) { memmove(&to[0], &to[1], sizeof to[0] * 23); (*o)--; }
    SDL_strlcpy(to[*o].text, x->edit, sizeof to[0].text); to[*o].caret = x->caret; to[*o].anchor = x->anchor; (*o)++;
    (*n)--;
    SDL_strlcpy(x->edit, from[*n].text, sizeof x->edit);
    x->caret = from[*n].caret; x->anchor = from[*n].anchor;
    x->eundo_kind = 0;
}
static bool ux__wordch(char c) { return (unsigned char)c >= 0x80 || c == '_' || (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z'); }
static int ux__word_left(const char *t, int at) {    // the start of the word before at (spaces and marks skipped first)
    while (at > 0 && !ux__wordch(t[at - 1])) at--;
    while (at > 0 && ux__wordch(t[at - 1])) at--;
    return at;
}
static int ux__word_right(const char *t, int at) {   // the start of the next word (the rest of this one, then spaces and marks)
    int n = (int)strlen(t);
    while (at < n && ux__wordch(t[at])) at++;
    while (at < n && !ux__wordch(t[at])) at++;
    return at;
}
static void ux__edit_insert(ux *x, const char *t) {
    ux__edit_del(x);
    int n = (int)strlen(x->edit), k = (int)strlen(t);
    if (n + k >= (int)sizeof x->edit) k = (int)sizeof x->edit - 1 - n;
    if (k <= 0) return;
    memmove(x->edit + x->caret + k, x->edit + x->caret, (size_t)(n - x->caret + 1));
    memcpy(x->edit + x->caret, t, (size_t)k);
    x->caret += k; x->anchor = x->caret;
}

bool ux_event(ux *x, const SDL_Event *ev) {
    if (x && x->nmenu) {                 // a menu open (a field typed in or not): typing filters it; Up / Down / Enter its items; Esc clears, then closes
        if (ev->type == SDL_EVENT_TEXT_INPUT) {
            size_t n = strlen(x->mfilter), k = strlen(ev->text.text);
            if (n + k < sizeof x->mfilter) { memcpy(x->mfilter + n, ev->text.text, k + 1); x->menu_sel = -1; }
            return true;
        }
        if (ev->type == SDL_EVENT_KEY_DOWN) {
            SDL_Keycode kc = ev->key.key;         // (typed letters when the window takes no text: from the keys)
            if (kc >= 32 && kc < 127 && !(ev->key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) && !SDL_TextInputActive(SDL_GetKeyboardFocus())) {
                size_t n = strlen(x->mfilter);
                if (n + 1 < sizeof x->mfilter) { x->mfilter[n] = (char)kc; x->mfilter[n + 1] = 0; x->menu_sel = -1; }
                return true;
            }
            switch (ev->key.key) {
            case SDLK_BACKSPACE: { int n = (int)strlen(x->mfilter); if (n) { x->mfilter[ux__utf8_prev(x->mfilter, n)] = 0; x->menu_sel = -1; } return true; }
            case SDLK_ESCAPE: if (x->mfilter[0]) x->mfilter[0] = 0; else x->nmenu = 0; return true;
            case SDLK_UP: x->menu_keys = true; if (x->menu_sel < 0) x->menu_sel = x->menu_best > 0 ? x->menu_best : 0; x->menu_sel = x->menu_sel > 0 ? x->menu_sel - 1 : (x->menu_items ? x->menu_items - 1 : 0); return true;
            case SDLK_DOWN: x->menu_keys = true; if (x->menu_sel < 0) x->menu_sel = x->menu_best > 0 ? x->menu_best - 1 : -1; x->menu_sel = x->menu_items ? (x->menu_sel + 1) % x->menu_items : 0; return true;
            case SDLK_RETURN: case SDLK_KP_ENTER: x->menu_enter = true; return true;
            default: break;
            }
        }
        if (ev->type == SDL_EVENT_KEY_UP) return true;
    }
    if (x && !x->edit_id && x->kb_fn && (ev->type == SDL_EVENT_KEY_DOWN || ev->type == SDL_EVENT_KEY_UP || ev->type == SDL_EVENT_TEXT_INPUT))
        return x->kb_fn(x->kb_user, ev);
    if (x && !x->edit_id && ev->type == SDL_EVENT_KEY_DOWN && x->nkeys < 16) {   // (seen, not taken: the editor's too)
        x->keys[x->nkeys].key = ev->key.key; x->keys[x->nkeys].mod = ev->key.mod; x->nkeys++;
    }
    if (!x || !x->edit_id) return false;
    if (ev->type == SDL_EVENT_TEXT_INPUT) { ux__edit_snap(x, 1); ux__edit_insert(x, ev->text.text); return true; }
    if (ev->type == SDL_EVENT_KEY_UP) return true;
    if (ev->type != SDL_EVENT_KEY_DOWN) return false;
    bool shift = (ev->key.mod & SDL_KMOD_SHIFT) != 0, ctrl = (ev->key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
    int n = (int)strlen(x->edit);
    switch (ev->key.key) {
    case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_TAB: x->edit_commit = true; x->edit_enter_mods = (ctrl ? 1 : 0) | (shift ? 2 : 0); break;
    case SDLK_ESCAPE: x->edit_cancel = true; break;
    case SDLK_LEFT: x->caret = ctrl ? ux__word_left(x->edit, x->caret) : ux__utf8_prev(x->edit, x->caret); if (!shift) x->anchor = x->caret; break;   // (Ctrl: a word's start)
    case SDLK_RIGHT: x->caret = ctrl ? ux__word_right(x->edit, x->caret) : ux__utf8_next(x->edit, x->caret); if (!shift) x->anchor = x->caret; break;
    case SDLK_HOME: x->caret = 0; if (!shift) x->anchor = 0; break;
    case SDLK_END: x->caret = n; if (!shift) x->anchor = n; break;
    case SDLK_BACKSPACE:
        if (x->anchor == x->caret) x->anchor = ctrl ? ux__word_left(x->edit, x->caret) : ux__utf8_prev(x->edit, x->caret);
        if (x->anchor != x->caret) ux__edit_snap(x, 2);
        ux__edit_del(x); break;
    case SDLK_DELETE:
        if (x->anchor == x->caret) x->anchor = ctrl ? ux__word_right(x->edit, x->caret) : ux__utf8_next(x->edit, x->caret);
        if (x->anchor != x->caret) ux__edit_snap(x, 3);
        ux__edit_del(x); break;
    case SDLK_Z: if (ctrl) ux__edit_swap(x, shift); break;   // (Ctrl+Z: back; Ctrl+Shift+Z: again)
    case SDLK_Y: if (ctrl) ux__edit_swap(x, true); break;
    case SDLK_A: if (ctrl) { x->anchor = 0; x->caret = n; } break;
    case SDLK_UP: case SDLK_DOWN:         // (Shift: picked to its start / its end, as Shift+Home / Shift+End; else the field's, a number's step)
        if (shift) { x->caret = ev->key.key == SDLK_UP ? 0 : n; break; }
        x->edit_key = ev->key.key; break;
    case SDLK_C: case SDLK_X:
        if (ctrl && x->anchor != x->caret) {
            int a = x->anchor < x->caret ? x->anchor : x->caret, b = x->anchor < x->caret ? x->caret : x->anchor;
            char t[256];
            snprintf(t, sizeof t, "%.*s", b - a, x->edit + a);
            SDL_SetClipboardText(t);
            if (ev->key.key == SDLK_X) { ux__edit_snap(x, 0); ux__edit_del(x); }
        }
        break;
    case SDLK_V: if (ctrl) { char *t = SDL_GetClipboardText(); if (t) { ux__edit_snap(x, 0); for (char *p = t; *p; p++) if (*p == '\n' || *p == '\r') *p = ' '; ux__edit_insert(x, t); SDL_free(t); } } break;
    default: if (ctrl && ev->key.key >= SDLK_A && ev->key.key <= SDLK_Z) x->edit_chord = ev->key.key; break;
    }
    return true;                          // (every key while a field has them: its, none the editor's)
}

// ---- the frame ---------------------------------------------------------------------------------------------------

void ux_begin(ux *x, ui2d_ctx *u, ui2d_rect area, double now) {
    x->u = u;
    x->area = area;
    x->last = x->now ? x->now : now;
    x->now = now;
    x->dt = (float)(x->now - x->last);
    if (x->dt < 0 || x->dt > 0.25f) x->dt = 0.25f;
    x->frame++;
    if (x->nmenu && x->menu_drawn < x->frame - 2) x->nmenu = 0;   // (its menu not drawn lately, its panel hidden: closed)
    if (!x->nmenu) { x->ntrail = 0; x->aim_until = 0; }
    x->nids = 0;
    x->ndis = 0;
    x->x0 = area.x; x->w = area.w; x->y = area.y; x->indent = 0;
    x->ngroups = 0; x->nscrolls = 0;
    x->edit_seen = false;
    x->menu_depth = -1;
    x->menu_mouse_in = false;
    x->clicked_away = ui2d_mouse_pressed(u, 0) || ui2d_mouse_pressed(u, 1);
    x->cursor = UX_CURSOR_DEFAULT;
}

// ---- a colour picker: saturation and value in a square, the hue and the alpha in bars, the old colour and the new ------
static void ux__hsv_rgb(float h, float s, float v, uint8_t *o) {
    h = fmodf(h, 1); if (h < 0) h += 1;
    float c = v * s, hp = h * 6, xx = c * (1 - fabsf(fmodf(hp, 2) - 1)), r = 0, g = 0, b = 0;
    if (hp < 1) { r = c; g = xx; } else if (hp < 2) { r = xx; g = c; } else if (hp < 3) { g = c; b = xx; }
    else if (hp < 4) { g = xx; b = c; } else if (hp < 5) { r = xx; b = c; } else { r = c; b = xx; }
    float m = v - c;
    o[0] = (uint8_t)lroundf((r + m) * 255); o[1] = (uint8_t)lroundf((g + m) * 255); o[2] = (uint8_t)lroundf((b + m) * 255);
}
static void ux__rgb_hsv(const uint8_t *c, float *h, float *s, float *v) {
    float r = c[0] / 255.f, g = c[1] / 255.f, b = c[2] / 255.f, mx = fmaxf(r, fmaxf(g, b)), mn = fminf(r, fminf(g, b)), d = mx - mn;
    *v = mx; *s = mx > 0 ? d / mx : 0;
    if (d <= 0) return;                   // (grey: the hue kept)
    float hh = mx == r ? fmodf((g - b) / d, 6) : mx == g ? (b - r) / d + 2 : (r - g) / d + 4;
    *h = hh / 6; if (*h < 0) *h += 1;
}
static void ux__checks(ux *x, ui2d_rect r, float cell) {   // (under a see-through colour)
    ui2d_rect_fill(x->u, r, 0, (ui2d_color){ 200, 200, 200, 255 });
    for (float yy = 0; yy < r.h; yy += cell) for (float xx = ((int)(yy / cell) & 1) * cell; xx < r.w; xx += cell * 2)
        ui2d_rect_fill(x->u, (ui2d_rect){ r.x + xx, r.y + yy, fminf(cell, r.w - xx), fminf(cell, r.h - yy) }, 0, (ui2d_color){ 130, 130, 130, 255 });
}
static void ux__hsl_rgb(float h, float s, float l, uint8_t out[3]) {
    float c = (1 - fabsf(2 * l - 1)) * s, hp = h * 6, xx = c * (1 - fabsf(fmodf(hp, 2) - 1)), m = l - c / 2, r = 0, g = 0, b = 0;
    if (hp < 1) { r = c; g = xx; } else if (hp < 2) { r = xx; g = c; } else if (hp < 3) { g = c; b = xx; }
    else if (hp < 4) { g = xx; b = c; } else if (hp < 5) { r = xx; b = c; } else { r = c; b = xx; }
    out[0] = (uint8_t)lroundf((r + m) * 255); out[1] = (uint8_t)lroundf((g + m) * 255); out[2] = (uint8_t)lroundf((b + m) * 255);
}
static void ux__rgb_hsl(const uint8_t in[3], float *h, float *s, float *l) {   // (grey: the hue and saturation kept)
    float r = in[0] / 255.f, g = in[1] / 255.f, b = in[2] / 255.f, mx = fmaxf(r, fmaxf(g, b)), mn = fminf(r, fminf(g, b)), d = mx - mn;
    *l = (mx + mn) / 2;
    if (d <= 0) return;
    *s = d / (1 - fabsf(2 * *l - 1));
    float hh = mx == r ? fmodf((g - b) / d, 6) : mx == g ? (b - r) / d + 2 : (r - g) / d + 4;
    *h = hh / 6; if (*h < 0) *h += 1;
}
static bool ux__picker_hsl(ux *x, ui2d_rect area, float bar, uint64_t base, ui2d_vec2 m) {   // the default view: hue across, saturation down (as at half lightness), the lightness beside it; true: changed
    uint8_t now[3];
    ux__hsl_rgb(x->pick_hl, x->pick_sl, x->pick_l, now);
    if (abs(now[0] - x->pick_rgba[0]) + abs(now[1] - x->pick_rgba[1]) + abs(now[2] - x->pick_rgba[2]) > 3) ux__rgb_hsl(x->pick_rgba, &x->pick_hl, &x->pick_sl, &x->pick_l);   // (opened, or changed elsewhere: taken from it)
    ui2d_rect hs = { area.x, area.y, area.w - bar - 6, area.h }, lb = { hs.x + hs.w + 6, area.y, bar, area.h };
    for (int i = 0; i < 48; i++) {        // (each hue a column: full at the top, grey at the foot)
        uint8_t c[3]; ux__hsl_rgb((i + 0.5f) / 48, 1, 0.5f, c);
        ui2d_rect_fill_v(x->u, (ui2d_rect){ hs.x + hs.w * i / 48, hs.y, hs.w / 48 + 0.6f, hs.h }, (ui2d_color){ c[0], c[1], c[2], 255 }, (ui2d_color){ 128, 128, 128, 255 });
    }
    bool moved = false;
    ui2d_item it = ui2d_interact(x->u, ux__mix(base, 0x61), hs);
    if (it.dragging && it.button == 0) { x->pick_hl = SDL_clamp((m.x - hs.x) / hs.w, 0, 0.9999f); x->pick_sl = 1 - SDL_clamp((m.y - hs.y) / hs.h, 0, 1); moved = true; }
    ui2d_vec2 dot = { hs.x + x->pick_hl * hs.w, hs.y + (1 - x->pick_sl) * hs.h };
    ui2d_line(x->u, (ui2d_vec2){ dot.x - 9, dot.y }, (ui2d_vec2){ dot.x - 3, dot.y }, 2, (ui2d_color){ 0, 0, 0, 220 });   // (a cross, as the pickers people know)
    ui2d_line(x->u, (ui2d_vec2){ dot.x + 3, dot.y }, (ui2d_vec2){ dot.x + 9, dot.y }, 2, (ui2d_color){ 0, 0, 0, 220 });
    ui2d_line(x->u, (ui2d_vec2){ dot.x, dot.y - 9 }, (ui2d_vec2){ dot.x, dot.y - 3 }, 2, (ui2d_color){ 0, 0, 0, 220 });
    ui2d_line(x->u, (ui2d_vec2){ dot.x, dot.y + 3 }, (ui2d_vec2){ dot.x, dot.y + 9 }, 2, (ui2d_color){ 0, 0, 0, 220 });
    uint8_t mid[3];                       // (the lightness: white, the colour, black)
    ux__hsl_rgb(x->pick_hl, x->pick_sl, 0.5f, mid);
    ui2d_color mc = { mid[0], mid[1], mid[2], 255 };
    ui2d_rect_fill_v(x->u, (ui2d_rect){ lb.x, lb.y, lb.w, lb.h / 2 + 0.5f }, (ui2d_color){ 255, 255, 255, 255 }, mc);
    ui2d_rect_fill_v(x->u, (ui2d_rect){ lb.x, lb.y + lb.h / 2, lb.w, lb.h / 2 }, mc, (ui2d_color){ 0, 0, 0, 255 });
    ui2d_rect_stroke(x->u, lb, 0, 1, ux__c(x, UX_BORDER));
    it = ui2d_interact(x->u, ux__mix(base, 0x62), (ui2d_rect){ lb.x - 4, lb.y, lb.w + 10, lb.h });
    if (it.dragging && it.button == 0) { x->pick_l = 1 - SDL_clamp((m.y - lb.y) / lb.h, 0, 1); moved = true; }
    float ly = lb.y + (1 - x->pick_l) * lb.h;
    ui2d_triangle_fill(x->u, (ui2d_vec2){ lb.x + lb.w + 1, ly }, (ui2d_vec2){ lb.x + lb.w + 6, ly - 4 }, (ui2d_vec2){ lb.x + lb.w + 6, ly + 4 }, ux__c(x, UX_TEXT));
    if (moved) { ux__hsl_rgb(x->pick_hl, x->pick_sl, x->pick_l, x->pick_rgba); ux__rgb_hsv(x->pick_rgba, &x->pick_h, &x->pick_s, &x->pick_v); x->pick_changed = true; }
    return moved;
}
static void ux__picker_hsv(ux *x, ui2d_rect area, float bar, uint64_t base, ui2d_vec2 m) {   // saturation across, value up; the hue beside it, top to foot (as the default view's lightness)
    ui2d_rect sv = { area.x, area.y, area.w - bar - 6, area.h }, hb = { sv.x + sv.w + 6, area.y, bar, area.h };
    uint8_t hue[4];
    ux__hsv_rgb(x->pick_h, 1, 1, hue);
    for (int i = 0; i < 40; i++) {        // (white to the hue, in strips; then black over it, downwards)
        float k = (i + 0.5f) / 40;
        ui2d_color c = { (uint8_t)(255 + (hue[0] - 255) * k), (uint8_t)(255 + (hue[1] - 255) * k), (uint8_t)(255 + (hue[2] - 255) * k), 255 };
        ui2d_rect_fill(x->u, (ui2d_rect){ sv.x + sv.w * i / 40, sv.y, sv.w / 40 + 0.6f, sv.h }, 0, c);
    }
    ui2d_rect_fill_v(x->u, sv, (ui2d_color){ 0, 0, 0, 0 }, (ui2d_color){ 0, 0, 0, 255 });
    bool moved = false;
    ui2d_item it = ui2d_interact(x->u, ux__mix(base, 0x51), sv);
    if (it.dragging && it.button == 0) { x->pick_s = SDL_clamp((m.x - sv.x) / sv.w, 0, 1); x->pick_v = 1 - SDL_clamp((m.y - sv.y) / sv.h, 0, 1); moved = true; }
    ui2d_vec2 dot = { sv.x + x->pick_s * sv.w, sv.y + (1 - x->pick_v) * sv.h };
    ui2d_circle_stroke(x->u, dot, 5, 2, (ui2d_color){ 255, 255, 255, 255 });
    ui2d_circle_stroke(x->u, dot, 6.5f, 1, (ui2d_color){ 0, 0, 0, 160 });
    for (int i = 0; i < 48; i++) {        // (the hue, down)
        uint8_t c[4]; ux__hsv_rgb((i + 0.5f) / 48, 1, 1, c);
        ui2d_rect_fill(x->u, (ui2d_rect){ hb.x, hb.y + hb.h * i / 48, hb.w, hb.h / 48 + 0.6f }, 0, (ui2d_color){ c[0], c[1], c[2], 255 });
    }
    ui2d_rect_stroke(x->u, hb, 0, 1, ux__c(x, UX_BORDER));
    it = ui2d_interact(x->u, ux__mix(base, 0x52), (ui2d_rect){ hb.x - 4, hb.y, hb.w + 10, hb.h });
    if (it.dragging && it.button == 0) { x->pick_h = SDL_clamp((m.y - hb.y) / hb.h, 0, 0.9999f); moved = true; }
    float hy = hb.y + x->pick_h * hb.h;
    ui2d_triangle_fill(x->u, (ui2d_vec2){ hb.x + hb.w + 1, hy }, (ui2d_vec2){ hb.x + hb.w + 6, hy - 4 }, (ui2d_vec2){ hb.x + hb.w + 6, hy + 4 }, ux__c(x, UX_TEXT));
    if (moved) { ux__hsv_rgb(x->pick_h, x->pick_s, x->pick_v, x->pick_rgba); x->pick_changed = true; }
}
static void ux__picker(ux *x) {
    if (!x->pick_open) return;
    if (x->pick_frame < x->frame - 1) { x->pick_open = false; return; }   // (its property not drawn: closed)
    float pad = 8, w = 216, sq = 200, bar = 14;
    bool hsl = x->pick_mode == 0;
    float h = pad + sq * 0.8f + 6 + bar + 6 + 22 + pad;   // (both views alike: the square, a bar beside it, the alpha under)
    ui2d_rect a = x->area, at = x->pick_at;
    ui2d_rect box = { at.x, at.y + at.h + 4, w, h };
    if (box.x + w > a.x + a.w - 4) box.x = a.x + a.w - 4 - w;
    if (box.x < a.x + 4) box.x = a.x + 4;
    if (box.y + h > a.y + a.h - 4) box.y = at.y - 4 - h;
    if (box.y < a.y + 4) box.y = a.y + 4;
    ui2d_layer(x->u, 7);
    ui2d_push_clip(x->u, a);
    ui2d_rect_fill(x->u, (ui2d_rect){ box.x + 1, box.y + 3, box.w, box.h }, x->th.radius + 2, (ui2d_color){ 0, 0, 0, 90 });
    ui2d_rect_fill(x->u, box, x->th.radius + 2, ux__c(x, UX_RAISED));
    ui2d_rect_stroke(x->u, box, x->th.radius + 2, 1, ux__c(x, UX_BORDER));
    uint64_t base = x->pick_id;
    ui2d_vec2 m = ui2d_mouse(x->u);
    ui2d_rect sv = { box.x + pad, box.y + pad, sq, sq * 0.7f }, hb = { sv.x, sv.y + sv.h + 6, sq, bar };
    ui2d_item it;
    if (hsl) {                            // (the default: hue and saturation, then the lightness; the alpha under)
        ux__picker_hsl(x, (ui2d_rect){ box.x + pad, box.y + pad, sq, sq * 0.8f }, bar, base, m);
        hb = (ui2d_rect){ sv.x, box.y + pad + sq * 0.8f - bar, sq, bar };   // (no hue bar: the alpha straight under)
        goto alpha;
    }
    ux__picker_hsv(x, (ui2d_rect){ box.x + pad, box.y + pad, sq, sq * 0.8f }, bar, base, m);   // (the other: saturation and value, the hue beside it)
    hb = (ui2d_rect){ sv.x, box.y + pad + sq * 0.8f - bar, sq, bar };
    alpha:;
    // the alpha
    ui2d_rect ab = { sv.x, hb.y + bar + 6, sq, bar };
    ux__checks(x, ab, bar / 2);
    for (int i = 0; i < 24; i++) {
        float k = (i + 0.5f) / 24;
        ui2d_rect_fill(x->u, (ui2d_rect){ ab.x + ab.w * i / 24, ab.y, ab.w / 24 + 0.6f, ab.h }, 0, (ui2d_color){ x->pick_rgba[0], x->pick_rgba[1], x->pick_rgba[2], (uint8_t)(k * 255) });
    }
    it = ui2d_interact(x->u, ux__mix(base, 0x53), ab);
    if (it.dragging && it.button == 0) { x->pick_rgba[3] = (uint8_t)lroundf(SDL_clamp((m.x - ab.x) / ab.w, 0, 1) * 255); x->pick_changed = true; }
    ui2d_rect_stroke(x->u, (ui2d_rect){ ab.x + x->pick_rgba[3] / 255.f * ab.w - 3, ab.y - 2, 6, ab.h + 4 }, 2, 2, (ui2d_color){ 255, 255, 255, 255 });
    // the old one (a click: back to it) and the new one, and its hex
    ui2d_rect old = { sv.x, ab.y + bar + 6, 40, 22 }, now = { old.x + 40, old.y, 40, 22 };
    ux__checks(x, (ui2d_rect){ old.x, old.y, 80, 22 }, 6);
    ui2d_rect_fill(x->u, old, 0, (ui2d_color){ x->pick_old[0], x->pick_old[1], x->pick_old[2], x->pick_old[3] });
    ui2d_rect_fill(x->u, now, 0, (ui2d_color){ x->pick_rgba[0], x->pick_rgba[1], x->pick_rgba[2], x->pick_rgba[3] });
    ui2d_rect_stroke(x->u, (ui2d_rect){ old.x, old.y, 80, 22 }, 2, 1, ux__c(x, UX_BORDER));
    it = ui2d_interact(x->u, ux__mix(base, 0x54), old);
    if (it.clicked) { memcpy(x->pick_rgba, x->pick_old, 4); ux__rgb_hsv(x->pick_rgba, &x->pick_h, &x->pick_s, &x->pick_v); x->pick_changed = true; }
    char t[16];
    snprintf(t, sizeof t, x->pick_rgba[3] == 255 ? "#%02X%02X%02X" : "#%02X%02X%02X%02X", x->pick_rgba[0], x->pick_rgba[1], x->pick_rgba[2], x->pick_rgba[3]);
    ux_text_in(x, (ui2d_rect){ now.x + now.w + 10, now.y, sq - 90 - 44, now.h }, t, UX_MONO, x->th.text_sm, ux__c(x, UX_TEXT), -1);
    ui2d_rect mb = { sv.x + sq - 40, now.y, 40, now.h };   // (the other view: HSV, a square of saturation and value, the hue under it)
    it = ui2d_interact(x->u, ux__mix(base, 0x55), mb);
    if (it.clicked) x->pick_mode = !x->pick_mode;
    ui2d_rect_fill(x->u, mb, 3, it.hovered ? ux__c(x, UX_HOVER) : ux__c(x, UX_FIELD));
    ux_text_in(x, mb, hsl ? "HSV" : "HSL", UX_MEDIUM, x->th.text_sm, ux__c(x, it.hovered ? UX_TEXT : UX_TEXT2), 0);
    ui2d_pop_clip(x->u);
    ui2d_layer(x->u, 0);
    // closed: a press outside it (not on its swatch), Esc
    const ui2d_input *in = ui2d_get_input(x->u);
    bool inside = m.x >= box.x && m.x < box.x + box.w && m.y >= box.y && m.y < box.y + box.h;
    bool on_swatch = m.x >= at.x && m.x < at.x + at.w && m.y >= at.y && m.y < at.y + at.h;
    if (in->mouse_in && ui2d_mouse_pressed(x->u, 0) && !inside && !on_swatch) x->pick_open = false;
    if (ux_key(x, SDLK_ESCAPE, false)) x->pick_open = false;
}

static void ux__toasts(ux *x);
// ---- disabled: what's drawn between these faded and taking no input (still hiding what's under it) ----------------
void ux_disabled_begin(ux *x, bool off) {
    if (x->ndis < 8) { x->dis[x->ndis].alpha = ui2d_set_alpha(x->u, 1); x->dis[x->ndis].inert = ui2d_set_inert(x->u, 0); ui2d_set_alpha(x->u, x->dis[x->ndis].alpha); ui2d_set_inert(x->u, x->dis[x->ndis].inert); x->ndis++; }
    if (off) { ui2d_set_alpha(x->u, x->dis[x->ndis - 1].alpha * 0.45f); ui2d_set_inert(x->u, x->dis[x->ndis - 1].inert + 1); }
}
void ux_disabled_end(ux *x) {
    if (!x->ndis) return;
    x->ndis--;
    ui2d_set_alpha(x->u, x->dis[x->ndis].alpha);
    ui2d_set_inert(x->u, x->dis[x->ndis].inert);
}
bool ux_disabled(const ux *x) { return x->u && ui2d_set_inert(x->u, ui2d_set_inert(x->u, 0)) > 0; }

void ux_end(ux *x) {
    int was_base = x->modal_frame == x->frame ? ui2d_layer_base(x->u, 8) : -1;   // (a window shown: its picker over it)
    ux__picker(x);
    if (was_base >= 0) ui2d_layer_base(x->u, was_base);
    if (x->ntoast) { int wb = ui2d_layer_base(x->u, 8); ux__toasts(x); ui2d_layer_base(x->u, wb); }   // (over everything, windows too)
    if (x->kb_fn && x->kb_seen != x->frame) { x->kb_fn = NULL; x->kb_user = NULL; }   // (its widget not drawn: the keys free)
    x->nkeys = 0;
    x->edit_key = 0;
    if (x->edit_id && !x->edit_seen) x->edit_id = 0;   // (its field's gone: its edit too)
    if (x->nmenu && x->clicked_away && !x->menu_mouse_in) x->nmenu = 0;   // (a click outside the menus: they close)
    int forgot = 0;
    for (int i = 0; i < x->cap; i++) {    // (forgotten: not drawn for a while, nothing changed in it since the save)
        ux__state *s = &x->st[i];
        if (s->id && x->frame - s->seen > 1800 && !s->has_base) { s->id = 0; x->n--; forgot++; }
    }
    if (forgot) {                         // (holes: the rest placed again, so lookups past them still find them)
        int oc = x->cap; ux__state *old = x->st;
        x->st = calloc((size_t)oc, sizeof *x->st); x->n = 0;
        for (int i = 0; i < oc; i++) if (old[i].id) {
            unsigned k = (unsigned)(old[i].id % (uint64_t)oc);
            while (x->st[k].id) k = (k + 1) % (unsigned)oc;
            x->st[k] = old[i]; x->n++;
        }
        free(old);
    }
    x->u = NULL;
}

// ---- layout ------------------------------------------------------------------------------------------------------

ui2d_rect ux_row(ux *x, float h) {
    if (h <= 0) h = x->th.row;
    ui2d_rect r = { x->x0 + x->indent, x->y, x->w - x->indent, h };
    x->y += h + x->th.gap;
    x->last_row = r;
    return r;
}
void ux_space(ux *x, float h) { x->y += h; }
void ux_indent(ux *x, float dx) { x->indent += dx; }

// a scroll bar at area's right (content taller than it): thin, wider hovered; its thumb dragged, or a click on its track
// brings the thumb there (and drags on). *scroll and *to set at once while held. true: held
bool ux_vbar(ux *x, uint64_t id, ui2d_rect area, float content, float *scroll, float *to) {
    if (content <= area.h + 1 || area.h < 24) return false;
    ux__state *s = ux__find(x, id);
    ui2d_rect track = { area.x + area.w - 10, area.y, 10, area.h };
    ui2d_item it = ui2d_interact(x->u, id, track);
    float room = content - area.h, bh = fmaxf(20, area.h * area.h / content), span = area.h - bh;
    float by = area.y + span * SDL_clamp(*scroll / room, 0, 1);
    ui2d_vec2 m = ui2d_mouse(x->u);
    if (it.pressed && it.button == 0) s->open = (m.y >= by && m.y < by + bh) ? m.y - by : bh / 2;   // (where it's held)
    if (it.dragging && it.button == 0 && span > 0) {
        float v = SDL_clamp((m.y - s->open - area.y) / span, 0, 1) * room;
        *scroll = *to = v;
        by = area.y + span * (v / room);
    }
    s->hot = ux__ease(x, s->hot, it.hovered || it.dragging ? 1 : 0, 24);
    float w = 3 + 3 * s->hot;
    ui2d_color c = ux__c(x, UX_TEXT);
    c.a = (uint8_t)(50 + 70 * s->hot + (it.dragging ? 40 : 0));
    ui2d_rect thumb = { roundf(area.x + area.w - w - 1), roundf(by + 1), roundf(w), roundf(bh - 2) };   // (on whole pixels: thin, a rounded fill's edges crossed: a brighter line)
    if (thumb.w >= 5) ui2d_rect_fill(x->u, thumb, thumb.w / 2, c);
    else ui2d_rect_fill_v(x->u, thumb, c, c);   // (thin: two plain triangles, no edge smoothing: its edges' fringes crossed, on some GPUs, made a brighter line)
    return it.dragging;
}

void ux_scroll_begin(ux *x, const char *id, ui2d_rect area) {
    if (x->nscrolls >= 4) return;
    uint64_t sid = ux_id(x, id);
    ux__state *s = ux__find(x, sid);
    const ui2d_input *in = ui2d_get_input(x->u);
    ui2d_vec2 m = ui2d_mouse(x->u);
    bool over = in->mouse_in && m.x >= area.x && m.x < area.x + area.w && m.y >= area.y && m.y < area.y + area.h;
    if (over && in->wheel_y != 0 && !x->nmenu) s->scroll_to -= in->wheel_y * x->th.row * 3;
    float most = s->h - area.h;           // (as far as its content goes, last frame)
    if (s->scroll_to > most) s->scroll_to = most;
    if (s->scroll_to < 0) s->scroll_to = 0;
    if (s->scroll > (most > 0 ? most : 0)) s->scroll = most > 0 ? most : 0;
    s->scroll = ux__ease(x, s->scroll, s->scroll_to, 18);
    if (fabsf(s->scroll - s->scroll_to) < 0.25f) s->scroll = s->scroll_to;
    ui2d_push_clip(x->u, area);
    x->scrolls[x->nscrolls++] = (ux__scroll){ sid, area, x->y, x->w };
    x->y = area.y - roundf(s->scroll);
    float right = area.x + area.w - 12;   // (taller than it, last frame: the rows clear of its bar, so what's at their right end takes clicks)
    if (s->h > area.h + 1 && x->x0 + x->w > right) x->w = fmaxf(20, right - x->x0);
}
float ux_scroll_get(ux *x, const char *id, float *most) {
    ux__state *s = ux__find(x, ux_id(x, id));
    if (most) *most = s->h;               // (its content's height, last frame)
    return s->scroll_to;
}
void ux_scroll_set(ux *x, const char *id, float y, bool now) {
    ux__state *s = ux__find(x, ux_id(x, id));
    s->scroll_to = y;
    if (now) s->scroll = y;
}
void ux_scroll_end(ux *x) {
    if (!x->nscrolls) return;
    ux__scroll *sc = &x->scrolls[--x->nscrolls];
    ux__state *s = ux__find(x, sc->id);
    s->h = x->y + roundf(s->scroll) - sc->area.y;
    ux_vbar(x, ux__mix(sc->id, 0x5c), sc->area, s->h, &s->scroll, &s->scroll_to);   // (a bar: where the view is in it)
    ui2d_pop_clip(x->u);
    x->y = sc->area.y + sc->area.h;
    x->w = sc->w;
}

// ---- text --------------------------------------------------------------------------------------------------------

void ux_text_in(ux *x, ui2d_rect r, const char *text, ux_face face, float size, ui2d_color c, int align) {
    const ui2d_font *f = ux__font(x, face, size);
    if (!f || !text) return;
    int len = (int)strlen(text);
    ui2d_vec2 sz = ui2d_text_size(f, size, text, len);
    char cut[512];
    bool mid = align == -2 || align == 2;
    if (mid) align = align < 0 ? -1 : 0;
    if (sz.x > r.w && r.w > 0 && mid) {   // (too long, a path: its start, "...", and its end: the name kept)
        float dots = ui2d_text_size(f, size, "...", 3).x, room = r.w - dots;
        int tail = len, head = 0;
        while (tail > 0) { int p = ux__utf8_prev(text, tail); if (ui2d_text_size(f, size, text + p, len - p).x > room * 0.65f) break; tail = p; }
        float tw = ui2d_text_size(f, size, text + tail, len - tail).x;
        while (head < tail) { int n = ux__utf8_next(text, head); if (ui2d_text_size(f, size, text, n).x + tw > room) break; head = n; }
        snprintf(cut, sizeof cut, "%.*s...%s", head, text, text + tail);
        text = cut; len = (int)strlen(cut);
        sz = ui2d_text_size(f, size, text, len);
    } else if (sz.x > r.w && r.w > 0) {  // (too long: as much as fits, then "...")
        float dots = ui2d_text_size(f, size, "...", 3).x;
        int keep = len;
        while (keep > 0 && ui2d_text_size(f, size, text, keep).x + dots > r.w) keep = ux__utf8_prev(text, keep);
        snprintf(cut, sizeof cut, "%.*s...", keep, text);
        text = cut; len = (int)strlen(cut);
        sz = ui2d_text_size(f, size, text, len);
    }
    float tx = align < 0 ? r.x : align > 0 ? r.x + r.w - sz.x : r.x + (r.w - sz.x) / 2;
    float ty = r.y + (r.h - f->line * size / f->px) / 2;
    float k = ui2d_scale(x->u);           // (on whole pixels of the screen: glyphs sharp, not filtered between two)
    if (k <= 0) k = 1;
    ui2d_text(x->u, f, (ui2d_vec2){ roundf(tx * k) / k, roundf(ty * k) / k }, size, c, text, len);
}
// numbers with figures of one width (tabular): each digit in a cell as wide as the widest digit, + and - one cell
// too, the rest as they are; a value that changes doesn't wobble
static float ux__num_cell(const ui2d_font *f, float size, char ch) {
    if (ch >= '0' && ch <= '9') { float w = 0; for (char d = '0'; d <= '9'; d++) w = fmaxf(w, ui2d_text_size(f, size, &d, 1).x); return w; }
    if (ch == '+' || ch == '-') return fmaxf(ui2d_text_size(f, size, "+", 1).x, ui2d_text_size(f, size, "-", 1).x);
    return -1;
}
float ux_text_num_w(ux *x, ux_face face, float size, const char *text) {
    const ui2d_font *f = ux__font(x, face, size);
    if (!f || !text) return 0;
    float w = 0, dw = ux__num_cell(f, size, '0'), pw = ux__num_cell(f, size, '+');
    for (const char *p = text; *p;) {
        if (*p >= '0' && *p <= '9') { w += dw; p++; }
        else if (*p == '+' || *p == '-') { w += pw; p++; }
        else { int n = ux__utf8_next(p, 0); w += ui2d_text_size(f, size, p, n).x; p += n; }
    }
    return w;
}
void ux_text_num(ux *x, ui2d_rect r, const char *text, ux_face face, float size, ui2d_color c, int align) {
    const ui2d_font *f = ux__font(x, face, size);
    if (!f || !text) return;
    float tw = ux_text_num_w(x, face, size, text), dw = ux__num_cell(f, size, '0'), pw = ux__num_cell(f, size, '+');
    float tx = align < 0 ? r.x : align > 0 ? r.x + r.w - tw : r.x + (r.w - tw) / 2;
    float ty = r.y + (r.h - f->line * size / f->px) / 2;
    float k = ui2d_scale(x->u);
    if (k <= 0) k = 1;
    ty = roundf(ty * k) / k;
    for (const char *p = text; *p;) {
        int n = (*p >= '0' && *p <= '9') || *p == '+' || *p == '-' ? 1 : ux__utf8_next(p, 0);
        float gw = ui2d_text_size(f, size, p, n).x, cell = n == 1 && *p >= '0' && *p <= '9' ? dw : n == 1 && (*p == '+' || *p == '-') ? pw : gw;
        float gx = tx + (cell - gw) / 2;   // (a figure: in its cell's middle)
        ui2d_text(x->u, f, (ui2d_vec2){ roundf(gx * k) / k, ty }, size, c, p, n);
        tx += cell; p += n;
    }
}
// a column of rows in r (ux_row, the props, groups...), the cursor at its top; ux_column_end: back to where it was
void ux_column_begin(ux *x, ui2d_rect r) {
    if (x->ncols < 16) { x->cols[x->ncols] = (ux__col){ x->x0, x->w, x->y, x->indent }; x->ncols++; }
    x->x0 = r.x; x->w = r.w; x->y = r.y; x->indent = 0;
}
float ux_column_end(ux *x) {          // -> how far down it went
    float used = x->y;
    if (x->ncols > 0) { x->ncols--; ux__col c = x->cols[x->ncols]; x->x0 = c.x0; x->w = c.w; x->y = c.y; x->indent = c.indent; }
    return used;
}
ui2d_rect ux_area(const ux *x) { return (ui2d_rect){ x->x0, x->y, x->w, x->area.y + x->area.h - x->y }; }   // (the column's rest)
float ux_cursor(const ux *x) { return x->y; }
// a piece cut off a side of *r (0 left, 1 right, 2 top, 3 bottom), size wide or high, gap between: what's left in *r
ui2d_rect ux_cut(ui2d_rect *r, int side, float size, float gap) {
    ui2d_rect o = *r;
    switch (side) {
    case 0: size = fminf(size, r->w); o.w = size; r->x += size + gap; r->w -= size + gap; break;
    case 1: size = fminf(size, r->w); o.x = r->x + r->w - size; o.w = size; r->w -= size + gap; break;
    case 2: size = fminf(size, r->h); o.h = size; r->y += size + gap; r->h -= size + gap; break;
    default: size = fminf(size, r->h); o.y = r->y + r->h - size; o.h = size; r->h -= size + gap; break;
    }
    if (r->w < 0) r->w = 0;
    if (r->h < 0) r->h = 0;
    return o;
}
// r clicked (pressed and let go in it, the left button): true; hovered: *hover
bool ux_click(ux *x, ui2d_rect r, const char *id, bool *hover) {
    ui2d_item it = ui2d_interact(x->u, ux_id(x, id), r);
    if (hover) *hover = it.hovered;
    return it.clicked && it.button == 0;
}
int ux_mods(const ux *x) {               // held now: 1 Ctrl (or Cmd), 2 Shift, 4 Alt
    (void)x;
    SDL_Keymod m = SDL_GetModState();
    return ((m & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) ? 1 : 0) | ((m & SDL_KMOD_SHIFT) ? 2 : 0) | ((m & SDL_KMOD_ALT) ? 4 : 0);
}
bool ux_mouse_down(const ux *x, int button) { const ui2d_input *in = ui2d_get_input(x->u); return button >= 0 && button < 3 && in->down[button]; }
ui2d_vec2 ux_mouse(const ux *x) { return ui2d_mouse(x->u); }
float ux_text_w(ux *x, ux_face face, float size, const char *text) {
    const ui2d_font *f = ux__font(x, face, size);
    return f && text ? ui2d_text_size(f, size, text, (int)strlen(text)).x : 0;
}
bool ux_key(ux *x, SDL_Keycode key, bool ctrl) {
    for (int i = 0; i < x->nkeys; i++)
        if (x->keys[i].key == key && ((x->keys[i].mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0) == ctrl) return true;
    return false;
}
bool ux_mouse_over(ux *x, ui2d_rect r) {
    const ui2d_input *in = ui2d_get_input(x->u);
    ui2d_vec2 m = ui2d_mouse(x->u);
    return in->mouse_in && m.x >= r.x && m.x < r.x + r.w && m.y >= r.y && m.y < r.y + r.h;
}
void ux_text(ux *x, const char *text, ux_face face, float size, ux_token color) {
    if (size <= 0) size = x->th.text;
    ux_text_in(x, ux_row(x, 0), text, face, size, ux__c(x, color), -1);
}
static void ux__icon(ux *x, ui2d_rect r, const char *icon, float size, ui2d_color c) { ux_text_in(x, r, icon, UX_ICONS, size, c, 0); }

// ---- buttons -----------------------------------------------------------------------------------------------------

static ui2d_item ux__interact(ux *x, uint64_t id, ui2d_rect r, ux__state **sp) {
    ui2d_item it = ui2d_interact(x->u, id, r);
    ux__state *s = ux__find(x, id);
    s->hot = ux__ease(x, s->hot, it.hovered || it.dragging ? 1 : 0, 16);
    if (sp) *sp = s;
    return it;
}

bool ux_icon_button(ux *x, ui2d_rect r, const char *id, const char *icon, ux_token color) {
    ux__state *s;
    ui2d_item it = ux__interact(x, ux_id(x, id), r, &s);
    if (s->hot > 0.01f) ui2d_rect_fill(x->u, r, x->th.radius, ux__mixc((ui2d_color){ 255, 255, 255, 0 }, ux__c(x, UX_HOVER), s->hot * 2));
    ux__icon(x, r, icon, fminf(r.h - 6, 14), ux__mixc(ux__c(x, color), ux__c(x, UX_TEXT), s->hot));
    return it.clicked && it.button == 0;
}

bool ux_button(ux *x, const char *label) {
    ui2d_rect r = ux_row(x, 0);
    ux__state *s;
    ui2d_item it = ux__interact(x, ux_id(x, label), r, &s);
    ui2d_color bg = ux__mixc(ux__c(x, UX_RAISED), (ui2d_color){ 255, 255, 255, 255 }, 0.06f * s->hot + (it.dragging ? 0.05f : 0));
    ui2d_rect_fill(x->u, r, x->th.radius, bg);
    ui2d_rect_stroke(x->u, r, x->th.radius, 1, ux__c(x, UX_BORDER_SUBTLE));
    ux_text_in(x, r, label, UX_MEDIUM, x->th.text, ux__c(x, UX_TEXT), 0);
    return it.clicked && it.button == 0;
}

// a button where asked: its icon, its label (or none), a tint; primary: filled with the accent; disabled: dim, not clicked
float ux_button_w(ux *x, const char *icon, const char *label) {
    float w = (label && *label ? ux_text_w(x, UX_MEDIUM, x->th.text_sm, label) + 16 : 8) + (icon ? 18 : 0);
    return icon && !(label && *label) ? x->th.row : w;
}
void ux_set_mouse_look(ux *x, int cursor) { x->cursor = cursor; }
int ux_mouse_look(const ux *x) { return x->cursor; }
bool ux_link(ux *x, ui2d_rect r, const char *id, const char *label) {   // a hyperlink: a button seen as words
    ux__state *s;
    ui2d_item it = ux__interact(x, ux_id(x, id), r, &s);
    ui2d_color c = ux__mixc(ux__c(x, UX_ACCENT), (ui2d_color){ 255, 255, 255, 255 }, s->hot * 0.3f);
    float tw = fminf(ux_text_w(x, UX_REGULAR, x->th.text, label), r.w);
    ux_text_in(x, r, label, UX_REGULAR, x->th.text, c, -1);
    if (s->hot > 0.05f) ui2d_rect_fill(x->u, (ui2d_rect){ r.x, roundf(r.y + r.h / 2 + x->th.text * 0.55f), tw, 1 }, 0, (ui2d_color){ c.r, c.g, c.b, (uint8_t)(255 * s->hot) });
    if (it.hovered) x->cursor = UX_CURSOR_HAND;
    return it.clicked && it.button == 0;
}
bool ux_button_in(ux *x, ui2d_rect r, const char *id, const char *icon, const char *label, ux_token tint, bool primary, bool enabled) {
    ux__state *s;
    ui2d_item it = ux__interact(x, ux_id(x, id), r, &s);
    float hot = enabled ? s->hot : 0;
    ui2d_color bg = primary ? ux__c(x, UX_ACCENT) : ux__c(x, UX_RAISED);
    bg = ux__mixc(bg, (ui2d_color){ 255, 255, 255, 255 }, 0.07f * hot + (enabled && it.dragging ? 0.05f : 0));
    if (!enabled) bg = ux__mixc(bg, ux__c(x, UX_BG), 0.5f);
    ui2d_rect_fill(x->u, r, x->th.radius, bg);
    if (!primary) ui2d_rect_stroke(x->u, r, x->th.radius, 1, ux__c(x, UX_BORDER_SUBTLE));
    ui2d_color fg = primary ? ux__c(x, UX_ACCENT_FG) : tint == UX_TEXT ? ux__c(x, UX_TEXT) : ux__mixc(ux__c(x, tint), ux__c(x, UX_TEXT), 0.15f * hot);
    if (!enabled) fg = ux__mixc(fg, ux__c(x, UX_BG), 0.55f);
    float lx = r.x + 8;
    bool has_label = label && *label;
    if (icon) { ux__icon(x, has_label ? (ui2d_rect){ lx - 2, r.y, 16, r.h } : r, icon, 13, fg); lx += 18; }
    if (has_label) ux_text_in(x, (ui2d_rect){ lx, r.y, r.x + r.w - lx - 6, r.h }, label, UX_MEDIUM, x->th.text_sm, fg, -1);
    return enabled && it.clicked && it.button == 0;
}
// a tip by the mouse, over everything, when r has been hovered a moment
// a bar of icons that say their names: each a square with its icon; the mouse over one, it opens to its right to hold
// its name (its padding, its text), the name fading in as it opens, both done in UX__TOOL_MS. An icon never moves under
// the mouse: it's at its button's left, open or not, and while the mouse is in the bar those on its left stay as open as
// they are (closing would pull it away); out of the bar, all close. On: the accent on the icon, as a checkbox's mark
#define UX__TOOL_MS 160.0f                // (open and close)
#define UX__TOOL_WAIT 0.06f               // (over it this long first: a mouse just crossing the bar opens nothing)
void ux_tools_begin(ux *x, const char *id, ui2d_vec2 at) {   // at: its left top; a row high
    uint64_t bid = ux_id(x, id);
    ux__state *s = ux__find(x, bid);
    if (s->shown != x->frame - 1) { s->h = 0; s->scroll = 0; }   // (fresh: closed)
    x->tb.fresh = s->shown != x->frame - 1;
    s->shown = x->frame;
    float h = x->th.row, w = s->h;        // (as wide as last frame's)
    x->tb.id = bid; x->tb.x0 = at.x; x->tb.x = at.x + 4; x->tb.y = at.y + 2; x->tb.h = h; x->tb.k = 0; x->tb.tip = NULL;
    x->tb.in = ux_mouse_over(x, (ui2d_rect){ at.x, at.y, w, h + 4 });
    x->tb.over = (int)s->scroll - 1;      // (the one under the mouse last frame, or the last that was: -1 none)
    x->tb.now_over = -1;
    if (w > 0) ui2d_rect_fill(x->u, (ui2d_rect){ at.x, at.y, w, h + 4 }, x->th.radius + 3, (ui2d_color){ 14, 16, 22, 200 });
}
void ux_tools_gap(ux *x, float w) { x->tb.x += w; }
bool ux_tool(ux *x, const char *icon, const char *value, const char *name, bool on, const char *tip) {   // value: a few letters always shown after it (a step: "15"), or NULL
    int k = x->tb.k++;
    ux__state *s = ux__find(x, ux__mix(x->tb.id, (uint64_t)k + 1));
    if (x->tb.fresh) s->open = s->hot = s->scroll = 0;
    float h = x->tb.h, ts = x->th.text_sm;
    bool val = value && *value;
    float vw = val ? ux_text_w(x, UX_MEDIUM, ts, value) + 6 : 0, nw = ux_text_w(x, UX_MEDIUM, ts, name) + 8;
    float e = s->open * s->open * (3 - 2 * s->open);   // (s->open runs evenly to its end; eased at both)
    ui2d_rect r = { x->tb.x, x->tb.y, h + vw + nw * e, h };
    ux__state *hs;
    ui2d_item it = ux__interact(x, ux__mix(x->tb.id, (uint64_t)k + 1), r, &hs);
    bool over = ux_mouse_over(x, r);
    if (over) x->tb.now_over = k;
    s = hs;
    s->scroll = over ? s->scroll + x->dt : 0;
    float step = x->th.motion > 0 ? x->dt * 1000 / (UX__TOOL_MS * x->th.motion) : 1;
    if (over && (s->scroll > UX__TOOL_WAIT || s->open > 0)) s->open = fminf(1, s->open + step);
    else if (!over && !(x->tb.in && k < x->tb.over)) s->open = fmaxf(0, s->open - step);
    e = s->open * s->open * (3 - 2 * s->open);
    r.w = h + vw + nw * e;
    ui2d_color wash = ux__c(x, UX_TEXT);
    wash.a = (uint8_t)(20 * s->hot);
    if (s->hot > 0.02f) ui2d_rect_fill(x->u, r, x->th.radius, wash);
    ui2d_color fg = on ? ux__c(x, UX_ACCENT) : ux__mixc(ux__c(x, UX_TEXT2), ux__c(x, UX_TEXT), s->hot);
    ux__icon(x, (ui2d_rect){ r.x, r.y, h, h }, icon, 13, fg);   // (its square: never moved)
    float tx = r.x + h;
    if (val) { ux_text_in(x, (ui2d_rect){ tx - 1, r.y, vw + 4, h }, value, UX_MEDIUM, ts, fg, -1); tx += vw; }
    if (e > 0.01f) {
        ui2d_color c = fg;
        c.a = (uint8_t)(c.a * e);
        ui2d_push_clip(x->u, r);
        ux_text_in(x, (ui2d_rect){ tx - 1, r.y, nw + 4, h }, name, UX_MEDIUM, ts, c, -1);
        ui2d_pop_clip(x->u);
    }
    if (over && tip) { x->tb.tip = tip; x->tb.tip_r = r; }
    x->tb.last = r;
    x->tb.x += r.w + 2;
    return it.clicked && it.button == 0;
}
#undef UX__TOOL_MS
#undef UX__TOOL_WAIT
ui2d_rect ux_tool_rect(const ux *x) { return x->tb.last; }   // (the last one's: a wheel over it)
float ux_tools_end(ux *x) {               // -> the bar's width
    ux__state *s = ux__find(x, x->tb.id);
    s->h = x->tb.x - 2 + 4 - x->tb.x0;
    s->scroll = (float)((x->tb.now_over >= 0 ? x->tb.now_over : x->tb.in ? x->tb.over : -1) + 1);
    if (x->tb.tip) { char id[40]; snprintf(id, sizeof id, "tool_tip_%p", (const void *)x->tb.tip); ux_tip(x, x->tb.tip_r, id, x->tb.tip); }
    return s->h;
}

void ux_tip(ux *x, ui2d_rect r, const char *id, const char *text) {
    ux__state *s = ux__find(x, ux_id(x, id));
    bool over = ux_mouse_over(x, r) && !ui2d_get_input(x->u)->down[0];
    if (!over) { s->scroll = 0; return; }
    if (s->scroll == 0) s->scroll = (float)x->now;
    if (x->now - s->scroll < 0.6 || !text || !*text) return;
    ui2d_vec2 m = ui2d_mouse(x->u);
    float w = fminf(ux_text_w(x, UX_REGULAR, x->th.text_sm, text) + 16, 420), h = x->th.row;
    ui2d_rect tr = { m.x + 12, m.y + 18, w, h };
    if (tr.x + tr.w > x->area.x + x->area.w) tr.x = x->area.x + x->area.w - tr.w;
    if (tr.y + tr.h > x->area.y + x->area.h) tr.y = m.y - h - 6;
    ui2d_layer(x->u, 7);                  // (with the menus: on top; called outside any clip of a scroll)
    ui2d_push_clip(x->u, x->area);
    ui2d_rect_fill(x->u, tr, x->th.radius, ux__c(x, UX_RAISED));
    ui2d_rect_stroke(x->u, tr, x->th.radius, 1, ux__c(x, UX_BORDER));
    ux_text_in(x, (ui2d_rect){ tr.x + 8, tr.y, tr.w - 14, tr.h }, text, UX_REGULAR, x->th.text_sm, ux__c(x, UX_TEXT), -1);
    ui2d_pop_clip(x->u);
    ui2d_layer(x->u, 0);
}

// ---- groups ------------------------------------------------------------------------------------------------------

bool ux_group_begin(ux *x, const char *title, bool *open) {
    uint64_t id = ux_id(x, title);
    ui2d_rect r = ux_row(x, x->th.row + 2);
    ux__state *s = ux__find(x, id);
    if (s->born == x->now && *open) s->open = 1;   // (first seen open: open, no animation)
    ui2d_item it = ux__interact(x, id, r, &s);
    if (it.clicked && it.button == 0) *open = !*open;
    s->open = ux__ease(x, s->open, *open ? 1 : 0, 14);
    if (fabsf(s->open - (*open ? 1 : 0)) < 0.002f) s->open = *open ? 1 : 0;
    ui2d_rect_fill(x->u, r, x->th.radius, ux__mixc(ux__c(x, UX_RAISED), (ui2d_color){ 255, 255, 255, 255 }, 0.04f * s->hot));
    ui2d_rect ic = { r.x + 4, r.y, 14, r.h };
    ux__icon(x, ic, s->open > 0.5f ? UX_ICON_CHEVRON_DOWN : UX_ICON_CHEVRON_RIGHT, 12, ux__c(x, UX_TEXT2));
    ux_text_in(x, (ui2d_rect){ r.x + 22, r.y, r.w - 26, r.h }, title, UX_HEAD, x->th.text, ux__c(x, UX_TEXT), -1);
    if (s->open <= 0 || x->ngroups >= 8) { x->y += x->th.gap * 2; return false; }   // (folded: nothing under it, no ux_group_end)
    ux__group *g = &x->groups[x->ngroups++];
    g->id = id; g->y0 = x->y; g->open = true;
    if (s->open > 0 && s->open < 1) {     // (opening or closing: what's under it, clipped to the part shown)
        ui2d_push_clip(x->u, (ui2d_rect){ x->area.x, x->y, x->area.w, s->h * s->open });
        g->clipped = true;
    } else g->clipped = false;
    ux_push_id(x, title);
    return s->open > 0;
}
void ux_group_end(ux *x) {
    if (!x->ngroups) return;
    ux__group *g = &x->groups[--x->ngroups];
    ux_pop_id(x);
    ux__state *s = ux__find(x, g->id);
    s->h = x->y - g->y0;                  // (its content's height, for the animation)
    if (g->clipped) ui2d_pop_clip(x->u);
    x->y = g->y0 + s->h * s->open;
    x->y += x->th.gap * 2;
}

// ---- properties --------------------------------------------------------------------------------------------------

// a property's row: its label, its field's rect; changed since the save (by its base): the bar, the revert arrow
typedef struct ux__prop { ui2d_rect row, field; uint64_t id; ux__state *s; bool dirty; bool revert; } ux__prop;

static bool ux__same(const ux__val *a, const ux__val *b) {
    if (a->kind != b->kind) return false;
    if (a->kind >= 5) return !strcmp(a->s, b->s);
    for (int i = 0; i < a->kind; i++) if (a->n[i] != b->n[i]) return false;
    return true;
}
static ux__prop ux__prop_begin(ux *x, const char *label, const ux__val *now) {
    ux__prop p;
    memset(&p, 0, sizeof p);
    p.row = ux_row(x, 0);
    p.id = ux_id(x, label);
    p.s = ux__find(x, p.id);
    if (!p.s->has_base || p.s->epoch != x->epoch || now->kind == 6) { p.s->base = *now; p.s->has_base = true; p.s->epoch = x->epoch; }
    p.dirty = !ux__same(&p.s->base, now);
    float lw = fmaxf(56, fminf(p.row.w * x->th.label, 200)), rv = 18, tw = x->nptools * 20.0f;
    ui2d_rect lr = { p.row.x + 8, p.row.y, lw - 12 - tw, p.row.h };
    ux_text_in(x, lr, label, p.dirty ? UX_MEDIUM : UX_REGULAR, x->th.text,
               p.dirty ? ux__c(x, UX_TEXT) : ux__mixc(ux__c(x, UX_TEXT2), ux__c(x, UX_TEXT), 0.35f), -1);
    for (int i = 0; i < x->nptools; i++) {   // (its tools: icons at the end of its label, before its field; a tooltip each)
        ui2d_rect tr = { p.row.x + lw - 4 - tw + i * 20.0f, p.row.y + 1, 20, p.row.h - 2 };
        ux__state *ts = ux__find(x, x->ptools[i].id);
        ui2d_item it = ux__interact(x, x->ptools[i].id, tr, &ts);
        if (it.hovered) ui2d_rect_fill(x->u, tr, x->th.radius, ux__mixc(ux__c(x, UX_RAISED), (ui2d_color){ 255, 255, 255, 255 }, 0.08f));
        ux__icon(x, tr, x->ptools[i].icon, 13, it.hovered ? ux__c(x, UX_TEXT) : ux__c(x, UX_TEXT2));
        if (it.clicked && it.button == 0) ts->hit = true;
        ux_tip(x, tr, x->ptools[i].tip, x->ptools[i].tip);
    }
    x->nptools = 0;
    {                                     // (its label hovered: its tooltip; none given, the label itself when it doesn't fit)
        char tipid[300];
        SDL_snprintf(tipid, sizeof tipid, "%s#tip", label);
        const char *tip = x->prop_tip[0] ? x->prop_tip : ux_text_w(x, UX_REGULAR, x->th.text, label) > lr.w ? label : NULL;
        if (tip) ux_tip(x, lr, tipid, tip);
        x->prop_tip[0] = 0;
    }
    if (p.dirty) ui2d_rect_fill(x->u, (ui2d_rect){ p.row.x + 1, p.row.y + 3, 2, p.row.h - 6 }, 1, ux__c(x, UX_DIRTY));   // (changed since the save)
    p.field = (ui2d_rect){ p.row.x + lw, p.row.y + 1, p.row.w - lw - rv - 2, p.row.h - 2 };
    ui2d_rect ar = { p.row.x + p.row.w - rv, p.row.y + 2, rv, p.row.h - 4 };
    if (p.dirty) {                        // (the arrow: the saved value back)
        ux_push_id(x, label);
        p.revert = ux_icon_button(x, ar, "revert", UX_ICON_UNDO, UX_TEXT3);
        ux_pop_id(x);
    }
    return p;
}
void ux_prop_tip(ux *x, const char *tip) { SDL_strlcpy(x->prop_tip, tip ? tip : "", sizeof x->prop_tip); }
bool ux_prop_tool(ux *x, const char *icon, const char *tip) {
    if (x->nptools >= 4) return false;
    uint64_t id = ux_id(x, tip ? tip : icon);
    x->ptools[x->nptools].icon = icon;
    SDL_strlcpy(x->ptools[x->nptools].tip, tip ? tip : "", sizeof x->ptools[0].tip);
    x->ptools[x->nptools++].id = id;
    ux__state *s = ux__find(x, id);
    bool hit = s->hit;                    // (clicked when the row was drawn: told now, a frame on)
    s->hit = false;
    return hit;
}
ui2d_rect ux_prop_field(ux *x, const char *label) {   // a property's row of one's own: its label as theirs, its field's rect (what's in it: the caller's)
    ux__val none = { 5, { 0 }, "" };
    return ux__prop_begin(x, label, &none).field;
}
static void ux__field_bg(ux *x, ui2d_rect r, float hot, bool focus, ui2d_color *bar) {
    ui2d_rect_fill(x->u, r, x->th.radius, ux__mixc(ux__c(x, UX_FIELD), (ui2d_color){ 255, 255, 255, 255 }, 0.035f * hot));
    if (focus) ui2d_rect_stroke(x->u, r, x->th.radius, 1, ux__c(x, UX_FOCUS));
    else ui2d_rect_stroke(x->u, r, x->th.radius, 1, ux__mixc(ux__c(x, UX_BORDER_SUBTLE), ux__c(x, UX_BORDER), hot));
    if (bar) ui2d_rect_fill(x->u, (ui2d_rect){ r.x, r.y + 2, 2, r.h - 4 }, 1, *bar);   // (an axis: its colour)
}

// the text being edited: drawn in r, the caret and the selection; a click in it places the caret
static void ux__edit_draw(ux *x, ui2d_rect r, ux_face face) {
    const ui2d_font *f = ux__font(x, face, x->th.text);
    if (!f) return;
    float size = x->th.text, k = ui2d_scale(x->u) > 0 ? ui2d_scale(x->u) : 1;
    float tx = roundf((r.x + 6) * k) / k, ty = roundf((r.y + (r.h - f->line * size / f->px) / 2) * k) / k;
    ui2d_vec2 m = ui2d_mouse(x->u);
    if (ui2d_mouse_pressed(x->u, 0) && m.x >= r.x && m.x < r.x + r.w && m.y >= r.y && m.y < r.y + r.h && !x->edit_started) {
        int best = 0; float bd = 1e9f;    // (the nearest place between characters)
        for (int i = 0;; i = ux__utf8_next(x->edit, i)) {
            float d = fabsf(tx + ui2d_text_size(f, size, x->edit, i).x - m.x);
            if (d < bd) { bd = d; best = i; }
            if (!x->edit[i]) break;
        }
        x->caret = x->anchor = best;
    }
    x->edit_started = false;
    float ca = tx + ui2d_text_size(f, size, x->edit, x->caret).x, an = tx + ui2d_text_size(f, size, x->edit, x->anchor).x;
    if (x->caret != x->anchor) ui2d_rect_fill(x->u, (ui2d_rect){ fminf(ca, an), r.y + 3, fabsf(ca - an), r.h - 6 }, 2, ux__c(x, UX_ACCENT_SUBTLE));
    ui2d_text(x->u, f, (ui2d_vec2){ roundf(tx), roundf(ty) }, size, ux__c(x, UX_TEXT), x->edit, -1);
    if (fmod(x->now, 1.0) < 0.6) ui2d_rect_fill(x->u, (ui2d_rect){ roundf(ca), r.y + 4, 1, r.h - 8 }, 0, ux__c(x, UX_TEXT));
}
static void ux__edit_open(ux *x, uint64_t id, const char *text) {
    x->edit_id = id;
    snprintf(x->edit, sizeof x->edit, "%s", text);
    x->anchor = 0; x->caret = (int)strlen(x->edit);   // (all of it chosen: typing replaces it)
    x->edit_commit = x->edit_cancel = false;
    x->edit_chord = 0;
    x->edit_started = true;
    x->edit_seen = true;                  // (opened this frame: drawn editing from the next)
    SDL_StartTextInput(SDL_GetKeyboardFocus());   // (typed text: SDL's text events)
}
// a field being edited this frame: drawn; -> 1 commit (Enter, Tab, a click elsewhere), -1 cancel (Escape), 0 on
static int ux__edit_field_ex(ux *x, uint64_t id, ui2d_rect r, ux_face face, bool bg) {
    if (x->edit_id != id) return 0;
    x->edit_seen = true;
    ui2d_vec2 mm = ui2d_mouse(x->u);
    if (mm.x >= r.x && mm.x < r.x + r.w && mm.y >= r.y && mm.y < r.y + r.h) x->cursor = UX_CURSOR_TEXT;
    if (bg) ux__field_bg(x, r, 1, true, NULL);
    ui2d_push_clip(x->u, r);
    ux__edit_draw(x, r, face);
    ui2d_pop_clip(x->u);
    ui2d_vec2 m = ui2d_mouse(x->u);
    bool away = x->clicked_away && !(m.x >= r.x && m.x < r.x + r.w && m.y >= r.y && m.y < r.y + r.h);
    if (x->edit_cancel) { x->edit_id = 0; return -1; }
    if (x->edit_commit || away) { x->edit_id = 0; return 1; }
    return 0;
}
static int ux__edit_field(ux *x, uint64_t id, ui2d_rect r, ux_face face) { return ux__edit_field_ex(x, id, r, face, true); }

// a number: dragged sideways to change it (Shift: ten times, Ctrl: a tenth), clicked (or double-clicked) to type it
static bool ux__number_r(ux *x, uint64_t id, ui2d_rect r, double *v, bool integer, ui2d_color *bar, double lo, double hi);
static double ux__num_step;               // (ux_prop_num's: a point's worth of a drag; 0: the default)
static bool ux__num_clamp;                // (ux_prop_num's: lo..hi clamped, no fill)
static unsigned ux__menu_ages;           // (menus opened so far: the newest takes the keys)
static bool ux__num_fill;                // (a slider: its fill shown, clamped and stepped)
static bool ux__number(ux *x, uint64_t id, ui2d_rect r, double *v, bool integer, ui2d_color *bar) { return ux__number_r(x, id, r, v, integer, bar, 0, 0); }

// a number typed as an expression: + - * / % ^ (power), ( ), unary -, numbers (1.5, .5, 1e3, 0x1F), pi, e, and
// sqrt abs floor ceil round sin cos tan min max (in degrees for the trigonometry): "0-1*2+3" is 1. false: not one
typedef struct { const char *p; bool bad; } ux__ev;
static double ux__ev_sum(ux__ev *v);
static void ux__ev_ws(ux__ev *v) { while (*v->p == ' ' || *v->p == '\t') v->p++; }
static double ux__ev_atom(ux__ev *v) {
    ux__ev_ws(v);
    const char *p = v->p;
    if (*p == '(') { v->p++; double d = ux__ev_sum(v); ux__ev_ws(v); if (*v->p == ')') v->p++; else v->bad = true; return d; }
    if (*p == '-' || *p == '+') { v->p++; double d = ux__ev_atom(v); return *p == '-' ? -d : d; }
    if ((*p >= '0' && *p <= '9') || *p == '.') {
        char *end;
        double d = (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) ? (double)SDL_strtoull(p, &end, 16) : SDL_strtod(p, &end);
        if (end == p) { v->bad = true; return 0; }
        v->p = end;
        return d;
    }
    if (SDL_isalpha((unsigned char)*p)) {
        char name[16]; int n = 0;
        while (SDL_isalpha((unsigned char)*v->p) && n < 15) name[n++] = (char)SDL_tolower((unsigned char)*v->p++);
        name[n] = 0;
        if (!strcmp(name, "pi")) return 3.14159265358979323846;
        if (!strcmp(name, "e")) return 2.71828182845904523536;
        ux__ev_ws(v);
        if (*v->p != '(') { v->bad = true; return 0; }
        v->p++;
        double a = ux__ev_sum(v), b = 0;
        ux__ev_ws(v);
        if (*v->p == ',') { v->p++; b = ux__ev_sum(v); ux__ev_ws(v); }
        if (*v->p == ')') v->p++; else v->bad = true;
        double rad = a * 3.14159265358979323846 / 180;
        if (!strcmp(name, "sqrt")) return sqrt(a);
        if (!strcmp(name, "abs")) return fabs(a);
        if (!strcmp(name, "floor")) return floor(a);
        if (!strcmp(name, "ceil")) return ceil(a);
        if (!strcmp(name, "round")) return round(a);
        if (!strcmp(name, "sin")) return sin(rad);
        if (!strcmp(name, "cos")) return cos(rad);
        if (!strcmp(name, "tan")) return tan(rad);
        if (!strcmp(name, "min")) return a < b ? a : b;
        if (!strcmp(name, "max")) return a > b ? a : b;
        v->bad = true; return 0;
    }
    v->bad = true;
    return 0;
}
static double ux__ev_pow(ux__ev *v) {
    double a = ux__ev_atom(v);
    ux__ev_ws(v);
    if (*v->p == '^') { v->p++; return pow(a, ux__ev_pow(v)); }   // (right to left: 2^3^2 is 2^9)
    return a;
}
static double ux__ev_prod(ux__ev *v) {
    double a = ux__ev_pow(v);
    for (;;) {
        ux__ev_ws(v);
        char op = *v->p;
        if (op != '*' && op != '/' && op != '%') return a;
        v->p++;
        double b = ux__ev_pow(v);
        a = op == '*' ? a * b : op == '/' ? a / b : fmod(a, b);
    }
}
static double ux__ev_sum(ux__ev *v) {
    double a = ux__ev_prod(v);
    for (;;) {
        ux__ev_ws(v);
        char op = *v->p;
        if (op != '+' && op != '-') return a;
        v->p++;
        double b = ux__ev_prod(v);
        a = op == '+' ? a + b : a - b;
    }
}
bool ux_eval(const char *text, double *out) {
    ux__ev v = { text, false };
    double d = ux__ev_sum(&v);
    ux__ev_ws(&v);
    if (v.bad || *v.p || v.p == text || !isfinite(d)) return false;
    *out = d;
    return true;
}
// (lo < hi: a range: the field filled to where the value is, a drag across it the range, clamped)
static bool ux__number_r(ux *x, uint64_t id, ui2d_rect r, double *v, bool integer, ui2d_color *bar, double lo, double hi) {
    int e = ux__edit_field(x, id, r, UX_MONO);
    if (e) {
        if (e < 0) return false;
        double d;
        if (!ux_eval(x->edit, &d)) return false;   // (an expression: "0-1*2+3" is 1)
        if (integer) d = round(d);
        if (lo < hi) d = d < lo ? lo : d > hi ? hi : d;
        bool ch = d != *v;
        *v = d;
        return ch;
    }
    if (x->edit_id == id) return false;
    ux__state *s;
    ui2d_item it = ux__interact(x, id, r, &s);
    bool changed = false;
    bool slider = lo < hi && (!ux__num_clamp || ux__num_fill);   // (a fill: a slider; else a number)
    if (it.pressed && it.button == 0 && (SDL_GetModState() & (SDL_KMOD_CTRL | SDL_KMOD_SHIFT | SDL_KMOD_GUI))) {   // (Ctrl+click, Shift+click: typed at once, nothing dragged)
        char t[64]; snprintf(t, sizeof t, integer ? "%.0f" : "%g", *v); ux__edit_open(x, id, t);
        it.pressed = it.dragging = it.released = it.double_clicked = false;
        x->drag_id = 0;
    }
    if (it.pressed && it.button == 0) {   // (on its digits or close: typed on a click; a slider elsewhere: the press puts the value there (any length); a number elsewhere: held, slid; quick, typed)
        char t0[64];
        snprintf(t0, sizeof t0, integer ? "%.0f" : lo < hi && !ux__num_clamp ? "%.3g" : "%g", *v);
        float tx = r.x + 6 + (bar ? 2 : 0), tw = ux_text_w(x, UX_MONO, x->th.text, t0), mx = ux_mouse(x).x;
        if (!it.double_clicked) { x->drag_dbl = *v; x->drag_t0 = ui2d_get_input(x->u)->time; x->drag_digits = mx >= tx - 6 && mx <= tx + tw + 8; }
        x->drag_id = id;
        if (slider && !it.double_clicked && !x->drag_digits) {
            double k = (mx - (r.x + 1)) / fmax(1, r.w - 2);
            double nv = lo + (k < 0 ? 0 : k > 1 ? 1 : k) * (hi - lo);
            if (ux__num_step > 0) nv = lo + round((nv - lo) / ux__num_step) * ux__num_step;
            else if (!integer) { double q = (hi - lo) / 1000; nv = round(nv / q) * q; }
            if (integer) nv = round(nv);
            if (nv != *v) { *v = nv; changed = true; }
        }
        x->drag_start = (float)*v;
    }
    if (it.dragging && x->drag_id == id && (slider && !x->drag_digits ? it.drag.x != 0 : fabsf(it.drag.x) > 3)) {
        SDL_Keymod km = SDL_GetModState();
        double step = (km & SDL_KMOD_SHIFT) ? 1 : (km & SDL_KMOD_CTRL) ? 0.01 : 0.1;
        if (integer) step = (km & SDL_KMOD_SHIFT) ? 1 : 0.25;
        if (ux__num_step > 0) step = ux__num_step * ((km & SDL_KMOD_SHIFT) ? 10 : (km & SDL_KMOD_CTRL) ? 0.1 : 1);
        double nv = x->drag_start + (it.drag.x - (it.drag.x > 0 ? 3 : -3)) * step;
        bool filled = lo < hi;            // (limits known, filled or not: the mouse's distance over the field's width)
        if (lo < hi) {                    // (limits known: the value where the mouse is along the field (its fill's edge, its line's end, under the mouse))
            double k = (ux_mouse(x).x - (r.x + 1)) / fmax(1, r.w - 2);
            nv = lo + (k < 0 ? 0 : k > 1 ? 1 : k) * (hi - lo);
            if (!integer) { double q = (hi - lo) / 1000; nv = round(nv / q) * q; }
        }
        if (filled && ux__num_step > 0 && !(km & SDL_KMOD_CTRL)) nv = lo + round((nv - lo) / ux__num_step) * ux__num_step;   // (a stepped slider: on its steps)
        nv = integer ? round(nv) : filled ? nv : round(nv / (step * 0.1)) * (step * 0.1);
        if (nv != *v) { *v = nv; changed = true; }
    }
    if (it.released && x->drag_id == id) {
        bool quick = ui2d_get_input(x->u)->time - x->drag_t0 < 0.3;
        if (fabsf(it.drag.x) <= 3 && (x->drag_digits || (!slider && quick))) {   // (not dragged: its digits clicked, or a number's quick click: typed)
            char t[64]; snprintf(t, sizeof t, integer ? "%.0f" : "%g", *v); ux__edit_open(x, id, t);
        }
        x->drag_id = 0;
    }
    if (it.double_clicked) { char t[64]; changed = changed || *v != x->drag_dbl; *v = x->drag_dbl; snprintf(t, sizeof t, integer ? "%.0f" : "%g", *v); ux__edit_open(x, id, t); }   // (a double-click anywhere: typed, the value before the clicks)
    ux__field_bg(x, r, s->hot, false, bar);
    if (lo < hi && (!ux__num_clamp || ux__num_fill)) {   // (how far along its range: a fill)
        float k = (float)((*v - lo) / (hi - lo));
        k = k < 0 ? 0 : k > 1 ? 1 : k;
        if (k > 0) ui2d_rect_fill(x->u, (ui2d_rect){ r.x + 1, r.y + 1, (r.w - 2) * k, r.h - 2 }, x->th.radius, ux__mixc(ux__c(x, UX_FIELD), ux__c(x, UX_ACCENT), 0.22f + 0.08f * s->hot));
    } else if (lo < hi && s->hot > 0.02f) {   // (limits known, no fill: hovered, a 1-unit line at its foot says how far along)
        float k = (float)((*v - lo) / (hi - lo));
        k = k < 0 ? 0 : k > 1 ? 1 : k;
        ui2d_color c = ux__c(x, UX_ACCENT);
        c.a = (uint8_t)(c.a * s->hot);
        if (k > 0) ui2d_rect_fill_v(x->u, (ui2d_rect){ r.x + 1, r.y + r.h - 2, (r.w - 2) * k, 1 }, c, c);
    }
    char t[64];
    snprintf(t, sizeof t, integer ? "%.0f" : lo < hi && !ux__num_clamp ? "%.3g" : "%g", *v);
    ux_text_in(x, (ui2d_rect){ r.x + 6 + (bar ? 2 : 0), r.y, r.w - 10, r.h }, t, UX_MONO, x->th.text, ux__c(x, UX_TEXT), -1);
    return changed;
}

bool ux_prop_float(ux *x, const char *label, float *v) {
    ux__val now = { 1, { *v } };
    ux__prop p = ux__prop_begin(x, label, &now);
    if (p.revert) { *v = (float)p.s->base.n[0]; return true; }
    double d = *v;
    if (!ux__number(x, ux__mix(p.id, 1), p.field, &d, false, NULL)) return false;
    *v = (float)d;
    return true;
}
bool ux_prop_range(ux *x, const char *label, float *v, float lo, float hi) {
    ux__val now = { 1, { *v } };
    ux__prop p = ux__prop_begin(x, label, &now);
    if (p.revert) { *v = (float)p.s->base.n[0]; return true; }
    double d = *v;
    if (!ux__number_r(x, ux__mix(p.id, 1), p.field, &d, false, NULL, lo, hi)) return false;
    *v = (float)d;
    return true;
}
// a slider: a number within lo..hi, its fill along the field, stepped (a drag; typed: any value, kept within)
bool ux_prop_slider(ux *x, const char *label, float *v, float lo, float hi, float step) {
    ux__val now = { 1, { *v } };
    ux__prop p = ux__prop_begin(x, label, &now);
    if (p.revert) { *v = (float)p.s->base.n[0]; return true; }
    double d = *v;
    ux__num_step = step; ux__num_clamp = true; ux__num_fill = true;
    bool ch = ux__number_r(x, ux__mix(p.id, 1), p.field, &d, false, NULL, lo, hi);
    ux__num_step = 0; ux__num_clamp = false; ux__num_fill = false;
    if (!ch) return false;
    *v = (float)d;
    return true;
}
// a choice of colours: the field shows the chosen one's swatch, its name and its hex; a click, a list of them
bool ux_prop_swatches(ux *x, const char *label, const char *const *names, const ui2d_color *colors, int n, int *at) {
    ux__val now = { 1, { *at } };
    ux__prop p = ux__prop_begin(x, label, &now);
    if (p.revert) { *at = (int)p.s->base.n[0]; return true; }
    uint64_t fid = ux__mix(p.id, 1);
    ux__state *s;
    ui2d_item it = ux__interact(x, fid, p.field, &s);
    char mid[32];
    snprintf(mid, sizeof mid, "swatch%llx", (unsigned long long)fid);
    if (it.clicked && it.button == 0) {
        x->menu[0] = ux_id(x, mid); x->nmenu = 1; x->menu_drawn = x->frame + 1; x->menu_age = ++ux__menu_ages; x->mfilter[0] = 0; x->menu_sel = 0;
        x->menu_at[0] = (ui2d_vec2){ p.field.x - 4, p.field.y + p.field.h + 2 };
        ux__find(x, x->menu[0])->h = p.field.w + 8;
    }
    ux__field_bg(x, p.field, s->hot, false, NULL);
    if (*at >= 0 && *at < n) {
        ui2d_color c = colors[*at];
        char hex[16];
        snprintf(hex, sizeof hex, "#%02X%02X%02X", c.r, c.g, c.b);
        float sw = p.field.h - 8;
        ui2d_rect_fill(x->u, (ui2d_rect){ p.field.x + 5, p.field.y + 4, sw, sw }, 3, c);
        ux_text_in(x, (ui2d_rect){ p.field.x + 10 + sw, p.field.y, p.field.w - sw - 30, p.field.h }, names[*at], UX_REGULAR, x->th.text, ux__c(x, UX_TEXT), -1);
        ux_text_in(x, (ui2d_rect){ p.field.x, p.field.y, p.field.w - 22, p.field.h }, hex, UX_MONO, x->th.text_sm, ux__c(x, UX_TEXT3), 1);
    }
    ux__icon(x, (ui2d_rect){ p.field.x + p.field.w - 18, p.field.y, 14, p.field.h }, UX_ICON_CHEVRON_DOWN, 11, ux__c(x, UX_TEXT3));
    bool changed = false;
    if (ux_menu_begin(x, mid)) {
        for (int i = 0; i < n; i++) {
            char hex[16];
            snprintf(hex, sizeof hex, "#%02X%02X%02X", colors[i].r, colors[i].g, colors[i].b);
            if (ux_menu_swatch(x, names[i], colors[i], hex, i == *at)) { changed = *at != i; *at = i; }
        }
        ux_menu_end(x);
    }
    return changed;
}
// a number kept within lo..hi, a drag step a point (Shift 10x, Ctrl a tenth): CUI's prop_float(.min .max .step)
bool ux_prop_num(ux *x, const char *label, float *v, float lo, float hi, float step) {
    ux__val now = { 1, { *v } };
    ux__prop p = ux__prop_begin(x, label, &now);
    if (p.revert) { *v = (float)p.s->base.n[0]; return true; }
    double d = *v;
    ux__num_step = step; ux__num_clamp = true;
    bool ch = ux__number_r(x, ux__mix(p.id, 1), p.field, &d, false, NULL, lo, hi);
    ux__num_step = 0; ux__num_clamp = false;
    if (!ch) return false;
    *v = (float)d;
    return true;
}
bool ux_prop_int_in(ux *x, const char *label, int *v, int lo, int hi) {
    ux__val now = { 1, { *v } };
    ux__prop p = ux__prop_begin(x, label, &now);
    if (p.revert) { *v = (int)p.s->base.n[0]; return true; }
    double d = *v;
    ux__num_clamp = true;
    bool ch = ux__number_r(x, ux__mix(p.id, 1), p.field, &d, true, NULL, lo, hi);
    ux__num_clamp = false;
    if (!ch) return false;
    *v = (int)d;
    return true;
}
bool ux_prop_int(ux *x, const char *label, int *v) {
    ux__val now = { 1, { *v } };
    ux__prop p = ux__prop_begin(x, label, &now);
    if (p.revert) { *v = (int)p.s->base.n[0]; return true; }
    double d = *v;
    if (!ux__number(x, ux__mix(p.id, 1), p.field, &d, true, NULL)) return false;
    *v = (int)d;
    return true;
}
bool ux_prop_vec(ux *x, const char *label, float *v, int n) {
    if (n < 2) n = 2;
    if (n > 4) n = 4;
    ux__val now = { n };
    for (int i = 0; i < n; i++) now.n[i] = v[i];
    ux__prop p = ux__prop_begin(x, label, &now);
    if (p.revert) { for (int i = 0; i < n; i++) v[i] = (float)p.s->base.n[i]; return true; }
    bool changed = false;
    float gap = 3, w = (p.field.w - gap * (n - 1)) / n;
    static const ux_token axis[4] = { UX_AXIS_X, UX_AXIS_Y, UX_AXIS_Z, UX_TEXT3 };
    for (int i = 0; i < n; i++) {
        ui2d_rect r = { p.field.x + i * (w + gap), p.field.y, w, p.field.h };
        double d = v[i];
        ui2d_color bar = ux__c(x, axis[i]);
        if (ux__number(x, ux__mix(p.id, 10 + i), r, &d, false, &bar)) { v[i] = (float)d; changed = true; }
    }
    return changed;
}
bool ux_prop_bool(ux *x, const char *label, bool *v) {
    ux__val now = { 1, { *v } };
    ux__prop p = ux__prop_begin(x, label, &now);
    if (p.revert) { *v = p.s->base.n[0] != 0; return true; }
    float bs = p.field.h - 4;
    ui2d_rect b = { p.field.x, p.field.y + 2, bs, bs };
    ux__state *s;
    ui2d_item it = ux__interact(x, ux__mix(p.id, 1), (ui2d_rect){ p.field.x, p.field.y, p.field.w, p.field.h }, &s);
    bool changed = it.clicked && it.button == 0;
    if (changed) *v = !*v;
    s->open = ux__ease(x, s->open, *v ? 1 : 0, 20);   // (the tick fading in and out)
    ui2d_rect_fill(x->u, b, x->th.radius, ux__mixc(ux__c(x, UX_FIELD), (ui2d_color){ 255, 255, 255, 255 }, 0.05f * s->hot));   // (on: the box stays, its mark the accent's)
    ui2d_rect_stroke(x->u, b, x->th.radius, 1, ux__c(x, UX_BORDER));   // (its edge as off: only the mark lit)
    if (s->open > 0.02f) { ui2d_color c = ux__c(x, UX_ACCENT); c.a = (uint8_t)(255 * s->open); ux__icon(x, b, UX_ICON_CHECK, bs - 1, c); }
    return changed;
}
bool ux_prop_text(ux *x, const char *label, char *buf, int cap) {
    ux__val now = { 5 };
    snprintf(now.s, sizeof now.s, "%s", buf);
    ux__prop p = ux__prop_begin(x, label, &now);
    if (p.revert) { snprintf(buf, (size_t)cap, "%s", p.s->base.s); return true; }
    uint64_t fid = ux__mix(p.id, 1);
    int e = ux__edit_field(x, fid, p.field, UX_REGULAR);
    if (e) {
        if (e < 0 || !strcmp(buf, x->edit)) return false;
        snprintf(buf, (size_t)cap, "%s", x->edit);
        return true;
    }
    if (x->edit_id == fid) return false;
    ux__state *s;
    ui2d_item it = ux__interact(x, fid, p.field, &s);
    if (it.clicked && it.button == 0) ux__edit_open(x, fid, buf);
    ux__field_bg(x, p.field, s->hot, false, NULL);
    ux_text_in(x, (ui2d_rect){ p.field.x + 6, p.field.y, p.field.w - 10, p.field.h }, buf, UX_REGULAR, x->th.text, ux__c(x, UX_TEXT), -2);
    return false;
}
bool ux_prop_color(ux *x, const char *label, uint8_t rgba[4]) {
    ux__val now = { 4, { rgba[0], rgba[1], rgba[2], rgba[3] } };
    ux__prop p = ux__prop_begin(x, label, &now);
    if (p.revert) { for (int i = 0; i < 4; i++) rgba[i] = (uint8_t)p.s->base.n[i]; return true; }
    float sw = p.field.h;
    ui2d_rect swatch = { p.field.x, p.field.y, fminf(sw * 1.6f, p.field.w * 0.3f), p.field.h };
    uint64_t pid = ux__mix(p.id, 2);      // the swatch: a click, its picker (under it; drawn at ux_end, over the rest)
    bool picked = false;
    if (x->pick_open && x->pick_id == pid) {
        x->pick_frame = x->frame; x->pick_at = swatch;
        if (x->pick_changed) { x->pick_changed = false; picked = memcmp(rgba, x->pick_rgba, 4) != 0; memcpy(rgba, x->pick_rgba, 4); }
        else if (memcmp(rgba, x->pick_rgba, 4)) { memcpy(x->pick_rgba, rgba, 4); ux__rgb_hsv(rgba, &x->pick_h, &x->pick_s, &x->pick_v); }   // (changed elsewhere: undone)
    }
    {
        ux__state *ss;
        ui2d_item si = ux__interact(x, pid, swatch, &ss);
        if (si.hovered) ux_set_mouse_look(x, UX_CURSOR_HAND);
        if (si.clicked && si.button == 0) {
            if (x->pick_open && x->pick_id == pid) x->pick_open = false;
            else {
                x->pick_open = true; x->pick_id = pid; x->pick_changed = false; x->pick_frame = x->frame; x->pick_at = swatch;
                memcpy(x->pick_rgba, rgba, 4); memcpy(x->pick_old, rgba, 4);
                x->pick_h = 0; ux__rgb_hsv(rgba, &x->pick_h, &x->pick_s, &x->pick_v);
            }
        }
    }
    ui2d_rect_fill(x->u, swatch, x->th.radius, (ui2d_color){ 200, 200, 200, 255 });   // (under a see-through one: checks)
    ui2d_rect_fill(x->u, (ui2d_rect){ swatch.x, swatch.y, swatch.w / 2, swatch.h / 2 }, 0, (ui2d_color){ 120, 120, 120, 255 });
    ui2d_rect_fill(x->u, (ui2d_rect){ swatch.x + swatch.w / 2, swatch.y + swatch.h / 2, swatch.w / 2, swatch.h / 2 }, 0, (ui2d_color){ 120, 120, 120, 255 });
    ui2d_rect_fill(x->u, swatch, x->th.radius, (ui2d_color){ rgba[0], rgba[1], rgba[2], rgba[3] });
    ui2d_rect_stroke(x->u, swatch, x->th.radius, 1, ux__c(x, UX_BORDER));
    ui2d_rect hex = { swatch.x + swatch.w + 4, p.field.y, p.field.w - swatch.w - 4, p.field.h };
    uint64_t fid = ux__mix(p.id, 1);
    int e = ux__edit_field(x, fid, hex, UX_MONO);
    if (e) {                              // (#RRGGBB or #RRGGBBAA)
        if (e < 0) return false;
        const char *t = x->edit[0] == '#' ? x->edit + 1 : x->edit;
        unsigned v = 0; int n = 0;
        for (; t[n] && n < 8; n++) { char c = t[n]; int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; if (d < 0) return false; v = v * 16 + (unsigned)d; }
        if (n != 6 && n != 8) return false;
        if (n == 6) v = (v << 8) | 255;
        uint8_t nc[4] = { (uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v };
        bool ch = memcmp(nc, rgba, 4) != 0;
        memcpy(rgba, nc, 4);
        return ch;
    }
    if (x->edit_id == fid) return false;
    ux__state *s;
    ui2d_item it = ux__interact(x, fid, hex, &s);
    char t[16];
    if (rgba[3] == 255) snprintf(t, sizeof t, "#%02X%02X%02X", rgba[0], rgba[1], rgba[2]);
    else snprintf(t, sizeof t, "#%02X%02X%02X%02X", rgba[0], rgba[1], rgba[2], rgba[3]);
    if (it.clicked && it.button == 0) ux__edit_open(x, fid, t);
    ux__field_bg(x, hex, s->hot, false, NULL);
    ux_text_in(x, (ui2d_rect){ hex.x + 6, hex.y, hex.w - 10, hex.h }, t, UX_MONO, x->th.text_sm, ux__c(x, UX_TEXT), -1);
    return picked;
}
void ux_prop_label(ux *x, const char *label, const char *value) {
    ux__val now = { 6 };   // (shown, not edited: never marked changed)
    snprintf(now.s, sizeof now.s, "%s", value);
    ux__prop p = ux__prop_begin(x, label, &now);
    ux_text_in(x, (ui2d_rect){ p.field.x + 6, p.field.y, p.field.w - 10, p.field.h }, value, UX_REGULAR, x->th.text, ux__c(x, UX_TEXT3), -2);
}

// ---- menus and popups --------------------------------------------------------------------------------------------

#define UX__ITEM_H 22.0f
void ux_menu_open(ux *x, const char *id) {
    x->menu[0] = ux_id(x, id); x->nmenu = 1;
    x->menu_drawn = x->frame + 1; x->menu_age = ++ux__menu_ages;
    x->mfilter[0] = 0; x->menu_sel = 0; x->menu_keys = false;
    x->menu_at[0] = ui2d_mouse(x->u);
}
void ux_menu_open_at(ux *x, const char *id, ui2d_vec2 at, float w) {   // (a menu bar's: under its title)
    x->menu[0] = ux_id(x, id); x->nmenu = 1;
    x->menu_drawn = x->frame + 1; x->menu_age = ++ux__menu_ages;
    x->mfilter[0] = 0; x->menu_sel = 0; x->menu_keys = false;
    x->menu_at[0] = at;
    ux__state *s = ux__find(x, x->menu[0]);
    if (w > s->h) s->h = w;
}
bool ux_menu_is_open(const ux *x, const char *id) { return x->nmenu && (!id || x->menu[0] == ux_id((ux *)x, id)); }
unsigned ux_menu_age(const ux *x) { return x->nmenu ? x->menu_age : 0; }   // (the newest open menu: the keys are its)
void ux_menu_close(ux *x) { x->nmenu = 0; }
bool ux_context(ux *x, const char *id) {
    ui2d_vec2 m = ui2d_mouse(x->u);
    ui2d_rect r = x->last_row;
    if (ui2d_mouse_released(x->u, 1) && m.x >= r.x && m.x < r.x + r.w && m.y >= r.y && m.y < r.y + r.h) ux_menu_open(x, id);
    return x->nmenu && x->menu[0] == ux_id(x, id);
}
static bool ux__menu_panel(ux *x, int level, uint64_t id, ui2d_vec2 at) {   // (a menu's box, its items under it)
    ux__state *s = ux__find(x, id);
    if (s->shown != x->frame - 1) { s->open = 0; s->scroll = 0; }   // (fresh: it fades in, from its top)
    s->shown = x->frame;
    float w = s->h > 0 ? s->h : 160;
    float most = x->area.h - 16, vh = s->mh > 0 ? fminf(s->mh, most) : most;   // (taller than the view: its items scroll)
    ux__mwin *M = &x->mw[level];
    if (at.x + w > x->area.x + x->area.w) {   // (kept inside the view: a submenu flips to its parent's left, not over it)
        float left = level > 0 ? x->mw[level - 1].x - w - 2 : -1e9f;
        at.x = left >= x->area.x ? left : fmaxf(x->area.x, x->area.x + x->area.w - w);
    }
    if (s->mh > 0 && at.y + vh > x->area.y + x->area.h - 8) at.y = fmaxf(x->area.y + 8, x->area.y + x->area.h - 8 - vh);
    s->open = ux__ease(x, s->open, 1, 22);   // (it fades in, sliding a little)
    float a = s->mh > 0 ? s->open : 0;    // (never measured: not seen this frame, no flicker)
    at.y -= (1 - a) * 6;
    M->id = id; M->x = at.x; M->y = at.y; M->w = w; M->y0 = at.y + 4; M->wmax = 120; M->shown = true;
    M->vh = vh; M->alpha = a; M->bar = s->mh > vh + 1;
    if (level == 0) x->menu_drawn = x->frame;
    float room = s->mh - vh;              // (scrolled by the wheel, over it)
    const ui2d_input *in = ui2d_get_input(x->u);
    ui2d_vec2 m = ui2d_mouse(x->u);
    if (room > 0 && in->wheel_y != 0 && m.x >= at.x && m.x < at.x + w && m.y >= at.y && m.y < at.y + vh) s->scroll -= in->wheel_y * UX__ITEM_H * 3;
    if (s->scroll > room) s->scroll = room;
    if (s->scroll < 0) s->scroll = 0;
    M->scroll = s->scroll;
    M->was_alpha = ui2d_set_alpha(x->u, a);
    ui2d_layer(x->u, 7);
    ui2d_push_clip(x->u, (ui2d_rect){ at.x, at.y + 1, w, vh - 2 });
    if (level == 0) {                     // (its filter, on top: what's typed; empty, a hint that typing filters)
        ui2d_rect r = { M->x + 4, M->y0, M->w - 8, UX__ITEM_H };
        M->y0 += UX__ITEM_H + 2;
        bool any = x->mfilter[0] != 0;
        ui2d_rect_fill(x->u, r, x->th.radius, ux__c(x, UX_FIELD));
        ux__icon(x, (ui2d_rect){ r.x + 4, r.y, 16, r.h }, "\xee\x85\x91", 12, ux__c(x, any ? UX_ACCENT : UX_TEXT3));
        ux_text_in(x, (ui2d_rect){ r.x + 26, r.y, r.w - 30, r.h }, any ? x->mfilter : TR("MENU_FILTER", "Type to filter"), UX_REGULAR, x->th.text, ux__c(x, any ? UX_TEXT : UX_TEXT3), -1);
        if (any && fmod(x->now, 1.0) < 0.55) {   // (a caret after it)
            const ui2d_font *f = ux__font(x, UX_REGULAR, x->th.text);
            float tw = f ? ui2d_text_size(f, x->th.text, x->mfilter, -1).x : 0;
            ui2d_rect_fill(x->u, (ui2d_rect){ r.x + 27 + tw, r.y + 4, 1.5f, r.h - 8 }, 0, ux__c(x, UX_TEXT));
        }
    }
    return true;
}
static bool ux__menu_hidden(ux *x, const char *label) {   // (a filter, and this label without it: fuzzy, its letters
    x->mscore = 0;                                            //  in order, any case, spaces skipped: "shf" has "Show folder")
    if (!x->mfilter[0] || !label) return false;
    if (SDL_strcasestr(label, x->mfilter)) {  // (scored: at the start 4, a word's start 3, inside a word 2, scattered 1)
        const char *at = SDL_strcasestr(label, x->mfilter);
        x->mscore = at == label ? 4 : (at[-1] == ' ' || at[-1] == '>' || at[-1] == '(' || at[-1] == '.') ? 3 : 2;
        return false;
    }
    x->mscore = 1;
    const char *p = label;
    for (const char *f = x->mfilter; *f; f++) {
        if (*f == ' ') continue;
        while (*p && SDL_tolower((unsigned char)*p) != SDL_tolower((unsigned char)*f)) p++;
        if (!*p) return true;
        p++;
    }
    return false;
}
// the way to a submenu (Ben Kamens, "Breaking down Amazon's mega dropdown"): from where the mouse was a moment ago to the
// submenu's near corners, a triangle; still inside it, it's heading there, and the rows it crosses on the way don't
// take over. Out of it, or stopped for a while: the row under it does, at once (no delay on every row, as others do)
#define UX__AIM_BACK 0.1                  // (how long ago the triangle starts: a frame's move is too short to tell its way)
#define UX__AIM_HOLD 0.3                  // (stopped on the way: this long)
static bool ux__in_triangle(ui2d_vec2 p, ui2d_vec2 a, ui2d_vec2 b, ui2d_vec2 c) {
    float d1 = (p.x - b.x) * (a.y - b.y) - (a.x - b.x) * (p.y - b.y);
    float d2 = (p.x - c.x) * (b.y - c.y) - (b.x - c.x) * (p.y - c.y);
    float d3 = (p.x - a.x) * (c.y - a.y) - (c.x - a.x) * (p.y - a.y);
    return !((d1 < 0 || d2 < 0 || d3 < 0) && (d1 > 0 || d2 > 0 || d3 > 0));
}
static void ux__menu_aim(ux *x) {         // (once a frame, before the items)
    ui2d_vec2 m = ui2d_mouse(x->u);
    int n = x->ntrail;
    bool moved = !n || x->trail[n - 1].x != m.x || x->trail[n - 1].y != m.y;
    if (moved) {
        if (n == 16) { memmove(x->trail, x->trail + 1, sizeof x->trail[0] * 15); n--; }
        x->trail[n].x = m.x; x->trail[n].y = m.y; x->trail[n].t = x->now;
        x->ntrail = ++n;
    }
    int from = n - 1;                     // (the last place at least that long ago; none that old: the first)
    while (from > 0 && x->now - x->trail[from].t < UX__AIM_BACK) from--;
    if (from > 0) { memmove(x->trail, x->trail + from, sizeof x->trail[0] * (size_t)(n - from)); n = x->ntrail = n - from; }
    if (x->nmenu < 2) { x->aim_until = 0; return; }
    if (!moved || n < 2) return;
    const ux__mwin *S = &x->mw[x->nmenu - 1], *P = &x->mw[x->nmenu - 2];   // (the submenu open, the menu it's beside: as last drawn)
    if (S->id != x->menu[x->nmenu - 1]) return;   // (not drawn yet)
    ux__state *s = ux__find(x, S->id);
    float h = s->mh > 0 ? fminf(s->mh, S->vh) : S->vh, ex = S->x >= P->x + P->w * 0.5f ? S->x : S->x + S->w;
    ui2d_vec2 a = { x->trail[0].x, x->trail[0].y };
    bool to = ex == S->x ? m.x > a.x : m.x < a.x;
    x->aim_until = to && ux__in_triangle(m, a, (ui2d_vec2){ ex, S->y - 6 }, (ui2d_vec2){ ex, S->y + h + 6 }) ? x->now + UX__AIM_HOLD : 0;
}
#undef UX__AIM_BACK
#undef UX__AIM_HOLD
static bool ux__menu_aiming(const ux *x) {   // (in the menu whose submenu is open, on its way there: its other rows wait)
    return x->nmenu == x->menu_depth + 2 && x->now < x->aim_until;
}
bool ux_menu_begin(ux *x, const char *id) {
    uint64_t mid = ux_id(x, id);
    if (!x->nmenu || x->menu[0] != mid) return false;
    ux__menu_aim(x);
    x->menu_depth = 0; x->mpath_n = 0; x->mpath[0] = 0;
    x->menu_items = x->menu_item_i;       // (last frame's: the keys go round them)
    x->menu_best = x->menu_best_next;     // (last frame's best match, with this filter: the keys' item, until they move)
    if (x->menu_sel < 0 && x->menu_best_filtered) x->menu_sel = x->menu_best;
    if (x->menu_sel >= x->menu_items && x->menu_items) x->menu_sel = x->menu_items - 1;
    x->menu_item_i = 0; x->menu_best_next = 0; x->mbest_score = 0; x->menu_best_filtered = x->mfilter[0] != 0;
    ux__menu_panel(x, 0, mid, x->menu_at[0]);
    return true;
}
static ui2d_rect ux__menu_row(ux *x, const char *label, const char *icon, bool sub) {
    ux__mwin *M = &x->mw[x->menu_depth];
    ui2d_rect r = { M->x + 4, M->y0 - M->scroll, M->w - 8, UX__ITEM_H };
    M->y0 += UX__ITEM_H;
    const ui2d_font *f = ux__font(x, UX_REGULAR, x->th.text);
    float tw = f ? ui2d_text_size(f, x->th.text, label, -1).x : 80;
    if (tw + 56 > M->wmax) M->wmax = tw + 56;
    (void)icon; (void)sub;
    return r;
}
static void ux__menu_paint_row(ux *x, ui2d_rect r, const char *label, const char *icon, bool sub, float hot, bool off, bool danger) {
    if (hot > 0.01f) ui2d_rect_fill(x->u, r, x->th.radius, ux__mixc((ui2d_color){ 0, 0, 0, 0 }, ux__c(x, UX_ACCENT_SUBTLE), hot * 2.5f));
    ui2d_color c = ux__c(x, off ? UX_TEXT3 : danger ? UX_DANGER : UX_TEXT);
    if (off) c.a = (uint8_t)(c.a * 0.55f);   // (off: fainter than a dim label)
    if (icon) ux__icon(x, (ui2d_rect){ r.x + 4, r.y, 16, r.h }, icon, 13, danger || off ? c : ux__c(x, UX_TEXT2));
    ux_text_in(x, (ui2d_rect){ r.x + 26, r.y, r.w - 44, r.h }, label, UX_REGULAR, x->th.text, c, -1);
    if (sub) ux__icon(x, (ui2d_rect){ r.x + r.w - 18, r.y, 14, r.h }, UX_ICON_CHEVRON_RIGHT, 11, ux__c(x, UX_TEXT3));
}
static void ux__menu_hover(ux *x, ui2d_rect r, bool *in) {
    ui2d_vec2 m = ui2d_mouse(x->u);
    ux__mwin *M = &x->mw[x->menu_depth];   // (scrolled out of its box: not hovered)
    *in = m.x >= r.x && m.x < r.x + r.w && m.y >= r.y && m.y < r.y + r.h && m.y >= M->y && m.y < M->y + M->vh
       && !(M->bar && m.x >= M->x + M->w - 10);   // (its scroll bar's: not an item's)
}
bool ux_menu_item(ux *x, const char *label, const char *icon) { return ux_menu_item_ex(x, label, icon, NULL, true, false); }
void ux_menu_label(ux *x, const char *text) {   // a heading among the items (dim, not clicked)
    if (x->menu_depth < 0 || x->mfilter[0]) return;
    ux__mwin *M = &x->mw[x->menu_depth];
    ui2d_rect r = { M->x + 4, M->y0 - M->scroll, M->w - 8, UX__ITEM_H };
    M->y0 += UX__ITEM_H;
    const ui2d_font *f = ux__font(x, UX_MEDIUM, x->th.text_sm);
    float tw = f ? ui2d_text_size(f, x->th.text_sm, text, -1).x : 80;
    if (tw + 40 > M->wmax) M->wmax = tw + 40;
    ux_text_in(x, (ui2d_rect){ r.x + 8, r.y, r.w - 12, r.h }, text, UX_MEDIUM, x->th.text_sm, ux__c(x, UX_TEXT3), -1);
}
bool ux_menu_check(ux *x, const char *label, const char *icon, const char *shortcut, bool checked, bool enabled) {   // an item with a tick
    if (x->menu_depth < 0) return false;
    ux__mwin *M = &x->mw[x->menu_depth];
    float y = M->y0;
    bool hit = ux_menu_item_ex(x, label, checked ? NULL : icon, shortcut, enabled, false);   // (ticked: the tick in its icon's place)
    if (checked) ux__icon(x, (ui2d_rect){ M->x + 8, y, 16, UX__ITEM_H }, "\xee\x81\xac", 13, ux__c(x, UX_ACCENT));
    return hit;
}
bool ux_menu_swatch(ux *x, const char *label, ui2d_color c, const char *note, bool checked) {   // an item with a colour's square
    if (x->menu_depth < 0) return false;
    ux__mwin *M = &x->mw[x->menu_depth];
    float y = M->y0;
    bool hit = ux_menu_item_ex(x, label, NULL, note, true, false);
    if (M->y0 == y) return hit;           // (filtered out: not drawn)
    float sy = y - M->scroll;
    ui2d_rect_fill(x->u, (ui2d_rect){ M->x + 10, sy + (UX__ITEM_H - 12) / 2, 12, 12 }, 3, c);
    if (checked) ui2d_rect_stroke(x->u, (ui2d_rect){ M->x + 8, sy + (UX__ITEM_H - 16) / 2, 16, 16 }, 4, 1.5f, ux__c(x, UX_TEXT));
    return hit;
}
void ux_menu_separator(ux *x) {
    if (x->menu_depth < 0 || x->mfilter[0]) return;
    ux__mwin *M = &x->mw[x->menu_depth];
    ui2d_rect_fill(x->u, (ui2d_rect){ M->x + 8, M->y0 + 3 - M->scroll, M->w - 16, 1 }, 0, ux__c(x, UX_BORDER_SUBTLE));
    M->y0 += 7;
}
bool ux_menu_item_ex(ux *x, const char *label, const char *icon, const char *shortcut, bool enabled, bool danger) {
    char full[512];                       // (while filtering, a submenu's item: "sub > item", in the root menu)
    if (x->mpath_n && label) { SDL_snprintf(full, sizeof full, "%s%s", x->mpath, label); label = full; }
    if (x->menu_depth < 0 || ux__menu_hidden(x, label)) return false;
    ui2d_rect r = ux__menu_row(x, label, icon, false);
    int ki = -1;                          // (the keys' items: the root menu's, enabled)
    if (x->menu_depth == 0 && enabled) ki = x->menu_item_i++;
    if (ki >= 0 && x->mscore > x->mbest_score) { x->mbest_score = x->mscore; x->menu_best_next = ki; }   // (the best match so far)
    bool keyed = ki >= 0 && ki == x->menu_sel && (x->mfilter[0] || x->menu_enter || x->menu_keys);
    uint64_t id = ux__mix(x->mw[x->menu_depth].id, ux__hash(5, label));
    ux__state *s = ux__find(x, id);
    bool in;
    ux__menu_hover(x, r, &in);
    bool passing = in && ux__menu_aiming(x);   // (crossed on the way to the submenu: not picked, not lit; a click still is its)
    if (in && !passing && ki >= 0 && (ui2d_get_input(x->u)->mouse_x != x->menu_mx || ui2d_get_input(x->u)->mouse_y != x->menu_my)) { x->menu_sel = ki; x->menu_keys = false; }   // (the mouse moved onto it: the keys' item too)
    s->hot = ux__ease(x, s->hot, (in && !passing) || keyed ? 1 : 0, 30);
    if (in && !passing && x->nmenu > x->menu_depth + 1) x->nmenu = x->menu_depth + 1;   // (another item: the submenu beside closes)
    if (!enabled) s->hot = 0;
    ux__menu_paint_row(x, r, label, icon, false, s->hot, !enabled, danger);
    if (shortcut) {
        ux_text_in(x, (ui2d_rect){ r.x + 26, r.y, r.w - 34, r.h }, shortcut, UX_REGULAR, x->th.text_sm, ux__c(x, UX_TEXT3), 1);
        const ui2d_font *f = ux__font(x, UX_REGULAR, x->th.text_sm);
        ux__mwin *M = &x->mw[x->menu_depth];
        float sw = f ? ui2d_text_size(f, x->th.text_sm, shortcut, -1).x : 40;
        if (M->wmax < (f ? ui2d_text_size(f, x->th.text, label, -1).x : 80) + sw + 72) M->wmax = (f ? ui2d_text_size(f, x->th.text, label, -1).x : 80) + sw + 72;
    }
    if (enabled && in && ui2d_mouse_released(x->u, 0)) { x->nmenu = 0; return true; }
    if (keyed && x->menu_enter) { x->nmenu = 0; x->menu_enter = false; return true; }
    return false;
}
bool ux_menu_sub_begin(ux *x, const char *label) { return ux_menu_sub_begin_ex(x, label, NULL); }
bool ux_menu_sub_begin_ex(ux *x, const char *label, const char *icon) {
    if (x->menu_depth < 0) return false;
    if (x->mfilter[0]) {                  // (filtering: its items among the root's, its name before theirs)
        if (x->mpath_n >= 8) return false;
        x->mpath_at[x->mpath_n++] = (int)strlen(x->mpath);
        SDL_strlcat(x->mpath, label, sizeof x->mpath);
        SDL_strlcat(x->mpath, " > ", sizeof x->mpath);
        return true;
    }
    int lv = x->menu_depth;
    ui2d_rect r = ux__menu_row(x, label, icon, true);
    uint64_t id = ux__mix(x->mw[lv].id, ux__hash(9, label));   // (a submenu stays while filtering: its items are)
    ux__state *s = ux__find(x, id);
    bool in;
    ux__menu_hover(x, r, &in);
    bool passing = in && x->nmenu > lv + 1 && x->menu[lv + 1] != id && ux__menu_aiming(x);   // (on the way to another's submenu)
    if (in && !passing && lv + 1 < UX__MENUS && (x->nmenu <= lv + 1 || x->menu[lv + 1] != id)) {   // (hovered: it opens beside)
        x->menu[lv + 1] = id; x->nmenu = lv + 2;
        x->menu_at[lv + 1] = (ui2d_vec2){ r.x + r.w + 2, r.y - 4 };
    }
    bool open = x->nmenu > lv + 1 && x->menu[lv + 1] == id;
    if (open) x->menu_at[lv + 1].x = r.x + r.w + 2;   // (beside it as the box it's in grows: never over it)
    s->hot = ux__ease(x, s->hot, (in && !passing) || open ? 1 : 0, 30);
    ux__menu_paint_row(x, r, label, icon, true, s->hot, false, false);
    if (!open) return false;
    ui2d_pop_clip(x->u);                  // (its own box beside, not inside the one it's in: that one's clip off)
    x->menu_depth = lv + 1;
    ux__menu_panel(x, lv + 1, id, x->menu_at[lv + 1]);
    return true;
}
static void ux__menu_close_panel(ux *x, int level) {
    ux__mwin *M = &x->mw[level];
    ux__state *s = ux__find(x, M->id);
    s->h = M->wmax;                       // (as wide as its widest item, next frame)
    float full = M->y0 - M->y + 4;
    s->mh = full;                         // (as tall: kept inside the view, next frame)
    ui2d_rect box = { M->x, M->y, M->w, fminf(full, M->vh) };
    ui2d_pop_clip(x->u);
    if (full > M->vh + 1) {               // (its items scroll: a bar at its right)
        float sc = M->scroll, to = sc;
        if (ux_vbar(x, ux__mix(M->id, 0x5c), box, full, &sc, &to)) s->scroll = sc;
    }
    ui2d_push_clip(x->u, x->area);
    ui2d_vec2 m = ui2d_mouse(x->u);
    if (m.x >= box.x && m.x < box.x + box.w && m.y >= box.y && m.y < box.y + box.h) x->menu_mouse_in = true;
    // the box: drawn behind its items (layer 2), a shadow under it
    ui2d_layer(x->u, 6);
    ui2d_rect_fill(x->u, (ui2d_rect){ box.x + 1, box.y + 3, box.w, box.h }, x->th.radius + 2, (ui2d_color){ 0, 0, 0, 90 });
    ui2d_rect_fill(x->u, box, x->th.radius + 2, ux__c(x, UX_RAISED));
    ui2d_rect_stroke(x->u, box, x->th.radius + 2, 1, ux__c(x, UX_BORDER));
    ui2d_interact(x->u, ux__mix(M->id, 3), box);   // (the box takes the mouse: what's under it doesn't)
    ui2d_pop_clip(x->u);
    ui2d_layer(x->u, 0);
    ui2d_set_alpha(x->u, M->was_alpha);
}
void ux_menu_sub_end(ux *x) {
    if (x->mpath_n) { x->mpath[x->mpath_at[--x->mpath_n]] = 0; return; }   // (filtering: no box of its own)
    if (x->menu_depth <= 0) return;
    ux__menu_close_panel(x, x->menu_depth);
    x->menu_depth--;
    ux__mwin *M = &x->mw[x->menu_depth];   // (back in the one it's in: its fade, its clip)
    ui2d_set_alpha(x->u, M->alpha);
    ui2d_layer(x->u, 7);
    ui2d_push_clip(x->u, (ui2d_rect){ M->x, M->y + 1, M->w, M->vh - 2 });   // (once: sub_begin popped one; twice left a clip that hid the menus over it)
}
void ux_menu_end(ux *x) {
    if (x->menu_depth < 0) return;
    ux__menu_close_panel(x, 0);
    x->menu_depth = -1;
    if (x->menu_sel >= 0) x->menu_enter = false;   // (no item the keys' yet, the best one being found: Enter waits a frame)
    const ui2d_input *in = ui2d_get_input(x->u);
    x->menu_mx = in->mouse_x; x->menu_my = in->mouse_y;
}

bool ux_prop_enum(ux *x, const char *label, const char *const *items, int n, int *at) {
    ux__val now = { 1, { *at } };
    ux__prop p = ux__prop_begin(x, label, &now);
    if (p.revert) { *at = (int)p.s->base.n[0]; return true; }
    uint64_t fid = ux__mix(p.id, 1);
    if (n >= 2 && n <= 6 && ux_segmented_w(x, items, n) <= p.field.w) {   // (a few that fit: side by side, the lit one dragged across them)
        char sid[32];
        snprintf(sid, sizeof sid, "eseg%llx", (unsigned long long)fid);
        return ux_segmented(x, p.field, sid, items, n, at);
    }
    ux__state *s;
    ui2d_item it = ux__interact(x, fid, p.field, &s);
    char mid[32];
    snprintf(mid, sizeof mid, "enum%llx", (unsigned long long)fid);
    bool stepped = false;
    if (it.pressed && it.button == 0) s->scroll = (float)*at;   // (held: dragged across, a step each 24 units; let go still: its list)
    if (it.dragging && it.button == 0 && fabsf(it.drag.x) >= 6) {
        int k = SDL_clamp((int)lroundf(s->scroll + it.drag.x / 24), 0, n - 1);
        if (k != *at) { *at = k; stepped = true; }
        x->cursor = UX_CURSOR_EW;
    }
    if (it.clicked && it.button == 0) {   // (a list under the field)
        x->menu[0] = ux_id(x, mid); x->nmenu = 1; x->menu_drawn = x->frame + 1; x->menu_age = ++ux__menu_ages; x->mfilter[0] = 0; x->menu_sel = 0;
        x->menu_at[0] = (ui2d_vec2){ p.field.x - 4, p.field.y + p.field.h + 2 };
        ux__find(x, x->menu[0])->h = p.field.w + 8;
    }
    ux__field_bg(x, p.field, s->hot, false, NULL);
    ux_text_in(x, (ui2d_rect){ p.field.x + 6, p.field.y, p.field.w - 24, p.field.h }, *at >= 0 && *at < n ? items[*at] : "", UX_REGULAR, x->th.text, ux__c(x, UX_TEXT), -1);
    ux__icon(x, (ui2d_rect){ p.field.x + p.field.w - 18, p.field.y, 14, p.field.h }, UX_ICON_CHEVRON_DOWN, 11, ux__c(x, UX_TEXT3));
    bool changed = false;
    if (ux_menu_begin(x, mid)) {
        for (int i = 0; i < n; i++) if (ux_menu_item(x, items[i], i == *at ? UX_ICON_CHECK : NULL)) { changed = *at != i; *at = i; }
        ux_menu_end(x);
    }
    if (n > 1) {                          // (where it is among them: a thin bar under the field)
        float k = (float)*at / (float)(n - 1), w = fmaxf(8, (p.field.w - 8) / n);
        ui2d_rect_fill(x->u, (ui2d_rect){ p.field.x + 4 + (p.field.w - 8 - w) * k, p.field.y + p.field.h - 3, w, 2 }, 1, ux__c(x, s->hot > 0.3f ? UX_ACCENT : UX_BORDER));
    }
    return changed || stepped;
}

// segments: one of a few, side by side in r, the one picked lit
float ux_segmented_w(ux *x, const char *const *items, int n) {
    float w = 4;
    for (int i = 0; i < n; i++) w += ux_text_w(x, UX_MEDIUM, x->th.text_sm, items[i]) + 20;
    return w;
}
bool ux_segmented(ux *x, ui2d_rect r, const char *id, const char *const *items, int n, int *at) {
    ux_push_id(x, id);
    ui2d_rect_fill(x->u, r, x->th.radius, ux__c(x, UX_FIELD));
    float want = ux_segmented_w(x, items, n) - 4, k = want > 0 ? (r.w - 4) / want : 1, sx = r.x + 2;
    bool changed = false;
    ux__state *bs = ux__find(x, ux_id(x, "lit"));
    bool dragging = false;
    for (int i = 0; i < n; i++) {
        float w = (ux_text_w(x, UX_MEDIUM, x->th.text_sm, items[i]) + 20) * k;
        ui2d_rect sr = { sx, r.y + 2, w, r.h - 4 };
        ux_push_idi(x, i);
        ux__state *st;
        ui2d_item it = ux__interact(x, ux_id(x, "seg"), sr, &st);
        if (it.clicked && it.button == 0 && *at != i) { *at = i; changed = true; }
        if (it.dragging && it.button == 0) dragging = true;
        if (i == *at) {                   // (the lit one slides to the one picked: from the bar's left, so a bar moved isn't)
            if (bs->h <= 0) { bs->scroll = sr.x - r.x; bs->h = sr.w; }
            bs->scroll = ux__ease(x, bs->scroll, sr.x - r.x, 20); bs->h = ux__ease(x, bs->h, sr.w, 20);
        }
        if (i != *at && st->hot > 0.01f) ui2d_rect_fill(x->u, sr, x->th.radius - 1, ux__mixc((ui2d_color){ 255, 255, 255, 0 }, ux__c(x, UX_HOVER), st->hot));
        ux_pop_id(x);
        sx += w;
    }
    if (dragging) {                       // (held and dragged: the one under the mouse picked, the lit one following)
        float mx = ui2d_mouse(x->u).x, ex = r.x + 2;
        for (int i = 0; i < n; i++) {
            float w = (ux_text_w(x, UX_MEDIUM, x->th.text_sm, items[i]) + 20) * k;
            if ((mx >= ex && mx < ex + w) || (i == 0 && mx < ex) || (i == n - 1 && mx >= ex + w)) { if (*at != i) { *at = i; changed = true; } break; }
            ex += w;
        }
        x->cursor = UX_CURSOR_EW;
    }
    if (*at >= 0 && *at < n) ui2d_rect_fill(x->u, (ui2d_rect){ r.x + bs->scroll, r.y + 2, bs->h, r.h - 4 }, x->th.radius - 1, ux__c(x, UX_RAISED));
    sx = r.x + 2;
    for (int i = 0; i < n; i++) {
        float w = (ux_text_w(x, UX_MEDIUM, x->th.text_sm, items[i]) + 20) * k;
        ux_text_in(x, (ui2d_rect){ sx + 4, r.y, w - 8, r.h }, items[i], i == *at ? UX_MEDIUM : UX_REGULAR, x->th.text_sm, ux__c(x, i == *at ? UX_TEXT : UX_TEXT2), 0);
        sx += w;
    }
    ux_pop_id(x);
    return changed;
}
// an item of a list: a row, lit while selected (a note on its right, dimmer); clicked: true
bool ux_item(ux *x, const char *label, bool selected) { return ux_item_note(x, label, NULL, selected); }
bool ux_item_note(ux *x, const char *label, const char *note, bool selected) {
    ui2d_rect r = ux_row(x, 0);
    ux__state *s;
    ui2d_item it = ux__interact(x, ux_id(x, label), r, &s);
    ux__state *ls = ux__find(x, ux__mix(ux__mix(0x5e1, (uint64_t)(int64_t)lroundf(r.x)), (uint64_t)(int64_t)lroundf(r.w) + ((uint64_t)x->ncols << 20)));   // (the list's: the rows in this column (each item's own id may differ: push_idi); its first row this frame, the lit one's place from it)
    if ((int)ls->scroll_to != (x->frame & 0xffffff)) { ls->scroll_to = (float)(x->frame & 0xffffff); ls->h = r.y; }
    if (!selected && s->hot > 0.01f) ui2d_rect_fill(x->u, r, x->th.radius, ux__mixc((ui2d_color){ 255, 255, 255, 0 }, ux__c(x, UX_HOVER), s->hot));
    if (selected) {                       // (the lit one slides to the one picked, as the tabs' line does)
        float to = r.y - ls->h;
        if (!ls->has_base || fabsf(ls->open - to) > r.h * 12) ls->open = to;
        ls->has_base = true;
        ls->open = ux__ease(x, ls->open, to, 22);
        if (fabsf(ls->open - to) < 0.3f) ls->open = to;
        ui2d_rect lit = { r.x, ls->h + ls->open, r.w, r.h };
        ui2d_rect_fill(x->u, lit, x->th.radius, ux__c(x, UX_ACCENT_SUBTLE));
        ui2d_rect_fill(x->u, (ui2d_rect){ lit.x, lit.y + 4, 2, lit.h - 8 }, 1, ux__c(x, UX_ACCENT));
    }
    float nw = note && *note ? fminf(ux_text_w(x, UX_REGULAR, x->th.text_sm, note) + 8, r.w * 0.4f) : 0;
    if (nw > 0) ux_text_in(x, (ui2d_rect){ r.x + r.w - nw - 6, r.y, nw, r.h }, note, UX_REGULAR, x->th.text_sm, ux__c(x, UX_TEXT3), 1);
    ux_text_in(x, (ui2d_rect){ r.x + 10, r.y, r.w - 16 - nw, r.h }, label, selected ? UX_MEDIUM : UX_REGULAR, x->th.text, ux__c(x, selected ? UX_TEXT : UX_TEXT2), -1);
    return it.clicked && it.button == 0;
}
// a paragraph: its words wrapped to the column's width (its own line breaks kept), a row a line
void ux_paragraph(ux *x, const char *text, ux_face face, float size, ux_token color) {
    const ui2d_font *f = ux__font(x, face, size);
    if (!text) return;
    if (size <= 0) size = x->th.text;
    float lh = roundf(size * 1.45f), w = x->w - x->indent - 4;
    const char *p = text;
    while (*p) {
        const char *was = p, *e = p, *brk = NULL;   // (as many words as fit; a word longer than the line: cut)
        while (*e && *e != '\n') {
            const char *n = e;
            while (*n && *n != ' ' && *n != '\n') n++;
            float tw = f ? ui2d_text_size(f, size, p, (int)(n - p)).x : (float)(n - p) * size * 0.55f;
            if (tw > w && brk) break;
            if (tw > w && !brk) {         // (one long word: cut where it fits)
                const char *c = p + 1;
                while (c < n && (f ? ui2d_text_size(f, size, p, (int)(c - p + 1)).x : (float)(c - p + 1) * size * 0.55f) <= w) c++;
                brk = c; e = c; break;
            }
            brk = n; e = n;
            while (*e == ' ') e++;
        }
        const char *end = brk ? brk : e;
        if (!*e || *e == '\n') end = e;
        while (end > p && end[-1] == ' ') end--;
        char line[512];
        int len = (int)(end - p) < (int)sizeof line - 1 ? (int)(end - p) : (int)sizeof line - 1;
        memcpy(line, p, (size_t)len); line[len] = 0;
        ui2d_rect r = ux_row(x, lh);
        x->y -= x->th.gap;                 // (a paragraph's lines: no gap between)
        ux_text_in(x, r, line, face, size, ux__c(x, color), -1);
        bool hard = *e == '\n';          // (a line of its own: its indentation kept; a wrapped one: none)
        p = hard ? e + 1 : e;
        if (p == was) break;
        if (!hard) while (*p == ' ') p++;
    }
    x->y += x->th.gap;
}
// a line across the column, a little space round it
void ux_separator(ux *x) {
    ui2d_rect r = ux_row(x, 9);
    ui2d_rect_fill(x->u, (ui2d_rect){ r.x, r.y + 4, r.w, 1 }, 0, ux__c(x, UX_BORDER_SUBTLE));
}

// a checkbox where asked, its label after it
float ux_check_w(ux *x, const char *label) { return x->th.row + 4 + ux_text_w(x, UX_REGULAR, x->th.text, label); }
bool ux_check(ux *x, ui2d_rect r, const char *id, const char *label, bool *v) {
    ux__state *s;
    ui2d_item it = ux__interact(x, ux_id(x, id), r, &s);
    bool changed = it.clicked && it.button == 0;
    if (changed) *v = !*v;
    s->open = ux__ease(x, s->open, *v ? 1 : 0, 20);
    float bs = fminf(r.h - 4, x->th.row - 6);
    ui2d_rect b = { r.x, r.y + (r.h - bs) / 2, bs, bs };
    ui2d_rect_fill(x->u, b, x->th.radius, ux__mixc(ux__c(x, UX_FIELD), (ui2d_color){ 255, 255, 255, 255 }, 0.05f * s->hot));   // (on: the box stays, its mark the accent's)
    ui2d_rect_stroke(x->u, b, x->th.radius, 1, ux__c(x, UX_BORDER));   // (its edge as off: only the mark lit)
    if (s->open > 0.02f) { ui2d_color c = ux__c(x, UX_ACCENT); c.a = (uint8_t)(255 * s->open); ux__icon(x, b, UX_ICON_CHECK, bs - 1, c); }
    ux_text_in(x, (ui2d_rect){ r.x + bs + 6, r.y, r.w - bs - 6, r.h }, label, UX_REGULAR, x->th.text, ux__mixc(ux__c(x, UX_TEXT2), ux__c(x, UX_TEXT), s->hot), -1);
    return changed;
}
// a list to pick from where asked (a field, its list under it on a click)
bool ux_enum_in(ux *x, ui2d_rect r, const char *id, const char *const *items, int n, int *at) {
    uint64_t fid = ux_id(x, id);
    ux__state *s;
    ui2d_item it = ux__interact(x, fid, r, &s);
    char mid[32];
    snprintf(mid, sizeof mid, "enum%llx", (unsigned long long)fid);
    if (it.clicked && it.button == 0) {
        x->menu[0] = ux_id(x, mid); x->nmenu = 1; x->menu_drawn = x->frame + 1; x->menu_age = ++ux__menu_ages; x->mfilter[0] = 0; x->menu_sel = 0;
        x->menu_at[0] = (ui2d_vec2){ r.x - 4, r.y + r.h + 2 };
        ux__find(x, x->menu[0])->h = r.w + 8;
    }
    ux__field_bg(x, r, s->hot, false, NULL);
    ux_text_in(x, (ui2d_rect){ r.x + 6, r.y, r.w - 24, r.h }, *at >= 0 && *at < n ? items[*at] : "", UX_REGULAR, x->th.text, ux__c(x, UX_TEXT), -1);
    ux__icon(x, (ui2d_rect){ r.x + r.w - 18, r.y, 14, r.h }, UX_ICON_CHEVRON_DOWN, 11, ux__c(x, UX_TEXT3));
    bool changed = false;
    if (ux_menu_begin(x, mid)) {
        for (int i = 0; i < n; i++) if (ux_menu_item(x, items[i], i == *at ? UX_ICON_CHECK : NULL)) { changed = *at != i; *at = i; }
        ux_menu_end(x);
    }
    return changed;
}
// a canvas: the mouse over r (a plugin's preview, a picture to pan): see ux_canvas_io in ux.h
ux_canvas_io ux_canvas(ux *x, ui2d_rect r, const char *id) {
    ux_canvas_io o;
    memset(&o, 0, sizeof o);
    uint64_t cid = ux_id(x, id);
    ux__state *s = ux__find(x, cid);
    ui2d_item it = ui2d_interact(x->u, cid, r);
    ui2d_vec2 m = ui2d_mouse(x->u);
    const ui2d_input *in = ui2d_get_input(x->u);
    o.hovered = it.hovered;
    o.mouse = (ui2d_vec2){ m.x - r.x, m.y - r.y };
    o.button = it.button;
    o.pressed = it.pressed;
    o.down = it.dragging || (it.pressed && in->down[it.button]);
    o.clicked = it.clicked && it.button == 0;
    o.right_clicked = it.clicked && it.button == 1;
    o.double_clicked = it.double_clicked;
    if (it.pressed) { s->scroll = 0; s->h = 0; }   // (the drag so far: in scroll, h)
    if (o.down) { o.delta = (ui2d_vec2){ it.drag.x - s->scroll, it.drag.y - s->h }; s->scroll = it.drag.x; s->h = it.drag.y; }
    o.wheel = it.hovered || (in->mouse_in && m.x >= r.x && m.y >= r.y && m.x < r.x + r.w && m.y < r.y + r.h) ? in->wheel_y : 0;
    return o;
}

// ---- markdown -----------------------------------------------------------------------------------------------------

// shown at the cursor, its words wrapped to the column: headings, paragraphs (**bold**, *emphasis*, `code`, links),
// lists (- * + 1.), quotes (>), code blocks (```), rules (---), tables (| a | b |). Only what's in view is drawn
#define UX__MDRUNS 512
#define UX__MDLINKS 64
typedef struct ux__mdrun { const char *s; int n; ux_face face; ui2d_color c; int link; bool code; } ux__mdrun;
typedef struct ux__md {
    ux *x; uint64_t id;
    const char *base;                     // (the text: ids from where in it)
    float size, y;
    ui2d_rect vis;
    ux__mdrun runs[UX__MDRUNS]; int nruns;
    struct { const char *s; int n; } links[UX__MDLINKS]; int nlinks;
    int hot_link;                         // (hovered last frame's: its parts lit together)
    const char *clicked; int clicked_n;
} ux__md;

static void ux__md_run(ux__md *m, const char *s, int n, ux_face face, ui2d_color c, int link, bool code) {
    if (n <= 0 && n != -1) return;
    if (m->nruns >= UX__MDRUNS) return;
    m->runs[m->nruns++] = (ux__mdrun){ s, n, face, c, link, code };
}
static int ux__md_find(const char *s, int n, const char *what) {   // what in s[0, n): where, or -1
    int k = (int)strlen(what);
    for (int i = 0; i + k <= n; i++) if (!memcmp(s + i, what, (size_t)k)) return i;
    return -1;
}
static bool ux__md_word(char c) { return isalnum((unsigned char)c) || (unsigned char)c >= 0x80; }

// a line's (or a cell's) marks into runs: base its face and colour
static void ux__md_inline(ux__md *m, const char *s, int n, ux_face base, ui2d_color basec, int link) {
    ux *x = m->x;
    bool bold = false, em = false;
    int i = 0, plain = 0;
#define UX__MD_FLUSH() do { if (i > plain) ux__md_run(m, s + plain, i - plain, bold ? UX_HEAD : em ? UX_MEDIUM : base, link >= 0 ? ux__c(x, UX_ACCENT) : em ? ux__c(x, UX_TEXT) : basec, link, false); } while (0)
    while (i < n) {
        char c = s[i];
        if (c == '\\' && i + 1 < n && ispunct((unsigned char)s[i + 1])) { UX__MD_FLUSH(); plain = i + 1; i += 2; continue; }
        if (c == '`') {
            int k = 1;
            while (i + k < n && s[i + k] == '`') k++;
            char tick[8] = { 0 };
            memset(tick, '`', (size_t)(k < 7 ? k : 7));
            int e = ux__md_find(s + i + k, n - i - k, tick);
            if (e >= 0) {
                UX__MD_FLUSH();
                const char *cs = s + i + k;
                int cn = e;
                if (cn >= 2 && cs[0] == ' ' && cs[cn - 1] == ' ') { cs++; cn -= 2; }
                ux__md_run(m, cs, cn, UX_MONO, link >= 0 ? ux__c(x, UX_ACCENT) : ux__c(x, UX_TEXT), link, true);
                i += k + e + k; plain = i;
                continue;
            }
            i += k; continue;
        }
        if ((c == '*' || c == '_') && i + 1 < n && s[i + 1] == c) {   // **bold**, __bold__
            bool open = !bold && i + 2 < n && s[i + 2] != ' ' && ux__md_find(s + i + 2, n - i - 2, c == '*' ? "**" : "__") > 0;
            bool close = bold && i > 0 && s[i - 1] != ' ';
            if (c == '_' && ((open && i > 0 && ux__md_word(s[i - 1])) || (close && i + 2 < n && ux__md_word(s[i + 2])))) open = close = false;
            if (open || close) { UX__MD_FLUSH(); bold = !bold; i += 2; plain = i; continue; }
            i += 2; continue;
        }
        if (c == '*' || c == '_') {       // *emphasis*, _emphasis_ (not in the middle of a word: snake_case kept)
            bool open = !em && i + 1 < n && s[i + 1] != ' ' && (c == '*' || i == 0 || !ux__md_word(s[i - 1]));
            if (open) {
                int e = -1;
                for (int j = i + 2; j < n; j++) if (s[j] == c && s[j - 1] != ' ' && (c == '*' || j + 1 >= n || !ux__md_word(s[j + 1]))) { e = j; break; }
                if (e < 0) open = false;
            }
            bool close = em && i > 0 && s[i - 1] != ' ';
            if (open || close) { UX__MD_FLUSH(); em = !em; i++; plain = i; continue; }
            i++; continue;
        }
        if ((c == '[' || (c == '!' && i + 1 < n && s[i + 1] == '[')) && link < 0) {   // [text](url), ![alt](src)
            bool img = c == '!';
            int t0 = i + (img ? 2 : 1), depth = 1, j = t0;
            while (j < n && depth) { if (s[j] == '[') depth++; else if (s[j] == ']') depth--; if (depth) j++; }
            if (j < n && j + 1 < n && s[j + 1] == '(') {
                int u0 = j + 2, u1 = u0;
                while (u1 < n && s[u1] != ')' && s[u1] != ' ') u1++;
                int end = u1;
                while (end < n && s[end] != ')') end++;
                if (end < n) {
                    UX__MD_FLUSH();
                    if (img) ux__md_run(m, s + t0, j - t0, UX_REGULAR, ux__c(x, UX_TEXT3), -1, false);
                    else if (m->nlinks < UX__MDLINKS) {
                        int k = m->nlinks++;
                        m->links[k].s = s + u0; m->links[k].n = u1 - u0;
                        ux__md_inline(m, s + t0, j - t0, base, basec, k);
                    } else ux__md_run(m, s + t0, j - t0, base, basec, -1, false);
                    i = end + 1; plain = i;
                    continue;
                }
            }
        }
        if (c == '<' && link < 0 && (!strncmp(s + i + 1, "http://", 7) || !strncmp(s + i + 1, "https://", 8))) {   // <http://...>
            int e = i + 1;
            while (e < n && s[e] != '>' && s[e] != ' ') e++;
            if (e < n && s[e] == '>' && m->nlinks < UX__MDLINKS) {
                UX__MD_FLUSH();
                int k = m->nlinks++;
                m->links[k].s = s + i + 1; m->links[k].n = e - i - 1;
                ux__md_run(m, s + i + 1, e - i - 1, base, ux__c(x, UX_ACCENT), k, false);
                i = e + 1; plain = i;
                continue;
            }
        }
        i++;
    }
    UX__MD_FLUSH();
#undef UX__MD_FLUSH
}

static void ux__md_draw(ux__md *m, const ui2d_font *f, float px, float y, float lh, float size, ui2d_color c, const char *s, int n) {
    if (!f || y + lh < m->vis.y || y > m->vis.y + m->vis.h) return;
    float ty = y + (lh - f->line * size / f->px) / 2, k = ui2d_scale(m->x->u);
    if (k <= 0) k = 1;
    ui2d_text(m->x->u, f, (ui2d_vec2){ roundf(px * k) / k, roundf(ty * k) / k }, size, c, s, n);
}

// the runs laid out from y in [left, left + width), lines lh apart: -> where it ended (under the last line)
typedef struct ux__mdpart { const ux__mdrun *r; const char *s; int n; float w; } ux__mdpart;
static float ux__md_flow(ux__md *m, float left, float width, float y, float size, float lh) {
    ux *x = m->x;
    ux__mdpart word[24];
    int nw = 0;
    float ww = 0, px = left;
    bool any = false;
    const ui2d_font *fonts[UX_FACES] = { 0 };
    for (int f = 0; f < UX_FACES; f++) fonts[f] = ux__font(x, (ux_face)f, f == UX_MONO ? size * 0.92f : size);
    float space = fonts[UX_REGULAR] ? ui2d_text_size(fonts[UX_REGULAR], size, " ", 1).x : size * 0.3f;
    int hot = -1;
    for (int pass = 0; pass <= m->nruns; pass++) {
        const ux__mdrun *r = pass < m->nruns ? &m->runs[pass] : NULL;
        const char *s = r ? r->s : NULL;
        int n = r ? r->n : 0, i = 0;
        for (;;) {
            bool brk = !r || r->n == -1;  // (the end, or a hard break: the word placed, then a new line)
            bool sp = !brk && i < n && s[i] == ' ';
            if (brk || sp || nw == 24) {  // a word ends: placed (on the next line if it doesn't fit)
                if (nw) {
                    if (px > left && px + ww > left + width) { px = left; y += lh; }
                    for (int k = 0; k < nw; k++) {
                        ux__mdpart *p = &word[k];
                        ux_face face = p->r->face;
                        float fs = face == UX_MONO ? size * 0.92f : size;
                        ui2d_color c = p->r->c;
                        if (p->r->code) ui2d_rect_fill(x->u, (ui2d_rect){ px - 2, y + 3, p->w + 4, lh - 6 }, 3, ux__c(x, UX_RAISED));
                        if (p->r->link >= 0) {
                            ui2d_rect lr = { px, y, p->w, lh };
                            uint64_t lid = ux__mix(m->id, (uint64_t)(p->s - m->base) + 1);
                            ui2d_item it = ui2d_interact(x->u, lid, lr);
                            if (it.hovered) { hot = p->r->link; x->cursor = UX_CURSOR_HAND; }
                            if (it.clicked && it.button == 0) { m->clicked = m->links[p->r->link].s; m->clicked_n = m->links[p->r->link].n; }
                            if (p->r->link == m->hot_link) {
                                c = ux__mixc(c, (ui2d_color){ 255, 255, 255, 255 }, 0.35f);
                                if (y + lh >= m->vis.y && y <= m->vis.y + m->vis.h) ui2d_rect_fill(x->u, (ui2d_rect){ px, y + lh - 4, p->w, 1 }, 0, c);
                            }
                        }
                        ux__md_draw(m, fonts[face], px, y, lh, fs, c, p->s, p->n);
                        px += p->w;
                    }
                    any = true;
                    nw = 0; ww = 0;
                }
                if (!r) break;
                if (brk) { px = left; y += lh; break; }
                if (sp) { if (px > left) px += space; i++; continue; }
            }
            if (i >= n) break;
            int e = i;
            while (e < n && s[e] != ' ') e++;
            const ui2d_font *f = fonts[r->face];
            float fs = r->face == UX_MONO ? size * 0.92f : size;
            float w = f ? ui2d_text_size(f, fs, s + i, e - i).x : (e - i) * size * 0.55f;
            if (w > width && nw == 0) {   // (longer than the line: cut where it fits)
                int c = i;
                while (c < e && (f ? ui2d_text_size(f, fs, s + i, ux__utf8_next(s, c) - i).x : 0) <= width) c = ux__utf8_next(s, c);
                if (c == i) c = ux__utf8_next(s, i);
                e = c;
                w = f ? ui2d_text_size(f, fs, s + i, e - i).x : 0;
                word[nw++] = (ux__mdpart){ r, s + i, e - i, w };
                ww += w;
                if (px > left) { px = left; y += lh; }
                i = e;
                // (placed whole on its own line at once)
                ux__mdpart *p = &word[0];
                ux__md_draw(m, fonts[r->face], px, y, lh, fs, r->c, p->s, p->n);
                nw = 0; ww = 0; px = left; y += lh;
                continue;
            }
            word[nw++] = (ux__mdpart){ r, s + i, e - i, w };
            ww += w;
            i = e;
        }
    }
    m->hot_link = hot;
    m->nruns = 0;
    return any || px > left ? y + lh : y;
}

static int ux__md_indent(const char *l, int n) { int i = 0, w = 0; while (i < n && (l[i] == ' ' || l[i] == '\t')) { w += l[i] == '\t' ? 4 : 1; i++; } return w; }
static const char *ux__md_skip(const char *l, int n, int *rest) { int i = 0; while (i < n && (l[i] == ' ' || l[i] == '\t')) i++; *rest = n - i; return l + i; }
static int ux__md_marker(const char *l, int n, bool *ordered) {   // a list item's marker: its length with the space after (0: none)
    int i = 0;
    if (n >= 2 && (l[0] == '-' || l[0] == '*' || l[0] == '+') && l[1] == ' ') { *ordered = false; return 2; }
    while (i < n && i < 9 && isdigit((unsigned char)l[i])) i++;
    if (i && i + 1 < n && (l[i] == '.' || l[i] == ')') && l[i + 1] == ' ') { *ordered = true; return i + 2; }
    return 0;
}
static bool ux__md_rule(const char *l, int n) {
    int k = 0; char c = 0;
    for (int i = 0; i < n; i++) {
        if (l[i] == ' ') continue;
        if (l[i] != '-' && l[i] != '*' && l[i] != '_') return false;
        if (c && l[i] != c) return false;
        c = l[i]; k++;
    }
    return k >= 3;
}
static bool ux__md_starts(const char *l, int n) {   // a line that begins a block of its own (ends a paragraph)
    int r;
    const char *t = ux__md_skip(l, n, &r);
    bool o;
    if (!r) return true;
    return t[0] == '#' || t[0] == '>' || t[0] == '|' || !strncmp(t, "```", 3) || !strncmp(t, "~~~", 3) || ux__md_marker(t, r, &o) || ux__md_rule(t, r);
}

static int ux__md_cells(const char *l, int n, const char **cs, int *cn, int cap) {   // | a | b |: the cells, trimmed
    int k = 0, i = 0;
    while (i < n && l[i] == ' ') i++;
    if (i < n && l[i] == '|') i++;
    while (i < n && k < cap) {
        int s = i;
        bool tick = false;
        while (i < n && (l[i] != '|' || tick)) { if (l[i] == '\\') i++; else if (l[i] == '`') tick = !tick; i++; }
        int e = i < n ? i : n;
        while (s < e && l[s] == ' ') s++;
        while (e > s && l[e - 1] == ' ') e--;
        if (i >= n && e == s) break;      // (the | at the end)
        cs[k] = l + s; cn[k] = e - s; k++;
        i++;
    }
    return k;
}

const char *ux_markdown(ux *x, const char *id, const char *text, float size) {
    static ux__md md;                     // (big: kept, not on the stack)
    static char clicked[1024];
    ux__md *m = &md;
    memset(m, 0, offsetof(ux__md, runs));
    m->nruns = 0; m->nlinks = 0;
    m->clicked = NULL; m->clicked_n = 0;   // (past the memset: a click kept from an earlier call came back each call after, into a buffer since reused)
    m->x = x;
    m->id = ux_id(x, id);
    ux__state *st = ux__find(x, m->id);
    m->hot_link = (int)st->mh - 1;        // (the link hovered last frame: its parts lit together)
    m->base = text;
    if (size <= 0) size = x->th.text + 1;
    m->size = size;
    m->vis = ui2d_clip_rect(x->u);
    float x0 = x->x0 + x->indent, w = x->w - x->indent - 6, y = x->y, lh = roundf(size * 1.55f);
    ui2d_color body = ux__c(x, UX_TEXT), dim = ux__c(x, UX_TEXT2);
    const char *p = text ? text : "";
    bool top = true;
    while (*p) {
        const char *l = p, *e = strchr(p, '\n');
        int n = e ? (int)(e - p) : (int)strlen(p);
        if (n && l[n - 1] == '\r') n--;
        const char *next = e ? e + 1 : p + strlen(p);
        int r;
        const char *t = ux__md_skip(l, n, &r);
        int ind = ux__md_indent(l, n);
        bool ordered;
        int mk;
        if (!r) { p = next; continue; }
        if (t[0] == '<' && r > 2 && t[r - 1] == '>' && (isalpha((unsigned char)t[1]) || t[1] == '/' || t[1] == '!')) { p = next; continue; }   // (HTML: not shown)
        if (!strncmp(t, "```", 3) || !strncmp(t, "~~~", 3)) {   // a code block: its lines as they are (too long: wrapped)
            char fence[4] = { t[0], t[0], t[0], 0 };
            float clh = roundf(size * 1.4f), pad = 8, cs = size * 0.9f;
            const ui2d_font *mf = ux__font(x, UX_MONO, cs);
            float cw = mf ? ui2d_text_size(mf, cs, "0", 1).x : cs * 0.6f;
            int per = (int)((w - 20) / (cw > 0 ? cw : 7));
            if (per < 8) per = 8;
            for (int pass = 0; pass < 2; pass++) {   // (its rows counted, then drawn in its box)
                const char *q = next;
                int rows = 0;
                float by = y + pad;
                while (*q) {
                    const char *qe = strchr(q, '\n');
                    int qn = qe ? (int)(qe - q) : (int)strlen(q), qr;
                    if (qn && q[qn - 1] == '\r') qn--;
                    const char *qt = ux__md_skip(q, qn, &qr);
                    if (qr >= 3 && !strncmp(qt, fence, 3)) break;
                    char line[1024];
                    int o = 0, chars = 0;
                    for (int c = 0; c < qn && o < 1000; c++) {
                        if (q[c] == '\t') { for (int k = 0; k < 4; k++) line[o++] = ' '; chars += 4; }
                        else { line[o++] = q[c]; if ((q[c] & 0xC0) != 0x80) chars++; }
                    }
                    line[o] = 0;
                    int at = 0, n2 = (chars + per - 1) / per;
                    if (n2 < 1) n2 = 1;
                    for (int k = 0; k < n2; k++) {   // (per characters a row)
                        int from = at, cnt = 0;
                        while (at < o && cnt < per) { at = ux__utf8_next(line, at); cnt++; }
                        if (pass == 1) {
                            float ly = by + rows * clh;
                            if (ly + clh >= m->vis.y && ly <= m->vis.y + m->vis.h && at > from && mf)
                                ux__md_draw(m, mf, x0 + 10 + (k ? 2 * cw : 0), ly, clh, cs, k ? ux__mixc(body, ux__c(x, UX_TEXT3), 0.3f) : body, line + from, at - from);
                        }
                        rows++;
                        if (k == 0 && n2 > 1) per -= 2;   // (the rows after the first: indented a little)
                    }
                    if (n2 > 1) per += 2;
                    q = qe ? qe + 1 : q + strlen(q);
                }
                if (pass == 0) {
                    if (!top) y += size * 0.3f;
                    ui2d_rect box = { x0, y, w, rows * clh + pad * 2 };
                    ui2d_rect_fill(x->u, box, x->th.radius, ux__c(x, UX_SURFACE));
                    ui2d_rect_stroke(x->u, box, x->th.radius, 1, ux__c(x, UX_BORDER_SUBTLE));
                } else {
                    y += rows * clh + pad * 2 + size * 0.7f;
                    p = *q ? (strchr(q, '\n') ? strchr(q, '\n') + 1 : q + strlen(q)) : q;
                }
            }
            top = false;
            continue;
        }
        if (t[0] == '#') {                // a heading
            int h = 0;
            while (h < r && t[h] == '#') h++;
            if (h <= 6 && (h == r || t[h] == ' ')) {
                static const float scale[6] = { 1.7f, 1.4f, 1.2f, 1.07f, 1.0f, 0.95f };
                float hs = roundf(size * scale[h - 1]), hl = roundf(hs * 1.35f);
                const char *ht = t + h;
                int hn = r - h;
                while (hn && *ht == ' ') { ht++; hn--; }
                while (hn && (ht[hn - 1] == '#' || ht[hn - 1] == ' ')) hn--;
                if (!top) y += size * (h <= 2 ? 1.1f : 0.8f);
                ux__md_inline(m, ht, hn, h <= 3 ? UX_HEAD : UX_MEDIUM, h >= 5 ? dim : body, -1);
                y = ux__md_flow(m, x0, w, y, hs, hl);
                if (h <= 2) { ui2d_rect_fill(x->u, (ui2d_rect){ x0, y + 3, w, 1 }, 0, ux__c(x, UX_BORDER_SUBTLE)); y += 6; }
                y += size * 0.4f;
                p = next; top = false;
                continue;
            }
        }
        if (ux__md_rule(t, r)) {
            y += size * 0.5f;
            ui2d_rect_fill(x->u, (ui2d_rect){ x0, y, w, 1 }, 0, ux__c(x, UX_BORDER));
            y += size * 0.9f;
            p = next; top = false;
            continue;
        }
        if (t[0] == '|') {                // a table: its rows, the header's under-line skipped
            const char *rows[256];
            int rn[256], nr = 0;
            const char *q = p;
            while (*q && nr < 256) {
                const char *qe = strchr(q, '\n');
                int qn = qe ? (int)(qe - q) : (int)strlen(q), qr;
                if (qn && q[qn - 1] == '\r') qn--;
                const char *qt = ux__md_skip(q, qn, &qr);
                if (!qr || qt[0] != '|') break;
                bool sep = true;
                for (int c = 0; c < qr; c++) if (!strchr("|-: ", qt[c])) sep = false;
                if (!sep) { rows[nr] = qt; rn[nr] = qr; nr++; }
                q = qe ? qe + 1 : q + strlen(q);
            }
            p = q;
            const char *cs[16]; int cn[16];
            int ncol = 0;
            float nat[16] = { 0 };
            const ui2d_font *rf = ux__font(x, UX_REGULAR, size);
            for (int k = 0; k < nr; k++) {
                int c = ux__md_cells(rows[k], rn[k], cs, cn, 16);
                if (c > ncol) ncol = c;
                for (int j = 0; j < c; j++) { float tw = rf ? ui2d_text_size(rf, size, cs[j], cn[j]).x + 20 : cn[j] * 8.0f; if (tw > nat[j]) nat[j] = tw; }
            }
            if (!ncol) continue;
            float sum = 0, cx[17];
            for (int j = 0; j < ncol; j++) sum += nat[j];
            float k = sum > w ? w / sum : 1;
            cx[0] = x0;
            for (int j = 0; j < ncol; j++) cx[j + 1] = cx[j] + fmaxf(40, nat[j] * k);
            if (!top) y += size * 0.3f;
            float tlh = roundf(size * 1.45f), y0 = y;
            for (int i = 0; i < nr; i++) {
                int c = ux__md_cells(rows[i], rn[i], cs, cn, 16);
                float bottom = y + tlh;
                for (int pass = 0; pass < 2; pass++) {   // (the cells' height first, then the row's fill under them)
                    if (pass == 1) {
                        if (i == 0) ui2d_rect_fill(x->u, (ui2d_rect){ x0, y, cx[ncol] - x0, bottom - y + 4 }, 0, ux__c(x, UX_RAISED));
                        else if (i & 1) ui2d_rect_fill(x->u, (ui2d_rect){ x0, y, cx[ncol] - x0, bottom - y + 4 }, 0, (ui2d_color){ 255, 255, 255, 5 });
                    }
                    for (int j = 0; j < c && j < ncol; j++) {
                        ux__md_inline(m, cs[j], cn[j], i == 0 ? UX_HEAD : UX_REGULAR, i == 0 ? body : dim, -1);
                        if (pass == 0) {      // (measured: drawn out of view)
                            ui2d_rect keep = m->vis;
                            m->vis = (ui2d_rect){ -1e9f, -1e9f, 0, 0 };
                            int hl = m->hot_link;
                            const char *ck = m->clicked;
                            float b = ux__md_flow(m, cx[j] + 8, cx[j + 1] - cx[j] - 14, y + 2, size, tlh);
                            m->vis = keep; m->hot_link = hl; m->clicked = ck;
                            if (b > bottom) bottom = b;
                        } else ux__md_flow(m, cx[j] + 8, cx[j + 1] - cx[j] - 14, y + 2, size, tlh);
                    }
                    m->nruns = 0;
                }
                y = bottom + 4;
                ui2d_rect_fill(x->u, (ui2d_rect){ x0, y - 1, cx[ncol] - x0, 1 }, 0, ux__c(x, UX_BORDER_SUBTLE));
            }
            ui2d_rect_stroke(x->u, (ui2d_rect){ x0, y0, cx[ncol] - x0, y - y0 }, 2, 1, ux__c(x, UX_BORDER_SUBTLE));
            y += size * 0.7f;
            top = false;
            continue;
        }
        bool quote = t[0] == '>';
        mk = quote ? 0 : ux__md_marker(t, r, &ordered);
        // a paragraph, a list item or a quote: its lines joined (two spaces at a line's end: a break)
        float left = x0, mark_x = x0;
        int level = 0;
        if (mk) { level = ind / 2; if (level > 4) level = 4; left = x0 + 20 + level * 18; mark_x = left - 16; }
        if (quote) left = x0 + 14;
        const char *q = p;
        bool first = true;
        int lines = 0;
        while (*q) {
            const char *qe = strchr(q, '\n');
            int qn = qe ? (int)(qe - q) : (int)strlen(q), qr;
            if (qn && q[qn - 1] == '\r') qn--;
            const char *qt = ux__md_skip(q, qn, &qr);
            if (!first) {
                if (!qr) break;
                bool o2;
                if (quote) { if (qt[0] != '>') break; }
                else if (ux__md_starts(q, qn) && !(mk == 0 && ux__md_marker(qt, qr, &o2) && false)) break;
            }
            if (quote) { qt++; qr--; if (qr && *qt == ' ') { qt++; qr--; } if (qr && *qt == '>') break; }
            else if (first && mk) { qt += mk; qr -= mk; }
            if (lines++) ux__md_run(m, " ", 1, UX_REGULAR, body, -1, false);
            bool hard = qn >= 2 && q[qn - 1] == ' ' && q[qn - 2] == ' ';
            int tn = qr;
            while (tn && qt[tn - 1] == ' ') tn--;
            if (tn && qt[tn - 1] == '\\') { tn--; hard = true; }
            ux__md_inline(m, qt, tn, UX_REGULAR, quote ? dim : body, -1);
            if (hard) ux__md_run(m, "", -1, UX_REGULAR, body, -1, false);
            first = false;
            q = qe ? qe + 1 : q + strlen(q);
        }
        p = q;
        float y0 = y;
        if (mk) {
            if (y + lh >= m->vis.y && y <= m->vis.y + m->vis.h) {
                char num[16];
                if (ordered) { int k = 0; while (isdigit((unsigned char)t[k]) && k < 9) { num[k] = t[k]; k++; } num[k] = '.'; num[k + 1] = 0; }
                else snprintf(num, sizeof num, "%s", level == 0 ? "\xe2\x80\xa2" : level == 1 ? "\xe2\x97\xa6" : "\xe2\x96\xaa");
                ux_text_in(x, (ui2d_rect){ mark_x - (ordered ? 10 : 0), y, ordered ? 24 : 14, lh }, num, UX_REGULAR, size, ux__c(x, UX_TEXT3), ordered ? 1 : 0);
            }
        }
        y = ux__md_flow(m, left, x0 + w - left, y, size, lh);
        if (quote) ui2d_rect_fill(x->u, (ui2d_rect){ x0 + 2, y0 + 2, 3, y - y0 - 4 }, 1.5f, ux__c(x, UX_BORDER));
        // (a list's items close together; a paragraph's end a gap)
        bool more_items = false;
        { int rr; const char *nl = strchr(p, '\n'); const char *nt = ux__md_skip(p, nl ? (int)(nl - p) : (int)strlen(p), &rr); bool o; more_items = mk && rr && ux__md_marker(nt, rr, &o); }
        y += mk && more_items ? size * 0.15f : size * 0.6f;
        top = false;
    }
    st->mh = (float)(m->hot_link + 1);
    x->y = y;
    if (m->clicked) { snprintf(clicked, sizeof clicked, "%.*s", m->clicked_n, m->clicked); return clicked; }
    return NULL;
}

// ---- a window over everything ----------------------------------------------------------------------------------

// modal: the rest dimmed and not clicked (drawn after it: last); its title and an x; what's in it scrolled when it's
// taller than the view; its footer's buttons from the right (ux_window_button)
bool ux_window_begin(ux *x, const char *id, const char *title, bool *open, float w, float h) {
    if (open && !*open) return false;
    uint64_t wid = ux_id(x, id);
    ux__state *s = ux__find(x, wid);
    ui2d_rect a = x->area;
    float head = x->th.row + 18, foot = x->th.row + 22;
    float body = h > 0 ? h : (s->h > 0 ? s->h : 120);
    float bw = fminf(w, a.w - 40), bh = fminf(head + body + foot, a.h - 40);
    ui2d_rect box = { roundf(a.x + (a.w - bw) / 2), roundf(a.y + (a.h - bh) / 2.4f), bw, bh };
    if (s->shown != x->frame - 1) s->open = 0;   // (fresh: it fades in, rising a little)
    s->shown = x->frame;
    s->open = ux__ease(x, s->open, 1, 16);
    x->win.was_base = ui2d_layer_base(x->u, 8);   // (its layers over every panel's: a plugin's 2 and 3 too)
    x->modal_frame = x->frame;
    ui2d_layer(x->u, 0);                  // (after everything: over it)
    ui2d_rect_fill(x->u, a, 0, (ui2d_color){ 0, 0, 0, (uint8_t)(120 * s->open) });
    float fade = s->h > 0 || h > 0 ? s->open : 0;   // (never measured: not seen this frame)
    box.y += roundf((1 - fade) * 10);
    x->win.was_alpha = ui2d_set_alpha(x->u, fade);
    ui2d_interact(x->u, ux__mix(wid, 1), a);   // (the rest: not clicked)
    ui2d_rect_fill(x->u, (ui2d_rect){ box.x, box.y + 6, box.w, box.h }, x->th.radius + 4, (ui2d_color){ 0, 0, 0, 110 });
    ui2d_rect_fill(x->u, box, x->th.radius + 4, ux__c(x, UX_SURFACE));
    ui2d_rect_stroke(x->u, box, x->th.radius + 4, 1, ux__c(x, UX_BORDER));
    ui2d_interact(x->u, ux__mix(wid, 2), box);
    ux_text_in(x, (ui2d_rect){ box.x + 18, box.y + 4, box.w - 60, head - 4 }, title, UX_HEAD, x->th.text + 2, ux__c(x, UX_TEXT), -1);
    if (open && ux_icon_button(x, (ui2d_rect){ box.x + box.w - 34, box.y + (head - 22) / 2 + 2, 22, 22 }, "win_close", "\xee\x86\xb2", UX_TEXT3)) *open = false;
    x->win.id = wid; x->win.box = box; x->win.foot = (ui2d_rect){ box.x + 14, box.y + box.h - foot + 6, box.w - 28, x->th.row + 2 };
    x->win.x0 = x->x0; x->win.w = x->w; x->win.y = x->y; x->win.indent = x->indent; x->win.open = open; x->win.on = true; x->win.body = true;
    ui2d_rect inner = { box.x + 18, box.y + head, box.w - 36, box.h - head - foot };
    ux_push_id(x, id);
    ux_column_begin(x, inner);
    ux_scroll_begin(x, "win_body", inner);
    return true;
}
static void ux__window_body_end(ux *x) {   // (what's in it ends: its height kept, its clip gone; the footer's next)
    if (!x->win.body) return;
    x->win.body = false;
    ux_scroll_end(x);
    ux__state *sc = ux__find(x, ux_id(x, "win_body"));
    ux_column_end(x);
    ux_pop_id(x);
    ux__find(x, x->win.id)->h = sc->h + 4;   // (as tall as what's in it, next frame)
}
bool ux_window_button(ux *x, const char *label, const char *icon, bool primary) {
    if (!x->win.on) return false;
    ux__window_body_end(x);
    ui2d_rect b = ux_cut(&x->win.foot, 1, ux_button_w(x, icon, label), 8);
    return ux_button_in(x, b, label, icon, label, UX_TEXT, primary, true);
}
ui2d_rect ux_window_footer(ux *x) { ux__window_body_end(x); return x->win.foot; }   // (what's left of it: a menu button, words)
void ux_window_end(ux *x) {
    if (!x->win.on) return;
    ux__window_body_end(x);
    if (x->win.open && ux_key(x, 27, false)) *x->win.open = false;   // (Esc: closed)
    ui2d_rect_fill(x->u, (ui2d_rect){ x->win.box.x, x->win.box.y + x->win.box.h - (x->th.row + 22), x->win.box.w, 1 }, 0, ux__c(x, UX_BORDER_SUBTLE));
    x->x0 = x->win.x0; x->w = x->win.w; x->y = x->win.y; x->indent = x->win.indent;
    ui2d_set_alpha(x->u, x->win.was_alpha);
    ui2d_layer_base(x->u, x->win.was_base);
    x->win.on = false;
}

// ---- a table ------------------------------------------------------------------------------------------------------

// its header: the titles, a line between two dragged: the widths (each column's in its own state's h; 0: an equal
// share), a double-click on one: as at first. Its rows under it, scrolled: striped, hovered lit, the selected lit
void ux_table_begin(ux *x, const char *id, ui2d_rect r, const char *const *titles, int ncols) {
    if (ncols > UX__TCOLS) ncols = UX__TCOLS;
    if (ncols < 1) ncols = 1;
    uint64_t tid = ux_id(x, id);
    x->tbl.id = tid; x->tbl.ncols = ncols; x->tbl.row = 0; x->tbl.cell = 0; x->tbl.on = true;
    x->tbl.rh = roundf(x->th.row - 2);
    ui2d_rect head = ux_cut(&r, 2, x->tbl.rh + 2, 0);
    float share = r.w / ncols;            // (the columns' widths: as dragged, or an equal share; the last the rest)
    float at = r.x;
    for (int c = 0; c < ncols; c++) {
        ux__state *cs = ux__find(x, ux__mix(tid, (uint64_t)c + 1));
        float w = cs->h > 0 ? cs->h : share;
        x->tbl.cx[c] = at;
        at += c == ncols - 1 ? fmaxf(r.x + r.w - at, 24) : w;
    }
    x->tbl.cx[ncols] = fmaxf(at, r.x + r.w);
    ui2d_rect_fill(x->u, head, x->th.radius, ux__c(x, UX_RAISED));
    for (int c = 0; c < ncols; c++) {
        ui2d_rect hr = { x->tbl.cx[c] + 8, head.y, x->tbl.cx[c + 1] - x->tbl.cx[c] - 14, head.h };
        ux_text_in(x, hr, titles && titles[c] ? titles[c] : "", UX_MEDIUM, x->th.text_sm, ux__c(x, UX_TEXT2), -1);
        if (c == ncols - 1) break;
        ui2d_rect grip = { x->tbl.cx[c + 1] - 4, head.y, 8, head.h };
        uint64_t gid = ux__mix(tid, 1000 + (uint64_t)c);
        ux__state *gs = ux__find(x, gid);
        ui2d_item it = ui2d_interact(x->u, gid, grip);
        ux__state *cs = ux__find(x, ux__mix(tid, (uint64_t)c + 1));
        if (it.pressed) gs->scroll = x->tbl.cx[c + 1] - x->tbl.cx[c];   // (its width when pressed)
        if (it.dragging) cs->h = fmaxf(32, gs->scroll + it.drag.x);
        if (it.double_clicked) for (int k = 0; k < ncols; k++) ux__find(x, ux__mix(tid, (uint64_t)k + 1))->h = 0;
        gs->hot = ux__ease(x, gs->hot, it.hovered || it.dragging ? 1 : 0, 16);
        ui2d_color lc = ux__mixc(ux__c(x, UX_BORDER_SUBTLE), ux__c(x, UX_ACCENT), gs->hot);
        ui2d_rect_fill(x->u, (ui2d_rect){ x->tbl.cx[c + 1] - 0.5f, head.y + 4, 1, head.h - 8 }, 0, lc);
    }
    x->tbl.area = r;
    ux_column_begin(x, r);
    ux_scroll_begin(x, "table_rows", r);
}
bool ux_table_row(ux *x, bool selected) {
    if (!x->tbl.on) return false;
    ui2d_rect rr = { x->tbl.area.x, x->y, x->tbl.area.w, x->tbl.rh };
    x->y += x->tbl.rh;
    x->tbl.rr = rr;
    x->tbl.cell = 0;
    int i = x->tbl.row++;
    bool shown = rr.y + rr.h > x->tbl.area.y && rr.y < x->tbl.area.y + x->tbl.area.h;
    if (!shown) { x->tbl.cell = -1; return false; }   // (out of view: neither drawn nor clicked)
    ux__state *s;
    ui2d_rect hit = rr;                   // (its part in view: none of it over the header)
    float top = fmaxf(hit.y, x->tbl.area.y), bot = fminf(hit.y + hit.h, x->tbl.area.y + x->tbl.area.h);
    hit.y = top; hit.h = bot - top;
    ui2d_item it = ux__interact(x, ux__mix(x->tbl.id, 100000 + (uint64_t)i), hit, &s);
    if (i & 1) ui2d_rect_fill(x->u, rr, 0, (ui2d_color){ 255, 255, 255, 6 });
    if (selected) {
        ui2d_rect_fill(x->u, rr, x->th.radius, ux__c(x, UX_ACCENT_SUBTLE));
        ui2d_rect_fill(x->u, (ui2d_rect){ rr.x, rr.y + 4, 2, rr.h - 8 }, 1, ux__c(x, UX_ACCENT));
    } else if (s->hot > 0.01f) ui2d_rect_fill(x->u, rr, x->th.radius, ux__mixc((ui2d_color){ 255, 255, 255, 0 }, ux__c(x, UX_HOVER), s->hot));
    return it.clicked && it.button == 0;
}
void ux_table_cell(ux *x, const char *text, ui2d_color c) {
    if (!x->tbl.on || x->tbl.cell < 0 || x->tbl.cell >= x->tbl.ncols) return;
    int k = x->tbl.cell++;
    ui2d_rect cr = { x->tbl.cx[k] + 8, x->tbl.rr.y, x->tbl.cx[k + 1] - x->tbl.cx[k] - 14, x->tbl.rr.h };
    ux_text_in(x, cr, text, UX_REGULAR, x->th.text_sm + 0.5f, c, -1);
}
void ux_table_reveal(ux *x, int row) {   // a row in view (the arrows moved to it): its table's scroll brought there
    if (!x->tbl.on || !x->nscrolls) return;
    ux__state *s = ux__find(x, x->scrolls[x->nscrolls - 1].id);
    float top = row * x->tbl.rh, h = x->tbl.area.h;
    if (top < s->scroll_to) s->scroll_to = top;
    else if (top + x->tbl.rh > s->scroll_to + h) s->scroll_to = top + x->tbl.rh - h;
}
void ux_table_end(ux *x) {
    if (!x->tbl.on) return;
    ux_scroll_end(x);
    ux_column_end(x);
    x->tbl.on = false;
}

// ---- fields on their own, typing in place --------------------------------------------------------------------------

void ux_edit_begin(ux *x, uint64_t id, const char *text) { ux__edit_open(x, id, text); }
int ux_edit_chord(ux *x) { int k = (int)x->edit_chord; x->edit_chord = 0; return k; }
int ux_edit_enter_mods(const ux *x) { return x->edit_enter_mods; }
void ux_edit_begin_all(ux *x, uint64_t id, const char *text) { ux__edit_open(x, id, text); x->caret = (int)strlen(x->edit); x->anchor = 0; }   // (all of it chosen)
bool ux_editing(const ux *x, uint64_t id) { return x->edit_id == id; }
int ux_edit_inline(ux *x, uint64_t id, ui2d_rect r, char *buf, int cap) {
    int e = ux__edit_field(x, id, r, UX_REGULAR);
    if (e > 0 && cap > 0) { size_t n = strlen(x->edit); if (n >= (size_t)cap) n = (size_t)cap - 1; memcpy(buf, x->edit, n); buf[n] = 0; }
    return e;
}

bool ux_input(ux *x, const char *id, ui2d_rect r, char *buf, int cap, const char *hint) {
    uint64_t fid = ux_id(x, id);
    if (x->edit_id == fid) {              // (typing: what's typed is its text at once)
        bool ch = strcmp(buf, x->edit) != 0;
        snprintf(buf, (size_t)cap, "%s", x->edit);
        int e = ux__edit_field(x, fid, r, UX_REGULAR);
        if (e < 0) { bool had = buf[0] != 0; buf[0] = 0; return had || ch; }   // (Escape: emptied)
        return ch;
    }
    ux__state *s;
    ui2d_item it = ux__interact(x, fid, r, &s);
    if (it.hovered) x->cursor = UX_CURSOR_TEXT;
    if (it.clicked && it.button == 0) ux__edit_open(x, fid, buf);
    ux__field_bg(x, r, s->hot, false, NULL);
    if (buf[0]) ux_text_in(x, (ui2d_rect){ r.x + 6, r.y, r.w - 10, r.h }, buf, UX_REGULAR, x->th.text, ux__c(x, UX_TEXT), -1);
    else if (hint) ux_text_in(x, (ui2d_rect){ r.x + 6, r.y, r.w - 10, r.h }, hint, UX_REGULAR, x->th.text, ux__c(x, UX_TEXT3), -1);
    return false;
}

int ux_line(ux *x, const char *id, ui2d_rect r, char *buf, int cap, const char *hint, const char *icon) {
    uint64_t fid = ux_id(x, id);
    float ix = icon ? 20 : 0;
    ui2d_rect tr = { r.x + ix, r.y, r.w - ix, r.h };
    int got = 0;
    if (x->edit_id == fid) {
        bool enter = x->edit_commit;
        if (x->edit_key) {                // (up, down: the caller's history; ux_line_set puts it in)
            got = x->edit_key == SDLK_UP ? UX_LINE_UP : UX_LINE_DOWN;
            x->edit_key = 0;
        }
        snprintf(buf, (size_t)cap, "%s", x->edit);
        ux__field_bg(x, r, 1, true, NULL);
        int e = ux__edit_field_ex(x, fid, tr, UX_MONO, false);   // (its box: the whole line's, the icon in it)
        if (e > 0 && enter) { got = UX_LINE_ENTER; ux__edit_open(x, fid, ""); }   // (Enter: the line's; still typing)
        if (e < 0) got = UX_LINE_ESCAPE;   // (Escape: the keyboard given back, the text kept)
    } else {
        ux__state *s;
        ui2d_item it = ux__interact(x, fid, r, &s);
        if (it.hovered) x->cursor = UX_CURSOR_TEXT;
        if (it.clicked && it.button == 0) ux__edit_open(x, fid, buf);
        ux__field_bg(x, r, s->hot, false, NULL);
        if (buf[0]) ux_text_in(x, (ui2d_rect){ tr.x + 6, tr.y, tr.w - 10, tr.h }, buf, UX_MONO, x->th.text, ux__c(x, UX_TEXT), -1);
        else if (hint) ux_text_in(x, (ui2d_rect){ tr.x + 6, tr.y, tr.w - 10, tr.h }, hint, UX_REGULAR, x->th.text, ux__c(x, UX_TEXT3), -1);
    }
    if (icon) ux__icon(x, (ui2d_rect){ r.x + 2, r.y, 20, r.h }, icon, 13, ux__c(x, x->edit_id == fid ? UX_ACCENT : UX_TEXT3));
    return got;
}
void ux_line_set(ux *x, const char *id, const char *text) {
    uint64_t fid = ux_id(x, id);
    if (x->edit_id != fid) return;
    snprintf(x->edit, sizeof x->edit, "%s", text);
    x->caret = x->anchor = (int)strlen(x->edit);
}
void ux_focus(ux *x, const char *id, const char *text) {
    uint64_t fid = ux_id(x, id);
    if (x->edit_id != fid) ux__edit_open(x, fid, text ? text : "");
    else if (text) snprintf(x->edit, sizeof x->edit, "%s", text);
    x->caret = (int)strlen(x->edit); x->anchor = 0;   // (all of it chosen: typing replaces it)
}

// ---- tabs ----------------------------------------------------------------------------------------------------------

#define UX__I_X   "\xee\x86\xb2"
#define UX__I_DOT "\xee\x91\x8f"
int ux_tabs(ux *x, const char *id, ui2d_rect r, const ux_tab *tabs, int n, int at, int *close) { return ux_tabs_ex(x, id, r, tabs, n, at, close, NULL); }
static float ux__tabs_widths(ux *x, ui2d_rect r, const ux_tab *tabs, int n, int at, float *w) {   // -> how much narrower each (1: as wide as it wants)
    float pad = 10, iw = 18, xw = 18, want = 0;
    for (int i = 0; i < n; i++) {
        w[i] = pad * 2 + 4 + ux_text_w(x, at == i ? UX_MEDIUM : UX_REGULAR, x->th.text, tabs[i].label) + (tabs[i].icon ? iw : 0) + (tabs[i].closable || tabs[i].dirty ? xw : 0);
        want += w[i] + 2;
    }
    return want > r.w && want > 0 ? r.w / want : 1;   // (too many: each narrower, its label cut)
}
void ux_tabs_edges(ux *x, ui2d_rect r, const ux_tab *tabs, int n, int at, float *xs) {   // each tab's left, and the last's right (n + 1)
    float w[64];
    if (n > 64) n = 64;
    float k = ux__tabs_widths(x, r, tabs, n, at, w), tx = r.x;
    for (int i = 0; i < n; i++) { xs[i] = roundf(tx); tx += w[i] * k + 2; }
    xs[n] = tx - 2;
}
int ux_tabs_icon(ux *x) { int t = x->tab_icon; x->tab_icon = -1; return t; }
int ux_tabs_menu(ux *x, ui2d_vec2 *at) { int t = x->tab_menu; x->tab_menu = -1; if (at) *at = x->tab_menu_at; return t; }
int ux_tabs_ex(ux *x, const char *id, ui2d_rect r, const ux_tab *tabs, int n, int at, int *close, int *drag) {
    if (close) *close = -1;
    x->tab_menu = x->tab_icon = -1;
    if (drag) *drag = -1;
    int picked = -1;
    ux_push_id(x, id);
    ux__state *bs = ux__find(x, ux_id(x, "bar"));
    float pad = 10, iw = 18, xw = 18, w[64];
    if (n > 64) n = 64;
    float k = ux__tabs_widths(x, r, tabs, n, at, w);
    float tx = r.x, ul_x = 0, ul_w = 0;
    ui2d_rect_fill(x->u, (ui2d_rect){ r.x, r.y + r.h - 1, r.w, 1 }, 0, ux__c(x, UX_BORDER_SUBTLE));
    for (int i = 0; i < n; i++) {
        ui2d_rect tr = { roundf(tx), r.y, roundf(w[i] * k), r.h - 1 };
        tx += w[i] * k + 2;
        ux_push_idi(x, i);
        ux__state *s;
        ui2d_item it = ux__interact(x, ux_id(x, "tab"), tr, &s);
        bool on = i == at;
        s->open = ux__ease(x, s->open, on ? 1 : 0, 18);
        if (s->open > 0.01f || s->hot > 0.01f) {
            ui2d_color bg = ux__mixc(ux__c(x, UX_BG), ux__c(x, UX_RAISED), fmaxf(s->open, s->hot * 0.5f));
            ui2d_rect_fill(x->u, tr, x->th.radius, bg);
        }
        if (on) { ul_x = tr.x; ul_w = tr.w; }
        float lx = tr.x + pad * k;
        ui2d_color tc = ux__mixc(ux__c(x, UX_TEXT2), ux__c(x, UX_TEXT), fmaxf(s->open, s->hot));
        if (tabs[i].icon && tabs[i].icon_tip) {
            ui2d_rect ir = { lx - 5, tr.y + (tr.h - 20) / 2, 22, 20 };
            if (ux_icon_button(x, ir, "icon", tabs[i].icon, on ? UX_TEXT : UX_TEXT2)) x->tab_icon = i;
            ux_tip(x, ir, "icon_tip", tabs[i].icon_tip);
            lx += iw;
        } else if (tabs[i].icon) { ux__icon(x, (ui2d_rect){ lx - 2, tr.y, 16, tr.h }, tabs[i].icon, 13, tc); lx += iw; }
        float right = tr.x + tr.w - pad * k;
        bool second = tabs[i].closable || tabs[i].dirty;
        if (second) right -= xw;
        ux_text_in(x, (ui2d_rect){ lx, tr.y, right - lx, tr.h }, tabs[i].label, on ? UX_MEDIUM : UX_REGULAR, x->th.text, tc, -1);
        if (second) {                     // (its second icon: unsaved, a dot; hovered, the x that closes it)
            ui2d_rect xr = { right + 2, tr.y + (tr.h - 16) / 2, 16, 16 };
            ui2d_vec2 mm = ui2d_mouse(x->u);   // (the mouse over the tab, its x's button included: not the tab's hover, which the x takes)
            bool over = ui2d_get_input(x->u)->mouse_in && mm.x >= tr.x && mm.x < tr.x + tr.w && mm.y >= tr.y && mm.y < tr.y + tr.h;
            bool show_x = tabs[i].closable && (over || (on && !tabs[i].dirty));
            if (show_x) {
                if (ux_icon_button(x, xr, "close", UX__I_X, UX_TEXT3) && close) *close = i;
            } else if (tabs[i].dirty) ux__icon(x, xr, UX__I_DOT, 16, ux__c(x, UX_TEXT));
        }
        if (it.pressed && it.button == 0) picked = i;   // (pressed: shown at once, so a drag drags it shown)
        if (drag && it.dragging && it.button == 0 && fabsf(it.drag.x) + fabsf(it.drag.y) > 6) *drag = i;
        if (it.released && it.button == 2 && it.hovered && tabs[i].closable && close) *close = i;   // (a middle click: closed)
        if (it.clicked && it.button == 1) { x->tab_menu = i; x->tab_menu_at = (ui2d_vec2){ tr.x, tr.y + tr.h }; picked = i; }   // (a right click: its menu, ux_tabs_menu)
        if (tabs[i].tip && s->hot > 0.95f && x->now - s->born > 0) (void)0;
        ux_pop_id(x);
    }
    if (ul_w > 0) {                       // the shown one's line under it, sliding to it (from the strip's left: a strip
        ul_x -= r.x;                      // moved or resized, as by a window resized or a splitter dragged, takes it along)
        if (bs->h <= 0) { bs->scroll = ul_x; bs->h = ul_w; }
        bs->scroll = ux__ease(x, bs->scroll, ul_x, 20); bs->h = ux__ease(x, bs->h, ul_w, 20);
        ui2d_rect_fill(x->u, (ui2d_rect){ r.x + bs->scroll + 4, r.y + r.h - 2, bs->h - 8, 2 }, 1, ux__c(x, UX_ACCENT));
    }
    ux_pop_id(x);
    return picked;
}
#undef UX__I_X
#undef UX__I_DOT

// ---- the log: a ring of lines, and its view ----------------------------------------------------------------------

void ux_log_init(ux_log *l, int lines, size_t text) {
    memset(l, 0, sizeof *l);
    l->lines = calloc((size_t)lines, sizeof *l->lines); l->cap = lines;
    l->text = malloc(text); l->text_cap = (uint32_t)text;
}
void ux_log_free(ux_log *l) { free(l->lines); free(l->text); memset(l, 0, sizeof *l); }
static void ux__log_drop(ux_log *l) {
    l->level_count[l->lines[l->first].level]--;
    l->first = (l->first + 1) % l->cap; l->count--;
}
static void ux__log_one(ux_log *l, int level, const char *t, int len) {
    while (len && (t[len - 1] == '\r' || t[len - 1] == ' ')) len--;
    if ((uint32_t)len + 1 > l->text_cap) len = (int)l->text_cap - 1;
    if (l->text_end + (uint32_t)len + 1 > l->text_cap) {   // (the end reached: from the start again, the last lap's rest dropped)
        while (l->count && l->lines[l->first].off >= l->text_end) ux__log_drop(l);
        l->text_end = 0;
    }
    uint32_t a = l->text_end, b = a + (uint32_t)len + 1;
    while (l->count) {                    // (the oldest lines where this one goes, or one too many: dropped)
        ux_log_line *o = &l->lines[l->first];
        bool over = o->off < b && o->off + o->len + 1 > a;
        if (!over && l->count < l->cap) break;
        ux__log_drop(l);
    }
    ux_log_line *n = &l->lines[(l->first + l->count) % l->cap];
    n->off = a; n->len = (uint32_t)len; n->time = l->now; n->level = (uint8_t)level;
    for (int i = 0; i < len; i++) l->text[a + i] = (unsigned char)t[i] < 32 ? ' ' : t[i];   // (tabs and the rest: spaces)
    l->text[a + len] = 0;
    l->text_end = b; l->count++; l->total++; l->level_count[level]++;
}
void ux_log_text(ux_log *l, int level, const char *text) {
    if (!l->lines || !text) return;
    if (level < 0) level = 0;
    if (level >= UX_LOG_LEVELS) level = UX_LOG_LEVELS - 1;
    for (;;) {                            // (each line of it a line: a compiler's messages, one a line)
        const char *nl = strchr(text, '\n');
        int len = nl ? (int)(nl - text) : (int)strlen(text);
        if (len || !nl) ux__log_one(l, level, text, len);
        if (!nl || !nl[1]) break;
        text = nl + 1;
    }
}
void ux_log_add(ux_log *l, int level, const char *fmt, ...) {
    char t[4096];
    va_list ap;
    va_start(ap, fmt); vsnprintf(t, sizeof t, fmt, ap); va_end(ap);
    ux_log_text(l, level, t);
}
void ux_log_clear(ux_log *l) { l->first = l->count = 0; l->text_end = 0; memset(l->level_count, 0, sizeof l->level_count); }
const char *ux_log_get(const ux_log *l, int i, int *level, double *time) {
    if (i < 0 || i >= l->count) return NULL;
    const ux_log_line *n = &l->lines[(l->first + i) % l->cap];
    if (level) *level = n->level;
    if (time) *time = n->time;
    return l->text + n->off;
}

static bool ux__log_shown(const ux_log_view *v, const char *t, int level) {
    return !v->hide[level] && (!v->search[0] || SDL_strcasestr(t, v->search));
}
static void ux__log_stamp(char *o, size_t n, double t) {
    int ms = (int)(t * 1000), h = ms / 3600000, m = ms / 60000 % 60, sec = ms / 1000 % 60;
    snprintf(o, n, "%02d:%02d:%02d.%03d", h, m, sec, ms % 1000);
}
static void ux__log_copy(const ux_log *l, const ux_log_view *v, bool only_sel) {
    size_t cap = l->text_cap + (size_t)l->count * 16 + 1, n = 0;
    char *out = malloc(cap);
    if (!out) return;
    uint64_t base = l->total - (uint64_t)l->count, a = v->sel_a < v->sel_b ? v->sel_a : v->sel_b, b = v->sel_a < v->sel_b ? v->sel_b : v->sel_a;
    for (int i = 0; i < l->count; i++) {
        int lv; double tm;
        const char *t = ux_log_get(l, i, &lv, &tm);
        if (!ux__log_shown(v, t, lv)) continue;
        if (only_sel && (base + (uint64_t)i < a || base + (uint64_t)i > b)) continue;
        char st[24] = "";
        if (v->timestamps) { ux__log_stamp(st, sizeof st, tm); strcat(st, "  "); }
        n += (size_t)snprintf(out + n, cap - n, "%s%s\n", st, t);
        if (n >= cap) { n = cap - 1; break; }
    }
    out[n] = 0;
    SDL_SetClipboardText(out);
    free(out);
}
// a chip: a toggle with its label (and its icon), lit while on
static bool ux__chip(ux *x, ui2d_rect r, uint64_t id, const char *icon, const char *label, bool on, ux_token tint) {
    ux__state *s;
    ui2d_item it = ux__interact(x, id, r, &s);
    s->open = ux__ease(x, s->open, on ? 1 : 0, 18);
    ui2d_color bg = ux__mixc(ux__c(x, UX_BG), ux__c(x, UX_RAISED), s->open);
    bg = ux__mixc(bg, (ui2d_color){ 255, 255, 255, 255 }, 0.05f * s->hot);
    ui2d_rect_fill(x->u, r, x->th.radius, bg);
    ui2d_rect_stroke(x->u, r, x->th.radius, 1, ux__mixc(ux__c(x, UX_BORDER_SUBTLE), ux__c(x, UX_BORDER), s->open));
    ui2d_color tc = ux__mixc(ux__c(x, UX_TEXT3), ux__c(x, UX_TEXT), s->open);
    float lx = r.x + 7;
    if (icon) { ux__icon(x, (ui2d_rect){ lx - 1, r.y, 16, r.h }, icon, 12, ux__mixc(ux__c(x, UX_TEXT3), ux__c(x, tint), s->open)); lx += 17; }
    ux_text_in(x, (ui2d_rect){ lx, r.y, r.x + r.w - lx - 4, r.h }, label, UX_REGULAR, x->th.text_sm, tc, -1);
    return it.clicked && it.button == 0;
}
float ux_chip_w(ux *x, const char *icon, const char *label) { return ux_text_w(x, UX_REGULAR, x->th.text_sm, label) + 14 + (icon ? 17 : 0); }
bool ux_chip(ux *x, ui2d_rect r, const char *id, const char *icon, const char *label, bool on) { return ux__chip(x, r, ux_id(x, id), icon, label, on, UX_ACCENT); }

#define UX__I_TRACE "\xee\x91\x8f"         /* dot */
#define UX__I_DEBUG "\xee\x88\x8c"         /* bug */
#define UX__I_INFO  "\xee\x83\xb9"
#define UX__I_WARN  "\xee\x86\x93"
#define UX__I_ERROR "\xee\x82\x84"
#define UX__I_DOWN  "\xee\x81\x82"
#define UX__I_COPY  "\xee\x82\x9e"
#define UX__I_TRASH "\xee\x86\x8e"
#define UX__I_CHECK "\xee\x81\xac"

const char *ux_log_show(ux *x, const char *id, ui2d_rect r, ux_log *l, ux_log_view *v) {
    static char picked[1024];
    const char *out = NULL;
    static const char *const names[UX_LOG_LEVELS] = { "Trace", "Debug", "Info", "Warn", "Error" };
    static const char *const icons[UX_LOG_LEVELS] = { UX__I_TRACE, UX__I_DEBUG, UX__I_INFO, UX__I_WARN, UX__I_ERROR };
    static const ux_token tints[UX_LOG_LEVELS] = { UX_TEXT3, UX_TEXT2, UX_TEXT2, UX_WARNING, UX_DANGER };
    ux_push_id(x, id);
    float rowh = x->th.row, gap = 4;
    int shown = 0;
    for (int i = 0; i < l->count; i++) { int lv; const char *t = ux_log_get(l, i, &lv, NULL); shown += ux__log_shown(v, t, lv); }
    ui2d_rect list = r;
    if (!v->no_bar) {                     // the bar: the levels (their counts), the search, follow, copy, clear
        ui2d_rect bar = { r.x, r.y, r.w, rowh };
        float bx = bar.x, right = bar.x + bar.w - 3 * (rowh + 2);
        for (int k = 0; k < UX_LOG_LEVELS; k++) {
            char lab[32];
            if (l->level_count[k]) snprintf(lab, sizeof lab, "%s %d", names[k], l->level_count[k]); else snprintf(lab, sizeof lab, "%s", names[k]);
            float w = ux_chip_w(x, icons[k], lab);
            if (bx + w > right - 90) { w = 28; lab[0] = 0; }   // (narrow: its icon only)
            ux_push_idi(x, k);
            if (ux__chip(x, (ui2d_rect){ bx, bar.y + 1, w, bar.h - 2 }, ux_id(x, "level"), icons[k], lab, !v->hide[k], tints[k])) v->hide[k] = !v->hide[k];
            ux_pop_id(x);
            bx += w + 3;
        }
        bx += gap;
        ui2d_rect sr = { bx, bar.y + 1, right - bx - gap, bar.h - 2 };
        if (sr.w > 40) {
            ux_input(x, "search", sr, v->search, sizeof v->search, "Search");
            if (v->search[0] && x->edit_id != ux_id(x, "search")) {
                char f[24]; snprintf(f, sizeof f, "%d found", shown);
                ux_text_in(x, (ui2d_rect){ sr.x, sr.y, sr.w - 8, sr.h }, f, UX_REGULAR, x->th.text_sm, ux__c(x, UX_TEXT3), 1);
            }
        }
        float ix = bar.x + bar.w - 3 * (rowh + 2);
        ui2d_rect fr = { ix, bar.y + 1, rowh, bar.h - 2 };
        if (!v->unfollow) ui2d_rect_fill(x->u, fr, x->th.radius, ux__c(x, UX_ACCENT_SUBTLE));
        if (ux_icon_button(x, fr, "follow", UX__I_DOWN, v->unfollow ? UX_TEXT3 : UX_ACCENT)) { v->unfollow = !v->unfollow; if (!v->unfollow) ux_scroll_set(x, "lines", 1e9f, false); }
        ux__state *cs = ux__find(x, ux_id(x, "copied"));
        bool recent = cs->h > 0 && (float)x->now - cs->h < 1.0f;
        if (ux_icon_button(x, (ui2d_rect){ ix + rowh + 2, bar.y + 1, rowh, bar.h - 2 }, "copy", recent ? UX__I_CHECK : UX__I_COPY, recent ? UX_SUCCESS : UX_TEXT2)) {
            ux__log_copy(l, v, v->sel); cs->h = (float)x->now;
        }
        if (ux_icon_button(x, (ui2d_rect){ ix + 2 * (rowh + 2), bar.y + 1, rowh, bar.h - 2 }, "clear", UX__I_TRASH, UX_TEXT2)) { ux_log_clear(l); v->sel = false; }
        list.y += rowh + gap; list.h -= rowh + gap;
    }
    // the lines: only those in view drawn
    const ui2d_font *f = ux__font(x, UX_REGULAR, x->th.text), *fm = ux__font(x, UX_MONO, x->th.text_sm);
    float lh = roundf(x->th.text * 1.7f), most = 0, at = ux_scroll_get(x, "lines", &most);
    const ui2d_input *in = ui2d_get_input(x->u);
    bool over = ux_mouse_over(x, list);
    if (over && in->wheel_y > 0 && !v->unfollow) v->unfollow = true;   // (scrolled up: the newest not followed)
    if (v->unfollow && over && in->wheel_y < 0 && at >= most - list.h - lh) v->unfollow = false;   // (back at the bottom)
    if (!v->unfollow) ux_scroll_set(x, "lines", 1e9f, false);
    ux_scroll_begin(x, "lines", list);
    uint64_t lid = ux_id(x, "lines");
    float y0 = x->y, top = list.y - y0, tw = 0;
    if (v->timestamps && fm) tw = ui2d_text_size(fm, x->th.text_sm, "00:00:00.000", 12).x + 10;
    int first = (int)floorf(fmaxf(0, top) / lh), row = 0;
    uint64_t base = l->total - (uint64_t)l->count, sa = v->sel_a < v->sel_b ? v->sel_a : v->sel_b, sb = v->sel_a < v->sel_b ? v->sel_b : v->sel_a;
    for (int i = 0; i < l->count; i++) {
        int lv; double tm;
        const char *t = ux_log_get(l, i, &lv, &tm);
        if (!ux__log_shown(v, t, lv)) continue;
        int me = row++;
        if (me < first) continue;
        float y = y0 + me * lh;
        if (y > list.y + list.h) continue;
        uint64_t seq = base + (uint64_t)i;
        ui2d_rect rr = { list.x, y, list.w - 6, lh };
        ui2d_item it = ui2d_interact(x->u, ux__mix(lid, seq), rr);
        bool sel = v->sel && seq >= sa && seq <= sb;
        if (it.clicked && it.button == 0) {
            if ((SDL_GetModState() & SDL_KMOD_SHIFT) && v->sel) v->sel_b = seq;
            else { v->sel = true; v->sel_a = v->sel_b = seq; }
        }
        if (it.double_clicked) { snprintf(picked, sizeof picked, "%s", t); out = picked; }
        if (sel) ui2d_rect_fill(x->u, rr, 3, ux__c(x, UX_ACCENT_SUBTLE));
        else if (it.hovered) ui2d_rect_fill(x->u, rr, 3, ux__c(x, UX_HOVER));
        if (lv >= UX_LOG_WARN && !sel) {   // (warnings and errors: a tint of their colour)
            ui2d_color c = ux__c(x, tints[lv]); c.a = 22;
            ui2d_rect_fill(x->u, rr, 3, c);
        }
        float tx = rr.x + 4;
        if (tw > 0) {
            char st[24]; ux__log_stamp(st, sizeof st, tm);
            ux_text_in(x, (ui2d_rect){ tx, y, tw, lh }, st, UX_MONO, x->th.text_sm, ux__c(x, UX_TEXT3), -1);
            tx += tw;
        }
        if (!v->no_icons) { ux__icon(x, (ui2d_rect){ tx, y, 14, lh }, icons[lv], 12, ux__c(x, tints[lv])); tx += 20; }
        ui2d_rect tr = { tx, y, rr.x + rr.w - tx - 4, lh };
        if (v->search[0] && f) {          // (the search's match: lit)
            const char *m = SDL_strcasestr(t, v->search);
            if (m) {
                float mx = ui2d_text_size(f, x->th.text, t, (int)(m - t)).x, mw = ui2d_text_size(f, x->th.text, m, (int)strlen(v->search)).x;
                if (mx < tr.w) ui2d_rect_fill(x->u, (ui2d_rect){ tr.x + mx - 1, y + 2, fminf(mw + 2, tr.w - mx), lh - 4 }, 2, ux__mixc(ux__c(x, UX_WARNING), ux__c(x, UX_BG), 0.55f));
            }
        }
        ui2d_color tc = lv == UX_LOG_ERROR ? ux__mixc(ux__c(x, UX_DANGER), ux__c(x, UX_TEXT), 0.45f) : lv == UX_LOG_WARN ? ux__mixc(ux__c(x, UX_WARNING), ux__c(x, UX_TEXT), 0.5f) : lv <= UX_LOG_DEBUG ? ux__c(x, UX_TEXT2) : ux__c(x, UX_TEXT);
        ux_text_in(x, tr, t, UX_REGULAR, x->th.text, tc, -1);
    }
    if (!shown && !v->no_bar) ux_text_in(x, (ui2d_rect){ list.x + 8, list.y, list.w - 16, lh }, l->count ? "Nothing matches." : "Nothing yet.", UX_REGULAR, x->th.text, ux__c(x, UX_TEXT3), -1);
    x->y = y0 + row * lh + 4;
    ux_scroll_end(x);
    if (ux_mouse_over(x, r) && !x->edit_id) {   // keys, the mouse over it: Ctrl+C, Ctrl+A, Escape, End
        if (ux_key(x, SDLK_C, true)) ux__log_copy(l, v, v->sel);
        if (ux_key(x, SDLK_A, true) && l->count) { v->sel = true; v->sel_a = base; v->sel_b = l->total - 1; }
        if (ux_key(x, SDLK_ESCAPE, false)) v->sel = false;
        if (ux_key(x, SDLK_END, false)) v->unfollow = false;
        if (ux_key(x, SDLK_HOME, false)) { v->unfollow = true; ux_scroll_set(x, "lines", 0, false); }
    }
    ux_pop_id(x);
    return out;
}
#undef UX__I_TRACE
#undef UX__I_DEBUG
#undef UX__I_INFO
#undef UX__I_WARN
#undef UX__I_ERROR
#undef UX__I_DOWN
#undef UX__I_COPY
#undef UX__I_TRASH
#undef UX__I_CHECK
#undef UX__MDRUNS
#undef UX__MDLINKS
#undef UX__TCOLS

// ---- trees -------------------------------------------------------------------------------------------------------

#define UX__INDENT 14.0f
uint64_t ux_tree_edit_id(uint64_t row) { return ux__mix(row, 7); }
ui2d_rect ux_tree_label(ux *x, ux_tree_row r, int depth, bool icon) {
    float tx = r.rect.x + depth * UX__INDENT + UX__INDENT + (icon ? 20 : 2);
    (void)x;
    return (ui2d_rect){ tx - 6, r.rect.y + 1, r.rect.x + r.rect.w - tx, r.rect.h - 2 };
}
ux_tree_row ux_tree(ux *x, uint64_t id, int depth, bool *open, bool leaf, bool last, const char *icon, const char *label, const char *note, bool selected) {
    return ux_tree_ex(x, id, depth, open, leaf, last, icon, label, note, selected, -1);
}
ux_tree_row ux_tree_ex(ux *x, uint64_t id, int depth, bool *open, bool leaf, bool last, const char *icon, const char *label, const char *note, bool selected, float meter) {
    ux_tree_row out;
    memset(&out, 0, sizeof out);
    ui2d_rect r = ux_row(x, 0);
    out.rect = r;
    ux__state *s;
    ui2d_item it = ux__interact(x, id, r, &s);
    float lx = r.x + depth * UX__INDENT;  // (this row's level: its box and icon from here)
    ui2d_rect box = { lx, r.y, UX__INDENT, r.h };
    ui2d_vec2 m = ui2d_mouse(x->u);
    bool on_box = !leaf && m.x >= box.x && m.x < box.x + box.w;
    if (it.clicked && it.button == 0 && on_box) { if (open) *open = !*open; }
    else if (it.clicked && it.button == 0 && fabsf(it.drag.x) + fabsf(it.drag.y) < 4) out.clicked = true;   // (on release, not dragged)
    out.right_clicked = it.released && it.button == 1 && it.hovered;
    out.double_clicked = it.double_clicked && !on_box;
    out.hovered = it.hovered; out.pressed = it.pressed && it.button == 0 && !on_box;
    out.dragging = it.dragging && it.button == 0 && fabsf(it.drag.x) + fabsf(it.drag.y) >= 4;
    out.drag = it.drag;
    // its look: selected (the accent, faint), hovered (lighter)
    if (selected) ui2d_rect_fill(x->u, r, x->th.radius, ux__c(x, UX_ACCENT_SUBTLE));
    else if (s->hot > 0.01f) ui2d_rect_fill(x->u, r, x->th.radius, ux__mixc((ui2d_color){ 255, 255, 255, 0 }, ux__c(x, UX_HOVER), s->hot * 1.5f));
    if (selected) ui2d_rect_fill(x->u, (ui2d_rect){ r.x, r.y + 3, 2, r.h - 6 }, 1, ux__c(x, UX_ACCENT));
    if (meter > 0) {                      // (a bar behind it: its share, as the profiler's; past 1: the warning's colour)
        ui2d_color mc = ux__c(x, meter >= 1 ? UX_WARNING : UX_ACCENT);
        mc.a = (uint8_t)(mc.a * 0.22f);
        float lx0 = r.x + depth * UX__INDENT + UX__INDENT, bw = (r.x + r.w - lx0) * fminf(meter, 1);   // (from the right, where its time is)
        ui2d_rect_fill(x->u, (ui2d_rect){ r.x + r.w - bw, r.y + 2, bw, r.h - 4 }, x->th.radius - 1, mc);
    }
    ui2d_color line = ux__c(x, UX_BORDER);
    for (int d = 1; d <= depth; d++) {    // (the lines: each level's down the row; into this one, a short one)
        float cx = r.x + (d - 1) * UX__INDENT + UX__INDENT / 2;
        if (d < depth) ui2d_rect_fill(x->u, (ui2d_rect){ cx, r.y - x->th.gap, 1, r.h + x->th.gap }, 0, line);
        else {
            ui2d_rect_fill(x->u, (ui2d_rect){ cx, r.y - x->th.gap, 1, (last ? r.h / 2 : r.h) + x->th.gap }, 0, line);
            ui2d_rect_fill(x->u, (ui2d_rect){ cx, r.y + r.h / 2, UX__INDENT / 2 + (leaf ? UX__INDENT / 2 : 0), 1 }, 0, line);
        }
    }
    if (!leaf) ux__icon(x, box, open && *open ? UX_ICON_CHEVRON_DOWN : UX_ICON_CHEVRON_RIGHT, 11, ux__c(x, on_box && it.hovered ? UX_TEXT : UX_TEXT3));
    float ix = lx + UX__INDENT;
    if (icon) ux__icon(x, (ui2d_rect){ ix, r.y, 16, r.h }, icon, 12, ux__c(x, selected ? UX_ACCENT : UX_TEXT2));
    float tx = ix + (icon ? 20 : 2);
    const ui2d_font *f = ux__font(x, UX_MEDIUM, x->th.text);
    float nw = 0;
    if (note && *note && f) {
        nw = fminf(ui2d_text_size(f, x->th.text_sm, note, -1).x + 8, r.w * 0.5f);
        ux_text_in(x, (ui2d_rect){ r.x + r.w - nw - 4, r.y, nw, r.h }, note, UX_MONO, x->th.text_sm, ux__c(x, UX_TEXT3), 1);
    }
    if (!ux_editing(x, ux_tree_edit_id(id)))
        ux_text_in(x, (ui2d_rect){ tx, r.y, r.x + r.w - tx - nw - 8, r.h }, label, selected ? UX_MEDIUM : UX_REGULAR, x->th.text, ux__c(x, UX_TEXT), -1);
    return out;
}

// ---- a slider ----------------------------------------------------------------------------------------------------

bool ux_slider(ux *x, const char *id, ui2d_rect r, float *v, float lo, float hi) {
    ux__state *s;
    ui2d_item it = ux__interact(x, ux_id(x, id), r, &s);
    bool changed = false;
    if ((it.pressed || it.dragging) && it.button == 0 && hi > lo) {
        float k = (it.mouse.x - r.x - 6) / fmaxf(1, r.w - 12);
        k = k < 0 ? 0 : k > 1 ? 1 : k;
        float nv = lo + (hi - lo) * k;
        if (nv != *v) { *v = nv; changed = true; }
    }
    float k = hi > lo ? (*v - lo) / (hi - lo) : 0;
    k = k < 0 ? 0 : k > 1 ? 1 : k;
    float cy = r.y + r.h / 2, x0 = r.x + 6, x1 = r.x + r.w - 6, kx = x0 + (x1 - x0) * k;
    ui2d_rect_fill(x->u, (ui2d_rect){ x0, cy - 2, x1 - x0, 4 }, 2, ux__c(x, UX_FIELD));
    ui2d_rect_fill(x->u, (ui2d_rect){ x0, cy - 2, kx - x0, 4 }, 2, ux__c(x, UX_ACCENT));
    float kr = 6 + s->hot * 1.5f;
    ui2d_circle_fill(x->u, (ui2d_vec2){ kx, cy }, kr, ux__mixc(ux__c(x, UX_TEXT), (ui2d_color){ 255, 255, 255, 255 }, s->hot));
    return changed;
}


// ---- small widgets: notices in the corner, a switch, radio buttons, a progress bar, a spinner ------------------------
void ux_toast(ux *x, const char *text, const char *icon, int tone) {   // tone: 0 plain, 1 good, 2 warning, 3 bad
    if (x->ntoast == 6) { memmove(&x->toast[0], &x->toast[1], sizeof x->toast[0] * 5); x->ntoast--; }
    SDL_strlcpy(x->toast[x->ntoast].text, text, sizeof x->toast[0].text);
    x->toast[x->ntoast].icon = icon; x->toast[x->ntoast].tone = tone; x->toast[x->ntoast].t0 = x->now; x->toast[x->ntoast].shown = 0;
    x->ntoast++;
}
static void ux__toasts(ux *x) {           // (the newest at the bottom right; 3.5 s each, fading in and out; a click: gone)
    float y = x->area.y + x->area.h - 12;
    ui2d_layer(x->u, 7);
    ui2d_push_clip(x->u, x->area);
    for (int i = x->ntoast - 1; i >= 0; i--) {
        double age = x->now - x->toast[i].t0;
        if (age > 3.5) { memmove(&x->toast[i], &x->toast[i + 1], sizeof x->toast[0] * (size_t)(x->ntoast - i - 1)); x->ntoast--; continue; }
        float a = (float)SDL_min(1.0, SDL_min(age / 0.15, (3.5 - age) / 0.4));
        const ui2d_font *f = ux__font(x, UX_REGULAR, x->th.text);
        float tw = f ? ui2d_text_size(f, x->th.text, x->toast[i].text, -1).x : 200;
        float w = SDL_min(tw + 44, x->area.w * 0.6f), h = x->th.row + 10;
        ui2d_rect r = { x->area.x + x->area.w - w - 12, y - h, w, h };
        y -= h + 6;
        float was = ui2d_set_alpha(x->u, a);
        static const ux_token tones[4] = { UX_TEXT2, UX_SUCCESS, UX_WARNING, UX_DANGER };
        ui2d_rect_fill(x->u, (ui2d_rect){ r.x + 1, r.y + 3, r.w, r.h }, x->th.radius + 2, (ui2d_color){ 0, 0, 0, 80 });
        ui2d_rect_fill(x->u, r, x->th.radius + 2, ux__c(x, UX_RAISED));
        ui2d_rect_stroke(x->u, r, x->th.radius + 2, 1, ux__c(x, UX_BORDER));
        ui2d_rect_fill(x->u, (ui2d_rect){ r.x, r.y + 4, 3, r.h - 8 }, 1.5f, ux__c(x, tones[x->toast[i].tone & 3]));
        if (x->toast[i].icon) ux__icon(x, (ui2d_rect){ r.x + 8, r.y, 18, r.h }, x->toast[i].icon, 13, ux__c(x, tones[x->toast[i].tone & 3]));
        ux_text_in(x, (ui2d_rect){ r.x + 30, r.y, r.w - 36, r.h }, x->toast[i].text, UX_REGULAR, x->th.text, ux__c(x, UX_TEXT), -1);
        ui2d_set_alpha(x->u, was);
        ui2d_item it = ui2d_interact(x->u, ux__mix(0x70a57, (uint64_t)i), r);
        if (it.clicked) x->toast[i].t0 = x->now - 3.1;   // (on its way out)
    }
    ui2d_pop_clip(x->u);
    ui2d_layer(x->u, 0);
}
bool ux_switch_in(ux *x, ui2d_rect r, const char *id, bool *v) {   // a switch: its knob slides
    ux__state *s;
    ui2d_item it = ux__interact(x, ux_id(x, id), r, &s);
    bool ch = it.clicked && it.button == 0;
    if (ch) *v = !*v;
    s->open = ux__ease(x, s->open, *v ? 1 : 0, 18);
    float h = SDL_min(r.h - 4, 16), w = h * 1.8f;
    ui2d_rect t = { r.x, r.y + (r.h - h) / 2, w, h };
    ui2d_rect_fill(x->u, t, h / 2, ux__c(x, UX_FIELD));   // (on: the track stays, its knob the accent's)
    ui2d_rect_stroke(x->u, t, h / 2, 1, ux__c(x, UX_BORDER));   // (its edge as off: only the knob lit)
    ui2d_circle_fill(x->u, (ui2d_vec2){ t.x + h / 2 + (w - h) * s->open, t.y + h / 2 }, h / 2 - 2.5f, ux__mixc(ux__c(x, UX_TEXT3), ux__c(x, UX_ACCENT), s->open));
    return ch;
}
bool ux_prop_switch(ux *x, const char *label, bool *v) {
    ux__val now = { 2, { *v } };
    ux__prop p = ux__prop_begin(x, label, &now);
    if (p.revert) { *v = p.s->base.n[0] != 0; return true; }
    return ux_switch_in(x, p.field, label, v);
}
bool ux_radio(ux *x, const char *id, const char *const *items, int n, int *at) {   // a row each, one of them chosen
    bool ch = false;
    ux_push_id(x, id);
    ux__state *rs = ux__find(x, ux_id(x, "dot"));   // (the dot slides from the one chosen to the next)
    float y0 = x->y, step = x->th.row + x->th.gap;
    if (!rs->has_base) { rs->open = (float)*at; rs->has_base = true; }
    rs->open = ux__ease(x, rs->open, (float)*at, 20);
    if (fabsf(rs->open - *at) < 0.01f) rs->open = (float)*at;
    for (int i = 0; i < n; i++) {
        ui2d_rect r = ux_row(x, 0);
        ux__state *s;
        ux_push_idi(x, i);
        ui2d_item it = ux__interact(x, ux_id(x, "r"), r, &s);
        ux_pop_id(x);
        if (it.clicked && it.button == 0 && *at != i) { *at = i; ch = true; }
        ui2d_vec2 c = { r.x + 9, r.y + r.h / 2 };
        ui2d_circle_stroke(x->u, c, 6.5f, 1.2f, ux__c(x, i == *at ? UX_ACCENT : s->hot > 0.3f ? UX_TEXT2 : UX_BORDER));

        ux_text_in(x, (ui2d_rect){ r.x + 22, r.y, r.w - 22, r.h }, items[i], UX_REGULAR, x->th.text, ux__c(x, UX_TEXT), -1);
    }
    if (*at >= 0 && *at < n) ui2d_circle_fill(x->u, (ui2d_vec2){ x->x0 + x->indent + 9, y0 + rs->open * step + x->th.row / 2 }, 3.5f, ux__c(x, UX_ACCENT));
    ux_pop_id(x);
    return ch;
}
void ux_progress(ux *x, ui2d_rect r, float k, const char *text) { ux_progress_ex(x, r, k, text, -1); }
void ux_progress_ex(ux *x, ui2d_rect r, float k, const char *text, float radius) {   // k 0..1 (below 0: busy, a stripe going round); a thin bar
    float tw = text ? fmaxf(ux_text_num_w(x, UX_MEDIUM, x->th.text_sm, text), ux_text_num_w(x, UX_MEDIUM, x->th.text_sm, "100%")) + 10 : 0;   // (its text at its right, figures of one width, room for 100%: the bar keeps its length; 6 units tall, in the row's middle)
    if (tw > r.w * 0.4f) tw = 0;
    if (tw > 0) ux_text_num(x, (ui2d_rect){ r.x + r.w - tw, r.y, tw, r.h }, text, UX_MEDIUM, x->th.text_sm, ux__c(x, UX_TEXT2), 1);
    ui2d_rect b = { r.x, roundf(r.y + r.h / 2 - 3), r.w - tw, 6 };
    float rad = radius < 0 ? b.h / 2 : radius;   // (-1: round ends; 0: square)
    ui2d_rect_fill(x->u, b, rad, ux__c(x, UX_FIELD));
    if (k >= 0) { if (k > 0.001f) ui2d_rect_fill(x->u, (ui2d_rect){ b.x, b.y, fmaxf(b.w * SDL_min(k, 1), rad * 2), b.h }, rad, ux__c(x, UX_ACCENT)); }
    else { float t = (float)fmod(x->now * 0.8, 1.0), w = b.w * 0.3f; ui2d_push_clip(x->u, b); ui2d_rect_fill(x->u, (ui2d_rect){ b.x - w + (b.w + w) * t, b.y, w, b.h }, rad, ux__c(x, UX_ACCENT)); ui2d_pop_clip(x->u); }
}
void ux_spinner(ux *x, ui2d_vec2 c, float radius) {   // busy: dots going round
    for (int i = 0; i < 8; i++) {
        float a = (float)(i / 8.0 * 6.2831853 + x->now * 6), k = (float)fmod(i / 8.0 + x->now * 0.95, 1.0);
        ui2d_color col = ux__c(x, UX_TEXT2); col.a = (uint8_t)(col.a * (0.2f + 0.8f * k));
        ui2d_circle_fill(x->u, (ui2d_vec2){ c.x + cosf(a) * radius, c.y + sinf(a) * radius }, radius * 0.18f + 0.6f, col);
    }
}


// ---- a gallery: every widget, to see and try them (Style > Widgets) -----------------------------------------------
void (*ux_gallery_extra)(ux *x);
void ux_gallery(ux *x, bool *open) {
    static bool g[6] = { true, true, true, true, true, true }, b1 = true, sw = true, chk;
    static float f1 = 0.5f, f2 = 12, f3 = 3, vec[3] = { 1, 2, 3 }, k;
    static int i1 = 4, en = 1, radio = 0, sws = 2, en2 = 3;
    static bool off;
    static char text[64] = "some text", expr[32] = "0-1*2+3";
    static const char *const items[3] = { "One", "Two", "Three" };
    static uint8_t col[4] = { 255, 173, 94, 255 };
    if (!ux_window_begin(x, "gallery", "Widgets", open, 560, 0)) return;
    ux_text(x, "Each of ux's widgets, live: try them (nothing here is saved).", UX_REGULAR, 0, UX_TEXT3);
    static bool looks = true;
    if (ux_gallery_extra && ux_group_begin(x, "Looks", &looks)) { ux_gallery_extra(x); ux_group_end(x); }
    if (ux_group_begin(x, "Buttons and links", &g[0])) {
        ui2d_rect r = ux_row(x, 0);
        ux_button_in(x, ux_cut(&r, 0, ux_button_w(x, NULL, "Button"), 6), "b1", NULL, "Button", UX_TEXT, false, true);
        ux_button_in(x, ux_cut(&r, 0, ux_button_w(x, UX_ICON_CHECK, "Primary"), 6), "b2", UX_ICON_CHECK, "Primary", UX_TEXT, true, true);
        ux_button_in(x, ux_cut(&r, 0, ux_button_w(x, NULL, "Disabled"), 6), "b3", NULL, "Disabled", UX_TEXT, false, false);
        ux_button_in(x, ux_cut(&r, 0, ux_button_w(x, UX_ICON_TRASH_2, "Danger"), 6), "b4", UX_ICON_TRASH_2, "Danger", UX_DANGER, false, true);
        ui2d_rect lr = ux_cut(&r, 0, 60, 6);
        ux_link(x, lr, "l1", "A link");
        ux_tip(x, lr, "l1tip", "A tooltip: hover a widget a moment");
        ui2d_rect r2 = ux_row(x, 0);
        ui2d_rect mb = ux_cut(&r2, 0, ux_button_w(x, UX_ICON_CHEVRON_DOWN, "A menu"), 6);
        if (ux_button_in(x, mb, "menu", UX_ICON_CHEVRON_DOWN, "A menu", UX_TEXT, false, true)) ux_menu_open_at(x, "gmenu", (ui2d_vec2){ mb.x, mb.y + mb.h }, 200);
        if (ux_menu_begin(x, "gmenu")) {
            ux_menu_label(x, "a heading");
            ux_menu_item_ex(x, "An item", UX_ICON_FILE, "Ctrl+I", true, false);
            ux_menu_check(x, "Checked", NULL, NULL, true, true);
            ux_menu_item_ex(x, "Disabled", NULL, NULL, false, false);
            if (ux_menu_sub_begin(x, "A submenu")) { ux_menu_item(x, "Inside", NULL); ux_menu_swatch(x, "A swatch", (ui2d_color){ 97, 175, 239, 255 }, "#61AFEF", false); ux_menu_sub_end(x); }
            ux_menu_separator(x);
            ux_menu_item_ex(x, "Danger", UX_ICON_TRASH_2, NULL, true, true);
            ux_menu_end(x);
        }
        ux_check(x, ux_cut(&r2, 0, ux_check_w(x, "A check"), 10), "chk", "A check", &chk);
        ux_switch_in(x, ux_cut(&r2, 0, 40, 6), "sw", &sw);
        ux_group_end(x);
    }
    if (ux_group_begin(x, "Values", &g[1])) {
        ux_prop_switch(x, "Disable the rest", &off);
        ux_disabled_begin(x, off);        // (any widget: faded, taking no input)
        ux_prop_float(x, "Float (drag)", &f1);
        ux_prop_range(x, "Range 0..1", &f1, 0, 1);
        ux_prop_slider(x, "Slider (stepped)", &f2, 0, 32, 1);
        ux_prop_num(x, "Number 0..10", &f3, 0, 10, 0.1f);
        ux_prop_int(x, "Int", &i1);
        ux_prop_bool(x, "Bool", &b1);
        ux_prop_switch(x, "Switch", &sw);
        ux_prop_vec(x, "Vector", vec, 3);
        ux_prop_text(x, "Text", text, sizeof text);
        ux_prop_text(x, "Expression", expr, sizeof expr);
        double v;
        char res[64];
        if (ux_eval(expr, &v)) SDL_snprintf(res, sizeof res, "= %g (number fields evaluate this: type it in one)", v); else SDL_snprintf(res, sizeof res, "(not a number)");
        ux_text(x, res, UX_REGULAR, 0, UX_TEXT3);
        ux_disabled_end(x);
        ux_group_end(x);
    }
    if (ux_group_begin(x, "Choices", &g[2])) {
        ux_prop_enum(x, "Enum (a few)", items, 3, &en);
        static const char *const many[9] = { "January", "February", "March", "April", "May", "June", "July", "August", "September" };
        ux_prop_enum(x, "Enum (many: drag)", many, 9, &en2);
        static const char *const names[4] = { "orange", "blue", "green", "purple" };
        static const ui2d_color cs[4] = { { 255, 173, 94, 255 }, { 97, 175, 239, 255 }, { 152, 195, 121, 255 }, { 198, 120, 221, 255 } };
        ux_prop_swatches(x, "Swatches", names, cs, 4, &sws);
        ux_prop_color(x, "Colour (picker)", col);
        ux_radio(x, "radio", items, 3, &radio);
        ux_group_end(x);
    }
    if (ux_group_begin(x, "Progress and notices", &g[3])) {
        k += 0.004f; if (k > 1) k = 0;
        char pc[16]; SDL_snprintf(pc, sizeof pc, "%d%%", (int)(k * 100));
        static bool square;
        ux_prop_switch(x, "Square ends", &square);
        ux_progress_ex(x, ux_row(x, 0), k, pc, square ? 0 : -1);
        ux_progress_ex(x, ux_row(x, 0), -1, NULL, square ? 0 : -1);
        ui2d_rect r = ux_row(x, 0);
        ui2d_rect sp = ux_cut(&r, 0, 24, 8);
        ux_spinner(x, (ui2d_vec2){ sp.x + 12, sp.y + sp.h / 2 }, 7);
        static const char *const tones[4] = { "Toast", "Good", "Warning", "Bad" };
        static const char *const icons[4] = { UX_ICON_INFO, UX_ICON_CHECK, UX_ICON_TRIANGLE_ALERT, UX_ICON_X };
        for (int i = 0; i < 4; i++) {
            ux_push_idi(x, i);
            if (ux_button_in(x, ux_cut(&r, 0, ux_button_w(x, NULL, tones[i]), 6), "toast", NULL, tones[i], UX_TEXT, false, true)) {
                char t[64]; SDL_snprintf(t, sizeof t, "A notice (%s): a click sends it off", tones[i]);
                ux_toast(x, t, icons[i], i);
            }
            ux_pop_id(x);
        }
        ux_group_end(x);
    }
    if (ux_group_begin(x, "Lists and tabs", &g[4])) {
        static int at = 1, sel = 0;
        ux_tab tabs[3] = { { "First", UX_ICON_FILE, NULL, false, true }, { "Second", UX_ICON_CODE, NULL, true, true }, { "Third", NULL, NULL, false, false } };
        int close = -1, t = ux_tabs(x, "gtabs", ux_row(x, 0), tabs, 3, at, &close);
        if (t >= 0) at = t;
        for (int i = 0; i < 3; i++) { ux_push_idi(x, i); if (ux_item_note(x, items[i], "a note", sel == i)) sel = i; ux_pop_id(x); }
        ux_group_end(x);
    }
    if (ux_group_begin(x, "More", &g[5])) {   // (ux_more.c's)
        static float mn = 0.2f, mx = 0.7f, ang = 45, xy[2] = { 0.25f, 0.6f }, px = 16;
        static ux_curve cv = { 3, { 0, 0.4f, 1 }, { 0, 0.8f, 1 } };
        static ux_gradient gr = { 3, { 0, 0.5f, 1 }, { { 20, 30, 80, 255 }, { 240, 120, 60, 255 }, { 255, 240, 200, 255 } } };
        static int gsel, key = SDLK_K, mods = 1;
        static char path[256] = "", tags[256] = "player, enemy", find[64] = "", notes[512] = "Notes over\nmore than one line.";
        static float series[48];
        for (int i = 0; i < 48; i++) series[i] = 0.5f + 0.35f * sinf(i * 0.37f + ux_t(x, ux_id(x, "series")) * 2) + 0.1f * sinf(i * 1.7f);
        ux_prop_minmax(x, "Min / max", &mn, &mx, 0, 1, 0);
        ux_prop_curve(x, "Curve", &cv);
        ux_prop_gradient(x, "Gradient", &gr, &gsel);
        ux_prop_angle(x, "Angle", &ang);
        ux_prop_xy(x, "X / Y pad", xy, -1, 1);
        ux_prop_spin(x, "Spin (units)", &px, 0, 64, 1, "px");
        ux_prop_key(x, "Key", &key, &mods);
        static char folder[256] = "", paths[1024] = "";
        ux_prop_path(x, "Path", path, sizeof path, NULL);
        ux_prop_folder(x, "Folder", folder, sizeof folder);
        ux_prop_paths(x, "Paths (several)", paths, sizeof paths, NULL);
        ux_prop_tags(x, "Tags", tags, sizeof tags);
        ux_prop_textarea(x, "Text area", notes, sizeof notes, 3);
        ui2d_rect sr = ux_row(x, 36);
        ui2d_rect sl = ux_cut(&sr, 0, sr.w / 2 - 4, 8);
        ux_sparkline(x, sl, series, 48, 0, 1, UX_ACCENT);
        ux_histogram(x, sr, series, 48, 0, 1, UX_TEXT3);
        ux_search(x, "gsearch", ux_row(x, 0), find, sizeof find, "Search");
        ux_group_end(x);
    }
    if (ux_window_button(x, "Close", NULL, true)) *open = false;
    ux_window_end(x);
}

#include "ux_more.c"                       // (more widgets: a min / max range, a curve, a gradient, a dial, a pad...)
