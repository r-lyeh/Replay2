// tilemap.h: tile maps (Replay's plugins/tilemap map.lua): a grid of cells in layers, each cell a tile of a tileset
// picture (or none). The file, `<name>.tmap` (JSON5):
//
//     { tileset: "tiles.png", tile: 16, w: 32, h: 20,           // tileset: beside the map, or "/assets/..."
//       auto: { shore: { first: 64, n: 47 }, ... },               // auto-tile kinds (optional)
//       layers: [{ name: "ground", visible: true, z: 0,
//                  rows: ["0001..02", ...] },                     // two hex digits a cell, ".." none (digits: 4 too)
//                { name: "props", kind: "decals", z: 2,           // pictures placed freely (no grid), drawn in their order:
//                  decals: [{ tile: 37, x: 40.5, y: 20, deg: 15, scale: 1, flip: true },   // a tile, its middle at x, y
//                           { image: "rock.png", x: 96, y: 64 }] }],                       // or a picture beside the map
//       areas: [{ name: "spawn", x: 16, y: 32, w: 48, h: 32, props: { team: 1 } },         // named places (the map's pixels):
//               { name: "pond", points: [x1, y1, x2, y2, ...] }],                          // rectangles, polygons
//       paths: [{ name: "patrol", points: [x1, y1, ...], closed: false }] }                // and curves through points
//
// A tile's index counts the tileset's tiles from its top left, a row at a time. Layers draw by z (then their
// order). A node draws it with the `tilemap` component ({ value: "/assets/level.tmap", layer: "" }: every layer,
// or the one named), its top left at the node. Auto-tiles ("blob" sets of 47: inner corners too; or 16, the
// older 4-neighbour sets): a cell of a kind picks its tile from which neighbours are of the same kind.
#pragma once
#include <stdbool.h>
#include "value.h"

enum { TMAP_MAX = 512, TMAP_LAYERS = 16, TMAP_AUTOS = 8, TMAP_NONE = -1, TMAP_OUT = -2 };
typedef struct tmap_decal { int tile; char image[128]; float x, y, deg, scale; bool flip; } tmap_decal;   // (image: "" none, its tile)
typedef struct tmap_layer { char name[64]; bool visible; int z; bool has_z; int *cells; bool decals; tmap_decal *d; int nd; } tmap_layer;   // cells: w*h, -1 none
typedef struct tmap_shape { char name[64]; double x, y, w, h; double *pts; int n; bool closed; char props[256]; } tmap_shape;   // an area (n 0: its rectangle; else a polygon) or a path (n points); props: JSON5, "" none
typedef struct tmap_auto { char key[32]; int first, n; } tmap_auto;
typedef struct tmap {
    char tileset[512];
    int tile, w, h;
    tmap_layer layers[TMAP_LAYERS];
    int nlayers;
    tmap_auto autos[TMAP_AUTOS];
    int nautos;
    tmap_shape *areas, *paths;
    int nareas, npaths;
    char comment[512];                    // the // lines it starts with (kept)
} tmap;
typedef struct tmap_stamp { int w, h; int cells[64 * 64]; } tmap_stamp;   // a block of tiles (-1: none)

void tmap_init(tmap *m, int w, int h);    // one layer, "ground", empty
void tmap_free(tmap *m);
bool tmap_load(tmap *m, const char *path, char *err, int errcap);   // (a .tmx: Tiled's, read as one: tmx_load)
bool tmx_load(tmap *m, const char *path, char *err, int errcap);
bool tmap_parse(tmap *m, const char *text, char *err, int errcap);
bool tmap_save(const tmap *m, const char *path);
void tmap_copy(tmap *to, const tmap *from); // (to: freed first, unless zeroed)
int  tmap_get(const tmap *m, int layer, int x, int y);          // a tile, -1 none, -2 outside
bool tmap_set(tmap *m, int layer, int x, int y, int v);          // -> it changed
bool tmap_paint(tmap *m, int layer, int x, int y, const tmap_stamp *s);   // its top left at x, y
bool tmap_rect(tmap *m, int layer, int x0, int y0, int x1, int y1, const tmap_stamp *s);   // (s NULL: erased)
int  tmap_fill(tmap *m, int layer, int x, int y, int v);         // the cells like it, touching -> how many
void tmap_resize(tmap *m, int w, int h);  // (top left kept)
int  tmap_add_layer(tmap *m, const char *name);                   // -> its index, -1: too many
void tmap_remove_layer(tmap *m, int layer);
void tmap_order(const tmap *m, int *out);   // the layers' indices in drawing order (by z, then place)
void tmap_stamp_of(tmap_stamp *s, int a, int b, int cols);       // tiles a..b of a sheet cols wide: a block
// auto-tiles: a layer's cells (in a rectangle; -1s: all) of an auto kind take the tile that fits. -> changed
int  tmap_autotile(tmap *m, int layer, int x0, int y0, int x1, int y1);
const tmap_auto *tmap_auto_of(const tmap *m, int tile);          // its kind, or NULL
void tmap_default_autos(tmap *m);         // the kinds of the bundled tiles.png (plugins/tilemap)
// a game's changes to a map's cells (a node's `tiles` component: { "ground:3,4": 7, ... }, -1 none): a key's
// parts; and the key for a cell
bool tmap_change_of(const char *key, char *layer, int cap, int *x, int *y);
void tmap_change_key(char *out, int cap, const char *layer, int x, int y);
// decals, areas, paths: added (copied) and taken off; a shape's points set
int  tmap_decal_add(tmap *m, int layer, const tmap_decal *d);    // -> its place (-1: not a decals layer)
void tmap_decal_remove(tmap *m, int layer, int i);
int  tmap_decal_at(const tmap *m, int layer, double x, double y, double w, double h);   // the one under a point, the last drawn first (w, h: a picture's size when it isn't a tile's: 0, a tile's); -1
int  tmap_shape_add(tmap *m, bool path, const tmap_shape *s);
void tmap_shape_remove(tmap *m, bool path, int i);
void tmap_shape_points(tmap_shape *s, const double *pts, int n);
bool tmap_shape_has(const tmap_shape *s, double x, double y);    // an area: is that point in it
// a path as a curve (Catmull-Rom through its points, 8 pieces a stretch): its length; the point d along it (closed: round
// and round; open: held at its ends) and the way it goes there (radians)
double tmap_path_length(const tmap_shape *s);
bool tmap_path_at(const tmap_shape *s, double d, double *x, double *y, double *angle);
void tmap_path_point(const tmap_shape *s, int i, double *x, double *y);   // the curve's i-th point (0 .. tmap_path_points - 1)
int  tmap_path_points(const tmap_shape *s);
// the tileset as a file: beside the map, or a world path ("/assets/...")
void tmap_tileset_file(const tmap *m, const char *map_path, char *out, int cap);
// an inline map: a node's `map` component, { tileset: "/assets/tiles.png", tile: 16, rows: ["0001..02", ...] } (a game's,
// made while it plays: a generated level): one layer, "ground", as wide as its longest row. Cached by its contents
// (made again when they change): the map, valid until the next call with other contents
const tmap *tmap_inline(const value *v);
