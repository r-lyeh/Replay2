// gen.c: level generators (gen.h): Replay's plugins/terrain (its gen.c, as it is) and plugins/dungeon (gen.lua, in C)
#include "gen.h"
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// ---- terrain: Replay's plugins/terrain/gen.c ------------------------------------------------------------------
// the settings (gen.lua's): P[...]; the tiles (gen.lua's M.TILE): P[T_...]
enum { P_SEED, P_W, P_H, P_SCALE, P_OCTAVES, P_ISLAND, P_WATER, P_BEACH, P_HILLS, P_SNOW, P_DRY, P_TREES, P_FLOWERS, P_SHORES,
       T_WATER, T_SAND, T_GRASS, T_DIRT, T_STONE, T_SNOW, T_BUSH, T_ROCK, T_CACTUS, T_RED, T_YELLOW, T_TALL, T_SHORE, P_COUNT };
enum { K_WATER, K_SAND, K_GRASS, K_DIRT, K_STONE, K_SNOW };

static int64_t gen__lmod(int64_t a, int64_t m) { int64_t r = a % m; return r < 0 ? r + m : r; }   // (Lua's %)

static double gen__lat(int64_t seed, int64_t ix, int64_t iy) {
    int64_t h = gen__lmod(ix * 73856093 + iy * 19349663 + seed * 83492791, 2147483647);
    if (h <= 0) h = h + 2147483646;
    for (int k = 0; k < 3; k++) h = (h * 16807) % 2147483647;
    return (double)h / 2147483647.0;
}
static double gen__smooth(double t) { return t * t * (3 - 2 * t); }
static double gen__noise(int64_t seed, double x, double y) {
    double fx0 = floor(x), fy0 = floor(y);
    int64_t ix = (int64_t)fx0, iy = (int64_t)fy0;
    double fx = gen__smooth(x - fx0), fy = gen__smooth(y - fy0);
    double a = gen__lat(seed, ix, iy), b = gen__lat(seed, ix + 1, iy), c = gen__lat(seed, ix, iy + 1), d = gen__lat(seed, ix + 1, iy + 1);
    return (a + (b - a) * fx) * (1 - fy) + (c + (d - c) * fx) * fy;
}
static double gen__fbm(int64_t seed, double x, double y, int octaves) {
    double v = 0, amp = 1, freq = 1, total = 0;
    for (int o = 1; o <= octaves; o++) {
        v = v + gen__noise(seed, x * freq + o * 31.7, y * freq + o * 17.3) * amp;
        total = total + amp;
        amp = amp * 0.5; freq = freq * 2;
    }
    return v / total;
}

static void gen__hex2(uint8_t *o, int v) {             // (string.format("%02x", v); -1: "..")
    static const char D[] = "0123456789abcdef";
    if (v < 0) { o[0] = '.'; o[1] = '.'; return; }
    o[0] = (uint8_t)D[(v >> 4) & 15]; o[1] = (uint8_t)D[v & 15];
}

// the map: text gets the ground's rows then the decor's (each W * 2 characters, H rows each: 4 * W * H); counts[0]:
// water cells, counts[1]: bushes. -> 1 (0: out of memory)
static int ter_gen(uint8_t *text, const double *P, int *counts) {
    int W = (int)P[P_W], H = (int)P[P_H], oct = (int)P[P_OCTAVES];
    int64_t s0 = (int64_t)P[P_SEED];
    double scale = P[P_SCALE], water = P[P_WATER], beach = P[P_BEACH], hills = P[P_HILLS], snow = P[P_SNOW], dry = P[P_DRY];
    double trees_p = P[P_TREES], flowers = P[P_FLOWERS];
    int n = W * H;
    uint8_t *kind = (uint8_t *)malloc(n);
    int *ground = (int *)malloc(sizeof(int) * n), *decor = (int *)malloc(sizeof(int) * n);
    if (!kind || !ground || !decor) { free(kind); free(ground); free(decor); return 0; }
    int64_t seed = gen__lmod(s0, 2147483647);
    if (seed <= 0) seed = seed + 2147483646;
    int wet = 0, trees = 0;
    static const int TK[6] = { T_WATER, T_SAND, T_GRASS, T_DIRT, T_STONE, T_SNOW };
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            int i = y * W + x;
            double hgt = gen__fbm(s0, x / scale, y / scale, oct);
            hgt = (hgt - 0.5) * 1.6 + 0.5;
            if (P[P_ISLAND] != 0) {
                double dx = (x + 0.5) / W * 2 - 1, dy = (y + 0.5) / H * 2 - 1;
                double d = sqrt(dx * dx + dy * dy) / sqrt(2.0);
                hgt = hgt - d * d * 0.8 + 0.16;
                if (x < 2 || y < 2 || x >= W - 2 || y >= H - 2) hgt = fmin(hgt, water - 0.01);
            }
            int k;
            if (hgt < water) k = K_WATER;
            else if (hgt < water + beach) k = K_SAND;
            else if (hgt >= snow) k = K_SNOW;
            else if (hgt >= hills) k = K_STONE;
            else k = (gen__fbm(s0 + 7919, x / scale * 0.7 + 100, y / scale * 0.7 + 100, 3) - 0.5) * 1.8 + 0.5 < dry ? K_DIRT : K_GRASS;
            kind[i] = (uint8_t)k;
            ground[i] = (int)P[TK[k]];
            decor[i] = -1;
            if (k == K_WATER) wet++;
            seed = (seed * 16807) % 2147483647;
            double r = (double)seed / 2147483647.0;
            if (k == K_GRASS) {
                if (r < trees_p * 0.5) { decor[i] = (int)P[T_BUSH]; trees++; }
                else if (r < trees_p * 0.5 + flowers) {
                    seed = (seed * 16807) % 2147483647;
                    double f = (double)seed / 2147483647.0;
                    decor[i] = (int)(f < 0.35 ? P[T_RED] : f < 0.7 ? P[T_YELLOW] : P[T_TALL]);
                }
            } else if (k == K_DIRT && r < trees_p * 0.08) decor[i] = (int)P[T_CACTUS];
            else if (k == K_STONE && r < 0.06) decor[i] = (int)P[T_ROCK];
        }
    if (P[P_SHORES] != 0) {                        // (auto-tiles: the blob rule, water beside it; off the map: water)
        int at[256], seen[256] = { 0 }, nb = 0;    // (plugins/tilemap/map.lua's 47: a mask's place among them)
        for (int m = 0; m < 256; m++) {
            int r = (m & 1) + (m & 4) + (m & 16) + (m & 64);
            if ((m & 2) && (m & 1) && (m & 4)) r += 2;
            if ((m & 8) && (m & 4) && (m & 16)) r += 8;
            if ((m & 32) && (m & 16) && (m & 64)) r += 32;
            if ((m & 128) && (m & 64) && (m & 1)) r += 128;
            seen[r] = 1;
        }
        for (int m = 0; m < 256; m++) at[m] = seen[m] ? nb++ : 0;
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                if (kind[y * W + x] != K_WATER) continue;
                bool w8[3][3];                     // (w8[dy + 1][dx + 1]: water there)
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        int ax = x + dx, ay = y + dy;
                        w8[dy + 1][dx + 1] = ax < 0 || ay < 0 || ax >= W || ay >= H || kind[ay * W + ax] == K_WATER;
                    }
                bool N = w8[0][1], E = w8[1][2], S = w8[2][1], Wd = w8[1][0];
                int m = (N ? 1 : 0) + (E ? 4 : 0) + (S ? 16 : 0) + (Wd ? 64 : 0) + ((N && E && w8[0][2]) ? 2 : 0) + ((E && S && w8[2][2]) ? 8 : 0)
                      + ((S && Wd && w8[2][0]) ? 32 : 0) + ((Wd && N && w8[0][0]) ? 128 : 0);
                ground[y * W + x] = (int)P[T_SHORE] + at[m];
            }
    }
    for (int i = 0; i < n; i++) { gen__hex2(text + i * 2, ground[i]); gen__hex2(text + 2 * n + i * 2, decor[i]); }
    counts[0] = wet; counts[1] = trees;
    free(kind); free(ground); free(decor);
    return 1;
}


static double gen__num(const value *s, const char *k, double def) { const value *v = s ? value_get(s, k) : NULL; return v && v->kind == V_NUM ? v->n : v && v->kind == V_BOOL ? (v->b ? 1 : 0) : def; }
static double gen__clamp(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }
static value gen__rows(const int *cells, int W, int H) {   // (two hex digits a cell, ".." none)
    value rows = value_list();
    char *line = malloc((size_t)W * 2 + 1);
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) gen__hex2((uint8_t *)line + x * 2, cells ? cells[y * W + x] : -1);
        line[W * 2] = 0;
        value_push(&rows, value_str(line));
    }
    free(line);
    return rows;
}
static value gen__layer(const char *name, value rows) { value l = value_obj(); value_set(&l, "name", value_str(name)); value_set(&l, "rows", rows); return l; }

bool gen_terrain(const value *s, value *out) {
    double P[P_COUNT];
    P[P_SEED] = floor(gen__num(s, "seed", 1));
    P[P_W] = floor(gen__clamp(gen__num(s, "w", 64), 8, 256)); P[P_H] = floor(gen__clamp(gen__num(s, "h", 48), 8, 256));
    P[P_SCALE] = gen__clamp(gen__num(s, "scale", 16), 2, 128); P[P_OCTAVES] = floor(gen__clamp(gen__num(s, "octaves", 4), 1, 6));
    P[P_ISLAND] = gen__num(s, "island", 1); P[P_WATER] = gen__clamp(gen__num(s, "water", 0.38), 0, 1);
    P[P_BEACH] = gen__clamp(gen__num(s, "beach", 0.04), 0, 0.2); P[P_HILLS] = gen__clamp(gen__num(s, "hills", 0.72), 0, 1);
    P[P_SNOW] = gen__clamp(gen__num(s, "snow", 0.86), 0, 1); P[P_DRY] = gen__clamp(gen__num(s, "dry", 0.2), 0, 1);
    P[P_TREES] = gen__clamp(gen__num(s, "trees", 0.25), 0, 1); P[P_FLOWERS] = gen__clamp(gen__num(s, "flowers", 0.05), 0, 1);
    P[P_SHORES] = gen__num(s, "shores", 1);
    P[T_WATER] = 8; P[T_SAND] = 4; P[T_GRASS] = 0; P[T_DIRT] = 1; P[T_STONE] = 2; P[T_SNOW] = 6; P[T_BUSH] = 52; P[T_ROCK] = 51;
    P[T_CACTUS] = 48; P[T_RED] = 44; P[T_YELLOW] = 45; P[T_TALL] = 47; P[T_SHORE] = 64;
    int W = (int)P[P_W], H = (int)P[P_H], n = W * H, counts[2] = { 0, 0 };
    uint8_t *text = malloc((size_t)n * 4);
    if (!text || !ter_gen(text, P, counts)) { free(text); return false; }
    value g = value_list(), d = value_list();
    char *line = malloc((size_t)W * 2 + 1);
    for (int y = 0; y < H; y++) {
        memcpy(line, text + y * 2 * W, (size_t)W * 2); line[W * 2] = 0; value_push(&g, value_str(line));
        memcpy(line, text + 2 * n + y * 2 * W, (size_t)W * 2); line[W * 2] = 0; value_push(&d, value_str(line));
    }
    free(line); free(text);
    *out = value_obj();
    value_set(out, "w", value_num(W)); value_set(out, "h", value_num(H)); value_set(out, "tile", value_num(16));
    value ls = value_list();
    value_push(&ls, gen__layer("ground", g)); value_push(&ls, gen__layer("decor", d));
    value_set(out, "layers", ls);
    value_set(out, "land", value_num(floor((n - counts[0]) * 100.0 / n + 0.5)));
    value_set(out, "water", value_num(floor(counts[0] * 100.0 / n + 0.5)));
    value_set(out, "trees", value_num(counts[1]));
    return true;
}

// ---- dungeon: Replay's plugins/dungeon/gen.lua ----------------------------------------------------------------
typedef struct gen__room { int x, y, w, h, cx, cy; } gen__room;
typedef struct gen__d { int64_t seed; int W, H; char *kind; int *ground, *decor; } gen__d;   // kind: 0 none, 'r' room, 'c' corridor, 'w' wall
static double gd_rnd(gen__d *g) { g->seed = (g->seed * 16807) % 2147483647; return (double)g->seed / 2147483647.0; }
static int gd_ri(gen__d *g, int a, int b) { return a + (int)floor(gd_rnd(g) * (b - a + 1)); }
static bool gd_is(const gen__d *g, int x, int y, char k) { return x >= 0 && y >= 0 && x < g->W && y < g->H && g->kind[y * g->W + x] == k; }
static void gd_cell(gen__d *g, int x, int y) { if (x >= 1 && y >= 1 && x < g->W - 1 && y < g->H - 1 && g->kind[y * g->W + x] != 'r') g->kind[y * g->W + x] = 'c'; }
static void gd_dig(gen__d *g, int x0, int y0, int x1, int y1) {
    bool hfirst = gd_rnd(g) < 0.5;
    int x = x0, y = y0;
    for (int pass = 0; pass < 2; pass++) {
        if ((pass == 0) == hfirst) while (x != x1) { x += x1 > x ? 1 : -1; gd_cell(g, x, y); }
        else while (y != y1) { y += y1 > y ? 1 : -1; gd_cell(g, x, y); }
    }
}
bool gen_dungeon(const value *s, value *out) {
    static const struct { const char *name; int floor, corridor, wall, wall_auto; } THEMES[] = {
        { "stone", 22, 3, 21, 111 }, { "cave", 1, 5, 2, -1 }, { "crypt", 3, 13, 61, -1 }, { "wood", 16, 16, 17, -1 } };
    enum { TORCH = 50, CRATE = 39, BARREL = 40, DOOR = 41 };
    gen__d g;
    g.W = (int)gen__clamp(floor(gen__num(s, "w", 48)), 12, 256);
    g.H = (int)gen__clamp(floor(gen__num(s, "h", 32)), 12, 256);
    int rmin = (int)gen__clamp(floor(gen__num(s, "room_min", 4)), 3, 30);
    int rmax = (int)gen__clamp(floor(gen__num(s, "room_max", 9)), rmin, 40);
    int nrooms = (int)gen__clamp(floor(gen__num(s, "rooms", 9)), 1, 80);
    double loops = gen__num(s, "loops", 0.25), torches = gen__num(s, "torches", 0.12), clutter = gen__num(s, "clutter", 0.08);
    bool doors = gen__num(s, "doors", 1) != 0, auto_walls = gen__num(s, "auto_walls", 1) != 0;
    const value *tv = s ? value_get(s, "theme") : NULL;
    int th = 0;
    for (int i = 0; i < 4; i++) if (tv && tv->kind == V_STR && !strcmp(tv->s, THEMES[i].name)) th = i;
    int64_t sd = (int64_t)floor(gen__num(s, "seed", 1)) % 2147483647;
    if (sd <= 0) sd += 2147483646;
    g.seed = sd;
    int W = g.W, H = g.H, n = W * H;
    g.kind = calloc((size_t)n, 1); g.ground = malloc(sizeof(int) * (size_t)n); g.decor = malloc(sizeof(int) * (size_t)n);
    for (int i = 0; i < n; i++) g.ground[i] = g.decor[i] = -1;
    gen__room rooms[80];
    int nr = 0;
    for (int t = 0; t < nrooms * 12 && nr < nrooms; t++) {   // rooms: placed at random, apart (a cell of wall between)
        int rw = gd_ri(&g, rmin, rmax), rh = gd_ri(&g, rmin, rmax);
        if (rw < W - 2 && rh < H - 2) {
            int x = gd_ri(&g, 1, W - rw - 1), y = gd_ri(&g, 1, H - rh - 1);
            bool ok = true;
            for (int i = 0; i < nr && ok; i++) { gen__room *r = &rooms[i]; if (x <= r->x + r->w + 1 && r->x <= x + rw + 1 && y <= r->y + r->h + 1 && r->y <= y + rh + 1) ok = false; }
            if (ok) rooms[nr++] = (gen__room){ x, y, rw, rh, x + rw / 2, y + rh / 2 };
        }
    }
    for (int i = 0; i < nr; i++) for (int y = rooms[i].y; y < rooms[i].y + rooms[i].h; y++) for (int x = rooms[i].x; x < rooms[i].x + rooms[i].w; x++) g.kind[y * W + x] = 'r';
    int corridors = 0;
    for (int i = 1; i < nr; i++) {        // corridors: each room to its nearest already joined, then loops
        int best = 0; double bd = 1e30;
        for (int q = 0; q < i; q++) { double dd = pow(rooms[q].cx - rooms[i].cx, 2) + pow(rooms[q].cy - rooms[i].cy, 2); if (dd < bd) { best = q; bd = dd; } }
        gd_dig(&g, rooms[i].cx, rooms[i].cy, rooms[best].cx, rooms[best].cy);
        corridors++;
    }
    int extra = (int)floor(nr * loops + 0.5);
    for (int e = 0; e < extra && nr >= 3; e++) {
        int a = gd_ri(&g, 1, nr) - 1, b = gd_ri(&g, 1, nr) - 1;
        if (a != b) { gd_dig(&g, rooms[a].cx, rooms[a].cy, rooms[b].cx, rooms[b].cy); corridors++; }
    }
    for (int i = 0; i < n; i++) g.ground[i] = g.kind[i] == 'r' ? THEMES[th].floor : g.kind[i] == 'c' ? THEMES[th].corridor : -1;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {   // walls round the floor
        if (g.kind[y * W + x]) continue;
        bool near = false;
        for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) if (gd_is(&g, x + dx, y + dy, 'r') || gd_is(&g, x + dx, y + dy, 'c')) near = true;
        if (near) { g.kind[y * W + x] = 'w'; g.ground[y * W + x] = THEMES[th].wall; }
    }
    if (doors)
        for (int y = 1; y < H - 1; y++) for (int x = 1; x < W - 1; x++) {
            if (!gd_is(&g, x, y, 'c')) continue;
            bool by_room = gd_is(&g, x - 1, y, 'r') || gd_is(&g, x + 1, y, 'r') || gd_is(&g, x, y - 1, 'r') || gd_is(&g, x, y + 1, 'r');
            bool gate = (gd_is(&g, x - 1, y, 'w') && gd_is(&g, x + 1, y, 'w')) || (gd_is(&g, x, y - 1, 'w') && gd_is(&g, x, y + 1, 'w'));
            if (by_room && gate) g.decor[y * W + x] = DOOR;
        }
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        if (gd_is(&g, x, y, 'w') && (gd_is(&g, x, y + 1, 'r') || gd_is(&g, x + 1, y, 'r') || gd_is(&g, x - 1, y, 'r')) && gd_rnd(&g) < torches) g.decor[y * W + x] = TORCH;
        else if (gd_is(&g, x, y, 'r') && g.decor[y * W + x] < 0) {
            bool edge = gd_is(&g, x - 1, y, 'w') || gd_is(&g, x + 1, y, 'w') || gd_is(&g, x, y - 1, 'w') || gd_is(&g, x, y + 1, 'w');
            if (edge && gd_rnd(&g) < clutter) g.decor[y * W + x] = gd_rnd(&g) < 0.5 ? CRATE : BARREL;
        }
    }
    if (auto_walls && THEMES[th].wall_auto >= 0) {   // (auto-tiles: the blob rule, a wall beside it; off the map: one)
        int at[256], seen[256] = { 0 }, nb = 0;
        for (int m = 0; m < 256; m++) {
            int r = (m & 1) + (m & 4) + (m & 16) + (m & 64);
            if ((m & 2) && (m & 1) && (m & 4)) r += 2;
            if ((m & 8) && (m & 4) && (m & 16)) r += 8;
            if ((m & 32) && (m & 16) && (m & 64)) r += 32;
            if ((m & 128) && (m & 64) && (m & 1)) r += 128;
            seen[r] = 1;
        }
        for (int m = 0; m < 256; m++) at[m] = seen[m] ? nb++ : 0;
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
            if (g.kind[y * W + x] != 'w') continue;
            #define WL(dx, dy) (x + (dx) < 0 || y + (dy) < 0 || x + (dx) >= W || y + (dy) >= H || g.kind[(y + (dy)) * W + x + (dx)] == 'w')
            bool N = WL(0, -1), E = WL(1, 0), S = WL(0, 1), Wd = WL(-1, 0);
            int m = (N ? 1 : 0) + (E ? 4 : 0) + (S ? 16 : 0) + (Wd ? 64 : 0) + ((N && E && WL(1, -1)) ? 2 : 0) + ((E && S && WL(1, 1)) ? 8 : 0)
                  + ((S && Wd && WL(-1, 1)) ? 32 : 0) + ((Wd && N && WL(-1, -1)) ? 128 : 0);
            #undef WL
            g.ground[y * W + x] = THEMES[th].wall_auto + at[m];
        }
    }
    *out = value_obj();
    value_set(out, "w", value_num(W)); value_set(out, "h", value_num(H)); value_set(out, "tile", value_num(16));
    value ls = value_list();
    value_push(&ls, gen__layer("ground", gen__rows(g.ground, W, H))); value_push(&ls, gen__layer("decor", gen__rows(g.decor, W, H)));
    value_set(out, "layers", ls);
    value rl = value_list();
    for (int i = 0; i < nr; i++) {
        value r = value_obj();
        value_set(&r, "x", value_num(rooms[i].x)); value_set(&r, "y", value_num(rooms[i].y)); value_set(&r, "w", value_num(rooms[i].w));
        value_set(&r, "h", value_num(rooms[i].h)); value_set(&r, "cx", value_num(rooms[i].cx)); value_set(&r, "cy", value_num(rooms[i].cy));
        value_push(&rl, r);
    }
    value_set(out, "rooms", rl);
    value_set(out, "corridors", value_num(corridors));
    free(g.kind); free(g.ground); free(g.decor);
    return true;
}
