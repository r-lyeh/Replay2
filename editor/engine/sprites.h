// sprites.h: a .anim file (the sprite animator's, plugins/spriteanim: a sheet's frames, each its rectangle, anchor, pause,
// where it goes next, events, hitboxes) played in a game: a node's `anim`:
//   { file: "/assets/slime.anim", play: "idle", speed: 1, flip: false, smooth: false }
// drawn with its anchor at the node. What it shows is in its `shown` component, which the tick moves (code.c):
//   { play: "idle", anim: "idle", frame: 1, ms: 0, done: false }
// Another `play`: that animation, from its first frame. (An `anim` with `frames`, an atlas's, is draw2d.h's.)
#pragma once
#include <stdbool.h>
#include "value.h"
#include "world.h"

enum { SPRITE_ANIMS = 64, SPRITE_FRAMES = 128, SPRITE_HITS = 10 };
typedef struct sprite_frame { int r[4], pivot[2], pause, nhits, hits[SPRITE_HITS][4]; char jump[48]; char *events; } sprite_frame;   // events: one a line (NULL: none)
typedef struct sprite_anim { char name[48]; sprite_frame *f; int n; } sprite_anim;
typedef struct sprite_sheet { char path[512]; sprite_anim *a; int na; } sprite_sheet;   // path: its picture's, in the world ("/assets/slime.png")

const sprite_sheet *sprite_file(world *w, const char *name);   // read once, again when it changes (looked at twice a second). NULL: none, said once
int  sprite_find(const sprite_sheet *s, const char *anim);      // (-1: none; "": the first)
bool sprite_step(const sprite_sheet *s, int *anim, int *frame);   // after a frame's pause: where it goes. false: it ends there
// what a node shows: its sheet, which frame (0-based), flipped. false: it has no `anim` with a file
bool sprite_shown(world *w, node_h n, const sprite_sheet **s, int *anim, int *frame, bool *flip, bool *smooth);
