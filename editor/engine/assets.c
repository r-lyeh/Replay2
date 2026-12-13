// assets.c: a world's pictures and atlases (see assets.h)
#include "assets.h"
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
    unsigned version;                     // (+1 each read: its posed copies are posed again)
    // a material's shader: its path is the compiled file's ("/assets/x.frag.spv"; ".msl" beside it)
    bool is_shader, shader3;               // (shader3: a 3D material's, material3d.glsl)
    rd_shader shader;
} entry;

struct assets {
    rd_backend *rd;
    char dir[1024];
    entry *e;
    int n, cap;
    Uint64 polled;
    struct { uint64_t key; rd_target t; } *targets;
    int ntargets;
    // posed meshes (an animated mesh's, a node's): drawn as meshes of their own, posed again when the pose changes
    struct posed { uint64_t key; char path[256]; unsigned version; uint64_t sig; rd_vtx3 *v; int nv; rd_mesh mesh; float lo[3], hi[3]; Uint64 used; } *poses;
    int nposes;
};

static void file_of(assets *a, const char *path, char *out, size_t cap) {
    if (!strncmp(path, "file:", 5)) { SDL_strlcpy(out, path + 5, cap); return; }
    SDL_snprintf(out, cap, "%s%s%s", a->dir, path[0] == '/' ? "" : "/", path);
}

static bool load_picture(assets *a, entry *e) {
    char file[1400];
    file_of(a, e->path, file, sizeof file);
    SDL_Surface *s = SDL_LoadPNG(file);
    if (!s) { if (!e->failed) SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "assets: %s: %s", e->path, SDL_GetError()); e->failed = true; return false; }
    SDL_Surface *rgba = SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(s);
    if (!rgba) { e->failed = true; return false; }
    uint8_t *px = malloc((size_t)rgba->w * rgba->h * 4);
    for (int y = 0; px && y < rgba->h; y++) memcpy(px + (size_t)y * rgba->w * 4, (uint8_t *)rgba->pixels + (size_t)y * rgba->pitch, (size_t)rgba->w * 4);
    if (px) { e->image = a->rd->image(a->rd, e->image, rgba->w, rgba->h, px); e->w = rgba->w; e->h = rgba->h; }
    free(px);
    SDL_DestroySurface(rgba);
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
        ok = mesh_file(file, &d, err, sizeof err, note, sizeof note);
        if (ok && *note) SDL_Log("assets: %s: %s", e->path, note);
    }
    if (!ok) { if (!e->failed) SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "assets: %s: %s", e->path, err); e->failed = true; return false; }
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
                         e->data.v, e->data.nv, e->data.i, e->data.ni, e->image };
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
bool assets_posed(assets *a, uint64_t key, const char *name, const mesh_pose_in *in, asset_mesh *out) {
    if (!assets_mesh(a, name, out)) return false;
    entry *e = find_mesh(a, name);
    if (!e->data.anim || !in) return true;   // (not animated: the mesh itself)
    Uint64 now = SDL_GetTicks();
    for (int i = 0; i < a->nposes; i++) {   // (not drawn for 3 s: let go)
        struct posed *q = &a->poses[i];
        if (now - q->used > 3000 && !(q->key == key && !strcmp(q->path, name))) {
            if (q->mesh.id) a->rd->mesh_free(a->rd, q->mesh);
            free(q->v);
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
    }
    P->used = now;
    const mesh_anim *A = e->data.anim;
    uint64_t sig = assets__fnv(1469598103934665603ull, &in->clip, sizeof in->clip);   // (what the pose is made of)
    sig = assets__fnv(sig, &in->t, sizeof in->t); sig = assets__fnv(sig, &in->loop, 1);
    if (in->w2 > 0) { sig = assets__fnv(sig, &in->clip2, sizeof in->clip2); sig = assets__fnv(sig, &in->t2, sizeof in->t2); sig = assets__fnv(sig, &in->w2, sizeof in->w2); sig = assets__fnv(sig, &in->loop2, 1); }
    if (in->morphs) sig = assets__fnv(sig, in->morphs, sizeof(float) * (size_t)A->nmorphs);
    if (!P->v || P->nv != e->data.nv || P->version != e->version || P->sig != sig) {
        if (P->nv != e->data.nv) { free(P->v); P->v = malloc(sizeof *P->v * (size_t)e->data.nv); P->nv = e->data.nv; }
        mesh_pose(&e->data, in, P->v, NULL);
        for (int k = 0; k < 3; k++) { P->lo[k] = 1e30f; P->hi[k] = -1e30f; }
        for (int i = 0; i < P->nv; i++) for (int k = 0; k < 3; k++) { float x = P->v[i].p[k]; if (x < P->lo[k]) P->lo[k] = x; if (x > P->hi[k]) P->hi[k] = x; }
        P->mesh = a->rd->mesh(a->rd, P->mesh, P->v, P->nv, e->data.i, e->data.ni);
        P->version = e->version; P->sig = sig;
    }
    if (!P->mesh.id) return true;         // (its upload failed: the rest pose)
    out->mesh = P->mesh;
    out->v = P->v;
    memcpy(out->lo, P->lo, sizeof out->lo); memcpy(out->hi, P->hi, sizeof out->hi);
    return true;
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

int assets_poll(assets *a) {
    Uint64 now = SDL_GetTicks();
    if (!a || (a->polled && now - a->polled < 500)) return 0;
    a->polled = now ? now : 1;
    int changed = 0;
    for (int i = 0; i < a->n; i++) {
        entry *e = &a->e[i];
        if (e->memory) continue;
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

void assets_free(assets *a) {
    if (!a) return;
    font_forget(a);                       // (its fonts' pictures)
    for (int i = 0; i < a->n; i++) {
        if (a->e[i].image.id) a->rd->image_free(a->rd, a->e[i].image);
        if (a->e[i].mesh.id) a->rd->mesh_free(a->rd, a->e[i].mesh);
        if (a->e[i].shader.id) a->rd->shader_free(a->rd, a->e[i].shader);
        mesh_data_free(&a->e[i].data);
        if (a->e[i].map) { tmap_free(a->e[i].map); free(a->e[i].map); }
        free(a->e[i].frames);
    }
    free(a->e);
    for (int i = 0; i < a->nposes; i++) { if (a->poses[i].mesh.id) a->rd->mesh_free(a->rd, a->poses[i].mesh); free(a->poses[i].v); }
    free(a->poses);
    free(a->targets);
    free(a);
}
