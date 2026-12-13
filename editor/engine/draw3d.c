// draw3d.c: camera3d nodes' pictures (see draw3d.h)
#include "draw3d.h"
#include "components.h"
#include "debug.h"
#include "draw2d.h"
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
    asset_mesh am;
    if (me && draw3d_node_mesh(wk->a, w, n, world_str(w, me->value), &am)) {
        if (wk->picking) {
            mat4 inv = m4_inverse(m);           // the ray in the mesh's space: t stays the world ray's parameter
            vec3 o = m4_point(inv, wk->ro), d = m4_dir(inv, wk->rd);
            float t = ray_mesh(o, d, &am);
            if (t >= 0 && t < wk->best) { wk->best = t; wk->hit = n; }
        } else if (wk->cull && !seen(m, &am, wk->vp) && (!wk->shadows || !seen(m, &am, wk->lvp))) {
            wk->culled++;                 // (out of sight, and casting no shadow into it)
        } else {
            rd_item3 *it = draw3d__add(wk);
            *it = (rd_item3){ .mesh = am.mesh, .rgba = { me->color[0], me->color[1], me->color[2], me->color[3] }, .wire = me->wire, .unlit = me->unlit, .smooth = true,
                              .blend = wk->blend, .shader = wk->shader };
            memcpy(it->params, wk->params, sizeof it->params);
            memcpy(it->model, m.m, 64);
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
