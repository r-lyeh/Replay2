// audio.h: sounds, through SDL3: a stream each (SDL mixes them), 16 at once at most (the oldest stops for a new
// one). Without a device (headless, a test, a machine with no sound) nothing plays and nothing fails.
//
//   audio_init();                                          // (the editor and the player; not headless)
//   audio_sound(world_dir, "jump", 1, 0, 1);               // assets/jump.sfx (editor/engine/sfxr.h), rendered once
//   audio_sound(world_dir, "hit.wav", 0.5f, -1, 1.2f);     // a .wav of assets/: volume, pan (-1..1), pitch
//   audio_samples(s, n, 44100, 1, 0, 1);                   // samples of your own (copied): the sfxr plugin's
//   audio_update();                                        // each frame: finished ones freed
//
// Files are read again when they change. Systems play them with rp_sound(w, name, volume) (not while the timeline
// runs ticks again: a seek, a replay).
#pragma once
#include <stdbool.h>

bool audio_init(void);                    // false: no device (silent)
void audio_quit(void);
bool audio_ready(void);
int  audio_sound(const char *world_dir, const char *name, float volume, float pan, float pitch);   // -> a handle (0: none)
int  audio_samples(const float *mono, int n, int rate, float volume, float pan, float pitch);
bool audio_playing(int handle);
void audio_stop(int handle);              // (0: all of them)
void audio_update(void);
