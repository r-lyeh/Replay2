// audio.c: sounds through SDL3 (see audio.h)
#include "audio.h"
#include "sfxr.h"
#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

enum { VOICES = 16 };
static struct { SDL_AudioStream *s; int handle; Uint64 started; } voices[VOICES];
static SDL_AudioDeviceID dev;
static SDL_AudioSpec dev_spec;
static int next_handle = 1;

typedef struct cached { char path[1100]; SDL_Time mtime; float *s; int n, rate; } cached;   // (mono floats)
static cached *cache;
static int ncache;

bool audio_init(void) {
    if (dev) return true;
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) { SDL_Log("audio: %s (silent)", SDL_GetError()); return false; }
    dev = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
    if (!dev) { SDL_Log("audio: no device: %s (silent)", SDL_GetError()); return false; }
    if (!SDL_GetAudioDeviceFormat(dev, &dev_spec, NULL)) dev_spec = (SDL_AudioSpec){ SDL_AUDIO_F32, 2, 48000 };
    return true;
}

bool audio_ready(void) { return dev != 0; }

void audio_quit(void) {
    audio_stop(0);
    for (int i = 0; i < ncache; i++) free(cache[i].s);
    free(cache); cache = NULL; ncache = 0;
    if (dev) { SDL_CloseAudioDevice(dev); dev = 0; SDL_QuitSubSystem(SDL_INIT_AUDIO); }
}

static void drop(int i) { if (voices[i].s) SDL_DestroyAudioStream(voices[i].s); voices[i].s = NULL; voices[i].handle = 0; }

void audio_update(void) {
    for (int i = 0; i < VOICES; i++)
        if (voices[i].s && SDL_GetAudioStreamQueued(voices[i].s) == 0 && SDL_GetAudioStreamAvailable(voices[i].s) == 0) drop(i);
}

int audio_samples(const float *mono, int n, int rate, float volume, float pan, float pitch) {
    if (!dev || !mono || n <= 0) return 0;
    audio_update();
    int v = -1;
    for (int i = 0; i < VOICES && v < 0; i++) if (!voices[i].s) v = i;
    if (v < 0) {                          // (all busy: the oldest stops)
        v = 0;
        for (int i = 1; i < VOICES; i++) if (voices[i].started < voices[v].started) v = i;
        drop(v);
    }
    SDL_AudioSpec src = { SDL_AUDIO_F32, 2, rate };
    SDL_AudioStream *s = SDL_CreateAudioStream(&src, &dev_spec);
    if (!s) return 0;
    pan = pan < -1 ? -1 : pan > 1 ? 1 : pan;
    float l = pan > 0 ? 1 - pan : 1, r = pan < 0 ? 1 + pan : 1;
    float *st = malloc(sizeof *st * n * 2);
    if (!st) { SDL_DestroyAudioStream(s); return 0; }
    for (int i = 0; i < n; i++) { st[i * 2] = mono[i] * l; st[i * 2 + 1] = mono[i] * r; }
    SDL_SetAudioStreamGain(s, volume < 0 ? 0 : volume);
    if (pitch > 0 && pitch != 1) SDL_SetAudioStreamFrequencyRatio(s, pitch < 0.01f ? 0.01f : pitch > 100 ? 100 : pitch);
    SDL_PutAudioStreamData(s, st, (int)(sizeof *st * n * 2));
    SDL_FlushAudioStream(s);
    free(st);
    if (!SDL_BindAudioStream(dev, s)) { SDL_DestroyAudioStream(s); return 0; }
    voices[v].s = s;
    voices[v].handle = next_handle++;
    voices[v].started = SDL_GetTicksNS();
    return voices[v].handle;
}

bool audio_playing(int h) {
    audio_update();
    for (int i = 0; i < VOICES; i++) if (h && voices[i].handle == h) return true;
    return false;
}

void audio_stop(int h) {
    for (int i = 0; i < VOICES; i++) if (voices[i].s && (!h || voices[i].handle == h)) drop(i);
}

// a sound of the world's assets/: "jump" (jump.sfx), "x.sfx", "x.wav", "/assets/x.wav"; read again when changed
static cached *sound_of(const char *dir, const char *name) {
    char rel[512], path[1100];
    if (!strncmp(name, "/assets/", 8)) name += 8;
    else if (name[0] == '/') name++;
    const char *dot = strrchr(name, '.'), *slash = strrchr(name, '/');
    bool ext = dot && (!slash || dot > slash);
    SDL_snprintf(rel, sizeof rel, "%s%s", name, ext ? "" : ".sfx");
    SDL_snprintf(path, sizeof path, "%s/assets/%s", dir && *dir ? dir : ".", rel);
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path, &info)) { SDL_Log("sound: %s: not found", rel); return NULL; }
    cached *c = NULL;
    for (int i = 0; i < ncache; i++) if (!strcmp(cache[i].path, path)) c = &cache[i];
    if (c && c->mtime == info.modify_time) return c->s ? c : NULL;
    if (!c) {
        cache = realloc(cache, sizeof *cache * (ncache + 1));
        c = &cache[ncache++];
        memset(c, 0, sizeof *c);
        SDL_strlcpy(c->path, path, sizeof c->path);
    }
    free(c->s); c->s = NULL; c->n = 0;
    c->mtime = info.modify_time;
    const char *e = strrchr(rel, '.') + 1;
    if (!SDL_strcasecmp(e, "sfx")) {
        sfxr_params p;
        char err[200];
        if (!sfxr_load(&p, path, err, sizeof err)) { SDL_Log("sound: %s: %s", rel, err); return NULL; }
        c->n = sfxr_render(&p, 1, 4, &c->s);
        c->rate = SFXR_RATE;
    } else if (!SDL_strcasecmp(e, "wav")) {
        SDL_AudioSpec spec;
        Uint8 *buf = NULL, *conv = NULL;
        Uint32 len = 0;
        int clen = 0;
        SDL_AudioSpec mono = { SDL_AUDIO_F32, 1, 0 };
        if (!SDL_LoadWAV(path, &spec, &buf, &len)) { SDL_Log("sound: %s: %s", rel, SDL_GetError()); return NULL; }
        mono.freq = spec.freq;
        if (SDL_ConvertAudioSamples(&spec, buf, (int)len, &mono, &conv, &clen)) {
            c->s = malloc(clen);
            if (c->s) memcpy(c->s, conv, clen);
            c->n = clen / (int)sizeof(float);
            c->rate = spec.freq;
        }
        SDL_free(conv);
        SDL_free(buf);
    } else { SDL_Log("sound: %s: .sfx or .wav (others: not yet)", rel); return NULL; }
    return c->s ? c : NULL;
}

int audio_sound(const char *dir, const char *name, float volume, float pan, float pitch) {
    if (!dev || !name || !*name) return 0;
    cached *c = sound_of(dir, name);
    return c ? audio_samples(c->s, c->n, c->rate, volume, pan, pitch) : 0;
}
