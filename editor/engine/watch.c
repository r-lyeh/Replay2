// watch.c: see watch.h
#include "watch.h"
#include <SDL3/SDL.h>
#include <string.h>

enum { WATCH_MAX = 8, WATCH_MS = 2000, WATCH_WAKE = 200, WATCH_FORGET = 10000 };   // (ms: a walk every 2 s; Windows' thread wakes to see what's asked, reading nothing)
typedef struct watch_root { char dir[1024]; Uint64 asked, sum; unsigned gen; void *heard; } watch_root;   // (gen: 0, not looked at yet)
static struct {
    SDL_Thread *t;
    SDL_Mutex *m;
    SDL_Condition *wake;
    watch_root r[WATCH_MAX];
    int n;
    unsigned gens;
    bool quit;
} WT;

#if defined(_WIN32)
// Windows says when something changes below a folder (names, sizes, writes)
__declspec(dllimport) void *__stdcall FindFirstChangeNotificationW(const wchar_t *dir, int below, unsigned long what);
__declspec(dllimport) int __stdcall FindNextChangeNotification(void *h);
__declspec(dllimport) int __stdcall FindCloseChangeNotification(void *h);
__declspec(dllimport) unsigned long __stdcall WaitForMultipleObjects(unsigned long n, void *const *h, int all, unsigned long ms);
#define WATCH_NONE ((void *)(intptr_t)-1)
static void watch__close(watch_root *r) { if (r->heard && r->heard != WATCH_NONE) FindCloseChangeNotification(r->heard); r->heard = NULL; }
static int SDLCALL watch__loop(void *ud) {
    (void)ud;
    SDL_LockMutex(WT.m);
    while (!WT.quit) {
        void *h[WATCH_MAX];
        unsigned long n = 0;
        Uint64 now = SDL_GetTicks();
        for (int i = 0; i < WT.n; i++) {
            watch_root *r = &WT.r[i];
            if (r->asked < now && now - r->asked > WATCH_FORGET) { watch__close(r); WT.r[i--] = WT.r[--WT.n]; continue; }   // (nobody asks: a world closed)
            if (!r->heard) {
                wchar_t *w = (wchar_t *)SDL_iconv_string("UTF-16LE", "UTF-8", r->dir, SDL_strlen(r->dir) + 1);
                r->heard = w ? FindFirstChangeNotificationW(w, 1, 0x1 | 0x2 | 0x8 | 0x10) : WATCH_NONE;
                SDL_free(w);
                r->gen = ++WT.gens;       // (heard from now on: looked at once, for what changed before)
            }
            if (r->heard != WATCH_NONE) h[n++] = r->heard;
        }
        SDL_UnlockMutex(WT.m);
        unsigned long k = n ? WaitForMultipleObjects(n, h, 0, WATCH_WAKE) : 0x102;
        if (!n) SDL_Delay(WATCH_WAKE);
        if (k < n) SDL_Delay(50);         // (a save is several changes: together)
        SDL_LockMutex(WT.m);
        if (k < n) for (int i = 0; i < WT.n; i++) if (WT.r[i].heard == h[k]) { WT.r[i].gen = ++WT.gens; FindNextChangeNotification(h[k]); }
    }
    for (int i = 0; i < WT.n; i++) watch__close(&WT.r[i]);
    SDL_UnlockMutex(WT.m);
    return 0;
}
#undef WATCH_NONE
#else
static Uint64 watch__hash(Uint64 h, const void *p, size_t n) {
    const unsigned char *s = p;
    for (size_t i = 0; i < n; i++) h = (h ^ s[i]) * 0x100000001b3u;
    return h;
}
typedef struct watch__walk { Uint64 sum; int depth; } watch__walk;
static SDL_EnumerationResult SDLCALL watch__entry(void *ud, const char *dir, const char *name) {
    watch__walk *w = ud;
    if (WT.quit) return SDL_ENUM_SUCCESS;
    if (!strcmp(name, ".git") || !strcmp(name, ".build") || !strcmp(name, ".saves")) return SDL_ENUM_CONTINUE;
    char path[1400];
    SDL_PathInfo info;
    SDL_snprintf(path, sizeof path, "%s%s", dir, name);   // (dir: with its slash)
    if (!SDL_GetPathInfo(path, &info)) return SDL_ENUM_CONTINUE;
    Uint64 h = watch__hash(0xcbf29ce484222325u, path, strlen(path));
    if (info.type == SDL_PATHTYPE_DIRECTORY) {
        if (w->depth < 24) { w->depth++; SDL_EnumerateDirectory(path, watch__entry, w); w->depth--; }
    } else {
        h = watch__hash(h, &info.modify_time, sizeof info.modify_time);
        h = watch__hash(h, &info.size, sizeof info.size);
    }
    w->sum += h * 0x9e3779b97f4a7c15u;    // (a sum: whatever order they come in)
    return SDL_ENUM_CONTINUE;
}
static int SDLCALL watch__loop(void *ud) {
    (void)ud;
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
    SDL_LockMutex(WT.m);
    while (!WT.quit) {
        Uint64 t0 = SDL_GetTicks();
        for (int i = 0; i < WT.n && !WT.quit; i++) {
            if (t0 - WT.r[i].asked > WATCH_FORGET && WT.r[i].asked < t0) { WT.r[i--] = WT.r[--WT.n]; continue; }   // (nobody asks: a world closed)
            char dir[1024];
            SDL_strlcpy(dir, WT.r[i].dir, sizeof dir);
            SDL_UnlockMutex(WT.m);
            watch__walk w = { 1, 0 };
            SDL_EnumerateDirectory(dir, watch__entry, &w);
            SDL_LockMutex(WT.m);
            for (int k = 0; k < WT.n; k++) if (!strcmp(WT.r[k].dir, dir) && (WT.r[k].sum != w.sum || !WT.r[k].gen)) { WT.r[k].sum = w.sum; WT.r[k].gen = ++WT.gens; }
        }
        Uint64 took = SDL_GetTicks() - t0;   // (a big folder, a slow disk: a fifth of its time at most)
        if (!WT.quit) SDL_WaitConditionTimeout(WT.wake, WT.m, (Sint32)SDL_clamp(took * 4, WATCH_MS, 10000));
    }
    SDL_UnlockMutex(WT.m);
    return 0;
}
#endif
void watch_start(void) {
    if (WT.t) return;
    WT.m = SDL_CreateMutex(); WT.wake = SDL_CreateCondition();
    WT.quit = false;
    WT.t = WT.m && WT.wake ? SDL_CreateThread(watch__loop, "watch", NULL) : NULL;
}
void watch_stop(void) {
    if (!WT.t) return;
    SDL_LockMutex(WT.m);
    WT.quit = true;
    SDL_SignalCondition(WT.wake);
    SDL_UnlockMutex(WT.m);
    SDL_WaitThread(WT.t, NULL);
    SDL_DestroyCondition(WT.wake); SDL_DestroyMutex(WT.m);
    SDL_zero(WT);
}
void watch_look(void) {
    if (!WT.t) return;
    SDL_LockMutex(WT.m);
    for (int i = 0; i < WT.n; i++) if (WT.r[i].gen) WT.r[i].gen = ++WT.gens;
    SDL_UnlockMutex(WT.m);
}
bool watch_same(const char *dir, unsigned *last) {
    if (!WT.t || !dir || !*dir) return false;
    unsigned gen = 0;
    bool found = false;
    SDL_LockMutex(WT.m);
    for (int i = 0; i < WT.n; i++) if (!strcmp(WT.r[i].dir, dir)) { WT.r[i].asked = SDL_GetTicks(); gen = WT.r[i].gen; found = true; }
    if (!found && WT.n < WATCH_MAX) {
        watch_root *r = &WT.r[WT.n++];
        memset(r, 0, sizeof *r);
        SDL_strlcpy(r->dir, dir, sizeof r->dir);
        r->asked = SDL_GetTicks();
        SDL_SignalCondition(WT.wake);
        found = true;
    }
    SDL_UnlockMutex(WT.m);
    if (!found) return false;             // (no room: it polls)
    if (gen == *last) return true;        // (0: not looked at yet: it'll be, and then it's asked to look once)
    *last = gen;
    return gen == 0;
}
