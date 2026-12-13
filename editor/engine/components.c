// components.c: the built-in component kinds (see components.h)
#include "components.h"
#include <stddef.h>

#define F(T, f, ty, d) { #f, ty, offsetof(T, f), d, NULL }
#define FS(T, f, s) { #f, F_STR, offsetof(T, f), 0, s }
#define FO(T, f, s, o) { #f, F_STR, offsetof(T, f), 0, s, 0, 0, o }   // (its choices: a list in the inspector)

void components_register(world *w) {
    static const schema s[] = {
        { "transform", 5, { F(c_transform, x, F_F32, 0), F(c_transform, y, F_F32, 0), F(c_transform, r, F_F32, 0),
                            F(c_transform, sx, F_F32, 1), F(c_transform, sy, F_F32, 1) }, sizeof(c_transform), false },
        { "color", 1, { { "rgba", F_RGBA, 0, (double)0xFFFFFFFFu, NULL } }, sizeof(c_color), true },
        { "rect", 3, { F(c_rect, w, F_F32, 10), F(c_rect, h, F_F32, 10), F(c_rect, fill, F_BOOL, 0) }, sizeof(c_rect), false },
        { "circle", 3, { F(c_circle, r, F_F32, 8), F(c_circle, fill, F_BOOL, 0), F(c_circle, n, F_I32, 24) }, sizeof(c_circle), false },
        { "text", 3, { FS(c_text, value, ""), F(c_text, size, F_F32, 1), FO(c_text, align, "", "|center|right") }, sizeof(c_text), false },
        { "vel", 2, { F(c_vel, x, F_F32, 0), F(c_vel, y, F_F32, 0) }, sizeof(c_vel), false },
        { "paddle", 3, { F(c_paddle, player, F_I32, 1), FS(c_paddle, up, "w"), FS(c_paddle, down, "s") }, sizeof(c_paddle), false },
        { "hidden", 1, { F(c_hidden, on, F_BOOL, 1) }, sizeof(c_hidden), true },
        { "image", 7, { FS(c_image, value, ""), F(c_image, w, F_F32, 0), F(c_image, h, F_F32, 0),
                        { "color", F_RGBA, offsetof(c_image, color), (double)0xFFFFFFFFu, NULL }, FS(c_image, frame, ""), FO(c_image, at, "", "|sheet"),
                        F(c_image, smooth, F_BOOL, 1) }, sizeof(c_image), false },
        { "transform3d", 10, { F(c_transform3d, x, F_F32, 0), F(c_transform3d, y, F_F32, 0), F(c_transform3d, z, F_F32, 0),
                               F(c_transform3d, rx, F_F32, 0), F(c_transform3d, ry, F_F32, 0), F(c_transform3d, rz, F_F32, 0),
                               F(c_transform3d, s, F_F32, 1), F(c_transform3d, sx, F_F32, 1), F(c_transform3d, sy, F_F32, 1),
                               F(c_transform3d, sz, F_F32, 1) }, sizeof(c_transform3d), false },
        { "tilemap", 4, { FS(c_tilemap, value, ""), FS(c_tilemap, layer, ""), { "color", F_RGBA, offsetof(c_tilemap, color), (double)0xFFFFFFFFu, NULL },
                          F(c_tilemap, smooth, F_BOOL, 0) }, sizeof(c_tilemap), false },
        { "mesh", 5, { FS(c_mesh, value, "cube"), { "color", F_RGBA, offsetof(c_mesh, color), (double)0xFFFFFFFFu, NULL },
                       FS(c_mesh, texture, ""), F(c_mesh, wire, F_BOOL, 0), F(c_mesh, unlit, F_BOOL, 0) }, sizeof(c_mesh), false },
    };
    for (int i = 0; i < (int)(sizeof s / sizeof s[0]); i++) world_register(w, &s[i]);
}

kinds components_kinds(world *w) {
    return (kinds){ world_kind(w, "transform", false), world_kind(w, "color", false), world_kind(w, "rect", false),
                    world_kind(w, "circle", false), world_kind(w, "text", false), world_kind(w, "vel", false),
                    world_kind(w, "paddle", false), world_kind(w, "hidden", false), world_kind(w, "image", false),
                    world_kind(w, "layer", true), world_kind(w, "transform3d", false), world_kind(w, "mesh", false),
                    world_kind(w, "camera3d", true), world_kind(w, "particles", true), world_kind(w, "tilemap", false) };
}

// (this file's macros end with it: Replay2 builds as one translation unit, replay.c)
#undef F
#undef FS
