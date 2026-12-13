// draw3d.h: 3D through rd (docs/DESIGN.md §19). A camera3d node is a 3D viewport: its subtree's meshes, drawn
// from its eye into a picture of its own (a target kept in assets), which draw2d puts at the node, w x h units
// centred there. Its subtree isn't drawn in 2D.
//
//   camera3d: { w, h: the picture in units (the game area's when none), eye: [x, y, z], at, up ([0, 1, 0]),
//               fov (degrees, vertical: 60), near (0.1), far (500), clear: [r, g, b(, a)], ambient: [r, g, b],
//               sun: { dir: [x, y, z] (where its light goes), color }, shadows: { size (pixels: 1024),
//               area (meters: 20, a box round `at`) } (or true / false) }
//   3D nodes: transform3d (relative to the parent's; none: the parent's), mesh, hidden (skips a subtree),
//   animator (an animated mesh's pose: { clip: "Run" (or its number, from 1), t: seconds, loop: true, blend: { clip,
//   billboard (a picture that faces the camera: draw3d.c), particles3d, impostor, landscape3d, foliage3d
//   t, w, loop } (a second clip over it, w 0..1), morphs: { mouthO: 1 } (blend shapes by name) }: the game moves t).
#pragma once
#include "world.h"
#include "assets.h"
#include "mat4.h"

typedef struct cam3d {
    float w, h;                           // the picture, in units
    vec3 eye, at, up;
    mat4 view, proj, vp;
    float clear[4], ambient[3], sun_dir[3], sun_rgb[3];
    bool shadows; int shadow_res; float shadow_area;
} cam3d;

// the camera3d of a node (false: none). gw, gh: the game area (w, h when the camera has none)
bool draw3d_camera(world *, node_h cam, float gw, float gh, cam3d *out);
// the same camera from another eye, looking at another point (up: +y): the editor's fly camera
void draw3d_look(cam3d *c, const float eye[3], const float at[3]);
// its subtree drawn into its picture (pw x ph pixels); selected (one of its nodes) boxed. -> the picture
// the debug lines drawn in the next renders (true, the default) or not (an editor's preview of a model)
void draw3d_debug(bool on);
// the key of the picture draw3d_render draws a camera into (assets_target): the world's and the camera's
uint64_t draw3d_target_key(const world *, node_h cam);
rd_image draw3d_render(assets *, world *, node_h cam, const cam3d *c, int pw, int ph, node_h selected);
// the mesh node in front at a point of the picture (u, v: -1..1, y up), with its distance (NODE_NONE: none)
node_h draw3d_pick(assets *, world *, node_h cam, const cam3d *c, float u, float v, float *dist);
// a node's matrix in the camera's space (its 3D parents' transforms, the camera's subtree only). false: not under it
bool draw3d_matrix(world *, node_h cam, node_h n, mat4 *out);
// a node's animator as a pose of that mesh (morphs: room for its blend shapes' weights). false: none, or not animated
bool draw3d_pose_of(world *, node_h n, const mesh_data *md, mesh_pose_in *in, float morphs[256]);
// a node's mesh (its mesh component's name), posed by its animator if it has one (assets_posed). false: not there
bool draw3d_node_mesh(assets *, world *, node_h n, const char *name, asset_mesh *out);
// the camera3d node a node is under (NODE_NONE: none)
node_h draw3d_camera_of(world *, node_h n);
// the ground grid (y = 0, gizmo3d.h's gz_grid round where the camera looks) in the next renders: the editor's, set
// round each draw3d_render by draw2d
extern bool draw3d_grid;
// the edges of a node's meshes (and its subtree's) where they turn away from the eye, and their open edges: 3D segments
// (a, b: the camera's space) in a buffer kept till the next call -> how many (its outline: draw2d's, yellow)
int draw3d_outline(assets *, world *, node_h cam, const cam3d *c, node_h n, const float (**segs)[6]);
// a ray (the camera's space) against the meshes and bounds3d shapes under a camera, skipping a subtree: what it hits
// first and how far along (NODE_NONE: nothing)
// a node's meshes' triangles (and its subtree's), posed, in the camera's space: a buffer kept till the next call -> how
// many (the selection's outline: draw2d rasterizes them into a mask and draws its edge)
int draw3d_tris(assets *, world *, node_h cam, const cam3d *c, node_h n, const float (**tris)[9]);
// the box round a node's meshes and its subtree's (the camera's space). false: none
bool draw3d_bounds(assets *, world *, node_h cam, node_h n, vec3 *lo, vec3 *hi);
node_h draw3d_ray(assets *, world *, node_h cam, vec3 o, vec3 d, node_h skip, float *dist);
extern int draw3d_culled;                 // the last draw3d_render: meshes left out (out of sight, no shadow in it)
extern float draw3d_time;                 // seconds, for 3D materials (draw2d sets it: the game's clock)
// a node's level of detail as last drawn (/config's lod: 0 near, 1.. simpler, past the last: culled); 0: none known
int draw3d_lod_of(const world *w, node_h n);
