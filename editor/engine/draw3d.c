// draw3d.c: camera3d nodes' pictures (see draw3d.h)
#include "draw3d.h"
#include "components.h"
#include "debug.h"
#include "draw2d.h"
#include "particles.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static float draw3d__num(const value *o, const char *k, float d) {
    const value *v = o ? value_get(o, k) : NULL;
    return v && v->kind == V_NUM ? (float)v->n : d;
}
static vec3 vec(const value *o, const char *k, vec3 d) {
    const value *v = o ? value_get(o, k) : NULL;
    if (!v || v->kind != V_LIST || v->count < 3) return d;
    float f[3];
    for (int i = 0; i < 3; i++) { if (v->items[i].kind != V_NUM) return d; f[i] = (float)v->items[i].n; }
    return v3(f[0], f[1], f[2]);
}
static void rgb(const value *o, const char *k, float out[4], const float d[4]) {   // [r, g, b(, a)] 0..255 or "#rrggbb"
    const value *v = o ? value_get(o, k) : NULL;
    memcpy(out, d, sizeof(float) * 4);
    if (v && v->kind == V_LIST && v->count >= 3)
        for (int i = 0; i < v->count && i < 4; i++) { if (v->items[i].kind == V_NUM) out[i] = (float)v->items[i].n / 255; }
    else if (v && v->kind == V_STR && v->s[0] == '#') {
        unsigned x[4] = { 0, 0, 0, 255 };
        if (sscanf(v->s + 1, "%2x%2x%2x%2x", &x[0], &x[1], &x[2], &x[3]) >= 3) for (int i = 0; i < 4; i++) out[i] = x[i] / 255.0f;
    }
}

bool draw3d_camera(world *w, node_h n, float gw, float gh, cam3d *c) {
    int k = world_kind(w, "camera3d", false);
    const value *o = k >= 0 ? world_get_value(w, n, k) : NULL;
    if (!o || o->kind != V_OBJ) return false;
    memset(c, 0, sizeof *c);
    c->w = draw3d__num(o, "w", gw); c->h = draw3d__num(o, "h", gh);
    if (c->w <= 0) c->w = gw;
    if (c->h <= 0) c->h = gh;
    c->eye = vec(o, "eye", v3(0, 3, 8)); c->at = vec(o, "at", v3(0, 0, 0)); c->up = vec(o, "up", v3(0, 1, 0));
    float fov = draw3d__num(o, "fov", 60), nearp = draw3d__num(o, "near", 0.1f), farp = draw3d__num(o, "far", 500);
    if (nearp <= 0) nearp = 0.1f;
    if (farp <= nearp) farp = nearp * 1000;
    c->view = m4_look_at(c->eye, c->at, c->up);
    c->proj = m4_perspective(fov, c->w / c->h, nearp, farp);
    c->vp = m4_mul(c->proj, c->view);
    static const float clear[4] = { 0.13f, 0.15f, 0.2f, 1 }, amb[4] = { 0.35f, 0.37f, 0.42f, 1 }, white[4] = { 1, 1, 1, 1 };
    float a[4], s[4];
    rgb(o, "clear", c->clear, clear);
    rgb(o, "ambient", a, amb);
    memcpy(c->ambient, a, sizeof c->ambient);
    const value *sun = value_get(o, "sun");
    vec3 d = v3_norm(vec(sun, "dir", v3(-0.4f, -1, -0.5f)));
    c->sun_dir[0] = d.x; c->sun_dir[1] = d.y; c->sun_dir[2] = d.z;
    rgb(sun, "color", s, white);
    memcpy(c->sun_rgb, s, sizeof c->sun_rgb);
    const value *sh = value_get(o, "shadows");
    c->shadows = sh && (sh->kind == V_OBJ || (sh->kind == V_BOOL && sh->b));
    c->shadow_res = (int)draw3d__num(sh && sh->kind == V_OBJ ? sh : NULL, "size", 1024);
    c->shadow_res = c->shadow_res < 64 ? 64 : c->shadow_res > 4096 ? 4096 : c->shadow_res;
    c->shadow_area = draw3d__num(sh && sh->kind == V_OBJ ? sh : NULL, "area", 20);
    return true;
}

void draw3d_look(cam3d *c, const float eye[3], const float at[3]) {
    c->eye = v3(eye[0], eye[1], eye[2]);
    c->at = v3(at[0], at[1], at[2]);
    c->up = v3(0, 1, 0);
    c->view = m4_look_at(c->eye, c->at, c->up);
    c->vp = m4_mul(c->proj, c->view);
}

// ---- the subtree -----------------------------------------------------------------------------------------

static mat4 local3(const c_transform3d *t) {
    if (!t) return m4_identity();
    return m4_trs(v3(t->x, t->y, t->z), v3(t->rx, t->ry, t->rz), v3(t->s * t->sx, t->s * t->sy, t->s * t->sz));
}

typedef struct walk3 {
    world *w; kinds k; assets *a;
    rd_item3 *items; int n, cap;
    node_h selected;
    uint8_t blend; rd_shader shader; float params[8];   // (inherited down the tree, as draw2d's)
    // culling: what the camera sees, and (with shadows) what the sun's box holds; culled: how many left out
    bool cull, shadows;
    mat4 vp, lvp;
    int culled;
    // picking
    bool picking; vec3 ro, rd; float best; node_h hit;
    // the camera: where, its axes (particles face it); levels of detail (/config's lod)
    vec3 eye, right, up, back;
    const cam3d *cam;                     // (impostors' pictures: lit by its sun)
    int baked;                            // (impostors' pictures made this frame: a few a frame)
    bool lod; float lod_d[4]; int lod_n; float lod_cull; bool lod_debug;
} walk3;

// a mesh's box, where m puts it, through vp: any part of it inside the clip volume? (false: all its corners are
// beyond one of the planes; a box crossing a corner of the frustum counts as seen)
static bool seen(mat4 m, const asset_mesh *am, mat4 vp) {
    mat4 c = m4_mul(vp, m);
    int out[6] = { 0 };
    for (int k = 0; k < 8; k++) {
        float p[3] = { k & 1 ? am->hi[0] : am->lo[0], k & 2 ? am->hi[1] : am->lo[1], k & 4 ? am->hi[2] : am->lo[2] }, q[4];
        for (int r = 0; r < 4; r++) q[r] = c.m[r] * p[0] + c.m[4 + r] * p[1] + c.m[8 + r] * p[2] + c.m[12 + r];
        out[0] += q[0] < -q[3]; out[1] += q[0] > q[3];
        out[2] += q[1] < -q[3]; out[3] += q[1] > q[3];
        out[4] += q[2] < 0;     out[5] += q[2] > q[3];   // (depth 0..1)
    }
    for (int i = 0; i < 6; i++) if (out[i] == 8) return false;
    return true;
}

static rd_item3 *draw3d__add(walk3 *wk) {
    if (wk->n == wk->cap) { wk->cap = wk->cap ? wk->cap * 2 : 64; wk->items = realloc(wk->items, sizeof *wk->items * wk->cap); }
    return &wk->items[wk->n++];
}

// a ray against a mesh's triangles in its space (Möller-Trumbore, both sides). -> the distance along it (the
// ray's own length: rd isn't normalised, so t is in the caller's units), or -1
static float ray_mesh(vec3 o, vec3 d, const asset_mesh *m) {
    float best = -1;
    // its bounds first (slab test)
    float t0 = -1e30f, t1 = 1e30f, ov[3] = { o.x, o.y, o.z }, dv[3] = { d.x, d.y, d.z };
    for (int k = 0; k < 3; k++) {
        if (fabsf(dv[k]) < 1e-12f) { if (ov[k] < m->lo[k] || ov[k] > m->hi[k]) return -1; continue; }
        float a = (m->lo[k] - ov[k]) / dv[k], b = (m->hi[k] - ov[k]) / dv[k];
        if (a > b) { float x = a; a = b; b = x; }
        t0 = fmaxf(t0, a); t1 = fminf(t1, b);
    }
    if (t0 > t1 || t1 < 0) return -1;
    for (int k = 0; k + 2 < m->ni; k += 3) {
        const float *p0 = m->v[m->i[k]].p, *p1 = m->v[m->i[k + 1]].p, *p2 = m->v[m->i[k + 2]].p;
        vec3 a = v3(p0[0], p0[1], p0[2]), e1 = v3_sub(v3(p1[0], p1[1], p1[2]), a), e2 = v3_sub(v3(p2[0], p2[1], p2[2]), a);
        vec3 p = v3_cross(d, e2);
        float det = v3_dot(e1, p);
        if (fabsf(det) < 1e-12f) continue;
        vec3 s = v3_sub(o, a);
        float u = v3_dot(s, p) / det;
        if (u < 0 || u > 1) continue;
        vec3 q = v3_cross(s, e1);
        float v = v3_dot(d, q) / det;
        if (v < 0 || u + v > 1) continue;
        float t = v3_dot(e2, q) / det;
        if (t > 0 && (best < 0 || t < best)) best = t;
    }
    return best;
}

// a node's `blend` and `material` (as in 2D, its subtree's too): material.shader a 3D material's .frag
static void material3(walk3 *wk, node_h n) {
    world *w = wk->w;
    int kb = world_kind(w, "blend", false), km = world_kind(w, "material", false);
    int b = kb >= 0 ? draw2d_blend_of(world_get_value(w, n, kb)) : -1;
    if (b >= 0) wk->blend = (uint8_t)b;
    const value *v = km >= 0 ? world_get_value(w, n, km) : NULL;
    if (!v) return;
    const value *sh = value_get(v, "shader"), *ps = value_get(v, "params");
    wk->shader = (rd_shader){ 0 };
    if (sh && sh->kind == V_STR && *sh->s) assets_shader3(wk->a, sh->s, &wk->shader);
    memset(wk->params, 0, sizeof wk->params);
    for (int i = 0; ps && ps->kind == V_LIST && i < ps->count && i < 8; i++) if (ps->items[i].kind == V_NUM) wk->params[i] = (float)ps->items[i].n;
}

// a mesh node's mesh: posed by its `animator` ({ clip: "Run" (or its number, from 1), t: seconds, loop: true,
// blend: { clip, t, w, loop } (a second clip over it, w 0..1), morphs: { mouthO: 1 } (blend shapes by name) })
static int clip_of(const mesh_data *md, const value *c) {
    if (!c) return -1;
    if (c->kind == V_STR) return mesh_clip_index(md, c->s);
    if (c->kind == V_NUM && md->anim && c->n >= 1 && c->n <= md->anim->nclips) return (int)c->n - 1;
    return -1;
}
bool draw3d_pose_of(world *w, node_h n, const mesh_data *md, mesh_pose_in *in, float morphs[256]) {
    int ka = world_kind(w, "animator", false);
    const value *an = ka >= 0 ? world_get_value(w, n, ka) : NULL;
    if (!md || !md->anim || !an || an->kind != V_OBJ) return false;
    const value *t = value_get(an, "t"), *lp = value_get(an, "loop"), *bl = value_get(an, "blend"), *mo = value_get(an, "morphs");
    *in = (mesh_pose_in){ .clip = clip_of(md, value_get(an, "clip")), .t = t && t->kind == V_NUM ? (float)t->n : 0, .loop = !(lp && lp->kind == V_BOOL && !lp->b), .clip2 = -1 };
    if (bl && bl->kind == V_OBJ) {
        const value *t2 = value_get(bl, "t"), *w2 = value_get(bl, "w"), *l2 = value_get(bl, "loop");
        in->clip2 = clip_of(md, value_get(bl, "clip"));
        in->t2 = t2 && t2->kind == V_NUM ? (float)t2->n : 0;
        in->w2 = w2 && w2->kind == V_NUM ? (float)w2->n : 0;
        in->loop2 = !(l2 && l2->kind == V_BOOL && !l2->b);
    }
    if (mo && mo->kind == V_OBJ && md->anim->nmorphs) {
        for (int k = 0; k < 256; k++) morphs[k] = NAN;
        for (int i = 0; i < mo->count; i++) {
            int k = mesh_morph_index(md, mo->keys[i]);
            if (k >= 0 && k < 256 && mo->items[i].kind == V_NUM) morphs[k] = (float)mo->items[i].n;
        }
        in->morphs = morphs;
    }
    return true;
}
bool draw3d_node_mesh(assets *a, world *w, node_h n, const char *name, asset_mesh *out) {
    int ka = world_kind(w, "animator", false);
    const mesh_data *md = ka >= 0 && world_get_value(w, n, ka) ? assets_mesh_data(a, name) : NULL;
    mesh_pose_in in;
    float ms[256];
    if (!draw3d_pose_of(w, n, md, &in, ms)) return assets_mesh(a, name, out);
    return assets_posed(a, (uint64_t)n.idx << 32 | n.gen, name, &in, out);
}

// a node's landscape3d or foliage3d (Replay's): "hills.landscape", { value: "hills.landscape" } or [ "hills.landscape" ] -> the mesh's
// name ("/assets/hills.landscape": a file's, made into a mesh by meshes.c). false: neither
static bool draw3d__file_value(world *w, node_h n, char *out, size_t cap) {
    static const char *const kinds[2] = { "landscape3d", "foliage3d" };
    for (int i = 0; i < 2; i++) {
        int k = world_kind(w, kinds[i], false);
        const value *v = k >= 0 ? world_get_value(w, n, k) : NULL;
        if (!v) continue;
        if (v->kind == V_OBJ) v = value_get(v, "value");
        else if (v->kind == V_LIST) v = v->count ? &v->items[0] : NULL;
        if (!v || v->kind != V_STR || !v->s[0]) continue;
        const char *name = v->s;
        bool file = name[0] == '/' || !strncmp(name, "file:", 5);
        SDL_snprintf(out, cap, file ? "%s" : "/assets/%s", name);
        return true;
    }
    return false;
}


// ---- levels of detail (Replay's docs/3D.md §31): /config's `lod` = { distances: [6, 14, 28], cull: 60, debug: false }
// (false or none: off). A mesh's level: how many distances its node is past, from the camera's eye; past cull, not
// drawn. Level k: a simpler copy (vertex clustering: a grid of 48 / 24 / 12 / 6 cells along its longest side, apart by
// 1/16th of the texture, so a seam's sides stay apart), its clusters found once on the mesh at rest (an animated one's
// posed copy: the same clusters, its positions averaged anew). debug: tinted white, green, yellow, orange
typedef struct lod_slot { uint64_t key; int level, nv_base; int *map; uint32_t *idx; int nc, ni; rd_mesh mesh; uint64_t sig; Uint64 used; } lod_slot;
static lod_slot lods[96];
static uint64_t lod__fnv(uint64_t h, const void *p, size_t n) { const uint8_t *b = p; for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 1099511628211ull; return h; }
static void lod__cluster(const rd_vtx3 *v, int nv, const uint32_t *ix, int ni, int level, lod_slot *L) {
    float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
    for (int i = 0; i < nv; i++) for (int k = 0; k < 3; k++) { lo[k] = fminf(lo[k], v[i].p[k]); hi[k] = fmaxf(hi[k], v[i].p[k]); }
    float side = fmaxf(hi[0] - lo[0], fmaxf(hi[1] - lo[1], hi[2] - lo[2]));
    static const int cells[5] = { 0, 48, 24, 12, 6 };
    float cs = side / (float)cells[level < 1 ? 1 : level > 4 ? 4 : level];
    if (cs <= 0) cs = 1;
    int cap = 1;
    while (cap < nv * 2) cap <<= 1;
    uint64_t *keys = malloc(sizeof *keys * (size_t)cap);
    int *ids = malloc(sizeof *ids * (size_t)cap);
    for (int i = 0; i < cap; i++) keys[i] = ~0ull;
    L->map = realloc(L->map, sizeof(int) * (size_t)nv);
    L->nc = 0;
    for (int i = 0; i < nv; i++) {
        uint64_t gx = (uint64_t)((v[i].p[0] - lo[0]) / cs), gy = (uint64_t)((v[i].p[1] - lo[1]) / cs), gz = (uint64_t)((v[i].p[2] - lo[2]) / cs);
        uint64_t gu = (uint64_t)(int)floorf(v[i].uv[0] * 16) & 0xFF, gv = (uint64_t)(int)floorf(v[i].uv[1] * 16) & 0xFF;
        uint64_t key = (gx & 0xFFF) | (gy & 0xFFF) << 12 | (gz & 0xFFF) << 24 | gu << 36 | gv << 44;
        uint64_t h = (key * 0x9E3779B97F4A7C15ull) >> 20;
        int at = (int)(h & (uint64_t)(cap - 1));
        while (keys[at] != ~0ull && keys[at] != key) at = (at + 1) & (cap - 1);
        if (keys[at] == ~0ull) { keys[at] = key; ids[at] = L->nc++; }
        L->map[i] = ids[at];
    }
    free(keys); free(ids);
    L->idx = realloc(L->idx, sizeof(uint32_t) * (size_t)(ni > 0 ? ni : 1));
    L->ni = 0;
    for (int t = 0; t + 2 < ni; t += 3) {   // (collapsed triangles dropped)
        uint32_t a = (uint32_t)L->map[ix[t]], b = (uint32_t)L->map[ix[t + 1]], c = (uint32_t)L->map[ix[t + 2]];
        if (a == b || b == c || a == c) continue;
        L->idx[L->ni++] = a; L->idx[L->ni++] = b; L->idx[L->ni++] = c;
    }
    L->nv_base = nv;
}
// the simpler copy of am at level k (name: the mesh's, to find its rest pose's clusters). false: none (the mesh itself)
static bool lod_mesh(walk3 *wk, const char *name, const asset_mesh *am, int level, rd_mesh *out) {
    if (level <= 0 || !am->v || !am->i || am->nv < 64) return false;
    uint64_t key = lod__fnv(lod__fnv(1469598103934665603ull, &am->mesh.id, sizeof am->mesh.id), &level, sizeof level);
    uint64_t sig = lod__fnv(1469598103934665603ull, &am->nv, sizeof am->nv);   // (its contents: a posed copy's change each pose)
    for (int i = 0; i < am->nv; i += am->nv / 16 + 1) sig = lod__fnv(sig, am->v[i].p, sizeof am->v[i].p);
    Uint64 now = SDL_GetTicks();
    lod_slot *L = NULL, *old = &lods[0];
    for (int i = 0; i < 96; i++) { if (lods[i].key == key && lods[i].mesh.id) { L = &lods[i]; break; } if (lods[i].used < old->used) old = &lods[i]; }
    rd_backend *rd = assets_rd(wk->a);
    if (!L) {
        L = old;
        if (L->mesh.id) rd->mesh_free(rd, L->mesh);
        L->mesh = (rd_mesh){ 0 }; L->sig = 0; L->key = key; L->level = level;
        asset_mesh base;                  // (the clusters: the mesh at rest, if it's the same mesh posed; else this one)
        if (assets_mesh(wk->a, name, &base) && base.nv == am->nv && base.v && base.i) lod__cluster(base.v, base.nv, base.i, base.ni, level, L);
        else lod__cluster(am->v, am->nv, am->i, am->ni, level, L);
    }
    L->used = now;
    if (L->ni < 3 || L->nc >= am->nv) return false;   // (no simpler)
    if (!L->mesh.id || L->sig != sig) {   // its positions and normals averaged, uv and colour the first's
        static rd_vtx3 *cv; static int *cn; static int ccap;
        if (L->nc > ccap) { ccap = L->nc * 2; cv = realloc(cv, sizeof *cv * (size_t)ccap); cn = realloc(cn, sizeof *cn * (size_t)ccap); }
        memset(cn, 0, sizeof *cn * (size_t)L->nc);
        for (int i = 0; i < am->nv; i++) {
            int c = L->map[i];
            if (!cn[c]++) { cv[c] = am->v[i]; continue; }
            for (int k = 0; k < 3; k++) { cv[c].p[k] += am->v[i].p[k]; cv[c].n[k] += am->v[i].n[k]; }
        }
        for (int c = 0; c < L->nc; c++) {
            float k = cn[c] ? 1.0f / cn[c] : 1;
            for (int j = 0; j < 3; j++) cv[c].p[j] *= k;
            float nl = sqrtf(cv[c].n[0] * cv[c].n[0] + cv[c].n[1] * cv[c].n[1] + cv[c].n[2] * cv[c].n[2]);
            if (nl > 0) for (int j = 0; j < 3; j++) cv[c].n[j] /= nl;
        }
        L->mesh = rd->mesh(rd, L->mesh, cv, L->nc, L->idx, L->ni);
        L->sig = sig;
    }
    *out = L->mesh;
    return L->mesh.id != 0;
}
// the levels last drawn (rp_lod): a node's, by its handle
static struct { const world *w; uint32_t idx, gen; int level; } lod_seen[1024];
static void lod_note(const world *w, node_h n, int level) {
    uint32_t h = (n.idx * 2654435761u) & 1023;
    for (int k = 0; k < 8; k++) {
        uint32_t i = (h + (uint32_t)k) & 1023;
        if (!lod_seen[i].w || (lod_seen[i].w == w && lod_seen[i].idx == n.idx && lod_seen[i].gen == n.gen) || k == 7) {
            lod_seen[i].w = w; lod_seen[i].idx = n.idx; lod_seen[i].gen = n.gen; lod_seen[i].level = level; return;
        }
    }
}
int draw3d_lod_of(const world *w, node_h n) {
    uint32_t h = (n.idx * 2654435761u) & 1023;
    for (int k = 0; k < 8; k++) { uint32_t i = (h + (uint32_t)k) & 1023; if (lod_seen[i].w == w && lod_seen[i].idx == n.idx && lod_seen[i].gen == n.gen) return lod_seen[i].level; }
    return 0;
}

// ---- particles in 3D (Replay's particles3d): { value: "fire.pfx", seed, scale: 0.01 (its px as m), and any of the
// effect's fields over it }: quads facing the camera (a soft disc each, or squares), the effect's colours and blend,
// unlit; an emitter a node, stepped by the wall clock (visual only), its particles where they were made (a trail)
typedef struct emitter3 { const world *w; node_h n; fx e; char name[200]; fx_def def; Uint64 last, seen; } emitter3;
static emitter3 *em3s;
static int nem3;
static emitter3 *emitter3_of(const world *w, node_h n, const char *name, const fx_def *d, uint32_t seed) {
    Uint64 now = SDL_GetTicksNS();
    for (int i = 0; i < nem3; i++) {
        emitter3 *em = &em3s[i];
        if (em->w == w && em->n.idx == n.idx && em->n.gen == n.gen) {
            if (strcmp(em->name, name)) { SDL_strlcpy(em->name, name, sizeof em->name); fx_free(&em->e); fx_init(&em->e, d, seed); em->def = *d; }
            else if (memcmp(&em->def, d, sizeof *d)) { em->def = *d; fx_set(&em->e, d); }
            em->seen = now;
            return em;
        }
    }
    for (int i = 0; i < nem3;) { if (now - em3s[i].seen > (Uint64)1000000000) { fx_free(&em3s[i].e); em3s[i] = em3s[--nem3]; } else i++; }
    em3s = realloc(em3s, sizeof *em3s * (size_t)(nem3 + 1));
    emitter3 *em = &em3s[nem3++];
    memset(em, 0, sizeof *em);
    em->w = w; em->n = n; em->def = *d;
    SDL_strlcpy(em->name, name, sizeof em->name);
    fx_init(&em->e, d, seed);
    em->last = em->seen = now;
    return em;
}
static void particles3(walk3 *wk, node_h n, mat4 m, const value *v) {
    const value *nv = v->kind == V_STR ? v : v->kind == V_OBJ ? value_get(v, "value") : v->kind == V_LIST && v->count ? &v->items[0] : NULL;
    if (!nv || nv->kind != V_STR || wk->picking) return;
    fx_def d;
    if (!assets_fx(wk->a, nv->s, &d)) return;
    if (v->kind == V_OBJ) { fx_apply(&d, v); fx_check(&d); }
    float scale = v->kind == V_OBJ ? draw3d__num(v, "scale", 0.01f) : 0.01f;
    uint32_t seed = v->kind == V_OBJ ? (uint32_t)draw3d__num(v, "seed", (float)n.idx) : n.idx;
    emitter3 *em = emitter3_of(wk->w, n, nv->s, &d, seed);
    Uint64 now = SDL_GetTicksNS();
    float dt = (float)((now - em->last) / 1e9);
    em->last = now;
    vec3 P = v3(m.m[12], m.m[13], m.m[14]);   // (the emitter: the node's place on the camera's plane, in the effect's px)
    em->e.x = v3_dot(P, wk->right) / scale; em->e.y = -v3_dot(P, wk->up) / scale;
    fx_step(&em->e, dt > 0.1f ? 0.1f : dt);
    float depth = v3_dot(P, wk->back);
    static bool soft_made;
    if (!soft_made) {                     // (a soft disc, 32 px: the particles' look)
        static uint8_t px[32 * 32 * 4];
        for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) {
            float dx = (x + 0.5f) / 16 - 1, dy = (y + 0.5f) / 16 - 1, r = sqrtf(dx * dx + dy * dy), a = r >= 1 ? 0 : (1 - r) * (1 - r) * 1.6f;
            uint8_t *q = px + (y * 32 + x) * 4;
            q[0] = q[1] = q[2] = 255; q[3] = (uint8_t)(a > 1 ? 255 : a * 255);
        }
        assets_put(wk->a, "/.engine/soft_disc", 32, 32, px);
        soft_made = true;
    }
    asset_pic soft;
    bool has_soft = !d.square && assets_get(wk->a, "/.engine/soft_disc", "", &soft);
    asset_mesh quad;
    if (!assets_mesh(wk->a, "plane", &quad)) return;
    for (int i = 0; i < em->e.n; i++) {
        fx_look_t l;
        fx_look(&em->e, i, &l);
        float s = l.size * scale;
        if (s <= 0.0005f || !l.rgba[3]) continue;
        vec3 p = v3_add(v3_add(v3_scale(wk->right, l.x * scale), v3_scale(wk->up, -l.y * scale)), v3_scale(wk->back, depth));
        float c = cosf(l.rot), sn = sinf(l.rot);
        vec3 ax = v3_add(v3_scale(wk->right, c), v3_scale(wk->up, sn)), ay = v3_add(v3_scale(wk->up, c), v3_scale(wk->right, -sn));
        mat4 pm = m4_identity();
        pm.m[0] = ax.x * s; pm.m[1] = ax.y * s; pm.m[2] = ax.z * s;
        pm.m[4] = wk->back.x; pm.m[5] = wk->back.y; pm.m[6] = wk->back.z;
        pm.m[8] = -ay.x * s; pm.m[9] = -ay.y * s; pm.m[10] = -ay.z * s;
        pm.m[12] = p.x; pm.m[13] = p.y; pm.m[14] = p.z;
        rd_item3 *it = draw3d__add(wk);
        *it = (rd_item3){ .mesh = quad.mesh, .rgba = { l.rgba[0], l.rgba[1], l.rgba[2], l.rgba[3] }, .unlit = true, .smooth = true,
                          .blend = d.blend == FX_ADD ? RD_BLEND_ADD : RD_BLEND_SOFT, .image = has_soft ? soft.image : (rd_image){ 0 } };
        memcpy(it->model, pm.m, 64);
    }
}


// ---- impostors (Replay's docs/3D.md §35): a node's `impostor` = { from: 40, axes: "y" | "xy", views: 8, cell: 128,
// debug: false }: past `from` m its mesh is a quad facing the camera, a picture of the mesh taken once from the view
// nearest the camera's direction (axes "y": views round it; "xy": round it and over it, a fly camera looks down on
// them too). The pictures: the mesh at rest, lit by the camera's sun, a few made a frame (the mesh meanwhile)
typedef struct imp_pic { uint64_t key; rd_target t; bool done; } imp_pic;
static imp_pic imps[1024];
static int imp_views(const char *axes, int views, vec3 *out) {   // the directions (mesh space, to the eye) -> how many
    int n = 0;
    views = views < 4 ? 4 : views > 64 ? 64 : views;
    if (axes && !strcmp(axes, "xy")) {    // (rings: level, 35 degrees up, 65 up; and straight down)
        int r0 = views / 2, r1 = views / 3, r2 = views - r0 - r1 - 1;
        if (r2 < 1) r2 = 1;
        float el[3] = { 0.05f, 0.61f, 1.13f };
        int rc[3] = { r0, r1, r2 };
        for (int r = 0; r < 3; r++) for (int i = 0; i < rc[r] && n < views - 1; i++) {
            float a = 6.2831853f * (i + 0.5f * r) / rc[r];
            out[n++] = v3(sinf(a) * cosf(el[r]), sinf(el[r]), cosf(a) * cosf(el[r]));
        }
        out[n++] = v3(0, 1, 0.001f);
    } else for (int i = 0; i < views; i++) { float a = 6.2831853f * i / views; out[n++] = v3(sinf(a), 0.05f, cosf(a)); }
    return n;
}
// a picture of mesh am from direction d (mesh space): its target, made now if it may be. false: not yet
static bool imp_picture(walk3 *wk, const char *name, const asset_mesh *am, rd_image tex, const uint8_t rgba[4], vec3 d, int cell, int view, rd_image *out) {
    uint64_t key = 1469598103934665603ull;
    for (const char *c = name; *c; c++) key = (key ^ (uint8_t)*c) * 1099511628211ull;
    key = lod__fnv(key, &tex.id, sizeof tex.id); key = lod__fnv(key, rgba, 4); key = lod__fnv(key, &d, sizeof d); key = lod__fnv(key, &cell, sizeof cell);
    uint32_t h = (uint32_t)(key % 1024);
    imp_pic *P = NULL;
    for (int k = 0; k < 16; k++) { imp_pic *q = &imps[(h + k) % 1024]; if (q->key == key || !q->key) { P = q; break; } }
    if (!P) return false;
    if (P->key == key && P->done) { *out = RD_TARGET_IMAGE(P->t); return true; }
    if (wk->baked >= 24) return false;    // (the rest next frame)
    wk->baked++;
    rd_backend *rd = assets_rd(wk->a);
    P->key = key;
    P->t = assets_target(wk->a, key ^ 0x51ED270B27u, cell, cell);
    if (!P->t.id) return false;
    vec3 lo = v3(am->lo[0], am->lo[1], am->lo[2]), hi = v3(am->hi[0], am->hi[1], am->hi[2]);
    vec3 c = v3_scale(v3_add(lo, hi), 0.5f);
    float r = v3_len(v3_sub(hi, lo)) * 0.5f;
    if (r <= 0) r = 1;
    vec3 eye = v3_add(c, v3_scale(v3_norm(d), r * 2)), up = fabsf(v3_norm(d).y) > 0.98f ? v3(0, 0, -1) : v3(0, 1, 0);
    mat4 vp = m4_mul(m4_ortho(2 * r, 2 * r, 0.01f, 4 * r), m4_look_at(eye, c, up));
    rd_item3 it = { .mesh = am->mesh, .rgba = { rgba[0], rgba[1], rgba[2], 255 }, .image = tex, .smooth = true };
    memcpy(it.model, m4_identity().m, 64);
    rd_pass3 p = { .target = P->t, .items = &it, .count = 1 };
    memcpy(p.view_proj, vp.m, 64);
    if (wk->cam) { memcpy(p.sun_dir, wk->cam->sun_dir, sizeof p.sun_dir); memcpy(p.sun_rgb, wk->cam->sun_rgb, sizeof p.sun_rgb); memcpy(p.ambient_rgb, wk->cam->ambient, sizeof p.ambient_rgb); }
    else { p.sun_dir[1] = -1; p.sun_rgb[0] = p.sun_rgb[1] = p.sun_rgb[2] = 1; p.ambient_rgb[0] = p.ambient_rgb[1] = p.ambient_rgb[2] = 0.4f; }
    p.eye[0] = eye.x; p.eye[1] = eye.y; p.eye[2] = eye.z;
    rd->pass3(rd, &p);                    // (clear: nothing, see-through)
    P->done = true;
    (void)view;
    *out = RD_TARGET_IMAGE(P->t);
    return true;
}
// the node's impostor if it's far enough: a quad item (true), else false (its mesh drawn)
static bool impostor(walk3 *wk, node_h n, mat4 m, const char *mname, const c_mesh *me, const asset_mesh *posed, rd_image tex) {
    int ki = world_kind(wk->w, "impostor", false);
    const value *iv = ki >= 0 ? world_get_value(wk->w, n, ki) : NULL;
    if (!iv || iv->kind != V_OBJ) return false;
    float from = draw3d__num(iv, "from", 40);
    asset_mesh am;                        // (the mesh at rest: an animated one's picture too)
    if (!assets_mesh(wk->a, mname, &am)) am = *posed;
    vec3 lo = v3(am.lo[0], am.lo[1], am.lo[2]), hi = v3(am.hi[0], am.hi[1], am.hi[2]);
    vec3 cl = v3_scale(v3_add(lo, hi), 0.5f), cw = m4_point(m, cl);
    float d = v3_len(v3_sub(cw, wk->eye));
    if (d <= from) return false;
    const value *ax = value_get(iv, "axes");
    vec3 dirs[64];
    int nd = imp_views(ax && ax->kind == V_STR ? ax->s : "y", (int)draw3d__num(iv, "views", 8), dirs);
    mat4 inv = m4_inverse(m);
    vec3 tl = v3_norm(m4_dir(inv, v3_sub(wk->eye, cw)));   // (the eye's direction, in the mesh's space)
    int best = 0; float bd = -2;
    for (int i = 0; i < nd; i++) { float k = v3_dot(v3_norm(dirs[i]), tl); if (k > bd) { bd = k; best = i; } }
    int cell = (int)draw3d__num(iv, "cell", 128);
    cell = cell < 32 ? 32 : cell > 512 ? 512 : cell;
    rd_image pic;
    if (!imp_picture(wk, mname, &am, tex, me->color, dirs[best], cell, best, &pic)) return false;
    asset_mesh quad;
    if (!assets_mesh(wk->a, "plane", &quad)) return false;
    float sc = v3_len(v3(m.m[0], m.m[1], m.m[2])), size = v3_len(v3_sub(hi, lo)) * sc;
    vec3 right = wk->right, up = wk->up, back = wk->back;
    if (!(ax && ax->kind == V_STR && !strcmp(ax->s, "xy"))) {   // ("y": upright, turned to the eye only round y)
        vec3 to = v3_sub(wk->eye, cw);
        to.y = 0;
        back = v3_norm(to);
        if (v3_len(to) < 1e-4f) back = wk->back;
        up = v3(0, 1, 0); right = v3_norm(v3_cross(up, back));
    }
    mat4 pm = m4_identity();
    pm.m[0] = right.x * size; pm.m[1] = right.y * size; pm.m[2] = right.z * size;
    pm.m[4] = back.x; pm.m[5] = back.y; pm.m[6] = back.z;
    pm.m[8] = -up.x * size; pm.m[9] = -up.y * size; pm.m[10] = -up.z * size;
    pm.m[12] = cw.x; pm.m[13] = cw.y; pm.m[14] = cw.z;
    const value *dbg = value_get(iv, "debug");
    bool red = dbg && dbg->kind == V_BOOL && dbg->b;
    rd_item3 *it = draw3d__add(wk);
    *it = (rd_item3){ .mesh = quad.mesh, .rgba = { 255, (uint8_t)(red ? 120 : 255), (uint8_t)(red ? 120 : 255), 255 }, .unlit = true, .smooth = true, .image = pic };
    memcpy(it->model, pm.m, 64);
    return true;
}

static rd_image draw3d__tex(walk3 *wk, const char *tex) { asset_pic pic; return assets_get(wk->a, tex, NULL, &pic) ? pic.image : (rd_image){ 0 }; }
static void visit3_node(walk3 *wk, node_h n, mat4 parent);
static void visit3(walk3 *wk, node_h n, mat4 parent) {
    uint8_t b = wk->blend;
    rd_shader sh = wk->shader;
    float ps[8];
    memcpy(ps, wk->params, sizeof ps);
    if (!wk->picking) material3(wk, n);
    visit3_node(wk, n, parent);
    wk->blend = b; wk->shader = sh;
    memcpy(wk->params, ps, sizeof ps);
}
static void visit3_node(walk3 *wk, node_h n, mat4 parent) {
    world *w = wk->w;
    const c_hidden *hid = world_get(w, n, wk->k.hidden);
    if (hid && hid->on) return;
    mat4 m = m4_mul(parent, local3(world_get(w, n, wk->k.transform3d)));
    const c_mesh *me = wk->k.mesh >= 0 ? world_get(w, n, wk->k.mesh) : NULL;
    const char *mname = me ? world_str(w, me->value) : NULL;
    c_mesh as_mesh;                       // (landscape3d, foliage3d: Replay's, a .landscape's or a .foliage's mesh: meshes.c)
    char lname[300];
    if (!me && draw3d__file_value(w, n, lname, sizeof lname)) {
        as_mesh = (c_mesh){ 0, { 255, 255, 255, 255 }, 0, false, false };
        me = &as_mesh; mname = lname;
    }
    int kp3 = wk->picking ? -1 : world_kind(w, "particles3d", false);
    const value *p3 = kp3 >= 0 ? world_get_value(w, n, kp3) : NULL;
    if (p3) particles3(wk, n, m, p3);
    int level = 0;                        // (levels of detail: how far from the eye)
    if (wk->lod && me && !wk->picking) {
        float d = v3_len(v3_sub(v3(m.m[12], m.m[13], m.m[14]), wk->eye));
        if (wk->lod_cull > 0 && d > wk->lod_cull) { lod_note(w, n, wk->lod_n + 1); goto children; }
        while (level < wk->lod_n && d > wk->lod_d[level]) level++;
        lod_note(w, n, level);
    }
    asset_mesh am;
    if (me && draw3d_node_mesh(wk->a, w, n, mname, &am)) {
        if (wk->picking) {
            mat4 inv = m4_inverse(m);           // the ray in the mesh's space: t stays the world ray's parameter
            vec3 o = m4_point(inv, wk->ro), d = m4_dir(inv, wk->rd);
            float t = ray_mesh(o, d, &am);
            if (t >= 0 && t < wk->best) { wk->best = t; wk->hit = n; }
        } else if (wk->cull && !seen(m, &am, wk->vp) && (!wk->shadows || !seen(m, &am, wk->lvp))) {
            wk->culled++;                 // (out of sight, and casting no shadow into it)
        } else if (impostor(wk, n, m, mname, me, &am, *world_str(w, me->texture) ? draw3d__tex(wk, world_str(w, me->texture)) : am.image)) {
            ;                             // (far: a picture)
        } else {
            rd_item3 *it = draw3d__add(wk);
            *it = (rd_item3){ .mesh = am.mesh, .rgba = { me->color[0], me->color[1], me->color[2], me->color[3] }, .wire = me->wire, .unlit = me->unlit, .smooth = true,
                              .blend = wk->blend, .shader = wk->shader };
            memcpy(it->params, wk->params, sizeof it->params);
            memcpy(it->model, m.m, 64);
            rd_mesh lm;
            if (level > 0 && lod_mesh(wk, mname, &am, level, &lm)) it->mesh = lm;
            if (wk->lod && wk->lod_debug && am.nv >= 64) {   // (what has levels: not a plane, a cube)   // (white, green, yellow, orange)
                static const uint8_t tint[4][3] = { { 255, 255, 255 }, { 120, 255, 120 }, { 255, 240, 90 }, { 255, 150, 60 } };
                for (int k = 0; k < 3; k++) it->rgba[k] = (uint8_t)(it->rgba[k] * tint[level > 3 ? 3 : level][k] / 255);
            }
            size_t ml = mname ? strlen(mname) : 0;   // (a .foliage's mesh: it sways and fades, its uv says how: meshes.c)
            it->foliage = ml > 8 && !SDL_strcasecmp(mname + ml - 8, ".foliage");
            const char *tex = world_str(w, me->texture);
            asset_pic pic;
            if (*tex && assets_get(wk->a, tex, NULL, &pic)) it->image = pic.image;
            else if (!*tex) it->image = am.image;   // (none named: the mesh's own, a glTF's)
            if (n.idx == wk->selected.idx && n.gen == wk->selected.gen) {   // selected: its bounds, boxed
                asset_mesh box;
                if (assets_mesh(wk->a, "cube", &box)) {
                    float pad = 0.02f;
                    vec3 lo = v3(am.lo[0], am.lo[1], am.lo[2]), hi = v3(am.hi[0], am.hi[1], am.hi[2]);
                    vec3 c = v3_scale(v3_add(lo, hi), 0.5f), sz = v3_add(v3_sub(hi, lo), v3(pad, pad, pad));
                    mat4 bm = m4_mul(m, m4_trs(c, v3(0, 0, 0), sz));
                    rd_item3 *b = draw3d__add(wk);
                    *b = (rd_item3){ .mesh = box.mesh, .rgba = { 255, 210, 64, 255 }, .wire = true, .unlit = true };
                    memcpy(b->model, bm.m, 64);
                }
            }
        }
    }
children:
    for (node_h ch = world_first(w, n); ch.idx; ch = world_next(w, ch)) visit3(wk, ch, m);
}

// the sun's view: an orthographic box `area` across round `at`, looking where its light goes
static mat4 light_vp(const cam3d *c) {
    vec3 d = v3(c->sun_dir[0], c->sun_dir[1], c->sun_dir[2]);
    float a = c->shadow_area > 0 ? c->shadow_area : 20;
    vec3 eye = v3_sub(c->at, v3_scale(d, a));
    vec3 up = fabsf(d.y) > 0.99f ? v3(0, 0, 1) : v3(0, 1, 0);
    return m4_mul(m4_ortho(a, a, 0.01f, a * 2.5f), m4_look_at(eye, c->at, up));
}

int draw3d_culled;                        // (the last camera's meshes left out: tests, stats)
float draw3d_time;                        // (materials' clock: draw2d sets it)

// the order items are drawn in: the opaque ones first, by mesh, image and fill (rd_sdl draws a run of those
// as one instanced draw), then the see-through ones in the tree's order (over what's behind them)
static const rd_item3 *sort_items;
static int item_order(const void *pa, const void *pb) {
    int a = *(const int *)pa, b = *(const int *)pb;
    const rd_item3 *x = &sort_items[a], *y = &sort_items[b];
    bool tx = x->rgba[3] < 255 || x->blend, ty = y->rgba[3] < 255 || y->blend;   // (see-through or blended: after)
    if (tx != ty) return tx ? 1 : -1;
    if (!tx) {
        if (x->mesh.id != y->mesh.id) return x->mesh.id < y->mesh.id ? -1 : 1;
        if (x->image.id != y->image.id) return x->image.id < y->image.id ? -1 : 1;
        if (x->shader.id != y->shader.id) return x->shader.id < y->shader.id ? -1 : 1;
        if (x->wire != y->wire) return x->wire ? 1 : -1;
        if (x->smooth != y->smooth) return x->smooth ? 1 : -1;
    }
    return a < b ? -1 : a > b;            // (stable: the tree's order)
}
static void draw3d__batch(walk3 *wk) {
    static int *idx;
    static rd_item3 *tmp;
    static int cap;
    if (wk->n < 2) return;
    if (wk->n > cap) { cap = wk->n * 2; idx = realloc(idx, sizeof *idx * cap); tmp = realloc(tmp, sizeof *tmp * cap); }
    for (int i = 0; i < wk->n; i++) idx[i] = i;
    sort_items = wk->items;
    qsort(idx, (size_t)wk->n, sizeof *idx, item_order);
    for (int i = 0; i < wk->n; i++) tmp[i] = wk->items[idx[i]];
    memcpy(wk->items, tmp, sizeof *tmp * (size_t)wk->n);
}

uint64_t draw3d_target_key(const world *w, node_h cam) {   // (the world in it: another world's camera, another picture)
    return ((uint64_t)cam.idx << 32 | cam.gen) ^ ((uint64_t)(uintptr_t)w * 0x9E3779B97F4A7C15ull);
}
static bool no_debug;                     // (draw3d_debug: previews draw none of the game's)
void draw3d_debug(bool on) { no_debug = !on; }
rd_image draw3d_render(assets *a, world *w, node_h cam, const cam3d *c, int pw, int ph, node_h selected) {
    rd_backend *rd = assets_rd(a);
    if (!rd || pw <= 0 || ph <= 0) return (rd_image){ 0 };
    rd_target t = assets_target(a, draw3d_target_key(w, cam), pw, ph);
    if (!t.id) return (rd_image){ 0 };
    static walk3 wk;                      // (its items kept between frames)
    wk.w = w; wk.k = components_kinds(w); wk.a = a; wk.n = 0; wk.selected = selected; wk.picking = false;
    mat4 l = light_vp(c);
    wk.cull = true; wk.shadows = c->shadows; wk.vp = c->vp; wk.lvp = l; wk.culled = 0;
    wk.blend = 0; wk.shader = (rd_shader){ 0 }; memset(wk.params, 0, sizeof wk.params);
    wk.eye = c->eye; wk.cam = c; wk.baked = 0;   // (the camera's axes: its view's rows)
    wk.right = v3(c->view.m[0], c->view.m[4], c->view.m[8]); wk.up = v3(c->view.m[1], c->view.m[5], c->view.m[9]); wk.back = v3(c->view.m[2], c->view.m[6], c->view.m[10]);
    {                                     // /config's lod
        int kl = world_kind(w, "lod", false);
        const value *lv = kl >= 0 ? world_get_value(w, world_at(w, "/config"), kl) : NULL;
        wk.lod = lv && lv->kind == V_OBJ;
        wk.lod_n = 0;
        const value *ds = wk.lod ? value_get(lv, "distances") : NULL;
        for (int i = 0; ds && ds->kind == V_LIST && i < ds->count && wk.lod_n < 4; i++) if (ds->items[i].kind == V_NUM) wk.lod_d[wk.lod_n++] = (float)ds->items[i].n;
        if (wk.lod && !ds) { wk.lod_d[0] = 15; wk.lod_d[1] = 40; wk.lod_d[2] = 90; wk.lod_n = 3; }
        wk.lod_cull = wk.lod ? draw3d__num(lv, "cull", 0) : 0;
        const value *dbg = wk.lod ? value_get(lv, "debug") : NULL;
        wk.lod_debug = dbg && dbg->kind == V_BOOL && dbg->b;
    }
    for (node_h ch = world_first(w, cam); ch.idx; ch = world_next(w, ch)) visit3(&wk, ch, m4_identity());
    draw3d__batch(&wk);
    rd_pass3 p = { .target = t, .shadows = c->shadows, .shadow_res = c->shadow_res, .shadow_bias = 0.0015f, .items = wk.items, .count = wk.n };
    memcpy(p.clear_rgba, c->clear, sizeof p.clear_rgba);
    memcpy(p.view_proj, c->vp.m, 64);
    memcpy(p.sun_dir, c->sun_dir, sizeof p.sun_dir);
    memcpy(p.sun_rgb, c->sun_rgb, sizeof p.sun_rgb);
    memcpy(p.ambient_rgb, c->ambient, sizeof p.ambient_rgb);
    memcpy(p.light_vp, l.m, 64);
    const debug_line *dl = NULL;               // the systems' 3D debug lines
    static rd_vtx3 *lv;
    static int lcap;
    int ndl = no_debug ? 0 : debug_lines(&dl), nl = 0;
    if (ndl * 2 > lcap) { lcap = ndl * 2; lv = realloc(lv, sizeof *lv * (size_t)lcap); }
    int nover = 0;
    for (int pass = 0; pass < 2; pass++)  // (the depth-tested ones, then those over everything: rd_pass3's last nlines_over)
        for (int i = 0; i < ndl; i++) {
            if (!dl[i].d3 || dl[i].over != (pass == 1)) continue;
            rd_vtx3 a = { { dl[i].a[0], dl[i].a[1], dl[i].a[2] }, { 0, 1, 0 }, { 0, 0 }, { dl[i].rgba[0], dl[i].rgba[1], dl[i].rgba[2], dl[i].rgba[3] } }, b = a;
            memcpy(b.p, dl[i].b, sizeof b.p);
            lv[nl * 2] = a; lv[nl * 2 + 1] = b; nl++;
            nover += pass;
        }
    p.lines = lv; p.nlines = nl; p.nlines_over = nover;
    p.time = draw3d_time;
    p.eye[0] = c->eye.x; p.eye[1] = c->eye.y; p.eye[2] = c->eye.z;
    rd->pass3(rd, &p);
    draw3d_culled = wk.culled;
    return RD_TARGET_IMAGE(t);
}

node_h draw3d_pick(assets *a, world *w, node_h cam, const cam3d *c, float u, float v, float *dist) {
    mat4 inv = m4_inverse(c->vp);         // the ray: from the near plane to the far one, through (u, v)
    vec3 n0, n1;
    float w0 = 1, w1 = 1;
    {
        float p0[4] = { u, v, 0, 1 }, p1[4] = { u, v, 1, 1 }, r0[4] = { 0 }, r1[4] = { 0 };
        for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { r0[i] += inv.m[j * 4 + i] * p0[j]; r1[i] += inv.m[j * 4 + i] * p1[j]; }
        w0 = r0[3]; w1 = r1[3];
        if (w0 == 0 || w1 == 0) return NODE_NONE;
        n0 = v3(r0[0] / w0, r0[1] / w0, r0[2] / w0); n1 = v3(r1[0] / w1, r1[1] / w1, r1[2] / w1);
    }
    walk3 wk = { .w = w, .k = components_kinds(w), .a = a, .picking = true, .ro = n0, .rd = v3_norm(v3_sub(n1, n0)), .best = 1e30f, .hit = NODE_NONE };
    for (node_h ch = world_first(w, cam); ch.idx; ch = world_next(w, ch)) visit3(&wk, ch, m4_identity());
    if (dist) *dist = wk.hit.idx ? wk.best : -1;
    return wk.hit;
}

node_h draw3d_camera_of(world *w, node_h n) {
    int k = world_kind(w, "camera3d", false);
    if (k < 0) return NODE_NONE;
    for (node_h p = world_parent(w, n); p.idx; p = world_parent(w, p))
        if (world_get_value(w, p, k)) return p;
    return NODE_NONE;
}

bool draw3d_matrix(world *w, node_h cam, node_h n, mat4 *out) {
    node_h chain[256];
    int len = 0, k = world_kind(w, "transform3d", false);
    node_h p = n;
    for (; p.idx && !(p.idx == cam.idx && p.gen == cam.gen) && len < 256; p = world_parent(w, p)) chain[len++] = p;
    if (!p.idx || len == 256) return false;
    mat4 m = m4_identity();
    for (int i = len - 1; i >= 0; i--) m = m4_mul(m, local3(k >= 0 ? world_get(w, chain[i], k) : NULL));
    *out = m;
    return true;
}
