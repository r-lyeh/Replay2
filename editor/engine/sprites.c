// sprites.c: see sprites.h
#include "sprites.h"
#include "stage.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct spritefile { char file[1300]; SDL_Time mtime; Uint64 looked; bool ok; sprite_sheet s; } spritefile;
enum { SPRITE_FILES = 32 };
static spritefile spritefiles_[RP_CTXS][SPRITE_FILES];
static int nspritefiles_[RP_CTXS];

static void sprite__free(sprite_sheet *s) {
    for (int i = 0; i < s->na; i++) { for (int k = 0; k < s->a[i].n; k++) free(s->a[i].f[k].events); free(s->a[i].f); }
    free(s->a);
    memset(s, 0, sizeof *s);
}
static void sprite__ints(const value *l, int *out, int n) { for (int i = 0; l && l->kind == V_LIST && i < n && i < l->count; i++) if (l->items[i].kind == V_NUM) out[i] = (int)floor(l->items[i].n + 0.5); }
static bool sprite__read(const char *file, const char *name, sprite_sheet *s) {
    char err[200] = "can't be read";
    char *text = SDL_LoadFile(file, NULL);
    value o = value_null();
    bool ok = text && value_parse(text, &o, err, sizeof err) && o.kind == V_OBJ;
    SDL_free(text);
    if (!ok) { SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "%s: %s", file, err); value_free(&o); return false; }
    const value *sh = value_get(&o, "sheet"), *as = value_get(&o, "anims");
    const char *pic = sh && sh->kind == V_STR ? sh->s : "";
    const char *slash = strrchr(name, '/');   // (its picture: beside it, or from the world's top)
    if (pic[0] == '/') SDL_strlcpy(s->path, pic, sizeof s->path);
    else SDL_snprintf(s->path, sizeof s->path, "%.*s%s", slash ? (int)(slash - name) + 1 : 0, name, pic);
    int na = as && as->kind == V_LIST ? SDL_min(as->count, SPRITE_ANIMS) : 0;
    s->a = calloc((size_t)na + 1, sizeof *s->a);
    for (int i = 0; i < na; i++) {
        const value *nm = value_get(&as->items[i], "name"), *fs = value_get(&as->items[i], "frames");
        sprite_anim *a = &s->a[s->na++];
        SDL_strlcpy(a->name, nm && nm->kind == V_STR ? nm->s : "anim", sizeof a->name);
        int nf = fs && fs->kind == V_LIST ? SDL_min(fs->count, SPRITE_FRAMES) : 0;
        a->f = calloc((size_t)nf + 1, sizeof *a->f);
        for (int k = 0; k < nf; k++) {
            const value *f = &fs->items[k], *pv = value_get(f, "pause"), *h = value_get(f, "hits"), *j = value_get(f, "jump"), *ev = value_get(f, "events");
            sprite_frame *F = &a->f[a->n++];
            sprite__ints(value_get(f, "rect"), F->r, 4);
            sprite__ints(value_get(f, "pivot"), F->pivot, 2);
            F->pause = pv && pv->kind == V_NUM && pv->n >= 1 ? (int)pv->n : pv ? 1 : 100;
            for (int q = 0; h && h->kind == V_LIST && q < h->count && F->nhits < SPRITE_HITS; q++) sprite__ints(&h->items[q], F->hits[F->nhits++], 4);
            if (j && j->kind == V_NUM) SDL_snprintf(F->jump, sizeof F->jump, "%d", (int)j->n);
            else if (j && j->kind == V_STR) SDL_strlcpy(F->jump, j->s, sizeof F->jump);
            size_t len = 1;
            for (int q = 0; ev && ev->kind == V_LIST && q < ev->count; q++) if (ev->items[q].kind == V_STR) len += strlen(ev->items[q].s) + 1;
            if (len > 1) {
                F->events = calloc(len, 1);
                for (int q = 0; q < ev->count; q++) if (ev->items[q].kind == V_STR) { SDL_strlcat(F->events, ev->items[q].s, len); SDL_strlcat(F->events, "\n", len); }
            }
        }
    }
    value_free(&o);
    return s->na > 0;
}
const sprite_sheet *sprite_file(world *w, const char *name) {
    if (!w || !name || !*name) return NULL;
    char full[600], file[1300];
    if (name[0] == '/') SDL_strlcpy(full, name, sizeof full); else SDL_snprintf(full, sizeof full, "/assets/%s", name);
    SDL_snprintf(file, sizeof file, "%s%s", world_dir(w), full);
    spritefile *fs = spritefiles_[rp_ctx], *f = NULL;
    Uint64 now = SDL_GetTicks();
    for (int i = 0; i < nspritefiles_[rp_ctx] && !f; i++) if (!strcmp(fs[i].file, file)) f = &fs[i];
    if (f && now - f->looked < 500) return f->ok ? &f->s : NULL;
    if (!f) {
        if (nspritefiles_[rp_ctx] == SPRITE_FILES) {   // (the one looked at longest ago goes)
            int old = 0;
            for (int i = 1; i < SPRITE_FILES; i++) if (fs[i].looked < fs[old].looked) old = i;
            f = &fs[old];
            sprite__free(&f->s);
        } else f = &fs[nspritefiles_[rp_ctx]++];
        memset(f, 0, sizeof *f);
        SDL_strlcpy(f->file, file, sizeof f->file);
        f->mtime = -1;
    }
    f->looked = now;
    SDL_PathInfo info;
    SDL_Time mt = SDL_GetPathInfo(file, &info) ? info.modify_time : 0;
    if (mt == f->mtime) return f->ok ? &f->s : NULL;
    f->mtime = mt;
    sprite_sheet s = { 0 };
    if (sprite__read(file, full, &s)) { sprite__free(&f->s); f->s = s; f->ok = true; }   // (a bad edit keeps the last good one)
    else sprite__free(&s);
    return f->ok ? &f->s : NULL;
}
int sprite_find(const sprite_sheet *s, const char *anim) {
    if (!s) return -1;
    if (!anim || !*anim) return 0;
    for (int i = 0; i < s->na; i++) if (!strcmp(s->a[i].name, anim)) return i;
    return -1;
}
bool sprite_step(const sprite_sheet *s, int *anim, int *frame) {   // (Replay's anim.lua: "" the next, none after the last; a number; "name k")
    const sprite_frame *f = &s->a[*anim].f[*frame];
    if (!f->jump[0]) { if (*frame + 1 >= s->a[*anim].n) return false; ++*frame; return true; }
    char *end;
    long k = strtol(f->jump, &end, 10);
    if (*end) {
        char name[48];
        SDL_strlcpy(name, f->jump, sizeof name);
        char *sp = strrchr(name, ' ');
        k = sp ? strtol(sp + 1, &end, 10) : 1;
        if (sp && !*end && end != sp + 1) *sp = 0; else k = 1;
        int a = sprite_find(s, name);
        if (a < 0) return false;
        *anim = a;
    }
    *frame = k >= 1 && k <= s->a[*anim].n ? (int)k - 1 : 0;
    return s->a[*anim].n > 0;
}
static const char *sprite__str(const value *v, const char *k) { const value *x = v ? value_get(v, k) : NULL; return x && x->kind == V_STR ? x->s : ""; }
static double sprite__num(const value *v, const char *k, double d) { const value *x = v ? value_get(v, k) : NULL; return x && x->kind == V_NUM ? x->n : d; }
static bool sprite__bool(const value *v, const char *k) { const value *x = v ? value_get(v, k) : NULL; return x && x->kind == V_BOOL && x->b; }
bool sprite_shown(world *w, node_h n, const sprite_sheet **s, int *anim, int *frame, bool *flip, bool *smooth) {
    int ka = world_kind(w, "anim", false), ks = world_kind(w, "shown", false);
    const value *a = ka >= 0 && world_has(w, n, ka) ? world_get_value(w, n, ka) : NULL;
    const char *file = sprite__str(a, "file");
    if (!*file || !(*s = sprite_file(w, file))) return false;
    const value *sh = ks >= 0 && world_has(w, n, ks) ? world_get_value(w, n, ks) : NULL;
    int at = sh ? sprite_find(*s, sprite__str(sh, "anim")) : -1, k = at >= 0 ? (int)sprite__num(sh, "frame", 1) - 1 : 0;
    if (at < 0) at = sprite_find(*s, sprite__str(a, "play"));   // (not played yet: its first frame)
    if (at < 0) at = 0;
    if ((*s)->a[at].n < 1) return false;
    *anim = at; *frame = k >= 0 && k < (*s)->a[at].n ? k : 0;
    if (flip) *flip = sprite__bool(a, "flip");
    if (smooth) *smooth = sprite__bool(a, "smooth");
    return true;
}
