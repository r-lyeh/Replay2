// sfxr.c: sfxr's synth, generators and files (see sfxr.h), from Replay's runtime/sfxr.lua: the same numbers.
//
// sfxr's licence (sfxr/LICENSE.txt, 2007; github.com/grimfang4/sfxr):
//   sfxr - sound effect generator, by DrPetter, 2007-12, developed for LD48#10
//   "Basically, I don't care what you do with it, anything goes. To please all the troublesome folks who request
//   a formal license, I attach the "MIT license" as follows:"
//
//   Copyright (c) 2007 Tomas Pettersson
//
//   Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
//   documentation files (the "Software"), to deal in the Software without restriction, including without
//   limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the
//   Software, and to permit persons to whom the Software is furnished to do so, subject to the following
//   conditions:
//
//   The above copyright notice and this permission notice shall be included in all copies or substantial
//   portions of the Software.
//
//   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED
//   TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
//   THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF
//   CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
//   DEALINGS IN THE SOFTWARE.
#include "sfxr.h"
#include "value.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define P(f) offsetof(sfxr_params, f)
static const sfxr_param_info PARAMS[] = {
    { "env_attack", "Attack time", 0, 1, "Envelope", P(env_attack) },
    { "env_sustain", "Sustain time", 0, 1, "Envelope", P(env_sustain) },
    { "env_punch", "Sustain punch", 0, 1, "Envelope", P(env_punch) },
    { "env_decay", "Decay time", 0, 1, "Envelope", P(env_decay) },
    { "base_freq", "Start frequency", 0, 1, "Frequency", P(base_freq) },
    { "freq_limit", "Min frequency", 0, 1, "Frequency", P(freq_limit) },
    { "freq_ramp", "Slide", -1, 1, "Frequency", P(freq_ramp) },
    { "freq_dramp", "Delta slide", -1, 1, "Frequency", P(freq_dramp) },
    { "vib_strength", "Vibrato depth", 0, 1, "Vibrato", P(vib_strength) },
    { "vib_speed", "Vibrato speed", 0, 1, "Vibrato", P(vib_speed) },
    { "arp_mod", "Change amount", -1, 1, "Arpeggio", P(arp_mod) },
    { "arp_speed", "Change speed", 0, 1, "Arpeggio", P(arp_speed) },
    { "duty", "Square duty", 0, 1, "Duty", P(duty) },
    { "duty_ramp", "Duty sweep", -1, 1, "Duty", P(duty_ramp) },
    { "repeat_speed", "Repeat speed", 0, 1, "Retrigger", P(repeat_speed) },
    { "pha_offset", "Phaser offset", -1, 1, "Phaser", P(pha_offset) },
    { "pha_ramp", "Phaser sweep", -1, 1, "Phaser", P(pha_ramp) },
    { "lpf_freq", "LP filter cutoff", 0, 1, "Filters", P(lpf_freq) },
    { "lpf_ramp", "LP cutoff sweep", -1, 1, "Filters", P(lpf_ramp) },
    { "lpf_resonance", "LP resonance", 0, 1, "Filters", P(lpf_resonance) },
    { "hpf_freq", "HP filter cutoff", 0, 1, "Filters", P(hpf_freq) },
    { "hpf_ramp", "HP cutoff sweep", -1, 1, "Filters", P(hpf_ramp) },
};
#define NPARAMS ((int)(sizeof PARAMS / sizeof PARAMS[0]))
#define F(p, i) (*(double *)((char *)(p) + PARAMS[i].offset))

const sfxr_param_info *sfxr_param(int i) { return i >= 0 && i < NPARAMS ? &PARAMS[i] : NULL; }

static const char *const sfxr__WAVES[4] = { "square", "sawtooth", "sine", "noise" };
const char *sfxr_wave_name(int w) { return w >= 0 && w < 4 ? sfxr__WAVES[w] : "square"; }

void sfxr_defaults(sfxr_params *p) {
    memset(p, 0, sizeof *p);
    p->wave = 0; p->base_freq = 0.3; p->env_sustain = 0.3; p->env_decay = 0.4; p->lpf_freq = 1; p->volume = 0.5;
}

static double clampd(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

void sfxr_check(sfxr_params *p) {
    p->wave = p->wave < 0 ? 0 : p->wave > 3 ? 3 : p->wave;
    for (int i = 0; i < NPARAMS; i++) { double v = F(p, i); F(p, i) = isfinite(v) ? clampd(v, PARAMS[i].min, PARAMS[i].max) : 0; }
    p->volume = isfinite(p->volume) ? clampd(p->volume, 0, 1) : 0.5;
    if (!isfinite(p->vib_delay)) p->vib_delay = 0;
}

// ---- random numbers: repeatable (a seed: the same sound) ----------------------------------------------------------

typedef struct sfxr__rng { double s; } sfxr__rng;
static sfxr__rng rng_new(double seed) {
    sfxr__rng r;
    double s = fmod(floor(seed), 2147483647.0);
    if (s <= 0) s += 2147483646.0;
    for (int i = 0; i < 3; i++) s = fmod(s * 48271.0, 2147483647.0);   // (small seeds: their first numbers would be tiny)
    r.s = s;
    return r;
}
static double frnd(sfxr__rng *r, double range) { r->s = fmod(r->s * 16807.0, 2147483647.0); return (r->s - 1) / 2147483646.0 * range; }
static int sfxr__rnd(sfxr__rng *r, int n) { return (int)floor(frnd(r, n + 1 - 1e-9)); }
static double sq(double x) { return x * x; }
static double sfxr__cube(double x) { return x * x * x; }

// ---- the seven buttons --------------------------------------------------------------------------------------------

static const char *const sfxr__KINDS[7] = { "coin", "laser", "explosion", "powerup", "hit", "jump", "blip" };
static const char *const sfxr__LABELS[7] = { "Pickup / coin", "Laser / shoot", "Explosion", "Powerup", "Hit / hurt", "Jump", "Blip / select" };
const char *sfxr_preset_kind(int i) { return i >= 0 && i < 7 ? sfxr__KINDS[i] : NULL; }
const char *sfxr_preset_label(int i) { return i >= 0 && i < 7 ? sfxr__LABELS[i] : NULL; }

bool sfxr_preset(sfxr_params *p, const char *kind, unsigned seed) {
    int k = 0;
    while (k < 7 && strcmp(kind, sfxr__KINDS[k])) k++;
    if (k == 7) return false;
    sfxr_defaults(p);
    sfxr__rng r = rng_new(seed), *R = &r;
    switch (k) {
    case 0:                               // coin
        p->base_freq = 0.4 + frnd(R, 0.5);
        p->env_attack = 0;
        p->env_sustain = frnd(R, 0.1);
        p->env_decay = 0.1 + frnd(R, 0.4);
        p->env_punch = 0.3 + frnd(R, 0.3);
        if (sfxr__rnd(R, 1) == 1) { p->arp_speed = 0.5 + frnd(R, 0.2); p->arp_mod = 0.2 + frnd(R, 0.4); }
        break;
    case 1:                               // laser
        p->wave = sfxr__rnd(R, 2);
        if (p->wave == 2 && sfxr__rnd(R, 1) == 1) p->wave = sfxr__rnd(R, 1);
        p->base_freq = 0.5 + frnd(R, 0.5);
        p->freq_limit = p->base_freq - 0.2 - frnd(R, 0.6);
        if (p->freq_limit < 0.2) p->freq_limit = 0.2;
        p->freq_ramp = -0.15 - frnd(R, 0.2);
        if (sfxr__rnd(R, 2) == 0) { p->base_freq = 0.3 + frnd(R, 0.6); p->freq_limit = frnd(R, 0.1); p->freq_ramp = -0.35 - frnd(R, 0.3); }
        if (sfxr__rnd(R, 1) == 1) { p->duty = frnd(R, 0.5); p->duty_ramp = frnd(R, 0.2); }
        else { p->duty = 0.4 + frnd(R, 0.5); p->duty_ramp = -frnd(R, 0.7); }
        p->env_attack = 0;
        p->env_sustain = 0.1 + frnd(R, 0.2);
        p->env_decay = frnd(R, 0.4);
        if (sfxr__rnd(R, 1) == 1) p->env_punch = frnd(R, 0.3);
        if (sfxr__rnd(R, 2) == 0) { p->pha_offset = frnd(R, 0.2); p->pha_ramp = -frnd(R, 0.2); }
        if (sfxr__rnd(R, 1) == 1) p->hpf_freq = frnd(R, 0.3);
        break;
    case 2:                               // explosion
        p->wave = 3;
        if (sfxr__rnd(R, 1) == 1) { p->base_freq = 0.1 + frnd(R, 0.4); p->freq_ramp = -0.1 + frnd(R, 0.4); }
        else { p->base_freq = 0.2 + frnd(R, 0.7); p->freq_ramp = -0.2 - frnd(R, 0.2); }
        p->base_freq = p->base_freq * p->base_freq;
        if (sfxr__rnd(R, 4) == 0) p->freq_ramp = 0;
        if (sfxr__rnd(R, 2) == 0) p->repeat_speed = 0.3 + frnd(R, 0.5);
        p->env_attack = 0;
        p->env_sustain = 0.1 + frnd(R, 0.3);
        p->env_decay = frnd(R, 0.5);
        if (sfxr__rnd(R, 1) == 0) { p->pha_offset = -0.3 + frnd(R, 0.9); p->pha_ramp = -frnd(R, 0.3); }
        p->env_punch = 0.2 + frnd(R, 0.6);
        if (sfxr__rnd(R, 1) == 1) { p->vib_strength = frnd(R, 0.7); p->vib_speed = frnd(R, 0.6); }
        if (sfxr__rnd(R, 2) == 0) { p->arp_speed = 0.6 + frnd(R, 0.3); p->arp_mod = 0.8 - frnd(R, 1.6); }
        break;
    case 3:                               // powerup
        if (sfxr__rnd(R, 1) == 1) p->wave = 1; else p->duty = frnd(R, 0.6);
        if (sfxr__rnd(R, 1) == 1) { p->base_freq = 0.2 + frnd(R, 0.3); p->freq_ramp = 0.1 + frnd(R, 0.4); p->repeat_speed = 0.4 + frnd(R, 0.4); }
        else {
            p->base_freq = 0.2 + frnd(R, 0.3); p->freq_ramp = 0.05 + frnd(R, 0.2);
            if (sfxr__rnd(R, 1) == 1) { p->vib_strength = frnd(R, 0.7); p->vib_speed = frnd(R, 0.6); }
        }
        p->env_attack = 0;
        p->env_sustain = frnd(R, 0.4);
        p->env_decay = 0.1 + frnd(R, 0.4);
        break;
    case 4:                               // hit
        p->wave = sfxr__rnd(R, 2);
        if (p->wave == 2) p->wave = 3;
        if (p->wave == 0) p->duty = frnd(R, 0.6);
        p->base_freq = 0.2 + frnd(R, 0.6);
        p->freq_ramp = -0.3 - frnd(R, 0.4);
        p->env_attack = 0;
        p->env_sustain = frnd(R, 0.1);
        p->env_decay = 0.1 + frnd(R, 0.2);
        if (sfxr__rnd(R, 1) == 1) p->hpf_freq = frnd(R, 0.3);
        break;
    case 5:                               // jump
        p->wave = 0;
        p->duty = frnd(R, 0.6);
        p->base_freq = 0.3 + frnd(R, 0.3);
        p->freq_ramp = 0.1 + frnd(R, 0.2);
        p->env_attack = 0;
        p->env_sustain = 0.1 + frnd(R, 0.3);
        p->env_decay = 0.1 + frnd(R, 0.2);
        if (sfxr__rnd(R, 1) == 1) p->hpf_freq = frnd(R, 0.3);
        if (sfxr__rnd(R, 1) == 1) p->lpf_freq = 1 - frnd(R, 0.6);
        break;
    default:                              // blip
        p->wave = sfxr__rnd(R, 1);
        if (p->wave == 0) p->duty = frnd(R, 0.6);
        p->base_freq = 0.2 + frnd(R, 0.4);
        p->env_attack = 0;
        p->env_sustain = 0.1 + frnd(R, 0.1);
        p->env_decay = frnd(R, 0.2);
        p->hpf_freq = 0.1;
        break;
    }
    sfxr_check(p);
    return true;
}

void sfxr_randomize(sfxr_params *p, unsigned seed) {
    sfxr__rng r = rng_new(seed), *R = &r;
    #define SR() (frnd(R, 2) - 1)
    sfxr_params q;
    sfxr_defaults(&q);
    q.wave = p->wave; q.volume = p->volume;
    q.base_freq = sq(SR());
    if (sfxr__rnd(R, 1) == 1) q.base_freq = sfxr__cube(SR()) + 0.5;
    q.freq_limit = 0;
    q.freq_ramp = pow(SR(), 5);
    if (q.base_freq > 0.7 && q.freq_ramp > 0.2) q.freq_ramp = -q.freq_ramp;
    if (q.base_freq < 0.2 && q.freq_ramp < -0.05) q.freq_ramp = -q.freq_ramp;
    q.freq_dramp = sfxr__cube(SR());
    q.duty = SR();
    q.duty_ramp = sfxr__cube(SR());
    q.vib_strength = sfxr__cube(SR());
    q.vib_speed = SR();
    q.vib_delay = SR();
    q.env_attack = sfxr__cube(SR());
    q.env_sustain = sq(SR());
    q.env_decay = SR();
    q.env_punch = sq(frnd(R, 0.8));
    if (q.env_attack + q.env_sustain + q.env_decay < 0.2) {
        q.env_sustain = q.env_sustain + 0.2 + frnd(R, 0.3);
        q.env_decay = q.env_decay + 0.2 + frnd(R, 0.3);
    }
    q.lpf_resonance = SR();
    q.lpf_freq = 1 - sfxr__cube(frnd(R, 1));
    q.lpf_ramp = sfxr__cube(SR());
    if (q.lpf_freq < 0.1 && q.lpf_ramp < -0.05) q.lpf_ramp = -q.lpf_ramp;
    q.hpf_freq = pow(frnd(R, 1), 5);
    q.hpf_ramp = pow(SR(), 5);
    q.pha_offset = sfxr__cube(SR());
    q.pha_ramp = sfxr__cube(SR());
    q.repeat_speed = SR();
    q.arp_speed = SR();
    q.arp_mod = SR();
    #undef SR
    sfxr_check(&q);
    *p = q;
}

void sfxr_mutate(sfxr_params *p, unsigned seed) {
    sfxr__rng r = rng_new(seed);
    sfxr_check(p);
    for (int i = 0; i < NPARAMS; i++)
        if (strcmp(PARAMS[i].name, "freq_limit") && sfxr__rnd(&r, 1) == 1) F(p, i) = F(p, i) + frnd(&r, 0.1) - 0.05;
    sfxr_check(p);
}

// ---- files: JSON5 ---------------------------------------------------------------------------------------------------

bool sfxr_parse(sfxr_params *p, const char *json5, char *err, int errcap) {
    value v;
    char e[160];
    sfxr_defaults(p);
    if (!value_parse(json5, &v, e, sizeof e)) { if (err) SDL_snprintf(err, errcap, "%s", e); return false; }
    if (v.kind == V_OBJ) {
        for (int i = 0; i < NPARAMS; i++) {
            const value *x = value_get(&v, PARAMS[i].name);
            if (x && x->kind == V_NUM) F(p, i) = x->n;
        }
        const value *x = value_get(&v, "volume"), *w = value_get(&v, "wave"), *d = value_get(&v, "vib_delay"), *f = value_get(&v, "filter_on");
        if (x && x->kind == V_NUM) p->volume = x->n;
        if (d && d->kind == V_NUM) p->vib_delay = d->n;
        if (f && f->kind == V_BOOL) p->filter_on = f->b;
        if (w && w->kind == V_NUM && isfinite(w->n)) p->wave = (int)floor(w->n);
        if (w && w->kind == V_STR) for (int i = 0; i < 4; i++) if (!strcmp(w->s, sfxr__WAVES[i])) p->wave = i;   // (by name too)
    }
    value_free(&v);
    sfxr_check(p);
    return true;
}

bool sfxr_load(sfxr_params *p, const char *path, char *err, int errcap) {
    char *text = SDL_LoadFile(path, NULL);
    if (!text) { if (err) SDL_snprintf(err, errcap, "%s", SDL_GetError()); sfxr_defaults(p); return false; }
    bool ok = sfxr_parse(p, text, err, errcap);
    SDL_free(text);
    return ok;
}

static int sfxr__by_name(const void *a, const void *b) { return strcmp(((const sfxr_param_info *)a)->name, ((const sfxr_param_info *)b)->name); }

bool sfxr_save(const sfxr_params *p, const char *path) {
    sfxr_param_info sorted[NPARAMS + 3];  // (the keys in order: a file diffs well)
    memcpy(sorted, PARAMS, sizeof PARAMS);
    sorted[NPARAMS] = (sfxr_param_info){ "vib_delay", "", 0, 0, "", P(vib_delay) };
    sorted[NPARAMS + 1] = (sfxr_param_info){ "volume", "", 0, 0, "", P(volume) };
    sorted[NPARAMS + 2] = (sfxr_param_info){ "wave", "", 0, 0, "", -1 };
    qsort(sorted, NPARAMS + 3, sizeof *sorted, sfxr__by_name);
    value o = value_obj();
    bool filter_done = false;
    for (int i = 0; i < NPARAMS + 3; i++) {
        if (!filter_done && strcmp(sorted[i].name, "filter_on") > 0) { value_set(&o, "filter_on", value_bool(p->filter_on)); filter_done = true; }
        if (sorted[i].offset < 0) value_set(&o, sorted[i].name, value_num(p->wave));
        else value_set(&o, sorted[i].name, value_num(round(*(const double *)((const char *)p + sorted[i].offset) * 10000) / 10000));
    }
    char *text = value_write(&o);
    value_free(&o);
    bool ok = text && SDL_SaveFile(path, text, strlen(text));
    free(text);
    return ok;
}

// ---- the synth: ResetSample + SynthSample, as the original ------------------------------------------------------------

typedef struct synth {
    const sfxr_params *p;
    sfxr__rng R;
    int phase, period, env_stage, env_time, env_length[3], iphase, ipp, rep_time, rep_limit, arp_time, arp_limit;
    double fperiod, fmaxperiod, fslide, fdslide, square_duty, square_slide, arp_mod;
    double fltp, fltdp, fltw, fltw_d, fltdmp, fltphp, flthp, flthp_d;
    double vib_phase, vib_speed, vib_amp, env_vol, fphase, fdphase;
    double phaser[1024], noise[32];
} synth;

static void reset(synth *s, bool restart) {
    const sfxr_params *p = s->p;
    if (!restart) s->phase = 0;
    s->fperiod = 100 / (p->base_freq * p->base_freq + 0.001);
    s->period = (int)floor(s->fperiod);
    s->fmaxperiod = 100 / (p->freq_limit * p->freq_limit + 0.001);
    s->fslide = 1 - sfxr__cube(p->freq_ramp) * 0.01;
    s->fdslide = -sfxr__cube(p->freq_dramp) * 0.000001;
    s->square_duty = 0.5 - p->duty * 0.5;
    s->square_slide = -p->duty_ramp * 0.00005;
    s->arp_mod = p->arp_mod >= 0 ? 1 - sq(p->arp_mod) * 0.9 : 1 + sq(p->arp_mod) * 10;
    s->arp_time = 0;
    s->arp_limit = (int)floor(sq(1 - p->arp_speed) * 20000 + 32);
    if (p->arp_speed == 1) s->arp_limit = 0;
    if (!restart) {
        s->fltp = s->fltdp = 0;
        s->fltw = sfxr__cube(p->lpf_freq) * 0.1;
        s->fltw_d = 1 + p->lpf_ramp * 0.0001;
        s->fltdmp = 5 / (1 + sq(p->lpf_resonance) * 20) * (0.01 + s->fltw);
        if (s->fltdmp > 0.8) s->fltdmp = 0.8;
        s->fltphp = 0;
        s->flthp = sq(p->hpf_freq) * 0.1;
        s->flthp_d = 1 + p->hpf_ramp * 0.0003;
        s->vib_phase = 0;
        s->vib_speed = sq(p->vib_speed) * 0.01;
        s->vib_amp = p->vib_strength * 0.5;
        s->env_vol = 0; s->env_stage = 0; s->env_time = 0;
        s->env_length[0] = (int)floor(p->env_attack * p->env_attack * 100000);
        s->env_length[1] = (int)floor(p->env_sustain * p->env_sustain * 100000);
        s->env_length[2] = (int)floor(p->env_decay * p->env_decay * 100000);
        s->fphase = sq(p->pha_offset) * 1020;
        if (p->pha_offset < 0) s->fphase = -s->fphase;
        s->fdphase = sq(p->pha_ramp) * 1;
        if (p->pha_ramp < 0) s->fdphase = -s->fdphase;
        s->iphase = abs((int)floor(s->fphase));
        s->ipp = 0;
        memset(s->phaser, 0, sizeof s->phaser);
        for (int i = 0; i < 32; i++) s->noise[i] = frnd(&s->R, 2) - 1;
        s->rep_time = 0;
        s->rep_limit = (int)floor(sq(1 - p->repeat_speed) * 20000 + 32);
        if (p->repeat_speed == 0) s->rep_limit = 0;
    }
}

int sfxr_render(const sfxr_params *in, unsigned noise_seed, double gain_k, float **out) {
    sfxr_params p = *in;
    sfxr_check(&p);
    synth *s = calloc(1, sizeof *s);
    s->p = &p;
    s->R = rng_new(noise_seed);
    reset(s, false);
    int max = SFXR_RATE * 10, n = 0, cap = 4096;
    float *buf = malloc(sizeof *buf * cap);
    bool playing = true;
    double gain = 2 * p.volume * 0.05 / 8 * gain_k, punch = p.env_punch;
    while (playing && n < max) {
        s->rep_time++;
        if (s->rep_limit != 0 && s->rep_time >= s->rep_limit) { s->rep_time = 0; reset(s, true); }
        s->arp_time++;                    // (the frequency jumps once)
        if (s->arp_limit != 0 && s->arp_time >= s->arp_limit) { s->arp_limit = 0; s->fperiod *= s->arp_mod; }
        s->fslide += s->fdslide;
        s->fperiod *= s->fslide;
        if (s->fperiod > s->fmaxperiod) {
            s->fperiod = s->fmaxperiod;
            if (p.freq_limit > 0) playing = false;
        }
        double rfperiod = s->fperiod;
        if (s->vib_amp > 0) {
            s->vib_phase += s->vib_speed;
            rfperiod = s->fperiod * (1 + sin(s->vib_phase) * s->vib_amp);
        }
        s->period = (int)floor(rfperiod);
        if (s->period < 8) s->period = 8;
        s->square_duty += s->square_slide;
        if (s->square_duty < 0) s->square_duty = 0;
        if (s->square_duty > 0.5) s->square_duty = 0.5;
        s->env_time++;                    // the volume envelope
        if (s->env_time > s->env_length[s->env_stage]) {
            s->env_time = 0;
            s->env_stage++;
            if (s->env_stage == 3) { playing = false; s->env_stage = 2; }
        }
        if (s->env_stage == 0) s->env_vol = s->env_length[0] > 0 ? (double)s->env_time / s->env_length[0] : 0;
        if (s->env_stage == 1) s->env_vol = 1 + (1 - (s->env_length[1] > 0 ? (double)s->env_time / s->env_length[1] : 0)) * 2 * punch;
        if (s->env_stage == 2) s->env_vol = 1 - (s->env_length[2] > 0 ? (double)s->env_time / s->env_length[2] : 1);
        if (!playing) break;
        s->fphase += s->fdphase;          // the phaser's step
        s->iphase = abs((int)floor(s->fphase));
        if (s->iphase > 1023) s->iphase = 1023;
        if (s->flthp_d != 0) {
            s->flthp *= s->flthp_d;
            if (s->flthp < 0.00001) s->flthp = 0.00001;
            if (s->flthp > 0.1) s->flthp = 0.1;
        }
        double ssample = 0;
        for (int k = 0; k < 8; k++) {     // 8x supersampling
            double sample = 0;
            s->phase++;
            if (s->phase >= s->period) {
                s->phase %= s->period;
                if (p.wave == 3) for (int i = 0; i < 32; i++) s->noise[i] = frnd(&s->R, 2) - 1;
            }
            double fp = (double)s->phase / s->period;
            if (p.wave == 0) sample = fp < s->square_duty ? 0.5 : -0.5;
            else if (p.wave == 1) sample = 1 - fp * 2;
            else if (p.wave == 2) sample = sin(fp * 2 * 3.141592653589793);
            else { int i = (int)floor(s->phase * 32.0 / s->period); sample = i >= 0 && i < 32 ? s->noise[i] : 0; }
            double pp = s->fltp;          // the low-pass filter
            s->fltw *= s->fltw_d;
            if (s->fltw < 0) s->fltw = 0;
            if (s->fltw > 0.1) s->fltw = 0.1;
            if (p.lpf_freq != 1) {
                s->fltdp += (sample - s->fltp) * s->fltw;
                s->fltdp -= s->fltdp * s->fltdmp;
            } else { s->fltp = sample; s->fltdp = 0; }
            s->fltp += s->fltdp;
            s->fltphp += s->fltp - pp;    // the high-pass filter
            s->fltphp -= s->fltphp * s->flthp;
            sample = s->fltphp;
            s->phaser[s->ipp % 1024] = sample;   // the phaser
            sample += s->phaser[(s->ipp - s->iphase + 1024) % 1024];
            s->ipp = (s->ipp + 1) % 1024;
            ssample += sample * s->env_vol;
        }
        ssample *= gain;
        if (ssample > 1) ssample = 1; else if (ssample < -1) ssample = -1;
        if (n == cap) { cap *= 2; buf = realloc(buf, sizeof *buf * cap); }
        buf[n++] = (float)ssample;
    }
    free(s);
    *out = buf;
    return n;
}

bool sfxr_save_wav(const float *s, int n, const char *path) {
    size_t bytes = 44 + (size_t)n * 2;
    unsigned char *w = malloc(bytes);
    if (!w) return false;
    #define U32(at, v) do { unsigned x_ = (unsigned)(v); w[at] = x_ & 255; w[(at) + 1] = (x_ >> 8) & 255; w[(at) + 2] = (x_ >> 16) & 255; w[(at) + 3] = x_ >> 24; } while (0)
    #define U16(at, v) do { w[at] = (v) & 255; w[(at) + 1] = ((v) >> 8) & 255; } while (0)
    memcpy(w, "RIFF", 4); U32(4, 36 + n * 2); memcpy(w + 8, "WAVEfmt ", 8); U32(16, 16); U16(20, 1); U16(22, 1);
    U32(24, SFXR_RATE); U32(28, SFXR_RATE * 2); U16(32, 2); U16(34, 16); memcpy(w + 36, "data", 4); U32(40, n * 2);
    for (int i = 0; i < n; i++) {
        int v = (int)floor(s[i] * 32767.0 + 0.5);
        U16(44 + i * 2, (unsigned)(v & 0xffff));
    }
    bool ok = SDL_SaveFile(path, w, bytes);
    free(w);
    return ok;
}

// (this file's macros end with it: Replay2 builds as one translation unit, replay.c)
#undef P
#undef NPARAMS
#undef F
#undef U32
#undef U16
