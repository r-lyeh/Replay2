// tilemap.c: tile maps (see tilemap.h)
#include "tilemap.h"
#include "stage.h"
#include "value.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int *cells_new(int w, int h) {
    int *c = malloc(sizeof *c * (size_t)w * h);
    for (int i = 0; i < w * h; i++) c[i] = TMAP_NONE;
    return c;
}

void tmap_init(tmap *m, int w, int h) {
    memset(m, 0, sizeof *m);
    SDL_strlcpy(m->tileset, "tiles.png", sizeof m->tileset);
    m->tile = 16;
    m->w = SDL_clamp(w, 1, TMAP_MAX);
    m->h = SDL_clamp(h, 1, TMAP_MAX);
    tmap_add_layer(m, "ground");
}

static void shapes_free(tmap_shape *s, int n) { for (int i = 0; i < n; i++) free(s[i].pts); free(s); }
void tmap_free(tmap *m) {
    for (int i = 0; i < m->nlayers; i++) { free(m->layers[i].cells); free(m->layers[i].d); }
    shapes_free(m->areas, m->nareas); shapes_free(m->paths, m->npaths);
    m->areas = m->paths = NULL;
    m->nlayers = m->nareas = m->npaths = 0;
}
static tmap_shape *shapes_copy(const tmap_shape *s, int n) {
    if (!n) return NULL;
    tmap_shape *o = malloc(sizeof *o * (size_t)n);
    for (int i = 0; i < n; i++) { o[i] = s[i]; o[i].pts = NULL; o[i].n = 0; tmap_shape_points(&o[i], s[i].pts, s[i].n); }
    return o;
}

void tmap_copy(tmap *to, const tmap *from) {
    tmap_free(to);
    *to = *from;
    for (int i = 0; i < from->nlayers; i++) {
        to->layers[i].cells = malloc(sizeof(int) * (size_t)from->w * from->h);
        memcpy(to->layers[i].cells, from->layers[i].cells, sizeof(int) * (size_t)from->w * from->h);
        const tmap_layer *L = &from->layers[i];
        to->layers[i].d = L->nd ? malloc(sizeof *L->d * (size_t)L->nd) : NULL;
        if (L->nd) memcpy(to->layers[i].d, L->d, sizeof *L->d * (size_t)L->nd);
    }
    to->areas = shapes_copy(from->areas, from->nareas);
    to->paths = shapes_copy(from->paths, from->npaths);
}

void tmap_default_autos(tmap *m) {
    static const tmap_auto d[] = { { "shore", 64, 47 }, { "wall", 111, 47 }, { "lava", 158, 47 }, { "grass", 205, 47 } };
    m->nautos = 4;
    memcpy(m->autos, d, sizeof d);
}

// ---- the file ----------------------------------------------------------------------------------------------------

static int tilemap__num(const value *o, const char *k, int def) { const value *v = value_get(o, k); return v && v->kind == V_NUM ? (int)v->n : def; }
static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

static double tilemap__real(const value *o, const char *k, double def) { const value *v = value_get(o, k); return v && v->kind == V_NUM ? v->n : def; }
static void shapes_parse(tmap *m, const value *list, bool path) {
    for (int i = 0; list && list->kind == V_LIST && i < list->count; i++) {
        const value *a = &list->items[i], *nm = value_get(a, "name"), *pt = value_get(a, "points"), *cl = value_get(a, "closed"), *pr = value_get(a, "props");
        if (a->kind != V_OBJ) continue;
        tmap_shape s = { .x = tilemap__real(a, "x", 0), .y = tilemap__real(a, "y", 0), .w = SDL_max(0, tilemap__real(a, "w", 0)), .h = SDL_max(0, tilemap__real(a, "h", 0)) };
        if (nm && nm->kind == V_STR) SDL_strlcpy(s.name, nm->s, sizeof s.name); else SDL_snprintf(s.name, sizeof s.name, path ? "path %d" : "area %d", i + 1);
        s.closed = cl && cl->kind == V_BOOL && cl->b;
        if (pr && pr->kind == V_OBJ && pr->count) { char *t = value_write(pr); if (t && strlen(t) < sizeof s.props) { SDL_strlcpy(s.props, t, sizeof s.props); for (char *c = s.props; *c; c++) if (*c == '\n') *c = ' '; } free(t); }
        double *p = NULL;
        if (pt && pt->kind == V_LIST && pt->count >= 2) {
            p = malloc(sizeof *p * (size_t)pt->count);
            for (int k = 0; k < pt->count; k++) p[k] = pt->items[k].kind == V_NUM ? pt->items[k].n : 0;
            s.n = pt->count / 2;
        }
        s.pts = p;
        if (path ? s.n >= 1 : s.n == 0 || s.n >= 3) tmap_shape_add(m, path, &s);
        free(p);
    }
}
bool tmap_parse(tmap *m, const char *text, char *err, int errcap) {
    tmap_free(m);
    memset(m, 0, sizeof *m);
    {   // the first comment lines, kept
        const char *p = text;
        size_t o = 0;
        while (!strncmp(p, "//", 2)) {
            const char *e = strchr(p, '\n');
            size_t len = e ? (size_t)(e - p + 1) : strlen(p);
            if (o + len < sizeof m->comment) { memcpy(m->comment + o, p, len); o += len; }
            if (!e) break;
            p = e + 1;
        }
        m->comment[o] = 0;
    }
    value v;
    char e2[256];
    if (!value_parse(text, &v, e2, sizeof e2)) { if (err) SDL_snprintf(err, (size_t)errcap, "%s", e2); tmap_init(m, 32, 20); return false; }
    if (v.kind != V_OBJ) { value_free(&v); if (err) SDL_snprintf(err, (size_t)errcap, "not an object: { tileset, w, h, layers }"); tmap_init(m, 32, 20); return false; }
    const value *ts = value_get(&v, "tileset");
    SDL_strlcpy(m->tileset, ts && ts->kind == V_STR ? ts->s : "tiles.png", sizeof m->tileset);
    m->tile = SDL_clamp(tilemap__num(&v, "tile", 16), 1, 256);
    m->w = SDL_clamp(tilemap__num(&v, "w", 32), 1, TMAP_MAX);
    m->h = SDL_clamp(tilemap__num(&v, "h", 20), 1, TMAP_MAX);
    int digits = tilemap__num(&v, "digits", 2) == 4 ? 4 : 2;
    const value *au = value_get(&v, "auto");
    for (int i = 0; au && au->kind == V_OBJ && i < au->count && m->nautos < TMAP_AUTOS; i++) {
        const value *a = &au->items[i];
        if (a->kind != V_OBJ) continue;
        tmap_auto *t = &m->autos[m->nautos++];
        SDL_strlcpy(t->key, au->keys[i], sizeof t->key);
        t->first = tilemap__num(a, "first", 0);
        t->n = tilemap__num(a, "n", 47) == 16 ? 16 : 47;
    }
    const value *ls = value_get(&v, "layers");
    for (int i = 0; ls && ls->kind == V_LIST && i < ls->count && m->nlayers < TMAP_LAYERS; i++) {
        const value *l = &ls->items[i], *nm = value_get(l, "name"), *vis = value_get(l, "visible"), *z = value_get(l, "z"), *rows = value_get(l, "rows");
        char name[64];
        if (nm && nm->kind == V_STR) SDL_strlcpy(name, nm->s, sizeof name); else SDL_snprintf(name, sizeof name, "layer %d", m->nlayers + 1);
        int k = tmap_add_layer(m, name);
        tmap_layer *L = &m->layers[k];
        L->visible = !(vis && vis->kind == V_BOOL && !vis->b);
        if (z && z->kind == V_NUM) { L->z = (int)z->n; L->has_z = true; }
        const value *kd = value_get(l, "kind"), *ds = value_get(l, "decals");
        L->decals = kd && kd->kind == V_STR && !strcmp(kd->s, "decals");
        for (int q = 0; L->decals && ds && ds->kind == V_LIST && q < ds->count; q++) {
            const value *o = &ds->items[q], *im = value_get(o, "image"), *fl = value_get(o, "flip");
            if (o->kind != V_OBJ) continue;
            tmap_decal dc = { .tile = SDL_max(0, tilemap__num(o, "tile", 0)), .x = (float)tilemap__real(o, "x", 0), .y = (float)tilemap__real(o, "y", 0),
                              .deg = (float)tilemap__real(o, "deg", 0), .scale = (float)tilemap__real(o, "scale", 1), .flip = fl && fl->kind == V_BOOL && fl->b };
            if (im && im->kind == V_STR) SDL_strlcpy(dc.image, im->s, sizeof dc.image);
            tmap_decal_add(m, k, &dc);
        }
        for (int y = 0; rows && rows->kind == V_LIST && y < rows->count && y < m->h; y++) {
            const value *r = &rows->items[y];
            if (r->kind != V_STR) continue;
            size_t len = strlen(r->s);
            for (int x = 0; x < m->w && (size_t)(x + 1) * digits <= len; x++) {
                int t = 0;
                bool ok = true;
                for (int d = 0; d < digits; d++) { int h = hexv(r->s[x * digits + d]); if (h < 0) ok = false; t = t * 16 + (h < 0 ? 0 : h); }
                L->cells[y * m->w + x] = ok ? t : TMAP_NONE;
            }
        }
    }
    if (!m->nlayers) tmap_add_layer(m, "ground");
    shapes_parse(m, value_get(&v, "areas"), false);
    shapes_parse(m, value_get(&v, "paths"), true);
    value_free(&v);
    return true;
}

bool tmap_load(tmap *m, const char *path, char *err, int errcap) {
    const char *dot = strrchr(path, '.');
    if (dot && !SDL_strcasecmp(dot, ".tmx")) return tmx_load(m, path, err, errcap);
    size_t n;
    char *text = SDL_LoadFile(path, &n);
    if (!text) { if (err) SDL_snprintf(err, (size_t)errcap, "%s", SDL_GetError()); tmap_free(m); tmap_init(m, 32, 20); return false; }
    bool ok = tmap_parse(m, text, err, errcap);
    SDL_free(text);
    return ok;
}

static void tilemap__put_str(FILE *f, const char *s) {
    fputc('"', f);
    for (; *s; s++) { if (*s == '"' || *s == '\\') fputc('\\', f); fputc(*s, f); }
    fputc('"', f);
}

static void shapes_save(FILE *f, const tmap_shape *s, int n, bool path) {
    if (!n) return;
    fputs(path ? "  paths: [\n" : "  areas: [\n", f);
    for (int i = 0; i < n; i++) {
        fputs("    { name: ", f); tilemap__put_str(f, s[i].name);
        if (s[i].n) { fputs(", points: [", f); for (int k = 0; k < s[i].n * 2; k++) fprintf(f, "%s%g", k ? ", " : "", s[i].pts[k]); fputs("]", f); }
        else fprintf(f, ", x: %g, y: %g, w: %g, h: %g", s[i].x, s[i].y, s[i].w, s[i].h);
        if (path && s[i].closed) fputs(", closed: true", f);
        if (s[i].props[0]) fprintf(f, ", props: %s", s[i].props);
        fputs(" },\n", f);
    }
    fputs("  ],\n", f);
}
bool tmap_save(const tmap *m, const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    int digits = 2;
    for (int l = 0; l < m->nlayers; l++) for (int i = 0; i < m->w * m->h; i++) if (m->layers[l].cells[i] > 255) digits = 4;
    if (m->comment[0]) fputs(m->comment, f);
    fputs("{\n  tileset: ", f); tilemap__put_str(f, m->tileset);
    fprintf(f, ", tile: %d, w: %d, h: %d,%s\n", m->tile, m->w, m->h, digits == 4 ? " digits: 4," : "");
    if (m->nautos) {
        fputs("  auto: {", f);
        for (int i = 0; i < m->nautos; i++) fprintf(f, "%s %s: { first: %d, n: %d }", i ? "," : "", m->autos[i].key, m->autos[i].first, m->autos[i].n);
        fputs(" },\n", f);
    }
    fputs("  layers: [\n", f);
    for (int l = 0; l < m->nlayers; l++) {
        const tmap_layer *L = &m->layers[l];
        fputs("    { name: ", f); tilemap__put_str(f, L->name);
        fprintf(f, ", visible: %s", L->visible ? "true" : "false");
        if (L->has_z) fprintf(f, ", z: %d", L->z);
        if (L->decals) {
            fputs(", kind: \"decals\", decals: [\n", f);
            for (int i = 0; i < L->nd; i++) {
                const tmap_decal *d = &L->d[i];
                fputs("      { ", f);
                if (d->image[0]) { fputs("image: ", f); tilemap__put_str(f, d->image); } else fprintf(f, "tile: %d", d->tile);
                fprintf(f, ", x: %g, y: %g", d->x, d->y);
                if (d->deg != 0) fprintf(f, ", deg: %g", d->deg);
                if (d->scale != 1) fprintf(f, ", scale: %g", d->scale);
                if (d->flip) fputs(", flip: true", f);
                fputs(" },\n", f);
            }
            fputs("    ] },\n", f);
            continue;
        }
        fputs(", rows: [\n", f);
        for (int y = 0; y < m->h; y++) {
            fputs("      \"", f);
            for (int x = 0; x < m->w; x++) {
                int t = L->cells[y * m->w + x];
                if (t < 0) fputs(digits == 4 ? "...." : "..", f);
                else fprintf(f, digits == 4 ? "%04x" : "%02x", t);
            }
            fputs("\",\n", f);
        }
        fputs("    ] },\n", f);
    }
    fputs("  ],\n", f);
    shapes_save(f, m->areas, m->nareas, false);
    shapes_save(f, m->paths, m->npaths, true);
    fputs("}\n", f);
    return fclose(f) == 0;
}

void tmap_tileset_file(const tmap *m, const char *map_path, char *out, int cap) {
    char p[1024];
    SDL_strlcpy(p, map_path, sizeof p);
    for (char *c = p; *c; c++) if (*c == '\\') *c = '/';
    if (m->tileset[0] == '/' && !strncmp(m->tileset, "/assets/", 8)) {   // a world path: the world before /assets/
        char *a = NULL;
        for (char *q = strstr(p, "/assets/"); q; q = strstr(q + 1, "/assets/")) a = q;
        if (a) { *a = 0; SDL_snprintf(out, (size_t)cap, "%s%s", p, m->tileset); return; }
    }
    if (m->tileset[0] == '/' || (m->tileset[0] && m->tileset[1] == ':')) { SDL_strlcpy(out, m->tileset, (size_t)cap); return; }
    char *s = strrchr(p, '/');
    if (s) *s = 0; else SDL_strlcpy(p, ".", sizeof p);
    SDL_snprintf(out, (size_t)cap, "%s/%s", p, m->tileset);
}

// ---- edits -------------------------------------------------------------------------------------------------------

int tmap_get(const tmap *m, int layer, int x, int y) {
    if (layer < 0 || layer >= m->nlayers || x < 0 || y < 0 || x >= m->w || y >= m->h) return TMAP_OUT;
    return m->layers[layer].cells[y * m->w + x];
}
bool tmap_set(tmap *m, int layer, int x, int y, int v) {
    if (layer < 0 || layer >= m->nlayers || x < 0 || y < 0 || x >= m->w || y >= m->h) return false;
    int *c = &m->layers[layer].cells[y * m->w + x];
    if (v < 0) v = TMAP_NONE;
    if (*c == v) return false;
    *c = v;
    return true;
}
void tmap_stamp_of(tmap_stamp *s, int a, int b, int cols) {
    if (cols < 1) cols = 1;
    int x0 = SDL_min(a % cols, b % cols), y0 = SDL_min(a / cols, b / cols), x1 = SDL_max(a % cols, b % cols), y1 = SDL_max(a / cols, b / cols);
    s->w = SDL_min(x1 - x0 + 1, 64); s->h = SDL_min(y1 - y0 + 1, 64);
    for (int j = 0; j < s->h; j++) for (int i = 0; i < s->w; i++) s->cells[j * s->w + i] = (y0 + j) * cols + x0 + i;
}
bool tmap_paint(tmap *m, int layer, int x, int y, const tmap_stamp *s) {
    bool ch = false;
    for (int j = 0; j < s->h; j++) for (int i = 0; i < s->w; i++) ch |= tmap_set(m, layer, x + i, y + j, s->cells[j * s->w + i]);
    return ch;
}
bool tmap_rect(tmap *m, int layer, int x0, int y0, int x1, int y1, const tmap_stamp *s) {
    int ax = SDL_min(x0, x1), ay = SDL_min(y0, y1), bx = SDL_max(x0, x1), by = SDL_max(y0, y1);
    bool ch = false;
    for (int y = ay; y <= by; y++)
        for (int x = ax; x <= bx; x++) {
            int v = s && s->w > 0 && s->h > 0 ? s->cells[((y - ay) % s->h) * s->w + (x - ax) % s->w] : TMAP_NONE;
            ch |= tmap_set(m, layer, x, y, v);
        }
    return ch;
}
int tmap_fill(tmap *m, int layer, int x, int y, int v) {
    int from = tmap_get(m, layer, x, y);
    if (v < 0) v = TMAP_NONE;
    if (from == TMAP_OUT || from == v) return 0;
    int *stack = malloc(sizeof(int) * 2 * ((size_t)m->w * m->h * 4 + 4)), sp = 0, n = 0;
    stack[sp++] = x; stack[sp++] = y;
    while (sp) {
        int py = stack[--sp], px = stack[--sp];
        if (tmap_get(m, layer, px, py) != from) continue;
        tmap_set(m, layer, px, py, v);
        n++;
        static const int d[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
        for (int k = 0; k < 4; k++) { stack[sp++] = px + d[k][0]; stack[sp++] = py + d[k][1]; }
    }
    free(stack);
    return n;
}
void tmap_resize(tmap *m, int w, int h) {
    w = SDL_clamp(w, 1, TMAP_MAX); h = SDL_clamp(h, 1, TMAP_MAX);
    for (int l = 0; l < m->nlayers; l++) {
        int *c = cells_new(w, h);
        for (int y = 0; y < SDL_min(h, m->h); y++) for (int x = 0; x < SDL_min(w, m->w); x++) c[y * w + x] = m->layers[l].cells[y * m->w + x];
        free(m->layers[l].cells);
        m->layers[l].cells = c;
    }
    m->w = w; m->h = h;
}
int tmap_add_layer(tmap *m, const char *name) {
    if (m->nlayers >= TMAP_LAYERS) return -1;
    tmap_layer *L = &m->layers[m->nlayers];
    memset(L, 0, sizeof *L);
    SDL_strlcpy(L->name, name, sizeof L->name);
    L->visible = true;
    L->cells = cells_new(m->w, m->h);
    return m->nlayers++;
}
void tmap_remove_layer(tmap *m, int layer) {
    if (layer < 0 || layer >= m->nlayers || m->nlayers == 1) return;   // (one is always there)
    free(m->layers[layer].cells);
    free(m->layers[layer].d);
    memmove(&m->layers[layer], &m->layers[layer + 1], sizeof m->layers[0] * (size_t)(m->nlayers - layer - 1));
    m->nlayers--;
}
void tmap_order(const tmap *m, int *out) {
    for (int i = 0; i < m->nlayers; i++) out[i] = i;
    for (int i = 1; i < m->nlayers; i++)
        for (int j = i; j > 0; j--) {
            int a = out[j - 1], b = out[j];
            int za = m->layers[a].has_z ? m->layers[a].z : a, zb = m->layers[b].has_z ? m->layers[b].z : b;
            if (za < zb || (za == zb && a < b)) break;
            out[j - 1] = b; out[j] = a;
        }
}

// ---- decals, areas, paths (Replay's runtime/tmap.lua) ---------------------------------------------------------------

int tmap_decal_add(tmap *m, int layer, const tmap_decal *d) {
    if (layer < 0 || layer >= m->nlayers || !m->layers[layer].decals) return -1;
    tmap_layer *L = &m->layers[layer];
    L->d = realloc(L->d, sizeof *L->d * (size_t)(L->nd + 1));
    L->d[L->nd] = *d;
    if (L->d[L->nd].scale <= 0) L->d[L->nd].scale = 1;
    return L->nd++;
}
void tmap_decal_remove(tmap *m, int layer, int i) {
    if (layer < 0 || layer >= m->nlayers || i < 0 || i >= m->layers[layer].nd) return;
    tmap_layer *L = &m->layers[layer];
    memmove(L->d + i, L->d + i + 1, sizeof *L->d * (size_t)(--L->nd - i));
}
int tmap_decal_at(const tmap *m, int layer, double x, double y, double w, double h) {
    if (layer < 0 || layer >= m->nlayers) return -1;
    const tmap_layer *L = &m->layers[layer];
    for (int i = L->nd - 1; i >= 0; i--) {
        const tmap_decal *d = &L->d[i];
        double a = -d->deg * SDL_PI_D / 180, dx = x - d->x, dy = y - d->y, u = dx * cos(a) - dy * sin(a), v = dx * sin(a) + dy * cos(a);
        double dw = d->image[0] && w > 0 ? w : m->tile, dh = d->image[0] && h > 0 ? h : m->tile;
        if (fabs(u) <= dw * d->scale / 2 && fabs(v) <= dh * d->scale / 2) return i;
    }
    return -1;
}
void tmap_shape_points(tmap_shape *s, const double *pts, int n) {
    double *p = n > 0 ? malloc(sizeof *p * 2 * (size_t)n) : NULL;
    if (p) memcpy(p, pts, sizeof *p * 2 * (size_t)n);
    free(s->pts);
    s->pts = p; s->n = p ? n : 0;
}
int tmap_shape_add(tmap *m, bool path, const tmap_shape *s) {
    tmap_shape **l = path ? &m->paths : &m->areas;
    int *n = path ? &m->npaths : &m->nareas;
    *l = realloc(*l, sizeof **l * (size_t)(*n + 1));
    (*l)[*n] = *s;
    (*l)[*n].pts = NULL; (*l)[*n].n = 0;
    tmap_shape_points(&(*l)[*n], s->pts, s->n);
    return (*n)++;
}
void tmap_shape_remove(tmap *m, bool path, int i) {
    tmap_shape *l = path ? m->paths : m->areas;
    int *n = path ? &m->npaths : &m->nareas;
    if (i < 0 || i >= *n) return;
    free(l[i].pts);
    memmove(l + i, l + i + 1, sizeof *l * (size_t)(--*n - i));
}
bool tmap_shape_has(const tmap_shape *s, double x, double y) {
    if (s->n < 3) return x >= s->x && y >= s->y && x < s->x + s->w && y < s->y + s->h;
    bool in = false;                      // (a polygon: how many of its sides a line to the right crosses)
    for (int i = 0, j = s->n - 1; i < s->n; j = i++) {
        double xi = s->pts[i * 2], yi = s->pts[i * 2 + 1], xj = s->pts[j * 2], yj = s->pts[j * 2 + 1];
        if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi) in = !in;
    }
    return in;
}
enum { TMAP_PER = 8 };
int tmap_path_points(const tmap_shape *s) { return s->n < 2 ? s->n : (s->closed ? s->n : s->n - 1) * TMAP_PER + 1; }
static int path_wrap(const tmap_shape *s, int i) { return s->closed ? ((i % s->n) + s->n) % s->n : SDL_clamp(i, 0, s->n - 1); }
void tmap_path_point(const tmap_shape *s, int i, double *x, double *y) {
    *x = *y = 0;
    if (s->n < 1) return;
    int seg = i / TMAP_PER;
    double t = (double)(i % TMAP_PER) / TMAP_PER, t2 = t * t, t3 = t2 * t;
    const double *a = s->pts + path_wrap(s, seg - 1) * 2, *b = s->pts + path_wrap(s, seg) * 2, *c = s->pts + path_wrap(s, seg + 1) * 2, *d = s->pts + path_wrap(s, seg + 2) * 2;
    for (int k = 0; k < 2; k++) *(k ? y : x) = 0.5 * (2 * b[k] + (-a[k] + c[k]) * t + (2 * a[k] - 5 * b[k] + 4 * c[k] - d[k]) * t2 + (-a[k] + 3 * b[k] - 3 * c[k] + d[k]) * t3);
}
double tmap_path_length(const tmap_shape *s) {
    double len = 0, px = 0, py = 0;
    for (int i = 0, n = tmap_path_points(s); i < n; i++) { double x, y; tmap_path_point(s, i, &x, &y); if (i) len += sqrt((x - px) * (x - px) + (y - py) * (y - py)); px = x; py = y; }
    return len;
}
bool tmap_path_at(const tmap_shape *s, double d, double *ox, double *oy, double *angle) {
    int n = tmap_path_points(s);
    double px, py, ang = 0;
    tmap_path_point(s, 0, &px, &py);
    if (n > 1 && s->closed) { double len = tmap_path_length(s); if (len > 0) { d = fmod(d, len); if (d < 0) d += len; } }
    if (d < 0) d = 0;
    for (int i = 1; i < n; i++) {
        double x, y;
        tmap_path_point(s, i, &x, &y);
        double dx = x - px, dy = y - py, l = sqrt(dx * dx + dy * dy);
        if (l > 0) ang = atan2(dy, dx);
        if (d <= l || i == n - 1) { double k = l > 0 ? SDL_min(1, d / l) : 0; px += dx * k; py += dy * k; break; }
        d -= l; px = x; py = y;
    }
    if (ox) *ox = px;
    if (oy) *oy = py;
    if (angle) *angle = ang;
    return n > 0;
}

// ---- auto-tiles (map.lua's: the 47 masks that can be, in ascending order, give the tile) --------------------------

static int BLOB_AT[256];
static void blob_init(void) {
    static bool done;
    if (done) return;
    bool seen[256] = { 0 };
    for (int k = 0; k < 256; k++) {
#define HAS(b) ((k & (b)) != 0)
        int r = (k & 1) | (k & 4) | (k & 16) | (k & 64);
        if (HAS(2) && HAS(1) && HAS(4)) r |= 2;
        if (HAS(8) && HAS(4) && HAS(16)) r |= 8;
        if (HAS(32) && HAS(16) && HAS(64)) r |= 32;
        if (HAS(128) && HAS(64) && HAS(1)) r |= 128;
#undef HAS
        seen[r] = true;
    }
    int n = 0;
    for (int k = 0; k < 256; k++) BLOB_AT[k] = seen[k] ? n++ : -1;
    done = true;                          // (last: two threads at once write the same numbers)
}
const tmap_auto *tmap_auto_of(const tmap *m, int t) {
    if (t < 0) return NULL;
    for (int i = 0; i < m->nautos; i++) if (t >= m->autos[i].first && t < m->autos[i].first + m->autos[i].n) return &m->autos[i];
    return NULL;
}
static bool tilemap__same(const tmap *m, int layer, const tmap_auto *a, int x, int y) {
    if (x < 0 || y < 0 || x >= m->w || y >= m->h) return true;   // (off the map: the same, no edge at the border)
    const tmap_auto *b = tmap_auto_of(m, tmap_get(m, layer, x, y));
    return b && b->first == a->first;
}
int tmap_autotile(tmap *m, int layer, int x0, int y0, int x1, int y1) {
    blob_init();
    if (x0 < 0 && y0 < 0 && x1 < 0 && y1 < 0) { x1 = m->w - 1; y1 = m->h - 1; }
    x0 = SDL_max(0, x0); y0 = SDL_max(0, y0); x1 = SDL_min(m->w - 1, x1); y1 = SDL_min(m->h - 1, y1);
    int n = 0;
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
            const tmap_auto *a = tmap_auto_of(m, tmap_get(m, layer, x, y));
            if (!a) continue;
            bool N = tilemap__same(m, layer, a, x, y - 1), E = tilemap__same(m, layer, a, x + 1, y), S = tilemap__same(m, layer, a, x, y + 1), W = tilemap__same(m, layer, a, x - 1, y);
            int v;
            if (a->n == 16) v = a->first + N + E * 2 + S * 4 + W * 8;
            else {
                int k = N * 1 + E * 4 + S * 16 + W * 64 + ((N && E && tilemap__same(m, layer, a, x + 1, y - 1)) ? 2 : 0) + ((E && S && tilemap__same(m, layer, a, x + 1, y + 1)) ? 8 : 0)
                      + ((S && W && tilemap__same(m, layer, a, x - 1, y + 1)) ? 32 : 0) + ((W && N && tilemap__same(m, layer, a, x - 1, y - 1)) ? 128 : 0);
                v = a->first + BLOB_AT[k];
            }
            if (tmap_set(m, layer, x, y, v)) n++;
        }
    return n;
}

bool tmap_change_of(const char *key, char *layer, int cap, int *x, int *y) {
    const char *colon = key ? SDL_strrchr(key, ':') : NULL;
    if (!colon || colon - key >= cap) return false;
    SDL_memcpy(layer, key, (size_t)(colon - key));
    layer[colon - key] = 0;
    char *end;
    long a = SDL_strtol(colon + 1, &end, 10);
    if (*end != ',') return false;
    long b = SDL_strtol(end + 1, &end, 10);
    if (*end) return false;
    *x = (int)a; *y = (int)b;
    return true;
}
void tmap_change_key(char *out, int cap, const char *layer, int x, int y) { SDL_snprintf(out, (size_t)cap, "%s:%d,%d", layer, x, y); }

const tmap *tmap_inline(const value *v) {
    struct mapc { uint64_t hash; tmap m; bool ok; int used; };
    static struct mapc caches[RP_CTXS][8];
    static int clocks[RP_CTXS];
    struct mapc *cache = caches[rp_ctx];
    int clock = ++clocks[rp_ctx];
    if (!v || v->kind != V_OBJ) return NULL;
    const value *rows = value_get(v, "rows"), *ts = value_get(v, "tileset");
    if (!rows || rows->kind != V_LIST) return NULL;
    int tile = SDL_clamp(tilemap__num(v, "tile", 16), 1, 256);
    uint64_t h = 1469598103934665603ull ^ (uint64_t)tile;   // (FNV-1a over what makes it)
    for (const char *c = ts && ts->kind == V_STR ? ts->s : ""; *c; c++) h = (h ^ (uint8_t)*c) * 1099511628211ull;
    int w = 1;
    for (int y = 0; y < rows->count; y++) {
        const value *r = &rows->items[y];
        if (r->kind != V_STR) continue;
        int len = (int)strlen(r->s);
        if (len / 2 > w) w = len / 2;
        h = (h ^ 0xA5) * 1099511628211ull;
        for (const char *c = r->s; *c; c++) h = (h ^ (uint8_t)*c) * 1099511628211ull;
    }
    int slot = 0;
    for (int i = 0; i < 8; i++) {
        if (cache[i].ok && cache[i].hash == h) { cache[i].used = clock; return &cache[i].m; }
        if (cache[i].used < cache[slot].used) slot = i;
    }
    tmap *m = &cache[slot].m;
    if (cache[slot].ok) tmap_free(m);
    tmap_init(m, w, rows->count > 0 ? rows->count : 1);
    SDL_strlcpy(m->tileset, ts && ts->kind == V_STR ? ts->s : "tiles.png", sizeof m->tileset);
    m->tile = tile;
    tmap_layer *L = &m->layers[0];
    for (int i = 0; i < m->w * m->h; i++) L->cells[i] = TMAP_NONE;
    for (int y = 0; y < rows->count && y < m->h; y++) {
        const value *r = &rows->items[y];
        if (r->kind != V_STR) continue;
        size_t len = strlen(r->s);
        for (int x = 0; x < m->w && (size_t)(x + 1) * 2 <= len; x++) {
            int a = hexv(r->s[x * 2]), b = hexv(r->s[x * 2 + 1]);
            L->cells[y * m->w + x] = a < 0 || b < 0 ? TMAP_NONE : a * 16 + b;
        }
    }
    cache[slot].hash = h; cache[slot].ok = true; cache[slot].used = clock;
    return m;
}
