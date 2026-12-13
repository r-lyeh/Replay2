// flock.h: boids (flocks, schools, swarms, herds): a .flock file's settings (JSON5) and the simulation, in C. The
// flock plugin edits them (plugins/flock). Replay's (runtime/flock.lua, runtime/kernels/flock.c): the same
// settings, presets, random numbers and steps, to the bit. Reynolds' three rules (separation, alignment,
// cohesion), a goal or a leader, wandering, predators to flee, circles to fly round, the field's edges.
//
//   flock_def d; flock_preset(&d, "fish");      // or flock_load(&d, "assets/birds.flock", err, cap)
//   flock f; flock_init(&f, &d, seed, -1);      // the boids (-1: d.count of them)
//   flock_step(&f, &d, dt, &(flock_opts){ .goal = true, .gx = x, .gy = y });
//   f.b[i * 5 + 0..4]: x, y, vx, vy, its shade (0..1: between color and color2)
//   flock_free(&f);
//
// A flock (a .flock's fields; missing or wrong ones: the defaults):
//   count       boids                        radius        how far one sees its neighbours (px)
//   separation  keep away from those nearer than separation_radius
//   alignment   fly the way the neighbours fly    cohesion: towards their middle
//   goal        towards the goal (opts), when there's one    leader: towards the leader instead, when > 0
//   wander      a little random turning      avoid         away from obstacles and the field's edges
//   flee        away from predators within flee_radius
//   min_speed, max_speed (px / s), max_force (how hard it turns, px / s^2), size (a boid's length, px)
//   field       { w, h }: where they fly (centred on 0, 0)    edges: "bounce" | "wrap"
//   color, color2   [r, g, b, a]: each boid between the two
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { FLOCK_NONE, FLOCK_BOUNCE, FLOCK_WRAP };

typedef struct flock_def {
    int count, edges;
    double radius, separation, separation_radius, alignment, cohesion, goal, wander, avoid, flee, flee_radius, leader;
    double min_speed, max_speed, max_force, size, field_w, field_h;
    uint8_t color[4], color2[4];
} flock_def;

typedef struct flock {
    double *b;                            // n boids: x, y, vx, vy, shade (5 doubles each)
    int n;
    double t, seed;                       // its time; its random stream's state (replays the same)
} flock;

typedef struct flock_opts {
    bool goal, leader;                    // a goal (gx, gy) / a leader (lx, ly) to head for
    double gx, gy, lx, ly;
    const double *predators;              // np of them: x, y
    int np;
    const double *obstacles;              // no circles: x, y, r
    int no;
} flock_opts;

void flock_defaults(flock_def *d);
void flock_check(flock_def *d);           // Replay's limits: count 0..2000, max_speed >= min_speed >= 0
bool flock_preset(flock_def *d, const char *name);   // "birds", "fish", "bats", "bees", "sheep"; false: none
const char *flock_preset_name(int i);     // NULL past the last
const char *flock_preset_label(int i);    // "Birds", "Fish school"...
bool flock_parse(flock_def *d, const char *json5, char *err, int errcap);
bool flock_load(flock_def *d, const char *path, char *err, int errcap);
bool flock_save(const flock_def *d, const char *path);   // canonical JSON5
void flock_init(flock *f, const flock_def *d, int seed, int count);   // count < 0: d->count
void flock_resize(flock *f, const flock_def *d, int count);   // more or fewer: the first ones kept (the others: new)
void flock_free(flock *f);
void flock_step(flock *f, const flock_def *d, double dt, const flock_opts *opts);   // dt: at most 1/20 s a step
// a boid's triangle (pointing where it flies): 3 points (6 floats), and its colour
void flock_look(const flock *f, const flock_def *d, int i, float *tri, uint8_t rgba[4]);
