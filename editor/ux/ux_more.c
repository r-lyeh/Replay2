// ux_more.c: more of ux's widgets (included at the end of ux.c: its helpers are this file's): a min / max range, a
// curve and a gradient, an angle's dial and an X / Y pad, a number with - / + and its unit, a key's chord taken from
// the keyboard, a file's path with a picker, tags, a sparkline and a histogram, a search field, a text area
#include "ux_code.h"

// a property's row, h high (its label and its arrow at its top line); 0: the theme's
static ux__prop ux__prop_begin_h(ux *x, const char *label, const ux__val *now, float h) {
    float y0 = x->y;
    ux__prop p = ux__prop_begin(x, label, now);   // (one row: its label, its arrow)
    if (h > p.row.h) {                    // (taller: the cursor past it, the field down to its foot)
        float more = h - p.row.h;
        x->y += more;
        p.row.h = h;
        p.field.h += more;
        x->last_row = p.row;
    }
    (void)y0;
    return p;
}
// the field's width a property row would get (before it's laid out: tags wrap by it)
static float ux__field_w(ux *x) {
    float rw = x->w - x->indent, lw = fmaxf(56, fminf(rw * x->th.label, 200));
    return rw - lw - 18 - 2;
}
static float ux__clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static float ux__snap(float v, float lo, float hi, float step) {   // (on its steps; none: a thousandth of the range)
    float q = step > 0 ? step : (hi - lo) / 1000;
    if (q > 0) v = lo + roundf((v - lo) / q) * q;
    return ux__clampf(v, lo, hi);
}

// ---- 1. a min / max range: two handles on a track, the part between them filled; a press: the nearer handle there
// (between them, close to neither: both, dragged together); a double-click: typed as "a, b"
bool ux_prop_minmax(ux *x, const char *label, float *a, float *b, float lo, float hi, float step) {
    ux__val now = { 2, { *a, *b } };
    ux__prop p = ux__prop_begin(x, label, &now);
    if (p.revert) { *a = (float)p.s->base.n[0]; *b = (float)p.s->base.n[1]; return true; }
    uint64_t id = ux__mix(p.id, 1);
    ui2d_rect f = p.field;
    if (x->edit_id == id) {               // (typed: "a, b")
        int e = ux__edit_field(x, id, f, UX_MONO);
        if (e > 0) {
            float na = *a, nb = *b;
            if (sscanf(x->edit, "%f%*[ ,;]%f", &na, &nb) == 2) {
                if (na > nb) { float t = na; na = nb; nb = t; }
                na = ux__clampf(na, lo, hi); nb = ux__clampf(nb, lo, hi);
                bool ch = na != *a || nb != *b;
                *a = na; *b = nb;
                return ch;
            }
        }
        return false;
    }
    ux__state *s;
    ui2d_item it = ux__interact(x, id, f, &s);
    float tx0 = f.x + 8, tw = fmaxf(1, f.w - 16);
    float pa = tx0 + (*a - lo) / (hi - lo) * tw, pb = tx0 + (*b - lo) / (hi - lo) * tw;
    bool changed = false;
    static int which; static float grab_a, grab_b, grab_x;   // (the handle held: 0 a, 1 b, 2 both)
    float mx = ux_mouse(x).x;
    if (it.double_clicked) { char t[64]; snprintf(t, sizeof t, "%g, %g", *a, *b); ux__edit_open(x, id, t); }
    else if (it.pressed && it.button == 0) {
        x->drag_id = id;
        float da = fabsf(mx - pa), db = fabsf(mx - pb);
        which = da < 8 && da <= db ? 0 : db < 8 ? 1 : (mx > pa && mx < pb) ? 2 : da < db ? 0 : 1;
        if (which != 2) {                 // (the nearer handle: where the press was)
            float v = ux__snap(lo + (mx - tx0) / tw * (hi - lo), lo, hi, step);
            if (which == 0) { v = fminf(v, *b); changed = v != *a; *a = v; } else { v = fmaxf(v, *a); changed = v != *b; *b = v; }
        }
        grab_a = *a; grab_b = *b; grab_x = mx;
    }
    if (x->drag_id == id && ux_mouse_down(x, 0) && !it.pressed) {
        float dv = (mx - grab_x) / tw * (hi - lo);   // (as far as the mouse)
        float na = *a, nb = *b;
        if (which == 2) { float w = grab_b - grab_a; na = ux__snap(ux__clampf(grab_a + dv, lo, hi - w), lo, hi, step); nb = na + w; }
        else if (which == 0) na = fminf(ux__snap(grab_a + dv, lo, hi, step), *b);
        else nb = fmaxf(ux__snap(grab_b + dv, lo, hi, step), *a);
        if (na != *a || nb != *b) { *a = na; *b = nb; changed = true; }
    }
    if (x->drag_id == id && !ux_mouse_down(x, 0)) x->drag_id = 0;
    if (it.hovered) ux_set_mouse_look(x, UX_CURSOR_EW);
    ux__field_bg(x, f, s->hot, false, NULL);
    pa = tx0 + (*a - lo) / (hi - lo) * tw; pb = tx0 + (*b - lo) / (hi - lo) * tw;
    float cy = f.y + f.h - 6;
    ui2d_rect_fill(x->u, (ui2d_rect){ tx0, cy - 1.5f, tw, 3 }, 1.5f, ux__c(x, UX_BORDER));
    ui2d_rect_fill(x->u, (ui2d_rect){ pa, cy - 1.5f, pb - pa, 3 }, 1.5f, ux__c(x, UX_ACCENT));
    ui2d_color hc = ux__mixc(ux__c(x, UX_TEXT2), ux__c(x, UX_TEXT), s->hot);
    ui2d_circle_fill(x->u, (ui2d_vec2){ pa, cy }, 4.5f, hc);
    ui2d_circle_fill(x->u, (ui2d_vec2){ pb, cy }, 4.5f, hc);
    char t[64];
    snprintf(t, sizeof t, "%g - %g", *a, *b);
    ux_text_num(x, (ui2d_rect){ f.x + 6, f.y, f.w - 12, f.h - 8 }, t, UX_MONO, x->th.text_sm, ux__c(x, UX_TEXT), 0);
    return changed;
}

// ---- 2. a curve (y over x, both 0..1): its points dragged (their x kept between their neighbours', the ends' at 0 and
// 1), a double-click: a point there (on one: it gone, two kept); smooth through them (monotone: no overshoot)
float ux_curve_eval(const ux_curve *c, float t) {
    if (!c || c->n <= 0) return t;
    if (t <= c->x[0]) return c->y[0];
    if (t >= c->x[c->n - 1]) return c->y[c->n - 1];
    int i = 0;
    while (i < c->n - 2 && t > c->x[i + 1]) i++;
    float h = c->x[i + 1] - c->x[i];
    if (h <= 0) return c->y[i];
    float m[2];                           // (the slopes at its ends: Fritsch-Carlson, monotone)
    for (int k = 0; k < 2; k++) {
        int j = i + k;
        float dl = j > 0 ? (c->y[j] - c->y[j - 1]) / fmaxf(1e-6f, c->x[j] - c->x[j - 1]) : 0;
        float dr = j < c->n - 1 ? (c->y[j + 1] - c->y[j]) / fmaxf(1e-6f, c->x[j + 1] - c->x[j]) : 0;
        if (j == 0) m[k] = dr; else if (j == c->n - 1) m[k] = dl;
        else m[k] = dl * dr <= 0 ? 0 : 2 / (1 / dl + 1 / dr);
    }
    float u = (t - c->x[i]) / h, u2 = u * u, u3 = u2 * u;
    float v = (2 * u3 - 3 * u2 + 1) * c->y[i] + (u3 - 2 * u2 + u) * h * m[0] + (-2 * u3 + 3 * u2) * c->y[i + 1] + (u3 - u2) * h * m[1];
    return v;
}
static void ux__curve_text(const ux_curve *c, char *out, int cap) {
    int k = 0;
    for (int i = 0; i < c->n && k < cap - 24; i++) k += snprintf(out + k, (size_t)(cap - k), "%g,%g;", c->x[i], c->y[i]);
}
bool ux_prop_curve(ux *x, const char *label, ux_curve *c) {
    ux__val now = { 5, { 0 }, "" };
    ux__curve_text(c, now.s, sizeof now.s);
    ux__prop p = ux__prop_begin_h(x, label, &now, 96);
    if (p.revert) {
        ux_curve r = { 0 };
        for (const char *q = p.s->base.s; *q && r.n < UX_CURVE_MAX;) { if (sscanf(q, "%f,%f", &r.x[r.n], &r.y[r.n]) == 2) r.n++; q = strchr(q, ';'); if (!q) break; q++; }
        *c = r;
        return true;
    }
    if (c->n < 2) { c->n = 2; c->x[0] = 0; c->y[0] = 0; c->x[1] = 1; c->y[1] = 1; }
    uint64_t id = ux__mix(p.id, 1);
    ui2d_rect f = p.field, a = { f.x + 6, f.y + 6, f.w - 12, f.h - 12 };
    ux__state *s;
    ui2d_item it = ux__interact(x, id, f, &s);
    ui2d_vec2 m = ux_mouse(x);
    float mx = ux__clampf((m.x - a.x) / a.w, 0, 1), my = ux__clampf(1 - (m.y - a.y) / a.h, 0, 1);
    static int held = -1; static ui2d_vec2 press; static bool moved;
    int near = -1;
    for (int i = 0; i < c->n; i++) {
        float px = a.x + c->x[i] * a.w, py = a.y + (1 - c->y[i]) * a.h;
        if (fabsf(m.x - px) < 7 && fabsf(m.y - py) < 7) near = i;
    }
    bool changed = false;
    if (it.double_clicked) {
        if (near >= 0 && c->n > 2 && near > 0 && near < c->n - 1) {   // (on a point between the ends: gone)
            for (int i = near; i < c->n - 1; i++) { c->x[i] = c->x[i + 1]; c->y[i] = c->y[i + 1]; }
            c->n--; changed = true;
        } else if (near < 0 && c->n < UX_CURVE_MAX) {   // (elsewhere: a point there)
            int at = 0;
            while (at < c->n && c->x[at] < mx) at++;
            for (int i = c->n; i > at; i--) { c->x[i] = c->x[i - 1]; c->y[i] = c->y[i - 1]; }
            c->x[at] = mx; c->y[at] = my; c->n++; changed = true;
        }
        held = -1;
    } else if (it.pressed && it.button == 0) { held = near; x->drag_id = id; press = m; moved = false; }
    if (x->drag_id == id && fabsf(m.x - press.x) + fabsf(m.y - press.y) > 2) moved = true;   // (a click: the point stays)
    if (x->drag_id == id && ux_mouse_down(x, 0) && held >= 0 && held < c->n && moved) {
        float nx = held == 0 ? 0 : held == c->n - 1 ? 1 : ux__clampf(mx, c->x[held - 1] + 0.001f, c->x[held + 1] - 0.001f);
        if (nx != c->x[held] || my != c->y[held]) { c->x[held] = nx; c->y[held] = my; changed = true; }
    }
    if (x->drag_id == id && !ux_mouse_down(x, 0)) { x->drag_id = 0; held = -1; }
    if (near >= 0 || held >= 0) ux_set_mouse_look(x, UX_CURSOR_MOVE);
    ux__field_bg(x, f, s->hot, false, NULL);
    ui2d_color grid = ux__mixc(ux__c(x, UX_FIELD), ux__c(x, UX_BORDER), 0.5f);
    for (int k = 1; k < 4; k++) {
        ui2d_line(x->u, (ui2d_vec2){ a.x + a.w * k / 4, a.y }, (ui2d_vec2){ a.x + a.w * k / 4, a.y + a.h }, 1, grid);
        ui2d_line(x->u, (ui2d_vec2){ a.x, a.y + a.h * k / 4 }, (ui2d_vec2){ a.x + a.w, a.y + a.h * k / 4 }, 1, grid);
    }
    ui2d_vec2 pts[96];
    int np = (int)fminf(96, fmaxf(8, a.w / 4));
    for (int i = 0; i < np; i++) { float t = (float)i / (np - 1); pts[i] = (ui2d_vec2){ a.x + t * a.w, a.y + (1 - ux__clampf(ux_curve_eval(c, t), 0, 1)) * a.h }; }
    ui2d_polyline(x->u, pts, np, false, 2, ux__c(x, UX_ACCENT));
    for (int i = 0; i < c->n; i++) {
        ui2d_vec2 q = { a.x + c->x[i] * a.w, a.y + (1 - c->y[i]) * a.h };
        ui2d_circle_fill(x->u, q, i == near || i == held ? 5 : 4, i == near || i == held ? ux__c(x, UX_TEXT) : ux__c(x, UX_TEXT2));
    }
    return changed;
}

// ---- a gradient: colours at places 0..1 along a bar; its stops under it dragged (off the bar, down: gone, two kept), a
// click picks one (its colour: the picker), a double-click on the bar: a stop there (the colour it had)
void ux_gradient_eval(const ux_gradient *g, float t, uint8_t out[4]) {
    if (!g || g->n <= 0) { out[0] = out[1] = out[2] = (uint8_t)(t * 255); out[3] = 255; return; }
    int lo = -1, hi = -1;                 // (the stops either side: any order)
    for (int i = 0; i < g->n; i++) {
        if (g->at[i] <= t && (lo < 0 || g->at[i] > g->at[lo])) lo = i;
        if (g->at[i] >= t && (hi < 0 || g->at[i] < g->at[hi])) hi = i;
    }
    if (lo < 0) lo = hi;
    if (hi < 0) hi = lo;
    float k = g->at[hi] > g->at[lo] ? (t - g->at[lo]) / (g->at[hi] - g->at[lo]) : 0;
    for (int c = 0; c < 4; c++) out[c] = (uint8_t)lroundf(g->rgba[lo][c] + (g->rgba[hi][c] - g->rgba[lo][c]) * k);
}
static bool ux__pick_for(ux *x, uint64_t pid, ui2d_rect at, uint8_t rgba[4], bool open_it) {   // a colour's picker, under at, for this id (ux_prop_color's)
    bool picked = false;
    if (x->pick_open && x->pick_id == pid) {
        x->pick_frame = x->frame; x->pick_at = at;
        if (x->pick_changed) { x->pick_changed = false; picked = memcmp(rgba, x->pick_rgba, 4) != 0; memcpy(rgba, x->pick_rgba, 4); }
        else if (memcmp(rgba, x->pick_rgba, 4)) { memcpy(x->pick_rgba, rgba, 4); ux__rgb_hsv(rgba, &x->pick_h, &x->pick_s, &x->pick_v); }
    }
    if (open_it) {
        if (x->pick_open && x->pick_id == pid) x->pick_open = false;
        else {
            x->pick_open = true; x->pick_id = pid; x->pick_changed = false; x->pick_frame = x->frame; x->pick_at = at;
            memcpy(x->pick_rgba, rgba, 4); memcpy(x->pick_old, rgba, 4);
            x->pick_h = 0; ux__rgb_hsv(rgba, &x->pick_h, &x->pick_s, &x->pick_v);
        }
    }
    return picked;
}
static void ux__gradient_text(const ux_gradient *g, char *out, int cap) {
    int k = 0;
    for (int i = 0; i < g->n && k < cap - 32; i++) k += snprintf(out + k, (size_t)(cap - k), "%g:%02x%02x%02x%02x;", g->at[i], g->rgba[i][0], g->rgba[i][1], g->rgba[i][2], g->rgba[i][3]);
}
bool ux_prop_gradient(ux *x, const char *label, ux_gradient *g, int *picked_stop) {
    ux__val now = { 5, { 0 }, "" };
    ux__gradient_text(g, now.s, sizeof now.s);
    ux__prop p = ux__prop_begin_h(x, label, &now, x->th.row + 12);
    if (p.revert) {
        ux_gradient r = { 0 };
        for (const char *q = p.s->base.s; *q && r.n < UX_GRADIENT_MAX;) {
            unsigned cr, cg, cb, ca;
            if (sscanf(q, "%f:%02x%02x%02x%02x", &r.at[r.n], &cr, &cg, &cb, &ca) == 5) { r.rgba[r.n][0] = (uint8_t)cr; r.rgba[r.n][1] = (uint8_t)cg; r.rgba[r.n][2] = (uint8_t)cb; r.rgba[r.n][3] = (uint8_t)ca; r.n++; }
            q = strchr(q, ';'); if (!q) break; q++;
        }
        *g = r;
        return true;
    }
    static int sel_local = 0;
    int *sel = picked_stop ? picked_stop : &sel_local;
    if (g->n < 2) { g->n = 2; g->at[0] = 0; g->at[1] = 1; memcpy(g->rgba[0], (uint8_t[4]){ 0, 0, 0, 255 }, 4); memcpy(g->rgba[1], (uint8_t[4]){ 255, 255, 255, 255 }, 4); }
    if (*sel < 0 || *sel >= g->n) *sel = 0;
    uint64_t id = ux__mix(p.id, 1);
    ui2d_rect f = p.field, bar = { f.x + 6, f.y + 2, f.w - 12, f.h - 14 };
    ux__state *s;
    ui2d_item it = ux__interact(x, id, f, &s);
    ui2d_vec2 m = ux_mouse(x);
    float mt = ux__clampf((m.x - bar.x) / bar.w, 0, 1);
    int near = -1;
    for (int i = 0; i < g->n; i++) if (fabsf(m.x - (bar.x + g->at[i] * bar.w)) < 6 && m.y >= bar.y + bar.h - 2 && m.y < f.y + f.h + 2) near = i;
    static int held = -1; static float press_y, press_x; static bool moved;
    bool changed = false, open_pick = false;
    if (it.double_clicked && near < 0 && g->n < UX_GRADIENT_MAX) {   // (a stop where it was clicked, the colour there)
        uint8_t c[4];
        ux_gradient_eval(g, mt, c);
        g->at[g->n] = mt; memcpy(g->rgba[g->n], c, 4); *sel = g->n; g->n++; changed = true;
    } else if (it.pressed && it.button == 0) { held = near; press_y = m.y; press_x = m.x; moved = false; x->drag_id = id; if (near >= 0) *sel = near; }
    if (x->drag_id == id && ux_mouse_down(x, 0) && held >= 0 && held < g->n) {
        if (fabsf(m.x - press_x) > 2) moved = true;   // (a click: not moved; dragged: with the mouse)
        if (moved && g->at[held] != mt) { g->at[held] = mt; changed = true; }
    }
    if (x->drag_id == id && !ux_mouse_down(x, 0)) {
        if (held >= 0 && held < g->n) {
            if (m.y > f.y + f.h + 24 && g->n > 2) {   // (dragged off it, down: gone)
                for (int i = held; i < g->n - 1; i++) { g->at[i] = g->at[i + 1]; memcpy(g->rgba[i], g->rgba[i + 1], 4); }
                g->n--; changed = true; *sel = 0;
            } else if (!moved && fabsf(m.y - press_y) < 3) open_pick = true;   // (clicked: its colour picked)
        }
        x->drag_id = 0; held = -1;
    }
    if (near >= 0 || held >= 0) ux_set_mouse_look(x, UX_CURSOR_EW);
    if (*sel >= 0 && *sel < g->n) {
        ui2d_rect at = { bar.x + g->at[*sel] * bar.w - 8, f.y, 16, f.h };
        if (ux__pick_for(x, ux__mix(p.id, 2), at, g->rgba[*sel], open_pick)) changed = true;
    }
    ux__field_bg(x, f, s->hot, false, NULL);
    ux__checks(x, bar, 4);
    int cols = (int)fminf(128, fmaxf(2, bar.w / 3));
    for (int i = 0; i < cols; i++) {      // (the bar: strips of it)
        uint8_t c[4];
        ux_gradient_eval(g, (i + 0.5f) / cols, c);
        ui2d_rect_fill(x->u, (ui2d_rect){ bar.x + bar.w * i / cols, bar.y, bar.w / cols + 0.6f, bar.h }, 0, (ui2d_color){ c[0], c[1], c[2], c[3] });
    }
    ui2d_rect_stroke(x->u, bar, 2, 1, ux__c(x, UX_BORDER_SUBTLE));
    for (int i = 0; i < g->n; i++) {      // (its stops: a little house under the bar, the picked one lit)
        float sx = bar.x + g->at[i] * bar.w, sy = bar.y + bar.h + 1;
        bool on = i == *sel;
        ui2d_color edge = on ? ux__c(x, UX_ACCENT) : i == near ? ux__c(x, UX_TEXT) : ux__c(x, UX_TEXT3);
        ui2d_triangle_fill(x->u, (ui2d_vec2){ sx, sy }, (ui2d_vec2){ sx + 5, sy + 5 }, (ui2d_vec2){ sx - 5, sy + 5 }, edge);
        ui2d_rect_fill(x->u, (ui2d_rect){ sx - 5, sy + 5, 10, 7 }, 1, edge);
        ui2d_rect_fill(x->u, (ui2d_rect){ sx - 4, sy + 6, 8, 5 }, 1, (ui2d_color){ g->rgba[i][0], g->rgba[i][1], g->rgba[i][2], 255 });
    }
    return changed;
}

// ---- 3. an angle (degrees): a dial at the field's left (dragged round it: the angle, Shift: by 15), its number at its
// right (dragged sideways, typed)
bool ux_prop_angle(ux *x, const char *label, float *deg) {
    ux__val now = { 1, { *deg } };
    ux__prop p = ux__prop_begin(x, label, &now);
    if (p.revert) { *deg = (float)p.s->base.n[0]; return true; }
    ui2d_rect f = p.field, dial = { f.x, f.y, f.h, f.h }, num = { f.x + f.h + 4, f.y, f.w - f.h - 4, f.h };
    uint64_t did = ux__mix(p.id, 2);
    ux__state *ds;
    ui2d_item di = ux__interact(x, did, dial, &ds);
    ui2d_vec2 c = { dial.x + dial.w / 2, dial.y + dial.h / 2 };
    bool changed = false;
    if (di.pressed && di.button == 0) x->drag_id = did;
    if (x->drag_id == did && ux_mouse_down(x, 0)) {   // (where the mouse is round it: the angle; 0 to the right, counter-clockwise, as maths)
        ui2d_vec2 m = ux_mouse(x);
        float a = atan2f(-(m.y - c.y), m.x - c.x) * 57.29578f;
        if (a < 0) a += 360;
        if (ux_mods(x) & 2) a = roundf(a / 15) * 15;
        else a = roundf(a);
        if (a >= 360) a -= 360;
        if (a != *deg) { *deg = a; changed = true; }
    }
    if (x->drag_id == did && !ux_mouse_down(x, 0)) x->drag_id = 0;
    if (di.hovered) ux_set_mouse_look(x, UX_CURSOR_HAND);
    float r = dial.h / 2 - 2;
    ui2d_circle_fill(x->u, c, r, ux__mixc(ux__c(x, UX_FIELD), (ui2d_color){ 255, 255, 255, 255 }, 0.035f * ds->hot));
    ui2d_circle_stroke(x->u, c, r, 1, ux__mixc(ux__c(x, UX_BORDER_SUBTLE), ux__c(x, UX_BORDER), ds->hot));
    float ar = *deg / 57.29578f;
    ui2d_vec2 tip = { c.x + cosf(ar) * (r - 2), c.y - sinf(ar) * (r - 2) };
    ui2d_line(x->u, c, tip, 2, ux__c(x, UX_ACCENT));
    ui2d_circle_fill(x->u, tip, 2.5f, ux__c(x, UX_ACCENT));
    double d = *deg;
    if (ux__number_r(x, ux__mix(p.id, 1), num, &d, false, NULL, 0, 0)) {
        d = fmod(d, 360); if (d < 0) d += 360;
        *deg = (float)d; changed = true;
    }
    return changed;
}

// ---- an X / Y pad: a square, its point where it's pressed and dragged (both in lo..hi; y up), its values under it
bool ux_prop_xy(ux *x, const char *label, float v[2], float lo, float hi) {
    ux__val now = { 2, { v[0], v[1] } };
    float side = 110;
    ux__prop p = ux__prop_begin_h(x, label, &now, side);
    if (p.revert) { v[0] = (float)p.s->base.n[0]; v[1] = (float)p.s->base.n[1]; return true; }
    ui2d_rect f = p.field, pad = { f.x, f.y, fminf(side, f.w * 0.6f), f.h };
    uint64_t id = ux__mix(p.id, 1);
    ux__state *s;
    ui2d_item it = ux__interact(x, id, pad, &s);
    bool changed = false;
    if (it.pressed && it.button == 0) x->drag_id = id;
    if (x->drag_id == id && ux_mouse_down(x, 0)) {   // (the press there; dragged: with the mouse)
        ui2d_vec2 m = ux_mouse(x);
        float nx = lo + ux__clampf((m.x - pad.x - 4) / (pad.w - 8), 0, 1) * (hi - lo), ny = lo + ux__clampf(1 - (m.y - pad.y - 4) / (pad.h - 8), 0, 1) * (hi - lo);
        nx = ux__snap(nx, lo, hi, 0); ny = ux__snap(ny, lo, hi, 0);
        if (nx != v[0] || ny != v[1]) { v[0] = nx; v[1] = ny; changed = true; }
    }
    if (x->drag_id == id && !ux_mouse_down(x, 0)) x->drag_id = 0;
    if (it.hovered) ux_set_mouse_look(x, UX_CURSOR_CROSS);
    ux__field_bg(x, pad, s->hot, false, NULL);
    ui2d_color grid = ux__mixc(ux__c(x, UX_FIELD), ux__c(x, UX_BORDER), 0.6f);
    ui2d_line(x->u, (ui2d_vec2){ pad.x + pad.w / 2, pad.y + 3 }, (ui2d_vec2){ pad.x + pad.w / 2, pad.y + pad.h - 3 }, 1, grid);
    ui2d_line(x->u, (ui2d_vec2){ pad.x + 3, pad.y + pad.h / 2 }, (ui2d_vec2){ pad.x + pad.w - 3, pad.y + pad.h / 2 }, 1, grid);
    float px = pad.x + 4 + (v[0] - lo) / (hi - lo) * (pad.w - 8), py = pad.y + 4 + (1 - (v[1] - lo) / (hi - lo)) * (pad.h - 8);
    ui2d_color ac = ux__c(x, UX_ACCENT);
    ui2d_line(x->u, (ui2d_vec2){ px, pad.y + 3 }, (ui2d_vec2){ px, pad.y + pad.h - 3 }, 1, (ui2d_color){ ac.r, ac.g, ac.b, 90 });
    ui2d_line(x->u, (ui2d_vec2){ pad.x + 3, py }, (ui2d_vec2){ pad.x + pad.w - 3, py }, 1, (ui2d_color){ ac.r, ac.g, ac.b, 90 });
    ui2d_circle_fill(x->u, (ui2d_vec2){ px, py }, 5, ac);
    float vx = pad.x + pad.w + 8, vw = f.x + f.w - vx;
    if (vw > 40) {                        // (its values beside it: typed or dragged too)
        double a = v[0], b = v[1];
        ui2d_color xb = { 230, 90, 90, 255 }, yb = { 110, 200, 110, 255 };
        if (ux__number_r(x, ux__mix(p.id, 3), (ui2d_rect){ vx, f.y, vw, x->th.row - 2 }, &a, false, &xb, lo, hi)) { v[0] = (float)a; changed = true; }
        if (ux__number_r(x, ux__mix(p.id, 4), (ui2d_rect){ vx, f.y + x->th.row, vw, x->th.row - 2 }, &b, false, &yb, lo, hi)) { v[1] = (float)b; changed = true; }
    }
    return changed;
}

// ---- 4. a number with - and + at its ends (a click: a step; held: on, faster), its unit after it (px, %, s), dragged
// and typed as any number's; lo < hi: kept within
bool ux_prop_spin(ux *x, const char *label, float *v, float lo, float hi, float step, const char *unit) {
    ux__val now = { 1, { *v } };
    ux__prop p = ux__prop_begin(x, label, &now);
    if (p.revert) { *v = (float)p.s->base.n[0]; return true; }
    if (step <= 0) step = 1;
    ui2d_rect f = p.field, bm = { f.x, f.y, f.h, f.h }, bp = { f.x + f.w - f.h, f.y, f.h, f.h }, num = { f.x + f.h + 2, f.y, f.w - f.h * 2 - 4, f.h };
    bool changed = false;
    static uint64_t rep_id; static double rep_t;   // (held: the first step at once, then every 60 ms after 400)
    for (int k = 0; k < 2; k++) {
        ui2d_rect b = k ? bp : bm;
        uint64_t bid = ux__mix(p.id, 10 + k);
        ux__state *bs;
        ui2d_item bi = ux__interact(x, bid, b, &bs);
        bool step_now = false;
        double t = ux_t(x, p.id);
        if (bi.pressed && bi.button == 0) { step_now = true; rep_id = bid; rep_t = t + 0.4; }
        else if (rep_id == bid && ux_mouse_down(x, 0) && bi.hovered && t >= rep_t) { step_now = true; rep_t = t + 0.06; }
        if (rep_id == bid && !ux_mouse_down(x, 0)) rep_id = 0;
        if (step_now) {
            float nv = *v + (k ? step : -step) * ((ux_mods(x) & 2) ? 10 : 1);
            nv = roundf(nv / step * 1000) / 1000 * step;
            if (lo < hi) nv = ux__clampf(nv, lo, hi);
            if (nv != *v) { *v = nv; changed = true; }
        }
        ui2d_rect_fill(x->u, b, x->th.radius, ux__mixc(ux__c(x, UX_RAISED), (ui2d_color){ 255, 255, 255, 255 }, 0.06f * bs->hot + (rep_id == bid ? 0.06f : 0)));
        ui2d_rect_stroke(x->u, b, x->th.radius, 1, ux__c(x, UX_BORDER_SUBTLE));
        ux__icon(x, b, k ? UX_ICON_PLUS : UX_ICON_MINUS, 12, ux__mixc(ux__c(x, UX_TEXT2), ux__c(x, UX_TEXT), bs->hot));
    }
    double d = *v;
    double saved = ux__num_step; bool sc = ux__num_clamp;
    ux__num_step = step; ux__num_clamp = lo < hi;
    if (ux__number_r(x, ux__mix(p.id, 1), num, &d, false, NULL, lo < hi ? lo : 0, lo < hi ? hi : 0)) { *v = (float)d; changed = true; }
    ux__num_step = saved; ux__num_clamp = sc;
    if (unit && *unit && x->edit_id != ux__mix(p.id, 1))   // (its unit: after the figures, dim)
        ux_text_in(x, (ui2d_rect){ num.x + 4, num.y, num.w - 10, num.h }, unit, UX_REGULAR, x->th.text_sm, ux__c(x, UX_TEXT3), 1);
    return changed;
}

// ---- 5. a key's chord: shown as "Ctrl+Shift+K"; a click listens (the next key with its modifiers taken; Escape: as it
// was; Backspace or Delete alone: none)
static struct { uint64_t id; bool listening, got, cancel, clear; int key, mods; } ux__kc;
static bool ux__kc_key(void *user, const SDL_Event *ev) {
    (void)user;
    if (ev->type != SDL_EVENT_KEY_DOWN) return ev->type == SDL_EVENT_KEY_UP || ev->type == SDL_EVENT_TEXT_INPUT;
    SDL_Keycode k = ev->key.key;
    if (k == SDLK_LCTRL || k == SDLK_RCTRL || k == SDLK_LSHIFT || k == SDLK_RSHIFT || k == SDLK_LALT || k == SDLK_RALT || k == SDLK_LGUI || k == SDLK_RGUI) return true;
    int mods = ((ev->key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) ? 1 : 0) | ((ev->key.mod & SDL_KMOD_SHIFT) ? 2 : 0) | ((ev->key.mod & SDL_KMOD_ALT) ? 4 : 0);
    if (k == SDLK_ESCAPE && !mods) ux__kc.cancel = true;
    else if ((k == SDLK_BACKSPACE || k == SDLK_DELETE) && !mods) ux__kc.clear = true;
    else { ux__kc.got = true; ux__kc.key = (int)k; ux__kc.mods = mods; }
    return true;
}
void ux_key_name(int key, int mods, char *out, int cap) {
    if (!key) { snprintf(out, (size_t)cap, "none"); return; }
    snprintf(out, (size_t)cap, "%s%s%s%s", (mods & 1) ? "Ctrl+" : "", (mods & 2) ? "Shift+" : "", (mods & 4) ? "Alt+" : "", SDL_GetKeyName((SDL_Keycode)key));
}
bool ux_prop_key(ux *x, const char *label, int *key, int *mods) {
    ux__val now = { 2, { *key, *mods } };
    ux__prop p = ux__prop_begin(x, label, &now);
    if (p.revert) { *key = (int)p.s->base.n[0]; *mods = (int)p.s->base.n[1]; return true; }
    uint64_t id = ux__mix(p.id, 1);
    ux__state *s;
    ui2d_item it = ux__interact(x, id, p.field, &s);
    bool mine = ux__kc.listening && ux__kc.id == id, changed = false;
    if (it.clicked && it.button == 0 && !mine) {
        ux__kc.id = id; ux__kc.listening = true; ux__kc.got = ux__kc.cancel = ux__kc.clear = false;
        ux_keys_take(x, ux__kc_key, &ux__kc);
        mine = true;
    }
    if (mine) {
        if (ux__kc.got || ux__kc.clear) {
            int nk = ux__kc.clear ? 0 : ux__kc.key, nm = ux__kc.clear ? 0 : ux__kc.mods;
            changed = nk != *key || nm != *mods;
            *key = nk; *mods = nm;
        }
        if (ux__kc.got || ux__kc.clear || ux__kc.cancel || !ux_keys_have(x, &ux__kc)) {   // (taken, dropped, or the keys gone elsewhere: done)
            ux__kc.listening = false;
            ux_keys_drop(x, &ux__kc);
            mine = false;
        } else ux_keys_keep(x, &ux__kc);
    }
    ux__field_bg(x, p.field, s->hot, mine, NULL);
    ux__icon(x, (ui2d_rect){ p.field.x + 2, p.field.y, 20, p.field.h }, UX_ICON_KEYBOARD, 13, ux__c(x, mine ? UX_ACCENT : UX_TEXT3));
    char t[96];
    if (mine) snprintf(t, sizeof t, "Press a key (Esc: as it was, Backspace: none)");
    else ux_key_name(*key, *mods, t, sizeof t);
    ux_text_in(x, (ui2d_rect){ p.field.x + 24, p.field.y, p.field.w - 28, p.field.h }, t, mine ? UX_REGULAR : UX_MEDIUM, mine ? x->th.text_sm : x->th.text, ux__c(x, mine ? UX_TEXT3 : (*key ? UX_TEXT : UX_TEXT3)), -1);
    return changed;
}

// ---- 6. a file's path: typed, or a folder's button: the system's file dialog (filter: "png;jpg", NULL: any)
static struct { SDL_AtomicInt ready; uint64_t id; char path[4096]; } ux__fd;
static void SDLCALL ux__fd_done(void *user, const char *const *list, int filter) {   // (the dialog's thread: every one chosen, ";" between)
    (void)filter;
    if (!list || !list[0]) return;
    int k = 0;
    ux__fd.path[0] = 0;
    for (int i = 0; list[i] && k < (int)sizeof ux__fd.path - 2; i++) k += snprintf(ux__fd.path + k, sizeof ux__fd.path - (size_t)k, "%s%s", i ? ";" : "", list[i]);
    ux__fd.id = (uint64_t)(uintptr_t)user;
    SDL_SetAtomicInt(&ux__fd.ready, 1);
}
static bool ux__prop_path(ux *x, const char *label, char *buf, int cap, const char *filter, int mode);
bool ux_prop_path(ux *x, const char *label, char *buf, int cap, const char *filter) { return ux__prop_path(x, label, buf, cap, filter, 0); }
bool ux_prop_folder(ux *x, const char *label, char *buf, int cap) { return ux__prop_path(x, label, buf, cap, NULL, 1); }
bool ux_prop_paths(ux *x, const char *label, char *buf, int cap, const char *filter) { return ux__prop_path(x, label, buf, cap, filter, 2); }
static bool ux__prop_path(ux *x, const char *label, char *buf, int cap, const char *filter, int mode) {   // (mode 0: a file, 1: a folder, 2: files, ";" between)
    ux__val now = { 5, { 0 }, "" };
    snprintf(now.s, sizeof now.s, "%s", buf);
    ux__prop p = ux__prop_begin(x, label, &now);
    if (p.revert) { snprintf(buf, (size_t)cap, "%s", p.s->base.s); return true; }
    ui2d_rect f = p.field, btn = { f.x + f.w - f.h, f.y, f.h, f.h }, tf = { f.x, f.y, f.w - f.h - 4, f.h };
    uint64_t id = ux__mix(p.id, 1);
    bool changed = false;
    if (SDL_GetAtomicInt(&ux__fd.ready) && ux__fd.id == id) {   // (the dialog's answer: from its thread)
        SDL_SetAtomicInt(&ux__fd.ready, 0);
        changed = strcmp(buf, ux__fd.path) != 0;
        snprintf(buf, (size_t)cap, "%s", ux__fd.path);
    }
    int e = ux__edit_field(x, id, tf, UX_MONO);
    if (e > 0) { changed = strcmp(buf, x->edit) != 0; snprintf(buf, (size_t)cap, "%s", x->edit); }
    else if (!e && x->edit_id != id) {
        ux__state *s;
        ui2d_item it = ux__interact(x, id, tf, &s);
        if (it.hovered) x->cursor = UX_CURSOR_TEXT;
        if (it.clicked && it.button == 0) ux__edit_open(x, id, buf);
        ux__field_bg(x, tf, s->hot, false, NULL);
        const char *show = buf, *sl = NULL;
        char many[64];
        int nsemi = 0;
        for (const char *q = buf; *q; q++) { if (*q == '/' || *q == '\\') sl = q; if (*q == ';') nsemi++; }
        if (buf[0] && ux_text_w(x, UX_MONO, x->th.text, buf) > tf.w - 12 && sl) show = sl + 1;   // (too long: its file's name)
        if (mode == 2 && nsemi > 0 && ux_text_w(x, UX_MONO, x->th.text, buf) > tf.w - 12) { snprintf(many, sizeof many, "%d files", nsemi + 1); show = many; }   // (several, too long: how many)
        if (buf[0]) ux_text_in(x, (ui2d_rect){ tf.x + 6, tf.y, tf.w - 10, tf.h }, show, UX_MONO, x->th.text, ux__c(x, UX_TEXT), -1);
        else ux_text_in(x, (ui2d_rect){ tf.x + 6, tf.y, tf.w - 10, tf.h }, mode == 1 ? "no folder" : mode == 2 ? "no files" : "no file", UX_REGULAR, x->th.text, ux__c(x, UX_TEXT3), -1);
        if (show != buf) ux_tip(x, tf, "pathtip", buf);
    }
    ux_push_id(x, label);
    if (ux_icon_button(x, btn, "pick", mode == 1 ? UX_ICON_FOLDER : mode == 2 ? UX_ICON_FILE : UX_ICON_FOLDER_OPEN, UX_TEXT2)) {
        static SDL_DialogFileFilter flt;
        static char pat[128];
        snprintf(pat, sizeof pat, "%s", filter ? filter : "*");
        flt.name = filter ? filter : "Any file"; flt.pattern = pat;
        char start[512];                  // (it opens where the first one is)
        snprintf(start, sizeof start, "%s", buf);
        char *semi = strchr(start, ';'); if (semi) *semi = 0;
        if (mode == 1) SDL_ShowOpenFolderDialog(ux__fd_done, (void *)(uintptr_t)id, NULL, start[0] ? start : NULL, false);
        else SDL_ShowOpenFileDialog(ux__fd_done, (void *)(uintptr_t)id, NULL, filter ? &flt : NULL, filter ? 1 : 0, start[0] ? start : NULL, mode == 2);
    }
    ux_pop_id(x);
    return changed;
}

// ---- 7. tags: comma-separated in buf, shown as chips (each with an x: gone), typed after them (Enter or a comma: a
// tag); wraps
bool ux_prop_tags(ux *x, const char *label, char *buf, int cap) {
    char tags[32][64]; int n = 0;
    for (const char *q = buf; *q && n < 32;) {
        while (*q == ' ' || *q == ',') q++;
        const char *e = q;
        while (*e && *e != ',') e++;
        int l = (int)(e - q);
        while (l > 0 && q[l - 1] == ' ') l--;
        if (l > 0) { snprintf(tags[n], sizeof tags[n], "%.*s", l, q); n++; }
        q = e;
    }
    float fw = ux__field_w(x), rowh = x->th.row - 2, xx = 4, lines = 1;   // (laid out first: how many lines)
    for (int i = 0; i < n; i++) {
        float w = ux_text_w(x, UX_REGULAR, x->th.text_sm, tags[i]) + 26;
        if (xx + w > fw - 4 && xx > 4) { xx = 4; lines++; }
        xx += w + 4;
    }
    if (xx + 80 > fw - 4) lines++;
    ux__val now = { 5, { 0 }, "" };
    snprintf(now.s, sizeof now.s, "%s", buf);
    ux__prop p = ux__prop_begin_h(x, label, &now, lines * (rowh + 2) + 2);
    if (p.revert) { snprintf(buf, (size_t)cap, "%s", p.s->base.s); return true; }
    ui2d_rect f = p.field;
    uint64_t id = ux__mix(p.id, 1);
    ux__state *s;
    ui2d_item it = ux__interact(x, id, f, &s);
    ux__field_bg(x, f, s->hot, x->edit_id == id, NULL);
    int gone = -1;
    xx = f.x + 4; float yy = f.y + 2;
    for (int i = 0; i < n; i++) {
        float w = ux_text_w(x, UX_REGULAR, x->th.text_sm, tags[i]) + 26;
        if (xx + w > f.x + f.w - 4 && xx > f.x + 4) { xx = f.x + 4; yy += rowh + 2; }
        ui2d_rect c = { xx, yy + 2, w, rowh - 4 };
        ui2d_rect_fill(x->u, c, c.h / 2, ux__mixc(ux__c(x, UX_RAISED), ux__c(x, UX_ACCENT), 0.18f));
        ux_text_in(x, (ui2d_rect){ c.x + 8, c.y, c.w - 24, c.h }, tags[i], UX_REGULAR, x->th.text_sm, ux__c(x, UX_TEXT), -1);
        ux_push_idi(x, i);
        if (ux_icon_button(x, (ui2d_rect){ c.x + c.w - 17, c.y + 1, 15, c.h - 2 }, "tagx", UX_ICON_X, UX_TEXT3)) gone = i;
        ux_pop_id(x);
        xx += w + 4;
    }
    if (xx + 80 > f.x + f.w - 4) { xx = f.x + 4; yy += rowh + 2; }
    ui2d_rect tf = { xx, yy, f.x + f.w - 4 - xx, rowh };
    char add[64] = "";
    bool changed = false;
    if (x->edit_id == id) {
        char *comma = strchr(x->edit, ',');   // (a comma typed: the tag before it)
        if (comma) { *comma = 0; snprintf(add, sizeof add, "%.63s", x->edit); memmove(x->edit, comma + 1, strlen(comma + 1) + 1); x->caret = x->anchor = (int)strlen(x->edit); }
        bool enter = x->edit_commit;
        int e = ux__edit_field_ex(x, id, tf, UX_REGULAR, false);
        if (e > 0 && !add[0]) {
            snprintf(add, sizeof add, "%s", x->edit);
            if (enter) ux__edit_open(x, id, "");   // (Enter: added, still typing; a click away: added, done)
        }
    } else {
        if (it.clicked && it.button == 0 && gone < 0) ux__edit_open(x, id, "");
        if (!n) ux_text_in(x, (ui2d_rect){ tf.x + 2, tf.y, tf.w - 4, tf.h }, "add a tag", UX_REGULAR, x->th.text_sm, ux__c(x, UX_TEXT3), -1);
    }
    if (gone >= 0 || add[0]) {            // (the tags again, written back)
        int k = 0;
        buf[0] = 0;
        for (int i = 0; i < n; i++) if (i != gone) k += snprintf(buf + k, (size_t)(cap - k), "%s%s", k ? ", " : "", tags[i]);
        char *a = add; while (*a == ' ') a++;
        int al = (int)strlen(a); while (al > 0 && a[al - 1] == ' ') a[--al] = 0;
        bool dup = false;
        for (int i = 0; i < n; i++) if (!strcmp(tags[i], a)) dup = true;
        if (al && !dup && k < cap - 2) snprintf(buf + k, (size_t)(cap - k), "%s%s", k ? ", " : "", a);
        changed = true;
    }
    return changed;
}

// ---- 8. a sparkline (a line of values, its last one marked) and a histogram (bars): lo >= hi: their own range;
// hovered: the value under the mouse
static void ux__series_range(const float *v, int n, float *lo, float *hi) {
    if (*lo < *hi) return;
    *lo = 1e30f; *hi = -1e30f;
    for (int i = 0; i < n; i++) { if (v[i] < *lo) *lo = v[i]; if (v[i] > *hi) *hi = v[i]; }
    if (*hi <= *lo) { *hi = *lo + 1; }
}
static void ux__series_tip(ux *x, ui2d_rect r, float px, float py, float val) {
    char t[32];
    snprintf(t, sizeof t, "%.3g", val);
    float tw = ux_text_num_w(x, UX_MONO, x->th.text_sm, t) + 10;
    ui2d_rect b = { fminf(px + 6, r.x + r.w - tw), fmaxf(r.y, py - x->th.text_sm - 12), tw, x->th.text_sm + 8 };
    ui2d_rect_fill(x->u, b, 3, ux__c(x, UX_RAISED));
    ux_text_num(x, b, t, UX_MONO, x->th.text_sm, ux__c(x, UX_TEXT), 0);
}
void ux_sparkline(ux *x, ui2d_rect r, const float *v, int n, float lo, float hi, ux_token color) {
    if (n < 2) return;
    ux__series_range(v, n, &lo, &hi);
    ui2d_vec2 pts[256];
    int step = n > 256 ? (n + 255) / 256 : 1, np = 0;
    for (int i = 0; i < n && np < 256; i += step) pts[np++] = (ui2d_vec2){ r.x + r.w * i / (n - 1), r.y + 2 + (1 - (v[i] - lo) / (hi - lo)) * (r.h - 4) };
    ui2d_color c = ux__c(x, color);
    ui2d_polyline(x->u, pts, np, false, 1.5f, c);
    ui2d_circle_fill(x->u, pts[np - 1], 2.5f, c);
    ui2d_vec2 m = ux_mouse(x);
    if (ux_mouse_over(x, r)) {
        int i = (int)lroundf((m.x - r.x) / r.w * (n - 1));
        i = i < 0 ? 0 : i >= n ? n - 1 : i;
        float px = r.x + r.w * i / (n - 1), py = r.y + 2 + (1 - (v[i] - lo) / (hi - lo)) * (r.h - 4);
        ui2d_line(x->u, (ui2d_vec2){ px, r.y }, (ui2d_vec2){ px, r.y + r.h }, 1, ux__mixc(ux__c(x, UX_BORDER), c, 0.3f));
        ui2d_circle_fill(x->u, (ui2d_vec2){ px, py }, 3, ux__c(x, UX_TEXT));
        ux__series_tip(x, r, px, py, v[i]);
    }
}
void ux_histogram(ux *x, ui2d_rect r, const float *v, int n, float lo, float hi, ux_token color) {
    if (n < 1) return;
    if (lo >= hi) { lo = 0; float h0 = 0; ux__series_range(v, n, &h0, &hi); if (h0 < 0) lo = h0; }
    float bw = r.w / n, gap = bw > 4 ? 1 : 0;
    ui2d_vec2 m = ux_mouse(x);
    int hov = ux_mouse_over(x, r) ? (int)((m.x - r.x) / bw) : -1;
    ui2d_color c = ux__c(x, color);
    float zero = r.y + r.h - (0 - lo) / (hi - lo) * r.h;
    for (int i = 0; i < n; i++) {
        float y = r.y + r.h - (v[i] - lo) / (hi - lo) * r.h;
        ui2d_rect b = { r.x + bw * i, fminf(y, zero), fmaxf(1, bw - gap), fabsf(zero - y) };
        ui2d_rect_fill(x->u, b, 0, i == hov ? ux__mixc(c, (ui2d_color){ 255, 255, 255, 255 }, 0.35f) : c);
    }
    if (hov >= 0 && hov < n) ux__series_tip(x, r, r.x + bw * (hov + 0.5f), r.y + r.h - (v[hov] - lo) / (hi - lo) * r.h, v[hov]);
}

// ---- 9. a search field: its magnifier, live as typed (true: changed), an x clearing it (Escape too)
bool ux_search(ux *x, const char *id, ui2d_rect r, char *buf, int cap, const char *hint) {
    uint64_t fid = ux_id(x, id);
    ui2d_rect tr = { r.x + 22, r.y, r.w - 22 - (buf[0] ? r.h : 0), r.h };
    bool ch = false;
    if (x->edit_id == fid) {
        ch = strcmp(buf, x->edit) != 0;
        snprintf(buf, (size_t)cap, "%s", x->edit);
        ux__field_bg(x, r, 1, true, NULL);
        int e = ux__edit_field_ex(x, fid, tr, UX_REGULAR, false);
        if (e < 0) { ch = ch || buf[0]; buf[0] = 0; }
    } else {
        ux__state *s;
        ui2d_item it = ux__interact(x, fid, tr, &s);
        if (it.hovered) x->cursor = UX_CURSOR_TEXT;
        if (it.clicked && it.button == 0) ux__edit_open(x, fid, buf);
        ux__field_bg(x, r, s->hot, false, NULL);
        if (buf[0]) ux_text_in(x, (ui2d_rect){ tr.x, tr.y, tr.w - 4, tr.h }, buf, UX_REGULAR, x->th.text, ux__c(x, UX_TEXT), -1);
        else if (hint) ux_text_in(x, (ui2d_rect){ tr.x, tr.y, tr.w - 4, tr.h }, hint, UX_REGULAR, x->th.text, ux__c(x, UX_TEXT3), -1);
    }
    ux__icon(x, (ui2d_rect){ r.x + 2, r.y, 20, r.h }, UX_ICON_SEARCH, 13, ux__c(x, x->edit_id == fid ? UX_ACCENT : UX_TEXT3));
    if (buf[0]) {
        ux_push_id(x, id);
        if (ux_icon_button(x, (ui2d_rect){ r.x + r.w - r.h, r.y + 1, r.h - 2, r.h - 2 }, "clear", UX_ICON_X, UX_TEXT3)) {
            buf[0] = 0; ch = true;
            if (x->edit_id == fid) { x->edit[0] = 0; x->caret = x->anchor = 0; }
        }
        ux_pop_id(x);
    }
    return ch;
}

// ---- 10. a text area: plain text over lines (the code editor's ways: selection, undo, its menu), no gutter
typedef struct { uint64_t id; ux_code *c; int seen; } ux__area;
static ux__area ux__areas[16];
bool ux_textarea(ux *x, const char *id, ui2d_rect r, char *buf, int cap, const char *placeholder) {
    uint64_t aid = ux_id(x, id);
    ux__area *a = NULL;
    for (int i = 0; i < 16 && !a; i++) if (ux__areas[i].id == aid && ux__areas[i].c) a = &ux__areas[i];
    if (!a) {                             // (a new one, or the one drawn longest ago: its editor)
        int old = 0;
        for (int i = 1; i < 16; i++) if (ux__areas[i].seen < ux__areas[old].seen) old = i;
        a = &ux__areas[old];
        if (a->c) ux_code_free(a->c);
        a->c = ux_code_new(); a->id = aid;
    }
    a->seen = x->frame;
    ux_code_opts o = { 0 };
    o.lang = "plain"; o.placeholder = placeholder;
    ui2d_rect_stroke(x->u, (ui2d_rect){ r.x - 1, r.y - 1, r.w + 2, r.h + 2 }, x->th.radius, 1, ux__c(x, UX_BORDER_SUBTLE));
    ux_code_result res = ux_code_show(x, a->c, r, buf, cap, &o);
    return res.changed;
}
bool ux_prop_textarea(ux *x, const char *label, char *buf, int cap, int lines) {
    ux__val now = { 5, { 0 }, "" };
    snprintf(now.s, sizeof now.s, "%s", buf);
    float lh = x->th.text * 1.45f;
    ux__prop p = ux__prop_begin_h(x, label, &now, fmaxf(2, (float)lines) * lh + 10);
    if (p.revert) { snprintf(buf, (size_t)cap, "%s", p.s->base.s); return true; }
    ux_push_id(x, label);
    bool ch = ux_textarea(x, "area", (ui2d_rect){ p.field.x + 1, p.field.y + 1, p.field.w - 2, p.field.h - 2 }, buf, cap, NULL);
    ux_pop_id(x);
    return ch;
}
