// thumbs.c: games' pictures in replay.ini (see thumbs.h)
#include "thumbs.h"
#include "engine/image.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char B62[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
static unsigned thumbs_gen = 1;
unsigned thumbs_generation(void) { return thumbs_gen; }

uint8_t thumbs_rgb332(uint8_t r, uint8_t g, uint8_t b) {
    return (uint8_t)(((r * 7 + 127) / 255) << 5 | ((g * 7 + 127) / 255) << 2 | ((b * 3 + 127) / 255));
}
void thumbs_rgb332_rgba(uint8_t v, uint8_t out[4]) {
    out[0] = (uint8_t)((v >> 5) * 255 / 7); out[1] = (uint8_t)(((v >> 2) & 7) * 255 / 7); out[2] = (uint8_t)((v & 3) * 255 / 3); out[3] = 255;
}
int thumbs_base62(const uint8_t *bytes, int n, char *out, int cap) {
    int o = 0;
    for (int i = 0; i < n; i += 2) {
        if (i + 1 < n) {                  // two bytes (0..65535): three digits (62^3 = 238328)
            unsigned v = (unsigned)bytes[i] << 8 | bytes[i + 1];
            if (o + 3 >= cap) return -1;
            out[o++] = B62[v / 3844]; out[o++] = B62[v / 62 % 62]; out[o++] = B62[v % 62];
        } else {                          // an odd last byte: two (62^2 = 3844)
            if (o + 2 >= cap) return -1;
            out[o++] = B62[bytes[i] / 62]; out[o++] = B62[bytes[i] % 62];
        }
    }
    if (o >= cap) return -1;
    out[o] = 0;
    return o;
}
static int digit62(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    if (c >= 'a' && c <= 'z') return c - 'a' + 36;
    return -1;
}
int thumbs_unbase62(const char *text, uint8_t *bytes, int cap) {
    int n = 0, len = (int)strlen(text);
    for (int i = 0; i < len; ) {
        if (len - i >= 3) {
            int a = digit62(text[i]), b = digit62(text[i + 1]), c = digit62(text[i + 2]);
            if (a < 0 || b < 0 || c < 0) return -1;
            unsigned v = (unsigned)(a * 3844 + b * 62 + c);
            if (v > 65535 || n + 2 > cap) return -1;
            bytes[n++] = (uint8_t)(v >> 8); bytes[n++] = (uint8_t)v;
            i += 3;
        } else if (len - i == 2) {
            int a = digit62(text[i]), b = digit62(text[i + 1]);
            if (a < 0 || b < 0 || a * 62 + b > 255 || n + 1 > cap) return -1;
            bytes[n++] = (uint8_t)(a * 62 + b);
            i += 2;
        } else return -1;
    }
    return n;
}

// a game's folder as the key: absolute, '/' between, no '/' at the end (the same folder, the same line)
static void thumbs_key(const char *dir, char *out, size_t cap) {
    char tmp[2048];
    bool abs = dir[0] == '/' || dir[0] == '\\' || (dir[0] && dir[1] == ':');
    if (abs) SDL_strlcpy(tmp, dir, sizeof tmp);
    else {
        char *cwd = SDL_GetCurrentDirectory();
        SDL_snprintf(tmp, sizeof tmp, "%s%s", cwd ? cwd : "", dir[0] == '.' && (dir[1] == '/' || dir[1] == '\\') ? dir + 2 : dir);
        SDL_free(cwd);
    }
    size_t o = 0;
    for (const char *s = tmp; *s && o + 1 < cap; s++) {
        char c = *s == '\\' ? '/' : *s;
        if (c == '/' && o && out[o - 1] == '/') continue;   // (no "//")
        out[o++] = c;
    }
    while (o > 1 && out[o - 1] == '/') o--;
    out[o] = 0;
}

bool thumbs_same(const char *a, const char *b) {
    char ka[2048], kb[2048];
    thumbs_key(a, ka, sizeof ka); thumbs_key(b, kb, sizeof kb);
    return !strcmp(ka, kb);
}

// replay.ini's [thumbnails] line for a key: its value (malloc'd), or NULL. Read whole: the lines are long
static char *thumbs_line(const char *ini, const char *key) {
    char *text = SDL_LoadFile(ini, NULL);
    if (!text) return NULL;
    char *got = NULL;
    bool in = false;
    size_t kl = strlen(key);
    for (char *l = text; l && *l; ) {
        char *e = strchr(l, '\n');
        size_t n = e ? (size_t)(e - l) : strlen(l);
        while (n && (l[n - 1] == '\r')) n--;
        if (n && l[0] == '[') in = n >= 12 && !strncmp(l, "[thumbnails]", 12);
        else if (in && n > kl + 3 && !strncmp(l, key, kl) && !strncmp(l + kl, " = ", 3)) {
            got = malloc(n - kl - 3 + 1);
            if (got) { memcpy(got, l + kl + 3, n - kl - 3); got[n - kl - 3] = 0; }
            break;
        }
        l = e ? e + 1 : NULL;
    }
    SDL_free(text);
    return got;
}

bool thumbs_get(const char *ini, const char *dir, uint8_t rgba[THUMB_SIZE * THUMB_SIZE * 4]) {
    if (!ini || !dir || !*dir) return false;
    char key[2048], head[32], headz[32];
    thumbs_key(dir, key, sizeof key);
    char *v = thumbs_line(ini, key);
    if (!v) return false;
    SDL_snprintf(head, sizeof head, "%dx%d:", THUMB_SIZE, THUMB_SIZE);
    SDL_snprintf(headz, sizeof headz, "%dx%dz:", THUMB_SIZE, THUMB_SIZE);
    uint8_t px[THUMB_SIZE * THUMB_SIZE];
    bool ok = false;
    if (!strncmp(v, headz, strlen(headz))) {   // (deflated, then base62)
        int cap = (int)strlen(v);
        uint8_t *z = malloc((size_t)cap);
        int nz = z ? thumbs_unbase62(v + strlen(headz), z, cap) : -1, n = 0;
        uint8_t *raw = nz > 0 ? image_inflate(z, nz, &n) : NULL;
        ok = raw && n == (int)sizeof px;
        if (ok) memcpy(px, raw, sizeof px);
        free(raw); free(z);
    } else if (!strncmp(v, head, strlen(head)))   // (as the first ones were: the bytes themselves)
        ok = thumbs_unbase62(v + strlen(head), px, (int)sizeof px) == (int)sizeof px;
    for (int i = 0; ok && i < THUMB_SIZE * THUMB_SIZE; i++) thumbs_rgb332_rgba(px[i], rgba + i * 4);
    free(v);
    return ok;
}
bool thumbs_has(const char *ini, const char *dir) {
    uint8_t *px = malloc(THUMB_SIZE * THUMB_SIZE * 4);
    bool ok = px && thumbs_get(ini, dir, px);
    free(px);
    return ok;
}

bool thumbs_take(const char *ini, const char *dir, const uint8_t *rgba, int w, int h) {
    if (!ini || !dir || !*dir || !rgba || w < 1 || h < 1) return false;
    // the view's bars (the letterbox around the game: rows and columns all of the corner's colour) left out
    int bx0 = 0, by0 = 0, bx1 = w, by1 = h;
    uint32_t bar;
    memcpy(&bar, rgba, 4);
    #define PX(x, y) (memcmp(rgba + ((size_t)(y) * w + (x)) * 4, &bar, 4) == 0)
    for (bool all = true; by0 < by1 - 1 && all; ) { for (int x = 0; x < w && all; x++) all = PX(x, by0); if (all) by0++; }
    for (bool all = true; by1 - 1 > by0 && all; ) { for (int x = 0; x < w && all; x++) all = PX(x, by1 - 1); if (all) by1--; }
    for (bool all = true; bx0 < bx1 - 1 && all; ) { for (int y = by0; y < by1 && all; y++) all = PX(bx0, y); if (all) bx0++; }
    for (bool all = true; bx1 - 1 > bx0 && all; ) { for (int y = by0; y < by1 && all; y++) all = PX(bx1 - 1, y); if (all) bx1--; }
    #undef PX
    int gw = bx1 - bx0, gh = by1 - by0;
    int side = (int)((gw < gh ? gw : gh) * 0.85f);   // (its middle, square: an icon with no bars)
    if (side < 1) side = gw < gh ? gw : gh;
    int sx = bx0 + (gw - side) / 2, sy = by0 + (gh - side) / 2, m = THUMB_SIZE;
    uint8_t px[THUMB_SIZE * THUMB_SIZE];
    for (int y = 0; y < m; y++) for (int x = 0; x < m; x++) {   // (a box of the view's pixels a pixel: averaged)
        int x0 = sx + x * side / m, x1 = sx + (x + 1) * side / m, y0 = sy + y * side / m, y1 = sy + (y + 1) * side / m;
        if (x1 <= x0) x1 = x0 + 1;
        if (y1 <= y0) y1 = y0 + 1;
        unsigned sum[3] = { 0, 0, 0 }, cnt = 0;
        for (int yy = y0; yy < y1 && yy < h; yy++) for (int xx = x0; xx < x1 && xx < w; xx++) {
            const uint8_t *p = rgba + ((size_t)yy * w + xx) * 4;
            unsigned a = p[3];            // (over the editor's background where see-through)
            sum[0] += (p[0] * a + 18 * (255 - a)) / 255; sum[1] += (p[1] * a + 20 * (255 - a)) / 255; sum[2] += (p[2] * a + 28 * (255 - a)) / 255;
            cnt++;
        }
        if (!cnt) cnt = 1;
        px[y * m + x] = thumbs_rgb332((uint8_t)(sum[0] / cnt), (uint8_t)(sum[1] / cnt), (uint8_t)(sum[2] / cnt));
    }
    char key[2048];
    thumbs_key(dir, key, sizeof key);
    int nz = 0;                           // deflated (zlib, stb's), then base62: "64x64z:<digits>"
    uint8_t *z = image_deflate(px, m * m, &nz);
    if (!z) return false;
    size_t cap = (size_t)nz * 2 + 64;
    char *line = malloc(strlen(key) + cap + 8);
    if (!line) { free(z); return false; }
    int at = SDL_snprintf(line, strlen(key) + cap + 8, "%s = %dx%dz:", key, m, m);
    int enc = thumbs_base62(z, nz, line + at, (int)cap);
    free(z);
    if (enc < 0) { free(line); return false; }
    // the file again, the line put in (or replaced): the rest as it was
    size_t n = 0;
    char *text = SDL_LoadFile(ini, &n);
    size_t outcap = n + strlen(line) + 64, o = 0;
    char *out = malloc(outcap);
    if (!out) { SDL_free(text); free(line); return false; }
    bool in = false, has_sec = false, put = false;
    size_t kl = strlen(key);
    for (char *l = text; l && *l; ) {
        char *e = strchr(l, '\n');
        size_t ln = e ? (size_t)(e - l) : strlen(l), cut = ln;
        while (cut && l[cut - 1] == '\r') cut--;
        bool sec = cut && l[0] == '[';
        if (sec && in && !put) { o += (size_t)SDL_snprintf(out + o, outcap - o, "%s\n\n", line); put = true; }   // (the section's end: added)
        if (sec) { in = cut >= 12 && !strncmp(l, "[thumbnails]", 12); has_sec |= in; }
        if (!sec && in && cut > kl + 3 && !strncmp(l, key, kl) && !strncmp(l + kl, " = ", 3)) {
            if (!put) { o += (size_t)SDL_snprintf(out + o, outcap - o, "%s\n", line); put = true; }   // (replaced)
        } else if (!(in && !sec && !cut && !put)) {   // (a blank line in the section before it's put: after it)
            memcpy(out + o, l, cut); o += cut; out[o++] = '\n';
        }
        l = e ? e + 1 : NULL;
    }
    if (!put) {
        if (!has_sec) { if (o && out[o - 1] == '\n' && !(o > 1 && out[o - 2] == '\n')) out[o++] = '\n'; o += (size_t)SDL_snprintf(out + o, outcap - o, "[thumbnails]\n"); }
        o += (size_t)SDL_snprintf(out + o, outcap - o, "%s\n", line);
    }
    SDL_free(text);
    free(line);
    bool ok = SDL_SaveFile(ini, out, o);
    if (ok) {                             // (read back: the same bytes, the picture as kept)
        size_t back_n = 0;
        char *back = SDL_LoadFile(ini, &back_n);
        ok = back && back_n == o && !memcmp(back, out, o);
        SDL_free(back);
    }
    free(out);
    if (ok) thumbs_gen++;
    SDL_Log("thumbnail: %s %s (%dx%d, replay.ini [thumbnails])", key, ok ? "kept" : "NOT kept", m, m);
    return ok;
}
