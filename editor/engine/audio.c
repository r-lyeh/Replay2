// audio.c: sounds through SDL3 (see audio.h)
#include "audio.h"
#include "sfxr.h"
#include "sound_file.h"
#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

enum { VOICES = 16, BUSES = 8 };
static struct { SDL_AudioStream *s; int handle; Uint64 started; float volume; int bus; bool paused; } voices[VOICES];
static struct { char name[24]; float volume; } buses[BUSES] = { { "master", 1 }, { "sfx", 1 }, { "music", 1 } };
static int nbuses = 3;
static void music_close(void);
static void music_feed(void);
// the music: one file streamed (decoded a piece at a time, kept half a second ahead), looping or once
static struct { SDL_AudioStream *s; snd_file *f; char path[1100]; float volume; bool loop, ended; } music;
static SDL_AudioDeviceID dev;
static SDL_AudioSpec dev_spec;
static int next_handle = 1;
static bool offline;                      // (no device: audio_mix asks the streams itself)
static bool audio__bind(SDL_AudioStream *s) { return offline || SDL_BindAudioStream(dev, s); }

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

bool audio_offline(void) {
    if (dev) return offline;
    offline = true;
    dev = (SDL_AudioDeviceID)-1;          // (there is one, as far as the rest goes)
    dev_spec = (SDL_AudioSpec){ SDL_AUDIO_F32, 2, 48000 };
    return true;
}
void audio_mix(float *out, int n) {
    memset(out, 0, sizeof *out * 2 * (size_t)n);
    if (!offline) return;
    music_feed();
    float buf[2048];
    for (int i = -1; i < VOICES; i++) {
        SDL_AudioStream *s = i < 0 ? music.s : voices[i].s;
        if (!s || (i >= 0 && voices[i].paused)) continue;
        for (int at = 0; at < n; ) {
            int k = SDL_min(n - at, 1024), got = SDL_GetAudioStreamData(s, buf, k * 8) / 8;
            if (got <= 0) break;
            for (int q = 0; q < got * 2; q++) out[at * 2 + q] += buf[q];
            at += got;
        }
    }
    audio_update();
}

// what the device plays, mixed, into a stream of its own: turned into 48000 pairs a second there
static SDL_AudioStream *tap;
static void SDLCALL tap_mixed(void *ud, const SDL_AudioSpec *spec, float *buf, int bytes) {   // (the audio thread)
    SDL_AudioSpec in = { SDL_AUDIO_F32, spec->channels, spec->freq };
    SDL_SetAudioStreamFormat(ud, &in, NULL);
    SDL_PutAudioStreamData(ud, buf, bytes);
}
void audio_tap(bool on) {
    if (dev && !offline) SDL_SetAudioPostmixCallback(dev, NULL, NULL);   // (it waits for the one running)
    if (tap) { SDL_DestroyAudioStream(tap); tap = NULL; }
    if (!on || !dev || offline) return;
    SDL_AudioSpec out = { SDL_AUDIO_F32, 2, 48000 };
    tap = SDL_CreateAudioStream(&dev_spec, &out);
    if (tap && !SDL_SetAudioPostmixCallback(dev, tap_mixed, tap)) { SDL_DestroyAudioStream(tap); tap = NULL; }
}
int audio_tapped(float *out, int n) { int k = tap ? SDL_GetAudioStreamData(tap, out, n * 8) : 0; return k > 0 ? k / 8 : 0; }

void audio_quit(void) {
    audio_tap(false);
    audio_stop(0);
    music_close();
    for (int i = 0; i < ncache; i++) free(cache[i].s);
    free(cache); cache = NULL; ncache = 0;
    if (offline) { offline = false; dev = 0; }
    else if (dev) { SDL_CloseAudioDevice(dev); dev = 0; SDL_QuitSubSystem(SDL_INIT_AUDIO); }
}

static void drop(int i) { if (voices[i].s) SDL_DestroyAudioStream(voices[i].s); voices[i].s = NULL; voices[i].handle = 0; }

static void music_close(void) {
    if (music.s) SDL_DestroyAudioStream(music.s);
    snd_close(music.f);
    memset(&music, 0, sizeof music);
}
static void music_feed(void) {             // (half a second ahead)
    if (!music.s || !music.f) return;
    int ch = snd_channels(music.f), rate = snd_rate(music.f);
    float buf[4096];
    int guard = 0;
    while (!music.ended && SDL_GetAudioStreamQueued(music.s) < (int)(rate * ch * sizeof(float)) / 2 && guard++ < 64) {
        int k = snd_read(music.f, buf, 4096 / ch);
        if (k <= 0) {
            if (music.loop && snd_rewind(music.f) && guard < 63) continue;
            music.ended = true;
            SDL_FlushAudioStream(music.s);
            break;
        }
        SDL_PutAudioStreamData(music.s, buf, (int)(sizeof(float) * (size_t)k * (size_t)ch));
    }
    if (music.ended && SDL_GetAudioStreamQueued(music.s) == 0 && SDL_GetAudioStreamAvailable(music.s) == 0) music_close();
}
void audio_update(void) {
    for (int i = 0; i < VOICES; i++)
        if (voices[i].s && SDL_GetAudioStreamQueued(voices[i].s) == 0 && SDL_GetAudioStreamAvailable(voices[i].s) == 0) drop(i);
    music_feed();
}

static int bus_of(const char *name, bool make) {
    for (int i = 0; i < nbuses; i++) if (!SDL_strcasecmp(buses[i].name, name)) return i;
    if (!make || nbuses == BUSES) return -1;
    SDL_strlcpy(buses[nbuses].name, name, sizeof buses[nbuses].name);
    buses[nbuses].volume = 1;
    return nbuses++;
}
static float gain_of(float volume, int bus) { return (volume < 0 ? 0 : volume) * buses[bus].volume * (bus ? buses[0].volume : 1); }
void audio_bus_volume(const char *bus, float volume) {
    int b = bus_of(bus && *bus ? bus : "master", true);
    if (b < 0) return;
    buses[b].volume = volume < 0 ? 0 : volume > 4 ? 4 : volume;
    for (int i = 0; i < VOICES; i++) if (voices[i].s && (b == 0 || voices[i].bus == b)) SDL_SetAudioStreamGain(voices[i].s, gain_of(voices[i].volume, voices[i].bus));
    if (music.s) SDL_SetAudioStreamGain(music.s, gain_of(music.volume, 2));
}
float audio_bus(const char *bus) { int b = bus_of(bus && *bus ? bus : "master", false); return b < 0 ? 1 : buses[b].volume; }
static int samples_bus(const float *mono, int n, int rate, float volume, float pan, float pitch, int bus);
int audio_samples(const float *mono, int n, int rate, float volume, float pan, float pitch) { return samples_bus(mono, n, rate, volume, pan, pitch, 1); }
static int samples_bus(const float *mono, int n, int rate, float volume, float pan, float pitch, int bus) {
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
    SDL_SetAudioStreamGain(s, gain_of(volume, bus));
    if (pitch > 0 && pitch != 1) SDL_SetAudioStreamFrequencyRatio(s, pitch < 0.01f ? 0.01f : pitch > 100 ? 100 : pitch);
    SDL_PutAudioStreamData(s, st, (int)(sizeof *st * n * 2));
    SDL_FlushAudioStream(s);
    free(st);
    if (!audio__bind(s)) { SDL_DestroyAudioStream(s); return 0; }
    voices[v].s = s;
    voices[v].paused = false;
    voices[v].handle = next_handle++;
    voices[v].started = SDL_GetTicksNS();
    voices[v].volume = volume; voices[v].bus = bus;
    return voices[v].handle;
}

bool audio_playing(int h) {
    audio_update();
    for (int i = 0; i < VOICES; i++) if (h && voices[i].handle == h) return true;
    return false;
}

void audio_pause(int h, bool on) {
    for (int i = 0; i < VOICES; i++) {
        if (!voices[i].s || voices[i].handle != h || voices[i].paused == on) continue;
        if (on) { if (!offline) SDL_UnbindAudioStream(voices[i].s); }   // (unbound: kept where it was, the device not reading it)
        else if (!audio__bind(voices[i].s)) { drop(i); continue; }
        voices[i].paused = on;
    }
}
bool audio_paused(int h) {
    for (int i = 0; i < VOICES; i++) if (h && voices[i].s && voices[i].handle == h) return voices[i].paused;
    return false;
}

void audio_stop(int h) {
    for (int i = 0; i < VOICES; i++) if (voices[i].s && (!h || voices[i].handle == h)) drop(i);
}

// a name of the world's assets/: "jump" (+ def: ".sfx"), "x.wav", "/assets/x.ogg" -> its path and its name from assets/
static void asset_path(const char *dir, const char *name, const char *def, char *rel, int relcap, char *path, int cap) {
    if (!strncmp(name, "/assets/", 8)) name += 8;
    else if (name[0] == '/') name++;
    const char *dot = strrchr(name, '.'), *slash = strrchr(name, '/');
    bool ext = dot && (!slash || dot > slash);
    SDL_snprintf(rel, relcap, "%s%s", name, ext ? "" : def);
    SDL_snprintf(path, cap, "%s/assets/%s", dir && *dir ? dir : ".", rel);
}
// a sound of the world's assets/: "jump" (jump.sfx), "x.sfx", "x.wav", "x.ogg", "x.mp3", "x.flac", "/assets/x.wav";
// read again when changed
static cached *sound_of(const char *dir, const char *name) {
    char rel[512], path[1100];
    asset_path(dir, name, ".sfx", rel, sizeof rel, path, sizeof path);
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
    } else if (snd_known(rel)) {
        c->s = snd_load_mono(path, &c->n, &c->rate);
        if (!c->s) return NULL;
    } else { SDL_Log("sound: %s: .sfx, .wav, .ogg, .mp3 or .flac", rel); return NULL; }
    return c->s ? c : NULL;
}

int audio_sound(const char *dir, const char *name, float volume, float pan, float pitch) { return audio_sound_bus(dir, name, "sfx", volume, pan, pitch); }
int audio_sound_bus(const char *dir, const char *name, const char *bus, float volume, float pan, float pitch) {
    if (!dev || !name || !*name) return 0;
    cached *c = sound_of(dir, name);
    int b = bus_of(bus && *bus ? bus : "sfx", true);
    return c ? samples_bus(c->s, c->n, c->rate, volume, pan, pitch, b < 1 ? 1 : b) : 0;
}

bool audio_music(const char *dir, const char *name, float volume, bool loop) {
    if (!name || !*name) { music_close(); return true; }
    char rel[512], path[1100];
    asset_path(dir, name, ".ogg", rel, sizeof rel, path, sizeof path);
    if (music.s && !strcmp(music.path, path)) {   // (the same music: its volume, how it ends)
        music.volume = volume; music.loop = loop;
        SDL_SetAudioStreamGain(music.s, gain_of(volume, 2));
        return true;
    }
    music_close();
    if (!dev) return false;
    snd_file *f = snd_open(path);
    if (!f) { SDL_Log("music: %s: not found, or not .ogg, .mp3, .flac or .wav", rel); return false; }
    SDL_AudioSpec src = { SDL_AUDIO_F32, snd_channels(f), snd_rate(f) };
    SDL_AudioStream *s = SDL_CreateAudioStream(&src, &dev_spec);
    if (!s || !audio__bind(s)) { if (s) SDL_DestroyAudioStream(s); snd_close(f); return false; }
    music.s = s; music.f = f; music.volume = volume; music.loop = loop; music.ended = false;
    SDL_strlcpy(music.path, path, sizeof music.path);
    SDL_SetAudioStreamGain(s, gain_of(volume, 2));
    music_feed();
    return true;
}
bool audio_music_playing(void) { return music.s != NULL; }
