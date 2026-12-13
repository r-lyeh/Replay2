// sound_file.c: sound files decoded (sound_file.h): dr_wav, dr_mp3, dr_flac (David Reid, public domain / MIT-0) and
// stb_vorbis (Sean Barrett, public domain / MIT), all inside this file
#include "sound_file.h"
#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

#define DR_WAV_IMPLEMENTATION
#define DR_MP3_IMPLEMENTATION
#define DR_FLAC_IMPLEMENTATION
#include "3rd/dr_libs/dr_wav.h"
#include "3rd/dr_libs/dr_mp3.h"
#include "3rd/dr_libs/dr_flac.h"
#define STB_VORBIS_NO_PUSHDATA_API
#define skip stbv_skip                     /* (names the unity build has already) */
#include "3rd/stb/stb_vorbis.c"
#undef skip
#undef CHECK
#undef L
#undef C
#undef R
#undef MAX
#undef MIN

enum { SND_WAV, SND_MP3, SND_FLAC, SND_OGG };
struct snd_file {
    int kind, channels, rate;
    uint64_t frames;
    drwav wav;
    drmp3 mp3;
    drflac *flac;
    stb_vorbis *ogg;
};

static int snd__kind(const char *path) {
    const char *dot = path ? strrchr(path, '.') : NULL;
    if (!dot) return -1;
    if (!SDL_strcasecmp(dot, ".wav")) return SND_WAV;
    if (!SDL_strcasecmp(dot, ".mp3")) return SND_MP3;
    if (!SDL_strcasecmp(dot, ".flac")) return SND_FLAC;
    if (!SDL_strcasecmp(dot, ".ogg")) return SND_OGG;
    return -1;
}
bool snd_known(const char *path) { return snd__kind(path) >= 0; }

snd_file *snd_open(const char *path) {
    int kind = snd__kind(path);
    if (kind < 0) return NULL;
    snd_file *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    f->kind = kind;
    bool ok = false;
    switch (kind) {
    case SND_WAV: ok = drwav_init_file(&f->wav, path, NULL); if (ok) { f->channels = f->wav.channels; f->rate = (int)f->wav.sampleRate; f->frames = f->wav.totalPCMFrameCount; } break;
    case SND_MP3: ok = drmp3_init_file(&f->mp3, path, NULL); if (ok) { f->channels = (int)f->mp3.channels; f->rate = (int)f->mp3.sampleRate; f->frames = 0; } break;
    case SND_FLAC: f->flac = drflac_open_file(path, NULL); ok = f->flac != NULL; if (ok) { f->channels = f->flac->channels; f->rate = (int)f->flac->sampleRate; f->frames = f->flac->totalPCMFrameCount; } break;
    case SND_OGG: {
        int e = 0;
        f->ogg = stb_vorbis_open_filename(path, &e, NULL);
        ok = f->ogg != NULL;
        if (ok) { stb_vorbis_info in = stb_vorbis_get_info(f->ogg); f->channels = in.channels; f->rate = (int)in.sample_rate; f->frames = stb_vorbis_stream_length_in_samples(f->ogg); }
    } break;
    }
    if (!ok || f->channels <= 0 || f->rate <= 0) { SDL_Log("sound: %s: can't be read", path); snd_close(f); return NULL; }
    return f;
}
int snd_channels(const snd_file *f) { return f ? f->channels : 0; }
int snd_rate(const snd_file *f) { return f ? f->rate : 0; }
uint64_t snd_frames(const snd_file *f) { return f ? f->frames : 0; }

int snd_read(snd_file *f, float *out, int frames) {
    if (!f || !out || frames <= 0) return 0;
    switch (f->kind) {
    case SND_WAV: return (int)drwav_read_pcm_frames_f32(&f->wav, (drwav_uint64)frames, out);
    case SND_MP3: return (int)drmp3_read_pcm_frames_f32(&f->mp3, (drmp3_uint64)frames, out);
    case SND_FLAC: return (int)drflac_read_pcm_frames_f32(f->flac, (drflac_uint64)frames, out);
    case SND_OGG: return stb_vorbis_get_samples_float_interleaved(f->ogg, f->channels, out, frames * f->channels);
    }
    return 0;
}
bool snd_rewind(snd_file *f) {
    if (!f) return false;
    switch (f->kind) {
    case SND_WAV: return drwav_seek_to_pcm_frame(&f->wav, 0);
    case SND_MP3: return drmp3_seek_to_pcm_frame(&f->mp3, 0);
    case SND_FLAC: return drflac_seek_to_pcm_frame(f->flac, 0);
    case SND_OGG: return stb_vorbis_seek_start(f->ogg) != 0;
    }
    return false;
}
void snd_close(snd_file *f) {
    if (!f) return;
    if (f->kind == SND_WAV && f->channels) drwav_uninit(&f->wav);
    if (f->kind == SND_MP3 && f->channels) drmp3_uninit(&f->mp3);
    if (f->flac) drflac_close(f->flac);
    if (f->ogg) stb_vorbis_close(f->ogg);
    free(f);
}

float *snd_load_mono(const char *path, int *n, int *rate) {
    snd_file *f = snd_open(path);
    if (!f) return NULL;
    int ch = f->channels, cap = f->frames ? (int)f->frames : f->rate * 4, got = 0;
    float *mono = malloc(sizeof *mono * (size_t)cap), buf[4096];
    while (mono) {
        int k = snd_read(f, buf, 4096 / ch);
        if (k <= 0) break;
        if (got + k > cap) { cap = (got + k) * 2; float *m2 = realloc(mono, sizeof *mono * (size_t)cap); if (!m2) { free(mono); mono = NULL; break; } mono = m2; }
        for (int i = 0; i < k; i++) { float s = 0; for (int c = 0; c < ch; c++) s += buf[i * ch + c]; mono[got + i] = s / (float)ch; }
        got += k;
    }
    *rate = f->rate;
    snd_close(f);
    if (mono && !got) { free(mono); mono = NULL; }
    *n = got;
    return mono;
}
