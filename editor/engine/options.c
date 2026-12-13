// options.c: options menus (options.h): Replay's runtime/options.lua, drawn with ui2d, with pages (submenus).
#include "options.h"
#include "value.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static const char *const TYPE_NAMES[OPT_TYPES] = { "bool", "enum", "slider", "text", "key", "button", "page" };

void opt_look_default(opt_look *l) {
    *l = (opt_look){ 440, 240, 10, 19, 14, { 18, 20, 32, 235 }, { 90, 96, 128, 255 }, { 225, 228, 240, 255 }, { 130, 136, 160, 255 },
                     { 255, 196, 72, 255 }, { 52, 62, 98, 255 }, { 60, 64, 84, 255 }, { 150, 170, 230, 255 }, "" };
}

// ---- the file ----------------------------------------------------------------------------------------------------

static double options__num(const value *o, const char *k, double def) { const value *v = value_get(o, k); return v && v->kind == V_NUM && v->n == v->n ? v->n : def; }
static const char *options__str(const value *o, const char *k, const char *def) { const value *v = value_get(o, k); return v && v->kind == V_STR ? v->s : def; }
static bool options__flag(const value *o, const char *k, bool def) { const value *v = value_get(o, k); return v && v->kind == V_BOOL ? v->b : def; }
static void err(opt_def *d, const char *m) { size_t l = strlen(d->errors); if (l + strlen(m) + 3 < sizeof d->errors) SDL_snprintf(d->errors + l, sizeof d->errors - l, "%s%s", l ? "; " : "", m); }

double opt_snap(const opt_item *it, double v) {
    if (v != v) v = it->min;
    v = fmax(it->min, fmin(it->max, v));
    if (it->step > 0) {
        v = it->min + floor((v - it->min) / it->step + 0.5) * it->step;
        v = fmax(it->min, fmin(it->max, v));
        v = floor(v * 1e6 + 0.5) / 1e6;  // (0.1 * 3 is 0.3)
    }
    double dz = it->deadzone;
    if (dz > 0) {
        if (v - it->min <= dz) v = it->min;
        else if (it->max - v <= dz) v = it->max;
        else if (it->min < 0 && it->max > 0 && fabs(v) <= dz) v = 0;
    }
    return v;
}

static int type_of(const char *t, bool *ok) {
    *ok = true;
    if (!t) { *ok = false; return OPT_BOOL; }
    static const struct { const char *n; int t; } A[] = { { "bool", OPT_BOOL }, { "check", OPT_BOOL }, { "enum", OPT_ENUM }, { "list", OPT_ENUM },
        { "language", OPT_ENUM }, { "slider", OPT_SLIDER }, { "float", OPT_SLIDER }, { "text", OPT_TEXT }, { "key", OPT_KEY }, { "binding", OPT_KEY },
        { "button", OPT_BUTTON }, { "page", OPT_PAGE }, { "menu", OPT_PAGE } };
    for (size_t i = 0; i < sizeof A / sizeof *A; i++) if (!strcmp(A[i].n, t)) return A[i].t;
    *ok = false;
    return OPT_BOOL;
}

static int read_item(opt_def *d, const value *ri) {   // -> its index (-1: no room); a page's contents: read_list's
    if (d->nitems >= OPT_ITEMS) return -1;
    opt_item *it = &d->items[d->nitems];
    memset(it, 0, sizeof *it);
    const value *tv = value_get(ri, "type"), *vals = value_get(ri, "values");
    bool ok = true;
    it->type = tv && tv->kind == V_STR ? type_of(tv->s, &ok) : vals ? OPT_ENUM : OPT_BOOL;
    if (tv && !ok) { char m[96]; SDL_snprintf(m, sizeof m, "%s: no type %s", options__str(ri, "id", "?"), tv->kind == V_STR ? tv->s : "?"); err(d, m); }
    it->language = tv && tv->kind == V_STR && !strcmp(tv->s, "language");
    char idd[32];
    SDL_snprintf(idd, sizeof idd, "item%d", d->nitems + 1);
    SDL_strlcpy(it->id, options__str(ri, "id", idd), sizeof it->id);
    for (int i = 0; i < d->nitems; i++)
        if (!strcmp(d->items[i].id, it->id)) {
            char m[64];
            SDL_snprintf(m, sizeof m, "two items %s", it->id);
            err(d, m);
            size_t l = strlen(it->id);
            SDL_snprintf(it->id + l, sizeof it->id - l, "_%d", d->nitems + 1);
            break;
        }
    SDL_strlcpy(it->label, options__str(ri, "label", it->id), sizeof it->label);
    SDL_strlcpy(it->tip, options__str(ri, "tip", ""), sizeof it->tip);
    SDL_strlcpy(it->bus, options__str(ri, "bus", ""), sizeof it->bus);
    SDL_strlcpy(it->window, options__str(ri, "window", ""), sizeof it->window);
    it->live = options__flag(ri, "live", it->bus[0] != 0);
    const value *dv = value_get(ri, "default");
    switch (it->type) {
    case OPT_BOOL: it->def_b = dv && dv->kind == V_BOOL && dv->b; break;
    case OPT_ENUM: {
        for (int i = 0; vals && vals->kind == V_LIST && i < vals->count && it->nvalues < OPT_VALUES; i++) {
            const value *x = &vals->items[i];
            if (x->kind == V_STR) SDL_strlcpy(it->values[it->nvalues++], x->s, 32);
            else if (x->kind == V_NUM) SDL_snprintf(it->values[it->nvalues++], 32, "%g", x->n);
        }
        if (!it->nvalues) strcpy(it->values[it->nvalues++], "-");
        const char *ds = dv && dv->kind == V_STR ? dv->s : NULL;
        char nb[32];
        if (dv && dv->kind == V_NUM) { SDL_snprintf(nb, sizeof nb, "%g", dv->n); ds = nb; }
        SDL_strlcpy(it->def_s, it->values[0], sizeof it->def_s);
        for (int i = 0; ds && i < it->nvalues; i++) if (!strcmp(it->values[i], ds)) SDL_strlcpy(it->def_s, ds, sizeof it->def_s);
        break;
    }
    case OPT_SLIDER:
        it->min = options__num(ri, "min", 0); it->max = options__num(ri, "max", 1);
        if (it->max < it->min) { double t = it->min; it->min = it->max; it->max = t; }
        it->step = fmax(0, options__num(ri, "step", (it->max - it->min) / 20));
        it->deadzone = fmax(0, options__num(ri, "deadzone", 0));
        it->percent = options__flag(ri, "percent", false);
        SDL_strlcpy(it->fmt, options__str(ri, "fmt", ""), sizeof it->fmt);
        it->def_n = opt_snap(it, options__num(ri, "default", it->min));
        break;
    case OPT_TEXT:
        it->maxlen = (int)fmax(1, fmin(OPT_STR - 1, floor(options__num(ri, "maxlen", 24))));
        it->password = options__flag(ri, "password", false);
        SDL_strlcpy(it->def_s, options__str(ri, "default", ""), sizeof it->def_s);
        if ((int)strlen(it->def_s) > it->maxlen) it->def_s[it->maxlen] = 0;
        break;
    case OPT_KEY:
        SDL_strlcpy(it->action, options__str(ri, "action", it->id), sizeof it->action);
        SDL_strlcpy(it->def_s, options__str(ri, "default", ""), sizeof it->def_s);
        break;
    case OPT_BUTTON: case OPT_PAGE:
        SDL_strlcpy(it->action, options__str(ri, "action", it->id), sizeof it->action);
        SDL_strlcpy(it->text, options__str(ri, "text", ""), sizeof it->text);
        break;
    }
    it->page = -1;
    return d->nitems++;
}

// a list's sections (a tab's, a page's): its sections side by side in d->sections, each section's items side by side
// in d->order; the pages in them read after (so nothing of theirs lands in the middle)
static void read_list(opt_def *d, const value *secs, opt_list *into, int depth) {
    int n = secs && secs->kind == V_LIST ? secs->count : 0;
    into->first = d->nsections;
    into->count = 0;
    for (int i = 0; i < n && d->nsections < OPT_SECTIONS; i++) {
        opt_section *s = &d->sections[d->nsections++];
        memset(s, 0, sizeof *s);
        SDL_strlcpy(s->name, secs->items[i].kind == V_OBJ ? options__str(&secs->items[i], "name", "") : "", sizeof s->name);
        into->count++;
    }
    struct { int item; const value *raw; } pages[OPT_ITEMS];
    int np = 0;
    for (int i = 0; i < into->count; i++) {
        opt_section *s = &d->sections[into->first + i];
        const value *items = value_get(&secs->items[i], "items");
        s->first = d->norder;
        for (int k = 0; items && items->kind == V_LIST && k < items->count; k++) {
            if (items->items[k].kind != V_OBJ || d->norder >= OPT_ITEMS) continue;
            int it = read_item(d, &items->items[k]);
            if (it < 0) break;
            d->order[d->norder++] = it;
            s->count++;
            if (d->items[it].type == OPT_PAGE) { pages[np].item = it; pages[np].raw = &items->items[k]; np++; }
        }
    }
    for (int q = 0; q < np; q++) {
        opt_item *it = &d->items[pages[q].item];
        if (depth >= 3 || d->npages >= OPT_PAGES) { err(d, "pages too deep"); it->type = OPT_BUTTON; continue; }
        int p = d->npages++;
        it->page = p;
        SDL_strlcpy(d->pages[p].name, it->label, sizeof d->pages[p].name);
        const value *pi = value_get(pages[q].raw, "items");
        if (pi && pi->kind == V_LIST) {   // (items right in it: one section, unnamed)
            value wrap = value_list(), sec = value_obj();
            value_set(&sec, "name", value_str(""));
            value_set(&sec, "items", value_copy(pi));
            value_push(&wrap, sec);
            read_list(d, &wrap, &d->pages[p], depth + 1);
            value_free(&wrap);
        } else read_list(d, value_get(pages[q].raw, "sections"), &d->pages[p], depth + 1);
    }
}

bool opt_parse(opt_def *d, const char *json5, char *errs, int errcap) {
    memset(d, 0, sizeof *d);
    opt_look_default(&d->look);
    SDL_strlcpy(d->title, "Options", sizeof d->title);
    value o;
    char e[160];
    if (!value_parse(json5 && *json5 ? json5 : "{}", &o, e, sizeof e)) {
        if (errs) SDL_snprintf(errs, errcap, "%s", e);
        d->ntabs = 1; d->flat = true;
        return false;
    }
    SDL_strlcpy(d->title, options__str(&o, "title", "Options"), sizeof d->title);
    SDL_strlcpy(d->save, options__str(&o, "save", ""), sizeof d->save);
    { const value *pl = value_get(&o, "plain"); d->plain = pl && pl->kind == V_BOOL && pl->b; }
    const value *lk = value_get(&o, "look");
    if (lk && lk->kind == V_OBJ) {
        opt_look *l = &d->look;
        l->w = (float)options__num(lk, "w", l->w); l->h = (float)options__num(lk, "h", l->h); l->pad = (float)options__num(lk, "pad", l->pad);
        l->font_size = (float)options__num(lk, "font_size", l->font_size);
        l->row = (float)options__num(lk, "row", floor(l->font_size * 1.35 + 0.5));
        SDL_strlcpy(l->font, options__str(lk, "font", ""), sizeof l->font);
        struct { const char *k; ui2d_color *c; } cs[] = { { "panel", &l->panel }, { "edge", &l->edge }, { "text", &l->text }, { "dim", &l->dim },
            { "accent", &l->accent }, { "focus", &l->focus }, { "bar", &l->bar }, { "section", &l->section } };
        for (size_t i = 0; i < sizeof cs / sizeof *cs; i++) {
            const value *cv = value_get(lk, cs[i].k);
            if (!cv || cv->kind != V_LIST) continue;
            uint8_t *p = &cs[i].c->r;
            for (int k = 0; k < 4 && k < cv->count; k++) if (cv->items[k].kind == V_NUM) p[k] = (uint8_t)fmax(0, fmin(255, cv->items[k].n));
        }
    }
    const value *tabs = value_get(&o, "tabs");
    if (!tabs || tabs->kind != V_LIST) {   // sections only: one tab, no bar
        d->flat = true;
        d->ntabs = 1;
        read_list(d, value_get(&o, "sections"), &d->tabs[0], 0);
    } else {
        for (int i = 0; i < tabs->count && d->ntabs < OPT_TABS; i++) {
            const value *rt = &tabs->items[i];
            opt_list *t = &d->tabs[d->ntabs++];
            char nm[48];
            SDL_snprintf(nm, sizeof nm, "Tab %d", i + 1);
            SDL_strlcpy(t->name, rt->kind == V_OBJ ? options__str(rt, "name", nm) : nm, sizeof t->name);
            const value *its = value_get(rt, "items");
            if (its && its->kind == V_LIST) {   // (items right in a tab: one section, unnamed)
                value wrap = value_list(), sec = value_obj();
                value_set(&sec, "name", value_str(""));
                value_set(&sec, "items", value_copy(its));
                value_push(&wrap, sec);
                read_list(d, &wrap, t, 0);
                value_free(&wrap);
            } else read_list(d, value_get(rt, "sections"), t, 0);
        }
        if (!d->ntabs) { d->ntabs = 1; d->flat = true; }
    }
    value_free(&o);
    if (errs) SDL_snprintf(errs, errcap, "%s", d->errors);
    return true;
}

// ---- written back: the items' keys in a fixed order (the defaults left out where Replay's were) -------------------

static double r6(double v) { return floor(v * 1e6 + 0.5) / 1e6; }

static value item_value(const opt_def *d, int i);
static value list_value(const opt_def *d, const opt_list *l) {
    value secs = value_list();
    for (int s = 0; s < l->count; s++) {
        const opt_section *sec = &d->sections[l->first + s];
        value so = value_obj(), items = value_list();
        value_set(&so, "name", value_str(sec->name));
        for (int k = 0; k < sec->count; k++) value_push(&items, item_value(d, d->order[sec->first + k]));
        value_set(&so, "items", items);
        value_push(&secs, so);
    }
    return secs;
}

static value item_value(const opt_def *d, int i) {
    const opt_item *it = &d->items[i];
    value o = value_obj();
    value_set(&o, "id", value_str(it->id));
    value_set(&o, "type", value_str(it->language ? "language" : TYPE_NAMES[it->type]));
    value_set(&o, "label", value_str(it->label));
    switch (it->type) {
    case OPT_BOOL: value_set(&o, "default", value_bool(it->def_b)); if (it->window[0]) value_set(&o, "window", value_str(it->window)); break;
    case OPT_ENUM: {
        value_set(&o, "default", value_str(it->def_s));
        value l = value_list();
        for (int k = 0; k < it->nvalues; k++) value_push(&l, value_str(it->values[k]));
        value_set(&o, "values", l);
        break;
    }
    case OPT_SLIDER:
        value_set(&o, "default", value_num(r6(it->def_n)));
        value_set(&o, "min", value_num(r6(it->min)));
        value_set(&o, "max", value_num(r6(it->max)));
        value_set(&o, "step", value_num(r6(it->step)));
        if (it->deadzone > 0) value_set(&o, "deadzone", value_num(r6(it->deadzone)));
        if (it->percent) value_set(&o, "percent", value_bool(true));
        if (it->fmt[0]) value_set(&o, "fmt", value_str(it->fmt));
        break;
    case OPT_TEXT:
        value_set(&o, "default", value_str(it->def_s));
        value_set(&o, "maxlen", value_num(it->maxlen));
        if (it->password) value_set(&o, "password", value_bool(true));
        break;
    case OPT_KEY: value_set(&o, "default", value_str(it->def_s)); value_set(&o, "action", value_str(it->action)); break;
    case OPT_BUTTON: value_set(&o, "action", value_str(it->action)); if (it->text[0]) value_set(&o, "text", value_str(it->text)); break;
    case OPT_PAGE: if (it->page >= 0) value_set(&o, "sections", list_value(d, &d->pages[it->page])); break;
    }
    if (it->bus[0]) value_set(&o, "bus", value_str(it->bus));
    if (it->live && !it->bus[0]) value_set(&o, "live", value_bool(true));
    if (it->tip[0]) value_set(&o, "tip", value_str(it->tip));
    return o;
}

static value color_value(ui2d_color c) { value l = value_list(); value_push(&l, value_num(c.r)); value_push(&l, value_num(c.g)); value_push(&l, value_num(c.b)); value_push(&l, value_num(c.a)); return l; }

char *opt_write(const opt_def *d) {
    value o = value_obj();
    value_set(&o, "title", value_str(d->title));
    if (d->save[0]) value_set(&o, "save", value_str(d->save));
    opt_look def;
    opt_look_default(&def);
    const opt_look *l = &d->look;
    if (memcmp(l, &def, sizeof def)) {    // (a look: what differs from the default)
        value lo = value_obj();
#define F(k) if (l->k != def.k) value_set(&lo, #k, value_num(r6(l->k)))
#define K(k) if (memcmp(&l->k, &def.k, sizeof l->k)) value_set(&lo, #k, color_value(l->k))
        F(w); F(h); F(pad); F(row); F(font_size);
        K(panel); K(edge); K(text); K(dim); K(accent); K(focus); K(bar); K(section);
#undef F
#undef K
        if (l->font[0]) value_set(&lo, "font", value_str(l->font));
        value_set(&o, "look", lo);
    }
    if (d->plain) value_set(&o, "plain", value_bool(true));
    if (d->flat) value_set(&o, "sections", list_value(d, &d->tabs[0]));
    else {
        value tabs = value_list();
        for (int t = 0; t < d->ntabs; t++) {
            value to = value_obj();
            value_set(&to, "name", value_str(d->tabs[t].name));
            value_set(&to, "sections", list_value(d, &d->tabs[t]));
            value_push(&tabs, to);
        }
        value_set(&o, "tabs", tabs);
    }
    char *body = value_write(&o);
    value_free(&o);
    const char *head = "// an options menu (plugins/options; editor/engine/options.h: how a game shows it)\n";
    size_t nh = strlen(head), nb = strlen(body);
    char *t = malloc(nh + nb + 1);
    memcpy(t, head, nh);
    memcpy(t + nh, body, nb + 1);
    free(body);
    return t;
}

bool opt_load(opt_def *d, const char *path, char *errs, int errcap) {
    char *t = SDL_LoadFile(path, NULL);
    if (!t) { if (errs) SDL_snprintf(errs, errcap, "%s", SDL_GetError()); opt_parse(d, "{}", NULL, 0); return false; }
    bool ok = opt_parse(d, t, errs, errcap);
    SDL_free(t);
    return ok;
}

bool opt_save(const opt_def *d, const char *path) {
    char *t = opt_write(d);
    bool ok = SDL_SaveFile(path, t, strlen(t));
    free(t);
    return ok;
}

// ---- the state ---------------------------------------------------------------------------------------------------

int opt_find(const opt_def *d, const char *id) { for (int i = 0; id && i < d->nitems; i++) if (!strcmp(d->items[i].id, id)) return i; return -1; }
static bool has_value(const opt_item *it) { return it->type != OPT_BUTTON && it->type != OPT_PAGE; }

static void defaults(const opt_def *d, opt_val *v) {
    for (int i = 0; i < d->nitems; i++) {
        const opt_item *it = &d->items[i];
        memset(&v[i], 0, sizeof v[i]);
        if (it->type == OPT_BOOL) v[i].n = it->def_b;
        else if (it->type == OPT_SLIDER) v[i].n = it->def_n;
        else SDL_strlcpy(v[i].s, it->def_s, sizeof v[i].s);
    }
}
static bool options__same(const opt_item *it, const opt_val *a, const opt_val *b) {
    if (!has_value(it)) return true;
    if (it->type == OPT_BOOL || it->type == OPT_SLIDER) return a->n == b->n;
    return !strcmp(a->s, b->s);
}
static void options__emit(opt_state *st, int kind, const char *id) {
    if (st->nevents >= 32) return;
    st->events[st->nevents].kind = kind;
    SDL_strlcpy(st->events[st->nevents].id, id ? id : "", sizeof st->events[0].id);
    st->nevents++;
}

void opt_init(const opt_def *d, opt_state *st) {
    memset(st, 0, sizeof *st);
    st->tab = 0; st->focus = 0; st->col = 1;
    st->typing = st->capture = st->drag = -1;
    defaults(d, st->values);
    memcpy(st->edit, st->values, sizeof st->edit);
}

bool opt_dirty(const opt_def *d, const opt_state *st) {
    for (int i = 0; i < d->nitems; i++) if (!options__same(&d->items[i], &st->edit[i], &st->values[i])) return true;
    return false;
}

void opt_apply(const opt_def *d, opt_state *st) { (void)d; memcpy(st->values, st->edit, sizeof st->values); options__emit(st, OPT_EV_APPLY, NULL); }
void opt_discard(const opt_def *d, opt_state *st) { (void)d; memcpy(st->edit, st->values, sizeof st->edit); st->typing = st->capture = -1; options__emit(st, OPT_EV_DISCARD, NULL); }
void opt_reset(const opt_def *d, opt_state *st) { defaults(d, st->edit); options__emit(st, OPT_EV_RESET, NULL); }
const opt_val *opt_value(const opt_def *d, const opt_state *st, const char *id) { int i = opt_find(d, id); return i >= 0 ? &st->values[i] : NULL; }

void opt_open(const opt_def *d, opt_state *st) {
    (void)d;
    if (st->open) return;
    st->open = true; st->confirm = false; st->typing = st->capture = -1; st->held[0] = 0; st->npage = 0;
    options__emit(st, OPT_EV_OPEN, NULL);
}
void opt_close(const opt_def *d, opt_state *st) {
    (void)d;
    if (!st->open) return;
    st->open = st->confirm = false; st->typing = st->capture = -1; st->held[0] = 0;
    options__emit(st, OPT_EV_CLOSE, NULL);
}

int opt_events(opt_state *st, opt_event *out, int cap) {
    int n = st->nevents < cap ? st->nevents : cap;
    memcpy(out, st->events, sizeof *out * n);
    st->nevents = 0;
    return n;
}

char *opt_values_write(const opt_def *d, const opt_state *st) {
    value o = value_obj();
    for (int i = 0; i < d->nitems; i++) {
        const opt_item *it = &d->items[i];
        if (!has_value(it)) continue;
        if (it->type == OPT_BOOL) value_set(&o, it->id, value_bool(st->values[i].n != 0));
        else if (it->type == OPT_SLIDER) value_set(&o, it->id, value_num(r6(st->values[i].n)));
        else value_set(&o, it->id, value_str(st->values[i].s));
    }
    char *t = value_write(&o);
    value_free(&o);
    return t;
}

void opt_values_read(const opt_def *d, opt_state *st, const char *json5) {
    value o;
    char e[100];
    if (!json5 || !value_parse(json5, &o, e, sizeof e)) return;
    for (int i = 0; i < d->nitems; i++) {
        const opt_item *it = &d->items[i];
        const value *v = value_get(&o, it->id);
        if (!v || !has_value(it)) continue;
        opt_val *x = &st->values[i];
        if (it->type == OPT_BOOL && v->kind == V_BOOL) x->n = v->b;
        else if (it->type == OPT_SLIDER && v->kind == V_NUM) x->n = opt_snap(it, v->n);
        else if (it->type == OPT_ENUM && v->kind == V_STR) { for (int k = 0; k < it->nvalues; k++) if (!strcmp(it->values[k], v->s)) SDL_strlcpy(x->s, v->s, sizeof x->s); }
        else if ((it->type == OPT_TEXT || it->type == OPT_KEY) && v->kind == V_STR) { SDL_strlcpy(x->s, v->s, sizeof x->s); if (it->type == OPT_TEXT && (int)strlen(x->s) > it->maxlen) x->s[it->maxlen] = 0; }
    }
    value_free(&o);
    memcpy(st->edit, st->values, sizeof st->edit);
}

void opt_show(const opt_item *it, const opt_val *v, bool typing, char *out, int cap) {
    switch (it->type) {
    case OPT_KEY:
        if (typing) { SDL_strlcpy(out, "press a key...", cap); return; }
        SDL_strlcpy(out, v->s[0] ? v->s : it->text[0] ? it->text : "-", cap);   // (text: the game's own key, gamemenu.c)
        return;
    case OPT_BOOL: SDL_strlcpy(out, v->n != 0 ? "On" : "Off", cap); return;
    case OPT_ENUM: SDL_strlcpy(out, v->s, cap); return;
    case OPT_SLIDER: {
        double x = v->n;
        if (it->fmt[0] && strchr(it->fmt, '%')) { SDL_snprintf(out, cap, it->fmt, x); return; }
        if (it->percent) { double span = it->max - it->min; SDL_snprintf(out, cap, "%d%%", (int)floor((span > 0 ? (x - it->min) / span : 0) * 100 + 0.5)); return; }
        if (it->step >= 1 && floor(x) == x) { SDL_snprintf(out, cap, "%d", (int)x); return; }
        SDL_snprintf(out, cap, "%.2f", x);
        return;
    }
    case OPT_TEXT: {
        int n = 0;
        if (it->password) { size_t l = strlen(v->s); for (size_t k = 0; k < l && n < cap - 2; k++) out[n++] = '*'; out[n] = 0; }
        else SDL_strlcpy(out, v->s, cap);
        if (typing) SDL_strlcat(out, "_", cap);
        return;
    }
    case OPT_PAGE: SDL_strlcpy(out, ">", cap); return;
    default: SDL_strlcpy(out, it->text[0] ? it->text : "Go", cap); return;
    }
}

// ---- rows: what the current tab (or page) shows -----------------------------------------------------------------

typedef struct row { int item; int n; const char *text; } row;   // item -1: a section's name

static const opt_list *showing(const opt_def *d, const opt_state *st) {
    if (st->npage > 0) {
        const opt_item *it = &d->items[st->page[st->npage - 1]];
        if (it->page >= 0) return &d->pages[it->page];
    }
    return &d->tabs[st->tab < d->ntabs ? st->tab : 0];
}

static int rows_of(const opt_def *d, const opt_state *st, row *out, int cap, int *nitems) {
    const opt_list *l = showing(d, st);
    int r = 0, n = 0;
    for (int s = 0; s < l->count; s++) {
        const opt_section *sec = &d->sections[l->first + s];
        if (sec->name[0] && r < cap) out[r++] = (row){ -1, -1, sec->name };
        for (int k = 0; k < sec->count && r < cap; k++) out[r++] = (row){ d->order[sec->first + k], n++, NULL };
    }
    if (nitems) *nitems = n;
    return r;
}

static int focused(const opt_def *d, const opt_state *st) {   // the item with the focus (-1: the buttons at the bottom)
    row rows[OPT_ITEMS + OPT_SECTIONS];
    int nr = rows_of(d, st, rows, OPT_ITEMS + OPT_SECTIONS, NULL);
    for (int i = 0; i < nr; i++) if (rows[i].n == st->focus) return rows[i].item;
    return -1;
}

static void set(const opt_def *d, opt_state *st, int i, const opt_val *v) {
    const opt_item *it = &d->items[i];
    if (!has_value(it)) return;
    opt_val x = *v;
    if (it->type == OPT_SLIDER) x.n = opt_snap(it, x.n);
    if (options__same(it, &st->edit[i], &x)) return;
    st->edit[i] = x;
    if (d->plain && it->type != OPT_TEXT) st->values[i] = x;
    if (it->live || d->plain) options__emit(st, OPT_EV_CHANGE, it->id);
}

static const char *const FOOT[3] = { "Reset", "Apply", "Discard" }, *const CONFIRM[3] = { "Apply", "Discard", "Cancel" };

static void press_foot(const opt_def *d, opt_state *st, const char *which) {
    if (st->confirm) {
        st->confirm = false;
        if (!strcmp(which, "Apply")) { opt_apply(d, st); opt_close(d, st); }
        else if (!strcmp(which, "Discard")) { opt_discard(d, st); opt_close(d, st); }
        return;
    }
    if (!strcmp(which, "Reset")) opt_reset(d, st);
    else if (!strcmp(which, "Apply")) opt_apply(d, st);
    else if (!strcmp(which, "Discard")) opt_discard(d, st);
}

static void back(const opt_def *d, opt_state *st) {
    if (st->typing >= 0) { st->edit[st->typing] = st->typed; st->typing = -1; return; }
    if (st->confirm) { st->confirm = false; return; }
    if (st->npage > 0) {                  // (out of a page: its item focused again)
        int it = st->page[--st->npage];
        row rows[OPT_ITEMS + OPT_SECTIONS];
        int nr = rows_of(d, st, rows, OPT_ITEMS + OPT_SECTIONS, NULL);
        st->focus = 0;
        st->scroll = 0;
        for (int i = 0; i < nr; i++) if (rows[i].item == it) st->focus = rows[i].n;
        return;
    }
    if (opt_dirty(d, st)) {
        int n;
        row rows[OPT_ITEMS + OPT_SECTIONS];
        rows_of(d, st, rows, OPT_ITEMS + OPT_SECTIONS, &n);
        st->confirm = true;
        st->focus = n;
        st->col = 0;
        return;
    }
    opt_close(d, st);
}

static void options__change(const opt_def *d, opt_state *st, int dir, bool fine);

static void activate(const opt_def *d, opt_state *st) {
    int n;
    row rows[OPT_ITEMS + OPT_SECTIONS];
    rows_of(d, st, rows, OPT_ITEMS + OPT_SECTIONS, &n);
    if (st->focus >= n || st->confirm) { press_foot(d, st, (st->confirm ? CONFIRM : FOOT)[st->col]); return; }
    int i = focused(d, st);
    if (i < 0) return;
    const opt_item *it = &d->items[i];
    opt_val v = st->edit[i];
    switch (it->type) {
    case OPT_BOOL: v.n = v.n != 0 ? 0 : 1; set(d, st, i, &v); break;
    case OPT_ENUM: options__change(d, st, 1, false); break;
    case OPT_TEXT: st->typing = i; st->typed = st->edit[i]; break;
    case OPT_KEY: st->capture = i; break;
    case OPT_PAGE:
        if (it->page >= 0 && st->npage < 4) { st->page[st->npage++] = i; st->focus = 0; st->scroll = 0; }
        break;
    case OPT_BUTTON:
        if (!strcmp(it->action, "close")) back(d, st);
        else if (!strcmp(it->action, "reset")) press_foot(d, st, "Reset");
        else if (!strcmp(it->action, "apply")) press_foot(d, st, "Apply");
        else if (!strcmp(it->action, "discard")) press_foot(d, st, "Discard");
        else options__emit(st, OPT_EV_BUTTON, it->action);
        break;
    }
}

static void options__change(const opt_def *d, opt_state *st, int dir, bool fine) {
    int n;
    row rows[OPT_ITEMS + OPT_SECTIONS];
    rows_of(d, st, rows, OPT_ITEMS + OPT_SECTIONS, &n);
    if (st->focus >= n || st->confirm) { st->col = SDL_clamp(st->col + dir, 0, 2); return; }
    int i = focused(d, st);
    if (i < 0) return;
    const opt_item *it = &d->items[i];
    opt_val v = st->edit[i];
    if (it->type == OPT_BOOL) { v.n = v.n != 0 ? 0 : 1; set(d, st, i, &v); }
    else if (it->type == OPT_ENUM) {
        int k = 0;
        for (int q = 0; q < it->nvalues; q++) if (!strcmp(it->values[q], v.s)) k = q;
        k = ((k + dir) % it->nvalues + it->nvalues) % it->nvalues;
        SDL_strlcpy(v.s, it->values[k], sizeof v.s);
        set(d, st, i, &v);
    } else if (it->type == OPT_SLIDER) {
        double step = it->step > 0 ? it->step : (it->max - it->min) / 20;
        if (fine && it->step > 0) {       // (finely: a tenth of a step, off the step grid)
            double raw = fmax(it->min, fmin(it->max, v.n + dir * step / 10));
            st->edit[i].n = floor(raw * 1e6 + 0.5) / 1e6;
            if (d->plain) st->values[i] = st->edit[i];
            if (it->live || d->plain) options__emit(st, OPT_EV_CHANGE, it->id);
            return;
        }
        opt_val nv = v;
        nv.n = opt_snap(it, v.n + dir * step);
        if (nv.n == v.n && it->deadzone > 0) nv.n = opt_snap(it, v.n + dir * (step + it->deadzone));   // (out of a dead zone at once)
        set(d, st, i, &nv);
    }
}

static void move(const opt_def *d, opt_state *st, int dir) {
    int n;
    row rows[OPT_ITEMS + OPT_SECTIONS];
    rows_of(d, st, rows, OPT_ITEMS + OPT_SECTIONS, &n);
    if (st->confirm) return;
    st->focus = SDL_clamp(st->focus + dir, 0, d->plain ? SDL_max(0, n - 1) : n);
}

static void switch_tab(const opt_def *d, opt_state *st, int dir) {
    if (st->typing >= 0 || st->confirm || d->ntabs < 2 || st->npage) return;
    st->tab = ((st->tab + dir) % d->ntabs + d->ntabs) % d->ntabs;
    st->focus = st->scroll = 0;
}

static bool in(const char *k, const char *const *set) { for (; *set; set++) if (!strcmp(k, *set)) return true; return false; }
static const char *const K_UP[] = { "up", "w", "pad dpup", "pad up", NULL }, *const K_DOWN[] = { "down", "s", "pad dpdown", "pad down", NULL };
static const char *const K_LEFT[] = { "left", "a", "pad dpleft", "pad left", NULL }, *const K_RIGHT[] = { "right", "d", "pad dpright", "pad right", NULL };
static const char *const K_OK[] = { "return", "space", "keypad enter", "pad a", NULL };
static const char *const K_BACK[] = { "escape", "pad b", "backspace", "pad guide", "pad back", "pad start", NULL };
static const char *const K_PREV[] = { "q", "pad leftshoulder", "page up", NULL }, *const K_NEXT[] = { "e", "pad rightshoulder", "page down", "tab", NULL };

static void typed_key(const opt_def *d, opt_state *st, const char *key) {
    int i = st->typing;
    const opt_item *it = &d->items[i];
    char *s = st->edit[i].s;
    if (!strcmp(key, "return") || !strcmp(key, "keypad enter") || !strcmp(key, "pad a")) { st->typing = -1; if (d->plain) st->values[i] = st->edit[i]; if (it->live || d->plain) options__emit(st, OPT_EV_CHANGE, it->id); return; }
    if (!strcmp(key, "escape") || !strcmp(key, "pad b")) { back(d, st); return; }
    if (!strcmp(key, "backspace")) { size_t l = strlen(s); if (l) s[l - 1] = 0; return; }
    char ch = !strcmp(key, "space") ? ' ' : strlen(key) == 1 ? key[0] : 0;
    if (!ch) return;
    static const char *from = "1234567890-=[];',./\\`", *to = "!@#$%^&*()_+{}:\"<>?|~";
    if (st->shift) { const char *p = strchr(from, ch); ch = p ? to[p - from] : (ch >= 'a' && ch <= 'z' ? (char)(ch - 32) : ch); }
    size_t l = strlen(s);
    if ((int)l < it->maxlen && l + 1 < OPT_STR) { s[l] = ch; s[l + 1] = 0; }
}

bool opt_type(const opt_def *d, opt_state *st, const char *text) {
    if (st->typing < 0) return false;
    const opt_item *it = &d->items[st->typing];
    char *s = st->edit[st->typing].s;
    for (const char *c = text; c && *c; c++) {
        if ((unsigned char)*c < 32) continue;
        size_t l = strlen(s);
        if ((int)l >= it->maxlen || l + 1 >= OPT_STR) break;
        s[l] = *c; s[l + 1] = 0;
    }
    return true;
}

bool opt_key(const opt_def *d, opt_state *st, const char *key, bool down) {
    if (!strcmp(key, "left shift") || !strcmp(key, "right shift")) st->shift = down;
    if (!st->open) return false;
    if (!down) { if (!strcmp(st->held, key)) st->held[0] = 0; return true; }
    if (st->typing >= 0) { typed_key(d, st, key); return true; }
    if (st->capture >= 0) {               // a key binding: the key pressed (Escape: cancelled; Backspace: the game's)
        int i = st->capture;
        st->capture = -1;
        if (!strcmp(key, "escape") || !strcmp(key, "pad guide")) return true;
        opt_val v = st->edit[i];
        SDL_strlcpy(v.s, !strcmp(key, "backspace") ? "" : key, sizeof v.s);
        set(d, st, i, &v);
        return true;
    }
    if (!strcmp(key, "tab") && st->shift) switch_tab(d, st, -1);
    else if (in(key, K_UP)) move(d, st, -1);
    else if (in(key, K_DOWN)) move(d, st, 1);
    else if (in(key, K_LEFT)) options__change(d, st, -1, st->shift);
    else if (in(key, K_RIGHT)) options__change(d, st, 1, st->shift);
    else if (in(key, K_OK)) activate(d, st);
    else if (in(key, K_BACK)) back(d, st);
    else if (in(key, K_PREV)) switch_tab(d, st, -1);
    else if (in(key, K_NEXT)) switch_tab(d, st, 1);
    else if (!strcmp(key, "pad y")) press_foot(d, st, "Apply");
    else if (!strcmp(key, "pad x")) press_foot(d, st, "Reset");
    if (in(key, K_UP) || in(key, K_DOWN) || in(key, K_LEFT) || in(key, K_RIGHT)) { SDL_strlcpy(st->held, key, sizeof st->held); st->held_t = 0; }
    return true;
}

void opt_update(const opt_def *d, opt_state *st, double dt) {   // held keys repeat (0.4 s, then every 0.08 s)
    if (!st->open || !st->held[0]) return;
    st->held_t += dt;
    if (st->held_t < 0.4) return;
    st->held_t -= 0.08;
    const char *k = st->held;
    if (in(k, K_UP)) move(d, st, -1);
    else if (in(k, K_DOWN)) move(d, st, 1);
    else if (in(k, K_LEFT)) options__change(d, st, -1, st->shift);
    else if (in(k, K_RIGHT)) options__change(d, st, 1, st->shift);
}

// ---- the look: drawn with ui2d; the places the mouse can press kept (st->hits) ------------------------------------

typedef struct painter { ui2d_ctx *u; const ui2d_font *f; float size; opt_state *st; } painter;

static float tw(const painter *p, const char *s) { return p->f ? ui2d_text_size(p->f, p->size, s, -1).x : (float)strlen(s) * p->size * 0.58f; }
static void options__fit(const painter *p, const char *s, float room, char *out, int cap) {   // s, cut with ~ to fit room
    SDL_strlcpy(out, s, cap);
    if (tw(p, out) <= room) return;
    int n = (int)strlen(out);
    while (n > 0) {
        out[--n] = 0;
        while (n > 0 && ((unsigned char)out[n - 1] & 0xC0) == 0x80) out[--n] = 0;   // (whole UTF-8 characters)
        char t[OPT_STR * 4];
        SDL_snprintf(t, sizeof t, "%s~", out);
        if (tw(p, t) <= room) { SDL_strlcpy(out, t, cap); return; }
    }
    out[0] = 0;
}
static void options__R(const painter *p, float x, float y, float w, float h, ui2d_color c) { if (p->u) ui2d_rect_fill(p->u, (ui2d_rect){ x, y, w, h }, 0, c); }
static void RR(const painter *p, float x, float y, float w, float h, ui2d_color c) { if (p->u) ui2d_rect_stroke(p->u, (ui2d_rect){ x, y, w, h }, 0, 1, c); }
static void T(const painter *p, float x, float y, const char *s, ui2d_color c) { if (p->u && p->f) ui2d_text(p->u, p->f, (ui2d_vec2){ x, y }, p->size, c, s, -1); }
static void hit(opt_state *st, float x, float y, float w, float h, int tab, int n, int foot, float vx, float vw) {
    if (st->nhits < (int)(sizeof st->hits / sizeof *st->hits)) st->hits[st->nhits++] = (opt_hit){ x, y, w, h, tab, n, foot, vx, vw };
}

static void options__layout(const opt_def *d, opt_state *st, ui2d_ctx *u, const ui2d_font *f) {
    const opt_look *L = &d->look;
    painter P = { u, f, L->font_size, st };
    const painter *p = &P;
    st->nhits = 0;
    float ch = L->font_size, cw = L->font_size * 0.58f;
    float x0 = -L->w / 2, y0 = -L->h / 2, W = L->w, H = L->h, pad = L->pad;
    if (u && !ui2d_visible(u, (ui2d_rect){ x0, y0, W, H })) u = P.u = NULL;   // (off the view: only where things are)
    options__R(p, x0, y0, W, H, L->panel);
    RR(p, x0, y0, W, H, L->edge);
    float tx = x0 + pad;
    char title[160];
    if (st->npage) {                      // (in a page: the way there, a breadcrumb)
        SDL_strlcpy(title, d->title, sizeof title);
        for (int i = 0; i < st->npage; i++) { SDL_strlcat(title, " > ", sizeof title); SDL_strlcat(title, d->items[st->page[i]].label, sizeof title); }
    } else SDL_strlcpy(title, d->title, sizeof title);
    T(p, tx, y0 + pad, title, L->accent);
    tx += tw(p, title) + 3 * cw;
    if (!d->flat && !st->npage)
        for (int i = 0; i < d->ntabs; i++) {   // the tabs
            float w = tw(p, d->tabs[i].name);
            bool on = i == st->tab;
            T(p, tx, y0 + pad, d->tabs[i].name, on ? L->text : L->dim);
            if (on) options__R(p, tx, y0 + pad + ch + 2, w, 2, L->accent);
            hit(st, tx - 4, y0 + pad - 3, w + 8, ch + 8, i, -1, -1, 0, 0);
            tx += w + 2 * cw;
        }
    float top = y0 + pad + ch + 8;
    options__R(p, x0 + pad, top, W - 2 * pad, 1, L->bar);
    float foot_y = y0 + H - pad - (d->plain ? 0 : ch + 4), tip_y = foot_y - L->row;
    row rows[OPT_ITEMS + OPT_SECTIONS];
    int n, nr = rows_of(d, st, rows, OPT_ITEMS + OPT_SECTIONS, &n);
    float first_y = top + 6;
    int visible = (int)fmax(1, floor((tip_y - 4 - first_y) / L->row));
    int frow = -1;                        // (the focused row: kept in view)
    for (int i = 0; i < nr; i++) if (rows[i].n == st->focus && rows[i].item >= 0) frow = i;
    if (frow >= 0) {
        if (frow < st->scroll) st->scroll = SDL_max(0, frow - (frow > 0 && rows[frow - 1].item < 0 ? 1 : 0));
        if (frow >= st->scroll + visible) st->scroll = frow - visible + 1;
    }
    st->scroll = SDL_clamp(st->scroll, 0, SDL_max(0, nr - visible));
    float vx = x0 + floorf(W * 0.55f), vw = x0 + W - pad - vx;
    float label_room = vx - x0 - pad - 3 * cw;
    char buf[OPT_STR * 4];
    for (int i = st->scroll; i < nr && i < st->scroll + visible; i++) {
        const row *r = &rows[i];
        float y = first_y + (i - st->scroll) * L->row, ty = y + floorf((L->row - ch) / 2);
        if (r->item < 0) { options__fit(p, r->text, label_room + 2 * cw, buf, sizeof buf); T(p, x0 + pad, ty, buf, L->section); continue; }
        const opt_item *it = &d->items[r->item];
        const opt_val *v = &st->edit[r->item];
        bool on = r->n == st->focus && !st->confirm;
        if (on) options__R(p, x0 + pad - 4, y, W - 2 * pad + 8, L->row, L->focus);
        hit(st, x0 + pad - 4, y, W - 2 * pad + 8, L->row, -1, r->n, -1, vx, vw);
        if (!options__same(it, v, &st->values[r->item])) T(p, x0 + pad, ty, "*", L->accent);
        options__fit(p, it->label, label_room, buf, sizeof buf);
        T(p, x0 + pad + 2 * cw, ty, buf, on ? L->text : L->dim);
        char s[OPT_STR * 2];
        if (it->type == OPT_SLIDER) {
            float nw = 6 * cw, bw = vw - nw - cw, span = (float)(it->max - it->min);
            float f = span > 0 ? (float)((v->n - it->min) / span) : 0, by = y + floorf(L->row / 2) - 2;
            options__R(p, vx, by, bw, 4, L->bar);
            if (f > 0) options__R(p, vx, by, fmaxf(1, floorf(bw * f)), 4, on ? L->accent : L->dim);
            options__R(p, vx + floorf((bw - 4) * f), by - 3, 4, 10, on ? L->text : L->dim);
            opt_show(it, v, false, s, sizeof s);
            T(p, x0 + W - pad - tw(p, s), ty, s, on ? L->text : L->dim);
        } else if (it->type == OPT_TEXT) {
            bool typing = st->typing == r->item;
            RR(p, vx, y + 1, vw, L->row - 2, typing ? L->accent : on ? L->dim : L->bar);
            opt_show(it, v, typing, s, sizeof s);
            if (typing) { const char *q = s; while (tw(p, q) > vw - cw && *q) q++; SDL_strlcpy(buf, q, sizeof buf); }   // (its end, while typing)
            else options__fit(p, s, vw - cw, buf, sizeof buf);
            T(p, vx + cw / 2, ty, buf, typing || on ? L->text : L->dim);
        } else if (it->type == OPT_KEY) {
            bool cap = st->capture == r->item;
            opt_show(it, v, cap, s, sizeof s);
            options__fit(p, s, vw, buf, sizeof buf);
            T(p, vx, ty, buf, cap ? L->accent : on ? L->text : L->dim);
        } else if (it->type == OPT_BUTTON || it->type == OPT_PAGE) {
            char b[OPT_STR + 8];
            opt_show(it, v, false, s, sizeof s);
            SDL_snprintf(b, sizeof b, it->type == OPT_PAGE ? "%s" : "[ %s ]", s);
            options__fit(p, b, vw, buf, sizeof buf);
            T(p, it->type == OPT_PAGE ? x0 + W - pad - tw(p, buf) : vx, ty, buf, on ? L->accent : L->dim);
        } else {
            opt_show(it, v, false, s, sizeof s);
            char b[OPT_STR + 8];
            SDL_snprintf(b, sizeof b, on ? "< %s >" : "%s", s);
            options__fit(p, b, vw, buf, sizeof buf);
            T(p, vx, ty, buf, on ? L->text : L->dim);
        }
    }
    if (nr > visible) {                   // (more than fits: a scroll bar)
        float th = visible * L->row, bh = fmaxf(6, floorf(th * visible / nr));
        float by = first_y + floorf((th - bh) * st->scroll / (float)SDL_max(1, nr - visible));
        options__R(p, x0 + W - 4, by, 2, bh, L->bar);
    }
    int fi = focused(d, st);              // the focused item's tip, or what's asked
    const char *tip = st->confirm ? "Changes not applied:" : st->typing >= 0 ? "Type; Enter keeps it, Escape drops it"
                    : st->capture >= 0 ? "Press a key or pad button (Esc: cancel)" : fi >= 0 ? d->items[fi].tip : "";
    options__R(p, x0 + pad, tip_y - 2, W - 2 * pad, 1, L->bar);
    options__fit(p, tip, W - 2 * pad, buf, sizeof buf);
    T(p, x0 + pad, tip_y + 2, buf, st->confirm ? L->accent : L->dim);
    if (d->plain && !st->confirm) return;
    const char *const *names = st->confirm ? CONFIRM : FOOT;   // the buttons, right aligned
    float fx = x0 + W - pad;
    bool dirty = opt_dirty(d, st);
    for (int c = 2; c >= 0; c--) {
        float bw = tw(p, names[c]) + 2 * cw;
        fx -= bw;
        bool on = (st->focus >= n || st->confirm) && st->col == c;
        bool live = st->confirm || c == 0 || dirty;
        if (on) options__R(p, fx, foot_y - 2, bw, ch + 6, L->focus);
        RR(p, fx, foot_y - 2, bw, ch + 6, on ? L->accent : L->bar);
        T(p, fx + cw, foot_y + 1, names[c], on || live ? L->text : L->dim);
        hit(st, fx, foot_y - 2, bw, ch + 6, -1, -1, c, 0, 0);
        fx -= cw;
    }
    if (dirty && !st->confirm) T(p, x0 + pad, foot_y + 1, "* not applied", L->accent);
}

void opt_draw(const opt_def *d, opt_state *st, ui2d_ctx *u, const ui2d_font *font, float x, float y, float scale) {
    if (!st->open) return;
    if (u) ui2d_push_transform(u, x, y, scale);
    options__layout(d, st, u, font);
    if (u) ui2d_pop_transform(u);
}

static void click(const opt_def *d, opt_state *st, float x, float y, int button) {
    st->capture = -1;                     // (a key binding waiting: a click elsewhere drops it)
    for (int k = 0; k < st->nhits; k++) {
        const opt_hit *h = &st->hits[k];
        if (!(x >= h->x && x < h->x + h->w && y >= h->y && y < h->y + h->h)) continue;
        if (h->tab >= 0) {
            st->typing = -1;
            st->confirm = false;
            if (st->tab != h->tab) { st->tab = h->tab; st->focus = st->scroll = 0; }
        } else if (h->foot >= 0) {
            int n;
            row rows[OPT_ITEMS + OPT_SECTIONS];
            rows_of(d, st, rows, OPT_ITEMS + OPT_SECTIONS, &n);
            if (!st->confirm) st->focus = n;
            st->col = h->foot;
            activate(d, st);
        } else if (h->n >= 0) {
            if (st->confirm) return;
            if (st->typing >= 0 && st->typing != focused(d, st)) st->typing = -1;
            st->focus = h->n;
            int i = focused(d, st);
            if (i < 0) return;
            const opt_item *it = &d->items[i];
            if (it->type == OPT_SLIDER && x >= h->vx) {
                float bw = h->vw - 7 * d->look.font_size * 0.58f;
                float f = fmaxf(0, fminf(1, (x - h->vx) / fmaxf(1, bw)));
                opt_val v = st->edit[i];
                v.n = it->min + f * (it->max - it->min);
                set(d, st, i, &v);
            } else if (x >= h->vx || it->type == OPT_BOOL || it->type == OPT_BUTTON || it->type == OPT_PAGE) {
                if (it->type == OPT_ENUM) options__change(d, st, button == 1 ? -1 : 1, false); else activate(d, st);
            }
        }
        return;
    }
}

void opt_mouse(const opt_def *d, opt_state *st, float x, float y, bool down, int button) {
    if (!st->open) { st->mdown = false; return; }
    bool moved = x != st->mx || y != st->my;
    st->mx = x; st->my = y;
    if (down && !st->mdown) {             // (pressed)
        st->mdown = true;
        click(d, st, x, y, button);
        int i = focused(d, st);
        if (i >= 0 && d->items[i].type == OPT_SLIDER && !st->confirm) st->drag = i;
        return;
    }
    if (!down) { st->mdown = false; st->drag = -1; }
    if (st->drag >= 0 && moved) {         // (a slider held: where the mouse is)
        const opt_item *it = &d->items[st->drag];
        for (int k = 0; k < st->nhits; k++) {
            const opt_hit *h = &st->hits[k];
            if (h->n != st->focus) continue;
            float bw = h->vw - 7 * d->look.font_size * 0.58f;
            float f = fmaxf(0, fminf(1, (x - h->vx) / fmaxf(1, bw)));
            opt_val v = st->edit[st->drag];
            v.n = it->min + f * (it->max - it->min);
            set(d, st, st->drag, &v);
        }
        return;
    }
    if (moved && !down && st->typing < 0 && st->capture < 0 && !st->confirm)   // (hovering: the focus follows)
        for (int k = 0; k < st->nhits; k++) {
            const opt_hit *h = &st->hits[k];
            if (h->n >= 0 && x >= h->x && x < h->x + h->w && y >= h->y && y < h->y + h->h) st->focus = h->n;
        }
}

// ---- a menu: a file's def and its state together (what games and plugins hold) ----------------------------------

struct opt_menu { opt_def d; opt_state st; };
opt_menu *opt_menu_new(void) { opt_menu *m = calloc(1, sizeof *m); if (m) { opt_parse(&m->d, "{}", NULL, 0); opt_init(&m->d, &m->st); } return m; }
void opt_menu_free(opt_menu *m) { free(m); }
opt_def *opt_menu_def(opt_menu *m) { return &m->d; }
opt_state *opt_menu_state(opt_menu *m) { return &m->st; }

bool opt_menu_set(opt_menu *m, const char *json5, char *errs, int errcap) {   // a new text: the state kept where it fits
    opt_def *nd = malloc(sizeof *nd);
    if (!nd) return false;
    bool ok = opt_parse(nd, json5, errs, errcap);
    if (!ok) { free(nd); return false; }
    opt_state *old = malloc(sizeof *old);
    memcpy(old, &m->st, sizeof *old);
    opt_def *od = malloc(sizeof *od);
    memcpy(od, &m->d, sizeof *od);
    m->d = *nd;
    opt_init(&m->d, &m->st);
    for (int i = 0; i < m->d.nitems; i++) {   // (values by id, while they still fit)
        int j = opt_find(od, m->d.items[i].id);
        if (j < 0 || od->items[j].type != m->d.items[i].type) continue;
        const opt_item *it = &m->d.items[i], *was = &od->items[j];
        bool def_same = it->def_b == was->def_b && it->def_n == was->def_n && !strcmp(it->def_s, was->def_s);
        if (!def_same) continue;           // (its default changed: the new one shows)
        m->st.values[i] = old->values[j];
        m->st.edit[i] = old->edit[j];
        if (it->type == OPT_SLIDER) { m->st.values[i].n = opt_snap(it, m->st.values[i].n); m->st.edit[i].n = opt_snap(it, m->st.edit[i].n); }
    }
    m->st.open = old->open;
    m->st.tab = old->tab < m->d.ntabs ? old->tab : 0;
    m->st.focus = old->focus;
    m->st.col = old->col;
    m->st.shift = old->shift;
    free(old); free(od); free(nd);
    return true;
}

bool opt_menu_key(opt_menu *m, const char *key, bool down) { return opt_key(&m->d, &m->st, key, down); }
bool opt_menu_type(opt_menu *m, const char *text) { return opt_type(&m->d, &m->st, text); }
void opt_menu_update(opt_menu *m, double dt) { opt_update(&m->d, &m->st, dt); }
void opt_menu_mouse(opt_menu *m, float x, float y, bool down, int button) { opt_mouse(&m->d, &m->st, x, y, down, button); }
void opt_menu_draw(opt_menu *m, ui2d_ctx *u, const ui2d_font *f, float x, float y, float scale) { opt_draw(&m->d, &m->st, u, f, x, y, scale); }
void opt_menu_open(opt_menu *m, bool open) { if (open) opt_open(&m->d, &m->st); else opt_close(&m->d, &m->st); }
bool opt_menu_is_open(opt_menu *m) { return m->st.open; }
void opt_menu_size(opt_menu *m, float *w, float *h) { *w = m->d.look.w; *h = m->d.look.h; }
int opt_menu_events(opt_menu *m, opt_event *out, int cap) { return opt_events(&m->st, out, cap); }
const char *opt_menu_errors(opt_menu *m) { return m->d.errors; }
const char *opt_menu_value(opt_menu *m, const char *id, double *n) {   // applied: a string's text, or n
    const opt_val *v = opt_value(&m->d, &m->st, id);
    if (!v) return NULL;
    if (n) *n = v->n;
    return v->s;
}
