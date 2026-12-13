// font.c: TrueType text (font.h)
#include "font.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"   // (stb_truetype: what we don't call)
#endif
#include "3rd/stb/stb_truetype.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

enum { FIRST = 32, COUNT = 224 };         // (Latin-1: space .. ÿ)
typedef struct font__glyph { int16_t x0, y0; uint16_t w, h, ax, ay; } font__glyph;
struct font {
    char file[600]; int px; assets *a;
    rd_image image; int w, h;
    int first, count;                     // (its code points: Latin-1, or a range of its own: font_get_range)
    stbtt_bakedchar *ch;                  // (a game's: stb's baked characters)
    float ascent, line;
    bool failed;
    // the editor's (font_get_ui): each glyph rendered as CUI's are, at its size in pixels (px an em, or a line's
    // height), in subs places between two pixels (a third each: text placed to a third of a pixel, not rounded to
    // one), a gamma on its edges; its kerning from the file
    bool ui, em;
    int subs;
    font__glyph *g;                       // count * subs
    float *adv;                           // count
    int *gi;                              // count: the file's glyph of each code point (0: none)
    unsigned char *ttf;
    stbtt_fontinfo info;
    float scale;
};
static font **F;
static int nf;

static font *font_make(assets *a, const char *file, const char *full, int px, int first, int count);
static font *font_make_ui(assets *a, const char *path, int px, int first, int count, bool em);
font *font_get_ui(assets *a, const char *path, int px, int first, int count, bool em) { return font_make_ui(a, path, px, first, count, em); }
font *font_get(assets *a, const char *file, int px) { return font_make(a, file, NULL, px, FIRST, COUNT); }
font *font_get_file(assets *a, const char *path, int px) { return font_make_ui(a, path, px, FIRST, COUNT, false); }
font *font_get_range(assets *a, const char *path, int px, int first, int count) { return font_make_ui(a, path, px, first, count, false); }
static font *font_make(assets *a, const char *file, const char *full, int px, int first, int count) {
    if (!a || !file || !*file || count < 1 || first < 0) return NULL;
    px = px < 6 ? 6 : px > 256 ? 256 : px;
    for (int i = 0; i < nf; i++) if (F[i]->a == a && F[i]->px == px && F[i]->first == first && !F[i]->ui && !strcmp(F[i]->file, file)) return F[i]->failed ? NULL : F[i];
    font *f = calloc(1, sizeof *f);
    SDL_strlcpy(f->file, file, sizeof f->file);
    f->px = px; f->a = a;
    f->first = first; f->count = count;
    f->ch = calloc((size_t)count, sizeof *f->ch);
    F = realloc(F, sizeof *F * (size_t)(nf + 1));
    F[nf++] = f;
    char path[1400];
    const char *dir = assets_dir(a);
    if (full) SDL_strlcpy(path, full, sizeof path);
    else SDL_snprintf(path, sizeof path, "%s%s%s", dir, file[0] == '/' ? "" : "/", file);
    size_t n = 0;
    unsigned char *ttf = SDL_LoadFile(path, &n);
    stbtt_fontinfo info;
    if (!ttf || !stbtt_InitFont(&info, ttf, stbtt_GetFontOffsetForIndex(ttf, 0))) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "font: %s: %s", file, ttf ? "not a TrueType font" : SDL_GetError());
        SDL_free(ttf); f->failed = true; return NULL;
    }
    int asc, desc, gap;
    stbtt_GetFontVMetrics(&info, &asc, &desc, &gap);
    float sc = stbtt_ScaleForPixelHeight(&info, (float)px);
    f->ascent = asc * sc; f->line = (asc - desc + gap) * sc;
    for (int side = 128; side <= 4096; side *= 2) {   // the smallest square its glyphs fit in
        unsigned char *gray = calloc((size_t)side * side, 1);
        int r = stbtt_BakeFontBitmap(ttf, 0, (float)px, gray, side, side, f->first, f->count, f->ch);
        if (r > 0 || side == 4096) {
            unsigned char *rgba = malloc((size_t)side * side * 4);
            for (int i = 0; i < side * side; i++) { rgba[i * 4] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 255; rgba[i * 4 + 3] = gray[i]; }
            rd_backend *rd = assets_rd(a);
            if (rd) f->image = rd->image(rd, (rd_image){ 0 }, side, side, rgba);   // (none, headless: laid out only)
            f->w = f->h = side;
            free(rgba); free(gray);
            break;
        }
        free(gray);
    }
    SDL_free(ttf);
    if (!f->image.id && assets_rd(a)) { f->failed = true; return NULL; }
    return f;
}

// the editor's: as CUI's text (cui_text.c): the em (or a line) at px, each glyph by itself in its subs places, packed
// in shelves, the gamma CUI gives its edges (0.82; icons none)
static font *font_make_ui(assets *a, const char *path, int px, int first, int count, bool em) {
    if (!a || !path || !*path || count < 1 || first < 0) return NULL;
    px = px < 4 ? 4 : px > 256 ? 256 : px;
    for (int i = 0; i < nf; i++)
        if (F[i]->a == a && F[i]->px == px && F[i]->first == first && F[i]->ui && F[i]->em == em && !strcmp(F[i]->file, path)) return F[i]->failed ? NULL : F[i];
    font *f = calloc(1, sizeof *f);
    SDL_strlcpy(f->file, path, sizeof f->file);
    f->px = px; f->a = a; f->first = first; f->count = count; f->ui = true; f->em = em;
    F = realloc(F, sizeof *F * (size_t)(nf + 1));
    F[nf++] = f;
    size_t n = 0;
    f->ttf = SDL_LoadFile(path, &n);
    if (!f->ttf || !stbtt_InitFont(&f->info, f->ttf, stbtt_GetFontOffsetForIndex(f->ttf, 0))) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "font: %s: %s", path, f->ttf ? "not a TrueType font" : SDL_GetError());
        SDL_free(f->ttf); f->ttf = NULL; f->failed = true; return NULL;
    }
    bool icons = first >= 0xE000;         // (a private range: icons, one place each, no gamma)
    f->subs = icons ? 1 : 3;
    int asc, desc, gap;
    stbtt_GetFontVMetrics(&f->info, &asc, &desc, &gap);
    f->scale = em ? stbtt_ScaleForMappingEmToPixels(&f->info, (float)px) : stbtt_ScaleForPixelHeight(&f->info, (float)px);
    f->ascent = asc * f->scale; f->line = (asc - desc + gap) * f->scale;
    f->g = calloc((size_t)count * (size_t)f->subs, sizeof *f->g);
    f->adv = calloc((size_t)count, sizeof *f->adv);
    f->gi = calloc((size_t)count, sizeof *f->gi);
    long area = 0;
    int widest = 0;
    for (int i = 0; i < count; i++) {     // (each glyph's boxes first: how big the picture must be)
        int gi = stbtt_FindGlyphIndex(&f->info, first + i), aw, lsb;
        if (!gi && first + i != ' ') continue;
        f->gi[i] = gi;
        stbtt_GetGlyphHMetrics(&f->info, gi, &aw, &lsb);
        f->adv[i] = aw * f->scale;
        for (int s = 0; s < f->subs; s++) {
            int x0, y0, x1, y1;
            stbtt_GetGlyphBitmapBoxSubpixel(&f->info, gi, f->scale, f->scale, (float)s / (float)f->subs, 0, &x0, &y0, &x1, &y1);
            font__glyph *g = &f->g[i * f->subs + s];
            g->x0 = (int16_t)x0; g->y0 = (int16_t)y0; g->w = (uint16_t)(x1 > x0 ? x1 - x0 : 0); g->h = (uint16_t)(y1 > y0 ? y1 - y0 : 0);
            area += (long)(g->w + 1) * (g->h + 1);
            if (g->w > widest) widest = g->w;
        }
    }
    int side = 64;
    for (;;) {                            // (shelves: the smallest square they fit in)
        while ((long)side * side < area || side < widest + 2) side *= 2;
        int x = 1, y = 1, row = 0;
        bool fits = true;
        for (int i = 0; i < count * f->subs && fits; i++) {
            font__glyph *g = &f->g[i];
            if (!g->w || !g->h) continue;
            if (x + g->w + 1 > side) { x = 1; y += row + 1; row = 0; }
            if (y + g->h + 1 > side) fits = false;
            g->ax = (uint16_t)x; g->ay = (uint16_t)y;
            x += g->w + 1;
            if (g->h > row) row = g->h;
        }
        if (fits || side >= 4096) break;
        side *= 2;
    }
    unsigned char *gray = calloc((size_t)side * side, 1);
    unsigned char lut[256];
    for (int i = 0; i < 256; i++) lut[i] = icons ? (unsigned char)i : (unsigned char)(255.0 * pow(i / 255.0, 0.82) + 0.5);
    for (int i = 0; i < count; i++)
        for (int s = 0; s < f->subs; s++) {
            font__glyph *g = &f->g[i * f->subs + s];
            if (!g->w || !g->h || g->ax + g->w >= side || g->ay + g->h >= side) continue;
            unsigned char *dst = gray + (size_t)g->ay * side + g->ax;
            stbtt_MakeGlyphBitmapSubpixel(&f->info, dst, g->w, g->h, side, f->scale, f->scale, (float)s / (float)f->subs, 0, f->gi[i]);
            for (int yy = 0; yy < g->h; yy++) for (int xx = 0; xx < g->w; xx++) dst[(size_t)yy * side + xx] = lut[dst[(size_t)yy * side + xx]];
        }
    unsigned char *rgba = malloc((size_t)side * side * 4);
    for (int i = 0; i < side * side; i++) { rgba[i * 4] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 255; rgba[i * 4 + 3] = gray[i]; }
    rd_backend *rd = assets_rd(a);
    if (rd) f->image = rd->image(rd, (rd_image){ 0 }, side, side, rgba);
    f->w = f->h = side;
    free(rgba); free(gray);
    if (!f->image.id && rd) { f->failed = true; return NULL; }
    return f;
}
bool font_glyph_sub(const font *f, int cp, int sub, font_quad *q, float *advance) {
    if (!f->ui) return sub == 0 && font_glyph(f, cp, q, advance);
    int i = cp - f->first;
    if (i < 0 || i >= f->count || (!f->gi[i] && cp != ' ')) return false;
    if (sub < 0 || sub >= f->subs) sub = 0;
    const font__glyph *g = &f->g[i * f->subs + sub];
    float iw = 1.0f / (float)f->w, ih = 1.0f / (float)f->h;
    *q = (font_quad){ g->x0, g->y0, (float)(g->x0 + g->w), (float)(g->y0 + g->h), g->ax * iw, g->ay * ih, (g->ax + g->w) * iw, (g->ay + g->h) * ih };
    *advance = f->adv[i];
    return true;
}
int font_subs(const font *f) { return f->ui ? f->subs : 1; }
float font_kern(const font *f, int a, int b) {
    if (!f->ui || !f->info.data) return 0;
    int i = a - f->first, j = b - f->first;
    if (i < 0 || j < 0 || i >= f->count || j >= f->count || !f->gi[i] || !f->gi[j]) return 0;
    return stbtt_GetGlyphKernAdvance(&f->info, f->gi[i], f->gi[j]) * f->scale;
}

rd_image font_image(const font *f) { return f->image; }
void font_metrics(const font *f, int *px, float *ascent, float *line) { if (px) *px = f->px; if (ascent) *ascent = f->ascent; if (line) *line = f->line; }
bool font_glyph(const font *f, int cp, font_quad *q, float *advance) {
    if (f->ui) return font_glyph_sub(f, cp, 0, q, advance);
    if (cp < f->first || cp >= f->first + f->count) return false;
    float x = 0, y = 0;
    stbtt_aligned_quad a;
    stbtt_GetBakedQuad(f->ch, f->w, f->h, cp - f->first, &x, &y, &a, 1);
    *q = (font_quad){ a.x0, a.y0, a.x1, a.y1, a.s0, a.t0, a.s1, a.t1 };
    *advance = x;
    return true;
}

static int font__next_cp(const char **s) {      // (UTF-8: a code point; a bad byte: itself)
    const unsigned char *p = (const unsigned char *)*s;
    int c = *p++;
    if (c >= 0xC0 && c < 0xE0 && (*p & 0xC0) == 0x80) c = ((c & 0x1F) << 6) | (*p++ & 0x3F);
    else if (c >= 0xE0 && c < 0xF0 && (p[0] & 0xC0) == 0x80 && (p[1] & 0xC0) == 0x80) { c = ((c & 0x0F) << 12) | ((p[0] & 0x3F) << 6) | (p[1] & 0x3F); p += 2; }
    else if (c >= 0xF0 && (p[0] & 0xC0) == 0x80) { while ((*p & 0xC0) == 0x80) p++; c = '?'; }
    *s = (const char *)p;
    return c;
}

int font_layout(const font *f, const char *s, font_quad *out, int cap, float *w, float *h) {
    float x = 0, y = f->ascent, maxx = 0;
    int n = 0, lines = 1;
    while (s && *s) {
        int c = font__next_cp(&s);
        if (c == '\n') { x = 0; y += f->line; lines++; continue; }
        if (c < f->first || c >= f->first + f->count) c = f->first <= '?' && '?' < f->first + f->count ? '?' : f->first;
        if (f->ui) {                      // (the editor's: its own glyphs)
            font_quad g; float adv;
            if (font_glyph_sub(f, c, 0, &g, &adv)) {
                if (n < cap && g.x1 > g.x0) out[n++] = (font_quad){ x + g.x0, y + g.y0, x + g.x1, y + g.y1, g.u0, g.v0, g.u1, g.v1 };
                x += adv;
            }
            if (x > maxx) maxx = x;
            continue;
        }
        stbtt_aligned_quad q;
        stbtt_GetBakedQuad(f->ch, f->w, f->h, c - f->first, &x, &y, &q, 1);
        if (n < cap && q.x1 > q.x0) out[n++] = (font_quad){ q.x0, q.y0, q.x1, q.y1, q.s0, q.t0, q.s1, q.t1 };
        if (x > maxx) maxx = x;
    }
    if (w) *w = maxx;
    if (h) *h = lines * f->line;
    return n;
}

static int font__generation;
int font_generation(void) { return font__generation; }
void font_forget(assets *a) {
    font__generation++;                   // (fonts kept elsewhere by pointer: theirs are gone, get them again)
    int k = 0;
    for (int i = 0; i < nf; i++) {
        if (F[i]->a != a) { F[k++] = F[i]; continue; }
        rd_backend *rd = assets_rd(a);
        if (F[i]->image.id && rd) rd->image_free(rd, F[i]->image);
        free(F[i]->ch);
        free(F[i]->g); free(F[i]->adv); free(F[i]->gi); SDL_free(F[i]->ttf);
        free(F[i]);
    }
    nf = k;
    if (!nf) { free(F); F = NULL; }
}

// (this file's macros end with it: Replay2 builds as one translation unit, replay.c)
#undef STB_TRUETYPE_IMPLEMENTATION
#undef STBTT_STATIC
