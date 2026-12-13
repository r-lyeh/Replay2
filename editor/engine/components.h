// components.h: the built-in component kinds, as C structs (a typed row is one of these) and their schemas.
// The same names and meanings as Replay's (docs/APIs.md §3), so worlds carry over. M2 adds kinds declared by
// games (RP_COMPONENT in .c, reflection in .c2) through the same world_register.
#pragma once
#include "world.h"

typedef struct c_transform { float x, y, r, sx, sy; } c_transform;   // local; r in radians; relative to the parent
typedef struct c_color { uint8_t r, g, b, a; } c_color;              // inherited by children; on disk [r, g, b(, a)]
typedef struct c_rect { float w, h; bool fill; } c_rect;             // centred on the node
typedef struct c_circle { float r; bool fill; int32_t n; } c_circle; // n: segments
typedef struct c_text { uint32_t value; float size; uint32_t align; } c_text;   // value, align ("", "center", "right"): interned strings
typedef struct c_vel { float x, y; } c_vel;
typedef struct c_paddle { int32_t player; uint32_t up, down; } c_paddle;
typedef struct c_hidden { bool on; } c_hidden;                       // on disk: true / false; skips the subtree
// a picture (editor/engine/assets.h), centred on the node: value its path ("/assets/ship.png"), or an atlas' (with
// frame); w, h its size (0: the picture's); color tints it (alpha fades it); at "sheet": a frame where it is
// on its sheet (the sheet centred on the node); smooth false: pixels stay square
typedef struct c_image { uint32_t value; float w, h; uint8_t color[4]; uint32_t frame, at; bool smooth; } c_image;

// 3D (docs/DESIGN.md §19): meters, y up; rotations in radians, applied y, then x, then z; s scales all three
typedef struct c_transform3d { float x, y, z, rx, ry, rz, s, sx, sy, sz; } c_transform3d;
// a mesh (editor/engine/meshes.h): value its name ("cube", "/assets/ship.obj"); color (times texture's, a picture's
// path); wire: its edges only; unlit: its colour as it is (no sun, no shadow)
typedef struct c_mesh { uint32_t value; uint8_t color[4]; uint32_t texture; bool wire, unlit; } c_mesh;
// particles is a value: an effect's name ("fire.pfx", "/assets/x.pfx", "fire"), or { value: name, <its fields> }
// (editor/engine/particles.h; draw2d plays it where the node is)
// camera3d is a value (editor/engine/draw3d.h): { w, h, eye, at, up, fov, near, far, clear, ambient, sun: { dir, color },
// shadows: { size, area } }

// their kinds in a world (looked up once a world is made: components_register)
// a tile map (editor/engine/tilemap.h): value its file ("/assets/level.tmap"); layer: one by name ("": all of them, by z);
// color: a tint; its top left at the node, a cell a tile's pixels
typedef struct c_tilemap { uint32_t value, layer; uint8_t color[4]; bool smooth; } c_tilemap;
typedef struct kinds { int transform, color, rect, circle, text, vel, paddle, hidden, image, layer, transform3d, mesh, camera3d, particles, tilemap; } kinds;   // layer, camera3d, particles: values
kinds components_kinds(world *w);
