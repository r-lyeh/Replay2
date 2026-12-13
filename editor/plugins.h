// plugins.h: editor plugins (docs/DESIGN.md §9.3, §20): a folder of plugins/ (beside the executable, a folder
// up, or here) with a plugin.c2 in it, compiled by C² (a C² instance each, with memory of its own) and compiled
// again when a file of its folder changes, while the editor runs. It sees our widgets (ux: editor/ux/ux.h, its icons
// UX_ICON_*: editor/ux/ux_icons.h, ui2d's drawing: editor/ui2d/ui2d.h), the engine's particles (editor/engine/particles.h), sfxr (editor/engine/sfxr.h), atlases (editor/engine/atlas.h), the sounds of
// editor/engine/audio.h (audio_samples, audio_playing, audio_stop, audio_ready) and the ed_* functions below, and defines
// what it does (all optional):
//     const char *files(void)                       the extensions it opens: "pfx" ("pfx emitter": several)
//     void *open(const char *path)                  a file of those: its document (NULL: can't). Its memory
//                                                   outlives a reload: keep a document's state there
//     bool  tab_ux(ux *x, void *doc, ui2d_rect area)   draws it, a tab of the Edit panel. -> true: unsaved changes
//     bool  inspector_ux(ux *x, void *doc)            (optional) what's picked in it, in the Inspector panel. -> false: nothing
//     void  doc_menu_ux(ux *x, void *doc)             (optional) its document's items in the Plugins menu while it's in view
//     void  goto_line(void *doc, int line)            (optional) a line of its file: its part in sight (Go to graph)
//     bool  save(void *doc, const char *path)       Ctrl+S (or Save) in its tab
//     void  close(void *doc)                        its tab closed
//     void  menu_ux(ux *x)                          its items in the editor's Plugins menu, under its name:
//                                                   ux_menu_item(x, "Pack all atlases", icon) ... chosen: true
// The editor's functions:
//     void  ed_log(const char *text)                to the Log, as "<plugin>: text"
//     const char *ed_world_dir(void)                the world's folder
//     double ed_now(void)                           seconds (a clock for previews)
//     const char *ed_plugin_dir(void)               the plugin's own folder (its files: a tileset to copy)
//     bool  ed_copy_file(const char *from, const char *to)
//     double ed_file_time(const char *path)         when it last changed (seconds; 0: no such file)
//     void  ed_open(const char *path)               a file opened in the Asset panel ("/assets/x.png", a path
//                                                   under assets/, or a full one)
//     void  ed_open_url(const char *url)            a web page, in the browser
//     char *ed_read_file(const char *path, int *len)   a file, NUL-terminated (ed_free it; NULL: can't)
//     bool  ed_write_file(const char *path, const void *data, int len)   written whole (a copy, then renamed)
//     double ed_num(obj, key, def), const char *ed_str(obj, key, def), bool ed_bool(obj, key, def)
//                                                   a JSON5 object's fields (value.h: value_parse, value_write, ...)
//     void  ed_free(void *p)                        frees what the engine malloc'd (sfxr_render's samples)
// A crash in a plugin stops that plugin (its tabs say so) until it compiles again; the editor goes on.
#pragma once
#include "render/rd.h"
#include "engine/assets.h"
#include "engine/code.h"
#include "ui2d/ui2d.h"
#include "ux/ux.h"
#include <stdbool.h>

typedef struct plugins plugins;
typedef struct plugin_doc plugin_doc;

typedef enum { PLUG_OK, PLUG_ERROR, PLUG_CRASHED, PLUG_WAITING } plug_state;   // WAITING: found, not compiled yet
typedef struct plugin_info {
    char name[64];
    char dir[1024];
    plug_state state;
    bool loaded;                          // has code (a failed compile keeps the last that compiled)
    char files[128];                      // what files() said
    char title[64];                       // what title() says: its name in menus ("Sound effects (sfxr)"; none: its folder's)
    char category[32];                    // what category() says: the Plugins menu's submenu ("Audio"; none: "Other")
    char message[2048];                   // the compile errors, or the crash
    int compiles;
    double compile_ms;
} plugin_info;

// the renderer and assets a plugin's model preview draws with (ed_model: plugins/models)
void plugins_set_render(rd_backend *rd, assets *a);
void plugins_set_keep(const char *ini);    // where ed_keep writes what plugins remember about files (replay.ini)
plugins *plugins_new(void);               // the plugins found, compiled
// the editor's: found, and what they open read from their text, but compiled when needed (a file of theirs opened,
// or plugins_compile: the editor compiles one a frame while nobody's busy)
plugins *plugins_new_lazy(void);
int  plugins_compile(plugins *, int max); // up to max waiting ones compiled (-1: all). -> how many
int  plugins_pending(plugins *);
void plugins_free(plugins *);
int  plugins_poll(plugins *);             // changed plugins compiled again (every 250 ms at most). -> how many
void plugins_set_world_dir(plugins *, const char *dir);
const char *plugins_dir(plugins *);       // "" when none was found
int  plugins_count(plugins *);
const plugin_info *plugins_at(plugins *, int i);

// documents: a file opened by the plugin that takes its extension
int  plugins_claim(plugins *, const char *path);          // the plugin that opens it (-1: none)
plugin_doc *plugins_open(plugins *, const char *path);   // NULL: none takes it, or open() said no (logged)
// a plugin's tab on ux (editor/ux), when it has tab_ux(ux *x, void *doc, ui2d_rect area): the editor hosts it (its
// leaf of the dock, its ux, the theme), plugins_tab_ux draws it in area (-> unsaved). plugins_doc_ux: true when that's how it's drawn
bool plugins_doc_ux(plugin_doc *d);
bool plugins_tab_ux(plugin_doc *d, ux *x, ui2d_rect area);
bool plugins_inspector_ux(plugin_doc *d, ux *x);
void plugins_goto_pos(plugin_doc *d, int pos);     // its goto_pos(void *doc, int pos), if it has one: what stands at that byte of the text, in sight (else its line: goto_line)
int  plugins_where_pos(plugin_doc *d);             // its where_pos(void *doc): the byte of the text what's picked starts at (-1: nothing, or it has none)
void plugins_goto_line(plugin_doc *d, int line);   // its goto_line(void *doc, int line), if it has one (the node graph: the node there, in sight)   // its inspector_ux(ux *x, void *doc), if it has one: what's picked, in the Inspector (false: nothing drawn)
bool plugins_save(plugin_doc *);
void plugins_close(plugin_doc *);
const char *plugins_doc_path(plugin_doc *);
bool plugins_has_menu(plugins *, int i);                  // it has menu_ux() (and runs)
void plugins_shell_dpi(float dpi);                         // the editor's shell's pixels a point (its fonts baked so)
void plugins_menu(plugins *, int i, ux *x);              // its items (menu_ux), in the Plugins menu
bool plugins_has_doc_menu(plugin_doc *d);                 // it has doc_menu_ux(ux *x, void *doc)
void plugins_doc_menu(plugin_doc *d, ux *x);              // its document's items, in the Plugins menu while it's in view
void plugins_reload(plugins *, int i);                    // compiled again (Plugins > its menu > Reload)
bool plugins_take_open(plugins *, char *out, size_t cap); // a file a plugin asked to open (ed_open), once
bool plugins_take_goto(plugins *, char *file, size_t cap, int *line);   // a line of code a plugin asked to show (ed_code_goto), once
void plugins_set_code_file(const char *file, bool dirty);
bool plugins_library_tip(const char *name, char *out, int cap);   // replay.c2's [[export]] function of that name: its declaration, comment, section (a tip)
bool plugins_c2_tip(const char *name, char *out, int cap);   // a C / C² library function's declaration (sqrt), from the compiler
bool plugins_break_from_graph(const char *path, int line);   // a breakpoint set from the node graph (its hit: the graph's tab in front)
void plugins_set_code_pos(int pos);        // (and its byte: ed_code_pos)
void plugins_set_code_line(int line);      // the Code panel's caret line (ed_code_line: the node graph picks the node there)
// a code file's text in the Code panel, for plugins (ed_code_text, ed_code_set...): edits stay there, unsaved, until
// Save (the Code panel's, or the plugin's own: ed_code_save). text: a copy (malloc'd: ed_free) or NULL (not open there).
typedef struct plugins_code_hooks {
    void *user;
    char *(*text)(void *user, const char *path);
    bool (*set)(void *user, const char *path, const char *text);
    int (*version)(void *user, const char *path);
    bool (*unsaved)(void *user, const char *path);
    bool (*save)(void *user, const char *path);
} plugins_code_hooks;
void plugins_set_code_hooks(const plugins_code_hooks *);
float plugins_view_dpi(void);             // the shell's pixels a point
const ui2d_font *plugins_face_font(int face, float size);   // ux_face's: 0 regular, 1 medium, 2 heading, 3 mono, 4 icons
void plugins_set_code(code *c);           // the systems (breakpoints: ed_break_*)   // the file the Code panel shows (ed_code_file), unsaved edits in it
bool plugins_doc_dirty(plugin_doc *);                    // what its last tab_ux() said
