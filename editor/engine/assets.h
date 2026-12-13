// assets.h: a world's pictures, as rd images (docs/DESIGN.md §11).
//
//   "/assets/ship.png" is <world>/assets/ship.png. Loaded when first asked for, kept, and loaded again when the
//   file changes (assets_poll): edit a picture and the game shows the new one.
//   An atlas, "/assets/lcd.atlas", is a JSON5 file naming parts of one picture:
//     { image: "/assets/lcd_on.png", frames: [{ name: "man1", x: 120, y: 230, w: 20, h: 28 }, ...] }
//   (".atlas", not ".json5": the world doesn't take it for a component).
//   A mesh (editor/engine/meshes.h): a built-in shape's name ("cube"), "/assets/ship.obj" or ".glb" / ".gltf" / ".fbx", or "file:<a path>" (the
//   model viewer). Reloaded when its file changes, as pictures are.
//   And the targets 3D cameras draw into: kept here, one a key (a camera node), reused frame to frame.
#pragma once
#include "../render/rd.h"
#include <SDL3/SDL.h>
#include <stdbool.h>
#include "meshes.h"

typedef struct assets assets;
typedef struct asset_pic {                // a picture, or a part of one (a frame)
    rd_image image;
    int w, h;                             // the picture's pixels (a frame: the whole sheet's)
    float x, y, fw, fh;                   // the part: x, y, w, h in pixels (the whole picture: 0, 0, w, h)
} asset_pic;

assets *assets_new(rd_backend *rd, const char *world_dir);
void    assets_free(assets *);
// on a worker, once a world is read: the pictures and meshes its components name, decoded; assets_get and assets_mesh take
// them from there (any assets', of that folder). Those nobody asked for go by assets_ahead_drop (a frame; all: closing)
struct world;
void    assets_ahead(struct world *, SDL_AtomicInt *stop);
void    assets_ahead_drop(bool all);
void    assets_resting(assets *);         // no world, only a folder of files shown: not looked at again (a file opened by its own path is)
int     assets_poll(assets *);            // pictures changed on disk: loaded again. -> how many
// a picture ("/assets/ship.png"), or an atlas' frame ("/assets/lcd.atlas", "man1"). false: not there (logged once)
bool    assets_get(assets *, const char *path, const char *frame, asset_pic *out);
// a tile map (editor/engine/tilemap.h): "/assets/level.tmap" (or "level.tmap"); its tileset's world path in tileset.
// Read again when its file changes (a bad edit: the last good one stays)
typedef struct tmap tmap;
bool    assets_tmap(assets *, const char *path, const tmap **out, char *tileset, size_t cap);
typedef struct asset_mesh {
    rd_mesh mesh;
    float lo[3], hi[3];                   // its bounds
    const rd_vtx3 *v; int nv;             // its triangles, kept for picking
    const uint32_t *i; int ni;
    uint32_t uid;                         // whose copy this is (a posed one: its own; else its file's)
    rd_image image;                       // its own picture (a glTF's base colour): used when the node names none
} asset_mesh;
bool    assets_mesh(assets *, const char *name, asset_mesh *out);   // false: not there (logged once)
const mesh_data *assets_mesh_data(assets *, const char *name);      // its data (clips, blend shapes: meshes.h); NULL: not there
// an animated mesh posed (meshes.h mesh_pose) for key (a node: idx << 32 | gen): a mesh of its own, posed again only
// when the pose (or the file) changes; let go when not asked for 3 s. Not animated: the mesh itself. false: not there
bool    assets_posed(assets *, uint64_t key, const char *name, const mesh_pose_in *in, asset_mesh *out);
// a square of 1 x 1 (its middle at 0, x right, y up, facing +z) with that part of a picture on it (billboards: one a part)
rd_mesh assets_quad(assets *, float u0, float v0, float u1, float v1);
// the target for a key (a camera node: idx << 32 | gen), w x h pixels; kept until assets_free
// its mesh put on the GPU if it isn't yet: a posed one is, only when it's drawn whole (far ones are drawn by a simpler copy)
rd_mesh assets_drawn(assets *, asset_mesh *);
// the same, posed by the GPU: its mesh (the file's own, whole or a simpler level's: many nodes, one draw), its pose (vec4s of rd_item3.pose)
// and a box round it. false: not animated, or it can't be: assets_posed, then
typedef struct asset_skin { rd_mesh mesh; const float *pose; int vec4s, njoints, nmorphs; float lo[3], hi[3]; rd_image image; int nv; } asset_skin;
bool    assets_skin(assets *, uint64_t key, const char *name, const mesh_pose_in *in, asset_skin *out);
rd_mesh assets_skin_level(assets *, const char *name, int level);   // 0: none simpler (the whole one)
extern bool assets_cpu_poses;             // (tests: as if the GPU couldn't)
// the poses drawn lately, each on a CPU, before the frame asks for them one by one: pose fills a node's (key, name) as it's now
void assets_poses_ahead(assets *, bool (*pose)(void *ud, uint64_t key, const char *name, const mesh_data *, mesh_pose_in *in, float morphs[256]), void *ud);
rd_target assets_target(assets *, uint64_t key, int w, int h);
rd_backend *assets_rd(assets *);
const char *assets_dir(assets *);         // the world's folder its paths are in
// a particle effect (editor/engine/particles.h) by name: "/assets/x.pfx", "x.pfx" (assets/x.pfx, else the preset x), or a
// preset ("fire"). Files are read again when they change. false: none (logged once)
struct fx_def;
bool assets_fx(assets *, const char *name, struct fx_def *out);
// a material's shader: "/assets/wave.frag" (or "wave.frag"), as compiled by editor/tools/shaders.py (wave.frag.spv and
// wave.frag.msl beside it). Loaded again when the compiled file changes. false: not there or not compiled (logged)
bool    assets_shader(assets *, const char *name, rd_shader *out);
bool    assets_shader3(assets *, const char *name, rd_shader *out);   // a 3D material's (editor/render/shaders/material3d.glsl)
// a picture made in memory, under a path (tests)
void    assets_put(assets *, const char *path, int w, int h, const void *rgba);
