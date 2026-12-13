// sfxr.h: sound effects, DrPetter's sfxr (2007, MIT: www.drpetter.se/project_sfxr.html), ported from Replay's
// runtime/sfxr.lua (itself from the original's main.cpp): its parameters, its seven generators, Randomize,
// Mutate, and its synth (8x supersampled; an envelope, slide, vibrato, arpeggio, duty sweep, retrigger, low-
// and high-pass filters, a phaser). A .sfx file is the parameters, in JSON5. editor/engine/audio.h plays them.
//
//   sfxr_params p; sfxr_preset(&p, "coin", seed);      // or sfxr_load(&p, "assets/coin.sfx", err, cap)
//   float *s; int n = sfxr_render(&p, 1, 4, &s);       // its samples: -1..1, 44100 a second (free(s))
//
// sfxr's licence: "Basically, I don't care what you do with it, anything goes. [...] Copyright (c) 2007 Tomas
// Pettersson", MIT (the full text: editor/engine/sfxr.c).
#pragma once
#include <stdbool.h>

#define SFXR_RATE 44100

typedef struct sfxr_params {
    int wave;                             // 0 square, 1 sawtooth, 2 sine, 3 noise
    double env_attack, env_sustain, env_punch, env_decay;
    double base_freq, freq_limit, freq_ramp, freq_dramp;
    double vib_strength, vib_speed, vib_delay;
    double arp_mod, arp_speed;
    double duty, duty_ramp;
    double repeat_speed;
    double pha_offset, pha_ramp;
    double lpf_freq, lpf_ramp, lpf_resonance;
    double hpf_freq, hpf_ramp;
    double volume;
    bool filter_on;                       // (the original's, kept in files; the synth doesn't read it)
} sfxr_params;

// the sliders: name, label, min, max, group (in the original's order); NULL name past the last
typedef struct sfxr_param_info { const char *name, *label; double min, max; const char *group; int offset; } sfxr_param_info;
const sfxr_param_info *sfxr_param(int i);
const char *sfxr_wave_name(int wave);     // "square"...

void sfxr_defaults(sfxr_params *p);       // the original's ResetParams
void sfxr_check(sfxr_params *p);          // to the sliders' ranges
// the seven buttons: "coin", "laser", "explosion", "powerup", "hit", "jump", "blip" (a seed: the same sound)
bool sfxr_preset(sfxr_params *p, const char *kind, unsigned seed);
const char *sfxr_preset_kind(int i);      // NULL past the last
const char *sfxr_preset_label(int i);     // "Pickup / coin"...
void sfxr_randomize(sfxr_params *p, unsigned seed);   // anything (the wave and volume kept)
void sfxr_mutate(sfxr_params *p, unsigned seed);      // each value nudged, or not

bool sfxr_parse(sfxr_params *p, const char *json5, char *err, int errcap);   // missing or wrong: the defaults
bool sfxr_load(sfxr_params *p, const char *path, char *err, int errcap);
bool sfxr_save(const sfxr_params *p, const char *path);                    // canonical JSON5

// its samples (malloc'd, *out; at most 10 s). noise_seed: the noise wave's numbers; gain: 4 (the original's
// export; 1: its live playback). -> how many
int  sfxr_render(const sfxr_params *p, unsigned noise_seed, double gain, float **out);
bool sfxr_save_wav(const float *s, int n, const char *path);              // mono, 16-bit, 44100
