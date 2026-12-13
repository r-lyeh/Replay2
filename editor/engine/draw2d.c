// draw2d.c: a world's 2D shapes through rd (see draw2d.h)
#include "draw2d.h"
#include "sprites.h"
#include "components.h"
#include "font8x8.h"
#include "draw3d.h"
#include "particles.h"
#include "tilemap.h"
#include "debug.h"
#include "gamemenu.h"
#include "ui2d_rd.h"
#include "font.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct mat { float a, b, c, d, e, f; } mat;    // x' = a x + b y + c, y' = d x + e y + f

static mat mul(mat p, mat q) {
    return (mat){ p.a * q.a + p.b * q.d, p.a * q.b + p.b * q.e, p.a * q.c + p.b * q.f + p.c,
                  p.d * q.a + p.e * q.d, p.d * q.b + p.e * q.e, p.d * q.c + p.e * q.f + p.f };
}
static mat local(const c_transform *t) {
    if (!t) return (mat){ 1, 0, 0, 0, 1, 0 };
    float cs = cosf(t->r), sn = sinf(t->r);
    return (mat){ cs * t->sx, -sn * t->sy, t->x, sn * t->sx, cs * t->sy, t->y };
}

// the triangles, and the items they make: a new item wherever the image (or its sampling) changes
typedef struct verts {
    rd_vtx *v; int n, cap;
    struct run { int start; rd_image image; bool smooth; uint8_t blend; rd_shader shader; float params[8]; } *runs; int nruns, capruns;
    uint8_t blend;                        // what the next triangles blend by (rd_blend: a node's `blend`, inherited)
    rd_shader shader;                     // and are drawn by (a node's `material`, inherited; 0: the built-in)
    float params[8];
    float u, v_;                          // the uv the next put() gets (images set them; shapes: 0, 0)
} verts;
static void use(verts *o, rd_image im, bool smooth) {
    struct run *l = o->nruns ? &o->runs[o->nruns - 1] : NULL;
    if (l && l->image.id == im.id && (l->smooth == smooth || !im.id) && l->blend == o->blend && l->shader.id == o->shader.id
        && (!o->shader.id || !memcmp(l->params, o->params, sizeof o->params))) return;
    struct run r = { o->n, im, smooth, o->blend, o->shader, { 0 } };
    memcpy(r.params, o->params, sizeof r.params);
    if (l && l->start == o->n) { *l = r; return; }
    if (o->nruns == o->capruns) { o->capruns = o->capruns ? o->capruns * 2 : 64; o->runs = realloc(o->runs, sizeof *o->runs * o->capruns); }
    o->runs[o->nruns++] = r;
}
// a node's `blend` component: "alpha" (over, the default), "add" (light), "multiply" (shade), "screen"; -1: none
int draw2d_blend_of(const value *v) {
    if (!v || v->kind != V_STR) return -1;
    static const char *names[RD_BLENDS] = { "alpha", "add", "multiply", "screen", "soft" };
    for (int i = 0; i < RD_BLENDS; i++) if (!strcmp(v->s, names[i])) return i;
    return -1;
}
static void draw2d__put(verts *o, mat m, float x, float y, const uint8_t c[4]) {
    if (o->n == o->cap) { o->cap = o->cap ? o->cap * 2 : 1024; o->v = realloc(o->v, sizeof(rd_vtx) * o->cap); }
    o->v[o->n++] = (rd_vtx){ m.a * x + m.b * y + m.c, m.d * x + m.e * y + m.f, o->u, o->v_, { c[0], c[1], c[2], c[3] } };
}
static void put_uv(verts *o, mat m, float x, float y, float u, float v, const uint8_t c[4]) { o->u = u; o->v_ = v; draw2d__put(o, m, x, y, c); o->u = o->v_ = 0; }
static void draw2d__quad(verts *o, mat m, float x0, float y0, float x1, float y1, const uint8_t c[4]) {
    use(o, (rd_image){ 0 }, false);
    draw2d__put(o, m, x0, y0, c); draw2d__put(o, m, x1, y0, c); draw2d__put(o, m, x1, y1, c);
    draw2d__put(o, m, x0, y0, c); draw2d__put(o, m, x1, y1, c); draw2d__put(o, m, x0, y1, c);
}
static void draw2d__frame(verts *o, mat m, float x0, float y0, float x1, float y1, float t, const uint8_t c[4]) {
    draw2d__quad(o, m, x0, y0, x1, y0 + t, c); draw2d__quad(o, m, x0, y1 - t, x1, y1, c);
    draw2d__quad(o, m, x0, y0 + t, x0 + t, y1 - t, c); draw2d__quad(o, m, x1 - t, y0 + t, x1, y1 - t, c);
}
static void image_quad(verts *o, mat m, float x0, float y0, float x1, float y1, const asset_pic *p, bool smooth, const uint8_t c[4]) {
    use(o, p->image, smooth);
    float u0 = p->x / p->w, v0 = p->y / p->h, u1 = (p->x + p->fw) / p->w, v1 = (p->y + p->fh) / p->h;
    put_uv(o, m, x0, y0, u0, v0, c); put_uv(o, m, x1, y0, u1, v0, c); put_uv(o, m, x1, y1, u1, v1, c);
    put_uv(o, m, x0, y0, u0, v0, c); put_uv(o, m, x1, y1, u1, v1, c); put_uv(o, m, x0, y1, u0, v1, c);
}
static void seg(verts *o, mat m, float x0, float y0, float x1, float y1, float t, const uint8_t c[4]) {   // (in m's space)
    float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
    if (l <= 0) return;
    float nx = -dy / l * t / 2, ny = dx / l * t / 2;
    use(o, (rd_image){ 0 }, false);
    draw2d__put(o, m, x0 + nx, y0 + ny, c); draw2d__put(o, m, x1 + nx, y1 + ny, c); draw2d__put(o, m, x1 - nx, y1 - ny, c);
    draw2d__put(o, m, x0 + nx, y0 + ny, c); draw2d__put(o, m, x1 - nx, y1 - ny, c); draw2d__put(o, m, x0 - nx, y0 - ny, c);
}
static void ring(verts *o, mat m, float r, int n, bool fill, float t, const uint8_t c[4]) {
    use(o, (rd_image){ 0 }, false);
    if (n < 3) n = 3;
    if (n > 256) n = 256;
    for (int i = 0; i < n; i++) {
        float a0 = 6.2831853f * i / n, a1 = 6.2831853f * (i + 1) / n;
        float x0 = cosf(a0), y0 = sinf(a0), x1 = cosf(a1), y1 = sinf(a1);
        if (fill) { draw2d__put(o, m, 0, 0, c); draw2d__put(o, m, x0 * r, y0 * r, c); draw2d__put(o, m, x1 * r, y1 * r, c); }
        else {
            float ri = r - t > 0 ? r - t : 0;
            draw2d__put(o, m, x0 * r, y0 * r, c); draw2d__put(o, m, x1 * r, y1 * r, c); draw2d__put(o, m, x1 * ri, y1 * ri, c);
            draw2d__put(o, m, x0 * r, y0 * r, c); draw2d__put(o, m, x1 * ri, y1 * ri, c); draw2d__put(o, m, x0 * ri, y0 * ri, c);
        }
    }
}

// text: 8x8 glyphs (font8x8.h), size units a pixel, the node's origin at the top left (as Replay's debug text);
// a glyph's row is drawn as one quad a run of lit pixels. -> its width and height in units
static void text(verts *o, mat m, const char *s, float size, const uint8_t c[4], bool draw, float *tw, float *th) {
    float x = 0, w = 0, y = 0;
    for (; *s; s++) {
        unsigned ch = (unsigned char)*s;
        if (ch == '\n') { y += 8 * size; x = 0; continue; }
        if (ch > 32 && ch < 127 && draw) {
            const unsigned char *g = font8x8 + (ch - 33) * 8;
            for (int row = 0; row < 8; row++)
                for (int b = 0; b < 8;) {
                    if (!(g[row] >> b & 1)) { b++; continue; }
                    int e = b;
                    while (e < 8 && (g[row] >> e & 1)) e++;
                    draw2d__quad(o, m, x + b * size, y + row * size, x + e * size, y + (row + 1) * size, c);
                    b = e;
                }
        }
        if (ch >= 32) x += 8 * size;
        if (x > w) w = x;
    }
    *tw = w; *th = y + 8 * size;
}

typedef struct draw2d__walk {
    const draw2d_view *view;              // (the editor's camera, if any)
    world *w;
    kinds k;
    int k_blend;                          // (the `blend` kind: -1, none yet)
    verts out;
    assets *assets;
    const char *layer;                    // drawing this layer's nodes only ("default": those with none)
    node_h selected;
    float unit;                           // units a pixel (outlines one pixel wide)
    float gw, gh;                         // the game area
    // picking
    bool picking;
    float px, py;                         // the point, in units
    node_h hit;
    bool ground;                          // (and where the point's ray meets y = 0, in the 3D view it's in)
    node_h ground_cam;
    float ground_at[3];
    // views (view2d): the one being drawn into, and the subtree it shows (none: everything)
    int k_view;                           // (the `view2d` kind: -1, none yet)
    int k_material;                       // (the `material` kind)
    int k_options;                        // (the `options` kind: a menu)
    float time;                           // seconds, for materials
    bool in_view, inside;                 // drawing a view's picture; within what it shows
    node_h only;
    int refs;                             // (`ref`s being drawn, nested: a cycle stops at 8)
    node_h ref_root;                      // (the node a `ref` draws: drawn even if hidden)
} draw2d__walk;

static bool inside(mat m, float px, float py, float x0, float y0, float x1, float y1, float r) {
    float det = m.a * m.e - m.b * m.d;    // the point in the node's space
    if (det == 0) return false;
    float dx = px - m.c, dy = py - m.f;
    float lx = (m.e * dx - m.b * dy) / det, ly = (-m.d * dx + m.a * dy) / det;
    if (r > 0) return lx * lx + ly * ly <= r * r;
    return lx >= x0 && lx <= x1 && ly >= y0 && ly <= y1;
}

// an image component's picture, and the rectangle it covers in the node's space (centred; a frame "at sheet":
// where it is on its sheet, the sheet centred)
// a tile map: its layers by z, a quad a cell (the tileset's tile), its top left at the node; r: its rectangle.
// The game's changes (the node's `tiles` component: { "ground:3,4": 7 }) over the file's cells.
static bool tiles_draw(draw2d__walk *wk, mat m, node_h n, const tmap *map, const char *ts, const char *only, bool smooth, const uint8_t *color, float r[4]);
static bool tilemap(draw2d__walk *wk, mat m, node_h n, const c_tilemap *tm, float r[4]) {
    world *w = wk->w;
    const tmap *map;
    char ts[600];
    if (!assets_tmap(wk->assets, world_str(w, tm->value), &map, ts, sizeof ts)) return false;
    return tiles_draw(wk, m, n, map, ts, world_str(w, tm->layer), tm->smooth, tm->color, r);
}
// an inline map (a node's `map`: tmap_inline), drawn as a tile map's layer, its top left at the node, white
static bool map_inline(draw2d__walk *wk, mat m, node_h n, const value *v, float r[4]) {
    const tmap *map = tmap_inline(v);
    if (!map) return false;
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    const value *sm = value_get(v, "smooth");
    return tiles_draw(wk, m, n, map, map->tileset, "", sm && sm->kind == V_BOOL && sm->b, white, r);
}
static bool tiles_draw(draw2d__walk *wk, mat m, node_h n, const tmap *map, const char *ts, const char *only, bool smooth, const uint8_t *color, float r[4]) {
    world *w = wk->w;
    float t = (float)map->tile;
    r[0] = 0; r[1] = 0; r[2] = map->w * t; r[3] = map->h * t;
    if (wk->picking) return true;
    asset_pic pic;
    if (!assets_get(wk->assets, ts, "", &pic) || pic.w < map->tile) return true;
    int cols = pic.w / map->tile, rows = pic.h / map->tile;
    int kc = world_kind(w, "tiles", false);
    const value *ch = kc >= 0 && world_has(w, n, kc) ? world_get_value(w, n, kc) : NULL;
    if (ch && (ch->kind != V_OBJ || !ch->count)) ch = NULL;
    int *cells = ch ? malloc(sizeof(int) * (size_t)map->w * (size_t)map->h) : NULL;
    int order[TMAP_LAYERS];
    tmap_order(map, order);
    for (int k = 0; k < map->nlayers; k++) {
        const tmap_layer *L = &map->layers[order[k]];
        if (only[0] ? strcmp(only, L->name) != 0 : !L->visible) continue;
        if (L->decals) {                  // (pictures placed freely: each turned, scaled, flipped about its middle)
            for (int i = 0; i < L->nd; i++) {
                const tmap_decal *d = &L->d[i];
                asset_pic dp = pic;
                if (d->image[0]) {
                    char ip[700];
                    const char *sl = strrchr(ts, '/');
                    if (d->image[0] == '/') SDL_strlcpy(ip, d->image, sizeof ip); else SDL_snprintf(ip, sizeof ip, "%.*s%s", sl ? (int)(sl - ts + 1) : 0, ts, d->image);
                    if (!assets_get(wk->assets, ip, "", &dp)) continue;
                } else {
                    if (d->tile < 0 || d->tile >= cols * rows) continue;
                    dp.x = (float)(d->tile % cols * map->tile); dp.y = (float)(d->tile / cols * map->tile); dp.fw = dp.fh = t;
                }
                float a = d->deg * SDL_PI_F / 180, hw = dp.fw / 2, hh = dp.fh / 2, sx = d->flip ? -d->scale : d->scale;
                mat q = { cosf(a) * sx, -sinf(a) * d->scale, d->x, sinf(a) * sx, cosf(a) * d->scale, d->y };
                image_quad(&wk->out, mul(m, q), -hw, -hh, hw, hh, &dp, smooth, color);
            }
            continue;
        }
        const int *src = L->cells;
        if (cells) {                      // (the game's changes to this layer, over a copy)
            memcpy(cells, L->cells, sizeof(int) * (size_t)map->w * (size_t)map->h);
            for (int i = 0; i < ch->count; i++) {
                char ln[64];
                int x, y;
                if (ch->items[i].kind == V_NUM && tmap_change_of(ch->keys[i], ln, sizeof ln, &x, &y) && !strcmp(ln, L->name)
                    && x >= 0 && y >= 0 && x < map->w && y < map->h)
                    cells[y * map->w + x] = ch->items[i].n < 0 ? TMAP_NONE : (int)ch->items[i].n;
            }
            src = cells;
        }
        for (int y = 0; y < map->h; y++)
            for (int x = 0; x < map->w; x++) {
                int c = src[y * map->w + x];
                if (c < 0 || c >= cols * rows) continue;
                asset_pic tp = pic;
                tp.x = (float)(c % cols * map->tile); tp.y = (float)(c / cols * map->tile); tp.fw = tp.fh = t;
                image_quad(&wk->out, m, x * t, y * t, (x + 1) * t, (y + 1) * t, &tp, smooth, color);
            }
    }
    free(cells);
    return true;
}

// a node's `anim`: { frames: ["walk1", "walk2", ...] (its image's atlas frames), fps: 8, loop: true, start: 0 (the
// game's clock when it began: a system sets it to rp_time to start one over) }: the frame its image shows now
const char *draw2d_anim(const value *a, double time) {
    const value *fr = a ? value_get(a, "frames") : NULL, *fps = a ? value_get(a, "fps") : NULL, *loop = a ? value_get(a, "loop") : NULL, *st = a ? value_get(a, "start") : NULL;
    if (!fr || fr->kind != V_LIST || !fr->count) return NULL;
    double t = time - (st && st->kind == V_NUM ? st->n : 0), f = fps && fps->kind == V_NUM ? fps->n : 8;
    long i = t > 0 ? (long)(t * f) : 0;
    if (loop && loop->kind == V_BOOL && !loop->b) i = i < fr->count - 1 ? i : fr->count - 1;   // (once: it stays on the last)
    else i %= fr->count;
    return fr->items[i].kind == V_STR ? fr->items[i].s : NULL;
}
static const char *anim_frame(draw2d__walk *wk, node_h n) {
    int ka = world_kind(wk->w, "anim", false);
    return ka >= 0 ? draw2d_anim(world_get_value(wk->w, n, ka), wk->time) : NULL;
}

static bool image_of(draw2d__walk *wk, const c_image *im, asset_pic *p, float r[4], const char *frame) {
    world *w = wk->w;
    if (!assets_get(wk->assets, world_str(w, im->value), frame ? frame : world_str(w, im->frame), p)) return false;
    if (!strcmp(world_str(w, im->at), "sheet")) { r[0] = p->x - p->w / 2.0f; r[1] = p->y - p->h / 2.0f; r[2] = r[0] + p->fw; r[3] = r[1] + p->fh; return true; }
    float iw = im->w > 0 ? im->w : p->fw, ih = im->h > 0 ? im->h : p->fh;
    r[0] = -iw / 2; r[1] = -ih / 2; r[2] = iw / 2; r[3] = ih / 2;
    return true;
}

// the selected 3D node's gizmo (gizmo3d.h) in its camera's picture: m6 the picture to screen, unit screen units a point.
// The gizmo at its place, or (Center) the middle of the selected under that camera
static bool gizmo3(world *w, const draw2d_view *view, node_h cam, const cam3d *c, const float m6[6], float unit, draw2d_gizmo *g) {
    node_h sel = view ? view->selected : NODE_NONE;
    int kt = world_kind(w, "transform3d", false);   // (moved by its transform3d: none, no gizmo)
    if (!sel.idx || kt < 0 || !world_get(w, sel, kt) || !draw3d_matrix(w, cam, sel, &g->M)) return false;
    g->cam.c = *c;
    memcpy(g->cam.m, m6, sizeof g->cam.m);
    g->camera = cam;
    g->at = v3(g->M.m[12], g->M.m[13], g->M.m[14]);
    if (view->gizmo_center && view->nalso > 0) {   // (several: their middle)
        vec3 sum = g->at;
        int n = 1;
        mat4 o;
        for (int i = 0; i < view->nalso; i++)
            if (world_alive(w, view->also[i]) && world_get(w, view->also[i], kt) && draw3d_matrix(w, cam, view->also[i], &o)) { sum = v3_add(sum, v3(o.m[12], o.m[13], o.m[14])); n++; }
        g->at = v3_scale(sum, 1.0f / n);
    }
    g->v = gz_view_of(&g->cam, g->M, g->at, view->gizmo, view->gizmo_local, unit);
    return g->v.ok;
}
static void gizmo3_draw(verts *o, const draw2d_view *view, const draw2d_gizmo *g) {
    static const uint8_t col[3][4] = { { 235, 70, 70, 255 }, { 90, 210, 90, 255 }, { 80, 130, 255, 255 } };
    static const uint8_t hotc[4] = { 255, 230, 70, 255 };
    const gz_view *v = &g->v;
    mat id = { 1, 0, 0, 0, 1, 0 };
    float u = v->unit, cx = v->o[0], cy = v->o[1];
    int lit = view->gizmo3d_hot, mode = view->gizmo;
    o->blend = RD_BLEND_ALPHA;
    o->shader = (rd_shader){ 0 };
    if (mode == GZ_ROTATE) {
        float pts[GZ_RINGN][2];
        bool fr[GZ_RINGN];
        for (int a = 0; a < 3; a++) {     // (their near halves: the one dragged whole)
            int n = gz_ring(&g->cam, v, a, pts, fr, GZ_RINGN);
            bool h = lit == GZ_X + a, whole = h && view->gizmo3d_drag;
            for (int i = 0; i + 1 < n; i++)
                if (whole || (fr[i] && fr[i + 1])) seg(o, id, pts[i][0], pts[i][1], pts[i + 1][0], pts[i + 1][1], (h ? 3 : 2) * u, h ? hotc : col[a]);
        }
        bool h = lit == GZ_VIEW;          // (the outer ring, orange: about the line to the eye)
        float R = GZ_RING * GZ_VRING * v->g * u;
        static const uint8_t orange[4] = { 255, 150, 30, 255 };
        for (int i = 0; i < 64; i++) {
            float t0 = i * 6.2831853f / 64, t1 = (i + 1) * 6.2831853f / 64;
            seg(o, id, cx + cosf(t0) * R, cy + sinf(t0) * R, cx + cosf(t1) * R, cy + sinf(t1) * R, (h ? 3 : 2) * u, h ? hotc : orange);
        }
        return;
    }
    if (mode == GZ_MOVE)                  // (the plane squares, the colour of the axis they face: under the arrows)
        for (int n = 0; n < 3; n++) {
            int a = (n + 1) % 3, b = (n + 2) % 3;
            float sq;
            if (!gz_plane_at(v, n, cx, cy, &sq, &sq)) continue;
            bool h = lit == GZ_PX + n;
            float L = GZ_LEN * u;
            mat pm = { v->dir[a][0] * L * v->len[a], v->dir[b][0] * L * v->len[b], cx, v->dir[a][1] * L * v->len[a], v->dir[b][1] * L * v->len[b], cy };
            uint8_t fill[4] = { h ? hotc[0] : col[n][0], h ? hotc[1] : col[n][1], h ? hotc[2] : col[n][2], h ? 190 : 100 };
            draw2d__quad(o, pm, GZ_P0, GZ_P0, GZ_P1, GZ_P1, fill);
            float x[4] = { GZ_P0, GZ_P1, GZ_P1, GZ_P0 }, y[4] = { GZ_P0, GZ_P0, GZ_P1, GZ_P1 };
            for (int k = 0; k < 4; k++) {
                int q = (k + 1) % 4;
                float x0 = pm.a * x[k] + pm.b * y[k] + pm.c, y0 = pm.d * x[k] + pm.e * y[k] + pm.f;
                float x1 = pm.a * x[q] + pm.b * y[q] + pm.c, y1 = pm.d * x[q] + pm.e * y[q] + pm.f;
                seg(o, id, x0, y0, x1, y1, 1.2f * u, h ? hotc : col[n]);
            }
        }
    for (int a = 0; a < 3; a++) {
        if (v->len[a] < 0.15f) continue;  // (end-on: not drawn, not grabbed)
        bool h = lit == GZ_X + a || (mode == GZ_SCALE && lit == GZ_FREE);
        const uint8_t *c = h ? hotc : col[a];
        float L = GZ_LEN * u * v->len[a], ex = cx + v->dir[a][0] * L, ey = cy + v->dir[a][1] * L;
        seg(o, id, cx, cy, ex, ey, (h ? 3 : 2) * u, c);
        if (mode == GZ_MOVE) {            // (an arrowhead, filled)
            float bx = -v->dir[a][0], by = -v->dir[a][1], px = -by, py = bx;
            for (int k = 0; k < 9; k++) seg(o, id, ex, ey, ex + bx * 10 * u + px * (k - 4) * u, ey + by * 10 * u + py * (k - 4) * u, 1.3f * u, c);
        } else draw2d__quad(o, id, ex - GZ_BOX * u, ey - GZ_BOX * u, ex + GZ_BOX * u, ey + GZ_BOX * u, c);   // (a box)
    }
    bool h = lit == GZ_FREE;
    float hb = (mode == GZ_SCALE ? GZ_SBOX : GZ_BOX) * u;
    static const uint8_t white[4] = { 255, 255, 255, 255 }, whiteh[4] = { 255, 255, 120, 255 }, dark[4] = { 40, 40, 40, 255 },
                         amber[4] = { 255, 220, 60, 255 }, amberh[4] = { 255, 255, 120, 255 };
    if (mode == GZ_SCALE) {               // (a bigger white box: all of it, evenly)
        draw2d__quad(o, id, cx - hb, cy - hb, cx + hb, cy + hb, h ? whiteh : white);
        draw2d__frame(o, id, cx - hb, cy - hb, cx + hb, cy + hb, u, dark);
    } else draw2d__quad(o, id, cx - hb, cy - hb, cx + hb, cy + hb, h ? amberh : amber);   // (free: in the plane facing the eye)
}

// the selected nodes' outline in a camera's picture (yellow, 2 px, as Replay's): their meshes' triangles rasterized into a
// mask (2 px cells, over what's in front too), its edge cells drawn: the shape's outline, not every fold inside it
static void outline3(draw2d__walk *wk, node_h cam, const cam3d *c, mat m) {
    const draw2d_view *v = wk->view;
    if (!v || !wk->assets) return;
    static const uint8_t yellow[4] = { 255, 220, 40, 255 };
    static uint8_t *mask;
    static int mcap;
    static float (*pts)[2];
    static bool *ok;
    static int pcap;
    gz_cam gc = { *c, { m.a, m.b, m.c, m.d, m.e, m.f } };
    float cell = 2 * wk->unit;            // (2 px a cell, in the root's units)
    if (cell <= 0) return;
    for (int i = -1; i < v->nalso; i++) {
        node_h n = i < 0 ? v->selected : v->also[i];
        if (!n.idx || !world_alive(wk->w, n) || draw3d_camera_of(wk->w, n).idx != cam.idx) continue;
        const float (*tris)[9] = NULL;
        int nt = draw3d_tris(wk->assets, wk->w, cam, c, n, &tris);
        if (nt <= 0) continue;
        if (nt * 3 > pcap) { pcap = nt * 3; pts = realloc(pts, sizeof *pts * (size_t)pcap); ok = realloc(ok, sizeof *ok * (size_t)pcap); }
        float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
        for (int t = 0; t < nt; t++) for (int k = 0; k < 3; k++) {
            int q = t * 3 + k;
            ok[q] = gz_project(&gc, v3(tris[t][k * 3], tris[t][k * 3 + 1], tris[t][k * 3 + 2]), pts[q]);
            if (!ok[q]) continue;
            x0 = fminf(x0, pts[q][0]); y0 = fminf(y0, pts[q][1]); x1 = fmaxf(x1, pts[q][0]); y1 = fmaxf(y1, pts[q][1]);
        }
        if (x1 < x0) continue;
        float lx = fmaxf(x0, -wk->gw / 2), ly = fmaxf(y0, -wk->gh / 2), hx = fminf(x1, wk->gw / 2), hy = fminf(y1, wk->gh / 2);   // (the part on screen)
        int W = (int)((hx - lx) / cell) + 3, H = (int)((hy - ly) / cell) + 3;
        if (W < 3 || H < 3) continue;
        if (W > 1024) W = 1024;
        if (H > 1024) H = 1024;
        lx -= cell; ly -= cell;
        if (W * H > mcap) { mcap = W * H; mask = realloc(mask, (size_t)mcap); }
        memset(mask, 0, (size_t)W * H);
        for (int t = 0; t < nt; t++) {    // (each triangle's cells, by their middles)
            int q = t * 3;
            if (!ok[q] || !ok[q + 1] || !ok[q + 2]) continue;
            float ax = (pts[q][0] - lx) / cell, ay = (pts[q][1] - ly) / cell, bx = (pts[q + 1][0] - lx) / cell, by = (pts[q + 1][1] - ly) / cell, cx = (pts[q + 2][0] - lx) / cell, cy = (pts[q + 2][1] - ly) / cell;
            float area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
            if (fabsf(area) < 1e-6f) continue;
            int ix0 = (int)fmaxf(0, floorf(fminf(ax, fminf(bx, cx)))), ix1 = (int)fminf((float)W - 1, ceilf(fmaxf(ax, fmaxf(bx, cx))));
            int iy0 = (int)fmaxf(0, floorf(fminf(ay, fminf(by, cy)))), iy1 = (int)fminf((float)H - 1, ceilf(fmaxf(ay, fmaxf(by, cy))));
            for (int y = iy0; y <= iy1; y++) for (int x = ix0; x <= ix1; x++) {
                float px = x + 0.5f, py = y + 0.5f;
                float w0 = (bx - ax) * (py - ay) - (by - ay) * (px - ax), w1 = (cx - bx) * (py - by) - (cy - by) * (px - bx), w2 = (ax - cx) * (py - cy) - (ay - cy) * (px - cx);
                if ((w0 >= 0 && w1 >= 0 && w2 >= 0) || (w0 <= 0 && w1 <= 0 && w2 <= 0)) mask[y * W + x] = 1;
            }
        }
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {   // (a cell outside it, next to one in it: the outline, outside the shape)
            if (mask[y * W + x]) continue;
            bool edge = (x > 0 && mask[y * W + x - 1]) || (x + 1 < W && mask[y * W + x + 1]) || (y > 0 && mask[(y - 1) * W + x]) || (y + 1 < H && mask[(y + 1) * W + x]);
            if (edge) draw2d__quad(&wk->out, (mat){ 1, 0, 0, 0, 1, 0 }, lx + x * cell, ly + y * cell, lx + (x + 1) * cell, ly + (y + 1) * cell, yellow);
        }
    }
}

// a camera3d node's camera, or the editor's for it
static bool camera_of(world *w, const draw2d_view *view, node_h n, float gw, float gh, cam3d *c) {
    if (!draw3d_camera(w, n, gw, gh, c)) return false;
    if (view && view->fly.idx == n.idx && view->fly.gen == n.gen) draw3d_look(c, view->fly_eye, view->fly_at);
    return true;
}

static void camera(draw2d__walk *wk, node_h n, mat m) {
    cam3d c;
    if (!camera_of(wk->w, wk->view, n, wk->gw, wk->gh, &c)) return;
    float x0 = -c.w / 2, y0 = -c.h / 2, x1 = c.w / 2, y1 = c.h / 2;
    if (wk->picking) {
        if (!inside(m, wk->px, wk->py, x0, y0, x1, y1, 0)) return;
        float det = m.a * m.e - m.b * m.d, dx = wk->px - m.c, dy = wk->py - m.f;
        float lx = (m.e * dx - m.b * dy) / det, ly = (-m.d * dx + m.a * dy) / det;
        float u = lx / (c.w / 2), v = -ly / (c.h / 2);
        node_h h = draw3d_pick(wk->assets, wk->w, n, &c, u, v, NULL);
        wk->hit = h.idx ? h : n;
        if (wk->ground) {                 // the ray: two depths unprojected
            mat4 inv = m4_inverse(c.vp);
            float p[2][3];
            for (int k = 0; k < 2; k++) {
                float z = k ? 0.9f : 0.1f, q[4] = { u, v, z, 1 }, o[4] = { 0 };
                for (int r = 0; r < 4; r++) for (int j = 0; j < 4; j++) o[r] += inv.m[j * 4 + r] * q[j];
                for (int j = 0; j < 3; j++) p[k][j] = o[3] != 0 ? o[j] / o[3] : o[j];
            }
            float dy = p[1][1] - p[0][1], t = dy != 0 ? -p[0][1] / dy : -1;
            wk->ground_cam = n;
            if (t > 0 && t < 1e4f) for (int j = 0; j < 3; j++) wk->ground_at[j] = p[0][j] + (p[1][j] - p[0][j]) * t;
            else { wk->ground_at[0] = c.at.x; wk->ground_at[1] = c.at.y; wk->ground_at[2] = c.at.z; }   // (looking away from the ground: what it looks at)
        }
        return;
    }
    if (!wk->assets) return;
    float scale = sqrtf(fabsf(m.a * m.e - m.b * m.d)) / wk->unit;   // pixels a unit here
    int pw = (int)(c.w * scale + 0.5f), ph = (int)(c.h * scale + 0.5f);
    pw = pw < 1 ? 1 : pw > 4096 ? 4096 : pw;
    ph = ph < 1 ? 1 : ph > 4096 ? 4096 : ph;
    draw3d_grid = wk->view && wk->view->grid;   // (the editor's ground grid, in the picture: depth tested)
    rd_image im = draw3d_render(wk->assets, wk->w, n, &c, pw, ph, wk->selected);
    draw3d_grid = false;
    if (!im.id) return;
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    asset_pic pic = { im, pw, ph, 0, 0, (float)pw, (float)ph };
    image_quad(&wk->out, m, x0, y0, x1, y1, &pic, true, white);
    if (!wk->view || !wk->view->gizmo2d) return;   // (the editor's, stopped: the selected outlined, its gizmo over them)
    outline3(wk, n, &c, m);
    static draw2d_gizmo g;
    float pu = wk->view->gizmo_unit > 0 ? wk->view->gizmo_unit : 1;
    if (gizmo3(wk->w, wk->view, n, &c, (float[6]){ m.a, m.b, m.c, m.d, m.e, m.f }, wk->unit * pu, &g)) gizmo3_draw(&wk->out, wk->view, &g);
}

// ---- particles: an emitter a node (visual only: stepped by the wall clock, not the game's ticks) -------------

typedef struct emitter {
    const world *w;
    node_h n;
    fx e;
    char name[200];                       // its effect's name, and the settings it has (a change: fx_set)
    fx_def def;
    Uint64 last, seen;                    // ns
    bool fresh;                           // (just made: warmed first, fx_warm_seconds)
} emitter;
static emitter *emitters;
static int nemitters;

static emitter *emitter_of(const world *w, node_h n, const char *name, const fx_def *d) {
    Uint64 now = fx_now();
    for (int i = 0; i < nemitters; i++) {
        emitter *em = &emitters[i];
        if (em->w == w && em->n.idx == n.idx && em->n.gen == n.gen) {
            if (strcmp(em->name, name)) { SDL_strlcpy(em->name, name, sizeof em->name); fx_free(&em->e); fx_init(&em->e, d, n.idx); em->def = *d; }
            else if (memcmp(&em->def, d, sizeof *d)) { em->def = *d; fx_set(&em->e, d); }
            em->seen = now;
            return em;
        }
    }
    for (int i = 0; i < nemitters;) {     // (the ones not drawn for a second: gone)
        if (now - emitters[i].seen > (Uint64)1000000000) { fx_free(&emitters[i].e); emitters[i] = emitters[--nemitters]; }
        else i++;
    }
    emitters = realloc(emitters, sizeof *emitters * (nemitters + 1));
    emitter *em = &emitters[nemitters++];
    memset(em, 0, sizeof *em);
    em->w = w; em->n = n; em->def = *d;
    SDL_strlcpy(em->name, name, sizeof em->name);
    fx_init(&em->e, d, n.idx);            // (a seed of its own: two emitters of one effect don't look the same)
    em->last = em->seen = now;
    em->fresh = true;
    return em;
}

static void particles(draw2d__walk *wk, node_h n, mat m, const value *v) {
    const value *nv = v->kind == V_STR ? v : v->kind == V_OBJ ? value_get(v, "value") : NULL;
    if (!nv || nv->kind != V_STR || !wk->assets) return;
    fx_def d;
    if (!assets_fx(wk->assets, nv->s, &d)) return;
    if (v->kind == V_OBJ) { fx_apply(&d, v); fx_check(&d); }   // (its fields over the effect's)
    emitter *em = emitter_of(wk->w, n, nv->s, &d);
    Uint64 now = fx_now();
    float dt = (float)((now - em->last) / 1e9);
    em->last = now;
    em->e.x = m.c; em->e.y = m.f;          // (where the node is: particles stay where they were made, a trail)
    if (em->fresh) { em->fresh = false; for (float t = 0; t < fx_warm_seconds; t += 1 / 30.0f) fx_step(&em->e, 1 / 30.0f); }   // (fx_warm_seconds)
    fx_step(&em->e, dt > 0.1f ? 0.1f : dt);
    static const mat id = { 1, 0, 0, 0, 1, 0 };
    uint8_t was = wk->out.blend;
    if (d.blend == FX_ADD) wk->out.blend = RD_BLEND_ADD;   // (the effect's own: over the node's)
    for (int i = 0; i < em->e.n; i++) {
        fx_look_t l;
        fx_look(&em->e, i, &l);
        uint8_t c[4] = { l.rgba[0], l.rgba[1], l.rgba[2], l.rgba[3] };
        float s = l.size / 2;
        if (s <= 0.05f || !c[3]) continue;
        if (d.square) draw2d__quad(&wk->out, id, l.x - s, l.y - s, l.x + s, l.y + s, c);
        else ring(&wk->out, (mat){ 1, 0, l.x, 0, 1, l.y }, s, s > 6 ? 16 : 8, true, wk->unit, c);
    }
    wk->out.blend = was;
}

// a list of runs as rd items: units -> clip space by x' = sx x + ox, y' = sy y + oy
static int items_of(const verts *o, float sx, float sy, float ox, float oy, rd_item **items, int *cap) {
    if (o->nruns > *cap) { *cap = o->nruns * 2; *items = realloc(*items, sizeof **items * *cap); }
    int ni = 0;
    for (int i = 0; i < o->nruns; i++) {
        int end = i + 1 < o->nruns ? o->runs[i + 1].start : o->n;
        if (end <= o->runs[i].start) continue;
        rd_item it = { o->v + o->runs[i].start, end - o->runs[i].start, { sx, 0, ox, 0, sy, oy },
                       o->runs[i].image, o->runs[i].smooth, o->runs[i].blend, o->runs[i].shader, { 0 } };
        memcpy(it.params, o->runs[i].params, sizeof it.params);
        (*items)[ni++] = it;
    }
    return ni;
}

static void walk_all(draw2d__walk *wk, world *w);
static float draw2d__num_of(const value *v, const char *key, float def) {
    const value *x = v ? value_get(v, key) : NULL;
    return x && x->kind == V_NUM ? (float)x->n : def;
}
// ---- views: a node's `view2d` draws part of the world into a picture of its own (a minimap, a split screen) --
// { w, h: its size, in the node's units; x, y: the world point at its middle; zoom: 1 a unit a unit (0.25: a
// quarter); of: the node whose subtree it shows (none: all of it); clear: [r, g, b, a] } . Inside a view no view
// is drawn (no picture of itself). r: its rectangle.
static bool view2d(draw2d__walk *wk, node_h n, mat m, c_color color, const value *v, float r[4]) {
    float vw = draw2d__num_of(v, "w", 0), vh = draw2d__num_of(v, "h", 0), zoom = draw2d__num_of(v, "zoom", 1);
    if (vw <= 0 || vh <= 0 || zoom <= 0) return false;
    r[0] = -vw / 2; r[1] = -vh / 2; r[2] = vw / 2; r[3] = vh / 2;
    if (wk->picking) { if (inside(m, wk->px, wk->py, r[0], r[1], r[2], r[3], 0)) wk->hit = n; return true; }
    if (wk->in_view || !wk->assets) return true;
    float scale = sqrtf(fabsf(m.a * m.e - m.b * m.d)) / wk->unit;   // pixels a unit here
    int pw = (int)(vw * scale + 0.5f), ph = (int)(vh * scale + 0.5f);
    pw = pw < 1 ? 1 : pw > 4096 ? 4096 : pw;
    ph = ph < 1 ? 1 : ph > 4096 ? 4096 : ph;
    rd_backend *rd = assets_rd(wk->assets);
    rd_target t = assets_target(wk->assets, (uint64_t)n.idx << 32 | n.gen | 0x8000000000000000ull, pw, ph);
    if (!rd || !t.id) return true;
    const value *of = value_get(v, "of");
    draw2d__walk in = { .view = wk->view, .w = wk->w, .k = wk->k, .k_blend = wk->k_blend, .k_view = wk->k_view, .k_material = wk->k_material, .k_options = wk->k_options, .time = wk->time, .assets = wk->assets,
                .selected = NODE_NONE, .unit = vw / (zoom * pw), .gw = vw / zoom, .gh = vh / zoom, .in_view = true,
                .inside = !(of && of->kind == V_STR && *of->s), .only = NODE_NONE };
    if (!in.inside) { in.only = world_at(wk->w, of->s); if (!in.only.idx) return true; }
    walk_all(&in, wk->w);
    const value *cl = value_get(v, "clear");
    float c4[4] = { 18 / 255.0f, 20 / 255.0f, 27 / 255.0f, 1 };
    for (int i = 0; cl && cl->kind == V_LIST && i < 4 && i < cl->count; i++) if (cl->items[i].kind == V_NUM) c4[i] = (float)cl->items[i].n / 255;
    float cx = draw2d__num_of(v, "x", 0), cy = draw2d__num_of(v, "y", 0), sx = 2 * zoom / vw, sy = -2 * zoom / vh;
    rd_item *items = NULL;
    int cap = 0, ni = items_of(&in.out, sx, sy, -cx * sx, -cy * sy, &items, &cap);
    rd->pass(rd, &(rd_pass){ .target = t, .clear = true, .clear_rgba = { c4[0], c4[1], c4[2], c4[3] }, .time = wk->time, .items = items, .count = ni });
    free(items); free(in.out.v); free(in.out.runs);
    const uint8_t *c = (const uint8_t *)&color;
    asset_pic pic = { RD_TARGET_IMAGE(t), pw, ph, 0, 0, (float)pw, (float)ph };
    image_quad(&wk->out, m, r[0], r[1], r[2], r[3], &pic, true, c);
    return true;
}

static void draw2d__visit(draw2d__walk *wk, node_h n, mat parent, c_color color, const char *layer);
static void draw2d__children(draw2d__walk *wk, node_h n, mat m, c_color color, const char *layer) {   // (in their parent's `order`, if it has one: the last over the others)
    int k = 0;
    node_h *l = world_ordered(wk->w, n, &k);
    if (!l) { for (node_h ch = world_first(wk->w, n); ch.idx; ch = world_next(wk->w, ch)) draw2d__visit(wk, ch, m, color, layer); return; }
    for (int i = 0; i < k; i++) draw2d__visit(wk, l[i], m, color, layer);
    free(l);
}
static void visit_node(draw2d__walk *wk, node_h n, mat parent, c_color color, const char *layer) {
    world *w = wk->w;
    const c_hidden *hid = world_get(w, n, wk->k.hidden);
    if (hid && hid->on && !(n.idx == wk->ref_root.idx && n.gen == wk->ref_root.gen)) return;
    mat m = mul(parent, local(world_get(w, n, wk->k.transform)));
    const c_color *col = world_get(w, n, wk->k.color);
    if (col) color = *col;
    const value *lv = wk->k.layer >= 0 ? world_get_value(w, n, wk->k.layer) : NULL;
    if (lv && lv->kind == V_STR) layer = lv->s;   // (inherited)
    bool mine = (!wk->layer || !strcmp(layer, wk->layer)) && wk->inside;
    if (!mine) { draw2d__children(wk, n, m, color, layer); return; }
    if (wk->k.camera3d >= 0 && world_get_value(w, n, wk->k.camera3d)) { camera(wk, n, m); return; }   // (its subtree: 3D)
    const value *vv = wk->k_view >= 0 ? world_get_value(w, n, wk->k_view) : NULL;
    float vr[4] = { 0 };
    if (vv && !view2d(wk, n, m, color, vv, vr)) vv = NULL;
    const uint8_t *c = (const uint8_t *)&color;   // r, g, b, a
    const c_image *im = world_get(w, n, wk->k.image);
    float ir[4] = { 0 };
    asset_pic pic;
    if (im && image_of(wk, im, &pic, ir, anim_frame(wk, n))) {
        if (wk->picking) { if (inside(m, wk->px, wk->py, ir[0], ir[1], ir[2], ir[3], 0)) wk->hit = n; }
        else image_quad(&wk->out, m, ir[0], ir[1], ir[2], ir[3], &pic, im->smooth, im->color);
    } else im = NULL;
    bool spr = false;                     // (its `anim` names a .anim: that frame, its anchor at the node)
    if (!im) {
        const sprite_sheet *ss;
        int sa, sf;
        bool flip, smooth;
        if (sprite_shown(w, n, &ss, &sa, &sf, &flip, &smooth) && assets_get(wk->assets, ss->path, NULL, &pic)) {
            const sprite_frame *F = &ss->a[sa].f[sf];
            pic.x += (float)F->r[0]; pic.y += (float)F->r[1]; pic.fw = (float)(F->r[2] - F->r[0]); pic.fh = (float)(F->r[3] - F->r[1]);
            ir[0] = (float)-F->pivot[0]; ir[1] = (float)-F->pivot[1]; ir[2] = ir[0] + pic.fw; ir[3] = ir[1] + pic.fh;
            if (flip) { float x0 = ir[0]; ir[0] = -ir[2]; ir[2] = -x0; }
            if (wk->picking) { if (inside(m, wk->px, wk->py, ir[0], ir[1], ir[2], ir[3], 0)) wk->hit = n; }
            else image_quad(&wk->out, m, flip ? ir[2] : ir[0], ir[1], flip ? ir[0] : ir[2], ir[3], &pic, smooth, c);
            spr = true;
        }
    }
    const c_tilemap *tm = wk->k.tilemap >= 0 ? world_get(w, n, wk->k.tilemap) : NULL;
    float tr[4] = { 0 };
    if (tm && tilemap(wk, m, n, tm, tr)) {
        if (wk->picking && inside(m, wk->px, wk->py, tr[0], tr[1], tr[2], tr[3], 0)) wk->hit = n;
    } else tm = NULL;
    int kmi = world_kind(w, "map", false);   // map: an inline tile map (tmap_inline: { tileset, tile, rows }: a game's, generated)
    const value *mi = kmi >= 0 && world_has(w, n, kmi) ? world_get_value(w, n, kmi) : NULL;
    if (mi && !tm) {
        if (map_inline(wk, m, n, mi, tr)) { if (wk->picking && inside(m, wk->px, wk->py, tr[0], tr[1], tr[2], tr[3], 0)) wk->hit = n; }
    }
    const c_rect *rc = world_get(w, n, wk->k.rect);
    const c_circle *ci = world_get(w, n, wk->k.circle);
    if (rc) {
        float x0 = -rc->w / 2, y0 = -rc->h / 2, x1 = rc->w / 2, y1 = rc->h / 2;
        if (wk->picking) { if (inside(m, wk->px, wk->py, x0, y0, x1, y1, 0)) wk->hit = n; }
        else if (rc->fill) draw2d__quad(&wk->out, m, x0, y0, x1, y1, c);
        else draw2d__frame(&wk->out, m, x0, y0, x1, y1, wk->unit, c);
    }
    if (ci) {
        if (wk->picking) { if (inside(m, wk->px, wk->py, 0, 0, 0, 0, ci->r)) wk->hit = n; }
        else ring(&wk->out, m, ci->r, ci->n, ci->fill, wk->unit, c);
    }
    int ktr = world_kind(w, "tris", false);   // tris: triangles in its colour, [ax, ay, bx, by, cx, cy, ...] (Replay's)
    const value *tv = ktr >= 0 ? world_get_value(w, n, ktr) : NULL;
    if (tv && tv->kind == V_OBJ) tv = value_get(tv, "value");
    if (tv && tv->kind == V_LIST && tv->count >= 6) {
        int nt = tv->count / 6;
        for (int i = 0; i < nt; i++) {
            float p[6];
            bool ok = true;
            for (int j = 0; j < 6; j++) { const value *e = &tv->items[i * 6 + j]; if (e->kind != V_NUM) ok = false; else p[j] = (float)e->n; }
            if (!ok) continue;
            if (wk->picking) {            // (inside: the same side of each edge)
                float x = wk->px, y = wk->py, q[6];
                for (int j = 0; j < 3; j++) { q[j * 2] = m.a * p[j * 2] + m.b * p[j * 2 + 1] + m.c; q[j * 2 + 1] = m.d * p[j * 2] + m.e * p[j * 2 + 1] + m.f; }
                float d0 = (q[2] - q[0]) * (y - q[1]) - (q[3] - q[1]) * (x - q[0]), d1 = (q[4] - q[2]) * (y - q[3]) - (q[5] - q[3]) * (x - q[2]), d2 = (q[0] - q[4]) * (y - q[5]) - (q[1] - q[5]) * (x - q[4]);
                if ((d0 >= 0 && d1 >= 0 && d2 >= 0) || (d0 <= 0 && d1 <= 0 && d2 <= 0)) wk->hit = n;
            } else {
                use(&wk->out, (rd_image){ 0 }, false);
                draw2d__put(&wk->out, m, p[0], p[1], c); draw2d__put(&wk->out, m, p[2], p[3], c); draw2d__put(&wk->out, m, p[4], p[5], c);
            }
        }
    }
    int kli = world_kind(w, "lines", false);   // lines: a polyline in its colour, [x0, y0, x1, y1, ...] or { value: [...], loop, width } (Replay's)
    const value *lv2 = kli >= 0 ? world_get_value(w, n, kli) : NULL;
    if (lv2) {
        const value *pts = lv2->kind == V_OBJ ? value_get(lv2, "value") : lv2, *lp = lv2->kind == V_OBJ ? value_get(lv2, "loop") : NULL;
        const value *wd = lv2->kind == V_OBJ ? value_get(lv2, "width") : NULL;
        bool loop = lp && ((lp->kind == V_BOOL && lp->b) || (lp->kind == V_NUM && lp->n != 0));
        float t = (wd && wd->kind == V_NUM && wd->n > 0 ? (float)wd->n : 1) * wk->unit;
        int np = pts && pts->kind == V_LIST ? pts->count / 2 : 0;
        for (int i = 0; i + 1 < np + (loop && np > 2 ? 1 : 0); i++) {
            const value *a = &pts->items[i * 2], *b = &pts->items[((i + 1) % np) * 2];
            if (a[0].kind != V_NUM || a[1].kind != V_NUM || b[0].kind != V_NUM || b[1].kind != V_NUM) continue;
            float x0 = (float)a[0].n, y0 = (float)a[1].n, x1 = (float)b[0].n, y1 = (float)b[1].n;
            if (wk->picking) {            // (near the segment: 4 pixels)
                mat im = m;
                float qx0 = im.a * x0 + im.b * y0 + im.c, qy0 = im.d * x0 + im.e * y0 + im.f, qx1 = im.a * x1 + im.b * y1 + im.c, qy1 = im.d * x1 + im.e * y1 + im.f;
                float dx = qx1 - qx0, dy = qy1 - qy0, l2 = dx * dx + dy * dy, u = l2 > 0 ? ((wk->px - qx0) * dx + (wk->py - qy0) * dy) / l2 : 0;
                u = u < 0 ? 0 : u > 1 ? 1 : u;
                float ex = qx0 + u * dx - wk->px, ey = qy0 + u * dy - wk->py;
                if (ex * ex + ey * ey <= 16 * wk->unit * wk->unit) wk->hit = n;
            } else seg(&wk->out, m, x0, y0, x1, y1, t, c);
        }
    }
    int ksp = world_kind(w, "sprite", false);   // sprite: ASCII art (Replay's): { value (or items): ["..#..", ...], palette: { "#": [r, g, b] }, px }
    const value *spv = ksp >= 0 ? world_get_value(w, n, ksp) : NULL;
    if (spv) {
        const value *rows = spv->kind == V_OBJ ? (value_get(spv, "value") ? value_get(spv, "value") : value_get(spv, "items")) : spv, *pal = spv->kind == V_OBJ ? value_get(spv, "palette") : NULL;
        const value *pxv = spv->kind == V_OBJ ? value_get(spv, "px") : NULL;
        float px = pxv && pxv->kind == V_NUM && pxv->n > 0 ? (float)pxv->n : 1;
        int nr = rows && rows->kind == V_LIST ? rows->count : 0, nc = 0;
        for (int r = 0; r < nr; r++) if (rows->items[r].kind == V_STR) { int l = (int)strlen(rows->items[r].s); if (l > nc) nc = l; }
        float x0 = -nc * px / 2, y0 = -nr * px / 2;   // (centred on the node)
        if (wk->picking) { if (nr && inside(m, wk->px, wk->py, x0, y0, -x0, -y0, 0)) wk->hit = n; }
        else for (int r = 0; r < nr; r++) {
            if (rows->items[r].kind != V_STR) continue;
            const char *row = rows->items[r].s;
            for (int ci2 = 0; row[ci2]; ci2++) {
                char ch = row[ci2];
                if (ch == '.' || ch == ' ') continue;
                uint8_t col[4] = { c[0], c[1], c[2], c[3] };
                char key[2] = { ch, 0 };
                const value *pc = pal && pal->kind == V_OBJ ? value_get(pal, key) : NULL;
                for (int j = 0; pc && pc->kind == V_LIST && j < pc->count && j < 4; j++) if (pc->items[j].kind == V_NUM) col[j] = (uint8_t)(pc->items[j].n * c[j] / 255);
                use(&wk->out, (rd_image){ 0 }, false);
                draw2d__quad(&wk->out, m, x0 + ci2 * px, y0 + r * px, x0 + (ci2 + 1) * px, y0 + (r + 1) * px, col);
            }
        }
    }
    int kre = world_kind(w, "ref", false);   // ref: "/assets/ship": that node's drawing (its subtree) here, as an instance (Replay's)
    const value *rv = kre >= 0 ? world_get_value(w, n, kre) : NULL;
    if (rv && rv->kind == V_OBJ) rv = value_get(rv, "value");
    if (rv && rv->kind == V_STR && *rv->s && wk->refs < 8) {
        node_h tgt = world_at(w, rv->s);
        if (tgt.idx && !(tgt.idx == n.idx && tgt.gen == n.gen)) {
            node_h was_root = wk->ref_root, was_hit = wk->hit;
            bool was_in = wk->inside;
            wk->refs++; wk->ref_root = tgt; wk->inside = true;
            draw2d__visit(wk, tgt, m, color, layer);
            wk->refs--; wk->ref_root = was_root; wk->inside = was_in;
            if (wk->picking && !(wk->hit.idx == was_hit.idx && wk->hit.gen == was_hit.gen)) wk->hit = n;   // (picked: the instance)
        }
    }
    int kbu = wk->picking ? -1 : world_kind(w, "bullets", false);   // bullets: many of a sprite (Replay's): { value: a picture
    const value *bu = kbu >= 0 ? world_get_value(w, n, kbu) : NULL;    // (none: round dots), size, xy: [x, y...], color, rgb:
    if (bu && bu->kind == V_OBJ) {                                     // [0xRRGGBB...] and alpha: [0..1...] each its own
        const value *xy = value_get(bu, "xy"), *pic = value_get(bu, "value"), *sz = value_get(bu, "size"), *bc = value_get(bu, "color");
        const value *rgb = value_get(bu, "rgb"), *al = value_get(bu, "alpha"), *sl = value_get(bu, "s");   // (s: sizes, each its own)
        float size = sz && sz->kind == V_NUM ? (float)sz->n : 6, h = size / 2;
        uint8_t base[4] = { c[0], c[1], c[2], c[3] };
        for (int i = 0; bc && bc->kind == V_LIST && i < bc->count && i < 4; i++) if (bc->items[i].kind == V_NUM) base[i] = (uint8_t)(bc->items[i].n * c[i] / 255);
        asset_pic bp;
        bool has_pic = pic && pic->kind == V_STR && *pic->s && wk->assets && assets_get(wk->assets, pic->s, "", &bp);
        for (int i = 0; xy && xy->kind == V_LIST && i + 1 < xy->count; i += 2) {
            if (xy->items[i].kind != V_NUM || xy->items[i + 1].kind != V_NUM) continue;
            float x = (float)xy->items[i].n, y = (float)xy->items[i + 1].n;
            uint8_t col[4] = { base[0], base[1], base[2], base[3] };
            const value *ci = rgb && rgb->kind == V_LIST && i / 2 < rgb->count ? &rgb->items[i / 2] : NULL;
            if (ci && ci->kind == V_NUM) { unsigned v = (unsigned)ci->n; col[0] = (uint8_t)(v >> 16); col[1] = (uint8_t)(v >> 8); col[2] = (uint8_t)v; }
            const value *ss = sl && sl->kind == V_LIST && i / 2 < sl->count ? &sl->items[i / 2] : NULL;
            if (ss && ss->kind == V_NUM) h = (float)ss->n / 2; else h = size / 2;
            const value *ai = al && al->kind == V_LIST && i / 2 < al->count ? &al->items[i / 2] : NULL;
            if (ai && ai->kind == V_NUM) col[3] = (uint8_t)(col[3] * (ai->n < 0 ? 0 : ai->n > 1 ? 1 : ai->n));
            if (has_pic) image_quad(&wk->out, m, x - h, y - h, x + h, y + h, &bp, true, col);
            else { mat mm = mul(m, (mat){ 1, 0, x, 0, 1, y }); ring(&wk->out, mm, h, 10, true, wk->unit, col); }
        }
    }
    opt_menu *om = wk->k_options >= 0 && world_has(w, n, wk->k_options) ? gamemenu_of(w, n) : NULL;   // options: a menu (gamemenu.h), while it's open
    if (om && opt_menu_is_open(om) && !wk->picking && wk->assets) {
        static ui2d_ctx *u;
        if (!u) u = ui2d_new();
        float ppu = sqrtf(fabsf(m.a * m.e - m.b * m.d)) / wk->unit;   // (pixels a unit, here: its font baked so)
        const opt_def *od = opt_menu_def(om);
        int px = (int)(od->look.font_size * ppu + 0.5f);
        px = px < 6 ? 6 : px > 96 ? 96 : px;
        char ff[96] = "";
        if (strstr(od->look.font, ".ttf")) SDL_snprintf(ff, sizeof ff, od->look.font[0] == '/' ? "%s" : "/assets/%s", od->look.font);
        ui2d_font font;
        if (ui2d_rd_world_font(wk->assets, ff, px, &font)) {
            ui2d_begin(u, 4096, 4096, NULL);
            ui2d_set_aa(u, false);
            opt_menu_draw(om, u, &font, 2048, 2048, 1);   // (in the middle of ui2d's view: it clips to it)
            ui2d_end(u);
            int nv, nc;
            const ui2d_vertex *uv = ui2d_vertices(u, &nv);
            const ui2d_cmd *cm = ui2d_commands(u, &nc);
            uint8_t was = wk->out.blend;
            wk->out.blend = RD_BLEND_ALPHA;
            for (int i = 0; i < nc; i++) {
                use(&wk->out, (rd_image){ (uint32_t)cm[i].texture }, true);
                for (int j = cm[i].first; j < cm[i].first + cm[i].count && j < nv; j++) {
                    uint8_t col[4] = { uv[j].rgba[0], uv[j].rgba[1], uv[j].rgba[2], (uint8_t)(uv[j].rgba[3] * c[3] / 255) };
                    put_uv(&wk->out, m, uv[j].x - 2048, uv[j].y - 2048, uv[j].u, uv[j].v, col);
                }
            }
            wk->out.blend = was;
        }
    }
    const value *pv = !wk->picking && wk->k.particles >= 0 ? world_get_value(w, n, wk->k.particles) : NULL;
    if (pv) particles(wk, n, m, pv);
    const c_text *tx = world_get(w, n, wk->k.text);
    float txw = 0, txh = 0, txo = 0;   // (txo: where its left end is: its alignment)
    int kf = tx ? world_kind(w, "font", false) : -1;
    const value *fv = kf >= 0 ? world_get_value(w, n, kf) : NULL;
    const value *ff = fv ? value_get(fv, "file") : NULL, *fs = fv ? value_get(fv, "size") : NULL;
    if (tx && ff && ff->kind == V_STR && wk->assets) {   // TrueType (font.h): baked at the pixels it covers here
        float em = (fs && fs->kind == V_NUM ? (float)fs->n : 16) * (tx->size > 0 ? tx->size : 1);
        float ppu = sqrtf(fabsf(m.a * m.e - m.b * m.d)) / wk->unit;   // (pixels a unit, here)
        int px = (int)(em * ppu + 0.5f);
        font *f = font_get(wk->assets, ff->s, px);
        if (f) {
            static font_quad q[4096];
            float k = em / (px < 6 ? 6 : px > 256 ? 256 : px);   // (its pixels: units)
            int nq = font_layout(f, world_str(w, tx->value), q, 4096, &txw, &txh);
            txw *= k; txh *= k;
            const char *al = world_str(w, tx->align);   // ("center", "right": the node's x is its middle, its right end)
            float ox = !strcmp(al, "center") ? -txw / 2 : !strcmp(al, "right") ? -txw : 0;
            txo = ox;
            if (ox != 0) for (int i = 0; i < nq; i++) { q[i].x0 += ox / k; q[i].x1 += ox / k; }
            if (!wk->picking) {
                asset_pic pic = { font_image(f), 1, 1, 0, 0, 1, 1 };
                for (int i = 0; i < nq; i++) {
                    asset_pic g = pic;
                    g.x = q[i].u0; g.y = q[i].v0; g.fw = q[i].u1 - q[i].u0; g.fh = q[i].v1 - q[i].v0;
                    image_quad(&wk->out, m, q[i].x0 * k, q[i].y0 * k, q[i].x1 * k, q[i].y1 * k, &g, true, c);
                }
            }
            if (wk->picking && txw > 0 && inside(m, wk->px, wk->py, ox, 0, ox + txw, txh, 0)) wk->hit = n;
        }
    } else if (tx) {
        float size = tx->size > 0 ? tx->size : 1;
        const char *al = world_str(w, tx->align);
        mat mt = m;
        if (!strcmp(al, "center") || !strcmp(al, "right")) {   // (measured first: then drawn from its left end)
            text(&wk->out, m, world_str(w, tx->value), size, c, false, &txw, &txh);
            float ox = !strcmp(al, "center") ? -txw / 2 : -txw;
            mt.c += m.a * ox; mt.f += m.d * ox;
            txo = ox;
        }
        text(&wk->out, mt, world_str(w, tx->value), size, c, !wk->picking, &txw, &txh);
        if (wk->picking && txw > 0 && inside(mt, wk->px, wk->py, 0, 0, txw, txh, 0)) wk->hit = n;
    }
    if (!wk->picking && n.idx == wk->selected.idx && n.gen == wk->selected.gen && (rc || ci || txw > 0 || im || tm || vv)) {
        static const uint8_t sel[4] = { 255, 210, 64, 255 };
        float pad = 3 * wk->unit;
        uint8_t was = wk->out.blend;
        rd_shader was_sh = wk->out.shader;
        wk->out.blend = RD_BLEND_ALPHA;   // (the editor's marks: over, whatever the node blends by, drawn plain)
        wk->out.shader = (rd_shader){ 0 };
        if (vv && !im && !rc && !ci && !tm) draw2d__frame(&wk->out, m, vr[0] - pad, vr[1] - pad, vr[2] + pad, vr[3] + pad, 1.5f * wk->unit, sel);
        else if (tm && !im && !rc && !ci) draw2d__frame(&wk->out, m, tr[0] - pad, tr[1] - pad, tr[2] + pad, tr[3] + pad, 1.5f * wk->unit, sel);
        else if ((im || spr) && !rc && !ci) draw2d__frame(&wk->out, m, ir[0] - pad, ir[1] - pad, ir[2] + pad, ir[3] + pad, 1.5f * wk->unit, sel);
        else if (rc || ci) {
            float hw = rc ? rc->w / 2 : ci->r, hh = rc ? rc->h / 2 : ci->r;
            draw2d__frame(&wk->out, m, -hw - pad, -hh - pad, hw + pad, hh + pad, 1.5f * wk->unit, sel);
        } else draw2d__frame(&wk->out, m, txo - pad, -pad, txo + txw + pad, txh + pad, 1.5f * wk->unit, sel);
        wk->out.blend = was;
        wk->out.shader = was_sh;
    }
    draw2d__children(wk, n, m, color, layer);
}

// the game area: the view's, else /config's window component ({ w, h }), else 640 x 480
static void area(world *w, const draw2d_view *view, float *gw, float *gh) {
    *gw = view && view->w > 0 ? view->w : 0;
    *gh = view && view->h > 0 ? view->h : 0;
    int k = w ? world_kind(w, "window", false) : -1;
    const value *win = k >= 0 ? world_get_value(w, world_at(w, "/config"), k) : NULL;
    const value *vw = win ? value_get(win, "w") : NULL, *vh = win ? value_get(win, "h") : NULL;
    if (*gw <= 0) *gw = vw && vw->kind == V_NUM && vw->n > 0 ? (float)vw->n : 640;
    if (*gh <= 0) *gh = vh && vh->kind == V_NUM && vh->n > 0 ? (float)vh->n : 480;
}

// the layers, bottom to top: /data/layers' order component (["default", "fx", "hud"]); none: one, everything
static int layers(world *w, const char **out, int max) {
    int k = w ? world_kind(w, "order", false) : -1;
    const value *o = k >= 0 ? world_get_value(w, world_at(w, "/data/layers"), k) : NULL;
    int n = 0;
    for (int i = 0; o && o->kind == V_LIST && i < o->count && n < max; i++) if (o->items[i].kind == V_STR) out[n++] = o->items[i].s;
    return n;
}
// a node: its `blend` (inherited by its subtree) while it and its children are drawn
// a node's `material`: { shader: "/assets/wave.frag" (compiled: editor/tools/shaders.py), params: [up to 8 numbers] }
static void material_of(draw2d__walk *wk, const value *v) {
    const value *sh = v ? value_get(v, "shader") : NULL, *ps = v ? value_get(v, "params") : NULL;
    rd_shader s = { 0 };
    if (sh && sh->kind == V_STR && *sh->s && wk->assets) assets_shader(wk->assets, sh->s, &s);
    wk->out.shader = s;
    memset(wk->out.params, 0, sizeof wk->out.params);
    for (int i = 0; ps && ps->kind == V_LIST && i < ps->count && i < 8; i++) if (ps->items[i].kind == V_NUM) wk->out.params[i] = (float)ps->items[i].n;
}
static void draw2d__visit(draw2d__walk *wk, node_h n, mat parent, c_color color, const char *layer) {
    uint8_t was = wk->out.blend;
    rd_shader was_sh = wk->out.shader;
    float was_p[8];
    memcpy(was_p, wk->out.params, sizeof was_p);
    const value *mv = wk->k_material >= 0 && !wk->picking ? world_get_value(wk->w, n, wk->k_material) : NULL;
    if (mv) material_of(wk, mv);
    bool in = wk->inside;
    if (n.idx == wk->only.idx && n.gen == wk->only.gen) wk->inside = true;   // (a view's subtree: drawn from here)
    int b = wk->k_blend >= 0 ? draw2d_blend_of(world_get_value(wk->w, n, wk->k_blend)) : -1;
    if (b >= 0) wk->out.blend = (uint8_t)b;
    visit_node(wk, n, parent, color, layer);
    wk->out.blend = was;
    wk->out.shader = was_sh;
    memcpy(wk->out.params, was_p, sizeof was_p);
    wk->inside = in;
}

// the selected 2D node's gizmo: its matrix from the root (its parent's apart), lengths in target pixels (unit: units a pixel)
static bool gizmo2d(world *w, node_h sel, int mode, float unit, draw2d_gizmo2d *g) {
    if (!w || !sel.idx || !world_alive(w, sel) || sel.idx == world_root(w).idx) return false;
    kinds k = components_kinds(w);
    if (k.transform < 0 || !world_get(w, sel, k.transform)) return false;
    int k3 = world_kind(w, "transform3d", false);
    if ((k3 >= 0 && world_get(w, sel, k3)) || draw3d_camera_of(w, sel).idx) return false;   // (3D: its own gizmo)
    node_h chain[256];
    int len = 0;
    for (node_h p = world_parent(w, sel); p.idx && len < 256; p = world_parent(w, p)) chain[len++] = p;
    mat pm = { 1, 0, 0, 0, 1, 0 };
    for (int i = len - 1; i >= 0; i--) pm = mul(pm, local(world_get(w, chain[i], k.transform)));
    mat m = mul(pm, local(world_get(w, sel, k.transform)));
    g->o[0] = m.c; g->o[1] = m.f;
    g->unit = unit;
    float L = 72 * unit;
    for (int i = 0; i < 2; i++) {         // (Move: the parent's axes; Scale: its own)
        float ax = mode == DRAW2D_SCALE ? (i ? m.b : m.a) : (i ? pm.b : pm.a), ay = mode == DRAW2D_SCALE ? (i ? m.e : m.d) : (i ? pm.e : pm.d);
        float l = sqrtf(ax * ax + ay * ay);
        if (l < 1e-6f) { ax = i ? 0 : 1; ay = i ? 1 : 0; l = 1; }
        g->tip[i][0] = g->o[0] + ax / l * L; g->tip[i][1] = g->o[1] + ay / l * L;
    }
    g->ring = 56 * unit;
    float det = pm.a * pm.e - pm.b * pm.d;
    if (fabsf(det) < 1e-9f) det = 1e-9f;
    g->inv[0] = pm.e / det; g->inv[1] = -pm.b / det; g->inv[2] = -pm.d / det; g->inv[3] = pm.a / det;
    return true;
}
static void gizmo2d_draw(verts *o, const draw2d_view *v, const draw2d_gizmo2d *g) {
    static const uint8_t base[2][4] = { { 235, 80, 80, 255 }, { 90, 210, 100, 255 } };
    static const uint8_t hot[4] = { 255, 225, 90, 255 }, white[4] = { 235, 235, 235, 255 }, ringc[4] = { 245, 160, 60, 255 };
    mat id = { 1, 0, 0, 0, 1, 0 };
    float u = g->unit, t = 2.2f * u, hs = 4 * u;
    int lit = v->gizmo_hot;
    o->blend = RD_BLEND_ALPHA;
    o->shader = (rd_shader){ 0 };
    if (v->gizmo == DRAW2D_ROTATE) {      // a ring round it, a spoke to the mouse's side: its turn
        const uint8_t *c = lit ? hot : ringc;
        for (int k = 0; k < 48; k++) {
            float a0 = 2 * 3.14159265f * k / 48, a1 = 2 * 3.14159265f * (k + 1) / 48;
            seg(o, id, g->o[0] + cosf(a0) * g->ring, g->o[1] + sinf(a0) * g->ring, g->o[0] + cosf(a1) * g->ring, g->o[1] + sinf(a1) * g->ring, t, c);
        }
        draw2d__quad(o, id, g->o[0] - hs * 0.6f, g->o[1] - hs * 0.6f, g->o[0] + hs * 0.6f, g->o[1] + hs * 0.6f, white);
        return;
    }
    for (int i = 0; i < 2; i++) {
        const uint8_t *c = lit == i + 1 || lit == 4 ? hot : base[i];
        seg(o, id, g->o[0], g->o[1], g->tip[i][0], g->tip[i][1], t, c);
        if (v->gizmo == DRAW2D_SCALE) {
            float b = hs * 1.4f;
            draw2d__quad(o, id, g->tip[i][0] - b, g->tip[i][1] - b, g->tip[i][0] + b, g->tip[i][1] + b, c);
        } else {
            float dx = g->tip[i][0] - g->o[0], dy = g->tip[i][1] - g->o[1], l = sqrtf(dx * dx + dy * dy);
            if (l < 1e-6f) continue;
            dx /= l; dy /= l;
            float h = hs * 2.6f, wdt = hs * 1.3f, bx = g->tip[i][0] - dx * h, by = g->tip[i][1] - dy * h;
            seg(o, id, g->tip[i][0], g->tip[i][1], bx - dy * wdt, by + dx * wdt, t, c);
            seg(o, id, g->tip[i][0], g->tip[i][1], bx + dy * wdt, by - dx * wdt, t, c);
            seg(o, id, bx - dy * wdt, by + dx * wdt, bx + dy * wdt, by - dx * wdt, t, c);
        }
    }
    {                                     // the square between both axes (the 3D gizmo's plane square): Move both ways, Scale both
        float ax = g->tip[0][0] - g->o[0], ay = g->tip[0][1] - g->o[1], bx = g->tip[1][0] - g->o[0], by = g->tip[1][1] - g->o[1];
        mat pm = { ax, bx, g->o[0], ay, by, g->o[1] };
        const uint8_t *qc = lit == 4 ? hot : (const uint8_t *)"\x50\x82\xff\xff";
        uint8_t fill[4] = { qc[0], qc[1], qc[2], (uint8_t)(lit == 4 ? 190 : 100) };
        draw2d__quad(o, pm, GZ_P0, GZ_P0, GZ_P1, GZ_P1, fill);
        float xs[4] = { GZ_P0, GZ_P1, GZ_P1, GZ_P0 }, ys[4] = { GZ_P0, GZ_P0, GZ_P1, GZ_P1 };
        for (int k = 0; k < 4; k++) {
            int q = (k + 1) % 4;
            seg(o, id, pm.a * xs[k] + pm.b * ys[k] + pm.c, pm.d * xs[k] + pm.e * ys[k] + pm.f, pm.a * xs[q] + pm.b * ys[q] + pm.c, pm.d * xs[q] + pm.e * ys[q] + pm.f, u * 1.2f, qc);
        }
    }
    float b = hs * (v->gizmo == DRAW2D_SCALE ? 1.6f : 2.2f);   // (the middle: Move both ways, Scale evenly)
    const uint8_t *c = lit == 4 ? hot : white;
    if (v->gizmo == DRAW2D_SCALE) draw2d__quad(o, id, g->o[0] - b, g->o[1] - b, g->o[0] + b, g->o[1] + b, c);
    else {
        uint8_t f[4] = { c[0], c[1], c[2], 70 };
        draw2d__quad(o, id, g->o[0] - b, g->o[1] - b, g->o[0] + b, g->o[1] + b, f);
        seg(o, id, g->o[0] - b, g->o[1] - b, g->o[0] + b, g->o[1] - b, u * 1.5f, c); seg(o, id, g->o[0] + b, g->o[1] - b, g->o[0] + b, g->o[1] + b, u * 1.5f, c);
        seg(o, id, g->o[0] + b, g->o[1] + b, g->o[0] - b, g->o[1] + b, u * 1.5f, c); seg(o, id, g->o[0] - b, g->o[1] + b, g->o[0] - b, g->o[1] - b, u * 1.5f, c);
    }
}

static void walk_all(draw2d__walk *wk, world *w) {
    const char *ls[16];
    int nl = layers(w, ls, 16);
    if (!nl) { wk->layer = NULL; draw2d__visit(wk, world_root(w), (mat){ 1, 0, 0, 0, 1, 0 }, (c_color){ 255, 255, 255, 255 }, "default"); return; }
    for (int i = 0; i < nl; i++) { wk->layer = ls[i]; draw2d__visit(wk, world_root(w), (mat){ 1, 0, 0, 0, 1, 0 }, (c_color){ 255, 255, 255, 255 }, "default"); }
}

static float draw2d__fit(float tw, float th, float gw, float gh) { return fminf(tw / gw, th / gh); }   // pixels a unit

void draw2d(rd_backend *rd, rd_target t, world *w, const draw2d_view *view) {
    int tw, th;
    rd->target_size(rd, t, &tw, &th);
    float gw, gh;
    area(w, view, &gw, &gh);
    float s = draw2d__fit((float)tw, (float)th, gw, gh);
    static verts out;                     // kept between frames: no allocation once it's big enough
    draw2d__walk wk = { .view = view, .w = w, .k = w ? components_kinds(w) : (kinds){ 0 }, .k_blend = w ? world_kind(w, "blend", false) : -1, .k_view = w ? world_kind(w, "view2d", false) : -1, .k_material = w ? world_kind(w, "material", false) : -1, .k_options = w ? world_kind(w, "options", false) : -1,
                .time = view && view->time > 0 ? (float)view->time : (float)(fx_now() / 1000000 % 3600000) / 1000.0f, .inside = true, .out = out, .assets = view ? view->assets : NULL,
                .selected = view ? view->selected : NODE_NONE, .unit = s > 0 ? 1 / s : 1, .gw = gw, .gh = gh };
    wk.out.n = 0; wk.out.nruns = 0; wk.out.blend = RD_BLEND_ALPHA; wk.out.shader = (rd_shader){ 0 };
    draw3d_time = wk.time;
    static const uint8_t bg[4] = { 18, 20, 27, 255 };
    draw2d__quad(&wk.out, (mat){ 1, 0, 0, 0, 1, 0 }, -gw / 2, -gh / 2, gw / 2, gh / 2, bg);   // the game area
    if (w) walk_all(&wk, w);
    const debug_line *dl;                 // the systems' 2D debug lines, over the game
    int ndl = debug_lines(&dl);
    wk.out.blend = RD_BLEND_ALPHA; wk.out.shader = (rd_shader){ 0 };
    for (int i = 0; i < ndl; i++)
        if (!dl[i].d3) seg(&wk.out, (mat){ 1, 0, 0, 0, 1, 0 }, dl[i].a[0], dl[i].a[1], dl[i].b[0], dl[i].b[1], 1.5f * wk.unit, dl[i].rgba);
    if (view && view->gizmo2d && view->grid2d > 0 && wk.unit > 0) {   // the 2D grid at the snap step: doubled until 8 points apart, its finer lines fading in
        float pu = view->gizmo_unit > 0 ? view->gizmo_unit : 1, step = view->grid2d;
        while (step / wk.unit < 8 * pu && step < 1e6f) step *= 2;
        float fine = SDL_clamp((step / wk.unit / pu - 8) / 16, 0, 1);
        wk.out.blend = RD_BLEND_ALPHA; wk.out.shader = (rd_shader){ 0 };
        for (int axis = 0; axis < 2; axis++) {
            float lo = axis ? -gh / 2 : -gw / 2, hi = axis ? gh / 2 : gw / 2;
            for (float t = SDL_ceilf(lo / step) * step; t <= hi; t += step) {
                int k = (int)SDL_lroundf(t / step);
                bool major = k % 4 == 0;
                uint8_t c[4] = { 255, 255, 255, (uint8_t)(major ? 60 : 12 + 30 * fine) };
                if (!axis) seg(&wk.out, (mat){ 1, 0, 0, 0, 1, 0 }, t, -gh / 2, t, gh / 2, wk.unit, c);
                else seg(&wk.out, (mat){ 1, 0, 0, 0, 1, 0 }, -gw / 2, t, gw / 2, t, wk.unit, c);
            }
        }
    }
    draw2d_gizmo2d g2;                    // the selected 2D node's gizmo, over the game
    if (view && view->gizmo2d && gizmo2d(w, view->selected, view->gizmo, wk.unit, &g2)) gizmo2d_draw(&wk.out, view, &g2);
    // outside the game area: the target's background again (what crosses an edge is cut there)
    float ex = tw / s, ey = th / s;       // (the target, in units: more than enough)
    static const uint8_t outside[4] = { 13, 14, 18, 255 };
    mat id = { 1, 0, 0, 0, 1, 0 };
    draw2d__quad(&wk.out, id, -ex, -ey, ex, -gh / 2, outside); draw2d__quad(&wk.out, id, -ex, gh / 2, ex, ey, outside);
    draw2d__quad(&wk.out, id, -ex, -gh / 2, -gw / 2, gh / 2, outside); draw2d__quad(&wk.out, id, gw / 2, -gh / 2, ex, gh / 2, outside);
    out = wk.out;
    // units (y down) -> clip space (y up); an item a run of one image
    static rd_item *items;
    static int capitems;
    int ni = items_of(&out, 2 * s / tw, -2 * s / th, 0, 0, &items, &capitems);
    rd->pass(rd, &(rd_pass){ .target = t, .clear = true, .clear_rgba = { 0.05f, 0.055f, 0.07f, 1 }, .time = wk.time, .items = items, .count = ni });
}

node_h draw2d_pick(world *w, const draw2d_view *view, int tw, int th, float px, float py) {
    float gw, gh;
    if (!w) return NODE_NONE;
    area(w, view, &gw, &gh);
    float s = draw2d__fit((float)tw, (float)th, gw, gh);
    if (s <= 0) return NODE_NONE;
    draw2d__walk wk = { .view = view, .w = w, .k = components_kinds(w), .k_blend = world_kind(w, "blend", false), .k_view = world_kind(w, "view2d", false), .k_options = -1, .inside = true, .assets = view ? view->assets : NULL, .picking = true, .px = (px - tw / 2.0f) / s, .py = (py - th / 2.0f) / s,
                .unit = 1 / s, .gw = gw, .gh = gh };
    walk_all(&wk, w);                     // (the last hit: the topmost)
    return wk.hit;
}

bool draw2d_gizmo_of(world *w, const draw2d_view *view, int tw, int th, draw2d_gizmo *out) {
    if (!w || !view || !view->selected.idx || !world_alive(w, view->selected)) return false;
    node_h cam = draw3d_camera_of(w, view->selected);
    if (!cam.idx) return false;
    float gw, gh;
    area(w, view, &gw, &gh);
    float s = draw2d__fit((float)tw, (float)th, gw, gh);
    cam3d c;
    if (s <= 0 || !camera_of(w, view, cam, gw, gh, &c)) return false;
    kinds k = components_kinds(w);        // the camera node's 2D matrix: its transforms from the root, then to pixels
    mat m = { 1, 0, 0, 0, 1, 0 };
    node_h chain[256];
    int len = 0;
    for (node_h p = cam; p.idx && len < 256; p = world_parent(w, p)) chain[len++] = p;
    for (int i = len - 1; i >= 0; i--) m = mul(m, local(world_get(w, chain[i], k.transform)));
    m = mul((mat){ s, 0, tw / 2.0f, 0, s, th / 2.0f }, m);
    return gizmo3(w, view, cam, &c, (float[6]){ m.a, m.b, m.c, m.d, m.e, m.f }, view->gizmo_unit > 0 ? view->gizmo_unit : 1, out);
}

bool draw2d_gizmo2d_of(world *w, const draw2d_view *view, int tw, int th, draw2d_gizmo2d *out) {
    if (!w || !view) return false;
    float gw, gh;
    area(w, view, &gw, &gh);
    float s = draw2d__fit((float)tw, (float)th, gw, gh);
    return s > 0 && gizmo2d(w, view->selected, view->gizmo, 1 / s, out);
}

void draw2d_to_world(world *w, const draw2d_view *view, int tw, int th, float px, float py, float *x, float *y) {
    float gw, gh;
    area(w, view, &gw, &gh);
    float s = draw2d__fit((float)tw, (float)th, gw, gh);
    if (s <= 0) s = 1;
    *x = (px - tw / 2.0f) / s;
    *y = (py - th / 2.0f) / s;
}

node_h draw2d_ground(world *w, const draw2d_view *view, int tw, int th, float px, float py, float at[3]) {
    float gw, gh;
    if (!w) return NODE_NONE;
    area(w, view, &gw, &gh);
    float s = draw2d__fit((float)tw, (float)th, gw, gh);
    if (s <= 0) return NODE_NONE;
    draw2d__walk wk = { .view = view, .w = w, .k = components_kinds(w), .k_blend = world_kind(w, "blend", false), .k_view = world_kind(w, "view2d", false), .k_options = -1, .inside = true, .assets = view ? view->assets : NULL, .picking = true, .px = (px - tw / 2.0f) / s, .py = (py - th / 2.0f) / s,
                .unit = 1 / s, .gw = gw, .gh = gh, .ground = true };
    walk_all(&wk, w);
    if (wk.ground_cam.idx) memcpy(at, wk.ground_at, sizeof wk.ground_at);
    return wk.ground_cam;
}
