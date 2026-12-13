// ui2d_graph.c: a node graph view on ui2d (ui2d_graph.h). Public domain (unlicense).
#include "ui2d_graph.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

typedef struct pin { int id; float x, y; int type; bool out; uint64_t node; bool shown; ui2d_color tint; } pin;   // (tint: its own colour; none: its type's)
typedef struct link { int id, from, to, via, nvia; bool dirs; ui2d_color tint; } link;   // (via: its points' first in g->vias; dirs: their directions in g->vdirs)
typedef struct nrect { uint64_t id; float x, y, w, h; ui2d_color c; } nrect;   // (c: its header's, for the minimap)
typedef struct grow_ { int kind; int pin; const char *text; ui2d_color c; } nrow;   // kind: 0 input, 1 output, 2 text
enum { EV_MADE, EV_REMOVED, EV_DELETED, EV_CONTEXT, EV_OPENED, EV_NODE_CONTEXT, EV_FOLD };
typedef struct event { int kind; int a, b; uint64_t node; ui2d_vec2 at; } event;
enum { MINI_W = 48, MINI_H = 32 };

struct ui2d_graph {
    ui2d_ctx *u;
    ui2d_graph_view *view;
    ui2d_rect area;
    const ui2d_font *font;
    ui2d_graph_style st;
    bool lod;                             // zoomed out: no text (the boxes, their headers, their edges)
    bool lod2;                            // further out: a box in its header's colour, nothing else
    ui2d_rect canvas;                     // the area, in canvas units
    // this frame
    pin *pins; int npins, cappins;
    int *slot; int nslot;                 // pin id -> index + 1 (open addressing)
    link *links; int nlinks, caplinks;
    ui2d_vec2 *vias; int nvias, capvias;  // the points wires pass through (ties)
    ui2d_vec2 *vdirs; int capvdirs;       // (their directions: the way the wire goes through each)
    float node_alpha;                     // the node being declared: how opaque (ui2d_graph_node_alpha)
    nrect *rects; int nrects, caprects;
    // the node being declared
    uint64_t id; float *nx, *ny, nw; const char *title; int rows;
    int flow_in, flow_out;                // the node's header pins (0: none)
    bool fold;                            // (ui2d_graph_node_fold: its header alone, its pins on its edges)
    ui2d_color header_color; bool has_header_color;
    nrow row[32];
    // kept
    uint64_t *sel; int nsel, capsel;
    int sel_link;                         // a wire picked (its id; 0: none)
    ui2d_vec2 move, next_move, moved;     // the selection's drag: to apply this frame, the next's, where the drag is
    bool dragging_nodes;
    int wire_pin; bool wiring;            // a wire being drawn, from this pin
    int detach;                           // an input pressed: its wire comes off (at ui2d_graph_end)
    bool boxing; ui2d_vec2 box0, box1;    // a selection box (canvas)
    bool box_done;                        // (let go this frame: the nodes it touches are picked as they come)
    bool panning; ui2d_vec2 last;         // (the mouse while panning, in the area's units)
    bool add;                             // Ctrl / Shift held (the host's: ui2d_graph_set_add)
    bool no_pan;                          // (the host's: ui2d_graph_set_pan: the right button is its, this frame)
    int wire_mode; float snap;            // (ui2d_graph_set_wiring: 0 an input's wire comes off, 1 an input starts its own, 2 none)
    uint64_t pressed, pressed_next;       // the node pressed (node_begin says so the next frame)
    int hover_link, hover_pin;
    float bx0, by0, bx1, by1;             // every node's bounds (last frame's, for fit and the overview)
    event *ev; int nev, capev, rev, ended;   // (ended: the events up to the last ui2d_graph_end; later ones: between frames)
    ui2d_graph_stats stats;
};

static void *ui2d_graph__grow(void *p, int *cap, int need, size_t size) {
    if (need <= *cap) return p;
    int c = *cap ? *cap * 2 : 64;
    while (c < need) c *= 2;
    *cap = c;
    return realloc(p, size * (size_t)c);
}

ui2d_graph *ui2d_graph_new(void) { return (ui2d_graph *)calloc(1, sizeof(ui2d_graph)); }
void ui2d_graph_free(ui2d_graph *g) {
    if (!g) return;
    free(g->pins); free(g->slot); free(g->links); free(g->rects); free(g->sel); free(g->ev); free(g->vias); free(g->vdirs);
    free(g);
}

static ui2d_color ui2d_graph__rgba(int r, int gg, int b, int a) { ui2d_color c = { (uint8_t)r, (uint8_t)gg, (uint8_t)b, (uint8_t)a }; return c; }
void ui2d_graph_style_default(ui2d_graph_style *s) {
    memset(s, 0, sizeof *s);
    s->background = ui2d_graph__rgba(24, 26, 32, 255); s->grid = ui2d_graph__rgba(34, 37, 45, 255); s->grid_major = ui2d_graph__rgba(44, 48, 58, 255);
    s->node = ui2d_graph__rgba(44, 47, 56, 245); s->node_edge = ui2d_graph__rgba(70, 75, 90, 255); s->header = ui2d_graph__rgba(58, 62, 76, 255);
    s->title = ui2d_graph__rgba(232, 234, 240, 255); s->text = ui2d_graph__rgba(210, 214, 224, 255); s->dim = ui2d_graph__rgba(150, 156, 170, 255);
    s->selected = ui2d_graph__rgba(255, 170, 70, 255); s->hovered = ui2d_graph__rgba(130, 138, 160, 255); s->box = ui2d_graph__rgba(255, 170, 70, 60);
    s->wire_hover = ui2d_graph__rgba(255, 255, 255, 255);
    const ui2d_color t[8] = { ui2d_graph__rgba(170, 175, 190, 255), ui2d_graph__rgba(90, 160, 255, 255), ui2d_graph__rgba(250, 205, 70, 255), ui2d_graph__rgba(120, 220, 130, 255),
                              ui2d_graph__rgba(240, 110, 110, 255), ui2d_graph__rgba(200, 130, 250, 255), ui2d_graph__rgba(80, 215, 215, 255), ui2d_graph__rgba(250, 150, 70, 255) };
    memcpy(s->types, t, sizeof t);
    s->header_h = 24; s->row_h = 20; s->pad = 6; s->pin_r = 5; s->wire = 2; s->text_size = 13; s->grid_step = 24; s->round = 6;
    s->minimap = true;
}

// ---- the selection, the pins ------------------------------------------------------------------------------------

static int sel_find(const ui2d_graph *g, uint64_t id) { for (int i = 0; i < g->nsel; i++) if (g->sel[i] == id) return i; return -1; }
bool ui2d_graph_is_selected(const ui2d_graph *g, uint64_t id) { return sel_find(g, id) >= 0; }
void ui2d_graph_select(ui2d_graph *g, uint64_t id, bool add) {
    if (!add) g->nsel = 0;
    if (!id && !add) g->sel_link = 0;   // (none: no wire picked either)
    if (!id || sel_find(g, id) >= 0) return;
    g->sel = (uint64_t *)ui2d_graph__grow(g->sel, &g->capsel, g->nsel + 1, sizeof *g->sel);
    g->sel[g->nsel++] = id;
}
static void sel_toggle(ui2d_graph *g, uint64_t id) {
    int i = sel_find(g, id);
    if (i < 0) ui2d_graph_select(g, id, true); else g->sel[i] = g->sel[--g->nsel];
}
int ui2d_graph_selection(const ui2d_graph *g, uint64_t *out, int max) {
    int n = g->nsel < max ? g->nsel : max;
    if (out) memcpy(out, g->sel, sizeof *out * (size_t)n);
    return g->nsel;
}

static unsigned hash_int(int k) { unsigned h = (unsigned)k * 2654435761u; return h ^ (h >> 15); }
static void pins_index(ui2d_graph *g) {   // pin id -> pin
    int need = 16;
    while (need < g->npins * 2) need *= 2;
    if (need != g->nslot) { free(g->slot); g->slot = (int *)malloc(sizeof(int) * (size_t)need); g->nslot = need; }
    memset(g->slot, 0, sizeof(int) * (size_t)g->nslot);
    for (int i = 0; i < g->npins; i++) {
        unsigned h = hash_int(g->pins[i].id) & (unsigned)(g->nslot - 1);
        while (g->slot[h]) h = (h + 1) & (unsigned)(g->nslot - 1);
        g->slot[h] = i + 1;
    }
}
static pin *pin_get(ui2d_graph *g, int id) {
    if (!g->nslot) return NULL;
    unsigned h = hash_int(id) & (unsigned)(g->nslot - 1);
    while (g->slot[h]) { pin *p = &g->pins[g->slot[h] - 1]; if (p->id == id) return p; h = (h + 1) & (unsigned)(g->nslot - 1); }
    return NULL;
}

static void ui2d_graph__emit(ui2d_graph *g, event e) {
    g->ev = (event *)ui2d_graph__grow(g->ev, &g->capev, g->nev + 1, sizeof *g->ev);
    g->ev[g->nev++] = e;
}
static bool take(ui2d_graph *g, int kind, event *out) {
    for (int i = g->rev; i < g->nev; i++)
        if (g->ev[i].kind == kind) { *out = g->ev[i]; g->ev[i].kind = -1; return true; }
    return false;
}
bool ui2d_graph_link_created(ui2d_graph *g, int *from, int *to) { event e; if (!take(g, EV_MADE, &e)) return false; *from = e.a; *to = e.b; return true; }
bool ui2d_graph_link_removed(ui2d_graph *g, int *id) { event e; if (!take(g, EV_REMOVED, &e)) return false; *id = e.a; return true; }
bool ui2d_graph_node_deleted(ui2d_graph *g, uint64_t *id) { event e; if (!take(g, EV_DELETED, &e)) return false; *id = e.node; return true; }
bool ui2d_graph_context(ui2d_graph *g, ui2d_vec2 *at) { event e; if (!take(g, EV_CONTEXT, &e)) return false; *at = e.at; return true; }
int ui2d_graph_hovered_link(const ui2d_graph *g) { return g->hover_link; }
bool ui2d_graph_node_context(ui2d_graph *g, uint64_t *id, ui2d_vec2 *at) { event e; if (!take(g, EV_NODE_CONTEXT, &e)) return false; *id = e.node; *at = e.at; return true; }

void ui2d_graph_delete_selected(ui2d_graph *g) {
    for (int i = 0; i < g->nsel; i++) { event e = { EV_DELETED, 0, 0, g->sel[i], { 0, 0 } }; ui2d_graph__emit(g, e); }
    if (g->sel_link) { event e = { EV_REMOVED, g->sel_link, 0, 0, { 0, 0 } }; ui2d_graph__emit(g, e); }
    g->nsel = 0;
    g->sel_link = 0;
}

ui2d_graph_stats ui2d_graph_get_stats(const ui2d_graph *g) { return g->stats; }

void ui2d_graph_fit(const ui2d_graph *g, ui2d_graph_view *v, float w, float h, float max_zoom) {
    if (g->bx1 <= g->bx0 || w <= 0 || h <= 0) return;
    float bw = g->bx1 - g->bx0, bh = g->by1 - g->by0, m = 40;
    float z = fminf((w - m) / bw, (h - m) / bh);
    if (z > max_zoom) z = max_zoom;
    if (z < 0.05f) z = 0.05f;
    v->zoom = z;
    v->x = (w - bw * z) / 2 - g->bx0 * z;
    v->y = (h - bh * z) / 2 - g->by0 * z;
}

// ---- a frame ----------------------------------------------------------------------------------------------------

static ui2d_vec2 v2(float x, float y) { ui2d_vec2 p = { x, y }; return p; }
static ui2d_rect rc(float x, float y, float w, float h) { ui2d_rect r = { x, y, w, h }; return r; }
static uint64_t mix(uint64_t id, uint64_t salt) { uint64_t h = (id ^ salt) * 0x9E3779B97F4A7C15ull; return h ^ (h >> 29); }
static const uint64_t BG = 0x6772617068626721ull, NODE = 0x6e6f6465ull, PIN = 0x70696eull;

void ui2d_graph_begin(ui2d_graph *g, ui2d_ctx *u, ui2d_rect area, ui2d_graph_view *view, const ui2d_font *font, const ui2d_graph_style *style) {
    g->u = u; g->view = view; g->area = area; g->font = font;
    if (style) g->st = *style; else ui2d_graph_style_default(&g->st);
    if (view->zoom <= 0) view->zoom = 1;
    // the previous frame's events go; the drag of the selection is applied as nodes come
    if (g->ended) { memmove(g->ev, g->ev + g->ended, sizeof *g->ev * (size_t)(g->nev - g->ended)); g->nev -= g->ended; g->ended = 0; }
    g->rev = 0;
    g->npins = g->nlinks = g->nrects = g->nvias = 0;
    g->stats.nodes = g->stats.nodes_drawn = g->stats.links = g->stats.links_drawn = 0;
    // the background: under everything (interacted first)
    ui2d_push_clip(u, area);
    ui2d_layer(u, 0);
    ui2d_rect_fill(u, area, 0, g->st.background);
    ui2d_item bg = ui2d_interact(u, BG, area);
    const ui2d_input *in = ui2d_get_input(u);
    ui2d_vec2 m = ui2d_mouse(u);
    // zoom about the mouse
    if (in->mouse_in && in->wheel_y != 0 && m.x >= area.x && m.y >= area.y && m.x < area.x + area.w && m.y < area.y + area.h) {
        float z = view->zoom * powf(1.15f, in->wheel_y);
        z = fminf(4, fmaxf(0.05f, z));
        float cx = (m.x - area.x - view->x) / view->zoom, cy = (m.y - area.y - view->y) / view->zoom;
        view->zoom = z;
        view->x = m.x - area.x - cx * z;
        view->y = m.y - area.y - cy * z;
    }
    // the background's mouse: a box (left), panning (right, middle), a right click (the context menu)
    g->pressed = g->pressed_next;
    g->pressed_next = 0;
    if (bg.pressed && bg.button == 0) {
        g->boxing = false;
        if (g->hover_link) { g->sel_link = g->hover_link; g->nsel = 0; }
        else { g->boxing = true; g->sel_link = 0; if (!g->add) g->nsel = 0; }
    }
    if (bg.pressed && bg.button && !g->no_pan) { g->panning = true; g->last = m; }
    if (g->panning) {
        if (in->down[1] || in->down[2]) { view->x += m.x - g->last.x; view->y += m.y - g->last.y; g->last = m; }
        else g->panning = false;
    }
    if (bg.clicked && bg.button == 1 && !g->no_pan) {
        event e = { EV_CONTEXT, 0, 0, 0, v2((m.x - area.x - view->x) / view->zoom, (m.y - area.y - view->y) / view->zoom) };
        ui2d_graph__emit(g, e);
    }
    if (bg.double_clicked && bg.button == 0 && !g->hover_link) { event e = { EV_OPENED, 0, 0, 0, { 0, 0 } }; ui2d_graph__emit(g, e); }   // (node 0: the background)
    if (g->bx1 > g->bx0) {                // (never scrolled out of sight: a strip of it stays)
        float keep = 60;
        view->x = fminf(area.w - keep - g->bx0 * view->zoom, fmaxf(keep - g->bx1 * view->zoom, view->x));
        view->y = fminf(area.h - keep - g->by0 * view->zoom, fmaxf(keep - g->by1 * view->zoom, view->y));
    }
    ui2d_push_transform(u, area.x + view->x, area.y + view->y, view->zoom);
    // the canvas's part in view
    g->canvas = rc(-view->x / view->zoom, -view->y / view->zoom, area.w / view->zoom, area.h / view->zoom);
    if (g->boxing) {
        ui2d_vec2 cm = ui2d_mouse(u);
        if (bg.pressed) { g->box0 = cm; g->box1 = cm; }
        if (bg.dragging) g->box1 = cm;
        if (bg.released) { g->boxing = false; g->box_done = true; }
    }
    // the grid: only its lines in view
    float step = g->st.grid_step;
    while (step * view->zoom < 10) step *= 4;
    float gx0 = floorf(g->canvas.x / step) * step, gy0 = floorf(g->canvas.y / step) * step;
    float t = 1 / view->zoom;
    for (float x = gx0; x <= g->canvas.x + g->canvas.w; x += step) {
        bool major = fmodf(fabsf(x), step * 4) < step * 0.5f;
        ui2d_rect_fill(u, rc(x, g->canvas.y, t, g->canvas.h), 0, major ? g->st.grid_major : g->st.grid);
    }
    for (float y = gy0; y <= g->canvas.y + g->canvas.h; y += step) {
        bool major = fmodf(fabsf(y), step * 4) < step * 0.5f;
        ui2d_rect_fill(u, rc(g->canvas.x, y, g->canvas.w, t), 0, major ? g->st.grid_major : g->st.grid);
    }
    g->lod = g->st.row_h * view->zoom < 7;
    g->lod2 = g->st.row_h * view->zoom < 2.5f;
    g->hover_pin = 0;
    g->bx0 = g->by0 = 1e30f; g->bx1 = g->by1 = -1e30f;
}

bool ui2d_graph_node_begin(ui2d_graph *g, uint64_t id, float *x, float *y, const char *title, float width) {
    if ((g->move.x != 0 || g->move.y != 0) && sel_find(g, id) >= 0) { *x += g->move.x; *y += g->move.y; }
    g->id = id; g->nx = x; g->ny = y; g->nw = width > 0 ? width : 160; g->title = title; g->rows = 0;
    g->flow_in = g->flow_out = 0; g->has_header_color = false; g->node_alpha = 1; g->fold = false;
    return id == g->pressed;
}

static void add_row(ui2d_graph *g, int kind, int pinid, const char *text, ui2d_color c, int type) {
    if (g->rows >= 32) return;
    nrow rw = { kind, pinid, text, c };
    g->row[g->rows] = rw;
    if (kind != 2) {                      // a pin: where it is (its wires need it, shown or not)
        g->pins = (pin *)ui2d_graph__grow(g->pins, &g->cappins, g->npins + 1, sizeof *g->pins);
        float py = g->fold ? *g->ny + g->st.header_h / 2 : *g->ny + g->st.header_h + g->st.pad / 2 + (g->rows + 0.5f) * g->st.row_h;
        pin p = { pinid, kind == 1 ? *g->nx + g->nw : *g->nx, py, type & 7, kind == 1, g->id, false, { 0, 0, 0, 0 } };
        g->pins[g->npins++] = p;
    }
    g->rows++;
}
void ui2d_graph_input(ui2d_graph *g, int p, const char *name, int type) { ui2d_color c = { 0, 0, 0, 0 }; add_row(g, 0, p, name, c, type); }
void ui2d_graph_output(ui2d_graph *g, int p, const char *name, int type) { ui2d_color c = { 0, 0, 0, 0 }; add_row(g, 1, p, name, c, type); }
void ui2d_graph_text(ui2d_graph *g, const char *text, ui2d_color c) { add_row(g, 2, 0, text, c, 0); }

void ui2d_graph_pin_color(ui2d_graph *g, ui2d_color c) { if (g->npins) g->pins[g->npins - 1].tint = c; }
static ui2d_color pin_color(const ui2d_graph *g, const pin *p) { return p->tint.a ? p->tint : g->st.types[p->type]; }
static void header_pin(ui2d_graph *g, int id, bool out) {   // a flow pin, on the header's edge (no row)
    g->pins = (pin *)ui2d_graph__grow(g->pins, &g->cappins, g->npins + 1, sizeof *g->pins);
    pin p = { id, out ? *g->nx + g->nw : *g->nx, *g->ny + g->st.header_h / 2, 0, out, g->id, false, { 0, 0, 0, 0 } };
    g->pins[g->npins++] = p;
}
void ui2d_graph_flow(ui2d_graph *g, int in_pin, int out_pin) {
    g->flow_in = in_pin; g->flow_out = out_pin;
    if (in_pin) header_pin(g, in_pin, false);
    if (out_pin) header_pin(g, out_pin, true);
}
void ui2d_graph_header_color(ui2d_graph *g, ui2d_color c) { g->header_color = c; g->has_header_color = true; }
void ui2d_graph_node_fold(ui2d_graph *g, bool folded) { g->fold = folded; }
bool ui2d_graph_fold_toggled(ui2d_graph *g, uint64_t *id) { event e; if (!take(g, EV_FOLD, &e)) return false; *id = e.node; return true; }
void ui2d_graph_node_alpha(ui2d_graph *g, float a) { g->node_alpha = a < 0.05f ? 0.05f : a > 1 ? 1 : a; }
static ui2d_color faded(const ui2d_graph *g, ui2d_color c) { c.a = (uint8_t)(c.a * g->node_alpha); return c; }

void ui2d_graph_frame(ui2d_graph *g, ui2d_rect r, const char *title, ui2d_color c) {   // a box behind nodes: a function, a group
    ui2d_ctx *u = g->u;
    if (!ui2d_visible(u, r)) return;
    ui2d_layer(u, 0);
    ui2d_color fill = c.a ? c : ui2d_graph__rgba(255, 255, 255, 10);
    ui2d_rect_fill(u, r, 8, fill);
    ui2d_rect_stroke(u, r, 8, 1 / g->view->zoom, ui2d_graph__rgba(fill.r, fill.g, fill.b, (uint8_t)(fill.a * 3 > 255 ? 255 : fill.a * 3)));
    if (title && g->font && !g->lod) {
        float ts = g->st.text_size * 0.95f;
        if (ts * g->view->zoom < 6) ts = 6 / g->view->zoom;   // (readable a little further out than the nodes)
        ui2d_push_clip(u, rc(r.x, r.y, r.w, 22));
        ui2d_text(u, g->font, v2(r.x + 10, r.y + 4), ts, g->st.dim, title, -1);
        ui2d_pop_clip(u);
    }
}

bool ui2d_graph_node_opened(ui2d_graph *g, uint64_t *id) { event e; if (!take(g, EV_OPENED, &e)) return false; *id = e.node; return true; }

void ui2d_graph_node_end(ui2d_graph *g) {
    ui2d_ctx *u = g->u;
    const ui2d_graph_style *s = &g->st;
    float x = *g->nx, y = *g->ny, w = g->nw, h = g->fold ? s->header_h : s->header_h + s->pad + g->rows * s->row_h;
    g->stats.nodes++;
    if (x < g->bx0) g->bx0 = x;
    if (y < g->by0) g->by0 = y;
    if (x + w > g->bx1) g->bx1 = x + w;
    if (y + h > g->by1) g->by1 = y + h;
    g->rects = (nrect *)ui2d_graph__grow(g->rects, &g->caprects, g->nrects + 1, sizeof *g->rects);
    nrect nr = { g->id, x, y, w, h, g->has_header_color ? g->header_color : s->header };
    g->rects[g->nrects++] = nr;
    if (g->box_done) {                    // (a box just let go: what it touches)
        float bx0 = fminf(g->box0.x, g->box1.x), by0 = fminf(g->box0.y, g->box1.y), bx1 = fmaxf(g->box0.x, g->box1.x), by1 = fmaxf(g->box0.y, g->box1.y);
        if (x < bx1 && x + w > bx0 && y < by1 && y + h > by0) ui2d_graph_select(g, g->id, true);
    }
    float pr = s->pin_r;
    if (!ui2d_visible(u, rc(x - pr * 2, y, w + pr * 4, h))) return;   // out of view: done (its pins are kept)
    g->stats.nodes_drawn++;
    bool sel = sel_find(g, g->id) >= 0;
    bool boxed = false;
    if (g->boxing) {
        float bx0 = fminf(g->box0.x, g->box1.x), by0 = fminf(g->box0.y, g->box1.y), bx1 = fmaxf(g->box0.x, g->box1.x), by1 = fmaxf(g->box0.y, g->box1.y);
        boxed = x < bx1 && x + w > bx0 && y < by1 && y + h > by0;
    }
    int layer = sel && g->dragging_nodes ? 2 : 1;   // (dragged: over the rest)
    ui2d_layer(u, layer);
    ui2d_item it = ui2d_interact(u, mix(g->id, NODE), rc(x, y, w, h));
    if (it.clicked && it.button == 1) { event e = { EV_NODE_CONTEXT, 0, 0, g->id, ui2d_mouse(u) }; ui2d_graph__emit(g, e); }
    if (g->lod2) {                        // (far out: a plain box in its header's colour, picked: outlined; nothing else)
        ui2d_rect_fill(u, rc(x, y, w, h), 0, faded(g, g->has_header_color ? g->header_color : s->header));
        if (sel || boxed || it.hovered) ui2d_rect_stroke(u, rc(x, y, w, h), 0, 2 / g->view->zoom, sel || boxed ? s->selected : s->hovered);
    }
    else {
        // its shadow, soft: below it, a little to the right (not far out: a blur of them)
        if (!g->lod && g->node_alpha > 0.5f) for (int k = 3; k >= 1; k--) ui2d_rect_fill(u, rc(x + 3 - k * 2, y + 6 - k * 2, w + k * 4, h + k * 4), s->round + k * 2, ui2d_graph__rgba(0, 0, 0, 26));
        // the body
        ui2d_rect_fill(u, rc(x, y, w, h), s->round, faded(g, s->node));
        {                                 // (its header: kept far out, when the text isn't)
            ui2d_color hc = faded(g, g->has_header_color ? g->header_color : s->header);
            ui2d_rect_fill(u, rc(x, y, w, s->header_h), s->round, hc);
            ui2d_rect_fill(u, rc(x, y + s->header_h - s->round, w, s->round), 0, hc);
        }
        ui2d_color edge = sel || boxed ? s->selected : it.hovered ? s->hovered : s->node_edge;
        ui2d_rect_stroke(u, rc(x, y, w, h), s->round, sel || boxed ? 2 / fmaxf(0.5f, g->view->zoom) : 1 / g->view->zoom, edge);
        if (!g->lod && g->font && g->title) {
            ui2d_vec2 ts = ui2d_text_size(g->font, s->text_size, g->title, -1);
            ui2d_text(u, g->font, v2(x + 8, y + (s->header_h - ts.y) / 2), s->text_size, s->title, g->title, -1);
        }
        if (!g->lod && (g->rows > 0 || g->fold)) {   // (its fold: a triangle at the header's right, a click folds / unfolds it)
            float fx = x + w - 16 - (g->flow_out ? pr * 2 : 0), fy = y + s->header_h / 2, fr = 4.5f;
            ui2d_item fi = ui2d_interact(u, mix(g->id, 0x7f01d), rc(fx - 7, fy - 7, 14, 14));
            ui2d_color fc = fi.hovered ? s->title : s->dim;
            if (g->fold) ui2d_triangle_fill(u, v2(fx - fr * 0.6f, fy - fr), v2(fx + fr * 0.8f, fy), v2(fx - fr * 0.6f, fy + fr), fc);
            else ui2d_triangle_fill(u, v2(fx - fr, fy - fr * 0.6f), v2(fx + fr, fy - fr * 0.6f), v2(fx, fy + fr * 0.8f), fc);
            if (fi.clicked && fi.button == 0) { event e = { EV_FOLD, 0, 0, g->id, { 0, 0 } }; ui2d_graph__emit(g, e); }
        }
        // the rows: pins and their names, text
        int first_pin = g->npins;
        for (int r = g->rows - 1; r >= 0; r--) if (g->row[r].kind != 2) first_pin--;
        first_pin -= (g->flow_in != 0) + (g->flow_out != 0);   // (the header's pins, declared first)
        int pi = first_pin + (g->flow_in != 0) + (g->flow_out != 0);
        for (int k = 0; k < (g->flow_in != 0) + (g->flow_out != 0); k++) {
            pin *p = &g->pins[first_pin + k];
            p->shown = true;
            ui2d_item pit = ui2d_interact(u, mix((uint64_t)(int64_t)p->id, PIN), rc(p->x - pr * 2, p->y - pr * 2, pr * 4, pr * 4));
            if (pit.hovered) g->hover_pin = p->id;
            if (pit.pressed && pit.button == 0 && g->wire_mode != 2) { g->wiring = true; g->wire_pin = p->id; if (!p->out && !g->wire_mode) g->detach = p->id; }
            ui2d_vec2 c = v2(p->x, p->y);   // (a flow pin: a triangle, pointing on)
            float rr = pit.hovered ? pr * 1.5f : pr * 1.15f;
            ui2d_triangle_fill(u, v2(c.x - rr * 0.7f, c.y - rr), v2(c.x + rr, c.y), v2(c.x - rr * 0.7f, c.y + rr), s->types[0]);
        }
        for (int r = 0; r < g->rows; r++) {
            nrow *R = &g->row[r];
            float ry = y + s->header_h + s->pad / 2 + r * s->row_h;
            if (g->fold) {                // (folded: its pins on the header's edges, no names, no text)
                if (R->kind == 2) continue;
                pin *p = &g->pins[pi++];
                p->shown = true;
                if (g->lod) continue;
                ui2d_item pit = ui2d_interact(u, mix((uint64_t)(int64_t)p->id, PIN), rc(p->x - pr * 2, p->y - pr * 2, pr * 4, pr * 4));
                if (pit.hovered) g->hover_pin = p->id;
                if (pit.pressed && pit.button == 0 && g->wire_mode != 2) { g->wiring = true; g->wire_pin = p->id; if (!p->out && !g->wire_mode) g->detach = p->id; }
                ui2d_circle_fill(u, v2(p->x, p->y), pr * 0.8f, pin_color(g, p));
                continue;
            }
            if (R->kind == 2) {
                if (!g->lod && g->font && R->text) ui2d_text(u, g->font, v2(x + 10, ry + (s->row_h - s->text_size * 1.2f) / 2), s->text_size * 0.9f, R->c.a ? R->c : s->dim, R->text, -1);
                continue;
            }
            pin *p = &g->pins[pi++];
            p->shown = true;
            if (g->lod) continue;
            ui2d_item pit = ui2d_interact(u, mix((uint64_t)(int64_t)p->id, PIN), rc(p->x - pr * 2, p->y - pr * 2, pr * 4, pr * 4));
            if (pit.hovered) g->hover_pin = p->id;
            if (pit.pressed && pit.button == 0 && g->wire_mode != 2) {
                g->wiring = true; g->wire_pin = p->id;
                if (!p->out && !g->wire_mode) g->detach = p->id;   // (an input: if wired, the wire comes off at ui2d_graph_end)
            }
            ui2d_color pc = pin_color(g, p);
            ui2d_circle_fill(u, v2(p->x, p->y), (pit.hovered ? pr * 1.4f : pr) + 1.5f, ui2d_graph__rgba(18, 20, 26, 220));
            ui2d_circle_fill(u, v2(p->x, p->y), pit.hovered ? pr * 1.4f : pr, pc);
            if (g->font && R->text) {
                ui2d_vec2 ts = ui2d_text_size(g->font, s->text_size * 0.9f, R->text, -1);
                float tx = p->out ? x + w - 12 - ts.x : x + 12;
                ui2d_text(u, g->font, v2(tx, ry + (s->row_h - ts.y) / 2), s->text_size * 0.9f, s->text, R->text, -1);
            }
        }
    }
    // picking and dragging (the selection moves together, from the next frame)
    if (it.pressed && it.button == 0) {   // (pressed: picked; with Ctrl / Shift, added or taken out)
        if (g->add) sel_toggle(g, g->id);
        else if (sel_find(g, g->id) < 0) ui2d_graph_select(g, g->id, false);
        g->sel_link = 0;
        g->moved = v2(0, 0);
        g->pressed_next = g->id;
    }
    if (it.dragging && it.button == 0 && (fabsf(it.drag.x) > 3 / g->view->zoom || fabsf(it.drag.y) > 3 / g->view->zoom || g->dragging_nodes)) {
        g->dragging_nodes = true;
        g->next_move = v2(g->next_move.x + it.drag.x - g->moved.x, g->next_move.y + it.drag.y - g->moved.y);
        g->moved = it.drag;
    }
    if (it.clicked && it.button == 0 && !g->dragging_nodes && !g->add) ui2d_graph_select(g, g->id, false);   // (a click: only it)
    if (it.double_clicked) { event e = { EV_OPENED, 0, 0, g->id, { 0, 0 } }; ui2d_graph__emit(g, e); }
    if (it.released) g->dragging_nodes = false;
    if (it.pressed && it.button) {        // (right or middle on a node: pans too)
        ui2d_vec2 cm = ui2d_mouse(u);
        g->panning = true;
        g->last = v2(g->area.x + g->view->x + cm.x * g->view->zoom, g->area.y + g->view->y + cm.y * g->view->zoom);
    }
    ui2d_layer(u, 0);
}

void ui2d_graph_link_via(ui2d_graph *g, int id, int from, int to, const ui2d_vec2 *pts, int n) { ui2d_graph_link_via_dir(g, id, from, to, pts, NULL, n); }
void ui2d_graph_link_via_dir(ui2d_graph *g, int id, int from, int to, const ui2d_vec2 *pts, const ui2d_vec2 *dirs, int n) {
    g->links = (link *)ui2d_graph__grow(g->links, &g->caplinks, g->nlinks + 1, sizeof *g->links);
    link l = { id, from, to, g->nvias, n > 0 ? n : 0, dirs != NULL && n > 0, { 0, 0, 0, 0 } };
    g->links[g->nlinks++] = l;
    if (l.dirs) {
        g->vdirs = (ui2d_vec2 *)ui2d_graph__grow(g->vdirs, &g->capvdirs, g->nvias + n, sizeof *g->vdirs);
        memcpy(g->vdirs + g->nvias, dirs, sizeof *dirs * (size_t)n);
    }
    if (n > 0) {
        g->vias = (ui2d_vec2 *)ui2d_graph__grow(g->vias, &g->capvias, g->nvias + n, sizeof *g->vias);
        memcpy(g->vias + g->nvias, pts, sizeof *pts * (size_t)n);
        g->nvias += n;
    }
}
void ui2d_graph_link_tint(ui2d_graph *g, ui2d_color c) { if (g->nlinks) g->links[g->nlinks - 1].tint = c; }
void ui2d_graph_link(ui2d_graph *g, int id, int from, int to) { ui2d_graph_link_via(g, id, from, to, NULL, 0); }

static void curve(ui2d_vec2 a, ui2d_vec2 b, ui2d_vec2 *c1, ui2d_vec2 *c2) {
    float d = fmaxf(40, fabsf(b.x - a.x) * 0.5f);
    *c1 = v2(a.x + d, a.y);
    *c2 = v2(b.x - d, b.y);
}
// a stretch between two points going ta at a, tb at b (units); a pin's end eases long, between two ties a third each way
// (so a bundle between two ties lies straight, and fans out near its ends: Replay's ties)
void ui2d_graph_curve(ui2d_vec2 a, ui2d_vec2 ta, bool pin_a, ui2d_vec2 b, ui2d_vec2 tb, bool pin_b, ui2d_vec2 *c1, ui2d_vec2 *c2) {
    float dist = sqrtf((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
    float ha = pin_a ? fmaxf(dist * 0.4f, 30) : dist * 0.5f, hb = pin_b ? fmaxf(dist * 0.4f, 30) : dist * 0.5f;
    if (!pin_a && !pin_b) ha = hb = dist / 3;
    *c1 = v2(a.x + ta.x * ha, a.y + ta.y * ha);
    *c2 = v2(b.x - tb.x * hb, b.y - tb.y * hb);
}
static void stretch_ctrl(const ui2d_graph *g, const link *l, int k, ui2d_vec2 p0, ui2d_vec2 p3, ui2d_vec2 *c1, ui2d_vec2 *c2) {
    if (!l->dirs) { curve(p0, p3, c1, c2); return; }
    ui2d_vec2 t0 = k == 0 ? v2(1, 0) : g->vdirs[l->via + k - 1], t3 = k == l->nvia ? v2(1, 0) : g->vdirs[l->via + k];
    ui2d_graph_curve(p0, t0, k == 0, p3, t3, k == l->nvia, c1, c2);
}
static float seg_dist(ui2d_vec2 p, ui2d_vec2 a, ui2d_vec2 b) {
    float dx = b.x - a.x, dy = b.y - a.y, l = dx * dx + dy * dy;
    float t = l > 0 ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / l : 0;
    t = fminf(1, fmaxf(0, t));
    float ex = a.x + dx * t - p.x, ey = a.y + dy * t - p.y;
    return sqrtf(ex * ex + ey * ey);
}
static float curve_dist(ui2d_vec2 m, ui2d_vec2 a, ui2d_vec2 c1, ui2d_vec2 c2, ui2d_vec2 b) {
    float best = 1e30f;
    ui2d_vec2 prev = a;
    for (int i = 1; i <= 16; i++) {
        float t = i / 16.0f, s = 1 - t;
        ui2d_vec2 q = v2(s * s * s * a.x + 3 * s * s * t * c1.x + 3 * s * t * t * c2.x + t * t * t * b.x,
                         s * s * s * a.y + 3 * s * s * t * c1.y + 3 * s * t * t * c2.y + t * t * t * b.y);
        float d = seg_dist(m, prev, q);
        if (d < best) best = d;
        prev = q;
    }
    return best;
}

static void minimap(ui2d_graph *g) {
    ui2d_ctx *u = g->u;
    const ui2d_graph_style *s = &g->st;
    if (!s->minimap || g->bx1 <= g->bx0 || g->area.w < 260 || g->area.h < 180) return;
    ui2d_layer(u, 3);
    float mw = fminf(200, g->area.w * 0.25f), mh = mw * MINI_H / MINI_W;
    ui2d_rect box = rc(g->area.x + g->area.w - mw - 10, g->area.y + g->area.h - mh - 10, mw, mh);
    // the whole graph and the view, together
    float x0 = fminf(g->bx0, g->canvas.x), y0 = fminf(g->by0, g->canvas.y);
    float x1 = fmaxf(g->bx1, g->canvas.x + g->canvas.w), y1 = fmaxf(g->by1, g->canvas.y + g->canvas.h);
    float k = fminf(mw / (x1 - x0), mh / (y1 - y0));
    float ox = box.x + (mw - (x1 - x0) * k) / 2, oy = box.y + (mh - (y1 - y0) * k) / 2;
    ui2d_vec2 mp = ui2d_mouse(u);         // (dim; the mouse over it: clearer)
    bool over = mp.x >= box.x && mp.x < box.x + box.w && mp.y >= box.y && mp.y < box.y + box.h;
    float ma = over ? 1.0f : 0.45f;
    ui2d_rect_fill(u, box, 4, ui2d_graph__rgba(14, 15, 19, (int)(220 * (over ? 1 : 0.55f))));
    if (g->nrects <= 3000) {              // each node: a box in its header's colour (at least a pixel)
        for (int i = 0; i < g->nrects; i++) {
            nrect *r = &g->rects[i];
            ui2d_color c = r->c; c.a = (uint8_t)(230 * ma);
            ui2d_rect_fill(u, rc(ox + (r->x - x0) * k, oy + (r->y - y0) * k, fmaxf(1.5f, r->w * k), fmaxf(1.5f, r->h * k)), 0, c);
        }
    } else {                              // (huge: counted into cells, so what's drawn doesn't grow with the graph)
        static unsigned short cells[MINI_W * MINI_H];
        memset(cells, 0, sizeof cells);
        int most = 0;
        for (int i = 0; i < g->nrects; i++) {
            nrect *r = &g->rects[i];
            int cx = (int)((ox + (r->x + r->w / 2 - x0) * k - box.x) / mw * MINI_W), cy = (int)((oy + (r->y + r->h / 2 - y0) * k - box.y) / mh * MINI_H);
            if (cx < 0 || cy < 0 || cx >= MINI_W || cy >= MINI_H) continue;
            unsigned short *c = &cells[cy * MINI_W + cx];
            if (*c < 65535) (*c)++;
            if (*c > most) most = *c;
        }
        float cw = mw / MINI_W, ch = mh / MINI_H;
        for (int cy = 0; cy < MINI_H; cy++)
            for (int cx = 0; cx < MINI_W; cx++) {
                int n = cells[cy * MINI_W + cx];
                if (!n) continue;
                int a = (int)((90 + 165.0f * sqrtf((float)n / (float)most)) * ma);
                ui2d_rect_fill(u, rc(box.x + cx * cw, box.y + cy * ch, cw, ch), 0, ui2d_graph__rgba(150, 160, 185, a));
            }
    }
    ui2d_rect view = rc(ox + (g->canvas.x - x0) * k, oy + (g->canvas.y - y0) * k, g->canvas.w * k, g->canvas.h * k);
    ui2d_color vc = s->selected; vc.a = (uint8_t)(vc.a * (over ? 1 : 0.6f));
    ui2d_rect_stroke(u, view, 0, 1, vc);
    // a click or a drag there: the view goes there
    ui2d_item it = ui2d_interact(u, BG ^ 0x6d696e69ull, box);
    if ((it.pressed || it.dragging) && it.button == 0) {
        ui2d_vec2 m = ui2d_mouse(u);
        float cx = x0 + (m.x - ox) / k, cy = y0 + (m.y - oy) / k;
        g->view->x = g->area.w / 2 - cx * g->view->zoom;
        g->view->y = g->area.h / 2 - cy * g->view->zoom;
    }
    ui2d_layer(u, 0);
}

void ui2d_graph_end(ui2d_graph *g) {
    ui2d_ctx *u = g->u;
    const ui2d_graph_style *s = &g->st;
    pins_index(g);
    ui2d_vec2 m = ui2d_mouse(u);
    g->move = g->next_move;               // (this frame's drag: applied to the selection as the next frame's nodes come)
    g->next_move = v2(0, 0);
    if (!ui2d_get_input(u)->down[0]) g->dragging_nodes = false;
    // an input pressed: its wire comes off and follows the mouse from its output
    if (g->detach) {
        for (int i = 0; i < g->nlinks; i++)
            if (g->links[i].to == g->detach) {
                event e = { EV_REMOVED, g->links[i].id, 0, 0, { 0, 0 } };
                ui2d_graph__emit(g, e);
                g->wire_pin = g->links[i].from;
                g->links[i] = g->links[--g->nlinks];
                break;
            }
        g->detach = 0;
    }
    // the wires: under the nodes; out of view: their hull's test and nothing else
    ui2d_layer(u, 0);
    int hover = 0;
    float best = 6 / g->view->zoom;
    for (int i = 0; i < g->nlinks; i++) {
        link *l = &g->links[i];
        pin *a = pin_get(g, l->from), *b = pin_get(g, l->to);
        g->stats.links++;
        if (!a || !b) continue;
        if (g->lod && a->type != 0) continue;   // (far out: the flow alone, the rest would be a blur)
        ui2d_color c = pin_color(g, a);
        bool lit = g->hover_pin && !g->wiring && (l->from == g->hover_pin || l->to == g->hover_pin);   // (the pin under the mouse: its wires, and the pins at their other ends)
        bool dim = g->hover_pin && !g->wiring && !lit;
        float th = s->wire / g->view->zoom * (g->view->zoom > 1 ? sqrtf(g->view->zoom) : 1);   // (as wide on screen, a little wider close up)
        if (g->lod) th = 1 / g->view->zoom;
        if (l->tint.a) c = ui2d_graph__rgba((c.r * (255 - l->tint.a) + l->tint.r * l->tint.a) / 255, (c.g * (255 - l->tint.a) + l->tint.g * l->tint.a) / 255, (c.b * (255 - l->tint.a) + l->tint.b * l->tint.a) / 255, 255);
        if (l->id == g->sel_link) { c = s->selected; th *= 1.8f; }
        if (lit) { th *= 1.7f; c = ui2d_graph__rgba((c.r + 255) / 2, (c.g + 255) / 2, (c.b + 255) / 2, 255); }
        if (dim) c.a = (uint8_t)(c.a * 0.35f);
        bool drawn = false;
        for (int k = 0; k <= l->nvia; k++) {   // (through its points: a curve each stretch, each culled alone)
            ui2d_vec2 p0 = k == 0 ? v2(a->x, a->y) : g->vias[l->via + k - 1];
            ui2d_vec2 p3 = k == l->nvia ? v2(b->x, b->y) : g->vias[l->via + k], c1, c2;
            stretch_ctrl(g, l, k, p0, p3, &c1, &c2);
            float x0 = fminf(fminf(p0.x, p3.x), fminf(c1.x, c2.x)), x1 = fmaxf(fmaxf(p0.x, p3.x), fmaxf(c1.x, c2.x));
            float y0 = fminf(p0.y, p3.y), y1 = fmaxf(p0.y, p3.y);
            if (!ui2d_visible(u, rc(x0 - 4, y0 - 4, x1 - x0 + 8, y1 - y0 + 8))) continue;
            drawn = true;
            if (!g->hover_pin && !g->wiring && ui2d_get_input(u)->mouse_in && !g->lod) {
                float d = curve_dist(m, p0, c1, c2, p3);
                if (d < best) { best = d; hover = l->id; }
            }
            if (!g->lod && !dim) ui2d_bezier(u, p0, c1, c2, p3, th + 2.4f / g->view->zoom, ui2d_graph__rgba(14, 15, 20, 210));   // (a dark outline: wires that cross stay apart)
            ui2d_bezier(u, p0, c1, c2, p3, th, c);
            if (s->flow > 0 && a->type == 0 && !g->lod) {   // (the flow: dots running along it, a dot every 40 units)
                float len = fmaxf(1, sqrtf((p3.x - p0.x) * (p3.x - p0.x) + (p3.y - p0.y) * (p3.y - p0.y)) * 1.15f);
                float sp = 40, off = (float)fmod(s->time * s->flow, sp);
                for (float d0 = off; d0 < len; d0 += sp) {
                    float t = d0 / len, it = 1 - t;
                    ui2d_vec2 q = v2(it * it * it * p0.x + 3 * it * it * t * c1.x + 3 * it * t * t * c2.x + t * t * t * p3.x,
                                     it * it * it * p0.y + 3 * it * it * t * c1.y + 3 * it * t * t * c2.y + t * t * t * p3.y);
                    ui2d_circle_fill(u, q, th * 1.6f, ui2d_graph__rgba(255, 196, 90, 230));
                }
            }
        }
        if (drawn) g->stats.links_drawn++;
        if (lit && !g->lod) {
            pin *o = l->from == g->hover_pin ? b : a;
            ui2d_layer(u, 2);
            ui2d_circle_fill(u, v2(o->x, o->y), s->pin_r * 1.9f, ui2d_graph__rgba(c.r, c.g, c.b, 90));
            ui2d_circle_fill(u, v2(o->x, o->y), s->pin_r * 1.2f, c);
            ui2d_layer(u, 0);
        }
    }
    g->hover_link = hover;
    if (hover && hover != g->sel_link) {
        for (int i = 0; i < g->nlinks; i++) if (g->links[i].id == hover) {
            link *l = &g->links[i];
            pin *a = pin_get(g, l->from), *b = pin_get(g, l->to);
            for (int k = 0; k <= l->nvia; k++) {
                ui2d_vec2 p0 = k == 0 ? v2(a->x, a->y) : g->vias[l->via + k - 1];
                ui2d_vec2 p3 = k == l->nvia ? v2(b->x, b->y) : g->vias[l->via + k], c1, c2;
                stretch_ctrl(g, l, k, p0, p3, &c1, &c2);
                ui2d_bezier(u, p0, c1, c2, p3, s->wire * 1.6f / g->view->zoom, s->wire_hover);
            }
        }
    }
    // a wire being drawn, over everything; let go: on a pin, a link
    if (g->wiring) {
        bool released = !ui2d_get_input(u)->down[0];
        pin *a = pin_get(g, g->wire_pin);
        if (a && !released) {
            ui2d_layer(u, 3);
            ui2d_vec2 p0 = v2(a->x, a->y), p3 = m, c1, c2;
            if (a->out) curve(p0, p3, &c1, &c2); else curve(p3, p0, &c2, &c1);
            ui2d_bezier(u, p0, c1, c2, p3, s->wire / g->view->zoom * 1.2f, pin_color(g, a));
            ui2d_layer(u, 0);
        }
        if (a && released) {             // (the pin under the mouse: of the other kind and the same type)
            pin *hit = NULL;
            float r = s->pin_r * 2.2f, best = 1e30f;
            if (g->snap > 0 && g->snap / g->view->zoom > r) r = g->snap / g->view->zoom;   // (snapping: the nearest within snap pixels)
            for (int i = 0; i < g->npins; i++) {
                pin *p = &g->pins[i];
                if (!p->shown || p->out == a->out || p->node == a->node || p->type != a->type) continue;
                float dx = p->x - m.x, dy = p->y - m.y, d2 = dx * dx + dy * dy;
                if (fabsf(dx) < r && fabsf(dy) < r && d2 < best) { hit = p; best = d2; }
            }
            if (hit) {
                event e = { EV_MADE, a->out ? a->id : hit->id, a->out ? hit->id : a->id, 0, { 0, 0 } };
                ui2d_graph__emit(g, e);
            }
            g->wiring = false;
            g->wire_pin = 0;
        }
        if (!a) { g->wiring = false; g->wire_pin = 0; }
    }
    // the selection box
    if (g->boxing) {
        ui2d_layer(u, 3);
        ui2d_rect b = rc(fminf(g->box0.x, g->box1.x), fminf(g->box0.y, g->box1.y), fabsf(g->box1.x - g->box0.x), fabsf(g->box1.y - g->box0.y));
        ui2d_rect_fill(u, b, 0, s->box);
        ui2d_rect_stroke(u, b, 0, 1 / g->view->zoom, s->selected);
        ui2d_layer(u, 0);
    }
    g->box_done = false;
    ui2d_pop_transform(u);
    minimap(g);
    ui2d_pop_clip(u);
    g->ended = g->nev;
}

void ui2d_graph_set_add(ui2d_graph *g, bool add) { g->add = add; }
void ui2d_graph_set_pan(ui2d_graph *g, bool pan) { g->no_pan = !pan; }
void ui2d_graph_pan_start(ui2d_graph *g) {   // (the host's item pressed with the right or middle button: pans as the background does)
    if (!g->u || !g->view || g->no_pan) return;
    ui2d_vec2 cm = ui2d_mouse(g->u);
    g->panning = true;
    g->last = v2(g->area.x + g->view->x + cm.x * g->view->zoom, g->area.y + g->view->y + cm.y * g->view->zoom);
}
void ui2d_graph_set_wiring(ui2d_graph *g, int mode, float snap) { g->wire_mode = mode; g->snap = snap; }
int ui2d_graph_hovered_pin(const ui2d_graph *g) { return g->hover_pin; }
