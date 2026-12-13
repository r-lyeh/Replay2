// audio.h: sounds, through SDL3: a stream each (SDL mixes them), 16 at once at most (the oldest stops for a new
// one). Without a device (headless, a test, a machine with no sound) nothing plays and nothing fails.
//
//   audio_init();                                          // (the editor and the player; not headless)
//   audio_sound(world_dir, "jump", 1, 0, 1);               // assets/jump.sfx (editor/engine/sfxr.h), rendered once
//   audio_sound(world_dir, "hit.wav", 0.5f, -1, 1.2f);     // a .wav (.ogg .mp3 .flac) of assets/: volume, pan (-1..1), pitch
//   audio_samples(s, n, 44100, 1, 0, 1);                   // samples of your own (copied): the sfxr plugin's
//   audio_music(world_dir, "theme.ogg", 0.8f, true);       // music: streamed (.ogg .mp3 .flac .wav), looping; "" stops
//   audio_bus_volume("music", 0.5f);                       // buses: "master" (all), "sfx" (sounds), "music", or any name
//   audio_update();                                        // each frame: finished ones freed, the music fed
//
// Files are read again when they change. Systems play them with rp_sound(w, name, volume) (not while the timeline
// runs ticks again: a seek, a replay).
#pragma once
#include <stdbool.h>

bool audio_init(void);                    // false: no device (silent)
void audio_quit(void);
bool audio_ready(void);
bool audio_offline(void);                 // instead of audio_init: no device; what plays is asked for (a video's sound)
void audio_mix(float *stereo, int n);     // (offline) the next n pairs, 48000 a second
void audio_tap(bool on);                  // what's heard, kept too (a recording's sound): read it with audio_tapped, on any thread
int  audio_tapped(float *stereo, int n);  // up to n pairs of it, 48000 a second -> how many (0: no more yet)
int  audio_sound(const char *world_dir, const char *name, float volume, float pan, float pitch);   // -> a handle (0: none)
int  audio_samples(const float *mono, int n, int rate, float volume, float pan, float pitch);
bool audio_playing(int handle);
void audio_stop(int handle);              // (0: all of them)
void audio_pause(int handle, bool on);    // paused (kept where it was) or resumed
bool audio_paused(int handle);
void audio_update(void);
int  audio_sound_bus(const char *world_dir, const char *name, const char *bus, float volume, float pan, float pitch);
bool audio_music(const char *world_dir, const char *name, float volume, bool loop);   // NULL / "": none (stops it)
bool audio_music_playing(void);
void audio_bus_volume(const char *bus, float volume);   // 0..4 (1: as it is); NULL: "master"
float audio_bus(const char *bus);
