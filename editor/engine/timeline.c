// timeline.c: a play session's ticks, snapshots and input log (see timeline.h)
#include "timeline.h"
#include "gamemenu.h"
#include "net.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct tl_snap { int64_t tick; world_snap *s; } tl_snap;
// a journal entry (op: 'a' a node made, 'r' removed, 's' a component written, 'u' taken off; 0: dropped). A write's
// value is read at the tick's end (pending until then), so a drag in one tick is one entry
typedef struct tl_entry { int64_t tick; char op; bool pending; char *path; char kind[64]; value v; } tl_entry;

struct timeline {
    world *w;
    code *c;
    bool active;
    int64_t now, last;
    tl_snap *snaps;
    int nsnaps, capsnaps;
    tl_input *in;
    int nin, capin;
    int next;                             // the first input not yet given to the game (tick >= now)
    tl_entry *j;                          // the journal: what came in from outside the ticks (edits, pulls), in order
    int nj, capj, jnext;                  // jnext: the first entry not yet applied
    net *net;                             // (tl_set_net)
    world_snap *live;                     // online, looked back (tl_seek): the world as it is now; what's in the world meanwhile is `view`'s tick
    int64_t view;
    int every; double snap_ms;            // (online: a snapshot each so many ticks; what one takes)
    bool inside;                          // (a tick, a restore, a key given: the world's writes not journaled)
};

timeline *tl_new(world *w, code *c) { timeline *t = calloc(1, sizeof *t); t->w = w; t->c = c; return t; }
code *tl_code(timeline *t) { return t->c; }
bool tl_active(timeline *t) { return t && t->active; }
int64_t tl_now(timeline *t) { return t->live ? t->view : t->now; }
bool tl_looking(timeline *t) { return t && t->live; }
int64_t tl_last(timeline *t) { return t->last; }
int tl_snaps(timeline *t) { return t->nsnaps; }
int tl_inputs(timeline *t) { return t->nin; }
const tl_input *tl_input_at(timeline *t, int i) { return i >= 0 && i < t->nin ? &t->in[i] : NULL; }
size_t tl_bytes(timeline *t) { size_t n = 0; for (int i = 0; i < t->nsnaps; i++) n += world_snap_bytes(t->snaps[i].s); return n; }

static void drop_snaps_after(timeline *t, int64_t tick) {
    while (t->nsnaps && t->snaps[t->nsnaps - 1].tick > tick) world_snap_free(t->snaps[--t->nsnaps].s);
}
static void snap(timeline *t) {
    if (t->nsnaps && t->snaps[t->nsnaps - 1].tick >= t->now) return;   // (this tick has one: a re-run)
    if (t->nsnaps == t->capsnaps) { t->capsnaps = t->capsnaps ? t->capsnaps * 2 : 64; t->snaps = realloc(t->snaps, sizeof *t->snaps * t->capsnaps); }
    world_snap *prev = t->nsnaps ? t->snaps[t->nsnaps - 1].s : NULL;   // (what didn't change since the last: shared)
    t->snaps[t->nsnaps++] = (tl_snap){ t->now, world_snapshot_since(t->w, prev) };
}

static void journal_drop_from(timeline *t, int from) {
    for (int i = from; i < t->nj; i++) { SDL_free(t->j[i].path); value_free(&t->j[i].v); }
    if (t->nj > from) t->nj = from;
    if (t->jnext > t->nj) t->jnext = t->nj;
}
static void journal_finish(timeline *t) {   // pending writes: their values as they are now (or taken off, or gone)
    for (int i = 0; i < t->nj; i++) {
        tl_entry *e = &t->j[i];
        if (!e->pending) continue;
        e->pending = false;
        node_h h = world_at(t->w, e->path);
        int k = h.idx ? world_kind(t->w, e->kind, false) : -1;
        if (!h.idx) { e->op = 0; continue; }
        if (k >= 0 && world_has(t->w, h, k)) { e->op = 's'; value_free(&e->v); e->v = world_to_value(t->w, h, k); }
        else e->op = 'u';
    }
}
static void branch(timeline *t);
static void journal_hear(void *ud, node_h h, int kind, int what) {   // (world_set_observer) a write from outside a tick
    timeline *t = ud;
    if (!t->active || t->inside) return;
    char path[1024];
    world_path(t->w, h, path, sizeof path);
    if (!strncmp(path, "/tmp", 4) && (!path[4] || path[4] == '/')) return;   // (/tmp: not the game's state)
    branch(t);
    const char *kn = kind >= 0 ? world_kind_name(t->w, kind) : "";
    if (what == WORLD_OBS_SET || what == WORLD_OBS_ATTACH || what == WORLD_OBS_DETACH)
        for (int i = t->nj - 1; i >= 0 && t->j[i].tick == t->now; i--)   // (this tick's already: one entry)
            if (t->j[i].pending && !strcmp(t->j[i].kind, kn) && !strcmp(t->j[i].path, path)) return;
    if (t->nj == t->capj) { t->capj = t->capj ? t->capj * 2 : 64; t->j = realloc(t->j, sizeof *t->j * t->capj); }
    tl_entry *e = &t->j[t->nj++];
    memset(e, 0, sizeof *e);
    e->tick = t->now;
    e->path = SDL_strdup(path);
    SDL_strlcpy(e->kind, kn, sizeof e->kind);
    e->op = what == WORLD_OBS_NEW ? 'a' : what == WORLD_OBS_DEL ? 'r' : 's';
    e->pending = e->op == 's';
    t->jnext = t->nj;                     // (live: already in the world)
}
static void journal_apply(timeline *t) {   // a re-run: this tick's entries, as they came, before its systems
    if (t->jnext >= t->nj || t->j[t->jnext].tick > t->now) return;
    value ops = value_list();
    for (; t->jnext < t->nj && t->j[t->jnext].tick <= t->now; t->jnext++) {
        const tl_entry *e = &t->j[t->jnext];
        if (!e->op || e->pending) continue;
        value o = value_obj();
        value_set(&o, "op", value_str(e->op == 'a' ? "add" : e->op == 'r' ? "remove" : e->op == 's' ? "set" : "unset"));
        value_set(&o, "path", value_str(e->path));
        if (e->op == 's' || e->op == 'u') value_set(&o, "kind", value_str(e->kind));
        if (e->op == 's') value_set(&o, "value", value_copy(&e->v));
        value_push(&ops, o);
    }
    world_patch(t->w, "", &ops, NULL, 0);
    value_free(&ops);
}
int tl_journal(timeline *t) { return t ? t->nj : 0; }

// ---- online, looked back: the game goes on (its ticks, the others' states, ours to them), and the world shows an earlier tick.
// The one world does both: the live one is put back for each batch of ticks, and the one looked at after it
enum { TL_ONLINE_KEPT = 3600 };           // snapshots (a minute, one a tick)
static void live_in(timeline *t) {        // the world as it is, for what follows
    if (!t->live) return;
    t->inside = true; world_restore(t->w, t->live); t->inside = false;
    code_set_time(t->c, (double)t->now * TL_DT);
}
static const tl_snap *snap_at(timeline *t, int64_t tick) {
    int lo = 0, hi = t->nsnaps;           // (the last at or before it, else the first)
    while (lo < hi) { int m = (lo + hi) / 2; if (t->snaps[m].tick <= tick) lo = m + 1; else hi = m; }
    return t->nsnaps ? &t->snaps[lo ? lo - 1 : 0] : NULL;
}
static void live_out(timeline *t) {       // kept aside again, the tick looked at shown
    if (!t->live) return;
    world_snap *was = t->live;
    t->live = world_snapshot_since(t->w, was);
    world_snap_free(was);
    const tl_snap *s = snap_at(t, t->view);
    if (!s) return;
    t->view = s->tick;
    t->inside = true; world_restore(t->w, s->s); t->inside = false;
    code_set_time(t->c, (double)t->view * TL_DT);
}
static void live_back(timeline *t) { if (t->live) { live_in(t); world_snap_free(t->live); t->live = NULL; } }
static void past_look(timeline *t, int64_t tick) {
    if (tick >= t->now || !t->nsnaps) { live_back(t); return; }
    if (!t->live) t->live = world_snapshot_since(t->w, t->snaps[t->nsnaps - 1].s); else live_in(t);
    t->view = tick < t->snaps[0].tick ? t->snaps[0].tick : tick;
    live_out(t);
}
void tl_look(timeline *t) { if (t && t->active && t->net && !t->live && t->nsnaps) past_look(t, t->now - 1); }
static void net_snap(timeline *t) {
    if (t->every < 1) t->every = 1;
    if (t->now % t->every) return;
    if (t->nsnaps >= TL_ONLINE_KEPT) {    // (the oldest quarter goes)
        int n = TL_ONLINE_KEPT / 4;
        for (int i = 0; i < n; i++) world_snap_free(t->snaps[i].s);
        memmove(t->snaps, t->snaps + n, sizeof *t->snaps * (size_t)(t->nsnaps -= n));
    }
    Uint64 t0 = SDL_GetTicksNS();
    snap(t);
    t->snap_ms += ((double)(SDL_GetTicksNS() - t0) / 1e6 - t->snap_ms) * 0.05;
    if (t->snap_ms > 1.0 * t->every && t->every < 8) t->every *= 2;   // (a big world: fewer)
}

net *tl_net(timeline *t) { return t ? t->net : NULL; }
void tl_set_net(timeline *t, net *n) {
    if (t->net == n) return;
    live_back(t);
    t->every = 1; t->snap_ms = 0;
    if (t->net) {                         // (what came over it isn't in the log: the time before can't be run again; it starts here)
        net_free(t->net);
        if (t->active) { drop_snaps_after(t, -1); t->nin = t->next = 0; journal_drop_from(t, 0); }
    }
    t->net = n;
    code_net(t->c, n);
    if (t->active) snap(t);
}
void tl_end(timeline *t) {
    tl_set_net(t, NULL);
    drop_snaps_after(t, -1);
    t->nin = t->next = 0;
    t->now = t->last = 0;
    journal_drop_from(t, 0);
    world_set_observer(t->w, NULL, NULL);
    t->active = false;
}

void tl_begin(timeline *t) {
    tl_end(t);
    gamemenu_forget(t->w);                // (options menus: as made, not as the last play left them)
    t->active = true;
    world_set_observer(t->w, journal_hear, t);
    code_set_time(t->c, 0);
    snap(t);
}

void tl_free(timeline *t) {
    if (!t) return;
    tl_end(t);
    free(t->snaps);
    free(t->in);
    free(t->j);
    free(t);
}

// going on from before the furthest tick: what came after is another branch, dropped
static void branch(timeline *t) {
    if (t->now >= t->last) return;
    while (t->nin && t->in[t->nin - 1].tick >= t->now) t->nin--;
    t->next = t->nin;
    int j = t->nj;
    while (j && t->j[j - 1].tick >= t->now) j--;   // (the future's entries)
    journal_drop_from(t, j);
    drop_snaps_after(t, t->now);
    t->last = t->now;
}

void tl_key(timeline *t, const char *key, bool down, int player) {
    if (!t->active) return;
    if (t->net) {                         // (ours are our player's; not logged)
        if (!net_me(t->net) || net_watching(t->net)) return;   // (who watches has none)
        live_in(t);
        t->inside = true; code_key(t->c, key, down, net_me(t->net)); t->inside = false;
        live_out(t);
        return;
    }
    branch(t);
    if (t->nin == t->capin) { t->capin = t->capin ? t->capin * 2 : 256; t->in = realloc(t->in, sizeof *t->in * t->capin); }
    tl_input *i = &t->in[t->nin++];
    i->tick = t->now; i->down = down; i->player = player;
    SDL_strlcpy(i->key, key, sizeof i->key);
    t->next = t->nin;                     // given now: not again before the tick
    t->inside = true; code_key(t->c, key, down, player); t->inside = false;
}

// a tick: the logged keys that came before it, then the systems
static void run_tick(timeline *t) {
    journal_finish(t);
    t->inside = true;
    journal_apply(t);
    while (t->next < t->nin && t->in[t->next].tick <= t->now) {
        const tl_input *i = &t->in[t->next++];
        code_key(t->c, i->key, i->down, i->player);
    }
    code_set_time(t->c, (double)t->now * TL_DT);
    code_tick(t->c, TL_DT);
    t->inside = false;
    t->now++;
    if (t->now > t->last) t->last = t->now;
    if (t->now % TL_SNAP_EVERY == 0) snap(t);
}

void tl_ticks(timeline *t, int n) {
    if (!t || !t->active || n < 1) return;
    live_in(t);
    world_snap *aside = t->live;          // (the ticks: as if nobody looked)
    t->live = NULL;
    for (int i = 0; i < n; i++) {
        tl_tick(t);
        if (aside && !t->net) break;      // (the session ended: here, paused)
    }
    if (aside && t->net) { t->live = aside; live_out(t); } else if (aside) world_snap_free(aside);
}
void tl_tick(timeline *t) {
    if (!t->active) return;
    if (t->net) {
        if (net_state(t->net) == NET_ENDED) tl_set_net(t, NULL);
        else {
            t->inside = true;
            if (net_state(t->net) == NET_JOINING) net_pump(t->net);
            else {
                code_set_time(t->c, (double)t->now * TL_DT);
                code_settings_net(t->c);
                code_tick(t->c, TL_DT);
                net_tick(t->net, TL_DT);
                t->last = ++t->now;
                net_snap(t);
            }
            t->inside = false;
            return;
        }
    }
    branch(t);
    run_tick(t);
}

void tl_seek(timeline *t, int64_t tick) {
    if (!t->active || !t->nsnaps) return;
    if (t->net) { past_look(t, tick); return; }
    if (tick < t->snaps[0].tick) tick = t->snaps[0].tick;   // (after a session online: from its end on)
    if (tick < 0) tick = 0;
    if (tick > t->last) tick = t->last;
    if (tick == t->now) return;
    journal_finish(t);
    int s = t->nsnaps - 1;                // the last snapshot at or before the tick
    while (s > 0 && t->snaps[s].tick > tick) s--;
    if (tick < t->now || t->snaps[s].tick > t->now) {   // (forward and no snapshot between: just run on)
        t->inside = true; world_restore(t->w, t->snaps[s].s); t->inside = false;
        t->now = t->snaps[s].tick;
        int jl = 0, jh = t->nj;           // the first journal entry at or after it
        while (jl < jh) { int m = (jl + jh) / 2; if (t->j[m].tick < t->now) jl = m + 1; else jh = m; }
        t->jnext = jl;
        int lo = 0, hi = t->nin;          // the first input at or after it
        while (lo < hi) { int m = (lo + hi) / 2; if (t->in[m].tick < t->now) lo = m + 1; else hi = m; }
        t->next = lo;
    }
    int64_t last = t->last;
    code_quiet(t->c, true);               // (rp_log said it the first time)
    while (t->now < tick) run_tick(t);
    code_quiet(t->c, false);
    t->last = last;
    code_set_time(t->c, (double)t->now * TL_DT);
}

void tl_hash_text(uint64_t h, char out[17]) { SDL_snprintf(out, 17, "%016llx", (unsigned long long)h); }

bool tl_save(timeline *t, const char *path, const char *world_name) {
    char hash[17];
    tl_hash_text(world_hash(t->w), hash);
    value v = value_obj(), list = value_list();
    value_set(&v, "world", value_str(world_name ? world_name : ""));
    value_set(&v, "ticks", value_num((double)t->now));
    value_set(&v, "hash", value_str(hash));
    for (int i = 0; i < t->nin && t->in[i].tick < t->now; i++) {
        value e = value_list();
        value_push(&e, value_num((double)t->in[i].tick));
        value_push(&e, value_str(t->in[i].key));
        value_push(&e, value_bool(t->in[i].down));
        value_push(&e, value_num(t->in[i].player));
        value_push(&list, e);
    }
    value_set(&v, "inputs", list);
    journal_finish(t);
    value jl = value_list();
    for (int i = 0; i < t->nj && t->j[i].tick < t->now; i++) {   // [tick, op, path, kind?, value?]
        const tl_entry *e = &t->j[i];
        if (!e->op) continue;
        value x = value_list();
        value_push(&x, value_num((double)e->tick));
        value_push(&x, value_str(e->op == 'a' ? "add" : e->op == 'r' ? "remove" : e->op == 's' ? "set" : "unset"));
        value_push(&x, value_str(e->path));
        if (e->op == 's' || e->op == 'u') value_push(&x, value_str(e->kind));
        if (e->op == 's') value_push(&x, value_copy(&e->v));
        value_push(&jl, x);
    }
    if (jl.count) value_set(&v, "journal", jl); else value_free(&jl);
    char *text = value_write(&v);
    value_free(&v);
    bool ok = text && SDL_SaveFile(path, text, strlen(text));
    free(text);
    return ok;
}

bool tl_replay_open(timeline *t, const char *path, uint64_t *expected, char *err, int errcap) {
    size_t n;
    char *text = SDL_LoadFile(path, &n);
    if (!text) { SDL_snprintf(err, errcap, "%s: %s", path, SDL_GetError()); return false; }
    value v;
    char perr[256];
    bool ok = value_parse(text, &v, perr, sizeof perr);
    SDL_free(text);
    if (!ok) { SDL_snprintf(err, errcap, "%s: %s", path, perr); return false; }
    const value *ticks = value_get(&v, "ticks"), *hash = value_get(&v, "hash"), *inputs = value_get(&v, "inputs");
    if (!ticks || ticks->kind != V_NUM || !inputs || inputs->kind != V_LIST) {
        SDL_snprintf(err, errcap, "%s: ticks and inputs expected", path);
        value_free(&v);
        return false;
    }
    *expected = hash && hash->kind == V_STR ? strtoull(hash->s, NULL, 16) : 0;
    tl_begin(t);
    for (int i = 0; i < inputs->count; i++) {
        const value *e = &inputs->items[i];
        if (e->kind != V_LIST || e->count < 3 || e->items[0].kind != V_NUM || e->items[1].kind != V_STR || e->items[2].kind != V_BOOL) {
            SDL_snprintf(err, errcap, "%s: inputs[%d]: [tick, \"key\", down, player] expected", path, i);
            value_free(&v);
            return false;
        }
        if (t->nin == t->capin) { t->capin = t->capin ? t->capin * 2 : 256; t->in = realloc(t->in, sizeof *t->in * t->capin); }
        tl_input *in = &t->in[t->nin++];
        in->tick = (int64_t)e->items[0].n;
        SDL_strlcpy(in->key, e->items[1].s, sizeof in->key);
        in->down = e->items[2].b;
        in->player = e->count > 3 && e->items[3].kind == V_NUM ? (int)e->items[3].n : 1;
    }
    const value *jr = value_get(&v, "journal");
    for (int i = 0; jr && jr->kind == V_LIST && i < jr->count; i++) {
        const value *x = &jr->items[i];
        if (x->kind != V_LIST || x->count < 3 || x->items[0].kind != V_NUM || x->items[1].kind != V_STR || x->items[2].kind != V_STR) continue;
        const char *op = x->items[1].s;
        char c = !strcmp(op, "add") ? 'a' : !strcmp(op, "remove") ? 'r' : !strcmp(op, "set") ? 's' : !strcmp(op, "unset") ? 'u' : 0;
        if (!c || ((c == 's' || c == 'u') && (x->count < 4 || x->items[3].kind != V_STR)) || (c == 's' && x->count < 5)) continue;
        if (t->nj == t->capj) { t->capj = t->capj ? t->capj * 2 : 64; t->j = realloc(t->j, sizeof *t->j * t->capj); }
        tl_entry *e = &t->j[t->nj++];
        memset(e, 0, sizeof *e);
        e->tick = (int64_t)x->items[0].n; e->op = c; e->path = SDL_strdup(x->items[2].s);
        if (c == 's' || c == 'u') SDL_strlcpy(e->kind, x->items[3].s, sizeof e->kind);
        if (c == 's') e->v = value_copy(&x->items[4]);
    }
    t->jnext = 0;
    int64_t end = (int64_t)ticks->n;
    value_free(&v);
    t->last = end;                        // (the log reaches it: seek runs there)
    t->now = 0;
    if (err && errcap) err[0] = 0;
    return true;
}
bool tl_replay_tick(timeline *t) {        // the next tick of it, as it was played (its sounds too); false: none left
    if (t->now >= t->last) return false;
    run_tick(t);
    return true;
}
bool tl_replay(timeline *t, const char *path, uint64_t *expected, uint64_t *got, char *err, int errcap) {
    if (!tl_replay_open(t, path, expected, err, errcap)) return false;
    code_quiet(t->c, true);
    while (tl_replay_tick(t)) {}
    code_quiet(t->c, false);
    *got = world_hash(t->w);
    return true;
}
