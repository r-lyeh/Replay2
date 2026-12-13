// landscape.h: a landscape, a height field over an area (Replay's runtime/landscape.lua, the same numbers): its base
// made by rules (the generator: hills or flat; a seed, a height, a scale, detail, ridges, a sea level), then edited
// by hand with brushes (sculpt, smooth, flatten, erase: back to the generator's). Coloured by height and slope
// (low to high ground, rock where steep, snow up high). plugins/landscape edits .landscape files with it.
//
// A .landscape file (JSON5; every field optional):
//   w, d        the area, in meters (x across, z deep), centred on the node
//   cells       the grid: that many cells along the longer side (8..256); points every w / cells meters
//   base        { kind: "hills" | "flat", seed, height (m: its highest), scale (m: its hills' size), octaves (1..8),
//               ridges (0..1: sharp crests), sea (0..1: below that share of its height, flat) }
//   edits       the brushes' work over the base: a row of the grid a string, centimeters up (+) or down (-),
//               "0*40" for 40 zeros running ("" a row with none). None: the base alone
//   colors      { low, high, rock, snow: [ r, g, b ], rock_slope (0..1: that steep is rock), snow_at (0..1 of the
//               generator's height: above it snow; 1: none) }
#pragma once
#include <stdbool.h>

enum { LAND_MAX_CELLS = 256 };
enum { LAND_FLAT, LAND_HILLS };
enum { LAND_SCULPT = 1, LAND_SMOOTH, LAND_FLATTEN, LAND_ERASE };

typedef struct land_settings {
    double w, d;
    int cells;
    int kind, seed, octaves;              // (the generator)
    double height, scale, ridges, sea;
    unsigned char low[3], high[3], rock[3], snow[3];
    double rock_slope, snow_at;
} land_settings;

typedef struct land land;                 // the height field built from settings, with the edits on it

void land_defaults(land_settings *s);     // Replay's (hills, 64 x 64 m, 64 cells)
void land_check(land_settings *s);        // numbers in range
land *land_new(void);
void land_free(land *);
// a .landscape's text -> its settings and the land built from them, its edits on (false: err says why; s and L as before)
bool land_parse(land_settings *s, land *L, const char *json5, char *err, int errcap);
char *land_write(const land_settings *s, const land *L);   // -> a .landscape's text (free it with free)
void land_build(land *L, const land_settings *s);           // built again from the settings: its edits kept (stretched
                                                            // over a grid of another size)
void land_clear_edits(land *L, const land_settings *s);     // the generator's alone
void land_recolor(land *L, const land_settings *s);         // the colours changed
void land_info(const land *L, int *nx, int *nz, double *top, int *edited);   // its grid (points), its highest, points moved
void land_size(const land *L, double *w, double *d);       // its area (m)
// a grid point (i across, j deep, from 0): its place (centred on the area), its normal, its colour
void land_point(const land *L, int i, int j, float p[3], float n[3], unsigned char rgb[3]);
double land_height_at(const land *L, double x, double z);   // bilinear; outside: the nearest edge's
bool land_ray(const land *L, const double o[3], const double dir[3], double far, double hit[3]);
// a dab: mode LAND_*, at x, z; strength 0..1 (sculpt: < 0 lowers); rate: how much sculpting raises (m, radius * 0.1);
// target: where flatten brings it. -> how many points changed
int land_brush(land *L, const land_settings *s, int mode, double x, double z, double radius, double strength, double rate, double target);

// the land in 3D, drawn into rgba (w x h), seen from a camera round a point: cam = { yaw, pitch, distance, at x, y, z }
// (radians, meters). Lit, coloured as a game draws it, a sky behind
void land_render(const land *L, unsigned char *rgba, int w, int h, const float cam[6]);
bool land_project(const float cam[6], int w, int h, const double p[3], float *sx, float *sy);   // false: behind
bool land_ground_at(const land *L, const float cam[6], int w, int h, float sx, float sy, double hit[3]);   // false: the sky

// a picture drawn on the CPU, for other things on the ground (editor/engine/foliage.c): begun (a sky, a z-buffer),
// the ground, triangles (lit by their facing, both sides), ended (the z-buffer freed)
typedef struct land_view { unsigned char *rgba; float *z; int w, h; double eye[3], f[3], r[3], u[3], t, asp; } land_view;
bool land_view_begin(land_view *v, unsigned char *rgba, int w, int h, const float cam[6]);
void land_view_ground(land_view *v, const land *L);
void land_view_tri(land_view *v, const double a[3], const double b[3], const double c[3], const float rgb[3]);
void land_view_end(land_view *v);

