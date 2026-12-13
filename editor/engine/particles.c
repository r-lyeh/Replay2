// particles.c: particle effects (see particles.h)
#include "particles.h"
#include "value.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const fx_def DEFAULTS = {
    .rate = 40, .duration = 0, .radius = 8, .width = 32, .height = 8, .angle = -90, .spread = 20, .drag = 0, .size_var = 0.2f,
    .burst = 0, .max = 400, .shape = FX_POINT, .blend = FX_ALPHA, .loop = true, .square = false,
    .life = { 0.8f, 1.4f }, .speed = { 60, 120 }, .gravity = { 0, 0 }, .spin = { 0, 0 }, .size = { 10, 2 },
    .color = { { 255, 220, 120, 255 }, { 255, 80, 20, 0 } },
};

void fx_defaults(fx_def *d) { *d = DEFAULTS; }

void fx_check(fx_def *d) {
    if (!(d->rate >= 0)) d->rate = 0;
    if (d->burst < 0) d->burst = 0;
    if (!(d->duration >= 0)) d->duration = 0;
    if (!(d->drag >= 0)) d->drag = 0;
    d->max = d->max < 1 ? 1 : d->max > 20000 ? 20000 : d->max;
    d->size_var = d->size_var < 0 ? 0 : d->size_var > 1 ? 1 : d->size_var;
    if (!(d->life[0] >= 0.01f)) d->life[0] = 0.01f;
    if (!(d->life[1] >= d->life[0])) d->life[1] = d->life[0];
    if (d->shape < FX_POINT || d->shape > FX_BOX) d->shape = FX_POINT;
    if (d->blend != FX_ADD) d->blend = FX_ALPHA;
}

// ---- the presets: Replay's ---------------------------------------------------------------------------------

static const char *const preset_names[] = { "fire", "smoke", "sparks", "explosion", "fountain", "rain", "snow", "magic" };
static const char *const preset_json[] = {
    "{ rate: 90, max: 300, life: [0.5, 1.0], shape: 'circle', radius: 10, angle: -90, spread: 12, speed: [50, 110],"
    "  gravity: [0, -40], drag: 0.6, size: [18, 3], size_var: 0.3, color: [[255, 210, 90, 230], [220, 40, 10, 0]], blend: 'add' }",
    "{ rate: 18, max: 120, life: [2.0, 3.5], shape: 'circle', radius: 6, angle: -90, spread: 15, speed: [20, 45],"
    "  gravity: [8, -10], drag: 0.2, spin: [-40, 40], size: [12, 46], size_var: 0.25, color: [[120, 120, 120, 150], [70, 70, 70, 0]] }",
    "{ rate: 60, max: 250, life: [0.3, 0.8], angle: -90, spread: 70, speed: [120, 260], gravity: [0, 420], drag: 0.4,"
    "  size: [4, 1], size_var: 0.4, color: [[255, 240, 160, 255], [255, 120, 30, 0]], blend: 'add', square: true }",
    "{ rate: 0, burst: 140, max: 400, duration: 1.6, loop: true, life: [0.4, 1.1], shape: 'circle', radius: 4, angle: 0,"
    "  spread: 180, speed: [60, 300], drag: 2.2, size: [16, 2], size_var: 0.5, color: [[255, 230, 140, 255], [200, 50, 20, 0]], blend: 'add' }",
    "{ rate: 120, max: 500, life: [1.4, 1.9], angle: -90, spread: 10, speed: [240, 300], gravity: [0, 330], size: [5, 3],"
    "  size_var: 0.2, color: [[140, 200, 255, 230], [60, 120, 255, 0]] }",
    "{ rate: 160, max: 700, life: [0.9, 1.1], shape: 'box', width: 360, height: 4, angle: 100, spread: 2, speed: [420, 520],"
    "  size: [3, 3], color: [[160, 190, 255, 200], [160, 190, 255, 120]], square: true }",
    "{ rate: 40, max: 400, life: [4, 6], shape: 'box', width: 360, height: 4, angle: 90, spread: 25, speed: [20, 50],"
    "  gravity: [6, 4], spin: [-60, 60], size: [5, 4], size_var: 0.5, color: [[255, 255, 255, 240], [230, 240, 255, 0]] }",
    "{ rate: 70, max: 300, life: [0.8, 1.6], shape: 'circle', radius: 24, angle: -90, spread: 180, speed: [5, 30],"
    "  gravity: [0, -30], spin: [-180, 180], size: [7, 0], size_var: 0.4, color: [[200, 140, 255, 255], [80, 220, 255, 0]], blend: 'add' }",
};

const char *fx_preset_name(int i) { return i >= 0 && i < (int)SDL_arraysize(preset_names) ? preset_names[i] : NULL; }

bool fx_preset(fx_def *d, const char *name) {
    for (int i = 0; i < (int)SDL_arraysize(preset_names); i++)
        if (!strcmp(name, preset_names[i])) return fx_parse(d, preset_json[i], NULL, 0);
    fx_defaults(d);
    return false;
}

// ---- JSON5 ----------------------------------------------------------------------------------------------

static void particles__num(const value *o, const char *k, float *out) {
    const value *v = value_get(o, k);
    if (v && v->kind == V_NUM && isfinite(v->n)) *out = (float)v->n;
}
static void inum(const value *o, const char *k, int *out) {
    const value *v = value_get(o, k);
    if (v && v->kind == V_NUM && isfinite(v->n)) *out = (int)floor(v->n);
}
static void pair(const value *o, const char *k, float out[2]) {
    const value *v = value_get(o, k);
    for (int i = 0; v && v->kind == V_LIST && i < 2 && i < v->count; i++)
        if (v->items[i].kind == V_NUM && isfinite(v->items[i].n)) out[i] = (float)v->items[i].n;
}
static void particles__flag(const value *o, const char *k, bool *out) {
    const value *v = value_get(o, k);
    if (v && v->kind == V_BOOL) *out = v->b;
}

static void from_value(fx_def *d, const value *o) {
    fx_defaults(d);
    fx_apply(d, o);
}

void fx_apply(fx_def *d, const value *o) {
    if (!o || o->kind != V_OBJ) return;
    particles__num(o, "rate", &d->rate); particles__num(o, "duration", &d->duration); particles__num(o, "radius", &d->radius); particles__num(o, "width", &d->width);
    particles__num(o, "height", &d->height); particles__num(o, "angle", &d->angle); particles__num(o, "spread", &d->spread); particles__num(o, "drag", &d->drag);
    particles__num(o, "size_var", &d->size_var);
    inum(o, "burst", &d->burst); inum(o, "max", &d->max);
    particles__flag(o, "loop", &d->loop); particles__flag(o, "square", &d->square);
    pair(o, "life", d->life); pair(o, "speed", d->speed); pair(o, "gravity", d->gravity); pair(o, "spin", d->spin); pair(o, "size", d->size);
    const value *s = value_get(o, "shape"), *b = value_get(o, "blend"), *c = value_get(o, "color");
    if (s && s->kind == V_STR) d->shape = !strcmp(s->s, "circle") ? FX_CIRCLE : !strcmp(s->s, "box") ? FX_BOX : FX_POINT;
    if (b && b->kind == V_STR) d->blend = !strcmp(b->s, "add") ? FX_ADD : FX_ALPHA;
    for (int i = 0; c && c->kind == V_LIST && i < 2 && i < c->count; i++) {
        const value *ci = &c->items[i];
        for (int j = 0; ci->kind == V_LIST && j < 4 && j < ci->count; j++)
            if (ci->items[j].kind == V_NUM) { double x = floor(ci->items[j].n + 0.5); d->color[i][j] = (uint8_t)(x < 0 ? 0 : x > 255 ? 255 : x); }
    }
    fx_check(d);
}

bool fx_parse(fx_def *d, const char *json5, char *err, int errcap) {
    value v;
    char e[160];
    if (!value_parse(json5, &v, e, sizeof e)) { if (err) SDL_snprintf(err, errcap, "%s", e); fx_defaults(d); return false; }
    from_value(d, &v);
    value_free(&v);
    return true;
}

bool fx_load(fx_def *d, const char *path, char *err, int errcap) {
    char *text = SDL_LoadFile(path, NULL);
    if (!text) { if (err) SDL_snprintf(err, errcap, "%s", SDL_GetError()); fx_defaults(d); return false; }
    bool ok = fx_parse(d, text, err, errcap);
    SDL_free(text);
    return ok;
}

static value particles__nums(const float *f, int n) {
    value l = value_list();
    for (int i = 0; i < n; i++) value_push(&l, value_num(round(f[i] * 1000) / 1000));   // (short numbers on disk)
    return l;
}

bool fx_save(const fx_def *d, const char *path) {
    static const char *const shapes[] = { "point", "circle", "box" };
    value o = value_obj();
    value_set(&o, "angle", value_num(round(d->angle * 1000) / 1000));
    value_set(&o, "blend", value_str(d->blend == FX_ADD ? "add" : "alpha"));
    value_set(&o, "burst", value_num(d->burst));
    value c = value_list();
    for (int i = 0; i < 2; i++) {
        value ci = value_list();
        for (int j = 0; j < 4; j++) value_push(&ci, value_num(d->color[i][j]));
        value_push(&c, ci);
    }
    value_set(&o, "color", c);
    value_set(&o, "drag", value_num(round(d->drag * 1000) / 1000));
    value_set(&o, "duration", value_num(round(d->duration * 1000) / 1000));
    value_set(&o, "gravity", particles__nums(d->gravity, 2));
    value_set(&o, "height", value_num(round(d->height * 1000) / 1000));
    value_set(&o, "life", particles__nums(d->life, 2));
    value_set(&o, "loop", value_bool(d->loop));
    value_set(&o, "max", value_num(d->max));
    value_set(&o, "radius", value_num(round(d->radius * 1000) / 1000));
    value_set(&o, "rate", value_num(round(d->rate * 1000) / 1000));
    value_set(&o, "shape", value_str(shapes[d->shape < 0 || d->shape > 2 ? 0 : d->shape]));
    value_set(&o, "size", particles__nums(d->size, 2));
    value_set(&o, "size_var", value_num(round(d->size_var * 1000) / 1000));
    value_set(&o, "speed", particles__nums(d->speed, 2));
    value_set(&o, "spin", particles__nums(d->spin, 2));
    value_set(&o, "spread", value_num(round(d->spread * 1000) / 1000));
    value_set(&o, "square", value_bool(d->square));
    value_set(&o, "width", value_num(round(d->width * 1000) / 1000));
    char *text = value_write(&o);
    value_free(&o);
    bool ok = text && SDL_SaveFile(path, text, strlen(text));
    free(text);
    return ok;
}

// ---- the simulation ------------------------------------------------------------------------------------------

static float particles__rnd(fx *e, float a, float b) {   // Replay's: a Lehmer generator (48271), the same numbers for a seed
    e->rng = (uint32_t)((uint64_t)e->rng * 48271u % 2147483647u);
    float t = (float)(e->rng - 1) / 2147483646.0f;
    return a + (b - a) * t;
}

void fx_init(fx *e, const fx_def *d, uint32_t seed) {
    memset(e, 0, sizeof *e);
    e->def = *d;
    fx_check(&e->def);
    uint32_t s = seed % 2147483647u;
    if (!s) s = 2147483646u;
    for (int i = 0; i < 3; i++) s = (uint32_t)((uint64_t)s * 48271u % 2147483647u);
    e->rng = s;
    e->cycle = -1;
}

void fx_set(fx *e, const fx_def *d) {
    e->def = *d;
    fx_check(&e->def);
    if (e->n > e->def.max) e->n = e->def.max;
}

void fx_free(fx *e) { free(e->ps); memset(e, 0, sizeof *e); }

static void spawn(fx *e, int n) {
    const fx_def *d = &e->def;
    const float rad = 3.14159265f / 180;
    for (int i = 0; i < n; i++) {
        if (e->n >= d->max) return;
        if (e->n == e->cap) {
            int cap = e->cap ? e->cap * 2 : 64;
            if (cap > d->max) cap = d->max;
            fx_particle *ps = realloc(e->ps, sizeof *ps * cap);
            if (!ps) return;
            e->ps = ps; e->cap = cap;
        }
        float x = e->x, y = e->y;
        if (d->shape == FX_CIRCLE) {
            float a = particles__rnd(e, 0, 6.2831853f), r = d->radius * sqrtf(particles__rnd(e, 0, 1));
            x += cosf(a) * r; y += sinf(a) * r;
        } else if (d->shape == FX_BOX) {
            x += particles__rnd(e, -d->width / 2, d->width / 2); y += particles__rnd(e, -d->height / 2, d->height / 2);
        }
        float a = (d->angle + particles__rnd(e, -d->spread, d->spread)) * rad, v = particles__rnd(e, d->speed[0], d->speed[1]);
        fx_particle *p = &e->ps[e->n++];
        p->x = x; p->y = y; p->vx = cosf(a) * v; p->vy = sinf(a) * v; p->age = 0;
        p->life = particles__rnd(e, d->life[0], d->life[1]);
        p->k = 1 + particles__rnd(e, -d->size_var, d->size_var);
        p->rot = particles__rnd(e, 0, 360);
        p->spin = particles__rnd(e, d->spin[0], d->spin[1]);
        e->spawned++;
    }
}

float fx_warm_seconds;
uint64_t fx_clock;                        // (a video's own clock, ns: its frames aren't the wall's; 0: the wall's)
uint64_t fx_now(void) { return fx_clock ? fx_clock : SDL_GetTicksNS(); }
void fx_step(fx *e, float dt) {
    const fx_def *d = &e->def;
    if (!(dt > 0)) return;
    e->t += dt;
    int cycle = d->duration > 0 ? (int)floor(e->t / d->duration) : 0;
    bool on = d->duration == 0 || d->loop || cycle == 0;
    if (cycle != e->cycle) {             // a new cycle: its burst
        e->cycle = cycle;
        if (on && d->burst > 0) spawn(e, d->burst);
    }
    if (on && d->rate > 0) {
        e->acc += d->rate * dt;
        int n = (int)floor(e->acc);
        e->acc -= n;
        spawn(e, n);
    }
    float gx = d->gravity[0] * dt, gy = d->gravity[1] * dt, keep = 1 - d->drag * dt;
    if (keep < 0) keep = 0;
    for (int i = 0; i < e->n;) {
        fx_particle *p = &e->ps[i];
        p->age += dt;
        if (p->age >= p->life) { *p = e->ps[--e->n]; continue; }   // gone: the last one takes its place
        p->vx = (p->vx + gx) * keep; p->vy = (p->vy + gy) * keep;
        p->x += p->vx * dt; p->y += p->vy * dt;
        p->rot += p->spin * dt;
        i++;
    }
}

void fx_look(const fx *e, int i, fx_look_t *out) {
    const fx_def *d = &e->def;
    const fx_particle *p = &e->ps[i];
    float t = p->age / p->life;
    out->x = p->x; out->y = p->y; out->rot = p->rot;
    out->size = (d->size[0] + (d->size[1] - d->size[0]) * t) * p->k;
    for (int c = 0; c < 4; c++) out->rgba[c] = (uint8_t)(d->color[0][c] + (d->color[1][c] - d->color[0][c]) * t + 0.5f);
}
