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
void rp_log(rp_world *w, const char *text);
int  rp_sound(rp_world *w, const char *name, double volume);
int  rp_sound_ex(rp_world *w, const char *name, double volume, double pan, double pitch);
// input (keys by on_key's names, pads' "pad a"...; player 0: any) and actions (config/actions.json5)
bool rp_key_down(rp_world *w, const char *key, int player);
bool rp_key_pressed(rp_world *w, const char *key, int player);
bool rp_key_released(rp_world *w, const char *key, int player);
bool rp_action(rp_world *w, const char *action, int player);
bool rp_pressed(rp_world *w, const char *action, int player);
bool rp_released(rp_world *w, const char *action, int player);
double rp_axis(rp_world *w, const char *minus, const char *plus, int player);
// events and savegames (docs/SYSTEMS.md)
void rp_emit(rp_world *w, const char *name, const char *data);
bool rp_save(rp_world *w, const char *slot, const char *path);
bool rp_load(rp_world *w, const char *slot);
bool rp_saved(rp_world *w, const char *slot);
// debug lines: until the next tick (docs/SYSTEMS.md)
void rp_debug_line(rp_world *w, double x0, double y0, double z0, double x1, double y1, double z1, double r, double g, double b);
void rp_debug_line_over(rp_world *w, double x0, double y0, double z0, double x1, double y1, double z1, double r, double g, double b);
void rp_debug_line2d(rp_world *w, double x0, double y0, double x1, double y1, double r, double g, double b);
bool rp_project3d(rp_world *w, const char *camera, double x, double y, double z, double *sx, double *sy);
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

bool rp_online(rp_world *w);
int rp_peer(rp_world *w);
bool rp_owns(rp_world *w, const char *path);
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
