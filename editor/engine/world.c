// world.c: the world (see world.h)
#include "world.h"
#include "stage.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { BLOCK = 1024 };                    // rows a block: blocks never move, so neither do rows

typedef struct block {
    uint8_t *data;                        // BLOCK rows of the column's size
    uint32_t ver[BLOCK], saved[BLOCK];    // a row's version, and the one on disk
} block;

typedef struct column {
    char name[64];
    schema sch;                           // nfields 0: a value kind (rows hold a value)
    struct { const char *name, *def_s, *options; } owned[SCHEMA_FIELDS];   // (a registered schema's texts, its own copies)
    uint32_t epoch;                       // (world_schema_epoch when its fields last changed)
    bool typed;
    uint16_t size;
    block **blocks;
    int nblocks;
    uint32_t rows;                        // rows used
} column;

typedef struct comp_ref { int kind; uint32_t row; } comp_ref;

typedef struct wnode {
    uint32_t gen, name, parent, first, last, next;
    bool alive;
    uint32_t epoch;                       // bumped when a component is added or removed (merging stops there)
    int ncomp, capcomp;
    comp_ref *comps;
} wnode;

enum { CH_ATTACH = -2, CH_DETACH = -3, CH_NODE_NEW = -4, CH_NODE_DEL = -5 };   // (NODE_*: kind -1)   // a change's field: a component added (after: nothing) or removed (before: its value)

typedef struct world__change {
    uint32_t commit;
    node_h node;
    int kind, field;                      // field -1: a value kind's whole value; CH_ATTACH, CH_DETACH: the component
    uint8_t before[8], after[8];
    value vbefore, vafter;
    char label[48];
} world__change;

struct world {
    uint32_t schema_epoch;                // (world_register: a kind's fields changed)
    world_observer obs; void *obs_ud;     // (world_set_observer)
    wnode *nodes;
    uint32_t nnodes, capnodes;            // nodes[0] unused; nodes[1] the root
    column *cols;
    int ncols, capcols;
    char **strs;                          // interned strings: id -> text (id 0: "")
    uint32_t nstrs, capstrs, *table, tablecap;
    world__change *log;
    int nlog, caplog, pos;                // pos: how many of log are applied
    uint32_t commit;
    char label[48];
    uint32_t clock;                       // versions come from here: each write a new one
    uint32_t writes;                      // since the last load or save
    uint32_t shape;                       // nodes made, gone, moved; components attached, detached: queries' caches
    char dir[1024];
    // merging: the change a (node, kind, field) has in the current commit, so a field written every frame of
    // a play session is one change, not one a frame. Slots tagged with the commit and the epoch (bumped by
    // every attach and detach: a write after one is a change of its own, so redo replays them in order).
    struct mslot { uint32_t idx, gen, commit, epoch; int kind, field, at; } *mtab;
    int mcap, mused;
    // components and nodes removed since the last save: their files (and emptied folders) go then
    struct gone { char path[512]; char kind[64]; bool folder; } *gone;
    int ngone, capgone;
    // pulling (world_pull): the component files seen, and when they last changed
    struct pulled { char rel[512]; SDL_Time mtime; bool seen; } *pulled;
    int npulled, cappulled;
    bool pull_base;
};

// ---- strings -------------------------------------------------------------------------------------------

static uint32_t hash(const char *s) { uint32_t h = 2166136261u; while (*s) h = (h ^ (uint8_t)*s++) * 16777619u; return h; }

const char *world_str(world *w, uint32_t id) { return id < w->nstrs ? w->strs[id] : ""; }

uint32_t world_intern(world *w, const char *s) {
    if (!s || !*s) return 0;
    if (w->nstrs * 2 >= w->tablecap) {    // grow and rehash
        uint32_t cap = w->tablecap ? w->tablecap * 2 : 256;
        uint32_t *t = calloc(cap, sizeof *t);
        for (uint32_t i = 1; i < w->nstrs; i++) {
            uint32_t h = hash(w->strs[i]) & (cap - 1);
            while (t[h]) h = (h + 1) & (cap - 1);
            t[h] = i;
        }
        free(w->table); w->table = t; w->tablecap = cap;
    }
    uint32_t h = hash(s) & (w->tablecap - 1);
    while (w->table[h]) {
        if (!strcmp(w->strs[w->table[h]], s)) return w->table[h];
        h = (h + 1) & (w->tablecap - 1);
    }
    if (w->nstrs == w->capstrs) { w->capstrs = w->capstrs ? w->capstrs * 2 : 256; w->strs = realloc(w->strs, sizeof(char *) * w->capstrs); }
    size_t n = strlen(s) + 1;
    w->strs[w->nstrs] = memcpy(malloc(n), s, n);
    w->table[h] = w->nstrs;
    return w->nstrs++;
}

// ---- kinds -----------------------------------------------------------------------------------------------

int world_kinds(world *w) { return w->ncols; }
uint32_t world_shape(world *w) { return w ? w->shape : 0; }
const char *world_kind_name(world *w, int k) { return k >= 0 && k < w->ncols ? w->cols[k].name : ""; }
const schema *world_schema(world *w, int k) { return k >= 0 && k < w->ncols && w->cols[k].typed ? &w->cols[k].sch : NULL; }

static int add_column(world *w, const char *name) {
    if (w->ncols == w->capcols) { w->capcols = w->capcols ? w->capcols * 2 : 32; w->cols = realloc(w->cols, sizeof(column) * w->capcols); }
    column *c = &w->cols[w->ncols];
    memset(c, 0, sizeof *c);
    SDL_strlcpy(c->name, name, sizeof c->name);
    c->size = sizeof(value);
    return w->ncols++;
}

int world_kind(world *w, const char *name, bool create) {
    for (int i = 0; i < w->ncols; i++) if (!strcmp(w->cols[i].name, name)) return i;
    return create ? add_column(w, name) : -1;
}

static bool world__same_schema(const column *c, const schema *s) {
    if (!c->typed || c->sch.nfields != s->nfields || c->size != s->size || c->sch.whole != s->whole) return false;
    for (int i = 0; i < s->nfields; i++) {
        const field *a = &c->sch.fields[i], *b = &s->fields[i];
        if (strcmp(a->name, b->name) || a->type != b->type || a->offset != b->offset || a->def != b->def) return false;
        if ((a->def_s || b->def_s) && (!a->def_s || !b->def_s || strcmp(a->def_s, b->def_s))) return false;
    }
    return true;
}
static int fsize(field_type t);
static uint8_t *row_ptr(column *c, uint32_t row);
static block *row_block(column *c, uint32_t row);
static uint32_t new_row(column *c);
static node_h world__H(world *w, uint32_t idx);
static void set_defaults(column *c, uint8_t *row, world *w);
static bool set_field(world *w, const field *f, uint8_t *p, const value *v, char *err, int errcap, const char *kind);
static void world__schema_keep(column *c, const schema *s) {   // (the schema's texts: the column's own copies)
    for (int i = 0; i < c->sch.nfields; i++) { SDL_free((char *)c->owned[i].name); SDL_free((char *)c->owned[i].def_s); SDL_free((char *)c->owned[i].options); }
    c->sch = *s;
    for (int i = 0; i < s->nfields; i++) {
        c->owned[i].name = s->fields[i].name ? SDL_strdup(s->fields[i].name) : NULL;
        c->owned[i].def_s = s->fields[i].def_s ? SDL_strdup(s->fields[i].def_s) : NULL;
        c->owned[i].options = s->fields[i].options ? SDL_strdup(s->fields[i].options) : NULL;
        c->sch.fields[i].name = c->owned[i].name; c->sch.fields[i].def_s = c->owned[i].def_s; c->sch.fields[i].options = c->owned[i].options;
    }
}
int world_register(world *w, const schema *s) {
    int k = world_kind(w, s->name, true);
    column *c = &w->cols[k];
    if (world__same_schema(c, s)) {       // (compiled again, the same fields: nothing to do but their ranges and choices)
        for (int i = 0; i < s->nfields; i++) {
            field *f = &c->sch.fields[i];
            const char *o = s->fields[i].options;
            f->lo = s->fields[i].lo; f->hi = s->fields[i].hi;
            if (o == f->options || (o && f->options && !strcmp(o, f->options))) continue;
            SDL_free((char *)c->owned[i].options);
            f->options = c->owned[i].options = o ? SDL_strdup(o) : NULL;
        }
        return k;
    }
    // its components as values, the column made again with the new fields, each written back (a schema change:
    // not an edit; the undo history, which holds fields by number, is let go)
    int has = 0;
    for (uint32_t i = 1; i < w->nnodes; i++) if (w->nodes[i].alive) for (int j = 0; j < w->nodes[i].ncomp; j++) has += w->nodes[i].comps[j].kind == k;
    value *vals = has ? calloc((size_t)has, sizeof *vals) : NULL;
    int nv = 0;
    for (uint32_t i = 1; vals && i < w->nnodes; i++) if (w->nodes[i].alive) for (int j = 0; j < w->nodes[i].ncomp; j++)
        if (w->nodes[i].comps[j].kind == k) vals[nv++] = world_to_value(w, world__H(w, i), k);
    if (!c->typed) for (uint32_t r = 0; r < c->rows; r++) value_free((value *)row_ptr(c, r));
    for (int b = 0; b < c->nblocks; b++) { free(c->blocks[b]->data); free(c->blocks[b]); }
    free(c->blocks); c->blocks = NULL; c->nblocks = 0; c->rows = 0;
    world__schema_keep(c, s);
    SDL_strlcpy(c->name, s->name, sizeof c->name);
    c->sch.name = c->name;
    c->typed = true;
    c->size = s->size;
    c->epoch = ++w->schema_epoch;
    nv = 0;
    int lost = 0;
    for (uint32_t i = 1; vals && i < w->nnodes; i++) if (w->nodes[i].alive) for (int j = 0; j < w->nodes[i].ncomp; j++) {
        if (w->nodes[i].comps[j].kind != k) continue;
        uint32_t row = new_row(c);
        w->nodes[i].comps[j].row = row;
        uint8_t *p = row_ptr(c, row);
        set_defaults(c, p, w);
        row_block(c, row)->ver[row % BLOCK] = ++w->clock;
        value *v = &vals[nv++];
        if (c->sch.whole) lost += !set_field(w, &c->sch.fields[0], p + c->sch.fields[0].offset, v, NULL, 0, c->name);
        else if (v->kind == V_OBJ) for (int q = 0; q < v->count; q++) {
            int f = 0;
            while (f < c->sch.nfields && strcmp(c->sch.fields[f].name, v->keys[q])) f++;
            if (f == c->sch.nfields || !set_field(w, &c->sch.fields[f], p + c->sch.fields[f].offset, &v->items[q], NULL, 0, c->name)) lost++;
        }
        value_free(v);
    }
    free(vals);
    if (has) {
        for (int i = 0; i < w->nlog; i++) { value_free(&w->log[i].vbefore); value_free(&w->log[i].vafter); }
        w->nlog = w->pos = 0;
        SDL_Log("world: %s: %d field%s now, %d component%s moved to them%s (undo history let go)", s->name, s->nfields, s->nfields == 1 ? "" : "s",
                has, has == 1 ? "" : "s", lost ? ", some values didn't fit (their defaults)" : "");
    }
    return k;
}
uint32_t world_schema_epoch(world *w) { return w->schema_epoch; }
int world_kinds_from_config(world *w) {   // /config's `kinds`: { paddle: "player:i32=1 up:str=w ...", ... }
    node_h cfg = world_at(w, "/config");
    int kk = world_kind(w, "kinds", false), n = 0;
    const value *v = cfg.idx && kk >= 0 ? world_get_value(w, cfg, kk) : NULL;
    for (int i = 0; v && v->kind == V_OBJ && i < v->count; i++) {
        if (v->items[i].kind != V_STR) continue;
        schema sc;
        char e[256];
        if (world_schema_parse(v->keys[i], v->items[i].s, &sc, e, sizeof e)) { world_register(w, &sc); n++; }
        else SDL_Log("world: config/kinds.json5: %s: %s", v->keys[i], e);
    }
    return n;
}
const char *world_field_type_name(field_type t) {
    static const char *const n[] = { "f32", "i32", "bool", "str", "rgba", "f64", "i64", "node" };
    return (unsigned)t < SDL_arraysize(n) ? n[t] : "?";
}
bool world_schema_parse(const char *name, const char *spec, schema *out, char *err, int errcap) {
    memset(out, 0, sizeof *out);
    out->name = name;
    if (err && errcap) err[0] = 0;
    static char tx[RP_CTXS][64][SCHEMA_FIELDS * 3][128];   // (the field names and string defaults: kept until world_register copies them)
    static int turns[RP_CTXS];
    char (*t)[128] = tx[rp_ctx][turns[rp_ctx]++ % 64];
    int nt = 0, off = 0;
    for (const char *p = spec ? spec : ""; *p; ) {
        while (*p == ' ' || *p == ',' || *p == '\t' || *p == '\n' || *p == ';') p++;
        if (!*p) break;
        const char *e = p;
        while (*e && *e != ' ' && *e != ',' && *e != '\t' && *e != '\n' && *e != ';') e++;
        char item[256];
        SDL_snprintf(item, sizeof item, "%.*s", (int)(e - p), p);
        p = e;
        char *br = strchr(item, '['), *range = NULL;   // (speed:f32=300[50..600], mode:str=idle[idle|chase]: the inspector's)
        if (br && br[strlen(br) - 1] == ']') { br[strlen(br) - 1] = 0; *br = 0; range = br + 1; }
        char *colon = strchr(item, ':'), *eq = strchr(item, '=');
        if (!colon || colon == item) { if (err) SDL_snprintf(err, errcap, "%s: name:type expected", item); return false; }
        *colon = 0;
        if (eq) *eq = 0;
        const char *ty = colon + 1, *def = eq ? eq + 1 : NULL;
        field_type ft;
        if (!strcmp(ty, "f32") || !strcmp(ty, "float") || !strcmp(ty, "number")) ft = F_F32;
        else if (!strcmp(ty, "f64") || !strcmp(ty, "double")) ft = F_F64;
        else if (!strcmp(ty, "i32") || !strcmp(ty, "int")) ft = F_I32;
        else if (!strcmp(ty, "i64")) ft = F_I64;
        else if (!strcmp(ty, "bool")) ft = F_BOOL;
        else if (!strcmp(ty, "str") || !strcmp(ty, "string")) ft = F_STR;
        else if (!strcmp(ty, "rgba") || !strcmp(ty, "color")) ft = F_RGBA;
        else if (!strcmp(ty, "node")) ft = F_NODE;
        else { if (err) SDL_snprintf(err, errcap, "%s: no type %s (f32 f64 i32 i64 bool str rgba node)", item, ty); return false; }
        if (out->nfields == SCHEMA_FIELDS) { if (err) SDL_snprintf(err, errcap, "more than %d fields", SCHEMA_FIELDS); return false; }
        field *f = &out->fields[out->nfields++];
        SDL_strlcpy(t[nt], item, 128); f->name = t[nt++];
        f->type = ft;
        int sz = fsize(ft), al = sz == 8 ? 8 : sz == 4 ? 4 : 1;
        off = (off + al - 1) / al * al;
        f->offset = (uint16_t)off;
        off += sz;
        if (ft == F_STR || ft == F_NODE) { SDL_strlcpy(t[nt], def ? def : "", 128); f->def_s = t[nt++]; }
        else if (ft == F_BOOL) f->def = def && (!strcmp(def, "true") || !strcmp(def, "1"));
        else if (ft == F_RGBA) f->def = def ? (double)strtoul(def[0] == '#' ? def + 1 : def, NULL, 16) : (double)0xFFFFFFFFu;
        else f->def = def ? strtod(def, NULL) : 0;
        if (range && ft == F_STR) { SDL_strlcpy(t[nt], range, 128); f->options = t[nt++]; }
        else if (range && ft != F_BOOL && ft != F_RGBA && ft != F_NODE) {
            char *dots = strstr(range, "..");
            if (!dots) { if (err) SDL_snprintf(err, errcap, "%s: a range is [least..most]", item); return false; }
            f->lo = strtod(range, NULL); f->hi = strtod(dots + 2, NULL);
        }
    }
    if (!out->nfields) { if (err) SDL_snprintf(err, errcap, "no fields"); return false; }
    out->size = (uint16_t)((off + 7) / 8 * 8);
    return true;
}

static uint8_t *row_ptr(column *c, uint32_t row) { return c->blocks[row / BLOCK]->data + (size_t)(row % BLOCK) * c->size; }
static block *row_block(column *c, uint32_t row) { return c->blocks[row / BLOCK]; }

static uint32_t new_row(column *c) {
    uint32_t row = c->rows++;
    if (row / BLOCK >= (uint32_t)c->nblocks) {
        c->blocks = realloc(c->blocks, sizeof(block *) * (c->nblocks + 1));
        block *b = calloc(1, sizeof *b);
        b->data = calloc(BLOCK, c->size);
        c->blocks[c->nblocks++] = b;
    }
    return row;
}

static int fsize(field_type t) { return t == F_BOOL ? 1 : t == F_F64 || t == F_I64 ? 8 : 4; }

// ---- nodes -----------------------------------------------------------------------------------------------

static wnode *N(world *w, node_h h) {
    return h.idx && h.idx < w->nnodes && w->nodes[h.idx].alive && w->nodes[h.idx].gen == h.gen ? &w->nodes[h.idx] : NULL;
}
static node_h world__H(world *w, uint32_t idx) { return idx ? (node_h){ idx, w->nodes[idx].gen } : NODE_NONE; }

// a node among its parent's children, in index order: nodes are never reused, so that is the order they were
// made in, and one brought back (undo, a snapshot) goes back to its place
static void link_child(world *w, uint32_t i) {
    w->shape++;
    wnode *n = &w->nodes[i], *p = &w->nodes[n->parent];
    n->next = 0;
    if (!p->first || p->last < i) {       // (the usual case: the newest)
        if (p->last) w->nodes[p->last].next = i; else p->first = i;
        p->last = i;
        return;
    }
    uint32_t prev = 0, c = p->first;
    while (c && c < i) { prev = c; c = w->nodes[c].next; }
    n->next = c;
    if (prev) w->nodes[prev].next = i; else p->first = i;
    if (!c) p->last = i;
}
static void unlink_child(world *w, uint32_t i) {
    w->shape++;
    wnode *n = &w->nodes[i], *p = &w->nodes[n->parent];
    uint32_t prev = 0, c = p->first;
    while (c && c != i) { prev = c; c = w->nodes[c].next; }
    if (!c) return;
    if (prev) w->nodes[prev].next = n->next; else p->first = n->next;
    if (p->last == i) p->last = prev;
    n->next = 0;
}

static node_h new_node(world *w, uint32_t parent, const char *name) {
    if (w->nnodes == w->capnodes) { w->capnodes = w->capnodes ? w->capnodes * 2 : 256; w->nodes = realloc(w->nodes, sizeof(wnode) * w->capnodes); }
    uint32_t i = w->nnodes++;
    wnode *n = &w->nodes[i];
    memset(n, 0, sizeof *n);
    n->gen = 1; n->alive = true; n->parent = parent; n->name = world_intern(w, name);
    if (parent) link_child(w, i);
    return world__H(w, i);
}

node_h world_root(world *w) { return world__H(w, 1); }
bool world_alive(world *w, node_h h) { return N(w, h) != NULL; }
int world_node_count(world *w) { int n = 0; for (uint32_t i = 1; i < w->nnodes; i++) n += w->nodes[i].alive; return n; }
const char *world_name(world *w, node_h h) { wnode *n = N(w, h); return n ? world_str(w, n->name) : ""; }
node_h world_parent(world *w, node_h h) { wnode *n = N(w, h); return n ? world__H(w, n->parent) : NODE_NONE; }
node_h world_first(world *w, node_h h) { wnode *n = N(w, h); return n ? world__H(w, n->first) : NODE_NONE; }
node_h world_next(world *w, node_h h) { wnode *n = N(w, h); return n ? world__H(w, n->next) : NODE_NONE; }

node_h *world_ordered(world *w, node_h h, int *n) {
    int k = world_kind(w, "order", false);
    const value *o = k >= 0 ? world_get_value(w, h, k) : NULL;
    *n = 0;
    if (!o || o->kind != V_LIST || !o->count || !world_first(w, h).idx) return NULL;
    int all = 0;
    for (node_h c = world_first(w, h); c.idx; c = world_next(w, c)) all++;
    node_h *out = malloc(sizeof *out * (size_t)all), *from = malloc(sizeof *from * (size_t)all);
    int i = 0;
    for (node_h c = world_first(w, h); c.idx; c = world_next(w, c)) from[i++] = c;
    for (int j = 0; j < o->count && *n < all; j++) {
        if (o->items[j].kind != V_STR) continue;
        for (i = 0; i < all; i++) if (from[i].idx && !strcmp(world_name(w, from[i]), o->items[j].s)) { out[(*n)++] = from[i]; from[i].idx = 0; break; }
    }
    for (i = 0; i < all; i++) if (from[i].idx) out[(*n)++] = from[i];
    free(from);
    return out;
}
node_h world_child(world *w, node_h parent, const char *name, bool create) {
    wnode *p = N(w, parent);
    if (!p) return NODE_NONE;
    for (uint32_t c = p->first; c; c = w->nodes[c].next)
        if (!strcmp(world_str(w, w->nodes[c].name), name)) return world__H(w, c);
    return create ? new_node(w, parent.idx, name) : NODE_NONE;
}

node_h world_at(world *w, const char *path) {
    node_h n = world_root(w);
    char part[256];
    while (path && *path) {
        while (*path == '/') path++;
        if (!*path) break;
        int k = 0;
        while (*path && *path != '/' && k < (int)sizeof part - 1) part[k++] = *path++;
        part[k] = 0;
        n = world_child(w, n, part, false);
        if (!n.idx) return NODE_NONE;
    }
    return n;
}

int world_path(world *w, node_h h, char *buf, int cap) {
    wnode *n = N(w, h);
    if (!n || cap <= 0) { if (cap > 0) buf[0] = 0; return 0; }
    if (!n->parent) { SDL_strlcpy(buf, "/", cap); return 1; }
    int len = world_path(w, world__H(w, n->parent), buf, cap);
    if (len > 1 && len < cap - 1) buf[len++] = '/';
    else if (len == 1) len = 1;
    int k = SDL_snprintf(buf + len, cap - len, "%s", world_str(w, n->name));
    return len + k;
}

// ---- components ------------------------------------------------------------------------------------------

int world_ncomps(world *w, node_h h) { wnode *n = N(w, h); return n ? n->ncomp : 0; }
int world_comp(world *w, node_h h, int i) { wnode *n = N(w, h); return n && i >= 0 && i < n->ncomp ? n->comps[i].kind : -1; }

static comp_ref *world__find(world *w, node_h h, int kind) {
    wnode *n = N(w, h);
    if (!n) return NULL;
    for (int i = 0; i < n->ncomp; i++) if (n->comps[i].kind == kind) return &n->comps[i];
    return NULL;
}

bool world_has(world *w, node_h h, int kind) { return world__find(w, h, kind) != NULL; }

const void *world_get(world *w, node_h h, int kind) {
    comp_ref *r = world__find(w, h, kind);
    return r && w->cols[kind].typed ? row_ptr(&w->cols[kind], r->row) : NULL;
}
const value *world_get_value(world *w, node_h h, int kind) {
    comp_ref *r = world__find(w, h, kind);
    return r && !w->cols[kind].typed ? (const value *)row_ptr(&w->cols[kind], r->row) : NULL;
}
uint32_t world_version(world *w, node_h h, int kind) {
    comp_ref *r = world__find(w, h, kind);
    return r ? row_block(&w->cols[kind], r->row)->ver[r->row % BLOCK] : 0;
}

static void set_defaults(column *c, uint8_t *row, world *w) {
    for (int i = 0; i < c->sch.nfields; i++) {
        const field *f = &c->sch.fields[i];
        uint8_t *p = row + f->offset;
        switch (f->type) {
        case F_F32: { float v = (float)f->def; memcpy(p, &v, 4); break; }
        case F_I32: { int32_t v = (int32_t)f->def; memcpy(p, &v, 4); break; }
        case F_BOOL: *p = f->def != 0; break;
        case F_STR: case F_NODE: { uint32_t id = world_intern(w, f->def_s); memcpy(p, &id, 4); break; }
        case F_RGBA: { uint32_t x = (uint32_t)f->def; p[0] = x >> 24; p[1] = x >> 16; p[2] = x >> 8; p[3] = x; break; }
        case F_F64: { double v = f->def; memcpy(p, &v, 8); break; }
        case F_I64: { int64_t v = (int64_t)f->def; memcpy(p, &v, 8); break; }
        }
    }
}

void *world_add(world *w, node_h h, int kind) {
    wnode *n = N(w, h);
    if (!n || kind < 0 || kind >= w->ncols) return NULL;
    comp_ref *had = world__find(w, h, kind);
    column *c = &w->cols[kind];
    if (had) return row_ptr(c, had->row);
    w->shape++;
    uint32_t row = new_row(c);
    if (n->ncomp == n->capcomp) { n->capcomp = n->capcomp ? n->capcomp * 2 : 4; n->comps = realloc(n->comps, sizeof(comp_ref) * n->capcomp); }
    n->comps[n->ncomp++] = (comp_ref){ kind, row };
    uint8_t *p = row_ptr(c, row);
    if (c->typed) set_defaults(c, p, w);
    else *(value *)p = value_null();
    block *b = row_block(c, row);
    b->ver[row % BLOCK] = ++w->clock;
    b->saved[row % BLOCK] = 0;            // new: not on disk yet
    return p;
}

// ---- writes and undo -------------------------------------------------------------------------------------

static void bump(world *w, column *c, uint32_t row) { row_block(c, row)->ver[row % BLOCK] = ++w->clock; w->writes++; }

static uint32_t mhash(node_h h, int kind, int field) {
    uint32_t x = h.idx * 2654435761u ^ h.gen * 40503u ^ (uint32_t)kind * 2246822519u ^ (uint32_t)(field + 7) * 3266489917u;
    return x ^ (x >> 15);
}
// the slot of (node, kind, field) for this commit: its own, or a free or stale one to take
static struct mslot *merge_slot(world *w, node_h h, int kind, int field) {
    if (w->mused * 2 >= w->mcap) {        // grown (and emptied: what's in it is of this commit at most)
        int cap = w->mcap ? w->mcap * 2 : 1024;
        struct mslot *old = w->mtab;
        int oldcap = w->mcap;
        w->mtab = calloc(cap, sizeof *w->mtab); w->mcap = cap; w->mused = 0;
        for (int i = 0; i < oldcap; i++) {
            struct mslot *o = &old[i];
            if (!o->commit || o->commit != w->commit) continue;
            uint32_t j = mhash((node_h){ o->idx, o->gen }, o->kind, o->field) & (cap - 1);
            while (w->mtab[j].commit) j = (j + 1) & (cap - 1);
            w->mtab[j] = *o; w->mused++;
        }
        free(old);
    }
    uint32_t j = mhash(h, kind, field) & (w->mcap - 1);
    for (;;) {
        struct mslot *s = &w->mtab[j];
        if (!s->commit) return s;
        if (s->idx == h.idx && s->gen == h.gen && s->kind == kind && s->field == field) return s;
        if (s->commit != w->commit) { w->mused--; s->commit = 0; return s; }   // stale: an older commit's
        j = (j + 1) & (w->mcap - 1);
    }
}

// the change a write goes in: the last one when it's the same field in the same commit (a drag is one
// change, keeping what was there before it), else a new one (*fresh)
static world__change *record(world *w, node_h h, int kind, int field, bool *fresh) {
    *fresh = false;
    if (w->obs) w->obs(w->obs_ud, h, kind, field == CH_ATTACH ? WORLD_OBS_ATTACH : field == CH_DETACH ? WORLD_OBS_DETACH : field == CH_NODE_NEW ? WORLD_OBS_NEW : field == CH_NODE_DEL ? WORLD_OBS_DEL : WORLD_OBS_SET);
    for (int i = w->pos; i < w->nlog; i++) { value_free(&w->log[i].vbefore); value_free(&w->log[i].vafter); }
    w->nlog = w->pos;                     // a write after undo: what was undone can't be redone
    uint32_t epoch = w->nodes[h.idx].epoch;
    struct mslot *slot = field >= -1 ? merge_slot(w, h, kind, field) : NULL;
    if (slot && slot->commit == w->commit && slot->epoch == epoch && slot->at < w->nlog) {
        world__change *had = &w->log[slot->at];  // the same field again in the same commit: one change (a drag, a play session)
        if (had->commit == w->commit && had->node.idx == h.idx && had->node.gen == h.gen && had->kind == kind && had->field == field)
            return had;
    }
    *fresh = true;
    if (w->nlog == w->caplog) { w->caplog = w->caplog ? w->caplog * 2 : 256; w->log = realloc(w->log, sizeof(world__change) * w->caplog); }
    world__change *c = &w->log[w->nlog++];
    memset(c, 0, sizeof *c);
    c->commit = w->commit; c->node = h; c->kind = kind; c->field = field;
    SDL_strlcpy(c->label, w->label, sizeof c->label);
    w->pos = w->nlog;
    if (slot) {
        if (!slot->commit) w->mused++;
        *slot = (struct mslot){ h.idx, h.gen, w->commit, epoch, kind, field, w->nlog - 1 };
    }
    return c;
}

void world_set(world *w, node_h h, int kind, int fi, const void *data) {
    comp_ref *r = world__find(w, h, kind);
    if (!r || !w->cols[kind].typed || fi < 0 || fi >= w->cols[kind].sch.nfields) return;
    column *c = &w->cols[kind];
    const field *f = &c->sch.fields[fi];
    uint8_t *p = row_ptr(c, r->row) + f->offset;
    int n = fsize(f->type);
    if (!memcmp(p, data, n)) return;
    bool fresh;
    world__change *ch = record(w, h, kind, fi, &fresh);
    if (fresh) memcpy(ch->before, p, n);
    memcpy(ch->after, data, n);
    memcpy(p, data, n);
    bump(w, c, r->row);
}

void world_set_value(world *w, node_h h, int kind, const value *v) {
    comp_ref *r = world__find(w, h, kind);
    if (!r || w->cols[kind].typed) return;
    column *c = &w->cols[kind];
    value *cur = (value *)row_ptr(c, r->row);
    if (value_equal(cur, v)) return;
    bool fresh;
    world__change *ch = record(w, h, kind, -1, &fresh);
    if (fresh) ch->vbefore = value_copy(cur);
    value_free(&ch->vafter);
    ch->vafter = value_copy(v);
    value_free(cur);
    *cur = value_copy(v);
    bump(w, c, r->row);
}

void world_set_f(world *w, node_h h, int kind, const char *name, float f) {
    const schema *s = world_schema(w, kind);
    for (int i = 0; s && i < s->nfields; i++) if (!strcmp(s->fields[i].name, name) && s->fields[i].type == F_F32) world_set(w, h, kind, i, &f);
}

void world_commit(world *w, const char *label) {
    w->commit++;
    SDL_strlcpy(w->label, label ? label : "", sizeof w->label);
}

static void note_gone(world *w, node_h h, const char *kind, bool folder) {
    if (w->ngone == w->capgone) { w->capgone = w->capgone ? w->capgone * 2 : 16; w->gone = realloc(w->gone, sizeof *w->gone * w->capgone); }
    struct gone *g = &w->gone[w->ngone++];
    world_path(w, h, g->path, sizeof g->path);
    SDL_strlcpy(g->kind, kind, sizeof g->kind);
    g->folder = folder;
}

// a component taken off a node (its row stays, unused); its file goes at the next save
static void remove_comp(world *w, node_h h, int kind) {
    wnode *n = N(w, h);
    if (!n) return;
    for (int i = 0; i < n->ncomp; i++) {
        if (n->comps[i].kind != kind) continue;
        column *c = &w->cols[kind];
        if (!c->typed) value_free((value *)row_ptr(c, n->comps[i].row));
        memmove(&n->comps[i], &n->comps[i + 1], sizeof(comp_ref) * (n->ncomp - i - 1));
        n->ncomp--;
        w->shape++;
        note_gone(w, h, w->cols[kind].name, false);
        w->clock++; w->writes++;
        return;
    }
}

bool world_attach(world *w, node_h h, int kind) {
    if (!N(w, h) || kind < 0 || kind >= w->ncols || world__find(w, h, kind)) return false;
    bool fresh;
    record(w, h, kind, CH_ATTACH, &fresh);
    w->nodes[h.idx].epoch++;
    world_add(w, h, kind);
    w->writes++;
    return true;
}

bool world_detach(world *w, node_h h, int kind) {
    if (!world__find(w, h, kind)) return false;
    bool fresh;
    world__change *ch = record(w, h, kind, CH_DETACH, &fresh);
    ch->vbefore = world_to_value(w, h, kind);
    w->nodes[h.idx].epoch++;
    remove_comp(w, h, kind);
    return true;
}

// a node out of the tree (its components already removed), or back in it, at its place
static void kill_node(world *w, uint32_t i) {
    wnode *n = &w->nodes[i];
    if (!n->alive || i == 1) return;
    note_gone(w, world__H(w, i), "", true);
    unlink_child(w, i);
    n->alive = false;
    w->shape++;
    w->writes++;
}
static void revive_node(world *w, uint32_t i) {
    wnode *n = &w->nodes[i];
    if (n->alive) return;
    n->alive = true;
    n->first = n->last = 0;
    link_child(w, i);
    w->writes++;
}

node_h world_spawn(world *w, const char *path) {
    node_h n = world_root(w);
    char part[256];
    while (path && *path) {
        while (*path == '/') path++;
        if (!*path) break;
        int k = 0;
        while (*path && *path != '/' && k < (int)sizeof part - 1) part[k++] = *path++;
        part[k] = 0;
        node_h c = world_child(w, n, part, false);
        if (!c.idx) {
            c = new_node(w, n.idx, part);
            bool fresh;
            record(w, c, -1, CH_NODE_NEW, &fresh);
            w->writes++;
        }
        n = c;
    }
    return n;
}

void world_remove(world *w, node_h h) {
    wnode *n = N(w, h);
    if (!n || h.idx == 1) return;
    while (n->first) { world_remove(w, world__H(w, n->first)); n = &w->nodes[h.idx]; }   // children first
    while (n->ncomp) { world_detach(w, h, n->comps[n->ncomp - 1].kind); n = &w->nodes[h.idx]; }
    bool fresh;
    record(w, h, -1, CH_NODE_DEL, &fresh);
    kill_node(w, h.idx);
}

static void apply(world *w, world__change *ch, bool undo) {
    if (ch->field == CH_NODE_NEW || ch->field == CH_NODE_DEL) {
        if ((ch->field == CH_NODE_NEW) == undo) kill_node(w, ch->node.idx);
        else revive_node(w, ch->node.idx);
        return;
    }
    if (ch->field == CH_ATTACH || ch->field == CH_DETACH) {
        if ((ch->field == CH_ATTACH) == undo) remove_comp(w, ch->node, ch->kind);
        else {
            world_add(w, ch->node, ch->kind);
            if (ch->field == CH_DETACH) world_from_value(w, ch->node, ch->kind, &ch->vbefore, NULL, 0);
            w->writes++;
        }
        return;
    }
    comp_ref *r = world__find(w, ch->node, ch->kind);
    if (!r) return;
    column *c = &w->cols[ch->kind];
    if (ch->field < 0) {
        value *cur = (value *)row_ptr(c, r->row);
        value_free(cur);
        *cur = value_copy(undo ? &ch->vbefore : &ch->vafter);
    } else {
        const field *f = &c->sch.fields[ch->field];
        memcpy(row_ptr(c, r->row) + f->offset, undo ? ch->before : ch->after, fsize(f->type));
    }
    bump(w, c, r->row);
}

bool world_undo(world *w) {
    if (!w->pos) return false;
    uint32_t commit = w->log[w->pos - 1].commit;
    while (w->pos && w->log[w->pos - 1].commit == commit) apply(w, &w->log[--w->pos], true);
    w->commit++;                          // the next write starts a new commit
    return true;
}

bool world_redo(world *w) {
    if (w->pos == w->nlog) return false;
    uint32_t commit = w->log[w->pos].commit;
    while (w->pos < w->nlog && w->log[w->pos].commit == commit) apply(w, &w->log[w->pos++], false);
    w->commit++;
    return true;
}

const char *world_undo_label(world *w) { return w->pos ? w->log[w->pos - 1].label : ""; }
const char *world_redo_label(world *w) { return w->pos < w->nlog ? w->log[w->pos].label : ""; }
bool world_changed(world *w) { return w->writes != 0; }
uint32_t world_writes(world *w) { return w->writes; }
int world_undo_depth(world *w) { return w->pos; }
void world_set_writes(world *w, uint32_t n) { w->writes = n; }

// ---- components as values --------------------------------------------------------------------------------

// a float as the shortest decimal that gives it back (0.1f is 0.1 on disk, not 0.10000000149011612)
static double world__short_float(float f) {
    char t[32];
    for (int p = 1; p <= 9; p++) {
        snprintf(t, sizeof t, "%.*g", p, (double)f);
        if ((float)strtod(t, NULL) == f) return strtod(t, NULL);
    }
    return f;
}

static value world__field_value(world *w, const field *f, const uint8_t *p) {
    switch (f->type) {
    case F_F32: { float v; memcpy(&v, p, 4); return value_num(world__short_float(v)); }
    case F_I32: { int32_t v; memcpy(&v, p, 4); return value_num(v); }
    case F_BOOL: return value_bool(*p != 0);
    case F_STR: case F_NODE: { uint32_t id; memcpy(&id, p, 4); return value_str(world_str(w, id)); }
    case F_F64: { double v; memcpy(&v, p, 8); return value_num(v); }
    case F_I64: { int64_t v; memcpy(&v, p, 8); return value_num((double)v); }
    case F_RGBA: {
        value l = value_list();
        for (int i = 0; i < (p[3] == 255 ? 3 : 4); i++) value_push(&l, value_num(p[i]));
        return l;
    }
    }
    return value_null();
}

static bool is_default(world *w, const field *f, const uint8_t *p) {
    uint8_t d[8] = { 0 };
    switch (f->type) {
    case F_F32: { float v = (float)f->def; memcpy(d, &v, 4); break; }
    case F_I32: { int32_t v = (int32_t)f->def; memcpy(d, &v, 4); break; }
    case F_BOOL: d[0] = f->def != 0; break;
    case F_STR: case F_NODE: { uint32_t id = world_intern(w, f->def_s); memcpy(d, &id, 4); break; }
    case F_RGBA: { uint32_t x = (uint32_t)f->def; d[0] = x >> 24; d[1] = x >> 16; d[2] = x >> 8; d[3] = x; break; }
    case F_F64: { double v = f->def; memcpy(d, &v, 8); break; }
    case F_I64: { int64_t v = (int64_t)f->def; memcpy(d, &v, 8); break; }
    }
    return !memcmp(d, p, fsize(f->type));
}

value world_to_value(world *w, node_h h, int kind) {
    comp_ref *r = world__find(w, h, kind);
    if (!r) return value_null();
    column *c = &w->cols[kind];
    const uint8_t *row = row_ptr(c, r->row);
    if (!c->typed) return value_copy((const value *)row);
    if (c->sch.whole) return world__field_value(w, &c->sch.fields[0], row + c->sch.fields[0].offset);
    value o = value_obj();                // the fields that aren't their default, in the schema's order
    for (int i = 0; i < c->sch.nfields; i++) {
        const field *f = &c->sch.fields[i];
        if (!is_default(w, f, row + f->offset)) value_set(&o, f->name, world__field_value(w, f, row + f->offset));
    }
    return o;
}

static bool set_field(world *w, const field *f, uint8_t *p, const value *v, char *err, int errcap, const char *kind) {
    switch (f->type) {
    case F_F32: if (v->kind != V_NUM) break; { float x = (float)v->n; memcpy(p, &x, 4); return true; }
    case F_I32: if (v->kind != V_NUM) break; { int32_t x = (int32_t)v->n; memcpy(p, &x, 4); return true; }
    case F_BOOL: if (v->kind != V_BOOL) break; *p = v->b; return true;
    case F_STR: case F_NODE: if (v->kind != V_STR) break; { uint32_t id = world_intern(w, v->s); memcpy(p, &id, 4); return true; }
    case F_F64: if (v->kind != V_NUM) break; { double x = v->n; memcpy(p, &x, 8); return true; }
    case F_I64: if (v->kind != V_NUM) break; { int64_t x = (int64_t)v->n; memcpy(p, &x, 8); return true; }
    case F_RGBA:
        if (v->kind == V_LIST && (v->count == 3 || v->count == 4)) {
            uint8_t c[4] = { 0, 0, 0, 255 };
            for (int i = 0; i < v->count; i++) {
                if (v->items[i].kind != V_NUM) goto bad;
                double x = v->items[i].n;
                c[i] = (uint8_t)(x < 0 ? 0 : x > 255 ? 255 : x + 0.5);
            }
            memcpy(p, c, 4);
            return true;
        }
        if (v->kind == V_STR && v->s[0] == '#') {
            unsigned x[4] = { 0, 0, 0, 255 };
            int n = sscanf(v->s + 1, "%2x%2x%2x%2x", &x[0], &x[1], &x[2], &x[3]);
            if (n >= 3) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)x[i]; return true; }
        }
        break;
    }
bad:
    if (err) SDL_snprintf(err, errcap, "%s.%s: a %s expected", kind, f->name,
                          f->type == F_BOOL ? "true or false" : f->type == F_STR ? "string" : f->type == F_RGBA ? "colour ([r, g, b] or \"#rrggbb\")" : "number");
    return false;
}

bool world_from_value(world *w, node_h h, int kind, const value *v, char *err, int errcap) {
    if (err && errcap) err[0] = 0;
    uint8_t *row = world_add(w, h, kind);
    if (!row) return false;
    column *c = &w->cols[kind];
    if (!c->typed) { value_free((value *)row); *(value *)row = value_copy(v); return true; }
    set_defaults(c, row, w);
    if (c->sch.whole) return set_field(w, &c->sch.fields[0], row + c->sch.fields[0].offset, v, err, errcap, c->name);
    if (v->kind != V_OBJ) {               // a lone value: the field called "value" (a text's string)
        for (int i = 0; i < c->sch.nfields; i++)
            if (!strcmp(c->sch.fields[i].name, "value")) return set_field(w, &c->sch.fields[i], row + c->sch.fields[i].offset, v, err, errcap, c->name);
        if (err) SDL_snprintf(err, errcap, "%s: an object expected", c->name);
        return false;
    }
    bool ok = true;
    for (int k = 0; k < v->count; k++) {
        int i = 0;
        while (i < c->sch.nfields && strcmp(c->sch.fields[i].name, v->keys[k])) i++;
        if (i == c->sch.nfields) {
            if (ok && err) SDL_snprintf(err, errcap, "%s.%s: no such field (kept out)", c->name, v->keys[k]);
            ok = false;
            continue;
        }
        if (!set_field(w, &c->sch.fields[i], row + c->sch.fields[i].offset, &v->items[k], ok ? err : NULL, errcap, c->name)) ok = false;
    }
    return ok;
}

// as world_from_value, but recorded like any write (undo, Stop): a typed kind's fields one by one through world_set
bool world_assign_value(world *w, node_h h, int kind, const value *v, char *err, int errcap) {
    if (err && errcap) err[0] = 0;
    if (!N(w, h) || kind < 0 || kind >= w->ncols || !v) return false;
    if (!world__find(w, h, kind)) world_attach(w, h, kind);
    column *c = &w->cols[kind];
    if (!c->typed) { world_set_value(w, h, kind, v); return true; }
    uint8_t *tmp = calloc(1, c->size);
    set_defaults(c, tmp, w);
    bool ok = true;
    if (c->sch.whole) ok = set_field(w, &c->sch.fields[0], tmp + c->sch.fields[0].offset, v, err, errcap, c->name);
    else if (v->kind != V_OBJ) {
        int i = 0;
        while (i < c->sch.nfields && strcmp(c->sch.fields[i].name, "value")) i++;
        ok = i < c->sch.nfields && set_field(w, &c->sch.fields[i], tmp + c->sch.fields[i].offset, v, err, errcap, c->name);
    } else for (int k = 0; k < v->count; k++) {
        int i = 0;
        while (i < c->sch.nfields && strcmp(c->sch.fields[i].name, v->keys[k])) i++;
        if (i == c->sch.nfields || !set_field(w, &c->sch.fields[i], tmp + c->sch.fields[i].offset, &v->items[k], ok ? err : NULL, errcap, c->name)) ok = false;
    }
    for (int f = 0; f < c->sch.nfields; f++) world_set(w, h, kind, f, tmp + c->sch.fields[f].offset);
    free(tmp);
    return ok;
}

// who hears every write (the timeline's journal: what came in from outside the ticks)
void world_set_observer(world *w, world_observer fn, void *ud) { w->obs = fn; w->obs_ud = ud; }

// ---- folders ---------------------------------------------------------------------------------------------

typedef struct world__names { char **v; int n, cap; } world__names;
static SDL_EnumerationResult SDLCALL world__collect(void *user, const char *dir, const char *name) {
    world__names *l = user;
    (void)dir;
    if (name[0] == '.') return SDL_ENUM_CONTINUE;
    if (l->n == l->cap) { l->cap = l->cap ? l->cap * 2 : 16; l->v = realloc(l->v, sizeof(char *) * l->cap); }
    l->v[l->n++] = SDL_strdup(name);
    return SDL_ENUM_CONTINUE;
}
static int world__by_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static void world__note(char *err, int errcap, const char *path, const char *what) {
    if (err && errcap && !err[0]) SDL_snprintf(err, errcap, "%s: %s", path, what);
    SDL_Log("world: %s: %s", path, what);
}

// the layout's rules: a node under /tmp is never saved, snapshotted, hashed nor restored; one under /entities (spawned
// while playing) is never saved, and its folder on disk is neither read nor touched
static uint32_t world__top(world *w, uint32_t i) {   // its ancestor just under the root (0: the root, or none)
    uint32_t root = world_root(w).idx;
    while (i && w->nodes[i].parent && w->nodes[i].parent != root) i = w->nodes[i].parent;
    return i && i != root && w->nodes[i].parent == root ? i : 0;
}
static bool world__under(world *w, uint32_t i, const char *top) {
    uint32_t t = world__top(w, i);
    return t && !strcmp(world_str(w, w->nodes[t].name), top);
}
bool world_kept(world *w, node_h h) { return !(world_alive(w, h) && (world__under(w, h.idx, "tmp") || world__under(w, h.idx, "entities"))); }
bool world_temporary(world *w, node_h h) { return world_alive(w, h) && world__under(w, h.idx, "tmp"); }

static bool load_dir(world *w, node_h node, const char *dir, char *err, int errcap) {
    world__names l = { 0 };
    bool ok = SDL_EnumerateDirectory(dir, world__collect, &l);
    if (!ok) world__note(err, errcap, dir, SDL_GetError());
    if (l.n) qsort(l.v, l.n, sizeof(char *), world__by_name);
    for (int i = 0; i < l.n; i++) {       // components first, then children: both by name
        char path[2048];
        SDL_snprintf(path, sizeof path, "%s/%s", dir, l.v[i]);
        size_t len = strlen(l.v[i]);
        if (len > 6 && !strcmp(l.v[i] + len - 6, ".json5")) {
            size_t size;
            char *text = SDL_LoadFile(path, &size);
            if (!text) { world__note(err, errcap, path, SDL_GetError()); ok = false; continue; }
            value v; char e[256];
            if (!value_parse(text, &v, e, sizeof e)) { world__note(err, errcap, path, e); ok = false; SDL_free(text); continue; }
            SDL_free(text);
            l.v[i][len - 6] = 0;
            int kind = world_kind(w, l.v[i], true);
            if (!world_from_value(w, node, kind, &v, e, sizeof e)) { world__note(err, errcap, path, e); ok = false; }
            comp_ref *r = world__find(w, node, kind);
            if (r) { block *b = row_block(&w->cols[kind], r->row); b->saved[r->row % BLOCK] = b->ver[r->row % BLOCK]; }
            value_free(&v);
        }
    }
    for (int i = 0; i < l.n; i++) {
        char path[2048];
        SDL_snprintf(path, sizeof path, "%s/%s", dir, l.v[i]);
        SDL_PathInfo info;
        if (node.idx == world_root(w).idx && (!strcmp(l.v[i], "entities") || !strcmp(l.v[i], "tmp"))) continue;   // (not the world's: never read)
        if (SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY)
            ok &= load_dir(w, world_child(w, node, l.v[i], true), path, err, errcap);
    }
    for (int i = 0; i < l.n; i++) SDL_free(l.v[i]);
    free(l.v);
    return ok;
}

bool world_load(world *w, const char *dir, char *err, int errcap) {
    if (err && errcap) err[0] = 0;
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(dir, &info) || info.type != SDL_PATHTYPE_DIRECTORY) { world__note(err, errcap, dir, "not a folder"); return false; }
    SDL_strlcpy(w->dir, dir, sizeof w->dir);
    size_t n = strlen(w->dir);
    while (n > 1 && (w->dir[n - 1] == '/' || w->dir[n - 1] == '\\')) w->dir[--n] = 0;
    bool ok = load_dir(w, world_root(w), w->dir, err, errcap);
    world_kinds_from_config(w);           // (config/kinds.json5: the game's own typed kinds, its components moved to them)
    w->writes = 0;
    w->npulled = 0; w->pull_base = false;   // (world_pull: what's on disk now is the start)
    return ok;
}

// ---- pulling: files changed on disk (another editor, a script, git) applied to the live world ----------------

typedef struct world__pull { world *w; bool force; char *what; int cap, n; } world__pull;
static struct pulled *world__pulled(world *w, const char *rel, bool make) {
    for (int i = 0; i < w->npulled; i++) if (!strcmp(w->pulled[i].rel, rel)) return &w->pulled[i];
    if (!make) return NULL;
    if (w->npulled == w->cappulled) { w->cappulled = w->cappulled ? w->cappulled * 2 : 64; w->pulled = realloc(w->pulled, sizeof *w->pulled * (size_t)w->cappulled); }
    struct pulled *p = &w->pulled[w->npulled++];
    memset(p, 0, sizeof *p);
    SDL_strlcpy(p->rel, rel, sizeof p->rel);
    return p;
}
static void world__said(world__pull *pl, const char *rel, const char *how) {
    pl->n++;
    if (!pl->what || pl->cap <= 0) return;
    size_t l = strlen(pl->what);
    if ((int)l < pl->cap - 1) SDL_snprintf(pl->what + l, (size_t)pl->cap - l, "%s%s %s", l ? "\n" : "", how, rel);
}
static void world__pull_file(world__pull *pl, const char *rel, const char *file) {
    world *w = pl->w;
    char node_path[600], kind_name[128];
    const char *slash = strrchr(rel, '/');
    SDL_snprintf(node_path, sizeof node_path, "/%.*s", slash ? (int)(slash - rel) : 0, rel);
    SDL_snprintf(kind_name, sizeof kind_name, "%s", slash ? slash + 1 : rel);
    kind_name[strlen(kind_name) - 6] = 0;   // (.json5 off)
    char *text = SDL_LoadFile(file, NULL), e[256];
    value v;
    if (!text) return;
    if (!value_parse(text, &v, e, sizeof e)) { SDL_Log("world: pull: %s: %s (kept as it was)", rel, e); SDL_free(text); return; }
    SDL_free(text);
    node_h h = world_root(w);             // (its node made if it's new: its folders)
    char seg[600];
    SDL_strlcpy(seg, node_path + 1, sizeof seg);
    for (char *t = seg, *nx; t && *t; t = nx) {
        nx = strchr(t, '/');
        if (nx) *nx++ = 0;
        h = world_child(w, h, t, true);
    }
    int kind = world_kind(w, kind_name, true);
    comp_ref *r = world__find(w, h, kind);
    if (r) {
        block *b = row_block(&w->cols[kind], r->row);
        value now = world_to_value(w, h, kind);
        bool same = value_equal(&now, &v);
        value_free(&now);
        if (same) { b->saved[r->row % BLOCK] = b->ver[r->row % BLOCK]; value_free(&v); return; }   // (as it is: a save of ours)
        if (!pl->force && b->saved[r->row % BLOCK] != b->ver[r->row % BLOCK]) {   // (edited here, unsaved: ours kept)
            SDL_Log("world: pull: %s changed on disk and here (unsaved): kept as it is here (Save writes it; Revert takes the disk's)", rel);
            value_free(&v);
            return;
        }
    }
    if (!world_from_value(w, h, kind, &v, e, sizeof e)) SDL_Log("world: pull: %s: %s", rel, e);
    r = world__find(w, h, kind);
    if (r) { block *b = row_block(&w->cols[kind], r->row); b->saved[r->row % BLOCK] = b->ver[r->row % BLOCK]; }
    w->writes++;
    world__said(pl, rel, r ? "~" : "+");
    value_free(&v);
}
static void world__pull_dir(world__pull *pl, const char *dir, const char *rel) {
    world__names l = { 0 };
    SDL_EnumerateDirectory(dir, world__collect, &l);
    if (l.n) qsort(l.v, l.n, sizeof(char *), world__by_name);
    for (int i = 0; i < l.n; i++) {
        char path[2048], r2[1024];
        SDL_snprintf(path, sizeof path, "%s/%s", dir, l.v[i]);
        SDL_snprintf(r2, sizeof r2, "%s%s%s", rel, *rel ? "/" : "", l.v[i]);
        SDL_PathInfo info;
        if (!SDL_GetPathInfo(path, &info)) continue;
        size_t len = strlen(l.v[i]);
        if (info.type == SDL_PATHTYPE_DIRECTORY) { if (!*rel && (!strcmp(l.v[i], "entities") || !strcmp(l.v[i], "tmp"))) continue; world__pull_dir(pl, path, r2); }
        else if (len > 6 && !strcmp(l.v[i] + len - 6, ".json5") && strlen(r2) < 500) {
            struct pulled *p = world__pulled(pl->w, r2, true);
            bool changed = pl->w->pull_base && p->mtime != info.modify_time;
            p->mtime = info.modify_time; p->seen = true;
            if (changed) world__pull_file(pl, r2, path);
        }
    }
    for (int i = 0; i < l.n; i++) SDL_free(l.v[i]);
    free(l.v);
}
int world_pull(world *w, bool force, char *what, int cap) {
    if (!w || !w->dir[0]) return 0;
    if (what && cap > 0) what[0] = 0;
    world__pull pl = { w, force, what, cap, 0 };
    for (int i = 0; i < w->npulled; i++) w->pulled[i].seen = false;
    world__pull_dir(&pl, w->dir, "");
    if (w->pull_base)                     // (gone from disk: its component too, if it's as it was saved)
        for (int i = 0; i < w->npulled; i++) {
            if (w->pulled[i].seen) continue;
            char np[600], kn[128];
            const char *rel = w->pulled[i].rel, *slash = strrchr(rel, '/');
            SDL_snprintf(np, sizeof np, "/%.*s", slash ? (int)(slash - rel) : 0, rel);
            SDL_snprintf(kn, sizeof kn, "%s", slash ? slash + 1 : rel);
            kn[strlen(kn) - 6] = 0;
            node_h h = world_at(w, np);
            int kind = world_kind(w, kn, false);
            comp_ref *r = h.idx && kind >= 0 ? world__find(w, h, kind) : NULL;
            if (r) {
                block *b = row_block(&w->cols[kind], r->row);
                if (force || b->saved[r->row % BLOCK] == b->ver[r->row % BLOCK]) { world_detach(w, h, kind); world__said(&pl, rel, "-"); }
            }
            w->pulled[i] = w->pulled[--w->npulled];
            i--;
        }
    w->pull_base = true;
    return pl.n;
}

// ---- path patterns: "/a/b", "/a/*" (its children), "/a/**" (all below it), "/**", * and ? in a name ----------------

static bool world__glob(const char *p, const char *pe, const char *s, const char *se) {   // * and ? within a name
    if (p == pe) return s == se;
    if (*p == '*') { for (;; s++) { if (world__glob(p + 1, pe, s, se)) return true; if (s == se) return false; } }
    return s < se && (*p == '?' || *p == *s) && world__glob(p + 1, pe, s + 1, se);
}
static bool world__match(const char *p, const char *s) {   // segment by segment; "**": none or more
    while (*p == '/') p++;
    while (*s == '/') s++;
    if (!*p) return !*s;
    const char *pe = p;
    while (*pe && *pe != '/') pe++;
    if (pe - p == 2 && p[0] == '*' && p[1] == '*') {
        if (world__match(pe, s)) return true;
        while (*s) { while (*s && *s != '/') s++; if (world__match(pe, s)) return true; while (*s == '/') s++; if (!*s) break; if (world__match(pe, s)) return true; }
        return false;
    }
    if (!*s) return false;
    const char *se = s;
    while (*se && *se != '/') se++;
    return world__glob(p, pe, s, se) && world__match(pe, se);
}
bool world_match(const char *pattern, const char *path) { return pattern && path && world__match(pattern, path); }
static void world__select(world *w, node_h h, const char *p, node_h *out, int max, int *n) {
    while (*p == '/') p++;
    if (!*p) { if (*n < max) out[*n] = h; ++*n; return; }
    const char *pe = p;
    while (*pe && *pe != '/') pe++;
    bool deep = pe - p == 2 && p[0] == '*' && p[1] == '*';
    if (deep) world__select(w, h, pe, out, max, n);   // (none: here)
    for (node_h c = world_first(w, h); c.idx; c = world_next(w, c)) {
        const char *name = world_name(w, c);
        if (deep) world__select(w, c, p, out, max, n);   // (one or more: on below)
        else if (world__glob(p, pe, name, name + strlen(name))) world__select(w, c, pe, out, max, n);
    }
}
int world_select(world *w, const char *pattern, node_h *out, int max) {
    int n = 0;
    if (w && pattern) world__select(w, world_root(w), pattern, out, max, &n);
    return out ? (n < max ? n : max) : n;
}

// ---- subtrees as values: saved, mounted anywhere, diffed, patched --------------------------------------------------
// a node: { c: { <kind>: its value... }, n: { <child>: a node... } } (parts empty: left out); /tmp never in one

value world_save_subtree(world *w, node_h h) {
    value v = value_obj();
    if (!world_alive(w, h) || world__under(w, h.idx, "tmp")) return v;
    wnode *n = N(w, h);
    if (n->ncomp) {
        value c = value_obj();
        int order[256], k = 0;            // (by kind name: the same value for the same subtree)
        for (int i = 0; i < n->ncomp && k < 256; i++) order[k++] = i;
        for (int a = 1; a < k; a++) for (int b = a; b > 0 && strcmp(w->cols[n->comps[order[b - 1]].kind].name, w->cols[n->comps[order[b]].kind].name) > 0; b--) { int t = order[b]; order[b] = order[b - 1]; order[b - 1] = t; }
        for (int i = 0; i < k; i++) { int kind = n->comps[order[i]].kind; value_set(&c, w->cols[kind].name, world_to_value(w, h, kind)); }
        value_set(&v, "c", c);
    }
    value kids = value_obj();
    for (node_h c = world_first(w, h); c.idx; c = world_next(w, c)) if (!world__under(w, c.idx, "tmp")) value_set(&kids, world_name(w, c), world_save_subtree(w, c));
    if (kids.count) value_set(&v, "n", kids); else value_free(&kids);
    return v;
}

static node_h world__make(world *w, const char *path) {   // (its missing nodes made: mkdir -p)
    node_h h = world_root(w);
    char seg[1024];
    SDL_strlcpy(seg, path ? path : "", sizeof seg);
    for (char *t = seg, *nx; t && *t; t = nx) {
        while (*t == '/') t++;
        if (!*t) break;
        nx = strchr(t, '/');
        if (nx) *nx++ = 0;
        h = world_child(w, h, t, true);
    }
    return h;
}
static bool world__load_node(world *w, node_h h, const value *v, char *err, int errcap) {
    bool ok = true;
    const value *c = value_get(v, "c"), *kids = value_get(v, "n");
    for (int i = 0; c && c->kind == V_OBJ && i < c->count; i++) {
        int kind = world_kind(w, c->keys[i], true);
        char e[256];
        world_attach(w, h, kind);         // (recorded: undo takes it back)
        if (w->cols[kind].typed) { if (!world_from_value(w, h, kind, &c->items[i], e, sizeof e)) { if (ok && err) SDL_snprintf(err, errcap, "%s: %s", c->keys[i], e); ok = false; } }
        else world_set_value(w, h, kind, &c->items[i]);
    }
    for (int i = 0; kids && kids->kind == V_OBJ && i < kids->count; i++)
        ok &= world__load_node(w, world_child(w, h, kids->keys[i], true), &kids->items[i], err, errcap);
    return ok;
}
bool world_load_at(world *w, const char *path, const value *v, char *err, int errcap) {
    if (err && errcap) err[0] = 0;
    if (!w || !v || v->kind != V_OBJ) { if (err) SDL_snprintf(err, errcap, "not a subtree"); return false; }
    return world__load_node(w, world__make(w, path), v, err, errcap);
}

// a diff: a list of { op: "set", path, kind, value } (a component as it is in b), { op: "unset", path, kind },
// { op: "add", path } (a node with nothing), { op: "remove", path } (a node and what's below): b = a patched with it
static void world__diff(const value *a, const value *b, const char *path, value *ops) {
    const value *ca = a ? value_get(a, "c") : NULL, *cb = b ? value_get(b, "c") : NULL;
    const value *na = a ? value_get(a, "n") : NULL, *nb = b ? value_get(b, "n") : NULL;
    if (!a && b && !(cb && cb->count)) { value op = value_obj(); value_set(&op, "op", value_str("add")); value_set(&op, "path", value_str(path)); value_push(ops, op); }
    for (int i = 0; cb && cb->kind == V_OBJ && i < cb->count; i++) {
        const value *was = ca ? value_get(ca, cb->keys[i]) : NULL;
        if (was && value_equal(was, &cb->items[i])) continue;
        value op = value_obj();
        value_set(&op, "op", value_str("set")); value_set(&op, "path", value_str(path)); value_set(&op, "kind", value_str(cb->keys[i]));
        value_set(&op, "value", value_copy(&cb->items[i]));
        value_push(ops, op);
    }
    for (int i = 0; ca && ca->kind == V_OBJ && i < ca->count; i++)
        if (!cb || !value_get(cb, ca->keys[i])) {
            value op = value_obj();
            value_set(&op, "op", value_str("unset")); value_set(&op, "path", value_str(path)); value_set(&op, "kind", value_str(ca->keys[i]));
            value_push(ops, op);
        }
    for (int i = 0; nb && nb->kind == V_OBJ && i < nb->count; i++) {
        char sub[1024];
        SDL_snprintf(sub, sizeof sub, "%s/%s", strcmp(path, "/") ? path : "", nb->keys[i]);
        world__diff(na ? value_get(na, nb->keys[i]) : NULL, &nb->items[i], sub, ops);
    }
    for (int i = 0; na && na->kind == V_OBJ && i < na->count; i++)
        if (!nb || !value_get(nb, na->keys[i])) {
            char sub[1024];
            SDL_snprintf(sub, sizeof sub, "%s/%s", strcmp(path, "/") ? path : "", na->keys[i]);
            value op = value_obj();
            value_set(&op, "op", value_str("remove")); value_set(&op, "path", value_str(sub));
            value_push(ops, op);
        }
}
value world_diff(const value *a, const value *b) {
    value ops = value_list();
    world__diff(a, b, "/", &ops);
    return ops;
}
bool world_patch(world *w, const char *mount, const value *ops, char *err, int errcap) {
    if (err && errcap) err[0] = 0;
    if (!w || !ops || ops->kind != V_LIST) { if (err) SDL_snprintf(err, errcap, "not a list of changes"); return false; }
    bool ok = true;
    for (int i = 0; i < ops->count; i++) {
        const value *o = &ops->items[i];
        const value *op = value_get(o, "op"), *path = value_get(o, "path"), *kind = value_get(o, "kind"), *v = value_get(o, "value");
        if (!op || op->kind != V_STR || !path || path->kind != V_STR) { if (ok && err) SDL_snprintf(err, errcap, "change %d: no op or path", i + 1); ok = false; continue; }
        char full[1400];
        SDL_snprintf(full, sizeof full, "%s%s", mount && strcmp(mount, "/") ? mount : "", strcmp(path->s, "/") ? path->s : (mount && *mount ? "" : "/"));
        if (!full[0]) SDL_strlcpy(full, "/", sizeof full);
        if (!strcmp(op->s, "remove")) { node_h h = world_at(w, full); if (h.idx && h.idx != world_root(w).idx) world_remove(w, h); continue; }
        node_h h = world_spawn(w, full);   // (recorded: undo, Stop take it back)
        if (!strcmp(op->s, "add")) continue;
        if (!kind || kind->kind != V_STR) { if (ok && err) SDL_snprintf(err, errcap, "change %d: no kind", i + 1); ok = false; continue; }
        int k = world_kind(w, kind->s, true);
        if (!strcmp(op->s, "unset")) { world_detach(w, h, k); continue; }
        if (strcmp(op->s, "set") || !v) { if (ok && err) SDL_snprintf(err, errcap, "change %d: %s?", i + 1, op->s); ok = false; continue; }
        char e[256];
        if (!world_assign_value(w, h, k, v, e, sizeof e)) { if (ok && err) SDL_snprintf(err, errcap, "%s %s: %s", full, kind->s, e); ok = false; }
    }
    return ok;
}

// classes: /classes/<name>'s components, the defaults of a node of that class. A component there described as a member
// ({ type: "number", value: 1.5, min: 0.2, max: 5 }) gives its value
static const value *world__member_value(const value *v) {
    const value *t = v && v->kind == V_OBJ ? value_get(v, "type") : NULL, *d = t ? value_get(v, "value") : NULL;
    return t && t->kind == V_STR && d ? d : v;
}
int world_class_fill(world *w, node_h h, const char *cls) {
    if (!world_alive(w, h) || !cls || !*cls) return 0;
    char path[300];
    SDL_snprintf(path, sizeof path, "/classes/%s", cls);
    node_h c = world_at(w, path);
    if (!c.idx) return 0;
    int n = 0;
    wnode *cn = N(w, c);
    for (int i = 0; i < cn->ncomp; i++) {
        int kind = cn->comps[i].kind;
        if (world__find(w, h, kind)) continue;   // (the node's own: kept)
        value v = world_to_value(w, c, kind);
        const value *d = world__member_value(&v);
        char e[200];
        world_attach(w, h, kind);
        if (w->cols[kind].typed) world_from_value(w, h, kind, d, e, sizeof e);
        else world_set_value(w, h, kind, d);
        value_free(&v);
        cn = N(w, c);                     // (the nodes may have moved)
        n++;
    }
    int kc = world_kind(w, "class", true);   // (its class, kept: the inspector's widgets, a class's edits upgrade it)
    if (!world__find(w, h, kc)) { value nm = value_str(cls); world_attach(w, h, kc); world_set_value(w, h, kc, &nm); value_free(&nm); }
    return n;
}

const char *world_dir(world *w) { return w->dir; }
void world_set_dir(world *w, const char *dir) { SDL_strlcpy(w->dir, dir ? dir : "", sizeof w->dir); }

static int world__save_node(world *w, node_h h, const char *dir, bool all) {
    if (world__under(w, h.idx, "tmp") || world__under(w, h.idx, "entities")) return 0;   // (never saved)
    wnode *n = N(w, h);
    int written = 0;
    char path[2048], rel[1024];
    world_path(w, h, rel, sizeof rel);
    SDL_snprintf(path, sizeof path, "%s%s", dir, strcmp(rel, "/") ? rel : "");
    if (all && !n->ncomp && !SDL_CreateDirectory(path)) { SDL_Log("world: %s: %s", path, SDL_GetError()); return -1; }   // a node with nothing in it is still a folder
    for (int i = 0; i < n->ncomp; i++) {
        column *c = &w->cols[n->comps[i].kind];
        uint32_t row = n->comps[i].row;
        block *b = row_block(c, row);
        if (!all && b->saved[row % BLOCK] == b->ver[row % BLOCK]) continue;
        if (!SDL_CreateDirectory(path)) { SDL_Log("world: %s: %s", path, SDL_GetError()); return -1; }
        char file[2100];
        SDL_snprintf(file, sizeof file, "%s/%s.json5", path, c->name);
        value v = world_to_value(w, h, n->comps[i].kind);
        size_t had = 0;
        void *old = SDL_LoadFile(file, &had);   // (what's there: its comments and layout kept, only changed values rewritten)
        char *text = old ? value_patch(old, &v) : NULL;
        if (!text) text = value_write(&v);
        value_free(&v);
        size_t len = text ? strlen(text) : 0;
        bool same = old && text && had == len && !memcmp(old, text, len);   // (the same bytes there already: left alone)
        SDL_free(old);
        bool ok = text && (same || SDL_SaveFile(file, text, len));
        free(text);
        if (!ok) { SDL_Log("world: %s: %s", file, SDL_GetError()); return -1; }
        b->saved[row % BLOCK] = b->ver[row % BLOCK];
        written += !same;
    }
    for (uint32_t c = n->first; c; c = w->nodes[c].next) {
        int k = world__save_node(w, world__H(w, c), dir, all);
        if (k < 0) return -1;
        written += k;
    }
    return written;
}

int world_save(world *w, const char *dir, bool all) {
    if (!dir || !*dir) dir = w->dir;
    if (!*dir) return -1;
    int n = world__save_node(w, world_root(w), dir, all);
    for (int i = 0; n >= 0 && i < w->ngone; i++) {   // removed components and nodes: their files go (unless back since)
        struct gone *g = &w->gone[i];
        node_h now = world_at(w, g->path);
        char file[2200];
        SDL_PathInfo info;
        if (g->folder) {
            if (now.idx) continue;
            SDL_snprintf(file, sizeof file, "%s%s", dir, g->path);
            if (SDL_GetPathInfo(file, &info) && SDL_RemovePath(file)) n++;    // (only when empty: its files went first)
            continue;
        }
        int k = world_kind(w, g->kind, false);
        if (now.idx && k >= 0 && world__find(w, now, k)) continue;
        SDL_snprintf(file, sizeof file, "%s%s/%s.json5", dir, strcmp(g->path, "/") ? g->path : "", g->kind);
        if (SDL_GetPathInfo(file, &info)) { if (SDL_RemovePath(file)) n++; else SDL_Log("world: %s: %s", file, SDL_GetError()); }
    }
    if (n >= 0) w->ngone = 0;
    if (n >= 0) w->writes = 0;
    return n;
}

// ---- snapshots and hashes --------------------------------------------------------------------------------

// a row's copy, shared by the snapshots it didn't change between (DESIGN §78: incremental snapshots): kept while
// any of them is
typedef struct snap_data { int refs; uint32_t ver; uint8_t *row; value v; size_t bytes; } snap_data;
typedef struct snap_comp { uint32_t node; int kind; snap_data *d; } snap_comp;
struct world_snap { snap_comp *c; int n; size_t bytes; uint32_t nnodes; uint8_t *alive; uint32_t epoch; };

world_snap *world_snapshot(world *w) { return world_snapshot_since(w, NULL); }
world_snap *world_snapshot_since(world *w, const world_snap *prev) {
    world_snap *s = calloc(1, sizeof *s);
    s->epoch = w->schema_epoch;
    if (prev && prev->epoch != w->schema_epoch) prev = NULL;   // (a kind's fields changed since: nothing shared)
    int total = 0, k = 0;
    for (uint32_t i = 1; i < w->nnodes; i++) if (w->nodes[i].alive) total += w->nodes[i].ncomp;
    s->c = calloc(total ? total : 1, sizeof *s->c);
    s->nnodes = w->nnodes;
    s->alive = malloc(w->nnodes);
    for (uint32_t i = 0; i < w->nnodes; i++) s->alive[i] = w->nodes[i].alive;
    s->bytes += w->nnodes;
    for (uint32_t i = 1; i < w->nnodes; i++) {
        wnode *n = &w->nodes[i];
        if (!n->alive || world__under(w, i, "tmp")) continue;   // (/tmp: not in snapshots)
        while (prev && k < prev->n && prev->c[k].node < i) k++;   // (the previous one's rows of this node)
        int first = k, last = k;
        while (prev && last < prev->n && prev->c[last].node == i) last++;
        for (int j = 0; j < n->ncomp; j++) {
            column *c = &w->cols[n->comps[j].kind];
            uint32_t row = n->comps[j].row, ver = row_block(c, row)->ver[row % BLOCK];
            snap_comp *sc = &s->c[s->n++];
            sc->node = i; sc->kind = n->comps[j].kind;
            for (int m = first; m < last && !sc->d; m++)   // (unchanged since: its copy shared)
                if (prev->c[m].kind == sc->kind && prev->c[m].d->ver == ver) { sc->d = prev->c[m].d; sc->d->refs++; }
            if (sc->d) { s->bytes += sizeof *sc; continue; }
            snap_data *d = sc->d = calloc(1, sizeof *d);
            d->refs = 1; d->ver = ver;
            const uint8_t *p = row_ptr(c, row);
            if (c->typed) { d->row = malloc(c->size); memcpy(d->row, p, c->size); d->bytes = c->size; }
            else { d->v = value_copy((const value *)p); d->bytes = sizeof(value) + 32; }
            s->bytes += sizeof *sc + sizeof *d + d->bytes;
        }
        k = last;
    }
    return s;
}

void world_restore(world *w, const world_snap *s) {
    // the node tree first: nodes made since go (children first), nodes gone since come back (parents first)
    for (uint32_t i = w->nnodes - 1; i > 1; i--)   // (/tmp's nodes left as they are)
        if (w->nodes[i].alive && (i >= s->nnodes || !s->alive[i]) && !world__under(w, i, "tmp")) world_remove(w, world__H(w, i));
    for (uint32_t i = 2; i < s->nnodes; i++)
        if (s->alive[i] && !w->nodes[i].alive) {
            revive_node(w, i);
            bool fresh;
            record(w, world__H(w, i), -1, CH_NODE_NEW, &fresh);
        }
    int k = 0;
    for (uint32_t i = 1; i < w->nnodes && i < s->nnodes; i++) {
        if (!w->nodes[i].alive || world__under(w, i, "tmp")) { while (k < s->n && s->c[k].node == i) k++; continue; }
        node_h h = world__H(w, i);
        int first = k;
        while (k < s->n && s->c[k].node == i) k++;
        for (int j = 0; j < w->nodes[i].ncomp; j++) {   // components the snapshot hasn't: gone
            int kind = w->nodes[i].comps[j].kind;
            bool had = false;
            for (int m = first; m < k; m++) if (s->c[m].kind == kind) had = true;
            if (!had) { world_detach(w, h, kind); j--; }
        }
        for (int m = first; m < k; m++) {
            const snap_comp *sc = &s->c[m];
            column *c = &w->cols[sc->kind];
            if (c->epoch > s->epoch) continue;   // (its fields changed since: that row isn't of these fields)
            if (!world__find(w, h, sc->kind)) world_attach(w, h, sc->kind);
            if (c->typed) for (int f = 0; f < c->sch.nfields; f++) world_set(w, h, sc->kind, f, sc->d->row + c->sch.fields[f].offset);
            else world_set_value(w, h, sc->kind, &sc->d->v);
        }
    }
}

void world_snap_free(world_snap *s) {
    if (!s) return;
    for (int i = 0; i < s->n; i++) {
        snap_data *d = s->c[i].d;
        if (d && --d->refs == 0) { free(d->row); value_free(&d->v); free(d); }
    }
    free(s->c);
    free(s->alive);
    free(s);
}
size_t world_snap_bytes(const world_snap *s) { return s ? s->bytes : 0; }

static uint64_t world__fnv(uint64_t h, const void *data, size_t n) {
    const uint8_t *p = data;
    while (n--) h = (h ^ *p++) * 1099511628211ull;
    return h;
}
uint64_t world_hash(world *w) {
    uint64_t h = 14695981039346656037ull;
    char path[1024];
    for (uint32_t i = 1; i < w->nnodes; i++) {
        if (!w->nodes[i].alive || world__under(w, i, "tmp")) continue;   // (/tmp: not the game's state)
        node_h nh = world__H(w, i);
        int len = world_path(w, nh, path, sizeof path);
        h = world__fnv(h, path, (size_t)len + 1);
        for (int k = 0; k < w->ncols; k++) {
            comp_ref *r = world__find(w, nh, k);
            if (!r) continue;
            column *c = &w->cols[k];
            h = world__fnv(h, c->name, strlen(c->name) + 1);
            const uint8_t *p = row_ptr(c, r->row);
            if (!c->typed) {
                char *text = value_write((const value *)p);
                if (text) h = world__fnv(h, text, strlen(text));
                free(text);
                continue;
            }
            for (int f = 0; f < c->sch.nfields; f++) {
                const field *fd = &c->sch.fields[f];
                if (fd->type == F_STR) { uint32_t id; memcpy(&id, p + fd->offset, 4); const char *t = world_str(w, id); h = world__fnv(h, t, strlen(t) + 1); }
                else h = world__fnv(h, p + fd->offset, fsize(fd->type));
            }
        }
    }
    return h;
}

// ---- life ------------------------------------------------------------------------------------------------

world *world_new(void) {
    world *w = calloc(1, sizeof *w);
    w->strs = malloc(sizeof(char *) * 256); w->capstrs = 256;
    w->strs[0] = calloc(1, 1); w->nstrs = 1;
    w->nnodes = 1; w->capnodes = 256;     // nodes[0]: "none"
    w->nodes = calloc(w->capnodes, sizeof(wnode));
    new_node(w, 0, "");                   // the root
    w->commit = 1;
    static SDL_AtomicInt shapes;             // (each world's shape starts apart: caches keyed by a world and its shape, as
                 //  rp_query's, can't take a new world at a freed one's address for it)
    w->shape = (uint32_t)(SDL_AddAtomicInt(&shapes, 0x1000000) + 0x1000000);
    components_register(w);
    return w;
}

void world_free(world *w) {
    if (!w) return;
    free(w->pulled);
    for (int k = 0; k < w->ncols; k++) {
        column *c = &w->cols[k];
        for (int i = 0; i < c->sch.nfields && c->typed; i++) { SDL_free((char *)c->owned[i].name); SDL_free((char *)c->owned[i].def_s); SDL_free((char *)c->owned[i].options); }
        if (!c->typed)
            for (uint32_t r = 0; r < c->rows; r++) value_free((value *)row_ptr(c, r));
        for (int b = 0; b < c->nblocks; b++) { free(c->blocks[b]->data); free(c->blocks[b]); }
        free(c->blocks);
    }
    free(w->cols);
    for (uint32_t i = 0; i < w->nnodes; i++) free(w->nodes[i].comps);
    free(w->nodes);
    for (uint32_t i = 0; i < w->nstrs; i++) free(w->strs[i]);
    free(w->strs); free(w->table);
    for (int i = 0; i < w->nlog; i++) { value_free(&w->log[i].vbefore); value_free(&w->log[i].vafter); }
    free(w->log);
    free(w->mtab);
    free(w->gone);
    free(w);
}
