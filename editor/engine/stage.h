// stage.h: the threads the engine's work runs on (docs/DESIGN.md, "Threads").
//
//   The stage is a thread of the game's own: ticks, keys given to systems, a world opened. While it works the main
//   thread waits, but alive: it hears the window's events, so a long tick (or one that never ends) doesn't hang the
//   program: the window answers, and Esc stops the system. One at a time: whoever runs owns the world, so nothing is locked.
//   Work that owns all it touches (a world of its own: a thumbnail) goes to a worker, beside the open world: what the
//   engine keeps between calls (caches by file, by query) is kept apart for it, by rp_ctx.
#pragma once
#include <SDL3/SDL.h>
#include <stdbool.h>

#if defined(_MSC_VER) && !defined(__clang__)
#define RP_TLS __declspec(thread)
#else
#define RP_TLS _Thread_local
#endif
enum { RP_OPEN, RP_THUMB, RP_LOAD, RP_CTXS };   // the open world's (main and the stage: never both at once); a thumbnail's worker; a world being opened
extern RP_TLS int rp_ctx;                 // whose caches this thread uses

typedef void (*stage_fn)(void *ud);
// started (once): wait is called on the main thread every 8 ms or so while the stage works, with how long it has
bool stage_start(void (*wait)(void *ud, Uint64 ms), void *ud);
void stage_stop(void);
bool stage_here(void);                    // on the stage?
bool stage_on(void);
void stage_run(stage_fn fn, void *ud);    // from the main thread: fn on the stage, till it returns. No stage, or on it already: here
// the same, not waited for: fn runs there while the main thread does what doesn't touch the world (the frame put on screen);
// then stage_join, before it does. ud stays till then. No stage: run here, at once
void stage_begin(stage_fn fn, void *ud);
bool stage_going(void);                   // begun, not joined
void stage_join(void);
void stage_main(stage_fn fn, void *ud);   // from the stage: fn on the main thread meanwhile (a breakpoint's frames); it may stage_run again
Uint64 stage_cpu(void);                   // ns of the CPU this thread used, and the stage for it: what's ours of a slow frame, not the other programs'
// many small pieces of work that touch nothing of each other's (a pose each), fn(ud, 0..n-1), on every CPU, this thread too; back when
// all are done. From the main thread
void stage_each(int n, void (*fn)(void *ud, int i), void *ud);
// a thread for C²'s code: a stack of 8 MB (its parser), its overflows caught
SDL_Thread *stage_thread(SDL_ThreadFunction fn, const char *name, void *ud);
