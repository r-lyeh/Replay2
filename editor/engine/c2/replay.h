// replay.h: Replay²'s API for systems written in plain C (a system.c, compiled by C² as C): `#include "replay.h"`.
// The same functions as replay.c2 (read it for what they do), without the typed views (rp_get needs C²'s
// reflection: write the system in C² for those).
#pragma once
#include <stdbool.h>

typedef struct rp_world rp_world;
typedef struct rp_node rp_node;

rp_node *rp_node_at(rp_world *w, const char *path);
rp_node *rp_spawn(rp_world *w, const char *path, const char *components);
void rp_remove(rp_world *w, const char *path);
int rp_query(rp_world *w, const char *components, rp_node **out, int max);
int rp_select(rp_world *w, const char *pattern, rp_node **out, int max);
int rp_children(rp_world *w, rp_node *n, rp_node **out, int max);
bool rp_player(rp_world *w, int player);
double rp_time(rp_world *w);
// the computer's clock: seconds since 1970; a time as local hour, minute, second, day, month, year (out[0..5]). Not
// the game's clock (rp_time): for savegames and the time away, never for rules (a replay would differ)
double rp_wall_time(rp_world *w);
bool rp_wall_date(rp_world *w, double t, int *out);
void rp_log(rp_world *w, const char *text);
int  rp_sound(rp_world *w, const char *name, double volume);
int  rp_sound_ex(rp_world *w, const char *name, double volume, double pan, double pitch);
bool rp_music(rp_world *w, const char *name, double volume);
void rp_volume(rp_world *w, const char *bus, double volume);
// input (keys by on_key's names, pads' "pad a"...; player 0: any) and actions (config/actions.json5)
bool rp_key_down(rp_world *w, const char *key, int player);
bool rp_mouse(rp_world *w, int player, double *x, double *y);
bool rp_key_pressed(rp_world *w, const char *key, int player);
bool rp_key_released(rp_world *w, const char *key, int player);
bool rp_action(rp_world *w, const char *action, int player);
bool rp_pressed(rp_world *w, const char *action, int player);
bool rp_released(rp_world *w, const char *action, int player);
double rp_axis(rp_world *w, const char *minus, const char *plus, int player);
// keys rebound by the player: rp_bind(w, "jump", "k", 1): that key for the action, in place of its keyboard and mouse
// ones ("pad x": in place of its pad ones); NULL: the game's own again. Kept on this machine (.saves/), each player's
// theirs, in the world (/input/p1's binds: replays and online games have them). rp_bound: the action's keys as they are
// for that player, 0 on (NULL: no more): "press K to jump"
bool rp_bind(rp_world *w, const char *action, const char *key, int player);
const char *rp_bound(rp_world *w, const char *action, int i, int player);
// events and savegames (docs/SYSTEMS.md)
void rp_emit(rp_world *w, const char *name, const char *data);
bool rp_save(rp_world *w, const char *slot, const char *path);
bool rp_load(rp_world *w, const char *slot);
bool rp_saved(rp_world *w, const char *slot);
// the save taken away (false: none); the saves' names, 0 on (NULL: no more)
bool rp_unsave(rp_world *w, const char *slot);
const char *rp_slot(rp_world *w, int i);
// debug lines: until the next tick (docs/SYSTEMS.md)
void rp_debug_line(rp_world *w, double x0, double y0, double z0, double x1, double y1, double z1, double r, double g, double b);
void rp_debug_line_over(rp_world *w, double x0, double y0, double z0, double x1, double y1, double z1, double r, double g, double b);
void rp_debug_line2d(rp_world *w, double x0, double y0, double x1, double y1, double r, double g, double b);
bool rp_project3d(rp_world *w, const char *camera, double x, double y, double z, double *sx, double *sy);
double rp_land_height(rp_world *w, const char *name, double x, double z);
int rp_flock(rp_node *n, const char *file, const char *preset, double dt, const char *opts);
// dialogs (a .dialog of assets/: the dialog plugin's; read again when it changes): a talk run on a node's field, its
// state there ({ at, shown, pick, start, known: { topic: true }, emote, done }: it saves and rewinds). begin: a talk
// (where the last one said the next starts); update: typed out, cps letters a second (-> typing); advance: the button
// (all of a line being typed, or the next line, a choice's: the field's `pick`, 1-based) -> false: the talk ended;
// text: what's shown so far; choices: how many to pick from (-1 none), choice i's text (0-based)
void rp_dialog_begin(const char *file, rp_node *n, const char *field);
bool rp_dialog_update(const char *file, rp_node *n, const char *field, double dt, double cps);
bool rp_dialog_advance(const char *file, rp_node *n, const char *field);
bool rp_dialog_typing(const char *file, rp_node *n, const char *field);
const char *rp_dialog_text(const char *file, rp_node *n, const char *field);
int rp_dialog_choices(const char *file, rp_node *n, const char *field);
const char *rp_dialog_choice(const char *file, rp_node *n, const char *field, int i);
// a way over a map (A*, 8 ways, no corners cut, straightened): from x0, y0 to x1, y1 (the world's points) round the
// tiles of the layers named ("walls decor"). out: x, y pairs, the goal last. -> how many points (0: no way)
int rp_map_path(rp_node *map, const char *layers, double x0, double y0, double x1, double y1, double *out, int max);
// an options menu in the game (a node's `options` component: its file, assets/<name>.options, the options plugin's):
// drawn at the node while open. rp_options: a tick of it (the keys and the mouse while open; slider buses, key
// bindings, the language applied) -> how many events, in the node's options.events ("button:restart", "apply",
// "change:<id>", "open", "close"); its applied values in options.values.<id>, options.open whether it's open
int  rp_options(rp_world *w, rp_node *n, double dt);
void rp_options_open(rp_node *n, bool open);
bool rp_options_is_open(rp_node *n);
// the game's texts in its language (assets/strings.loc, the localization plugin's; /config's language): vars JSON5,
// { name: "Hopper", n: 3 }: {name} its value, n a plural (key|one, key|other)
const char *rp_tr(rp_world *w, const char *key, const char *vars);
// the editor (Replay's on_editor): a system's `void on_editor(rp_world *w, const char *what, const char *data)` hears
// it, playing or not: "playing", "paused", "stopped", "select" (the path), "seek" ("back"), "cursor" ({ file, line }),
// "code" (the Edit panel's text), "start" (stopped / playing). rp_editor: "state", "selected", "file", "line", "text"
// ("": no editor). rp_point_at: the editor points at a part ("play", "game", "tree", "props", "timeline", "code"; ""
// none), a card beside it (its note: lines; a line starting with a tab: dim). rp_memo: a value (JSON5) kept while the
// editor runs, through Stop and reloads, never on disk ("" forgets it); rp_memo_get: it ("": none)
const char *rp_editor(rp_world *w, const char *what);
void rp_point_at(rp_world *w, const char *part, const char *note);
void rp_memo(rp_world *w, const char *key, const char *json5);
const char *rp_memo_get(rp_world *w, const char *key);
// a game's own component kind, typed (Replay²: world_register): its fields from text, "player:i32=1 up:str=w
// speed:f32=300 hp:f64 owner:node tint:rgba=#ff8000ff on:bool=true" (f32 f64 i32 i64 bool str rgba node). Its
// components (files already loaded: values) move to those fields; the inspector shows them typed; compiled again
// with the same fields: nothing happens. The same from data: config/kinds.json5 { paddle: "player:i32=1 ..." }
bool rp_component(rp_world *w, const char *name, const char *fields);
// a field's value copied to another node's field (rp_copy(level, "level.ground", map, "map.rows"): a level's rows into
// the map that draws it). A node's `map` is an inline tile map: { tileset: "/assets/tiles.png", tile: 16, rows: [...] }
// (drawn as a tilemap's layer; rp_tile, rp_map_* read it too)
bool rp_copy(rp_node *from, const char *from_field, rp_node *to, const char *to_field);
// a level generated into a node's field: "terrain" (seed, w, h, scale, octaves, island, water, beach, hills, snow, dry,
// trees, flowers, shores) or "dungeon" (seed, w, h, rooms, room_min, room_max, loops, theme: stone cave crypt wood,
// torches, clutter, doors, auto_walls); settings JSON5 -> { w, h, tile, layers: [{ name: "ground", rows }, { name:
// "decor", rows }], rooms: [{ x, y, w, h, cx, cy }] (a dungeon's) }: the tilemap plugin's tiles.png
bool rp_generate(rp_world *w, const char *kind, const char *settings, rp_node *n, const char *field);
// a node's level of detail as last drawn (/config's lod = { distances: [6, 14, 28], cull: 60, debug: false }): 0 near,
// 1.. simpler copies, past the last one culled (not drawn)
int rp_lod(rp_world *w, rp_node *n);
// a node playing a .anim (the sprite animator's: its `anim` is { file: "/assets/slime.anim", play: "idle" }): another
// animation, from its first frame; whether it ended; its frame's i-th hitbox where it is in the game (false: no more)
void rp_anim_play(rp_node *n, const char *name);
bool rp_anim_done(rp_node *n);
bool rp_anim_hit(rp_node *n, int i, double *x0, double *y0, double *x1, double *y1);
// bullet-hell stages (a .bullets of assets/: the bullets plugin's), played on a node, kept in its `stage` (rewinds,
// replays). rp_stage: a new one (seed > 0) or its next step toward the target (tx, ty): what happened (1 a wave,
// 2 the boss came, 4 a phase, 8 beaten, 16 done). Ships: out[0..5] id, x, y, size, hp, hit; the boss: out[0..8] x, y,
// hp, max, size, t, hit, phase, in. rp_stage_hurt: a ship's (i; -1 the boss) hp and flash, hp <= 0: gone.
// rp_stage_look: the bullets drawn by another node's `bullets` (min: the least size)
int  rp_stage(rp_node *n, const char *file, long long seed, double dt, double tx, double ty);
int  rp_stage_ships(rp_node *n);
bool rp_stage_ship(rp_node *n, int i, double *out);
void rp_stage_hurt(rp_node *n, int i, double hp, double hit);
bool rp_stage_boss(rp_node *n, double *out);
int  rp_stage_info(rp_node *n, const char *file, int *wave, int *nwaves, int *nships, bool *boss);
void rp_stage_field(const char *file, double *w, double *h);
bool rp_stage_hit(rp_node *n, const char *file, double x, double y, double r);
void rp_stage_clear(rp_node *n, double fade);
int  rp_stage_look(rp_node *n, const char *file, rp_node *into, double min, double scale);
// an animated mesh's clips (docs/SYSTEMS.md)
int rp_clips(rp_node *n);
const char *rp_clip(rp_node *n, int i);
double rp_clip_length(rp_node *n, const char *clip);
int rp_joints(rp_node *n);
int rp_joint(rp_node *n, int i, double *x, double *y, double *z);
// tile maps: a node with a tilemap component (docs/SYSTEMS.md)
int  rp_tile(rp_node *map, const char *layer, int x, int y);
void rp_set_tile(rp_node *map, const char *layer, int x, int y, int tile);
bool rp_map_size(rp_node *map, int *cells_w, int *cells_h, int *tile);
bool rp_map_cell(rp_node *map, double x, double y, int *cx, int *cy);
void rp_map_point(rp_node *map, int cx, int cy, double *x, double *y);
bool rp_map_solid(rp_node *map, const char *layer, double x, double y, double hw, double hh);
int  rp_map_move(rp_node *map, const char *layer, double *x, double *y, double hw, double hh, double dx, double dy);

// its named areas (rectangles, polygons) and paths (curves), drawn in the tilemap editor; points in the world (docs/SYSTEMS.md)
bool rp_map_area(rp_node *map, const char *name, double *x, double *y, double *w, double *h);   // the rectangle round it; false: none so named
bool rp_map_in(rp_node *map, const char *name, double x, double y);      // is the point in an area of that name ("": any)
const char *rp_map_area_at(rp_node *map, double x, double y, int nth);   // the nth area (0..) the point is in: its name, "" no more
double rp_map_prop(rp_node *map, const char *name, const char *prop, double def);   // a number (or true: 1) of an area's or a path's props
const char *rp_map_prop_str(rp_node *map, const char *name, const char *prop, const char *def);
double rp_map_route_length(rp_node *map, const char *path);               // (0: no such path)
bool rp_map_route(rp_node *map, const char *path, double along, double *x, double *y, double *angle);   // that far along it, and the way it goes (radians)

bool rp_online(rp_world *w);
int rp_peer(rp_world *w);
bool rp_owns(rp_world *w, const char *path);
bool rp_replaying(rp_world *w);
void rp_interest(rp_world *w, int player, const char *path, bool yes);
double rp_net_now(rp_world *w);
rp_node *rp_as_seen(rp_world *w, const char *path, double t, const char *ours);

const char *rp_path(rp_node *n);
const char *rp_name(rp_node *n);
bool rp_has(rp_node *n, const char *field);
double rp_num(rp_node *n, const char *field);
long long rp_int(rp_node *n, const char *field);
bool rp_bool(rp_node *n, const char *field);
const char *rp_str(rp_node *n, const char *field);
int rp_count(rp_node *n, const char *field);
void rp_set_num(rp_node *n, const char *field, double v);
void rp_set_int(rp_node *n, const char *field, long long v);
void rp_set_bool(rp_node *n, const char *field, bool v);
void rp_set_str(rp_node *n, const char *field, const char *v);
void rp_unset(rp_node *n, const char *field);
void rp_set_json(rp_node *n, const char *field, const char *json5);
const char *rp_key(rp_node *n, const char *field, int i);
