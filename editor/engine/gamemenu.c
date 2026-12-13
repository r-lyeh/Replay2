// gamemenu.c: options menus in a game (gamemenu.h)
#include "gamemenu.h"
#include "stage.h"
#include <SDL3/SDL.h>
#include <string.h>
#include <stdlib.h>

enum { GAMEMENU_MAX = 16 };
static struct gamemenu { world *w; char path[512], file[1200]; SDL_Time mtime; Uint64 looked; opt_menu *m; } gamemenus_[RP_CTXS][GAMEMENU_MAX];
#define gamemenus gamemenus_[rp_ctx]

const char *gamemenu_file(world *w, node_h n) {
    static char outs[RP_CTXS][512];
    char *out = outs[rp_ctx];
    out[0] = 0;
    int k = w ? world_kind(w, "options", false) : -1;
    const value *v = k >= 0 && world_has(w, n, k) ? world_get_value(w, n, k) : NULL;
    if (v && v->kind == V_OBJ) { const value *f = value_get(v, "value"); if (!f || f->kind != V_STR) f = value_get(v, "file"); v = f; }
    if (!v || v->kind != V_STR || !*v->s) return out;
    if (v->s[0] == '/') SDL_strlcpy(out, v->s, 512);
    else SDL_snprintf(out, 512, "/assets/%s", v->s);
    if (!strchr(strrchr(out, '/'), '.')) SDL_strlcat(out, ".options", 512);
    return out;
}

opt_menu *gamemenu_of(world *w, node_h n) {
    if (!w || !n.idx || !world_alive(w, n)) return NULL;
    const char *wp = gamemenu_file(w, n);
    if (!*wp) return NULL;
    char path[512], file[1200];
    world_path(w, n, path, sizeof path);
    SDL_snprintf(file, sizeof file, "%s%s", world_dir(w), wp);
    struct gamemenu *g = NULL, *free_slot = NULL;
    for (int i = 0; i < GAMEMENU_MAX; i++) {
        if (gamemenus[i].w == w && !strcmp(gamemenus[i].path, path)) g = &gamemenus[i];
        else if (!gamemenus[i].w && !free_slot) free_slot = &gamemenus[i];
    }
    if (!g) {
        if (!free_slot) { free_slot = &gamemenus[0]; opt_menu_free(free_slot->m); memset(free_slot, 0, sizeof *free_slot); }
        g = free_slot;
        g->w = w;
        SDL_strlcpy(g->path, path, sizeof g->path);
        g->m = opt_menu_new();
    }
    Uint64 now = SDL_GetTicks();
    if (strcmp(g->file, file) || now - g->looked > 300) {
        g->looked = now;
        SDL_PathInfo info;
        bool fresh = strcmp(g->file, file) != 0;
        if (SDL_GetPathInfo(file, &info) && (fresh || info.modify_time != g->mtime)) {
            size_t len = 0;
            char *text = SDL_LoadFile(file, &len);
            if (text) {
                char err[256] = "";
                opt_menu_set(g->m, text, err, sizeof err);
                if (err[0]) SDL_Log("%s: %s", wp, err);
                SDL_free(text);
                int ka = world_kind(w, "actions", false);   // (a key not rebound: the game's own, shown)
                node_h cfg = world_at(w, "/config");
                const value *acts = ka >= 0 && cfg.idx && world_has(w, cfg, ka) ? world_get_value(w, cfg, ka) : NULL;
                opt_def *d = opt_menu_def(g->m);
                for (int i = 0; acts && i < d->nitems; i++) {
                    const value *ks = d->items[i].type == OPT_KEY ? value_get(acts, d->items[i].action) : NULL;
                    if (ks && ks->kind == V_LIST && ks->count) ks = &ks->items[0];
                    if (ks && ks->kind == V_STR) SDL_strlcpy(d->items[i].text, ks->s, sizeof d->items[i].text);
                }
                if (fresh) {                  // (a new menu: the values the node kept)
                    int k = world_kind(w, "options", false);
                    const value *v = k >= 0 ? world_get_value(w, n, k) : NULL;
                    const value *vals = v && v->kind == V_OBJ ? value_get(v, "values") : NULL;
                    if (vals && vals->kind == V_OBJ) {
                        char *j = value_write(vals);
                        if (j) { opt_values_read(opt_menu_def(g->m), opt_menu_state(g->m), j); free(j); }
                    }
                }
            }
            g->mtime = info.modify_time;
            SDL_strlcpy(g->file, file, sizeof g->file);
        }
    }
    return g->m;
}

void gamemenu_forget(world *w) {           // (a worker's too: its world comes to the main thread at its end)
    for (int c = 0; c < RP_CTXS; c++) for (int i = 0; i < GAMEMENU_MAX; i++) if (gamemenus_[c][i].w == w) { opt_menu_free(gamemenus_[c][i].m); memset(&gamemenus_[c][i], 0, sizeof gamemenus_[c][i]); }
}
#undef gamemenus
