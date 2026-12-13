// escmenu.c: see escmenu.h
#include "escmenu.h"
#include "audio.h"
#include "options.h"
#include "ui2d_rd.h"
#include "../strings.h"
#include <stdlib.h>
#include <string.h>

struct escmenu { opt_menu *m; code *c; ui2d_ctx *u; float mx, my; bool mdown; };

static bool escmenu__reads(const char *text) {   // a line of a system that asks for the key ("escape" in a list of keys isn't: Pong's)
    for (const char *p = text; (p = strstr(p, "\"escape\"")) != NULL; p++) {
        const char *a = p, *b = p;
        while (a > text && a[-1] != '\n') a--;
        while (*b && *b != '\n') b++;
        for (const char *q = a; q < b; q++) if (!strncmp(q, "//", 2)) { b = q; break; }
        for (const char *q = a; q < p && p < b; q++) if (!strncmp(q, "pressed(", 8) || !strncmp(q, "released(", 9) || !strncmp(q, "strcmp(", 7)) return true;
    }
    return false;
}
static bool escmenu__in(const value *v) {
    if (v->kind == V_STR) return !strcmp(v->s, "escape");
    if (v->kind == V_LIST || v->kind == V_OBJ) for (int i = 0; i < v->count; i++) if (escmenu__in(&v->items[i])) return true;
    return false;
}
bool escmenu_wanted(world *w, code *c) {
    node_h cfg = world_at(w, "/config");
    int kw = world_kind(w, "window", false), ka = world_kind(w, "actions", false);
    const value *v = cfg.idx && kw >= 0 && world_has(w, cfg, kw) ? world_get_value(w, cfg, kw) : NULL, *e = v && v->kind == V_OBJ ? value_get(v, "esc_menu") : NULL;
    if (e && e->kind == V_BOOL) return e->b;
    const value *acts = cfg.idx && ka >= 0 && world_has(w, cfg, ka) ? world_get_value(w, cfg, ka) : NULL;
    if (acts && escmenu__in(acts)) return false;
    for (int i = 0; c && i < code_count(c); i++) {
        char *text = SDL_LoadFile(code_at(c, i)->file, NULL);
        bool own = text && escmenu__reads(text);
        SDL_free(text);
        if (own) return false;
    }
    return true;
}

static void escmenu__do(escmenu *e) { double v = 1; opt_menu_value(e->m, "volume", &v); audio_bus_volume("master", (float)v); }
escmenu *escmenu_new(code *c, bool online) {
    escmenu *e = calloc(1, sizeof *e);
    e->m = opt_menu_new();
    e->c = c;
    value o = value_obj(), items = value_list();
    struct { const char *id, *type, *label, *text, *tip; } it[] = {
        { "go", "button", TR("ESC_GO", "Continue"), TR("ESC_PLAY", "Play"), TR("ESC_GO_TIP", "Back to the game (Esc)") },
        { "volume", "slider", TR("ESC_VOLUME", "Volume"), "", TR("ESC_VOLUME_TIP", "Everything heard: left, right") },
        { "full", "bool", TR("ESC_FULL", "Fullscreen"), "", TR("ESC_FULL_TIP", "Or Alt+Enter, at any time") },
        { "again", "button", TR("ESC_AGAIN", "Start again"), TR("ESC_RESTART", "Restart"), TR("ESC_AGAIN_TIP", "The game from its beginning") },
        { "quit", "button", TR("ESC_QUIT", "Leave"), TR("ESC_QUIT_B", "Quit"), TR("ESC_QUIT_TIP", "Closes the game") },
    };
    for (int i = 0; i < 5; i++) {
        if (i == 3 && online) continue;
        value v = value_obj();
        value_set(&v, "id", value_str(it[i].id)); value_set(&v, "type", value_str(it[i].type)); value_set(&v, "label", value_str(it[i].label)); value_set(&v, "tip", value_str(it[i].tip));
        if (*it[i].text) { value_set(&v, "text", value_str(it[i].text)); value_set(&v, "action", value_str(it[i].id)); }
        if (i == 1) { value_set(&v, "default", value_num(1)); value_set(&v, "min", value_num(0)); value_set(&v, "max", value_num(1)); value_set(&v, "step", value_num(0.05)); value_set(&v, "percent", value_bool(true)); }
        value_push(&items, v);
    }
    value sec = value_obj(), secs = value_list(), look = value_obj();
    value_set(&sec, "name", value_str("")); value_set(&sec, "items", items);
    value_push(&secs, sec);
    value_set(&look, "w", value_num(300)); value_set(&look, "h", value_num(online ? 158 : 177));
    value_set(&o, "title", value_str(online ? TR("ESC_MENU", "Menu") : TR("ESC_TITLE", "Paused"))); value_set(&o, "plain", value_bool(true)); value_set(&o, "sections", secs); value_set(&o, "look", look);
    char *t = value_write(&o), err[200];
    opt_menu_set(e->m, t, err, sizeof err);
    free(t);
    value_free(&o);
    char *kept = code_setting(c, "esc_menu");
    if (kept) opt_values_read(opt_menu_def(e->m), opt_menu_state(e->m), kept);
    free(kept);
    escmenu__do(e);
    return e;
}
void escmenu_free(escmenu *e) { if (e) { opt_menu_free(e->m); if (e->u) ui2d_free(e->u); free(e); } }
bool escmenu_is_open(const escmenu *e) { return e && opt_menu_is_open(e->m); }
bool escmenu_full(const escmenu *e) { double v = 0; if (e) opt_menu_value(e->m, "full", &v); return v != 0; }
bool escmenu_key(escmenu *e, const char *key, bool down) {
    if (!e) return false;
    if (!opt_menu_is_open(e->m)) {
        if (!down || (strcmp(key, "escape") && strcmp(key, "pad guide"))) return false;
        opt_menu_open(e->m, true);
        opt_menu_state(e->m)->focus = 0;
        return true;
    }
    opt_menu_key(e->m, key, down);
    return true;
}
void escmenu_mouse(escmenu *e, float x, float y, int w, int h, int button, bool down) {
    if (!escmenu_is_open(e) || w <= 0 || h <= 0) return;
    float s = fmaxf(0.75f, fminf(w / 480.0f, h / 300.0f));
    e->mdown = down;
    opt_menu_mouse(e->m, (x - w / 2.0f) / s, (y - h / 2.0f) / s, down, button);
}
int escmenu_step(escmenu *e, double dt, bool full) {
    if (!e) return ESC_NONE;
    int what = ESC_NONE, fi = opt_find(opt_menu_def(e->m), "full");
    opt_state *st = opt_menu_state(e->m);
    opt_event ev[32];
    opt_menu_update(e->m, dt);
    int n = opt_menu_events(e->m, ev, 32);
    for (int i = 0; i < n; i++) {
        if (ev[i].kind == OPT_EV_CHANGE && !strcmp(ev[i].id, "volume")) escmenu__do(e);
        if (ev[i].kind == OPT_EV_CHANGE && !strcmp(ev[i].id, "full")) { full = st->values[fi].n != 0; what = full ? ESC_FULL : ESC_WINDOW; }
        if (ev[i].kind == OPT_EV_CLOSE) { char *v = opt_values_write(opt_menu_def(e->m), st); code_setting_put(e->c, "esc_menu", v); free(v); }   // (kept as it closes)
        if (ev[i].kind == OPT_EV_BUTTON) {
            opt_menu_open(e->m, false);
            what = !strcmp(ev[i].id, "again") ? ESC_AGAIN : !strcmp(ev[i].id, "quit") ? ESC_QUIT : ESC_NONE;
        }
    }
    if (fi >= 0) st->values[fi].n = st->edit[fi].n = full;   // (Alt+Enter, the system's: as it is)
    return what;
}
void escmenu_draw(escmenu *e, rd_backend *rd, rd_target t, assets *a, int w, int h) {
    if (!escmenu_is_open(e)) return;
    float s = fmaxf(0.75f, fminf(w / 480.0f, h / 300.0f));
    ui2d_font f;
    int px = (int)(opt_menu_def(e->m)->look.font_size * s + 0.5f);
    bool has = ui2d_rd_world_font(a, "", px < 8 ? 8 : px > 96 ? 96 : px, &f);
    if (!e->u) e->u = ui2d_new();
    ui2d_begin(e->u, (float)w, (float)h, NULL);
    ui2d_rect_fill(e->u, (ui2d_rect){ 0, 0, (float)w, (float)h }, 0, (ui2d_color){ 8, 9, 14, 150 });
    opt_menu_draw(e->m, e->u, has ? &f : NULL, w / 2.0f, h / 2.0f, s);
    ui2d_end(e->u);
    ui2d_rd_draw(rd, t, e->u, w, h, NULL);
}
