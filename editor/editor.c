// editor.c: the editor's UI (docs/DESIGN.md §9), on our widgets (editor/ux): the engine owns the window and the
// renderer; the editor's frame is one ui2d (the shell's), drawn by rd into the window's target (editor_shell_draw).
// The world's tree (Scene), a node's components (Inspector, from their schemas or values) or a system's state,
// the world drawn (Viewport: a click selects), Save, Undo and Redo; Play, Pause, Step and Stop (M2).
#include "editor.h"
#include "style.h"
#include "strings.h"
#include "plugins.h"
#include "browser.h"
#include "thumbs.h"
#include "ux/ux.h"
#include "ux/ux_code.h"
#include "ux/ux_dock.h"
#include "engine/components.h"
#include "engine/draw2d.h"
#include "engine/draw3d.h"
#include "engine/pads.h"
#include "engine/ui2d_rd.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct editor {
    // the editor as systems hear it (code.h: on_editor, rp_editor, rp_point_at): the parts drawn this frame (play, game,
    // tree, props, timeline, code), what was last told
    ui2d_rect part[6]; bool part_on[6];
    code *tut_code; node_h tut_sel; int tut_play, tut_line, tut_ver, tut_compiles; double tut_now; char tut_file[1024];
    rd_backend *rd;
    SDL_Window *win;
    ux *ux, *ux_tree, *ux_assets, *ux_lg, *ux_con, *ux_cd, *ux_at, *ux_as;   // our own widgets (editor/ux): the panels
    // the shell: the whole window (the bar on top, its menus, the docked panels, the windows over them): a ui2d of
    // its own, the mouse all its (each panel's ux draws into it, in its leaf)
    ux *ux_sh, *ux_vp;                    // (the shell's; the viewport's)
    ui2d_ctx *sh_u;
    ux_dock *dock;                        // the panels' layout (editor/ux/ux_dock)
    ui2d_rect host;                       // the panel being drawn: where (points, in the window)
    float sh_mx, sh_my, sh_wheel;         // (the mouse in points; the wheel since the last frame)
    bool sh_held[3], sh_latch[3], sh_in, sh_cap, sh_latch_was, sh_latch_r;   // (a press this frame: any, the right)
    int bar_menu;                         // (the menu bar's open one, its title's number)
    struct { uint64_t key; ux_code *c; Uint64 used; } codeeds[16];   // (Code's editors: one a file (and its gen): caret, undo)
    char tree_filter[64];                 // (the tree's filter box)
    bool tree_menu;                       // (a row right-clicked: its menu to open)
    world *w;
    code *code;
    timeline *tl;
    assets *assets;
    int speed;                            // index into speeds[]
    play_state play;
    int play_depth;                       // the undo depth when Play started: more, and Stop has writes to take back
    uint32_t play_writes;                 // world_writes then: Stop puts it back (nothing to save)
    int steps;                            // Step, paused: ticks to run
    int after_break;                      // (Stop / Pause / Play (state + 1) or Step (-1) asked while stopped: once the tick ends)
    node_h sel;                           // the selected node (the last one picked)
    node_h msel[256]; int nmsel;          // the others selected with it (Ctrl+click, Shift+click in the tree)
    node_h msel_for, sel_anchor;          // (the sel they go with: another picked elsewhere, they go; Shift's start)
    node_h rows[4096], rows_next[4096]; int nrows, nrows_next;   // (the tree's rows shown, in order: Shift+click's range)
    bool *open;                           // the tree's open nodes, by node index
    int nopen;
    // edits: writes to one field in a row (a drag, typing) are one undo step
    node_h edit_node;
    int edit_kind;
    char edit_key[128];
    double edit_time;
    ux_log log;                           // (SDL_Log's lines; its view's filters)
    ux_log_view log_view;
    ui2d_rect view;                       // the viewport panel's picture, last frame, in points (in the window)
    // the move gizmo (a selected 3D node): the axis dragged (-1: none), where from, what it was then
    int giz_axis;
    // the fly camera: a camera3d node seen from the editor's own eye (right mouse held in the viewport: the
    // mouse looks, WASD / QE move). Not the world's: drawing, picking and the gizmo use it, nothing is written
    node_h fly_cam;                       // (idx 0: the game's cameras)
    float fly_pos[3], fly_yaw, fly_pitch, fly_speed, fly_dx, fly_dy;
    bool flying, fly_rmb;
    Uint64 fly_last;
    bool giz_was_down, giz_dragged;
    // the tree: its menu's action (done once the tree is drawn), renaming, a node dragged onto another
    enum { TREE_NONE, TREE_NEW, TREE_DUP, TREE_RENAME, TREE_DELETE } tree_act;
    node_h tree_on;                       // what the action is on
    bool renaming;                        // (its name being typed, in its row)
    char rename[64];
    node_h tdrag, tdrop, tdrop_was;       // pressed on, and under the mouse while it's dragged (and the last frame's)
    bool tdrag_on;
    node_h drag2d;                        // a 2D node pressed on in the game view (dragged once the mouse moves)
    bool drag2d_on;
    float drag2d_from[2], drag2d_start[2];   // the mouse (game units) and its transform's x, y when pressed
    int drag2d_mode;                      // 0 move; 1 turn (Alt held when pressed); 2 scale (Shift)
    float drag2d_r, drag2d_s[2], drag2d_pivot[2];   // its turn and scale then; where it is (game units)
    float giz_from[2], giz_dir[2], giz_len, giz_start;
    int giz_mode;                         // DRAW2D_MOVE, DRAW2D_ROTATE, DRAW2D_SCALE (its buttons; Space over the view: the next)
    float giz_o[2], giz_angle, giz_turned;   // (turning: the middle, the mouse's last angle round it, how far it went)
    bool giz_facing;                      // (its axis toward the eye)
    // the 2D gizmo (a selected 2D node): the part dragged (-1 none; 0 x, 1 y, 3 the middle; Rotate: 0 its ring), from where
    int g2_part;
    float mouse_at[2];                    // (the game's mouse: where it was last told, its left button)
    bool mouse_in, mouse_down;
    float volume_was;                     // (the volume before a mute)
    Uint64 pulled_at;                     // (world_pull: when the world's folder was last looked at)
    float g2_from[2], g2_start[5], g2_o[2], g2_angle, g2_turned, g2_inv[4], g2_dir[2][2], g2_unit;
    float scale;                          // pixels a point
    bool show[8];
    // the code panel: a system's file, edited; saved, it compiles again
    char code_file[1024];
    char goto_file[1024];                 // (a plugin's ed_code_goto: the line shown once that file is open)
    int goto_line;
    int goto_at, goto_len;                // (go to definition: bytes selected there instead, goto_len > 0)
    int code_line;                        // (the Code panel's caret: F9 there)
    char stop_file[1024];                 // (where the world last stopped: shown once each time)
    int stop_line;
    code *bp_loaded;                      // (the systems whose breakpoints were set from replay.ini's [breakpoints])
    struct codetab { char file[1024]; char *buf; bool dirty; SDL_Time mtime; Uint64 saved; int version, gen; } ctabs[12];   // the Code panel's files (code_*: the shown one's)
    int nctabs, ctab;
    node_h code_sel_last;                 // (a system picked in the tree: its file shown, once)
    int bp_version;                       // (code_break_version when saved)
    char *code_buf;
    bool code_dirty, code_focused;
    Uint64 code_saved;                    // (the saved text's hash: edits undone back to it, not dirty)
    int code_version, code_gen;           // (its text's changes, counted; set from outside (a plugin): its editor made anew)
    SDL_Time code_mtime;
    Uint64 code_checked;
    // the console: a line of C², and what it gave
    char con_line[1024];
    ux_log con_log;
    ux_log_view con_view;
    char con_hist[32][256]; int con_nhist, con_at;   // (the lines run, newest last; Up and Down walk them)
    bool style_open, styled;              // the Style screen; a saved style (then the system's light/dark is ignored)
    char style_path[1024];                // replay.ini beside the executable (its [theme] section)
    char title[256];
    // plugins (editor/plugins.h): the Assets panel lists the world's assets/, the Edit panel shows the open ones (tabs beside the code's)
    plugins *plugins;
    browser *browser;
    browser_out bout;                     // what the browser did this frame (a file to open, one dragged)
    plugin_doc *docs[16];
    int ndocs, doc_tab;
    bool asset_focused;                   // a plugin's document in the Edit panel was clicked last: Ctrl+S saves it
    ui2d_rect insp_last;
    ui2d_rect insp_rect;                  // the Inspector's, last drawn (a press there keeps a document's focus: its fields are there)
    int tm_map[28], tm_n, tm_at;          // the Edit panel's tabs (code k, document -1 - i), the one right-clicked (its menu)
    bool reset_layout;                    // the layout as it starts, asked (View, or a panel tab's menu)
    char bs_file[1024]; char *bs_buf; bool bs_dirty, bs_focused; uint64_t bs_saved; ux_code *bs_ed; int bs_gen;   // the Beside panel's file (Replay's "open beside")
    bool thumb_done, thumb_again;         // (the game's picture: looked at this play / asked for again; thumbs.h)
    bool autoplay;                        // (a world just opened: Play, next frame, its systems compiled first)
    bool restore_session;                 // (a world just opened: its tabs as View > Save layout kept them, next frame)
    ux_code_result code_res; bool code_res_ok; ux_code *code_res_ed; char code_res_file[1024];   // (the code shown last (Edit's, Beside's): the status bar's)
    int nav;                              // what to open next frame: 1 quick open (Ctrl+P), 2 the commands (Ctrl+Shift+P), 3 find in files (Ctrl+Shift+F), 4 TODOs
    char **qfiles; int nqfiles;           // (quick open's: the world's files, gathered when it opens)
    bool find_open, find_todo, find_case, find_dirty, find_focus;
    char find_text[128];
    struct { char file[512]; int line; char text[120]; } *found; int nfound, capfound;
    Uint64 find_typed;
    bool edit_doc;                        // the Edit panel shows a plugin's document (docs[doc_tab]), not a code tab
    // the menu (the burger, top left): worlds open, recent ones; one to open next (replay.c takes it)
    char recent[8][1024];
    int nrecent;
    char rfiles[12][1024];                // (files opened in the Edit panel, the last first: its Recent, by Open)
    int nrfiles;
    char want_world[1024];                // (editor_take_world)
    char asked_world[1024];               // waiting for "unsaved changes?"
    bool ask_discard;
    bool menus;                           // the menu bar shown (the burger)
    SDL_AtomicInt picked;                 // the folder dialog chose one (its callback: another thread)
    char picked_dir[1024];
    char open_later[1024];
    char front_later[32];
    Uint64 busy;
    char loose[1024];                     // a file opened outside any world: its folder, shown in the Assets panel                          // the last input (ms): systems and plugins compile one a frame when idle                 // a panel to bring forward once the dock is there                // a file to open once the plugins are there (editor_browse at a file)
};

enum { P_SCENE, P_VIEWPORT, P_CODE, P_LOG, P_CONSOLE, P_INSPECTOR, P_ASSETS, P_ASSET, NPANELS };
enum { CODE_CAP = 256 * 1024 };
static const char *const editor__layout =
    "dock1 h0.16([*Scene],h0.76(v0.68(h0.56([*Viewport],h0.5([*Code],[*Asset])),[*Assets,Log,Console]),[*Inspector]))";   // (Asset: the Beside panel, hidden till a file is opened beside)
static const char *const speed_names[] = { "\xc2\xbc", "\xc2\xbd", "1", "2", "4" };
static const double speeds[] = { 0.25, 0.5, 1, 2, 4 };
static const char *const titles[NPANELS] = { "Scene", "Viewport", "Code", "Log", "Console", "Inspector", "Assets", "Asset" };
static const char *panel_label(int i) {   // (shown: in the chosen language; the layout keeps the English names)
    switch (i) {                          // (each a TR call of its own: editor/tools/strings.py finds them)
    case P_SCENE: return TR("TAB_SCENE", "Scene");
    case P_VIEWPORT: return TR("TAB_VIEWPORT", "Viewport");
    case P_CODE: return TR("TAB_EDIT", "Edit");   // (its files, as tabs: code and text, and the plugins' documents)
    case P_LOG: return TR("TAB_LOG", "Log");
    case P_CONSOLE: return TR("TAB_CONSOLE", "Console");
    case P_INSPECTOR: return TR("TAB_INSPECTOR", "Inspector");
    case P_ASSETS: return TR("TAB_ASSETS", "Assets");
    case P_ASSET: return TR("TAB_BESIDE", "Beside");   // (a second text file, beside the Edit panel; the layout keeps the name "Asset")
    default: return titles[i];
    }
}
static const char *const icons[NPANELS] = { UX_ICON_LAYERS, UX_ICON_MONITOR, UX_ICON_CODE, UX_ICON_TERMINAL, UX_ICON_SQUARE_TERMINAL,
                                            UX_ICON_SLIDERS_HORIZONTAL, UX_ICON_FOLDER, UX_ICON_FILE };

// ---- the platform -------------------------------------------------------------------------------------

// window units per point: 1.5 at 150% on Windows and X11, 1 on macOS/Wayland
static float units(SDL_Window *w) {
    float density = SDL_GetWindowPixelDensity(w), display = SDL_GetWindowDisplayScale(w);
    float k = density > 0 && display > 0 ? display / density : 1.0f;
    return k > 0.25f && k < 8 ? k : 1.0f;
}

// a panel drawn into the shell's ui2d, in its dock leaf (e->host): its corner the origin, clipped to it
static ui2d_ctx *host_begin(editor *e) {
    ui2d_push_transform(e->sh_u, e->host.x, e->host.y, 1);
    ui2d_push_clip(e->sh_u, (ui2d_rect){ 0, 0, e->host.w, e->host.h });
    return e->sh_u;
}
static void host_rect(editor *e, float *w, float *h) { *w = e->host.w; *h = e->host.h; }
static void host_end(editor *e) { ui2d_pop_clip(e->sh_u); ui2d_pop_transform(e->sh_u); }
enum { PART_PLAY, PART_GAME, PART_TREE, PART_PROPS, PART_TIMELINE, PART_CODE, PARTS };
static const char *const part_names[PARTS] = { "play", "game", "tree", "props", "timeline", "code" };
static void part_at(editor *e, int k, ui2d_rect r) { e->part[k] = r; e->part_on[k] = true; }
static void editor__point(editor *e, ux *x, float w, float h);
static void panel_assets(editor *e);
static void close_doc(editor *e, int i);
static void beside_open(editor *e, const char *path);
static void beside_save(editor *e);
static void panel_beside(editor *e);
static void show_folder(const char *dir);
static void open_asset(editor *e, const char *path);
static void code_save(editor *e);
static void rfiles_add(editor *e, const char *file);
static void rfiles_save(editor *e);
static void front_panel(editor *e, const char *title);
static void open_asset(editor *e, const char *path);
static bool text_file(const char *path);

static bool keys_taken(editor *e) { return ux_wants_keyboard(e->ux_sh) || ux_wants_keyboard(e->ux_at) || ux_wants_keyboard(e->ux_vp) || ux_wants_keyboard(e->ux) || ux_wants_keyboard(e->ux_tree) || ux_wants_keyboard(e->ux_assets) || ux_wants_keyboard(e->ux_lg) || ux_wants_keyboard(e->ux_con) || ux_wants_keyboard(e->ux_cd) || ux_wants_keyboard(e->ux_as); }   // (a field has them: no shortcuts)

static void editor__pad_key(const char *key, bool down, int player, void *user) {   // (a pad: the game's, while it plays)
    editor *e = user;
    if (e->play == PLAY_RUNNING && e->code && e->tl) tl_key(e->tl, key, down, player);
}

// the shell's share of the mouse (the bar's, an open menu's): true when it took the event
#define EDITOR__BAR (style_bar())   // (the top bar's height: the style's)
static bool shell_event(editor *e, const SDL_Event *ev, float k) {
    switch (ev->type) {
    case SDL_EVENT_WINDOW_MOUSE_LEAVE: e->sh_in = false; return false;
    case SDL_EVENT_MOUSE_MOTION:
        if (e->flying) return false;
        e->sh_mx = ev->motion.x / k; e->sh_my = ev->motion.y / k; e->sh_in = true;
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP:
        e->sh_mx = ev->button.x / k; e->sh_my = ev->button.y / k; e->sh_in = true;
        break;
    case SDL_EVENT_MOUSE_WHEEL: break;
    case SDL_EVENT_KEY_DOWN:
        if (ev->key.key == SDLK_ESCAPE && ux_menu_is_open(e->ux_sh, NULL)) { ux_menu_close(e->ux_sh); return true; }
        return false;
    default: return false;
    }
    bool mine = true;                     // (the whole window is the shell's)
    int b = ev->type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev->type == SDL_EVENT_MOUSE_BUTTON_UP
          ? (ev->button.button == SDL_BUTTON_LEFT ? 0 : ev->button.button == SDL_BUTTON_RIGHT ? 1 : 2) : -1;
    if (ev->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        if (mine) { e->sh_cap = true; e->sh_held[b] = e->sh_latch[b] = true; return true; }
        return false;
    }
    if (ev->type == SDL_EVENT_MOUSE_BUTTON_UP) {
        if (e->sh_cap) {
            e->sh_held[b] = false;
            if (!e->sh_held[0] && !e->sh_held[1] && !e->sh_held[2]) e->sh_cap = false;
            return true;
        }
        return false;
    }
    if (ev->type == SDL_EVENT_MOUSE_WHEEL) { if (mine) { e->sh_wheel += ev->wheel.y; return true; } return false; }
    if (mine) return true;
    return false;
}

bool editor_event(editor *e, const SDL_Event *ev) {
    if (pads_event(ev, editor__pad_key, e)) return true;
    if (ev->type == SDL_EVENT_KEY_DOWN && (ev->key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) && !ev->key.repeat) {   // (anywhere: quick open, the commands, find in files)
        bool shift = (ev->key.mod & SDL_KMOD_SHIFT) != 0;
        if (ev->key.key == SDLK_P) { e->nav = shift ? 2 : 1; return true; }
        if (ev->key.key == SDLK_F && shift) { e->nav = 3; return true; }
    }
    if (ev->type == SDL_EVENT_KEY_DOWN && ev->key.key == SDLK_F1 && !ev->key.repeat) { e->nav = 2; return true; }   // (F1: the commands, as Replay)
    bool took = false;                    // (each sees the keys: a field of ours that has them takes them)
    ux *xs[10] = { e->ux, e->ux_tree, e->ux_assets, e->ux_lg, e->ux_con, e->ux_cd, e->ux_at, e->ux_as, e->ux_sh, e->ux_vp };
    int menu = -1;                        // (a menu open, anywhere: the keys are its alone, not a field's under it)
    unsigned newest = 0;
    for (int i = 0; i < 10; i++) if (ux_menu_age(xs[i]) > newest) { newest = ux_menu_age(xs[i]); menu = i; }
    if (menu >= 0 && (ev->type == SDL_EVENT_KEY_DOWN || ev->type == SDL_EVENT_KEY_UP || ev->type == SDL_EVENT_TEXT_INPUT))
        took = ux_event(xs[menu], ev);
    else for (int i = 0; i < 10; i++) took |= ux_event(xs[i], ev);
    if (took) return true;    // (a field of ours has the keys: its)
    if (ev->type != SDL_EVENT_WINDOW_EXPOSED) e->busy = SDL_GetTicks();   // (someone's doing something: no compiling now)
    float k = units(e->win);
    if (shell_event(e, ev, k)) return true;   // (the bar's, or an open menu's)
    switch (ev->type) {
    case SDL_EVENT_QUIT: case SDL_EVENT_WINDOW_CLOSE_REQUESTED: return false;
    case SDL_EVENT_MOUSE_MOTION:
        if (e->flying) { e->fly_dx += ev->motion.xrel; e->fly_dy += ev->motion.yrel; break; }   // (looking)
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (e->flying) { e->fly_speed = SDL_clamp(e->fly_speed * SDL_powf(1.25f, ev->wheel.y), 0.25f, 200.0f); break; }
        break;
    case SDL_EVENT_KEY_DOWN: case SDL_EVENT_KEY_UP: {
        // the editor's keys, unless a text field has the keyboard (it has its own undo)
        bool ctrl = (ev->key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0, shift = (ev->key.mod & SDL_KMOD_SHIFT) != 0;
        if (ev->type == SDL_EVENT_KEY_DOWN && ctrl && ev->key.key == SDLK_S && e->bs_focused) { beside_save(e); break; }   // (the Beside panel's)
        if (ev->type == SDL_EVENT_KEY_DOWN && ctrl && ev->key.key == SDLK_S && e->code_focused) { code_save(e); break; }   // (the code panel's)
        if (ev->type == SDL_EVENT_KEY_DOWN && ctrl && ev->key.key == SDLK_S && e->asset_focused && e->ndocs) {   // (a document shown in Edit: its)
            if (plugins_save(e->docs[e->doc_tab])) ux_saved(e->ux_as);
            break;
        }
        if (ev->type == SDL_EVENT_KEY_DOWN && !ev->key.repeat && ev->key.key == SDLK_F5 && e->w) {
            if (e->code && code_stopped(e->code, NULL, 0, NULL)) code_break_go(e->code, 1);   // (stopped at a breakpoint: on)
            else editor_play(e, e->play == PLAY_STOPPED ? PLAY_RUNNING : PLAY_STOPPED);
            break;
        }
        if (e->flying) break;               // flying: WASD... are the camera's (read each frame), not the game's
        if (e->play == PLAY_RUNNING && !keys_taken(e) && !ctrl && !(e->code && code_stopped(e->code, NULL, 0, NULL))) {   // playing: the keys are the game's (not stopped mid-tick)
            if (!ev->key.repeat && e->code) {
                char name[64];
                SDL_strlcpy(name, SDL_GetKeyName(ev->key.key), sizeof name);
                for (char *c = name; *c; c++) *c = (char)SDL_tolower((unsigned char)*c);
                if (*name && e->tl) tl_key(e->tl, name, ev->type == SDL_EVENT_KEY_DOWN, 1);
            }
            break;
        }
        if (ev->type == SDL_EVENT_KEY_DOWN && ctrl && e->w && !keys_taken(e) && e->play == PLAY_STOPPED && !(e->asset_focused && e->ndocs)) {   // (a document in Edit: its plugin's undo)
            if (ev->key.key == SDLK_Z && !shift) { editor_undo(e); break; }
            if (ev->key.key == SDLK_Y || (ev->key.key == SDLK_Z && shift)) { editor_redo(e); break; }
            if (ev->key.key == SDLK_S) { editor_save(e); break; }
        }
        break;
    }
    case SDL_EVENT_SYSTEM_THEME_CHANGED:     // (the system's light or dark, unless a style was saved)
        if (!e->styled) { style s; int dark = SDL_GetSystemTheme() != SDL_SYSTEM_THEME_LIGHT; if (style_get()->accent == STYLE_CUSTOM) style_defaults_custom(&s, dark, style_get()->custom); else style_defaults(&s, dark, style_get()->accent); style_set(&s); }
        break;
    default: break;
    }
    return true;
}

// ---- the log (SDL_Log goes there too) ------------------------------------------------------------

void editor_log(editor *e, int level, const char *text) {
    e->log.now = SDL_GetTicks() / 1000.0;
    ux_log_text(&e->log, level, text);
}

static SDL_LogOutputFunction prev_log;
static void *prev_log_user;
static void log_hook(void *user, int category, SDL_LogPriority p, const char *msg) {
    if (prev_log) prev_log(prev_log_user, category, p, msg);   // still to stderr
    int level = p <= SDL_LOG_PRIORITY_VERBOSE ? 0 : p == SDL_LOG_PRIORITY_DEBUG ? 1 : p == SDL_LOG_PRIORITY_INFO ? 2 : p == SDL_LOG_PRIORITY_WARN ? 3 : 4;
    editor_log(user, level, msg);
}

// ---- the world: save, undo, redo ---------------------------------------------------------------------

static void edit_done(editor *e) { e->edit_kind = -1; e->edit_key[0] = 0; }

void editor_save(editor *e) {
    if (!e->w) return;
    if (e->play != PLAY_STOPPED) { SDL_Log("save: stop the game first (F5): what it changed isn't saved"); return; }
    int n = world_save(e->w, NULL, false);
    char note[160];
    if (n < 0) { SDL_Log("save: could not write to %s", world_dir(e->w)); SDL_snprintf(note, sizeof note, TR("TOAST_SAVE_FAILED", "Could not save to %s"), world_dir(e->w)); ux_toast(e->ux, note, UX_ICON_SAVE, 3); }
    else { SDL_Log("save: %d file%s written to %s", n, n == 1 ? "" : "s", world_dir(e->w)); ux_saved(e->ux); ux_saved(e->ux_tree); ux_saved(e->ux_assets);
           SDL_snprintf(note, sizeof note, TR("TOAST_SAVED", "Saved: %d file(s)"), n); ux_toast(e->ux, note, UX_ICON_SAVE, 1); }
    edit_done(e);
}
void editor_undo(editor *e) {
    if (!e->w || e->play != PLAY_STOPPED) return;
    const char *what = world_undo_label(e->w);
    char label[64];
    SDL_strlcpy(label, what, sizeof label);
    if (world_undo(e->w)) SDL_Log("undo: %s", label);
    edit_done(e);
}
void editor_redo(editor *e) {
    if (!e->w || e->play != PLAY_STOPPED) return;
    char label[64];
    SDL_strlcpy(label, world_redo_label(e->w), sizeof label);
    if (world_redo(e->w)) SDL_Log("redo: %s", label);
    edit_done(e);
}

// Play: the world's writes from now on are one undo step, "play"; Stop takes it back (the world as it was
// before Play, with nothing to save), and Redo brings back what the game did
play_state editor_play_state(editor *e) { return e->play; }
int editor_take_steps(editor *e) { int n = e->steps; e->steps = 0; return n; }
double editor_speed(editor *e) { return speeds[e->speed]; }
void editor_play(editor *e, play_state to) {
    if (!e->w || to == e->play) return;
    if (e->code && code_stopped(e->code, NULL, 0, NULL)) {   // (mid-tick, inside a system: it runs to the tick's end, no
        code_break_release(e->code);      //  more stops, and then this is done: editor_frame)
        e->after_break = to + 1;
        return;
    }
    if (e->play == PLAY_STOPPED) {        // a new session
        int unsaved = 0;                  // (the Code panel's unsaved systems: played as they are there, not written)
        for (int k = 0; e->code && k < e->nctabs; k++) {
            bool dirty = k == e->ctab ? e->code_dirty : e->ctabs[k].dirty;
            const char *buf = k == e->ctab ? e->code_buf : e->ctabs[k].buf;
            const char *f = k == e->ctab ? e->code_file : e->ctabs[k].file, *b = strrchr(f, '/'), *b2 = strrchr(f, '\\');
            if (b2 > b) b = b2;
            bool sys = b && (!strcmp(b + 1, "system.c2") || !strcmp(b + 1, "system.c"));
            if (dirty && buf && sys) { code_set_text(e->code, f, buf); unsaved++; }
        }
        if (unsaved) { code_poll(e->code); SDL_Log("play: %d unsaved system%s played as in the editor (not saved)", unsaved, unsaved == 1 ? "" : "s"); }
        if (e->code && code_pending(e->code)) {   // (systems not compiled yet: now, all)
            Uint64 t0 = SDL_GetTicks();
            int n = code_compile(e->code, -1);
            SDL_Log("play: %d system%s compiled first (%u ms)", n, n == 1 ? "" : "s", (unsigned)(SDL_GetTicks() - t0));
        }
        int bad = 0;                      // (a system that doesn't compile: not played; the game view says which)
        for (int i = 0; e->code && i < code_count(e->code); i++) if (code_at(e->code, i)->state == SYS_ERROR) {
            const code_system *s = code_at(e->code, i);
            SDL_Log("play: systems/%s doesn't compile:\n%s", s->name, s->message);
            bad++;
        }
        if (bad) { SDL_Log("play: not started: %d system%s to fix first (Ctrl+S in the Code panel compiles it again)", bad, bad == 1 ? "" : "s"); return; }
        world_commit(e->w, "play");
        e->play_depth = world_undo_depth(e->w);
        e->play_writes = world_writes(e->w);
        if (e->tl) tl_begin(e->tl);
        edit_done(e);
        SDL_Log("play%s", e->code && code_count(e->code) ? "" : ": no systems (systems/<name>/system.c2)");
    }
    if (to == PLAY_STOPPED) {
        if (e->tl) tl_end(e->tl);
        int n = world_undo_depth(e->w) > e->play_depth ? 1 : 0;
        if (n) world_undo(e->w);
        world_set_writes(e->w, e->play_writes);
        edit_done(e);
        SDL_Log("stop: the world as it was before Play%s", n ? " (Redo: as the game left it)" : "");
        if (e->code && code_texts_clear(e->code)) code_poll(e->code);   // (unsaved texts played: the files again)
        audio_music(NULL, NULL, 0, false);   // (the game's music off, its buses as they were)
        audio_bus_volume("sfx", 1); audio_bus_volume("music", 1);
    } else if (to == PLAY_PAUSED) SDL_Log("pause at %.2f s", e->tl ? tl_now(e->tl) * TL_DT : 0.0);
    e->play = to;
    e->steps = 0;
    if (to == PLAY_RUNNING) front_panel(e, "Viewport");   // (playing: the game in front)
}

// one tick, paused: started first if stopped, paused if running
static void editor_step(editor *e) {
    if (!e->w) return;
    if (e->code && code_stopped(e->code, NULL, 0, NULL)) { code_break_release(e->code); e->after_break = -1; return; }   // (the tick ended: paused)
    if (e->play == PLAY_STOPPED) editor_play(e, PLAY_PAUSED);
    else if (e->play == PLAY_RUNNING) editor_play(e, PLAY_PAUSED);
    if (e->play == PLAY_PAUSED) e->steps++;
}

// a write is about to happen to (node, kind, key): a new undo step unless it's the same field as the last
// write, less than a second ago (dragging a number, typing in a field). Playing: part of the play step.
static void editing(editor *e, node_h n, int kind, const char *key) {
    if (e->play != PLAY_STOPPED) return;
    double now = SDL_GetTicks() / 1000.0;
    if (n.idx != e->edit_node.idx || n.gen != e->edit_node.gen || kind != e->edit_kind || strcmp(key, e->edit_key) || now - e->edit_time > 1.0) {
        char path[256], label[48];
        world_path(e->w, n, path, sizeof path);
        SDL_snprintf(label, sizeof label, "%s.%s of %s", world_kind_name(e->w, kind), key, path);
        world_commit(e->w, label);
        e->edit_node = n; e->edit_kind = kind;
        SDL_strlcpy(e->edit_key, key, sizeof e->edit_key);
    }
    e->edit_time = now;
}

// ---- panels --------------------------------------------------------------------------------------

static bool *open_of(editor *e, node_h n) {
    if ((int)n.idx >= e->nopen) {
        int cap = (int)n.idx + 256;
        e->open = realloc(e->open, sizeof(bool) * cap);
        for (int i = e->nopen; i < cap; i++) e->open[i] = i <= 1;   // the root starts open
        e->nopen = cap;
    }
    return &e->open[n.idx];
}

// selects a node and opens the tree down to it
static void select_node(editor *e, node_h n) {
    e->sel = n;
    for (node_h p = world_parent(e->w, n); p.idx; p = world_parent(e->w, p)) *open_of(e, p) = true;
}

// more than one selected: the tree's Ctrl+click (one more, or one less), Shift+click (the rows between)
static bool same_node(node_h a, node_h b) { return a.idx == b.idx && a.gen == b.gen; }
static bool is_selected(editor *e, node_h n) {
    if (same_node(n, e->sel)) return true;
    for (int i = 0; i < e->nmsel; i++) if (same_node(n, e->msel[i])) return true;
    return false;
}
static void select_one(editor *e, node_h n) { e->sel = n; e->nmsel = 0; e->sel_anchor = n; e->msel_for = n; }
static void select_set(editor *e, node_h n, bool on) {   // (one in or out of those picked)
    bool is = is_selected(e, n);
    if (on == is) return;
    if (on) { if (e->sel.idx && e->nmsel < 256) e->msel[e->nmsel++] = e->sel; e->sel = n; return; }
    if (same_node(n, e->sel)) { if (e->nmsel) e->sel = e->msel[--e->nmsel]; else e->sel = (node_h){ 0 }; return; }
    for (int i = 0; i < e->nmsel; i++) if (same_node(n, e->msel[i])) { e->msel[i] = e->msel[--e->nmsel]; return; }
}
static void select_tree(editor *e, node_h n, bool on, int depth) {   // (it and all under it, open in the tree or not)
    if (depth > 64) return;
    for (node_h c = world_first(e->w, n); c.idx; c = world_next(e->w, c)) select_tree(e, c, on, depth + 1);
    select_set(e, n, on);
}
static void select_click(editor *e, node_h n, int mods) {
    if ((mods & 1) && e->w && world_first(e->w, n).idx) {   // Ctrl on a folder: it and all under it in or out, by its own state
        bool on = !is_selected(e, n);
        select_tree(e, n, on, 0);
        if (on) { select_set(e, n, false); select_set(e, n, true); }   // (the folder the one picked last)
        e->sel_anchor = e->sel;
        e->msel_for = e->sel;
        return;
    }
    if (mods & 1) {                       // Ctrl: in or out
        if (same_node(n, e->sel)) { if (e->nmsel) e->sel = e->msel[--e->nmsel]; else e->sel = (node_h){ 0 }; }   // (picked: let go, even the only one)
        else {
            int at = -1;
            for (int i = 0; i < e->nmsel; i++) if (same_node(n, e->msel[i])) at = i;
            if (at >= 0) e->msel[at] = e->msel[--e->nmsel];
            else { if (e->sel.idx && e->nmsel < 256) e->msel[e->nmsel++] = e->sel; e->sel = n; }
        }
        e->sel_anchor = e->sel;
    } else if ((mods & 2) && e->sel_anchor.idx) {   // Shift: the rows from where it started to this one
        int a = -1, b = -1;
        for (int i = 0; i < e->nrows; i++) { if (same_node(e->rows[i], e->sel_anchor)) a = i; if (same_node(e->rows[i], n)) b = i; }
        if (a < 0 || b < 0) { select_one(e, n); return; }
        e->nmsel = 0;
        for (int i = SDL_min(a, b); i <= SDL_max(a, b) && e->nmsel < 256; i++) if (!same_node(e->rows[i], n)) e->msel[e->nmsel++] = e->rows[i];
        e->sel = n;
        for (int i = SDL_min(a, b); i <= SDL_max(a, b); i++) {   // (a folded folder in the range: all under it too, as Ctrl+click picks it)
            node_h r = e->rows[i];
            bool folded = world_first(e->w, r).idx && !(i + 1 < e->nrows && same_node(world_parent(e->w, e->rows[i + 1]), r));
            if (folded) for (node_h c = world_first(e->w, r); c.idx; c = world_next(e->w, c)) select_tree(e, c, true, 1);
        }
        if (!same_node(e->sel, n)) { select_set(e, n, false); select_set(e, n, true); }   // (the one clicked: picked last)
    } else select_one(e, n);
    e->msel_for = e->sel;
}
// the selected, for an action on all of them: none inside another one taken, nor the top (n: the one acted on)
static int selected_list(editor *e, node_h n, node_h *out, int cap) {
    if (!is_selected(e, n) || !e->nmsel) { out[0] = n; return 1; }
    node_h all[257];
    int na = 0, k = 0;
    all[na++] = e->sel;
    for (int i = 0; i < e->nmsel; i++) all[na++] = e->msel[i];
    for (int i = 0; i < na && k < cap; i++) {
        if (!world_alive(e->w, all[i]) || !world_parent(e->w, all[i]).idx) continue;
        bool inside = false;
        for (int j = 0; j < na && !inside; j++) if (j != i && !same_node(all[i], all[j]) && world_alive(e->w, all[j])) {
            for (node_h p = world_parent(e->w, all[i]); p.idx; p = world_parent(e->w, p)) if (same_node(p, all[j])) { inside = true; break; }
        }
        if (!inside) out[k++] = all[i];
    }
    return k;
}

// the system a node is (/systems/<name>), or NULL
static const code_system *system_of(editor *e, node_h n) {
    if (!e->code || !n.idx) return NULL;
    node_h p = world_parent(e->w, n);
    if (!p.idx || strcmp(world_name(e->w, p), "systems") || world_parent(e->w, p).idx != world_root(e->w).idx) return NULL;
    return code_find(e->code, world_name(e->w, n));
}

// ---- the tree's editing: new, duplicate, rename, delete; a node dragged onto another (moved under it) ------------

static bool editor__under(world *w, node_h n, node_h anc) {   // (n is anc, or inside it)
    for (; n.idx; n = world_parent(w, n)) if (n.idx == anc.idx && n.gen == anc.gen) return true;
    return false;
}
// a name not taken under parent: base, base2, base3...
static void editor__free_name(world *w, node_h parent, const char *base, char *out, int cap) {
    SDL_strlcpy(out, base, (size_t)cap);
    for (int i = 2; world_child(w, parent, out, false).idx && i < 10000; i++) SDL_snprintf(out, (size_t)cap, "%s%d", base, i);
}
// a node and its subtree, copied under parent as name (recorded: one undo step with the rest of the action)
static node_h editor__copy_tree(world *w, node_h src, node_h parent, const char *name) {
    char path[600];
    int l = world_path(w, parent, path, sizeof path);
    SDL_snprintf(path + l, sizeof path - (size_t)l, "%s%s", l > 1 ? "/" : "", name);
    node_h dst = world_spawn(w, path);
    if (!dst.idx) return NODE_NONE;
    for (int i = 0; i < world_ncomps(w, src); i++) {
        int k = world_comp(w, src, i);
        const schema *sc = world_schema(w, k);
        world_attach(w, dst, k);
        if (sc) {
            const uint8_t *row = world_get(w, src, k);
            for (int f = 0; row && f < sc->nfields; f++) world_set(w, dst, k, f, row + sc->fields[f].offset);
        } else {
            const value *v = world_get_value(w, src, k);
            if (v) world_set_value(w, dst, k, v);
        }
    }
    for (node_h c = world_first(w, src); c.idx; c = world_next(w, c)) editor__copy_tree(w, c, dst, world_name(w, c));
    return dst;
}
static bool name_ok(const char *s) {      // (a folder's name, on every system)
    if (!*s || !strcmp(s, ".") || !strcmp(s, "..")) return false;
    for (const char *c = s; *c; c++) if (strchr("/\\:*?\"<>|", *c) || (unsigned char)*c < 32) return false;
    return true;
}
static void tree_apply(editor *e) {
    world *w = e->w;
    node_h n = e->tree_on;
    int act = e->tree_act;
    e->tree_act = TREE_NONE;
    if (!w || !n.idx || !world_alive(w, n) || e->play != PLAY_STOPPED) return;
    node_h parent = world_parent(w, n);
    char name[64], path[600];
    switch (act) {
    case TREE_NEW:                        // a child, "node" (an empty folder until it has a component)
        editor__free_name(w, n, "node", name, sizeof name);
        world_commit(w, "new node");
        { int l = world_path(w, n, path, sizeof path); SDL_snprintf(path + l, sizeof path - (size_t)l, "%s%s", l > 1 ? "/" : "", name); }
        e->sel = world_spawn(w, path);
        *open_of(e, n) = true;
        break;
    case TREE_DUP: {                      // (all those selected: one step; the copies selected)
        node_h list[257];
        int k = selected_list(e, n, list, 257), got = 0;
        if (!k) return;
        world_commit(w, "duplicate");
        node_h made[257];
        for (int i = 0; i < k; i++) {
            node_h p = world_parent(w, list[i]);
            editor__free_name(w, p, world_name(w, list[i]), name, sizeof name);
            node_h c = editor__copy_tree(w, list[i], p, name);
            if (c.idx) made[got++] = c;
        }
        if (!got) break;
        select_one(e, made[got - 1]);
        for (int i = 0; i + 1 < got; i++) e->msel[e->nmsel++] = made[i];
        break;
    }
    case TREE_RENAME: {                   // (copied under the new name, the old one removed: it goes last among its siblings;
        node_h list[257], made[257];      //  several selected: all of them, name, name2, name3... where one is taken)
        int k = selected_list(e, n, list, 257), got = 0;
        if (!k || !name_ok(e->rename)) return;
        if (k == 1) {
            if (!parent.idx || !strcmp(e->rename, world_name(w, n))) return;
            if (world_child(w, parent, e->rename, false).idx) { SDL_Log("rename: %s is taken there", e->rename); return; }
        }
        world_commit(w, "rename");
        for (int i = 0; i < k; i++) {
            node_h p = world_parent(w, list[i]);
            if (!p.idx || !strcmp(world_name(w, list[i]), e->rename)) { made[got++] = list[i]; continue; }
            editor__free_name(w, p, e->rename, name, sizeof name);
            node_h c = editor__copy_tree(w, list[i], p, name);
            world_remove(w, list[i]);
            if (c.idx) made[got++] = c;
        }
        if (!got) break;
        select_one(e, made[got - 1]);
        for (int i = 0; i + 1 < got; i++) e->msel[e->nmsel++] = made[i];
        break;
    }
    case TREE_DELETE: {                   // (all those selected: one step)
        node_h list[257];
        int k = selected_list(e, n, list, 257);
        if (!k) return;
        world_commit(w, "delete");
        node_h back = world_parent(w, list[0]);
        for (int i = 0; i < k; i++) world_remove(w, list[i]);
        select_one(e, world_alive(w, back) ? back : world_root(w));
        break;
    }
    }
}
static node_h tree_move1(editor *e, node_h n, node_h onto, bool *committed) {   // (one: copied under onto, removed)
    world *w = e->w;
    if (!world_alive(w, n) || editor__under(w, onto, n) || !world_parent(w, n).idx || world_parent(w, n).idx == onto.idx) return NODE_NONE;
    char name[64];
    editor__free_name(w, onto, world_name(w, n), name, sizeof name);
    if (!*committed) { world_commit(w, "move"); *committed = true; }
    node_h c = editor__copy_tree(w, n, onto, name);
    world_remove(w, n);
    return c;
}
static void tree_move(editor *e, node_h n, node_h onto) {   // (dropped onto another node: moved under it; all selected)
    world *w = e->w;
    if (!w || e->play != PLAY_STOPPED || !world_alive(w, onto)) return;
    node_h list[257], made[257];
    int k = selected_list(e, n, list, 257), got = 0;
    bool committed = false;
    for (int i = 0; i < k; i++) { node_h c = tree_move1(e, list[i], onto, &committed); if (c.idx) made[got++] = c; }
    if (!got) return;
    select_one(e, made[got - 1]);
    for (int i = 0; i + 1 < got; i++) e->msel[e->nmsel++] = made[i];
    *open_of(e, onto) = true;
}

// the tree on ux (editor/ux): a filter box on top (a node shown if its name has the text, or one inside it does; their
// parents open), rows with Windows' lines, folded by their box; a click selects (on release), a drag onto another node
// moves it under that one, a right click its menu (New node, Duplicate, Rename, Delete), F2 renames it in its row
static void ux_theme_follow(editor *e, ux *to);
static bool tree_match(editor *e, node_h n, bool *shown) {   // (post order: shown[idx], what matches or holds what does)
    bool any = false;
    for (node_h c = world_first(e->w, n); c.idx; c = world_next(e->w, c)) any |= tree_match(e, c, shown);
    if (!any) {                           // (a path pattern: "/objects/**", "/data/p?"; else a part of a name)
        if (e->tree_filter[0] == '/') { char p[1024]; world_path(e->w, n, p, sizeof p); any = world_match(e->tree_filter, p); }
        else any = SDL_strcasestr(world_name(e->w, n), e->tree_filter) != NULL;
    }
    if ((int)n.idx < 65536) shown[n.idx] = any;
    return any;
}
static double tree_ms(editor *e, node_h n) {   // (its system's tick lately, and everything's inside it)
    const code_system *sys = system_of(e, n);
    double ms = sys && sys->loaded ? sys->tick_ms : 0;
    for (node_h c = world_first(e->w, n); c.idx; c = world_next(e->w, c)) ms += tree_ms(e, c);
    return ms;
}
static void fly_frame(editor *e, node_h n);
static void code_goto(editor *e, const char *file, int line);
static void tree_row(editor *e, node_h n, int depth, bool last, const bool *shown) {
    world *w = e->w;
    ux *x = e->ux_tree;
    bool filtering = e->tree_filter[0] != 0;
    if (filtering && depth > 0 && (int)n.idx < 65536 && !shown[n.idx]) return;
    bool leaf = true;
    for (node_h c = world_first(w, n); c.idx; c = world_next(w, c)) if (!filtering || ((int)c.idx < 65536 && shown[c.idx])) { leaf = false; break; }
    const char *name = world_name(w, n);
    if (depth == 0) {
        const char *dir = world_dir(w), *slash = strrchr(dir, '/'), *bs = strrchr(dir, '\\');
        if (bs > slash) slash = bs;
        name = slash ? slash + 1 : (*dir ? dir : "/");
    }
    char note[96] = "";
    int nc = world_ncomps(w, n);
    const code_system *sys = system_of(e, n);
    double ms = e->code ? tree_ms(e, n) : 0;   // (a folder: all of its systems', added up)
    if (sys && sys->loaded && (sys->tick_ms > 0.0005 || e->play != PLAY_STOPPED)) {   // the profiler: its tick lately (and its worst)
        SDL_snprintf(note, sizeof note, "%.2f ms", sys->tick_ms);   // (one shape for all: a column to add up by eye)
    } else if (!sys && ms > 0.0005) SDL_snprintf(note, sizeof note, "%.2f ms", ms);
    else if (nc) SDL_snprintf(note, sizeof note, "%d", nc);
    const char *icon = world_first(w, n).idx ? (filtering || *open_of(e, n) ? UX_ICON_FOLDER_OPEN : UX_ICON_FOLDER) : UX_ICON_BOX;
    if (sys) icon = sys->state == SYS_ERROR || sys->state == SYS_CRASHED ? UX_ICON_TRIANGLE_ALERT : UX_ICON_CODE;
    bool drop = e->tdrag_on && n.idx == e->tdrop_was.idx && n.gen == e->tdrop_was.gen && !editor__under(w, n, e->tdrag);   // (the last frame's target)
    bool sel = is_selected(e, n) || drop;
    if (e->nrows_next < 4096) e->rows_next[e->nrows_next++] = n;
    ux_push_idi(x, (int)n.idx);
    uint64_t id = ux_id(x, "row");
    bool open = filtering ? true : *open_of(e, n);   // (filtering: what matches, shown open)
    ux_tree_row r = ux_tree_ex(x, id, depth, &open, leaf, last, icon, name, note, sel, (float)(ms / (1000.0 / 60)));   // (its share of a tick: 1/60 s)
    if (!filtering) *open_of(e, n) = open;
    if (r.clicked) {                      // (Ctrl: one more or less; Shift: the rows between; a folder: open or closed too)
        int mods = ux_mods(x);
        if (!leaf && !mods && !filtering && depth > 0) *open_of(e, n) = !*open_of(e, n);
        select_click(e, n, mods);
    }
    if (r.double_clicked && depth > 0) {  // (twice: a system's code in its tab; anything else found in the viewport)
        select_one(e, n);
        const code_system *ds = system_of(e, n);
        if (ds && ds->file[0]) code_goto(e, ds->file, 1);
        else { front_panel(e, "Viewport"); if (draw3d_camera_of(e->w, n).idx) fly_frame(e, n); }
    }
    if (r.pressed && depth > 0) { e->tdrag = n; e->tdrag_on = false; }
    if (r.dragging && e->tdrag.idx == n.idx && e->play == PLAY_STOPPED) e->tdrag_on = true;
    if (e->tdrag_on) {                    // (a drag's target: the row the mouse is over)
        ui2d_vec2 m = ui2d_mouse(ux_ui2d(x));
        if (m.y >= r.rect.y && m.y < r.rect.y + r.rect.h) e->tdrop = n;
    }
    if (r.right_clicked) {                // (one of those selected: still all of them, this one the main one)
        if (!is_selected(e, n)) select_one(e, n);
        else if (!same_node(n, e->sel)) {
            for (int i = 0; i < e->nmsel; i++) if (same_node(e->msel[i], n)) { e->msel[i] = e->sel; break; }
            e->sel = n; e->msel_for = n;
        }
        e->tree_on = n; e->tree_menu = true;
    }   // (its menu: opened after the rows, at the top level)
    if (e->renaming && e->tree_on.idx == n.idx && e->tree_on.gen == n.gen) {   // (its name typed in its row)
        uint64_t eid = ux_tree_edit_id(id);
        if (!ux_editing(x, eid)) ux_edit_begin(x, eid, e->rename);
        int got = ux_edit_inline(x, eid, ux_tree_label(x, r, depth, icon != NULL), e->rename, sizeof e->rename);
        if (got) {
            e->renaming = false;
            if (got > 0 && name_ok(e->rename)) e->tree_act = TREE_RENAME;
            else if (got > 0) SDL_Log("rename: \"%s\" isn't a name a folder can have", e->rename);
        }
    }
    if (open || filtering) {
        node_h last_c = NODE_NONE;        // (the last one shown: its line ends halfway)
        for (node_h c = world_first(w, n); c.idx; c = world_next(w, c)) if (!filtering || ((int)c.idx < 65536 && shown[c.idx])) last_c = c;
        for (node_h c = world_first(w, n); c.idx; c = world_next(w, c)) tree_row(e, c, depth + 1, c.idx == last_c.idx, shown);
    }
    ux_pop_id(x);
}

static void panel_scene(editor *e) {
    part_at(e, PART_TREE, e->host);
    if (!same_node(e->sel, e->msel_for)) { e->nmsel = 0; e->msel_for = e->sel; e->sel_anchor = e->sel; }   // (picked elsewhere: one)
    for (int i = 0; e->w && i < e->nmsel; i++) if (!world_alive(e->w, e->msel[i]) || same_node(e->msel[i], e->sel)) e->msel[i--] = e->msel[--e->nmsel];
    memcpy(e->rows, e->rows_next, sizeof e->rows[0] * (size_t)e->nrows_next); e->nrows = e->nrows_next; e->nrows_next = 0;
    e->tdrop_was = e->tdrop;
    e->tdrop = NODE_NONE;
    ui2d_ctx *u = host_begin(e);
    float vw = 0, vh = 0;
    host_rect(e, &vw, &vh);
    ux *x = e->ux_tree;
    ux_theme_follow(e, x);
    float pad = ux_get_theme(x)->pad;
    ux_begin(x, u, (ui2d_rect){ pad, 0, vw - 2 * pad, vh }, SDL_GetTicks() / 1000.0);
    if (!e->w) {
        ux_space(x, pad);
        ux_text(x, "No world: replay2 <folder>", UX_REGULAR, 0, UX_TEXT3);
        ux_end(x);
        host_end(e);
        return;
    }
    ux_space(x, pad);
    ui2d_rect fr = ux_row(x, 0);          // the filter box
    ux_input(x, "filter", fr, e->tree_filter, sizeof e->tree_filter, "Filter (a name, part of one, or a path: /objects/*)");
    ux_space(x, 4);
    float top = fr.y + fr.h + 4 + ux_get_theme(x)->gap;
    ux_scroll_begin(x, "tree", (ui2d_rect){ 0, top, vw, vh - top });
    static bool *shown;
    static int nshown;
    if (e->tree_filter[0]) {
        if (!shown) { nshown = 65536; shown = calloc((size_t)nshown, 1); }
        tree_match(e, world_root(e->w), shown);
        if (!shown[world_root(e->w).idx]) ux_text(x, "Nothing by that name", UX_REGULAR, 0, UX_TEXT3);
    }
    tree_row(e, world_root(e->w), 0, true, shown);
    ux_space(x, pad);
    ux_scroll_end(x);
    if (e->tree_menu) { e->tree_menu = false; ux_menu_open(x, "node"); }
    bool stopped = e->play == PLAY_STOPPED, top_node = e->tree_on.idx == world_root(e->w).idx;
    if (ux_menu_begin(x, "node")) {        // a node's menu
        node_h n = e->tree_on;
        if (ux_menu_item_ex(x, TR("NODE_NEW", "New node"), UX_ICON_PLUS, NULL, stopped, false)) { e->tree_act = TREE_NEW; e->tree_on = n; }
        if (ux_menu_item_ex(x, TR("NODE_DUPLICATE", "Duplicate"), UX_ICON_COPY, NULL, stopped && !top_node, false)) { e->tree_act = TREE_DUP; e->tree_on = n; }
        if (ux_menu_item_ex(x, TR("NODE_RENAME", "Rename"), UX_ICON_PENCIL, "F2", stopped && !top_node, false)) { e->renaming = true; SDL_strlcpy(e->rename, world_name(e->w, n), sizeof e->rename); }
        ux_menu_separator(x);
        if (ux_menu_item_ex(x, TR("NODE_DELETE", "Delete"), UX_ICON_TRASH_2, "Del", stopped && !top_node, true)) { e->tree_act = TREE_DELETE; e->tree_on = n; }
        ux_menu_end(x);
    }
    const ui2d_input *in = ui2d_get_input(u);
    if (e->tdrag.idx && !in->down[0]) {   // (let go: dropped onto another node, moved under it)
        if (e->tdrag_on && e->tdrop.idx) tree_move(e, e->tdrag, e->tdrop);
        e->tdrag = NODE_NONE; e->tdrag_on = false;
    }
    ux_end(x);
    host_end(e);
    // keys, when the tree's node is selected and nothing types: F2 rename (in its row), Delete
    bool keys = e->sel.idx && e->sel.idx != world_root(e->w).idx && !keys_taken(e) && stopped && !e->asset_focused && !e->code_focused;
    if (keys && ux_key(e->ux_sh, SDLK_F2, false)) { e->tree_on = e->sel; e->renaming = true; SDL_strlcpy(e->rename, world_name(e->w, e->sel), sizeof e->rename); }
    if (keys && ux_key(e->ux_sh, SDLK_DELETE, false)) { e->tree_act = TREE_DELETE; e->tree_on = e->sel; }
    if (e->tree_act) tree_apply(e);
}

// the systems that don't compile or crashed, a line each ("systems/ball: 12: expected ;"); -> how many
static int system_errors(editor *e, char *out, size_t cap) {
    int n = 0;
    if (out && cap) out[0] = 0;
    for (int i = 0; e->code && i < code_count(e->code); i++) {
        const code_system *s = code_at(e->code, i);
        if (s->state != SYS_ERROR && s->state != SYS_CRASHED) continue;
        char first[200];                  // (its message's first line)
        SDL_strlcpy(first, s->message, sizeof first);
        char *nl = strchr(first, '\n');
        if (nl) *nl = 0;
        if (out && n < 6) {
            char line[300];
            SDL_snprintf(line, sizeof line, "%ssystems/%s %s: %s", out[0] ? "\n" : "", s->name, s->state == SYS_ERROR ? "doesn't compile" : "crashed", first);
            SDL_strlcat(out, line, cap);
        }
        n++;
    }
    if (out && n > 6) { char more[64]; SDL_snprintf(more, sizeof more, "\n(and %d more: the Log has them)", n - 6); SDL_strlcat(out, more, cap); }
    return n;
}

// the timeline: a session's ticks, scrubbed (the world as it was then: snapshots, and the logged keys run again)
static void timeline_strip(editor *e, ux *x, ui2d_rect r) {
    part_at(e, PART_TIMELINE, (ui2d_rect){ r.x + e->host.x, r.y + e->host.y, r.w, r.h });
    timeline *t = e->tl;
    const ux_theme *th = ux_get_theme(x);
    char text[96];
    r = (ui2d_rect){ r.x + 8, r.y + 3, r.w - 16, r.h - 6 };
    ui2d_rect b = ux_cut(&r, 0, r.h, 6);
    if (ux_icon_button(x, b, "tl_back", UX_ICON_SKIP_BACK, UX_TEXT2)) {   // back to 0 s, paused; again there: plays from it
        if (e->play == PLAY_PAUSED && tl_now(t) == 0) editor_play(e, PLAY_RUNNING);
        else { if (e->play == PLAY_RUNNING) editor_play(e, PLAY_PAUSED); tl_seek(t, 0); }
    }
    ux_tip(x, b, "tl_back_tip", e->play == PLAY_PAUSED && tl_now(t) == 0 ? "Play from the start" : "Back to the start (0 s), paused");
    SDL_snprintf(text, sizeof text, "Save the replay: the keys up to now, and the world's hash (%d snapshots, %zu KB)", tl_snaps(t), tl_bytes(t) / 1024);
    ui2d_rect sv = ux_cut(&r, 1, r.h, 0);
    if (ux_icon_button(x, sv, "tl_save", UX_ICON_SAVE, UX_TEXT2)) {
        char path[1100];                  // beside the world's folder: <world>.replay.json5
        const char *dir = world_dir(e->w), *slash = strrchr(dir, '/'), *bs = strrchr(dir, '\\');
        if (bs > slash) slash = bs;
        SDL_snprintf(path, sizeof path, "%s.replay.json5", dir);
        if (tl_save(t, path, slash ? slash + 1 : dir)) SDL_Log("replay: %s (%lld ticks; replay2 %s --headless --replay %s)", path, (long long)tl_now(t), dir, path);
        else SDL_Log("replay: %s: %s", path, SDL_GetError());
    }
    ux_tip(x, sv, "tl_save_tip", text);
    ux_segmented(x, ux_cut(&r, 1, ux_segmented_w(x, speed_names, 5), 8), "speed", speed_names, 5, &e->speed);
    SDL_snprintf(text, sizeof text, "%.2f / %.2f s", tl_now(t) * TL_DT, tl_last(t) * TL_DT);
    ux_text_in(x, ux_cut(&r, 1, ux_text_w(x, UX_MONO, th->text_sm, text) + 8, 8), text, UX_MONO, th->text_sm, th->c[tl_now(t) < tl_last(t) ? UX_WARNING : UX_TEXT2], 1);
    float at = (float)tl_now(t), last = (float)tl_last(t);
    if (last > 0 && ux_slider(x, "tl", r, &at, 0, last)) {
        if (e->play == PLAY_RUNNING) editor_play(e, PLAY_PAUSED);   // scrubbing: paused; Play goes on from there
        tl_seek(t, (int64_t)SDL_roundf(at));
    }
}

static const char *world_path_str(world *w, node_h n) {   // (a node's path, for messages: valid until the next call)
    static char buf[512];
    world_path(w, n, buf, sizeof buf);
    return buf;
}

// ---- the fly camera ----------------------------------------------------------------------------------------

static bool fly_on(editor *e) { return e->w && e->fly_cam.idx && world_alive(e->w, e->fly_cam); }

static vec3 fly_forward(editor *e) {
    return v3(SDL_sinf(e->fly_yaw) * SDL_cosf(e->fly_pitch), SDL_sinf(e->fly_pitch), -SDL_cosf(e->fly_yaw) * SDL_cosf(e->fly_pitch));
}

draw2d_view editor_view(editor *e) {
    draw2d_view v = { .assets = e->assets, .selected = e->sel, .gizmo = e->giz_mode, .gizmo_hot = e->giz_axis >= 0 && e->giz_was_down ? e->giz_axis + 1 : e->g2_part >= 0 && e->giz_was_down ? (e->g2_part == 3 ? 4 : e->g2_part + 1) : 0 };
    v.gizmo2d = e->play == PLAY_STOPPED;
    if (e->play != PLAY_STOPPED && e->code) v.time = code_time(e->code);   // (materials: the game's clock while it plays)
    if (fly_on(e)) {
        vec3 f = fly_forward(e);
        v.fly = e->fly_cam;
        for (int i = 0; i < 3; i++) v.fly_eye[i] = e->fly_pos[i];
        v.fly_at[0] = e->fly_pos[0] + f.x; v.fly_at[1] = e->fly_pos[1] + f.y; v.fly_at[2] = e->fly_pos[2] + f.z;
    }
    return v;
}

// the camera3d node to fly: the one under the mouse (or holding what's there), else the first in the world
static node_h fly_target(editor *e, node_h hit) {
    int kc = world_kind(e->w, "camera3d", false);
    if (kc < 0) return NODE_NONE;
    if (hit.idx && world_get_value(e->w, hit, kc)) return hit;
    node_h c = hit.idx ? draw3d_camera_of(e->w, hit) : NODE_NONE;
    if (c.idx) return c;
    if (fly_on(e)) return e->fly_cam;
    for (node_h n = world_root(e->w); n.idx;) {      // (depth first)
        if (world_get_value(e->w, n, kc)) return n;
        node_h ch = world_first(e->w, n);
        if (ch.idx) { n = ch; continue; }
        while (n.idx && !world_next(e->w, n).idx) n = world_parent(e->w, n);
        if (n.idx) n = world_next(e->w, n);
    }
    return NODE_NONE;
}

// from where a camera3d node's own eye is, looking where it looks
static void fly_from(editor *e, node_h cam) {
    cam3d c;
    if (!draw3d_camera(e->w, cam, 1, 1, &c)) return;
    vec3 d = v3_sub(c.at, c.eye);
    float l = v3_len(d);
    e->fly_cam = cam;
    e->fly_pos[0] = c.eye.x; e->fly_pos[1] = c.eye.y; e->fly_pos[2] = c.eye.z;
    e->fly_yaw = l > 0 ? SDL_atan2f(d.x, -d.z) : 0;
    e->fly_pitch = l > 0 ? SDL_asinf(SDL_clamp(d.y / l, -1.0f, 1.0f)) : 0;
    if (e->fly_speed <= 0) e->fly_speed = 5;
    SDL_Log("camera: the editor's, for %s (WASD, E up, Q / C down; right mouse: look; Shift: faster; wheel: speed; F: frame the middle; Home: the game's)", world_path_str(e->w, cam));
}

// F: a 3D node in front, its size filling about half the view
static void fly_frame(editor *e, node_h n) {
    node_h cam = n.idx ? draw3d_camera_of(e->w, n) : NODE_NONE;
    mat4 m;
    if (!cam.idx || !draw3d_matrix(e->w, cam, n, &m)) return;
    if (!(fly_on(e) && e->fly_cam.idx == cam.idx)) fly_from(e, cam);
    vec3 center = v3(m.m[12], m.m[13], m.m[14]);
    float r = 0.5f;
    int km = world_kind(e->w, "mesh", false);
    const c_mesh *me = km >= 0 ? world_get(e->w, n, km) : NULL;
    asset_mesh am;
    if (me && assets_mesh(e->assets, world_str(e->w, me->value), &am)) {
        vec3 lo = v3(am.lo[0], am.lo[1], am.lo[2]), hi = v3(am.hi[0], am.hi[1], am.hi[2]);
        center = m4_point(m, v3_scale(v3_add(lo, hi), 0.5f));
        vec3 sx = m4_dir(m, v3(1, 0, 0)), sy = m4_dir(m, v3(0, 1, 0)), sz = m4_dir(m, v3(0, 0, 1));
        float s = SDL_max(v3_len(sx), SDL_max(v3_len(sy), v3_len(sz)));
        r = SDL_max(0.05f, v3_len(v3_sub(hi, lo)) * 0.5f * s);
    }
    vec3 f = fly_forward(e), p = v3_sub(center, v3_scale(f, r * 2.8f + 0.2f));
    e->fly_pos[0] = p.x; e->fly_pos[1] = p.y; e->fly_pos[2] = p.z;
    e->fly_speed = SDL_clamp(r * 4, 0.5f, 200.0f);
}

// F's: the 3D node nearest the middle of the view (what's there, else the one whose place is closest to it on screen)
static node_h fly_nearest(editor *e, int tw, int th) {
    node_h hit = draw2d_pick(e->w, &(draw2d_view){ .assets = e->assets }, tw, th, tw / 2.0f, th / 2.0f);
    if (hit.idx && draw3d_camera_of(e->w, hit).idx) return hit;
    int kt = world_kind(e->w, "transform3d", false);
    node_h cam = fly_on(e) ? e->fly_cam : fly_target(e, NODE_NONE), best = NODE_NONE;
    cam3d c;
    if (kt < 0 || !cam.idx || !draw3d_camera(e->w, cam, (float)tw, (float)th, &c)) return NODE_NONE;
    if (fly_on(e) && cam.idx == e->fly_cam.idx) {   // (the editor's eye, as drawn)
        vec3 f = fly_forward(e);
        float eye[3] = { e->fly_pos[0], e->fly_pos[1], e->fly_pos[2] }, at[3] = { eye[0] + f.x, eye[1] + f.y, eye[2] + f.z };
        draw3d_look(&c, eye, at);
    }
    float bd = 1e30f;
    for (node_h n = world_first(e->w, cam); n.idx;) {   // (the camera's own nodes, depth first)
        mat4 m;
        vec3 q;
        if (world_get(e->w, n, kt) && draw3d_matrix(e->w, cam, n, &m) && m4_project(c.vp, v3(m.m[12], m.m[13], m.m[14]), &q) > 0 && fabsf(q.x) <= 1 && fabsf(q.y) <= 1) {
            float d = q.x * q.x * c.w * c.w + q.y * q.y * c.h * c.h;   // (in the picture's units)
            if (d < bd) { bd = d; best = n; }
        }
        node_h ch = world_first(e->w, n);
        if (ch.idx) { n = ch; continue; }
        while (n.idx && n.idx != cam.idx && !world_next(e->w, n).idx) n = world_parent(e->w, n);
        if (!n.idx || n.idx == cam.idx) break;
        n = world_next(e->w, n);
    }
    return best;
}

// a frame of it: WASD (and E / Q, C) move it over the viewport, the mouse hovering it, no RMB needed (the game's keys
// while it plays); right mouse held (it began in the viewport) looks too
typedef struct vp_io { bool hovered, pressed, clicked; ui2d_vec2 mouse; } vp_io;   // (the viewport's mouse: pressed is held down)
static void fly_update(editor *e, vp_io *r, int tw, int th) {
    bool rmb = e->sh_held[1] || e->sh_latch_r || e->flying;
    if (e->flying) rmb = (SDL_GetMouseState(NULL, NULL) & SDL_BUTTON_RMASK) != 0;
    Uint64 now = SDL_GetTicksNS();
    float dt = e->fly_last ? SDL_min((now - e->fly_last) / 1e9f, 0.1f) : 0;
    e->fly_last = now;
    if (rmb && !e->fly_rmb && r->hovered && e->w) {   // pressed in the viewport: fly (the camera under it)
        node_h hit = draw2d_pick(e->w, &(draw2d_view){ .assets = e->assets }, tw, th, r->mouse.x * e->scale, r->mouse.y * e->scale);
        node_h cam = fly_target(e, hit);
        if (cam.idx) {
            if (!(fly_on(e) && cam.idx == e->fly_cam.idx && cam.gen == e->fly_cam.gen)) fly_from(e, cam);
            e->flying = true;
            e->fly_dx = e->fly_dy = 0;
            SDL_SetWindowRelativeMouseMode(e->win, true);
        }
    }
    e->fly_rmb = rmb;
    if (e->flying && (!rmb || !fly_on(e))) {
        e->flying = false;
        SDL_SetWindowRelativeMouseMode(e->win, false);
    }
    const bool *k = SDL_GetKeyboardState(NULL);
    bool keys = (r->hovered || e->flying) && e->play != PLAY_RUNNING && !keys_taken(e) && !(ux_mods(e->ux_sh) & 5) && e->w &&
                (k[SDL_SCANCODE_W] || k[SDL_SCANCODE_A] || k[SDL_SCANCODE_S] || k[SDL_SCANCODE_D] || k[SDL_SCANCODE_E] || k[SDL_SCANCODE_Q] || k[SDL_SCANCODE_C]);
    if (keys && !fly_on(e)) {             // (a key: the editor's eye, from the game camera's)
        node_h cam = fly_target(e, NODE_NONE);
        if (cam.idx) fly_from(e, cam);
    }
    if (e->flying || (keys && fly_on(e))) {
        e->fly_yaw += e->fly_dx * 0.0035f;
        e->fly_pitch = SDL_clamp(e->fly_pitch - e->fly_dy * 0.0035f, -1.55f, 1.55f);
        e->fly_dx = e->fly_dy = 0;
        vec3 f = fly_forward(e), right = v3(SDL_cosf(e->fly_yaw), 0, SDL_sinf(e->fly_yaw)), mv = v3(0, 0, 0);
        if (k[SDL_SCANCODE_W] || k[SDL_SCANCODE_UP]) mv = v3_add(mv, f);
        if (k[SDL_SCANCODE_S] || k[SDL_SCANCODE_DOWN]) mv = v3_sub(mv, f);
        if (k[SDL_SCANCODE_D] || k[SDL_SCANCODE_RIGHT]) mv = v3_add(mv, right);
        if (k[SDL_SCANCODE_A] || k[SDL_SCANCODE_LEFT]) mv = v3_sub(mv, right);
        if (k[SDL_SCANCODE_E]) mv.y += 1;                         // (E: up; Q down, and C: a hand's reach on other layouts)
        if (k[SDL_SCANCODE_Q] || k[SDL_SCANCODE_C]) mv.y -= 1;
        float fast = (k[SDL_SCANCODE_LSHIFT] || k[SDL_SCANCODE_RSHIFT]) ? 4 : 1;
        if (v3_len(mv) > 0) {
            mv = v3_scale(v3_norm(mv), e->fly_speed * fast * dt);
            for (int i = 0; i < 3; i++) e->fly_pos[i] += (&mv.x)[i];
        }
    }
    // F frames what's nearest the view's middle, Space the gizmo's next mode, Home the game's camera again (not while
    // the game has the keys)
    if (r->hovered && !keys_taken(e) && e->play != PLAY_RUNNING && !e->flying) {
        if (ux_key(e->ux_sh, SDLK_F, false)) { node_h n = e->w ? fly_nearest(e, tw, th) : NODE_NONE; if (n.idx) fly_frame(e, n); }
        if (ux_key(e->ux_sh, SDLK_SPACE, false) && !e->giz_was_down) e->giz_mode = (e->giz_mode + 1) % 3;
        if (ux_key(e->ux_sh, SDLK_HOME, false) && fly_on(e)) { e->fly_cam = NODE_NONE; SDL_Log("camera: the game's"); }
    }
}

// under the viewport while the editor's camera is on: what it is, and the way back
static void fly_strip(editor *e, ux *x, ui2d_rect r) {
    const ux_theme *th = ux_get_theme(x);
    char text[160];
    r = (ui2d_rect){ r.x + 8, r.y + 3, r.w - 16, r.h - 6 };
    ux_text_in(x, ux_cut(&r, 0, 18, 6), UX_ICON_CAMERA, UX_ICONS, 14, th->c[UX_ACCENT], 0);
    ui2d_rect b = ux_cut(&r, 1, ux_button_w(x, NULL, "Game camera"), 0);
    if (ux_button_in(x, b, "game_cam", NULL, "Game camera", UX_TEXT, false, true)) { e->fly_cam = NODE_NONE; SDL_Log("camera: the game's"); }
    ux_tip(x, b, "game_cam_tip", "Back to the camera3d's own eye (Home)");
    SDL_snprintf(text, sizeof text, "Editor camera (%s): WASD, E up, Q / C down, right mouse looks; wheel: speed %.2g m/s; F: frame the middle",
                 world_path_str(e->w, e->fly_cam), e->fly_speed);
    ux_text_in(x, r, text, UX_REGULAR, th->text_sm, th->c[UX_TEXT2], -1);
}

static void gizmo_strip(editor *e, ux *x, ui2d_rect r) {   // a selected 3D node: what its gizmo does
    const ux_theme *th = ux_get_theme(x);
    static const char *const modes[] = { "Move", "Rotate", "Scale" };   // (Space over the view: the next one)
    static const char *how[] = { "drag an arrow along its axis", "turn a ring round its axis (Ctrl: 15\xc2\xb0 steps)", "drag a box along its axis, the middle one: all (Ctrl: tenths)" };
    r = (ui2d_rect){ r.x + 8, r.y + 3, r.w - 16, r.h - 6 };
    ux_segmented(x, ux_cut(&r, 0, ux_segmented_w(x, modes, 3), 10), "gizmo_mode", modes, 3, &e->giz_mode);
    ux_text_in(x, r, how[e->giz_mode], UX_REGULAR, th->text_sm, th->c[UX_TEXT2], -1);
}

static double editor__short_float(float f);
static void viewport_input(editor *e, vp_io r, rd_target game);
// the viewport: the game's picture (its target, drawn into the shell's ui2d), the systems' errors over its top, the
// strips under it (the timeline, the editor's camera, the gizmo)
static void panel_viewport(editor *e, rd_target game) {
    part_at(e, PART_GAME, e->host);
    ux *x = e->ux_vp;
    ui2d_ctx *u = host_begin(e);
    float vw = 0, vh = 0;
    host_rect(e, &vw, &vh);
    ux_theme_follow(e, x);
    ux_begin(x, u, (ui2d_rect){ 0, 0, vw, vh }, SDL_GetTicks() / 1000.0);
    const ux_theme *t = ux_get_theme(x);
    ui2d_rect area = { 0, 0, vw, vh };
    float sh = t->row + 8;
    if (e->tl && tl_active(e->tl)) timeline_strip(e, x, ux_cut(&area, 3, sh, 0));
    if (fly_on(e)) fly_strip(e, x, ux_cut(&area, 3, sh, 0));
    int kt3 = e->w ? world_kind(e->w, "transform3d", false) : -1;
    int kt2 = e->w ? world_kind(e->w, "transform", false) : -1;
    if (e->play == PLAY_STOPPED && e->w && world_alive(e->w, e->sel)) {
        if (kt3 >= 0 && world_get(e->w, e->sel, kt3) && draw3d_camera_of(e->w, e->sel).idx) gizmo_strip(e, x, ux_cut(&area, 3, sh, 0));
        else if (kt2 >= 0 && e->sel.idx != world_root(e->w).idx && world_get(e->w, e->sel, kt2) && !draw3d_camera_of(e->w, e->sel).idx) gizmo_strip(e, x, ux_cut(&area, 3, sh, 0));
    }
    area.w = SDL_max(area.w, 1); area.h = SDL_max(area.h, 1);
    ui2d_image(u, (uintptr_t)RD_TARGET_IMAGE(game).id, area, (ui2d_rect){ 0, 0, 1, 1 }, (ui2d_color){ 255, 255, 255, 255 });
    char errors[1200];
    if (system_errors(e, errors, sizeof errors)) {   // the systems' errors, over the game (its top): a line each
        int lines = 1;
        for (const char *c = errors; *c; c++) lines += *c == '\n';
        float lh = 16, h = lines * lh + 12, y = area.y + 6;
        ui2d_rect_fill(u, (ui2d_rect){ area.x, area.y, area.w, h }, 0, (ui2d_color){ 120, 20, 24, 225 });
        for (const char *s0 = errors; *s0;) {
            const char *nl = strchr(s0, '\n');
            char line[300];
            SDL_snprintf(line, sizeof line, "%.*s", nl ? (int)(nl - s0) : (int)strlen(s0), s0);
            ux_text_in(x, (ui2d_rect){ area.x + 8, y, area.w - 16, lh }, line, UX_MONO, 12, (ui2d_color){ 255, 228, 228, 255 }, -1);
            y += lh;
            s0 = nl ? nl + 1 : s0 + strlen(s0);
        }
    }
    ux_canvas_io io = ux_canvas(x, area, "viewport");
    vp_io r = { io.hovered, io.down && io.button == 0, io.clicked && io.button == 0, io.mouse };
    e->view = (ui2d_rect){ e->host.x + area.x, e->host.y + area.y, area.w, area.h };
    ux_end(x);
    host_end(e);
    viewport_input(e, r, game);
}

static void viewport_input(editor *e, vp_io r, rd_target game) {
    int tw = 0, th = 0;
    e->rd->target_size(e->rd, game, &tw, &th);
    fly_update(e, &r, tw, th);
    draw2d_view ev = editor_view(e);
    float mx = r.mouse.x * e->scale, my = r.mouse.y * e->scale;
    if (e->play == PLAY_RUNNING && e->tl && e->w && !e->flying) {   // the game's mouse: where it is (its units), its left button
        if (r.hovered) {
            float gx, gy;
            draw2d_to_world(e->w, &ev, tw, th, mx, my, &gx, &gy);
            gx = SDL_roundf(gx * 2) / 2; gy = SDL_roundf(gy * 2) / 2;   // (half units: fewer entries in the log)
            if (gx != e->mouse_at[0] || gy != e->mouse_at[1] || !e->mouse_in) {
                char k[32];
                SDL_snprintf(k, sizeof k, "mouse@%g,%g", gx, gy);
                tl_key(e->tl, k, true, 1);
                e->mouse_at[0] = gx; e->mouse_at[1] = gy; e->mouse_in = true;
            }
        }
        bool down = r.pressed && (r.hovered || e->mouse_down);
        if (down != e->mouse_down) { tl_key(e->tl, "mouse left", down, 1); e->mouse_down = down; }
    } else { if (e->mouse_down && e->tl && e->play == PLAY_RUNNING) tl_key(e->tl, "mouse left", false, 1); e->mouse_down = false; e->mouse_in = false; }
    // the gizmo of the selected 3D node (one undo step a drag): Move an arrow dragged along its axis; Rotate a ring
    // turned round its axis (Ctrl: 15 degree steps); Scale a box dragged along its axis, the middle one all three (Ctrl: tenths)
    int kt = e->w ? world_kind(e->w, "transform3d", false) : -1;
    if (r.pressed && !e->giz_was_down && e->w) {
        static draw2d_gizmo g;            // (big: rings)
        e->giz_axis = -1;
        e->giz_dragged = false;
        if (kt >= 0 && draw2d_gizmo_of(e->w, &ev, tw, th, &g)) {
            float best = 9 * e->scale;     // (within 9 points of an arrow, a ring or a box)
            if (e->giz_mode == DRAW2D_ROTATE) {
                for (int i = 0; i < 3; i++) for (int k = 0; k < DRAW2D_RING; k++) {
                    float ax = g.ring[i][k][0], ay = g.ring[i][k][1], dx = g.ring[i][k + 1][0] - ax, dy = g.ring[i][k + 1][1] - ay, l2 = dx * dx + dy * dy;
                    float t = l2 > 0 ? SDL_clamp(((mx - ax) * dx + (my - ay) * dy) / l2, 0.0f, 1.0f) : 0;
                    float ex = ax + dx * t - mx, ey = ay + dy * t - my, d = SDL_sqrtf(ex * ex + ey * ey);
                    if (g.back[i][k] && g.back[i][k + 1]) d += 4 * e->scale;   // (the near half first)
                    if (d < best) { best = d; e->giz_axis = i; }
                }
            } else {
                if (e->giz_mode == DRAW2D_SCALE && SDL_fabsf(mx - g.o[0]) < 9 * e->scale && SDL_fabsf(my - g.o[1]) < 9 * e->scale) { best = 0; e->giz_axis = 3; }
                for (int i = 0; i < 3 && e->giz_axis != 3; i++) {
                    float dx = g.tip[i][0] - g.o[0], dy = g.tip[i][1] - g.o[1], l2 = dx * dx + dy * dy;
                    if (l2 < 4) continue;
                    float t = SDL_clamp(((mx - g.o[0]) * dx + (my - g.o[1]) * dy) / l2, 0.15f, 1.0f);
                    float ex = g.o[0] + dx * t - mx, ey = g.o[1] + dy * t - my, d = SDL_sqrtf(ex * ex + ey * ey);
                    if (d < best) { best = d; e->giz_axis = i; e->giz_dir[0] = dx; e->giz_dir[1] = dy; e->giz_len = g.len[i]; }
                }
            }
            if (e->giz_axis >= 0) {
                const float *row = world_get(e->w, e->sel, kt);
                int field = e->giz_mode == DRAW2D_ROTATE ? 3 + e->giz_axis : e->giz_mode == DRAW2D_SCALE ? (e->giz_axis == 3 ? 6 : 7 + e->giz_axis) : e->giz_axis;
                e->giz_start = row[field];     // (transform3d: x y z, rx ry rz, s, sx sy sz)
                e->giz_from[0] = mx; e->giz_from[1] = my;
                e->giz_o[0] = g.o[0]; e->giz_o[1] = g.o[1];
                e->giz_angle = SDL_atan2f(my - g.o[1], mx - g.o[0]);
                e->giz_turned = 0;
                e->giz_facing = e->giz_axis < 3 && g.facing[e->giz_axis];
            }
        }
    }
    if (r.pressed && e->giz_axis >= 0 && e->w && world_alive(e->w, e->sel) && kt >= 0 && world_get(e->w, e->sel, kt)) {
        float dx = mx - e->giz_from[0], dy = my - e->giz_from[1];
        float l2 = e->giz_dir[0] * e->giz_dir[0] + e->giz_dir[1] * e->giz_dir[1];
        bool snap = (ux_mods(e->ux_sh) & 1) != 0;
        int field;
        float v;
        if (e->giz_mode == DRAW2D_ROTATE) {   // turned: by the angle the mouse went round the middle (on screen, y down: clockwise)
            float a = SDL_atan2f(my - e->giz_o[1], mx - e->giz_o[0]), d = a - e->giz_angle;
            if (d > SDL_PI_F) d -= 2 * SDL_PI_F;
            if (d < -SDL_PI_F) d += 2 * SDL_PI_F;
            e->giz_turned += d; e->giz_angle = a;
            field = 3 + e->giz_axis;
            v = e->giz_start + (e->giz_facing ? -e->giz_turned : e->giz_turned);
            if (snap) v = SDL_roundf(v / (SDL_PI_F / 12)) * (SDL_PI_F / 12);
            v = (float)editor__short_float(SDL_roundf(v * 10000) / 10000);
        } else if (e->giz_mode == DRAW2D_SCALE) {   // scaled: by how far along its arrow (an arrow's length: twice); the middle: right and up
            float f = e->giz_axis == 3 ? (dx - dy) / (100 * e->scale) : (dx * e->giz_dir[0] + dy * e->giz_dir[1]) / l2;
            field = e->giz_axis == 3 ? 6 : 7 + e->giz_axis;
            v = (e->giz_start == 0 ? 1 : e->giz_start) * SDL_max(1 + f, 0.01f);
            v = snap ? SDL_max(SDL_roundf(v * 10) / 10, 0.1f) : (float)editor__short_float(SDL_roundf(v * 1000) / 1000);
        } else {
            field = e->giz_axis;
            v = e->giz_start + (dx * e->giz_dir[0] + dy * e->giz_dir[1]) / l2 * e->giz_len;
            v = (float)editor__short_float(SDL_roundf(v * 1000) / 1000);   // (millimetres: short numbers on disk)
        }
        const float *row = world_get(e->w, e->sel, kt);
        if (row[field] != v) {
            static const char *names[10] = { "x", "y", "z", "rx", "ry", "rz", "s", "sx", "sy", "sz" };
            editing(e, e->sel, kt, names[field]);
            world_set(e->w, e->sel, kt, field, &v);
            e->giz_dragged = true;
        }
    }
    // the gizmo of the selected 2D node (one undo step a drag): Move an arrow along its parent's axis (the middle: both),
    // Rotate its ring (Ctrl: 15 degree steps), Scale a box along its own axis (the middle: evenly; Ctrl: tenths)
    int k2g = e->w ? world_kind(e->w, "transform", false) : -1;
    if (r.pressed && !e->giz_was_down && e->giz_axis < 0 && e->w && e->play == PLAY_STOPPED && k2g >= 0) {
        draw2d_gizmo2d g2;
        e->g2_part = -1;
        if (draw2d_gizmo2d_of(e->w, &ev, tw, th, &g2)) {
            float gx, gy, u = g2.unit;
            draw2d_to_world(e->w, &ev, tw, th, mx, my, &gx, &gy);
            float ox = gx - g2.o[0], oy = gy - g2.o[1], dist = SDL_sqrtf(ox * ox + oy * oy), best = 8 * u;
            if (e->giz_mode == DRAW2D_ROTATE) { if (SDL_fabsf(dist - g2.ring) < best) e->g2_part = 0; }
            else {
                float b = 4 * u * (e->giz_mode == DRAW2D_SCALE ? 1.6f : 2.2f) + 2 * u;
                if (SDL_fabsf(ox) < b && SDL_fabsf(oy) < b) e->g2_part = 3;
                for (int i = 0; i < 2 && e->g2_part < 0; i++) {
                    float dx = g2.tip[i][0] - g2.o[0], dy = g2.tip[i][1] - g2.o[1], l2 = dx * dx + dy * dy;
                    float t = l2 > 0 ? SDL_clamp((ox * dx + oy * dy) / l2, 0.2f, 1.08f) : 0;
                    float ex = dx * t - ox, ey = dy * t - oy, d = SDL_sqrtf(ex * ex + ey * ey);
                    if (d < best) { best = d; e->g2_part = i; }
                }
            }
            if (e->g2_part >= 0) {
                const c_transform *t = world_get(e->w, e->sel, k2g);
                e->g2_start[0] = t->x; e->g2_start[1] = t->y; e->g2_start[2] = t->r; e->g2_start[3] = t->sx; e->g2_start[4] = t->sy;
                e->g2_from[0] = gx; e->g2_from[1] = gy;
                e->g2_o[0] = g2.o[0]; e->g2_o[1] = g2.o[1];
                e->g2_angle = SDL_atan2f(oy, ox); e->g2_turned = 0;
                SDL_memcpy(e->g2_inv, g2.inv, sizeof e->g2_inv);
                for (int i = 0; i < 2; i++) { e->g2_dir[i][0] = (g2.tip[i][0] - g2.o[0]) / (72 * u); e->g2_dir[i][1] = (g2.tip[i][1] - g2.o[1]) / (72 * u); }
                e->g2_unit = u;
            }
        }
    }
    if (r.pressed && e->g2_part >= 0 && e->w && world_alive(e->w, e->sel) && k2g >= 0 && world_get(e->w, e->sel, k2g)) {
        float gx, gy;
        draw2d_to_world(e->w, &ev, tw, th, mx, my, &gx, &gy);
        float dx = gx - e->g2_from[0], dy = gy - e->g2_from[1], u = e->g2_unit;
        bool snap = (ux_mods(e->ux_sh) & 1) != 0;
        float v[5];
        SDL_memcpy(v, e->g2_start, sizeof v);
        const char *what = "x, y";
        if (e->giz_mode == DRAW2D_ROTATE) {
            float a = SDL_atan2f(gy - e->g2_o[1], gx - e->g2_o[0]), d = a - e->g2_angle;
            if (d > SDL_PI_F) d -= 2 * SDL_PI_F;
            if (d < -SDL_PI_F) d += 2 * SDL_PI_F;
            e->g2_turned += d; e->g2_angle = a;
            v[2] = e->g2_start[2] + e->g2_turned;
            if (snap) v[2] = SDL_roundf(v[2] / (SDL_PI_F / 12)) * (SDL_PI_F / 12);
            v[2] = (float)editor__short_float(SDL_roundf(v[2] * 10000) / 10000);
            what = "r";
        } else if (e->giz_mode == DRAW2D_SCALE) {
            for (int i = 0; i < 2; i++) {
                if (e->g2_part != i && e->g2_part != 3) continue;
                float f = e->g2_part == 3 ? (dx - dy) / (100 * u) : (dx * e->g2_dir[i][0] + dy * e->g2_dir[i][1]) / (72 * u);
                float s0 = e->g2_start[3 + i] == 0 ? 1 : e->g2_start[3 + i];
                float nv = s0 * SDL_max(1 + f, 0.01f);
                v[3 + i] = snap ? SDL_max(SDL_roundf(nv * 10) / 10, 0.1f) : (float)editor__short_float(SDL_roundf(nv * 1000) / 1000);
            }
            what = "sx, sy";
        } else {
            float lx = e->g2_inv[0] * dx + e->g2_inv[1] * dy, ly = e->g2_inv[2] * dx + e->g2_inv[3] * dy;   // (in its parent's units)
            float step = snap ? 8 : 1;
            if (e->g2_part != 1) v[0] = SDL_roundf((e->g2_start[0] + lx) / step) * step;
            if (e->g2_part != 0) v[1] = SDL_roundf((e->g2_start[1] + ly) / step) * step;
        }
        const float *row = world_get(e->w, e->sel, k2g);
        bool any = false;
        for (int i = 0; i < 5; i++) if (row[i] != v[i]) any = true;
        if (any) {
            editing(e, e->sel, k2g, what);
            for (int i = 0; i < 5; i++) if (row[i] != v[i]) world_set(e->w, e->sel, k2g, i, &v[i]);
        }
    }
    if (!r.pressed && e->g2_part >= 0) { e->g2_part = -1; e->giz_was_down = false; return; }   // (a gizmo drag: no pick)
    // a 2D node dragged: pressed on (its transform), moved over 3 points: x, y follow (whole units; Ctrl: 8s).
    // Alt held when pressed: it turns round its middle (Ctrl: 15 degree steps); Shift: it scales (Ctrl: quarters)
    int k2 = e->w ? world_kind(e->w, "transform", false) : -1;
    if (r.pressed && !e->giz_was_down && e->giz_axis < 0 && e->g2_part < 0 && e->w && e->play == PLAY_STOPPED && k2 >= 0) {
        draw2d_view dv = ev;
        dv.selected = NODE_NONE;
        node_h hit = draw2d_pick(e->w, &dv, tw, th, mx, my);
        e->drag2d = hit.idx && hit.idx != world_root(e->w).idx && world_get(e->w, hit, k2) ? hit : NODE_NONE;
        e->drag2d_on = false;
        if (e->drag2d.idx) {
            const c_transform *t = world_get(e->w, e->drag2d, k2);
            draw2d_to_world(e->w, &ev, tw, th, mx, my, &e->drag2d_from[0], &e->drag2d_from[1]);
            e->drag2d_start[0] = t->x; e->drag2d_start[1] = t->y;
            int mods = ux_mods(e->ux_sh);
            e->drag2d_mode = (mods & 4) ? 1 : (mods & 2) ? 2 : 0;
            e->drag2d_r = t->r; e->drag2d_s[0] = t->sx; e->drag2d_s[1] = t->sy;
            e->drag2d_pivot[0] = e->drag2d_pivot[1] = 0;   // (where it is: its parents' x, y and its own; not their turns)
            for (node_h p = e->drag2d; p.idx; p = world_parent(e->w, p)) {
                const c_transform *pt = world_get(e->w, p, k2);
                if (pt) { e->drag2d_pivot[0] += pt->x; e->drag2d_pivot[1] += pt->y; }
            }
        }
    }
    if (r.pressed && e->drag2d.idx && e->w && world_alive(e->w, e->drag2d) && k2 >= 0 && e->play == PLAY_STOPPED) {
        float gx, gy;
        draw2d_to_world(e->w, &ev, tw, th, mx, my, &gx, &gy);
        float dx = gx - e->drag2d_from[0], dy = gy - e->drag2d_from[1];
        if (!e->drag2d_on && (dx * dx + dy * dy) * e->scale * e->scale > 9 * e->scale * e->scale) {
            e->drag2d_on = true;
            select_node(e, e->drag2d);
        }
        bool snap = (ux_mods(e->ux_sh) & 1) != 0;
        float px = e->drag2d_pivot[0], py = e->drag2d_pivot[1];
        if (e->drag2d_on && e->drag2d_mode == 1) {   // turned: by the angle the mouse went round its middle
            float a0 = SDL_atan2f(e->drag2d_from[1] - py, e->drag2d_from[0] - px), a1 = SDL_atan2f(gy - py, gx - px);
            float nr = e->drag2d_r + (a1 - a0);
            if (snap) nr = SDL_roundf(nr / (SDL_PI_F / 12)) * (SDL_PI_F / 12);
            const c_transform *t = world_get(e->w, e->drag2d, k2);
            if (t->r != nr) { editing(e, e->drag2d, k2, "r"); world_set(e->w, e->drag2d, k2, 2, &nr); }
        } else if (e->drag2d_on && e->drag2d_mode == 2) {   // scaled: by how much farther from its middle the mouse is
            float d0 = SDL_sqrtf((e->drag2d_from[0] - px) * (e->drag2d_from[0] - px) + (e->drag2d_from[1] - py) * (e->drag2d_from[1] - py));
            float d1 = SDL_sqrtf((gx - px) * (gx - px) + (gy - py) * (gy - py));
            float f = d0 > 1e-3f ? d1 / d0 : 1;
            float s0 = (e->drag2d_s[0] == 0 ? 1 : e->drag2d_s[0]) * f, s1 = (e->drag2d_s[1] == 0 ? 1 : e->drag2d_s[1]) * f;
            if (snap) { s0 = SDL_roundf(s0 * 4) / 4; s1 = SDL_roundf(s1 * 4) / 4; }
            const c_transform *t = world_get(e->w, e->drag2d, k2);
            if (t->sx != s0 || t->sy != s1) { editing(e, e->drag2d, k2, "sx, sy"); world_set(e->w, e->drag2d, k2, 3, &s0); world_set(e->w, e->drag2d, k2, 4, &s1); }
        } else if (e->drag2d_on) {
            float step = snap ? 8 : 1;
            float nx = SDL_roundf((e->drag2d_start[0] + dx) / step) * step, ny = SDL_roundf((e->drag2d_start[1] + dy) / step) * step;
            const c_transform *t = world_get(e->w, e->drag2d, k2);
            if (t->x != nx || t->y != ny) {
                editing(e, e->drag2d, k2, "x, y");
                world_set(e->w, e->drag2d, k2, 0, &nx);   // (x, y: transform's first two fields)
                world_set(e->w, e->drag2d, k2, 1, &ny);
            }
        }
    }
    if (!r.pressed) {
        if (e->drag2d_on && r.clicked) { e->drag2d = NODE_NONE; e->drag2d_on = false; e->giz_was_down = r.pressed; return; }   // (a drag: no pick)
        e->drag2d = NODE_NONE; e->drag2d_on = false;
    }
    e->giz_was_down = r.pressed;
    if (!r.pressed && !r.clicked) e->giz_axis = -1;
    if (r.clicked && e->giz_axis >= 0) { e->giz_axis = -1; return; }   // (a gizmo press: no pick)
    if (r.clicked && e->w) {             // a click picks what's drawn under it (or the root: nothing)
        draw2d_view dv = ev;              // (the editor's camera, if it's on)
        dv.selected = NODE_NONE;
        node_h hit = draw2d_pick(e->w, &dv, tw, th, mx, my);
        select_node(e, hit.idx ? hit : world_root(e->w));
    }
}

// the shortest decimal that gives f back: an edited 1.06 stays 1.06 on disk, not 1.059999942779541
static double editor__short_float(float f) {
    char t[32];
    for (int p = 1; p <= 9; p++) {
        SDL_snprintf(t, sizeof t, "%.*g", p, (double)f);
        if ((float)SDL_strtod(t, NULL) == f) return SDL_strtod(t, NULL);
    }
    return f;
}

// an animator's clip field: a list of its mesh's clips (set while the inspector shows an animator)
static const char **anim_clips;
static int anim_nclips;

// ---- the code panel: the selected system's file -----------------------------------------------------

// the Code panel's tabs: each file its own text, unsaved state and editor (caret, scroll, undo); code_file,
// code_buf, code_dirty, code_mtime are the shown tab's
static void code_tab_store(editor *e) {   // (the shown one's state, back into its tab)
    if (e->ctab < 0 || e->ctab >= e->nctabs) return;
    struct codetab *t = &e->ctabs[e->ctab];
    SDL_strlcpy(t->file, e->code_file, sizeof t->file);
    t->buf = e->code_buf; t->dirty = e->code_dirty; t->mtime = e->code_mtime; t->saved = e->code_saved;
    t->version = e->code_version; t->gen = e->code_gen;
}
static void code_tab_show(editor *e, int k) {
    e->edit_doc = false;                  // (the Edit panel: this code tab, not a document)
    code_tab_store(e);
    e->ctab = k;
    struct codetab *t = &e->ctabs[k];
    SDL_strlcpy(e->code_file, t->file, sizeof e->code_file);
    e->code_buf = t->buf; e->code_dirty = t->dirty; e->code_mtime = t->mtime; e->code_saved = t->saved;
    e->code_version = t->version; e->code_gen = t->gen;
    e->code_checked = 0;                  // (changed on disk while hidden: looked at now)
}
static void code_open(editor *e, const char *file);
static bool code_tab(editor *e, const char *file) {   // that file shown in its tab (a new one if it has none); false: no room
    e->edit_doc = false;
    for (int k = 0; k < e->nctabs; k++) if (!strcmp(e->ctabs[k].file, file)) { if (k != e->ctab) code_tab_show(e, k); return true; }
    if (e->nctabs == 12) {                // (full: the oldest without unsaved edits goes)
        int drop = -1;
        for (int k = 0; k < e->nctabs && drop < 0; k++) if (k != e->ctab && !e->ctabs[k].dirty) drop = k;
        if (drop < 0) { SDL_Log("code: 12 files open, all with unsaved edits: save or close one"); return false; }
        code_tab_store(e);
        free(e->ctabs[drop].buf);
        memmove(&e->ctabs[drop], &e->ctabs[drop + 1], sizeof e->ctabs[0] * (size_t)(e->nctabs - drop - 1));
        e->nctabs--;
        if (e->ctab > drop) e->ctab--;
        e->code_buf = e->ctabs[e->ctab].buf;
    }
    code_tab_store(e);
    struct codetab *t = &e->ctabs[e->nctabs];
    memset(t, 0, sizeof *t);
    t->buf = calloc(1, CODE_CAP);
    SDL_strlcpy(t->file, file, sizeof t->file);
    rfiles_add(e, file);
    e->ctab = e->nctabs++;
    e->code_buf = t->buf; e->code_dirty = false; e->code_file[0] = 0;
    code_open(e, file);
    code_tab_store(e);
    return true;
}
static void code_tab_close(editor *e, int k) {   // (unsaved edits: not closed)
    if (k < 0 || k >= e->nctabs) return;
    code_tab_store(e);
    if (e->ctabs[k].dirty) return;
    free(e->ctabs[k].buf);
    memmove(&e->ctabs[k], &e->ctabs[k + 1], sizeof e->ctabs[0] * (size_t)(e->nctabs - k - 1));
    e->nctabs--;
    if (!e->nctabs) {                     // (none left: an empty one, as at the start)
        e->ctab = 0;
        memset(&e->ctabs[0], 0, sizeof e->ctabs[0]);
        e->ctabs[0].buf = e->code_buf = calloc(1, CODE_CAP);
        e->nctabs = 1;
        e->code_file[0] = 0; e->code_dirty = false;
        e->ctabs[0].file[0] = 0;
        return;
    }
    int show = e->ctab > k ? e->ctab - 1 : e->ctab == k ? (k < e->nctabs ? k : e->nctabs - 1) : e->ctab;
    e->ctab = show;
    struct codetab *t = &e->ctabs[show];
    SDL_strlcpy(e->code_file, t->file, sizeof e->code_file);
    e->code_buf = t->buf; e->code_dirty = t->dirty; e->code_mtime = t->mtime; e->code_saved = t->saved;
    e->code_version = t->version; e->code_gen = t->gen;
}
static bool code_any_dirty(editor *e) {
    code_tab_store(e);
    for (int k = 0; k < e->nctabs; k++) if (e->ctabs[k].dirty) return true;
    return false;
}

static Uint64 text_hash(const char *t) {   // (FNV-1a: undone back to what's saved, not dirty)
    Uint64 h = 1469598103934665603ull;
    for (; *t; t++) h = (h ^ (Uint8)*t) * 1099511628211ull;
    return h;
}

// the Code panel's text for plugins (plugins_code_hooks): a graph's edits go into it, unsaved, as typing does; only
// Save writes (the rule everywhere: nothing goes to disk but by a Save)
static int code_tab_of(editor *e, const char *path) {
    code_tab_store(e);
    for (int k = 0; k < e->nctabs; k++) if (e->ctabs[k].file[0] && !strcmp(e->ctabs[k].file, path)) return k;
    return -1;
}
static char *hook_text(void *user, const char *path) {
    editor *e = user;
    int k = code_tab_of(e, path);
    if (k < 0) return NULL;
    size_t n = strlen(e->ctabs[k].buf);
    char *c = malloc(n + 1);
    if (c) memcpy(c, e->ctabs[k].buf, n + 1);
    return c;
}
static bool hook_set(void *user, const char *path, const char *text) {
    editor *e = user;
    if (strlen(text) >= CODE_CAP) { SDL_Log("code: %s: too long for the Code panel", path); return false; }
    int k = code_tab_of(e, path);
    if (k < 0) {                          // (not open: opened, its text the file's, then changed; what Edit showed, kept: a plugin's document)
        int keep = e->ctab;
        bool doc = e->edit_doc;
        if (!code_tab(e, path)) return false;
        k = code_tab_of(e, path);
        if (keep >= 0 && keep < e->nctabs && keep != k) code_tab_show(e, keep);
        e->edit_doc = doc;
    }
    struct codetab *t = &e->ctabs[k];
    SDL_strlcpy(t->buf, text, CODE_CAP);
    t->dirty = text_hash(t->buf) != t->saved;
    t->version++; t->gen++;
    if (k == e->ctab) { e->code_dirty = t->dirty; e->code_version = t->version; e->code_gen = t->gen; }
    return true;
}
static int hook_version(void *user, const char *path) { editor *e = user; int k = code_tab_of(e, path); return k < 0 ? 0 : e->ctabs[k].version; }
static bool hook_unsaved(void *user, const char *path) { editor *e = user; int k = code_tab_of(e, path); return k >= 0 && e->ctabs[k].dirty; }
static void code_save(editor *e);
static bool hook_save(void *user, const char *path) {
    editor *e = user;
    int k = code_tab_of(e, path);
    if (k < 0) return true;               // (nothing unsaved of it here)
    if (k == e->ctab) { code_save(e); return !e->code_dirty; }
    struct codetab *t = &e->ctabs[k];
    if (!SDL_SaveFile(t->file, t->buf, strlen(t->buf))) { SDL_Log("code: %s: %s", t->file, SDL_GetError()); return false; }
    SDL_PathInfo info;
    t->mtime = SDL_GetPathInfo(t->file, &info) ? info.modify_time : 0;
    t->dirty = false;
    t->saved = text_hash(t->buf);
    SDL_Log("code: %s saved (it compiles again)", t->file);
    return true;
}
static void code_open(editor *e, const char *file) {
    size_t n = 0;
    char *text = SDL_LoadFile(file, &n);
    if (!text) { SDL_Log("code: %s: %s", file, SDL_GetError()); return; }
    if (n >= CODE_CAP) n = CODE_CAP - 1;
    memcpy(e->code_buf, text, n);
    e->code_buf[n] = 0;
    SDL_free(text);
    SDL_strlcpy(e->code_file, file, sizeof e->code_file);
    SDL_PathInfo info;
    e->code_mtime = SDL_GetPathInfo(file, &info) ? info.modify_time : 0;
    e->code_dirty = false;
    e->code_saved = text_hash(e->code_buf);
}

static ux_code *code_editor_of(editor *e);
static bool engine_file(editor *e, const char *file);
static void code_save(editor *e) {
    if (!e->code_file[0]) return;
    ux_code *uc = code_editor_of(e);       // (Replay's trimwhitespace and eofnewline: on its way out, one undo step)
    if (uc && !engine_file(e, e->code_file) && ux_code_tidy(uc, true)) SDL_Log("code: trailing spaces trimmed, a last newline kept");
    if (!SDL_SaveFile(e->code_file, e->code_buf, strlen(e->code_buf))) { SDL_Log("code: %s: %s", e->code_file, SDL_GetError()); return; }
    SDL_PathInfo info;
    e->code_mtime = SDL_GetPathInfo(e->code_file, &info) ? info.modify_time : 0;
    e->code_dirty = false;
    e->code_saved = text_hash(e->code_buf);
    const char *rel = strstr(e->code_file, "systems");
    SDL_Log("code: %s saved (it compiles again)", rel ? rel : e->code_file);
}

// the system whose file is open, and the first line its message names (0: none)
static const code_system *code_system_of(editor *e, int *line) {
    *line = 0;
    for (int i = 0; e->code && i < code_count(e->code); i++) {
        const code_system *s = code_at(e->code, i);
        if (strcmp(s->file, e->code_file)) continue;
        const char *m = s->state == SYS_ERROR || s->state == SYS_CRASHED ? strstr(s->message, "system.c") : NULL;
        if (m) m = strchr(m, ':');
        if (m) *line = atoi(m + 1);
        return s;
    }
    return NULL;
}

static void code_goto(editor *e, const char *file, int line) {   // a system's file at a line: its node picked, the Code panel shown
    node_h n = { 0 };
    for (int i = 0; e->code && i < code_count(e->code); i++)
        if (!strcmp(code_at(e->code, i)->file, file)) {
            char path[128];
            SDL_snprintf(path, sizeof path, "/systems/%s", code_at(e->code, i)->name);
            n = world_at(e->w, path);
        }
    if (n.idx) { select_node(e, n); e->code_sel_last = n; }
    if (!code_tab(e, file)) return;       // (a system's, a module of lib/, any text file: its tab)
    SDL_strlcpy(e->goto_file, file, sizeof e->goto_file);
    e->goto_line = line; e->goto_len = 0;
    e->show[P_CODE] = true;
    front_panel(e, "Code");
}

static bool engine_file(editor *e, const char *file) {   // editor/engine/c2's files: shown, not edited
    const char *dir = e->code ? code_engine_dir(e->code) : NULL;
    size_t n = dir ? strlen(dir) : 0;
    return n && !strncmp(file, dir, n) && (file[n] == '/' || file[n] == '\\');
}

static bool def_in(editor *e, const char *file, const char *text, const char *name, int before) {   // found: its tab, the name selected
    int at = text ? code_definition(text, name, before) : -1;
    if (at < 0 || !code_tab(e, file)) return false;
    int line = 1;
    for (int i = 0; i < at; i++) line += text[i] == '\n';
    SDL_strlcpy(e->goto_file, file, sizeof e->goto_file);
    e->goto_line = line; e->goto_at = at; e->goto_len = (int)strlen(name);
    SDL_Log("code: %s is at %s:%d", name, file, line);
    return true;
}
static bool def_in_file(editor *e, const char *file, const char *name) {
    for (int k = 0; k < e->nctabs; k++) if (k != e->ctab && !strcmp(e->ctabs[k].file, file)) return def_in(e, file, e->ctabs[k].buf, name, -1);
    char *text = SDL_LoadFile(file, NULL);
    bool ok = def_in(e, file, text, name, -1);
    SDL_free(text);
    return ok;
}
static bool def_in_glob(editor *e, const char *dir, const char *pattern, const char *name) {
    int n = 0;
    bool ok = false;
    char **list = dir ? SDL_GlobDirectory(dir, pattern, 0, &n) : NULL;
    for (int i = 0; list && i < n && !ok; i++) {
        char full[1100];
        SDL_snprintf(full, sizeof full, "%s/%s", dir, list[i]);
        if (strcmp(full, e->code_file)) ok = def_in_file(e, full, name);
    }
    SDL_free(list);
    return ok;
}
// go to definition (F12, Ctrl+click): the name at the caret declared in this file (the nearest before: a local), then in the
// open files, the world's systems and lib/, then replay.h and the engine's C² (shown read only)
static void code_definition_goto(editor *e, int at) {
    char name[128], file[1024];
    int start = code_word_at(e->code_buf, at, name, sizeof name);
    if (start < 0) return;
    SDL_strlcpy(file, e->code_file, sizeof file);
    if (def_in(e, file, e->code_buf, name, start)) return;
    const char *wd = e->w ? world_dir(e->w) : NULL, *lib = e->code ? code_lib_dir(e->code) : NULL, *eng = e->code ? code_engine_dir(e->code) : NULL;
    if (def_in_glob(e, wd, "systems/*/system.c2", name) || def_in_glob(e, wd, "systems/*/system.c", name) || def_in_glob(e, lib, "*", name)) return;
    static const char *engine[] = { "replay.h", "replay.c2", "collide.c2" };
    for (size_t i = 0; eng && i < SDL_arraysize(engine); i++) {
        char full[1100];
        SDL_snprintf(full, sizeof full, "%s/%s", eng, engine[i]);
        if (strcmp(full, file) && def_in_file(e, full, name)) return;
    }
    SDL_Log("code: no definition of %s found", name);
}

static ux *ux_host_begin(editor *e, ux *x, const char *view, ui2d_rect *area);
static void ux_host_end(editor *e, ux *x);

static void code_open_menu(editor *e, ux *x) {   // the world's text files to open in a tab: systems, lib's modules, the rest
    if (!e->w) return;
    const char *dir = world_dir(e->w);
    static const char *pats[] = { "systems/*/system.c2", "systems/*/system.c", "lib/*", "*.json5", "*.md", "*.txt", "data/*", "classes/*", "config/*" };
    int shown = 0;
    for (size_t p = 0; p < SDL_arraysize(pats) && shown < 80; p++) {
        int n = 0;
        char **list = SDL_GlobDirectory(dir, pats[p], 0, &n);
        for (int i = 0; list && i < n && shown < 80; i++) {
            const char *ext = strrchr(list[i], '.');
            if (!ext || (strcmp(ext, ".c2") && strcmp(ext, ".c") && strcmp(ext, ".h") && strcmp(ext, ".json5") && strcmp(ext, ".json") &&
                         strcmp(ext, ".md") && strcmp(ext, ".txt") && strcmp(ext, ".ini"))) continue;
            bool code = !strcmp(ext, ".c2") || !strcmp(ext, ".c") || !strcmp(ext, ".h");
            if (ux_menu_item(x, list[i], code ? UX_ICON_CODE : UX_ICON_FILE)) {
                char full[1100];
                SDL_snprintf(full, sizeof full, "%s/%s", dir, list[i]);
                code_tab(e, full);
            }
            shown++;
        }
        SDL_free(list);
    }
    if (!shown) ux_menu_item_ex(x, TR("CODE_NO_TEXT_FILES", "No text files here."), NULL, NULL, false, false);
}

// the open files as tabs (a system's: its name; unsaved: a dot; x or a middle click closes one, not with unsaved
// edits), Open's menu at their right; -> the height used
static const char *edit_tab_path(editor *e, int m) { return m >= 0 ? e->ctabs[m].file : plugins_doc_path(e->docs[-1 - m]); }
static bool edit_tab_dirty(editor *e, int m) { return m >= 0 ? (m == e->ctab ? e->code_dirty : e->ctabs[m].dirty) : plugins_doc_dirty(e->docs[-1 - m]); }
static void edit_tab_close(editor *e, int m) {   // (unsaved: kept, never dropped from a menu)
    if (edit_tab_dirty(e, m)) { SDL_Log("edit: %s has unsaved changes: kept open", edit_tab_path(e, m)); return; }
    if (m >= 0) code_tab_close(e, m); else close_doc(e, -1 - m);
}
static void edit_tab_menu(editor *e, ux *x) {   // the Edit panel's tab menu (its items: Replay's tabmenu.lua)
    if (e->tm_at < 0 || e->tm_at >= e->tm_n) return;
    int m = e->tm_map[e->tm_at];
    if ((m >= 0 && m >= e->nctabs) || (m < 0 && -1 - m >= e->ndocs)) return;
    char path[1024];
    SDL_strlcpy(path, edit_tab_path(e, m), sizeof path);
    const char *ext = strrchr(path, '.');
    bool code = ext && (!strcmp(ext, ".c2") || !strcmp(ext, ".c") || !strcmp(ext, ".h"));
    if (ux_menu_item_ex(x, TR("TABM_CLOSE", "Close tab"), UX_ICON_X, NULL, !edit_tab_dirty(e, m), false)) edit_tab_close(e, m);
    if (ux_menu_item_ex(x, TR("TABM_CLOSE_RIGHT", "Close tabs to the right"), NULL, NULL, e->tm_at + 1 < e->tm_n, false)) {
        for (int k = e->tm_n - 1; k > e->tm_at; k--) edit_tab_close(e, e->tm_map[k]);   // (from the last: the others' places hold)
    }
    if (ux_menu_item(x, TR("TABM_CLOSE_OTHERS", "Close other tabs"), NULL)) {
        for (int k = e->tm_n - 1; k >= 0; k--) if (k != e->tm_at) edit_tab_close(e, e->tm_map[k]);
    }
    if (ux_menu_item(x, TR("TABM_CLOSE_UNMODIFIED", "Close unmodified tabs"), NULL)) {
        for (int k = e->tm_n - 1; k >= 0; k--) if (!edit_tab_dirty(e, e->tm_map[k])) edit_tab_close(e, e->tm_map[k]);
    }
    ux_menu_separator(x);
    if (m >= 0 ? (m == e->ctab && !e->edit_doc && e->code_dirty) : plugins_doc_dirty(e->docs[-1 - m])) {
        if (ux_menu_item_ex(x, TR("TABM_SAVE", "Save"), UX_ICON_SAVE, "Ctrl+S", true, false)) { if (m >= 0) code_save(e); else if (plugins_save(e->docs[-1 - m])) ux_saved(e->ux_as); }
    }
    if (code && m >= 0 && ux_menu_item(x, TR("TABM_GRAPH", "Show as a node graph"), UX_ICON_GIT_BRANCH)) open_asset(e, path);
    if (code && m < 0 && ux_menu_item(x, TR("TABM_CODE", "Show the code"), UX_ICON_CODE)) code_tab(e, path);
    if (text_file(path) && ux_menu_item(x, TR("TABM_BESIDE", "Open beside"), UX_ICON_PANEL_LEFT)) beside_open(e, path);
    if (ux_menu_item(x, TR("TABM_COPY_PATH", "Copy path"), UX_ICON_COPY)) { SDL_SetClipboardText(path); SDL_Log("copied %s", path); }
    if (ux_menu_item(x, TR("TABM_BROWSE", "Browse folder"), UX_ICON_FOLDER_OPEN)) {
        char dir[1024];
        SDL_strlcpy(dir, path, sizeof dir);
        char *sl = strrchr(dir, '/'), *bs = strrchr(dir, '\\');
        if (bs > sl) sl = bs;
        if (sl) *sl = 0;
        show_folder(dir);
    }
}

static float code_tabs_bar(editor *e, ux *x, ui2d_rect a) {
    code_tab_store(e);
    const ux_theme *th = ux_get_theme(x);
    float h = th->row + 4, rw = th->row, ow = ux_button_w(x, UX_ICON_FOLDER_OPEN, "Open") + rw + 4;   // (Open, and Recent's clock by it)
    ux_tab tabs[28];
    char names[12][96];
    int map[28], n = 0, at = -1;
    for (int k = 0; k < e->nctabs; k++) {
        struct codetab *t = &e->ctabs[k];
        if (!t->file[0]) continue;
        const char *rel = strstr(t->file, "systems/"), *base = strrchr(t->file, '/'), *ext = strrchr(t->file, '.');
        if (rel) {                        // (a system: its name)
            const char *sl = strchr(rel + 8, '/');
            SDL_snprintf(names[n], sizeof names[n], "%.*s", sl ? (int)(sl - rel - 8) : 40, rel + 8);
        } else SDL_strlcpy(names[n], base ? base + 1 : t->file, sizeof names[n]);
        bool code = ext && (!strcmp(ext, ".c2") || !strcmp(ext, ".c") || !strcmp(ext, ".h"));
        tabs[n] = (ux_tab){ names[n], code ? UX_ICON_CODE : UX_ICON_FILE, t->file, t->dirty, e->nctabs > 1 && !t->dirty };
        if (k == e->ctab) at = n;
        map[n++] = k;
    }
    int ncode = n;                        // the plugins' documents: tabs after the code's (map: -1 - which)
    char dnames[16][96];
    for (int i = 0; i < e->ndocs && n < 28; i++) {
        const char *p = plugins_doc_path(e->docs[i]), *slash = strrchr(p, '/'), *bs = strrchr(p, '\\');
        if (bs > slash) slash = bs;
        SDL_strlcpy(dnames[i], slash ? slash + 1 : p, sizeof dnames[i]);
        tabs[n] = (ux_tab){ dnames[i], UX_ICON_FILE, p, plugins_doc_dirty(e->docs[i]), true };
        if (e->edit_doc && i == e->doc_tab) at = n;
        map[n++] = -1 - i;
    }
    if (e->edit_doc && at < ncode) at = -1;
    float sw = e->edit_doc ? th->row : 0;  // (a document shown: its Save, by Open; a graph's: its code too)
    float cbw = 0;                        // (a graph of code: room for its Code button too)
    if (sw) { const char *dp = plugins_doc_path(e->docs[e->doc_tab]), *dx = strrchr(dp, '.'); if (dx && (!strcmp(dx, ".c2") || !strcmp(dx, ".c") || !strcmp(dx, ".h"))) cbw = sw + 4; }
    int close = -1, show = ux_tabs(x, "files", (ui2d_rect){ a.x, a.y, a.w - ow - sw - cbw - 8 - (sw ? 4 : 0), h }, tabs, n, at, &close);
    if (sw) {
        ui2d_rect svr = { a.x + a.w - ow - sw - 4, a.y + 2, sw, h - 6 };
        if (ux_button_in(x, svr, "docsave", UX_ICON_SAVE, NULL, UX_TEXT2, false, plugins_doc_dirty(e->docs[e->doc_tab]))) { if (plugins_save(e->docs[e->doc_tab])) ux_saved(e->ux_as); }
        ux_tip(x, svr, "docsave_tip", "Save this document (Ctrl+S)");
        const char *dp = plugins_doc_path(e->docs[e->doc_tab]), *dx = strrchr(dp, '.');
        if (dx && (!strcmp(dx, ".c2") || !strcmp(dx, ".c") || !strcmp(dx, ".h"))) {   // (a node graph of code: its code, a click away; Replay's tabflip)
            ui2d_rect cbr = { svr.x - sw - 4, svr.y, sw, svr.h };
            if (ux_button_in(x, cbr, "doccode", UX_ICON_CODE, NULL, UX_TEXT2, false, true)) code_tab(e, dp);
            ux_tip(x, cbr, "doccode_tip", "Its code (the text this graph is)");
        }
    }
    ui2d_rect rcr = { a.x + a.w - ow, a.y + 2, rw, h - 6 }, orr = { rcr.x + rw + 4, a.y + 2, ow - rw - 4, h - 6 };
    if (ux_button_in(x, rcr, "recentf", UX_ICON_HISTORY, NULL, UX_TEXT2, false, e->nrfiles > 0)) ux_menu_open(x, "recentfmenu");
    ux_tip(x, rcr, "recentf_tip", "Recent files: opened again");
    if (ux_menu_begin(x, "recentfmenu")) {   // (the files opened here, the last first; the world's shown from it)
        ux_menu_label(x, "Recent files");
        const char *wd = e->w ? world_dir(e->w) : "";
        size_t wl = strlen(wd);
        for (int i = 0; i < e->nrfiles; i++) {
            const char *f = e->rfiles[i], *shown = f;
            if (wl && !strncmp(f, wd, wl) && (f[wl] == '/' || f[wl] == '\\')) shown = f + wl + 1;
            SDL_PathInfo info;
            bool there = SDL_GetPathInfo(f, &info);
            ux_push_idi(x, i);
            if (ux_menu_item_ex(x, shown, text_file(f) && plugins_claim(e->plugins, f) < 0 ? UX_ICON_CODE : UX_ICON_FILE, NULL, there, false)) {
                char keep[1024];
                SDL_strlcpy(keep, f, sizeof keep);
                if (plugins_claim(e->plugins, keep) >= 0) open_asset(e, keep); else code_goto(e, keep, 1);
            }
            ux_pop_id(x);
        }
        ux_menu_separator(x);
        if (ux_menu_item(x, "Forget them", NULL)) { e->nrfiles = 0; rfiles_save(e); }
        ux_menu_end(x);
    }
    if (ux_button_in(x, orr, "open", UX_ICON_FOLDER_OPEN, "Open", UX_TEXT, false, e->w != NULL)) ux_menu_open(x, "openmenu");
    if (ux_menu_begin(x, "openmenu")) { code_open_menu(e, x); ux_menu_end(x); }
    if (show >= 0 && map[show] >= 0 && (map[show] != e->ctab || e->edit_doc)) code_tab_show(e, map[show]);
    else if (show >= 0 && map[show] < 0) { e->doc_tab = -1 - map[show]; e->edit_doc = true; }
    ui2d_vec2 mat;
    int rt = ux_tabs_menu(x, &mat);       // a right click on a tab: its menu (Replay's: the closes, its path, its folder, its other view)
    if (rt >= 0) { memcpy(e->tm_map, map, sizeof map); e->tm_n = n; e->tm_at = rt; ux_menu_open_at(x, "tabmenu", mat, 220); }
    if (ux_menu_begin(x, "tabmenu")) { edit_tab_menu(e, x); ux_menu_end(x); }
    if (close >= 0 && map[close] >= 0) code_tab_close(e, map[close]);
    else if (close >= 0) close_doc(e, -1 - map[close]);
    return h + 4;
}

// Code's editor for the shown file (each file, and each time a plugin sets its text: its own)
static ux_code *code_editor_of(editor *e) {
    char wid[1100];
    SDL_snprintf(wid, sizeof wid, "%s#%d", e->code_file, e->code_gen);
    uint64_t key = 1469598103934665603ull;
    for (const char *p = wid; *p; p++) key = (key ^ (unsigned char)*p) * 1099511628211ull;
    int old = 0;
    for (int i = 0; i < 16; i++) {
        if (e->codeeds[i].c && e->codeeds[i].key == key) { e->codeeds[i].used = SDL_GetTicks(); return e->codeeds[i].c; }
        if (!e->codeeds[i].c || e->codeeds[i].used < e->codeeds[old].used) old = i;
    }
    for (int i = 0; i < 16; i++) if (!e->codeeds[i].c) { old = i; break; }
    ux_code_free(e->codeeds[old].c);      // (the least used one: made anew)
    e->codeeds[old].c = ux_code_new(); e->codeeds[old].key = key; e->codeeds[old].used = SDL_GetTicks();
    return e->codeeds[old].c;
}

static void panel_code(editor *e) {
    part_at(e, PART_CODE, e->host);
    const code_system *sel = system_of(e, e->sel);
    if (sel && !sel->compiles && e->code && code_compile_one(e->code, sel->name)) sel = system_of(e, e->sel);   // (shown: compiled, its errors with it)
    if (sel && (e->sel.idx != e->code_sel_last.idx || e->sel.gen != e->code_sel_last.gen) && strcmp(sel->file, e->code_file)) code_tab(e, sel->file);   // (a system picked: its tab)
    e->code_sel_last = e->sel;
    ui2d_rect a;
    ux *x = ux_host_begin(e, e->ux_cd, "code_ux", &a);
    const ux_theme *th = ux_get_theme(x);
    ui2d_rect whole = e->host;
    float y = a.y + code_tabs_bar(e, x, a);
    if (e->sh_latch_was) {                // (pressed in it: Ctrl+S is the document's, when one is shown)
        float mx = e->sh_mx, my = e->sh_my;
        bool in = mx >= whole.x && my >= whole.y && mx < whole.x + whole.w && my < whole.y + whole.h;
        ui2d_rect ir = e->insp_rect.w > 0 ? e->insp_rect : e->insp_last;
        bool insp = mx >= ir.x && my >= ir.y && mx < ir.x + ir.w && my < ir.y + ir.h;
        if (!insp) e->asset_focused = in && e->edit_doc;
    }
    if (e->edit_doc && e->ndocs) {        // a plugin's document: its tab_ux under the tabs
        e->code_focused = false;
        ux_host_end(e, x);
        e->host = (ui2d_rect){ whole.x, whole.y + y, whole.w, whole.h - y };
        plugin_doc *d = e->docs[e->doc_tab];
        ui2d_rect da;
        ux *ax = ux_host_begin(e, e->ux_as, "asset_ux", &da);
        if (plugins_doc_ux(d)) plugins_tab_ux(d, ax, da);
        else ux_paragraph(ax, "This plugin has no tab_ux(ux *x, void *doc, ui2d_rect area): nothing to show (docs/PLUGINS.md)", UX_REGULAR, 0, UX_WARNING);
        ux_host_end(e, ax);
        e->host = whole;
        return;
    }
    e->edit_doc = false;
    if (!e->code_file[0]) {
        ux_text_in(x, (ui2d_rect){ a.x + 4, y + 4, a.w - 8, th->row }, "Select a system (/systems/<name>) to edit its code here.", UX_REGULAR, th->text, th->c[UX_TEXT3], -1);
        e->code_focused = false;
        ux_host_end(e, x);
        return;
    }
    Uint64 now = SDL_GetTicks();          // changed on disk (another editor), and nothing unsaved here: read again
    if (!e->code_dirty && now - e->code_checked > 500) {
        e->code_checked = now;
        SDL_PathInfo info;
        if (SDL_GetPathInfo(e->code_file, &info) && info.modify_time != e->code_mtime) code_open(e, e->code_file);
    }
    ux_code *c = code_editor_of(e);
    int line;
    const code_system *s = code_system_of(e, &line);
    // its bar: the file, Save, what the compiler said, the graph
    float rh = th->row, bx = a.x, gap = 6;
    {
        const char *wd = e->w ? world_dir(e->w) : "", *rel = e->code_file, *base = strrchr(e->code_file, '/');
        size_t wn = strlen(wd);
        bool engine = engine_file(e, e->code_file);
        if (wn && !strncmp(rel, wd, wn) && rel[wn] == '/') rel += wn + 1;    // (the world's: from its folder)
        char title[256];
        if (engine) SDL_snprintf(title, sizeof title, "engine/c2/%s  (read only)", base ? base + 1 : rel);
        else SDL_snprintf(title, sizeof title, "%s%s", rel, e->code_dirty ? "  \xe2\x80\xa2" : "");
        const char *gx = strrchr(e->code_file, '.');
        bool is_code = !engine && gx && (!strcmp(gx, ".c2") || !strcmp(gx, ".c") || !strcmp(gx, ".h"));
        char where[64] = "";
        if (s && line) SDL_snprintf(where, sizeof where, "%s at line %d", s->state == SYS_ERROR ? "an error" : "a crash", line);
        float sw = ux_button_w(x, UX_ICON_SAVE, "Save"), ww = where[0] ? ux_button_w(x, UX_ICON_TRIANGLE_ALERT, where) : 0;
        float gw = is_code ? ux_button_w(x, UX_ICON_GIT_BRANCH, "Graph") : 0;
        const char *status = s && !line ? (s->state == SYS_OK ? "compiled" : "not compiled yet") : NULL;
        float stw = status ? ux_text_w(x, UX_REGULAR, th->text_sm, status) + 4 : 0;
        float tw = a.w - sw - ww - gw - stw - gap * 4;
        float tlen = fminf(ux_text_w(x, UX_MONO, th->text_sm, title) + 4, fmaxf(60, tw));
        ux_text_in(x, (ui2d_rect){ bx, y, tlen, rh }, title, UX_MONO, th->text_sm, th->c[UX_TEXT], -2);
        bx += tlen + gap;
        ui2d_rect sr = { bx, y + 1, sw, rh - 2 };
        if (ux_button_in(x, sr, "save", UX_ICON_SAVE, "Save", UX_TEXT, false, e->code_dirty)) code_save(e);
        ux_tip(x, sr, "save_tip", "Save (Ctrl+S): the system compiles again, and runs on with the world as it is");
        bx += sw + gap;
        if (where[0]) {
            ui2d_rect er = { bx, y + 1, ww, rh - 2 };
            if (ux_button_in(x, er, "where", UX_ICON_TRIANGLE_ALERT, where, UX_DANGER, false, true)) ux_code_goto(c, line, 1);
            ux_tip(x, er, "where_tip", s->message);
            bx += ww + gap;
        } else if (status) {
            ux_text_in(x, (ui2d_rect){ bx, y, stw, rh }, status, UX_REGULAR, th->text_sm, th->c[s->state == SYS_OK ? UX_SUCCESS : UX_TEXT3], -1);
            bx += stw + gap;
        }
        if (is_code) {
            ui2d_rect gr = { bx, y + 1, gw, rh - 2 };
            if (ux_button_in(x, gr, "graph", UX_ICON_GIT_BRANCH, "Graph", UX_TEXT, false, true)) open_asset(e, e->code_file);   // (unsaved edits too: the graph is made from this text)
            ux_tip(x, gr, "graph_tip", "This code as a node graph, a tab beside it (plugins/nodegraph): it follows the text here, and its edits come back here (unsaved until Save)");
        }
        y += rh + gap;
    }
    // stopped at a breakpoint in this file: where, its variables, and on (F5 continue, F10 over, F11 into, Shift+F11 out)
    char sf[1024];
    int sl = 0;
    bool stopped = e->code && code_stopped(e->code, sf, sizeof sf, &sl);
    // the marks: the line an error or a crash names, where it stopped, the breakpoints
    ux_code_mark marks[66];
    int nmarks = 0, bl[64], nb = e->code ? code_breaks(e->code, e->code_file, bl, 64) : 0;
    if (line > 0) marks[nmarks++] = (ux_code_mark){ line, UX_CODE_ERROR };
    if (stopped && code_break_same(sf, e->code_file) && sl > 0) marks[nmarks++] = (ux_code_mark){ sl, UX_CODE_STOP };
    for (int i = 0; i < nb; i++) marks[nmarks++] = (ux_code_mark){ bl[i], UX_CODE_BREAK };
    if (e->goto_line && !strcmp(e->goto_file, e->code_file)) {
        if (e->goto_len > 0) ux_code_select(c, e->goto_at, e->goto_at + e->goto_len);
        else ux_code_goto(c, e->goto_line, 1);
        e->goto_line = 0; e->goto_len = 0;
    }
    const char *ext = strrchr(e->code_file, '.');
    static const char *const c_like[] = { ".c", ".h", ".c2", ".cpp", ".hpp", ".glsl", ".frag", ".vert", ".comp", ".hlsl", ".msl", ".js", ".ts" };
    const char *lang = "text";            // (C and its kin coloured as C; JSON; the rest as text)
    if (ext && (!strcmp(ext, ".json5") || !strcmp(ext, ".json"))) lang = "json";
    for (size_t i = 0; ext && i < SDL_arraysize(c_like); i++) if (!SDL_strcasecmp(ext, c_like[i])) lang = "c";
    ux_code_opts o = { .lang = lang, .read_only = engine_file(e, e->code_file), .marks = marks, .nmarks = nmarks, .definitions = !strcmp(lang, "c") };
    ui2d_rect er = { a.x - th->pad, y, a.w + 2 * th->pad, a.y + a.h + th->pad * 0.75f - y };   // (to the panel's edges)
    ux_code_result r = ux_code_show(x, c, er, e->code_buf, CODE_CAP, &o);
    if (r.goto_graph > 0) {               // (Go to graph: this file as a node graph, the node of that line in sight)
        char path[1024];
        SDL_strlcpy(path, e->code_file, sizeof path);
        open_asset(e, path);
        for (int i = 0; i < e->ndocs; i++) if (!strcmp(plugins_doc_path(e->docs[i]), path)) plugins_goto_line(e->docs[i], r.goto_graph);
    }
    if (r.focused || !e->bs_focused) { e->code_res = r; e->code_res_ok = true; e->code_res_ed = c; SDL_strlcpy(e->code_res_file, e->code_file, sizeof e->code_res_file); }
    if (stopped) {                        // (over the code's top right, see-through: no room taken from it)
        char where[160];
        SDL_snprintf(where, sizeof where, "Stopped at line %d", sl);
        static const char *const full[5] = { "Continue F5", "Over F10", "Into F11", "Out Shift F11", "Locals" };
        static const char *const brief[5] = { "F5", "F10", "F11", "\xe2\x87\xa7" "F11", "Locals" };   // (narrow: the keys alone, their names in tips)
        static const int how[4] = { 1, 3, 2, 4 };
        const char *const *lab = full;
        float w0 = 0, tot = 0, lw[5];
        for (int pass = 0; pass < 2; pass++) {
            if (pass) { lab = brief; SDL_snprintf(where, sizeof where, "Line %d", sl); }
            w0 = ux_text_w(x, UX_MEDIUM, th->text_sm, where) + 8; tot = w0;
            for (int i = 0; i < 5; i++) { lw[i] = ux_text_w(x, UX_REGULAR, th->text_sm, lab[i]) + 6; tot += lw[i] + 10; }
            if (er.w - tot - 112 >= 48) break;
        }
        float ly = er.y + 4, lx = SDL_max(er.x + 48, er.x + er.w - tot - 112);   // (left of the minimap)
        ui2d_rect_fill(ux_ui2d(x), (ui2d_rect){ lx - 8, ly - 1, tot + 10, rh + 2 }, th->radius, (ui2d_color){ th->c[UX_BG].r, th->c[UX_BG].g, th->c[UX_BG].b, 235 });
        ux_text_in(x, (ui2d_rect){ lx, ly, w0, rh }, where, UX_MEDIUM, th->text_sm, th->c[UX_WARNING], -1);
        float sx = lx + w0 + gap;
        for (int i = 0; i < 5; i++) {
            char bid[8]; SDL_snprintf(bid, sizeof bid, "go%d", i);
            if (lab == brief && i < 4) ux_tip(x, (ui2d_rect){ sx, ly, lw[i], rh }, bid, full[i]);
            if (ux_link(x, (ui2d_rect){ sx, ly, lw[i], rh }, bid, lab[i])) {
                if (i < 4) code_break_go(e->code, how[i]);
                else ux_menu_open_at(x, "locals", (ui2d_vec2){ sx, ly + rh }, 320);
            }
            sx += lw[i] + 10;
        }
        if (r.hover >= 0 && r.hover_end - r.hover < 64) {   // the word under the mouse, a variable here: its value in a tip
            char word[64], locals[4096];
            SDL_snprintf(word, sizeof word, "%.*s", r.hover_end - r.hover, e->code_buf + r.hover);
            size_t wl = strlen(word);
            if (code_break_locals(e->code, locals, sizeof locals))
                for (char *p = locals, *q; p && *p; p = q ? q + 1 : NULL) {
                    q = strchr(p, '\n');
                    if (q) *q = 0;
                    while (*p == ' ') p++;
                    if (!strncmp(p, word, wl) && (p[wl] == ' ' || p[wl] == '=')) {   // ("hp = 75")
                        char tid[80];
                        SDL_snprintf(tid, sizeof tid, "var_%s", word);
                        ux_tip(x, r.hover_rect, tid, p);
                        break;
                    }
                }
        }
        if (ux_menu_begin(x, "locals")) {   // (its variables, a line each, in a menu)
            char locals[4096];
            int nl = 0;
            if (code_break_locals(e->code, locals, sizeof locals))
                for (char *p = locals, *q; p && *p && nl < 60; p = q ? q + 1 : NULL, nl++) {
                    q = strchr(p, '\n');
                    if (q) *q = 0;
                    ux_menu_label(x, p);
                }
            if (!nl) ux_menu_label(x, "(no locals here)");
            ux_menu_end(x);
        }
    }
    ux_host_end(e, x);
    if (r.definition >= 0 && !strcmp(lang, "c")) code_definition_goto(e, r.definition);
    if (r.changed) { e->code_dirty = text_hash(e->code_buf) != e->code_saved; e->code_version++; }
    e->code_focused = r.focused;
    e->code_line = r.line;
    int bp = r.toggle_line ? r.toggle_line : r.f9 && r.focused ? r.line : 0;   // (F9, or the gutter's edge: a breakpoint)
    if (bp > 0 && e->code) {
        bool on = !code_break_has(e->code, e->code_file, bp);
        code_break_set(e->code, e->code_file, bp, on);
        SDL_Log("breakpoint %s: %s line %d", on ? "set" : "removed", e->code_file, bp);
    }
}

// ---- the console: a line of C² on the world (w; n, the selected node) -------------------------------


// a line of the log or the console naming a file and a line (path.c2:12, a compiler's): that file there, in Code
static bool log_open_at(editor *e, const char *text) {
    for (const char *p = text; *p; p++) {
        if (*p != ':' || !SDL_isdigit((unsigned char)p[1])) continue;
        const char *a = p;                // (back to the name's start: a space, a quote, a bracket)
        while (a > text && !strchr(" \t\"'(<[", a[-1])) a--;
        const char *dot = NULL;
        for (const char *q = a; q < p; q++) if (*q == '.') dot = q;
        if (!dot || p - a < 3) continue;
        char file[1024];
        SDL_snprintf(file, sizeof file, "%.*s", (int)(p - a), a);
        int line = SDL_atoi(p + 1);
        for (char *c = file; *c; c++) if (*c == '\\') *c = '/';
        for (int i = 0; e->code && i < code_count(e->code); i++) {   // (a system's: by its file's end)
            const char *f = code_at(e->code, i)->file;
            size_t fl = strlen(f), nl = strlen(file);
            const char *tail = fl >= nl ? f + fl - nl : NULL;
            if (tail && !strcmp(tail, file) && (tail == f || tail[-1] == '/' || tail[-1] == '\\')) { code_goto(e, f, line); return true; }
        }
        SDL_PathInfo info;
        if (SDL_GetPathInfo(file, &info)) { code_goto(e, file, line); return true; }
    }
    return false;
}

static void panel_log(editor *e) {
    ui2d_rect a;
    ux *x = ux_host_begin(e, e->ux_lg, "log_ux", &a);
    const char *picked = ux_log_show(x, "log", a, &e->log, &e->log_view);
    ux_host_end(e, x);
    if (picked && !log_open_at(e, picked)) SDL_SetClipboardText(picked);   // (double-clicked: its file and line, or copied)
}

static void panel_console(editor *e) {
    ui2d_rect a;
    ux *x = ux_host_begin(e, e->ux_con, "console_ux", &a);
    ui2d_rect lr = { a.x, a.y, a.w, ux_get_theme(x)->row };
    int got = ux_line(x, "line", lr, e->con_line, sizeof e->con_line,
                      "C\xc2\xb2 on the world: w, and n (the selected node). rp_num(n, \"transform.x\")  rp_set_num(n, \"vel.x\", 500);", UX_ICON_CHEVRON_RIGHT);
    if (got == UX_LINE_UP || got == UX_LINE_DOWN) {   // (the lines run before)
        if (got == UX_LINE_UP && e->con_at > 0) e->con_at--;
        else if (got == UX_LINE_DOWN && e->con_at < e->con_nhist) e->con_at++;
        ux_line_set(x, "line", e->con_at < e->con_nhist ? e->con_hist[e->con_at] : "");
    }
    if (got == UX_LINE_ENTER && e->con_line[0]) {
        if (!e->con_nhist || strcmp(e->con_hist[e->con_nhist - 1], e->con_line)) {
            if (e->con_nhist == 32) { memmove(e->con_hist[0], e->con_hist[1], sizeof e->con_hist - sizeof e->con_hist[0]); e->con_nhist--; }
            SDL_strlcpy(e->con_hist[e->con_nhist++], e->con_line, sizeof e->con_hist[0]);
        }
        e->con_at = e->con_nhist;
        e->con_log.now = SDL_GetTicks() / 1000.0;
        ux_log_add(&e->con_log, UX_LOG_DEBUG, "> %s", e->con_line);
        if (!e->code || !e->w) ux_log_text(&e->con_log, UX_LOG_ERROR, "(no world open)");
        else {
            char out[2048];
            if (e->play == PLAY_STOPPED) {    // (an undo step of its own; playing: part of the play)
                char label[48];
                SDL_snprintf(label, sizeof label, "console: %.36s", e->con_line);
                world_commit(e->w, label);
                edit_done(e);
            }
            bool ok = code_eval(e->code, e->con_line, e->sel, out, sizeof out);
            if (*out || !ok) ux_log_text(&e->con_log, ok ? UX_LOG_INFO : UX_LOG_ERROR, *out ? out : "(failed)");
        }
        e->con_line[0] = 0;
    }
    float g = ux_get_theme(x)->gap + 4;
    const char *picked = ux_log_show(x, "out", (ui2d_rect){ a.x, a.y + lr.h + g, a.w, a.h - lr.h - g }, &e->con_log, &e->con_view);
    ux_host_end(e, x);
    if (picked && !log_open_at(e, picked)) SDL_SetClipboardText(picked);
}

// ---- the Inspector: ux's (editor/ux) --------------------------------------------------------------------------------

static const ui2d_font *ux_font(void *user, ux_face face, float size) { (void)user; return plugins_face_font((int)face, size); }

static void ux_theme_follow(editor *e, ux *to) {   // (the style in effect: the Style screen's edits too)
    (void)e;
    style_theme(ux_get_theme(to));
}

// a panel on ux: drawn into the shell's ui2d, in its dock leaf (its corner the origin, clipped to it), the theme
// followed, its area inside the pad
static ux *ux_host_begin(editor *e, ux *x, const char *view, ui2d_rect *area) {
    (void)view;
    ui2d_ctx *u = host_begin(e);
    float vw = 0, vh = 0;
    host_rect(e, &vw, &vh);
    ux_theme_follow(e, x);
    float pad = ux_get_theme(x)->pad;
    *area = (ui2d_rect){ pad, pad * 0.75f, vw - 2 * pad, vh - pad * 1.5f };
    ux_begin(x, u, *area, SDL_GetTicks() / 1000.0);
    return x;
}
static void ux_host_end(editor *e, ux *x) { ux_end(x); host_end(e); }

// a paragraph: its words wrapped to the width (an error's message, whole)
static void ux_lines(editor *e, const char *text, ux_face face, float size, ux_token color) {
    ux *x = e->ux;
    if (size <= 0) size = ux_get_theme(x)->text;
    const ui2d_font *f = plugins_face_font(face, size);
    ui2d_rect probe = ux_row(x, 0);       // (the width there; this first row: the first line)
    float wmax = probe.w - 8;
    const char *p = text;
    bool first = true;
    while (*p) {
        const char *nl = strchr(p, '\n'), *end = nl ? nl : p + strlen(p), *cut = end;
        while (f && cut > p && ui2d_text_size(f, size, p, (int)(cut - p)).x > wmax) {   // (back to a space, or a character)
            const char *sp = cut - 1;
            while (sp > p && *sp != ' ') sp--;
            cut = sp > p ? sp : cut - 1;
        }
        char line[512];
        SDL_snprintf(line, sizeof line, "%.*s", (int)(cut - p), p);
        ui2d_rect r = first ? probe : ux_row(x, 0);
        first = false;
        ux_text_in(x, r, line, face, size, ux_get_theme(x)->c[color], -1);
        p = cut;
        while (*p == ' ') p++;
        if (*p == '\n') p++;
    }
}

static void ux_system(editor *e, const code_system *s) {
    static const char *const states[] = { "not compiled yet", "compiled", "doesn't compile", "stopped by a crash" };
    char line[512];
    const char *file = strstr(s->file, "systems");
    SDL_snprintf(line, sizeof line, "%s: %s%s", file ? file : s->file, states[s->state], s->state == SYS_ERROR && s->loaded ? " (its last code runs)" : "");
    ux_lines(e, line, UX_MEDIUM, 0, s->state == SYS_OK ? UX_SUCCESS : s->state == SYS_NEW ? UX_TEXT3 : UX_DANGER);
    if (s->compiles) {
        SDL_snprintf(line, sizeof line, "compiled %d time%s, last in %.0f ms; requires: %s", s->compiles, s->compiles == 1 ? "" : "s",
                     s->compile_ms, s->requires[0] ? s->requires : "(nothing: tick and on_key only)");
        ux_lines(e, line, UX_REGULAR, 0, UX_TEXT2);
    }
    if (s->message[0]) ux_lines(e, s->message, UX_MONO, 0, s->state == SYS_OK ? UX_WARNING : UX_DANGER);
    ux_lines(e, "Edit it and save: it compiles again, and runs on with the world as it is.", UX_REGULAR, 0, UX_TEXT3);
}

// an untyped component's value: numbers, booleans and strings edited in place, lists and objects unfolded

// a class's member description for a node's field (Replay's classes: { type: "int", value: 10, min: 1, max: 20,
// options: [...] }): the node's `class` names it; /classes/<class> either has the node's component with the field
// described, or (the class named as the component) a component for each field. NULL: none
static const value *class_member(editor *e, node_h n, int kind, const char *field) {
    world *w = e->w;
    int kc = world_kind(w, "class", false);
    const value *cv = kc >= 0 ? world_get_value(w, n, kc) : NULL;
    if (!cv || cv->kind != V_STR || !*cv->s || !field) return NULL;
    char p[300];
    SDL_snprintf(p, sizeof p, "/classes/%s", cv->s);
    node_h c = world_at(w, p);
    if (!c.idx) return NULL;
    const value *d = NULL;
    const value *cc = world_get_value(w, c, kind);   // (a)
    if (cc && cc->kind == V_OBJ) d = value_get(cc, field);
    if ((!d || d->kind != V_OBJ) && !strcmp(world_kind_name(w, kind), cv->s)) {   // (b)
        int kf = world_kind(w, field, false);
        d = kf >= 0 ? world_get_value(w, c, kf) : NULL;
    }
    return d && d->kind == V_OBJ && value_get(d, "type") ? d : NULL;
}
// a field by its member description: a slider (min / max), a switch, a colour, a pick among options. false: not one
static bool member_widget(ux *x, const char *label, const value *d, value *v, bool *changed) {
    const value *t = value_get(d, "type"), *lo = value_get(d, "min"), *hi = value_get(d, "max"), *op = value_get(d, "options");
    const char *ty = t && t->kind == V_STR ? t->s : "";
    *changed = false;
    if (op && op->kind == V_LIST && op->count && op->count <= 64) {
        const char *items[64];
        int at = 0, n = 0;
        for (int i = 0; i < op->count; i++) if (op->items[i].kind == V_STR) { if (v->kind == V_STR && !strcmp(v->s, op->items[i].s)) at = n; items[n++] = op->items[i].s; }
        if (!n) return false;
        if (ux_prop_enum(x, label, items, n, &at)) { value_free(v); *v = value_str(items[at]); *changed = true; }
        return true;
    }
    if ((!strcmp(ty, "int") || !strcmp(ty, "number") || !strcmp(ty, "angle")) && v->kind == V_NUM && lo && hi && lo->kind == V_NUM && hi->kind == V_NUM) {
        float f = (float)v->n;
        bool in = !strcmp(ty, "int");
        if (ux_prop_slider(x, label, &f, (float)lo->n, (float)hi->n, in ? 1 : 0)) { v->n = in ? (double)lroundf(f) : editor__short_float(f); *changed = true; }
        return true;
    }
    if (!strcmp(ty, "bool") && v->kind == V_BOOL) { *changed = ux_prop_bool(x, label, &v->b); return true; }
    if ((!strcmp(ty, "color") || !strcmp(ty, "color3") || !strcmp(ty, "color4")) && v->kind == V_LIST && v->count >= 3) {
        uint8_t c[4] = { 0, 0, 0, 255 };
        for (int i = 0; i < v->count && i < 4; i++) c[i] = v->items[i].kind == V_NUM ? (uint8_t)SDL_clamp(lround(v->items[i].n), 0, 255) : 0;
        if (ux_prop_color(x, label, c)) { for (int i = 0; i < v->count && i < 4; i++) v->items[i].n = c[i]; *changed = true; }
        return true;
    }
    return false;
}
// a class's member edited (its value: from old to now): the nodes of that class that still had the old value get the
// new one (Replay's w:upgrade_class: those that never overrode it); one undo step with the edit
static int class_upgrade(editor *e, node_h cls_node, int kind, const value *old, const value *now) {
    world *w = e->w;
    char p[300];
    world_path(w, cls_node, p, sizeof p);
    if (strncmp(p, "/classes/", 9) || strchr(p + 9, '/')) return 0;
    const char *cls = p + 9;
    int kc = world_kind(w, "class", false), changed = 0;
    if (kc < 0 || !old || !now || old->kind != V_OBJ || now->kind != V_OBJ) return 0;
    if (value_get(now, "type")) {         // (a member of its own: /classes/beacon's intensity -> the nodes' beacon.intensity)
        value o = value_obj(), nw = value_obj();
        value_set(&o, world_kind_name(w, kind), value_copy(old));
        value_set(&nw, world_kind_name(w, kind), value_copy(now));
        int kk = world_kind(w, cls, false);
        int r = kk >= 0 ? class_upgrade(e, cls_node, kk, &o, &nw) : 0;
        value_free(&o); value_free(&nw);
        return r;
    }
    for (int i = 0; i < now->count; i++) {   // (each member whose value moved)
        const value *a = value_get(old, now->keys[i]), *b = &now->items[i];
        const value *av = a && a->kind == V_OBJ && value_get(a, "type") ? value_get(a, "value") : a, *bv = b->kind == V_OBJ && value_get(b, "type") ? value_get(b, "value") : b;
        if (!av || !bv || value_equal(av, bv)) continue;
        node_h stack[4096];
        int top = 0;
        stack[top++] = world_root(w);
        while (top) {
            node_h h = stack[--top];
            for (node_h ch = world_first(w, h); ch.idx && top < 4096; ch = world_next(w, ch)) stack[top++] = ch;
            const value *cv = world_get_value(w, h, kc);
            if (!cv || cv->kind != V_STR || strcmp(cv->s, cls) || !world_has(w, h, kind)) continue;
            const value *nv = world_get_value(w, h, kind);
            const value *f = nv ? value_get(nv, now->keys[i]) : NULL;
            if (!f || !value_equal(f, av)) continue;   // (overridden: kept)
            value cp = value_copy(nv);
            value_set(&cp, now->keys[i], value_copy(bv));
            world_set_value(w, h, kind, &cp);
            value_free(&cp);
            changed++;
        }
    }
    return changed;
}

static bool ux_value(editor *e, const char *label, value *v) {
    ux *x = e->ux;
    char buf[512];
    if (anim_nclips && !strcmp(label, "clip") && (v->kind == V_STR || v->kind == V_NUM)) {
        int at = 0;
        for (int i = 0; i < anim_nclips; i++) if (v->kind == V_STR && !strcmp(v->s, anim_clips[i + 1])) at = i + 1;
        if (v->kind == V_NUM && v->n >= 1 && v->n <= anim_nclips) at = (int)v->n;
        if (!ux_prop_enum(x, label, anim_clips, anim_nclips + 1, &at)) return false;
        if (v->kind == V_STR) free(v->s);
        *v = value_str(at ? anim_clips[at] : "");
        return true;
    }
    switch (v->kind) {
    case V_NUM: { float f = (float)v->n; if (ux_prop_float(x, label, &f)) { v->n = editor__short_float(f); return true; } return false; }
    case V_BOOL: return ux_prop_bool(x, label, &v->b);
    case V_STR:
        SDL_strlcpy(buf, v->s, sizeof buf);
        if (ux_prop_text(x, label, buf, sizeof buf)) { free(v->s); v->s = SDL_strdup(buf); return true; }
        return false;
    case V_NULL: ux_prop_label(x, label, "null"); return false;
    default: {
        bool changed = false;
        if (!v->count) ux_prop_label(x, label, v->kind == V_OBJ ? "{}" : "[]");
        if (v->kind == V_LIST && v->count) {  // (lists that are one thing: a vector, a colour, a matrix's rows, words)
            int nums = 0, strs = 0;
            for (int i = 0; i < v->count; i++) { nums += v->items[i].kind == V_NUM; strs += v->items[i].kind == V_STR; }
            if (nums == v->count && v->count >= 2 && v->count <= 4) {
                float f[4];
                for (int i = 0; i < v->count; i++) f[i] = (float)v->items[i].n;
                bool col = SDL_strcasestr(label, "colo") || SDL_strcasestr(label, "tint");
                if (col && v->count >= 3) {   // (a colour: 0..1 or 0..255, as it was written)
                    bool unit = true;
                    for (int i = 0; i < v->count; i++) if (f[i] > 1) unit = false;
                    uint8_t c[4] = { 0, 0, 0, 255 };
                    for (int i = 0; i < v->count; i++) c[i] = (uint8_t)SDL_clamp(lroundf(unit ? f[i] * 255 : f[i]), 0, 255);
                    if (!ux_prop_color(x, label, c)) return false;
                    for (int i = 0; i < v->count; i++) v->items[i].n = unit ? editor__short_float(c[i] / 255.0f) : c[i];
                    return true;
                }
                if (!ux_prop_vec(x, label, f, v->count)) return false;
                for (int i = 0; i < v->count; i++) v->items[i].n = editor__short_float(f[i]);
                return true;
            }
            if (nums == v->count && (v->count == 9 || v->count == 12 || v->count == 16)) {   // (a matrix: its rows)
                int cols = v->count == 9 ? 3 : 4, rows = v->count / cols;
                for (int r = 0; r < rows; r++) {
                    float f[4];
                    char rl[160];
                    SDL_snprintf(rl, sizeof rl, r ? "%s row %d" : "%s", label, r);
                    for (int c = 0; c < cols; c++) f[c] = (float)v->items[r * cols + c].n;
                    ux_push_idi(x, r);
                    if (ux_prop_vec(x, rl, f, cols)) { for (int c = 0; c < cols; c++) v->items[r * cols + c].n = editor__short_float(f[c]); changed = true; }
                    ux_pop_id(x);
                }
                return changed;
            }
            if (strs == v->count) {           // (words: one field, a comma between them)
                buf[0] = 0;
                for (int i = 0; i < v->count; i++) { if (i) SDL_strlcat(buf, ", ", sizeof buf); SDL_strlcat(buf, v->items[i].s, sizeof buf); }
                if (!ux_prop_text(x, label, buf, sizeof buf)) return false;
                value nl = value_list();
                for (char *t = buf; *t; ) {
                    while (*t == ' ' || *t == ',') t++;
                    if (!*t) break;
                    char *e2 = t;
                    while (*e2 && *e2 != ',') e2++;
                    char *end = e2;
                    while (end > t && end[-1] == ' ') end--;
                    char save = *end; *end = 0;
                    value_push(&nl, value_str(t));
                    *end = save;
                    t = e2;
                }
                value_free(v);
                *v = nl;
                return true;
            }
        }
        for (int i = 0; i < v->count; i++) {
            char sub[160];
            if (v->kind == V_OBJ) {           // (w, h / x, y, z / r, g, b, a / width, height: numbers side by side, one row)
                static const char *const runs[][4] = { { "x", "y", "z", "w" }, { "w", "h" }, { "width", "height" }, { "r", "g", "b", "a" } };
                int run = 0;
                for (size_t q = 0; q < SDL_arraysize(runs) && run < 2; q++) {
                    int k = 0;
                    while (k < 4 && runs[q][k] && i + k < v->count && v->items[i + k].kind == V_NUM && !strcmp(v->keys[i + k], runs[q][k])) k++;
                    if (k >= 2) run = k;
                }
                if (run >= 2) {
                    float f[4];
                    char rl[160] = "";
                    for (int k = 0; k < run; k++) { f[k] = (float)v->items[i + k].n; SDL_strlcat(rl, k ? " " : "", sizeof rl); SDL_strlcat(rl, v->keys[i + k], sizeof rl); }
                    char full[200];
                    SDL_snprintf(full, sizeof full, "%s%s%s", label, *label ? "." : "", rl);
                    ux_push_idi(x, i);
                    if (ux_prop_vec(x, full, f, run)) { for (int k = 0; k < run; k++) v->items[i + k].n = editor__short_float(f[k]); changed = true; }
                    ux_pop_id(x);
                    i += run - 1;
                    continue;
                }
                SDL_snprintf(sub, sizeof sub, "%s%s%s", label, *label ? "." : "", v->keys[i]);
            }
            else SDL_snprintf(sub, sizeof sub, "%s[%d]", label, i);
            ux_push_idi(x, i);
            changed |= ux_value(e, sub, &v->items[i]);
            ux_pop_id(x);
        }
        return changed;
    }
    }
}

// fields P+"x", P+"y" (and "z", "w"): one row of them, each its axis' colour ("position", "rotation", "scale", or P)
static int ux_vec_run(const schema *s, int i, char *label, int cap) {
    const field *f = &s->fields[i];
    size_t n = strlen(f->name);
    if (s->whole || f->type != F_F32 || !n || f->name[n - 1] != 'x') return 1;
    static const char axes[] = "xyzw";
    int k = 1;
    while (i + k < s->nfields && k < 4) {
        const field *g = &s->fields[i + k];
        if (g->type != F_F32 || strlen(g->name) != n || strncmp(g->name, f->name, n - 1) || g->name[n - 1] != axes[k]) break;
        k++;
    }
    if (k < 2) return 1;
    const char *p = f->name;
    if (n == 1) SDL_strlcpy(label, "position", (size_t)cap);
    else if (n == 2 && p[0] == 'r') SDL_strlcpy(label, "rotation", (size_t)cap);
    else if (n == 2 && p[0] == 's') SDL_strlcpy(label, "scale", (size_t)cap);
    else SDL_snprintf(label, (size_t)cap, "%.*s", (int)n - 1, p);
    return k;
}

static void ux_typed(editor *e, node_h n, int kind, const schema *s) {
    world *w = e->w;
    ux *x = e->ux;
    for (int i = 0; i < s->nfields;) {
        const uint8_t *row = world_get(w, n, kind);
        const field *f = &s->fields[i];
        const uint8_t *p = row + f->offset;
        const char *label = s->whole ? s->name : f->name;
        ux_push_idi(x, i);
        char vl[64];
        int run = ux_vec_run(s, i, vl, sizeof vl);
        if (run > 1) {                    // (x y z: a row)
            float v[4], was[4];
            for (int k = 0; k < run; k++) memcpy(&v[k], row + s->fields[i + k].offset, 4);
            memcpy(was, v, sizeof v);
            if (ux_prop_vec(x, vl, v, run))
                for (int k = 0; k < run; k++) if (v[k] != was[k]) { editing(e, n, kind, s->fields[i + k].name); world_set(w, n, kind, i + k, &v[k]); }
            ux_pop_id(x);
            i += run;
            continue;
        }
        switch (f->type) {
        case F_F32: { float v; memcpy(&v, p, 4); if (ux_prop_float(x, label, &v)) { editing(e, n, kind, f->name); world_set(w, n, kind, i, &v); } break; }
        case F_I32: { int v; memcpy(&v, p, 4); if (ux_prop_int(x, label, &v)) { int32_t y = v; editing(e, n, kind, f->name); world_set(w, n, kind, i, &y); } break; }
        case F_BOOL: { bool v = *p != 0; if (ux_prop_bool(x, label, &v)) { uint8_t y = v; editing(e, n, kind, f->name); world_set(w, n, kind, i, &y); } break; }
        case F_F64: { double d; memcpy(&d, p, 8); float v = (float)d; if (ux_prop_float(x, label, &v)) { d = editor__short_float(v); editing(e, n, kind, f->name); world_set(w, n, kind, i, &d); } break; }
        case F_I64: { int64_t d; memcpy(&d, p, 8); int v = (int)d; if (ux_prop_int(x, label, &v)) { d = v; editing(e, n, kind, f->name); world_set(w, n, kind, i, &d); } break; }
        case F_STR: case F_NODE: {
            uint32_t id; memcpy(&id, p, 4);
            char buf[512];
            SDL_strlcpy(buf, world_str(w, id), sizeof buf);
            if (ux_prop_text(x, label, buf, sizeof buf)) { uint32_t nid = world_intern(w, buf); editing(e, n, kind, f->name); world_set(w, n, kind, i, &nid); }
            break;
        }
        case F_RGBA: {
            uint8_t c[4] = { p[0], p[1], p[2], p[3] };
            if (ux_prop_color(x, label, c)) { editing(e, n, kind, f->name); world_set(w, n, kind, i, c); }
            break;
        }
        }
        ux_pop_id(x);
        i++;
    }
}

static void panel_inspector(editor *e) {
    part_at(e, PART_PROPS, e->host);
    world *w = e->w;
    e->insp_rect = e->host;
    ui2d_ctx *u = host_begin(e);
    float vw = 0, vh = 0;
    host_rect(e, &vw, &vh);
    ux_theme_follow(e, e->ux);
    ux *x = e->ux;
    float pad = ux_get_theme(x)->pad;
    ux_begin(x, u, (ui2d_rect){ 0, 0, vw - pad, vh }, SDL_GetTicks() / 1000.0);   // (a margin on the right, the left's ux_indent)
    ux_scroll_begin(x, "inspector", (ui2d_rect){ 0, 0, vw, vh });
    ux_space(x, pad);
    ux_indent(x, pad);
    if (e->edit_doc && e->ndocs && e->asset_focused && plugins_inspector_ux(e->docs[e->doc_tab], x)) {}   // (a document's pick: its plugin's fields)
    else if (!w || !world_alive(w, e->sel)) ux_text(x, "Select a node", UX_REGULAR, 0, UX_TEXT3);
    else {
        char path[512];
        world_path(w, e->sel, path, sizeof path);
        ux_push_id(x, path);              // (each node's fields their own: their bases, what changed since the save)
        ux_text(x, path, UX_MONO, 0, UX_TEXT2);
        const code_system *sys = system_of(e, e->sel);
        if (sys) ux_system(e, sys);
        else if (!world_ncomps(w, e->sel)) ux_text(x, "No components", UX_REGULAR, 0, UX_TEXT3);
        ux_space(x, 4);
        static bool open[256];
        static bool init;
        if (!init) { for (int i = 0; i < 256; i++) open[i] = true; init = true; }
        for (int i = 0; i < world_ncomps(w, e->sel); i++) {
            int kind = world_comp(w, e->sel, i);
            const schema *s = world_schema(w, kind);
            ux_push_idi(x, kind);
            if (ux_group_begin(x, world_kind_name(w, kind), &open[kind & 255])) {
                if (s) ux_typed(e, e->sel, kind, s);
                else {
                    value v = value_copy(world_get_value(w, e->sel, kind));
                    bool scalar = v.kind != V_OBJ && v.kind != V_LIST;
                    const mesh_data *md = NULL;   // (an animator: its mesh's clips, a list to pick from)
                    int km = world_kind(w, "mesh", false);
                    if (!strcmp(world_kind_name(w, kind), "animator") && e->assets && km >= 0 && world_has(w, e->sel, km))
                        md = assets_mesh_data(e->assets, world_str(w, ((const c_mesh *)world_get(w, e->sel, km))->value));
                    if (md && md->anim && md->anim->nclips) {
                        anim_nclips = md->anim->nclips;
                        anim_clips = malloc(sizeof *anim_clips * (size_t)(anim_nclips + 1));
                        anim_clips[0] = "(rest pose)";
                        for (int c = 0; c < anim_nclips; c++) anim_clips[c + 1] = md->anim->clips[c].name;
                    }
                    bool done = false, any = false;
                    if (v.kind == V_OBJ) {    // (a class's members: their widgets, field by field)
                        bool has = false;
                        for (int f = 0; f < v.count && !has; f++) has = class_member(e, e->sel, kind, v.keys[f]) != NULL;
                        if (has) {
                            done = true;
                            for (int f = 0; f < v.count; f++) {
                                const value *d = class_member(e, e->sel, kind, v.keys[f]);
                                bool ch = false;
                                ux_push_idi(x, f);
                                if (!(d && member_widget(x, v.keys[f], d, &v.items[f], &ch))) ch = ux_value(e, v.keys[f], &v.items[f]);
                                ux_pop_id(x);
                                any |= ch;
                            }
                        }
                    }
                    if (!done) any = ux_value(e, scalar ? world_kind_name(w, kind) : "", &v);
                    if (any) {
                        editing(e, e->sel, kind, "value");
                        value was = value_copy(world_get_value(w, e->sel, kind));
                        world_set_value(w, e->sel, kind, &v);
                        int up = class_upgrade(e, e->sel, kind, &was, &v);
                        if (up) SDL_Log("class: %d node%s upgraded", up, up == 1 ? "" : "s");
                        value_free(&was);
                    }
                    free(anim_clips); anim_clips = NULL; anim_nclips = 0;
                    value_free(&v);
                }
                ux_group_end(x);
            }
            ux_pop_id(x);
        }
        ux_pop_id(x);
    }
    ux_space(x, pad);
    ux_scroll_end(x);
    ux_end(x);
    host_end(e);
}

// ---- the menu: the burger, top left: World, Edit, Play, View, Plugins (each plugin's own items), Help -----------

static void recent_save(editor *e) {
    char lines[8][1100];
    const char *p[8];
    for (int i = 0; i < e->nrecent; i++) { SDL_snprintf(lines[i], sizeof lines[i], "%d = %s", i + 1, e->recent[i]); p[i] = lines[i]; }
    ini_write(e->style_path, "recent", p, e->nrecent);
}
// breakpoints, kept between sessions: replay.ini's [breakpoints], "N = <file> @ <line>", every world's (a world's
// set when it's opened, if its file is there; saved when one's set, taken off or moved)
static bool file_under(const char *file, const char *dir) {   // file in dir (slashes alike)?
    size_t n = strlen(dir);
    for (size_t i = 0; i < n; i++) {
        char a = file[i] == '\\' ? '/' : file[i], b = dir[i] == '\\' ? '/' : dir[i];
        if (!a || a != b) return false;
    }
    return file[n] == '/' || file[n] == '\\';
}
static void breakpoints_load(editor *e) {
    static char lines[256][1024];
    int n = ini_read(e->style_path, "breakpoints", lines, 256);
    const char *dir = world_dir(e->w);
    for (int i = 0; i < n; i++) {
        char *v = strchr(lines[i], '='), *at = strrchr(lines[i], '@');
        if (!v || !at || at < v) continue;
        v++;
        while (*v == ' ') v++;
        char file[1024];
        SDL_snprintf(file, sizeof file, "%.*s", (int)(at - v), v);
        for (int k = (int)strlen(file) - 1; k >= 0 && file[k] == ' '; k--) file[k] = 0;
        int line = SDL_atoi(at + 1);
        SDL_PathInfo info;
        if (line > 0 && file_under(file, dir) && SDL_GetPathInfo(file, &info)) code_break_set(e->code, file, line, true);
    }
    e->bp_version = code_break_version(e->code);
}
static void breakpoints_save(editor *e) {
    static char old[256][1024], out[256][1100];
    const char *p[256];
    int n = ini_read(e->style_path, "breakpoints", old, 256), k = 0;
    const char *dir = world_dir(e->w);
    for (int i = 0; i < n && k < 256; i++) {   // (other worlds': kept)
        char *v = strchr(old[i], '=');
        if (!v) continue;
        v++;
        while (*v == ' ') v++;
        if (file_under(v, dir)) continue;
        SDL_snprintf(out[k], sizeof out[k], "%d = %s", k + 1, v);
        p[k] = out[k]; k++;
    }
    for (int i = 0; i < code_break_count(e->code) && k < 256; i++) {
        char file[1024];
        int line;
        if (!code_break_at(e->code, i, file, sizeof file, &line)) continue;
        for (char *c = file; *c; c++) if (*c == '\\') *c = '/';
        SDL_snprintf(out[k], sizeof out[k], "%d = %s @ %d", k + 1, file, line);
        p[k] = out[k]; k++;
    }
    ini_write(e->style_path, "breakpoints", p, k);
    e->bp_version = code_break_version(e->code);
}

// the panels' layout, kept: replay.ini's [layout] ("dock = <the dock's text>", "hidden = <titles>"), written only by
// View > Save layout, read when the editor starts
static void layout_save(editor *e) {
    ux_dock_panel panels[NPANELS];
    for (int i = 0; i < NPANELS; i++) panels[i] = (ux_dock_panel){ titles[i], icons[i], false };
    char text[2048], dock[2100], hidden[512] = "hidden =";
    ux_dock_save(e->dock, panels, NPANELS, text, sizeof text);
    SDL_snprintf(dock, sizeof dock, "dock = %s", text);
    for (int i = 0, k = 0; i < NPANELS; i++)
        if (!e->show[i]) { SDL_strlcat(hidden, k++ ? "," : " ", sizeof hidden); SDL_strlcat(hidden, titles[i], sizeof hidden); }
    const char *p[2] = { dock, hidden };
    if (text[0] && ini_write(e->style_path, "layout", p, 2)) SDL_Log("layout: saved to %s [layout]", e->style_path);
    else SDL_Log("layout: can't save to %s", e->style_path);
    if (!e->w || e->loose[0]) return;     // (the world's open tabs too, Replay's workspace: [session], this world's; opened with it next time)
    char world[1100], tabs[1100] = "tabs =", beside[1100] = "beside =";
    SDL_snprintf(world, sizeof world, "world = %s", world_dir(e->w));
    size_t dl = strlen(world_dir(e->w));
    for (int i = 0; i < e->nctabs + e->ndocs; i++) {
        const char *f = i < e->nctabs ? e->ctabs[i].file : plugins_doc_path(e->docs[i - e->nctabs]);
        if (!f[0] || strncmp(f, world_dir(e->w), dl) || f[dl] != '/') continue;
        if (strlen(tabs) + strlen(f + dl + 1) + 2 >= sizeof tabs) break;
        SDL_strlcat(tabs, strlen(tabs) > 6 ? "|" : " ", sizeof tabs);
        SDL_strlcat(tabs, f + dl + 1, sizeof tabs);
    }
    if (e->bs_file[0] && !strncmp(e->bs_file, world_dir(e->w), dl)) { SDL_strlcat(beside, " ", sizeof beside); SDL_strlcat(beside, e->bs_file + dl + 1, sizeof beside); }
    const char *q[3] = { world, tabs, beside };
    ini_write(e->style_path, "session", q, 3);
}
static void session_restore(editor *e) {   // this world's tabs, as Save layout kept them ([session]: only if it's this world's)
    char lines[4][1024];
    int n = ini_read(e->style_path, "session", lines, 4);
    const char *world = NULL, *tabs = NULL, *beside = NULL;
    for (int i = 0; i < n; i++) {
        char *v = strchr(lines[i], '=');
        if (!v) continue;
        char *k = lines[i], *ke = v;
        while (ke > k && ke[-1] == ' ') ke--;
        *ke = 0; v++;
        while (*v == ' ') v++;
        if (!strcmp(k, "world")) world = v; else if (!strcmp(k, "tabs")) tabs = v; else if (!strcmp(k, "beside")) beside = v;
    }
    if (!world || !e->w || strcmp(world, world_dir(e->w))) return;
    int opened = 0;
    for (const char *p = tabs; p && *p; ) {
        size_t l = strcspn(p, "|");
        char full[1100];
        SDL_snprintf(full, sizeof full, "%s/%.*s", world_dir(e->w), (int)l, p);
        SDL_PathInfo pi;
        if (l && SDL_GetPathInfo(full, &pi)) { if (plugins_claim(e->plugins, full) >= 0 && !strstr(full, ".c2")) open_asset(e, full); else code_tab(e, full); opened++; }
        p += l; if (*p == '|') p++;
    }
    if (beside && *beside) { char full[1100]; SDL_snprintf(full, sizeof full, "%s/%s", world_dir(e->w), beside); SDL_PathInfo pi; if (SDL_GetPathInfo(full, &pi)) beside_open(e, full); }
    if (opened) SDL_Log("session: %d tab%s as saved (View > Save layout)", opened, opened == 1 ? "" : "s");
}
static void layout_load(editor *e) {
    char lines[4][1024];
    int n = ini_read(e->style_path, "layout", lines, 4);
    const char *dock = NULL, *hidden = NULL;
    for (int i = 0; i < n; i++) {
        char *v = strchr(lines[i], '=');
        if (!v) continue;
        char *k = lines[i], *ke = v;
        while (ke > k && ke[-1] == ' ') ke--;
        *ke = 0;
        v++;
        while (*v == ' ') v++;
        if (!strcmp(k, "dock")) dock = v;
        else if (!strcmp(k, "hidden")) hidden = v;
    }
    if (!dock) return;
    ux_dock_panel panels[NPANELS];
    for (int i = 0; i < NPANELS; i++) panels[i] = (ux_dock_panel){ titles[i], icons[i], false };
    if (!ux_dock_load(e->dock, dock, panels, NPANELS)) { SDL_Log("layout: %s [layout] isn't one (the default kept)", e->style_path); return; }
    for (int i = 0; i < NPANELS; i++) {   // (hidden: by its title, a whole name in the list)
        e->show[i] = true;
        for (const char *h = hidden; h && *h; ) {
            while (*h == ' ' || *h == ',') h++;
            size_t l = strcspn(h, ",");
            while (l && h[l - 1] == ' ') l--;
            if (l == strlen(titles[i]) && !strncmp(h, titles[i], l)) e->show[i] = false;
            h += strcspn(h, ",");
        }
    }
    SDL_Log("layout: %s [layout]", e->style_path);
}

static void recent_load(editor *e) {
    char lines[8][1024];
    int n = ini_read(e->style_path, "recent", lines, 8);
    e->nrecent = 0;
    for (int i = 0; i < n; i++) {
        const char *v = strchr(lines[i], '=');
        if (!v) continue;
        v++;
        while (*v == ' ') v++;
        if (*v) SDL_strlcpy(e->recent[e->nrecent++], v, sizeof e->recent[0]);
    }
}
static void recent_add(editor *e, const char *dir) {   // (first; the full path)
    char full[1024];
    if (dir[0] == '/' || (dir[0] && dir[1] == ':')) SDL_strlcpy(full, dir, sizeof full);
    else {
        char *cwd = SDL_GetCurrentDirectory();
        SDL_snprintf(full, sizeof full, "%s%s", cwd ? cwd : "", dir);
        SDL_free(cwd);
    }
    for (char *c = full; *c; c++) if (*c == '\\') *c = '/';
    int at = -1;
    for (int i = 0; i < e->nrecent; i++) if (!strcmp(e->recent[i], full)) at = i;
    if (at == 0) return;
    if (at < 0) at = e->nrecent < 8 ? e->nrecent++ : 7;
    memmove(e->recent[1], e->recent[0], sizeof e->recent[0] * (size_t)at);
    SDL_strlcpy(e->recent[0], full, sizeof e->recent[0]);
    recent_save(e);
}
static void rfiles_save(editor *e) {
    char lines[12][1100];
    const char *p[12];
    for (int i = 0; i < e->nrfiles; i++) { SDL_snprintf(lines[i], sizeof lines[i], "%d = %s", i + 1, e->rfiles[i]); p[i] = lines[i]; }
    ini_write(e->style_path, "recent_files", p, e->nrfiles);
}
static void rfiles_load(editor *e) {
    char lines[12][1024];
    int n = ini_read(e->style_path, "recent_files", lines, 12);
    e->nrfiles = 0;
    for (int i = 0; i < n; i++) {
        const char *v = strchr(lines[i], '=');
        if (!v) continue;
        for (v++; *v == ' '; v++) {}
        if (*v) SDL_strlcpy(e->rfiles[e->nrfiles++], v, sizeof e->rfiles[0]);
    }
}
static void rfiles_add(editor *e, const char *file) {   // (first; kept in replay.ini: a setting of the editor's, not the world's)
    if (!file || !file[0]) return;
    int at = -1;
    for (int i = 0; i < e->nrfiles; i++) if (!strcmp(e->rfiles[i], file)) at = i;
    if (at == 0) return;
    if (at < 0) at = e->nrfiles < 12 ? e->nrfiles++ : 11;
    memmove(e->rfiles[1], e->rfiles[0], sizeof e->rfiles[0] * (size_t)at);
    SDL_strlcpy(e->rfiles[0], file, sizeof e->rfiles[0]);
    rfiles_save(e);
}

// a world to open: asked first if this one has unsaved changes
static void want_world(editor *e, const char *dir) {
    if (e->w && world_changed(e->w) && e->play == PLAY_STOPPED) { SDL_strlcpy(e->asked_world, dir, sizeof e->asked_world); e->ask_discard = true; return; }
    SDL_strlcpy(e->want_world, dir, sizeof e->want_world);
}
static void SDLCALL folder_picked(void *user, const char *const *files, int filter) {
    editor *e = user;
    (void)filter;
    if (!files || !files[0]) return;     // (cancelled, or no dialog here)
    SDL_strlcpy(e->picked_dir, files[0], sizeof e->picked_dir);
    SDL_SetAtomicInt(&e->picked, 1);
}

static bool copy_file(const char *from, const char *to);   // (browser.c's)
static int plugin__cmp(const void *a, const void *b) { return SDL_strcasecmp(*(char *const *)a, *(char *const *)b); }
static void browser__free_name(const char *dir, const char *name, char *out, size_t cap);
static void open_asset(editor *e, const char *path);
bool plugin_template_is(const plugin_info *pi, const char *file);   // (browser.c's)
bool plugin_template_copy(const plugin_info *pi, const char *file, const char *dir, char *out, size_t cap);
static void plugin_new(editor *e, const plugin_info *pi, const char *pick) {   // a template copied to the world's assets/ (a free name), opened
    if (!e->w || !pick) return;
    char dir[1200], dst[1600];
    SDL_snprintf(dir, sizeof dir, "%s/assets", world_dir(e->w));
    if (!plugin_template_copy(pi, pick, dir, dst, sizeof dst)) return;
    SDL_Log("%s: %s made (its template %s): rename it in Assets (F2)", pi->name, strrchr(dst, '/') + 1, pick);
    open_asset(e, dst);
}
static const char *plugin_default_template(const plugin_info *pi, char **tl, int nt) {   // New's: the one named as its kind or itself, else the first
    const char *pick = NULL;
    for (int i = 0; i < nt; i++) {
        if (!plugin_template_is(pi, tl[i])) continue;
        char stem[200];
        SDL_strlcpy(stem, tl[i], sizeof stem);
        char *dot = strrchr(stem, '.');
        if (dot) *dot = 0;
        if (dot && (!SDL_strcasecmp(stem, dot + 1) || !SDL_strcasecmp(stem, pi->name))) return tl[i];   // ("sound.sfx" no, "soundgraph.soundgraph" yes)
        if (!pick || strcmp(tl[i], pick) < 0) pick = tl[i];
    }
    return pick;
}
static struct { SDL_AtomicInt ready; char path[1024]; } g_openwith;   // (Open...: the file its dialog gave, from its thread)
static void SDLCALL openwith_picked(void *user, const char *const *files, int filter) {
    (void)user; (void)filter;
    if (!files || !files[0]) return;
    SDL_strlcpy(g_openwith.path, files[0], sizeof g_openwith.path);
    SDL_SetAtomicInt(&g_openwith.ready, 1);
}
static void plugin_open_dialog(editor *e, const plugin_info *pi) {   // Open...: the system's dialog, its files only, starting in the world's assets/
    static char pattern[160], fname[96];
    static SDL_DialogFileFilter f;
    SDL_strlcpy(pattern, pi->files, sizeof pattern);
    for (char *q = pattern; *q; q++) if (*q == ' ') *q = ';';
    SDL_snprintf(fname, sizeof fname, "%s's files", pi->name);
    f.name = fname; f.pattern = pattern;
    static char start[1200];
    SDL_snprintf(start, sizeof start, "%s/assets", e->w ? world_dir(e->w) : ".");
    SDL_ShowOpenFileDialog(openwith_picked, e, e->win, &f, 1, start, false);
}
static void openwith_poll(editor *e) { if (SDL_GetAtomicInt(&g_openwith.ready)) { SDL_SetAtomicInt(&g_openwith.ready, 0); open_asset(e, g_openwith.path); } }
static struct { SDL_AtomicInt ready; char dir[1024]; } g_export;   // (World > Export: the folder its dialog gave, from its thread)
static void SDLCALL export_picked(void *user, const char *const *files, int filter) {
    (void)user; (void)filter;
    if (!files || !files[0]) return;
    SDL_strlcpy(g_export.dir, files[0], sizeof g_export.dir);
    SDL_SetAtomicInt(&g_export.ready, 1);
}
static int export_world(const char *argv0, const char *world_dir, const char *out);   // (replay.c's: the --export, the menu's too)
static void export_poll(editor *e) {      // (the folder given: the world exported there: this executable renamed after it, its libraries, the engine's C², the world as on disk)
    if (!SDL_GetAtomicInt(&g_export.ready)) return;
    SDL_SetAtomicInt(&g_export.ready, 0);
    if (!e->w) return;
    bool unsaved = world_changed(e->w) || e->code_dirty || e->bs_dirty;
    for (int i = 0; i < (int)SDL_arraysize(e->ctabs); i++) unsaved = unsaved || (e->ctabs[i].file[0] && e->ctabs[i].dirty);
    int rc = export_world(replay_argv0, world_dir(e->w), g_export.dir);
    char note[800];
    SDL_snprintf(note, sizeof note, "%s%s", replay_export_msg[0] ? replay_export_msg : (rc ? "Export failed (the log says why)" : "Exported"),
                 unsaved ? " (what's on disk: unsaved edits aren't in it)" : "");
    SDL_Log("export: %s", note);
    ux_toast(e->ux, note, UX_ICON_PACKAGE, rc ? 4 : 3);
}
static void show_folder(const char *dir) {
    char url[1200];
    SDL_snprintf(url, sizeof url, "file:///%s", dir[0] == '/' ? dir + 1 : dir);
    if (!SDL_OpenURL(url)) SDL_Log("%s: %s", url, SDL_GetError());
}

static void update_title(editor *e);
static void menu_asks(editor *e) {         // a folder picked (Open world...), Ctrl+O
    if (SDL_GetAtomicInt(&e->picked)) { SDL_SetAtomicInt(&e->picked, 0); want_world(e, e->picked_dir); }
    if (ux_key(e->ux_sh, SDLK_O, true) && !keys_taken(e)) SDL_ShowOpenFolderDialog(folder_picked, e, e->win, NULL, false);
}

// unsaved changes, and another world asked for: a window over everything (the shell's)
static void asks_window(editor *e, ux *x) {
    if (!e->ask_discard) return;
    if (ux_window_begin(x, "unsaved", "Unsaved changes", &e->ask_discard, 420, 0)) {
        ux_paragraph(x, "This world has changes that aren't saved. Save them before another world opens?", UX_REGULAR, 0, UX_TEXT2);
        if (ux_window_button(x, "Save", UX_ICON_SAVE, true)) {
            editor_save(e);
            e->ask_discard = false;
            if (!world_changed(e->w)) SDL_strlcpy(e->want_world, e->asked_world, sizeof e->want_world);
        }
        if (ux_window_button(x, "Don't save", NULL, false)) { e->ask_discard = false; SDL_strlcpy(e->want_world, e->asked_world, sizeof e->want_world); }
        if (ux_window_button(x, "Cancel", NULL, false)) e->ask_discard = false;
        ux_window_end(x);
    }
}

// ---- the shell: the whole window on our widgets (editor/ux): the bar on top, the docks, the windows -------------
// [menu] World Edit Play View Plugins Help | undo redo save | play step stop  (time) ........... (the renderer)
// A title clicked: its menu under it; another hovered while one is open: that one. Esc or a click away: closed.

static bool bar_tool(ux *x, ui2d_rect *row, const char *id, const char *icon, const char *tip, bool on, bool lit) {
    const ux_theme *th = ux_get_theme(x);
    ui2d_rect b = ux_cut(row, 0, th->row + 4, 2);
    b.y += (b.h - (th->row + 4)) / 2; b.h = th->row + 4;
    bool hit = false;
    if (on) hit = ux_icon_button(x, b, id, icon, lit ? UX_ACCENT : UX_TEXT2);   // (flat: lit when hovered)
    else { ui2d_color c = th->c[UX_TEXT3]; c.a = (uint8_t)(c.a * 0.45f); ux_text_in(x, b, icon, UX_ICONS, 15, c, 0); }   // (off: dim, no hover)
    if (tip) ux_tip(x, b, id, tip);
    return hit;
}
static void bar_gap(ux *x, ui2d_rect *row) {   // (a thin line between groups)
    const ux_theme *th = ux_get_theme(x);
    ui2d_rect g = ux_cut(row, 0, 13, 0);
    ui2d_rect_fill(ux_ui2d(x), (ui2d_rect){ g.x + 6, g.y + g.h * 0.28f, 1, g.h * 0.44f }, 0, th->c[UX_BORDER_SUBTLE]);
}

// ---- getting about (Replay's): quick open (Ctrl+P), the commands (Ctrl+Shift+P / F1), find in files (Ctrl+Shift+F), TODOs --
static void nav_gather(editor *e) {      // the world's files (its folder, all the way down; a few thousand at most)
    for (int i = 0; i < e->nqfiles; i++) SDL_free(e->qfiles[i]);
    SDL_free(e->qfiles); e->qfiles = NULL; e->nqfiles = 0;
    if (!e->w) return;
    int n = 0;
    char **all = SDL_GlobDirectory(world_dir(e->w), NULL, 0, &n);
    e->qfiles = SDL_calloc((size_t)(n > 0 ? n : 1), sizeof *e->qfiles);
    for (int i = 0; all && i < n && e->nqfiles < 5000; i++) {
        char full[1024];
        SDL_snprintf(full, sizeof full, "%s/%s", world_dir(e->w), all[i]);
        SDL_PathInfo pi;
        if (!SDL_GetPathInfo(full, &pi) || pi.type != SDL_PATHTYPE_FILE) continue;
        if (strstr(all[i], ".build") || all[i][0] == '.') continue;
        e->qfiles[e->nqfiles++] = SDL_strdup(all[i]);
        for (char *c = e->qfiles[e->nqfiles - 1]; *c; c++) if (*c == '\\') *c = '/';
    }
    SDL_free(all);
    for (int i = 1; i < e->nqfiles; i++) for (int j = i; j > 0 && SDL_strcasecmp(e->qfiles[j - 1], e->qfiles[j]) > 0; j--) { char *t = e->qfiles[j]; e->qfiles[j] = e->qfiles[j - 1]; e->qfiles[j - 1] = t; }
}
static void nav_open(editor *e, const char *rel, int line) {   // a file of the world: its plugin's tab, or its text at a line
    char full[1024];
    SDL_snprintf(full, sizeof full, "%s/%s", world_dir(e->w), rel);
    if (line > 0 || plugins_claim(e->plugins, full) < 0) code_goto(e, full, line > 0 ? line : 1);
    else open_asset(e, full);
}
static void nav_find(editor *e) {         // every line of the world's text files with it (or a TODO / FIXME / XXX / HACK)
    e->nfound = 0;
    if (!e->w || (!e->find_todo && strlen(e->find_text) < 2)) return;
    if (!e->nqfiles) nav_gather(e);
    static const char *const marks[] = { "TODO", "FIXME", "XXX", "HACK" };
    for (int f = 0; f < e->nqfiles && e->nfound < 500; f++) {
        char full[1024];
        SDL_snprintf(full, sizeof full, "%s/%s", world_dir(e->w), e->qfiles[f]);
        if (!text_file(full)) continue;
        size_t len = 0;
        char *t = SDL_LoadFile(full, &len);
        if (!t || len > (4 << 20)) { SDL_free(t); continue; }
        int line = 1;
        for (char *p = t; *p && e->nfound < 500; line++) {
            char *eol = strchr(p, '\n');
            if (eol) *eol = 0;
            bool hit = false;
            if (e->find_todo) { for (int m = 0; m < 4 && !hit; m++) hit = strstr(p, marks[m]) != NULL; }
            else hit = e->find_case ? strstr(p, e->find_text) != NULL : SDL_strcasestr(p, e->find_text) != NULL;
            if (hit) {
                if (e->nfound == e->capfound) { e->capfound = e->capfound ? e->capfound * 2 : 64; e->found = SDL_realloc(e->found, sizeof *e->found * (size_t)e->capfound); }
                SDL_strlcpy(e->found[e->nfound].file, e->qfiles[f], sizeof e->found[0].file);
                e->found[e->nfound].line = line;
                const char *q = p; while (*q == ' ' || *q == '\t') q++;
                SDL_strlcpy(e->found[e->nfound].text, q, sizeof e->found[0].text);
                for (char *c = e->found[e->nfound].text; *c; c++) if (*c == '\t' || *c == '\r') *c = ' ';
                e->nfound++;
            }
            if (!eol) break;
            p = eol + 1;
        }
        SDL_free(t);
    }
}
static void navigator(editor *e, ux *x, float w) {
    ui2d_vec2 at = { w / 2 - 280, EDITOR__BAR + 8 };
    if (e->nav == 1) { nav_gather(e); ux_menu_open_at(x, "quickopen", at, 560); }
    if (e->nav == 2) ux_menu_open_at(x, "commands", at, 560);
    if (e->nav == 3 || e->nav == 4) { e->find_open = true; e->find_todo = e->nav == 4; e->find_dirty = true; e->find_focus = e->nav == 3; e->find_typed = 0; }
    e->nav = 0;
    if (ux_menu_begin(x, "quickopen")) {  // (typed: the files by fuzzy match, the best first)
        if (!e->w) ux_menu_label(x, "Open a world first");
        else if (!e->nqfiles) ux_menu_label(x, "No files in this world");
        else ux_menu_label(x, "Go to a file of the world (Enter opens it)");
        for (int i = 0; i < e->nqfiles; i++) {
            ux_push_idi(x, i);
            if (ux_menu_item(x, e->qfiles[i], UX_ICON_FILE)) nav_open(e, e->qfiles[i], 0);
            ux_pop_id(x);
        }
        ux_menu_end(x);
    }
    if (ux_menu_begin(x, "commands")) {   // every command, with its keys (typed: filtered)
        bool has = e->w != NULL, stopped = e->play == PLAY_STOPPED;
        if (ux_menu_item_ex(x, TR("CMD_QUICK_OPEN", "Go to file..."), UX_ICON_FILE, "Ctrl P", has, false)) e->nav = 1;
        if (ux_menu_item_ex(x, TR("CMD_FIND", "Find in files..."), UX_ICON_SEARCH, "Ctrl Shift F", has, false)) e->nav = 3;
        if (ux_menu_item_ex(x, TR("CMD_TODOS", "TODOs (TODO, FIXME, XXX, HACK)"), UX_ICON_LIST, NULL, has, false)) e->nav = 4;
        if (ux_menu_item_ex(x, TR("WORLD_SAVE", "Save"), UX_ICON_SAVE, "Ctrl S", has && stopped, false)) editor_save(e);
        if (ux_menu_item_ex(x, TR("EDIT_UNDO", "Undo"), UX_ICON_UNDO_2, "Ctrl Z", has && stopped, false)) editor_undo(e);
        if (ux_menu_item_ex(x, TR("EDIT_REDO", "Redo"), UX_ICON_REDO_2, "Ctrl Y", has && stopped, false)) editor_redo(e);
        if (ux_menu_item_ex(x, stopped ? TR("PLAY_PLAY", "Play") : TR("PLAY_STOP", "Stop"), stopped ? UX_ICON_PLAY : UX_ICON_SQUARE, "F5", has, false)) editor_play(e, stopped ? PLAY_RUNNING : PLAY_STOPPED);
        if (ux_menu_item_ex(x, TR("PLAY_STEP", "Step one tick"), UX_ICON_SKIP_FORWARD, NULL, has, false)) editor_step(e);
        if (ux_menu_item_ex(x, TR("WORLD_OPEN", "Open world..."), UX_ICON_FOLDER_OPEN, "Ctrl O", true, false)) SDL_ShowOpenFolderDialog(folder_picked, e, e->win, NULL, false);
        if (ux_menu_item_ex(x, TR("WORLD_SHOW_FOLDER", "Show the world's folder"), UX_ICON_EXTERNAL_LINK, NULL, has, false)) show_folder(world_dir(e->w));
        if (ux_menu_item_ex(x, TR("WORLD_EXPORT", "Export..."), UX_ICON_PACKAGE, NULL, has, false)) {   // (Replay's Export: the game, ready to share, in a folder picked)
            if (!stopped) editor_play(e, PLAY_STOPPED);
            SDL_ShowOpenFolderDialog(export_picked, e, e->win, NULL, false);
        }
        for (int i = 0; i < NPANELS; i++) {
            if (i == P_ASSET && !e->bs_file[0]) continue;
            char l[80];
            SDL_snprintf(l, sizeof l, "%s %s", e->show[i] ? TR("CMD_HIDE", "Hide") : TR("CMD_SHOW", "Show"), panel_label(i));
            ux_push_idi(x, i);
            if (ux_menu_item(x, l, NULL)) e->show[i] = !e->show[i];
            ux_pop_id(x);
        }
        if (ux_menu_item(x, TR("VIEW_RESET_LAYOUT", "Reset layout"), UX_ICON_ROTATE_CCW)) e->reset_layout = true;
        if (ux_menu_item(x, TR("VIEW_STYLE", "Style..."), UX_ICON_PALETTE)) e->style_open = true;
        if (ux_menu_item(x, TR("HELP_DOCS", "Docs (README, DESIGN, PLUGINS...)"), UX_ICON_FILE_TEXT)) { const char *base = SDL_GetBasePath(); char dd[1100]; SDL_snprintf(dd, sizeof dd, "%sdocs", base ? base : ""); show_folder(dd); }
        ux_menu_end(x);
    }
    if (e->find_open) {                   // find in files: as typed (a moment after), the lines found; a click: there
        if (ux_window_begin(x, "find", e->find_todo ? TR("CMD_TODOS_TITLE", "TODOs") : TR("CMD_FIND_TITLE", "Find in files"), &e->find_open, 640, 0)) {
            if (!e->find_todo) {
                ui2d_rect r = ux_row(x, 0);
                ui2d_rect cr = ux_cut(&r, 1, ux_check_w(x, TR("CMD_MATCH_CASE", "Match case")), 6);
                if (ux_check(x, cr, "case", TR("CMD_MATCH_CASE", "Match case"), &e->find_case)) e->find_dirty = true, e->find_typed = 0;
                if (e->find_focus) { ux_focus(x, "findtext", e->find_text); e->find_focus = false; }   // (opened: typing goes there)
                if (ux_input(x, "findtext", r, e->find_text, sizeof e->find_text, TR("CMD_FIND_HINT", "Text to find (2 letters or more)"))) { e->find_dirty = true; e->find_typed = SDL_GetTicks(); }
            }
            if (e->find_dirty && SDL_GetTicks() - e->find_typed > 250) { e->find_dirty = false; nav_find(e); }
            char head[96];
            SDL_snprintf(head, sizeof head, e->nfound >= 500 ? "500+ lines" : "%d line%s", e->nfound, e->nfound == 1 ? "" : "s");
            ux_text(x, head, UX_REGULAR, 0, UX_TEXT3);
            for (int i = 0; i < e->nfound && i < 500; i++) {
                char label[200], note[600];
                SDL_snprintf(label, sizeof label, "%s", e->found[i].text);
                SDL_snprintf(note, sizeof note, "%s:%d", e->found[i].file, e->found[i].line);
                ux_push_idi(x, i);
                if (ux_item_note(x, label, note, false)) { nav_open(e, e->found[i].file, e->found[i].line); e->find_open = false; }
                ux_pop_id(x);
            }
            if (ux_window_button(x, TR("CMD_CLOSE", "Close"), NULL, false)) e->find_open = false;
            ux_window_end(x);
        }
    }
}

static void shell_menus(editor *e, ux *x, const char *layout, const char *const *titles, const char *const *icons) {
    bool has = e->w != NULL, stopped = e->play == PLAY_STOPPED;
    export_poll(e);
    openwith_poll(e);
    if (ux_menu_begin(x, "m_World")) {
        if (ux_menu_item_ex(x, TR("WORLD_OPEN", "Open world..."), UX_ICON_FOLDER_OPEN, "Ctrl O", true, false)) SDL_ShowOpenFolderDialog(folder_picked, e, e->win, NULL, false);
        if (e->nrecent) { ux_menu_separator(x); ux_menu_label(x, "Recent"); }
        for (int i = 0; i < e->nrecent; i++) {
            const char *name = strrchr(e->recent[i], '/');
            bool here = has && i == 0;
            char where[64] = "";          // (its folder, shortened)
            if (name) {
                int n = (int)(name - e->recent[i]);
                if (n > 28) SDL_snprintf(where, sizeof where, "\xe2\x80\xa6%.*s", 27, name - 27);
                else SDL_snprintf(where, sizeof where, "%.*s", n, e->recent[i]);
            }
            if (ux_menu_check(x, name ? name + 1 : e->recent[i], UX_ICON_HISTORY, where, here, !here)) want_world(e, e->recent[i]);
        }
        ux_menu_separator(x);
        if (ux_menu_item_ex(x, TR("WORLD_SAVE", "Save"), UX_ICON_SAVE, "Ctrl S", has && world_changed(e->w) && stopped, false)) editor_save(e);
        if (ux_menu_item_ex(x, TR("WORLD_SHOW_FOLDER", "Show the world's folder"), UX_ICON_EXTERNAL_LINK, NULL, has, false)) show_folder(world_dir(e->w));
        if (ux_menu_item_ex(x, TR("WORLD_EXPORT", "Export..."), UX_ICON_PACKAGE, NULL, has, false)) {   // (Replay's Export: the game, ready to share, in a folder picked)
            if (!stopped) editor_play(e, PLAY_STOPPED);
            SDL_ShowOpenFolderDialog(export_picked, e, e->win, NULL, false);
        }
        ux_menu_separator(x);
        if (ux_menu_item(x, TR("WORLD_QUIT", "Quit"), UX_ICON_LOG_OUT)) { SDL_Event q = { .type = SDL_EVENT_QUIT }; SDL_PushEvent(&q); }
        ux_menu_end(x);
    }
    if (ux_menu_begin(x, "m_Edit")) {
        char label[128];
        SDL_snprintf(label, sizeof label, "%s %s", TR("EDIT_UNDO", "Undo"), has ? world_undo_label(e->w) : "");
        if (ux_menu_item_ex(x, label, UX_ICON_UNDO_2, "Ctrl Z", has && *world_undo_label(e->w) && stopped, false)) editor_undo(e);
        SDL_snprintf(label, sizeof label, "%s %s", TR("EDIT_REDO", "Redo"), has ? world_redo_label(e->w) : "");
        if (ux_menu_item_ex(x, label, UX_ICON_REDO_2, "Ctrl Y", has && *world_redo_label(e->w) && stopped, false)) editor_redo(e);
        ux_menu_end(x);
    }
    if (ux_menu_begin(x, "m_Play")) {
        bool atbreak = e->code && code_stopped(e->code, NULL, 0, NULL);
        bool going = e->play == PLAY_RUNNING && !atbreak;
        if (ux_menu_item_ex(x, atbreak ? TR("PLAY_CONTINUE", "Continue") : going ? TR("PLAY_PAUSE", "Pause") : e->play == PLAY_PAUSED ? TR("PLAY_RESUME", "Resume") : TR("PLAY_PLAY", "Play"), going ? UX_ICON_PAUSE : UX_ICON_PLAY, stopped || atbreak ? "F5" : NULL, has, false)) {
            if (atbreak) code_break_go(e->code, 1);
            else editor_play(e, going ? PLAY_PAUSED : PLAY_RUNNING);
        }
        if (ux_menu_item_ex(x, TR("PLAY_STEP", "Step"), UX_ICON_SKIP_FORWARD, NULL, has, false)) editor_step(e);
        if (ux_menu_item_ex(x, TR("PLAY_STOP", "Stop"), UX_ICON_SQUARE, "F5", !stopped, false)) editor_play(e, PLAY_STOPPED);
        ux_menu_end(x);
    }
    if (ux_menu_begin(x, "m_View")) {
        for (int i = 0; i < NPANELS; i++) if ((i != P_ASSET || e->bs_file[0]) && ux_menu_check(x, panel_label(i), icons[i], NULL, e->show[i], true)) e->show[i] = !e->show[i];
        ux_menu_separator(x);
        if (ux_menu_item(x, TR("VIEW_RESET_LAYOUT", "Reset layout"), UX_ICON_ROTATE_CCW)) e->reset_layout = true;
        if (ux_menu_item(x, TR("VIEW_SAVE_LAYOUT", "Save layout"), UX_ICON_SAVE)) layout_save(e);   // (replay.ini's [layout]: the next start's)
        if (ux_menu_item(x, TR("VIEW_STYLE", "Style..."), UX_ICON_PALETTE)) e->style_open = true;
        ux_menu_end(x);
    }
    if (e->reset_layout) {                // (View > Reset layout, or a panel tab's menu)
        ux_dock_panel panels[NPANELS];
        for (int i = 0; i < NPANELS; i++) { panels[i] = (ux_dock_panel){ titles[i], icons[i], false }; e->show[i] = true; }
        ux_dock_load(e->dock, layout, panels, NPANELS);
        e->reset_layout = false;
    }
    if (ux_menu_begin(x, "m_Plugins")) {   // (Replay's main menu: by category, a plugin each by its title; its menu: New, Open..., its templates,
                                          // Save, its own items, then Source, Reload, what it opens, About, its folder)
        if (plugins_pending(e->plugins)) plugins_compile(e->plugins, -1);   // (their items: they compile now)
        int np = plugins_count(e->plugins);
        if (!np) ux_menu_label(x, "none: plugins/<name>/plugin.c2");
        int hp = e->ndocs && e->doc_tab >= 0 && e->doc_tab < e->ndocs ? plugins_claim(e->plugins, plugins_doc_path(e->docs[e->doc_tab])) : -1;
        int order[64], no = 0;            // (by category, then title)
        for (int i = 0; i < np && no < 64; i++) {
            const plugin_info *a = plugins_at(e->plugins, i);
            int k = no++;
            while (k > 0) {
                const plugin_info *b = plugins_at(e->plugins, order[k - 1]);
                int c = SDL_strcasecmp(b->category, a->category);
                if (c < 0 || (c == 0 && SDL_strcasecmp(b->title, a->title) <= 0)) break;
                order[k] = order[k - 1]; k--;
            }
            order[k] = i;
        }
        for (int oi = 0; oi < no;) {
            const char *cat = plugins_at(e->plugins, order[oi])->category;
            int end = oi;
            bool in_view = false;
            while (end < no && !strcmp(plugins_at(e->plugins, order[end])->category, cat)) { in_view = in_view || order[end] == hp; end++; }
            char ch[64];
            SDL_snprintf(ch, sizeof ch, "%s%s", cat, in_view ? "  \xe2\x80\xa2" : "");   // (the plugin in view's: a dot)
            if (ux_menu_sub_begin(x, ch)) {
                for (int k = oi; k < end; k++) {
                    int i = order[k];
                    const plugin_info *pi = plugins_at(e->plugins, i);
                    char head[200];
                    SDL_snprintf(head, sizeof head, "%s%s", pi->title, i == hp ? "  \xe2\x80\xa2" : "");
                    if (!ux_menu_sub_begin(x, head)) continue;
                    if (pi->state != PLUG_OK && pi->state != PLUG_WAITING)
                        ux_menu_item_ex(x, pi->state == PLUG_ERROR ? "doesn't compile: see the Log" : "crashed: see the Log", UX_ICON_TRIANGLE_ALERT, NULL, false, false);
                    char tdir[1100];
                    SDL_snprintf(tdir, sizeof tdir, "%s/templates", pi->dir);
                    int nt = 0;
                    char **tl = SDL_GlobDirectory(tdir, NULL, 0, &nt);
                    if (tl && nt > 1) qsort(tl, (size_t)nt, sizeof *tl, plugin__cmp);
                    const char *def = tl ? plugin_default_template(pi, tl, nt) : NULL;
                    if (ux_menu_item_ex(x, "New", UX_ICON_PLUS, NULL, has && def, false)) plugin_new(e, pi, def);   // (its template, in the world's assets/)
                    if (ux_menu_item_ex(x, "Open...", UX_ICON_FOLDER_OPEN, NULL, has && pi->files[0], false)) plugin_open_dialog(e, pi);   // (the system's dialog, only its files)
                    int listed = 0;               // (its templates: each a new file from it)
                    for (int t = 0; tl && t < nt; t++) {
                        if (!plugin_template_is(pi, tl[t])) continue;
                        if (!listed++) ux_menu_separator(x);
                        char label[300];
                        SDL_snprintf(label, sizeof label, "New from %s", tl[t]);
                        if (ux_menu_item_ex(x, label, UX_ICON_FILE, NULL, has, false)) plugin_new(e, pi, tl[t]);
                    }
                    SDL_free(tl);
                    if (i == hp) {                // (its document in view: Save, and its own items: Play, New seed... as Replay's P.commands)
                        ux_menu_separator(x);
                        plugin_doc *d = e->docs[e->doc_tab];
                        if (ux_menu_item_ex(x, "Save", UX_ICON_SAVE, "Ctrl S", plugins_doc_dirty(d), false) && plugins_save(d)) ux_saved(e->ux_as);
                        if (plugins_has_doc_menu(d)) plugins_doc_menu(d, x);
                    }
                    if (plugins_has_menu(e->plugins, i)) { ux_menu_separator(x); plugins_menu(e->plugins, i, x); }
                    ux_menu_separator(x);
                    char src[1200];               // (Replay's "Plugin: <name>": its source, reload, what it opens, about, its folder)
                    SDL_snprintf(src, sizeof src, "%s/plugin.c2", pi->dir);
                    if (ux_menu_item_ex(x, "Source", UX_ICON_CODE, "plugin.c2", true, false)) code_goto(e, src, 1);
                    if (ux_menu_item(x, "Reload", UX_ICON_ROTATE_CCW)) { plugins_reload(e->plugins, i); SDL_Log("%s: compiled again", pi->name); }
                    if (pi->files[0]) {
                        char fl[200];
                        SDL_snprintf(fl, sizeof fl, "Opens: .%s", pi->files);
                        for (char *q = fl + 8; *q; q++) if (*q == ' ' && q[1]) { memmove(q + 2, q + 1, strlen(q + 1) + 1); q[1] = '.'; q++; }
                        ux_menu_label(x, fl);
                    }
                    char readme[1200];
                    SDL_snprintf(readme, sizeof readme, "%s/README.md", pi->dir);
                    SDL_PathInfo rinfo;
                    if (ux_menu_item_ex(x, "About", UX_ICON_INFO, "README.md", SDL_GetPathInfo(readme, &rinfo), false)) open_asset(e, readme);
                    if (ux_menu_item(x, "Show its folder", UX_ICON_EXTERNAL_LINK)) show_folder(pi->dir);
                    ux_menu_sub_end(x);
                }
                ux_menu_sub_end(x);
            }
            oi = end;
        }
        ux_menu_end(x);
    }
    if (ux_menu_begin(x, "m_Help")) {
        if (ux_menu_item(x, TR("HELP_DOCS", "Docs (README, DESIGN, PLUGINS...)"), UX_ICON_FILE_TEXT)) {
            const char *base = SDL_GetBasePath();
            char d[1100];
            SDL_snprintf(d, sizeof d, "%sdocs", base ? base : "");
            show_folder(d);
        }
        ux_menu_label(x, "Replay\xc2\xb2 M7");
        ux_menu_end(x);
    }
}

static void shell_panels(editor *e, ux *x, ui2d_rect r, rd_target game);
#define EDITOR__STATUS 22                 // (the status bar's height, at the bottom: Replay's statusview)
static void status_bar(editor *e, ux *x, ui2d_rect r) {   // the world, what plays; the code shown: its line and column, what's chosen, its indentation, zoom, a macro, bookmarks
    const ux_theme *th = ux_get_theme(x);
    ui2d_ctx *u = ux_ui2d(x);
    ui2d_rect_fill(u, (ui2d_rect){ r.x, r.y, r.w, 1 }, 0, th->c[UX_BORDER_SUBTLE]);
    r.y += 1; r.h -= 1;
    float ts = th->text_sm;
    char t[256];
    if (e->w) {
        const char *dir = world_dir(e->w), *sl = strrchr(dir, '/'), *bs = strrchr(dir, '\\');
        if (bs > sl) sl = bs;
        SDL_snprintf(t, sizeof t, "%s", sl ? sl + 1 : dir);
        ux_text_in(x, ux_cut(&r, 0, fminf(180, ux_text_w(x, UX_MEDIUM, ts, t) + 14), 0), t, UX_MEDIUM, ts, th->c[UX_TEXT2], -1);
        const char *ps = e->play == PLAY_RUNNING ? TR("STATUS_PLAYING", "playing") : e->play == PLAY_PAUSED ? TR("STATUS_PAUSED", "paused") : TR("STATUS_STOPPED", "stopped");
        ux_text_in(x, ux_cut(&r, 0, ux_text_w(x, UX_REGULAR, ts, ps) + 14, 0), ps, UX_REGULAR, ts, th->c[e->play == PLAY_RUNNING ? UX_SUCCESS : e->play == PLAY_PAUSED ? UX_WARNING : UX_TEXT3], -1);
    }
    if (!e->code_res_ok || !e->code_res_ed || !e->code_res_file[0]) return;
    ux_code_result *cr = &e->code_res;
    ux_code_status_info si;
    ux_code_status(e->code_res_ed, &si);
    const char *items[8]; char buf[8][64]; int n = 0;
    SDL_snprintf(buf[n], 64, "Ln %d, Col %d", cr->line, cr->column); items[n] = buf[n]; n++;
    if (cr->caret != cr->anchor) { SDL_snprintf(buf[n], 64, "%d chosen", SDL_abs(cr->caret - cr->anchor)); items[n] = buf[n]; n++; }
    if (si.carets > 1) { SDL_snprintf(buf[n], 64, "%d carets", si.carets); items[n] = buf[n]; n++; }
    SDL_snprintf(buf[n], 64, si.tabs ? "Tabs" : "Spaces: %d", si.tab); items[n] = buf[n]; n++;
    SDL_snprintf(buf[n], 64, "%d lines", cr->lines); items[n] = buf[n]; n++;
    if (si.zoom != 1) { SDL_snprintf(buf[n], 64, "%d%%", (int)lroundf(si.zoom * 100)); items[n] = buf[n]; n++; }
    if (si.bookmarks) { SDL_snprintf(buf[n], 64, "%d bookmark%s", si.bookmarks, si.bookmarks == 1 ? "" : "s"); items[n] = buf[n]; n++; }
    if (si.recording) { SDL_snprintf(buf[n], 64, "\xe2\x97\x8f recording a macro"); items[n] = buf[n]; n++; }
    for (int i = n - 1; i >= 0; i--) {   // (right to left)
        float w = ux_text_w(x, UX_REGULAR, ts, items[i]) + 18;
        if (w > r.w - 40) break;
        bool rec = si.recording && i == n - 1;
        ux_text_in(x, ux_cut(&r, 1, w, 0), items[i], UX_REGULAR, ts, th->c[rec ? UX_DANGER : UX_TEXT3], 1);
    }
    const char *rel = e->code_res_file;
    if (e->w) { size_t dl = strlen(world_dir(e->w)); if (!strncmp(rel, world_dir(e->w), dl) && rel[dl] == '/') rel += dl + 1; }
    ux_text_in(x, r, rel, UX_REGULAR, ts, th->c[UX_TEXT3], -2);
}
static void shell_frame(editor *e, const char *layout, const char *const *titles, const char *const *icons, rd_target game) {
    int pw, ph;
    SDL_GetWindowSizeInPixels(e->win, &pw, &ph);
    float k = e->scale > 0 ? e->scale : 1, w = pw / k, h = ph / k;
    plugins_shell_dpi(k);
    ui2d_input in;
    memset(&in, 0, sizeof in);
    in.mouse_in = e->sh_in;
    in.mouse_x = e->sh_mx * k; in.mouse_y = e->sh_my * k;
    e->sh_latch_was = e->sh_latch[0] || e->sh_latch[1] || e->sh_latch[2];
    e->sh_latch_r = e->sh_latch[1];
    for (int b = 0; b < 3; b++) { in.down[b] = e->sh_held[b] || e->sh_latch[b]; e->sh_latch[b] = false; }   // (a click shorter than a frame: down now, up the next)
    in.wheel_y = e->sh_wheel;
    e->sh_wheel = 0;
    in.time = SDL_GetTicks() / 1000.0;
    ui2d_begin(e->sh_u, (float)pw, (float)ph, &in);
    ui2d_push_transform(e->sh_u, 0, 0, k);
    ux *x = e->ux_sh;
    ux_theme_follow(e, x);
    const ux_theme *th = ux_get_theme(x);
    bool was_open = ux_menu_is_open(x, NULL);   // (last frame's: a click on its own title closes it)
    ux_begin(x, e->sh_u, (ui2d_rect){ 0, 0, w, h }, SDL_GetTicks() / 1000.0);
    ui2d_rect row = { 8, 0, w - 16, EDITOR__BAR };
    memset(e->part_on, 0, sizeof e->part_on);
    bool has = e->w != NULL, stopped = e->play == PLAY_STOPPED;
    if (bar_tool(x, &row, "burger", UX_ICON_MENU, e->menus ? "Hide the menus" : "Menus", true, false)) e->menus = !e->menus;
    if (e->menus) {
        static const char *const names[] = { "World", "Edit", "Play", "View", "Plugins", "Help" };
        const char *const shown_names[] = { TR("MENU_WORLD", "World"), TR("MENU_EDIT", "Edit"), TR("MENU_PLAY", "Play"), TR("MENU_VIEW", "View"), TR("MENU_PLUGINS", "Plugins"), TR("MENU_HELP", "Help") };
        float widths[] = { 300, 260, 200, 220, 260, 240 };
        bool open = ux_menu_is_open(x, NULL);
        for (int i = 0; i < 6; i++) {
            const ui2d_font *f = ux_face_font(x, UX_REGULAR, th->text);
            const char *shown = shown_names[i];
            float tw = f ? ui2d_text_size(f, th->text, shown, -1).x : 40;
            ui2d_rect t = ux_cut(&row, 0, tw + 20, 0);
            t.y += (t.h - (th->row + 4)) / 2; t.h = th->row + 4;
            char id[24];
            SDL_snprintf(id, sizeof id, "m_%s", names[i]);
            bool hover = false, mine = open && e->bar_menu == i && ux_menu_is_open(x, id);
            bool clicked = ux_click(x, t, id, &hover);
            ui2d_vec2 under = { t.x, t.y + t.h + 2 };
            if (clicked) {
                if (was_open && e->bar_menu == i) ux_menu_close(x);   // (its own title again: closed)
                else { ux_menu_open_at(x, id, under, widths[i]); e->bar_menu = i; }
            } else if (hover && open && !mine) { ux_menu_open_at(x, id, under, widths[i]); e->bar_menu = i; }   // (another title hovered: its menu)
            mine = ux_menu_is_open(x, id) && e->bar_menu == i;
            if (mine || hover) ui2d_rect_fill(e->sh_u, t, th->radius, th->c[mine ? UX_ACCENT_SUBTLE : UX_HOVER]);
            ux_text_in(x, t, shown, UX_REGULAR, th->text, th->c[mine ? UX_TEXT : UX_TEXT2], 0);
        }
    }
    bar_gap(x, &row);
    char tip[96];
    SDL_snprintf(tip, sizeof tip, "%s %s (Ctrl Z)", TR("EDIT_UNDO", "Undo"), has ? world_undo_label(e->w) : "");
    if (bar_tool(x, &row, "undo", UX_ICON_UNDO_2, tip, has && *world_undo_label(e->w) && stopped, false)) editor_undo(e);
    SDL_snprintf(tip, sizeof tip, "%s %s (Ctrl Y)", TR("EDIT_REDO", "Redo"), has ? world_redo_label(e->w) : "");
    if (bar_tool(x, &row, "redo", UX_ICON_REDO_2, tip, has && *world_redo_label(e->w) && stopped, false)) editor_redo(e);
    if (bar_tool(x, &row, "save", UX_ICON_SAVE, TR("TIP_SAVE", "Save the changed components (Ctrl S)"), has && world_changed(e->w) && stopped, false)) editor_save(e);
    bar_gap(x, &row);
    bool atbreak = e->code && code_stopped(e->code, NULL, 0, NULL);   // (stopped at a breakpoint: Play, on to the next one)
    bool going = e->play == PLAY_RUNNING && !atbreak;
    part_at(e, PART_PLAY, (ui2d_rect){ row.x, row.y + 4, EDITOR__BAR - 8, EDITOR__BAR - 8 });
    if (bar_tool(x, &row, "play", going ? UX_ICON_PAUSE : UX_ICON_PLAY, atbreak ? TR("TIP_CONTINUE", "Continue: on to the next breakpoint (F5)") : going ? TR("PLAY_PAUSE", "Pause") : e->play == PLAY_PAUSED ? TR("PLAY_RESUME", "Resume") : TR("TIP_PLAY", "Play: the systems run, the keys are the game's (F5)"), has, going)) {
        if (atbreak) code_break_go(e->code, 1);
        else editor_play(e, going ? PLAY_PAUSED : PLAY_RUNNING);
    }
    if (bar_tool(x, &row, "step", UX_ICON_SKIP_FORWARD, TR("TIP_STEP", "Step: one tick (1/60 s), paused (started first if it isn't)"), has, false)) editor_step(e);
    if (bar_tool(x, &row, "stop", UX_ICON_SQUARE, TR("TIP_STOP", "Stop: the world as it was before Play (F5)"), !stopped, false)) editor_play(e, PLAY_STOPPED);
    if (!stopped) {
        SDL_snprintf(tip, sizeof tip, "%s %.1f s", going ? "playing" : "paused", e->tl ? tl_now(e->tl) * TL_DT : 0.0);
        ux_text_in(x, ux_cut(&row, 0, 110, 8), tip, UX_MONO, th->text_sm, th->c[going ? UX_SUCCESS : UX_WARNING], -1);
    }
    {                                     // the volume (all sounds and music: the master bus): a click mutes, the wheel over it sets it
        ui2d_rect vb = ux_cut(&row, 1, th->row + 4, 6);
        vb.y += (vb.h - (th->row + 4)) / 2; vb.h = th->row + 4;
        float vol = audio_bus("master");
        ui2d_vec2 mp = ui2d_mouse(e->sh_u);
        ui2d_input *in = (ui2d_input *)ui2d_get_input(e->sh_u);
        if (in->mouse_in && mp.x >= vb.x && mp.x < vb.x + vb.w && mp.y >= vb.y && mp.y < vb.y + vb.h && in->wheel_y != 0) {
            vol = SDL_clamp(SDL_roundf((vol + (in->wheel_y > 0 ? 0.1f : -0.1f)) * 10) / 10, 0.0f, 1.0f);
            audio_bus_volume("master", vol);
            if (vol > 0) e->volume_was = vol;
            in->wheel_y = 0;
        }
        if (ux_icon_button(x, vb, "volume", vol > 0 ? UX_ICON_VOLUME_2 : UX_ICON_VOLUME_X, vol > 0 ? UX_TEXT2 : UX_WARNING)) {
            if (vol > 0) { e->volume_was = vol; audio_bus_volume("master", 0); }
            else audio_bus_volume("master", e->volume_was > 0 ? e->volume_was : 1);
        }
        char vt[96];
        SDL_snprintf(vt, sizeof vt, "Volume %d%% (a click: %s; the wheel over it: louder or quieter)", (int)SDL_roundf(audio_bus("master") * 100), vol > 0 ? "mute" : "on again");
        ux_tip(x, vb, "volume_tip", vt);
    }
    ux_text_in(x, row, e->rd->name, UX_REGULAR, th->text_sm, th->c[UX_TEXT3], 1);
    {                                     // (a window open, modal: the panels under it get no mouse nor wheel)
        bool modal = e->style_open || e->ask_discard;
        ui2d_input *pin = (ui2d_input *)ui2d_get_input(e->sh_u), keep = *pin;
        if (modal) { pin->wheel_y = 0; pin->wheel_x = 0; pin->mouse_in = false; }
        e->code_res_ok = false;           // (the code shown this frame: the status bar's, filled as the panels draw)
        shell_panels(e, x, (ui2d_rect){ 6, EDITOR__BAR, w - 12, h - EDITOR__BAR - 6 - EDITOR__STATUS }, game);
        *pin = keep;
    }
    status_bar(e, x, (ui2d_rect){ 6, h - EDITOR__STATUS - 2, w - 12, EDITOR__STATUS });
    asks_window(e, x);
    if (style_screen(x, &e->style_open, e->style_path)) e->styled = true;
    shell_menus(e, x, layout, titles, icons);
    navigator(e, x, w);
    editor__point(e, x, w, h);
    {                                     // the mouse's look: what a widget under it asked (a link, a field, a splitter)
        static SDL_Cursor *cursors[UX_CURSORS];
        static int shown = -1;
        static const SDL_SystemCursor sys[UX_CURSORS] = { SDL_SYSTEM_CURSOR_DEFAULT, SDL_SYSTEM_CURSOR_POINTER, SDL_SYSTEM_CURSOR_TEXT, SDL_SYSTEM_CURSOR_EW_RESIZE,
                                                          SDL_SYSTEM_CURSOR_NS_RESIZE, SDL_SYSTEM_CURSOR_MOVE, SDL_SYSTEM_CURSOR_CROSSHAIR, SDL_SYSTEM_CURSOR_NOT_ALLOWED };
        ux *xs[] = { e->ux_sh, e->ux, e->ux_tree, e->ux_assets, e->ux_lg, e->ux_con, e->ux_cd, e->ux_at, e->ux_as, e->ux_vp };
        int want = UX_CURSOR_DEFAULT;
        for (size_t i = 0; i < SDL_arraysize(xs) && !want; i++) want = ux_mouse_look(xs[i]);
        if (want != shown && !e->flying) {
            if (!cursors[want]) cursors[want] = SDL_CreateSystemCursor(sys[want]);
            if (cursors[want]) SDL_SetCursor(cursors[want]);
            shown = want;
        }
    }
    ux_end(x);
    ui2d_pop_transform(e->sh_u);
    ui2d_end(e->sh_u);
}

// the panels, docked (editor/ux/ux_dock): each drawn in its leaf, on its own ux, into the shell's ui2d
static void shell_panels(editor *e, ux *x, ui2d_rect r, rd_target game) {
    ux_dock_panel panels[NPANELS];
    e->show[P_ASSET] = e->show[P_ASSET] && e->bs_file[0];   // (Beside: shown with a file in it; plugins' documents are Edit's tabs)
    bool docs_dirty = false;
    for (int i = 0; i < e->ndocs; i++) docs_dirty |= plugins_doc_dirty(e->docs[i]);
    for (int i = 0; i < NPANELS; i++) panels[i] = (ux_dock_panel){ titles[i], icons[i], i == P_CODE && (code_any_dirty(e) || docs_dirty), panel_label(i) };
    memset(&e->bout, 0, sizeof e->bout);   // (the browser's, this frame: filled if it shows)
    e->insp_last = e->insp_rect;          // (last frame's: the Edit panel may draw before it)
    e->insp_rect = (ui2d_rect){ 0, 0, 0, 0 };
    int n = ux_dock_begin(x, e->dock, r, panels, e->show, NPANELS);
    bool asset_shown = false;
    for (int k = 0; k < n; k++) {
        int p;
        ui2d_rect body;
        if (!ux_dock_leaf(e->dock, k, &p, &body)) continue;
        e->host = body;
        int base = ux_dock_leaf_base(e->dock, k), was_base = base ? ui2d_layer_base(e->sh_u, base) : -1;   // (unpinned and out: over the rest)
        switch (p) {
        case P_SCENE: panel_scene(e); break;
        case P_VIEWPORT: panel_viewport(e, game); break;
        case P_CODE: panel_code(e); asset_shown = true; break;   // (Edit: the documents' tabs too)
        case P_LOG: panel_log(e); break;
        case P_CONSOLE: panel_console(e); break;
        case P_ASSETS: panel_assets(e); break;
        case P_ASSET: panel_beside(e); break;
        default: panel_inspector(e); break;
        }
        if (was_base >= 0) ui2d_layer_base(e->sh_u, was_base);
    }
    if (!asset_shown && e->sh_latch_was) e->asset_focused = false;
    ux_dock_end(x, e->dock);
    if (ux_dock_asked(e->dock) == 1) e->reset_layout = true;   // (a panel tab's menu: Reset layout)
}

void editor_shell_draw(editor *e, rd_target t) {   // (the window's picture: cleared to the background, the shell over it)
    int pw, ph;
    SDL_GetWindowSizeInPixels(e->win, &pw, &ph);
    ux_theme th;
    style_theme(&th);
    ui2d_color bg = th.c[UX_BG];
    const float clear[4] = { bg.r / 255.0f, bg.g / 255.0f, bg.b / 255.0f, 1 };
    ui2d_rd_draw(e->rd, t, e->sh_u, pw, ph, clear);
}

static void update_title(editor *e) {
    char t[256];
    const char *dir = e->w ? world_dir(e->w) : "";
    const char *slash = strrchr(dir, '/'), *bs = strrchr(dir, '\\');
    if (bs > slash) slash = bs;
    // "Replay²", "Replay² - pong" (pong* with changes not saved), "Replay² - pong ▶" playing, "... ⏸" paused
    if (!*dir) SDL_strlcpy(t, "Replay\xc2\xb2", sizeof t);
    else SDL_snprintf(t, sizeof t, "Replay\xc2\xb2 - %s%s%s", slash ? slash + 1 : dir, e->w && world_changed(e->w) && e->play == PLAY_STOPPED ? "*" : "",
                      e->play == PLAY_RUNNING ? " \xe2\x96\xb6\xef\xb8\x8f" : e->play == PLAY_PAUSED ? " \xe2\x8f\xb8\xef\xb8\x8f" : "");
    if (strcmp(t, e->title)) { SDL_strlcpy(e->title, t, sizeof e->title); SDL_SetWindowTitle(e->win, t); }
}

// ---- plugins: the Assets panel (the world's assets/) and the Asset panel (the open ones, a plugin's tab each) ----

// a panel's tab brought to the front of its dock leaf (shown)
static void front_panel(editor *e, const char *title) {
    for (int i = 0; i < NPANELS; i++) if (!strcmp(titles[i], title)) { e->show[i] = true; ux_dock_front(e->dock, i); }
}

static void open_asset(editor *e, const char *path) {
    const char *rel = path;
    for (int i = 0; i < e->ndocs; i++)
        if (!strcmp(plugins_doc_path(e->docs[i]), path)) { e->doc_tab = i; e->edit_doc = true; e->show[P_CODE] = true; front_panel(e, "Code"); return; }
    if (e->ndocs == (int)SDL_arraysize(e->docs)) { SDL_Log("assets: %d open already: close one", e->ndocs); return; }
    if (plugins_claim(e->plugins, path) < 0) {   // no plugin's: text (by its name, or by a look at it) in the Code panel
        if (text_file(path)) { code_goto(e, path, 1); return; }
        SDL_Log("assets: no plugin opens %s (and it isn't text)", rel);
        return;
    }
    plugin_doc *d = plugins_open(e->plugins, path);
    if (!d) { SDL_Log("assets: no plugin opens %s", rel); return; }
    e->docs[e->ndocs] = d;
    e->doc_tab = e->ndocs++;
    rfiles_add(e, path);
    e->edit_doc = true;                   // (a tab of the Edit panel, beside the code's)
    e->show[P_CODE] = true;
    front_panel(e, "Code");
}

// a text file: one of the usual names (.txt .ini .lua .json .md .csv .cfg .log .xml .yml .toml .glsl .frag .vert...), or
// none of its first 4 KB a NUL nor much that isn't printable or UTF-8
static bool text_file(const char *path) {
    static const char *const exts[] = { "txt", "ini", "lua", "json", "json5", "md", "csv", "tsv", "cfg", "conf", "log", "xml", "yml", "yaml",
        "toml", "glsl", "frag", "vert", "comp", "hlsl", "msl", "c", "h", "c2", "cpp", "hpp", "js", "ts", "py", "sh", "bat", "cmake", "mk", "html", "css" };
    const char *dot = strrchr(path, '.'), *slash = strrchr(path, '/');
    if (dot && (!slash || dot > slash))
        for (size_t i = 0; i < SDL_arraysize(exts); i++) if (!SDL_strcasecmp(dot + 1, exts[i])) return true;
    SDL_IOStream *f = SDL_IOFromFile(path, "rb");
    if (!f) return false;
    unsigned char b[4096];
    size_t n = SDL_ReadIO(f, b, sizeof b);
    SDL_CloseIO(f);
    if (!n) return true;                  // (empty: text)
    size_t odd = 0;
    for (size_t i = 0; i < n; i++) {
        if (!b[i]) return false;
        if (b[i] < 32 && b[i] != '\n' && b[i] != '\r' && b[i] != '\t' && b[i] != 12) odd++;
    }
    return odd * 50 < n;
}

static void close_doc(editor *e, int i) {
    if (plugins_doc_dirty(e->docs[i])) SDL_Log("assets: %s closed with unsaved changes (dropped)", plugins_doc_path(e->docs[i]));
    plugins_close(e->docs[i]);
    memmove(&e->docs[i], &e->docs[i + 1], sizeof e->docs[0] * (e->ndocs - i - 1));
    e->ndocs--;
    if (e->doc_tab >= e->ndocs) e->doc_tab = e->ndocs - 1;
    if (e->doc_tab < 0) e->doc_tab = 0;
    if (!e->ndocs) e->edit_doc = false;
}

// a file dropped on the game view: a node that shows it, there (an undo step)
static void place_asset(editor *e, const char *path, float mx, float my, rd_target game) {
    const char *dot = strrchr(path, '.'), *slash = strrchr(path, '/');
    if (!dot || !e->w) return;
    char stem[128];
    SDL_snprintf(stem, sizeof stem, "%.*s", (int)(dot - (slash ? slash + 1 : path)), slash ? slash + 1 : path);
    for (char *c = stem; *c; c++) if (!SDL_isalnum((unsigned char)*c) && *c != '_' && *c != '-') *c = '_';
    bool image = !SDL_strcasecmp(dot, ".png") || !SDL_strcasecmp(dot, ".jpg") || !SDL_strcasecmp(dot, ".jpeg") || !SDL_strcasecmp(dot, ".bmp");
    bool mesh = !SDL_strcasecmp(dot, ".obj") || !SDL_strcasecmp(dot, ".glb") || !SDL_strcasecmp(dot, ".gltf") || !SDL_strcasecmp(dot, ".fbx"), effect = !SDL_strcasecmp(dot, ".pfx");
    if (!image && !mesh && !effect) {
        if (!SDL_strcasecmp(dot, ".sfx") || !SDL_strcasecmp(dot, ".wav")) SDL_Log("assets: a sound isn't a node: a system plays it, rp_sound(w, \"%s\", 1)", stem);
        else SDL_Log("assets: %s: no node shows that kind of file", path);
        return;
    }
    int tw = 0, th = 0;
    e->rd->target_size(e->rd, game, &tw, &th);
    float px = (mx - e->view.x) * e->scale, py = (my - e->view.y) * e->scale;
    draw2d_view dv = editor_view(e);
    node_h parent = world_at(e->w, "/objects");
    if (!parent.idx) parent = world_root(e->w);
    char json[1400];
    if (mesh) {                           // a mesh: in the 3D view under the mouse (else the first), at what it looks at
        float at[3];
        node_h cam = draw2d_ground(e->w, &dv, tw, th, px, py, at);
        if (!cam.idx) { SDL_Log("assets: a mesh goes in a 3D view (a camera3d node): drop it on one"); return; }
        parent = cam;
        for (int i = 0; i < 3; i++) at[i] = SDL_roundf(at[i] * 10) / 10;
        SDL_snprintf(json, sizeof json, "{ transform3d: { x: %g, y: %g, z: %g }, mesh: { value: \"%s\" } }", at[0] + 0.0f, at[1] + 0.0f, at[2] + 0.0f, path);
    } else {
        float x, y;
        draw2d_to_world(e->w, &dv, tw, th, px, py, &x, &y);
        x = SDL_roundf(x); y = SDL_roundf(y);
        if (image) SDL_snprintf(json, sizeof json, "{ transform: { x: %g, y: %g }, image: { value: \"%s\" } }", x, y, path);
        else SDL_snprintf(json, sizeof json, "{ transform: { x: %g, y: %g }, particles: \"%s\" }", x, y, path);
    }
    char name[160], ppath[900], full[1100];
    world_path(e->w, parent, ppath, sizeof ppath);
    for (int k = 1; k < 1000; k++) {      // (a free name: ship, ship2...)
        if (k == 1) SDL_strlcpy(name, stem, sizeof name); else SDL_snprintf(name, sizeof name, "%s%d", stem, k);
        if (!world_child(e->w, parent, name, false).idx) break;
    }
    SDL_snprintf(full, sizeof full, "%s%s%s", ppath, strcmp(ppath, "/") ? "/" : "", name);
    value v;
    char err[256];
    if (!value_parse(json, &v, err, sizeof err)) { SDL_Log("assets: %s", err); return; }
    edit_done(e);
    char label[96];
    SDL_snprintf(label, sizeof label, "place %s", name);
    world_commit(e->w, label);            // (a step begins: what follows is in it)
    node_h n = world_spawn(e->w, full);
    for (int i = 0; i < v.count; i++) {
        int k = world_kind(e->w, v.keys[i], true);
        if (k < 0 || !world_from_value(e->w, n, k, &v.items[i], err, sizeof err)) SDL_Log("assets: %s: %s", v.keys[i], err);
    }
    value_free(&v);
    e->sel = n;
    SDL_Log("assets: %s placed: %s", path, full);
}

static void panel_assets(editor *e) {
    if (!e->w) return;
    if (!e->browser) e->browser = browser_new();
    ui2d_ctx *u = host_begin(e);
    float vw = 0, vh = 0;
    host_rect(e, &vw, &vh);
    ux *x = e->ux_assets;
    ux_theme_follow(e, x);
    float pad = ux_get_theme(x)->pad;
    ux_begin(x, u, (ui2d_rect){ pad, pad, vw - 2 * pad, vh - pad }, SDL_GetTicks() / 1000.0);
    browser_io io = { e->rd, e->assets, e->plugins, world_dir(e->w), e->loose[0] ? e->loose : NULL, x, e->style_path };
    browser_panel(e->browser, &io, &e->bout);
    ux_end(x);
    host_end(e);
    if (e->bout.open[0]) open_asset(e, e->bout.open);
    if (e->bout.world[0]) want_world(e, e->bout.world);   // (a world's folder double-clicked: it opens)
    if (e->bout.thumb_again[0]) {         // (right-click > Regenerate thumbnail: that game played, its picture taken at 3 s)
        e->thumb_again = true; e->thumb_done = false;
        bool here = e->w && !e->loose[0] && thumbs_same(world_dir(e->w), e->bout.thumb_again);
        if (!here) want_world(e, e->bout.thumb_again);   // (it opens, and starts: editor_autoplay_on)
        else if (e->play != PLAY_RUNNING) editor_play(e, PLAY_RUNNING);
    }
}

static const char *code_lang_of(const char *file) {   // C and its kin coloured as C; JSON; the rest as text
    const char *ext = strrchr(file, '.');
    static const char *const c_like[] = { ".c", ".h", ".c2", ".cpp", ".hpp", ".glsl", ".frag", ".vert", ".comp", ".hlsl", ".msl", ".js", ".ts" };
    if (ext && (!strcmp(ext, ".json5") || !strcmp(ext, ".json"))) return "json";
    for (size_t i = 0; ext && i < SDL_arraysize(c_like); i++) if (!SDL_strcasecmp(ext, c_like[i])) return "c";
    return "text";
}
static void beside_open(editor *e, const char *path) {   // a text file in the Beside panel (its own caret, undo, save)
    if (e->bs_dirty && strcmp(path, e->bs_file)) { SDL_Log("beside: %s has unsaved changes: save or close it first", e->bs_file); e->show[P_ASSET] = true; front_panel(e, "Asset"); return; }
    size_t n = 0;
    char *t = SDL_LoadFile(path, &n);
    if (!t) { SDL_Log("beside: can't read %s", path); return; }
    if (!e->bs_buf) e->bs_buf = calloc(1, CODE_CAP);
    if (n >= CODE_CAP) n = CODE_CAP - 1;
    size_t k = 0;
    for (size_t i = 0; i < n; i++) if (t[i] != '\r') e->bs_buf[k++] = t[i];   // (its CRs dropped: they come back if it had them? no: LF, as the Edit panel)
    e->bs_buf[k] = 0;
    SDL_free(t);
    SDL_strlcpy(e->bs_file, path, sizeof e->bs_file);
    e->bs_saved = text_hash(e->bs_buf); e->bs_dirty = false;
    if (!e->bs_ed) e->bs_ed = ux_code_new(); else ux_code_forget(e->bs_ed);
    e->show[P_ASSET] = true;
    front_panel(e, "Asset");
}
static void beside_save(editor *e) {
    if (!e->bs_file[0] || !e->bs_dirty) return;
    if (e->bs_ed && !engine_file(e, e->bs_file)) ux_code_tidy(e->bs_ed, true);
    if (!SDL_SaveFile(e->bs_file, e->bs_buf, strlen(e->bs_buf))) { SDL_Log("beside: %s: %s", e->bs_file, SDL_GetError()); return; }
    e->bs_saved = text_hash(e->bs_buf); e->bs_dirty = false;
    SDL_Log("beside: %s saved", e->bs_file);
}
static void panel_beside(editor *e) {
    ux *x = e->ux_as;
    ui2d_rect a;
    ux_host_begin(e, x, "beside_ux", &a);
    const ux_theme *th = ux_get_theme(x);
    if (!e->bs_file[0]) { ux_paragraph(x, "Open a text file beside the Edit panel: right-click its tab there, Open beside.", UX_REGULAR, 0, UX_TEXT3); ux_host_end(e, x); return; }
    ui2d_rect bar = { a.x, a.y, a.w, th->row };
    const char *name = strrchr(e->bs_file, '/');
    ui2d_rect cr = ux_cut(&bar, 1, th->row, 2);
    if (ux_icon_button(x, cr, "bs_close", UX_ICON_X, UX_TEXT3)) { if (e->bs_dirty) SDL_Log("beside: %s has unsaved changes: save it first (or close it again to drop them)", e->bs_file); if (!e->bs_dirty || e->bs_gen++) { e->bs_file[0] = 0; e->bs_dirty = false; e->bs_gen = 0; e->show[P_ASSET] = false; } ux_host_end(e, x); return; }
    ui2d_rect sr = ux_cut(&bar, 1, ux_button_w(x, UX_ICON_SAVE, "Save"), 6);
    if (ux_button_in(x, sr, "bs_save", UX_ICON_SAVE, "Save", UX_TEXT, false, e->bs_dirty)) beside_save(e);
    char label[300];
    SDL_snprintf(label, sizeof label, "%s%s", e->bs_dirty ? "\xe2\x80\xa2 " : "", name ? name + 1 : e->bs_file);
    ux_text_in(x, bar, label, UX_MEDIUM, th->text, th->c[UX_TEXT], -1);
    ux_tip(x, bar, "bs_path", e->bs_file);
    float y = a.y + th->row + 4;
    ui2d_rect er = { a.x - th->pad, y, a.w + 2 * th->pad, a.y + a.h + th->pad * 0.75f - y };
    ux_code_opts o = { .lang = code_lang_of(e->bs_file), .read_only = engine_file(e, e->bs_file) };
    ux_code_result r = ux_code_show(x, e->bs_ed, er, e->bs_buf, CODE_CAP, &o);
    if (r.changed) e->bs_dirty = text_hash(e->bs_buf) != e->bs_saved;
    e->bs_focused = r.focused;
    if (r.focused) { e->code_res = r; e->code_res_ok = true; e->code_res_ed = e->bs_ed; SDL_strlcpy(e->code_res_file, e->bs_file, sizeof e->code_res_file); }
    ux_host_end(e, x);
}



// ---- the editor, as systems hear it (Replay's on_editor, w:point_at): its events to the systems, its state, a part pointed at
static const char *editor__info(void *ud, const char *what) {
    editor *e = ud;
    static char out[1100];
    out[0] = 0;
    if (!strcmp(what, "state")) return e->play == PLAY_RUNNING ? "playing" : e->play == PLAY_PAUSED ? "paused" : "stopped";
    if (!strcmp(what, "selected") && e->w && e->sel.idx && world_alive(e->w, e->sel)) world_path(e->w, e->sel, out, sizeof out);
    if (!strcmp(what, "file")) SDL_strlcpy(out, e->code_file, sizeof out);
    if (!strcmp(what, "line")) SDL_snprintf(out, sizeof out, "%d", e->code_file[0] ? e->code_line : 0);
    if (!strcmp(what, "text")) return e->code_file[0] && e->code_buf ? e->code_buf : "";
    return out;
}
static void editor__tell(editor *e, const char *what, const char *data) { if (e->code) code_editor(e->code, what, data); }
static void editor__hear(editor *e) {     // (once a frame: what changed, told)
    if (!e->code) return;
    code_editor_info(editor__info, e);
    if (e->tut_code != e->code) {         // (a world opened: told how it starts)
        e->tut_code = e->code; code_point_clear();
        e->tut_play = e->play; e->tut_sel = e->sel; e->tut_line = e->code_line; e->tut_ver = e->code_version;
        SDL_strlcpy(e->tut_file, e->code_file, sizeof e->tut_file);
        e->tut_now = e->tl ? tl_now(e->tl) : 0;
        editor__tell(e, "start", e->play == PLAY_STOPPED ? "stopped" : "playing");
    }
    int compiles = 0;                     // (a system compiled since: told again how things are: it may be one that hears)
    for (int i = 0; i < code_count(e->code); i++) compiles += code_at(e->code, i)->compiles;
    if (compiles != e->tut_compiles) { e->tut_compiles = compiles; editor__tell(e, "start", e->play == PLAY_STOPPED ? "stopped" : "playing"); }
    if ((int)e->play != e->tut_play) { e->tut_play = e->play; editor__tell(e, editor__info(e, "state"), ""); }
    if (e->sel.idx != e->tut_sel.idx || e->sel.gen != e->tut_sel.gen) { e->tut_sel = e->sel; editor__tell(e, "select", editor__info(e, "selected")); }
    double now = e->tl && e->play != PLAY_STOPPED ? tl_now(e->tl) : 0;
    if (now < e->tut_now && e->play != PLAY_STOPPED) editor__tell(e, "seek", "back");
    e->tut_now = now;
    if (e->code_line != e->tut_line || strcmp(e->code_file, e->tut_file)) {
        e->tut_line = e->code_line; SDL_strlcpy(e->tut_file, e->code_file, sizeof e->tut_file);
        char d[1200];
        SDL_snprintf(d, sizeof d, "{ file: \"%s\", line: %d }", e->code_file, e->code_line);
        for (char *c = d; *c; c++) if (*c == '\\') *c = '/';
        editor__tell(e, "cursor", d);
    }
    if (e->code_version != e->tut_ver) { e->tut_ver = e->code_version; if (e->code_file[0] && e->code_buf) editor__tell(e, "code", e->code_buf); }
}
// the part a system points at: a ring round it, pulsing, and a card beside it (its note: lines; a tab first: dim)
static void editor__point(editor *e, ux *x, float w, float h) {
    char part[32], note[2048];
    if (!code_point(part, sizeof part, note, sizeof note)) return;
    const ux_theme *th = ux_get_theme(x);
    ui2d_ctx *u = e->sh_u;
    int was = ui2d_get_layer(u);
    ui2d_layer(u, 7);
    float t = SDL_GetTicks() / 1000.0f, pulse = 0.5f + 0.5f * SDL_sinf(t * 5);
    ui2d_color ring = { 255, 210, 64, (uint8_t)(140 + 115 * pulse) };
    ui2d_rect r = { w / 2 - 1, h / 2 - 1, 2, 2 };
    bool has = false;
    for (int k = 0; k < PARTS; k++) if (!strcmp(part, part_names[k]) && e->part_on[k]) { r = e->part[k]; has = true; }
    if (has) {
        float g = 3 + 3 * pulse;
        ui2d_rect_stroke(u, (ui2d_rect){ r.x - g, r.y - g, r.w + 2 * g, r.h + 2 * g }, 6, 2.5f, ring);
    }
    const ui2d_font *f = ux_face_font(x, UX_REGULAR, th->text), *fb = ux_face_font(x, UX_MEDIUM, th->text + 2);
    if (!f || !fb) { ui2d_layer(u, was); return; }
    float cw = 300, lh = th->text * 1.45f, pad = 12;   // (the card: its lines wrapped to cw)
    char lines[24][160];
    int nl = 0;
    bool dim[24] = { 0 };
    for (char *p = note; *p && nl < 24; ) {
        char *e2 = strchr(p, '\n');
        char para[1024];
        SDL_snprintf(para, sizeof para, "%.*s", e2 ? (int)(e2 - p) : (int)strlen(p), p);
        p = e2 ? e2 + 1 : p + strlen(p);
        bool d = para[0] == '\t';
        const char *q = d ? para + 1 : para;
        const ui2d_font *ff = nl == 0 ? fb : f;
        char cur[160] = "";
        while (*q && nl < 24) {           // (word by word)
            const char *we = q; while (*we && *we != ' ') we++;
            char try_[320];
            SDL_snprintf(try_, sizeof try_, "%s%s%.*s", cur, cur[0] ? " " : "", (int)(we - q), q);
            if (cur[0] && ui2d_text_size(ff, nl == 0 ? th->text + 2 : th->text, try_, -1).x > cw) { SDL_strlcpy(lines[nl], cur, 160); dim[nl++] = d; cur[0] = 0; continue; }
            SDL_strlcpy(cur, try_, sizeof cur);
            q = we; while (*q == ' ') q++;
        }
        if (nl < 24) { SDL_strlcpy(lines[nl], cur, 160); dim[nl++] = d; }
    }
    float ch = nl * lh + 2 * pad, cx, cy;
    if (!has) { cx = w / 2 - cw / 2 - pad; cy = h / 2 - ch / 2; }
    else if (r.x + r.w + 16 + cw + 2 * pad < w) { cx = r.x + r.w + 16; cy = r.y; }       // (its right, its left, under it, over it)
    else if (r.x - 16 - cw - 2 * pad > 0) { cx = r.x - 16 - cw - 2 * pad; cy = r.y; }
    else { cx = SDL_clamp(r.x, 8, w - cw - 2 * pad - 8); cy = r.y + r.h + 16 < h - ch ? r.y + r.h + 16 : r.y - ch - 16; }
    cy = SDL_clamp(cy, 40, h - ch - 8);
    ui2d_rect card = { cx, cy, cw + 2 * pad, ch };
    ui2d_rect_fill(u, (ui2d_rect){ card.x + 3, card.y + 4, card.w, card.h }, 8, (ui2d_color){ 0, 0, 0, 90 });
    ui2d_rect_fill(u, card, 8, th->c[UX_SURFACE]);
    ui2d_rect_stroke(u, card, 8, 2, ring);
    for (int i = 0; i < nl; i++) {
        ui2d_color c = i == 0 ? (ui2d_color){ 255, 210, 64, 255 } : th->c[dim[i] ? UX_TEXT3 : UX_TEXT];
        ui2d_text(u, i == 0 ? fb : f, (ui2d_vec2){ cx + pad, cy + pad + i * lh + th->text * 0.85f }, i == 0 ? th->text + 2 : th->text, c, lines[i], -1);
    }
    ui2d_layer(u, was);
}

void editor_frame(editor *e, float dt, rd_target game, int *game_w, int *game_h) {
    (void)dt;
    if (!e->plugins) {
        e->plugins = plugins_new_lazy(); plugins_set_world_dir(e->plugins, e->w ? world_dir(e->w) : ""); browser_refresh(e->browser);
        plugins_code_hooks h = { e, hook_text, hook_set, hook_version, hook_unsaved, hook_save };
        plugins_set_code_hooks(&h);
    }
    if (e->restore_session && e->plugins) { e->restore_session = false; session_restore(e); }
    if (e->autoplay && e->w && e->tl) { e->autoplay = false; if (e->play == PLAY_STOPPED) editor_play(e, PLAY_RUNNING); }
    editor__hear(e);
    plugins_set_render(e->rd, e->assets);
    if (SDL_GetTicks() - e->busy > 700 && e->play == PLAY_STOPPED) {   // idle: one waiting system or plugin compiled
        if (!(e->code && code_compile(e->code, 1))) plugins_compile(e->plugins, 1);
    }
    if (plugins_poll(e->plugins)) browser_refresh(e->browser);   // (a plugin's new extensions: the list again)
    char asked[1024];
    if (plugins_take_open(e->plugins, asked, sizeof asked)) open_asset(e, asked);   // (a plugin's ed_open)
    if (e->w && !(e->code && code_stopped(e->code, NULL, 0, NULL)) && SDL_GetTicks() - e->pulled_at > 500) {   // files changed on disk: into the world, live
        e->pulled_at = SDL_GetTicks();
        char what[2048];
        int n = world_pull(e->w, e->play != PLAY_STOPPED, what, sizeof what);
        if (n) SDL_Log("pull: %d file%s changed on disk, in the world now%s:\n%s", n, n == 1 ? "" : "s", e->play != PLAY_STOPPED ? " (playing)" : "", what);
    }
    int asked_line;
    if (plugins_take_goto(e->plugins, asked, sizeof asked, &asked_line)) code_goto(e, asked, asked_line);   // (a plugin's ed_code_goto)
    plugins_set_code_file(e->code_file, e->code_dirty);
    plugins_set_code(e->code);
    if (e->code && e->w && e->bp_loaded != e->code) { e->bp_loaded = e->code; breakpoints_load(e); }   // (a world opened: its breakpoints)
    else if (e->code && e->w && code_break_version(e->code) != e->bp_version) breakpoints_save(e);
    {                                     // stopped at a breakpoint: its line shown (once each stop); F5, F10, F11, Shift+F11
        char sf[1024];
        int sl = 0;
        if (e->code && code_stopped(e->code, sf, sizeof sf, &sl)) {
            if (sl != e->stop_line || strcmp(sf, e->stop_file)) { SDL_strlcpy(e->stop_file, sf, sizeof e->stop_file); e->stop_line = sl; code_goto(e, sf, sl); }
            bool shift = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
            if (ux_key(e->ux_sh, SDLK_F10, false)) code_break_go(e->code, 3);
            if (ux_key(e->ux_sh, SDLK_F11, false)) code_break_go(e->code, shift ? 4 : 2);
        } else e->stop_line = 0;
    }
    if (e->open_later[0] && plugins_count(e->plugins)) {   // (a plugin's file, or a text file in the Code panel)
        open_asset(e, e->open_later);
        e->open_later[0] = 0;
    }
    int ww, wh, pw, ph;
    SDL_GetWindowSize(e->win, &ww, &wh);
    SDL_GetWindowSizeInPixels(e->win, &pw, &ph);
    float k = units(e->win), w = ww / k, h = wh / k;
    float scale = w > 0 ? pw / w : 1;
    e->scale = scale;
    (void)h;
    if (e->after_break && e->code && !code_stopped(e->code, NULL, 0, NULL)) {   // (released from a breakpoint: the tick ended)
        int a = e->after_break;
        e->after_break = 0;
        code_break_hold(e->code);
        if (a < 0) { if (e->play == PLAY_RUNNING) editor_play(e, PLAY_PAUSED); }
        else editor_play(e, (play_state)(a - 1));
    }
    menu_asks(e);
    shell_frame(e, editor__layout, titles, icons, game);   // (the bar, the docked panels, the windows)
    if (e->front_later[0]) { char t[32]; SDL_strlcpy(t, e->front_later, sizeof t); e->front_later[0] = 0; front_panel(e, t); }
    if (e->bout.dropped && e->w && e->play == PLAY_STOPPED) {   // a file let go over the game view: placed there
        ui2d_vec2 m = { e->sh_mx, e->sh_my };
        if (m.x >= e->view.x && m.y >= e->view.y && m.x < e->view.x + e->view.w && m.y < e->view.y + e->view.h)
            place_asset(e, e->bout.dragging, m.x, m.y, game);
    } else if (e->bout.dropped && e->play != PLAY_STOPPED) SDL_Log("assets: stop the game to place things in it");
    update_title(e);
    *game_w = (int)(e->view.w * scale + 0.5f);
    *game_h = (int)(e->view.h * scale + 0.5f);
}


void editor_style(editor *e) { e->style_open = true; }
const char *editor_take_world(editor *e) {
    static char out[1024];
    if (!e->want_world[0]) return NULL;
    SDL_strlcpy(out, e->want_world, sizeof out);
    e->want_world[0] = 0;
    return out;
}
void editor_open_file(editor *e, const char *folder, const char *file) {
    SDL_strlcpy(e->loose, folder, sizeof e->loose);
    if (!e->browser) e->browser = browser_new();
    if (!strcmp(folder, file)) { browser_show(e->browser, ""); front_panel(e, "Assets"); return; }   // (a folder: its top, nothing opened)
    const char *name = strrchr(file, '/');
    browser_show(e->browser, name ? name + 1 : file);
    SDL_strlcpy(e->open_later, file, sizeof e->open_later);
    front_panel(e, "Assets");
}
// the game's picture (thumbs.h): wanted 3 s into a play when it has none (or one was asked for again), once a play
bool editor_thumbs_on = true;             // (false: none taken; tests, shots, headless runs)
bool editor_thumb_wanted(editor *e) {
    if (!editor_thumbs_on || !e->w || e->loose[0] || !e->tl) return false;
    if (e->play == PLAY_STOPPED) { e->thumb_done = false; return false; }   // (played again: looked at again, at 3 s)
    if (e->thumb_done || e->play != PLAY_RUNNING || tl_now(e->tl) * TL_DT < 3) return false;
    e->thumb_done = true;
    if (!e->thumb_again && thumbs_has(e->style_path, world_dir(e->w))) return false;   // (it has one: kept)
    return true;
}
void editor_thumb_take(editor *e, const uint8_t *rgba, int w, int h) {
    e->thumb_again = false;
    if (e->w) thumbs_take(e->style_path, world_dir(e->w), rgba, w, h);
}
bool editor_autoplay_on = true;           // (false: worlds open stopped; --stopped, and the tests)
void editor_set_world(editor *e, world *w) {
    e->w = w; e->sel = w ? world_root(w) : NODE_NONE; e->play = PLAY_STOPPED; edit_done(e);
    if (!w) e->loose[0] = 0;
    if (w && !e->loose[0]) recent_add(e, world_dir(w));   // (a loose file's folder isn't a world)
    if (e->open) memset(e->open, 0, sizeof *e->open * (size_t)e->nopen);   // (the tree's open nodes: this world's)
    if (w) { *open_of(e, world_root(w)) = true; if (!e->loose[0]) front_panel(e, "Viewport"); }   // (its top open; a world's game in front, a folder's files stay)
    e->speed = 2; e->steps = 0;           // (this world's session: as at first, x1)
    e->nmsel = 0; e->msel_for = e->sel_anchor = e->sel; e->tree_filter[0] = 0; e->tdrag = NODE_NONE; e->tdrag_on = false;
    plugins_set_world_dir(e->plugins, w ? world_dir(w) : "");
    browser_refresh(e->browser);
    e->restore_session = w && !e->loose[0];   // (its tabs as kept, next frame)
    e->autoplay = w && !e->loose[0] && editor_autoplay_on;   // (a game opened: it starts, as Replay's did)
}
void editor_set_assets(editor *e, assets *a) { e->assets = a; }
void editor_set_timeline(editor *e, timeline *t) { e->tl = t; e->code = t ? tl_code(t) : NULL; }
node_h editor_selected(editor *e) { return e->sel; }
void editor_browse(editor *e, const char *where) {
    if (!e->browser) e->browser = browser_new();
    browser_show(e->browser, where);
    front_panel(e, "Assets");
    const char *slash = strrchr(where, '/'), *dot = strrchr(where, '.');
    if (e->w && dot && (!slash || dot > slash)) SDL_snprintf(e->open_later, sizeof e->open_later, "%s/assets/%s", world_dir(e->w), where);   // (a file: opened too)
}
void editor_select(editor *e, const char *path) { if (e->w) { node_h n = world_at(e->w, path); if (n.idx) select_node(e, n); } }

editor *editor_create(rd_backend *rd, SDL_Window *win) {
    editor *e = calloc(1, sizeof *e);
    if (!e) return NULL;
    e->giz_axis = -1;
    e->g2_part = -1;
    e->rd = rd; e->win = win;
    edit_done(e);
    for (int i = 0; i < NPANELS; i++) e->show[i] = true;
    e->code_buf = calloc(1, CODE_CAP);
    e->ctabs[0].buf = e->code_buf;        // (the Code panel's first tab: empty)
    e->nctabs = 1;
    ux_log_init(&e->con_log, 1024, 128 * 1024);
    e->con_view.no_bar = e->con_view.no_icons = true;
    e->speed = 2;                         // x1
    ux_log_init(&e->log, 8192, 1024 * 1024);
    e->log_view.timestamps = true;
    SDL_GetLogOutputFunction(&prev_log, &prev_log_user);
    SDL_SetLogOutputFunction(log_hook, e);
    {                                     // (the system's light or dark, until a saved style says)
        style st;
        style_defaults(&st, SDL_GetSystemTheme() != SDL_SYSTEM_THEME_LIGHT, 0);
        style_set(&st);
    }
    SDL_StartTextInput(win);              // (typed text for our fields and menus' filters, always)
    e->ux = ux_new(ux_font, NULL);
    e->ux_tree = ux_new(ux_font, NULL);
    e->ux_assets = ux_new(ux_font, NULL);
    e->ux_lg = ux_new(ux_font, NULL);
    e->ux_con = ux_new(ux_font, NULL);
    e->ux_cd = ux_new(ux_font, NULL);
    e->ux_at = ux_new(ux_font, NULL);
    e->ux_as = ux_new(ux_font, NULL);
    e->ux_sh = ux_new(ux_font, NULL);
    e->ux_vp = ux_new(ux_font, NULL);
    e->sh_u = ui2d_new();
    {                                     // (their ids apart: they draw into the shell's ui2d)
        ux *xs[] = { e->ux, e->ux_tree, e->ux_assets, e->ux_lg, e->ux_con, e->ux_cd, e->ux_at, e->ux_as, e->ux_sh, e->ux_vp };
        static const char *const names[] = { "inspector", "scene", "assets", "log", "console", "code", "asset_tabs", "asset", "shell", "viewport" };
        for (int i = 0; i < 10; i++) ux_set_seed(xs[i], names[i]);
        ux_dock_panel panels[NPANELS];
        for (int i = 0; i < NPANELS; i++) panels[i] = (ux_dock_panel){ titles[i], icons[i], false };
        e->dock = ux_dock_new();
        ux_dock_load(e->dock, editor__layout, panels, NPANELS);
    }
    const char *base = SDL_GetBasePath();
    SDL_snprintf(e->style_path, sizeof e->style_path, "%sreplay.ini", base ? base : "");
    style s;
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(e->style_path, &info)) {   // (before replay.ini: replay2.ini, the same; copied over once)
        char old[1024];
        size_t n = 0;
        SDL_snprintf(old, sizeof old, "%sreplay2.ini", base ? base : "");
        void *text = SDL_LoadFile(old, &n);
        if (text && SDL_SaveFile(e->style_path, text, n)) SDL_Log("style: %s copied to %s (the old one can go)", old, e->style_path);
        SDL_free(text);
    }
    if (style_load(&s, e->style_path, "theme")) { style_set(&s); e->styled = true; SDL_Log("style: %s [theme]", e->style_path); }
    {                                     // the editor's words: editor/strings.csv beside the executable (English without it)
        char sp[1100];
        SDL_snprintf(sp, sizeof sp, "%seditor/strings.csv", base ? base : "");
        if (!strings_load(sp)) strings_load("editor/strings.csv");
        strings_set_lang(style_get()->lang);
    }
    recent_load(e);                       // (the menu's recent worlds: replay.ini's [recent])
    rfiles_load(e);                       // (the Edit panel's recent files: [recent_files])
    layout_load(e);                       // (the panels' layout, if View > Save layout kept one: replay.ini's [layout])
    e->menus = true;
    return e;
}

void editor_destroy(editor *e) {
    if (!e) return;
    SDL_SetLogOutputFunction(prev_log, prev_log_user);
    for (int i = 0; i < e->ndocs; i++) plugins_close(e->docs[i]);
    plugins_free(e->plugins);
    browser_free(e->browser);
    ux_free(e->ux);
    ux_free(e->ux_tree);
    ux_free(e->ux_assets);
    ux_free(e->ux_lg);
    ux_free(e->ux_con);
    ux_free(e->ux_cd);
    ux_free(e->ux_at);
    ux_free(e->ux_as);
    ux_free(e->ux_sh);
    ux_free(e->ux_vp);
    ux_dock_free(e->dock);
    ui2d_free(e->sh_u);
    for (int i = 0; i < 16; i++) ux_code_free(e->codeeds[i].c);
    ux_log_free(&e->log);
    ux_log_free(&e->con_log);
    free(e->open);
    code_tab_store(e);
    for (int k = 0; k < e->nctabs; k++) free(e->ctabs[k].buf);   // (the shown one's too: code_buf is one of them)
    free(e);
}
#undef EDITOR__BAR
