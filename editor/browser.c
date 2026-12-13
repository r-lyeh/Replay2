// browser.c: the asset browser (see browser.h)
#include "browser.h"
#include "engine/mat4.h"
#include "engine/particles.h"
#include "engine/sfxr.h"
#include "engine/audio.h"
#include "engine/image.h"
#include "ux/ux.h"
#include "strings.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { K_DIR, K_IMAGE, K_MESH, K_FX, K_SOUND, K_DATA, K_OTHER, NKINDS };
static const char *const KIND_NAME[NKINDS] = { "folder", "picture", "mesh", "particles", "sound", "data", "file" };
static const ui2d_color KIND_COLOR[NKINDS] = {
    { 230, 190, 80, 255 }, { 90, 160, 240, 255 }, { 240, 150, 60, 255 }, { 220, 90, 200, 255 },
    { 90, 200, 120, 255 }, { 150, 150, 165, 255 }, { 110, 110, 125, 255 },
};

typedef struct bentry {
    char name[256];                       // what the tile says (searching: its path under the folder)
    char rel[512];                        // under assets/
    bool dir;
    uint64_t size;
    SDL_Time mtime;
    int kind, plugin;
    bool picked;                          // (one of several picked: Shift+click a run, Ctrl+click one more)
    bool world;                           // a folder that is a game (config/ or systems/ in it)
} bentry;

static void full(const struct browser_io *io, const char *rel, char *out, size_t cap);
enum { PEAKS = 48, DOTS = 160 };
typedef struct thumb {
    char rel[512];
    SDL_Time mtime;
    bool done, failed;
    rd_image img;                         // a picture's (ours: freed with it)
    rd_target target;                     // a mesh's (rendered once; rd's: kept)
    int w, h;                             // the picture's size (the file's)
    float peaks[PEAKS];                   // a sound's
    double seconds;
    struct { float x, y, s; uint8_t c[4]; } dots[DOTS];   // a particle effect's, at 1 s
    int ndots;
    bool square;
    unsigned gen;                         // a game's picture: thumbs_generation() when made (kept again: made again)
} thumb;

struct browser {
    char dir[512];                        // under assets/ ("": assets/ itself)
    char back[16][512];
    int nback;
    char search[128];
    bool list;                            // a list, not tiles
    float tile;                           // a tile's picture: points
    bentry *e;
    int n;
    Uint64 listed;
    char listed_dir[512], listed_search[128], listed_world[1024];
    int sel;                              // (the one picked last, and its run's start)
    double last_click;
    int last_click_i;
    int preview; double preview_t;        // (a sound picked: played, its handle; stopped 2 s on, or another picked)
    int preview_i; bool preview_full;     // (which entry it is; started by its tile's play button: played to its end, pausable)
    thumb *th;
    int nth;
    bool renaming;
    char rename[256];
    int hover_i, hover_next;              // the tile under the mouse, last frame (its paint data is copied before)
    int press_i;                          // pressed on, for a drag (-1: none)
    float press_x, press_y;
    bool dragging;
    char drag[512];
    char want[512];                       // to select when listed (browser_show)
    rd_backend *rd;                       // (its pictures' images: freed with it)
    bool menu_bg;                         // (a right click on the background: its menu)
    int menu_i;                           // (...on a file: which)
};

browser *browser_new(void) {
    browser *b = calloc(1, sizeof *b);
    b->tile = 72;
    b->sel = -1;
    b->press_i = -1;
    b->last_click_i = -1;
    return b;
}

void browser_free(browser *b) {
    if (!b) return;
    for (int i = 0; i < b->nth; i++) if (b->th[i].img.id && b->rd) b->rd->image_free(b->rd, b->th[i].img);
    free(b->th);
    free(b->e);
    free(b);
}

void browser_refresh(browser *b) { if (b) b->listed = 0; }

void browser_show(browser *b, const char *where) {
    if (!b || !where) return;
    char w[512];
    SDL_strlcpy(w, where, sizeof w);
    size_t n = strlen(w);
    while (n && w[n - 1] == '/') w[--n] = 0;
    const char *slash = strrchr(w, '/'), *dot = strrchr(w, '.');
    bool file = dot && (!slash || dot > slash) && dot != w;   // (a name with an extension: a file)
    SDL_strlcpy(b->want, file ? w : "", sizeof b->want);
    if (file) { if (slash) w[slash - w] = 0; else w[0] = 0; }
    SDL_strlcpy(b->dir, w, sizeof b->dir);
    b->search[0] = 0;
    b->sel = -1;
    b->listed = 0;
}

static void root_of(const browser_io *io, char *out, size_t cap) {   // the folder shown: assets/, or another
    if (io->root && *io->root) SDL_strlcpy(out, io->root, cap);
    else SDL_snprintf(out, cap, "%s/assets", io->world_dir);
}

// ---- the folder -----------------------------------------------------------------------------------------------

static int kind_of(const char *name, bool dir) {
    if (dir) return K_DIR;
    const char *dot = strrchr(name, '.');
    if (!dot) return K_OTHER;
    const char *x = dot + 1;
    static const char *const pics[] = { "png", "jpg", "jpeg", "bmp", "tga", "gif", "qoi", "webp", "pug" };   // (image.h reads them)
    for (size_t i = 0; i < SDL_arraysize(pics); i++) if (!SDL_strcasecmp(x, pics[i])) return K_IMAGE;
    if (!SDL_strcasecmp(x, "obj") || !SDL_strcasecmp(x, "glb") || !SDL_strcasecmp(x, "gltf") || !SDL_strcasecmp(x, "fbx") || !SDL_strcasecmp(x, "vox")) return K_MESH;
    if (!SDL_strcasecmp(x, "pfx")) return K_FX;
    if (!SDL_strcasecmp(x, "sfx") || !SDL_strcasecmp(x, "wav")) return K_SOUND;
    if (!SDL_strcasecmp(x, "json5") || !SDL_strcasecmp(x, "atlas") || !SDL_strcasecmp(x, "json")) return K_DATA;
    return K_OTHER;
}

static bool browser__match(const char *pat, const char *s) {   // * and ?, any case
    for (; *pat; pat++, s++) {
        if (*pat == '*') {
            while (pat[1] == '*') pat++;
            for (const char *t = s;; t++) { if (browser__match(pat + 1, t)) return true; if (!*t) return false; }
        }
        if (!*s || (*pat != '?' && SDL_tolower((unsigned char)*pat) != SDL_tolower((unsigned char)*s))) return false;
    }
    return !*s;
}
static bool wanted(const char *search, const char *name) {
    if (!*search) return true;
    if (strchr(search, '*') || strchr(search, '?')) return browser__match(search, name);
    return SDL_strcasestr(name, search) != NULL;
}

bool browser_match(const char *search, const char *name) { return wanted(search, name); }

static int by_entry(const void *a, const void *b) {
    const bentry *x = a, *y = b;
    if (x->dir != y->dir) return x->dir ? -1 : 1;     // (folders first)
    return SDL_strcasecmp(x->name, y->name);
}

typedef struct browser__names { char **s; int n; } browser__names;   // a folder's names, only its own (SDL_GlobDirectory goes below too)
static SDL_EnumerationResult SDLCALL name_one(void *user, const char *dir, const char *name) {
    browser__names *ns = user;
    (void)dir;
    ns->s = realloc(ns->s, sizeof *ns->s * (ns->n + 1));
    ns->s[ns->n++] = SDL_strdup(name);
    return SDL_ENUM_CONTINUE;
}
static browser__names names_of(const char *dir) {
    browser__names ns = { 0 };
    SDL_EnumerateDirectory(dir, name_one, &ns);
    return ns;
}
static void names_free(browser__names *ns) { for (int i = 0; i < ns->n; i++) SDL_free(ns->s[i]); free(ns->s); }

static void read_dir(browser *b, const browser_io *io, const char *root, const char *rel, int depth) {
    char dir[1600];
    SDL_snprintf(dir, sizeof dir, "%s/%s", root, rel);
    browser__names ns = names_of(dir);
    int n = ns.n;
    char **names = ns.s;
    for (int i = 0; names && i < n && b->n < 5000; i++) {
        if (names[i][0] == '.') continue;   // (.trash and such)
        char sub[512], path[2200];
        SDL_PathInfo info;
        SDL_snprintf(sub, sizeof sub, "%s%s%s", rel, *rel ? "/" : "", names[i]);
        SDL_snprintf(path, sizeof path, "%s/%s", root, sub);
        if (!SDL_GetPathInfo(path, &info)) continue;
        bool isdir = info.type == SDL_PATHTYPE_DIRECTORY;
        const char *shown = b->search[0] ? sub + strlen(b->dir) + (b->dir[0] ? 1 : 0) : names[i];
        if (wanted(b->search, names[i])) {
            b->e = realloc(b->e, sizeof *b->e * (b->n + 1));
            bentry *e = &b->e[b->n++];
            memset(e, 0, sizeof *e);
            SDL_strlcpy(e->name, shown, sizeof e->name);
            SDL_strlcpy(e->rel, sub, sizeof e->rel);
            e->dir = isdir;
            e->size = info.size;
            e->mtime = info.modify_time;
            e->kind = kind_of(names[i], isdir);
            e->plugin = isdir ? -1 : plugins_claim(io->plugins, names[i]);
            if (isdir) {                  // (a game: its picture, Regenerate thumbnail)
                char d[1400], q[1500];
                full(io, sub, d, sizeof d);
                SDL_PathInfo wi;
                SDL_snprintf(q, sizeof q, "%s/config", d);
                e->world = SDL_GetPathInfo(q, &wi) && wi.type == SDL_PATHTYPE_DIRECTORY;
                SDL_snprintf(q, sizeof q, "%s/systems", d);
                e->world = e->world || (SDL_GetPathInfo(q, &wi) && wi.type == SDL_PATHTYPE_DIRECTORY);
            }
        }
        if (isdir && b->search[0] && depth < 8) read_dir(b, io, root, sub, depth + 1);   // (searching: below too)
    }
    names_free(&ns);
}

static void list(browser *b, const browser_io *io) {
    bool same = !strcmp(b->listed_dir, b->dir) && !strcmp(b->listed_search, b->search) && !strcmp(b->listed_world, io->root && *io->root ? io->root : io->world_dir);
    if (same && b->listed && SDL_GetTicks() - b->listed < 1000) return;   // (again each second: new files show)
    char keep[512] = "";
    if (b->sel >= 0 && b->sel < b->n) SDL_strlcpy(keep, b->e[b->sel].rel, sizeof keep);
    int npk = 0;                          // (the others picked: kept by their names too)
    char (*pk)[512] = NULL;
    for (int i = 0; i < b->n; i++) if (b->e[i].picked) npk++;
    if (npk) { pk = SDL_malloc(sizeof *pk * (size_t)npk); npk = 0; for (int i = 0; i < b->n; i++) if (b->e[i].picked) SDL_strlcpy(pk[npk++], b->e[i].rel, sizeof *pk); }
    b->n = 0;
    char root[1100];
    root_of(io, root, sizeof root);
    read_dir(b, io, root, b->dir, 0);
    if (b->n) qsort(b->e, b->n, sizeof *b->e, by_entry);
    b->sel = -1;
    if (b->want[0]) { SDL_strlcpy(keep, b->want, sizeof keep); b->want[0] = 0; }
    for (int i = 0; i < b->n && keep[0]; i++) if (!strcmp(b->e[i].rel, keep)) b->sel = i;   // (the selection kept)
    for (int i = 0; i < b->n; i++) { b->e[i].picked = false; for (int k = 0; k < npk; k++) if (!strcmp(b->e[i].rel, pk[k])) b->e[i].picked = true; }
    SDL_free(pk);
    SDL_strlcpy(b->listed_dir, b->dir, sizeof b->listed_dir);
    SDL_strlcpy(b->listed_search, b->search, sizeof b->listed_search);
    SDL_strlcpy(b->listed_world, io->root && *io->root ? io->root : io->world_dir, sizeof b->listed_world);
    b->listed = SDL_GetTicks() | 1;
}

static void go(browser *b, const char *dir) {     // into a folder (Back returns)
    if (!strcmp(dir, b->dir)) return;
    if (b->nback == 16) { memmove(b->back[0], b->back[1], sizeof b->back[0] * 15); b->nback--; }
    SDL_strlcpy(b->back[b->nback++], b->dir, sizeof b->back[0]);
    SDL_strlcpy(b->dir, dir, sizeof b->dir);
    b->search[0] = 0;
    b->sel = -1;
    b->listed = 0;
    b->renaming = false;
}
static void up(browser *b) {
    if (!b->dir[0]) return;
    char d[512];
    SDL_strlcpy(d, b->dir, sizeof d);
    char *s = strrchr(d, '/');
    if (s) *s = 0; else d[0] = 0;
    go(b, d);
}

// ---- previews ---------------------------------------------------------------------------------------------------

static thumb *thumb_of(browser *b, const bentry *e) {
    for (int i = 0; i < b->nth; i++) if (!strcmp(b->th[i].rel, e->rel)) return &b->th[i];
    b->th = realloc(b->th, sizeof *b->th * (b->nth + 1));
    thumb *t = &b->th[b->nth++];
    memset(t, 0, sizeof *t);
    SDL_strlcpy(t->rel, e->rel, sizeof t->rel);
    return t;
}

static void picture_thumb(const browser_io *io, thumb *t, const char *path) {   // (any picture image.h reads)
    int iw = 0, ih = 0;
    unsigned char *src = image_read(path, &iw, &ih);
    if (!src) { t->failed = true; return; }
    t->w = iw; t->h = ih;
    SDL_Surface *c = SDL_CreateSurfaceFrom(iw, ih, SDL_PIXELFORMAT_RGBA32, src, iw * 4);
    if (!c) { image_release(src); t->failed = true; return; }
    int max = 192, w = c->w, h = c->h;    // (a preview: at most 192 px, smooth)
    SDL_Surface *sc = NULL;
    if (w > max || h > max) {
        float k = (float)max / (w > h ? w : h);
        w = (int)(w * k) > 0 ? (int)(w * k) : 1; h = (int)(h * k) > 0 ? (int)(h * k) : 1;
        sc = SDL_ScaleSurface(c, w, h, SDL_SCALEMODE_LINEAR);
    }
    SDL_Surface *use = sc ? sc : c;
    unsigned char *px = malloc((size_t)use->w * use->h * 4);
    for (int y = 0; px && y < use->h; y++) memcpy(px + (size_t)y * use->w * 4, (unsigned char *)use->pixels + (size_t)y * use->pitch, (size_t)use->w * 4);
    if (px && io->rd) t->img = io->rd->image(io->rd, (rd_image){ 0 }, use->w, use->h, px);
    free(px);
    if (sc) SDL_DestroySurface(sc);
    SDL_DestroySurface(c);
    image_release(src);
    t->failed = !t->img.id;
}

static void game_thumb(const browser_io *io, thumb *t, const bentry *e) {   // a game's folder: its picture (thumbs.h)
    t->done = true; t->gen = thumbs_generation(); t->failed = false;
    if (t->img.id && io->rd) { io->rd->image_free(io->rd, t->img); t->img = (rd_image){ 0 }; }
    char d[1400];
    full(io, e->rel, d, sizeof d);
    uint8_t *px = malloc(THUMB_SIZE * THUMB_SIZE * 4);
    if (px && io->rd && thumbs_get(io->thumbs_ini, d, px)) { t->img = io->rd->image(io->rd, (rd_image){ 0 }, THUMB_SIZE, THUMB_SIZE, px); t->w = t->h = THUMB_SIZE; }
    free(px);
    t->failed = !t->img.id;
}

static void mesh_thumb(browser *b, const browser_io *io, thumb *t, const char *path) {
    char name[1200];
    SDL_snprintf(name, sizeof name, "file:%s", path);
    asset_mesh m;
    if (!io->rd || !io->assets || !assets_mesh(io->assets, name, &m)) { t->failed = true; return; }
    uint64_t key = 0xB0000000ull << 32;  // (a target of its own: a key no camera node has)
    for (const char *s = t->rel; *s; s++) key = (key ^ (unsigned char)*s) * 1099511628211ull;
    key |= 1ull << 63;
    t->target = assets_target(io->assets, key, 160, 160);
    if (!t->target.id) { t->failed = true; return; }
    vec3 lo = v3(m.lo[0], m.lo[1], m.lo[2]), hi = v3(m.hi[0], m.hi[1], m.hi[2]);
    vec3 c = v3_scale(v3_add(lo, hi), 0.5f);
    float r = v3_len(v3_sub(hi, lo)) * 0.5f;
    if (r <= 0) r = 1;
    vec3 eye = v3_add(c, v3(r * 1.5f, r * 1.1f, r * 2.2f));
    mat4 vp = m4_mul(m4_perspective(38, 1, r * 0.05f, r * 20), m4_look_at(eye, c, v3(0, 1, 0)));
    uint8_t g = m.image.id ? 255 : 210;   // (its own picture: as it is; else a light grey; a glTF's colours show through)
    rd_item3 it = { .mesh = m.mesh, .rgba = { g, g, g, 255 }, .image = m.image, .smooth = true };
    mat4 id = m4_identity();
    memcpy(it.model, id.m, 64);
    rd_pass3 p = { .target = t->target, .clear_rgba = { 0, 0, 0, 0 }, .sun_dir = { -0.45f, -0.8f, -0.4f },
                   .sun_rgb = { 0.85f, 0.83f, 0.8f }, .ambient_rgb = { 0.32f, 0.34f, 0.4f }, .items = &it, .count = 1 };
    memcpy(p.view_proj, vp.m, 64);
    io->rd->pass3(io->rd, &p);
    t->w = 160; t->h = 160;
    (void)b;
}

static void wave_thumb(thumb *t, const float *s, int n, int rate) {
    t->seconds = (double)n / rate;
    int span = n > 1 ? n : 1;             // (its own length: short ones fill the tile too)
    for (int i = 0; i < PEAKS; i++) {
        int a = (int)((long long)span * i / PEAKS), z = (int)((long long)span * (i + 1) / PEAKS);
        float m = 0;
        for (int k = a; k < z && k < n; k++) { float v = s[k] < 0 ? -s[k] : s[k]; if (v > m) m = v; }
        t->peaks[i] = m;
    }
}

static void sound_thumb(thumb *t, const char *path) {
    const char *dot = strrchr(path, '.');
    if (dot && !SDL_strcasecmp(dot, ".sfx")) {
        sfxr_params p;
        if (!sfxr_load(&p, path, NULL, 0)) { t->failed = true; return; }
        float *s = NULL;
        int n = sfxr_render(&p, 1, 4, &s);
        wave_thumb(t, s, n, SFXR_RATE);
        free(s);
        return;
    }
    SDL_AudioSpec spec, mono = { SDL_AUDIO_F32, 1, 0 };
    Uint8 *buf = NULL, *conv = NULL;
    Uint32 len = 0;
    int clen = 0;
    if (!SDL_LoadWAV(path, &spec, &buf, &len)) { t->failed = true; return; }
    mono.freq = spec.freq;
    if (SDL_ConvertAudioSamples(&spec, buf, (int)len, &mono, &conv, &clen)) wave_thumb(t, (const float *)conv, clen / 4, spec.freq);
    else t->failed = true;
    SDL_free(conv);
    SDL_free(buf);
}

static void fx_thumb(thumb *t, const char *path) {
    fx_def d;
    if (!fx_load(&d, path, NULL, 0)) { t->failed = true; return; }
    fx e;
    fx_init(&e, &d, 1);
    for (int i = 0; i < 60; i++) fx_step(&e, 1 / 60.0f);   // (a second in)
    float lo[2] = { 1e9f, 1e9f }, hi[2] = { -1e9f, -1e9f };
    t->ndots = 0;
    for (int i = 0; i < e.n && t->ndots < DOTS; i++) {
        fx_look_t l;
        fx_look(&e, i, &l);
        if (l.size <= 0.2f || !l.rgba[3]) continue;
        t->dots[t->ndots].x = l.x; t->dots[t->ndots].y = l.y; t->dots[t->ndots].s = l.size;
        memcpy(t->dots[t->ndots].c, l.rgba, 4);
        t->ndots++;
        lo[0] = SDL_min(lo[0], l.x); lo[1] = SDL_min(lo[1], l.y);
        hi[0] = SDL_max(hi[0], l.x); hi[1] = SDL_max(hi[1], l.y);
    }
    float w = hi[0] - lo[0], h = hi[1] - lo[1], k = 1 / ((w > h ? w : h) + 16);   // (to the tile: 0..1)
    for (int i = 0; i < t->ndots; i++) {
        t->dots[i].x = 0.5f + (t->dots[i].x - (lo[0] + hi[0]) / 2) * k;
        t->dots[i].y = 0.5f + (t->dots[i].y - (lo[1] + hi[1]) / 2) * k;
        t->dots[i].s *= k;
    }
    t->square = d.square;
    fx_free(&e);
}

static void make_thumb(browser *b, const browser_io *io, const bentry *e, thumb *t) {
    char path[1700];
    char r0[1100];
    root_of(io, r0, sizeof r0);
    SDL_snprintf(path, sizeof path, "%s/%s", r0, e->rel);
    if (t->img.id && io->rd) { io->rd->image_free(io->rd, t->img); t->img = (rd_image){ 0 }; }
    t->failed = false;
    t->ndots = 0;
    t->seconds = 0;
    t->mtime = e->mtime;
    t->done = true;
    switch (e->kind) {
    case K_IMAGE: picture_thumb(io, t, path); break;
    case K_MESH: mesh_thumb(b, io, t, path); break;
    case K_SOUND: sound_thumb(t, path); break;
    case K_FX: fx_thumb(t, path); break;
    default: break;
    }
}

// ---- what a file's menu does ---------------------------------------------------------------------------------------

static void full(const browser_io *io, const char *rel, char *out, size_t cap) { char r[1100]; root_of(io, r, sizeof r); SDL_snprintf(out, cap, "%s/%s", r, rel); }

static bool copy_file(const char *from, const char *to) {
    size_t n = 0;
    void *d = SDL_LoadFile(from, &n);
    bool ok = d && SDL_SaveFile(to, d, n);
    SDL_free(d);
    return ok;
}

static void browser__free_name(const char *dir, const char *name, char *out, size_t cap) {   // name, else name2, name3... (before its extension)
    const char *dot = strrchr(name, '.');
    int stem = dot && dot != name ? (int)(dot - name) : (int)strlen(name);
    SDL_PathInfo info;
    for (int k = 1; k < 1000; k++) {
        char p[2200];
        if (k == 1) SDL_strlcpy(out, name, cap);
        else SDL_snprintf(out, cap, "%.*s%d%s", stem, name, k, dot && dot != name ? dot : "");
        SDL_snprintf(p, sizeof p, "%s/%s", dir, out);
        if (!SDL_GetPathInfo(p, &info)) return;
    }
}

static void folder_of(const browser_io *io, const browser *b, char *out, size_t cap) {
    char r[1100];
    root_of(io, r, sizeof r);
    SDL_snprintf(out, cap, "%s%s%s", r, b->dir[0] ? "/" : "", b->dir);
}

static void act_duplicate(browser *b, const browser_io *io, const bentry *e) {
    char src[1700], dir[1700], name[300], dst[2100];
    full(io, e->rel, src, sizeof src);
    SDL_strlcpy(dir, src, sizeof dir);
    char *s = strrchr(dir, '/');
    if (s) *s = 0;
    const char *base = strrchr(e->rel, '/') ? strrchr(e->rel, '/') + 1 : e->rel;
    browser__free_name(dir, base, name, sizeof name);
    SDL_snprintf(dst, sizeof dst, "%s/%s", dir, name);
    if (e->dir) { SDL_Log("assets: duplicating a folder: not yet (copy its files)"); return; }
    if (copy_file(src, dst)) SDL_Log("assets: %s duplicated as %s", base, name);
    else SDL_Log("assets: couldn't duplicate %s: %s", base, SDL_GetError());
    b->listed = 0;
}

static void act_delete(browser *b, const browser_io *io, const bentry *e) {   // to the world's .trash/ (put it back from there)
    char src[1700], trash[1300], dst[2200], name[300];
    full(io, e->rel, src, sizeof src);
    SDL_snprintf(trash, sizeof trash, "%s/.trash", io->world_dir);
    SDL_CreateDirectory(trash);
    const char *base = strrchr(e->rel, '/') ? strrchr(e->rel, '/') + 1 : e->rel;
    browser__free_name(trash, base, name, sizeof name);
    SDL_snprintf(dst, sizeof dst, "%s/%s", trash, name);
    if (SDL_RenamePath(src, dst)) SDL_Log("assets: %s moved to the world's .trash/ (as %s)", e->rel, name);
    else SDL_Log("assets: couldn't move %s to .trash/: %s", e->rel, SDL_GetError());
    b->sel = -1;
    b->listed = 0;
}

static void act_rename(browser *b, const browser_io *io, const bentry *e, const char *to) {
    if (!*to || strchr(to, '/') || strchr(to, '\\') || !strcmp(to, ".") || !strcmp(to, "..")) { SDL_Log("assets: \"%s\": not a name", to); return; }
    char src[1700], dst[2100], dir[1700];
    full(io, e->rel, src, sizeof src);
    SDL_strlcpy(dir, src, sizeof dir);
    char *s = strrchr(dir, '/');
    if (s) *s = 0;
    SDL_snprintf(dst, sizeof dst, "%s/%s", dir, to);
    SDL_PathInfo info;
    if (SDL_GetPathInfo(dst, &info)) { SDL_Log("assets: %s is there already", to); return; }
    if (SDL_RenamePath(src, dst)) SDL_Log("assets: %s renamed %s (nodes that use it: their paths aren't changed)", e->name, to);
    else SDL_Log("assets: couldn't rename %s: %s", e->name, SDL_GetError());
    b->listed = 0;
}

static void new_folder(browser *b, const browser_io *io) {
    char dir[1700], name[300], p[2100];
    folder_of(io, b, dir, sizeof dir);
    SDL_CreateDirectory(dir);
    browser__free_name(dir, "folder", name, sizeof name);
    SDL_snprintf(p, sizeof p, "%s/%s", dir, name);
    if (SDL_CreateDirectory(p)) SDL_Log("assets: %s made", name);
    b->listed = 0;
}

// New > Project: a small game that runs (editor/template, beside the executable or a folder up, or here), copied to a folder of its
// own; its name edited there and then
static SDL_EnumerationResult SDLCALL project__copy(void *to, const char *dir, const char *name) {
    char src[1700], dst[2100];
    SDL_PathInfo info;
    if (name[0] == '.') return SDL_ENUM_CONTINUE;
    SDL_snprintf(src, sizeof src, "%s%s", dir, name);
    SDL_snprintf(dst, sizeof dst, "%s/%s", (const char *)to, name);
    if (!SDL_GetPathInfo(src, &info)) return SDL_ENUM_CONTINUE;
    if (info.type != SDL_PATHTYPE_DIRECTORY) return copy_file(src, dst) ? SDL_ENUM_CONTINUE : SDL_ENUM_FAILURE;
    if (!SDL_CreateDirectory(dst)) return SDL_ENUM_FAILURE;
    return SDL_EnumerateDirectory(src, project__copy, dst) ? SDL_ENUM_CONTINUE : SDL_ENUM_FAILURE;
}
bool browser_new_project(const char *dir, const char *name, char *out, size_t cap) {   // -> its folder's name (a free one)
    const char *base = SDL_GetBasePath();
    char from[1200];
    SDL_PathInfo info;
    for (int i = 0; i < 3; i++) {
        SDL_snprintf(from, sizeof from, "%s%seditor/template", i < 2 && base ? base : "", i == 1 ? "../" : "");
        if (SDL_GetPathInfo(from, &info)) break;
        from[0] = 0;
    }
    if (!from[0]) { SDL_Log("new project: editor/template not found (beside the executable, a folder up, or here)"); return false; }
    char p[2100];
    browser__free_name(dir, name, out, cap);
    SDL_snprintf(p, sizeof p, "%s/%s", dir, out);
    if (!SDL_CreateDirectory(p) || !SDL_EnumerateDirectory(from, project__copy, p)) { SDL_Log("new project: %s: %s", p, SDL_GetError()); return false; }
    SDL_Log("new project: %s (double-click it: it plays)", p);
    return true;
}
static void new_project(browser *b, const browser_io *io) {
    char dir[1700], name[300];
    folder_of(io, b, dir, sizeof dir);
    if (!browser_new_project(dir, "mygame", name, sizeof name)) return;
    b->search[0] = 0;
    b->listed = 0;
    SDL_snprintf(b->want, sizeof b->want, "%s%s%s", b->dir, b->dir[0] ? "/" : "", name);
    b->renaming = true; SDL_strlcpy(b->rename, name, sizeof b->rename);
}

// a plugin's templates/: its templates (its kinds of file) and what they use (pictures, licenses: anything else)
bool plugin_template_is(const plugin_info *pi, const char *file) {
    const char *dot = strrchr(file, '.');
    if (!dot || !pi->files[0]) return false;
    char kinds[160];
    SDL_strlcpy(kinds, pi->files, sizeof kinds);
    char *save = NULL;
    for (char *k = SDL_strtok_r(kinds, " ", &save); k; k = SDL_strtok_r(NULL, " ", &save))
        if (!SDL_strcasecmp(k, dot + 1)) return true;
    return false;
}
// a template copied into dir under a free name (out: its path), and what the templates use copied beside it
// when not there yet (its picture, its license)
bool plugin_template_copy(const plugin_info *pi, const char *file, const char *dir, char *out, size_t cap) {
    char src[1300], name[300];
    SDL_snprintf(src, sizeof src, "%s/templates/%s", pi->dir, file);
    SDL_CreateDirectory(dir);
    browser__free_name(dir, file, name, sizeof name);
    SDL_snprintf(out, cap, "%s/%s", dir, name);
    if (!copy_file(src, out)) { SDL_Log("couldn't make %s: %s", out, SDL_GetError()); return false; }
    char tdir[1100];
    SDL_snprintf(tdir, sizeof tdir, "%s/templates", pi->dir);
    browser__names ns = names_of(tdir);
    for (int j = 0; j < ns.n; j++) {
        if (plugin_template_is(pi, ns.s[j])) continue;
        char from[1400], to[1800];
        SDL_PathInfo info;
        SDL_snprintf(from, sizeof from, "%s/%s", tdir, ns.s[j]);
        SDL_snprintf(to, sizeof to, "%s/%s", dir, ns.s[j]);
        if (SDL_GetPathInfo(to, &info)) continue;   // (there already: kept)
        if (copy_file(from, to)) SDL_Log("%s copied beside it (%s's template uses it)", ns.s[j], pi->name);
    }
    names_free(&ns);
    return true;
}

static void new_from_template(browser *b, const browser_io *io, const plugin_info *pi, const char *file, browser_out *out) {
    char dir[1700], dst[2100];
    folder_of(io, b, dir, sizeof dir);
    if (!plugin_template_copy(pi, file, dir, dst, sizeof dst)) return;
    SDL_Log("assets: %s made (%s's %s)", strrchr(dst, '/') ? strrchr(dst, '/') + 1 : dst, pi->name, file);
    SDL_strlcpy(out->open, dst, sizeof out->open);
    b->listed = 0;
}

static void open_entry(browser *b, const browser_io *io, int i, browser_out *out) {
    if (i < 0 || i >= b->n) return;
    if (b->e[i].dir) {
        char d[1400], p[1500];
        full(io, b->e[i].rel, d, sizeof d);
        SDL_PathInfo info;
        SDL_snprintf(p, sizeof p, "%s/config", d);
        bool world = SDL_GetPathInfo(p, &info) && info.type == SDL_PATHTYPE_DIRECTORY;
        SDL_snprintf(p, sizeof p, "%s/systems", d);
        world = world || (SDL_GetPathInfo(p, &info) && info.type == SDL_PATHTYPE_DIRECTORY);
        if (world) { SDL_strlcpy(out->world, d, sizeof out->world); return; }   // (a world: opened, not gone into)
        go(b, b->e[i].rel);
        return;
    }
    full(io, b->e[i].rel, out->open, sizeof out->open);
}

static bool bsel(const browser *b, int i) { return i == b->sel || (i >= 0 && i < b->n && b->e[i].picked); }
static int bpicked(const browser *b) { int n = 0; for (int i = 0; i < b->n; i++) n += bsel(b, i); return n; }
static void bpick(browser *b, int i, bool run, bool one_more) {   // a click's picking: alone; Shift: the run from the last one; Ctrl: one more (or one less)
    if (run && b->sel >= 0 && b->sel < b->n) {
        int a = b->sel < i ? b->sel : i, z = b->sel < i ? i : b->sel;
        for (int k = 0; k < b->n; k++) b->e[k].picked = k >= a && k <= z;
        return;                           // (the run's start stays)
    }
    if (one_more) {                       // (Ctrl: picked, it's let go; not picked, it's picked)
        bool was = bsel(b, i);
        if (b->sel >= 0 && b->sel < b->n) b->e[b->sel].picked = true;
        b->e[i].picked = !was;
        if (!was) b->sel = i;
        else if (b->sel == i) { b->sel = -1; for (int k = 0; k < b->n; k++) if (b->e[k].picked) { b->sel = k; break; } }   // (the last picked let go: another of those picked is the one)
        return;
    }
    for (int k = 0; k < b->n; k++) b->e[k].picked = false;
    b->sel = i;
}
static void act_delete_picked(browser *b, const browser_io *io) {   // every one picked: to .trash/ (copied first: deleting reads the folder again)
    int n = 0;
    bentry *all = SDL_malloc(sizeof(bentry) * (size_t)(b->n ? b->n : 1));
    for (int i = 0; i < b->n; i++) if (bsel(b, i)) all[n++] = b->e[i];
    for (int i = 0; i < n; i++) act_delete(b, io, &all[i]);
    SDL_free(all);
}
static void file_menu(browser *b, const browser_io *io, int i, browser_out *out) {
    ux *x = io->ux;
    bentry e = b->e[i];                   // (a copy: an action reads the folder again)
    if (ux_menu_item_ex(x, e.dir ? TR("ASSET_OPEN_FOLDER", "Open folder") : TR("ASSET_EDIT", "Edit"), e.dir ? UX_ICON_FOLDER_OPEN : UX_ICON_SQUARE_PEN, "Enter", true, false)) open_entry(b, io, i, out);
    if (ux_menu_item_ex(x, TR("ASSET_RENAME", "Rename"), UX_ICON_PENCIL, "F2", true, false)) { b->sel = i; b->renaming = true; SDL_strlcpy(b->rename, strrchr(e.rel, '/') ? strrchr(e.rel, '/') + 1 : e.rel, sizeof b->rename); }
    if (!e.dir && ux_menu_item(x, TR("ASSET_DUPLICATE", "Duplicate"), UX_ICON_COPY)) act_duplicate(b, io, &e);
    if (e.world) {                        // (a game's picture again; several picked: each game's among them)
        int ng = 0;
        for (int k = 0; k < b->n; k++) ng += bsel(b, k) && b->e[k].world;
        if (!bsel(b, i)) ng = 1;
        char lbl[64];
        if (ng > 1) SDL_snprintf(lbl, sizeof lbl, TR("ASSET_THUMBS", "Regenerate %d thumbnails"), ng); else SDL_strlcpy(lbl, TR("ASSET_THUMB", "Regenerate thumbnail"), sizeof lbl);
        if (ux_menu_item(x, lbl, UX_ICON_IMAGE)) {
            out->thumb_again[0] = 0;
            for (int k = 0; k < b->n; k++) {
                if (!(b->e[k].world && (ng > 1 ? bsel(b, k) : k == i))) continue;
                char d[1400];
                full(io, b->e[k].rel, d, sizeof d);
                if (strlen(out->thumb_again) + strlen(d) + 2 >= sizeof out->thumb_again) break;
                SDL_strlcat(out->thumb_again, d, sizeof out->thumb_again);
                SDL_strlcat(out->thumb_again, "\n", sizeof out->thumb_again);
            }
        }
    }
    if (ux_menu_item(x, TR("ASSET_COPY_PATH", "Copy path"), UX_ICON_CLIPBOARD)) {
        char p[600];
        SDL_snprintf(p, sizeof p, "/assets/%s", e.rel);
        SDL_SetClipboardText(p);
        SDL_Log("assets: %s copied", p);
    }
    if (ux_menu_item(x, TR("ASSET_SHOW", "Show in folder"), UX_ICON_EXTERNAL_LINK)) {
        char dir[1700], url[1800];
        full(io, e.rel, dir, sizeof dir);
        if (!e.dir) { char *s = strrchr(dir, '/'); if (s) *s = 0; }
        SDL_snprintf(url, sizeof url, "file:///%s", dir[0] == '/' ? dir + 1 : dir);
        if (!SDL_OpenURL(url)) SDL_Log("assets: %s: %s", url, SDL_GetError());
    }
    ux_menu_separator(x);
    int np = bpicked(b);
    char dl[64];
    if (np > 1) SDL_snprintf(dl, sizeof dl, TR("ASSET_DELETE_N", "Delete %d (to .trash/)"), np); else SDL_strlcpy(dl, TR("ASSET_DELETE", "Delete (to .trash/)"), sizeof dl);
    if (ux_menu_item_ex(x, dl, UX_ICON_TRASH_2, "Del", true, true)) {
        if (np > 1) act_delete_picked(b, io); else act_delete(b, io, &e);
    }
}
static void new_menu(browser *b, const browser_io *io, browser_out *out) {   // (New: a folder, or a plugin's template: a submenu each)
    ux *x = io->ux;
    if (io->root && *io->root && ux_menu_item(x, TR("ASSET_PROJECT", "Project"), UX_ICON_PLAY)) new_project(b, io);   // (games/, not a world's assets)
    if (ux_menu_item(x, TR("ASSET_FOLDER", "Folder"), UX_ICON_FOLDER)) new_folder(b, io);
    for (int i = 0; i < plugins_count(io->plugins); i++) {
        const plugin_info *pi = plugins_at(io->plugins, i);
        char tdir[1100];
        SDL_snprintf(tdir, sizeof tdir, "%s/templates", pi->dir);
        browser__names ns = names_of(tdir);
        int nt = 0;
        for (int j = 0; j < ns.n; j++) nt += plugin_template_is(pi, ns.s[j]);
        if (nt && ux_menu_sub_begin(x, pi->name)) {
            for (int j = 0; j < ns.n; j++) if (plugin_template_is(pi, ns.s[j]) && ux_menu_item(x, ns.s[j], UX_ICON_FILE)) new_from_template(b, io, pi, ns.s[j], out);
            ux_menu_sub_end(x);
        }
        names_free(&ns);
    }
}

// ---- the panel -------------------------------------------------------------------------------------------------

static void size_text(uint64_t n, char *out, int cap) {
    if (n < 1024) SDL_snprintf(out, cap, "%llu bytes", (unsigned long long)n);
    else if (n < 1024 * 1024) SDL_snprintf(out, cap, "%.1f KB", n / 1024.0);
    else SDL_snprintf(out, cap, "%.1f MB", n / 1048576.0);
}
static const char *const ICONS[NKINDS] = { UX_ICON_FOLDER, UX_ICON_IMAGE, UX_ICON_BOX, UX_ICON_SPARKLES, UX_ICON_MUSIC, UX_ICON_FILE_TEXT, UX_ICON_FILE };
static thumb *thumb_find(browser *b, const bentry *e) { for (int k = 0; k < b->nth; k++) if (!strcmp(b->th[k].rel, e->rel)) return &b->th[k]; return NULL; }

// a tile: its preview (a picture, a mesh's render, an effect's frame, a sound's wave, else its kind's icon), its kind's
// colour under it, its name (typed in place while renamed)
static void draw_tile(browser *b, const browser_io *io, ui2d_rect r, int i, bool hover) {
    ux *x = io->ux;
    ui2d_ctx *u = ux_ui2d(x);
    const ux_theme *th = ux_get_theme(x);
    const bentry *e = &b->e[i];
    bool sel = bsel(b, i);
    if (sel) ui2d_rect_fill(u, r, 6, th->c[UX_ACCENT_SUBTLE]);
    else if (hover) ui2d_rect_fill(u, r, 6, th->c[UX_HOVER]);
    float pad = 4, pic = r.w - pad * 2;
    ui2d_rect box = { r.x + pad, r.y + pad, pic, pic };
    ui2d_rect_fill(u, box, 4, th->c[UX_FIELD]);
    thumb *t = thumb_find(b, e);
    ui2d_color kc = KIND_COLOR[e->kind];
    bool drawn = false;
    uintptr_t tex = 0; float tw = 0, tt = 0;
    if (t && t->img.id) { tex = t->img.id; tw = (float)t->w; tt = (float)t->h; }
    else if (t && t->target.id) { tex = RD_TARGET_IMAGE(t->target).id; tw = tt = 160; }
    if (tex && tw > 0 && tt > 0) {        // a picture (or a mesh's render), fit in the box (pixel art: whole steps)
        float k = pic / (tw > tt ? tw : tt), w = tw * k, h = tt * k;
        if (e->kind == K_IMAGE && tw <= pic && tt <= pic) { k = SDL_floorf(pic / (tw > tt ? tw : tt)); if (k < 1) k = 1; w = tw * k; h = tt * k; }
        ui2d_image(u, tex, (ui2d_rect){ box.x + (pic - w) / 2, box.y + (pic - h) / 2, w, h }, (ui2d_rect){ 0, 0, 1, 1 }, (ui2d_color){ 255, 255, 255, 255 });
        drawn = true;
    } else if (t && t->ndots) {           // a particle effect, a second in
        for (int d = 0; d < t->ndots; d++) {
            float px = box.x + t->dots[d].x * pic, py = box.y + t->dots[d].y * pic, sz = t->dots[d].s * pic / 2;
            if (sz < 0.7f) sz = 0.7f;
            ui2d_color c = { t->dots[d].c[0], t->dots[d].c[1], t->dots[d].c[2], t->dots[d].c[3] };
            if (t->square) ui2d_rect_fill(u, (ui2d_rect){ px - sz, py - sz, sz * 2, sz * 2 }, 0, c);
            else ui2d_circle_fill(u, (ui2d_vec2){ px, py }, sz, c);
        }
        drawn = true;
    } else if (t && t->seconds > 0) {     // a sound: its wave
        float mid = box.y + pic / 2, cw = pic / PEAKS;
        for (int k = 0; k < PEAKS; k++) {
            float h = t->peaks[k] * pic * 0.8f + 1;
            ui2d_rect_fill(u, (ui2d_rect){ box.x + k * cw, mid - h / 2, cw > 1.5f ? cw - 0.5f : cw, h }, 0, kc);
        }
        drawn = true;
    }
    const char *sdot = e->dir ? NULL : strrchr(e->rel, '.');
    if (!io->root && sdot && (!SDL_strcasecmp(sdot, ".sfx") || !SDL_strcasecmp(sdot, ".wav") || !SDL_strcasecmp(sdot, ".ogg") || !SDL_strcasecmp(sdot, ".mp3") || !SDL_strcasecmp(sdot, ".flac"))) {
        // a sound's play / pause button (hovered, or this one playing): played to its end, paused and resumed where it was
        bool mine = b->preview && b->preview_i == i && audio_playing(b->preview), paused = mine && audio_paused(b->preview);
        ui2d_vec2 mp = ui2d_mouse(u);     // (over the tile: its button takes the hover from it)
        if (hover || mine || (mp.x >= r.x && mp.x < r.x + r.w && mp.y >= r.y && mp.y < r.y + r.h)) {
            float bs = SDL_min(22.0f, pic * 0.35f);
            ui2d_rect br = { box.x + 3, box.y + pic - bs - 6, bs, bs };
            uint64_t bid = ux_id(x, "playbtn") ^ (uint64_t)(i + 1);
            ui2d_item bi = ui2d_interact(u, bid, br);
            ui2d_circle_fill(u, (ui2d_vec2){ br.x + bs / 2, br.y + bs / 2 }, bs / 2, bi.hovered ? th->c[UX_ACCENT] : (ui2d_color){ 0, 0, 0, 170 });
            ux_text_in(x, br, mine && !paused ? UX_ICON_PAUSE : UX_ICON_PLAY, UX_ICONS, bs * 0.55f, (ui2d_color){ 255, 255, 255, 255 }, 0);
            if (bi.clicked && bi.button == 0) {
                if (mine) audio_pause(b->preview, !paused);
                else {
                    if (b->preview) audio_stop(b->preview);
                    b->preview = audio_sound(io->world_dir, e->rel, 1, 0, 1);
                    b->preview_i = i; b->preview_full = true;
                }
            }
        }
    }
    if (!drawn) {                         // its kind's icon (and its extension)
        ux_text_in(x, (ui2d_rect){ box.x, box.y, pic, pic * 0.9f }, ICONS[e->kind], UX_ICONS, pic * 0.4f, kc, 0);
        const char *dot = e->dir ? NULL : strrchr(e->name, '.');
        if (dot) ux_text_in(x, (ui2d_rect){ box.x, box.y + pic - 18, pic, 14 }, dot + 1, UX_MEDIUM, th->text_sm * 0.9f, th->c[UX_TEXT3], 0);
    }
    ui2d_rect_fill(u, (ui2d_rect){ box.x, box.y + pic - 3, pic, 3 }, 0, kc);   // its kind's colour
    ui2d_rect lr = { r.x + 2, box.y + pic + 2, r.w - 4, r.h - pic - pad - 4 };
    uint64_t eid = ux_id(x, "rename") ^ (uint64_t)(i + 1);
    if (b->renaming && sel) {             // (its name typed in place: Enter renames, Escape doesn't)
        if (!ux_editing(x, eid)) ux_edit_begin(x, eid, b->rename);
        int got = ux_edit_inline(x, eid, (ui2d_rect){ r.x - 10, lr.y, r.w + 20, lr.h }, b->rename, sizeof b->rename);
        if (got > 0) { bentry en = b->e[b->sel]; act_rename(b, io, &en, b->rename); }
        if (got) b->renaming = false;
    } else ux_text_in(x, lr, e->name, sel ? UX_MEDIUM : UX_REGULAR, th->text_sm, th->c[sel ? UX_TEXT : UX_TEXT2], 2);
}

void browser_panel(browser *b, const browser_io *io, browser_out *out) {
    ux *x = io->ux;
    memset(out, 0, sizeof *out);
    if (!io->world_dir || !*io->world_dir || !x) return;
    b->rd = io->rd;
    list(b, io);
    // previews: the ones in view made, a few a frame (again when their file changes)
    int made = 0;
    for (int i = 0; i < b->n && made < 3; i++) {
        if (b->e[i].world && !b->list && io->thumbs_ini) {   // (a game: its picture, from replay.ini, again when kept again)
            thumb *t = thumb_of(b, &b->e[i]);
            if (!t->done || t->gen != thumbs_generation()) { game_thumb(io, t, &b->e[i]); made++; }
            continue;
        }
        if (b->e[i].dir || b->list) continue;
        int k = b->e[i].kind;
        if (k != K_IMAGE && k != K_MESH && k != K_SOUND && k != K_FX) continue;
        thumb *t = thumb_of(b, &b->e[i]);
        if (!t->done || t->mtime != b->e[i].mtime) { make_thumb(b, io, &b->e[i], t); made++; }
    }
    ui2d_ctx *u = ux_ui2d(x);
    const ux_theme *th = ux_get_theme(x);
    const ui2d_input *in = ui2d_get_input(u);
    ui2d_vec2 m = ui2d_mouse(u);
    ui2d_rect area = ui2d_clip_rect(u);
    float rh = th->row;
    // the bar: back, up, where (its folders: a click goes there), New, tiles / list
    ui2d_rect bar = ux_row(x, rh + 4);
    float bx = bar.x;
    if (ux_icon_button(x, (ui2d_rect){ bx, bar.y, rh + 4, bar.h }, "back", UX_ICON_ARROW_LEFT, b->nback ? UX_TEXT2 : UX_TEXT3) && b->nback) {
        char d[512];
        SDL_strlcpy(d, b->back[--b->nback], sizeof d);
        SDL_strlcpy(b->dir, d, sizeof b->dir);
        b->listed = 0; b->sel = -1; b->search[0] = 0;
    }
    bx += rh + 6;
    if (ux_icon_button(x, (ui2d_rect){ bx, bar.y, rh + 4, bar.h }, "up", UX_ICON_ARROW_UP, b->dir[0] ? UX_TEXT2 : UX_TEXT3) && b->dir[0]) up(b);
    bx += rh + 10;
    const char *rname = io->root && *io->root ? strrchr(io->root, '/') : NULL;   // (another folder: its name)
    const char *first = io->root && *io->root ? (rname ? rname + 1 : io->root) : "assets";
    float right = bar.x + bar.w - (rh + 4) - 76;   // (New and the view's button on the right)
    const ui2d_font *f = NULL;
    (void)f;
    char seg[128];
    for (int k = 0, at = 0;; k++) {       // the path: a button a folder, "/" between
        const char *s = k == 0 ? first : b->dir + at;
        if (k > 0 && !b->dir[at]) break;
        const char *e = k == 0 ? NULL : strchr(s, '/');
        int n = k == 0 ? (int)strlen(s) : e ? (int)(e - s) : (int)strlen(s);
        SDL_snprintf(seg, sizeof seg, "%.*s", n, s);
        float w = SDL_min(right - bx, (float)(n * 8 + 16));
        if (w < 20) break;
        ux_push_idi(x, k);
        bool last = k == 0 ? !b->dir[0] : !e;
        if (ux_icon_button(x, (ui2d_rect){ bx, bar.y, w, bar.h }, "seg", "", UX_TEXT) && !last) {
            char d[512];
            SDL_snprintf(d, sizeof d, "%.*s", k == 0 ? 0 : at + n, b->dir);
            go(b, d);
            ux_pop_id(x);
            break;
        }
        ux_pop_id(x);
        ux_text_in(x, (ui2d_rect){ bx, bar.y, w, bar.h }, seg, last ? UX_MEDIUM : UX_REGULAR, th->text, th->c[last ? UX_TEXT : UX_TEXT2], 0);
        bx += w;
        if (last) break;
        ux_text_in(x, (ui2d_rect){ bx, bar.y, 10, bar.h }, "/", UX_REGULAR, th->text, th->c[UX_TEXT3], 0);
        bx += 10;
        if (k > 0) at += n + 1;
    }
    ui2d_rect nb = { bar.x + bar.w - (rh + 4) - 72, bar.y, 66, bar.h };
    if (ux_icon_button(x, nb, "new", "", UX_TEXT)) { ux_menu_open(x, "newmenu"); }
    ux_text_in(x, (ui2d_rect){ nb.x + 4, nb.y, 18, nb.h }, UX_ICON_PLUS, UX_ICONS, 13, th->c[UX_TEXT], 0);
    ux_text_in(x, (ui2d_rect){ nb.x + 24, nb.y, nb.w - 26, nb.h }, "New", UX_MEDIUM, th->text, th->c[UX_TEXT], -1);
    if (ux_icon_button(x, (ui2d_rect){ bar.x + bar.w - (rh + 4), bar.y, rh + 4, bar.h }, "view", b->list ? UX_ICON_GRID_3X3 : UX_ICON_LIST, UX_TEXT2)) b->list = !b->list;
    // the search (here and below, as typed), the tiles' size
    ui2d_rect sr = ux_row(x, rh + 2);
    float slw = b->list ? 0 : 110;
    if (ux_input(x, "search", (ui2d_rect){ sr.x, sr.y, sr.w - slw - (slw ? 8 : 0), sr.h }, b->search, sizeof b->search, "Search (here and below; *.png...)")) b->listed = 0;
    if (!b->list) ux_slider(x, "size", (ui2d_rect){ sr.x + sr.w - slw, sr.y, slw, sr.h }, &b->tile, 40, 160);
    // the files
    float status_h = rh;
    ui2d_rect fa = { area.x, sr.y + sr.h + 6, area.w, area.y + area.h - (sr.y + sr.h + 6) - status_h };
    ux_scroll_begin(x, "files", fa);
    b->hover_next = -1;
    if (!b->n) ux_text(x, b->search[0] ? "Nothing matches." : "Nothing here yet: New > Folder, a plugin's template, or put files in the world's assets/ folder.", UX_REGULAR, 0, UX_TEXT3);
    float tw = b->tile + 8, tth = b->tile + 8 + th->text_sm + 10;
    int cols = b->list ? 1 : SDL_max(1, (int)((fa.w - th->pad) / (tw + 4)));
    ui2d_rect rowr = { 0 };
    bool on_item = false;
    for (int i = 0; i < b->n; i++) {
        bentry *e = &b->e[i];
        ui2d_rect r;
        if (b->list) r = ux_row(x, 0);
        else {
            if (i % cols == 0) rowr = ux_row(x, tth);
            r = (ui2d_rect){ rowr.x + (i % cols) * (tw + 4), rowr.y, tw, tth };
        }
        ux_push_idi(x, i);
        ui2d_item it = ui2d_interact(u, ux_id(x, "item"), r);
        ux_pop_id(x);
        bool hover = it.hovered;
        if (hover) { b->hover_next = i; on_item = true; }
        if (b->list) {                    // a row: icon, name, its kind (and plugin), its size
            if (bsel(b, i)) ui2d_rect_fill(u, r, th->radius, th->c[UX_ACCENT_SUBTLE]);
            else if (hover) ui2d_rect_fill(u, r, th->radius, th->c[UX_HOVER]);
            char sz[32] = "", info[200];
            if (!e->dir) size_text(e->size, sz, sizeof sz);
            const plugin_info *pi = plugins_at(io->plugins, e->plugin);
            SDL_snprintf(info, sizeof info, "%s%s%s%s", KIND_NAME[e->kind], pi ? " (" : "", pi ? pi->name : "", pi ? ")" : "");
            ux_text_in(x, (ui2d_rect){ r.x + 4, r.y, 18, r.h }, ICONS[e->kind], UX_ICONS, 12, KIND_COLOR[e->kind], 0);
            ux_text_in(x, (ui2d_rect){ r.x + 26, r.y, r.w * 0.5f - 26, r.h }, e->name, bsel(b, i) ? UX_MEDIUM : UX_REGULAR, th->text, th->c[UX_TEXT], -2);
            ux_text_in(x, (ui2d_rect){ r.x + r.w * 0.5f, r.y, r.w * 0.3f, r.h }, e->dir ? "folder" : info, UX_REGULAR, th->text_sm, th->c[UX_TEXT3], -1);
            ux_text_in(x, (ui2d_rect){ r.x + r.w * 0.8f, r.y, r.w * 0.2f - 6, r.h }, sz, UX_MONO, th->text_sm, th->c[UX_TEXT3], 1);
        } else draw_tile(b, io, r, i, hover);
        if (it.released && it.button == 1 && it.hovered) { if (!bsel(b, i)) bpick(b, i, false, false); b->menu_i = i; ux_menu_open(x, "filemenu"); }   // (a right click: picks it, unless it's already one of those picked)
        if (it.clicked && it.button == 0 && fabsf(it.drag.x) + fabsf(it.drag.y) < 6) {
            bool twice = it.double_clicked || (b->last_click_i == i && in->time - b->last_click < 0.4);
            if (twice) { if (b->preview) { audio_stop(b->preview); b->preview = 0; } open_entry(b, io, i, out); }   // (a click picks it; twice, or its menu's Edit: open, its plugin's tab in front)
            else if (!e->dir && !io->root) {   // (picked: a sound plays, 2 s at most)
                const char *dot = strrchr(e->rel, '.');
                if (dot && (!SDL_strcasecmp(dot, ".sfx") || !SDL_strcasecmp(dot, ".wav"))) {
                    if (b->preview) audio_stop(b->preview);
                    b->preview = audio_sound(io->world_dir, e->rel, 1, 0, 1);
                    b->preview_t = in->time;
                    b->preview_i = i; b->preview_full = false;
                }
            }
            if (i < b->n && !(b->renaming && b->sel == i)) b->renaming = false;
            SDL_Keymod km = SDL_GetModState();
            if (i < b->n) bpick(b, i, (km & SDL_KMOD_SHIFT) != 0, (km & SDL_KMOD_CTRL) != 0);
            b->last_click = in->time;
            b->last_click_i = i;
        }
        if (it.pressed && it.button == 0 && b->press_i < 0 && !e->dir) { b->press_i = i; b->press_x = m.x; b->press_y = m.y; }
        if (i >= b->n) break;             // (an action read the folder again)
    }
    ux_space(x, th->pad);
    ux_scroll_end(x);
    if (b->preview && ((!b->preview_full && in->time - b->preview_t > 2) || !audio_playing(b->preview))) { audio_stop(b->preview); b->preview = 0; }   // (a sound's preview: silenced after 2 s)
    b->hover_i = b->hover_next;
    // a right click on the background: New's menu there
    if (ui2d_mouse_released(u, 1) && !on_item && m.x >= fa.x && m.y >= fa.y && m.x < fa.x + fa.w && m.y < fa.y + fa.h) ux_menu_open(x, "newmenu");
    if (ux_menu_begin(x, "newmenu")) { new_menu(b, io, out); ux_menu_end(x); }
    if (ux_menu_begin(x, "filemenu")) { if (b->menu_i >= 0 && b->menu_i < b->n) file_menu(b, io, b->menu_i, out); ux_menu_end(x); }
    // dragging a file out (onto the game view: the editor places it)
    bool down = in->down[0];
    if (b->press_i >= 0 && down && !b->dragging && (SDL_fabsf(m.x - b->press_x) > 6 || SDL_fabsf(m.y - b->press_y) > 6) && b->press_i < b->n) {
        b->dragging = true;
        SDL_snprintf(b->drag, sizeof b->drag, "/assets/%s", b->e[b->press_i].rel);
    }
    if (b->dragging) {
        SDL_strlcpy(out->dragging, b->drag, sizeof out->dragging);
        if (!down) out->dropped = true;
    }
    if (!down) { b->press_i = -1; b->dragging = false; }
    // what's selected, at the bottom
    ui2d_rect st = { area.x + th->pad, area.y + area.h - status_h, area.w - 2 * th->pad, status_h };
    char line[700] = "";
    if (out->dragging[0]) SDL_strlcpy(line, "Drop it on the game view: a node that shows it", sizeof line);
    else if (b->sel >= 0 && b->sel < b->n) {
        bentry *e = &b->e[b->sel];
        char sz[32] = "", extra[64] = "";
        if (!e->dir) size_text(e->size, sz, sizeof sz);
        thumb *t = thumb_find(b, e);
        if (t && e->kind == K_IMAGE && t->w) SDL_snprintf(extra, sizeof extra, ", %d x %d", t->w, t->h);
        if (t && e->kind == K_SOUND && t->seconds > 0) SDL_snprintf(extra, sizeof extra, ", %.2f s", t->seconds);
        SDL_snprintf(line, sizeof line, "/assets/%s%s%s%s", e->rel, e->dir ? "/" : "  ", sz, extra);
    }
    if (line[0]) ux_text_in(x, st, line, UX_REGULAR, th->text_sm, th->c[UX_TEXT3], -1);
    // keys, with the mouse over the panel (not while typing)
    bool over = in->mouse_in;
    if (over && !ux_wants_keyboard(x)) {
        if ((ux_key(x, SDLK_A, true) || ux_key(x, SDLK_E, true)) && b->n) {   // Ctrl+A, Ctrl+E: everything here picked
            for (int k = 0; k < b->n; k++) b->e[k].picked = true;
            if (b->sel < 0 || b->sel >= b->n) b->sel = 0;
            b->renaming = false;
        }
        if (ux_key(x, SDLK_LEFT, false) && (ux_mods(x) & 4) && b->nback) {
            char d[512];
            SDL_strlcpy(d, b->back[--b->nback], sizeof d);
            SDL_strlcpy(b->dir, d, sizeof b->dir);
            b->listed = 0; b->sel = -1;
        } else if (ux_key(x, SDLK_BACKSPACE, false)) up(b);
        if (b->sel >= 0 && b->sel < b->n) {
            if (ux_key(x, SDLK_RETURN, false) || ux_key(x, SDLK_KP_ENTER, false)) open_entry(b, io, b->sel, out);
            else if (ux_key(x, SDLK_F2, false)) { b->renaming = true; SDL_strlcpy(b->rename, strrchr(b->e[b->sel].rel, '/') ? strrchr(b->e[b->sel].rel, '/') + 1 : b->e[b->sel].rel, sizeof b->rename); }
            else if (ux_key(x, SDLK_DELETE, false)) { if (bpicked(b) > 1) act_delete_picked(b, io); else { bentry e = b->e[b->sel]; act_delete(b, io, &e); } }
        }
    }
}
