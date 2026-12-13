// code.c: a world's systems, compiled by C² (see code.h), and the rp_* functions they call (editor/engine/c2/replay.c2).
#include "code.h"
#include "audio.h"
#include "tilemap.h"
#include "debug.h"
#include "components.h"
#include "draw3d.h"
#include "meshes.h"
#include "3rd/c2/c2.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct rp_world rp_world;
typedef struct rp_node rp_node;

typedef struct sysrec {
    code_system info;
    C2 *c2;
    const char *(*requires)(void);
    void (*run)(rp_world *, rp_node *, double);
    void (*tick)(rp_world *, double);
    void (*on_key)(rp_world *, const char *, bool, int);
    void (*on_event)(rp_world *, const char *, const char *);
    int req[16], nreq;                    // requires' component kinds
    SDL_Time mtime;
    bool seen;
    int rank;                             // its place in /systems' order (big: not listed)
    bool pending;                         // (lazy) changed, not compiled yet
    bool built_ok;                        // (compile_build's: compile_finish reads it)
    bool queued;                          // (code_poll: to compile)
    char lastfail[256];                   // the last failed call's message (logged once)
} sysrec;

struct code {
    world *w;
    sysrec *s;
    int n, cap;
    double time;
    bool quiet;
    char saves[1024];                     // (code_saves: a folder for the saves in place of the player's)
    Uint64 scanned;                       // when the folder was last looked at (ms)
    char dir[1024];                       // <world>/systems
    char lib[1024];                       // <world>/lib: modules the systems share (#import "space")
    SDL_Time libtime;                     // the newest of lib's files: newer, and every system compiles again
    char inc[2][1024];                    // where #import "replay" and the runtime are: editor/engine/c2, editor/engine/3rd/c2
    struct { char *name, *data; } *ev;    // events emitted (rp_emit), given to the systems' on_event when the
    int nev, capev, evhead;               //  system that emitted them returns
    sysrec repl;                          // the console's: a C² of its own, a program a line
    struct { char path[600]; SDL_Time mtime; tmap m; bool ok; } *maps;   // tile maps systems read (rp_tile...)
    int nmaps;
    bool lazy;                            // the editor's: systems compiled when needed (code_compile), not when found
};

// ---- the call in progress: what the rp_* functions work on ---------------------------------------------

typedef struct view { void *mem, *orig; const c2type *t; node_h n; char comp[64]; } view;
static struct {
    code *c;
    sysrec *r;
    char **strs;                          // strings handed to the system: valid until its call returns
    int nstrs, capstrs;
    view views[64];
    int nviews;
} X;

static world *code__W(void) { return X.c ? X.c->w : NULL; }

static rp_node *code__P(node_h h) { return h.idx ? (rp_node *)(uintptr_t)(((uint64_t)h.gen << 32) | h.idx) : NULL; }
static node_h code__H(const rp_node *p) {
    uint64_t x = (uint64_t)(uintptr_t)p;
    node_h h = { (uint32_t)x, (uint32_t)(x >> 32) };
    return code__W() && world_alive(code__W(), h) ? h : NODE_NONE;
}

static const char *keep(const char *s) {
    if (X.nstrs == X.capstrs) { X.capstrs = X.capstrs ? X.capstrs * 2 : 64; X.strs = realloc(X.strs, sizeof(char *) * X.capstrs); }
    return X.strs[X.nstrs++] = SDL_strdup(s ? s : "");
}
static void strings_free(void) { for (int i = 0; i < X.nstrs; i++) SDL_free(X.strs[i]); X.nstrs = 0; }

// a call that failed: its default is returned, the log says why (once, until a different one)
static void code__fail(const char *fmt, ...) {
    char msg[256];
    va_list ap;
    va_start(ap, fmt);
    SDL_vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    if (X.r && !strcmp(X.r->lastfail, msg)) return;
    if (X.r) SDL_strlcpy(X.r->lastfail, msg, sizeof X.r->lastfail);
    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "system %s: %s", X.r ? X.r->info.name : "?", msg);
}

// ---- paths: "transform.y", "held.w", "rules.arena.h", "color[0]", "text[0]" ----------------------------

// the next part of a path: 1 a key (".name" or the first name), 2 an index ("[3]"), 0 the end, -1 malformed
static int next_part(const char **r, char *key, int cap, int *index) {
    const char *p = *r;
    if (!*p) return 0;
    if (*p == '[') {
        char *end;
        long i = strtol(p + 1, &end, 10);
        if (end == p + 1 || *end != ']' || i < 0 || i > 65535) return -1;
        *index = (int)i;
        *r = end + 1;
        return 2;
    }
    if (*p == '.') p++;
    int n = 0;
    while (*p && *p != '.' && *p != '[') { if (n < cap - 1) key[n++] = *p; p++; }
    key[n] = 0;
    *r = p;
    return n ? 1 : -1;
}

static value code__field_value(world *w, const field *f, const uint8_t *p) {
    switch (f->type) {
    case F_F32: { float v; memcpy(&v, p, 4); return value_num(v); }
    case F_I32: { int32_t v; memcpy(&v, p, 4); return value_num(v); }
    case F_BOOL: return value_bool(*p != 0);
    case F_STR: { uint32_t id; memcpy(&id, p, 4); return value_str(world_str(w, id)); }
    case F_RGBA: { value l = value_list(); for (int i = 0; i < 4; i++) value_push(&l, value_num(p[i])); return l; }
    }
    return value_null();
}

// where a path leads in a typed component: a field (*fi), and a colour's channel (*ch, -1: the whole field)
static bool typed_target(const schema *s, const char *rest, int *fi, int *ch) {
    char key[64];
    int idx, t;
    *fi = -1; *ch = -1;
    if (!*rest) { if (!s->whole) return false; *fi = 0; return true; }
    t = next_part(&rest, key, sizeof key, &idx);
    if (t == 1) { for (int i = 0; i < s->nfields; i++) if (!strcmp(s->fields[i].name, key)) *fi = i; }
    else if (t == 2) {
        if (s->whole && s->fields[0].type == F_RGBA) { *fi = 0; *ch = idx; }   // a colour's [i]: its channel
        else if (idx < s->nfields) *fi = idx;
    }
    if (*fi < 0) return false;
    if (*ch < 0 && *rest) {               // a colour field's channel: "tint[2]"
        if (s->fields[*fi].type != F_RGBA || next_part(&rest, key, sizeof key, &idx) != 2) return false;
        *ch = idx;
    }
    return !*rest && *ch < 4;
}

// the component a path names, and the rest of it; -1: none such (or not on the node)
static int path_kind(node_h n, const char *path, const char **rest) {
    char name[64];
    int idx;
    const char *r = path ? path : "";
    if (next_part(&r, name, sizeof name, &idx) != 1) return -1;
    *rest = r;
    return world_kind(code__W(), name, false);
}

// a path's value (a copy); null and *found false: there's nothing there
static value get_path(node_h n, const char *path, bool *found) {
    world *w = code__W();
    const char *rest;
    *found = false;
    int k = n.idx ? path_kind(n, path, &rest) : -1;
    if (k < 0 || !world_has(w, n, k)) return value_null();
    const schema *s = world_schema(w, k);
    if (s) {
        const uint8_t *row = world_get(w, n, k);
        int fi, ch;
        if (!*rest && !s->whole) {        // the whole component: an object of its fields
            value o = value_obj();
            for (int i = 0; i < s->nfields; i++) value_set(&o, s->fields[i].name, code__field_value(w, &s->fields[i], row + s->fields[i].offset));
            *found = true;
            return o;
        }
        if (!typed_target(s, rest, &fi, &ch)) return value_null();
        *found = true;
        if (ch >= 0) return value_num(row[s->fields[fi].offset + ch]);
        return code__field_value(w, &s->fields[fi], row + s->fields[fi].offset);
    }
    const value *v = world_get_value(w, n, k);
    char key[128];
    int idx, t;
    while (v && (t = next_part(&rest, key, sizeof key, &idx)) > 0)
        v = t == 1 ? value_get(v, key) : v->kind == V_LIST && idx < v->count ? &v->items[idx] : NULL;
    if (!v || *rest) return value_null();
    *found = true;
    return value_copy(v);
}

static bool code__num_of(const value *v, double *d) {
    if (v->kind == V_NUM) { *d = v->n; return true; }
    if (v->kind == V_BOOL) { *d = v->b; return true; }
    return false;
}

// a path set to nv (taken): a missing component is added, missing keys and list items made on the way
static void set_path(node_h n, const char *path, value nv, const char *what) {
    world *w = code__W();
    const char *rest;
    int k = n.idx ? path_kind(n, path, &rest) : -1;
    if (!n.idx) { code__fail("%s(NULL, \"%s\"): no node", what, path ? path : ""); value_free(&nv); return; }
    if (k < 0) {                          // a new kind: a value one (a component the engine has no schema for)
        char name[64];
        int idx;
        const char *r = path ? path : "";
        if (next_part(&r, name, sizeof name, &idx) != 1) { code__fail("%s: \"%s\": not a path", what, path ? path : ""); value_free(&nv); return; }
        k = world_kind(w, name, true);
        rest = r;
    }
    if (!world_has(w, n, k)) world_attach(w, n, k);
    const schema *s = world_schema(w, k);
    if (s) {
        int fi, ch;
        if (!typed_target(s, rest, &fi, &ch)) { code__fail("%s: %s: no such field", what, path); value_free(&nv); return; }
        const field *f = &s->fields[fi];
        const uint8_t *row = world_get(w, n, k);
        uint8_t bytes[4] = { 0 };
        double d = 0;
        bool ok = true;
        if (ch >= 0) {
            memcpy(bytes, row + f->offset, 4);
            if ((ok = code__num_of(&nv, &d))) bytes[ch] = (uint8_t)(d < 0 ? 0 : d > 255 ? 255 : d + 0.5);
        } else switch (f->type) {
        case F_F32: { float x; if ((ok = code__num_of(&nv, &d))) { x = (float)d; memcpy(bytes, &x, 4); } break; }
        case F_I32: { int32_t x; if ((ok = code__num_of(&nv, &d))) { x = (int32_t)d; memcpy(bytes, &x, 4); } break; }
        case F_BOOL: bytes[0] = nv.kind == V_BOOL ? nv.b : nv.kind == V_NUM ? nv.n != 0 : nv.kind != V_NULL; break;
        case F_STR: { if ((ok = nv.kind == V_STR)) { uint32_t id = world_intern(w, nv.s); memcpy(bytes, &id, 4); } break; }
        case F_RGBA:
            ok = nv.kind == V_LIST && nv.count >= 3;
            for (int i = 0; ok && i < 4; i++) { double c = i < nv.count && code__num_of(&nv.items[i], &d) ? d : 255; bytes[i] = (uint8_t)(c < 0 ? 0 : c > 255 ? 255 : c + 0.5); }
            break;
        }
        if (ok) world_set(w, n, k, fi, bytes);
        else code__fail("%s: %s: not the field's type", what, path);
        value_free(&nv);
        return;
    }
    value v = value_copy(world_get_value(w, n, k));
    value *at = &v;
    char key[128];
    int idx, t;
    while ((t = next_part(&rest, key, sizeof key, &idx)) > 0) {
        if (t == 1) {
            if (at->kind != V_OBJ) { value_free(at); *at = value_obj(); }
            value *x = value_get(at, key);
            at = x ? x : value_set(at, key, value_null());
        } else {
            if (at->kind != V_LIST) { value_free(at); *at = value_list(); }
            while (at->count <= idx) value_push(at, value_null());
            at = &at->items[idx];
        }
    }
    if (t < 0) code__fail("%s: \"%s\": not a path", what, path);
    else { value_free(at); *at = nv; nv = value_null(); world_set_value(w, n, k, &v); }
    value_free(&nv);
    value_free(&v);
}

static void unset_path(node_h n, const char *path) {
    world *w = code__W();
    const char *rest;
    int k = n.idx ? path_kind(n, path, &rest) : -1;
    if (k < 0 || !world_has(w, n, k)) return;
    if (!*rest) { world_detach(w, n, k); return; }          // "hidden": the component
    const schema *s = world_schema(w, k);
    if (s) {                              // a field: back to its default
        int fi, ch;
        if (!typed_target(s, rest, &fi, &ch)) return;
        const field *f = &s->fields[fi];
        value d = f->type == F_STR ? value_str(f->def_s ? f->def_s : "") : f->type == F_BOOL ? value_bool(f->def != 0) : value_num(f->def);
        if (f->type == F_RGBA) {
            value_free(&d);
            uint32_t x = (uint32_t)f->def;
            d = value_list();
            for (int i = 0; i < 4; i++) value_push(&d, value_num((x >> (24 - 8 * i)) & 255));
            if (ch >= 0) { value c = value_copy(&d.items[ch]); value_free(&d); d = c; }
        }
        set_path(n, path, d, "rp_unset");
        return;
    }
    value v = value_copy(world_get_value(w, n, k));
    value *parent = &v, *at = &v;
    char key[128], last[128] = "";
    int idx, t, lastidx = -1, lastt = 0;
    while (at && (t = next_part(&rest, key, sizeof key, &idx)) > 0) {
        parent = at; lastt = t; lastidx = idx;
        SDL_strlcpy(last, key, sizeof last);
        at = t == 1 ? value_get(at, key) : at->kind == V_LIST && idx < at->count ? &at->items[idx] : NULL;
    }
    if (at && !*rest) {
        if (lastt == 1) {
            for (int i = 0; i < parent->count; i++)
                if (!strcmp(parent->keys[i], last)) {
                    SDL_free(parent->keys[i]);
                    value_free(&parent->items[i]);
                    memmove(&parent->keys[i], &parent->keys[i + 1], sizeof(char *) * (parent->count - i - 1));
                    memmove(&parent->items[i], &parent->items[i + 1], sizeof(value) * (parent->count - i - 1));
                    parent->count--;
                    break;
                }
        } else {
            value_free(&parent->items[lastidx]);
            memmove(&parent->items[lastidx], &parent->items[lastidx + 1], sizeof(value) * (parent->count - lastidx - 1));
            parent->count--;
        }
        world_set_value(w, n, k, &v);
    }
    value_free(&v);
}

// ---- the rp_* functions --------------------------------------------------------------------------------

static rp_node *rp_node_at(rp_world *w, const char *path) { (void)w; return code__W() && path ? code__P(world_at(code__W(), path)) : NULL; }

static void kinds_of(const char *list, int *out, int *n, int max, bool create) {
    char name[64];
    *n = 0;
    while (list && *list) {
        while (*list == ' ' || *list == ',') list++;
        int len = 0;
        while (list[len] && list[len] != ' ' && list[len] != ',') len++;
        if (!len) break;
        SDL_snprintf(name, sizeof name, "%.*s", len, list);
        list += len;
        if (*n < max) out[(*n)++] = world_kind(code__W(), name, create);   // -1: a kind nothing has (matches nothing)
    }
}
static bool has_all(node_h h, const int *k, int n) {
    for (int i = 0; i < n; i++) if (k[i] < 0 || !world_has(code__W(), h, k[i])) return false;
    return true;
}
static void query(node_h h, const int *k, int nk, rp_node **out, int max, int *found) {
    for (; h.idx && *found < max; h = world_next(code__W(), h)) {
        if (has_all(h, k, nk)) out[(*found)++] = code__P(h);
        query(world_first(code__W(), h), k, nk, out, max, found);
    }
}
static int rp_query(rp_world *w, const char *components, rp_node **out, int max) {
    (void)w;
    int k[16], nk, found = 0;
    if (!code__W() || !out || max <= 0) return 0;
    kinds_of(components, k, &nk, 16, false);
    if (!nk) return 0;
    query(world_root(code__W()), k, nk, out, max, &found);
    return found;
}

static bool code__glob(const char *p, const char *s) {       // * and ? within a name
    if (!*p) return !*s;
    if (*p == '*') { for (;; s++) { if (code__glob(p + 1, s)) return true; if (!*s) return false; } }
    return *s && (*p == '?' || *p == *s) && code__glob(p + 1, s + 1);
}
static void select_from(node_h h, const char *pattern, rp_node **out, int max, int *found) {
    while (*pattern == '/') pattern++;
    if (!*pattern) { if (*found < max) out[(*found)++] = code__P(h); return; }
    char part[128];
    int len = 0;
    while (pattern[len] && pattern[len] != '/') len++;
    SDL_snprintf(part, sizeof part, "%.*s", len, pattern);
    for (node_h c = world_first(code__W(), h); c.idx && *found < max; c = world_next(code__W(), c))
        if (code__glob(part, world_name(code__W(), c))) select_from(c, pattern + len, out, max, found);
}
static int rp_select(rp_world *w, const char *pattern, rp_node **out, int max) {
    (void)w;
    int found = 0;
    if (code__W() && pattern && out && max > 0) select_from(world_root(code__W()), pattern, out, max, &found);
    return found;
}
static int rp_children(rp_world *w, rp_node *n, rp_node **out, int max) {
    (void)w;
    int found = 0;
    node_h h = code__H(n);
    for (node_h c = h.idx ? world_first(code__W(), h) : NODE_NONE; c.idx && found < max; c = world_next(code__W(), c)) out[found++] = code__P(c);
    return found;
}
static bool rp_player(rp_world *w, int player) { (void)w; return player == 1; }
static double rp_time(rp_world *w) { (void)w; return X.c ? X.c->time : 0; }
// a sound (editor/engine/audio.h): not while the timeline runs ticks again (quiet), nor headless (no device)
static int rp_sound(rp_world *w, const char *name, double volume) {
    (void)w;
    if (!X.c || X.c->quiet || !audio_ready()) return 0;
    return audio_sound(code__W() ? world_dir(code__W()) : "", name, (float)volume, 0, 1);
}
static int rp_sound_ex(rp_world *w, const char *name, double volume, double pan, double pitch) {
    (void)w;
    if (!X.c || X.c->quiet || !audio_ready()) return 0;
    return audio_sound(code__W() ? world_dir(code__W()) : "", name, (float)volume, (float)pan, (float)pitch);
}
static void code__rp_log(rp_world *w, const char *text) { (void)w; if (X.c && X.c->quiet) return; SDL_Log("%s: %s", X.r ? X.r->info.name : "system", text ? text : ""); }
static bool rp_online(rp_world *w) { (void)w; return false; }
static int rp_peer(rp_world *w) { (void)w; return 0; }
static bool rp_owns(rp_world *w, const char *path) { (void)w; (void)path; return true; }
static double rp_net_now(rp_world *w) { return rp_time(w); }
static rp_node *rp_as_seen(rp_world *w, const char *path, double t, const char *ours) { (void)w; (void)path; (void)t; (void)ours; return NULL; }

static const char *rp_path(rp_node *n) {
    char buf[1024];
    node_h h = code__H(n);
    if (!h.idx) return keep("");
    world_path(code__W(), h, buf, sizeof buf);
    return keep(buf);
}
static const char *rp_name(rp_node *n) { node_h h = code__H(n); return keep(h.idx ? world_name(code__W(), h) : ""); }

// a component from a value: a typed one field by field (a lone value: its "value" field, or a whole one's),
// a value one as it is
static void set_comp(node_h n, const char *kind, const value *v) {
    char path[256];
    int k = world_kind(code__W(), kind, false);
    const schema *s = k >= 0 ? world_schema(code__W(), k) : NULL;
    if (s && !s->whole) {
        if (!world_has(code__W(), n, k)) world_attach(code__W(), n, k);
        if (v->kind == V_OBJ)
            for (int i = 0; i < v->count; i++) { SDL_snprintf(path, sizeof path, "%s.%s", kind, v->keys[i]); set_path(n, path, value_copy(&v->items[i]), "rp_spawn"); }
        else if (v->kind != V_NULL) { SDL_snprintf(path, sizeof path, "%s.value", kind); set_path(n, path, value_copy(v), "rp_spawn"); }
        return;
    }
    set_path(n, kind, value_copy(v), "rp_spawn");
}

// a node (and the missing ones on its path), its components from JSON5: { transform: { x: 1 }, rock: {...} }
static rp_node *rp_spawn(rp_world *w, const char *path, const char *data) {
    (void)w;
    if (!code__W() || !path || path[0] != '/') { code__fail("rp_spawn(\"%s\"): an absolute path expected", path ? path : ""); return NULL; }
    value v = value_null();
    char err[256];
    if (data && *data && !value_parse(data, &v, err, sizeof err)) { code__fail("rp_spawn(\"%s\"): %s", path, err); return NULL; }
    if (v.kind != V_NULL && v.kind != V_OBJ) { code__fail("rp_spawn(\"%s\"): { component: value, ... } expected", path); value_free(&v); return NULL; }
    node_h n = world_spawn(code__W(), path);
    for (int i = 0; v.kind == V_OBJ && i < v.count; i++) set_comp(n, v.keys[i], &v.items[i]);
    value_free(&v);
    return code__P(n);
}
static void rp_remove(rp_world *w, const char *path) {
    (void)w;
    node_h n = code__W() && path ? world_at(code__W(), path) : NODE_NONE;
    if (n.idx == world_root(code__W()).idx) { code__fail("rp_remove(\"/\"): not the root"); return; }
    if (n.idx) world_remove(code__W(), n);
}

static bool rp_has(rp_node *n, const char *field) { bool f; value v = get_path(code__H(n), field, &f); value_free(&v); return f; }
static double rp_num(rp_node *n, const char *field) {
    bool f; double d = 0;
    value v = get_path(code__H(n), field, &f);
    code__num_of(&v, &d);
    value_free(&v);
    return d;
}
static long long rp_int(rp_node *n, const char *field) { double d = rp_num(n, field); return isfinite(d) && fabs(d) < 9e18 ? (long long)d : 0; }
static bool rp_bool(rp_node *n, const char *field) {
    bool f;
    value v = get_path(code__H(n), field, &f);
    bool b = v.kind == V_BOOL ? v.b : v.kind != V_NULL;   // as Lua: only nothing, null and false are false
    value_free(&v);
    return b;
}
static const char *rp_str(rp_node *n, const char *field) {
    bool f;
    char buf[64];
    value v = get_path(code__H(n), field, &f);
    const char *s = "";
    if (v.kind == V_STR) s = v.s;
    else if (v.kind == V_NUM) { SDL_snprintf(buf, sizeof buf, "%.17g", v.n); s = buf; }
    s = keep(s);
    value_free(&v);
    return s;
}
static int rp_count(rp_node *n, const char *field) {
    bool f;
    value v = get_path(code__H(n), field, &f);
    int c = v.kind == V_LIST || v.kind == V_OBJ ? v.count : 0;
    value_free(&v);
    return c;
}
static void rp_set_num(rp_node *n, const char *field, double v) { set_path(code__H(n), field, value_num(v), "rp_set_num"); }
static void rp_set_int(rp_node *n, const char *field, long long v) { set_path(code__H(n), field, value_num((double)v), "rp_set_int"); }
static void rp_set_bool(rp_node *n, const char *field, bool v) { set_path(code__H(n), field, value_bool(v), "rp_set_bool"); }
static void rp_set_str(rp_node *n, const char *field, const char *v) { set_path(code__H(n), field, value_str(v ? v : ""), "rp_set_str"); }
static void rp_unset(rp_node *n, const char *field) { unset_path(code__H(n), field); }
static void rp_set_json(rp_node *n, const char *field, const char *json5) {
    value v;
    char err[256];
    if (!value_parse(json5 ? json5 : "null", &v, err, sizeof err)) { code__fail("rp_set_json(%s): %s", field ? field : "", err); return; }
    set_path(code__H(n), field, v, "rp_set_json");
}
static const char *rp_key(rp_node *n, const char *field, int i) {   // an object's i-th key ("": none)
    bool f;
    value v = get_path(code__H(n), field, &f);
    const char *k = keep(v.kind == V_OBJ && i >= 0 && i < v.count ? v.keys[i] : "");
    value_free(&v);
    return k;
}

// ---- typed views (rp_get): a component read into the system's struct, its fields by name -----------------

static bool scalar_kind(const c2type *t) {
    return t && (t->kind == C2_BOOL || t->kind == C2_CHAR || t->kind == C2_INT || t->kind == C2_UINT || t->kind == C2_ENUM || t->kind == C2_FLOAT);
}
static bool is_string(const c2type *t) { return t && t->kind == C2_PTR && t->of && t->of->kind == C2_CHAR; }

static void code__put_number(void *p, const c2type *t, double d) {
    if (t->kind == C2_FLOAT) { if (t->size == 4) *(float *)p = (float)d; else *(double *)p = d; return; }
    if (t->kind == C2_BOOL) { *(bool *)p = d != 0; return; }
    long long v = isfinite(d) && fabs(d) < 9e18 ? (long long)d : 0;
    switch (t->size) {
    case 1: *(int8_t *)p = (int8_t)v; break;
    case 2: *(int16_t *)p = (int16_t)v; break;
    case 4: *(int32_t *)p = (int32_t)v; break;
    default: *(int64_t *)p = (int64_t)v; break;
    }
}
static double get_number(const void *p, const c2type *t) {
    if (t->kind == C2_FLOAT) return t->size == 4 ? *(const float *)p : *(const double *)p;
    if (t->kind == C2_BOOL) return *(const bool *)p;
    bool u = t->kind == C2_UINT;
    switch (t->size) {
    case 1: return u ? (double)*(const uint8_t *)p : (double)*(const int8_t *)p;
    case 2: return u ? (double)*(const uint16_t *)p : (double)*(const int16_t *)p;
    case 4: return u ? (double)*(const uint32_t *)p : (double)*(const int32_t *)p;
    default: return u ? (double)*(const uint64_t *)p : (double)*(const int64_t *)p;
    }
}

// path + ".name" or "[i]" (a struct's field at the top: just its name)
static void sub_path(char *out, int cap, const char *path, const char *name, int index) {
    if (name) SDL_snprintf(out, cap, "%s%s%s", path, *path ? "." : "", name);
    else SDL_snprintf(out, cap, "%s[%d]", path, index);
}

static void view_read(node_h n, const char *path, void *p, const c2type *t) {
    char sub[512];
    if (scalar_kind(t) || is_string(t)) {
        bool f;
        value v = get_path(n, path, &f);
        double d;
        if (is_string(t)) *(const char **)p = v.kind == V_STR ? keep(v.s) : NULL;
        else if (code__num_of(&v, &d)) code__put_number(p, t, d);
        else if (t->kind == C2_BOOL) *(bool *)p = v.kind != V_NULL;
        value_free(&v);
    } else if (t->kind == C2_ARRAY && t->of && t->of->size > 0) {
        for (int i = 0; i < t->count; i++) { sub_path(sub, sizeof sub, path, NULL, i); view_read(n, sub, (char *)p + (size_t)i * t->of->size, t->of); }
    } else if (t->kind == C2_STRUCT) {
        for (int i = 0; i < t->count; i++) {
            const c2field *f = &t->fields[i];
            if (!f->type || f->bits || (f->flags & C2_SKIP)) continue;
            sub_path(sub, sizeof sub, path, f->key ? f->key : f->name, 0);
            view_read(n, sub, (char *)p + f->offset, f->type);
        }
    }
}

static void view_write(node_h n, const char *path, const void *mem, const void *orig, const c2type *t) {
    char sub[512];
    if (!memcmp(mem, orig, (size_t)t->size)) return;   // unchanged: left as it is
    if (is_string(t)) {
        const char *s = *(const char *const *)mem;
        if (s) set_path(n, path, value_str(s), "rp_get"); else unset_path(n, path);
    } else if (scalar_kind(t)) {
        set_path(n, path, t->kind == C2_BOOL ? value_bool(*(const bool *)mem) : value_num(get_number(mem, t)), "rp_get");
    } else if (t->kind == C2_ARRAY && t->of && t->of->size > 0) {
        for (int i = 0; i < t->count; i++) {
            sub_path(sub, sizeof sub, path, NULL, i);
            view_write(n, sub, (const char *)mem + (size_t)i * t->of->size, (const char *)orig + (size_t)i * t->of->size, t->of);
        }
    } else if (t->kind == C2_STRUCT) {
        for (int i = 0; i < t->count; i++) {
            const c2field *f = &t->fields[i];
            if (!f->type || f->bits || (f->flags & C2_SKIP)) continue;
            sub_path(sub, sizeof sub, path, f->key ? f->key : f->name, 0);
            view_write(n, sub, (const char *)mem + f->offset, (const char *)orig + f->offset, f->type);
        }
    }
}

static void *rp_view_(rp_node *rn, const char *comp, const c2type *t) {
    static _Alignas(16) char zero[4096];                    // a failure: zeros to read, nothing written
    if (!comp) comp = "";
    node_h n = code__H(rn);
    if (!t || t->kind != C2_STRUCT || t->size > (int)sizeof zero) { code__fail("rp_get: %s: not a struct with a reflection", comp); memset(zero, 0, sizeof zero); return zero; }
    if (!n.idx) { code__fail("rp_get(NULL, %s): no node", comp); memset(zero, 0, sizeof zero); return zero; }
    for (int i = 0; i < X.nviews; i++)                      // the same component twice in a call: the same view
        if (X.views[i].n.idx == n.idx && X.views[i].n.gen == n.gen && X.views[i].t == t && !strcmp(X.views[i].comp, comp)) return X.views[i].mem;
    if (X.nviews == (int)SDL_arraysize(X.views)) { code__fail("rp_get: %s: more than 64 views in one call", comp); memset(zero, 0, sizeof zero); return zero; }
    view *v = &X.views[X.nviews];
    v->mem = SDL_aligned_alloc(16, (size_t)t->size);
    v->orig = SDL_malloc((size_t)t->size);
    if (!v->mem || !v->orig) { SDL_aligned_free(v->mem); SDL_free(v->orig); code__fail("rp_get: out of memory"); return zero; }
    memset(v->mem, 0, (size_t)t->size);
    v->t = t; v->n = n;
    SDL_strlcpy(v->comp, comp, sizeof v->comp);
    view_read(n, comp, v->mem, t);
    memcpy(v->orig, v->mem, (size_t)t->size);
    X.nviews++;
    return v->mem;
}

static void views_end(bool write) {       // the call returned: what changed, written back (a crash: nothing)
    for (int i = 0; i < X.nviews; i++) {
        view *v = &X.views[i];
        if (write && code__W() && world_alive(code__W(), v->n)) view_write(v->n, v->comp, v->mem, v->orig, v->t);
        SDL_aligned_free(v->mem);
        SDL_free(v->orig);
    }
    X.nviews = 0;
}

// ---- input: keys held, pressed and released, in the world (so they save, rewind and replay): the
// `held`, `pressed` and `released` components of /input/p<player> (key name -> true); pressed and released
// last one tick. Actions (Replay's): /config's `actions` component (config/actions.json5), names for keys,
// { jump: ["space", "w", "pad a"], left: ["a", "left", "pad left"] }: an action is down when any of its keys is.

static void field_of(char *k, size_t cap, const char *key) {   // (a key's name as a field: . [ ] spelled out, each its own)
    size_t n = 0;
    for (const char *p = key ? key : ""; *p && n + 1 < cap; p++) {
        const char *word = *p == '.' ? "period" : *p == '[' ? "lbracket" : *p == ']' ? "rbracket" : NULL;
        if (!word) { k[n++] = *p; continue; }
        for (; *word && n + 1 < cap; word++) k[n++] = *word;
    }
    k[n] = 0;
}
static void code__flag(world *w, node_h n, const char *comp, const char *k, bool on) {
    int kind = world_kind(w, comp, true);
    const value *old = world_has(w, n, kind) ? world_get_value(w, n, kind) : NULL;
    value v = old && old->kind == V_OBJ ? value_copy(old) : (value){ .kind = V_OBJ };
    if (on) value_set(&v, k, (value){ .kind = V_BOOL, .b = true });
    else for (int i = 0; i < v.count; i++)
        if (!strcmp(v.keys[i], k)) {
            SDL_free(v.keys[i]); value_free(&v.items[i]);
            memmove(&v.keys[i], &v.keys[i + 1], sizeof v.keys[0] * (size_t)(v.count - i - 1));
            memmove(&v.items[i], &v.items[i + 1], sizeof v.items[0] * (size_t)(v.count - i - 1));
            v.count--;
            break;
        }
    if (!world_has(w, n, kind)) world_attach(w, n, kind);
    world_set_value(w, n, kind, &v);
    value_free(&v);
}
static void key_store(code *c, const char *key, bool down, int player) {
    char path[32], k[64];
    SDL_snprintf(path, sizeof path, "/input/p%d", player < 1 ? 1 : player);
    field_of(k, sizeof k, key);
    node_h n = world_at(c->w, path);
    if (!n.idx) n = world_spawn(c->w, path);
    code__flag(c->w, n, "held", k, down);
    code__flag(c->w, n, down ? "pressed" : "released", k, true);
}
static void input_tick(code *c) {         // (after a tick: what went down or up then is only held, or not, now)
    world *w = c->w;
    node_h in = world_at(w, "/input");
    for (int which = 0; which < 2 && in.idx; which++) {
        int kind = world_kind(w, which ? "released" : "pressed", true);
        for (node_h n = world_first(w, in); n.idx; n = world_next(w, n)) {
            const value *v = world_has(w, n, kind) ? world_get_value(w, n, kind) : NULL;
            if (v && v->kind == V_OBJ && v->count) { value e = { .kind = V_OBJ }; world_set_value(w, n, kind, &e); }
        }
    }
}
static bool key_is(const char *comp, const char *key, int player) {
    world *w = code__W();
    if (!w || !key) return false;
    char k[64];
    field_of(k, sizeof k, key);
    int kind = world_kind(w, comp, true);
    for (int p = player > 0 ? player : 1; p <= (player > 0 ? player : 8); p++) {
        char path[32];
        SDL_snprintf(path, sizeof path, "/input/p%d", p);
        node_h n = world_at(w, path);
        const value *v = n.idx && world_has(w, n, kind) ? world_get_value(w, n, kind) : NULL;
        const value *b = v ? value_get(v, k) : NULL;
        if (b && b->kind == V_BOOL && b->b) return true;
    }
    return false;
}
static bool rp_key_down(rp_world *w, const char *key, int player) { (void)w; return key_is("held", key, player); }
static bool rp_key_pressed(rp_world *w, const char *key, int player) { (void)w; return key_is("pressed", key, player); }
static bool rp_key_released(rp_world *w, const char *key, int player) { (void)w; return key_is("released", key, player); }
static bool action_is(const char *comp, const char *action, int player) {
    world *w = code__W();
    if (!w || !action) return false;
    node_h cfg = world_at(w, "/config");
    int kind = world_kind(w, "actions", true);
    const value *acts = cfg.idx && world_has(w, cfg, kind) ? world_get_value(w, cfg, kind) : NULL;
    const value *keys = acts ? value_get(acts, action) : NULL;
    if (!keys) { code__fail("\"%s\": not an action (config/actions.json5)", action); return false; }
    if (keys->kind == V_STR) return key_is(comp, keys->s, player);
    for (int i = 0; keys->kind == V_LIST && i < keys->count; i++)
        if (keys->items[i].kind == V_STR && key_is(comp, keys->items[i].s, player)) return true;
    return false;
}
static bool rp_action(rp_world *w, const char *action, int player) { (void)w; return action_is("held", action, player); }
static bool rp_pressed(rp_world *w, const char *action, int player) { (void)w; return action_is("pressed", action, player); }
static bool rp_released(rp_world *w, const char *action, int player) { (void)w; return action_is("released", action, player); }
static double rp_axis(rp_world *w, const char *minus, const char *plus, int player) {
    return (rp_action(w, plus, player) ? 1.0 : 0.0) - (rp_action(w, minus, player) ? 1.0 : 0.0);
}

// ---- tile maps (editor/engine/tilemap.h): read by systems, from the file (again when it changes) -------------------

static tmap *map_of(const char *name) {
    code *c = X.c;
    if (!c || !name || !*name) return NULL;
    char path[600], file[1700];
    if (name[0] == '/') SDL_strlcpy(path, name, sizeof path); else SDL_snprintf(path, sizeof path, "/assets/%s", name);
    SDL_snprintf(file, sizeof file, "%s%s", world_dir(c->w), path);
    SDL_PathInfo info;
    SDL_Time t = SDL_GetPathInfo(file, &info) ? info.modify_time : 0;
    for (int i = 0; i < c->nmaps; i++)
        if (!strcmp(c->maps[i].path, path)) {
            if (c->maps[i].mtime != t) {  // (changed: read again; a bad edit keeps the last good one)
                tmap m = { 0 };
                char err[256];
                c->maps[i].mtime = t;
                if (tmap_load(&m, file, err, sizeof err)) { tmap_free(&c->maps[i].m); c->maps[i].m = m; c->maps[i].ok = true; }
                else { tmap_free(&m); code__fail("%s: %s", path, err); }
            }
            return c->maps[i].ok ? &c->maps[i].m : NULL;
        }
    c->maps = realloc(c->maps, sizeof *c->maps * (size_t)(c->nmaps + 1));
    memset(&c->maps[c->nmaps], 0, sizeof c->maps[0]);
    SDL_strlcpy(c->maps[c->nmaps].path, path, sizeof c->maps[0].path);
    c->maps[c->nmaps].mtime = t;
    char err[256];
    c->maps[c->nmaps].ok = tmap_load(&c->maps[c->nmaps].m, file, err, sizeof err);
    if (!c->maps[c->nmaps].ok) code__fail("%s: %s", path, err);
    return c->maps[c->nmaps++].ok ? &c->maps[c->nmaps - 1].m : NULL;
}
// a node with a tilemap component: its map (the file's), the layer asked for ("": its tilemap.layer, else the
// first), where its top left is in the world (its transforms' x, y and its parents': no turns, no scales)
typedef struct mapref { node_h n; tmap *m; int layer; double ox, oy; const value *changes; } mapref;
static bool map_ref(rp_node *node, const char *layer, mapref *r, const char *what) {
    world *w = code__W();
    node_h n = code__H(node);
    memset(r, 0, sizeof *r);
    r->layer = -1;
    if (!w || !n.idx) { code__fail("%s: no node", what); return false; }
    kinds k = components_kinds(w);
    const c_tilemap *tm = k.tilemap >= 0 && world_has(w, n, k.tilemap) ? world_get(w, n, k.tilemap) : NULL;
    if (!tm) { char p[256]; world_path(w, n, p, sizeof p); code__fail("%s: %s has no tilemap", what, p); return false; }
    if (!(r->m = map_of(world_str(w, tm->value)))) return false;
    const char *want = layer && *layer ? layer : world_str(w, tm->layer);
    r->layer = 0;
    if (want && *want) {
        r->layer = -1;
        for (int i = 0; i < r->m->nlayers; i++) if (!strcmp(r->m->layers[i].name, want)) r->layer = i;
        if (r->layer < 0) { code__fail("%s: %s has no layer \"%s\"", what, world_str(w, tm->value), want); return false; }
    }
    for (node_h p = n; p.idx; p = world_parent(w, p)) {
        const c_transform *t = world_has(w, p, k.transform) ? world_get(w, p, k.transform) : NULL;
        if (t) { r->ox += t->x; r->oy += t->y; }
    }
    int kc = world_kind(w, "tiles", true);
    r->changes = world_has(w, n, kc) ? world_get_value(w, n, kc) : NULL;
    r->n = n;
    return true;
}
static int cell(const mapref *r, int x, int y) {   // (the game's change, else the file's)
    int t = tmap_get(r->m, r->layer, x, y);
    if (t == TMAP_OUT || !r->changes || r->changes->kind != V_OBJ) return t;
    char key[160];
    tmap_change_key(key, sizeof key, r->m->layers[r->layer].name, x, y);
    const value *v = value_get(r->changes, key);
    return v && v->kind == V_NUM ? (v->n < 0 ? TMAP_NONE : (int)v->n) : t;
}
static int rp_tile(rp_node *map, const char *layer, int x, int y) {
    mapref r;
    return map_ref(map, layer, &r, "rp_tile") ? cell(&r, x, y) : TMAP_OUT;
}
static void rp_set_tile(rp_node *map, const char *layer, int x, int y, int tile) {
    mapref r;
    if (!map_ref(map, layer, &r, "rp_set_tile")) return;
    if (tmap_get(r.m, r.layer, x, y) == TMAP_OUT) { code__fail("rp_set_tile: %d, %d: off the map", x, y); return; }
    world *w = code__W();
    char key[160];
    tmap_change_key(key, sizeof key, r.m->layers[r.layer].name, x, y);
    int kc = world_kind(w, "tiles", true);
    value v = r.changes && r.changes->kind == V_OBJ ? value_copy(r.changes) : (value){ .kind = V_OBJ };
    value_set(&v, key, (value){ .kind = V_NUM, .n = tile < 0 ? -1 : tile });
    if (!world_has(w, r.n, kc)) world_attach(w, r.n, kc);
    world_set_value(w, r.n, kc, &v);
    value_free(&v);
}
static bool rp_map_size(rp_node *map, int *cw, int *ch, int *tile) {
    mapref r;
    bool ok = map_ref(map, "", &r, "rp_map_size");
    if (cw) *cw = ok ? r.m->w : 0;
    if (ch) *ch = ok ? r.m->h : 0;
    if (tile) *tile = ok ? r.m->tile : 0;
    return ok;
}
static bool rp_map_cell(rp_node *map, double px, double py, int *cx, int *cy) {   // (a point in the world: its cell)
    mapref r;
    bool ok = map_ref(map, "", &r, "rp_map_cell");
    int x = ok ? (int)floor((px - r.ox) / r.m->tile) : 0, y = ok ? (int)floor((py - r.oy) / r.m->tile) : 0;
    if (cx) *cx = x;
    if (cy) *cy = y;
    return ok && x >= 0 && y >= 0 && x < r.m->w && y < r.m->h;
}
static void rp_map_point(rp_node *map, int cx, int cy, double *px, double *py) {   // (a cell's middle, in the world)
    mapref r;
    bool ok = map_ref(map, "", &r, "rp_map_point");
    if (px) *px = ok ? r.ox + (cx + 0.5) * r.m->tile : 0;
    if (py) *py = ok ? r.oy + (cy + 0.5) * r.m->tile : 0;
}
static bool box_hits(const mapref *r, double x, double y, double hw, double hh) {   // (map pixels)
    double e = 1e-6, t = r->m->tile;
    int x0 = (int)floor((x - hw + e) / t), x1 = (int)floor((x + hw - e) / t);
    int y0 = (int)floor((y - hh + e) / t), y1 = (int)floor((y + hh - e) / t);
    for (int cy = y0; cy <= y1; cy++) for (int cx = x0; cx <= x1; cx++) if (cell(r, cx, cy) >= 0) return true;
    return false;
}
static bool rp_map_solid(rp_node *map, const char *layer, double x, double y, double hw, double hh) {
    mapref r;
    return map_ref(map, layer, &r, "rp_map_solid") && box_hits(&r, x - r.ox, y - r.oy, hw, hh);
}
static int rp_map_move(rp_node *map, const char *layer, double *x, double *y, double hw, double hh, double dx, double dy) {
    mapref r;
    if (!x || !y) return 0;
    if (!map_ref(map, layer, &r, "rp_map_move")) { *x += dx; *y += dy; return 0; }
    int hit = 0;
    double t = r.m->tile, mx = *x - r.ox, my = *y - r.oy;
    for (int axis = 0; axis < 2; axis++) {   // x, then y: each in steps under half a cell, so nothing tunnels
        double d = axis ? dy : dx;
        int steps = (int)ceil(fabs(d) / (t * 0.5));
        if (steps < 1) steps = 1;
        double step = d / steps;
        for (int s = 0; s < steps && step != 0; s++) {
            double nx = axis ? mx : mx + step, ny = axis ? my + step : my;
            if (!box_hits(&r, nx, ny, hw, hh)) { mx = nx; my = ny; continue; }
            if (axis == 0) {              // against the cell's side
                if (step > 0) { mx = floor((nx + hw) / t) * t - hw; hit |= 2; }
                else { mx = (floor((nx - hw) / t) + 1) * t + hw; hit |= 1; }
            } else {
                if (step > 0) { my = floor((ny + hh) / t) * t - hh; hit |= 8; }
                else { my = (floor((ny - hh) / t) + 1) * t + hh; hit |= 4; }
            }
            break;
        }
    }
    *x = mx + r.ox; *y = my + r.oy;
    return hit;
}

// ---- debug lines (editor/engine/debug.h): seen until the next tick; not part of the world -------------------------------
static uint8_t chan(double v) { return (uint8_t)(v <= 0 ? 0 : v >= 255 ? 255 : v + 0.5); }
static void rp_debug_line(rp_world *w, double x0, double y0, double z0, double x1, double y1, double z1, double r, double g, double b) {
    (void)w;
    if (X.c && X.c->quiet) return;        // (ticks run again by the timeline: not shown)
    float a[3] = { (float)x0, (float)y0, (float)z0 }, e[3] = { (float)x1, (float)y1, (float)z1 };
    uint8_t c[4] = { chan(r), chan(g), chan(b), 255 };
    debug_line3(a, e, c);
}
static void rp_debug_line_over(rp_world *w, double x0, double y0, double z0, double x1, double y1, double z1, double r, double g, double b) {
    (void)w;
    if (X.c && X.c->quiet) return;        // (ticks run again by the timeline: not shown)
    float a[3] = { (float)x0, (float)y0, (float)z0 }, e[3] = { (float)x1, (float)y1, (float)z1 };
    uint8_t c[4] = { chan(r), chan(g), chan(b), 255 };
    debug_line3_over(a, e, c);
}
// a mesh node's clips (its file read once for them, again when it changes: their names and lengths kept)
typedef struct clipinfo { char file[1200]; SDL_Time mtime; int n; char (*names)[64]; float *len; mesh_data md; bool has_md; } clipinfo;
static clipinfo clipcache[32];
static int nclipcache;
static const clipinfo *clips_of(rp_node *node) {
    world *w = code__W();
    node_h n = code__H(node);
    if (!w || !n.idx) return NULL;
    kinds k = components_kinds(w);
    const c_mesh *me = k.mesh >= 0 && world_has(w, n, k.mesh) ? world_get(w, n, k.mesh) : NULL;
    const char *name = me ? world_str(w, me->value) : "";
    char file[1200];
    if (!strncmp(name, "file:", 5)) SDL_strlcpy(file, name + 5, sizeof file);
    else if (name[0] == '/') snprintf(file, sizeof file, "%s%s", world_dir(w), name);
    else return NULL;                     // (a built-in shape: none)
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(file, &info)) return NULL;
    clipinfo *ci = NULL;
    for (int i = 0; i < nclipcache && !ci; i++) if (!strcmp(clipcache[i].file, file)) ci = &clipcache[i];
    if (ci && ci->mtime == info.modify_time) return ci;
    if (!ci) {
        if (nclipcache == 32) { free(clipcache[31].names); free(clipcache[31].len); if (clipcache[31].has_md) mesh_data_free(&clipcache[31].md); nclipcache--; }   // (the last let go)
        ci = &clipcache[nclipcache++];
        memset(ci, 0, sizeof *ci);
        SDL_strlcpy(ci->file, file, sizeof ci->file);
    }
    free(ci->names); free(ci->len);
    if (ci->has_md) mesh_data_free(&ci->md);
    ci->names = NULL; ci->len = NULL; ci->n = 0; ci->mtime = info.modify_time; ci->has_md = false;
    char err[160], note[256];
    if (mesh_file(file, &ci->md, err, sizeof err, note, sizeof note)) {   // (kept: its skeleton for rp_joint)
        ci->has_md = true;
        const mesh_anim *A = ci->md.anim;
        if (A && A->nclips) {
            ci->n = A->nclips;
            ci->names = calloc((size_t)ci->n, sizeof *ci->names);
            ci->len = calloc((size_t)ci->n, sizeof *ci->len);
            for (int i = 0; i < ci->n; i++) { SDL_strlcpy(ci->names[i], A->clips[i].name, 64); ci->len[i] = A->clips[i].duration; }
        }
    }
    return ci;
}
static int rp_clips(rp_node *n) { const clipinfo *ci = clips_of(n); return ci ? ci->n : 0; }
static const char *rp_clip(rp_node *n, int i) { const clipinfo *ci = clips_of(n); return ci && i >= 0 && i < ci->n ? ci->names[i] : NULL; }
static double rp_clip_length(rp_node *n, const char *clip) {
    const clipinfo *ci = clips_of(n);
    for (int i = 0; ci && clip && i < ci->n; i++) if (!strcmp(ci->names[i], clip)) return ci->len[i];
    char *end;
    long k = clip ? strtol(clip, &end, 10) : 0;
    return ci && clip && *clip && !*end && k >= 1 && k <= ci->n ? ci->len[k - 1] : -1;
}

// a skinned mesh node's joints, posed by its animator, in its camera's units (its transform3d and its parents'):
// worked out for all of them at once, once a call into a system (a node's)
static uint64_t calls;                    // (each call into a system: +1)
static struct { node_h n; uint64_t call; const world *w; int nj; float *pos; int *parent; } jcache;
static bool joints_of(rp_node *node) {
    world *w = code__W();
    node_h n = code__H(node);
    if (jcache.w == w && jcache.n.idx == n.idx && jcache.n.gen == n.gen && jcache.call == calls && jcache.nj) return true;
    jcache.nj = 0;
    const clipinfo *ci = clips_of(node);
    const mesh_anim *A = ci && ci->has_md ? ci->md.anim : NULL;
    if (!A || !A->njoints) return false;
    mesh_pose_in in = { .clip = -1, .clip2 = -1 };
    float ms[256], *G = malloc(sizeof(float) * 16 * (size_t)A->njoints);
    draw3d_pose_of(w, n, &ci->md, &in, ms);   // (no animator: the rest pose)
    in.morphs = NULL;
    node_h cam = draw3d_camera_of(w, n);
    mat4 m = m4_identity();
    if (cam.idx) draw3d_matrix(w, cam, n, &m);
    if (G && mesh_joints(&ci->md, &in, G)) {
        jcache.pos = realloc(jcache.pos, sizeof(float) * 3 * (size_t)A->njoints);
        jcache.parent = realloc(jcache.parent, sizeof(int) * (size_t)A->njoints);
        for (int j = 0; j < A->njoints; j++) {
            vec3 p = m4_point(m, v3(G[j * 16 + 12], G[j * 16 + 13], G[j * 16 + 14]));
            jcache.pos[j * 3] = p.x; jcache.pos[j * 3 + 1] = p.y; jcache.pos[j * 3 + 2] = p.z;
            jcache.parent[j] = A->joints[j].parent;
        }
        jcache.nj = A->njoints; jcache.n = n; jcache.w = w; jcache.call = calls;
    }
    free(G);
    return jcache.nj > 0;
}
static int rp_joints(rp_node *n) { return joints_of(n) ? jcache.nj : 0; }
static int rp_joint(rp_node *n, int i, double *x, double *y, double *z) {
    if (!joints_of(n) || i < 0 || i >= jcache.nj) return -2;
    if (x) *x = jcache.pos[i * 3];
    if (y) *y = jcache.pos[i * 3 + 1];
    if (z) *z = jcache.pos[i * 3 + 2];
    return jcache.parent[i];
}

// a camera3d's point (its units) where it shows in the game (2D units: the camera's picture, w x h, centred on
// the node's transforms' x, y and its parents'): false: behind the camera or off its picture (sx, sy still set)
static bool rp_project3d(rp_world *w, const char *camera, double x, double y, double z, double *sx, double *sy) {
    (void)w;
    world *wd = code__W();
    if (sx) *sx = 0;
    if (sy) *sy = 0;
    node_h n = wd ? world_at(wd, camera ? camera : "") : NODE_NONE;
    float gw = 640, gh = 480;
    int kw = wd ? world_kind(wd, "window", false) : -1;
    const value *win = kw >= 0 ? world_get_value(wd, world_at(wd, "/config"), kw) : NULL;
    const value *vw = win ? value_get(win, "w") : NULL, *vh = win ? value_get(win, "h") : NULL;
    if (vw && vw->kind == V_NUM && vw->n > 0) gw = (float)vw->n;
    if (vh && vh->kind == V_NUM && vh->n > 0) gh = (float)vh->n;
    cam3d c;
    if (!n.idx || !draw3d_camera(wd, n, gw, gh, &c)) { code__fail("rp_project3d: %s has no camera3d", camera ? camera : ""); return false; }
    float q[4];
    for (int r = 0; r < 4; r++) q[r] = c.vp.m[r] * (float)x + c.vp.m[4 + r] * (float)y + c.vp.m[8 + r] * (float)z + c.vp.m[12 + r];
    kinds k = components_kinds(wd);
    double ox = 0, oy = 0;
    for (node_h p = n; p.idx; p = world_parent(wd, p)) {
        const c_transform *t = world_has(wd, p, k.transform) ? world_get(wd, p, k.transform) : NULL;
        if (t) { ox += t->x; oy += t->y; }
    }
    if (q[3] <= 1e-6f) return false;      // (behind the eye)
    double nx = q[0] / q[3], ny = q[1] / q[3], nz = q[2] / q[3];
    if (sx) *sx = ox + nx * c.w / 2;
    if (sy) *sy = oy - ny * c.h / 2;      // (clip space: y up; the game's: down)
    return nx >= -1 && nx <= 1 && ny >= -1 && ny <= 1 && nz >= 0 && nz <= 1;
}
static void rp_debug_line2d(rp_world *w, double x0, double y0, double x1, double y1, double r, double g, double b) {
    (void)w;
    if (X.c && X.c->quiet) return;
    uint8_t c[4] = { chan(r), chan(g), chan(b), 255 };
    debug_line2((float)x0, (float)y0, (float)x1, (float)y1, c);
}

// ---- events: a system tells the others something happened (rp_emit -> their on_event) ----------------------------
static void rp_emit(rp_world *w, const char *name, const char *data) {
    (void)w;
    code *c = X.c;
    if (!c || !name || !*name) return;
    if (c->nev == c->capev) { c->capev = c->capev ? c->capev * 2 : 32; c->ev = SDL_realloc(c->ev, sizeof *c->ev * (size_t)c->capev); }
    c->ev[c->nev].name = SDL_strdup(name);
    c->ev[c->nev].data = SDL_strdup(data ? data : "");
    c->nev++;
}

// ---- savegames: a subtree's components in a file of the player's (SDL_GetPrefPath: Replay2/<world>/saves) ------
// { "/data/best": { score: { value: 12 } }, ... }. Not while the timeline runs ticks again (quiet): written once.
static bool save_file(const char *slot, char *out, size_t cap) {
    if (!code__W() || !slot || !*slot) return false;
    for (const char *p = slot; *p; p++) if (strchr("/\\:*?\"<>|.", *p)) { code__fail("rp_save: \"%s\": a slot is a plain name", slot); return false; }
    const char *dir = world_dir(code__W()), *slash = strrchr(dir, '/'), *bs = strrchr(dir, '\\');
    if (bs > slash) slash = bs;
    char *pref = X.c && X.c->saves[0] ? SDL_strdup(X.c->saves) : SDL_GetPrefPath("Replay2", slash ? slash + 1 : dir);
    if (!pref) { code__fail("rp_save: no folder for saves (%s)", SDL_GetError()); return false; }
    SDL_snprintf(out, cap, "%ssaves", pref);
    SDL_CreateDirectory(out);
    SDL_snprintf(out, cap, "%ssaves/%s.json5", pref, slot);
    SDL_free(pref);
    return true;
}
static void code__save_node(world *w, node_h n, value *out) {
    char path[600];
    world_path(w, n, path, sizeof path);
    value comps = value_obj();
    for (int i = 0; i < world_ncomps(w, n); i++) { int k = world_comp(w, n, i); value_set(&comps, world_kind_name(w, k), world_to_value(w, n, k)); }
    if (comps.count) value_set(out, path, comps); else value_free(&comps);
    for (node_h c = world_first(w, n); c.idx; c = world_next(w, c)) code__save_node(w, c, out);
}
static bool rp_save(rp_world *w, const char *slot, const char *path) {
    (void)w;
    char file[1200];
    if (!save_file(slot, file, sizeof file)) return false;
    node_h n = world_at(code__W(), path ? path : "");
    if (!n.idx) { code__fail("rp_save(\"%s\", \"%s\"): no such node", slot, path ? path : ""); return false; }
    if (X.c->quiet) return true;          // (the timeline running ticks again: saved the first time)
    value all = value_obj();
    code__save_node(code__W(), n, &all);
    char *text = value_write(&all);
    bool ok = text && SDL_SaveFile(file, text, strlen(text));
    if (!ok) code__fail("rp_save: %s: %s", file, SDL_GetError());
    SDL_free(text);
    value_free(&all);
    return ok;
}
static bool rp_load(rp_world *w, const char *slot) {   // (its nodes made if missing, their components written)
    (void)w;
    char file[1200], err[256];
    if (!save_file(slot, file, sizeof file)) return false;
    char *text = SDL_LoadFile(file, NULL);
    if (!text) return false;              // (none yet: false, no message)
    value all;
    bool ok = value_parse(text, &all, err, sizeof err) && all.kind == V_OBJ;
    SDL_free(text);
    if (!ok) { code__fail("rp_load: %s: %s", file, err); value_free(&all); return false; }
    for (int i = 0; i < all.count; i++) {
        node_h n = world_spawn(code__W(), all.keys[i]);
        for (int j = 0; n.idx && all.items[i].kind == V_OBJ && j < all.items[i].count; j++) set_comp(n, all.items[i].keys[j], &all.items[i].items[j]);
    }
    value_free(&all);
    return true;
}
static bool rp_saved(rp_world *w, const char *slot) {
    (void)w;
    char file[1200];
    SDL_PathInfo info;
    return save_file(slot, file, sizeof file) && SDL_GetPathInfo(file, &info);
}

static const struct { const char *name; void *fn; } RP[] = {
    { "rp_node_at", (void *)rp_node_at }, { "rp_query", (void *)rp_query }, { "rp_select", (void *)rp_select },
    { "rp_children", (void *)rp_children }, { "rp_player", (void *)rp_player }, { "rp_time", (void *)rp_time },
    { "rp_key_down", (void *)rp_key_down }, { "rp_key_pressed", (void *)rp_key_pressed }, { "rp_key_released", (void *)rp_key_released },
    { "rp_action", (void *)rp_action }, { "rp_pressed", (void *)rp_pressed }, { "rp_released", (void *)rp_released }, { "rp_axis", (void *)rp_axis },
    { "rp_tile", (void *)rp_tile }, { "rp_set_tile", (void *)rp_set_tile }, { "rp_map_size", (void *)rp_map_size },
    { "rp_map_cell", (void *)rp_map_cell }, { "rp_map_point", (void *)rp_map_point }, { "rp_map_solid", (void *)rp_map_solid },
    { "rp_map_move", (void *)rp_map_move },
    { "rp_emit", (void *)rp_emit }, { "rp_save", (void *)rp_save }, { "rp_load", (void *)rp_load }, { "rp_saved", (void *)rp_saved },
    { "rp_debug_line", (void *)rp_debug_line }, { "rp_debug_line_over", (void *)rp_debug_line_over }, { "rp_project3d", (void *)rp_project3d }, { "rp_clips", (void *)rp_clips }, { "rp_clip", (void *)rp_clip }, { "rp_clip_length", (void *)rp_clip_length }, { "rp_joints", (void *)rp_joints }, { "rp_joint", (void *)rp_joint }, { "rp_debug_line2d", (void *)rp_debug_line2d },
    { "rp_log", (void *)code__rp_log }, { "rp_sound", (void *)rp_sound }, { "rp_sound_ex", (void *)rp_sound_ex }, { "rp_online", (void *)rp_online }, { "rp_peer", (void *)rp_peer },
    { "rp_owns", (void *)rp_owns }, { "rp_net_now", (void *)rp_net_now }, { "rp_as_seen", (void *)rp_as_seen },
    { "rp_path", (void *)rp_path }, { "rp_has", (void *)rp_has }, { "rp_num", (void *)rp_num },
    { "rp_int", (void *)rp_int }, { "rp_bool", (void *)rp_bool }, { "rp_str", (void *)rp_str },
    { "rp_count", (void *)rp_count }, { "rp_set_num", (void *)rp_set_num }, { "rp_set_int", (void *)rp_set_int },
    { "rp_set_bool", (void *)rp_set_bool }, { "rp_set_str", (void *)rp_set_str }, { "rp_unset", (void *)rp_unset },
    { "rp_view_", (void *)rp_view_ }, { "rp_spawn", (void *)rp_spawn }, { "rp_remove", (void *)rp_remove },
    { "rp_name", (void *)rp_name }, { "rp_set_json", (void *)rp_set_json }, { "rp_key", (void *)rp_key } };

// ---- systems: found, compiled, called ------------------------------------------------------------------

enum { CALL_REQUIRES, CALL_TICK, CALL_KEY, CALL_EVENT };
typedef struct code__call { code *c; sysrec *r; int what; double dt; const char *key; bool down; int player; const char *req; const char *data; } code__call;

static void code__call_fn(void *ud) {
    code__call *k = ud;
    calls++;
    sysrec *r = k->r;
    rp_world *w = (rp_world *)k->c->w;
    switch (k->what) {
    case CALL_REQUIRES: k->req = r->requires ? r->requires() : NULL; if (k->req) k->req = keep(k->req); break;
    case CALL_KEY: if (r->on_key) r->on_key(w, k->key, k->down, k->player); break;
    case CALL_EVENT: if (r->on_event) r->on_event(w, k->key, k->data); break;
    case CALL_TICK:
        if (r->tick) r->tick(w, k->dt);
        if (r->run && r->nreq) {          // the nodes with what it requires, found before any of them runs
            kinds_of(r->info.requires, r->req, &r->nreq, 16, true);   // (by name, each tick: kinds are a world's)
            enum { MAX = 4096 };
            static rp_node *nodes[MAX];
            int found = 0;
            query(world_root(k->c->w), r->req, r->nreq, nodes, MAX, &found);
            rp_node **mine = SDL_malloc(sizeof(rp_node *) * (found ? found : 1));
            memcpy(mine, nodes, sizeof(rp_node *) * found);
            for (int i = 0; i < found; i++)
                if (code__H(mine[i]).idx) {
                    r->run(w, mine[i], k->dt);
                    views_end(true);      // (a node's views written back as its run returns: views don't pile up)
                    strings_free();
                }
            SDL_free(mine);
        }
        break;
    }
}

static void short_paths(char *s);

// a call into a system, guarded: a crash comes back as a message and stops that system until it compiles
static void guarded(code *c, sysrec *r, code__call *k) {
    if (!r->c2 || !r->info.loaded || r->info.state == SYS_CRASHED) return;
    X.c = c; X.r = r;
    k->c = c; k->r = r;
    const char *crash = C2_guard(r->c2, code__call_fn, k);
    int status = 0, how = C2_exited(r->c2, &status);
    char msg[2048] = "";
    if (*crash) { SDL_strlcpy(msg, crash, sizeof msg); short_paths(msg); }
    else if (how) SDL_snprintf(msg, sizeof msg, "%s", how == 2 ? "abort() called" : "exit() called");
    if (how == 1) SDL_snprintf(msg + strlen(msg), sizeof msg - strlen(msg), " (%d)", status);
    views_end(!*msg);
    if (k->what == CALL_REQUIRES && k->req) SDL_strlcpy(r->info.requires, k->req, sizeof r->info.requires);
    strings_free();
    X.r = NULL;
    if (*msg) {
        r->info.state = SYS_CRASHED;
        SDL_strlcpy(r->info.message, msg, sizeof r->info.message);
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "system %s stopped: %s (save it to run it again)", r->info.name, msg);
    }
}

// "C:/x/games/Pong/systems/ball/system.c2:12:3: ..." -> "systems/ball/system.c2:12:3: ...": every path to a
// file of systems/ in a message starts there
static void short_paths(char *s) {
    for (char *p = s; (p = strchr(p, 's')) != NULL; p++) {
        if (p == s || (p[-1] != '/' && p[-1] != '\\') || SDL_strncasecmp(p, "systems", 7) || (p[7] != '/' && p[7] != '\\')) continue;
        char *start = p - 1;              // back to the path's start: a space, a bracket, a quote or the line's
        while (start > s && !strchr(" \t\n(\"'", start[-1])) start--;
        memmove(start, p, strlen(p) + 1);
        p = start;
    }
}

// a system's compile, in two halves: build (C² alone: any thread, one system each) and finish (the main
// thread: its functions looked up, requires() run, the log)
static void compile_build(code *c, sysrec *r) {
    if (!r->c2) {
        r->c2 = C2_new();
        for (int i = 0; i < 2; i++) if (c->inc[i][0]) C2_include_dir(r->c2, c->inc[i]);
        C2_include_dir(r->c2, c->lib);
        C2_sandbox(r->c2, 1);             // no files written, no programs started: a system works on the world
        C2_set_deterministic(r->c2, 1);   // the same results everywhere (replays, lockstep)
        C2_set_debug(r->c2, 1);           // a crash says where (the call stack)
        C2_set_arena(r->c2, 1, 64u << 20);   // its memory is its own: a wild write can't reach the engine's
        for (size_t i = 0; i < SDL_arraysize(RP); i++) C2_add_symbol(r->c2, RP[i].name, RP[i].fn);
    }
    Uint64 t0 = SDL_GetPerformanceCounter();
    const char *err = C2_compile_file(r->c2, r->info.file);
    r->info.compile_ms = 1000.0 * (double)(SDL_GetPerformanceCounter() - t0) / (double)SDL_GetPerformanceFrequency();
    r->built_ok = !*err;
    if (*err) SDL_strlcpy(r->info.message, err, sizeof r->info.message);
}
static void compile_finish(code *c, sysrec *r) {
    r->lastfail[0] = 0;
    if (!r->built_ok) {
        short_paths(r->info.message);
        r->info.state = SYS_ERROR;
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "system %s doesn't compile%s:\n%s", r->info.name, r->info.loaded ? " (its last code runs on)" : "", r->info.message);
        return;
    }
    r->requires = (const char *(*)(void))C2_get(r->c2, "requires");
    r->run = (void (*)(rp_world *, rp_node *, double))C2_get(r->c2, "run");
    r->tick = (void (*)(rp_world *, double))C2_get(r->c2, "tick");
    r->on_key = (void (*)(rp_world *, const char *, bool, int))C2_get(r->c2, "on_key");
    r->on_event = (void (*)(rp_world *, const char *, const char *))C2_get(r->c2, "on_event");
    r->info.loaded = true;
    r->info.state = SYS_OK;
    r->info.compiles++;
    r->info.requires[0] = 0;
    SDL_strlcpy(r->info.message, C2_errors(r->c2), sizeof r->info.message);   // warnings, if any
    short_paths(r->info.message);
    code__call k = { .what = CALL_REQUIRES };
    guarded(c, r, &k);
    kinds_of(r->info.requires, r->req, &r->nreq, 16, true);   // (made now if no node has one yet: rocks, before the first)
    if (r->run && !r->nreq) SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "system %s: run() without requires(): it never runs", r->info.name);
    SDL_Log("system %s: compiled in %.0f ms%s%s", r->info.name, r->info.compile_ms, r->info.message[0] ? "; " : "", r->info.message);
}
static void code__compile(code *c, sysrec *r) { compile_build(c, r); compile_finish(c, r); }

// several systems at once (C² 1.0.3: each thread compiles its own instances): worker threads take them in
// turn, then each gives back what C² kept for it (C2_thread_end: ~35 MB a thread); the main thread finishes
// them in order. One: on the main thread, as before. code_threads(): how many workers at most (0: the CPUs').
// One at a time by default for now: C² 1.0.3 binds a script's __c2_dbg_top, __c2_dbg_hook and __c2_throwing to
// the compiling thread's thread-locals (&host_dbg_top...), so a system compiled on a worker and run here loses
// its call stack in crash reports, and writes its frames into that (finished) thread's memory. When C² binds
// them to the running thread's: 0 here (docs/DESIGN.md §39)
static int max_workers = 1;
void code_threads(int n) { max_workers = n; }
typedef struct code__batch { code *c; sysrec **list; int n; SDL_AtomicInt next; } code__batch;
static int SDLCALL worker(void *ud) {
    code__batch *b = ud;
    for (int i; (i = SDL_AddAtomicInt(&b->next, 1)) < b->n; ) compile_build(b->c, b->list[i]);
    C2_thread_end();
    return 0;
}
static void compile_many(code *c, sysrec **list, int n) {
    int workers = max_workers > 0 ? max_workers : SDL_GetNumLogicalCPUCores();
    if (workers > n) workers = n;
    if (workers > 16) workers = 16;
    Uint64 t0 = SDL_GetPerformanceCounter();
    if (n == 1 || workers <= 1) for (int i = 0; i < n; i++) compile_build(c, list[i]);
    else {
        code__batch b = { c, list, n };
        SDL_SetAtomicInt(&b.next, 0);
        SDL_Thread *t[16];
        int made = 0;
        for (int i = 0; i < workers; i++) {
            SDL_PropertiesID p = SDL_CreateProperties();
            SDL_SetPointerProperty(p, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, (void *)worker);
            SDL_SetStringProperty(p, SDL_PROP_THREAD_CREATE_NAME_STRING, "c2 compile");
            SDL_SetPointerProperty(p, SDL_PROP_THREAD_CREATE_USERDATA_POINTER, &b);
            SDL_SetNumberProperty(p, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, 8 << 20);   // (C²'s parser: 8 MB)
            t[made] = SDL_CreateThreadWithProperties(p);
            SDL_DestroyProperties(p);
            if (t[made]) made++;
        }
        if (!made) worker(&b);            // (no threads: here, one at a time)
        for (int i = 0; i < made; i++) SDL_WaitThread(t[i], NULL);
    }
    for (int i = 0; i < n; i++) compile_finish(c, list[i]);
    if (n > 1) SDL_Log("code: %d systems compiled in %.0f ms (%d at once)", n,
                       1000.0 * (double)(SDL_GetPerformanceCounter() - t0) / (double)SDL_GetPerformanceFrequency(), n == 1 || workers <= 1 ? 1 : workers);
}

typedef struct found { char (*names)[64]; int n, cap; } found;
static SDL_EnumerationResult SDLCALL code__collect(void *user, const char *dir, const char *name) {
    found *f = user;
    char path[1200];
    SDL_PathInfo info;
    SDL_snprintf(path, sizeof path, "%s%s", dir, name);
    if (name[0] == '.' || !SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_DIRECTORY) return SDL_ENUM_CONTINUE;
    if (f->n == f->cap) { f->cap = f->cap ? f->cap * 2 : 16; f->names = realloc(f->names, sizeof *f->names * f->cap); }
    SDL_strlcpy(f->names[f->n++], name, sizeof f->names[0]);
    return SDL_ENUM_CONTINUE;
}

static int by_rank(const void *a, const void *b) {
    const sysrec *x = a, *y = b;
    return x->rank != y->rank ? (x->rank < y->rank ? -1 : 1) : strcmp(x->info.name, y->info.name);
}
static void order(code *c) {              // /systems' order component: a list of names
    world *w = c->w;
    node_h sys = world_at(w, "/systems");
    int k = world_kind(w, "order", false);
    const value *o = sys.idx && k >= 0 ? world_get_value(w, sys, k) : NULL;
    for (int i = 0; i < c->n; i++) {
        c->s[i].rank = 1 << 20;
        for (int j = 0; o && o->kind == V_LIST && j < o->count; j++)
            if (o->items[j].kind == V_STR && !strcmp(o->items[j].s, c->s[i].info.name)) { c->s[i].rank = j; break; }
    }
    if (c->n) qsort(c->s, c->n, sizeof *c->s, by_rank);   // (no systems: nothing to sort, and no array)
}

static SDL_EnumerationResult SDLCALL code__newest(void *user, const char *dir, const char *name) {
    char path[1200];
    SDL_PathInfo info;
    SDL_snprintf(path, sizeof path, "%s%s", dir, name);
    if (SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_FILE && info.modify_time > *(SDL_Time *)user) *(SDL_Time *)user = info.modify_time;
    return SDL_ENUM_CONTINUE;
}
static SDL_Time lib_time(code *c) { SDL_Time t = 0; SDL_EnumerateDirectory(c->lib, code__newest, &t); return t; }

static bool break_stopped(void);
static void break_follow(const char *file);
static int break_stops(void);
int code_poll(code *c) {
    if (break_stopped()) return 0;        // (stopped at a breakpoint: its code is running, mid-tick: nothing compiles)
    Uint64 now = SDL_GetTicks();
    if (c->scanned && now - c->scanned < 250) return 0;   // the folder is looked at 4 times a second
    c->scanned = now ? now : 1;
    SDL_Time lib = lib_time(c);           // a shared module saved: every system compiles again
    if (lib != c->libtime) {
        if (c->libtime) { SDL_Log("code: %s changed: every system compiles again", "lib/"); for (int i = 0; i < c->n; i++) c->s[i].mtime = 0; }
        c->libtime = lib;
    }
    found f = { 0 };
    SDL_EnumerateDirectory(c->dir, code__collect, &f);
    for (int i = 0; i < c->n; i++) c->s[i].seen = false;
    int compiled = 0;
    for (int i = 0; i < f.n; i++) {
        char file[1024];
        SDL_PathInfo info;
        SDL_snprintf(file, sizeof file, "%s/%s/system.c2", c->dir, f.names[i]);
        if (!SDL_GetPathInfo(file, &info)) {
            SDL_snprintf(file, sizeof file, "%s/%s/system.c", c->dir, f.names[i]);
            if (!SDL_GetPathInfo(file, &info)) continue;
        }
        sysrec *r = NULL;
        for (int j = 0; j < c->n; j++) if (!strcmp(c->s[j].info.name, f.names[i])) r = &c->s[j];
        if (!r) {
            if (c->n == c->cap) { c->cap = c->cap ? c->cap * 2 : 16; c->s = realloc(c->s, sizeof *c->s * c->cap); }
            r = &c->s[c->n++];
            memset(r, 0, sizeof *r);
            SDL_strlcpy(r->info.name, f.names[i], sizeof r->info.name);
        }
        r->seen = true;
        if (r->mtime == info.modify_time && !strcmp(r->info.file, file)) continue;
        r->mtime = info.modify_time;
        SDL_strlcpy(r->info.file, file, sizeof r->info.file);
        break_follow(file);               // (its breakpoints stay on their statements)
        if (c->lazy && !r->info.compiles) { r->pending = true; continue; }   // (found: compiled when it's needed)
        r->pending = false;
        r->queued = true;                 // (compiled below, all at once)
        compiled++;
    }
    free(f.names);
    if (compiled) {                       // (pointers taken after the array's last growth)
        sysrec **list = malloc(sizeof *list * (size_t)compiled);
        int n = 0;
        for (int i = 0; i < c->n; i++) if (c->s[i].queued) { c->s[i].queued = false; list[n++] = &c->s[i]; }
        compile_many(c, list, n);
        free(list);
    }
    for (int i = 0; i < c->n; i++)        // gone from the folder: gone
        if (!c->s[i].seen) {
            SDL_Log("system %s: removed", c->s[i].info.name);
            C2_delete(c->s[i].c2);
            c->s[i--] = c->s[--c->n];
        }
    order(c);
    return compiled;
}

// the events emitted so far, to every system's on_event (in tick order; what they emit, after: at most 4096 a
// drain, so two systems answering each other can't hang the game)
static void events_drain(code *c) {
    int given = 0;
    while (c->evhead < c->nev && given++ < 4096) {
        char *name = c->ev[c->evhead].name, *data = c->ev[c->evhead].data;
        c->evhead++;
        for (int i = 0; i < c->n; i++)
            if (c->s[i].on_event) { code__call k = { .what = CALL_EVENT, .key = name, .data = data }; guarded(c, &c->s[i], &k); }
        SDL_free(name); SDL_free(data);
    }
    if (c->evhead < c->nev) {             // (cut off: dropped, said once)
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "events: more than 4096 in a row (systems answering each other?): %d dropped", c->nev - c->evhead);
        for (; c->evhead < c->nev; c->evhead++) { SDL_free(c->ev[c->evhead].name); SDL_free(c->ev[c->evhead].data); }
    }
    c->nev = c->evhead = 0;
}

void code_tick(code *c, double dt) {
    debug_clear();                        // (a tick's debug lines: drawn again by the systems each tick)
    order(c);                             // (the order is the world's: edited, undone, it applies at once)
    for (int i = 0; i < c->n; i++) {      // (each timed: the tree's profiler; a tick that stopped at a breakpoint isn't)
        sysrec *r = &c->s[i];
        code__call k = { .what = CALL_TICK, .dt = dt };
        int stops = break_stops();
        Uint64 t0 = SDL_GetPerformanceCounter();
        guarded(c, r, &k);
        double ms = 1000.0 * (double)(SDL_GetPerformanceCounter() - t0) / (double)SDL_GetPerformanceFrequency();
        if (stops == break_stops() && r->info.loaded) {
            r->info.tick_ms += (ms - r->info.tick_ms) * 0.05;   // (~ the last second at 60 ticks)
            r->info.tick_peak = ms > r->info.tick_peak ? ms : r->info.tick_peak * 0.98;
        }
        events_drain(c);
    }
    input_tick(c);
    c->time += dt;
}

void code_key(code *c, const char *key, bool down, int player) {
    key_store(c, key, down, player);      // (held / pressed / released: in the world, read with rp_key_down, rp_action...)
    for (int i = 0; i < c->n; i++)
        if (c->s[i].on_key) { code__call k = { .what = CALL_KEY, .key = key, .down = down, .player = player }; guarded(c, &c->s[i], &k); events_drain(c); }
}

// the console: a line of C² run on the world. An expression first (its value printed: f"{(line)}"), else
// statements; with w the world and n the node given (NULL: none). Compiled as a system is (sandboxed, guarded).
static sysrec *repl_setup(code *c) {
    sysrec *r = &c->repl;
    if (!r->c2) {
        SDL_strlcpy(r->info.name, "console", sizeof r->info.name);
        r->c2 = C2_new();
        for (int i = 0; i < 2; i++) if (c->inc[i][0]) C2_include_dir(r->c2, c->inc[i]);
        C2_include_dir(r->c2, c->lib);
        C2_sandbox(r->c2, 1);
        C2_set_debug(r->c2, 1);
        for (size_t i = 0; i < SDL_arraysize(RP); i++) C2_add_symbol(r->c2, RP[i].name, RP[i].fn);
    }
    return r;
}
typedef struct eval_call { void (*fn)(rp_world *, rp_node *, char *, int); rp_world *w; rp_node *n; char *out; int cap; } eval_call;
static void eval_fn(void *ud) { eval_call *e = ud; e->fn(e->w, e->n, e->out, e->cap); }

bool code_eval(code *c, const char *line, node_h n, char *out, int cap) {
    calls++;                              // (a line of the console: a call of its own)
    sysrec *r = repl_setup(c);
    out[0] = 0;
    char *src = NULL;
    const char *err = NULL;
    char first[1024] = "";
    for (int pass = 0; pass < 2; pass++) {
        const char *fmt = pass == 0
            ? "#import \"replay\"\n#import \"collide\"\n#line 1 \"console\"\nvoid __eval(rp_world *w, rp_node *n, char *out, int cap) { string s = f\"{(%s)}\"; snprintf(out, cap, \"%%s\", s.data()); s.free(); }\n"
            : "#import \"replay\"\n#import \"collide\"\n#line 1 \"console\"\nvoid __eval(rp_world *w, rp_node *n, char *out, int cap) { %s\n; }\n";
        char quoted[4096];                // (inside the f-string's braces its quotes are escaped, as C² wants them)
        int q = 0;
        for (const char *p = line; *p && q < (int)sizeof quoted - 3; p++) { if (pass == 0 && (*p == '"' || *p == '\\')) quoted[q++] = '\\'; quoted[q++] = *p; }
        quoted[q] = 0;
        SDL_asprintf(&src, fmt, quoted);
        err = C2_compile(r->c2, "console.c2", src);
        SDL_free(src);
        if (!*err) break;
        if (pass == 0) SDL_strlcpy(first, err, sizeof first);
    }
    if (*err) {                           // neither: the error that fits (an expression's, unless it has a ;)
        SDL_strlcpy(out, strchr(line, ';') || !*first ? err : first, cap);
        return false;
    }
    eval_call e = { (void (*)(rp_world *, rp_node *, char *, int))C2_get(r->c2, "__eval"), (rp_world *)c->w, code__P(n), out, cap };
    X.c = c; X.r = r;
    r->lastfail[0] = 0;
    const char *crash = C2_guard(r->c2, eval_fn, &e);
    views_end(!*crash);
    strings_free();
    X.r = NULL;
    if (*crash) { SDL_snprintf(out, cap, "%s", crash); return false; }
    return true;
}

void code_reset(code *c) { c->time = 0; }
void code_set_world(code *c, world *w) { c->w = w; }
void code_set_time(code *c, double t) { c->time = t; }
void code_quiet(code *c, bool on) { c->quiet = on; }
void code_saves(code *c, const char *dir) {   // (a folder ending in a slash, or NULL: the player's again)
    size_t n = dir ? strlen(dir) : 0;
    SDL_snprintf(c->saves, sizeof c->saves, "%s%s", dir ? dir : "", n && dir[n - 1] != '/' && dir[n - 1] != '\\' ? "/" : "");
}
double code_time(code *c) { return c->time; }
int code_count(code *c) { return c ? c->n : 0; }
const code_system *code_at(code *c, int i) { return c && i >= 0 && i < c->n ? &c->s[i].info : NULL; }
const code_system *code_find(code *c, const char *name) {
    for (int i = 0; c && i < c->n; i++) if (!strcmp(c->s[i].info.name, name)) return &c->s[i].info;
    return NULL;
}

// editor/engine/c2/replay.c2 (#import "replay") and editor/engine/3rd/c2/runtime (C²'s runtime): beside the executable, a
// folder up (a build folder), or in the current one. Absolute: C² looks for the runtime's files from there.
static void find_engine(code *c) {
    const char *base = SDL_GetBasePath();
    char *cwd = SDL_GetCurrentDirectory();
    char roots[3][1024];
    SDL_strlcpy(roots[0], base ? base : "", sizeof roots[0]);
    SDL_snprintf(roots[1], sizeof roots[1], "%s../", base ? base : "");
    SDL_strlcpy(roots[2], cwd ? cwd : "", sizeof roots[2]);
    SDL_free(cwd);
    for (int i = 0; i < 6; i++) {         // (editor/engine: the editor's tree; engine: an exported game's)
        char probe[1200];
        SDL_PathInfo info;
        const char *r = roots[i / 2], *in = i % 2 ? "" : "editor/";
        if (!r[0]) continue;
        SDL_snprintf(probe, sizeof probe, "%s%sengine/c2/replay.c2", r, in);
        if (!SDL_GetPathInfo(probe, &info)) continue;
        SDL_snprintf(c->inc[0], sizeof c->inc[0], "%s%sengine/c2", r, in);
        SDL_snprintf(c->inc[1], sizeof c->inc[1], "%s%sengine/3rd/c2", r, in);
        return;
    }
    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "code: editor/engine/c2/replay.c2 not found (beside the executable, a folder up, or here): #import \"replay\" won't work");
}

int code_compile(code *c, int max) {
    int done = 0;
    sysrec **list = c && c->n ? malloc(sizeof *list * (size_t)c->n) : NULL;
    for (int i = 0; list && i < c->n && (max < 0 || done < max); i++)
        if (c->s[i].pending) { c->s[i].pending = false; list[done++] = &c->s[i]; }
    if (done) { compile_many(c, list, done); order(c); }
    free(list);
    return done;
}
int code_pending(code *c) {
    int n = 0;
    for (int i = 0; c && i < c->n; i++) n += c->s[i].pending;
    return n;
}
bool code_compile_one(code *c, const char *name) {
    for (int i = 0; c && i < c->n; i++)
        if (c->s[i].pending && !strcmp(c->s[i].info.name, name)) { c->s[i].pending = false; code__compile(c, &c->s[i]); order(c); return true; }
    return false;
}

code *code_new_lazy(world *w) {
    code *c = calloc(1, sizeof *c);
    c->lazy = true;
    c->w = w;
    SDL_snprintf(c->dir, sizeof c->dir, "%s/systems", world_dir(w));
    SDL_snprintf(c->lib, sizeof c->lib, "%s/lib", world_dir(w));
    find_engine(c);
    code_poll(c);
    return c;
}

code *code_new(world *w) {
    code *c = calloc(1, sizeof *c);
    c->w = w;
    SDL_snprintf(c->dir, sizeof c->dir, "%s/systems", world_dir(w));
    SDL_snprintf(c->lib, sizeof c->lib, "%s/lib", world_dir(w));
    find_engine(c);
    code_poll(c);
    return c;
}

void code_free(code *c) {
    if (!c) return;
    for (int i = 0; i < c->n; i++) C2_delete(c->s[i].c2);
    C2_delete(c->repl.c2);
    free(c->s);
    for (int i = 0; i < c->nmaps; i++) tmap_free(&c->maps[i].m);
    free(c->maps);
    for (int i = c->evhead; i < c->nev; i++) { SDL_free(c->ev[i].name); SDL_free(c->ev[i].data); }
    SDL_free(c->ev);
    if (X.c == c) X.c = NULL;
    free(X.strs); X.strs = NULL; X.capstrs = X.nstrs = 0;
    free(c);
}

// ---- breakpoints (C²'s debugger): a line of a system's file; its tick stops there ----------------------------
// C²'s hook runs inside the script, on the main thread (ticks run there): stopped, it calls the host's loop, which
// draws frames (the editor, the world as it is, no ticks) until it's told to go on: continue, or a step (into: the
// next statement; over: the next at this depth or out; out: the next once this function returned). Plugins run C²
// too: the hook stops in systems' files only (their path has /systems/). One process, one hook: so these are too.

static struct {
    void (*loop)(void *ud); void *ud;     // the host's (code_break_loop)
    bool stopped, in_loop;
    int step, depth, go;                  // (go: 0 none yet, 1 continue, 2 into, 3 over, 4 out)
    char file[1024], func[128];
    int line;
    struct { char file[512], abs[1024], text[200]; int line; } *bps;   // (text: its line's, trimmed: it follows it)
    int nbps, capbps;
    bool hooked;
    int version;                          // (changed: set, taken off, moved: the host saves them)
    int stops;                            // (how many times it stopped: a tick that did isn't timed)
} BR;

static int break_stops(void) { return BR.stops; }

static bool break_stopped(void) { return BR.stopped; }

static const char *break_rel(const char *path) {   // "C:/x/games/Pong/systems/ball/system.c2" -> "systems/ball/system.c2"
    const char *best = NULL;
    for (const char *p = path; *p; p++)
        if ((p == path || p[-1] == '/' || p[-1] == '\\') && !SDL_strncasecmp(p, "systems", 7) && (p[7] == '/' || p[7] == '\\')) best = p;
    return best ? best : path;
}
static bool break_same(const char *a, const char *b) {   // the same file (by its systems/ part; slashes, case alike)
    a = break_rel(a); b = break_rel(b);
    for (; *a && *b; a++, b++) {
        char x = *a == '\\' ? '/' : (char)SDL_tolower((unsigned char)*a), y = *b == '\\' ? '/' : (char)SDL_tolower((unsigned char)*b);
        if (x != y) return false;
    }
    return !*a && !*b;
}

static void break_hook(int event, void *ud) {
    (void)ud;
    if (BR.in_loop) return;               // (the host's frames run plugins' C² too)
    C2FrameInfo fi;
    if (!C2_frame(0, &fi) || !fi.file || break_rel(fi.file) == fi.file) return;   // (a system's code only)
    if (event == C2_HOOK_LINE) {
        int d = C2_depth();
        bool stop = BR.step == 2 || (BR.step == 3 && d <= BR.depth) || (BR.step == 4 && d < BR.depth);
        if (!stop) return;
    }
    BR.stopped = true;
    BR.stops++;
    SDL_strlcpy(BR.file, fi.file, sizeof BR.file);
    SDL_strlcpy(BR.func, fi.func ? fi.func : "", sizeof BR.func);
    BR.line = fi.line;
    BR.go = 0;
    BR.in_loop = true;
    SDL_Log("stopped at %s:%d (%s)", break_rel(BR.file), BR.line, BR.func);
    if (BR.loop) BR.loop(BR.ud); else BR.go = 1;
    BR.in_loop = false;
    BR.stopped = false;
    BR.step = BR.go <= 1 ? 0 : BR.go;
    BR.depth = C2_depth();
    C2_set_hook(break_hook, BR.step ? (C2_HOOK_LINE | C2_HOOK_BREAK) : C2_HOOK_BREAK, NULL);
}

void code_break_loop(code *c, void (*loop)(void *ud), void *ud) { (void)c; BR.loop = loop; BR.ud = ud; }

static char *break_text_of(const char *abs, size_t *len) {   // a system file's text (SDL_free)
    return SDL_LoadFile(abs, len);
}
static void break_line_text(const char *text, size_t len, int line, char *out, int cap) {   // a line, trimmed
    out[0] = 0;
    if (!text) return;
    size_t i = 0;
    for (int l = 1; l < line && i < len; i++) if (text[i] == '\n') l++;
    if (i >= len && line > 1) return;
    while (i < len && (text[i] == ' ' || text[i] == '\t')) i++;
    size_t e = i;
    while (e < len && text[e] != '\n') e++;
    while (e > i && (text[e - 1] == ' ' || text[e - 1] == '\t' || text[e - 1] == '\r')) e--;
    SDL_snprintf(out, (size_t)cap, "%.*s", (int)(e - i), text + i);
}

bool code_break_set(code *c, const char *file, int line, bool on) {
    const char *rel = break_rel(file);
    int at = -1;
    for (int i = 0; i < BR.nbps; i++) if (BR.bps[i].line == line && break_same(BR.bps[i].file, rel)) at = i;
    if (on && at < 0) {
        if (BR.nbps == BR.capbps) { BR.capbps = BR.capbps ? BR.capbps * 2 : 16; BR.bps = SDL_realloc(BR.bps, sizeof *BR.bps * BR.capbps); }
        SDL_strlcpy(BR.bps[BR.nbps].file, rel, sizeof BR.bps[0].file);
        if (rel != file) SDL_strlcpy(BR.bps[BR.nbps].abs, file, sizeof BR.bps[0].abs);   // (where to read it: the path given, else the world's)
        else SDL_snprintf(BR.bps[BR.nbps].abs, sizeof BR.bps[0].abs, "%s/%s", c ? c->dir : ".", rel + 8);
        size_t len = 0;
        char *t = break_text_of(BR.bps[BR.nbps].abs, &len);
        break_line_text(t, len, line, BR.bps[BR.nbps].text, sizeof BR.bps[0].text);
        SDL_free(t);
        BR.bps[BR.nbps++].line = line;
        BR.version++;
    } else if (!on && at >= 0) { BR.bps[at] = BR.bps[--BR.nbps]; BR.version++; }
    C2_breakpoint(rel, line, on);
    if (!BR.hooked) { BR.hooked = true; C2_set_hook(break_hook, C2_HOOK_BREAK, NULL); }
    return on;
}

// a system's file changed: each of its breakpoints goes to the nearest line with its text (its statement, moved by
// lines added or taken above it); none: it stays where it was, on what's there now
static void break_follow(const char *file) {
    char *t = NULL;
    size_t len = 0;
    for (int i = 0; i < BR.nbps; i++) {
        if (!break_same(BR.bps[i].file, file)) continue;
        if (!t) { t = break_text_of(BR.bps[i].abs, &len); if (!t) return; }
        char now[200];
        break_line_text(t, len, BR.bps[i].line, now, sizeof now);
        if (!strcmp(now, BR.bps[i].text)) continue;
        int lines = 1;
        for (size_t k = 0; k < len; k++) lines += t[k] == '\n';
        int found = 0;
        for (int d = 1; d < lines && !found && BR.bps[i].text[0]; d++)
            for (int sgn = -1; sgn <= 1 && !found; sgn += 2) {
                int l = BR.bps[i].line + sgn * d;
                if (l < 1 || l > lines) continue;
                char x[200];
                break_line_text(t, len, l, x, sizeof x);
                if (!strcmp(x, BR.bps[i].text)) found = l;
            }
        if (found && !code_break_has(NULL, BR.bps[i].file, found)) {
            C2_breakpoint(BR.bps[i].file, BR.bps[i].line, 0);
            C2_breakpoint(BR.bps[i].file, found, 1);
            BR.bps[i].line = found;
        } else SDL_strlcpy(BR.bps[i].text, now, sizeof BR.bps[i].text);   // (gone: kept on that line, as it is now)
        BR.version++;
    }
    SDL_free(t);
}

void code_break_follow(code *c, const char *file) { (void)c; break_follow(file); }
int code_break_count(code *c) { (void)c; return BR.nbps; }
bool code_break_at(code *c, int i, char *abs, int cap, int *line) {   // the i-th breakpoint: its file (full path), its line
    (void)c;
    if (i < 0 || i >= BR.nbps) return false;
    if (abs) SDL_strlcpy(abs, BR.bps[i].abs, cap);
    if (line) *line = BR.bps[i].line;
    return true;
}
int code_break_version(code *c) { (void)c; return BR.version; }

bool code_break_has(code *c, const char *file, int line) {
    (void)c;
    for (int i = 0; i < BR.nbps; i++) if (BR.bps[i].line == line && break_same(BR.bps[i].file, file)) return true;
    return false;
}

int code_breaks(code *c, const char *file, int *lines, int max) {
    (void)c;
    int n = 0;
    for (int i = 0; i < BR.nbps && n < max; i++) if (break_same(BR.bps[i].file, file)) lines[n++] = BR.bps[i].line;
    return n;
}

bool code_stopped(code *c, char *file, int cap, int *line) {
    (void)c;
    if (!BR.stopped) return false;
    if (file) SDL_strlcpy(file, BR.file, cap);
    if (line) *line = BR.line;
    return true;
}

bool code_break_same(const char *a, const char *b) { return break_same(a, b); }

void code_break_go(code *c, int how) { (void)c; if (BR.stopped) BR.go = how < 1 ? 1 : how > 4 ? 4 : how; }
bool code_break_waiting(code *c) { (void)c; return BR.stopped && !BR.go; }

int code_break_locals(code *c, char *out, int cap) {   // the stopped function's variables: "hp = 75" a line
    (void)c;
    out[0] = 0;
    if (!BR.stopped) return 0;
    C2FrameInfo fi;
    if (!C2_frame(0, &fi)) return 0;
    int k = 0, n = 0;
    for (int i = 0; i < fi.nlocals && k < cap - 2; i++) {
        const char *t = C2_local_text(0, i);
        if (!t) continue;
        k += SDL_snprintf(out + k, (size_t)(cap - k), "%s%s", n ? "\n" : "", t);
        n++;
    }
    return n;
}

// ---- go to definition: where a name is declared in a text (a C or C² source), by its shape -------------------------------------
// A name is declared where it follows #define; follows a closing brace (typedef struct {...} name;); or is led on its line (or
// since the last '(' or ',': a parameter) by types alone, identifiers and '*', and is followed by '(' (a function: then its ')'
// is followed by '{' or ';'), '=', ';', ',', '[', ')' or, after struct, union or enum, '{'. Comments and strings are skipped.

static bool id_char(char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_'; }

static bool not_a_type(const char *s, size_t n) {   // words that lead statements, not declarations
    static const char *kw[] = { "return", "if", "else", "while", "for", "switch", "case", "do", "goto", "sizeof", "typeof", "break", "continue", "default", "defer" };
    for (size_t i = 0; i < SDL_arraysize(kw); i++) if (strlen(kw[i]) == n && !memcmp(kw[i], s, n)) return true;
    return false;
}

static bool def_at(const char *t, size_t len, size_t at, size_t n) {   // is the name at t[at..at+n) declared there?
    size_t ls = at;                       // the line's start, or a parameter's
    while (ls > 0 && t[ls - 1] != '\n' && t[ls - 1] != '(' && t[ls - 1] != ',' && t[ls - 1] != ';' && t[ls - 1] != '{') ls--;
    size_t p = at;
    while (p > ls && (t[p - 1] == ' ' || t[p - 1] == '\t')) p--;
    if (p >= ls + 7 && !memcmp(t + p - 7, "#define", 7)) return true;
    if (p > 0 && t[p - 1] == '}') return true;
    int words = 0;
    bool aggregate = false;
    for (size_t i = ls; i < at; ) {      // types alone before it
        char ch = t[i];
        if (ch == ' ' || ch == '\t' || ch == '*') { i++; continue; }
        if (!id_char(ch)) return false;
        size_t s = i;
        while (i < at && id_char(t[i])) i++;
        if (not_a_type(t + s, i - s)) return false;
        aggregate = (i - s == 6 && (!memcmp(t + s, "struct", 6))) || (i - s == 5 && !memcmp(t + s, "union", 5)) || (i - s == 4 && !memcmp(t + s, "enum", 4));
        words++;
    }
    if (!words) return false;
    size_t q = at + n;
    while (q < len && (t[q] == ' ' || t[q] == '\t')) q++;
    if (q >= len) return false;
    char f = t[q];
    if (f == '(') {                       // a function: its parameters, then a body or ';'
        int depth = 0;
        for (; q < len; q++) { if (t[q] == '(') depth++; else if (t[q] == ')' && !--depth) break; }
        for (q++; q < len && (t[q] == ' ' || t[q] == '\t' || t[q] == '\n' || t[q] == '\r'); q++) {}
        return q < len && (t[q] == '{' || t[q] == ';');
    }
    if (f == '{') return aggregate;
    return f == '=' || f == ';' || f == ',' || f == '[' || f == ')';
}

int code_definition(const char *t, const char *name, int before) {
    size_t len = t ? strlen(t) : 0, n = name ? strlen(name) : 0;
    static const char *words[] = { "void", "char", "short", "int", "long", "float", "double", "signed", "unsigned", "bool", "const",
        "static", "extern", "inline", "volatile", "struct", "union", "enum", "typedef", "auto", "register", "restrict", "true", "false", "NULL" };
    for (size_t i = 0; i < SDL_arraysize(words); i++) if (!strcmp(words[i], name)) return -1;   // (the language's own words)
    if (!n || not_a_type(name, n)) return -1;
    int last = -1, first = -1;
    bool line_comment = false, block = false;
    char quote = 0;
    for (size_t i = 0; i < len; i++) {
        char ch = t[i];
        if (line_comment) { if (ch == '\n') line_comment = false; continue; }
        if (block) { if (ch == '*' && i + 1 < len && t[i + 1] == '/') { block = false; i++; } continue; }
        if (quote) { if (ch == '\\') i++; else if (ch == quote || ch == '\n') quote = 0; continue; }
        if (ch == '/' && i + 1 < len && t[i + 1] == '/') { line_comment = true; continue; }
        if (ch == '/' && i + 1 < len && t[i + 1] == '*') { block = true; i++; continue; }
        if (ch == '"' || ch == '\'') { quote = ch; continue; }
        if (!id_char(ch) || (i > 0 && id_char(t[i - 1]))) continue;
        size_t e = i;
        while (e < len && id_char(t[e])) e++;
        if (e - i == n && !memcmp(t + i, name, n) && def_at(t, len, i, n)) {
            if (before < 0 || (int)i <= before) last = (int)i;
            else if (first < 0) first = (int)i;
        }
        i = e - 1;
    }
    return last >= 0 ? last : first;      // (the nearest one before: a local hides a global; else the first after)
}

int code_word_at(const char *t, int at, char *out, int cap) {
    int len = t ? (int)strlen(t) : 0;
    if (at < 0 || at > len || cap < 2) return -1;
    int s = at, e = at;
    while (s > 0 && id_char(t[s - 1])) s--;
    while (e < len && id_char(t[e])) e++;
    if (e == s || (t[s] >= '0' && t[s] <= '9')) { out[0] = 0; return -1; }
    SDL_snprintf(out, (size_t)cap, "%.*s", e - s, t + s);
    return s;
}

const char *code_engine_dir(code *c) { return c && c->inc[0][0] ? c->inc[0] : NULL; }
const char *code_lib_dir(code *c) { return c && c->lib[0] ? c->lib : NULL; }
