// ux_dock.c: docked panels on ux (ux_dock.h)
#include "ux_dock.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define UXD_NODES 64
#define UXD_TABS 16
#define UXD_LEAVES 32
typedef struct uxd_node {
    int kind;                             // 0 free, 1 a leaf, 2 a split
    char dir;                             // (a split's) 'h' side by side, 'v' one over the other
    float ratio;                          // (its first part's share)
    int a, b, parent;
    int tabs[UXD_TABS], ntabs, front;     // (a leaf's) its panels, in order; the one in front (a panel)
    ui2d_rect r;                          // (laid out this frame)
} uxd_node;
struct ux_dock {
    uxd_node n[UXD_NODES];
    int root;
    int leaves[UXD_LEAVES], nleaves;      // (shown this frame, in order)
    ui2d_rect body[UXD_LEAVES], strip[UXD_LEAVES];
    int front[UXD_LEAVES];
    int who[UXD_LEAVES][UXD_TABS], nwho[UXD_LEAVES];   // (each leaf's tabs shown, in order, and where they are)
    float xs[UXD_LEAVES][UXD_TABS + 1];
    ui2d_rect all;                        // (the whole of it: its edges take a tab too)
    int drag;                             // a panel's tab being dragged (-1 none), from which leaf
    int drag_from;
    const ux_dock_panel *panels;
    const bool *show;
    int npanels;
    ui2d_rect target;                     // where a tab dragged would land, as drawn: easing to the place under the mouse
    float target_a;                       // (and shown as much: 0 none)
};

ux_dock *ux_dock_new(void) {
    ux_dock *d = calloc(1, sizeof *d);
    d->root = -1;
    d->drag = -1;
    return d;
}
void ux_dock_free(ux_dock *d) { free(d); }

static int uxd_alloc(ux_dock *d) {
    for (int i = 0; i < UXD_NODES; i++) if (!d->n[i].kind) { memset(&d->n[i], 0, sizeof d->n[i]); d->n[i].parent = -1; d->n[i].front = -1; return i; }
    return -1;
}

// ---- the text: "dock1 h0.16([*Scene],...)" ------------------------------------------------------------------

static int uxd_parse(ux_dock *d, const char **p, const ux_dock_panel *panels, int np, bool *seen) {
    const char *s = *p;
    while (*s == ' ') s++;
    if (*s == 'h' || *s == 'v') {
        int k = uxd_alloc(d);
        if (k < 0) return -1;
        d->n[k].kind = 2; d->n[k].dir = *s;
        char *end;
        d->n[k].ratio = strtof(s + 1, &end);
        s = end;
        if (*s != '(') return -1;
        s++;
        int a = uxd_parse(d, &s, panels, np, seen);
        if (a < 0 || *s != ',') return -1;
        s++;
        int b = uxd_parse(d, &s, panels, np, seen);
        if (b < 0 || *s != ')') return -1;
        s++;
        d->n[k].a = a; d->n[k].b = b;
        d->n[a].parent = d->n[b].parent = k;
        if (d->n[k].ratio <= 0.02f || d->n[k].ratio >= 0.98f) d->n[k].ratio = 0.5f;
        *p = s;
        return k;
    }
    if (*s != '[') return -1;
    int k = uxd_alloc(d);
    if (k < 0) return -1;
    d->n[k].kind = 1;
    s++;
    while (*s && *s != ']') {             // an item: [*|-]title, then , or ]
        bool star = *s == '*';
        if (*s == '*' || *s == '-') s++;
        const char *t = s;
        while (*s && *s != ',' && *s != ']') s++;
        int tl = (int)(s - t);
        for (int i = 0; i < np; i++)
            if (panels[i].title && (int)strlen(panels[i].title) == tl && !strncmp(panels[i].title, t, (size_t)tl) && !seen[i] && d->n[k].ntabs < UXD_TABS) {
                seen[i] = true;
                if (star) d->n[k].front = i;
                d->n[k].tabs[d->n[k].ntabs++] = i;
            }
        if (*s == ',') s++;
    }
    if (*s != ']') return -1;
    s++;
    if (d->n[k].front < 0 && d->n[k].ntabs) d->n[k].front = d->n[k].tabs[0];
    *p = s;
    return k;
}

bool ux_dock_load(ux_dock *d, const char *text, const ux_dock_panel *panels, int n) {
    ux_dock was = *d;
    memset(d->n, 0, sizeof d->n);
    const char *p = text;
    if (!strncmp(p, "dock1", 5)) p += 5;
    bool seen[64] = { false };
    if (n > 64) n = 64;
    int r = uxd_parse(d, &p, panels, n, seen);
    if (r < 0) { *d = was; return false; }
    d->root = r;
    d->drag = -1;
    return true;
}

static int uxd_write(const ux_dock *d, int k, const ux_dock_panel *panels, const bool *show, char *out, int cap, int o) {
    const uxd_node *nd = &d->n[k];
    if (nd->kind == 2) {
        o += snprintf(out + o, o < cap ? cap - o : 0, "%c%.3g(", nd->dir, nd->ratio);
        o = uxd_write(d, nd->a, panels, show, out, cap, o);
        o += snprintf(out + o, o < cap ? cap - o : 0, ",");
        o = uxd_write(d, nd->b, panels, show, out, cap, o);
        return o + snprintf(out + o, o < cap ? cap - o : 0, ")");
    }
    o += snprintf(out + o, o < cap ? cap - o : 0, "[");
    for (int i = 0; i < nd->ntabs; i++) {
        int p = nd->tabs[i];
        const char *mark = p == nd->front ? "*" : show && !show[p] ? "-" : "";
        o += snprintf(out + o, o < cap ? cap - o : 0, "%s%s%s", i ? "," : "", mark, panels[p].title);
    }
    return o + snprintf(out + o, o < cap ? cap - o : 0, "]");
}
int ux_dock_save(const ux_dock *d, const ux_dock_panel *panels, int n, char *out, int cap) {
    (void)n;
    if (cap <= 0) return 0;
    out[0] = 0;
    if (d->root < 0) return 0;
    int o = snprintf(out, (size_t)cap, "dock1 ");
    return uxd_write(d, d->root, panels, d->show, out, cap, o);
}

// ---- changes ------------------------------------------------------------------------------------------------

static int uxd_leaf_of(const ux_dock *d, int panel) {
    for (int i = 0; i < UXD_NODES; i++)
        if (d->n[i].kind == 1) for (int t = 0; t < d->n[i].ntabs; t++) if (d->n[i].tabs[t] == panel) return i;
    return -1;
}
static bool uxd_shown(const ux_dock *d, int k, const bool *show) {   // a part with something shown
    const uxd_node *nd = &d->n[k];
    if (nd->kind == 2) return uxd_shown(d, nd->a, show) || uxd_shown(d, nd->b, show);
    for (int t = 0; t < nd->ntabs; t++) if (!show || show[nd->tabs[t]]) return true;
    return false;
}
static void uxd_take(ux_dock *d, int panel) {   // a panel out of its leaf (an empty leaf: gone, its sibling in its split's place)
    int k = uxd_leaf_of(d, panel);
    if (k < 0) return;
    uxd_node *L = &d->n[k];
    int at = 0;
    while (at < L->ntabs && L->tabs[at] != panel) at++;
    memmove(L->tabs + at, L->tabs + at + 1, (size_t)(L->ntabs - at - 1) * sizeof(int));
    L->ntabs--;
    if (L->front == panel) L->front = L->ntabs ? L->tabs[at < L->ntabs ? at : L->ntabs - 1] : -1;
    if (L->ntabs || L->parent < 0) return;
    int sp = L->parent, sib = d->n[sp].a == k ? d->n[sp].b : d->n[sp].a, gp = d->n[sp].parent;
    d->n[sib].parent = gp;
    if (gp < 0) d->root = sib;
    else if (d->n[gp].a == sp) d->n[gp].a = sib;
    else d->n[gp].b = sib;
    d->n[k].kind = d->n[sp].kind = 0;
}
static void uxd_put(ux_dock *d, int leaf, int panel, int at) {   // a panel's tab in a leaf (at: where, -1 the end), in front
    uxd_node *L = &d->n[leaf];
    if (L->ntabs >= UXD_TABS) return;
    if (at < 0 || at > L->ntabs) at = L->ntabs;
    memmove(L->tabs + at + 1, L->tabs + at, (size_t)(L->ntabs - at) * sizeof(int));
    L->tabs[at] = panel;
    L->ntabs++;
    L->front = panel;
}
static void uxd_split_all(ux_dock *d, int panel, int side) {   // the whole layout's side (1 left 2 right 3 top 4 bottom): a leaf there
    int nl = uxd_alloc(d);
    if (nl < 0) return;
    d->n[nl].kind = 1;
    int sp = uxd_alloc(d);
    if (sp < 0) { d->n[nl].kind = 0; return; }
    uxd_node *S = &d->n[sp];
    S->kind = 2; S->dir = side <= 2 ? 'h' : 'v';
    bool first = side == 1 || side == 3;
    S->ratio = first ? 0.25f : 0.75f;
    S->parent = -1;
    S->a = first ? nl : d->root; S->b = first ? d->root : nl;
    d->n[nl].parent = d->n[d->root].parent = sp;
    d->root = sp;
    uxd_put(d, nl, panel, -1);
}
static void uxd_split(ux_dock *d, int leaf, int panel, int side) {   // leaf's side (1 left 2 right 3 top 4 bottom): a leaf of its own, panel in it
    int nl = uxd_alloc(d);
    if (nl < 0) return;
    d->n[nl].kind = 1;
    int sp = uxd_alloc(d);
    if (sp < 0) { d->n[nl].kind = 0; return; }
    uxd_node *S = &d->n[sp];
    S->kind = 2; S->dir = side <= 2 ? 'h' : 'v';
    bool first = side == 1 || side == 3;
    S->ratio = first ? 0.3f : 0.7f;
    int gp = d->n[leaf].parent;
    S->parent = gp;
    if (gp < 0) d->root = sp;
    else if (d->n[gp].a == leaf) d->n[gp].a = sp;
    else d->n[gp].b = sp;
    S->a = first ? nl : leaf; S->b = first ? leaf : nl;
    d->n[nl].parent = d->n[leaf].parent = sp;
    uxd_put(d, nl, panel, -1);
}
void ux_dock_front(ux_dock *d, int panel) {
    int k = uxd_leaf_of(d, panel);
    if (k >= 0) d->n[k].front = panel;
}

// ---- a frame ------------------------------------------------------------------------------------------------

#define UXD_GAP 5.0f
static void uxd_place(ux *x, ux_dock *d, int k, ui2d_rect r, const bool *show) {
    uxd_node *nd = &d->n[k];
    nd->r = r;
    if (nd->kind == 1) {
        if (d->nleaves < UXD_LEAVES && uxd_shown(d, k, show)) d->leaves[d->nleaves++] = k;
        return;
    }
    bool sa = uxd_shown(d, nd->a, show), sb = uxd_shown(d, nd->b, show);
    if (!sa || !sb) {                     // (one part empty: the other has it all)
        if (sa) uxd_place(x, d, nd->a, r, show);
        if (sb) uxd_place(x, d, nd->b, r, show);
        return;
    }
    bool h = nd->dir == 'h';
    float len = h ? r.w : r.h, at = roundf(len * nd->ratio);
    ui2d_rect ra = r, rb = r, grip = r;
    if (h) { ra.w = at - UXD_GAP / 2; rb.x = r.x + at + UXD_GAP / 2; rb.w = r.w - at - UXD_GAP / 2; grip = (ui2d_rect){ r.x + at - UXD_GAP, r.y, UXD_GAP * 2, r.h }; }
    else { ra.h = at - UXD_GAP / 2; rb.y = r.y + at + UXD_GAP / 2; rb.h = r.h - at - UXD_GAP / 2; grip = (ui2d_rect){ r.x, r.y + at - UXD_GAP, r.w, UXD_GAP * 2 }; }
    char id[24];
    snprintf(id, sizeof id, "split%d", k);
    ux_canvas_io io = ux_canvas(x, grip, id);   // (dragged: the ratio)
    if (io.hovered || io.down) ux_set_mouse_look(x, h ? UX_CURSOR_EW : UX_CURSOR_NS);
    if (io.down && io.button == 0) {
        ui2d_vec2 m = ui2d_mouse(ux_ui2d(x));
        float f = h ? (m.x - r.x) / r.w : (m.y - r.y) / r.h, lo = 60 / len;
        nd->ratio = fminf(fmaxf(f, lo), 1 - lo);
    }
    if (io.hovered || io.down) {
        const ux_theme *th = ux_get_theme(x);
        ui2d_rect line = h ? (ui2d_rect){ r.x + at - 1, r.y, 2, r.h } : (ui2d_rect){ r.x, r.y + at - 1, r.w, 2 };
        ui2d_rect_fill(ux_ui2d(x), line, 1, th->c[io.down ? UX_ACCENT : UX_BORDER]);
    }
    uxd_place(x, d, nd->a, ra, show);
    uxd_place(x, d, nd->b, rb, show);
}

int ux_dock_begin(ux *x, ux_dock *d, ui2d_rect r, const ux_dock_panel *panels, bool *show, int n) {
    d->panels = panels; d->show = show; d->npanels = n;
    d->nleaves = 0;
    d->all = r;
    if (d->root < 0) return 0;
    for (int i = 0; i < n; i++) if (show[i] && uxd_leaf_of(d, i) < 0) {   // (shown, and nowhere: in the first leaf)
        for (int k = 0; k < UXD_NODES; k++) if (d->n[k].kind == 1) { uxd_put(d, k, i, -1); break; }
    }
    ux_push_id(x, "dock");
    uxd_place(x, d, d->root, r, show);
    const ux_theme *th = ux_get_theme(x);
    ui2d_ctx *u = ux_ui2d(x);
    float sh = th->row + 10;
    for (int i = 0; i < d->nleaves; i++) {   // each leaf: its strip (its tabs shown), its body under it
        uxd_node *L = &d->n[d->leaves[i]];
        ui2d_rect lr = L->r, strip = { lr.x, lr.y, lr.w, sh }, body = { lr.x, lr.y + sh, lr.w, lr.h - sh };
        ux_tab tabs[UXD_TABS];
        int who[UXD_TABS], nt = 0, at = 0;
        bool front_shown = false;
        for (int t = 0; t < L->ntabs; t++) if (show[L->tabs[t]] && L->tabs[t] == L->front) front_shown = true;
        for (int t = 0; t < L->ntabs; t++) {
            int p = L->tabs[t];
            if (!show[p]) continue;
            if (!front_shown) { L->front = p; front_shown = true; }
            if (p == L->front) at = nt;
            tabs[nt] = (ux_tab){ panels[p].title, panels[p].icon, NULL, panels[p].dirty, true };
            who[nt++] = p;
        }
        ui2d_rect_fill(u, lr, th->radius + 2, th->c[UX_SURFACE]);   // (the panel's card: the strip, the body)
        ui2d_rect_fill(u, body, 0, th->c[UX_BG]);
        char id[24];
        snprintf(id, sizeof id, "tabs%d", d->leaves[i]);
        int close = -1, drag = -1;
        ui2d_rect tr = { strip.x + 4, strip.y + 4, strip.w - 8, strip.h - 4 };
        int pick = ux_tabs_ex(x, id, tr, tabs, nt, at, &close, &drag);
        ux_tabs_edges(x, tr, tabs, nt, at, d->xs[i]);
        memcpy(d->who[i], who, sizeof who);
        d->nwho[i] = nt;
        d->strip[i] = strip;
        if (pick >= 0) L->front = who[pick];
        if (close >= 0) show[who[close]] = false;
        if (drag >= 0 && d->drag < 0) { d->drag = who[drag]; d->drag_from = d->leaves[i]; }
        d->body[i] = body;
        d->front[i] = L->front;
    }
    ux_pop_id(x);
    return d->nleaves;
}

bool ux_dock_leaf(const ux_dock *d, int k, int *panel, ui2d_rect *body) {
    if (k < 0 || k >= d->nleaves) return false;
    *panel = d->front[k];
    *body = d->body[k];
    return *panel >= 0;
}

// a marker: a small square, a picture in it of where the tab would go (side 0 the middle, 1..4 left right top bottom;
// whole: the layout's edge, a fuller band); -> hovered
static bool uxd_marker(ux *x, ui2d_vec2 c, int side, bool whole, ui2d_vec2 m) {
    ui2d_ctx *u = ux_ui2d(x);
    const ux_theme *th = ux_get_theme(x);
    float s = 30;
    ui2d_rect b = { roundf(c.x - s / 2), roundf(c.y - s / 2), s, s };
    bool on = m.x >= b.x - 2 && m.x < b.x + b.w + 2 && m.y >= b.y - 2 && m.y < b.y + b.h + 2;
    ui2d_color a = th->c[UX_ACCENT];
    ui2d_rect_fill(u, (ui2d_rect){ b.x + 1, b.y + 2, b.w, b.h }, 5, (ui2d_color){ 0, 0, 0, 90 });
    ui2d_rect_fill(u, b, 5, on ? th->c[UX_ACCENT_SUBTLE] : th->c[UX_RAISED]);
    ui2d_rect_stroke(u, b, 5, 1, on ? a : th->c[UX_BORDER]);
    ui2d_rect g = { b.x + 6, b.y + 7, b.w - 12, b.h - 14 };   // (a panel's picture: its frame, the part the tab gets)
    ui2d_rect_stroke(u, g, 2, 1, th->c[on ? UX_TEXT : UX_TEXT2]);
    float k = whole ? 0.5f : 0.4f;
    ui2d_rect f = side == 0 ? (ui2d_rect){ g.x + 3, g.y + 3, g.w - 6, g.h - 6 } : side == 1 ? (ui2d_rect){ g.x, g.y, g.w * k, g.h } : side == 2 ? (ui2d_rect){ g.x + g.w * (1 - k), g.y, g.w * k, g.h }
                : side == 3 ? (ui2d_rect){ g.x, g.y, g.w, g.h * k } : (ui2d_rect){ g.x, g.y + g.h * (1 - k), g.w, g.h * k };
    ui2d_rect_fill(u, f, 1, on ? a : th->c[UX_TEXT3]);
    if (whole) ui2d_rect_stroke(u, (ui2d_rect){ b.x + 3, b.y + 3, b.w - 6, b.h - 6 }, 3, 1, (ui2d_color){ a.r, a.g, a.b, 120 });
    return on;
}

void ux_dock_end(ux *x, ux_dock *d) {
    if (d->drag < 0) return;
    ui2d_ctx *u = ux_ui2d(x);
    const ux_theme *th = ux_get_theme(x);
    ui2d_vec2 m = ui2d_mouse(u);
    ux_set_mouse_look(x, UX_CURSOR_MOVE);
    ui2d_layer(u, 3);
    // where it'd go: a strip (a tab there, at a place: a line), a leaf's marker (its middle, a side), the layout's edges
    int over = -1, side = -1, slot = -1, kind = 0;   // (kind 1: a strip; 2: a leaf's marker; 3: the layout's edge)
    ui2d_rect show = { 0 };
    float line_x = 0;
    for (int i = 0; i < d->nleaves; i++) {
        ui2d_rect st = d->strip[i];
        if (m.x < st.x || m.y < st.y || m.x >= st.x + st.w || m.y >= st.y + st.h) continue;
        int at = d->nwho[i];              // (before the tab whose middle is past the mouse)
        for (int t = 0; t < d->nwho[i]; t++) if (m.x < (d->xs[i][t] + d->xs[i][t + 1]) / 2) { at = t; break; }
        over = d->leaves[i]; kind = 1; slot = at;
        line_x = at < d->nwho[i] ? d->xs[i][at] - 1 : d->xs[i][d->nwho[i]] + 1;
    }
    int hover_leaf = -1;
    for (int i = 0; i < d->nleaves && kind == 0; i++) {
        ui2d_rect b = d->body[i];
        if (m.x >= b.x && m.y >= b.y && m.x < b.x + b.w && m.y < b.y + b.h) hover_leaf = i;
    }
    if (hover_leaf >= 0) {                // the compass over the leaf under the mouse: the middle, and its four sides
        ui2d_rect b = d->body[hover_leaf];
        ui2d_vec2 c = { b.x + b.w / 2, b.y + b.h / 2 };
        float g = 36;
        ui2d_vec2 at[5] = { c, { c.x - g, c.y }, { c.x + g, c.y }, { c.x, c.y - g }, { c.x, c.y + g } };
        for (int k = 0; k < 5; k++) if (uxd_marker(x, at[k], k, false, m)) { over = d->leaves[hover_leaf]; side = k; kind = 2; }
        if (kind == 2)
            show = side == 0 ? d->n[over].r : side == 1 ? (ui2d_rect){ b.x, b.y, b.w * 0.3f, b.h } : side == 2 ? (ui2d_rect){ b.x + b.w * 0.7f, b.y, b.w * 0.3f, b.h }
                 : side == 3 ? (ui2d_rect){ b.x, b.y, b.w, b.h * 0.3f } : (ui2d_rect){ b.x, b.y + b.h * 0.7f, b.w, b.h * 0.3f };
    }
    {                                     // the layout's edges: the whole of its side
        ui2d_rect a = d->all;
        ui2d_vec2 at[4] = { { a.x + 22, a.y + a.h / 2 }, { a.x + a.w - 22, a.y + a.h / 2 }, { a.x + a.w / 2, a.y + 22 }, { a.x + a.w / 2, a.y + a.h - 22 } };
        for (int k = 0; k < 4; k++) if (uxd_marker(x, at[k], k + 1, true, m)) { side = k + 1; kind = 3; over = -1; }
        if (kind == 3)
            show = side == 1 ? (ui2d_rect){ a.x, a.y, a.w * 0.25f, a.h } : side == 2 ? (ui2d_rect){ a.x + a.w * 0.75f, a.y, a.w * 0.25f, a.h }
                 : side == 3 ? (ui2d_rect){ a.x, a.y, a.w, a.h * 0.25f } : (ui2d_rect){ a.x, a.y + a.h * 0.75f, a.w, a.h * 0.25f };
    }
    int alone = 0;                        // (its leaf has nothing else shown: beside itself is nothing)
    for (int t = 0; t < d->n[d->drag_from].ntabs; t++) if (d->show[d->n[d->drag_from].tabs[t]] && d->n[d->drag_from].tabs[t] != d->drag) alone++;
    bool valid = kind == 1 || kind == 3 || (kind == 2 && !(over == d->drag_from && (side == 0 || alone == 0)));
    ui2d_color a = th->c[UX_ACCENT];
    bool lit = valid && kind != 1;        // the place: from where it was drawn to where it is now, over time (as CUI's)
    if (lit) {
        if (d->target_a < 0.02f) d->target = show;
        d->target.x = ux__ease(x, d->target.x, show.x, 18); d->target.y = ux__ease(x, d->target.y, show.y, 18);
        d->target.w = ux__ease(x, d->target.w, show.w, 18); d->target.h = ux__ease(x, d->target.h, show.h, 18);
    }
    d->target_a = ux__ease(x, d->target_a, lit ? 1 : 0, 24);
    if (d->target_a > 0.02f) {
        ui2d_layer(u, 2);                 // (under the markers)
        ui2d_rect_fill(u, d->target, th->radius + 2, (ui2d_color){ a.r, a.g, a.b, (uint8_t)(45 * d->target_a) });
        ui2d_rect_stroke(u, d->target, th->radius + 2, 2, (ui2d_color){ a.r, a.g, a.b, (uint8_t)(a.a * d->target_a) });
        ui2d_layer(u, 3);
    }
    if (kind == 1) {
        for (int i = 0; i < d->nleaves; i++) if (d->leaves[i] == over) {
            ui2d_rect st = d->strip[i];
            ui2d_rect_fill(u, (ui2d_rect){ roundf(line_x) - 1, st.y + 6, 3, st.h - 8 }, 1.5f, a);
            ui2d_rect_stroke(u, st, th->radius + 2, 1, (ui2d_color){ a.r, a.g, a.b, 120 });
        }
    }
    if (d->panels) {                      // (the tab, by the mouse)
        const char *t = d->panels[d->drag].title;
        float w = ux_text_w(x, UX_MEDIUM, th->text, t) + 24;
        ui2d_rect g = { m.x + 12, m.y + 10, w, th->row };
        ui2d_rect_fill(u, g, th->radius, th->c[UX_RAISED]);
        ui2d_rect_stroke(u, g, th->radius, 1, valid ? a : th->c[UX_BORDER]);
        ux_text_in(x, g, t, UX_MEDIUM, th->text, th->c[UX_TEXT], 0);
    }
    ui2d_layer(u, 0);
    if (!ui2d_get_input(u)->down[0]) {    // let go: there
        int p = d->drag;
        if (valid && kind == 1) {         // (a strip: its place; its own: moved along it)
            int li = -1;
            for (int i = 0; i < d->nleaves; i++) if (d->leaves[i] == over) li = i;
            int target_panel = li >= 0 && slot < d->nwho[li] ? d->who[li][slot] : -1;   // (the tab it goes before: -1 the end)
            if (target_panel != p && !(over == d->drag_from && alone == 0)) {
                uxd_take(d, p);
                if (d->n[over].kind == 1) {
                    int at = target_panel >= 0 ? -1 : d->n[over].ntabs;
                    if (target_panel >= 0) for (int t = 0; t < d->n[over].ntabs; t++) if (d->n[over].tabs[t] == target_panel) at = t;
                    uxd_put(d, over, p, at);
                } else {                  // (its leaf was the one, and it went: the first leaf)
                    for (int k = 0; k < UXD_NODES; k++) if (d->n[k].kind == 1) { uxd_put(d, k, p, -1); break; }
                }
            }
        } else if (valid && kind == 2) {
            uxd_take(d, p);
            if (side == 0) uxd_put(d, over, p, -1);
            else uxd_split(d, over, p, side);
        } else if (valid && kind == 3) {
            uxd_take(d, p);
            if (d->root >= 0) uxd_split_all(d, p, side);
            else { int k = uxd_alloc(d); d->n[k].kind = 1; d->root = k; uxd_put(d, k, p, -1); }
        }
        d->drag = -1; d->target_a = 0;
    }
}

#undef UXD_NODES
#undef UXD_TABS
#undef UXD_LEAVES
#undef UXD_GAP
