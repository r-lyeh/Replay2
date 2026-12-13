// landscape.c: a landscape, a height field over an area (landscape.h). Replay's runtime/landscape.lua in C: the same
// generator (its hash in whole numbers below 2^33, so both agree to the bit), the same colours, the same brushes.
#include "landscape.h"
#include "value.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct land {
    int nx, nz;                           // grid points (cells + 1)
    double w, d, top;
    float *h, *base, *delta, *grain;      // heights, the generator's, the edits, each point's colour a little off
    unsigned char *c;                     // colours, 3 a point
};

static double land__num(double v, double lo, double hi) { return v != v ? lo : v < lo ? lo : v > hi ? hi : v; }

void land_defaults(land_settings *s) {
    memset(s, 0, sizeof *s);
    s->w = s->d = 64; s->cells = 64;
    s->kind = LAND_HILLS; s->seed = 1; s->height = 8; s->scale = 24; s->octaves = 4; s->ridges = 0; s->sea = 0;
    static const unsigned char lo[3] = { 96, 140, 70 }, hi[3] = { 130, 150, 90 }, ro[3] = { 125, 118, 108 }, sn[3] = { 240, 242, 248 };
    memcpy(s->low, lo, 3); memcpy(s->high, hi, 3); memcpy(s->rock, ro, 3); memcpy(s->snow, sn, 3);
    s->rock_slope = 0.55; s->snow_at = 1;
}

void land_check(land_settings *s) {
    s->w = land__num(s->w, 1, 100000); s->d = land__num(s->d, 1, 100000);
    s->cells = s->cells < 8 ? 8 : s->cells > LAND_MAX_CELLS ? LAND_MAX_CELLS : s->cells;
    s->kind = s->kind == LAND_FLAT ? LAND_FLAT : LAND_HILLS;
    s->height = land__num(s->height, 0, 10000); s->scale = land__num(s->scale, 0.5, 100000);
    s->octaves = s->octaves < 1 ? 1 : s->octaves > 8 ? 8 : s->octaves;
    s->ridges = land__num(s->ridges, 0, 1); s->sea = land__num(s->sea, 0, 1);
    s->rock_slope = land__num(s->rock_slope, 0, 1); s->snow_at = land__num(s->snow_at, 0, 1);
}

static void land__dims(const land_settings *s, int *nx, int *nz) {
    int a, b;
    if (s->w >= s->d) { a = s->cells; b = (int)floor(s->cells * s->d / s->w + 0.5); if (b < 2) b = 2; }
    else { b = s->cells; a = (int)floor(s->cells * s->w / s->d + 0.5); if (a < 2) a = 2; }
    *nx = a + 1; *nz = b + 1;
}

// value noise: a lattice of randoms from the seed, smoothly blended (fbm: octaves of it, each half as big)
static long long land__fmod(long long a, long long m) { long long r = a % m; return r < 0 ? r + m : r; }   // (Lua's %)
static double land__hash(long long seed, long long ix, long long iz) {
    long long a = land__fmod(ix * 7919 + seed * 104729 + 1, 65521), b = land__fmod(iz * 6271 + seed * 3571 + 2, 65521);
    for (int i = 0; i < 4; i++) { a = (a * a + b * 31 + 17) % 65521; b = (b * b + a * 47 + 29) % 65521; }
    return (double)(a * 65521 + b) / (65521.0 * 65521.0);
}

static void land__base_grid(const land_settings *s, land *L) {   // the generator's height at every point
    int n = L->nx * L->nz;
    double *sum = calloc((size_t)n, sizeof *sum);
    if (s->kind == LAND_FLAT || s->height <= 0 || !sum) { for (int k = 0; k < n; k++) L->base[k] = 0; free(sum); return; }
    double amp = 1, tot = 0, f = 1 / s->scale;
    for (int o = 1; o <= s->octaves; o++) {
        long long seed = s->seed + o * 101;
        for (int j = 0; j < L->nz; j++) {
            double z = (-L->d / 2 + j * L->d / (L->nz - 1)) * f + 17.3;
            double iz = floor(z), fz = z - iz, uz = fz * fz * (3 - 2 * fz);
            for (int i = 0; i < L->nx; i++) {
                double x = (-L->w / 2 + i * L->w / (L->nx - 1)) * f + 31.7;
                double ix = floor(x), fx = x - ix, ux = fx * fx * (3 - 2 * fx);
                double a = land__hash(seed, (long long)ix, (long long)iz), b = land__hash(seed, (long long)ix + 1, (long long)iz);
                double c = land__hash(seed, (long long)ix, (long long)iz + 1), dd = land__hash(seed, (long long)ix + 1, (long long)iz + 1);
                double v = (a + (b - a) * ux) + ((c + (dd - c) * ux) - (a + (b - a) * ux)) * uz;
                if (s->ridges > 0) v = v * (1 - s->ridges) + (1 - fabs(v * 2 - 1)) * s->ridges;
                sum[j * L->nx + i] += v * amp;
            }
        }
        tot += amp; amp *= 0.5; f *= 2;
    }
    for (int k = 0; k < n; k++) {
        double v = sum[k] / tot;
        v = v < 0.2 ? 0 : v > 0.8 ? 1 : (v - 0.2) / 0.6;
        if (s->sea > 0) { v = (v - s->sea) / (1 - s->sea); if (v < 0) v = 0; }
        L->base[k] = (float)(v * s->height);
    }
    free(sum);
}

static void land__normal_grid(const land *L, int i, int j, double *ny) {
    int i0 = i > 0 ? i - 1 : 0, i1 = i < L->nx - 1 ? i + 1 : L->nx - 1, j0 = j > 0 ? j - 1 : 0, j1 = j < L->nz - 1 ? j + 1 : L->nz - 1;
    double sx = L->w / (L->nx - 1), sz = L->d / (L->nz - 1);
    double dx = (L->h[j * L->nx + i1] - L->h[j * L->nx + i0]) / ((i1 - i0) * sx);
    double dz = (L->h[j1 * L->nx + i] - L->h[j0 * L->nx + i]) / ((j1 - j0) * sz);
    *ny = 1 / sqrt(dx * dx + 1 + dz * dz);
}

static void land__color_box(land *L, const land_settings *s, int i0, int i1, int j0, int j1) {   // low to high, rock where steep, snow up high
    double top = s->height > L->top ? s->height : L->top;
    if (top < 1e-3) top = 1e-3;
    if (i0 < 0) i0 = 0;
    if (j0 < 0) j0 = 0;
    if (i1 > L->nx - 1) i1 = L->nx - 1;
    if (j1 > L->nz - 1) j1 = L->nz - 1;
    for (int j = j0; j <= j1; j++) for (int i = i0; i <= i1; i++) {
        int k = j * L->nx + i;
        double t = L->h[k] / top, ny;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        double R = s->low[0] + (s->high[0] - s->low[0]) * t, G = s->low[1] + (s->high[1] - s->low[1]) * t, B = s->low[2] + (s->high[2] - s->low[2]) * t;
        land__normal_grid(L, i, j, &ny);
        double thr = s->rock_slope * 0.6, r = (1 - ny - thr + 0.06) / 0.06;
        r = r < 0 ? 0 : r > 1 ? 1 : r;
        if (s->rock_slope < 1 && r > 0) { R += (s->rock[0] - R) * r; G += (s->rock[1] - G) * r; B += (s->rock[2] - B) * r; }
        if (s->snow_at < 1 && t > s->snow_at) {
            double m = (t - s->snow_at) / 0.05;
            m = (m > 1 ? 1 : m) * (1 - r * 0.6);
            R += (s->snow[0] - R) * m; G += (s->snow[1] - G) * m; B += (s->snow[2] - B) * m;
        }
        double g = L->grain[k];
        R = floor(R + g + 0.5); G = floor(G + g + 0.5); B = floor(B + g + 0.5);
        L->c[k * 3] = (unsigned char)(R < 0 ? 0 : R > 255 ? 255 : R);
        L->c[k * 3 + 1] = (unsigned char)(G < 0 ? 0 : G > 255 ? 255 : G);
        L->c[k * 3 + 2] = (unsigned char)(B < 0 ? 0 : B > 255 ? 255 : B);
    }
}

land *land_new(void) { return calloc(1, sizeof(land)); }
static void land_arrays_free(land *L) { free(L->h); free(L->base); free(L->delta); free(L->grain); free(L->c); L->h = L->base = L->delta = L->grain = NULL; L->c = NULL; }
void land_free(land *L) { if (!L) return; land_arrays_free(L); free(L); }

void land_size(const land *L, double *w, double *d) { if (w) *w = L->w; if (d) *d = L->d; }
void land_point(const land *L, int i, int j, float p[3], float n[3], unsigned char rgb[3]) {
    double sx = L->w / (L->nx - 1), sz = L->d / (L->nz - 1);
    int k = j * L->nx + i;
    p[0] = (float)(-L->w / 2 + i * sx); p[1] = L->h[k]; p[2] = (float)(-L->d / 2 + j * sz);
    int i0 = i > 0 ? i - 1 : 0, i1 = i < L->nx - 1 ? i + 1 : L->nx - 1, j0 = j > 0 ? j - 1 : 0, j1 = j < L->nz - 1 ? j + 1 : L->nz - 1;
    double dx = (L->h[j * L->nx + i1] - L->h[j * L->nx + i0]) / ((i1 - i0) * sx), dz = (L->h[j1 * L->nx + i] - L->h[j0 * L->nx + i]) / ((j1 - j0) * sz);
    double l = sqrt(dx * dx + 1 + dz * dz);
    n[0] = (float)(-dx / l); n[1] = (float)(1 / l); n[2] = (float)(-dz / l);
    memcpy(rgb, L->c + k * 3, 3);
}

double land_height_at(const land *L, double x, double z) {
    if (!L || !L->h) return 0;
    double fx = (x + L->w / 2) / L->w * (L->nx - 1), fz = (z + L->d / 2) / L->d * (L->nz - 1);
    fx = fx < 0 ? 0 : fx > L->nx - 1 ? L->nx - 1 : fx;
    fz = fz < 0 ? 0 : fz > L->nz - 1 ? L->nz - 1 : fz;
    int i = (int)floor(fx), j = (int)floor(fz);
    if (i > L->nx - 2) i = L->nx - 2;
    if (j > L->nz - 2) j = L->nz - 2;
    double tx = fx - i, tz = fz - j;
    const float *h = L->h;
    int nx = L->nx;
    double a = h[j * nx + i], b = h[j * nx + i + 1], c = h[(j + 1) * nx + i], d = h[(j + 1) * nx + i + 1];
    return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * tz;
}

static void land__sum_up(land *L, const land_settings *s) {
    L->top = 0;
    for (int j = 0; j < L->nz; j++) for (int i = 0; i < L->nx; i++) {
        int k = j * L->nx + i;
        L->h[k] = L->base[k] + L->delta[k];
        if (L->h[k] > L->top) L->top = L->h[k];
        L->grain[k] = (float)((land__hash(7, i + 1, j + 1) - 0.5) * 10);   // (Lua's grid from 1)
    }
    land__color_box(L, s, 0, L->nx - 1, 0, L->nz - 1);
}

void land_build(land *L, const land_settings *s) {
    int nx, nz;
    land__dims(s, &nx, &nz);
    if (!L->h || L->nx != nx || L->nz != nz) {   // (another grid: the old edits stretched over it)
        float *old = L->delta;
        int onx = L->nx, onz = L->nz;
        double ow = L->w, od = L->d;
        L->delta = NULL;
        land_arrays_free(L);
        size_t n = (size_t)nx * nz;
        L->h = calloc(n, sizeof(float)); L->base = calloc(n, sizeof(float)); L->grain = calloc(n, sizeof(float));
        L->delta = calloc(n, sizeof(float)); L->c = calloc(n * 3, 1);
        L->nx = nx; L->nz = nz; L->w = s->w; L->d = s->d;
        if (old && onx > 1 && onz > 1) {
            land o = { onx, onz, ow, od, 0, old, NULL, NULL, NULL, NULL };
            for (int j = 0; j < nz; j++) for (int i = 0; i < nx; i++)
                L->delta[j * nx + i] = (float)land_height_at(&o, -ow / 2 + i * ow / (nx - 1), -od / 2 + j * od / (nz - 1));
        }
        free(old);
    }
    L->nx = nx; L->nz = nz; L->w = s->w; L->d = s->d;
    land__base_grid(s, L);
    land__sum_up(L, s);
}

void land_clear_edits(land *L, const land_settings *s) {
    if (!L->delta) { land_build(L, s); return; }
    memset(L->delta, 0, sizeof(float) * (size_t)L->nx * L->nz);
    land__sum_up(L, s);
}

void land_recolor(land *L, const land_settings *s) { if (L->h) land__color_box(L, s, 0, L->nx - 1, 0, L->nz - 1); }

void land_info(const land *L, int *nx, int *nz, double *top, int *edited) {
    if (nx) *nx = L->nx;
    if (nz) *nz = L->nz;
    if (top) *top = L->top;
    if (edited) {
        int n = 0;
        for (int k = 0; k < L->nx * L->nz; k++) if (fabs(L->delta[k]) >= 0.005) n++;
        *edited = n;
    }
}

// ---- the file --------------------------------------------------------------------------------------------------

static void land__rgb_of(const value *o, const char *key, unsigned char out[3]) {
    const value *c = value_get(o, key);
    for (int i = 0; c && c->kind == V_LIST && i < 3 && i < c->count; i++)
        if (c->items[i].kind == V_NUM) out[i] = (unsigned char)land__num(c->items[i].n, 0, 255);
}
static double land__num_of(const value *o, const char *key, double def) { const value *v = o ? value_get(o, key) : NULL; return v && v->kind == V_NUM ? v->n : def; }

bool land_parse(land_settings *s, land *L, const char *json5, char *err, int errcap) {
    value o;
    if (!value_parse(json5, &o, err, (size_t)errcap)) return false;
    if (o.kind != V_OBJ) { value_free(&o); snprintf(err, (size_t)errcap, "not a landscape (an object)"); return false; }
    land_defaults(s);
    s->w = land__num_of(&o, "w", s->w); s->d = land__num_of(&o, "d", s->d); s->cells = (int)floor(land__num_of(&o, "cells", s->cells) + 0.5);
    const value *b = value_get(&o, "base");
    if (b && b->kind == V_OBJ) {
        const value *k = value_get(b, "kind");
        if (k && k->kind == V_STR) s->kind = !strcmp(k->s, "flat") ? LAND_FLAT : LAND_HILLS;
        s->seed = (int)floor(land__num_of(b, "seed", s->seed)); s->height = land__num_of(b, "height", s->height);
        s->scale = land__num_of(b, "scale", s->scale); s->octaves = (int)floor(land__num_of(b, "octaves", s->octaves) + 0.5);
        s->ridges = land__num_of(b, "ridges", s->ridges); s->sea = land__num_of(b, "sea", s->sea);
    }
    const value *c = value_get(&o, "colors");
    if (c && c->kind == V_OBJ) {
        land__rgb_of(c, "low", s->low); land__rgb_of(c, "high", s->high); land__rgb_of(c, "rock", s->rock); land__rgb_of(c, "snow", s->snow);
        s->rock_slope = land__num_of(c, "rock_slope", s->rock_slope); s->snow_at = land__num_of(c, "snow_at", s->snow_at);
    }
    land_check(s);
    land_arrays_free(L);
    L->nx = L->nz = 0;
    land_build(L, s);
    const value *e = value_get(&o, "edits");   // (a row a string: centimeters, "0*n" for n zeros running)
    for (int row = 0; e && e->kind == V_LIST && row < e->count && row < L->nz; row++) {
        const value *r = &e->items[row];
        if (r->kind != V_STR) continue;
        const char *p = r->s;
        int i = 0;
        while (*p) {
            while (*p == ' ' || *p == '\t') p++;
            if (!*p) break;
            char *q;
            long v = strtol(p, &q, 10);
            if (q == p) { while (*p && *p != ' ') p++; continue; }
            if (*q == '*') { long n = strtol(q + 1, &q, 10); i += (int)n; }
            else { if (i < L->nx) L->delta[row * L->nx + i] = (float)(v / 100.0); i++; }
            p = q;
        }
    }
    value_free(&o);
    land__sum_up(L, s);
    return true;
}

static value land__rgbv(const unsigned char c[3]) { value l = value_list(); for (int i = 0; i < 3; i++) value_push(&l, value_num(c[i])); return l; }

char *land_write(const land_settings *s, const land *L) {
    value o = value_obj(), b = value_obj(), c = value_obj();
    value_set(&o, "w", value_num(s->w)); value_set(&o, "d", value_num(s->d)); value_set(&o, "cells", value_num(s->cells));
    value_set(&b, "kind", value_str(s->kind == LAND_FLAT ? "flat" : "hills"));
    value_set(&b, "seed", value_num(s->seed)); value_set(&b, "height", value_num(s->height)); value_set(&b, "scale", value_num(s->scale));
    value_set(&b, "octaves", value_num(s->octaves)); value_set(&b, "ridges", value_num(s->ridges)); value_set(&b, "sea", value_num(s->sea));
    value_set(&o, "base", b);
    value_set(&c, "low", land__rgbv(s->low)); value_set(&c, "high", land__rgbv(s->high)); value_set(&c, "rock", land__rgbv(s->rock)); value_set(&c, "snow", land__rgbv(s->snow));
    value_set(&c, "rock_slope", value_num(s->rock_slope)); value_set(&c, "snow_at", value_num(s->snow_at));
    value_set(&o, "colors", c);
    if (L && L->delta) {
        value rows = value_list();
        bool any = false;
        size_t cap = (size_t)L->nx * 12 + 16;
        char *t = malloc(cap);
        for (int row = 0; row < L->nz && t; row++) {
            size_t len = 0;
            int zeros = 0;
            t[0] = 0;
            for (int i = 0; i < L->nx; i++) {
                long cm = (long)floor(L->delta[row * L->nx + i] * 100 + 0.5);
                if (!cm) { zeros++; continue; }
                if (zeros) len += (size_t)snprintf(t + len, cap - len, len ? (zeros == 1 ? " 0" : " 0*%d") : (zeros == 1 ? "0" : "0*%d"), zeros);
                zeros = 0;
                len += (size_t)snprintf(t + len, cap - len, len ? " %ld" : "%ld", cm);
                any = true;
            }
            value_push(&rows, value_str(t));
        }
        free(t);
        if (any) value_set(&o, "edits", rows); else value_free(&rows);
    }
    char *body = value_write(&o);
    value_free(&o);
    const char *head = "// a landscape (plugins/landscape; editor/engine/landscape.h): a height field, its generator, its edits, its colours\n";
    char *out = malloc(strlen(head) + strlen(body) + 2);
    if (out) { strcpy(out, head); strcat(out, body); strcat(out, "\n"); }
    free(body);
    return out;
}

// ---- the brushes -------------------------------------------------------------------------------------------------

int land_brush(land *L, const land_settings *s, int mode, double x, double z, double radius, double strength, double rate, double target) {
    if (!L->h || radius <= 0) return 0;
    int nx = L->nx, nz = L->nz;
    double sx = L->w / (nx - 1), sz = L->d / (nz - 1);
    int i0 = (int)floor((x - radius + L->w / 2) / sx), i1 = (int)ceil((x + radius + L->w / 2) / sx);
    int j0 = (int)floor((z - radius + L->d / 2) / sz), j1 = (int)ceil((z + radius + L->d / 2) / sz);
    if (i0 < 0) i0 = 0;
    if (j0 < 0) j0 = 0;
    if (i1 > nx - 1) i1 = nx - 1;
    if (j1 > nz - 1) j1 = nz - 1;
    if (i0 > i1 || j0 > j1) return 0;
    float *old = NULL;
    int bw = i1 - i0 + 3, bh = j1 - j0 + 3;   // (smoothing: the heights before this dab, a point more each side)
    if (mode == LAND_SMOOTH) {
        old = malloc(sizeof(float) * (size_t)bw * bh);
        if (!old) return 0;
        for (int j = 0; j < bh; j++) for (int i = 0; i < bw; i++) {
            int ii = i0 - 1 + i, jj = j0 - 1 + j;
            ii = ii < 0 ? 0 : ii > nx - 1 ? nx - 1 : ii;
            jj = jj < 0 ? 0 : jj > nz - 1 ? nz - 1 : jj;
            old[j * bw + i] = L->h[jj * nx + ii];
        }
    }
#define AT(i, j) old[((j) - j0 + 1) * bw + ((i) - i0 + 1)]
    int n = 0;
    for (int j = j0; j <= j1; j++) for (int i = i0; i <= i1; i++) {
        double px = -L->w / 2 + i * sx, pz = -L->d / 2 + j * sz;
        double d2 = ((px - x) * (px - x) + (pz - z) * (pz - z)) / (radius * radius);
        if (d2 >= 1) continue;
        double f = (1 - d2) * (1 - d2) * strength;   // (falloff: full in the middle, none at the rim)
        int k = j * nx + i;
        double y = L->h[k], m = f * 2 > 1 ? 1 : f * 2;
        if (mode == LAND_SCULPT) y += f * rate;
        else if (mode == LAND_SMOOTH) { double avg = (AT(i - 1, j) + AT(i + 1, j) + AT(i, j - 1) + AT(i, j + 1) + AT(i, j) * 4) / 8; y += (avg - y) * m; }
        else if (mode == LAND_FLATTEN) y += (target - y) * m;
        else if (mode == LAND_ERASE) y += (L->base[k] - y) * m;
        if ((float)y != L->h[k]) {
            L->h[k] = (float)y; L->delta[k] = (float)(y - L->base[k]); n++;
            if (y > L->top) L->top = y;
        }
    }
#undef AT
    free(old);
    if (n) land__color_box(L, s, i0 - 1, i1 + 1, j0 - 1, j1 + 1);
    return n;
}

bool land_ray(const land *L, const double o[3], const double dir[3], double far, double hit[3]) {   // marched a half cell at a time, then halved
    double l = sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (!L->h || l < 1e-9) return false;
    double d[3] = { dir[0] / l, dir[1] / l, dir[2] / l }, t0 = 0, t1 = far;
    double lo[2] = { -L->w / 2, -L->d / 2 }, hi[2] = { L->w / 2, L->d / 2 }, oo[2] = { o[0], o[2] }, dd[2] = { d[0], d[2] };
    for (int a = 0; a < 2; a++) {
        if (fabs(dd[a]) < 1e-9) { if (oo[a] < lo[a] || oo[a] > hi[a]) return false; }
        else {
            double p = (lo[a] - oo[a]) / dd[a], q = (hi[a] - oo[a]) / dd[a];
            if (p > q) { double t = p; p = q; q = t; }
            if (p > t0) t0 = p;
            if (q < t1) t1 = q;
        }
    }
    if (t0 > t1) return false;
    double step = fmin(L->w / (L->nx - 1), L->d / (L->nz - 1)) * 0.5;
#define ABOVE(t) (o[1] + d[1] * (t) - land_height_at(L, o[0] + d[0] * (t), o[2] + d[2] * (t)))
    if (ABOVE(t0) < 0) return false;
    double prev = t0;
    for (double t = t0; t <= t1; t += step) {
        if (ABOVE(t) < 0) {
            double a = prev, b = t;
            for (int i = 0; i < 20; i++) { double m = (a + b) / 2; if (ABOVE(m) < 0) b = m; else a = m; }
            hit[0] = o[0] + d[0] * b; hit[1] = o[1] + d[1] * b; hit[2] = o[2] + d[2] * b;
            return true;
        }
        prev = t;
    }
#undef ABOVE
    return false;
}

// ---- drawn in 3D (on the CPU: a picture for a plugin's tab) --------------------------------------------------------

typedef struct land__cam { double eye[3], f[3], r[3], u[3], t, asp; } land__cam;
static void land__cam_of(const float cam[6], int w, int h, land__cam *c) {
    double cp = cos(cam[1]), d = cam[2];
    c->eye[0] = cam[3] + sin(cam[0]) * cp * d; c->eye[1] = cam[4] + sin(cam[1]) * d; c->eye[2] = cam[5] + cos(cam[0]) * cp * d;
    double f[3] = { cam[3] - c->eye[0], cam[4] - c->eye[1], cam[5] - c->eye[2] }, l = sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    for (int i = 0; i < 3; i++) c->f[i] = f[i] / (l > 1e-9 ? l : 1);
    double r[3] = { -c->f[2], 0, c->f[0] };   // (f x up)
    l = sqrt(r[0] * r[0] + r[2] * r[2]);
    if (l < 1e-9) { r[0] = 1; l = 1; }
    for (int i = 0; i < 3; i++) c->r[i] = r[i] / l;
    c->u[0] = c->r[1] * c->f[2] - c->r[2] * c->f[1]; c->u[1] = c->r[2] * c->f[0] - c->r[0] * c->f[2]; c->u[2] = c->r[0] * c->f[1] - c->r[1] * c->f[0];
    c->t = tan(50 * 3.14159265358979 / 180 / 2);
    c->asp = (double)w / (h > 0 ? h : 1);
}
static bool land__proj(const land__cam *c, int w, int h, const double p[3], float *sx, float *sy, float *iz) {
    double rel[3] = { p[0] - c->eye[0], p[1] - c->eye[1], p[2] - c->eye[2] };
    double z = rel[0] * c->f[0] + rel[1] * c->f[1] + rel[2] * c->f[2];
    if (z < 0.05) return false;
    double x = rel[0] * c->r[0] + rel[1] * c->r[1] + rel[2] * c->r[2], y = rel[0] * c->u[0] + rel[1] * c->u[1] + rel[2] * c->u[2];
    *sx = (float)((1 + x / (z * c->t * c->asp)) * w / 2);
    *sy = (float)((1 - y / (z * c->t)) * h / 2);
    if (iz) *iz = (float)(1 / z);
    return true;
}
bool land_project(const float cam[6], int w, int h, const double p[3], float *sx, float *sy) {
    land__cam c;
    land__cam_of(cam, w, h, &c);
    return land__proj(&c, w, h, p, sx, sy, NULL);
}
bool land_ground_at(const land *L, const float cam[6], int w, int h, float sx, float sy, double hit[3]) {
    land__cam c;
    land__cam_of(cam, w, h, &c);
    double nx = sx / w * 2 - 1, ny = 1 - sy / h * 2, d[3];
    for (int i = 0; i < 3; i++) d[i] = c.f[i] + (c.r[i] * nx * c.asp + c.u[i] * ny) * c.t;
    return land_ray(L, c.eye, d, 1e5, hit);
}

typedef struct land__vtx { float x, y, iz, r, g, b; } land__vtx;
static void land__tri(unsigned char *px, float *zb, int w, int h, const land__vtx *a, const land__vtx *b, const land__vtx *c) {
    float area = (b->x - a->x) * (c->y - a->y) - (b->y - a->y) * (c->x - a->x);
    if (fabsf(area) < 1e-6f) return;
    int x0 = (int)floorf(fminf(a->x, fminf(b->x, c->x))), x1 = (int)ceilf(fmaxf(a->x, fmaxf(b->x, c->x)));
    int y0 = (int)floorf(fminf(a->y, fminf(b->y, c->y))), y1 = (int)ceilf(fmaxf(a->y, fmaxf(b->y, c->y)));
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w - 1) x1 = w - 1;
    if (y1 > h - 1) y1 = h - 1;
    float ia = 1 / area;
    for (int y = y0; y <= y1; y++) {
        float py = y + 0.5f;
        for (int x = x0; x <= x1; x++) {
            float pxf = x + 0.5f;
            float w0 = ((b->x - pxf) * (c->y - py) - (b->y - py) * (c->x - pxf)) * ia;
            float w1 = ((c->x - pxf) * (a->y - py) - (c->y - py) * (a->x - pxf)) * ia;
            float w2 = 1 - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            float iz = a->iz * w0 + b->iz * w1 + c->iz * w2;
            int k = y * w + x;
            if (iz <= zb[k]) continue;
            zb[k] = iz;
            unsigned char *p = px + k * 4;
            p[0] = (unsigned char)(a->r * w0 + b->r * w1 + c->r * w2);
            p[1] = (unsigned char)(a->g * w0 + b->g * w1 + c->g * w2);
            p[2] = (unsigned char)(a->b * w0 + b->b * w1 + c->b * w2);
            p[3] = 255;
        }
    }
}

// a picture drawn on the CPU (land_view: landscape.h): a sky, a z-buffer, then the ground and triangles
bool land_view_begin(land_view *v, unsigned char *rgba, int w, int h, const float cam[6]) {
    memset(v, 0, sizeof *v);
    if (w < 1 || h < 1 || !rgba) return false;
    v->rgba = rgba; v->w = w; v->h = h;
    for (int y = 0; y < h; y++) {          // the sky: pale at the horizon, deeper above
        float t = (float)y / h;
        unsigned char r = (unsigned char)(70 + 90 * t), g = (unsigned char)(100 + 80 * t), b = (unsigned char)(150 + 70 * t);
        for (int x = 0; x < w; x++) { unsigned char *p = rgba + (y * w + x) * 4; p[0] = r; p[1] = g; p[2] = b; p[3] = 255; }
    }
    v->z = calloc((size_t)w * h, sizeof(float));
    land__cam c;
    land__cam_of(cam, w, h, &c);
    for (int i = 0; i < 3; i++) { v->eye[i] = c.eye[i]; v->f[i] = c.f[i]; v->r[i] = c.r[i]; v->u[i] = c.u[i]; }
    v->t = c.t; v->asp = c.asp;
    return v->z != NULL;
}
void land_view_end(land_view *v) { free(v->z); v->z = NULL; }
static bool land__vproj(const land_view *v, const double p[3], land__vtx *o) {
    land__cam c;
    for (int i = 0; i < 3; i++) { c.eye[i] = v->eye[i]; c.f[i] = v->f[i]; c.r[i] = v->r[i]; c.u[i] = v->u[i]; }
    c.t = v->t; c.asp = v->asp;
    return land__proj(&c, v->w, v->h, p, &o->x, &o->y, &o->iz);
}
static const double LAND_LIGHT[3] = { -0.4581, 0.8144, 0.3563 };   // (up, left, in front: normalised)
void land_view_tri(land_view *v, const double a[3], const double b[3], const double c[3], const float rgb[3]) {
    if (!v->z) return;
    land__vtx A, B, C;
    if (!land__vproj(v, a, &A) || !land__vproj(v, b, &B) || !land__vproj(v, c, &C)) return;   // (behind the eye: left out)
    double e1[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, e2[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
    double n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
    double l = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    double ndl = l > 1e-12 ? fabs(n[0] * LAND_LIGHT[0] + n[1] * LAND_LIGHT[1] + n[2] * LAND_LIGHT[2]) / l : 1;   // (both sides lit: blades, leaves)
    float sh = (float)(0.38 + 0.72 * ndl);
    A.r = B.r = C.r = fminf(255, rgb[0] * sh); A.g = B.g = C.g = fminf(255, rgb[1] * sh); A.b = B.b = C.b = fminf(255, rgb[2] * sh);
    land__tri(v->rgba, v->z, v->w, v->h, &A, &B, &C);
}
void land_view_ground(land_view *v, const land *L) {
    if (!v->z || !L || !L->h) return;
    int w = v->w, h = v->h;
    land__vtx *row = malloc(sizeof(land__vtx) * (size_t)L->nx * 2);
    bool *ok = malloc(sizeof(bool) * (size_t)L->nx * 2);
    if (!row || !ok) { free(row); free(ok); return; }
    double lx = LAND_LIGHT[0], ly = LAND_LIGHT[1], lz = LAND_LIGHT[2];
    double sx = L->w / (L->nx - 1), sz = L->d / (L->nz - 1);
    for (int j = 0; j < L->nz; j++) {
        land__vtx *cur = row + (j & 1) * L->nx;
        bool *cok = ok + (j & 1) * L->nx;
        for (int i = 0; i < L->nx; i++) {
            int k = j * L->nx + i;
            double p[3] = { -L->w / 2 + i * sx, L->h[k], -L->d / 2 + j * sz };
            cok[i] = land__vproj(v, p, &cur[i]);
            int i0 = i > 0 ? i - 1 : 0, i1 = i < L->nx - 1 ? i + 1 : L->nx - 1, j0 = j > 0 ? j - 1 : 0, j1 = j < L->nz - 1 ? j + 1 : L->nz - 1;
            double dx = (L->h[j * L->nx + i1] - L->h[j * L->nx + i0]) / ((i1 - i0) * sx), dz = (L->h[j1 * L->nx + i] - L->h[j0 * L->nx + i]) / ((j1 - j0) * sz);
            double nl = sqrt(dx * dx + 1 + dz * dz), ndl = (-dx * lx + ly - dz * lz) / nl;
            float sh = (float)(0.38 + 0.72 * (ndl > 0 ? ndl : 0));
            cur[i].r = fminf(255, L->c[k * 3] * sh); cur[i].g = fminf(255, L->c[k * 3 + 1] * sh); cur[i].b = fminf(255, L->c[k * 3 + 2] * sh);
        }
        if (!j) continue;
        land__vtx *prv = row + ((j - 1) & 1) * L->nx;
        bool *pok = ok + ((j - 1) & 1) * L->nx;
        for (int i = 0; i + 1 < L->nx; i++) {
            if (!pok[i] || !pok[i + 1] || !cok[i] || !cok[i + 1]) continue;
            land__tri(v->rgba, v->z, w, h, &prv[i], &prv[i + 1], &cur[i]);
            land__tri(v->rgba, v->z, w, h, &prv[i + 1], &cur[i + 1], &cur[i]);
        }
    }
    free(row); free(ok);
}

void land_render(const land *L, unsigned char *rgba, int w, int h, const float cam[6]) {
    land_view v;
    if (!land_view_begin(&v, rgba, w, h, cam)) { land_view_end(&v); return; }
    land_view_ground(&v, L);
    land_view_end(&v);
}
