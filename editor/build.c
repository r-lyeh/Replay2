// build.c: see build.h
#include "build.h"
#include <SDL3/SDL.h>
#include <string.h>

static struct { SDL_AtomicInt state; bool fast, ok; char *out; } BLD;

void build_exe(char *out, int cap) {
    const char *base = SDL_GetBasePath();
#if defined(_WIN32)
    SDL_snprintf(out, (size_t)cap, "%sreplay.exe", base ? base : "");
#else
    SDL_snprintf(out, (size_t)cap, "%sreplay", base ? base : "");
#endif
}
static void build__file(const char *name, char *out, int cap) { const char *base = SDL_GetBasePath(); SDL_snprintf(out, (size_t)cap, "%s%s", base ? base : "", name); }
bool build_can(void) {
    char a[1200], b[1200];
    build__file("replay.c", a, sizeof a);
#if defined(_WIN32)
    build__file("Make.bat", b, sizeof b);
#else
    build__file("Makefile", b, sizeof b);
#endif
    return SDL_GetPathInfo(a, NULL) && SDL_GetPathInfo(b, NULL);
}
static int SDLCALL build__thread(void *none) {
    (void)none;
    char dir[1200], exe[1200], aside[1200] = "";
    build__file("", dir, sizeof dir);
    build_exe(exe, sizeof exe);
#if defined(_WIN32)
    // a program that's running can't be written, but it can be renamed: replay_was.exe (or 2, 3...: those still running)
    for (int i = 1; i < 10; i++) {
        char name[40];
        SDL_snprintf(name, sizeof name, i == 1 ? "replay_was.exe" : "replay_was%d.exe", i);
        build__file(name, aside, sizeof aside);
        SDL_RemovePath(aside);
        if (!SDL_GetPathInfo(aside, NULL) && SDL_RenamePath(exe, aside)) break;
        aside[0] = 0;
    }
    // (an assistant's app may start us with few variables: those Visual Studio's scripts read)
    SDL_Environment *env = SDL_CreateEnvironment(true);
    SDL_SetEnvironmentVariable(env, "ProgramFiles", "C:\\Program Files", false);
    SDL_SetEnvironmentVariable(env, "ProgramFiles(x86)", "C:\\Program Files (x86)", false);
    SDL_SetEnvironmentVariable(env, "ProgramData", "C:\\ProgramData", false);
    SDL_SetEnvironmentVariable(env, "ComSpec", "C:\\Windows\\System32\\cmd.exe", false);
    SDL_SetEnvironmentVariable(env, "PROCESSOR_ARCHITECTURE", "AMD64", false);
    const char *args[] = { "cmd.exe", "/d", "/c", "Make.bat", BLD.fast ? "/O2" : NULL, NULL };
#else
    SDL_Environment *env = SDL_CreateEnvironment(true);
    const char *args[] = { "make", NULL };
#endif
    SDL_PropertiesID p = SDL_CreateProperties();
    SDL_SetPointerProperty(p, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetPointerProperty(p, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, env);
    SDL_SetStringProperty(p, SDL_PROP_PROCESS_CREATE_WORKING_DIRECTORY_STRING, dir);
    SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_SetNumberProperty(p, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetBooleanProperty(p, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    SDL_Process *pr = SDL_CreateProcessWithProperties(p);
    SDL_DestroyProperties(p);
    int rc = -1;
    char *out = pr ? SDL_ReadProcess(pr, NULL, &rc) : NULL;
    if (!out) SDL_asprintf(&out, "%s: %s", args[0], SDL_GetError());
    if (pr) SDL_DestroyProcess(pr);
    SDL_DestroyEnvironment(env);
    BLD.ok = rc == 0 && SDL_GetPathInfo(exe, NULL);
    if (aside[0] && !SDL_GetPathInfo(exe, NULL)) SDL_RenamePath(aside, exe);   // (it didn't build: the one there was)
    BLD.out = out;
    SDL_SetAtomicInt(&BLD.state, 2);
    return 0;
}
bool build_start(bool fast) {
    if (!SDL_CompareAndSwapAtomicInt(&BLD.state, 0, 1)) return false;
    BLD.fast = fast;
    SDL_Thread *t = SDL_CreateThread(build__thread, "build", NULL);
    if (!t) { SDL_SetAtomicInt(&BLD.state, 0); return false; }
    SDL_DetachThread(t);
    return true;
}
int build_state(void) { return SDL_GetAtomicInt(&BLD.state); }
char *build_take(bool *ok) {
    if (build_state() != 2) return NULL;
    char *out = BLD.out;
    *ok = BLD.ok;
    BLD.out = NULL;
    SDL_SetAtomicInt(&BLD.state, 0);
    return out;
}
