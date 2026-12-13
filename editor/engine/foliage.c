// foliage.c: foliage scattered over an area (foliage.h). Replay's runtime/foliage.lua and its C kernel
// (runtime/kernels/foliage.c): the same random streams, the same noise, the same sums in the same order, so the
// same copies; the brush as the Lua's; drawn on the CPU (landscape.h's land_view) with plants made by rules.
#include "foliage.h"
#include "value.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const double FOL_PI = 3.141592653589793;

// ---- settings ------------------------------------------------------------------------------------------------------

static void fol__layer_defaults(fol_layer *L) {
    memset(L, 0, sizeof *L);
    strcpy(L->name, "grass"); strcpy(L->mesh, "grass");
    L->size[0] = 0.35; L->size[1] = 0.45; L->size[2] = 0.35;
    L->density = 4; L->scale[0] = 0.7; L->scale[1] = 1.3; L->yaw = true; L->tilt = 12; L->sink = 0;
    L->color[0] = 90; L->color[1] = 160; L->color[2] = 70; L->shade = 0.25; L->cluster = 0.3; L->clump = 4;
    L->spacing = 0; L->max = 20000; L->wind = 0; L->fade = 0; L->variants = 1; L->align = 0; L->slope[0] = 0; L->slope[1] = 90;
}
static void fol__layer_free(fol_layer *L) { free(L->mask); free(L->pts); L->mask = NULL; L->pts = NULL; L->mn = L->npts = 0; }

static void fol__clear(fol_settings *s) {
    for (int i = 0; i < s->nlayers; i++) fol__layer_free(&s->layers[i]);
    memset(s, 0, sizeof *s);
    s->seed = 1; s->w = s->d = 20; s->y = 0;
}

fol_settings *fol_new(void) {
    fol_settings *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    fol__clear(s);
    s->nlayers = 1;
    fol__layer_defaults(&s->layers[0]);
    return s;
}
void fol_free(fol_settings *s) { if (!s) return; fol__clear(s); free(s); }

static double fol__num(double v, double lo, double hi) { return v != v ? lo : v < lo ? lo : v > hi ? hi : v; }

void fol_check(fol_settings *s) {
    if (s->seed < 0) s->seed = 0;
    s->w = fol__num(s->w, 0.1, 10000); s->d = fol__num(s->d, 0.1, 10000);
    if (s->nlayers < 0) s->nlayers = 0;
    if (s->nlayers > FOL_LAYERS) s->nlayers = FOL_LAYERS;
    for (int i = 0; i < s->nlayers; i++) {
        fol_layer *L = &s->layers[i];
        for (int k = 0; k < 3; k++) { L->size[k] = fol__num(L->size[k], 0.001, 1000); L->color[k] = fol__num(L->color[k], 0, 255); }
        L->density = fol__num(L->density, 0, 1000);
        L->scale[0] = fol__num(L->scale[0], 0.01, 100); L->scale[1] = fol__num(L->scale[1], 0.01, 100);
        if (L->scale[1] < L->scale[0]) { double t = L->scale[0]; L->scale[0] = L->scale[1]; L->scale[1] = t; }
        L->tilt = fol__num(L->tilt, 0, 90); L->sink = fol__num(L->sink, -100, 100); L->shade = fol__num(L->shade, 0, 1);
        L->cluster = fol__num(L->cluster, 0, 1); L->clump = fol__num(L->clump, 0.1, 1000); L->spacing = fol__num(L->spacing, 0, 1000);
        L->max = L->max < 0 ? 0 : L->max > FOL_MAX ? FOL_MAX : L->max;
        L->wind = fol__num(L->wind, 0, 1); L->fade = fol__num(L->fade, 0, 10000);
        L->variants = L->variants < 1 ? 1 : L->variants > 8 ? 8 : L->variants;
        L->align = fol__num(L->align, 0, 1);
        L->slope[0] = fol__num(L->slope[0], 0, 90); L->slope[1] = fol__num(L->slope[1], 0, 90);
        if (L->slope[1] < L->slope[0]) { double t = L->slope[0]; L->slope[0] = L->slope[1]; L->slope[1] = t; }
        if (!L->mesh[0]) strcpy(L->mesh, "grass");
    }
}

static double fol__get(const value *o, const char *k, double def) { const value *v = value_get(o, k); return v && v->kind == V_NUM ? v->n : def; }
static void fol__vec(const value *o, const char *k, double *out, int n) {
    const value *v = value_get(o, k);
    for (int i = 0; v && v->kind == V_LIST && i < n && i < v->count; i++) if (v->items[i].kind == V_NUM) out[i] = v->items[i].n;
}

static void fol__layer_read(fol_layer *L, const value *l, int i) {
    fol__layer_defaults(L);
    const value *v = value_get(l, "name");
    if (v && v->kind == V_STR) snprintf(L->name, sizeof L->name, "%s", v->s); else snprintf(L->name, sizeof L->name, "layer %d", i + 1);
    v = value_get(l, "mesh");
    if (v && v->kind == V_STR && v->s[0]) snprintf(L->mesh, sizeof L->mesh, "%s", v->s);
    fol__vec(l, "size", L->size, 3);
    L->density = fol__get(l, "density", L->density);
    fol__vec(l, "scale", L->scale, 2);
    v = value_get(l, "yaw");
    if (v && v->kind == V_BOOL) L->yaw = v->b;
    L->tilt = fol__get(l, "tilt", L->tilt); L->sink = fol__get(l, "sink", L->sink);
    fol__vec(l, "color", L->color, 3);
    L->shade = fol__get(l, "shade", L->shade); L->cluster = fol__get(l, "cluster", L->cluster); L->clump = fol__get(l, "clump", L->clump);
    L->spacing = fol__get(l, "spacing", L->spacing); L->max = (int)floor(fol__get(l, "max", L->max));
    L->wind = fol__get(l, "wind", L->wind); L->fade = fol__get(l, "fade", L->fade);
    L->variants = (int)floor(fol__get(l, "variants", L->variants)); L->align = fol__get(l, "align", L->align);
    fol__vec(l, "slope", L->slope, 2);
    v = value_get(l, "altitude");
    if (v && v->kind == V_LIST) { L->has_alt = true; L->alt[0] = -1e5; L->alt[1] = 1e5; fol__vec(l, "altitude", L->alt, 2); }
    v = value_get(l, "mask");                 // (rows of digits, as many as each is long: others '9')
    if (v && v->kind == V_LIST && v->count >= 2) {
        int n = v->count < 256 ? v->count : 256;
        L->mask = malloc((size_t)n * n);
        if (L->mask) {
            L->mn = n;
            for (int r = 0; r < n; r++) {
                const char *row = v->items[r].kind == V_STR ? v->items[r].s : "";
                size_t len = strlen(row);
                for (int c = 0; c < n; c++) {
                    char ch = (size_t)c < len ? row[c] : '9';
                    L->mask[r * n + c] = ch >= '0' && ch <= '9' ? ch : '9';
                }
            }
        }
    }
    v = value_get(l, "points");
    if (v && v->kind == V_LIST && v->count > 0) {
        L->pts = malloc(sizeof(double) * 4 * (size_t)v->count);
        for (int k = 0; L->pts && k < v->count && L->npts < FOL_MAX; k++) {
            const value *q = &v->items[k];
            if (q->kind != V_LIST) continue;
            double p[4] = { 0, 0, 0, 1 };
            for (int j = 0; j < 4 && j < q->count; j++) if (q->items[j].kind == V_NUM) p[j] = q->items[j].n;
            p[0] = fol__num(p[0], -1e5, 1e5); p[1] = fol__num(p[1], -1e5, 1e5); p[3] = fol__num(p[3], 0.01, 100);
            memcpy(L->pts + L->npts * 4, p, sizeof p);
            L->npts++;
        }
    }
}

bool fol_parse(fol_settings *s, const char *json5, char *err, int errcap) {
    value o;
    if (!value_parse(json5, &o, err, (size_t)errcap)) return false;
    if (o.kind != V_OBJ) { value_free(&o); snprintf(err, (size_t)errcap, "not foliage settings (an object)"); return false; }
    fol__clear(s);
    s->seed = (int)floor(fol__get(&o, "seed", 1));
    s->w = fol__get(&o, "w", 20); s->d = fol__get(&o, "d", 20); s->y = fol__get(&o, "y", 0);
    const value *g = value_get(&o, "ground");
    if (g && g->kind == V_STR) snprintf(s->ground, sizeof s->ground, "%s", g->s);
    const value *ls = value_get(&o, "layers");
    if (ls && ls->kind == V_LIST) {
        for (int i = 0; i < ls->count && s->nlayers < FOL_LAYERS; i++)
            if (ls->items[i].kind == V_OBJ) fol__layer_read(&s->layers[s->nlayers++], &ls->items[i], i);
    } else { s->nlayers = 1; fol__layer_defaults(&s->layers[0]); }
    value_free(&o);
    fol_check(s);
    return true;
}

static double fol__r3(double v) { return floor(v * 1000 + 0.5) / 1000; }
static value fol__list(const double *v, int n) { value l = value_list(); for (int i = 0; i < n; i++) value_push(&l, value_num(fol__r3(v[i]))); return l; }

char *fol_write(const fol_settings *s) {
    value o = value_obj(), ls = value_list();
    value_set(&o, "seed", value_num(s->seed));
    value_set(&o, "w", value_num(fol__r3(s->w))); value_set(&o, "d", value_num(fol__r3(s->d))); value_set(&o, "y", value_num(fol__r3(s->y)));
    if (s->ground[0]) value_set(&o, "ground", value_str(s->ground));
    for (int i = 0; i < s->nlayers; i++) {
        const fol_layer *L = &s->layers[i];
        value l = value_obj();
        value_set(&l, "name", value_str(L->name)); value_set(&l, "mesh", value_str(L->mesh));
        if (L->variants > 1) value_set(&l, "variants", value_num(L->variants));
        value_set(&l, "size", fol__list(L->size, 3)); value_set(&l, "density", value_num(fol__r3(L->density)));
        value_set(&l, "scale", fol__list(L->scale, 2)); value_set(&l, "yaw", value_bool(L->yaw));
        value_set(&l, "tilt", value_num(fol__r3(L->tilt))); value_set(&l, "sink", value_num(fol__r3(L->sink)));
        value_set(&l, "color", fol__list(L->color, 3)); value_set(&l, "shade", value_num(fol__r3(L->shade)));
        value_set(&l, "cluster", value_num(fol__r3(L->cluster))); value_set(&l, "clump", value_num(fol__r3(L->clump)));
        value_set(&l, "spacing", value_num(fol__r3(L->spacing))); value_set(&l, "max", value_num(L->max));
        value_set(&l, "wind", value_num(fol__r3(L->wind))); value_set(&l, "fade", value_num(fol__r3(L->fade)));
        if (L->align > 0) value_set(&l, "align", value_num(fol__r3(L->align)));
        if (L->slope[0] > 0 || L->slope[1] < 90) value_set(&l, "slope", fol__list(L->slope, 2));
        if (L->has_alt) value_set(&l, "altitude", fol__list(L->alt, 2));
        if (L->mask) {
            value m = value_list();
            char row[257];
            for (int r = 0; r < L->mn; r++) { memcpy(row, L->mask + r * L->mn, (size_t)L->mn); row[L->mn] = 0; value_push(&m, value_str(row)); }
            value_set(&l, "mask", m);
        }
        if (L->npts) {
            value p = value_list();
            for (int k = 0; k < L->npts; k++) value_push(&p, fol__list(L->pts + k * 4, 4));
            value_set(&l, "points", p);
        }
        value_push(&ls, l);
    }
    value_set(&o, "layers", ls);
    char *body = value_write(&o);
    value_free(&o);
    const char *head = "// foliage (plugins/foliage; editor/engine/foliage.h): what's scattered over an area, a layer a kind\n";
    char *out = malloc(strlen(head) + strlen(body) + 2);
    if (out) { strcpy(out, head); strcat(out, body); strcat(out, "\n"); }
    free(body);
    return out;
}

// layers to add and samples to start from: Replay's
static const char *const FOL_KIND_NAMES[FOL_KINDS] = { "Grass", "Flowers", "Bushes", "Rocks", "Trees", "Pines" };
static const char *const FOL_KIND_TEXT[FOL_KINDS] = {
    "{ name: 'grass', mesh: 'grass', size: [0.35, 0.45, 0.35], density: 6, scale: [0.6, 1.4], tilt: 10, color: [96, 168, 72], shade: 0.3, cluster: 0.35, clump: 3, wind: 0.25, fade: 20 }",
    "{ name: 'flowers', mesh: 'sphere', size: [0.09, 0.09, 0.09], density: 0.5, sink: -0.35, color: [240, 210, 80], shade: 0.15, cluster: 0.55, clump: 2.5 }",
    "{ name: 'bushes', mesh: 'bush', variants: 3, size: [1.1, 0.8, 1.1], density: 0.05, sink: 0.05, color: [220, 235, 215], shade: 0.2, cluster: 0, spacing: 1.5, wind: 0.08 }",
    "{ name: 'rocks', mesh: 'cube', size: [0.5, 0.35, 0.45], density: 0.03, scale: [0.5, 1.6], tilt: 25, sink: 0.1, color: [140, 136, 128], shade: 0.2, cluster: 0, spacing: 2 }",
    "{ name: 'trees', mesh: 'tree', variants: 4, size: [4.5, 6, 4.5], density: 0.01, scale: [0.7, 1.3], tilt: 4, color: [240, 240, 225], shade: 0.15, cluster: 0.4, clump: 8, spacing: 4, wind: 0.04 }",
    "{ name: 'pines', mesh: 'pine', variants: 3, size: [3, 7, 3], density: 0.02, scale: [0.7, 1.4], tilt: 3, color: [235, 240, 235], shade: 0.15, cluster: 0.5, clump: 9, spacing: 2.5, wind: 0.03 }",
};
static const char *const FOL_SAMPLE_TEXT[FOL_SAMPLES] = {
    "{ seed: 11, w: 24, d: 24, y: 0, layers: ["
    "{ name: 'grass', mesh: 'grass', size: [0.35, 0.45, 0.35], density: 9, scale: [0.6, 1.4], yaw: true, tilt: 10, color: [96, 168, 72], shade: 0.3, cluster: 0.35, clump: 3, wind: 0.25, fade: 18 },"
    "{ name: 'flowers', mesh: 'sphere', size: [0.09, 0.09, 0.09], density: 0.5, scale: [0.7, 1.2], sink: -0.35, color: [240, 210, 80], shade: 0.15, cluster: 0.55, clump: 2.5, wind: 0.15, fade: 14 },"
    "{ name: 'bushes', mesh: 'bush', variants: 3, size: [1.1, 0.8, 1.1], density: 0.05, scale: [0.6, 1.3], sink: 0.05, color: [220, 235, 215], shade: 0.2, cluster: 0, spacing: 1.5, wind: 0.08 },"
    "{ name: 'rocks', mesh: 'cube', size: [0.5, 0.35, 0.45], density: 0.03, scale: [0.5, 1.6], tilt: 25, sink: 0.1, color: [140, 136, 128], shade: 0.2, cluster: 0, spacing: 2 } ] }",
    "{ seed: 7, w: 40, d: 40, y: 0, layers: ["
    "{ name: 'grass', mesh: 'grass', size: [0.35, 0.45, 0.35], density: 4, scale: [0.6, 1.4], yaw: true, tilt: 10, color: [104, 160, 70], shade: 0.3, cluster: 0.45, clump: 5, wind: 0.25, fade: 22 },"
    "{ name: 'pines', mesh: 'pine', variants: 3, size: [3, 7, 3], density: 0.02, scale: [0.7, 1.4], tilt: 3, color: [235, 240, 235], shade: 0.15, cluster: 0.5, clump: 9, spacing: 2.5, wind: 0.03 },"
    "{ name: 'trees', mesh: 'tree', variants: 4, size: [4.5, 6, 4.5], density: 0.008, scale: [0.7, 1.3], tilt: 4, color: [240, 240, 225], shade: 0.15, cluster: 0.3, clump: 12, spacing: 4, wind: 0.04 },"
    "{ name: 'bushes', mesh: 'bush', variants: 3, size: [1.3, 1, 1.3], density: 0.06, scale: [0.6, 1.4], sink: 0.05, color: [220, 235, 215], shade: 0.2, cluster: 0.5, clump: 6, spacing: 1.2, wind: 0.08 } ] }",
    "{ seed: 5, w: 16, d: 16, y: 0, layers: ["
    "{ name: 'boulders', mesh: 'cube', size: [1.0, 0.7, 0.9], density: 0.04, scale: [0.6, 1.8], tilt: 30, sink: 0.25, color: [128, 122, 116], shade: 0.2, cluster: 0, spacing: 3 },"
    "{ name: 'pebbles', mesh: 'sphere', size: [0.12, 0.07, 0.1], density: 2, scale: [0.5, 1.5], sink: 0.02, color: [150, 144, 136], shade: 0.25, cluster: 0.4, clump: 2 },"
    "{ name: 'dry grass', mesh: 'grass', size: [0.25, 0.3, 0.25], density: 3, scale: [0.6, 1.2], tilt: 15, color: [170, 160, 90], shade: 0.2, cluster: 0.6, clump: 2, wind: 0.2 } ] }",
};
const char *fol_kind_name(int kind) { return kind >= 0 && kind < FOL_KINDS ? FOL_KIND_NAMES[kind] : ""; }

void fol_sample(fol_settings *s, int which) {
    if (which < 0 || which >= FOL_SAMPLES) return;
    char ground[256], err[100];
    snprintf(ground, sizeof ground, "%s", s->ground);   // (the ground stays)
    fol_parse(s, FOL_SAMPLE_TEXT[which], err, sizeof err);
    snprintf(s->ground, sizeof s->ground, "%s", ground);
}

int fol_add_layer(fol_settings *s, int kind) {
    if (s->nlayers >= FOL_LAYERS || kind < 0 || kind >= FOL_KINDS) return -1;
    value o;
    char err[100];
    if (!value_parse(FOL_KIND_TEXT[kind], &o, err, sizeof err)) return -1;
    int i = s->nlayers++;
    fol__layer_read(&s->layers[i], &o, i);
    value_free(&o);
    fol_check(s);
    return i;
}
void fol_remove_layer(fol_settings *s, int i) {
    if (i < 0 || i >= s->nlayers) return;
    fol__layer_free(&s->layers[i]);
    memmove(s->layers + i, s->layers + i + 1, (size_t)(s->nlayers - i - 1) * sizeof s->layers[0]);
    s->nlayers--;
}
void fol_swap_layers(fol_settings *s, int i, int j) {
    if (i < 0 || j < 0 || i >= s->nlayers || j >= s->nlayers || i == j) return;
    fol_layer t = s->layers[i]; s->layers[i] = s->layers[j]; s->layers[j] = t;
}

// ---- the scatter (Replay's kernel) ---------------------------------------------------------------------------------

enum { FC_X, FC_Y, FC_Z, FC_RY, FC_RX, FC_RZ, FC_SX, FC_SY, FC_SZ, FC_R, FC_G, FC_B, FC_TX, FC_TZ, FC_COUNT };
struct fol_items {
    int n, cap;
    float *c[FC_COUNT];                   // a column each
    int *layer, *part;
    int nparts;
    char meshes[FOL_PARTS][72];           // ("tree", "tree:2"...)
    int per[FOL_LAYERS];
};

fol_items *fol_items_new(void) { return calloc(1, sizeof(fol_items)); }
void fol_items_free(fol_items *it) {
    if (!it) return;
    for (int c = 0; c < FC_COUNT; c++) free(it->c[c]);
    free(it->layer); free(it->part); free(it);
}
int fol_count(const fol_items *it, int layer) { return !it ? 0 : layer < 0 ? it->n : layer < FOL_LAYERS ? it->per[layer] : 0; }
static bool fol__grow(fol_items *it, int need) {
    if (need <= it->cap) return true;
    int cap = it->cap ? it->cap : 1024;
    while (cap < need) cap *= 2;
    for (int c = 0; c < FC_COUNT; c++) { float *p = realloc(it->c[c], sizeof(float) * (size_t)cap); if (!p) return false; it->c[c] = p; }
    int *a = realloc(it->layer, sizeof(int) * (size_t)cap); if (!a) return false; it->layer = a;
    a = realloc(it->part, sizeof(int) * (size_t)cap); if (!a) return false; it->part = a;
    it->cap = cap;
    return true;
}

static int64_t fol__lmod(int64_t a, int64_t m) { int64_t r = a % m; return r < 0 ? r + m : r; }   // (Lua's %)
typedef struct { int64_t x; } fol__rng;              // Park-Miller
static fol__rng fol__rng_of(int64_t seed) { fol__rng r; r.x = fol__lmod(seed, 2147483646) + 1; return r; }
static double fol__rnd(fol__rng *r) { r->x = (r->x * 16807) % 2147483647; return (double)(r->x - 1) / 2147483646.0; }
static double fol__lattice(int64_t seed, int64_t ix, int64_t iy) {
    int64_t h = fol__lmod(fol__lmod(ix, 65536) * 7919 + fol__lmod(iy, 65536) * 104729 + fol__lmod(seed, 100000) * 31 + 1, 2147483647);
    for (int k = 0; k < 3; k++) h = (h * 16807) % 2147483647;
    return (double)h / 2147483647.0;
}
static double fol__noise2(int64_t seed, double x, double y) {
    double fx0 = floor(x), fy0 = floor(y);
    int64_t ix = (int64_t)fx0, iy = (int64_t)fy0;
    double fx = x - fx0, fy = y - fy0;
    fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
    double a = fol__lattice(seed, ix, iy), b = fol__lattice(seed, ix + 1, iy), c = fol__lattice(seed, ix, iy + 1), d = fol__lattice(seed, ix + 1, iy + 1);
    double top = a + (b - a) * fx, bot = c + (d - c) * fx;
    return top + (bot - top) * fy;
}
static void fol__normal(const land *G, double x, double z, double *nx, double *ny, double *nz) {
    int gx, gz;
    double w, d;
    land_info(G, &gx, &gz, NULL, NULL);
    land_size(G, &w, &d);
    double e = fmin(w / (gx - 1), d / (gz - 1));
    double dx = (land_height_at(G, x + e, z) - land_height_at(G, x - e, z)) / (2 * e);
    double dz = (land_height_at(G, x, z + e) - land_height_at(G, x, z - e)) / (2 * e);
    double l = sqrt(dx * dx + 1 + dz * dz);
    *nx = -dx / l; *ny = 1 / l; *nz = -dz / l;
}
static void fol__lean(double nx, double ny, double nz, double a, double ry, double *rx, double *rz) {
    if (a <= 0) { *rx = 0; *rz = 0; return; }
    nx = nx * a; ny = 1 + (ny - 1) * a; nz = nz * a;
    double l = sqrt(nx * nx + ny * ny + nz * nz);
    nx /= l; ny /= l; nz /= l;
    double cy = cos(ry), sy = sin(ry);
    double ux = cy * nx - sy * nz, uy = ny, uz = sy * nx + cy * nz;
    *rx = atan2(uz, uy);
    *rz = asin(fmax(-1, fmin(1, -ux)));
}

typedef struct { const fol_settings *s; const fol_layer *L; const land *G; fol_items *it; int li, nv, parts[8]; double smin, smax; } fol__put_ctx;
static bool fol__put(fol__put_ctx *p, fol__rng *rand, double x, double z, double ry, double k) {   // row it->n (kept when true)
    const fol_layer *L = p->L;
    fol_items *it = p->it;
    int n = it->n;
    float **c = it->c;
    c[FC_X][n] = (float)x; c[FC_Z][n] = (float)z;
    double y = p->s->y - L->sink;
    c[FC_RY][n] = (float)ry;
    double t = L->tilt * (FOL_PI / 180.0) * fol__rnd(rand), a = fol__rnd(rand) * FOL_PI * 2;
    double rx = t * cos(a), rz = t * sin(a);
    c[FC_TX][n] = (float)rx; c[FC_TZ][n] = (float)rz;
    bool ok = true;
    if (p->G) {
        double gy = land_height_at(p->G, x, z), gx, gny, gz, lx, lz;
        fol__normal(p->G, x, z, &gx, &gny, &gz);
        if (gny < p->smin - 1e-9 || gny > p->smax + 1e-9) ok = false;
        if (L->has_alt && (gy < L->alt[0] || gy > L->alt[1])) ok = false;
        y = p->s->y + gy - L->sink;
        fol__lean(gx, gny, gz, L->align, ry, &lx, &lz);
        rx += lx; rz += lz;
    }
    c[FC_Y][n] = (float)y;
    c[FC_RX][n] = (float)rx; c[FC_RZ][n] = (float)rz;
    c[FC_SX][n] = (float)(L->size[0] * k); c[FC_SY][n] = (float)(L->size[1] * k); c[FC_SZ][n] = (float)(L->size[2] * k);
    double sh = 1 + (fol__rnd(rand) * 2 - 1) * L->shade;
    c[FC_R][n] = (float)fmin(1, L->color[0] / 255 * sh); c[FC_G][n] = (float)fmin(1, L->color[1] / 255 * sh); c[FC_B][n] = (float)fmin(1, L->color[2] / 255 * sh);
    int v = 0;
    if (p->nv > 1) v = (int)((int64_t)floor(fol__rnd(rand) * p->nv) % p->nv);
    it->layer[n] = p->li;
    it->part[n] = p->parts[v];
    if (ok) it->n++;
    return ok;
}

static bool fol__plant(const char *mesh) { return !strcmp(mesh, "grass") || !strcmp(mesh, "tree") || !strcmp(mesh, "pine") || !strcmp(mesh, "bush"); }

int fol_generate(const fol_settings *s, const land *G, fol_items *it) {
    it->n = 0; it->nparts = 0;
    memset(it->per, 0, sizeof it->per);
    int total = 0;
    for (int li = 0; li < s->nlayers; li++) {
        const fol_layer *L = &s->layers[li];
        fol__put_ctx p = { s, L, G, it, li + 1, 0, { 0 }, 0, 0 };   // (layers from 1, as Replay's seeds have them)
        int nv = fol__plant(L->mesh) ? L->variants : 1;
        for (int v = 0; v < nv && it->nparts < FOL_PARTS; v++) {
            if (v == 0) snprintf(it->meshes[it->nparts], sizeof it->meshes[0], "%s", L->mesh);
            else snprintf(it->meshes[it->nparts], sizeof it->meshes[0], "%s:%d", L->mesh, v + 1);
            p.parts[p.nv++] = it->nparts++;
        }
        if (!p.nv) p.parts[p.nv++] = 0;
        p.smin = cos(L->slope[1] * (FOL_PI / 180.0)); p.smax = cos(L->slope[0] * (FOL_PI / 180.0));
        int64_t li1 = li + 1;
        double sw = s->w, sd = s->d, mean = 1, *g = NULL;
        int mn = L->mask ? L->mn : 0;
        if (mn) {
            g = malloc(sizeof(double) * (size_t)mn * mn);
            if (!g) continue;
            double sum = 0;
            for (int r = 0; r < mn; r++) for (int c = 0; c < mn; c++) { double v = (double)(L->mask[r * mn + c] - 48) / 9; g[r * mn + c] = v; sum += v; }
            mean = sum / (mn * mn);
        }
        double wantd = floor(L->density * sw * sd * mean + 0.5);
        if (wantd > L->max) wantd = L->max;
        if (wantd > FOL_MAX - total) wantd = FOL_MAX - total;
        int want = (int)wantd, made = 0, tries = 0;
        if (!fol__grow(it, it->n + want + L->npts + 1)) { free(g); break; }
        fol__rng rand = fol__rng_of((int64_t)s->seed * 7919 + li1 * 104729);
        int64_t nseed = (int64_t)s->seed + li1 * 31;
        double cell = L->spacing;
        int hn = 0, *next = NULL;
        struct { int64_t key; int head; } *slots = NULL;
        double *px = NULL, *pz = NULL;
        if (cell > 0 && want > 0) {
            hn = 64;
            while (hn < want * 2) hn *= 2;
            slots = malloc(sizeof *slots * (size_t)hn); next = malloc(sizeof(int) * (size_t)want);
            px = malloc(sizeof(double) * (size_t)want); pz = malloc(sizeof(double) * (size_t)want);
            if (!slots || !next || !px || !pz) { free(slots); free(next); free(px); free(pz); free(g); continue; }
            for (int i = 0; i < hn; i++) slots[i].head = -1;
        }
        while (made < want && tries < want * 6 + 16) {
            tries++;
            double x = (fol__rnd(&rand) - 0.5) * sw, z = (fol__rnd(&rand) - 0.5) * sd;
            bool keep = true;
            if (g) {                              // (painted away: the mask there, bilinear)
                double fx = (x / sw + 0.5) * mn + 0.5, fz = (z / sd + 0.5) * mn + 0.5;
                double cx = floor(fx), cz = floor(fz), tx = fx - cx, tz = fz - cz;
                int c0 = (int)cx, r0 = (int)cz, at[4];
                for (int q = 0; q < 4; q++) {
                    int c = c0 + (q & 1), r = r0 + (q >> 1);
                    c = c < 1 ? 1 : c > mn ? mn : c;
                    r = r < 1 ? 1 : r > mn ? mn : r;
                    at[q] = (r - 1) * mn + (c - 1);
                }
                double a = g[at[0]], b = g[at[1]], c = g[at[2]], d = g[at[3]];
                double top = a + (b - a) * tx, bot = c + (d - c) * tx;
                if (fol__rnd(&rand) >= top + (bot - top) * tz) keep = false;
            }
            if (keep && L->cluster > 0 && fol__noise2(nseed, x / L->clump + 1000, z / L->clump + 1000) < L->cluster * 0.85) keep = false;
            if (keep && cell > 0) {
                int64_t gx = (int64_t)floor(x / cell), gz = (int64_t)floor(z / cell);
                for (int64_t ax = gx - 1; ax <= gx + 1 && keep; ax++)
                    for (int64_t az = gz - 1; az <= gz + 1 && keep; az++) {
                        int64_t key = ax * 65536 + az;
                        unsigned h = (unsigned)(((uint64_t)key * 0x9E3779B97F4A7C15ULL) >> 40) & (unsigned)(hn - 1);
                        while (slots[h].head >= 0 && slots[h].key != key) h = (h + 1) & (unsigned)(hn - 1);
                        for (int q = slots[h].head; q >= 0; q = next[q])
                            if ((px[q] - x) * (px[q] - x) + (pz[q] - z) * (pz[q] - z) < cell * cell) keep = false;
                    }
            }
            if (!keep) continue;
            double k = L->scale[0] + (L->scale[1] - L->scale[0]) * fol__rnd(&rand);
            double ry = L->yaw ? fol__rnd(&rand) * FOL_PI * 2 : 0;
            if (!fol__put(&p, &rand, x, z, ry, k)) continue;
            if (cell > 0) {
                int64_t key = (int64_t)floor(x / cell) * 65536 + (int64_t)floor(z / cell);
                unsigned h = (unsigned)(((uint64_t)key * 0x9E3779B97F4A7C15ULL) >> 40) & (unsigned)(hn - 1);
                while (slots[h].head >= 0 && slots[h].key != key) h = (h + 1) & (unsigned)(hn - 1);
                slots[h].key = key;
                px[made] = x; pz[made] = z; next[made] = slots[h].head; slots[h].head = made;
            }
            made++;
        }
        free(slots); free(next); free(px); free(pz); free(g);
        if (L->npts) {                            // (put by hand: their own random stream, the scatter's unchanged)
            fol__rng pr = fol__rng_of((int64_t)s->seed * 48271 + li1 * 7 + 3);
            for (int i = 0; i < L->npts; i++) {
                if (total + made >= FOL_MAX) break;
                const double *q = L->pts + i * 4;
                if (fol__put(&p, &pr, q[0], q[1], q[2], q[3])) made++;
            }
        }
        it->per[li] = made;
        total += made;
    }
    return it->n;
}

// ---- the brush (Replay's) ------------------------------------------------------------------------------------------

static double fol__rand(unsigned *r) { *r = *r * 1664525u + 1013904223u; return (*r >> 8) / 16777216.0; }

int fol_paint_points(fol_settings *s, int li, double x, double z, double r, double density, double strength, double yaw, unsigned *rng) {
    if (li < 0 || li >= s->nlayers || r <= 0) return 0;
    fol_layer *L = &s->layers[li];
    double r2 = r * r;
    int have = 0;
    for (int i = 0; i < L->npts; i++) { double *q = L->pts + i * 4; if ((q[0] - x) * (q[0] - x) + (q[1] - z) * (q[1] - z) < r2) have++; }
    double add = fmax(0, density * FOL_PI * r2 - have) * strength;
    int n = (int)floor(add);
    if (fol__rand(rng) < add - n) n++;
    if (n <= 0) return 0;
    double *grown = realloc(L->pts, sizeof(double) * 4 * (size_t)(L->npts + n));
    if (!grown) return 0;
    L->pts = grown;
    double sp2 = L->spacing * L->spacing, hw = s->w / 2, hd = s->d / 2;
    int made = 0;
    for (int k = 0; k < n && L->npts < FOL_MAX; k++) {
        for (int t = 0; t < 8; t++) {             // (a few tries a copy: the spacing, the edge)
            double a = fol__rand(rng) * FOL_PI * 2, d = r * sqrt(fol__rand(rng));
            double px = x + cos(a) * d, pz = z + sin(a) * d;
            bool ok = fabs(px) <= hw && fabs(pz) <= hd && fol__rand(rng) < 1 - 0.6 * (d / r) * (d / r);   // (fewer near its edge)
            for (int i = 0; ok && sp2 > 0 && i < L->npts; i++) { double *q = L->pts + i * 4; if ((q[0] - px) * (q[0] - px) + (q[1] - pz) * (q[1] - pz) < sp2) ok = false; }
            if (!ok) continue;
            double sc = L->scale[0] + (L->scale[1] - L->scale[0]) * fol__rand(rng);
            double yw = yaw > -100 ? yaw : L->yaw ? fol__rand(rng) * FOL_PI * 2 : 0;
            double *q = L->pts + L->npts * 4;
            q[0] = fol__r3(px); q[1] = fol__r3(pz); q[2] = fol__r3(yw); q[3] = fol__r3(sc);
            L->npts++; made++;
            break;
        }
    }
    return made;
}
int fol_erase_points(fol_settings *s, int li, double x, double z, double r, double strength, unsigned *rng) {
    if (li < 0 || li >= s->nlayers || r <= 0) return 0;
    fol_layer *L = &s->layers[li];
    int gone = 0;
    for (int i = L->npts - 1; i >= 0; i--) {
        double *q = L->pts + i * 4, d2 = ((q[0] - x) * (q[0] - x) + (q[1] - z) * (q[1] - z)) / (r * r);
        if (d2 < 1 && fol__rand(rng) < strength * (1 - 0.5 * d2)) {
            memmove(q, q + 4, sizeof(double) * 4 * (size_t)(L->npts - i - 1));
            L->npts--; gone++;
        }
    }
    return gone;
}
void fol_clear_points(fol_settings *s, int li) { if (li >= 0 && li < s->nlayers) { free(s->layers[li].pts); s->layers[li].pts = NULL; s->layers[li].npts = 0; } }

void fol_paint_mask(fol_settings *s, int li, double x, double z, double r, double amount) {
    if (li < 0 || li >= s->nlayers || r <= 0) return;
    fol_layer *L = &s->layers[li];
    if (!L->mask) {                               // (a new one: none to paint in, all to erase from)
        L->mn = FOL_MASK;
        L->mask = malloc((size_t)L->mn * L->mn);
        if (!L->mask) { L->mn = 0; return; }
        memset(L->mask, amount > 0 ? '0' : '9', (size_t)L->mn * L->mn);
    }
    int n = L->mn;
    for (int row = 0; row < n; row++) {
        double cz = ((row + 0.5) / n - 0.5) * s->d;
        for (int c = 0; c < n; c++) {
            double cx = ((c + 0.5) / n - 0.5) * s->w, d2 = ((cx - x) * (cx - x) + (cz - z) * (cz - z)) / (r * r);
            if (d2 >= 1) continue;
            double v = (L->mask[row * n + c] - 48) + amount * 9 * (1 - d2);
            v = v < 0 ? 0 : v > 9 ? 9 : v;
            L->mask[row * n + c] = (char)(48 + (int)floor(v + 0.5));
        }
    }
}
void fol_set_mask(fol_settings *s, int li, int all) {
    if (li < 0 || li >= s->nlayers) return;
    fol_layer *L = &s->layers[li];
    free(L->mask); L->mask = NULL; L->mn = 0;
    if (!all) { L->mn = FOL_MASK; L->mask = malloc((size_t)L->mn * L->mn); if (L->mask) memset(L->mask, '0', (size_t)L->mn * L->mn); else L->mn = 0; }
}

// ---- drawn: plants made by rules, shapes ---------------------------------------------------------------------------

enum { FOL_MESH_TRIS = 160 };
typedef struct { int n; float v[FOL_MESH_TRIS][9]; float c[FOL_MESH_TRIS][3]; } fol__mesh;

static void fol__tri(fol__mesh *m, const float a[3], const float b[3], const float c[3], const float col[3]) {
    if (m->n >= FOL_MESH_TRIS) return;
    memcpy(m->v[m->n], a, 12); memcpy(m->v[m->n] + 3, b, 12); memcpy(m->v[m->n] + 6, c, 12);
    memcpy(m->c[m->n], col, 12);
    m->n++;
}
static void fol__quad(fol__mesh *m, const float a[3], const float b[3], const float c[3], const float d[3], const float col[3]) { fol__tri(m, a, b, c, col); fol__tri(m, a, c, d, col); }
static void fol__box(fol__mesh *m, float x0, float y0, float z0, float x1, float y1, float z1, const float col[3]) {
    float p[8][3];
    for (int i = 0; i < 8; i++) { p[i][0] = i & 1 ? x1 : x0; p[i][1] = i & 2 ? y1 : y0; p[i][2] = i & 4 ? z1 : z0; }
    static const int f[6][4] = { { 0, 1, 3, 2 }, { 4, 6, 7, 5 }, { 0, 4, 5, 1 }, { 2, 3, 7, 6 }, { 0, 2, 6, 4 }, { 1, 5, 7, 3 } };
    for (int i = 0; i < 6; i++) fol__quad(m, p[f[i][0]], p[f[i][1]], p[f[i][2]], p[f[i][3]], col);
}
static void fol__blob(fol__mesh *m, float cx, float cy, float cz, float rx, float ry, float rz, int lat, int lon, const float col[3]) {
    for (int i = 0; i < lat; i++) {
        float a0 = (float)FOL_PI * i / lat, a1 = (float)FOL_PI * (i + 1) / lat;
        for (int j = 0; j < lon; j++) {
            float b0 = 2 * (float)FOL_PI * j / lon, b1 = 2 * (float)FOL_PI * (j + 1) / lon;
            float p[4][3] = { { cx + rx * sinf(a0) * cosf(b0), cy + ry * cosf(a0), cz + rz * sinf(a0) * sinf(b0) },
                              { cx + rx * sinf(a0) * cosf(b1), cy + ry * cosf(a0), cz + rz * sinf(a0) * sinf(b1) },
                              { cx + rx * sinf(a1) * cosf(b1), cy + ry * cosf(a1), cz + rz * sinf(a1) * sinf(b1) },
                              { cx + rx * sinf(a1) * cosf(b0), cy + ry * cosf(a1), cz + rz * sinf(a1) * sinf(b0) } };
            if (i == 0) fol__tri(m, p[0], p[2], p[3], col);
            else if (i == lat - 1) fol__tri(m, p[0], p[1], p[2], col);
            else fol__quad(m, p[0], p[1], p[2], p[3], col);
        }
    }
}
static void fol__cone(fol__mesh *m, float y0, float h, float r, int sides, const float col[3]) {
    float tip[3] = { 0, y0 + h, 0 };
    for (int j = 0; j < sides; j++) {
        float b0 = 2 * (float)FOL_PI * j / sides, b1 = 2 * (float)FOL_PI * (j + 1) / sides;
        float a[3] = { r * cosf(b0), y0, r * sinf(b0) }, b[3] = { r * cosf(b1), y0, r * sinf(b1) }, c[3] = { 0, y0, 0 };
        fol__tri(m, a, b, tip, col);
        fol__tri(m, b, a, c, col);
    }
}

// a mesh in a unit box (x, z -0.5..0.5; plants and grass on y 0..1, shapes centred), colours to tint by the layer's
static void fol__make_mesh(const char *name, fol__mesh *m) {
    m->n = 0;
    char base[72];
    snprintf(base, sizeof base, "%s", name);
    int variant = 1;
    char *colon = strchr(base, ':');
    if (colon) { variant = atoi(colon + 1); *colon = 0; }
    unsigned h = 2166136261u;
    for (int i = 0; i < variant * 7; i++) h = (h ^ (unsigned)(i + variant)) * 16777619u;
    float jit = (h % 1000) / 1000.0f;            // (each variant a little other)
    static const float white[3] = { 1, 1, 1 }, bark[3] = { 0.45f, 0.32f, 0.2f };
    if (!strcmp(base, "grass")) {                 // a tuft: blades leaning out
        static const float g0[3] = { 0.75f, 0.85f, 0.7f }, g1[3] = { 1, 1, 1 };
        int blades = 5 + variant % 3;
        for (int i = 0; i < blades; i++) {
            float a = 2 * (float)FOL_PI * (i + jit) / blades, ca = cosf(a), sa = sinf(a), wv = 0.07f;
            float r0 = 0.08f, r1 = 0.42f + 0.08f * ((i + variant) % 3), top = 0.75f + 0.25f * ((i * 7 + variant) % 4) / 3.0f;
            float a0[3] = { ca * r0 - sa * wv, 0, sa * r0 + ca * wv }, a1[3] = { ca * r0 + sa * wv, 0, sa * r0 - ca * wv };
            float t[3] = { ca * r1, top, sa * r1 };
            fol__tri(m, a0, a1, t, (i & 1) ? g0 : g1);
        }
    } else if (!strcmp(base, "tree")) {           // a trunk, a crown of a blob or two
        static const float leaf[3] = { 0.36f, 0.6f, 0.26f }, leaf2[3] = { 0.3f, 0.52f, 0.22f };
        fol__box(m, -0.05f, 0, -0.05f, 0.05f, 0.5f, 0.05f, bark);
        fol__blob(m, 0, 0.68f, 0, 0.42f, 0.3f + 0.04f * jit, 0.42f, 4, 7, leaf);
        if (variant % 2 == 0) fol__blob(m, 0.18f * (jit - 0.5f) * 2, 0.86f, 0.1f, 0.25f, 0.18f, 0.25f, 3, 6, leaf2);
    } else if (!strcmp(base, "pine")) {           // a trunk, cones stacked
        static const float needle[3] = { 0.2f, 0.42f, 0.25f }, needle2[3] = { 0.18f, 0.38f, 0.22f };
        fol__box(m, -0.04f, 0, -0.04f, 0.04f, 0.3f, 0.04f, bark);
        int tiers = 3 + variant % 2;
        for (int i = 0; i < tiers; i++) {
            float y0 = 0.15f + i * 0.75f / (tiers + 0.5f), r = 0.5f * (1 - (float)i / (tiers + 0.6f));
            fol__cone(m, y0, 0.85f / tiers + 0.12f, r, 7, i & 1 ? needle2 : needle);
        }
    } else if (!strcmp(base, "bush")) {           // blobs
        static const float leaf[3] = { 0.32f, 0.56f, 0.26f }, leaf2[3] = { 0.28f, 0.5f, 0.23f };
        fol__blob(m, 0, 0.45f, 0, 0.42f, 0.45f, 0.42f, 3, 7, leaf);
        fol__blob(m, 0.2f * (jit - 0.5f) * 2, 0.35f, 0.18f, 0.28f, 0.32f, 0.28f, 3, 6, leaf2);
    } else if (!strcmp(base, "sphere")) {
        fol__blob(m, 0, 0, 0, 0.5f, 0.5f, 0.5f, 4, 8, white);
    } else if (!strcmp(base, "plane")) {
        float a[3] = { -0.5f, 0, -0.5f }, b[3] = { 0.5f, 0, -0.5f }, c[3] = { 0.5f, 0, 0.5f }, d[3] = { -0.5f, 0, 0.5f };
        fol__quad(m, a, b, c, d, white);
    } else {                                      // a cube (and a model's place, until models are drawn here)
        fol__box(m, -0.5f, -0.5f, -0.5f, 0.5f, 0.5f, 0.5f, white);
    }
}

int fol_triangles(const fol_settings *s, const fol_items *it, float *pos, unsigned char *rgb, float *aux, int cap) {
    if (!it || !it->n) return 0;
    fol__mesh *meshes = malloc(sizeof(fol__mesh) * (size_t)(it->nparts ? it->nparts : 1));
    if (!meshes) return 0;
    for (int p = 0; p < it->nparts; p++) fol__make_mesh(it->meshes[p], &meshes[p]);
    int n = 0;
    for (int i = 0; i < it->n; i++) {
        int part = it->part[i];
        if (part < 0 || part >= it->nparts) continue;
        const fol__mesh *m = &meshes[part];
        if (!pos) { n += m->n; continue; }
        float *const *c = it->c;
        double sx = c[FC_SX][i], sy = c[FC_SY][i], sz = c[FC_SZ][i];
        double cyw = cos(c[FC_RY][i]), syw = sin(c[FC_RY][i]), cx = cos(c[FC_RX][i]), sxr = sin(c[FC_RX][i]), cz = cos(c[FC_RZ][i]), szr = sin(c[FC_RZ][i]);
        for (int t = 0; t < m->n && n < cap; t++, n++) {
            for (int k = 0; k < 3; k++) {     // (R = Ry Rx Rz, after the size)
                double x = m->v[t][k * 3] * sx, y = m->v[t][k * 3 + 1] * sy, z = m->v[t][k * 3 + 2] * sz;
                double x1 = x * cz - y * szr, y1 = x * szr + y * cz;
                double y2 = y1 * cx - z * sxr, z2 = y1 * sxr + z * cx;
                double x3 = x1 * cyw + z2 * syw, z3 = -x1 * syw + z2 * cyw;
                pos[n * 9 + k * 3] = (float)(c[FC_X][i] + x3); pos[n * 9 + k * 3 + 1] = (float)(c[FC_Y][i] + y2); pos[n * 9 + k * 3 + 2] = (float)(c[FC_Z][i] + z3);
            }
            float col[3] = { m->c[t][0] * c[FC_R][i] * 255, m->c[t][1] * c[FC_G][i] * 255, m->c[t][2] * c[FC_B][i] * 255 };
            for (int k = 0; k < 3; k++) rgb[n * 3 + k] = (unsigned char)(col[k] > 255 ? 255 : col[k]);
            if (aux) {                        // (the wind: none at its foot, the layer's at its top; its fading)
                int li = it->layer[i] - 1;
                const fol_layer *L = s && li >= 0 && li < s->nlayers ? &s->layers[li] : NULL;
                bool centred = L && (!strcmp(L->mesh, "cube") || !strcmp(L->mesh, "sphere"));
                for (int k = 0; k < 3; k++) {
                    float up = m->v[t][k * 3 + 1] + (centred ? 0.5f : 0.0f);
                    up = up < 0 ? 0 : up > 1 ? 1 : up;
                    aux[(n * 3 + k) * 2] = L ? (float)(L->wind * up * sy * 0.6) : 0;
                    aux[(n * 3 + k) * 2 + 1] = L ? (float)L->fade : 0;
                }
            }
        }
    }
    free(meshes);
    return n;
}

void fol_render(const fol_settings *s, const fol_items *it, const land *G, unsigned char *rgba, int w, int h, const float cam[6]) {
    land_view v;
    if (!land_view_begin(&v, rgba, w, h, cam)) { land_view_end(&v); return; }
    if (G) land_view_ground(&v, G);
    else {                                        // a flat field, the area's (in cells: none cut off near the eye)
        int n = 24;
        float col[3] = { 104, 112, 92 }, col2[3] = { 98, 106, 86 };
        for (int j = 0; j < n; j++) for (int i = 0; i < n; i++) {
            double x0 = -s->w / 2 + s->w * i / n, x1 = -s->w / 2 + s->w * (i + 1) / n, z0 = -s->d / 2 + s->d * j / n, z1 = -s->d / 2 + s->d * (j + 1) / n;
            double a[3] = { x0, s->y, z0 }, b[3] = { x1, s->y, z0 }, c[3] = { x1, s->y, z1 }, d[3] = { x0, s->y, z1 };
            land_view_tri(&v, a, b, c, (i + j) & 1 ? col : col2);
            land_view_tri(&v, a, c, d, (i + j) & 1 ? col : col2);
        }
    }
    if (it && it->n) {
        fol__mesh *meshes = malloc(sizeof(fol__mesh) * (size_t)(it->nparts ? it->nparts : 1));
        if (meshes) {
            for (int p = 0; p < it->nparts; p++) fol__make_mesh(it->meshes[p], &meshes[p]);
            for (int i = 0; i < it->n; i++) {
                int part = it->part[i];
                if (part < 0 || part >= it->nparts) continue;
                const fol__mesh *m = &meshes[part];
                float *const *c = it->c;
                double sx = c[FC_SX][i], sy = c[FC_SY][i], sz = c[FC_SZ][i];
                double cyw = cos(c[FC_RY][i]), syw = sin(c[FC_RY][i]), cx = cos(c[FC_RX][i]), sxr = sin(c[FC_RX][i]), cz = cos(c[FC_RZ][i]), szr = sin(c[FC_RZ][i]);
                double ox = c[FC_X][i], oy = c[FC_Y][i], oz = c[FC_Z][i];
                for (int t = 0; t < m->n; t++) {
                    double P[3][3];
                    for (int k = 0; k < 3; k++) {     // (R = Ry Rx Rz, after the size)
                        double x = m->v[t][k * 3] * sx, y = m->v[t][k * 3 + 1] * sy, z = m->v[t][k * 3 + 2] * sz;
                        double x1 = x * cz - y * szr, y1 = x * szr + y * cz;              // Rz
                        double y2 = y1 * cx - z * sxr, z2 = y1 * sxr + z * cx;            // Rx
                        double x3 = x1 * cyw + z2 * syw, z3 = -x1 * syw + z2 * cyw;       // Ry
                        P[k][0] = ox + x3; P[k][1] = oy + y2; P[k][2] = oz + z3;
                    }
                    float col[3] = { m->c[t][0] * c[FC_R][i] * 255, m->c[t][1] * c[FC_G][i] * 255, m->c[t][2] * c[FC_B][i] * 255 };
                    land_view_tri(&v, P[0], P[1], P[2], col);
                }
            }
            free(meshes);
        }
    }
    land_view_end(&v);
}

bool fol_ground_at(const fol_settings *s, const land *G, const float cam[6], int w, int h, float sx, float sy, double hit[3]) {
    if (G) return land_ground_at(G, cam, w, h, sx, sy, hit);
    land_view v;
    unsigned char px[4];
    if (!land_view_begin(&v, px, 1, 1, cam)) { land_view_end(&v); return false; }   // (its camera only)
    land_view_end(&v);
    double asp = (double)w / (h > 0 ? h : 1), nx = sx / w * 2 - 1, ny = 1 - sy / h * 2, d[3];
    for (int i = 0; i < 3; i++) d[i] = v.f[i] + (v.r[i] * nx * asp + v.u[i] * ny) * v.t;
    if (fabs(d[1]) < 1e-9) return false;
    double t = (s->y - v.eye[1]) / d[1];
    if (t <= 0) return false;
    hit[0] = v.eye[0] + d[0] * t; hit[1] = s->y; hit[2] = v.eye[2] + d[2] * t;
    return fabs(hit[0]) <= s->w / 2 && fabs(hit[2]) <= s->d / 2;
}

// a built-in plant as triangles (meshes.c: "tree", "pine", "bush", "grass", ":2" a variant): xyz 9 floats a triangle,
// its colour 3 (0..1). -> how many (0: not a plant)
int fol_plant(const char *name, float (*pos)[9], float (*col)[3], int cap) {
    char base[72];
    snprintf(base, sizeof base, "%s", name ? name : "");
    char *colon = strchr(base, ':');
    if (colon) *colon = 0;
    if (!fol__plant(base)) return 0;
    static fol__mesh m;
    fol__make_mesh(name, &m);
    int n = m.n < cap ? m.n : cap;
    memcpy(pos, m.v, sizeof(float) * 9 * (size_t)n);
    memcpy(col, m.c, sizeof(float) * 3 * (size_t)n);
    return n;
}
