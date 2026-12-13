// particles.h: particle effects (docs/DESIGN.md §20): an effect's settings (a .pfx file: JSON5), and the
// simulation, in C: draw2d plays them (a node's `particles`), the particles plugin edits them (plugins/particles).
// Replay's (runtime/particles.lua): the same settings, presets and random numbers. 2D for now.
//
//   fx_def d; fx_preset(&d, "fire");           // or fx_load(&d, "assets/fire.pfx", err, cap)
//   fx e; fx_init(&e, &d, seed);               // an emitter of it, at 0, 0 (e.x, e.y: move it)
//   fx_step(&e, dt);                           // spawn, move, age, drop the dead
//   for (int i = 0; i < e.n; i++) fx_look(&e, i, &look);   // what to draw
//   fx_free(&e);
//
// An effect (a .pfx's fields; missing or wrong ones: the defaults):
//   rate      particles a second            burst     particles at once, each cycle
//   max       at most this many alive       duration  a cycle, seconds (0: forever)
//   loop      a cycle starts again          life      [min, max] seconds
//   shape     "point" | "circle" | "box"    radius    the circle's; width, height: the box's
//   angle     where they go, degrees (0: right, -90: up)   spread: +- degrees
//   speed     [min, max] px / s             gravity   [x, y] px / s^2
//   drag      0..: the speed lost a second  spin      [min, max] degrees / s
//   size      [start, end] px               size_var  0..1: each one's size, +- that much
//   color     [start, end]: [r, g, b, a] 0..255 each
//   blend     "alpha" | "add"               square    true: squares (else discs)
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { FX_POINT, FX_CIRCLE, FX_BOX };
enum { FX_ALPHA, FX_ADD };

typedef struct fx_def {
    float rate, duration, radius, width, height, angle, spread, drag, size_var;
    int burst, max, shape, blend;
    bool loop, square;
    float life[2], speed[2], gravity[2], spin[2], size[2];
    uint8_t color[2][4];
} fx_def;

typedef struct fx_particle { float x, y, vx, vy, age, life, k, rot, spin; } fx_particle;

typedef struct fx {
    fx_def def;
    fx_particle *ps;
    int n, cap;
    double t, acc;
    int cycle;
    float x, y;                           // the emitter
    uint32_t rng;
    int spawned;
} fx;

typedef struct fx_look_t { float x, y, size, rot; uint8_t rgba[4]; } fx_look_t;

void fx_defaults(fx_def *d);
void fx_check(fx_def *d);                 // the limits (Replay's check): max 1..20000, life >= 0.01...
bool fx_preset(fx_def *d, const char *name);   // false: none (d: the defaults)
const char *fx_preset_name(int i);        // "fire", "smoke"...; NULL past the last
// a .pfx file: JSON5 (missing fields: the defaults). false: not read (err: why)
bool fx_load(fx_def *d, const char *path, char *err, int errcap);
bool fx_parse(fx_def *d, const char *json5, char *err, int errcap);
bool fx_save(const fx_def *d, const char *path);   // canonical JSON5 (editor/engine/value.h)
struct value;
void fx_apply(fx_def *d, const struct value *obj);  // the fields an object has, over d's (a component's overrides)

void fx_init(fx *e, const fx_def *d, uint32_t seed);
void fx_set(fx *e, const fx_def *d);      // new settings, its particles kept (an edit while it plays)
void fx_free(fx *e);
// emitters made while this is above 0 are stepped that many seconds first (a picture taken unseen: Regenerate
// thumbnail, its effects as they'd be 3 s into a play, since they run by the wall clock); 0: none (as normal)
extern float fx_warm_seconds;
extern uint64_t fx_clock;                 // a video's own clock, ns (0: the wall's)
uint64_t fx_now(void);
void fx_step(fx *e, float dt);
void fx_look(const fx *e, int i, fx_look_t *out);
