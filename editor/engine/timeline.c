// timeline.c: a play session's ticks, snapshots and input log (see timeline.h)
#include "timeline.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct tl_snap { int64_t tick; world_snap *s; } tl_snap;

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
};

timeline *tl_new(world *w, code *c) { timeline *t = calloc(1, sizeof *t); t->w = w; t->c = c; return t; }
code *tl_code(timeline *t) { return t->c; }
bool tl_active(timeline *t) { return t && t->active; }
int64_t tl_now(timeline *t) { return t->now; }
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
    t->snaps[t->nsnaps++] = (tl_snap){ t->now, world_snapshot(t->w) };
}

void tl_end(timeline *t) {
    drop_snaps_after(t, -1);
    t->nin = t->next = 0;
    t->now = t->last = 0;
    t->active = false;
}

void tl_begin(timeline *t) {
    tl_end(t);
    t->active = true;
    code_set_time(t->c, 0);
    snap(t);
}

void tl_free(timeline *t) {
    if (!t) return;
    tl_end(t);
    free(t->snaps);
    free(t->in);
    free(t);
}

// going on from before the furthest tick: what came after is another branch, dropped
static void branch(timeline *t) {
    if (t->now >= t->last) return;
    while (t->nin && t->in[t->nin - 1].tick >= t->now) t->nin--;
    t->next = t->nin;
    drop_snaps_after(t, t->now);
    t->last = t->now;
}

void tl_key(timeline *t, const char *key, bool down, int player) {
    if (!t->active) return;
    branch(t);
    if (t->nin == t->capin) { t->capin = t->capin ? t->capin * 2 : 256; t->in = realloc(t->in, sizeof *t->in * t->capin); }
    tl_input *i = &t->in[t->nin++];
    i->tick = t->now; i->down = down; i->player = player;
    SDL_strlcpy(i->key, key, sizeof i->key);
    t->next = t->nin;                     // given now: not again before the tick
    code_key(t->c, key, down, player);
}

// a tick: the logged keys that came before it, then the systems
static void run_tick(timeline *t) {
    while (t->next < t->nin && t->in[t->next].tick <= t->now) {
        const tl_input *i = &t->in[t->next++];
        code_key(t->c, i->key, i->down, i->player);
    }
    code_set_time(t->c, (double)t->now * TL_DT);
    code_tick(t->c, TL_DT);
    t->now++;
    if (t->now > t->last) t->last = t->now;
    if (t->now % TL_SNAP_EVERY == 0) snap(t);
}

void tl_tick(timeline *t) {
    if (!t->active) return;
    branch(t);
    run_tick(t);
}

void tl_seek(timeline *t, int64_t tick) {
    if (!t->active || !t->nsnaps) return;
    if (tick < 0) tick = 0;
    if (tick > t->last) tick = t->last;
    if (tick == t->now) return;
    int s = t->nsnaps - 1;                // the last snapshot at or before the tick
    while (s > 0 && t->snaps[s].tick > tick) s--;
    if (tick < t->now || t->snaps[s].tick > t->now) {   // (forward and no snapshot between: just run on)
        world_restore(t->w, t->snaps[s].s);
        t->now = t->snaps[s].tick;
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
    char *text = value_write(&v);
    value_free(&v);
    bool ok = text && SDL_SaveFile(path, text, strlen(text));
    free(text);
    return ok;
}

bool tl_replay(timeline *t, const char *path, uint64_t *expected, uint64_t *got, char *err, int errcap) {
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
    int64_t end = (int64_t)ticks->n;
    value_free(&v);
    t->last = end;                        // (the log reaches it: seek runs there)
    t->now = 0;
    code_quiet(t->c, true);
    while (t->now < end) run_tick(t);
    code_quiet(t->c, false);
    *got = world_hash(t->w);
    if (err && errcap) err[0] = 0;
    return true;
}
