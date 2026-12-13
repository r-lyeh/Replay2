// assets.c: a world's pictures and atlases (see assets.h)
#if defined(_MSC_VER) && !defined(__clang__)
#pragma optimize("gt", on)                // (a build without /O2 too: these are what a frame waits for)
#endif
#include "assets.h"
#include "world.h"
#include "watch.h"
#include "stage.h"
#include "image.h"
#include "font.h"
#include "tilemap.h"
#include "meshes.h"
#include "particles.h"
#include "value.h"
#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

typedef struct assets__frame { char name[128]; float x, y, w, h; } assets__frame;
typedef struct entry {
    char path[256];
    bool atlas, failed, memory;
    SDL_Time mtime;
    // a picture
    rd_image image;
    int w, h;
    // an atlas: its picture's path and its frames
    char pic[256];
    assets__frame *frames;
    int nframes;
    // a particle effect
    bool is_fx;
    fx_def fx;
    char fxsrc[256];                      // the file it was read from ("x.pfx": "/assets/x.pfx"; a preset: "")
    // a tile map
    bool is_tmap;
    tmap *map;
    // a mesh
    bool is_mesh;
    rd_mesh mesh;
    mesh_data data;
    rd_mesh skin[5]; uint8_t skin_made;   // (posed by the GPU: whole, and each level: made when first drawn; a bit each, made or not)
    mesh_boxes boxes;
    unsigned version;                     // (+1 each read: its posed copies are posed again)
    // a material's shader: its path is the compiled file's ("/assets/x.frag.spv"; ".msl" beside it)
    bool is_shader, shader3;               // (shader3: a 3D material's, material3d.glsl)
    rd_shader shader;
} entry;

struct assets {
    struct aquad { float uv[4]; rd_mesh mesh; Uint64 used; } quads[256]; int nquads;   // (assets_quad)
    rd_backend *rd;
    char dir[1024];
    entry *e;
    int n, cap;
    Uint64 polled;
    bool resting;                         // (assets_resting)
    unsigned watched;                     // (watch.h: its folder's files as of then)
    struct { uint64_t key; rd_target t; } *targets;
    int ntargets;
    // posed meshes (an animated mesh's, a node's): drawn as meshes of their own, posed again when the pose changes
    struct posed { uint64_t key; char path[256]; unsigned version; uint64_t sig, up; rd_vtx3 *v; int nv; rd_mesh mesh; float lo[3], hi[3]; Uint64 used; uint32_t uid;
        float *gp; uint64_t gsig; unsigned gver; float glo[3], ghi[3]; Uint64 gused; } *poses;   // (g: for the GPU: its pose, a box round it)
    //   // (up: the pose its mesh on the GPU has)
    int nposes;
};

static void file_of(assets *a, const char *path, char *out, size_t cap) {
    if (!strncmp(path, "file:", 5)) { SDL_strlcpy(out, path + 5, cap); return; }
    SDL_snprintf(out, cap, "%s%s%s", a->dir, path[0] == '/' ? "" : "/", path);
}

// ---- read ahead: a world opening (or a thumbnail being played) on a worker has the files its components name decoded there;
// the main thread takes them from here when it first draws them, instead of reading them in that frame ----
typedef struct ahead { char file[1400]; SDL_Time mtime; Uint64 size, at; bool mesh; unsigned char *px; int w, h; mesh_data d; char note[256]; } ahead;
static struct { SDL_SpinLock l; ahead *a; int n; size_t bytes; } AHEAD;
enum { AHEAD_MS = 20000 };                // (not asked for in 20 s: let go)
static const size_t AHEAD_MOST = 256u << 20;
static void ahead__free(ahead *h) { if (h->px) image_release(h->px); if (h->mesh) mesh_data_free(&h->d); }
static size_t ahead__size(const ahead *h) {
    return (size_t)h->w * h->h * 4 + (h->mesh ? (size_t)h->d.nv * sizeof *h->d.v + (size_t)h->d.ni * 4 + (h->d.tex ? (size_t)h->d.tw * h->d.th * 4 : 0) : 0);
}
static bool ahead__take(const char *file, bool mesh, ahead *out) {   // as the file is now, or not at all
    SDL_PathInfo info;
    bool got = false;
    if (!SDL_GetPathInfo(file, &info)) return false;
    SDL_LockSpinlock(&AHEAD.l);
    for (int i = 0; i < AHEAD.n && !got; i++) {
        ahead *h = &AHEAD.a[i];
        if (h->mesh != mesh || h->mtime != info.modify_time || h->size != info.size || strcmp(h->file, file)) continue;
        *out = *h;
        AHEAD.bytes -= ahead__size(h);
        *h = AHEAD.a[--AHEAD.n];
        got = true;
    }
    SDL_UnlockSpinlock(&AHEAD.l);
    return got;
}
static void ahead__one(const char *dir, const char *path, SDL_AtomicInt *stop) {
    ahead h = { 0 };
    SDL_PathInfo info;
    SDL_snprintf(h.file, sizeof h.file, "%s%s", dir, path);
    const char *dot = strrchr(path, '.');
    bool pic = image_readable(path), atlas = dot && !SDL_strcasecmp(dot, ".atlas");
    h.mesh = dot && (!SDL_strcasecmp(dot, ".obj") || !SDL_strcasecmp(dot, ".glb") || !SDL_strcasecmp(dot, ".gltf") || !SDL_strcasecmp(dot, ".fbx") || !SDL_strcasecmp(dot, ".vox"));
    if ((!pic && !atlas && !h.mesh) || SDL_GetAtomicInt(stop) || !SDL_GetPathInfo(h.file, &info) || info.type != SDL_PATHTYPE_FILE) return;
    if (atlas) {                          // (its picture)
        char *text = SDL_LoadFile(h.file, NULL), err[256];
        value v;
        if (text && value_parse(text, &v, err, sizeof err)) {
            const value *im = value_get(&v, "image");
            if (im && im->kind == V_STR && im->s[0] == '/' && image_readable(im->s)) ahead__one(dir, im->s, stop);
            value_free(&v);
        }
        SDL_free(text);
        return;
    }
    h.mtime = info.modify_time; h.size = info.size;
    bool has = false;
    SDL_LockSpinlock(&AHEAD.l);
    for (int i = 0; i < AHEAD.n; i++) if (!strcmp(AHEAD.a[i].file, h.file)) { has = AHEAD.a[i].mtime == h.mtime; AHEAD.a[i].at = SDL_GetTicks(); }
    has = has || AHEAD.bytes > AHEAD_MOST;
    SDL_UnlockSpinlock(&AHEAD.l);
    if (has) return;
    char err[160];
    if (h.mesh ? !mesh_file(h.file, &h.d, err, sizeof err, h.note, sizeof h.note) : !(h.px = image_read(h.file, &h.w, &h.h))) return;   // (it can't: said when it's asked for)
    h.at = SDL_GetTicks();
    SDL_LockSpinlock(&AHEAD.l);
    AHEAD.a = realloc(AHEAD.a, sizeof *AHEAD.a * (size_t)(AHEAD.n + 1));
    AHEAD.a[AHEAD.n++] = h;
    AHEAD.bytes += ahead__size(&h);
    SDL_UnlockSpinlock(&AHEAD.l);
}
static void ahead__named(const char *dir, const value *v, SDL_AtomicInt *stop) {
    if (v->kind == V_STR) { if (!strncmp(v->s, "/assets/", 8) && !strstr(v->s, "..") && strlen(v->s) < 256) ahead__one(dir, v->s, stop); }
    else if (v->kind == V_LIST || v->kind == V_OBJ) for (int i = 0; i < (int)v->count; i++) ahead__named(dir, &v->items[i], stop);
}
static void ahead__node(world *w, node_h h, SDL_AtomicInt *stop) {
    for (int i = 0; i < world_ncomps(w, h) && !SDL_GetAtomicInt(stop); i++) { value v = world_to_value(w, h, world_comp(w, h, i)); ahead__named(world_dir(w), &v, stop); value_free(&v); }
    for (node_h c = world_first(w, h); c.idx && !SDL_GetAtomicInt(stop); c = world_next(w, c)) ahead__node(w, c, stop);
}
typedef struct ahead__src { const char *dir; SDL_AtomicInt *stop; } ahead__src;
static SDL_EnumerationResult SDLCALL ahead__system(void *ud, const char *dir, const char *name) {   // (what its code names, as it's written there: "/assets/x.png")
    ahead__src *s = ud;
    char file[1500], path[256];
    SDL_snprintf(file, sizeof file, "%s%s/system.c2", dir, name);
    char *text = SDL_GetPathInfo(file, NULL) ? SDL_LoadFile(file, NULL) : NULL;
    for (char *p = text; p && (p = strstr(p, "/assets/")); ) {
        int n = (int)strcspn(p, "\"'\\%\r\n {}");
        if (n < (int)sizeof path && p > text && (p[-1] == '"' || p[-1] == '\'')) { SDL_strlcpy(path, p, (size_t)n + 1); if (!strstr(path, "..")) ahead__one(s->dir, path, s->stop); }
        p += n;
    }
    SDL_free(text);
    return SDL_GetAtomicInt(s->stop) ? SDL_ENUM_SUCCESS : SDL_ENUM_CONTINUE;
}
void assets_ahead(world *w, SDL_AtomicInt *stop) {
    char dir[1400];
    ahead__src s = { world_dir(w), stop };
    ahead__node(w, world_root(w), stop);
    SDL_snprintf(dir, sizeof dir, "%s/systems", s.dir);
    SDL_EnumerateDirectory(dir, ahead__system, &s);
}
void assets_ahead_drop(bool all) {        // the ones nobody asked for
    ahead old[16];
    int n = 0;
    SDL_LockSpinlock(&AHEAD.l);
    for (int i = 0; i < AHEAD.n && n < 16; i++) if (all || SDL_GetTicks() - AHEAD.a[i].at > AHEAD_MS) { old[n++] = AHEAD.a[i]; AHEAD.bytes -= ahead__size(&AHEAD.a[i]); AHEAD.a[i--] = AHEAD.a[--AHEAD.n]; }
    if (!AHEAD.n && AHEAD.a) { free(AHEAD.a); AHEAD.a = NULL; }
    SDL_UnlockSpinlock(&AHEAD.l);
    for (int i = 0; i < n; i++) ahead__free(&old[i]);
    if (all && n == 16) assets_ahead_drop(true);
}

static bool load_picture(assets *a, entry *e) {   // (any picture image.h reads: PNG, JPEG, BMP, TGA, GIF, QOI, WebP, PUG)
    char file[1400];
    file_of(a, e->path, file, sizeof file);
    int w = 0, h = 0;
    ahead was = { 0 };
    unsigned char *px = ahead__take(file, false, &was) ? was.px : image_read(file, &w, &h);
    if (was.px) { w = was.w; h = was.h; }
    if (!px) { if (!e->failed) SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "assets: %s: can't read it as a picture", e->path); e->failed = true; return false; }
    e->image = a->rd->image(a->rd, e->image, w, h, px); e->w = w; e->h = h;
    image_release(px);
    e->failed = !e->image.id;
    return !e->failed;
}

static bool load_atlas(assets *a, entry *e) {
    char file[1400], err[256];
    file_of(a, e->path, file, sizeof file);
    size_t n;
    char *text = SDL_LoadFile(file, &n);
    value v;
    if (!text || !value_parse(text, &v, err, sizeof err)) {
        if (!e->failed) SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "assets: %s: %s", e->path, text ? err : SDL_GetError());
        SDL_free(text);
        e->failed = true;
        return false;
    }
    SDL_free(text);
    const value *im = value_get(&v, "image"), *fr = value_get(&v, "frames");
    SDL_strlcpy(e->pic, im && im->kind == V_STR ? im->s : "", sizeof e->pic);
    free(e->frames);
    e->frames = NULL; e->nframes = 0;
    if (fr && fr->kind == V_LIST) {
        e->frames = calloc(fr->count ? fr->count : 1, sizeof *e->frames);
        for (int i = 0; i < fr->count; i++) {
            const value *f = &fr->items[i], *nm = value_get(f, "name");
            if (!nm || nm->kind != V_STR) continue;
            assets__frame *o = &e->frames[e->nframes++];
            SDL_strlcpy(o->name, nm->s, sizeof o->name);
            const char *k[4] = { "x", "y", "w", "h" };
            float *dst[4] = { &o->x, &o->y, &o->w, &o->h };
            for (int j = 0; j < 4; j++) { const value *x = value_get(f, k[j]); *dst[j] = x && x->kind == V_NUM ? (float)x->n : 0; }
        }
    }
    value_free(&v);
    e->failed = false;
    return true;
}

static void skin_drop(assets *a, entry *e);
static bool load_mesh(assets *a, entry *e) {
    mesh_data d;
    char err[160] = "";
    bool ok;
    if (e->path[0] != '/' && strncmp(e->path, "file:", 5)) {
        ok = mesh_builtin(e->path, &d);
        if (!ok) SDL_snprintf(err, sizeof err, "no such shape (%s; or \"/assets/x.obj\")", mesh_builtin_names());
        e->memory = true;                 // (nothing to poll)
    } else {
        char file[1400];
        file_of(a, e->path, file, sizeof file);
        char note[256];
        ahead was;
        ok = ahead__take(file, true, &was);
        if (ok) { d = was.d; SDL_strlcpy(note, was.note, sizeof note); }
        else ok = mesh_file(file, &d, err, sizeof err, note, sizeof note);
        if (ok && *note) SDL_Log("assets: %s: %s", e->path, note);
    }
    if (!ok) { if (!e->failed) SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "assets: %s: %s", e->path, err); e->failed = true; return false; }
    skin_drop(a, e);
    mesh_data_free(&e->data);
    e->data = d;
    e->version++;
    e->mesh = a->rd->mesh(a->rd, e->mesh, d.v, d.nv, d.i, d.ni);
    if (d.tex) e->image = a->rd->image(a->rd, e->image, d.tw, d.th, d.tex);   // (its own picture: a glTF's)
    else if (e->image.id) { a->rd->image_free(a->rd, e->image); e->image = (rd_image){ 0 }; }
    e->failed = !e->mesh.id;
    return !e->failed;
}

static entry *assets__find(assets *a, const char *path, bool atlas) {
    for (int i = 0; i < a->n; i++) if (!a->e[i].is_mesh && !a->e[i].is_fx && !a->e[i].is_tmap && !strcmp(a->e[i].path, path)) return &a->e[i];
    if (a->n == a->cap) { a->cap = a->cap ? a->cap * 2 : 32; a->e = realloc(a->e, sizeof *a->e * a->cap); }
    entry *e = &a->e[a->n++];
    memset(e, 0, sizeof *e);
    SDL_strlcpy(e->path, path, sizeof e->path);
    e->atlas = atlas;
    char file[1400];
    SDL_PathInfo info;
    file_of(a, path, file, sizeof file);
    if (SDL_GetPathInfo(file, &info)) e->mtime = info.modify_time;
    if (atlas) load_atlas(a, e); else load_picture(a, e);
    return e;
}
static bool load_fx(assets *a, entry *e) {
    char err[200] = "", stem[256];
    const char *name = e->path;
    if (name[0] != '/' && strchr(name, '.')) {   // "x.pfx": the world's assets/x.pfx, else the preset x
        char file[1400];
        SDL_PathInfo info;
        SDL_snprintf(stem, sizeof stem, "/assets/%s", name);
        file_of(a, stem, file, sizeof file);
        if (SDL_GetPathInfo(file, &info)) { e->mtime = info.modify_time; name = stem; e->memory = false; }
        else {
            SDL_strlcpy(stem, name, sizeof stem);
            char *dot = strrchr(stem, '.');
            if (dot) *dot = 0;
            name = stem;
        }
    }
    bool ok;
    if (name[0] == '/') {
        char file[1400];
        file_of(a, name, file, sizeof file);
        SDL_strlcpy(e->fxsrc, name, sizeof e->fxsrc);
        ok = fx_load(&e->fx, file, err, sizeof err);
    } else {
        ok = fx_preset(&e->fx, name);
        e->fxsrc[0] = 0;
        e->memory = !strchr(e->path, '.');   // ("x.pfx" without its file: looked for again, in case it comes)
        if (!ok) SDL_snprintf(err, sizeof err, "no such effect (a preset: fire, smoke, sparks, explosion, fountain, rain, snow, magic; or \"x.pfx\")");
    }
    if (!ok) { if (!e->failed) SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "assets: %s: %s", e->path, err); e->failed = true; return false; }
    e->failed = false;
    return true;
}

bool assets_fx(assets *a, const char *name, fx_def *out) {
    if (!a || !name || !*name) return false;
    entry *e = NULL;
    for (int i = 0; i < a->n; i++) if (a->e[i].is_fx && !strcmp(a->e[i].path, name)) e = &a->e[i];
    if (!e) {
        if (a->n == a->cap) { a->cap = a->cap ? a->cap * 2 : 32; a->e = realloc(a->e, sizeof *a->e * a->cap); }
        e = &a->e[a->n++];
        memset(e, 0, sizeof *e);
        SDL_strlcpy(e->path, name, sizeof e->path);
        e->is_fx = true;
        if (name[0] == '/') {
            char file[1400];
            SDL_PathInfo info;
            file_of(a, name, file, sizeof file);
            if (SDL_GetPathInfo(file, &info)) e->mtime = info.modify_time;
        }
        load_fx(a, e);
    }
    if (e->failed) return false;
    *out = e->fx;
    return true;
}

// ---- tile maps --------------------------------------------------------------------------------------------------

static bool load_tmap(assets *a, entry *e) {
    char file[1400], err[256];
    file_of(a, e->path, file, sizeof file);
    if (!e->map) e->map = calloc(1, sizeof *e->map);
    tmap m = { 0 };
    if (!tmap_load(&m, file, err, sizeof err)) {
        tmap_free(&m);
        if (!e->failed) SDL_Log("assets: %s: %s", e->path, err);
        e->failed = !e->map->nlayers;     // (a bad edit: the last good one stays)
        return false;
    }
    tmap_free(e->map);
    *e->map = m;
    e->failed = false;
    return true;
}

bool assets_tmap(assets *a, const char *name, const tmap **out, char *tileset, size_t cap) {
    if (!a || !name || !*name) return false;
    char path[600];
    if (name[0] == '/') SDL_strlcpy(path, name, sizeof path); else SDL_snprintf(path, sizeof path, "/assets/%s", name);
    entry *e = NULL;
    for (int i = 0; i < a->n; i++) if (a->e[i].is_tmap && !strcmp(a->e[i].path, path)) e = &a->e[i];
    if (!e) {
        if (a->n == a->cap) { a->cap = a->cap ? a->cap * 2 : 32; a->e = realloc(a->e, sizeof *a->e * a->cap); }
        e = &a->e[a->n++];
        memset(e, 0, sizeof *e);
        SDL_strlcpy(e->path, path, sizeof e->path);
        e->is_tmap = true;
        char file[1400];
        SDL_PathInfo info;
        file_of(a, path, file, sizeof file);
        if (SDL_GetPathInfo(file, &info)) e->mtime = info.modify_time;
        load_tmap(a, e);
    }
    if (e->failed || !e->map || !e->map->nlayers) return false;
    *out = e->map;
    if (tileset) {                        // (its picture, as the world names it: beside the map, or "/assets/...")
        const char *t = e->map->tileset;
        if (t[0] == '/') SDL_strlcpy(tileset, t, cap);
        else {
            char d[600];
            SDL_strlcpy(d, path, sizeof d);
            char *s = strrchr(d, '/');
            if (s) *s = 0;
            SDL_snprintf(tileset, cap, "%s/%s", d, t);
        }
    }
    return true;
}

static entry *find_mesh(assets *a, const char *path) {
    for (int i = 0; i < a->n; i++) if (a->e[i].is_mesh && !strcmp(a->e[i].path, path)) return &a->e[i];
    if (a->n == a->cap) { a->cap = a->cap ? a->cap * 2 : 32; a->e = realloc(a->e, sizeof *a->e * a->cap); }
    entry *e = &a->e[a->n++];
    memset(e, 0, sizeof *e);
    SDL_strlcpy(e->path, path, sizeof e->path);
    e->is_mesh = true;
    char file[1400];
    SDL_PathInfo info;
    file_of(a, path, file, sizeof file);
    if (SDL_GetPathInfo(file, &info)) e->mtime = info.modify_time;
    load_mesh(a, e);
    return e;
}

static bool ends(const char *s, const char *end) { size_t a = strlen(s), b = strlen(end); return a >= b && !SDL_strcasecmp(s + a - b, end); }

bool assets_get(assets *a, const char *path, const char *fname, asset_pic *out) {
    memset(out, 0, sizeof *out);
    if (!a || !path || !*path) return false;
    if (ends(path, ".atlas")) {
        entry *at = assets__find(a, path, true);
        if (at->failed || !fname || !*fname) return false;
        int ai = (int)(at - a->e);
        char picpath[256];
        SDL_strlcpy(picpath, at->pic, sizeof picpath);
        entry *pic = assets__find(a, picpath, false);   // (may grow the list: at is found again)
        at = &a->e[ai];
        if (pic->failed) return false;
        int hit = -1;                     // its name, else a name's end ("big" for "rocks/big")
        size_t fl = strlen(fname);
        for (int i = 0; i < at->nframes && hit < 0; i++) if (!strcmp(at->frames[i].name, fname)) hit = i;
        for (int i = 0; i < at->nframes && hit < 0; i++) {
            size_t nl = strlen(at->frames[i].name);
            if (nl > fl && at->frames[i].name[nl - fl - 1] == '/' && !strcmp(at->frames[i].name + nl - fl, fname)) hit = i;
        }
        if (hit < 0) return false;
        const assets__frame *f = &at->frames[hit];
        *out = (asset_pic){ pic->image, pic->w, pic->h, f->x, f->y, f->w, f->h };
        return true;
    }
    entry *e = assets__find(a, path, false);
    if (e->failed) return false;
    *out = (asset_pic){ e->image, e->w, e->h, 0, 0, (float)e->w, (float)e->h };
    return true;
}

bool assets_mesh(assets *a, const char *name, asset_mesh *out) {
    memset(out, 0, sizeof *out);
    if (!a || !name || !*name) return false;
    entry *e = find_mesh(a, name);
    if (e->failed) return false;
    *out = (asset_mesh){ e->mesh, { e->data.lo[0], e->data.lo[1], e->data.lo[2] }, { e->data.hi[0], e->data.hi[1], e->data.hi[2] },
                         e->data.v, e->data.nv, e->data.i, e->data.ni, e->mesh.id, e->image };
    return true;
}

const mesh_data *assets_mesh_data(assets *a, const char *name) {
    if (!a || !name || !*name) return NULL;
    entry *e = find_mesh(a, name);
    return e->failed ? NULL : &e->data;
}

static uint64_t assets__fnv(uint64_t h, const void *p, size_t n) {
    for (size_t i = 0; i < n; i++) { h ^= ((const uint8_t *)p)[i]; h *= 1099511628211ull; }
    return h;
}
static uint64_t pose_sig(const entry *e, const mesh_pose_in *in) {   // (what the pose is made of)
    uint64_t sig = assets__fnv(1469598103934665603ull, &in->clip, sizeof in->clip);
    sig = assets__fnv(sig, &in->t, sizeof in->t); sig = assets__fnv(sig, &in->loop, 1);
    if (in->w2 > 0) { sig = assets__fnv(sig, &in->clip2, sizeof in->clip2); sig = assets__fnv(sig, &in->t2, sizeof in->t2); sig = assets__fnv(sig, &in->w2, sizeof in->w2); sig = assets__fnv(sig, &in->loop2, 1); }
    if (in->morphs) sig = assets__fnv(sig, in->morphs, sizeof(float) * (size_t)e->data.anim->nmorphs);
    return sig ? sig : 1;
}
static void pose_drop(assets *a, struct posed *q) { if (q->mesh.id) a->rd->mesh_free(a->rd, q->mesh); free(q->v); free(q->gp); }
static void skin_drop(assets *a, entry *e) {
    for (int k = 0; k < 5; k++) if (e->skin[k].id) a->rd->mesh_free(a->rd, e->skin[k]);
    memset(e->skin, 0, sizeof e->skin); e->skin_made = 0;
    mesh_boxes_free(&e->boxes);
}
static bool pose_stale(const struct posed *P, const entry *e, uint64_t sig) { return !P->v || P->nv != e->data.nv || P->version != e->version || P->sig != sig; }
static void pose_make(struct posed *P, const entry *e, const mesh_pose_in *in, uint64_t sig) {   // (on any thread: it touches P only)
    if (P->nv != e->data.nv) { free(P->v); P->v = malloc(sizeof *P->v * (size_t)e->data.nv); P->nv = e->data.nv; }
    mesh_pose(&e->data, in, P->v, NULL);
    for (int k = 0; k < 3; k++) { P->lo[k] = 1e30f; P->hi[k] = -1e30f; }
    for (int i = 0; i < P->nv; i++) for (int k = 0; k < 3; k++) { float x = P->v[i].p[k]; if (x < P->lo[k]) P->lo[k] = x; if (x > P->hi[k]) P->hi[k] = x; }
    if (P->version != e->version) P->up = 0;
    P->version = e->version; P->sig = sig;
}
static struct posed *pose_slot(assets *a, uint64_t key, const char *name, Uint64 now) {
    for (int i = 0; i < a->nposes; i++) {   // (not drawn for 3 s: let go)
        struct posed *q = &a->poses[i];
        if (now - q->used > 3000 && now - q->gused > 3000 && !(q->key == key && !strcmp(q->path, name))) {
            pose_drop(a, q);
            a->poses[i--] = a->poses[--a->nposes];
        }
    }
    struct posed *P = NULL;
    for (int i = 0; i < a->nposes && !P; i++) if (a->poses[i].key == key && !strcmp(a->poses[i].path, name)) P = &a->poses[i];
    if (!P) {
        a->poses = realloc(a->poses, sizeof *a->poses * (size_t)(a->nposes + 1));
        P = &a->poses[a->nposes++];
        memset(P, 0, sizeof *P);
        P->key = key;
        SDL_strlcpy(P->path, name, sizeof P->path);
        static uint32_t uids;
        P->uid = 0x80000000u | ++uids;
    }
    return P;
}
bool assets_posed(assets *a, uint64_t key, const char *name, const mesh_pose_in *in, asset_mesh *out) {
    if (!assets_mesh(a, name, out)) return false;
    entry *e = find_mesh(a, name);
    if (!e->data.anim || !in) return true;   // (not animated: the mesh itself)
    Uint64 now = SDL_GetTicks();
    struct posed *P = pose_slot(a, key, name, now);
    P->used = now;
    uint64_t sig = pose_sig(e, in);
    if (pose_stale(P, e, sig)) pose_make(P, e, in, sig);
    out->mesh = P->up == P->sig ? P->mesh : (rd_mesh){ 0 };   // (assets_drawn)
    out->uid = P->uid;
    out->v = P->v;
    memcpy(out->lo, P->lo, sizeof out->lo); memcpy(out->hi, P->hi, sizeof out->hi);
    return true;
}
bool assets_cpu_poses;
static bool skin_stale(const struct posed *P, const entry *e, uint64_t sig) { return !P->gp || P->gver != e->version || P->gsig != sig; }
static void skin_pose(struct posed *P, const entry *e, const mesh_pose_in *in, uint64_t sig) {   // (on any thread, as pose_make)
    if (!P->gp || P->gver != e->version) { free(P->gp); P->gp = calloc((size_t)mesh_pose_vec4s(&e->data) + 1, 16); }
    mesh_pose_gpu(&e->data, in, P->gp);
    mesh_pose_bounds(&e->data, &e->boxes, P->gp, P->glo, P->ghi);
    P->gver = e->version; P->gsig = sig;
}
static bool skin_make_level(assets *a, entry *e, int level) {
    if (level < 0 || level > 4) return false;
    if (!(e->skin_made >> level & 1)) {
        mesh_gpu g;
        e->skin_made |= (uint8_t)(1 << level);
        if (!level && !e->boxes.b) mesh_boxes_make(&e->data, &e->boxes);
        if (mesh_for_gpu(&e->data, level, &g)) { e->skin[level] = a->rd->mesh_skin(a->rd, e->skin[level], g.v, g.nv, g.i, g.ni, g.skin, g.moves, g.nmoves); mesh_gpu_free(&g); }
    }
    return e->skin[level].id != 0;
}
bool assets_skin(assets *a, uint64_t key, const char *name, const mesh_pose_in *in, asset_skin *out) {
    if (assets_cpu_poses || !a || !name || !*name || !in || !a->rd->mesh_skin) return false;
    entry *e = find_mesh(a, name);
    if (e->failed || !e->data.anim || !skin_make_level(a, e, 0)) return false;
    Uint64 now = SDL_GetTicks();
    struct posed *P = pose_slot(a, key, name, now);
    P->gused = now ? now : 1;
    uint64_t sig = pose_sig(e, in);
    if (skin_stale(P, e, sig)) skin_pose(P, e, in, sig);
    const mesh_anim *A = e->data.anim;
    *out = (asset_skin){ .mesh = e->skin[0], .pose = P->gp, .vec4s = mesh_pose_vec4s(&e->data), .njoints = A->njoints && A->jnt ? A->nbinds : 0, .nmorphs = A->nmorphs, .image = e->image, .nv = e->data.nv };
    memcpy(out->lo, P->glo, sizeof out->lo); memcpy(out->hi, P->ghi, sizeof out->hi);
    return true;
}
rd_mesh assets_skin_level(assets *a, const char *name, int level) {
    entry *e = find_mesh(a, name);
    return skin_make_level(a, e, level) ? e->skin[level] : e->skin[0];
}
rd_mesh assets_drawn(assets *a, asset_mesh *m) {
    if (m->mesh.id || !m->v) return m->mesh;
    for (int i = 0; i < a->nposes; i++) if (a->poses[i].uid == m->uid) {
        struct posed *P = &a->poses[i];
        P->mesh = a->rd->mesh(a->rd, P->mesh, P->v, P->nv, m->i, m->ni);
        P->up = P->mesh.id ? P->sig : 0;
        return m->mesh = P->mesh;
    }
    return m->mesh;
}
typedef struct pose_job { struct posed *P; entry *e; mesh_pose_in in; uint64_t sig; float *morphs; bool cpu, gpu; } pose_job;
static void pose_job_do(void *ud, int i) { pose_job *j = (pose_job *)ud + i; if (j->cpu) pose_make(j->P, j->e, &j->in, j->sig); if (j->gpu) skin_pose(j->P, j->e, &j->in, j->sig); }
void assets_poses_ahead(assets *a, bool (*pose)(void *ud, uint64_t key, const char *name, const mesh_data *, mesh_pose_in *in, float morphs[256]), void *ud) {
    if (a->nposes < 2) return;
    pose_job *j = malloc(sizeof *j * (size_t)a->nposes);
    int n = 0;
    Uint64 now = SDL_GetTicks();
    for (int i = 0; i < a->nposes; i++) {
        struct posed *P = &a->poses[i];
        bool cpu = P->used && now - P->used <= 500, gpu = P->gused && now - P->gused <= 500;
        if (!cpu && !gpu) continue;
        entry *e = find_mesh(a, P->path);
        float ms[256];
        mesh_pose_in in;
        if (!e || e->failed || !e->data.anim || !pose(ud, P->key, P->path, &e->data, &in, ms)) continue;
        uint64_t sig = pose_sig(e, &in);
        cpu = cpu && pose_stale(P, e, sig); gpu = gpu && skin_stale(P, e, sig);
        if (!cpu && !gpu) continue;
        j[n] = (pose_job){ P, e, in, sig, NULL, cpu, gpu };
        if (in.morphs) { size_t b = sizeof(float) * (size_t)SDL_min(e->data.anim->nmorphs, 256); j[n].morphs = malloc(b); memcpy(j[n].morphs, ms, b); j[n].in.morphs = j[n].morphs; }
        n++;
    }
    stage_each(n, pose_job_do, j);
    for (int i = 0; i < n; i++) free(j[i].morphs);
    free(j);
}

rd_target assets_target(assets *a, uint64_t key, int w, int h) {
    int i = 0;
    while (i < a->ntargets && a->targets[i].key != key) i++;
    if (i == a->ntargets) { a->targets = realloc(a->targets, sizeof *a->targets * (i + 1)); a->targets[i].key = key; a->targets[i].t = (rd_target){ 0 }; a->ntargets++; }
    a->targets[i].t = a->rd->target(a->rd, a->targets[i].t, w, h);
    return a->targets[i].t;
}
rd_backend *assets_rd(assets *a) { return a ? a->rd : NULL; }
const char *assets_dir(assets *a) { return a ? a->dir : ""; }

void assets_put(assets *a, const char *path, int w, int h, const void *rgba) {
    entry *e = NULL;
    for (int i = 0; i < a->n; i++) if (!a->e[i].is_mesh && !a->e[i].is_fx && !a->e[i].is_tmap && !strcmp(a->e[i].path, path)) e = &a->e[i];
    if (!e) {
        if (a->n == a->cap) { a->cap = a->cap ? a->cap * 2 : 32; a->e = realloc(a->e, sizeof *a->e * a->cap); }
        e = &a->e[a->n++];
        memset(e, 0, sizeof *e);
        SDL_strlcpy(e->path, path, sizeof e->path);
    }
    e->memory = true;
    e->image = a->rd->image(a->rd, e->image, w, h, rgba);
    e->w = w; e->h = h;
    e->failed = !e->image.id;
}

// a material's shader: x.frag compiled (editor/tools/shaders.py) to x.frag.spv and x.frag.msl, both read
static bool load_shader(assets *a, entry *e) {
    char file[1400], msl[1400];
    file_of(a, e->path, file, sizeof file);
    SDL_strlcpy(msl, file, sizeof msl);
    size_t l = strlen(msl);
    if (l > 4) SDL_strlcpy(msl + l - 4, ".msl", sizeof msl - (l - 4));
    size_t ns = 0, nm = 0;
    void *spv = SDL_LoadFile(file, &ns), *m = SDL_LoadFile(msl, &nm);   // (SDL_LoadFile ends it with a 0: MSL is text)
    rd_shader sh = spv || m ? a->rd->shader(a->rd, e->shader, e->shader3 ? RD_SHADER_3D : RD_SHADER_2D, spv, ns, m, nm) : (rd_shader){ 0 };
    if (!spv && !m) SDL_Log("assets: %s: not compiled (python editor/tools/shaders.py <the world's folder>)", e->path);
    else if (!sh.id) SDL_Log("assets: %s: %s", e->path, rd_error());
    SDL_free(spv); SDL_free(m);
    if (sh.id) e->shader = sh;            // (a bad one: the last good one stays)
    e->failed = !e->shader.id;
    return sh.id != 0;
}

static bool shader_of(assets *a, const char *name, bool d3, rd_shader *out) {
    if (!a || !name || !*name || !a->rd->shader) return false;
    char path[600];
    if (name[0] == '/') SDL_snprintf(path, sizeof path, "%s.spv", name); else SDL_snprintf(path, sizeof path, "/assets/%s.spv", name);
    entry *e = NULL;
    for (int i = 0; i < a->n; i++) if (a->e[i].is_shader && a->e[i].shader3 == d3 && !strcmp(a->e[i].path, path)) e = &a->e[i];
    if (!e) {
        if (a->n == a->cap) { a->cap = a->cap ? a->cap * 2 : 32; a->e = realloc(a->e, sizeof *a->e * a->cap); }
        e = &a->e[a->n++];
        memset(e, 0, sizeof *e);
        SDL_strlcpy(e->path, path, sizeof e->path);
        e->is_shader = true;
        e->shader3 = d3;
        char file[1400];
        SDL_PathInfo info;
        file_of(a, path, file, sizeof file);
        if (SDL_GetPathInfo(file, &info)) e->mtime = info.modify_time;
        load_shader(a, e);
    }
    if (!e->shader.id) return false;
    *out = e->shader;
    return true;
}
bool assets_shader(assets *a, const char *name, rd_shader *out) { return shader_of(a, name, false, out); }
bool assets_shader3(assets *a, const char *name, rd_shader *out) { return shader_of(a, name, true, out); }

void assets_resting(assets *a) { a->resting = true; }
int assets_poll(assets *a) {
    Uint64 now = SDL_GetTicks();
    if (!a || (a->polled && now - a->polled < 500)) return 0;
    a->polled = now ? now : 1;
    int changed = 0;
    bool same = a->resting || watch_same(a->dir, &a->watched);
    for (int i = 0; i < a->n; i++) {
        entry *e = &a->e[i];
        if (e->memory || (same && strncmp(e->path, "file:", 5))) continue;   // (a file elsewhere: looked at itself)
        char file[1400];
        SDL_PathInfo info;
        if (e->is_fx && !e->fxsrc[0] && e->path[0] != '/') {   // ("x.pfx", a preset so far: its file made since?)
            char probe[300];
            SDL_snprintf(probe, sizeof probe, "/assets/%s", e->path);
            file_of(a, probe, file, sizeof file);
        } else file_of(a, e->is_fx && e->fxsrc[0] ? e->fxsrc : e->path, file, sizeof file);
        if (!SDL_GetPathInfo(file, &info) || info.modify_time == e->mtime) continue;
        e->mtime = info.modify_time;
        if (e->is_shader ? load_shader(a, e) : e->is_tmap ? load_tmap(a, e) : e->is_fx ? load_fx(a, e) : e->is_mesh ? load_mesh(a, e) : e->atlas ? load_atlas(a, e) : load_picture(a, e)) { changed++; SDL_Log("assets: %s reloaded", e->path); }
    }
    return changed;
}

assets *assets_new(rd_backend *rd, const char *dir) {
    assets *a = calloc(1, sizeof *a);
    a->rd = rd;
    SDL_strlcpy(a->dir, dir ? dir : "", sizeof a->dir);
    return a;
}

rd_mesh assets_quad(assets *a, float u0, float v0, float u1, float v1) {
    float uv[4] = { u0, v0, u1, v1 };
    Uint64 now = SDL_GetTicks();
    for (int i = 0; i < a->nquads; i++) if (!memcmp(a->quads[i].uv, uv, sizeof uv)) { a->quads[i].used = now; return a->quads[i].mesh; }
    struct aquad *q = NULL;
    if (a->nquads < 256) q = &a->quads[a->nquads++];
    else { q = &a->quads[0]; for (int i = 1; i < 256; i++) if (a->quads[i].used < q->used) q = &a->quads[i]; }   // (the one used longest ago)
    rd_vtx3 v[4] = { { { -0.5f, -0.5f, 0 }, { 0, 0, 1 }, { u0, v1 }, { 255, 255, 255, 255 } }, { { 0.5f, -0.5f, 0 }, { 0, 0, 1 }, { u1, v1 }, { 255, 255, 255, 255 } },
                     { { 0.5f, 0.5f, 0 }, { 0, 0, 1 }, { u1, v0 }, { 255, 255, 255, 255 } }, { { -0.5f, 0.5f, 0 }, { 0, 0, 1 }, { u0, v0 }, { 255, 255, 255, 255 } } };
    static const uint32_t ix[6] = { 0, 1, 2, 0, 2, 3 };
    memcpy(q->uv, uv, sizeof uv);
    q->used = now;
    return q->mesh = a->rd->mesh(a->rd, q->mesh, v, 4, ix, 6);
}
void assets_free(assets *a) {
    if (!a) return;
    font_forget(a);                       // (its fonts' pictures)
    for (int i = 0; i < a->nquads; i++) if (a->quads[i].mesh.id) a->rd->mesh_free(a->rd, a->quads[i].mesh);
    for (int i = 0; i < a->n; i++) {
        if (a->e[i].image.id) a->rd->image_free(a->rd, a->e[i].image);
        if (a->e[i].mesh.id) a->rd->mesh_free(a->rd, a->e[i].mesh);
        skin_drop(a, &a->e[i]);
        if (a->e[i].shader.id) a->rd->shader_free(a->rd, a->e[i].shader);
        mesh_data_free(&a->e[i].data);
        if (a->e[i].map) { tmap_free(a->e[i].map); free(a->e[i].map); }
        free(a->e[i].frames);
    }
    free(a->e);
    for (int i = 0; i < a->nposes; i++) pose_drop(a, &a->poses[i]);
    free(a->poses);
    free(a->targets);
    free(a);
}
#if defined(_MSC_VER) && !defined(__clang__)
#pragma optimize("", on)
#endif
