// ux.h: Replay²'s own widgets, on ui2d (editor/ui2d: the draw list, clipping, fonts, the mouse). CUI made the editor
// look good fast but decides what it can do; this is the stack that takes its place, a panel at a time (DESIGN §51).
//
// Immediate mode: each frame, between ux_begin and ux_end, the panel calls its widgets; each keeps a state of its own
// by id (the ids pushed, then its label): how long it's been alive (t) and the frame's dt, for its animations (a hover
// fading in, a group opening), and its value's story since the last save: the value it had then (its base), so a
// field changed since shows a bar beside it and a revert arrow that puts the saved value back (ux_saved: the world was
// saved, every base taken again). Keys and typed text come straight from SDL (ux_event) while a field has them.
// Looks: the editor's theme (its tokens, from CUI's while both run), its fonts (Inter, Geist, Geist Mono, Lucide's
// icons): tighter than CUI's, as Replay's were.
#pragma once
#include "../ui2d/ui2d.h"
#include "ux_icons.h"
#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stdint.h>

typedef enum ux_face { UX_REGULAR, UX_MEDIUM, UX_HEAD, UX_MONO, UX_ICONS, UX_FACES } ux_face;
typedef enum ux_token {
    UX_BG, UX_SURFACE, UX_RAISED, UX_FIELD, UX_TEXT, UX_TEXT2, UX_TEXT3, UX_BORDER, UX_BORDER_SUBTLE,
    UX_ACCENT, UX_ACCENT_SUBTLE, UX_ACCENT_FG, UX_SUCCESS, UX_WARNING, UX_DANGER, UX_HOVER, UX_ACTIVE, UX_FOCUS,
    UX_AXIS_X, UX_AXIS_Y, UX_AXIS_Z, UX_DIRTY, UX_TOKENS
} ux_token;
typedef struct ux_theme {
    ui2d_color c[UX_TOKENS];
    float radius;                         // fields, buttons (points)
    float row, gap, pad;                  // a row's height, between rows, a panel's edges
    float text, text_sm;                  // body, small
    float label;                          // the labels' column: a share of the width (0.4)
    float motion;                         // 1 normal, 0 none
} ux_theme;
void ux_theme_default(ux_theme *t);

// fonts: the host's (baked at the view's pixels for that size in points)
typedef const ui2d_font *(*ux_font_fn)(void *user, ux_face face, float size);

typedef struct ux ux;
ux *ux_new(ux_font_fn font, void *font_user);
void ux_free(ux *x);
ux_theme *ux_get_theme(ux *x);

// SDL's key and text events, while a field has the keyboard: true, taken (not the editor's, not CUI's)
bool ux_event(ux *x, const SDL_Event *ev);
bool ux_wants_keyboard(const ux *x);
void ux_unfocus(ux *x);                   // the keys free again: the code editor lets go, a field typed in takes what it has
// a widget of its own with the keyboard (a code editor): its fn gets every key and text event (true: taken) until it
// drops them, a field of ux's takes them, or it isn't drawn a frame (ux_keys_keep each frame it is)
typedef bool (*ux_keys_fn)(void *user, const SDL_Event *ev);
void ux_keys_take(ux *x, ux_keys_fn fn, void *user);
void ux_keys_drop(ux *x, void *user);
bool ux_keys_have(const ux *x, void *user);
void ux_keys_keep(ux *x, void *user);
const ui2d_font *ux_face_font(ux *x, ux_face face, float size);
void ux_saved(ux *x);                     // saved: what every field shows now is its base (no bars)

// a frame: drawn into u (begun, in points), the area it fills; now: seconds
void ux_begin(ux *x, ui2d_ctx *u, ui2d_rect area, double now);
void ux_end(ux *x);
ui2d_ctx *ux_ui2d(ux *x);
float ux_dt(const ux *x);
float ux_t(ux *x, uint64_t id);           // how long it's been alive (seconds)

void ux_push_id(ux *x, const char *s);
void ux_push_idi(ux *x, int i);
void ux_pop_id(ux *x);
uint64_t ux_id(ux *x, const char *s);     // under the pushed ones

// layout: a column; rows take the width (less the indent)
ui2d_rect ux_row(ux *x, float h);         // the next row (h 0: the theme's), the cursor past it
void ux_space(ux *x, float h);
void ux_indent(ux *x, float dx);
// a column in r: the rows after it laid out there, from its top; ux_column_end: back to the one outside (-> how far
// down it went). ux_area: what's left of the column (its width, from the cursor down to the bottom of the view).
void ux_column_begin(ux *x, ui2d_rect r);
float ux_column_end(ux *x);
ui2d_rect ux_area(const ux *x);
float ux_cursor(const ux *x);
// a piece cut off a side of *r (0 left, 1 right, 2 top, 3 bottom), size wide or high, gap between; *r: what's left
ui2d_rect ux_cut(ui2d_rect *r, int side, float size, float gap);
// r clicked (pressed and let go in it, the left button): true; *hover (or NULL): the mouse over it
bool ux_click(ux *x, ui2d_rect r, const char *id, bool *hover);
// a hyperlink: a button seen as words (the accent, underlined while hovered, the hand); clicked: true
bool ux_link(ux *x, ui2d_rect r, const char *id, const char *label);
// the mouse's look: what a widget under it asks this frame (links: the hand, text fields: the caret, splitters: the
// arrows); the host shows it (ux_begin: the arrow again)
enum { UX_CURSOR_DEFAULT, UX_CURSOR_HAND, UX_CURSOR_TEXT, UX_CURSOR_EW, UX_CURSOR_NS, UX_CURSOR_MOVE, UX_CURSOR_CROSS, UX_CURSOR_NO, UX_CURSOR_NWSE, UX_CURSOR_NESW, UX_CURSORS };
void ux_set_mouse_look(ux *x, int cursor);
int  ux_mouse_look(const ux *x);
bool ux_mouse_down(const ux *x, int button);   // 0 left, 1 right, 2 middle
int ux_mods(const ux *x);                 // the modifiers held: 1 Ctrl (or Cmd), 2 Shift, 4 Alt
ui2d_vec2 ux_mouse(const ux *x);

// scrolling: what's between them moves with the wheel (and is clipped to area)
void ux_scroll_begin(ux *x, const char *id, ui2d_rect area);
void ux_scroll_end(ux *x);

// text and buttons
void ux_text(ux *x, const char *text, ux_face face, float size, ux_token color);   // a row of it, cut with "..." if too long
void ux_text_in(ux *x, ui2d_rect r, const char *text, ux_face face, float size, ui2d_color c, int align);
void ux_text_num(ux *x, ui2d_rect r, const char *text, ux_face face, float size, ui2d_color c, int align);   // numbers: figures of one width (no wobble as they change)
float ux_text_num_w(ux *x, ux_face face, float size, const char *text);
void ux_paragraph(ux *x, const char *text, ux_face face, float size, ux_token color);   // its words wrapped (its \n kept), rows   // align: -1 0 1 (-2, 2: left or centred, a long one cut in its middle: paths, names)
bool ux_button(ux *x, const char *label);
bool ux_icon_button(ux *x, ui2d_rect r, const char *id, const char *icon, ux_token color);   // icon: a Lucide string (UX_ICON_*)
// a button where asked: its icon (or none), its label (or none), its label's tint; primary: the accent's; disabled: dim
bool ux_button_in(ux *x, ui2d_rect r, const char *id, const char *icon, const char *label, ux_token tint, bool primary, bool enabled);
float ux_button_w(ux *x, const char *icon, const char *label);
// a tip by the mouse once r has been hovered a moment (call it outside a scroll area's clip)
// a bar of icons, each opening to the right to say its name while the mouse is over it (its icon never moves); on: the
// icon in the accent's colour. One kind of toolbar (small, over a view), not every one: another look, another widget
void ux_tools_begin(ux *x, const char *id, ui2d_vec2 at);
bool ux_tool(ux *x, const char *icon, const char *value, const char *name, bool on, const char *tip);   // value: always shown after it ("15\xc2\xb0"), or NULL -> clicked
void ux_tools_gap(ux *x, float w);
ui2d_rect ux_tool_rect(const ux *x);      // the last one's place
float ux_tools_end(ux *x);                // -> its width
void ux_tip(ux *x, ui2d_rect r, const char *id, const char *text);

// a group: a header that folds what's under it (animated), *open kept by the caller; true: call what's in it, then
// ux_group_end (false, folded: neither)
bool ux_group_begin(ux *x, const char *title, bool *open);
void ux_group_end(ux *x);

// properties: a label on the left, the field on the right; changed: true (the value's new). Changed since the last
// save: a bar on the left, and an arrow on the right that puts the saved value back (that's a change too).
bool ux_prop_float(ux *x, const char *label, float *v);
bool ux_prop_range(ux *x, const char *label, float *v, float lo, float hi);    // within lo..hi: filled that far, dragged across
bool ux_eval(const char *text, double *out);   // a number typed as an expression: + - * / % ^ ( ), pi, e, sqrt sin cos min max... (false: not one)
void ux_toast(ux *x, const char *text, const char *icon, int tone);   // a notice in the corner, 3.5 s (tone: 0 plain, 1 good, 2 warning, 3 bad)
bool ux_switch_in(ux *x, ui2d_rect r, const char *id, bool *v);   // an on/off switch (true: flipped)
bool ux_prop_switch(ux *x, const char *label, bool *v);
bool ux_radio(ux *x, const char *id, const char *const *items, int n, int *at);   // radio buttons, a row each (true: another chosen)
void ux_progress(ux *x, ui2d_rect r, float k, const char *text);
void ux_progress_ex(ux *x, ui2d_rect r, float k, const char *text, float radius);   // radius: -1 round ends, 0 square, or its own   // a bar 0..1 (k < 0: busy)
void ux_spinner(ux *x, ui2d_vec2 c, float radius);
extern void (*ux_gallery_extra)(ux *x);   // (the host's own group in it, first: its theme, its scale)
void ux_gallery(ux *x, bool *open);
void ux_disabled_begin(ux *x, bool off);   // off: what's drawn until ux_disabled_end is faded and takes no input (any widget)
void ux_disabled_end(ux *x);
bool ux_disabled(const ux *x);   // inside a disabled stretch   // a window with every widget, live (Style > Widgets)   // busy: dots going round
bool ux_prop_slider(ux *x, const char *label, float *v, float lo, float hi, float step);   // a number as a slider: its fill, stepped
bool ux_prop_swatches(ux *x, const char *label, const char *const *names, const ui2d_color *colors, int n, int *at);   // a colour among some (swatch, name, hex)
bool ux_prop_num(ux *x, const char *label, float *v, float lo, float hi, float step);   // kept in lo..hi, step a point dragged
bool ux_prop_int(ux *x, const char *label, int *v);
bool ux_prop_int_in(ux *x, const char *label, int *v, int lo, int hi);
bool ux_prop_bool(ux *x, const char *label, bool *v);
bool ux_prop_text(ux *x, const char *label, char *buf, int cap);
bool ux_prop_color(ux *x, const char *label, uint8_t rgba[4]);
bool ux_prop_vec(ux *x, const char *label, float *v, int n);                     // 2 to 4: x y z w, their axes' colours
bool ux_prop_enum(ux *x, const char *label, const char *const *items, int n, int *at);
void ux_prop_label(ux *x, const char *label, const char *value);                 // read only

// segments: one of a few side by side in r (the one picked lit, sliding to it); an item of a list (a row, lit while
// selected); a line across the column
bool ux_segmented(ux *x, ui2d_rect r, const char *id, const char *const *items, int n, int *at);
float ux_segmented_w(ux *x, const char *const *items, int n);
bool ux_item(ux *x, const char *label, bool selected);
bool ux_item_note(ux *x, const char *label, const char *note, bool selected);   // (a note on its right, dimmer)
void ux_separator(ux *x);
// on their own, where asked: a checkbox and its label; a list to pick from
bool ux_check(ux *x, ui2d_rect r, const char *id, const char *label, bool *v);
float ux_check_w(ux *x, const char *label);
bool ux_enum_in(ux *x, ui2d_rect r, const char *id, const char *const *items, int n, int *at);
// a canvas: the mouse over r. mouse: from r's corner; pressed: this frame; down: held since pressed in it (button:
// which); delta: moved since the last frame while down; clicked (left), right_clicked, double_clicked; wheel: over it
typedef struct ux_canvas_io { bool hovered, pressed, down, clicked, right_clicked, double_clicked; int button; ui2d_vec2 mouse, delta; float wheel; } ux_canvas_io;
ux_canvas_io ux_canvas(ux *x, ui2d_rect r, const char *id);
// a slider on its own: dragged (or clicked) along it, *v from lo to hi
bool ux_slider(ux *x, const char *id, ui2d_rect r, float *v, float lo, float hi);

// markdown at the cursor, wrapped to the column (headings, paragraphs with **bold**, *emphasis*, `code` and links,
// lists, quotes, code blocks, rules, tables); size: its text's (0: the theme's); -> a link clicked (its url), or NULL
const char *ux_markdown(ux *x, const char *id, const char *text, float size);

// a window over everything, modal (the rest dimmed and not clicked; draw it last): its title, an x and Esc (*open
// false), w wide, h tall (0: as tall as what's in it); what's in it laid out as a column (scrolled when too tall).
// Its footer: ux_window_button, from the right; ux_window_footer: the rest of it
bool ux_window_begin(ux *x, const char *id, const char *title, bool *open, float w, float h);
bool ux_window_button(ux *x, const char *label, const char *icon, bool primary);
ui2d_rect ux_window_footer(ux *x);
void ux_window_end(ux *x);
void ux_set_seed(ux *x, const char *name);   // its ids apart from another ux's drawing into the same ui2d

// a table in r: its header (the titles; the line between two dragged: their widths, double-clicked: as at first), its
// rows under it, scrolled (striped, hovered lit). ux_table_row: the next row (clicked: true; selected: lit), then
// ux_table_cell for each column, its text in c. ux_table_reveal(row): scrolled to it (its index among those drawn)
void ux_table_begin(ux *x, const char *id, ui2d_rect r, const char *const *titles, int ncols);
bool ux_table_row(ux *x, bool selected);
void ux_table_cell(ux *x, const char *text, ui2d_color c);
void ux_table_reveal(ux *x, int row);
void ux_table_end(ux *x);

// a field on its own (no label), a hint shown while it's empty; changed: true (its text's new, as typed: live)
bool ux_input(ux *x, const char *id, ui2d_rect r, char *buf, int cap, const char *hint);
// typing in place: ux_edit_begin(id, text) then each frame ux_edit_inline(id, r, buf, cap) -> 1 applied (buf has it),
// -1 dropped, 0 still typing (drawn in r)
void ux_edit_begin(ux *x, uint64_t id, const char *text);
void ux_edit_begin_all(ux *x, uint64_t id, const char *text);
int ux_edit_chord(ux *x);                 // a Ctrl + letter typed into a field that has no use for it (its key, lower case; once), else 0
int ux_edit_enter_mods(const ux *x);      // the modifiers held with the last Enter in a field: 1 Ctrl, 2 Shift   // as ux_edit_begin, all of the text chosen (typing replaces it)
int  ux_edit_inline(ux *x, uint64_t id, ui2d_rect r, char *buf, int cap);
bool ux_editing(const ux *x, uint64_t id);

// a command line: an icon, its text in mono; -> UX_LINE_ENTER (Enter: buf has it, the keyboard kept), UX_LINE_UP or
// UX_LINE_DOWN (the arrows while typing: a history's, ux_line_set puts one in), 0
enum { UX_LINE_ENTER = 1, UX_LINE_UP, UX_LINE_DOWN, UX_LINE_ESCAPE };
int  ux_line(ux *x, const char *id, ui2d_rect r, char *buf, int cap, const char *hint, const char *icon);
void ux_line_set(ux *x, const char *id, const char *text);
void ux_focus(ux *x, const char *id, const char *text);   // a field (ux_input, ux_line) given the keyboard, text in it

// tabs: each its icon, its label and a second icon (unsaved: a dot; hovered: the x that closes it, a middle click too);
// the shown one lit, a line under it sliding to it; too many: each narrower. -> the one clicked, or -1; *close: -1 or
// the one to close
typedef struct ux_tab { const char *label, *icon, *tip; bool dirty, closable; const char *icon_tip; } ux_tab;   // (icon_tip: its icon is a button, what it does: ux_tabs_icon)
int ux_tabs(ux *x, const char *id, ui2d_rect r, const ux_tab *tabs, int n, int at, int *close);
int ux_tabs_ex(ux *x, const char *id, ui2d_rect r, const ux_tab *tabs, int n, int at, int *close, int *drag);   // drag: the tab dragged (-1)
int ux_tabs_icon(ux *x);   // after ux_tabs: the tab whose icon was clicked (-1: none)
int ux_tabs_menu(ux *x, ui2d_vec2 *at);   // after ux_tabs: the tab right-clicked (-1: none), at: under it (for its menu)
void ux_tabs_edges(ux *x, ui2d_rect r, const ux_tab *tabs, int n, int at, float *xs);   // where ux_tabs puts them: each one's left, then the last's right

// a chip: a toggle with its label (and its icon), lit while on; clicked: true
bool ux_chip(ux *x, ui2d_rect r, const char *id, const char *icon, const char *label, bool on);
float ux_chip_w(ux *x, const char *icon, const char *label);

// keys pressed since the last frame (not while a field has them), the mouse, text's width
bool ux_key(ux *x, SDL_Keycode key, bool ctrl);
bool ux_mouse_over(ux *x, ui2d_rect r);
float ux_text_w(ux *x, ux_face face, float size, const char *text);
// a scroll area's place: where it's going (*most: its content's height, last frame); set (now: no easing)
bool ux_vbar(ux *x, uint64_t id, ui2d_rect area, float content, float *scroll, float *to);   // a scroll bar at area's right: dragged, its track clicked (true: held)
float ux_scroll_get(ux *x, const char *id, float *most);
void ux_scroll_set(ux *x, const char *id, float y, bool now);

// a log: a ring of lines (the oldest dropped when its lines or its text are full), each with its level and time
typedef enum ux_log_level { UX_LOG_TRACE, UX_LOG_DEBUG, UX_LOG_INFO, UX_LOG_WARN, UX_LOG_ERROR, UX_LOG_LEVELS } ux_log_level;
typedef struct ux_log_line { uint32_t off, len; double time; uint8_t level; } ux_log_line;
typedef struct ux_log {
    double now;                           // the time the next line gets (seconds)
    ux_log_line *lines; int cap, first, count;
    char *text; uint32_t text_cap, text_end;
    uint64_t total;                       // lines ever added: line i is number total - count + i
    int level_count[UX_LOG_LEVELS];
} ux_log;
void ux_log_init(ux_log *l, int lines, size_t text);
void ux_log_free(ux_log *l);
void ux_log_text(ux_log *l, int level, const char *text);   // each of its lines a line
void ux_log_add(ux_log *l, int level, const char *fmt, ...);
void ux_log_clear(ux_log *l);
const char *ux_log_get(const ux_log *l, int i, int *level, double *time);   // i: 0 the oldest
// its view: a bar (the levels as chips, with their counts; a search, lit in the lines; follow, copy, clear) over the
// lines (only those in view drawn; warnings and errors tinted); a click selects, Shift+click a range; the mouse over
// it: Ctrl+C copies (the selected, or all shown), Ctrl+A, Escape, Home, End. Scrolling up stops following the newest,
// back at the bottom follows again. -> a line double-clicked (its text), or NULL
typedef struct ux_log_view {
    bool hide[UX_LOG_LEVELS];             // levels not shown
    char search[96];
    bool unfollow;                        // scrolled up: the newest not kept in view
    bool sel; uint64_t sel_a, sel_b;      // the lines selected (their numbers)
    bool timestamps, no_bar, no_icons;
} ux_log_view;
const char *ux_log_show(ux *x, const char *id, ui2d_rect r, ux_log *l, ux_log_view *v);

// a tree's row: folded or not (*open; leaf: no box), its depth's lines (Windows' style: a line down each level, a
// short one into the row), an icon, its label, a note on the right (dimmer), selected or a drop's target (lit)
typedef struct ux_tree_row { bool clicked, right_clicked, double_clicked, hovered, pressed, dragging; ui2d_vec2 drag; ui2d_rect rect; } ux_tree_row;
ux_tree_row ux_tree(ux *x, uint64_t id, int depth, bool *open, bool leaf, bool last, const char *icon, const char *label, const char *note, bool selected);
ux_tree_row ux_tree_ex(ux *x, uint64_t id, int depth, bool *open, bool leaf, bool last, const char *icon, const char *label, const char *note, bool selected, float meter);   // meter: a bar behind it (0..1, the profiler's; <= 0 none)
uint64_t ux_tree_edit_id(uint64_t row);   // its label typed in place (ux_edit_begin / ux_edit_inline with this id: the label hidden)
ui2d_rect ux_tree_label(ux *x, ux_tree_row r, int depth, bool icon);   // where its label is

// popups: a menu at the mouse (ux_context: opened by a right click on the last row, or ux_menu_open), items, submenus
// (hovering one opens it beside); a click outside closes them all
void ux_menu_open(ux *x, const char *id);
bool ux_context(ux *x, const char *id);   // the last row right-clicked: open; true while it's open
bool ux_menu_begin(ux *x, const char *id);
bool ux_menu_item(ux *x, const char *label, const char *icon);
bool ux_menu_item_ex(ux *x, const char *label, const char *icon, const char *shortcut, bool enabled, bool danger);
void ux_menu_separator(ux *x);
void ux_menu_label(ux *x, const char *text);   // a dim heading among the items
bool ux_menu_check(ux *x, const char *label, const char *icon, const char *shortcut, bool checked, bool enabled);   // an item, ticked when checked
void ux_menu_open_at(ux *x, const char *id, ui2d_vec2 at, float w);   // opened there (a menu bar's: under its title), at least w wide
bool ux_menu_is_open(const ux *x, const char *id);   // id NULL: any
bool ux_menu_swatch(ux *x, const char *label, ui2d_color c, const char *note, bool checked);   // an item with a colour's square (note: on its right)
unsigned ux_menu_age(const ux *x);   // an open menu's order of opening (0: none): the newest takes the keys
void ux_menu_close(ux *x);
bool ux_menu_sub_begin(ux *x, const char *label);
bool ux_menu_sub_begin_ex(ux *x, const char *label, const char *icon);
void ux_menu_sub_end(ux *x);
void ux_menu_end(ux *x);

// the Lucide icons this uses (the same as CUI's)
#define UX_ICON_CHEVRON_RIGHT "\xee\x81\xaf"
#define UX_ICON_CHEVRON_DOWN  "\xee\x81\xad"
#define UX_ICON_CHECK         "\xee\x81\xac"
#define UX_ICON_UNDO          "\xee\x8a\xa1"

// ---- more widgets (ux_more.c) ----------------------------------------------------------------------------------------
// a min / max range: two handles (a press: the nearer one there; between them: both dragged); step 0: any value
// a property's row with its label laid out as the others', the rest the caller's: its field's rect
// the next property's extras: a tooltip on its label (none given: the label itself, when it doesn't fit); tools,
// icons between its label and its field (up to 4, a tooltip each): -> true when it was clicked (told a frame on)
//   if (ux_prop_tool(x, UX_ICON_DICES, "New seed")) seed = rand();   ux_prop_int(x, "Seed", &seed, 0, 9999);
void ux_prop_tip(ux *x, const char *tip);
bool ux_prop_tool(ux *x, const char *icon, const char *tip);
ui2d_rect ux_prop_field(ux *x, const char *label);
bool ux_prop_minmax(ux *x, const char *label, float *a, float *b, float lo, float hi, float step);
// a curve, y over x (0..1): points dragged, a double-click adds one (on one: gone); smooth, no overshoot
#define UX_CURVE_MAX 8
typedef struct ux_curve { int n; float x[UX_CURVE_MAX], y[UX_CURVE_MAX]; } ux_curve;
bool ux_prop_curve(ux *x, const char *label, ux_curve *c);
float ux_curve_eval(const ux_curve *c, float t);
// a gradient: colours along a bar; stops dragged (down off it: gone), a click: its colour's picker, a double-click on
// the bar: a stop; *picked_stop (or NULL): the one picked
#define UX_GRADIENT_MAX 8
typedef struct ux_gradient { int n; float at[UX_GRADIENT_MAX]; uint8_t rgba[UX_GRADIENT_MAX][4]; } ux_gradient;
bool ux_prop_gradient(ux *x, const char *label, ux_gradient *g, int *picked_stop);
void ux_gradient_eval(const ux_gradient *g, float t, uint8_t out[4]);
// an angle in degrees: a dial (dragged round; Shift: by 15) and its number
bool ux_prop_angle(ux *x, const char *label, float *deg);
// an X / Y pad: a point in lo..hi on both (y up), pressed and dragged; its values beside it
bool ux_prop_xy(ux *x, const char *label, float v[2], float lo, float hi);
// a number with - / + (a click: a step, held: on; Shift: ten), its unit after it; lo < hi: kept within
bool ux_prop_spin(ux *x, const char *label, float *v, float lo, float hi, float step, const char *unit);
// a key's chord: a click listens for the next key and its modifiers (mods: 1 Ctrl, 2 Shift, 4 Alt; key 0: none)
bool ux_prop_key(ux *x, const char *label, int *key, int *mods);
void ux_key_name(int key, int mods, char *out, int cap);
// a file's path: typed, or the folder's button: the system's dialog (filter "png;jpg", NULL: any)
bool ux_prop_path(ux *x, const char *label, char *buf, int cap, const char *filter);
bool ux_prop_folder(ux *x, const char *label, char *buf, int cap);   // a folder's: the system's folder dialog
bool ux_prop_paths(ux *x, const char *label, char *buf, int cap, const char *filter);   // files, ";" between (several chosen at once)
// tags, comma-separated in buf: chips (x: gone), typed after them (Enter, a comma: one more)
bool ux_prop_tags(ux *x, const char *label, char *buf, int cap);
// values drawn small in r: a line, bars (lo >= hi: their own range); hovered: the value there
void ux_sparkline(ux *x, ui2d_rect r, const float *v, int n, float lo, float hi, ux_token color);
void ux_histogram(ux *x, ui2d_rect r, const float *v, int n, float lo, float hi, ux_token color);
// a search field: its magnifier, live as typed (true: changed), an x clearing it (Escape too)
bool ux_search(ux *x, const char *id, ui2d_rect r, char *buf, int cap, const char *hint);
// a text area: plain text over lines (the code editor's keys and menu, no gutter); ux_prop_textarea: in a property row
bool ux_textarea(ux *x, const char *id, ui2d_rect r, char *buf, int cap, const char *placeholder);
bool ux_prop_textarea(ux *x, const char *label, char *buf, int cap, int lines);
