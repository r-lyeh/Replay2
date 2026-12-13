// meshes.h: mesh data on the CPU: the built-in shapes, Wavefront OBJ, glTF and FBX files (docs/DESIGN.md §19, §34,
// §37), and their animation: skins (joints, clips), blend shapes, posed on the CPU.
//
//   The built-in shapes are Replay's: 1 m across, centred on the origin, y up.
//     "cube", "sphere", "cylinder", "cone", "capsule" (0.25 m radius), "torus", "triangle" (facing +z),
//     "plane" (1 x 1 on the ground: y = 0, facing up).
//   An OBJ: v, vt, vn and f (polygons: fans; negative indices: from the end); no vn: flat normals;
//   o, g, s, usemtl and mtllib are skipped (one mesh, one colour: the mesh component's).
//   uv: top-down (an OBJ's v is flipped).
#pragma once
#include "../render/rd.h"
#include <stdbool.h>

// animation (Replay's mesh3d.h, the same forms): a skin moves the vertices (in bind space, up to 4 binds and
// weights each); a bind is a joint and its inverse bind matrix (glTF: a bind a joint; FBX: a cluster); joints
// have a parent and a rest pose; clips key the joints' translation, rotation, scale and the blend shapes' weights.
// Blend shapes (morphs): offsets for a range of vertices, weighted, added before the skin.
typedef struct mesh_joint { int parent; float t[3], r[4], s[3]; bool has_matrix; float matrix[16], base[16]; char name[64]; } mesh_joint;   // base: a root joint's ancestors in the world
typedef struct mesh_chan { int joint, path, n; float *times, *vals; bool step; } mesh_chan;   // path: 0 translation, 1 rotation (x, y, z, w), 2 scale, 3 a morph's weight (joint: the morph)
typedef struct mesh_morph { char name[64]; int first, count; float *dpos, *dnrm, def; } mesh_morph;   // def: its weight with no clip; dnrm: NULL when none
typedef struct mesh_clip { char name[64]; float duration; int nchan; mesh_chan *chan; int src; float start; bool loops; } mesh_clip;   // src >= 0: a sub-clip, start s into that clip
typedef struct mesh_anim {
    uint16_t *jnt; float *wgt;            // 4 binds, 4 weights a vertex (NULL: no skin)
    int njoints, nbinds, nmorphs, nclips;
    mesh_joint *joints;
    int *bind_joint; float *ibm;          // a bind's joint, its inverse bind matrix (16 floats, column-major)
    mesh_morph *morphs;
    mesh_clip *clips;
} mesh_anim;

typedef struct mesh_data {
    rd_vtx3 *v; int nv;
    uint32_t *i; int ni;                  // 3 a triangle
    float lo[3], hi[3];                   // the bounds (the rest pose's)
    uint8_t *tex; int tw, th;             // its own picture (a glTF's or FBX's base colour), RGBA; NULL: none
    mesh_anim *anim;                      // NULL: not animated (no skin, no blend shapes)
} mesh_data;

bool mesh_builtin(const char *name, mesh_data *out);                       // false: no such shape
bool mesh_obj(const char *text, mesh_data *out, char *err, int errcap);    // false: not an OBJ (err: why)
// a glTF 2.0 file (.gltf, .glb): every mesh where its node puts it, as one; vertex colours times the materials'
// base colours; the base colour picture (a PNG) when its parts share one. note: what was left out (animations...)
bool mesh_gltf(const char *path, mesh_data *out, char *err, int errcap, char *note, int notecap);
// an FBX file (editor/engine/3rd/ufbx): every visible mesh where its node puts it (meters, y up), its skin, blend shapes
// and animation stacks (sampled at the file's frame rate); the base colour picture when its parts share one
bool mesh_fbx(const char *path, mesh_data *out, char *err, int errcap, char *note, int notecap);
// a MagicaVoxel file (vox.c): what its scene shows, 0.1 m a voxel, y up, its palette in the vertices' colours
bool mesh_vox(const char *path, mesh_data *out, char *err, int errcap);
// a file: by its extension, glTF (.gltf, .glb), FBX (.fbx), MagicaVoxel (.vox) or else OBJ. An animated one's sub-clips: lines
// "frame: 66-85 Run (Loop)" in "<file>@animlist.txt" or "animlist.txt" beside it (frames of its first clip)
bool mesh_file(const char *path, mesh_data *out, char *err, int errcap, char *note, int notecap);
void mesh_data_free(mesh_data *);

// ---- posing ----
// a pose: a clip (-1: the rest pose) at t seconds (wrapped when it loops), a second one blended over it by w (0:
// the first alone), the blend shapes' weights set by hand (nmorphs of them, NaN: the clip's; NULL: none set)
typedef struct mesh_pose_in { int clip; float t; bool loop; int clip2; float t2, w2; bool loop2; const float *morphs; } mesh_pose_in;
int  mesh_clip_index(const mesh_data *, const char *name);   // by name, or "1", "2"... -> 0-based | -1
int  mesh_morph_index(const mesh_data *, const char *name);  // by name, or what's after its last '_' ("Face01_mouthO": "mouthO")
// its vertices posed into out (nv of them): blend shapes, then the skin. joints: their matrices in the model's
// space (16 floats each), or NULL. false: not animated (out: the base's)
bool mesh_pose(const mesh_data *, const mesh_pose_in *, rd_vtx3 *out, float *joints);
// the same pose for the GPU (rd.h's rd_item3.pose): pose has mesh_pose_vec4s of them: each bind's matrix (3 rows), then the shapes' weights
int  mesh_pose_vec4s(const mesh_data *);
bool mesh_pose_gpu(const mesh_data *, const mesh_pose_in *, float *pose);
// where its vertices can be in that pose: a box round them all (never too small, a bit bigger than mesh_pose's)
typedef struct mesh_boxes { float (*b)[6]; int n; float still[6], reach; bool any_still; } mesh_boxes;   // a bind's vertices at rest (lo, hi); those with no joint; how far a shape moves one
void mesh_boxes_make(const mesh_data *, mesh_boxes *);
void mesh_boxes_free(mesh_boxes *);
void mesh_pose_bounds(const mesh_data *, const mesh_boxes *, const float *pose, float lo[3], float hi[3]);
// a simpler copy of a mesh, level 1 to 4 (a grid of 48, 24, 12, 6 cells along its longest side): map: each vertex's cluster; idx: its triangles
typedef struct mesh_clusters { int *map; uint32_t *idx; int nc, ni; } mesh_clusters;
void mesh_cluster(const rd_vtx3 *v, int nv, const uint32_t *ix, int ni, int level, mesh_clusters *out);   // (its arrays kept and grown: free them)
// what rd_backend.mesh_skin takes, whole (level 0) or simpler; false: it can't be posed there (free them all)
typedef struct mesh_gpu { rd_vtx3 *v; int nv; uint32_t *i; int ni; rd_vtx_skin *skin; float *moves; int nmoves; } mesh_gpu;
bool mesh_for_gpu(const mesh_data *, int level, mesh_gpu *out);
void mesh_gpu_free(mesh_gpu *);
// only the joints' matrices for a pose (16 floats each, in the model's space): false: no skin
bool mesh_joints(const mesh_data *, const mesh_pose_in *, float *joints);
const char *mesh_builtin_names(void);                                      // "cube, sphere, ..." (messages)
