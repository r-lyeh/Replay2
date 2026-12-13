// bullets.c: bullet patterns and stages (bullets.h): Replay's runtime/bullets.lua, step for step.
#include "bullets.h"
#include "rmath.h"      // (sin, exp, pow...: the same bits everywhere, as Replay's Lua run with them)
#include "value.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static const double D2R = 3.141592653589793 / 180;
static const char *const bullets__KINDS[] = { "ring", "fan", "random" }, *const SPRITES[] = { "dot", "spark", "shot" };
static const char *const PATHS[] = { "down", "sine", "dive", "zigzag", "sweep", "arc" };

void bul_pattern_defaults(bul_pattern *p) {
    memset(p, 0, sizeof *p);
    p->kind = BUL_FAN; p->count = 1; p->angle = 90; p->rate = 1; p->speed = 150; p->life = 8; p->size = 10;
    SDL_strlcpy(p->color, "#ff7ab0", sizeof p->color);
    p->split_at = 1;
}

int bul_pattern_of(const bul_def *d, const char *name) { for (int i = 0; name && i < d->npatterns; i++) if (!strcmp(d->patterns[i].name, name)) return i; return -1; }
int bul_enemy_of(const bul_def *d, const char *name) { for (int i = 0; name && i < d->nenemies; i++) if (!strcmp(d->enemies[i].name, name)) return i; return -1; }

unsigned bul_rgb(const char *c) {
    if (c && *c == '#') c++;
    unsigned v = 0;
    int n = 0;
    for (; c && *c && n < 6; c++, n++) {
        int h = *c >= '0' && *c <= '9' ? *c - '0' : *c >= 'a' && *c <= 'f' ? *c - 'a' + 10 : *c >= 'A' && *c <= 'F' ? *c - 'A' + 10 : -1;
        if (h < 0) break;
        v = v * 16 + h;
    }
    return n == 6 && (!c || !*c) ? v : 0xff7ab0;
}

void bul_field(const bul_def *d, double *w, double *h) {
    double fw = d && d->has_field ? d->field_w : 800, fh = d && d->has_field ? d->field_h : 600;
    *w = fw > 160 ? fw : 160;
    *h = fh > 120 ? fh : 120;
}

// ---- the file ----------------------------------------------------------------------------------------------------

static double bullets__num(const value *o, const char *k, double def) { const value *v = value_get(o, k); return v && v->kind == V_NUM ? v->n : def; }
static void bullets__str(const value *o, const char *k, char *out, int cap) { const value *v = value_get(o, k); if (v && v->kind == V_STR) SDL_strlcpy(out, v->s, cap); }
static int pick(const value *o, const char *k, const char *const *names, int n, int def) {
    const value *v = value_get(o, k);
    if (v && v->kind == V_STR) for (int i = 0; i < n; i++) if (!strcmp(v->s, names[i])) return i;
    return def;
}

bool bul_parse(bul_def *d, const char *json5, char *err, int errcap) {
    memset(d, 0, sizeof *d);
    value o;
    char e[160];
    if (!value_parse(json5, &o, e, sizeof e)) { if (err) SDL_snprintf(err, errcap, "%s", e); return false; }
    const value *l = value_get(&o, "patterns");
    for (int i = 0; l && l->kind == V_LIST && i < l->count && d->npatterns < BUL_PATTERNS; i++) {
        const value *pv = &l->items[i];
        bul_pattern *p = &d->patterns[d->npatterns++];
        bul_pattern_defaults(p);
        bullets__str(pv, "name", p->name, sizeof p->name);
        p->kind = pick(pv, "kind", bullets__KINDS, 3, BUL_FAN);
        p->sprite = pick(pv, "sprite", SPRITES, 3, BUL_DOT);
        p->count = (int)bullets__num(pv, "count", 1);
        p->spread = bullets__num(pv, "spread", 0); p->angle = bullets__num(pv, "angle", 90); p->spin = bullets__num(pv, "spin", 0);
        p->rate = bullets__num(pv, "rate", 1); p->volleys = bullets__num(pv, "volleys", 0); p->delay = bullets__num(pv, "delay", 0);
        p->speed = bullets__num(pv, "speed", 150); p->accel = bullets__num(pv, "accel", 0); p->curve = bullets__num(pv, "curve", 0);
        p->life = bullets__num(pv, "life", 8); p->size = bullets__num(pv, "size", 10);
        const value *a = value_get(pv, "aim");
        p->aim = a && a->kind == V_BOOL && a->b;
        bullets__str(pv, "color", p->color, sizeof p->color);
        const value *sp = value_get(pv, "split");
        if (sp && sp->kind == V_OBJ) { p->split_at = bullets__num(sp, "at", 1); bullets__str(sp, "pattern", p->split_pattern, sizeof p->split_pattern); }
    }
    l = value_get(&o, "enemies");
    for (int i = 0; l && l->kind == V_LIST && i < l->count && d->nenemies < BUL_ENEMIES; i++) {
        const value *ev = &l->items[i];
        bul_enemy *en = &d->enemies[d->nenemies++];
        memset(en, 0, sizeof *en);
        bullets__str(ev, "name", en->name, sizeof en->name);
        en->hp = bullets__num(ev, "hp", 3); en->score = bullets__num(ev, "score", 0); en->size = bullets__num(ev, "size", 40); en->speed = bullets__num(ev, "speed", 140);
        bullets__str(ev, "pattern", en->pattern, sizeof en->pattern);
    }
    l = value_get(&o, "waves");
    for (int i = 0; l && l->kind == V_LIST && i < l->count && d->nwaves < BUL_WAVES; i++) {
        const value *wv = &l->items[i];
        bul_wave *w = &d->waves[d->nwaves++];
        memset(w, 0, sizeof *w);
        w->at = bullets__num(wv, "at", 0); w->count = (int)bullets__num(wv, "count", 1); w->gap = bullets__num(wv, "gap", 0);
        w->x = bullets__num(wv, "x", 0); w->spacing = bullets__num(wv, "spacing", 0);
        const value *y = value_get(wv, "y");
        if (y && y->kind == V_NUM) { w->has_y = true; w->y = y->n; }
        w->path = pick(wv, "path", PATHS, 6, BUL_DOWN);
        const value *m = value_get(wv, "mirror");
        w->mirror = m && m->kind == V_BOOL && m->b;
        bullets__str(wv, "enemy", w->enemy, sizeof w->enemy);
        bullets__str(wv, "pattern", w->pattern, sizeof w->pattern);
    }
    const value *b = value_get(&o, "boss");
    if (b && b->kind == V_OBJ) {
        d->has_boss = true;
        d->boss_hp = bullets__num(b, "hp", 300); d->boss_size = bullets__num(b, "size", 150); d->boss_score = bullets__num(b, "score", 0);
        const value *ps = value_get(b, "phases");
        for (int i = 0; ps && ps->kind == V_LIST && i < ps->count && d->nphases < BUL_PHASES; i++) {
            bul_phase *ph = &d->phases[d->nphases++];
            memset(ph, 0, sizeof *ph);
            ph->hp = bullets__num(&ps->items[i], "hp", 1);
            const value *pl = value_get(&ps->items[i], "patterns");
            for (int k = 0; pl && pl->kind == V_LIST && k < pl->count && ph->n < BUL_PHASE_PATTERNS; k++)
                if (pl->items[k].kind == V_STR) SDL_strlcpy(ph->patterns[ph->n++], pl->items[k].s, 32);
        }
    }
    const value *f = value_get(&o, "field");
    if (f && f->kind == V_OBJ) { d->has_field = true; d->field_w = bullets__num(f, "w", 800); d->field_h = bullets__num(f, "h", 600); }
    value_free(&o);
    return true;
}

bool bul_load(bul_def *d, const char *path, char *err, int errcap) {
    char *t = SDL_LoadFile(path, NULL);
    if (!t) { if (err) SDL_snprintf(err, errcap, "%s", SDL_GetError()); memset(d, 0, sizeof *d); return false; }
    bool ok = bul_parse(d, t, err, errcap);
    SDL_free(t);
    return ok;
}

static double bullets__r4(double v) { return round(v * 10000) / 10000; }

char *bul_write(const bul_def *d) {       // (what differs from the defaults only, as Replay's files)
    value o = value_obj(), ps = value_list(), es = value_list(), ws = value_list();
    bul_pattern def;
    bul_pattern_defaults(&def);
    for (int i = 0; i < d->npatterns; i++) {
        const bul_pattern *p = &d->patterns[i];
        value v = value_obj();
        value_set(&v, "name", value_str(p->name));
        value_set(&v, "kind", value_str(bullets__KINDS[p->kind]));
#define N(f) if (p->f != def.f) value_set(&v, #f, value_num(bullets__r4(p->f)))
        N(count); N(spread); N(angle); N(spin); N(rate); N(volleys); N(delay); N(speed); N(accel); N(curve); N(life); N(size);
#undef N
        if (p->aim) value_set(&v, "aim", value_bool(true));
        value_set(&v, "color", value_str(p->color));
        if (p->sprite != BUL_DOT) value_set(&v, "sprite", value_str(SPRITES[p->sprite]));
        if (p->split_pattern[0]) {
            value s = value_obj();
            value_set(&s, "at", value_num(bullets__r4(p->split_at)));
            value_set(&s, "pattern", value_str(p->split_pattern));
            value_set(&v, "split", s);
        }
        value_push(&ps, v);
    }
    for (int i = 0; i < d->nenemies; i++) {
        const bul_enemy *e = &d->enemies[i];
        value v = value_obj();
        value_set(&v, "name", value_str(e->name));
        value_set(&v, "hp", value_num(bullets__r4(e->hp)));
        value_set(&v, "score", value_num(bullets__r4(e->score)));
        value_set(&v, "size", value_num(bullets__r4(e->size)));
        value_set(&v, "speed", value_num(bullets__r4(e->speed)));
        value_set(&v, "pattern", value_str(e->pattern));
        value_push(&es, v);
    }
    for (int i = 0; i < d->nwaves; i++) {
        const bul_wave *w = &d->waves[i];
        value v = value_obj();
        value_set(&v, "at", value_num(bullets__r4(w->at)));
        value_set(&v, "enemy", value_str(w->enemy));
        value_set(&v, "count", value_num(w->count));
        if (w->gap) value_set(&v, "gap", value_num(bullets__r4(w->gap)));
        value_set(&v, "path", value_str(PATHS[w->path]));
        value_set(&v, "x", value_num(bullets__r4(w->x)));
        if (w->has_y) value_set(&v, "y", value_num(bullets__r4(w->y)));
        if (w->spacing) value_set(&v, "spacing", value_num(bullets__r4(w->spacing)));
        if (w->mirror) value_set(&v, "mirror", value_bool(true));
        if (w->pattern[0]) value_set(&v, "pattern", value_str(w->pattern));
        value_push(&ws, v);
    }
    value_set(&o, "patterns", ps);
    value_set(&o, "enemies", es);
    value_set(&o, "waves", ws);
    if (d->has_boss) {
        value b = value_obj(), phs = value_list();
        value_set(&b, "hp", value_num(bullets__r4(d->boss_hp)));
        value_set(&b, "size", value_num(bullets__r4(d->boss_size)));
        value_set(&b, "score", value_num(bullets__r4(d->boss_score)));
        for (int i = 0; i < d->nphases; i++) {
            value ph = value_obj(), pl = value_list();
            value_set(&ph, "hp", value_num(bullets__r4(d->phases[i].hp)));
            for (int k = 0; k < d->phases[i].n; k++) value_push(&pl, value_str(d->phases[i].patterns[k]));
            value_set(&ph, "patterns", pl);
            value_push(&phs, ph);
        }
        value_set(&b, "phases", phs);
        value_set(&o, "boss", b);
    }
    if (d->has_field) {
        value f = value_obj();
        value_set(&f, "w", value_num(bullets__r4(d->field_w)));
        value_set(&f, "h", value_num(bullets__r4(d->field_h)));
        value_set(&o, "field", f);
    }
    char *body = value_write(&o);
    value_free(&o);
    const char *head = "// bullet patterns, ships, waves and a boss (plugins/bullets; editor/engine/bullets.h says what each field is)\n";
    size_t nh = strlen(head), nb = strlen(body);
    char *t = malloc(nh + nb + 1);
    memcpy(t, head, nh);
    memcpy(t + nh, body, nb + 1);
    free(body);
    return t;
}

bool bul_save(const bul_def *d, const char *path) {
    char *t = bul_write(d);
    bool ok = SDL_SaveFile(path, t, strlen(t));
    free(t);
    return ok;
}

// ---- the bullets -----------------------------------------------------------------------------------------------

void bul_new(bul_state *st, long long seed) { memset(st, 0, sizeof *st); st->seed = seed; }
void bul_free(bul_state *st) { free(st->em); free(st->b); memset(st, 0, sizeof *st); }

static double bullets__rnd(bul_state *st) {
    st->seed = (st->seed * 1103515245 + 12345) % 2147483648LL;
    return (double)st->seed / 2147483648.0;
}

void bul_emit(bul_state *st, int pattern, double x, double y, int owner) {
    if (st->nem == st->capem) { st->capem = st->capem ? st->capem * 2 : 16; st->em = realloc(st->em, st->capem * sizeof *st->em); }
    st->em[st->nem++] = (bul_emitter){ pattern, x, y, 0, 0, owner };
}

void bul_stop(bul_state *st, int owner) {
    int k = 0;
    for (int i = 0; i < st->nem; i++) if (st->em[i].owner != owner) st->em[k++] = st->em[i];
    st->nem = k;
}

static void add_bullet(bul_state *st, double x, double y, double a, double v, int pat) {
    if (st->nb == st->capb) { st->capb = st->capb ? st->capb * 2 : 256; st->b = realloc(st->b, st->capb * sizeof *st->b); }
    st->b[st->nb++] = (bul_bullet){ x, y, a, v, 0, -1, pat };
}

void bul_volley(const bul_def *d, bul_state *st, int pat, double x, double y, double tx, double ty, double turn) {
    if (pat < 0 || pat >= d->npatterns) return;
    const bul_pattern *p = &d->patterns[pat];
    int n = p->count > 1 ? p->count : 1;
    double a0 = p->aim ? rp_atan2(ty - y, tx - x) / D2R : p->angle;
    a0 = a0 + turn;
    for (int i = 1; i <= n; i++) {
        double a;
        if (p->kind == BUL_RING) a = a0 + 360.0 * (i - 1) / n;
        else if (p->kind == BUL_RANDOM) a = a0 + (bullets__rnd(st) - 0.5) * p->spread;
        else a = n == 1 ? a0 : (a0 - p->spread / 2 + p->spread * (i - 1) / (n - 1));
        add_bullet(st, x, y, a, p->speed, pat);
    }
}

void bul_step(const bul_def *d, bul_state *st, double dt, double tx, double ty) {
    st->t += dt;
    for (int i = st->nem - 1; i >= 0; i--) {
        bul_emitter *e = &st->em[i];
        if (e->pat < 0 || e->pat >= d->npatterns) { memmove(st->em + i, st->em + i + 1, (st->nem - i - 1) * sizeof *st->em); st->nem--; continue; }
        const bul_pattern *p = &d->patterns[e->pat];
        e->t += dt;
        double rate = p->rate > 0.01 ? p->rate : 0.01, vol = p->volleys;
        while (e->t >= p->delay + e->fired / rate && (vol <= 0 || e->fired < vol)) {
            double at = p->delay + e->fired / rate;
            bul_volley(d, st, e->pat, e->x, e->y, tx, ty, p->spin * at);
            e = &st->em[i];               // (bul_volley doesn't move the emitters; kept for clarity)
            e->fired++;
        }
        if (vol > 0 && e->fired >= vol) { memmove(st->em + i, st->em + i + 1, (st->nem - i - 1) * sizeof *st->em); st->nem--; }
    }
    double fw, fh;
    bul_field(d, &fw, &fh);
    double hw = fw / 2 + 40, hh = fh / 2 + 40;
    bul_pattern def;
    bul_pattern_defaults(&def);
    struct { int pat; double x, y; } born[256];
    int nborn = 0, keep = 0;
    for (int i = 0; i < st->nb; i++) {
        bul_bullet b = st->b[i];
        const bul_pattern *p = b.pat >= 0 && b.pat < d->npatterns ? &d->patterns[b.pat] : &def;
        b.age += dt;
        b.v = fmax(0, fmin(1200, b.v + p->accel * dt));
        b.a = b.a + p->curve * dt;
        b.x = b.x + rp_cos(b.a * D2R) * b.v * dt;
        b.y = b.y + rp_sin(b.a * D2R) * b.v * dt;
        bool alive = b.age < p->life && b.x > -hw && b.x < hw && b.y > -hh && b.y < hh;
        if (b.fade >= 0) { b.fade -= dt; alive = alive && b.fade > 0; }
        if (alive && b.fade < 0 && p->split_pattern[0] && b.age >= p->split_at) {
            int q = bul_pattern_of(d, p->split_pattern);
            if (q >= 0 && &d->patterns[q] != p && nborn < 256) { born[nborn].pat = q; born[nborn].x = b.x; born[nborn].y = b.y; nborn++; }
            alive = false;
        }
        if (alive) st->b[keep++] = b;
    }
    st->nb = keep;
    for (int i = 0; i < nborn; i++) bul_volley(d, st, born[i].pat, born[i].x, born[i].y, tx, ty, 0);
}

bool bul_hit(const bul_def *d, bul_state *st, double x, double y, double r) {
    for (int i = 0; i < st->nb; i++) {
        bul_bullet *b = &st->b[i];
        if (b->fade >= 0) continue;
        double size = b->pat >= 0 && b->pat < d->npatterns ? d->patterns[b->pat].size : 10;
        double rr = r + size * 0.35, dx = b->x - x, dy = b->y - y;
        if (dx * dx + dy * dy < rr * rr) { memmove(st->b + i, st->b + i + 1, (st->nb - i - 1) * sizeof *st->b); st->nb--; return true; }
    }
    return false;
}

#define FADE 0.8
void bul_clear(bul_state *st, double fade) {
    if (fade <= 0) { st->nb = 0; return; }
    for (int i = 0; i < st->nb; i++) st->b[i].fade = st->b[i].fade >= 0 ? fmin(st->b[i].fade, fade) : fade;
}
double bul_alpha(const bul_bullet *b) { return b->fade >= 0 ? fmax(0, fmin(1, b->fade / FADE)) : 1; }

void bul_path(int name, double t, double x0, double y0, bool has_y0, double s, double fw, double fh, double *x, double *y) {
    double top = -fh / 2 - 30;
    if (name == BUL_SINE) { *x = x0 + rp_sin(t * 2) * 120; *y = top + t * s; }
    else if (name == BUL_DIVE) {
        double yy = top + t * s, k = fmax(0, yy) / (fh / 2);
        *x = x0 + (0 - x0) * fmin(1, k) * 0.6 + (x0 < 0 ? -1 : 1) * k * k * 180;
        *y = yy;
    } else if (name == BUL_ZIGZAG) {
        double ph = fmod(t * s / 160, 2);
        if (ph < 0) ph += 2;
        *x = x0 + (ph < 1 ? ph : 2 - ph) * 160 - 80;
        *y = top + t * s * 0.8;
    } else if (name == BUL_SWEEP) {
        double dir = x0 < 0 ? 1 : -1;
        *x = (x0 < 0 ? -fw / 2 - 30 : fw / 2 + 30) + dir * t * s;
        *y = has_y0 ? y0 : -fh / 4;
    } else if (name == BUL_ARC) {
        double a = fmin(3.141592653589793, t * s / 260);
        *x = x0 + (1 - rp_cos(a)) * 130 * (x0 < 0 ? 1 : -1);
        *y = top + rp_sin(a) * fh * 0.57 - fmax(0, t * s / 260 - 3.141592653589793) * 260;
    } else { *x = x0; *y = top + t * s; }
}

static bool path_done(double x, double y, double fw, double fh) { return y > fh / 2 + 60 || y < -fh / 2 - 80 || x < -fw / 2 - 80 || x > fw / 2 + 80; }

// ---- the stage ---------------------------------------------------------------------------------------------------

void bul_stage_new(const bul_def *d, bul_stage *sg, long long seed) {
    (void)d;
    memset(sg, 0, sizeof *sg);
    bul_new(&sg->bul, seed);
}
void bul_stage_free(bul_stage *sg) { bul_free(&sg->bul); free(sg->ships); memset(sg, 0, sizeof *sg); }

static double waves_end(const bul_def *d) {
    double last = 0;
    for (int i = 0; i < d->nwaves; i++) last = fmax(last, d->waves[i].at + (d->waves[i].count - 1) * d->waves[i].gap);
    return last;
}

void bul_stage_kill(bul_stage *sg, int i) {
    if (i < 0 || i >= sg->nships) return;
    bul_stop(&sg->bul, sg->ships[i].id);
    memmove(sg->ships + i, sg->ships + i + 1, (sg->nships - i - 1) * sizeof *sg->ships);
    sg->nships--;
}

int bul_stage_step(const bul_def *d, bul_stage *sg, double dt, double tx, double ty) {
    int ev = 0;
    double fw, fh;
    bul_field(d, &fw, &fh);
    double t0 = sg->t;
    sg->t += dt;
    if (sg->mode == BUL_WAVES_MODE) {
        for (int wi = 0; wi < d->nwaves; wi++) {
            const bul_wave *wv = &d->waves[wi];
            for (int i = 1; i <= wv->count; i++) {
                double at = wv->at + (i - 1) * wv->gap;
                if ((at > t0 && at <= sg->t) || (t0 == 0 && at == 0)) {
                    int e = bul_enemy_of(d, wv->enemy);
                    if (e < 0) continue;
                    const bul_enemy *en = &d->enemies[e];
                    double x = wv->x + (i - 1) * wv->spacing;
                    if (wv->mirror && i % 2 == 0) x = -x;
                    sg->next_id++;
                    double y = -fh / 2 - 30;
                    if (sg->nships == sg->capships) { sg->capships = sg->capships ? sg->capships * 2 : 16; sg->ships = realloc(sg->ships, sg->capships * sizeof *sg->ships); }
                    sg->ships[sg->nships++] = (bul_ship){ sg->next_id, e, wv->path, x, wv->y, x, y, 0, en->hp, en->size, en->speed, 0, wv->has_y };
                    bul_emit(&sg->bul, bul_pattern_of(d, wv->pattern[0] ? wv->pattern : en->pattern), x, y, sg->next_id);
                    if (i == 1) { sg->wave = wi + 1; ev |= 1; }
                }
            }
        }
        if (sg->t > waves_end(d) + 1 && sg->nships == 0) {
            if (d->has_boss) {
                sg->has_boss = true;
                sg->bx = 0; sg->by = -fh / 2 - 120; sg->bhp = sg->bmax = d->boss_hp; sg->bsize = d->boss_size;
                sg->bt = 0; sg->phase = 0; sg->in_ = false; sg->sway = 0; sg->bhit = 0;
                sg->mode = BUL_BOSS_MODE;
                ev |= 2;
            } else { sg->mode = BUL_DONE_MODE; ev |= 16; }
        }
    }
    for (int i = sg->nships - 1; i >= 0; i--) {
        bul_ship *s = &sg->ships[i];
        s->t += dt;
        s->hit = fmax(0, s->hit - dt);
        bul_path(s->path, s->t, s->x0, s->y0, s->has_y0, s->speed, fw, fh, &s->x, &s->y);
        for (int k = 0; k < sg->bul.nem; k++) if (sg->bul.em[k].owner == s->id) { sg->bul.em[k].x = s->x; sg->bul.em[k].y = s->y + 14; }
        if (path_done(s->x, s->y, fw, fh) && s->t > 1) bul_stage_kill(sg, i);
    }
    if (sg->has_boss && sg->bhp > 0) {
        sg->bt += dt;
        sg->bhit = fmax(0, sg->bhit - dt);
        double px = 0, py = -fh / 2 + 130;
        if (!sg->in_ && sg->by < py) sg->by = fmin(py, sg->by + 70 * dt);
        else {
            sg->in_ = true;
            sg->sway += dt;
            sg->bx = px + rp_sin(sg->sway * 0.45) * fw * 0.21;
            sg->by = py + rp_sin(sg->sway * 0.8) * 22;
            int want = 0;
            for (int pi = 0; pi < d->nphases; pi++) if (sg->bhp / sg->bmax <= d->phases[pi].hp + 1e-6) want = pi + 1;
            if (want != sg->phase) {
                bul_stop(&sg->bul, -1);
                bul_clear(&sg->bul, FADE);
                if (want > 0)
                    for (int k = 0; k < d->phases[want - 1].n; k++)
                        bul_emit(&sg->bul, bul_pattern_of(d, d->phases[want - 1].patterns[k]), sg->bx, sg->by, -1);
                ev |= 4;
                sg->phase = want;
            }
        }
        for (int k = 0; k < sg->bul.nem; k++) if (sg->bul.em[k].owner == -1) { sg->bul.em[k].x = sg->bx; sg->bul.em[k].y = sg->by + 20; }
    }
    if (sg->has_boss && sg->bhp <= 0 && sg->mode == BUL_BOSS_MODE) {
        bul_stop(&sg->bul, -1);
        bul_clear(&sg->bul, FADE);
        sg->mode = BUL_DONE_MODE;
        ev |= 8;
    }
    bul_step(d, &sg->bul, dt, tx, ty);
    return ev;
}

// (this file's macros end with it: Replay2 builds as one translation unit, replay.c)
#undef FADE
