// stage.c: see stage.h
#include "stage.h"
#include <stdlib.h>
#if defined(_WIN32)
__declspec(dllimport) void *__stdcall GetCurrentThread(void);
__declspec(dllimport) int __stdcall GetThreadTimes(void *thread, void *made, void *ended, void *kernel, void *user);
#else
#include <signal.h>
#include <time.h>
#endif

RP_TLS int rp_ctx;

typedef struct stage_job { stage_fn fn; void *ud; bool done; } stage_job;
static struct {
    SDL_Thread *t;
    SDL_ThreadID id;
    SDL_Mutex *m;
    SDL_Condition *to_stage, *to_main;
    stage_job *for_stage, *for_main;      // (asked for, not begun)
    stage_job begun;                      // (stage_begin's)
    bool going, in_main;                  // (the main thread's: begun and not joined; doing what the stage asked)
    bool quit;
    Uint64 cpu;                           // (the stage's, for stage_run's jobs)
    void (*wait)(void *ud, Uint64 ms);
    void *ud;
} ST;

typedef struct stage_entry { SDL_ThreadFunction fn; void *ud; } stage_entry;
static int SDLCALL stage__entry(void *p) {
    stage_entry e = *(stage_entry *)p;
    free(p);
#if !defined(_WIN32)
    stack_t ss = { 0 };                   // (a stack overflow is reported on another stack: each thread's own)
    ss.ss_size = 65536;
    ss.ss_sp = malloc(ss.ss_size);
    if (ss.ss_sp) sigaltstack(&ss, NULL);
#endif
    int r = e.fn(e.ud);
#if !defined(_WIN32)
    if (ss.ss_sp) {
        stack_t off = { 0 };
        off.ss_flags = SS_DISABLE;
        off.ss_size = 65536;
        sigaltstack(&off, NULL);
        free(ss.ss_sp);
    }
#endif
    return r;
}
SDL_Thread *stage_thread(SDL_ThreadFunction fn, const char *name, void *ud) {
    stage_entry *e = malloc(sizeof *e);
    if (!e) return NULL;
    *e = (stage_entry){ fn, ud };
    SDL_PropertiesID p = SDL_CreateProperties();
    SDL_SetPointerProperty(p, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, (void *)stage__entry);
    SDL_SetStringProperty(p, SDL_PROP_THREAD_CREATE_NAME_STRING, name);
    SDL_SetPointerProperty(p, SDL_PROP_THREAD_CREATE_USERDATA_POINTER, e);
    SDL_SetNumberProperty(p, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, 8 << 20);
    SDL_Thread *t = SDL_CreateThreadWithProperties(p);
    SDL_DestroyProperties(p);
    if (!t) free(e);
    return t;
}

static Uint64 stage__cpu(void) {           // this thread's, ns
#if defined(_WIN32)
    Uint64 made, ended, kernel = 0, user = 0;   // (FILETIMEs: 100 ns each)
    return GetThreadTimes(GetCurrentThread(), &made, &ended, &kernel, &user) ? (kernel + user) * 100 : 0;
#else
    struct timespec t;
    return clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t) ? 0 : (Uint64)t.tv_sec * 1000000000u + (Uint64)t.tv_nsec;
#endif
}
Uint64 stage_cpu(void) {
    Uint64 other = 0;
    if (ST.m && !stage_here()) { SDL_LockMutex(ST.m); other = ST.cpu; SDL_UnlockMutex(ST.m); }
    return stage__cpu() + other;
}
static void stage__do(stage_job **slot, SDL_Condition *back) {   // (locked) the job there, done; locked again
    stage_job *j = *slot;
    *slot = NULL;
    SDL_UnlockMutex(ST.m);
    bool main = slot == &ST.for_main, was = ST.in_main;
    if (main) ST.in_main = true;
    j->fn(j->ud);
    if (main) ST.in_main = was;
    SDL_LockMutex(ST.m);
    if (slot == &ST.for_stage) ST.cpu = stage__cpu();
    j->done = true;
    SDL_SignalCondition(back);
}
static int SDLCALL stage__loop(void *ud) {
    (void)ud;
    SDL_LockMutex(ST.m);
    ST.id = SDL_GetCurrentThreadID();
    SDL_SignalCondition(ST.to_main);
    while (!ST.quit) {
        if (ST.for_stage) stage__do(&ST.for_stage, ST.to_main);
        else SDL_WaitCondition(ST.to_stage, ST.m);
    }
    SDL_UnlockMutex(ST.m);
    return 0;
}
bool stage_start(void (*wait)(void *ud, Uint64 ms), void *ud) {
    if (ST.t) return true;
    ST.m = SDL_CreateMutex(); ST.to_stage = SDL_CreateCondition(); ST.to_main = SDL_CreateCondition();
    ST.quit = false; ST.id = 0; ST.wait = wait; ST.ud = ud;
    ST.t = ST.m && ST.to_stage && ST.to_main ? stage_thread(stage__loop, "game", NULL) : NULL;
    if (!ST.t) return false;
    SDL_LockMutex(ST.m);
    while (!ST.id) SDL_WaitCondition(ST.to_main, ST.m);
    SDL_UnlockMutex(ST.m);
    return true;
}
static void each__stop(void);
void stage_stop(void) {
    each__stop();
    if (!ST.t) return;
    stage_join();
    SDL_LockMutex(ST.m);
    ST.quit = true;
    SDL_SignalCondition(ST.to_stage);
    SDL_UnlockMutex(ST.m);
    SDL_WaitThread(ST.t, NULL);
    SDL_DestroyCondition(ST.to_stage); SDL_DestroyCondition(ST.to_main); SDL_DestroyMutex(ST.m);
    SDL_zero(ST);
}

// the pieces' helpers: made when first needed, asleep between
static struct {
    SDL_Mutex *m; SDL_Condition *go, *back;
    SDL_Thread *t[15]; int nt, active;
    unsigned batch; bool quit;
    int n; void (*fn)(void *ud, int i); void *ud;
    SDL_AtomicInt next;
} EACH;
static void each__some(int n, void (*fn)(void *, int), void *ud) { for (int i; (i = SDL_AddAtomicInt(&EACH.next, 1)) < n; ) fn(ud, i); }
static int SDLCALL each__loop(void *none) {
    (void)none;
    SDL_LockMutex(EACH.m);
    for (unsigned seen = 0;;) {
        while (!EACH.quit && EACH.batch == seen) SDL_WaitCondition(EACH.go, EACH.m);
        if (EACH.quit) break;
        seen = EACH.batch;
        int n = EACH.n;
        void (*fn)(void *, int) = EACH.fn;
        void *ud = EACH.ud;
        if (!n) continue;                 // (woken late: it's all done)
        EACH.active++;
        SDL_UnlockMutex(EACH.m);
        each__some(n, fn, ud);
        SDL_LockMutex(EACH.m);
        if (!--EACH.active) SDL_SignalCondition(EACH.back);
    }
    SDL_UnlockMutex(EACH.m);
    return 0;
}
void stage_each(int n, void (*fn)(void *ud, int i), void *ud) {
    if (!EACH.m && n > 1) {
        EACH.m = SDL_CreateMutex(); EACH.go = SDL_CreateCondition(); EACH.back = SDL_CreateCondition();
        int most = SDL_clamp(SDL_GetNumLogicalCPUCores() - 1, 0, (int)SDL_arraysize(EACH.t));
        while (EACH.nt < most && (EACH.t[EACH.nt] = SDL_CreateThread(each__loop, "each", NULL)) != NULL) EACH.nt++;
    }
    if (n < 2 || !EACH.nt) { for (int i = 0; i < n; i++) fn(ud, i); return; }
    SDL_LockMutex(EACH.m);
    EACH.n = n; EACH.fn = fn; EACH.ud = ud; EACH.batch++;
    SDL_SetAtomicInt(&EACH.next, 0);
    SDL_BroadcastCondition(EACH.go);
    SDL_UnlockMutex(EACH.m);
    each__some(n, fn, ud);
    SDL_LockMutex(EACH.m);
    while (EACH.active) SDL_WaitCondition(EACH.back, EACH.m);
    EACH.n = 0;
    SDL_UnlockMutex(EACH.m);
}
static void each__stop(void) {
    if (!EACH.m) return;
    SDL_LockMutex(EACH.m);
    EACH.quit = true;
    SDL_BroadcastCondition(EACH.go);
    SDL_UnlockMutex(EACH.m);
    for (int i = 0; i < EACH.nt; i++) SDL_WaitThread(EACH.t[i], NULL);
    SDL_DestroyCondition(EACH.go); SDL_DestroyCondition(EACH.back); SDL_DestroyMutex(EACH.m);
    SDL_zero(EACH);
}
bool stage_on(void) { return ST.t != NULL; }
bool stage_here(void) { return ST.t && SDL_GetCurrentThreadID() == ST.id; }

static void stage__wait(stage_job *j) {   // (locked) till it's done, what it asks of this thread done meanwhile
    Uint64 t0 = SDL_GetTicks();
    while (!j->done) {
        if (ST.for_main) { stage__do(&ST.for_main, ST.to_stage); t0 = SDL_GetTicks(); continue; }   // (its time isn't the job's)
        if (!SDL_WaitConditionTimeout(ST.to_main, ST.m, 8) && ST.wait && !j->done && !ST.for_main) {
            SDL_UnlockMutex(ST.m);
            ST.wait(ST.ud, SDL_GetTicks() - t0);
            SDL_LockMutex(ST.m);
        }
    }
}
void stage_run(stage_fn fn, void *ud) {
    if (!ST.t || rp_ctx || stage_here()) { fn(ud); return; }
    if (!ST.in_main) stage_join();        // (one begun: first; not from what it asked of us: it waits for that)
    stage_job j = { fn, ud, false };
    SDL_LockMutex(ST.m);
    ST.for_stage = &j;
    SDL_SignalCondition(ST.to_stage);
    stage__wait(&j);
    SDL_UnlockMutex(ST.m);
}
void stage_begin(stage_fn fn, void *ud) {
    if (!ST.t || rp_ctx || stage_here()) { fn(ud); return; }
    stage_join();
    ST.begun = (stage_job){ fn, ud, false };
    ST.going = true;
    SDL_LockMutex(ST.m);
    ST.for_stage = &ST.begun;
    SDL_SignalCondition(ST.to_stage);
    SDL_UnlockMutex(ST.m);
}
bool stage_going(void) { return ST.going; }
void stage_join(void) {
    if (!ST.going || ST.in_main) return;
    SDL_LockMutex(ST.m);
    stage__wait(&ST.begun);
    SDL_UnlockMutex(ST.m);
    ST.going = false;
}
void stage_main(stage_fn fn, void *ud) {
    if (!stage_here()) { fn(ud); return; }
    stage_job j = { fn, ud, false };
    SDL_LockMutex(ST.m);
    ST.for_main = &j;
    SDL_SignalCondition(ST.to_main);
    while (!j.done) {
        if (ST.for_stage) stage__do(&ST.for_stage, ST.to_main);   // (what the main thread asks meanwhile: the stopped code's variables)
        else SDL_WaitCondition(ST.to_stage, ST.m);
    }
    SDL_UnlockMutex(ST.m);
}
