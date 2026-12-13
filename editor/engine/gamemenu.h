// gamemenu.h: options menus (options.h) in a game: a node's `options` component ({ value: "/assets/settings.options" },
// or "settings.options": its file) is a menu, drawn by draw2d at the node (its middle there, its units the world's)
// while it's open, and run by a system with rp_options (code.c): keys, the mouse, events, the values applied. The
// menu's state lives here, one a node, its file read again when it changes; the values applied also go to the
// node's `options.values` (so they save, and a menu made again starts from them).
#pragma once
#include <stdbool.h>
#include "world.h"
#include "options.h"

opt_menu *gamemenu_of(world *w, node_h n);            // the node's menu (NULL: no options component, or no file)
const char *gamemenu_file(world *w, node_h n);        // its file's world path ("" none)
void gamemenu_forget(world *w);                       // a world closed: its menus gone
