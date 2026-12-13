// rec.c: screenshots and videos of the screen (see rec.h)
#include "rec.h"
#include "engine/audio.h"
#include "engine/image.h"
#include "engine/video.h"
#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

rec_set REC = { .editor = true, .mouse = true, .overlay = false, .audio = true, .fps = 30 };
enum { REC_QUEUE = 8 };                    // frames waiting for the encoder
static struct {
    bool on, want; int shot;               // recording; a video asked for; a screenshot (frames to go)
    int w, h, fps;
    Uint64 t0; int64_t last;               // the first frame's time; the last frame taken (its number)
    int owed;                              // frames gone by with no picture: the one before held
    char file[1200], said[1400]; int news;
    video *v;
    SDL_Thread *th; SDL_Mutex *mx; SDL_Condition *cv;
    struct { uint8_t *px; int before; } q[REC_QUEUE];
    int qh, qn; bool quit;
    int64_t pairs;                         // (the encoder's: the sound written so far)
    SDL_AtomicInt done;                    // 1 written, 2 not
} RG;

bool rec_on(void) { return RG.on || RG.want; }
bool rec_busy(void) { return !RG.on && RG.th; }
void rec_shot(void) { RG.shot = 2; }
void rec_start(void) { if (!RG.on && !RG.th) RG.want = true; }
bool rec_plain(void) { return (RG.on || RG.want || RG.shot) && !REC.overlay; }

// the world's .saves/shots/<game>_20270131_001.png, .saves/videos/..mp4, .saves/replays/..json5 (no world: the program's .saves/): today, the first
// number free
void rec_name(const char *world, const char *name, const char *ext, char *out, size_t cap) {
    const char *base = SDL_GetBasePath();
    char dir[1060], stem[140], *cwd = NULL;
    bool mp4 = !strcmp(ext, "mp4"), json = !strcmp(ext, "json5");
    if (!world || !*world) world = base ? base : "";
    else if (world[0] != '/' && world[0] != '\\' && world[1] != ':') cwd = SDL_GetCurrentDirectory();   // (whole: it goes to the clipboard)
    size_t n = strlen(world);
    SDL_snprintf(dir, sizeof dir, "%s%s%s.saves/%s", cwd ? cwd : "", world, n && world[n - 1] != '/' && world[n - 1] != '\\' ? "/" : "", mp4 ? "videos" : json ? "replays" : "shots");
    SDL_free(cwd);
    SDL_CreateDirectory(dir);
    SDL_strlcpy(stem, name && *name ? name : "replay", sizeof stem - 20);
    for (char *c = stem; *c; c++) if (strchr("/\\:*?\"<>|", *c)) *c = '_';
    SDL_Time t;
    SDL_DateTime at = { 0 };
    if (SDL_GetCurrentTime(&t) && SDL_TimeToDateTime(t, &at, true)) SDL_snprintf(stem + strlen(stem), sizeof stem - strlen(stem), "_%04d%02d%02d", at.year, at.month, at.day);
    for (int k = 1; k < 100000; k++) {
        bool taken = false;
        if (!mp4 && !json) { SDL_snprintf(out, cap, "%s/%s_%03d.jpg", dir, stem, k); taken = SDL_GetPathInfo(out, NULL); }   // (a screenshot's two files share theirs)
        SDL_snprintf(out, cap, "%s/%s_%03d.%s", dir, stem, k, ext);
        if (!taken && !SDL_GetPathInfo(out, NULL)) return;
    }
}

// ---- the picture on the clipboard: a PNG, and a BMP (what Windows takes as a picture) ----
typedef struct rec_clip { void *png, *bmp; size_t npng, nbmp; } rec_clip;
static const void *SDLCALL rec_clip_data(void *ud, const char *mime, size_t *n) {
    rec_clip *c = ud;
    bool png = mime && !strcmp(mime, "image/png");
    *n = png ? c->npng : mime && !strcmp(mime, "image/bmp") ? c->nbmp : 0;
    return !*n ? NULL : png ? c->png : c->bmp;
}
static void SDLCALL rec_clip_free(void *ud) { rec_clip *c = ud; SDL_free(c->png); SDL_free(c->bmp); SDL_free(c); }
static void rec_clipboard(const void *png, size_t n, uint8_t *px, int w, int h) {
    rec_clip *c = SDL_calloc(1, sizeof *c);
    c->png = SDL_malloc(n); memcpy(c->png, png, n); c->npng = n;
    SDL_Surface *s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, px, w * 4), *s24 = s ? SDL_ConvertSurface(s, SDL_PIXELFORMAT_BGR24) : NULL;   // (no alpha: some programs show it)
    SDL_IOStream *m = SDL_IOFromDynamicMem();
    if (s24 && m && SDL_SaveBMP_IO(s24, m, false)) {
        Sint64 k = SDL_TellIO(m);
        void *mem = SDL_GetPointerProperty(SDL_GetIOProperties(m), SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, NULL);
        if (mem && k > 0) { c->bmp = SDL_malloc((size_t)k); memcpy(c->bmp, mem, (size_t)k); c->nbmp = (size_t)k; }
    }
    if (m) SDL_CloseIO(m);
    SDL_DestroySurface(s24); SDL_DestroySurface(s);
    const char *mimes[2] = { "image/png", "image/bmp" };
    SDL_SetClipboardData(rec_clip_data, rec_clip_free, c, mimes, c->nbmp ? 2 : 1);
}
static void rec_shutter(void) {            // (r-lyeh's Spectral's camera)
    static float *s; static int n, rate; static bool tried;
    if (!tried) {
        tried = true;
        char p[1100];
        SDL_AudioSpec in; Uint8 *pcm = NULL; Uint32 bytes = 0;
        SDL_snprintf(p, sizeof p, "%seditor/camera.wav", SDL_GetBasePath() ? SDL_GetBasePath() : "");
        if (SDL_LoadWAV(p, &in, &pcm, &bytes)) {
            SDL_AudioSpec out = { SDL_AUDIO_F32, 1, in.freq };
            Uint8 *f = NULL; int fb = 0;
            if (SDL_ConvertAudioSamples(&in, pcm, (int)bytes, &out, &f, &fb)) { s = (float *)f; n = fb / 4; rate = in.freq; }   // (kept)
            SDL_free(pcm);
        }
    }
    if (s) audio_samples(s, n, rate, 0.8f, 0, 1);
}

// ---- frames ----
static void rec_pointer(uint8_t *px, int w, int h, int x0, int y0) {   // (the system's isn't in what's drawn: an arrow, X its edge, . inside)
    static const char *const arrow[] = { "X", "XX", "X.X", "X..X", "X...X", "X....X", "X.....X", "X......X", "X.......X", "X........X", "X.....XXXXX",
                                         "X..X..X", "X.X X..X", "XX  X..X", "X    X..X", "     X..X", "      XX" };
    for (int r = 0; r < (int)SDL_arraysize(arrow); r++) for (int c = 0; arrow[r][c]; c++) {
        int x = x0 + c, y = y0 + r;
        if (arrow[r][c] == ' ' || x < 0 || y < 0 || x >= w || y >= h) continue;
        memset(px + ((size_t)y * (size_t)w + (size_t)x) * 4, arrow[r][c] == 'X' ? 0 : 255, 3);
    }
}
static uint8_t *rec_grab(rd_backend *rd, rd_target t, const rec_view *v, int *w, int *h) {
    *w = *h = 0;
    rd->target_size(rd, t, w, h);
    uint8_t *px = *w > 0 && *h > 0 ? malloc((size_t)*w * (size_t)*h * 4) : NULL;
    if (!px || !rd->read_pixels(rd, t, px)) { free(px); return NULL; }
    for (size_t i = 3, n = (size_t)*w * (size_t)*h * 4; i < n; i += 4) px[i] = 255;
    float x = v->mx, y = v->my;
    bool in = x >= 0 && y >= 0;
    if (!REC.editor) {                     // (the game alone: the mouse over its picture)
        in = v->w > 0 && v->h > 0 && x >= v->x && y >= v->y && x < v->x + v->w && y < v->y + v->h;
        if (in) { x = (x - v->x) / v->w * (float)*w; y = (y - v->y) / v->h * (float)*h; }
    }
    if (REC.mouse && in) rec_pointer(px, *w, *h, (int)x, (int)y);
    return px;
}
static void rec_shot_save(uint8_t *px, int w, int h, const char *world, const char *name) {
    char png[1200], jpg[1200];
    rec_name(world, name, "png", png, sizeof png);
    SDL_snprintf(jpg, sizeof jpg, "%.*s.jpg", (int)strlen(png) - 4, png);
    size_t np = 0, nj = 0;
    unsigned char *p = image_encode("png", px, w, h, 0, 0, &np), *j = image_encode("jpg", px, w, h, 0, 92, &nj);
    bool ok = p && j && SDL_SaveFile(png, p, np) && SDL_SaveFile(jpg, j, nj);
    if (ok) { rec_shutter(); rec_clipboard(p, np, px, w, h); SDL_strlcpy(RG.said, png, sizeof RG.said); }
    else SDL_snprintf(RG.said, sizeof RG.said, "%s: %s", png, SDL_GetError());
    RG.news = ok ? 1 : 2;
    free(p); free(j);
}
static void rec_sound(bool last) {            // (the encoder's: what was heard meanwhile; where nothing was, silence, 0.2 s behind at most)
    float s[2 * 1024];
    int64_t want = (int64_t)(video_seconds(RG.v) * 48000) - (last ? 0 : 9600);
    for (int n; (!last || RG.pairs < want) && (n = audio_tapped(s, last ? (int)SDL_min(want - RG.pairs, 1024) : 1024)) > 0; RG.pairs += n) video_sound(RG.v, s, n);
    memset(s, 0, sizeof s);
    while (RG.pairs < want) { int n = (int)SDL_min(want - RG.pairs, 1024); video_sound(RG.v, s, n); RG.pairs += n; }
}
static int SDLCALL rec_thread(void *ud) {
    (void)ud;
    bool ok = true;
    for (;;) {
        SDL_LockMutex(RG.mx);
        while (!RG.qn && !RG.quit) SDL_WaitCondition(RG.cv, RG.mx);
        if (!RG.qn) { SDL_UnlockMutex(RG.mx); break; }
        uint8_t *px = RG.q[RG.qh].px;
        int before = RG.q[RG.qh].before;
        RG.qh = (RG.qh + 1) % REC_QUEUE; RG.qn--;
        SDL_UnlockMutex(RG.mx);
        video_hold(RG.v, before);
        ok = ok && video_picture(RG.v, px);
        free(px);
        rec_sound(false);
    }
    video_hold(RG.v, RG.owed);
    rec_sound(true);
    double secs = video_seconds(RG.v), mb = (double)video_bytes(RG.v) / 1e6;
    ok = video_close(RG.v) && ok;
    RG.v = NULL;
    if (ok) SDL_snprintf(RG.said, sizeof RG.said, "%s (%.1f s, %.1f MB)", RG.file, secs, mb); else SDL_snprintf(RG.said, sizeof RG.said, "%s: not written", RG.file);
    SDL_SetAtomicInt(&RG.done, ok ? 1 : 2);
    return 0;
}
static int64_t rec_number(void) { return (int64_t)((double)(SDL_GetTicksNS() - RG.t0) * RG.fps / 1e9 + 0.5); }   // (the frame it is now: the nearest)
static void rec_begin(int w, int h, const char *world, const char *name) {
    char err[400];
    RG.want = false;
    RG.w = w & ~1; RG.h = h & ~1; RG.fps = REC.fps;
    rec_name(world, name, "mp4", RG.file, sizeof RG.file);
    RG.v = video_open(RG.file, RG.w, RG.h, RG.fps, 48000, err, sizeof err);
    if (!RG.v) { SDL_strlcpy(RG.said, err, sizeof RG.said); RG.news = 2; return; }
    if (!RG.mx) { RG.mx = SDL_CreateMutex(); RG.cv = SDL_CreateCondition(); }
    RG.qh = RG.qn = RG.owed = 0; RG.quit = false; RG.pairs = 0; RG.last = -1;
    SDL_SetAtomicInt(&RG.done, 0);
    if (REC.audio) audio_tap(true);
    RG.t0 = SDL_GetTicksNS();
    RG.th = SDL_CreateThread(rec_thread, "rec", NULL);
    if (!RG.th) { audio_tap(false); video_close(RG.v); RG.v = NULL; SDL_strlcpy(RG.said, SDL_GetError(), sizeof RG.said); RG.news = 2; return; }
    RG.on = true;
    SDL_Log("rec: %s, %dx%d, %d a second%s", RG.file, RG.w, RG.h, RG.fps, REC.audio ? ", its sound" : "");
}
static void rec_push(const uint8_t *px, int w, int h, int before) {   // (the window resized meanwhile: its top left corner, black round it)
    SDL_LockMutex(RG.mx);
    bool full = RG.qn == REC_QUEUE;
    SDL_UnlockMutex(RG.mx);
    uint8_t *f = full ? NULL : calloc((size_t)RG.w * (size_t)RG.h, 4);
    if (!f) { RG.owed += before + 1; return; }
    for (int y = 0; y < SDL_min(h, RG.h); y++) memcpy(f + (size_t)y * (size_t)RG.w * 4, px + (size_t)y * (size_t)w * 4, (size_t)SDL_min(w, RG.w) * 4);
    SDL_LockMutex(RG.mx);
    int at = (RG.qh + RG.qn++) % REC_QUEUE;
    RG.q[at].px = f; RG.q[at].before = before + RG.owed;
    SDL_SignalCondition(RG.cv);
    SDL_UnlockMutex(RG.mx);
    RG.owed = 0;
}
void rec_frame(rd_backend *rd, rd_target window, rd_target game, const rec_view *v, const char *world, const char *name) {
    if (!RG.on && !RG.want && !RG.shot) return;
    bool shot = RG.shot && !--RG.shot, start = RG.want && !shot && !RG.shot;
    int64_t now = RG.on ? rec_number() : 0;
    bool due = start || (RG.on && now > RG.last);
    if (!shot && !due) return;
    int w, h;
    uint8_t *px = rec_grab(rd, REC.editor ? window : game, v, &w, &h);
    if (!px) { if (start) RG.want = false; return; }
    if (shot) rec_shot_save(px, w, h, world, name);
    if (start) rec_begin(w, h, world, name);
    if (due && RG.on) { rec_push(px, w, h, (int)(now - RG.last - 1)); RG.last = now; }
    free(px);
}
void rec_stop(void) {
    RG.want = false;
    if (!RG.on) return;
    RG.on = false;
    SDL_LockMutex(RG.mx);
    RG.owed += (int)SDL_max(rec_number() - RG.last, 0);
    RG.quit = true;
    SDL_SignalCondition(RG.cv);
    SDL_UnlockMutex(RG.mx);
}
int rec_poll(char *said, int cap) {
    int d = RG.th ? SDL_GetAtomicInt(&RG.done) : 0;
    if (d) {
        SDL_WaitThread(RG.th, NULL);
        RG.th = NULL;
        audio_tap(false);
        if (d == 1) SDL_SetClipboardText(RG.file);
        RG.news = d;
    }
    d = RG.news;
    RG.news = 0;
    if (d) { SDL_strlcpy(said, RG.said, (size_t)cap); SDL_Log("rec: %s", RG.said); }
    return d;
}
void rec_end(void) {
    rec_stop();
    if (RG.th) { SDL_WaitThread(RG.th, NULL); RG.th = NULL; SDL_Log("rec: %s", RG.said); }
    audio_tap(false);
}
