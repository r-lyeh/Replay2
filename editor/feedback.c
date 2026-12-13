// feedback.c: see feedback.h
#include "feedback.h"
#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

static const char *const feedback_page = "https://github.com/r-lyeh/replay2/issues/new";

static void feedback__home(char *s) {     // the home folder, either way its slashes go: ~ (a user's name isn't the public's)
    const char *h = SDL_GetUserFolder(SDL_FOLDER_HOME);
    size_t n = h ? strlen(h) : 0;
    while (n && (h[n - 1] == '/' || h[n - 1] == '\\')) n--;
    if (n < 4) return;
    for (char *p = s; *p; p++) {
        size_t k = 0;
        while (k < n && p[k] && (SDL_tolower((unsigned char)p[k]) == SDL_tolower((unsigned char)h[k]) || ((p[k] == '/' || p[k] == '\\') && (h[k] == '/' || h[k] == '\\')))) k++;
        if (k == n && (!p[n] || strchr("/\\ \"':)", p[n]))) { p[0] = '~'; memmove(p + 1, p + n, strlen(p + n) + 1); }
    }
}
char *feedback_text(const char *what, const char *gpu, const char *world, const ux_log *log, int lines) {
    size_t cap = 4096 + strlen(what) * 2, n = 0;
    int have = log ? log->count : 0, from = have > lines ? have - lines : 0;
    for (int i = from; i < have; i++) cap += strlen(ux_log_get(log, i, NULL, NULL)) + 2;
    char *t = malloc(cap);
    n += (size_t)SDL_snprintf(t + n, cap - n, "%s\n\n---\nReplay\xc2\xb2 M7, built %s\n%s, %d cores, %d GB, %s\n", what, __DATE__, SDL_GetPlatform(), SDL_GetNumLogicalCPUCores(), (SDL_GetSystemRAM() + 512) / 1024, gpu && *gpu ? gpu : "no GPU");
    if (world && *world) n += (size_t)SDL_snprintf(t + n, cap - n, "World: %s\n", world);
    if (from < have) {
        n += (size_t)SDL_snprintf(t + n, cap - n, "\n```\n");
        for (int i = from; i < have; i++) n += (size_t)SDL_snprintf(t + n, cap - n, "%s\n", ux_log_get(log, i, NULL, NULL));
        SDL_snprintf(t + n, cap - n, "```\n");
    }
    feedback__home(t);
    return t;
}
static size_t feedback__enc(const char *s, char *out, size_t cap, size_t n) {   // (percent-encoded after out's n; what doesn't fit: cut at a character)
    static const char hex[] = "0123456789ABCDEF";
    for (; *s; ) {
        int len = (unsigned char)*s < 0x80 ? 1 : (unsigned char)*s >= 0xF0 ? 4 : (unsigned char)*s >= 0xE0 ? 3 : 2;
        if (n + (size_t)len * 3 + 1 > cap) { out[n] = 0; return (size_t)-1; }
        for (int k = 0; k < len && *s; k++, s++) {
            unsigned char c = (unsigned char)*s;
            if (SDL_isalnum(c) && c < 0x80) out[n++] = (char)c;
            else if (strchr("-_.~", c)) out[n++] = (char)c;
            else { out[n++] = '%'; out[n++] = hex[c >> 4]; out[n++] = hex[c & 15]; }
        }
    }
    out[n] = 0;
    return n;
}
int feedback_url(const char *what, const char *gpu, const char *world, const ux_log *log, char out[FEEDBACK_URL]) {
    char title[100];
    SDL_strlcpy(title, what, sizeof title);
    char *nl = strchr(title, '\n');
    if (nl) *nl = 0;
    if (strlen(what) > sizeof title - 1 && !nl) {   // (long: its first words)
        size_t k = 80;
        while (k > 40 && title[k] != ' ') k--;
        while (k && ((unsigned char)title[k] & 0xC0) == 0x80) k--;
        SDL_strlcpy(title + k, "...", sizeof title - k);
    }
    size_t n = (size_t)SDL_snprintf(out, FEEDBACK_URL, "%s?title=", feedback_page);
    n = feedback__enc(title, out, 600, n);
    if (n == (size_t)-1) n = strlen(out);
    n += SDL_strlcpy(out + n, "&body=", FEEDBACK_URL - n);
    for (int lines = log ? SDL_min(log->count, 40) : 0; lines >= 0; lines--) {
        char *t = feedback_text(what, gpu, world, lines ? log : NULL, lines);
        size_t k = feedback__enc(t, out, FEEDBACK_URL, n);
        free(t);
        if (k != (size_t)-1) return lines;
    }
    return -1;
}
