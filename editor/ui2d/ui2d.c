// ui2d.c: a 2D drawing and interaction library (ui2d.h). Public domain (unlicense).
#include "ui2d.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { XFORMS = 32, CLIPS = 64 };
typedef struct xform { float dx, dy, s; } xform;
typedef struct box { float x0, y0, x1, y1; } box;   // (the view's pixels)

typedef struct layer { ui2d_vertex *v; int nv, capv; ui2d_cmd *cmd; int nc, capc; } layer;

struct ui2d_ctx {
    layer ly[UI2D_LAYERS];                // (drawn in order: merged into the first at ui2d_end)
    int cur, base;
    float w, h;
    xform xf[XFORMS];
    int nxf;
    box clip[CLIPS];
    int nclip;
    bool aa;
    ui2d_stats st;
    ui2d_input in, prev;
    uint64_t hot, next_hot, active, last_click_id;
    int next_hot_layer;                   // (the layer of what's hot next: a higher layer's wins over what's drawn after it)
    int inert;                            // (> 0: what's drawn takes no input: ui2d_set_inert)
    int active_button;
    ui2d_vec2 press;                      // (the view's pixels)
    double last_click;
    ui2d_vec2 *path, *norm;
    int npath, cappath;
    float alpha;                          // (ui2d_set_alpha: what's drawn now faded by it)
};

ui2d_ctx *ui2d_new(void) {
    ui2d_ctx *u = (ui2d_ctx *)calloc(1, sizeof *u);
    if (u) u->aa = true;
    return u;
}

void ui2d_free(ui2d_ctx *u) {
    if (!u) return;
    for (int i = 0; i < UI2D_LAYERS; i++) { free(u->ly[i].v); free(u->ly[i].cmd); }
    free(u->path); free(u->norm);
    free(u);
}

void ui2d_set_aa(ui2d_ctx *u, bool on) { u->aa = on; }
int ui2d_set_inert(ui2d_ctx *u, int inert) { int was = u->inert; u->inert = inert < 0 ? 0 : inert; return was; }
float ui2d_set_alpha(ui2d_ctx *u, float a) { float was = u->alpha; u->alpha = a < 0 ? 0 : a > 1 ? 1 : a; return was; }

void ui2d_begin(ui2d_ctx *u, float w, float h, const ui2d_input *in) {
    u->base = 0;
    for (int i = 0; i < UI2D_LAYERS; i++) u->ly[i].nv = u->ly[i].nc = 0;
    u->cur = 0;
    memset(&u->st, 0, sizeof u->st);
    u->w = w; u->h = h;
    u->nxf = 1;
    u->xf[0] = (xform){ 0, 0, 1 };
    u->nclip = 1;
    u->clip[0] = (box){ 0, 0, w, h };
    u->alpha = 1;
    u->prev = u->in;
    if (in) u->in = *in; else memset(&u->in, 0, sizeof u->in);
    u->next_hot = 0;
    u->next_hot_layer = 0;
    u->inert = 0;
}

void ui2d_end(ui2d_ctx *u) {
    u->hot = u->next_hot;
    if (u->active && !u->in.down[u->active_button]) u->active = 0;   // (released without its item asking)
    layer *L = &u->ly[0];
    for (int i = 1; i < UI2D_LAYERS; i++) {   // the layers above, after the first (their commands' vertices moved along)
        layer *M = &u->ly[i];
        if (!M->nv) continue;
        if (L->nv + M->nv > L->capv) { L->capv = L->nv + M->nv + 4096; L->v = (ui2d_vertex *)realloc(L->v, sizeof *L->v * L->capv); }
        if (L->nc + M->nc > L->capc) { L->capc = L->nc + M->nc + 64; L->cmd = (ui2d_cmd *)realloc(L->cmd, sizeof *L->cmd * L->capc); }
        memcpy(L->v + L->nv, M->v, sizeof *M->v * M->nv);
        for (int c = 0; c < M->nc; c++) if (M->cmd[c].count) { L->cmd[L->nc] = M->cmd[c]; L->cmd[L->nc++].first += L->nv; }
        L->nv += M->nv;
        M->nv = M->nc = 0;
    }
    u->cur = 0;
    u->st.vertices = L->nv;
    u->st.commands = L->nc;
}

void ui2d_layer(ui2d_ctx *u, int n) { n += u->base; u->cur = n < 0 ? 0 : n >= UI2D_LAYERS ? UI2D_LAYERS - 1 : n; }
int ui2d_layer_base(ui2d_ctx *u, int base) { int was = u->base; u->base = base; ui2d_layer(u, u->cur - was); return was; }
int ui2d_get_layer(const ui2d_ctx *u) { return u->cur; }

const ui2d_vertex *ui2d_vertices(const ui2d_ctx *u, int *count) { if (count) *count = u->ly[0].nv; return u->ly[0].v; }
const ui2d_cmd *ui2d_commands(const ui2d_ctx *u, int *count) { if (count) *count = u->ly[0].nc; return u->ly[0].cmd; }
ui2d_stats ui2d_get_stats(const ui2d_ctx *u) { return u->st; }

// ---- the transform and the clip ---------------------------------------------------------------------------------

static xform *ui2d__X(ui2d_ctx *u) { return &u->xf[u->nxf - 1]; }
static ui2d_vec2 tv(const ui2d_ctx *u, ui2d_vec2 p) {
    const xform *x = &u->xf[u->nxf - 1];
    return (ui2d_vec2){ p.x * x->s + x->dx, p.y * x->s + x->dy };
}

void ui2d_push_transform(ui2d_ctx *u, float dx, float dy, float scale) {
    if (u->nxf >= XFORMS) return;
    xform *p = ui2d__X(u);
    u->xf[u->nxf++] = (xform){ dx * p->s + p->dx, dy * p->s + p->dy, scale * p->s };
}
void ui2d_pop_transform(ui2d_ctx *u) { if (u->nxf > 1) u->nxf--; }
ui2d_vec2 ui2d_to_view(const ui2d_ctx *u, ui2d_vec2 p) { return tv(u, p); }
ui2d_vec2 ui2d_from_view(const ui2d_ctx *u, ui2d_vec2 p) {
    const xform *x = &u->xf[u->nxf - 1];
    return (ui2d_vec2){ (p.x - x->dx) / x->s, (p.y - x->dy) / x->s };
}
float ui2d_scale(const ui2d_ctx *u) { return u->xf[u->nxf - 1].s; }

static box to_box(const ui2d_ctx *u, ui2d_rect r) {
    ui2d_vec2 a = tv(u, (ui2d_vec2){ r.x, r.y }), b = tv(u, (ui2d_vec2){ r.x + r.w, r.y + r.h });
    return (box){ fminf(a.x, b.x), fminf(a.y, b.y), fmaxf(a.x, b.x), fmaxf(a.y, b.y) };
}
static box meet(box a, box b) { return (box){ fmaxf(a.x0, b.x0), fmaxf(a.y0, b.y0), fminf(a.x1, b.x1), fminf(a.y1, b.y1) }; }
static bool empty(box b) { return b.x1 <= b.x0 || b.y1 <= b.y0; }
static const box *C(const ui2d_ctx *u) { return &u->clip[u->nclip - 1]; }

bool ui2d_push_clip(ui2d_ctx *u, ui2d_rect r) {
    box b = meet(*C(u), to_box(u, r));
    if (u->nclip < CLIPS) u->clip[u->nclip++] = b;
    else u->clip[u->nclip - 1] = b;       // (too deep: the innermost replaced)
    if (empty(b)) { u->st.skipped++; return false; }
    return true;
}
void ui2d_pop_clip(ui2d_ctx *u) { if (u->nclip > 1) u->nclip--; }

bool ui2d_visible(ui2d_ctx *u, ui2d_rect r) {
    if (empty(meet(*C(u), to_box(u, r)))) { u->st.skipped++; return false; }
    return true;
}

ui2d_rect ui2d_clip_rect(const ui2d_ctx *u) {
    box b = *C(u);
    ui2d_vec2 a = ui2d_from_view(u, (ui2d_vec2){ b.x0, b.y0 }), c = ui2d_from_view(u, (ui2d_vec2){ b.x1, b.y1 });
    return (ui2d_rect){ a.x, a.y, c.x - a.x, c.y - a.y };
}

// ---- output: triangles, cut at the clip ------------------------------------------------------------------------

enum { OUT, IN, ACROSS };

static int classify(ui2d_ctx *u, box b) {   // a primitive's bounds against the clip
    u->st.submitted++;
    const box *c = C(u);
    if (b.x1 < c->x0 || b.y1 < c->y0 || b.x0 > c->x1 || b.y0 > c->y1 || empty(*c)) { u->st.culled++; return OUT; }
    if (b.x0 >= c->x0 && b.y0 >= c->y0 && b.x1 <= c->x1 && b.y1 <= c->y1) return IN;
    return ACROSS;
}

static void texture(ui2d_ctx *u, uintptr_t t) {
    layer *L = &u->ly[u->cur];
    if (L->nc && L->cmd[L->nc - 1].texture == t) return;
    if (L->nc && L->cmd[L->nc - 1].count == 0) { L->cmd[L->nc - 1].texture = t; return; }
    if (L->nc == L->capc) { L->capc = L->capc ? L->capc * 2 : 64; L->cmd = (ui2d_cmd *)realloc(L->cmd, sizeof *L->cmd * L->capc); }
    L->cmd[L->nc++] = (ui2d_cmd){ t, L->nv, 0 };
}

static void ui2d__put(ui2d_ctx *u, const ui2d_vertex *a, const ui2d_vertex *b, const ui2d_vertex *c) {
    layer *L = &u->ly[u->cur];
    if (L->nv + 3 > L->capv) { L->capv = L->capv ? L->capv * 2 : 4096; L->v = (ui2d_vertex *)realloc(L->v, sizeof *L->v * L->capv); }
    L->v[L->nv++] = *a; L->v[L->nv++] = *b; L->v[L->nv++] = *c;
    if (u->alpha < 1) for (int i = 1; i <= 3; i++) L->v[L->nv - i].rgba[3] = (uint8_t)(L->v[L->nv - i].rgba[3] * u->alpha + 0.5f);
    L->cmd[L->nc - 1].count += 3;
}

static ui2d_vertex lerp(const ui2d_vertex *a, const ui2d_vertex *b, float t) {
    ui2d_vertex r;
    r.x = a->x + (b->x - a->x) * t; r.y = a->y + (b->y - a->y) * t;
    r.u = a->u + (b->u - a->u) * t; r.v = a->v + (b->v - a->v) * t;
    for (int i = 0; i < 4; i++) r.rgba[i] = (uint8_t)(a->rgba[i] + (b->rgba[i] - a->rgba[i]) * t + 0.5f);
    return r;
}

static void ui2d__tri(ui2d_ctx *u, int mode, ui2d_vertex a, ui2d_vertex b, ui2d_vertex c) {
    if (mode == IN) { ui2d__put(u, &a, &b, &c); return; }
    const box *k = C(u);
    float x0 = fminf(a.x, fminf(b.x, c.x)), x1 = fmaxf(a.x, fmaxf(b.x, c.x)), y0 = fminf(a.y, fminf(b.y, c.y)), y1 = fmaxf(a.y, fmaxf(b.y, c.y));
    if (x1 <= k->x0 || y1 <= k->y0 || x0 >= k->x1 || y0 >= k->y1) return;
    if (x0 >= k->x0 && y0 >= k->y0 && x1 <= k->x1 && y1 <= k->y1) { ui2d__put(u, &a, &b, &c); return; }
    u->st.cut++;
    ui2d_vertex p[9] = { a, b, c }, q[9];   // (Sutherland-Hodgman, edge by edge: at most 3 + 4 points)
    int n = 3;
    for (int e = 0; e < 4 && n; e++) {
        int m = 0;
        for (int i = 0; i < n; i++) {
            const ui2d_vertex *s = &p[i], *t = &p[(i + 1) % n];
            float ds = e == 0 ? s->x - k->x0 : e == 1 ? k->x1 - s->x : e == 2 ? s->y - k->y0 : k->y1 - s->y;
            float dt = e == 0 ? t->x - k->x0 : e == 1 ? k->x1 - t->x : e == 2 ? t->y - k->y0 : k->y1 - t->y;
            if (ds >= 0) q[m++] = *s;
            if ((ds >= 0) != (dt >= 0)) q[m++] = lerp(s, t, ds / (ds - dt));
        }
        n = m;
        memcpy(p, q, sizeof *p * n);
    }
    for (int i = 1; i + 1 < n; i++) ui2d__put(u, &p[0], &p[i], &p[i + 1]);
}

static ui2d_vertex V(float x, float y, ui2d_color c) { return (ui2d_vertex){ x, y, 0, 0, { c.r, c.g, c.b, c.a } }; }
static ui2d_color fade(ui2d_color c) { c.a = 0; return c; }

static void path_reserve(ui2d_ctx *u, int n) {
    if (n <= u->cappath) return;
    u->cappath = n * 2;
    u->path = (ui2d_vec2 *)realloc(u->path, sizeof *u->path * u->cappath);
    u->norm = (ui2d_vec2 *)realloc(u->norm, sizeof *u->norm * u->cappath);
}
static box path_box(const ui2d_vec2 *p, int n, float pad) {
    box b = { 1e30f, 1e30f, -1e30f, -1e30f };
    for (int i = 0; i < n; i++) { b.x0 = fminf(b.x0, p[i].x); b.y0 = fminf(b.y0, p[i].y); b.x1 = fmaxf(b.x1, p[i].x); b.y1 = fmaxf(b.y1, p[i].y); }
    b.x0 -= pad; b.y0 -= pad; b.x1 += pad; b.y1 += pad;
    return b;
}

// a convex polygon (the view's pixels), its fringe outside when aa
static void fill_path(ui2d_ctx *u, const ui2d_vec2 *p, int n, ui2d_color c) {
    if (n < 3) return;
    int mode = classify(u, path_box(p, n, u->aa ? 1 : 0));
    if (mode == OUT) return;
    texture(u, 0);
    if (!u->aa) { for (int i = 1; i + 1 < n; i++) ui2d__tri(u, mode, V(p[0].x, p[0].y, c), V(p[i].x, p[i].y, c), V(p[i + 1].x, p[i + 1].y, c)); return; }
    float area = 0;
    for (int i = 0; i < n; i++) { const ui2d_vec2 *a = &p[i], *b = &p[(i + 1) % n]; area += a->x * b->y - b->x * a->y; }
    float side = area >= 0 ? 1 : -1;      // (the outside of each edge, whichever way it winds)
    path_reserve(u, n);
    ui2d_vec2 *nm = u->norm;
    for (int i = 0; i < n; i++) {
        const ui2d_vec2 *a = &p[i], *b = &p[(i + 1) % n];
        float dx = b->x - a->x, dy = b->y - a->y, l = sqrtf(dx * dx + dy * dy);
        if (l > 0) { dx /= l; dy /= l; }
        nm[i] = (ui2d_vec2){ dy * side, -dx * side };
    }
    ui2d_vec2 in_[256], out[256];
    ui2d_vec2 *pin = n <= 256 ? in_ : (ui2d_vec2 *)malloc(sizeof *pin * n), *pout = n <= 256 ? out : (ui2d_vec2 *)malloc(sizeof *pout * n);
    for (int i = 0; i < n; i++) {
        ui2d_vec2 n0 = nm[(i + n - 1) % n], n1 = nm[i];
        float mx = (n0.x + n1.x) * 0.5f, my = (n0.y + n1.y) * 0.5f, d2 = mx * mx + my * my;
        if (d2 > 1e-6f) { float k = 1 / d2; if (k > 100) k = 100; mx *= k; my *= k; }
        pin[i] = (ui2d_vec2){ p[i].x - mx * 0.5f, p[i].y - my * 0.5f };
        pout[i] = (ui2d_vec2){ p[i].x + mx * 0.5f, p[i].y + my * 0.5f };
    }
    ui2d_color z = fade(c);
    for (int i = 1; i + 1 < n; i++) ui2d__tri(u, mode, V(pin[0].x, pin[0].y, c), V(pin[i].x, pin[i].y, c), V(pin[i + 1].x, pin[i + 1].y, c));
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        ui2d__tri(u, mode, V(pin[i].x, pin[i].y, c), V(pin[j].x, pin[j].y, c), V(pout[j].x, pout[j].y, z));
        ui2d__tri(u, mode, V(pin[i].x, pin[i].y, c), V(pout[j].x, pout[j].y, z), V(pout[i].x, pout[i].y, z));
    }
    if (pin != in_) free(pin);
    if (pout != out) free(pout);
}

// a thick line through points (the view's pixels): mitred joins, its edges fringed when aa
static void stroke_path(ui2d_ctx *u, const ui2d_vec2 *p, int n, bool closed, float th, ui2d_color c) {
    if (n < 2) return;
    if (th < 1) { c.a = (uint8_t)(c.a * fmaxf(th, 0)); th = 1; }   // (thinner: a pixel, fainter)
    if (!c.a) return;
    int mode = classify(u, path_box(p, n, th * 0.5f + 2));
    if (mode == OUT) return;
    texture(u, 0);
    int segs = closed ? n : n - 1;
    path_reserve(u, n);
    ui2d_vec2 *sn = u->norm;               // each segment's normal
    for (int i = 0; i < segs; i++) {
        const ui2d_vec2 *a = &p[i], *b = &p[(i + 1) % n];
        float dx = b->x - a->x, dy = b->y - a->y, l = sqrtf(dx * dx + dy * dy);
        if (l > 0) { dx /= l; dy /= l; }
        sn[i] = (ui2d_vec2){ dy, -dx };
    }
    float h = th * 0.5f, f = u->aa ? 1 : 0;
    ui2d_color z = fade(c);
    ui2d_vec2 prev_m = { 0, 0 };
    for (int i = 0; i <= segs; i++) {
        int k = closed ? i % n : i;
        ui2d_vec2 m;                       // the vertex's miter
        if (!closed && k == 0) m = sn[0];
        else if (!closed && k == n - 1) m = sn[segs - 1];
        else {
            ui2d_vec2 n0 = sn[(k + segs - 1) % segs], n1 = sn[k % segs];
            float mx = (n0.x + n1.x) * 0.5f, my = (n0.y + n1.y) * 0.5f, d2 = mx * mx + my * my;
            if (d2 > 1e-6f) { float q = 1 / d2; if (q > 4) q = 4; mx *= q; my *= q; } else { mx = n1.x; my = n1.y; }
            m = (ui2d_vec2){ mx, my };
        }
        if (i > 0) {                       // the segment from the previous vertex to this one
            const ui2d_vec2 *a = &p[(i - 1) % n], *b = &p[k];
            ui2d_vec2 ma = prev_m, mb = m;
            ui2d_vertex a_in0 = V(a->x + ma.x * h, a->y + ma.y * h, c), a_in1 = V(a->x - ma.x * h, a->y - ma.y * h, c);
            ui2d_vertex b_in0 = V(b->x + mb.x * h, b->y + mb.y * h, c), b_in1 = V(b->x - mb.x * h, b->y - mb.y * h, c);
            ui2d__tri(u, mode, a_in0, b_in0, b_in1);
            ui2d__tri(u, mode, a_in0, b_in1, a_in1);
            if (f > 0) {
                ui2d_vertex a_o0 = V(a->x + ma.x * (h + f), a->y + ma.y * (h + f), z), a_o1 = V(a->x - ma.x * (h + f), a->y - ma.y * (h + f), z);
                ui2d_vertex b_o0 = V(b->x + mb.x * (h + f), b->y + mb.y * (h + f), z), b_o1 = V(b->x - mb.x * (h + f), b->y - mb.y * (h + f), z);
                ui2d__tri(u, mode, a_o0, b_o0, b_in0); ui2d__tri(u, mode, a_o0, b_in0, a_in0);
                ui2d__tri(u, mode, a_in1, b_in1, b_o1); ui2d__tri(u, mode, a_in1, b_o1, a_o1);
            }
        }
        prev_m = m;
    }
}

// ---- shapes -----------------------------------------------------------------------------------------------------

static int arc_steps(float r) { int n = (int)(r * 0.5f) + 2; return n < 2 ? 2 : n > 16 ? 16 : n; }

static int rounded(ui2d_ctx *u, ui2d_rect r, float radius) {   // its outline into u->path (the view's pixels) -> points
    box b = to_box(u, r);
    float rad = radius * ui2d_scale(u), half = fminf(b.x1 - b.x0, b.y1 - b.y0) * 0.5f;
    if (rad > half) rad = half;
    if (rad <= 0.5f) {
        path_reserve(u, 4);
        u->path[0] = (ui2d_vec2){ b.x0, b.y0 }; u->path[1] = (ui2d_vec2){ b.x1, b.y0 };
        u->path[2] = (ui2d_vec2){ b.x1, b.y1 }; u->path[3] = (ui2d_vec2){ b.x0, b.y1 };
        return 4;
    }
    int s = arc_steps(rad), n = 0;
    path_reserve(u, 4 * (s + 1));
    const float cx[4] = { b.x1 - rad, b.x1 - rad, b.x0 + rad, b.x0 + rad }, cy[4] = { b.y0 + rad, b.y1 - rad, b.y1 - rad, b.y0 + rad };
    for (int k = 0; k < 4; k++) {          // (the corners clockwise from the top right, y down)
        float a0 = -1.5707963f + k * 1.5707963f;
        for (int i = 0; i <= s; i++) {
            float a = a0 + 1.5707963f * i / s;
            ui2d_vec2 q = { cx[k] + cosf(a) * rad, cy[k] + sinf(a) * rad };
            if (n && fabsf(q.x - u->path[n - 1].x) + fabsf(q.y - u->path[n - 1].y) < 0.01f) continue;   // (a pill: two corners' ends on one point; kept twice, its edge had no length, its fringe's mitres went
            u->path[n++] = q;                                                                              //  wrong and the fill folded over itself: a brighter line down a see-through one)
        }
    }
    while (n > 3 && fabsf(u->path[n - 1].x - u->path[0].x) + fabsf(u->path[n - 1].y - u->path[0].y) < 0.01f) n--;
    return n;
}

void ui2d_rect_fill(ui2d_ctx *u, ui2d_rect r, float radius, ui2d_color c) {
    if (!c.a || r.w <= 0 || r.h <= 0) return;
    int n = rounded(u, r, radius);
    fill_path(u, u->path, n, c);
}

void ui2d_rect_fill_v(ui2d_ctx *u, ui2d_rect r, ui2d_color top, ui2d_color bottom) {
    if (r.w <= 0 || r.h <= 0) return;
    box b = to_box(u, r);
    int mode = classify(u, b);
    if (mode == OUT) return;
    texture(u, 0);
    ui2d__tri(u, mode, V(b.x0, b.y0, top), V(b.x1, b.y0, top), V(b.x1, b.y1, bottom));
    ui2d__tri(u, mode, V(b.x0, b.y0, top), V(b.x1, b.y1, bottom), V(b.x0, b.y1, bottom));
}

void ui2d_rect_stroke(ui2d_ctx *u, ui2d_rect r, float radius, float th, ui2d_color c) {
    if (!c.a || r.w <= 0 || r.h <= 0) return;
    float s = ui2d_scale(u), in = th * 0.5f;   // (inside the rect: its edge on the rect's)
    ui2d_rect k = { r.x + in, r.y + in, r.w - th, r.h - th };
    if (k.w <= 0 || k.h <= 0) { ui2d_rect_fill(u, r, radius, c); return; }
    int n = rounded(u, k, radius > in ? radius - in : 0);
    stroke_path(u, u->path, n, true, th * s, c);
}

void ui2d_line(ui2d_ctx *u, ui2d_vec2 a, ui2d_vec2 b, float th, ui2d_color c) {
    ui2d_vec2 p[2] = { tv(u, a), tv(u, b) };
    stroke_path(u, p, 2, false, th * ui2d_scale(u), c);
}

void ui2d_polyline(ui2d_ctx *u, const ui2d_vec2 *p, int n, bool closed, float th, ui2d_color c) {
    if (n < 2) return;
    path_reserve(u, n);
    ui2d_vec2 *q = (ui2d_vec2 *)malloc(sizeof *q * n);   // (u->path: stroke_path's normals share its room)
    for (int i = 0; i < n; i++) q[i] = tv(u, p[i]);
    stroke_path(u, q, n, closed, th * ui2d_scale(u), c);
    free(q);
}

void ui2d_bezier(ui2d_ctx *u, ui2d_vec2 p0, ui2d_vec2 p1, ui2d_vec2 p2, ui2d_vec2 p3, float th, ui2d_color c) {
    ui2d_vec2 a = tv(u, p0), b = tv(u, p1), d = tv(u, p2), e = tv(u, p3);
    ui2d_vec2 hull[4] = { a, b, d, e };   // (culled by its hull first: a wire far off costs nothing)
    float w = th * ui2d_scale(u);
    box hb = path_box(hull, 4, w * 0.5f + 2);
    const box *k = C(u);
    if (hb.x1 < k->x0 || hb.y1 < k->y0 || hb.x0 > k->x1 || hb.y0 > k->y1) { u->st.submitted++; u->st.culled++; return; }
    float len = hypotf(b.x - a.x, b.y - a.y) + hypotf(d.x - b.x, d.y - b.y) + hypotf(e.x - d.x, e.y - d.y);
    int n = (int)(len / 8) + 4;
    if (n > 96) n = 96;
    ui2d_vec2 pts[97];
    for (int i = 0; i <= n; i++) {
        float t = (float)i / n, mt = 1 - t;
        float k0 = mt * mt * mt, k1 = 3 * mt * mt * t, k2 = 3 * mt * t * t, k3 = t * t * t;
        pts[i] = (ui2d_vec2){ a.x * k0 + b.x * k1 + d.x * k2 + e.x * k3, a.y * k0 + b.y * k1 + d.y * k2 + e.y * k3 };
    }
    stroke_path(u, pts, n + 1, false, w, c);
}

static int circle(ui2d_ctx *u, ui2d_vec2 c, float r) {
    ui2d_vec2 m = tv(u, c);
    float rr = r * ui2d_scale(u);
    int n = (int)(rr * 0.7f) + 10;
    if (n > 128) n = 128;
    path_reserve(u, n);
    for (int i = 0; i < n; i++) { float a = 6.2831853f * i / n; u->path[i] = (ui2d_vec2){ m.x + cosf(a) * rr, m.y + sinf(a) * rr }; }
    return n;
}

void ui2d_circle_fill(ui2d_ctx *u, ui2d_vec2 c, float r, ui2d_color col) {
    if (!col.a || r <= 0) return;
    float rr = r * ui2d_scale(u);
    ui2d_vec2 m = tv(u, c);
    const box *k = C(u);                  // (culled before its points are made)
    if (m.x + rr + 1 < k->x0 || m.y + rr + 1 < k->y0 || m.x - rr - 1 > k->x1 || m.y - rr - 1 > k->y1) { u->st.submitted++; u->st.culled++; return; }
    int n = circle(u, c, r);
    fill_path(u, u->path, n, col);
}

void ui2d_circle_stroke(ui2d_ctx *u, ui2d_vec2 c, float r, float th, ui2d_color col) {
    if (!col.a || r <= 0) return;
    float rr = r * ui2d_scale(u), w = th * ui2d_scale(u);
    ui2d_vec2 m = tv(u, c);
    const box *k = C(u);
    if (m.x + rr + w < k->x0 || m.y + rr + w < k->y0 || m.x - rr - w > k->x1 || m.y - rr - w > k->y1) { u->st.submitted++; u->st.culled++; return; }
    int n = circle(u, c, r);
    stroke_path(u, u->path, n, true, w, col);
}

void ui2d_triangle_fill(ui2d_ctx *u, ui2d_vec2 a, ui2d_vec2 b, ui2d_vec2 c, ui2d_color col) {
    ui2d_vec2 p[3] = { tv(u, a), tv(u, b), tv(u, c) };
    fill_path(u, p, 3, col);
}

void ui2d_convex_fill(ui2d_ctx *u, const ui2d_vec2 *p, int n, ui2d_color c) {
    if (n < 3) return;
    ui2d_vec2 *q = (ui2d_vec2 *)malloc(sizeof *q * n);
    for (int i = 0; i < n; i++) q[i] = tv(u, p[i]);
    fill_path(u, q, n, c);
    free(q);
}

static void ui2d__quad(ui2d_ctx *u, int mode, box b, float u0, float v0, float u1, float v1, ui2d_color c) {
    ui2d_vertex a = { b.x0, b.y0, u0, v0, { c.r, c.g, c.b, c.a } }, d = { b.x1, b.y0, u1, v0, { c.r, c.g, c.b, c.a } };
    ui2d_vertex e = { b.x1, b.y1, u1, v1, { c.r, c.g, c.b, c.a } }, f = { b.x0, b.y1, u0, v1, { c.r, c.g, c.b, c.a } };
    ui2d__tri(u, mode, a, d, e);
    ui2d__tri(u, mode, a, e, f);
}

void ui2d_image(ui2d_ctx *u, uintptr_t t, ui2d_rect r, ui2d_rect uv, ui2d_color tint) {
    if (!tint.a || r.w <= 0 || r.h <= 0) return;
    box b = to_box(u, r);
    int mode = classify(u, b);
    if (mode == OUT) return;
    texture(u, t);
    ui2d__quad(u, mode, b, uv.x, uv.y, uv.x + uv.w, uv.y + uv.h, tint);
}

void ui2d_image_quad(ui2d_ctx *u, uintptr_t t, const ui2d_vec2 p[4], ui2d_rect uv, ui2d_color c) {   // (its corners anywhere: turned, flipped; from its top left, round)
    if (!c.a) return;
    ui2d_vec2 q[4];
    box b = { 1e30f, 1e30f, -1e30f, -1e30f };
    for (int i = 0; i < 4; i++) { q[i] = tv(u, p[i]); b.x0 = fminf(b.x0, q[i].x); b.y0 = fminf(b.y0, q[i].y); b.x1 = fmaxf(b.x1, q[i].x); b.y1 = fmaxf(b.y1, q[i].y); }
    int mode = classify(u, b);
    if (mode == OUT) return;
    texture(u, t);
    ui2d_vertex v[4] = { { q[0].x, q[0].y, uv.x, uv.y, { c.r, c.g, c.b, c.a } }, { q[1].x, q[1].y, uv.x + uv.w, uv.y, { c.r, c.g, c.b, c.a } },
                         { q[2].x, q[2].y, uv.x + uv.w, uv.y + uv.h, { c.r, c.g, c.b, c.a } }, { q[3].x, q[3].y, uv.x, uv.y + uv.h, { c.r, c.g, c.b, c.a } } };
    ui2d__tri(u, mode, v[0], v[1], v[2]);
    ui2d__tri(u, mode, v[0], v[2], v[3]);
}

// ---- text -------------------------------------------------------------------------------------------------------

static uint32_t ui2d__next_cp(const char **s, const char *end) {   // (UTF-8: a code point; a bad byte: itself)
    const unsigned char *p = (const unsigned char *)*s;
    uint32_t c = *p++;
    if (c >= 0xC0 && c < 0xE0 && (const char *)p < end && (*p & 0xC0) == 0x80) c = ((c & 0x1F) << 6) | (*p++ & 0x3F);
    else if (c >= 0xE0 && c < 0xF0 && (const char *)p + 1 < end && (p[0] & 0xC0) == 0x80 && (p[1] & 0xC0) == 0x80) {
        c = ((c & 0x0F) << 12) | ((p[0] & 0x3F) << 6) | (p[1] & 0x3F);
        p += 2;
    } else if (c >= 0xF0 && c < 0xF8 && (const char *)p + 2 < end && (p[0] & 0xC0) == 0x80) {
        c = ((c & 0x07) << 18) | ((p[0] & 0x3F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
        p += 3;
    }
    *s = (const char *)p;
    return c;
}

static bool ui2d__glyph(const ui2d_font *f, uint32_t cp, ui2d_glyph *g) {
    if (f->glyph(f->user, cp, g)) return true;
    return f->glyph(f->user, '?', g);
}

ui2d_vec2 ui2d_text_size(const ui2d_font *f, float size, const char *t, int len) {
    if (!f || !t || f->px <= 0) return (ui2d_vec2){ 0, 0 };
    const char *end = t + (len < 0 ? (int)strlen(t) : len);
    float k = size / f->px, x = 0, w = 0;
    int lines = 1;
    uint32_t prev = 0;
    while (t < end) {
        uint32_t c = ui2d__next_cp(&t, end);
        if (c == '\n') { lines++; x = 0; prev = 0; continue; }
        ui2d_glyph g;
        if (f->kern && prev) x += f->kern(f->user, prev, c) * k;
        if (ui2d__glyph(f, c, &g)) x += g.advance * k;
        prev = c;
        if (x > w) w = x;
    }
    return (ui2d_vec2){ w, lines * f->line * k };
}

float ui2d_text(ui2d_ctx *u, const ui2d_font *f, ui2d_vec2 pos, float size, ui2d_color c, const char *t, int len) {
    if (!f || !t || f->px <= 0 || !f->glyph) return 0;
    const char *end = t + (len < 0 ? (int)strlen(t) : len);
    float s = ui2d_scale(u), k = size / f->px, ks = k * s;
    ui2d_vec2 o = tv(u, pos);
    float x = 0, w = 0, base = f->ascent * ks, line = f->line * ks;
    const box *clip = C(u);
    u->st.submitted++;
    bool any = false, line_vis = !(o.y + line < clip->y0 || o.y > clip->y1);
    texture(u, f->texture);
    if (f->glyph_sub && f->subs > 0 && fabsf(ks - 1) < 0.08f) {   // a screen's font at its size: crisp, as CUI's
        float by = floorf(o.y + base + 0.5f);   // (the baseline on a pixel; each glyph at its third of one)
        uint32_t prev = 0;
        while (t < end) {
            uint32_t cp = ui2d__next_cp(&t, end);
            if (cp == '\n') {
                o.y += line; by = floorf(o.y + base + 0.5f); x = 0; prev = 0;
                line_vis = !(o.y + line < clip->y0 || o.y > clip->y1);
                continue;
            }
            if (f->kern && prev) x += f->kern(f->user, prev, cp) * ks;
            prev = cp;
            float pen = o.x + x, px = floorf(pen);
            int sub = (int)((pen - px) * (float)f->subs + 0.5f);
            if (sub >= f->subs) { px += 1; sub = 0; }
            ui2d_glyph g;
            if (!f->glyph_sub(f->user, cp, sub, &g) && !f->glyph_sub(f->user, '?', sub, &g)) continue;
            if (line_vis && c.a && g.x1 > g.x0) {
                box b = { px + g.x0, by + g.y0, px + g.x1, by + g.y1 };
                if (!(b.x1 < clip->x0 || b.y1 < clip->y0 || b.x0 > clip->x1 || b.y0 > clip->y1)) {
                    bool in = b.x0 >= clip->x0 && b.y0 >= clip->y0 && b.x1 <= clip->x1 && b.y1 <= clip->y1;
                    ui2d__quad(u, in ? IN : ACROSS, b, g.u0, g.v0, g.u1, g.v1, c);
                    any = true;
                }
            }
            x += g.advance * ks;
            if (x > w) w = x;
        }
        if (!any) u->st.culled++;
        return w / s;
    }
    while (t < end) {
        uint32_t cp = ui2d__next_cp(&t, end);
        if (cp == '\n') {
            o.y += line; x = 0;
            line_vis = !(o.y + line < clip->y0 || o.y > clip->y1);
            continue;
        }
        ui2d_glyph g;
        if (!ui2d__glyph(f, cp, &g)) continue;
        if (line_vis && c.a && g.x1 > g.x0) {   // (a line outside: only measured; a glyph outside: skipped)
            box b = { o.x + x + g.x0 * ks, o.y + base + g.y0 * ks, o.x + x + g.x1 * ks, o.y + base + g.y1 * ks };
            if (!(b.x1 < clip->x0 || b.y1 < clip->y0 || b.x0 > clip->x1 || b.y0 > clip->y1)) {
                bool in = b.x0 >= clip->x0 && b.y0 >= clip->y0 && b.x1 <= clip->x1 && b.y1 <= clip->y1;
                ui2d__quad(u, in ? IN : ACROSS, b, g.u0, g.v0, g.u1, g.v1, c);
                any = true;
            }
        }
        x += g.advance * ks;
        if (x > w) w = x;
    }
    if (!any) u->st.culled++;
    return w / s;
}

// ---- interaction -----------------------------------------------------------------------------------------------

uint64_t ui2d_id(const char *s) {
    uint64_t h = 1469598103934665603ull;
    for (; s && *s; s++) h = (h ^ (unsigned char)*s) * 1099511628211ull;
    return h ? h : 1;
}
uint64_t ui2d_hot(const ui2d_ctx *u) { return u->hot; }
uint64_t ui2d_active(const ui2d_ctx *u) { return u->active; }
const ui2d_input *ui2d_get_input(const ui2d_ctx *u) { return &u->in; }
ui2d_vec2 ui2d_mouse(const ui2d_ctx *u) { return ui2d_from_view(u, (ui2d_vec2){ u->in.mouse_x, u->in.mouse_y }); }
bool ui2d_mouse_pressed(const ui2d_ctx *u, int b) { return b >= 0 && b < 3 && u->in.down[b] && !u->prev.down[b]; }
bool ui2d_mouse_released(const ui2d_ctx *u, int b) { return b >= 0 && b < 3 && !u->in.down[b] && u->prev.down[b]; }

ui2d_item ui2d_interact(ui2d_ctx *u, uint64_t id, ui2d_rect r) {
    ui2d_item it;
    memset(&it, 0, sizeof it);
    it.mouse = ui2d_mouse(u);
    box b = meet(*C(u), to_box(u, r));
    bool inside = u->in.mouse_in && !empty(b) && u->in.mouse_x >= b.x0 && u->in.mouse_x < b.x1 && u->in.mouse_y >= b.y0 && u->in.mouse_y < b.y1;
    if (u->inert) {                       // (disabled: under the mouse it still hides what's beneath, but takes nothing)
        if (inside && !u->active && u->cur >= u->next_hot_layer) { u->next_hot = 1; u->next_hot_layer = u->cur; }
        return it;
    }
    if (inside && !u->active && u->cur >= u->next_hot_layer) { u->next_hot = id; u->next_hot_layer = u->cur; }   // (the last one drawn there wins, on the highest layer: a menu over what's drawn after it)
    if (inside && u->active == id) u->next_hot = id;
    it.hovered = inside && (u->hot == id || u->active == id);
    if (it.hovered && !u->active)
        for (int k = 0; k < 3; k++)
            if (ui2d_mouse_pressed(u, k)) {
                u->active = id;
                u->active_button = k;
                u->press = (ui2d_vec2){ u->in.mouse_x, u->in.mouse_y };
                it.pressed = true;
                it.button = k;
                if (k == 0) {
                    it.double_clicked = u->last_click_id == id && u->in.time - u->last_click < 0.35;
                    u->last_click_id = it.double_clicked ? 0 : id;
                    u->last_click = u->in.time;
                }
                break;
            }
    if (u->active == id) {
        it.button = u->active_button;
        float s = ui2d_scale(u);
        it.drag = (ui2d_vec2){ (u->in.mouse_x - u->press.x) / s, (u->in.mouse_y - u->press.y) / s };
        if (u->in.down[u->active_button]) it.dragging = true;
        else {
            it.released = true;
            it.clicked = inside && fabsf(u->in.mouse_x - u->press.x) < 4 && fabsf(u->in.mouse_y - u->press.y) < 4;
            u->active = 0;
        }
    }
    return it;
}
