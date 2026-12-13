// draw2d.h: a world's 2D shapes drawn through rd. camera3d nodes: their 3D pictures (editor/engine/draw3d.h). An extract of docs/DESIGN.md §8.2: image (a picture or an
// atlas frame, tinted: editor/engine/assets.h), rect, circle, text (an 8x8 font, size units a pixel, from the node's
// origin at its top left), color (inherited), transform (relative to the parent), hidden (skips a subtree),
// layer (inherited: drawn in /data/layers' order, bottom to top; none: "default"), in tree order within a
// layer. One rd item a run of the same image. Lines, cameras and real fonts: later.
// The game area is Replay's: 640 x 480 units, the origin in its middle, y down, fitted in the target.
#pragma once
#include "world.h"
#include "../render/rd.h"
#include "assets.h"

typedef struct draw2d_view {
    float w, h;                           // the game area in units (0: /config's window { w, h }, else 640 x 480)
    assets *assets;                       // where images come from (NULL: none drawn)
    node_h selected;                      // outlined (NODE_NONE: nothing)
    // the editor's camera: that camera3d node seen from fly_eye, looking at fly_at, instead of its own eye
    // (drawn, picked and its gizmo placed so; the world isn't changed). fly.idx 0: none
    node_h fly;
    float fly_eye[3], fly_at[3];
    double time;                          // seconds, for materials (the game's clock); 0: the wall clock's
    int gizmo;                            // a selected 3D node's: DRAW2D_MOVE (arrows), DRAW2D_ROTATE (rings), DRAW2D_SCALE (handles)
    int gizmo_hot;                        // its part lit (being dragged): 1 + the axis (x, y, z), 4 the middle (scale: all); 0 none
    bool gizmo2d;                         // a selected 2D node (a transform, not in a 3D picture): its gizmo drawn too (same modes;
                                          // hot: 1 x, 2 y, 4 the middle, Rotate 1 its ring)
} draw2d_view;
enum { DRAW2D_MOVE, DRAW2D_ROTATE, DRAW2D_SCALE };

void draw2d(rd_backend *rd, rd_target t, world *w, const draw2d_view *view);
int  draw2d_blend_of(const value *blend);
// an `anim` component's frame at that time ({ frames: [...], fps: 8, loop: true, start: 0 }; NULL: none)
const char *draw2d_anim(const value *anim, double time);   // a `blend` component's rd_blend: "alpha", "add", "multiply", "screen" (-1: not one)

// the topmost drawn node under a point of the target, in pixels (NODE_NONE: none); in a camera3d's picture,
// the mesh node in front there (the camera itself where there's none)

node_h draw2d_pick(world *w, const draw2d_view *view, int tw, int th, float px, float py);

// the gizmo of the selected node when it's a 3D one (under a camera3d), in the target's pixels: its origin, its 3 arrows'
// tips (x, y, z: its parent's axes), how far along the axis (transform3d's units) a tip is, and the rings round each axis
// (DRAW2D_RING points round, the first again at the end; the ones behind the middle, away from the eye: back[i][k])
#define DRAW2D_RING 48
typedef struct draw2d_gizmo { float o[2], tip[3][2], len[3]; float ring[3][DRAW2D_RING + 1][2]; bool back[3][DRAW2D_RING + 1]; bool facing[3]; } draw2d_gizmo;
bool draw2d_gizmo_of(world *w, const draw2d_view *view, int tw, int th, draw2d_gizmo *out);
// the selected 2D node's gizmo (view->gizmo2d), in the game's units (draw2d_to_world's): its origin; Move's arrows
// along its parent's x and y, Scale's along its own; Rotate's ring; inv: the parent's 2x2 inverted (a world move ->
// its x, y); unit: units a target pixel. false: none (no transform, the root, or in a camera3d's picture)
typedef struct draw2d_gizmo2d { float o[2], tip[2][2], ring, inv[4], unit; } draw2d_gizmo2d;
bool draw2d_gizmo2d_of(world *w, const draw2d_view *view, int tw, int th, draw2d_gizmo2d *out);

// a point of the target, in pixels, in the game's units (the root's space)
void draw2d_to_world(world *w, const draw2d_view *view, int tw, int th, float px, float py, float *x, float *y);
// the 3D view (camera3d node) under a point of the target, and where the point's ray meets the ground (y = 0)
node_h draw2d_ground(world *w, const draw2d_view *view, int tw, int th, float px, float py, float at[3]);
