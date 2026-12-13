// foliage.h: foliage scattered over an area (grass, flowers, bushes, rocks, trees: Replay's runtime/foliage.lua and its
// C kernel, the same copies to the bit): a .foliage's settings -> where each copy goes. plugins/foliage edits them.
//
// A .foliage (JSON5; every field optional):
//   seed        the same seed, the same scatter
//   w, d        the area, in meters (x across, z deep), centred on the node; y: its height
//   ground      a landscape it grows on (a .landscape's name: editor/engine/landscape.h): each copy at its height there
//   layers      one a kind of thing scattered, each:
//     name, mesh  what it's called; what's drawn: "grass" (a tuft), "tree", "pine", "bush" (plants made by rules),
//                 "cube", "sphere", "plane", or a model's name
//     variants    1..8: grass and the plants: that many of the kind mixed ("tree", "tree:2"...)
//     size        [x, y, z]: the mesh's size before the random scale; density: copies a square meter
//     scale       [min, max]: each copy's size, at random; yaw: turned round y at random; tilt: degrees off upright
//     sink        meters into the ground; color [r, g, b] 0..255 and shade 0..1 (each copy darker or lighter)
//     cluster     0..1 (0 even, 1 in clumps: noise's peaks), clump: the clumps' size (m); spacing: no two nearer (m)
//     max         at most that many copies of the layer; wind 0..1; fade: whole up to that far (m; 0: never)
//     mask        where it grows (painted): rows of digits '0'..'9' (none..all), a square grid over the area
//     points      copies put by hand, besides the scatter: [x, z, yaw, scale]...
//     align       on a landscape: 0..1 leaning with the slope; slope [min, max] degrees; altitude [min, max] m
#pragma once
#include <stdbool.h>
#include "landscape.h"

enum { FOL_LAYERS = 16, FOL_MAX = 50000, FOL_MASK = 32, FOL_PARTS = 32 };
enum { FOL_GRASS, FOL_FLOWERS, FOL_BUSHES, FOL_ROCKS, FOL_TREES, FOL_PINES, FOL_KINDS };   // (layers to add)
enum { FOL_MEADOW, FOL_FOREST, FOL_ROCKY, FOL_SAMPLES };                                  // (samples to start from)

typedef struct fol_layer {
    char name[64], mesh[256];
    double size[3], density, scale[2];
    bool yaw;
    double tilt, sink, color[3], shade, cluster, clump, spacing;
    int max;
    double wind, fade;
    int variants;
    double align, slope[2];
    bool has_alt;
    double alt[2];
    int mn;                               // the mask: mn x mn digits '0'..'9' (NULL: everywhere)
    char *mask;
    int npts;                             // copies put by hand: x, z, yaw, scale each
    double *pts;
} fol_layer;

typedef struct fol_settings {
    int seed;
    double w, d, y;
    char ground[256];                     // ("": flat)
    int nlayers;
    fol_layer layers[FOL_LAYERS];
} fol_settings;

typedef struct fol_items fol_items;       // where each copy goes

fol_settings *fol_new(void);              // Replay's default: one layer of grass over 20 x 20 m
void fol_free(fol_settings *s);
void fol_check(fol_settings *s);          // numbers in range
bool fol_parse(fol_settings *s, const char *json5, char *err, int errcap);   // (false: s as before)
char *fol_write(const fol_settings *s);   // -> a .foliage's text (free it with free)
void fol_sample(fol_settings *s, int which);          // FOL_MEADOW...
int  fol_add_layer(fol_settings *s, int kind);        // FOL_GRASS... -> its index (-1: full)
void fol_remove_layer(fol_settings *s, int i);
void fol_swap_layers(fol_settings *s, int i, int j);
const char *fol_kind_name(int kind);

fol_items *fol_items_new(void);
void fol_items_free(fol_items *it);
int  fol_generate(const fol_settings *s, const land *ground, fol_items *it);   // -> how many copies (ground: NULL flat)
int  fol_count(const fol_items *it, int layer);       // a layer's copies (-1: all)

// the brush, on a layer: copies put round x, z up to density a m² (strength 0..1 of the way there a dab; yaw:
// theirs, below -100 at random as the layer says), taken away, or where the scatter grows painted (amount -1..1)
int  fol_paint_points(fol_settings *s, int li, double x, double z, double r, double density, double strength, double yaw, unsigned *rng);
int  fol_erase_points(fol_settings *s, int li, double x, double z, double r, double strength, unsigned *rng);
void fol_clear_points(fol_settings *s, int li);
void fol_paint_mask(fol_settings *s, int li, double x, double z, double r, double amount);
void fol_set_mask(fol_settings *s, int li, int all);  // 1: everywhere (no mask), 0: nowhere

// its copies as triangles in the area's space (9 floats each, a colour each 0..255): -> how many (out NULL: just
// count them). A game draws a .foliage as one mesh of these (meshes.c)
// aux (NULL: not wanted): 2 floats a vertex: how far it sways in the wind (m: its layer's wind, higher up more), and
// its layer's "whole up to" (m; 0: never fades)
int  fol_triangles(const fol_settings *s, const fol_items *it, float *pos, unsigned char *rgb, float *aux, int cap);

// drawn on the CPU (land_view: landscape.h): the ground (the landscape, or a flat field), the copies on it
void fol_render(const fol_settings *s, const fol_items *it, const land *ground, unsigned char *rgba, int w, int h, const float cam[6]);
bool fol_ground_at(const fol_settings *s, const land *ground, const float cam[6], int w, int h, float sx, float sy, double hit[3]);
// a built-in plant's triangles ("tree", "pine", "bush", "grass"; ":2" its variant): 9 floats each, a colour each. -> how many
int fol_plant(const char *name, float (*pos)[9], float (*col)[3], int cap);
