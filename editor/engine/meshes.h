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
// a file: by its extension, glTF (.gltf, .glb), FBX (.fbx) or else OBJ. An animated one's sub-clips: lines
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
// only the joints' matrices for a pose (16 floats each, in the model's space): false: no skin
bool mesh_joints(const mesh_data *, const mesh_pose_in *, float *joints);
const char *mesh_builtin_names(void);                                      // "cube, sphere, ..." (messages)
