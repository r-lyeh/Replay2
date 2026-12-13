// clipevents.c: see clipevents.h
#include "clipevents.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

char *clip_events_file(const char *model, char *out, int cap) { SDL_snprintf(out, (size_t)cap, "%s@events.json5", model); return out; }

static double clipev__fps(const value *v) { const value *f = value_get(v, "fps"); return f && f->kind == V_NUM && f->n > 0 ? f->n : 1; }
static int clipev__add(const value *l, double per, double from, double len, clip_event *out, int n, int max) {
    for (int i = 0; l && l->kind == V_LIST && i < l->count && n < max; i++) {
        const value *e = &l->items[i];
        if (e->kind != V_LIST || e->count < 2 || e->items[0].kind != V_NUM || e->items[1].kind != V_STR || !e->items[1].s[0]) continue;
        double t = e->items[0].n / per;
        if (t < 0 || t > len + 1e-4) continue;
        out[n++] = (clip_event){ from + t, e->items[1].s, e->count > 2 && e->items[2].kind == V_OBJ ? &e->items[2] : NULL };
    }
    return n;
}
int clip_events_of(const value *v, const mesh_data *m, int clip, clip_event *out, int max) {
    const mesh_anim *A = m ? m->anim : NULL;
    if (!v || v->kind != V_OBJ || !A || clip < 0 || clip >= A->nclips) return 0;
    double per = clipev__fps(v);
    int n = 0;
    for (int i = 0; i < v->count; i++) {
        if (v->items[i].kind != V_LIST) continue;
        int c = mesh_clip_index(m, v->keys[i]);
        if (c < 0) continue;
        if (c == clip) n = clipev__add(&v->items[i], per, 0, A->clips[c].duration, out, n, max);
        else if (A->clips[c].src == clip) n = clipev__add(&v->items[i], per, A->clips[c].start, A->clips[c].duration, out, n, max);
    }
    return n;
}

bool clip_event_passed(double e, double len, bool loop, bool started, double was, double now, double dt) {
    double far = fmax(dt * 10, 0.02);
    bool round = false;
    if (!started && now == was) return false;   // (paused)
    if (!started && now < was && loop && len > 0 && was - now > len / 2 && now + len - was < far) { was -= len; round = true; }   // (the game wrapped it itself)
    else if (started || now < was || now - was > far) was = started ? now - dt - 1e-9 : now - dt;   // (a jump, or playing backwards)
    if (!loop || len <= 0) return e > was && e <= now;
    double k = floor((was - e) / len) + 1;   // (the first time round after was)
    return e + k * len > was && e + k * len <= now && (round || e + k * len > -1e-9);
}

static double clipev__round(double x) { return floor(x * 1000 + 0.5) / 1000; }
bool clip_event_edit(const char *model, const mesh_data *m, int clip, double t, const char *name, bool put, char *err, int cap) {
    const mesh_anim *A = m ? m->anim : NULL;
    char file[1300], why[200];
    if (err && cap) err[0] = 0;
    if (!A || clip < 0 || clip >= A->nclips || !name || !*name) return false;
    clip_events_file(model, file, sizeof file);
    char *old = SDL_LoadFile(file, NULL);
    value v = value_obj();
    if (old && !value_parse(old, &v, why, sizeof why)) { if (err) SDL_snprintf(err, (size_t)cap, "%s: %s", file, why); SDL_free(old); return false; }
    if (v.kind != V_OBJ) { value_free(&v); v = value_obj(); }
    double per = clipev__fps(&v);
    if (put) {
        int at = -1;
        for (int i = 0; i < v.count; i++) if (v.items[i].kind == V_LIST && mesh_clip_index(m, v.keys[i]) == clip) at = i;
        if (at < 0) { value_set(&v, A->clips[clip].name, value_list()); at = v.count - 1; }
        value e = value_list();
        value_push(&e, value_num(per > 1 ? floor(t * per + 0.5) : clipev__round(t)));
        value_push(&e, value_str(name));
        int i = 0;
        while (i < v.items[at].count && v.items[at].items[i].kind == V_LIST && v.items[at].items[i].count && v.items[at].items[i].items[0].kind == V_NUM && v.items[at].items[i].items[0].n <= e.items[0].n) i++;
        value_insert(&v.items[at], i, e);
    } else {
        int key = -1, which = -1;
        double best = 1e30;
        for (int i = 0; i < v.count; i++) {
            int c = v.items[i].kind == V_LIST ? mesh_clip_index(m, v.keys[i]) : -1;
            if (c < 0 || (c != clip && A->clips[c].src != clip)) continue;
            for (int k = 0; k < v.items[i].count; k++) {
                const value *e = &v.items[i].items[k];
                if (e->kind != V_LIST || e->count < 2 || e->items[0].kind != V_NUM || e->items[1].kind != V_STR || strcmp(e->items[1].s, name)) continue;
                double d = fabs(e->items[0].n / per + (c != clip ? A->clips[c].start : 0) - t);
                if (d < best) { best = d; key = i; which = k; }
            }
        }
        if (key >= 0) {
            value gone = value_take(&v.items[key], which);
            value_free(&gone);
            if (!v.items[key].count) value_del(&v, v.keys[key]);
        }
    }
    char *text = old ? value_patch(old, &v) : NULL;   // (its comments kept)
    if (!text) {                          // (it doesn't fit there: written anew, the comments at its top kept)
        size_t top = 0;
        while (old && (old[top] == '/' && old[top + 1] == '/')) { const char *nl = strchr(old + top, '\n'); if (!nl) break; top = (size_t)(nl - old) + 1; }
        char *body = value_write(&v);
        size_t bl = body ? strlen(body) : 0;
        text = body ? malloc(top + bl + 1) : NULL;
        if (text) { memcpy(text, old ? old : "", top); memcpy(text + top, body, bl + 1); }
        free(body);
    }
    bool ok = text && SDL_SaveFile(file, text, strlen(text));
    if (!ok && err) SDL_snprintf(err, (size_t)cap, "%s", SDL_GetError());
    free(text); SDL_free(old); value_free(&v);
    return ok;
}
