// world.c: the world (see world.h)
#include "world.h"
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
    char dir[1024];
    // merging: the change a (node, kind, field) has in the current commit, so a field written every frame of
    // a play session is one change, not one a frame. Slots tagged with the commit and the epoch (bumped by
    // every attach and detach: a write after one is a change of its own, so redo replays them in order).
    struct mslot { uint32_t idx, gen, commit, epoch; int kind, field, at; } *mtab;
    int mcap, mused;
    // components and nodes removed since the last save: their files (and emptied folders) go then
    struct gone { char path[512]; char kind[64]; bool folder; } *gone;
    int ngone, capgone;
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

int world_register(world *w, const schema *s) {
    int k = world_kind(w, s->name, true);
    column *c = &w->cols[k];
    c->sch = *s;
    SDL_strlcpy(c->name, s->name, sizeof c->name);
    c->sch.name = c->name;
    c->typed = true;
    c->size = s->size;
    return k;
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

static int fsize(field_type t) { return t == F_BOOL ? 1 : 4; }

// ---- nodes -----------------------------------------------------------------------------------------------

static wnode *N(world *w, node_h h) {
    return h.idx && h.idx < w->nnodes && w->nodes[h.idx].alive && w->nodes[h.idx].gen == h.gen ? &w->nodes[h.idx] : NULL;
}
static node_h world__H(world *w, uint32_t idx) { return idx ? (node_h){ idx, w->nodes[idx].gen } : NODE_NONE; }

// a node among its parent's children, in index order: nodes are never reused, so that is the order they were
// made in, and one brought back (undo, a snapshot) goes back to its place
static void link_child(world *w, uint32_t i) {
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
        case F_STR: { uint32_t id = world_intern(w, f->def_s); memcpy(p, &id, 4); break; }
        case F_RGBA: { uint32_t x = (uint32_t)f->def; p[0] = x >> 24; p[1] = x >> 16; p[2] = x >> 8; p[3] = x; break; }
        }
    }
}

void *world_add(world *w, node_h h, int kind) {
    wnode *n = N(w, h);
    if (!n || kind < 0 || kind >= w->ncols) return NULL;
    comp_ref *had = world__find(w, h, kind);
    column *c = &w->cols[kind];
    if (had) return row_ptr(c, had->row);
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
    case F_STR: { uint32_t id; memcpy(&id, p, 4); return value_str(world_str(w, id)); }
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
    case F_STR: { uint32_t id = world_intern(w, f->def_s); memcpy(d, &id, 4); break; }
    case F_RGBA: { uint32_t x = (uint32_t)f->def; d[0] = x >> 24; d[1] = x >> 16; d[2] = x >> 8; d[3] = x; break; }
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
    case F_STR: if (v->kind != V_STR) break; { uint32_t id = world_intern(w, v->s); memcpy(p, &id, 4); return true; }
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
    w->writes = 0;
    return ok;
}

const char *world_dir(world *w) { return w->dir; }
void world_set_dir(world *w, const char *dir) { SDL_strlcpy(w->dir, dir ? dir : "", sizeof w->dir); }

static int world__save_node(world *w, node_h h, const char *dir, bool all) {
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
        char *text = value_write(&v);
        value_free(&v);
        size_t len = text ? strlen(text) : 0, had = 0;
        void *old = all ? NULL : SDL_LoadFile(file, &had);   // the same bytes there already (undone, or played and stopped): left alone
        bool same = old && text && had == len && !memcmp(old, text, len);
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

typedef struct snap_comp { uint32_t node; int kind; uint8_t *row; value v; } snap_comp;
struct world_snap { snap_comp *c; int n; size_t bytes; uint32_t nnodes; uint8_t *alive; };

world_snap *world_snapshot(world *w) {
    world_snap *s = calloc(1, sizeof *s);
    int total = 0;
    for (uint32_t i = 1; i < w->nnodes; i++) if (w->nodes[i].alive) total += w->nodes[i].ncomp;
    s->c = calloc(total ? total : 1, sizeof *s->c);
    s->nnodes = w->nnodes;
    s->alive = malloc(w->nnodes);
    for (uint32_t i = 0; i < w->nnodes; i++) s->alive[i] = w->nodes[i].alive;
    s->bytes += w->nnodes;
    for (uint32_t i = 1; i < w->nnodes; i++) {
        wnode *n = &w->nodes[i];
        if (!n->alive) continue;
        for (int j = 0; j < n->ncomp; j++) {
            column *c = &w->cols[n->comps[j].kind];
            snap_comp *sc = &s->c[s->n++];
            sc->node = i; sc->kind = n->comps[j].kind;
            const uint8_t *p = row_ptr(c, n->comps[j].row);
            if (c->typed) { sc->row = malloc(c->size); memcpy(sc->row, p, c->size); s->bytes += c->size; }
            else { sc->v = value_copy((const value *)p); s->bytes += sizeof(value) + 32; }
            s->bytes += sizeof *sc;
        }
    }
    return s;
}

void world_restore(world *w, const world_snap *s) {
    // the node tree first: nodes made since go (children first), nodes gone since come back (parents first)
    for (uint32_t i = w->nnodes - 1; i > 1; i--)
        if (w->nodes[i].alive && (i >= s->nnodes || !s->alive[i])) world_remove(w, world__H(w, i));
    for (uint32_t i = 2; i < s->nnodes; i++)
        if (s->alive[i] && !w->nodes[i].alive) {
            revive_node(w, i);
            bool fresh;
            record(w, world__H(w, i), -1, CH_NODE_NEW, &fresh);
        }
    int k = 0;
    for (uint32_t i = 1; i < w->nnodes && i < s->nnodes; i++) {
        if (!w->nodes[i].alive) { while (k < s->n && s->c[k].node == i) k++; continue; }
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
            if (!world__find(w, h, sc->kind)) world_attach(w, h, sc->kind);
            if (c->typed) for (int f = 0; f < c->sch.nfields; f++) world_set(w, h, sc->kind, f, sc->row + c->sch.fields[f].offset);
            else world_set_value(w, h, sc->kind, &sc->v);
        }
    }
}

void world_snap_free(world_snap *s) {
    if (!s) return;
    for (int i = 0; i < s->n; i++) { free(s->c[i].row); value_free(&s->c[i].v); }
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
        if (!w->nodes[i].alive) continue;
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
    components_register(w);
    return w;
}

void world_free(world *w) {
    if (!w) return;
    for (int k = 0; k < w->ncols; k++) {
        column *c = &w->cols[k];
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
