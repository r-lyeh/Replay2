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
    int gizmo_hot;                        // the 2D gizmo's part lit (being dragged): 1 x, 2 y, 4 the middle, Rotate 1 its ring; 0 none
    // the editor's, stopped: the gizmos drawn (a selected 2D node's: a transform, not in a 3D picture; a 3D one's), the
    // selected 3D nodes outlined
    bool gizmo2d;
    // the 3D gizmo (gizmo3d.h): the part under the mouse or dragged (GZ_*), dragged (its ring drawn whole), its axes
    // the node's own (else the world's: Scale's always its own), several turned and scaled round their middle, the
    // ground grid under each camera3d, pixels a point (its sizes: points; 0: 1)
    int gizmo3d_hot;
    bool gizmo3d_drag, gizmo_local, gizmo_center, grid;
    float gizmo_unit;
    float grid2d;                         // a 2D grid over the game at this step (units; 0: none), doubled till 8 points apart
    const node_h *also; int nalso;        // the others selected: outlined too, and moved with it (the gizmo at their middle: Center)
} draw2d_view;
enum { DRAW2D_MOVE, DRAW2D_ROTATE, DRAW2D_SCALE };

void draw2d(rd_backend *rd, rd_target t, world *w, const draw2d_view *view);
int  draw2d_blend_of(const value *blend);
// an `anim` component's frame at that time ({ frames: [...], fps: 8, loop: true, start: 0 }; NULL: none)
const char *draw2d_anim(const value *anim, double time);   // a `blend` component's rd_blend: "alpha", "add", "multiply", "screen" (-1: not one)

// the topmost drawn node under a point of the target, in pixels (NODE_NONE: none); in a camera3d's picture,
// the mesh node in front there (the camera itself where there's none)

node_h draw2d_pick(world *w, const draw2d_view *view, int tw, int th, float px, float py);

// the selected 3D node's gizmo (under a camera3d), in the target's pixels: its camera's picture there (gizmo3d.h), the
// node's matrix (the camera's space), where the gizmo is (its place; with gizmo_center, the middle of the selected
// under that camera) and its view (gizmo3d's, in points of view->gizmo_unit pixels). false: none
#include "gizmo3d.h"
typedef struct draw2d_gizmo { gz_cam cam; mat4 M; vec3 at; gz_view v; node_h camera; } draw2d_gizmo;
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
