// browser.h: the asset browser, the editor's Assets panel (docs/DESIGN.md §21): a world's assets/ folder as tiles
// with previews (pictures, meshes rendered, a particle effect's frame, a sound's wave) or as a list, a colour a
// kind (UE5's content browser). Folders first, then files, by name.
//
//   Ctrl+A or Ctrl+E (the mouse over it): everything shown picked.
//   Navigation: double-click a folder (or Enter); Back (Alt+Left), Up (Backspace), the path bar's segments.
//   Search: as you type, in this folder and the ones below it (part of a name, or a pattern: *.png, ship?).
//   A file: click selects (its size, picture size, path below), double-click (or Enter) opens it in its plugin's
//   tab; drag it onto the game view: a node that shows it (a picture, a mesh, an effect) where it's dropped.
//   Right-click: Open, Rename (F2), Duplicate, Delete (Del: to the world's .trash/), Copy path ("/assets/x.png",
//   for a component), Show in folder; a game's folder: Regenerate thumbnail (its picture taken again: played unseen, here);
//   on the background: New folder, New <a plugin's template>. A game's folder shows its picture (thumbs.h).
#pragma once
#include "render/rd.h"
#include "engine/assets.h"
#include "plugins.h"
#include "ux/ux.h"
#include <stdbool.h>

typedef struct browser browser;

typedef struct browser_io {
    rd_backend *rd;                       // (mesh previews: rendered into targets of their own)
    assets *assets;
    plugins *plugins;
    const char *world_dir;
    const char *root;                     // the folder shown (NULL: <world_dir>/assets)
    ux *ux;                               // drawn with (editor/ux), in a frame the editor began
    const char *thumbs_ini;               // replay.ini: games' pictures (thumbs.h), a game folder's tile shows its own
} browser_io;

typedef struct browser_out {
    char open[1024];                      // a file to open (its full path), or ""
    char dragging[512];                   // a file being dragged ("/assets/x.png"), or ""
    bool dropped;                         // ... let go this frame (where: the mouse)
    char world[1024];                     // a world's folder double-clicked: to open (it has config/ or systems/)
    char thumb_again[16384];              // right-click > Regenerate thumbnail(s): the games' folders (full paths), a '\n' after each
} browser_out;

browser *browser_new(void);
void browser_free(browser *);
void browser_panel(browser *, const browser_io *io, browser_out *out);
void browser_refresh(browser *);
bool browser_new_project(const char *dir, const char *name, char *out, size_t cap);   // a new game's folder in dir, from editor/template: its name (name, or name2...)
void browser_show(browser *, const char *where);   // a folder of assets/, or a file there (its folder, it selected)          // (the folder read again: files changed)

// a search's test of a name: a part of it (any case), or with * and ? the whole of it ("*.png", "ship?.png")
bool browser_match(const char *search, const char *name);
