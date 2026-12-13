// sound_file.h: sound files decoded, all at once or a piece at a time (music): .wav (dr_wav: PCM, ADPCM, float),
// .mp3 (dr_mp3), .flac (dr_flac), .ogg (stb_vorbis). Samples as floats, the file's channels interleaved.
//
//   snd_file *f = snd_open("assets/theme.ogg");    // NULL: not one of those, or not readable (the log says)
//   int n = snd_read(f, buf, 4096);                 // up to 4096 frames (channels floats each); 0: its end
//   snd_rewind(f);                                  // its start again (a loop)
//   snd_close(f);
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct snd_file snd_file;
snd_file *snd_open(const char *path);
int  snd_channels(const snd_file *f);
int  snd_rate(const snd_file *f);
uint64_t snd_frames(const snd_file *f);    // how many (0: not known)
int  snd_read(snd_file *f, float *out, int frames);
bool snd_rewind(snd_file *f);
void snd_close(snd_file *f);
bool snd_known(const char *path);         // one of the kinds above, by its name
// a whole file as mono floats (sound effects): malloc'd, *n samples at *rate. NULL: none
float *snd_load_mono(const char *path, int *n, int *rate);
