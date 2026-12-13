// bullets.h: bullet-hell patterns, ships, waves and a boss (.bullets files, JSON5), and the simulation that plays them.
// The bullets plugin edits and previews them (plugins/bullets); a game plays the same stage. Replay's
// (runtime/bullets.lua): the same fields, defaults, random numbers and steps.
//
// A file: { patterns: [ { name: "fan3", kind: "fan", count: 3, spread: 30, aim: true, speed: 160, rate: 1.5 } ],
//           enemies: [ { name: "fighter", hp: 3, score: 100, size: 36, speed: 140, pattern: "fan3" } ],
//           waves: [ { at: 2, enemy: "fighter", count: 5, gap: 0.4, path: "dive", x: -200 } ],
//           boss: { hp: 400, size: 150, phases: [ { hp: 1, patterns: ["spiral"] }, { hp: 0.5, patterns: ["ring"] } ] },
//           field: { w: 800, h: 600 } }
// A pattern: kind ring (count all round), fan (count across spread degrees), random (count at random within spread);
// angle (90: down the screen) or aim (at the target); spin (degrees a second the aim turns: a spinning ring is a
// spiral); rate (volleys a second), volleys (0: while its ship lives), delay; speed, accel, curve (degrees a second a
// bullet turns), life; size, color "#rrggbb", sprite dot | spark | shot; split { at, pattern }: at that age a bullet
// bursts into one volley of another pattern. The field's middle is 0, 0; y grows down the screen.
#pragma once
#include <stdbool.h>

enum { BUL_PATTERNS = 64, BUL_ENEMIES = 32, BUL_WAVES = 64, BUL_PHASES = 8, BUL_PHASE_PATTERNS = 4 };
enum { BUL_RING, BUL_FAN, BUL_RANDOM };
enum { BUL_DOT, BUL_SPARK, BUL_SHOT };
enum { BUL_DOWN, BUL_SINE, BUL_DIVE, BUL_ZIGZAG, BUL_SWEEP, BUL_ARC };
enum { BUL_WAVES_MODE, BUL_BOSS_MODE, BUL_DONE_MODE };

typedef struct bul_pattern {
    char name[32];
    int kind, count, sprite;
    double spread, angle, spin, rate, volleys, delay, speed, accel, curve, life, size;
    bool aim;
    char color[8];                        // "#rrggbb"
    double split_at;                      // (split_pattern "": none)
    char split_pattern[32];
} bul_pattern;

typedef struct bul_enemy { char name[32]; double hp, score, size, speed; char pattern[32]; } bul_enemy;
typedef struct bul_wave {
    double at, gap, x, y, spacing;
    int count, path;
    bool has_y, mirror;
    char enemy[32], pattern[32];          // (pattern "": the ship's own)
} bul_wave;
typedef struct bul_phase { double hp; char patterns[BUL_PHASE_PATTERNS][32]; int n; } bul_phase;

typedef struct bul_def {
    bul_pattern patterns[BUL_PATTERNS];
    int npatterns;
    bul_enemy enemies[BUL_ENEMIES];
    int nenemies;
    bul_wave waves[BUL_WAVES];
    int nwaves;
    bool has_boss;
    double boss_hp, boss_size, boss_score;
    bul_phase phases[BUL_PHASES];
    int nphases;
    bool has_field;
    double field_w, field_h;
} bul_def;

// the state (plain data)
typedef struct bul_emitter { int pat; double x, y, t; int fired; int owner; } bul_emitter;   // owner: a ship's id, -1 the boss, 0 none
typedef struct bul_bullet { double x, y, a, v, age, fade; int pat; } bul_bullet;   // fade < 0: not fading
typedef struct bul_state {
    double t;
    long long seed;
    bul_emitter *em;
    int nem, capem;
    bul_bullet *b;
    int nb, capb;
} bul_state;

typedef struct bul_ship { int id, kind, path; double x0, y0, x, y, t, hp, size, speed, hit; bool has_y0; } bul_ship;
typedef struct bul_stage {
    double t;
    bul_state bul;
    bul_ship *ships;
    int nships, capships, next_id, mode, wave;
    bool has_boss;
    double bx, by, bhp, bmax, bsize, bt, sway, bhit;
    int phase;
    bool in_;
} bul_stage;

void bul_pattern_defaults(bul_pattern *p);
bool bul_parse(bul_def *d, const char *json5, char *err, int errcap);
bool bul_load(bul_def *d, const char *path, char *err, int errcap);
char *bul_write(const bul_def *d);       // canonical JSON5 (malloc'd)
bool bul_save(const bul_def *d, const char *path);
int bul_pattern_of(const bul_def *d, const char *name);   // -1: none
int bul_enemy_of(const bul_def *d, const char *name);
unsigned bul_rgb(const char *color);      // "#rrggbb" -> 0xRRGGBB
void bul_field(const bul_def *d, double *w, double *h);

void bul_new(bul_state *st, long long seed);
void bul_free(bul_state *st);
void bul_emit(bul_state *st, int pattern, double x, double y, int owner);
void bul_stop(bul_state *st, int owner);
void bul_volley(const bul_def *d, bul_state *st, int pattern, double x, double y, double tx, double ty, double turn);
void bul_step(const bul_def *d, bul_state *st, double dt, double tx, double ty);
bool bul_hit(const bul_def *d, bul_state *st, double x, double y, double r);
void bul_clear(bul_state *st, double fade);
double bul_alpha(const bul_bullet *b);
void bul_path(int path, double t, double x0, double y0, bool has_y0, double s, double fw, double fh, double *x, double *y);

void bul_stage_new(const bul_def *d, bul_stage *sg, long long seed);
void bul_stage_free(bul_stage *sg);
int bul_stage_step(const bul_def *d, bul_stage *sg, double dt, double tx, double ty);   // -> events bits: 1 a wave, 2 the boss, 4 a phase, 8 beaten, 16 done
void bul_stage_kill(bul_stage *sg, int i);
