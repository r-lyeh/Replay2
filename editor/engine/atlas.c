// atlas.c: texture atlases (see atlas.h)
#include "atlas.h"
#include "value.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void atlas_defaults(atlas_def *d) {
    memset(d, 0, sizeof *d);
    d->padding = 2;
    d->max_size = 2048;
    d->power_of_two = true;
}

void atlas_free(atlas_def *d) {
    if (!d) return;
    free(d->frames);
    d->frames = NULL;
    d->nframes = 0;
}

bool atlas_is_cut(const atlas_def *d) { return d->cut[0] || (!d->nsources && d->image[0]); }

static void atlas__note(char *err, int cap, const char *fmt, const char *a) { if (err && cap) SDL_snprintf(err, (size_t)cap, fmt, a); }

// the folder an atlas is in, and the world's (the part before /assets/)
static void dir_of(const char *path, char *out, int cap) {
    SDL_strlcpy(out, path, (size_t)cap);
    char *s = strrchr(out, '/'), *b = strrchr(out, '\\');
    if (b > s) s = b;
    if (s) *s = 0; else out[0] = 0;
}
void atlas_world_file(const char *atlas_path, const char *world_path, char *out, int cap) {
    char p[1024];
    SDL_strlcpy(p, atlas_path, sizeof p);
    for (char *c = p; *c; c++) if (*c == '\\') *c = '/';
    char *a = NULL;
    for (char *q = strstr(p, "/assets/"); q; q = strstr(q + 1, "/assets/")) a = q;
    if (a) *a = 0; else dir_of(atlas_path, p, sizeof p);
    SDL_snprintf(out, (size_t)cap, "%s%s%s", p, world_path[0] == '/' ? "" : "/", world_path);
}
// a picture beside the atlas, as the world names it: "/assets/<dir under assets>/<rel>"
static void atlas__world_name(const char *atlas_path, const char *rel, char *out, int cap) {
    char p[1024];
    SDL_strlcpy(p, atlas_path, sizeof p);
    for (char *c = p; *c; c++) if (*c == '\\') *c = '/';
    char *a = NULL;
    for (char *q = strstr(p, "/assets/"); q; q = strstr(q + 1, "/assets/")) a = q;
    char d[1024];
    dir_of(a ? a : p, d, sizeof d);        // "/assets/sub" (or "/assets")
    SDL_snprintf(out, (size_t)cap, "%s/%s", a ? d : "/assets", rel);
}

// ---- the file ----------------------------------------------------------------------------------------------------

static int atlas__num(const value *o, const char *k, int def) { const value *v = value_get(o, k); return v && v->kind == V_NUM ? (int)v->n : def; }
static void strs(const value *o, const char *k, char (*out)[256], int max, int *n) {
    const value *v = value_get(o, k);
    *n = 0;
    if (v && v->kind == V_STR && max) { SDL_strlcpy(out[(*n)++], v->s, 256); return; }
    for (int i = 0; v && v->kind == V_LIST && i < v->count && *n < max; i++)
        if (v->items[i].kind == V_STR) SDL_strlcpy(out[(*n)++], v->items[i].s, 256);
}

bool atlas_load(atlas_def *d, const char *path, char *err, int errcap) {
    atlas_free(d);
    atlas_defaults(d);
    size_t n;
    char *text = SDL_LoadFile(path, &n);
    if (!text) { atlas__note(err, errcap, "%s", SDL_GetError()); return false; }
    {   // its first comment lines, kept
        const char *p = text;
        size_t o = 0;
        while (!strncmp(p, "//", 2)) {
            const char *e = strchr(p, '\n');
            size_t len = e ? (size_t)(e - p + 1) : strlen(p);
            if (o + len < sizeof d->comment) { memcpy(d->comment + o, p, len); o += len; }
            if (!e) break;
            p = e + 1;
        }
        d->comment[o] = 0;
    }
    value v;
    char e2[256];
    if (!value_parse(text, &v, e2, sizeof e2)) { SDL_free(text); atlas__note(err, errcap, "%s", e2); return false; }
    SDL_free(text);
    if (v.kind != V_OBJ) { value_free(&v); atlas__note(err, errcap, "%s", "not an object: { sources, frames... }"); return false; }
    strs(&v, "sources", d->sources, ATLAS_SOURCES, &d->nsources);
    strs(&v, "exclude", d->exclude, ATLAS_EXCLUDE, &d->nexclude);
    d->padding = SDL_clamp(atlas__num(&v, "padding", 2), 0, 64);
    d->max_size = SDL_clamp(atlas__num(&v, "max_size", 2048), 32, 16384);
    const value *p2 = value_get(&v, "power_of_two");
    d->power_of_two = p2 && p2->kind == V_BOOL ? p2->b : true;
    const value *c = value_get(&v, "cut"), *im = value_get(&v, "image"), *fr = value_get(&v, "frames");
    if (c && c->kind == V_STR) SDL_strlcpy(d->cut, c->s, sizeof d->cut);
    if (im && im->kind == V_STR) SDL_strlcpy(d->image, im->s, sizeof d->image);
    d->w = atlas__num(&v, "w", 0); d->h = atlas__num(&v, "h", 0);
    if (fr && fr->kind == V_LIST && fr->count) {
        d->frames = calloc((size_t)fr->count, sizeof *d->frames);
        for (int i = 0; i < fr->count; i++) {
            const value *f = &fr->items[i], *nm = value_get(f, "name");
            if (!nm || nm->kind != V_STR) continue;
            atlas_frame *o = &d->frames[d->nframes++];
            SDL_strlcpy(o->name, nm->s, sizeof o->name);
            o->x = atlas__num(f, "x", 0); o->y = atlas__num(f, "y", 0); o->w = atlas__num(f, "w", 0); o->h = atlas__num(f, "h", 0);
        }
    }
    value_free(&v);
    return true;
}

static void atlas__put_str(FILE *f, const char *s) {   // a JSON5 string, escaped
    fputc('"', f);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') fputc('\\', f);
        if (*s == '\n') { fputs("\\n", f); continue; }
        fputc(*s, f);
    }
    fputc('"', f);
}
static void put_list(FILE *f, const char *key, const char (*s)[256], int n) {
    fprintf(f, "  %s: [", key);
    for (int i = 0; i < n; i++) { if (i) fputs(", ", f); atlas__put_str(f, s[i]); }
    fputs("],\n", f);
}

bool atlas_save(const atlas_def *d, const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    if (d->comment[0]) fputs(d->comment, f);
    fputs("{\n", f);
    if (!atlas_is_cut(d)) {
        put_list(f, "sources", (const char (*)[256])d->sources, d->nsources);
        if (d->nexclude) put_list(f, "exclude", (const char (*)[256])d->exclude, d->nexclude);
        fprintf(f, "  padding: %d, max_size: %d, power_of_two: %s,\n", d->padding, d->max_size, d->power_of_two ? "true" : "false");
    } else if (d->cut[0]) { fputs("  cut: ", f); atlas__put_str(f, d->cut); fputs(",\n", f); }
    fputs("  image: ", f); atlas__put_str(f, d->image);
    if (d->w || d->h) fprintf(f, ", w: %d, h: %d", d->w, d->h);
    fputs(",\n  frames: [\n", f);
    for (int i = 0; i < d->nframes; i++) {
        const atlas_frame *a = &d->frames[i];
        fputs("    { name: ", f); atlas__put_str(f, a->name);
        fprintf(f, ", x: %d, y: %d, w: %d, h: %d },\n", a->x, a->y, a->w, a->h);
    }
    fputs("  ],\n}\n", f);
    return fclose(f) == 0;
}

// ---- what it packs -----------------------------------------------------------------------------------------------

typedef struct files { char (*s)[256]; int n, cap; } files;
static void add_file(files *fs, const char *rel) {
    for (int i = 0; i < fs->n; i++) if (!strcmp(fs->s[i], rel)) return;
    if (fs->n == fs->cap) { fs->cap = fs->cap ? fs->cap * 2 : 32; fs->s = realloc(fs->s, sizeof *fs->s * (size_t)fs->cap); }
    SDL_strlcpy(fs->s[fs->n++], rel, 256);
}
static bool is_picture(const char *name) {
    size_t n = strlen(name);
    if (n > 10 && !SDL_strcasecmp(name + n - 10, ".atlas.png")) return false;   // (a sheet is never packed)
    return n > 4 && !SDL_strcasecmp(name + n - 4, ".png");
}
typedef struct walk_ctx { files *all; const char *root; } walk_ctx;
static void atlas__walk(const char *root, const char *rel, files *all, int depth) {   // every picture under root, by rel
    char dir[1300];
    SDL_snprintf(dir, sizeof dir, "%s%s%s", root, *rel ? "/" : "", rel);
    int n = 0;
    char **names = SDL_GlobDirectory(dir, NULL, 0, &n);   // (recursive: SDL's glob goes below)
    for (int i = 0; names && i < n; i++) {
        if (names[i][0] == '.' || strstr(names[i], "/.")) continue;
        char sub[600];
        SDL_snprintf(sub, sizeof sub, "%s%s%s", rel, *rel ? "/" : "", names[i]);
        for (char *c = sub; *c; c++) if (*c == '\\') *c = '/';
        if (is_picture(sub)) add_file(all, sub);
    }
    SDL_free(names);
    (void)depth;
}
static bool atlas__glob(const char *pat, const char *s) {   // * (not past a /) and ?
    for (; *pat; pat++, s++) {
        if (*pat == '*') {
            for (const char *t = s;; t++) { if (atlas__glob(pat + 1, t)) return true; if (!*t || *t == '/') return false; }
        }
        if (!*s || (*pat != '?' && SDL_tolower((unsigned char)*pat) != SDL_tolower((unsigned char)*s))) return false;
    }
    return !*s;
}
static void sources(const atlas_def *d, const char *atlas_path, files *out, files *all) {
    char root[1024];
    dir_of(atlas_path, root, sizeof root);
    atlas__walk(root, "", all, 0);
    for (int s = 0; s < d->nsources; s++) {
        const char *src = d->sources[s];
        size_t n = strlen(src);
        for (int i = 0; i < all->n; i++) {
            const char *f = all->s[i];
            bool in = !strcmp(f, src) || (!strncmp(f, src, n) && f[n] == '/') || atlas__glob(src, f);
            if (in) add_file(out, f);
        }
    }
}
int atlas_list(const atlas_def *d, const char *atlas_path, char (**out)[256], bool **excluded) {
    files all = { 0 }, fs = { 0 };
    sources(d, atlas_path, &fs, &all);
    free(all.s);
    *out = fs.s;
    *excluded = calloc((size_t)(fs.n ? fs.n : 1), sizeof **excluded);
    for (int i = 0; i < fs.n; i++)
        for (int k = 0; k < d->nexclude; k++) if (!strcmp(fs.s[i], d->exclude[k])) (*excluded)[i] = true;
    return fs.n;
}
double atlas_sources_time(const atlas_def *d, const char *atlas_path) {
    char (*names)[256];
    bool *ex;
    int n = atlas_list(d, atlas_path, &names, &ex);
    char root[1024];
    dir_of(atlas_path, root, sizeof root);
    double t = 0;
    for (int i = 0; i < n; i++) {
        char p[1400];
        SDL_PathInfo info;
        SDL_snprintf(p, sizeof p, "%s/%s", root, names[i]);
        if (SDL_GetPathInfo(p, &info) && info.modify_time / 1e9 > t) t = info.modify_time / 1e9;
    }
    free(names); free(ex);
    return t + n * 1e-6;                  // (a picture added or removed: a change too)
}

// ---- MaxRects, best short side fit --------------------------------------------------------------------------------

typedef struct rect { int x, y, w, h; } rect;
typedef struct bin { rect *free; int n, cap; } bin;
static void bin_add(bin *b, rect r) { if (b->n == b->cap) { b->cap = b->cap ? b->cap * 2 : 64; b->free = realloc(b->free, sizeof *b->free * (size_t)b->cap); } b->free[b->n++] = r; }
static bool contains(rect a, rect b) { return b.x >= a.x && b.y >= a.y && b.x + b.w <= a.x + a.w && b.y + b.h <= a.y + a.h; }
static bool place(bin *b, int w, int h, rect *out) {
    int best = -1, short_best = 1 << 30, long_best = 1 << 30;
    for (int i = 0; i < b->n; i++) {
        rect f = b->free[i];
        if (f.w < w || f.h < h) continue;
        int dw = f.w - w, dh = f.h - h, s = dw < dh ? dw : dh, l = dw < dh ? dh : dw;
        if (s < short_best || (s == short_best && l < long_best)) { best = i; short_best = s; long_best = l; }
    }
    if (best < 0) return false;
    rect u = { b->free[best].x, b->free[best].y, w, h };
    *out = u;
    int n = b->n;                         // split every free rect the new one overlaps
    for (int i = 0; i < n; i++) {
        rect f = b->free[i];
        if (u.x >= f.x + f.w || u.x + u.w <= f.x || u.y >= f.y + f.h || u.y + u.h <= f.y) continue;
        if (u.x > f.x) bin_add(b, (rect){ f.x, f.y, u.x - f.x, f.h });
        if (u.x + u.w < f.x + f.w) bin_add(b, (rect){ u.x + u.w, f.y, f.x + f.w - u.x - u.w, f.h });
        if (u.y > f.y) bin_add(b, (rect){ f.x, f.y, f.w, u.y - f.y });
        if (u.y + u.h < f.y + f.h) bin_add(b, (rect){ f.x, u.y + u.h, f.w, f.y + f.h - u.y - u.h });
        b->free[i].w = -1;                // (gone)
    }
    int k = 0;                            // the gone ones out, and any inside another
    for (int i = 0; i < b->n; i++) if (b->free[i].w > 0) b->free[k++] = b->free[i];
    b->n = k;
    for (int i = 0; i < b->n; i++)
        for (int j = 0; j < b->n; j++)
            if (i != j && b->free[i].w > 0 && b->free[j].w > 0 && contains(b->free[j], b->free[i])) { b->free[i].w = -1; break; }
    k = 0;
    for (int i = 0; i < b->n; i++) if (b->free[i].w > 0) b->free[k++] = b->free[i];
    b->n = k;
    return true;
}

typedef struct pic { char rel[256]; SDL_Surface *s; int w, h; rect at; bool in; } pic;
static int by_size(const void *a, const void *b) {
    const pic *x = a, *y = b;
    int mx = x->w > x->h ? x->w : x->h, my = y->w > y->h ? y->w : y->h;
    if (mx != my) return my - mx;
    if (x->w * x->h != y->w * y->h) return y->w * y->h - x->w * x->h;
    return strcmp(x->rel, y->rel);
}
// all of them in a w x h sheet? (placed: at)
static int pack_in(pic *p, int n, int w, int h, int pad) {
    bin b = { 0 };
    bin_add(&b, (rect){ 0, 0, w + pad, h + pad });   // (padding after each: none at the far edges)
    int placed = 0;
    for (int i = 0; i < n; i++) {
        p[i].in = place(&b, p[i].w + pad, p[i].h + pad, &p[i].at);
        placed += p[i].in;
    }
    free(b.free);
    return placed;
}

int atlas_pack(atlas_def *d, const char *atlas_path, unsigned char **rgba, char *err, int errcap) {
    *rgba = NULL;
    if (err && errcap) err[0] = 0;
    if (atlas_is_cut(d)) { atlas__note(err, errcap, "%s", "a cut atlas isn't packed"); return -1; }
    char (*names)[256];
    bool *ex;
    int n = atlas_list(d, atlas_path, &names, &ex);
    char root[1024];
    dir_of(atlas_path, root, sizeof root);
    pic *p = calloc((size_t)(n ? n : 1), sizeof *p);
    int np = 0, bad = 0;
    for (int i = 0; i < n; i++) {
        if (ex[i]) continue;
        char file[1400];
        SDL_snprintf(file, sizeof file, "%s/%s", root, names[i]);
        SDL_Surface *s = SDL_LoadPNG(file), *c = s ? SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGBA32) : NULL;
        if (s) SDL_DestroySurface(s);
        if (!c) { bad++; continue; }
        SDL_strlcpy(p[np].rel, names[i], sizeof p[np].rel);
        p[np].s = c; p[np].w = c->w; p[np].h = c->h;
        np++;
    }
    free(names); free(ex);
    qsort(p, (size_t)np, sizeof *p, by_size);
    int pad = d->padding, max = d->max_size;
    long long area = 0;
    int widest = 1, tallest = 1;
    for (int i = 0; i < np; i++) { area += (long long)(p[i].w + pad) * (p[i].h + pad); widest = SDL_max(widest, p[i].w); tallest = SDL_max(tallest, p[i].h); }
    // the sheets tried, smallest first: power-of-two sides (w >= h), or steps of 8
    int bw = max, bh = max;
    for (int s = 0; s < 400; s++) {
        int w, h;
        if (d->power_of_two) { int e = 5 + s / 2; if (e > 15) break; w = 1 << e; h = s % 2 ? w : w / 2; }   // 32x16, 32x32, 64x32...
        else { w = h = SDL_max(SDL_max(widest, tallest), 8 * (int)SDL_ceil(SDL_sqrt((double)area) / 8) + s * 16); }
        if (w > max || h > max) break;
        if (w < widest || h < tallest || (long long)w * h < area) continue;
        if (pack_in(p, np, w, h, pad) == np) { bw = w; bh = h; break; }
    }
    if (np) pack_in(p, np, bw, bh, pad);
    // the sheet: cut to what's used, unless power of two
    int uw = 1, uh = 1;
    for (int i = 0; i < np; i++) if (p[i].in) { uw = SDL_max(uw, p[i].at.x + p[i].w); uh = SDL_max(uh, p[i].at.y + p[i].h); }
    if (!d->power_of_two) { bw = uw; bh = uh; }
    else while (bh / 2 >= uh && bh > 32) bh /= 2;   // (half of it empty: halved)
    if (!np) bw = bh = 1;
    unsigned char *px = calloc((size_t)bw * bh * 4, 1);
    free(d->frames);
    d->frames = calloc((size_t)(np ? np : 1), sizeof *d->frames);
    d->nframes = 0;
    int out = 0;
    for (int i = 0; i < np; i++) {
        if (p[i].in) {
            for (int y = 0; y < p[i].h; y++) memcpy(px + ((size_t)(p[i].at.y + y) * bw + p[i].at.x) * 4, (unsigned char *)p[i].s->pixels + (size_t)y * p[i].s->pitch, (size_t)p[i].w * 4);
            atlas_frame *f = &d->frames[d->nframes++];
            SDL_strlcpy(f->name, p[i].rel, sizeof f->name);
            char *dot = strrchr(f->name, '.');
            if (dot) *dot = 0;
            f->x = p[i].at.x; f->y = p[i].at.y; f->w = p[i].w; f->h = p[i].h;
            out++;
        }
        SDL_DestroySurface(p[i].s);
    }
    {   // in name order (a stable file)
        for (int i = 1; i < d->nframes; i++)
            for (int j = i; j > 0 && strcmp(d->frames[j - 1].name, d->frames[j].name) > 0; j--) { atlas_frame t = d->frames[j]; d->frames[j] = d->frames[j - 1]; d->frames[j - 1] = t; }
    }
    if (out < np && err) SDL_snprintf(err, (size_t)errcap, "%d of %d pictures don't fit in %d x %d (max_size)", np - out, np, max, max);
    else if (bad && err) SDL_snprintf(err, (size_t)errcap, "%d picture%s couldn't be read", bad, bad == 1 ? "" : "s");
    free(p);
    d->w = bw; d->h = bh;
    {   // the sheet's name: <name>.atlas.png beside it, as the world names it
        const char *base = strrchr(atlas_path, '/'), *b2 = strrchr(atlas_path, '\\');
        if (b2 > base) base = b2;
        char sheet[300];
        SDL_snprintf(sheet, sizeof sheet, "%s.png", base ? base + 1 : atlas_path);
        atlas__world_name(atlas_path, sheet, d->image, sizeof d->image);
    }
    *rgba = px;
    return out;
}

bool atlas_write_png(const unsigned char *rgba, int w, int h, const char *path) {
    SDL_Surface *s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, (void *)rgba, w * 4);
    if (!s) return false;
    bool ok = SDL_SavePNG(s, path);
    SDL_DestroySurface(s);
    return ok;
}

// ---- cut atlases: patches of one picture ----------------------------------------------------------------------

int atlas_segments(atlas_def *d, const char *atlas_path, char *err, int errcap) {
    char root[1024], file[1400];
    dir_of(atlas_path, root, sizeof root);
    if (d->cut[0]) SDL_snprintf(file, sizeof file, "%s/%s", root, d->cut);
    else if (d->image[0]) atlas_world_file(atlas_path, d->image, file, sizeof file);
    else { atlas__note(err, errcap, "%s", "no picture (cut: \"x.png\")"); return -1; }
    SDL_Surface *s0 = SDL_LoadPNG(file), *s = s0 ? SDL_ConvertSurface(s0, SDL_PIXELFORMAT_RGBA32) : NULL;
    if (s0) SDL_DestroySurface(s0);
    if (!s) { atlas__note(err, errcap, "%s", SDL_GetError()); return -1; }
    int w = s->w, h = s->h;
    d->w = w; d->h = h;
    if (!d->image[0] && d->cut[0]) atlas__world_name(atlas_path, d->cut, d->image, sizeof d->image);
    unsigned char *seen = calloc((size_t)w * h, 1);
    int *stack = malloc(sizeof(int) * (size_t)w * h);
    int added = 0, next = 1;
    for (int i = 0; i < d->nframes; i++) if (!strncmp(d->frames[i].name, "seg", 3)) next = SDL_max(next, SDL_atoi(d->frames[i].name + 3) + 1);
    const unsigned char *px = s->pixels;
    for (int y0 = 0; y0 < h; y0++)
        for (int x0 = 0; x0 < w; x0++) {
            if (seen[y0 * w + x0] || px[(size_t)y0 * s->pitch + x0 * 4 + 3] == 0) continue;
            int sp = 0, lx = x0, ly = y0, hx = x0, hy = y0;
            stack[sp++] = y0 * w + x0;
            seen[y0 * w + x0] = 1;
            while (sp) {                  // (8 neighbours)
                int at = stack[--sp], x = at % w, y = at / w;
                lx = SDL_min(lx, x); hx = SDL_max(hx, x); ly = SDL_min(ly, y); hy = SDL_max(hy, y);
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        int nx = x + dx, ny = y + dy;
                        if (nx < 0 || ny < 0 || nx >= w || ny >= h || seen[ny * w + nx] || px[(size_t)ny * s->pitch + nx * 4 + 3] == 0) continue;
                        seen[ny * w + nx] = 1;
                        stack[sp++] = ny * w + nx;
                    }
            }
            atlas_frame f = { "", lx, ly, hx - lx + 1, hy - ly + 1 };
            bool inside = false;          // (inside one already there: not again)
            for (int i = 0; i < d->nframes && !inside; i++) {
                const atlas_frame *o = &d->frames[i];
                inside = f.x >= o->x && f.y >= o->y && f.x + f.w <= o->x + o->w && f.y + f.h <= o->y + o->h;
            }
            if (inside) continue;
            SDL_snprintf(f.name, sizeof f.name, "seg%d", next++);
            d->frames = realloc(d->frames, sizeof *d->frames * (size_t)(d->nframes + 1));
            d->frames[d->nframes++] = f;
            added++;
        }
    free(seen); free(stack);
    SDL_DestroySurface(s);
    return added;
}

// ---- every atlas of a world ---------------------------------------------------------------------------------------

int atlas_pack_all(const char *world_dir) {
    char dir[1100];
    SDL_snprintf(dir, sizeof dir, "%s/assets", world_dir);
    int n = 0, done = 0;
    char **names = SDL_GlobDirectory(dir, "*.atlas", 0, &n);
    for (int i = 0; names && i < n; i++) {
        char path[1400], err[256];
        SDL_snprintf(path, sizeof path, "%s/%s", dir, names[i]);
        atlas_def d;
        atlas_defaults(&d);
        if (!atlas_load(&d, path, err, sizeof err)) { SDL_Log("atlas: %s: %s", names[i], err); continue; }
        if (atlas_is_cut(&d)) { atlas_free(&d); continue; }
        unsigned char *px;
        int got = atlas_pack(&d, path, &px, err, sizeof err);
        if (got >= 0) {
            char png[1400];
            atlas_world_file(path, d.image, png, sizeof png);
            if (atlas_write_png(px, d.w, d.h, png) && atlas_save(&d, path)) { done++; SDL_Log("atlas: %s: %d pictures, %d x %d%s%s", names[i], got, d.w, d.h, err[0] ? "; " : "", err); }
            else SDL_Log("atlas: %s: couldn't write it: %s", names[i], SDL_GetError());
        } else SDL_Log("atlas: %s: %s", names[i], err);
        free(px);
        atlas_free(&d);
    }
    SDL_free(names);
    return done;
}

void atlas_add_frame(atlas_def *d, const char *name, int x, int y, int w, int h) {
    d->frames = realloc(d->frames, sizeof *d->frames * (size_t)(d->nframes + 1));
    atlas_frame *f = &d->frames[d->nframes++];
    memset(f, 0, sizeof *f);
    SDL_strlcpy(f->name, name, sizeof f->name);
    f->x = x; f->y = y; f->w = w; f->h = h;
}
void atlas_remove_frame(atlas_def *d, int i) {
    if (i < 0 || i >= d->nframes) return;
    memmove(&d->frames[i], &d->frames[i + 1], sizeof d->frames[0] * (size_t)(d->nframes - i - 1));
    d->nframes--;
}
