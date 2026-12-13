// escmenu.h: what Esc (or a pad's guide button) opens in a game running on its own (--standalone, or exported): go on, the volume,
// the whole screen, start again, quit. An options menu (options.h) of ours over the game's picture: the game waits meanwhile
// (online it doesn't: the others go on). A game that reads Escape itself (rp_key_pressed(w, "escape"), on_key, an action of
// its config/actions.json5) keeps it; /config window's `esc_menu: true` or `false` says it outright.
#pragma once
#include <stdbool.h>
#include "assets.h"
#include "code.h"
#include "world.h"

enum { ESC_NONE, ESC_AGAIN, ESC_QUIT, ESC_FULL, ESC_WINDOW };   // what's asked of the player's loop
typedef struct escmenu escmenu;
bool     escmenu_wanted(world *w, code *c);          // false: the game's own
escmenu *escmenu_new(code *c, bool online);          // (the volume as it was left here: set at once)
void     escmenu_free(escmenu *);
bool     escmenu_is_open(const escmenu *);
bool     escmenu_key(escmenu *, const char *key, bool down);   // true: taken (it's open, or this opens it)
void     escmenu_mouse(escmenu *, float x, float y, int w, int h, int button, bool down);   // in pixels of a w x h view; button: 1 pressed now, 0 no
int      escmenu_step(escmenu *, double dt, bool full);   // full: the window fills the screen now. -> ESC_*
bool     escmenu_full(const escmenu *);              // it was left filling the screen
void     escmenu_draw(escmenu *, rd_backend *rd, rd_target t, assets *a, int w, int h);
