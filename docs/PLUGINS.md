# Plugins: editor tools in C²

A plugin is a folder of `plugins/` (beside replay2, a folder up, or the current folder) with a `plugin.c2` in it.
The editor compiles it with C² when it starts, and again whenever a file of that folder changes: save it while the
editor runs and the new code takes over at once, open documents and all. A plugin that doesn't compile keeps
running its last code (its errors show above its tabs); one that crashes is stopped, not the editor (its tabs say
where it crashed) until it compiles again.

It sees the editor's own widgets (ux, `editor/ux/ux.h`: the same theme and keys as the editor), ui2d's drawing
(`editor/ui2d/ui2d.h`), the icons (`UX_ICON_*`: `editor/ux/ux_icons.h`, Lucide's), the C library, C²'s runtime, the engine's particle effects (`editor/engine/particles.h`) and a few
functions of the editor's. It defines what it does, all optional:

```c
const char *files(void);                    // the extensions it opens: "pfx" (several: "pfx emitter")
const char *title(void);                    // its name in menus: "Particle editor" (none: its folder's)
const char *category(void);                 // the Plugins menu's submenu it's in: "Graphics" (none: "Other")
void *open(const char *path);               // a file of those -> its document (NULL: can't open it)
bool  tab_ux(ux *x, void *doc, ui2d_rect area);   // draws the document in the Asset panel (editor/ux, below);
                                            //   -> true: unsaved changes
bool  save(void *doc, const char *path);    // Ctrl+S, or Save, in its tab
void  close(void *doc);                     // its tab closed
bool  inspector_ux(ux *x, void *doc);       // what's picked in its tab (a node's settings), in the Inspector
                                            //   -> false: nothing picked
void  goto_line(void *doc, int line);       // (a document made from code) that line's part, in sight; goto_pos(doc, pos): that
                                            //   byte's; int where_pos(doc): the byte of what's picked (-1: nothing). The editor turns
                                            //   a tab between the two views with them
void  doc_menu_ux(ux *x, void *doc);        // its document's items in the Plugins menu while its tab is in view
                                            //   (Replay's P.commands: Play, New seed, Randomize...)
void  menu_ux(ux *x);                       // its items in the editor's Plugins menu, in its submenu:
                                            //   if (ux_menu_item(x, "Pack every atlas", icon)) ...
```

## A tab on our widgets: tab_ux (editor/ux)

A plugin's tab is drawn with ux (DESIGN §52, §53: CUI is gone), the widgets the Inspector, the trees, the Log, Code
and the Asset panel's tabs are made of. `tab_ux(x, doc, area)` draws in `area`
(points); its ids are under the document's path, so two files of a plugin never share a field's state. Layout is a
column of rows (`ux_row`, the properties, groups, `ux_button`, `ux_text`) placed where asked: cut pieces off a
rectangle with `ux_cut(&r, side, size, gap)` (0 left, 1 right, 2 top, 3 bottom), lay rows in one with
`ux_column_begin(x, r)` / `ux_column_end(x)`, and scroll them with `ux_scroll_begin(x, id, r)` / `ux_scroll_end(x)`.
Drawing: `ux_ui2d(x)` and ui2d's functions (rects, lines, circles, images, text), the theme's colours and sizes from
`ux_get_theme(x)`. Every field shows a bar and a revert arrow while it differs from the saved file (the editor
re-bases them when its Save, or Ctrl+S, saves it).

```c
ux_theme *ux_get_theme(ux *x);              // c[UX_TEXT]..., radius, row, gap, pad, text, text_sm
ui2d_rect ux_cut(ui2d_rect *r, int side, float size, float gap);
void ux_column_begin(ux *x, ui2d_rect r); float ux_column_end(ux *x);
void ux_scroll_begin(ux *x, const char *id, ui2d_rect r); void ux_scroll_end(ux *x);
ui2d_rect ux_row(ux *x, float h);           // the next row (0: the theme's height)
void ux_text(ux *x, const char *text, ux_face face, float size, ux_token color);
void ux_text_in(ux *x, ui2d_rect r, const char *text, ux_face face, float size, ui2d_color c, int align);
bool ux_button(ux *x, const char *label);   // a row wide; ux_button_in(x, r, id, icon, label, tint, primary, enabled)
bool ux_group_begin(ux *x, const char *title, bool *open); void ux_group_end(ux *x);   // (folded: no end)
bool ux_prop_float / ux_prop_range(lo, hi) / ux_prop_int / ux_prop_bool / ux_prop_text / ux_prop_color /
     ux_prop_vec / ux_prop_enum (ux *x, const char *label, ...);    // true: changed
bool ux_click(ux *x, ui2d_rect r, const char *id, bool *hover); bool ux_key(ux *x, unsigned key, bool ctrl);
bool ux_mouse_down(const ux *x, int button); ui2d_vec2 ux_mouse(const ux *x);
bool ux_prop_num(ux *x, const char *label, float *v, float lo, float hi, float step);   // CUI's .min .max .step
bool ux_prop_int_in(ux *x, const char *label, int *v, int lo, int hi);
bool ux_check(ux *x, ui2d_rect r, const char *id, const char *label, bool *v);   // ux_check_w: its width
bool ux_enum_in(ux *x, ui2d_rect r, const char *id, const char *const *items, int n, int *at);
bool ux_segmented(ux *x, ui2d_rect r, const char *id, const char *const *items, int n, int *at);   // ux_segmented_w
bool ux_item(ux *x, const char *label, bool selected);   // a list's row; ux_item_note: a note on its right
void ux_separator(ux *x); int ux_mods(const ux *x);   // 1 Ctrl, 2 Shift, 4 Alt
void ux_paragraph(ux *x, const char *text, ux_face face, float size, ux_token color);   // wrapped, rows
void ux_table_begin(ux *x, const char *id, ui2d_rect r, const char *const *titles, int ncols);   // a table
bool ux_table_row(ux *x, _Bool selected);   // the next row: clicked; then a ux_table_cell a column
void ux_table_cell(ux *x, const char *text, ui2d_color c);
void ux_table_reveal(ux *x, int row);   // scrolled to it (its index among the rows drawn)
void ux_table_end(ux *x);
void ux_line_set(ux *x, const char *id, const char *text);   // a ux_line's text
const char *ux_markdown(ux *x, const char *id, const char *text, float size);   // markdown at the cursor: a link clicked
ux_code *ux_code_new(void);   // the code editor (editor/ux/ux_code.h): its own state
ux_code_result ux_code_show(ux *x, ux_code *c, ui2d_rect r, char *buf, int cap, const ux_code_opts *o);
void ux_code_goto(ux_code *c, int line, int column);   void ux_code_forget(ux_code *c);   void ux_code_free(ux_code *c);
void ux_edit_begin(ux *x, uint64_t id, const char *text);   // typing in place: then each frame ux_edit_inline
int  ux_edit_inline(ux *x, uint64_t id, ui2d_rect r, char *buf, int cap);   // 1 applied, -1 dropped, 0 typing
bool ux_editing(const ux *x, uint64_t id);
ux_canvas_io ux_canvas(ux *x, ui2d_rect r, const char *id);   // a preview's mouse: hovered, pressed, down (button),
                                            //   clicked, right_clicked, double_clicked, mouse (from r's corner), delta, wheel
// and ux_input, ux_line, ux_slider, ux_chip, ux_tabs, ux_tip, ux_menu_open / ux_menu_begin / ux_menu_item ...
// ux_menu_label (a dim heading), ux_menu_check (an item ticked), ux_menu_open_at (a menu under something)
// (editor/ux/ux.h has them all, each with what it does)
```

Pictures for ui2d (`ui2d_image(u, id, r, uv, tint)`): the editor makes them, the plugin frees them.

```c
unsigned long long ed_image_load(const char *path, int *w, int *h);   // PNG, JPEG, BMP, TGA, GIF (0: can't)
unsigned long long ed_image_create(int w, int h, const void *rgba);
unsigned long long ed_image_update(unsigned long long id, int w, int h, const void *rgba);   // its pixels anew
void ed_image_free(unsigned long long id);
unsigned long long ed_model_image(const char *path, int w, int h, float yaw, float pitch, float zoom, int clip, double t, int flags);
                                            // ed_model's picture, for ui2d (the editor's: not freed)
```

On it so far: sfxr (the generators, the wave, the sliders as ranges in their groups), particles, flock, pictures,
models, soundgraph (its graph drawn by ui2d_graph straight into the tab), bullets, options and nodegraph. A graph or a preview
of ui2d draws with `ux_ui2d(x)` into its rectangle (no ed_view of its own: the tab is one already).

A document is whatever `open` returns: memory from `malloc` / `calloc` outlives a reload, so a document keeps its
state while the plugin's code changes under it (keep its struct's fields in the same order, or close and open
it again after changing them).

Besides the particles, a plugin gets sfxr (`editor/engine/sfxr.h`: parameters, the seven generators, Randomize, Mutate,
render, .sfx and .wav files) and sounds (`audio_samples(mono, n, rate, volume, pan, pitch)`, `audio_playing`,
`audio_stop`, `audio_ready`: `editor/engine/audio.h`) and atlases (`editor/engine/atlas.h`: load, save, pack, the sheet's PNG,
a cut atlas's segments, `atlas_add_frame`, `atlas_remove_frame`, `atlas_pack_all`). Memory the engine allocates
(`sfxr_render`'s samples, a packed sheet, an atlas's frames) is freed with `ed_free`, not `free`, and grown by the
engine only (`atlas_add_frame`), never with `realloc`: a plugin's `malloc`, `realloc` and `free` are its own
arena's.

The editor's functions:

```c
void ed_log(const char *text);              // the Log, as "<plugin>: text"
const char *ed_world_dir(void);             // the world's folder
double ed_now(void);                        // seconds (a clock for previews)
double ed_file_time(const char *path);      // when a file last changed (seconds; 0: no such file)
void ed_open(const char *path);             // a file opened in the Asset panel ("/assets/x.png", or a full path)
void ed_open_url(const char *url);          // a web page, in the browser
char *ed_read_file(const char *path, int *len);           // a file, NUL-terminated (ed_free it; NULL: can't)
bool ed_write_file(const char *path, const void *data, int len);   // written whole (a copy, then renamed over it)
double ed_num(const value *obj, const char *key, double def);       // a JSON5 object's fields (editor/engine/value.h:
const char *ed_str(const value *obj, const char *key, const char *def);   //  value_parse, value_write, value_get,
bool ed_bool(const value *obj, const char *key, bool def);          //  value_set, value_push, value_free...)
void ed_free(void *p);                      // frees the engine's memory (sfxr_render's samples)

// a model (.obj .glb .gltf .fbx .vox) drawn by the engine: ed_model_image (above) its picture, orbit (degrees), zoom
// (1: fits), clip (-1: none) at t seconds; flags: 1 edges
int ed_model_clips(const char *path);       // its animation clips
const char *ed_model_clip(const char *path, int i);      // a clip's name
double ed_model_length(const char *path, int i);         // a clip's seconds
int ed_model_events(const char *path, int clip, double *t, char *names, int max);   // the events at its times (names: 48 chars each)
bool ed_model_event_set(const char *path, int clip, double t, const char *name, bool put);   // one put there, or the nearest so named taken off (<model>@events.json5)
const char *ed_model_about(const char *path);            // "N vertices, N triangles, N joints, ..."
int ed_model_joints(float *xy, int *parent, int max);    // the last ed_model's joints, in its texture's pixels

// drawing in a tab: ux_ui2d(x) and ui2d (editor/ui2d/ui2d.h): what's out of sight costs nothing
const ui2d_font *ed_view_font(int px);      // Inter at that size (sharp at the screen's DPI)
// ...ui2d's own: ui2d_clip_rect, ui2d_push_transform, ui2d_push_clip / ui2d_visible (skip what's out of view),
// ui2d_rect_fill, ui2d_line, ui2d_bezier, ui2d_text, ui2d_interact (hovered, pressed, clicked, dragging), ui2d_mouse...

// a game's options menu (editor/engine/options.h), the same one a game shows: opt_menu_new, opt_menu_set (its
// JSON5 text), opt_menu_key / opt_menu_mouse / opt_menu_update, opt_menu_draw (into a view), opt_menu_events
// a node graph in a view (editor/ui2d/ui2d_graph.h): declare nodes (pins, lines of text) and links each frame;
// it pans, zooms, picks, drags and wires, and says what changed (plugins/soundgraph uses it)
ui2d_graph *ui2d_graph_new(void);           // (and ui2d_graph_free)
void ui2d_graph_begin(ui2d_graph *g, ui2d_ctx *u, ui2d_rect area, ui2d_graph_view *view, const ui2d_font *font, const ui2d_graph_style *style);
bool ui2d_graph_node_begin(ui2d_graph *g, unsigned long long id, float *x, float *y, const char *title, float width);
void ui2d_graph_input(ui2d_graph *g, int pin, const char *name, int type);   // ui2d_graph_output, ui2d_graph_text
void ui2d_graph_node_end(ui2d_graph *g);
void ui2d_graph_link(ui2d_graph *g, int id, int from_pin, int to_pin);
void ui2d_graph_end(ui2d_graph *g);         // then: ui2d_graph_link_created / _link_removed / _node_deleted / _context
void ui2d_layer(ui2d_ctx *u, int n);        // 0..3: what's drawn in a higher layer is over a lower one's
void ui2d_graph_flow(ui2d_graph *g, int in_pin, int out_pin);   // flow pins on a node's header (after node_begin)
void ui2d_graph_frame(ui2d_graph *g, ui2d_rect r, const char *title, ui2d_color c);   // a box behind nodes
bool ui2d_graph_node_opened(ui2d_graph *g, unsigned long long *node);   // a node double-clicked
void ed_code_goto(const char *path, int line);  // the Code panel shows that line (a system's file)
value *value_insert(value *list, int at, value item);    // (and value_take, value_del: a list's and an object's)
```

The Assets panel shows the world's `assets/` folder; a file a plugin opens shows the plugin's name (list view), and
a double-click (or Enter) opens it in the Asset panel (a tab a document). A plugin's `templates/` folder holds files for the panel's New
menu (and the Plugins menu's New and New from...: New takes the one named as its kind or the plugin, else the first):
chosen, one is copied into `assets/` (a number added to its name if taken) and opened. Its other files there (a
picture a template uses, its license) aren't templates: they're copied beside the new file when not there yet.
Samples are templates too (plugins/materials' `templates/sample.material` and its `sample.png`).

A plugin's `README.md` is its About (the Plugins menu: Audio > Sound effects (sfxr) > About). Its menu there, as
Replay's: New, Open..., New from <each template>, Save (its document in view), its own items (`menu_ux`), Source
(plugin.c2 in the Code panel), Reload (compiled again), what it opens, About, Show its folder.

`ed_random()` is a random number, another every launch (the clock's): dice and New seed use it, so they don't repeat
from one launch to the next.

Its menus are the editor's (ux_menu_open / ux_menu_begin: typed to filter, the keys, submenus): a graph's right click
too (plugins/nodegraph, materials, soundgraph). A property can have tools between its label and its field and a
tooltip on its label: `if (ux_prop_tool(x, UX_ICON_DICES, "New seed")) ...; ux_prop_tip(x, "The same seed, the same
hills"); ux_prop_int_in(x, "Seed", &seed, 0, 9999);`.

Names C²'s runtime already has can't be a plugin's (`doc`, for one: the compile error says so).

The plugins that come with it: `plugins/particles` is an example: `.pfx` effects, a live preview (drag the emitter, right-click to centre it,
space to pause), their settings, Replay's presets, and `templates/effect.pfx`. `plugins/sfxr` is another: `.sfx`
sound effects, the seven generators, Randomize and Mutate, the wave drawn, the 22 sliders in their groups, playing
again when a slider is let go, Export .wav.
`plugins/pictures` is the texture viewer: a picture (`.png`, `.jpg`, `.bmp`, `.tga`) to look at, zoom and pan,
on a checkerboard, shown again when its file changes. `plugins/atlas` is the atlas packer: an `.atlas` packs the
pictures beside it (`sources`: files, folders, `*.png`) into `<name>.atlas.png` (MaxRects; padding, the most size,
power-of-two sides), packed again at once on any change, a picture changed on disk too; untick one to leave it out;
Ctrl+S writes the sheet and the frames; its menu item packs every atlas of the world. A cut atlas (the parts of one
picture, `games/LCD`) finds segments, takes a part dragged on the picture, renames and deletes them.
`plugins/models` is the model viewer: `.obj`, `.glb`, `.gltf`, `.fbx`, `.vox` drawn by the engine, playing at once
(turning, its first clip running): drag to turn it, the wheel to zoom, a double-click to reset; Spin, Edges, Bones,
the clip, Play/Pause, its speed and a time slider. Opening a plugin's file starts it: an effect runs, a sound
plays, a model turns and plays.
`plugins/markdown` shows a `.md` rendered (its headings as contents, Find, A- / A+; links to other files open
them; its menu opens the editor's docs). `plugins/hexedit` is the hex editor: any file's bytes (find hex or text,
replace, go to, type over a byte, undo, the value at the cursor). `plugins/levels` holds the level generators:
`.dungeon` (rooms, corridors, walls, doors, torches, clutter; four themes) and `.terrain` (noise: an island, beaches,
grass, dry land, hills, snow, bushes, flowers), their map made again on every change and written as a `.tmap` beside
them (Write map, Ctrl+S), the same maps as Replay's. `plugins/flock` flies boids (editor/engine/flock.h): five kinds,
a goal under the mouse, a predator, rocks, every setting live. `plugins/localization` edits `.loc` (CSV) as a table: a
key a row, a language a column, missing and too-long texts marked, plurals, languages added and removed.
`plugins/dialog` edits `.dialog` conversations: the text, a chart of its lines, and Play, which talks it through as a
game would. `plugins/spriteanim` is the sprite animator: `.anim` sheets, their animations and frames (drag them on
the sheet), anchors, pauses, jumps, events and hitboxes, with a preview playing it.
`plugins/soundgraph` makes sound effects as node graphs (editor/engine/soundgraph.h: oscillators, noise,
envelopes, slides, LFOs, filters, echo, reverb, chorus, flanger, phaser, compressor, distortion, bitcrush, vocoder, a
sound file, Paulstretch), rendered and played on every change, exported as a .wav. `plugins/bullets` edits bullet
patterns, ships, waves and a boss (editor/engine/bullets.h), previewing a pattern or the whole stage.
`plugins/options` edits a game's options menu (`.options`, editor/engine/options.h): tabs, sections and items
(on / off, lists, sliders, text, key bindings, buttons, pages: a submenu), with the menu as the game draws it in the
middle, to try with the mouse and the keys (it's the first plugin drawing with `ed_view`).
`plugins/soundgraph` draws its graph with `ui2d_graph` in a view: right click on the background to add a node there.
`plugins/nodegraph` shows C and C² code as a graph (`cg_build`, editor/engine/codegraph.h: one node per statement,
the flow, the variables' wires, laid out); the Code panel's Graph button opens its system there, and
`ed_code_goto(path, line)` shows a line in the Code panel (`ed_code_file()`: the file it shows; `ed_code_dirty()`:
it has unsaved edits). A code file's text as the Code panel holds it: `ed_code_text(path, &len)` (unsaved edits
included; not open there: the file's; ed_free it), `ed_code_set(path, text)` (into the Code panel, opened if needed:
unsaved, marked there), `ed_code_version(path)` (changes with its text), `ed_code_unsaved(path)`, `ed_code_save(path)`
(the plugin's own save: the Code panel's). The rule (DESIGN §51): a plugin writes files only from `save()`, when the
user saves. Edits are the text's: `cg_replace`, `cg_delete`, `cg_swap`, `cg_insert_after`, `cg_insert_first`, `cg_move_after`, `cg_tag_line` (annotations)
return the new text (ed_free it), changed only where the statement is. Breakpoints: `ed_break_toggle(path, line)`,
`ed_break_has`, `ed_stopped(path, &line)`. `#include "vector.h"` (editor/engine): a growable array (vec_push...).
`replay --plugins` compiles every plugin and prints how each went: the quickest check while writing one.
`plugins/tilemap` is the tile map editor: `.tmap` maps (editor/engine/tilemap.h; Tiled's `.tmx` read), Paint, Rect, Fill, Erase and Pick,
layers, auto-tiles, a tileset of its own (tiles.png, CC0) and `templates/map.tmap`.
