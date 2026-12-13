// flock.c: boids (flock.h). The step is Replay's runtime/kernels/flock.c, which matched its Lua to the bit: the
// same neighbours in the same order (a grid of cells, each cell's boids in order), the same sums.
#include "flock.h"
#include "rmath.h"      // (sin, exp, pow...: the same bits everywhere, as Replay's Lua run with them)
#include "value.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static const double PI = 3.141592653589793;

void flock_defaults(flock_def *d) {
    *d = (flock_def){ .count = 60, .radius = 40, .separation = 1.6, .separation_radius = 16, .alignment = 1.0, .cohesion = 0.8,
                      .goal = 0.4, .wander = 0.3, .avoid = 3.0, .flee = 4.0, .flee_radius = 90, .leader = 0, .min_speed = 40,
                      .max_speed = 120, .max_force = 240, .size = 5, .field_w = 640, .field_h = 400, .edges = FLOCK_BOUNCE,
                      .color = { 220, 230, 255, 255 }, .color2 = { 120, 170, 255, 255 } };
}

void flock_check(flock_def *d) {
    if (d->count < 0) d->count = 0;
    if (d->count > 2000) d->count = 2000;
    if (d->min_speed < 0) d->min_speed = 0;
    if (d->max_speed < d->min_speed) d->max_speed = d->min_speed;
    if (!(d->field_w > 0)) d->field_w = 640;
    if (!(d->field_h > 0)) d->field_h = 400;
    if (d->edges < FLOCK_NONE || d->edges > FLOCK_WRAP) d->edges = FLOCK_BOUNCE;
}

static const char *const NAMES[] = { "birds", "fish", "bats", "bees", "sheep" };
static const char *const flock__LABELS[] = { "Birds", "Fish school", "Bats", "Bees", "Sheep" };
const char *flock_preset_name(int i) { return i >= 0 && i < 5 ? NAMES[i] : NULL; }
const char *flock_preset_label(int i) { return i >= 0 && i < 5 ? flock__LABELS[i] : NULL; }

bool flock_preset(flock_def *d, const char *name) {
    flock_defaults(d);
    if (!name || !strcmp(name, "birds")) return name != NULL;
#define C(a, r, g, b, al) (d->a[0] = r, d->a[1] = g, d->a[2] = b, d->a[3] = al)
    if (!strcmp(name, "fish")) {
        d->count = 90; d->radius = 30; d->separation = 1.2; d->separation_radius = 10; d->alignment = 1.6; d->cohesion = 1.2; d->wander = 0.15;
        d->min_speed = 50; d->max_speed = 90; d->max_force = 160; d->size = 6; C(color, 255, 190, 90, 255); C(color2, 255, 120, 60, 255);
    } else if (!strcmp(name, "bats")) {
        d->count = 40; d->radius = 50; d->separation = 2.0; d->separation_radius = 22; d->alignment = 0.4; d->cohesion = 0.6; d->wander = 1.2;
        d->min_speed = 70; d->max_speed = 160; d->max_force = 420; d->size = 6; C(color, 70, 60, 90, 255); C(color2, 130, 110, 150, 255);
    } else if (!strcmp(name, "bees")) {
        d->count = 70; d->radius = 25; d->separation = 1.4; d->separation_radius = 8; d->alignment = 0.2; d->cohesion = 1.8; d->goal = 1.2;
        d->wander = 1.6; d->min_speed = 30; d->max_speed = 110; d->max_force = 500; d->size = 3; C(color, 255, 220, 60, 255); C(color2, 60, 40, 10, 255);
    } else if (!strcmp(name, "sheep")) {
        d->count = 30; d->radius = 45; d->separation = 2.2; d->separation_radius = 18; d->alignment = 0.6; d->cohesion = 1.0; d->wander = 0.2;
        d->flee = 5.0; d->flee_radius = 110; d->min_speed = 0; d->max_speed = 45; d->max_force = 120; d->size = 8;
        C(color, 240, 240, 230, 255); C(color2, 200, 200, 190, 255);
    } else return false;
#undef C
    return true;
}

// ---- the file ----------------------------------------------------------------------------------------------------

static double flock__num(const value *o, const char *k, double def) { const value *v = value_get(o, k); return v && v->kind == V_NUM ? v->n : def; }
static void flock__rgba(const value *o, const char *k, uint8_t *c) {
    const value *v = value_get(o, k);
    if (!v || v->kind != V_LIST) return;
    for (int i = 0; i < 4 && i < v->count; i++)
        if (v->items[i].kind == V_NUM) c[i] = (uint8_t)SDL_clamp((int)v->items[i].n, 0, 255);
}

bool flock_parse(flock_def *d, const char *json5, char *err, int errcap) {
    flock_defaults(d);
    value o;
    char e[160];
    if (!value_parse(json5, &o, e, sizeof e)) { if (err) SDL_snprintf(err, errcap, "%s", e); return false; }
    d->count = (int)floor(flock__num(&o, "count", d->count));
#define F(k) d->k = flock__num(&o, #k, d->k)
    F(radius); F(separation); F(separation_radius); F(alignment); F(cohesion); F(goal); F(wander); F(avoid); F(flee);
    F(flee_radius); F(leader); F(min_speed); F(max_speed); F(max_force); F(size);
#undef F
    const value *field = value_get(&o, "field");
    if (field) { d->field_w = flock__num(field, "w", d->field_w); d->field_h = flock__num(field, "h", d->field_h); }
    const value *ed = value_get(&o, "edges");
    if (ed && ed->kind == V_STR) d->edges = !strcmp(ed->s, "wrap") ? FLOCK_WRAP : !strcmp(ed->s, "bounce") ? FLOCK_BOUNCE : FLOCK_NONE;
    flock__rgba(&o, "color", d->color);
    flock__rgba(&o, "color2", d->color2);
    value_free(&o);
    flock_check(d);
    return true;
}

bool flock_load(flock_def *d, const char *path, char *err, int errcap) {
    char *text = SDL_LoadFile(path, NULL);
    if (!text) { if (err) SDL_snprintf(err, errcap, "%s", SDL_GetError()); flock_defaults(d); return false; }
    bool ok = flock_parse(d, text, err, errcap);
    SDL_free(text);
    return ok;
}

static double flock__r4(double v) { return round(v * 10000) / 10000; }
static value color(const uint8_t *c) { value l = value_list(); for (int i = 0; i < 4; i++) value_push(&l, value_num(c[i])); return l; }

bool flock_save(const flock_def *d, const char *path) {
    value o = value_obj();
    value_set(&o, "alignment", value_num(flock__r4(d->alignment)));
    value_set(&o, "avoid", value_num(flock__r4(d->avoid)));
    value_set(&o, "cohesion", value_num(flock__r4(d->cohesion)));
    value_set(&o, "color", color(d->color));
    value_set(&o, "color2", color(d->color2));
    value_set(&o, "count", value_num(d->count));
    value_set(&o, "edges", value_str(d->edges == FLOCK_WRAP ? "wrap" : d->edges == FLOCK_BOUNCE ? "bounce" : "none"));
    value f = value_obj();
    value_set(&f, "h", value_num(flock__r4(d->field_h)));
    value_set(&f, "w", value_num(flock__r4(d->field_w)));
    value_set(&o, "field", f);
    value_set(&o, "flee", value_num(flock__r4(d->flee)));
    value_set(&o, "flee_radius", value_num(flock__r4(d->flee_radius)));
    value_set(&o, "goal", value_num(flock__r4(d->goal)));
    value_set(&o, "leader", value_num(flock__r4(d->leader)));
    value_set(&o, "max_force", value_num(flock__r4(d->max_force)));
    value_set(&o, "max_speed", value_num(flock__r4(d->max_speed)));
    value_set(&o, "min_speed", value_num(flock__r4(d->min_speed)));
    value_set(&o, "radius", value_num(flock__r4(d->radius)));
    value_set(&o, "separation", value_num(flock__r4(d->separation)));
    value_set(&o, "separation_radius", value_num(flock__r4(d->separation_radius)));
    value_set(&o, "size", value_num(flock__r4(d->size)));
    value_set(&o, "wander", value_num(flock__r4(d->wander)));
    char *body = value_write(&o);
    value_free(&o);
    const char *head = "// a flock (plugins/flock; editor/engine/flock.h says what each is)\n";
    size_t nh = strlen(head), nb = strlen(body);
    char *t = malloc(nh + nb + 1);
    memcpy(t, head, nh);
    memcpy(t + nh, body, nb + 1);
    free(body);
    bool ok = SDL_SaveFile(path, t, nh + nb);
    free(t);
    return ok;
}

// ---- the boids ---------------------------------------------------------------------------------------------------

static double flock__rng(flock *f) { f->seed = fmod(f->seed * 16807, 2147483647); return f->seed / 2147483647; }

void flock_init(flock *f, const flock_def *d, int seed, int count) {
    memset(f, 0, sizeof *f);
    f->seed = (double)((seed < 1 ? 1 : seed) % 2147483647);
    if (f->seed == 0) f->seed = 1;
    flock_resize(f, d, count < 0 ? d->count : count);
}

void flock_resize(flock *f, const flock_def *d, int count) {   // (Replay's flock.new: x, y, a, the shade, in its order)
    if (count < 0) count = 0;
    if (count > 2000) count = 2000;
    int old = f->n;
    f->b = realloc(f->b, sizeof(double) * 5 * (count ? count : 1));
    double W = d->field_w, H = d->field_h;
    for (int i = old; i < count; i++) {
        double a = flock__rng(f) * 2 * PI, s = d->min_speed + (d->max_speed - d->min_speed) * 0.5;
        double *b = f->b + i * 5;
        b[0] = (flock__rng(f) - 0.5) * W * 0.8;
        b[1] = (flock__rng(f) - 0.5) * H * 0.8;
        b[2] = rp_cos(a) * s;
        b[3] = rp_sin(a) * s;
        b[4] = flock__rng(f);
    }
    f->n = count;
}

void flock_free(flock *f) { free(f->b); memset(f, 0, sizeof *f); }

typedef struct { double fx, fy, speed, vx, vy; } steer_t;
static void steer(steer_t *s, double tx, double ty, double w) {
    double l = sqrt(tx * tx + ty * ty);
    if (l == 0 || w == 0) return;
    double dvx = tx / l * s->speed - s->vx, dvy = ty / l * s->speed - s->vy;
    s->fx = s->fx + dvx * w; s->fy = s->fy + dvy * w;
}
static double fmod1(double a) { double m = fmod(a, 1.0); if (m < 0) m += 1; return m; }   // (Lua's a % 1)

typedef struct { int64_t key; int head; } cell_t;
static unsigned cell_at(const cell_t *c, unsigned hn, int64_t key) {
    unsigned s = (unsigned)(((uint64_t)key * 0x9E3779B97F4A7C15ULL) >> 40) & (hn - 1);
    while (c[s].head >= 0 && c[s].key != key) s = (s + 1) & (hn - 1);
    return s;
}

void flock_step(flock *f, const flock_def *d, double dt, const flock_opts *opts) {
    static const flock_opts none = { 0 };
    if (!opts) opts = &none;
    if (dt > 1.0 / 20) dt = 1.0 / 20;
    if (dt <= 0) return;
    f->t += dt;
    int n = f->n;
    double *b = f->b;
    double cs = fmax(8, d->radius);
    unsigned hn = 64;
    while (hn < (unsigned)n * 2) hn *= 2;
    cell_t *cells = malloc(sizeof(cell_t) * hn);
    int *next = malloc(sizeof(int) * (n > 0 ? n : 1));
    double *acc = malloc(sizeof(double) * 2 * (n > 0 ? n : 1));
    for (unsigned i = 0; i < hn; i++) cells[i].head = -1;
    for (int i = n - 1; i >= 0; i--) {
        int64_t key = (int64_t)floor(b[i * 5] / cs) * 1048576 + (int64_t)floor(b[i * 5 + 1] / cs);
        unsigned s = cell_at(cells, hn, key);
        cells[s].key = key; next[i] = cells[s].head; cells[s].head = i;
    }
    double R2 = d->radius * d->radius, SR = d->separation_radius, SR2 = SR * SR;
    double W = d->field_w / 2, H = d->field_h / 2;
    bool lead = d->leader > 0 && opts->leader;
    double tx = lead ? opts->lx : opts->gx, ty = lead ? opts->ly : opts->gy, tw = lead ? d->leader : opts->goal ? d->goal : 0;
    int64_t sd = (int64_t)f->seed;
    for (int i = 0; i < n; i++) {
        double *bi = b + i * 5;
        double x = bi[0], y = bi[1];
        int64_t cx = (int64_t)floor(x / cs), cy = (int64_t)floor(y / cs);
        int nn = 0, ns = 0;
        double ax = 0, ay = 0, mx = 0, my = 0, sx = 0, sy = 0;
        for (int64_t gy = cy - 1; gy <= cy + 1; gy++)
            for (int64_t gx = cx - 1; gx <= cx + 1; gx++) {
                unsigned s = cell_at(cells, hn, gx * 1048576 + gy);
                for (int j = cells[s].head; j >= 0; j = next[j]) {
                    if (j == i) continue;
                    const double *o = b + j * 5;
                    double dx = o[0] - x, dy = o[1] - y, d2 = dx * dx + dy * dy;
                    if (d2 < R2) {
                        nn++;
                        ax = ax + o[2]; ay = ay + o[3];
                        mx = mx + o[0]; my = my + o[1];
                        if (d2 < SR2 && d2 > 0) {
                            double l = sqrt(d2);
                            sx = sx - dx / l * (1 - l / SR); sy = sy - dy / l * (1 - l / SR);
                            ns++;
                        }
                    }
                }
            }
        steer_t st = { 0, 0, d->max_speed, bi[2], bi[3] };
        if (nn > 0) {
            steer(&st, ax / nn, ay / nn, d->alignment);
            steer(&st, mx / nn - x, my / nn - y, d->cohesion);
        }
        if (ns > 0) steer(&st, sx, sy, d->separation * 1.5);
        if (tw > 0) steer(&st, tx - x, ty - y, tw);
        if (d->wander > 0) {
            sd = (sd * 16807) % 2147483647;
            bi[4] = fmod1(bi[4] + ((double)sd / 2147483647.0 - 0.5) * 0.6 * dt * 4);
            double a = bi[4] * 2 * PI + f->t * 0.5;
            steer(&st, rp_cos(a), rp_sin(a), d->wander * 0.5);
        }
        for (int k = 0; k < opts->np; k++) {
            double dx = x - opts->predators[k * 2], dy = y - opts->predators[k * 2 + 1], d2 = dx * dx + dy * dy;
            if (d2 < d->flee_radius * d->flee_radius) {
                double kk = 1 - sqrt(d2) / d->flee_radius;
                steer(&st, dx, dy, d->flee * kk * 2);
            }
        }
        for (int k = 0; k < opts->no; k++) {
            double dx = x - opts->obstacles[k * 3], dy = y - opts->obstacles[k * 3 + 1], l = sqrt(dx * dx + dy * dy);
            double r = opts->obstacles[k * 3 + 2] + SR;
            if (l < r * 1.6 && l > 0) steer(&st, dx, dy, d->avoid * (1 - (l - r) / (r * 0.6)));
        }
        if (d->edges == FLOCK_BOUNCE) {
            double m = d->radius;
            if (x < -W + m) steer(&st, 1, 0, d->avoid * (1 - (x + W) / m));
            if (x > W - m) steer(&st, -1, 0, d->avoid * (1 - (W - x) / m));
            if (y < -H + m) steer(&st, 0, 1, d->avoid * (1 - (y + H) / m));
            if (y > H - m) steer(&st, 0, -1, d->avoid * (1 - (H - y) / m));
        }
        double l = sqrt(st.fx * st.fx + st.fy * st.fy), m = d->max_force;
        if (l > m && l > 0) { acc[i * 2] = st.fx / l * m; acc[i * 2 + 1] = st.fy / l * m; }
        else { acc[i * 2] = st.fx; acc[i * 2 + 1] = st.fy; }
    }
    f->seed = (double)sd;
    for (int i = 0; i < n; i++) {
        double *bi = b + i * 5;
        double vx = bi[2] + acc[i * 2] * dt, vy = bi[3] + acc[i * 2 + 1] * dt;
        double l = sqrt(vx * vx + vy * vy);
        if (l > d->max_speed) { vx = vx / l * d->max_speed; vy = vy / l * d->max_speed; }
        else if (l < d->min_speed && l > 0) { vx = vx / l * d->min_speed; vy = vy / l * d->min_speed; }
        double nx = bi[0] + vx * dt, ny = bi[1] + vy * dt;
        if (d->edges == FLOCK_WRAP) {
            if (nx < -W) nx = nx + 2 * W; else if (nx > W) nx = nx - 2 * W;
            if (ny < -H) ny = ny + 2 * H; else if (ny > H) ny = ny - 2 * H;
        } else {
            if (nx < -W) { nx = -W; vx = fabs(vx); } else if (nx > W) { nx = W; vx = -fabs(vx); }
            if (ny < -H) { ny = -H; vy = fabs(vy); } else if (ny > H) { ny = H; vy = -fabs(vy); }
        }
        bi[0] = nx; bi[1] = ny; bi[2] = vx; bi[3] = vy;
    }
    free(cells); free(next); free(acc);
}

void flock_look(const flock *f, const flock_def *d, int i, float *t, uint8_t c[4]) {
    const double *b = f->b + i * 5;
    double vx = b[2], vy = b[3], l = sqrt(vx * vx + vy * vy), ux = 1, uy = 0, s = d->size;
    if (l > 0) { ux = vx / l; uy = vy / l; }
    double x = b[0], y = b[1];
    t[0] = (float)(x + ux * s); t[1] = (float)(y + uy * s);
    t[2] = (float)(x - ux * s * 0.6 - uy * s * 0.45); t[3] = (float)(y - uy * s * 0.6 + ux * s * 0.45);
    t[4] = (float)(x - ux * s * 0.6 + uy * s * 0.45); t[5] = (float)(y - uy * s * 0.6 - ux * s * 0.45);
    double k = b[4];
    for (int j = 0; j < 3; j++) c[j] = (uint8_t)floor(d->color[j] + (d->color2[j] - d->color[j]) * k);
    c[3] = d->color[3];
}
