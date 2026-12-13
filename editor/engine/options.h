// options.h: a game's options menu (settings screen), in the style of Lyra's (UE5): an .options file (JSON5, the
// options plugin edits it) says what's in it; the menu is drawn with ui2d (editor/ui2d), so the editor's preview and
// the game draw the same, keyboard, gamepad and mouse friendly. Replay's runtime/options.lua, plus pages (submenus).
//
// The file: two levels at most, tabs then sections (or sections only: no tab bar):
//   { title: "Options",
//     tabs: [ { name: "Audio", sections: [ { name: "Volume", items: [
//       { id: "sfx", type: "slider", label: "Sound effects", default: 1, min: 0, max: 1, step: 0.05, deadzone: 0.02,
//         percent: true, bus: "sfx", tip: "Heard as you move it" } ] } ] } ],
//     look: { font_size: 14, w: 440, h: 240, accent: [255, 196, 72, 255], ... } }
// (plain: true: no buttons below, each change applied at once.) An item: id (its value's name), type, label, default, tip (a line under the list while it's focused), and by type:
//   bool     default true / false (window: "fullscreen": the game's window)
//   enum     values: ["Low", "High"], default "High"
//   slider   min, max, step, deadzone (near min, max, or 0 when 0 is between: it snaps there), percent, fmt ("%.1f")
//   text     maxlen, password
//   key      action: "jump" (a key binding: Enter, then the key or pad button; Backspace: the game's own)
//   button   action: "restart" (an event for the game), text: "Go"; "close", "reset", "apply", "discard" do those
//   page     sections: [...] (or items: [...]): a submenu, opened with Enter (Back: out of it)
// Values edited aren't the menu's until Apply (Reset: the defaults; Discard: as they were); live (or a bus): its
// changes as it moves too. Keys (names as SDL's, lowercase): up / down / w / s, left / right / a / d (shift: finely),
// return / space / pad a: press, q / e / tab / page up / page down / shoulders: tabs, escape / backspace / pad b /
// pad start: back (changes not applied: Apply / Discard / Cancel), pad y: apply, pad x: reset.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "../ui2d/ui2d.h"

enum { OPT_BOOL, OPT_ENUM, OPT_SLIDER, OPT_TEXT, OPT_KEY, OPT_BUTTON, OPT_PAGE, OPT_TYPES };
enum { OPT_ITEMS = 256, OPT_SECTIONS = 96, OPT_TABS = 12, OPT_VALUES = 16, OPT_STR = 64, OPT_PAGES = 32 };

typedef struct opt_item {
    char id[32], label[64], tip[128], action[32], text[32], bus[16], fmt[16], window[16];
    int type;
    bool def_b, percent, password, live, language;
    double def_n, min, max, step, deadzone;
    char def_s[OPT_STR];
    char values[OPT_VALUES][32];
    int nvalues, maxlen;
    int page;                             // a page's: its index in opt_def.pages
} opt_item;
typedef struct opt_section { char name[48]; int first, count; } opt_section;   // its items: order[first .. first + count)
typedef struct opt_list { int first, count; char name[48]; } opt_list;         // a tab's or a page's sections
typedef struct opt_look {
    float w, h, pad, row, font_size;
    ui2d_color panel, edge, text, dim, accent, focus, bar, section;
    char font[64];                        // "" or "sans": the engine's (Inter); else a .ttf of the game's
} opt_look;

typedef struct opt_def {
    char title[64], save[64];
    bool flat;                            // no tab bar
    bool plain;                           // no Reset / Apply / Discard: what's changed is at once (events too: as if live)
    opt_item items[OPT_ITEMS];
    int nitems;
    int order[OPT_ITEMS];                 // (the sections' items, side by side: indices into items)
    int norder;
    opt_section sections[OPT_SECTIONS];
    int nsections;
    opt_list tabs[OPT_TABS];
    int ntabs;
    opt_list pages[OPT_PAGES];            // (a page item's sections)
    int npages;
    opt_look look;
    char errors[512];
} opt_def;

typedef struct opt_val { double n; char s[OPT_STR]; } opt_val;   // bool / slider: n; enum / text / key: s

enum { OPT_EV_APPLY, OPT_EV_CHANGE, OPT_EV_BUTTON, OPT_EV_RESET, OPT_EV_DISCARD, OPT_EV_OPEN, OPT_EV_CLOSE };
typedef struct opt_event { int kind; char id[32]; } opt_event;   // change: the item's id; button: its action

typedef struct opt_hit { float x, y, w, h; int tab, n, foot; float vx, vw; } opt_hit;

typedef struct opt_state {
    bool open, confirm, shift, mdown;
    int tab, focus, col, scroll;
    int page[4], npage;                   // the pages gone into (their item's index), innermost last
    int typing, capture, drag;            // an item's index (-1: none)
    opt_val typed;                        // (the text before typing: Escape puts it back)
    opt_val values[OPT_ITEMS], edit[OPT_ITEMS];
    opt_event events[32];
    int nevents;
    char held[24];                        // a key held (repeats)
    double held_t;
    float mx, my;
    opt_hit hits[160];
    int nhits;
} opt_state;

void opt_look_default(opt_look *l);
bool opt_parse(opt_def *d, const char *json5, char *err, int errcap);   // false: not JSON5 (d: empty)
char *opt_write(const opt_def *d);       // canonical JSON5 (malloc'd)
bool opt_load(opt_def *d, const char *path, char *err, int errcap);
bool opt_save(const opt_def *d, const char *path);

void opt_init(const opt_def *d, opt_state *st);   // the defaults, closed
int  opt_find(const opt_def *d, const char *id);  // an item's index (-1: none)
double opt_snap(const opt_item *it, double v);
void opt_show(const opt_item *it, const opt_val *v, bool typing, char *out, int cap);   // a value as it shows
char *opt_values_write(const opt_def *d, const opt_state *st);       // the applied values (JSON5, malloc'd): saved
void opt_values_read(const opt_def *d, opt_state *st, const char *json5);   // ...read back (what still fits)

void opt_open(const opt_def *d, opt_state *st);
void opt_close(const opt_def *d, opt_state *st);
bool opt_key(const opt_def *d, opt_state *st, const char *key, bool down);   // true: the menu took it (it's open)
bool opt_type(const opt_def *d, opt_state *st, const char *text);           // text typed into a text box
void opt_update(const opt_def *d, opt_state *st, double dt);                // held keys repeat
// the mouse in the menu's units (its middle 0, 0): hover focuses, a press presses, a slider follows a drag
void opt_mouse(const opt_def *d, opt_state *st, float x, float y, bool down, int button);
// the menu drawn into u, its middle at (x, y) scaled by scale (u's units); font: look.font's (NULL: nothing written)
void opt_draw(const opt_def *d, opt_state *st, ui2d_ctx *u, const ui2d_font *font, float x, float y, float scale);
int  opt_events(opt_state *st, opt_event *out, int cap);   // the events since the last call
bool opt_dirty(const opt_def *d, const opt_state *st);
void opt_apply(const opt_def *d, opt_state *st);
void opt_reset(const opt_def *d, opt_state *st);
void opt_discard(const opt_def *d, opt_state *st);
const opt_val *opt_value(const opt_def *d, const opt_state *st, const char *id);   // applied (NULL: none)

// a menu: a file's def and its state together, as games and plugins hold one (opaque)
typedef struct opt_menu opt_menu;
opt_menu *opt_menu_new(void);
void opt_menu_free(opt_menu *m);
bool opt_menu_set(opt_menu *m, const char *json5, char *err, int errcap);   // a (new) text: the state kept where it fits
opt_def *opt_menu_def(opt_menu *m);
opt_state *opt_menu_state(opt_menu *m);
bool opt_menu_key(opt_menu *m, const char *key, bool down);
bool opt_menu_type(opt_menu *m, const char *text);
void opt_menu_update(opt_menu *m, double dt);
void opt_menu_mouse(opt_menu *m, float x, float y, bool down, int button);
void opt_menu_draw(opt_menu *m, ui2d_ctx *u, const ui2d_font *f, float x, float y, float scale);
void opt_menu_open(opt_menu *m, bool open);
bool opt_menu_is_open(opt_menu *m);
void opt_menu_size(opt_menu *m, float *w, float *h);
int opt_menu_events(opt_menu *m, opt_event *out, int cap);
const char *opt_menu_errors(opt_menu *m);
const char *opt_menu_value(opt_menu *m, const char *id, double *n);   // applied: a text value, or *n (NULL: no such item)
