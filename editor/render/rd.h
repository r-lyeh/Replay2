// rd.h: the rendering interface (docs/DESIGN.md §8.3). The engine and the editor draw only through
// this; a backend sits behind it: rd_sdl (SDL_GPU + SDL_Renderer). (A software one, rd_cpu, was dropped: a
// machine without a GPU uses a software Vulkan driver, lavapipe or SwiftShader, as the tests do on Linux.)
//
// So far: render targets, images (RGBA8 pictures to draw with), passes of coloured and textured triangles
// (blended: rd_blend, premultiplied alpha), meshes and 3D passes (depth, the sun and ambient light, a shadow map),
// present, read back. The editor's UI is ui2d's triangles in a pass (editor/engine/ui2d_rd.c). Resources are
// handles; nothing is kept between frames but targets, images and meshes.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct { uint32_t id; } rd_target;          // 0: none

typedef struct { uint32_t id; } rd_image;           // 0: none (white: plain colour)
#define RD_TARGET_IMAGE(t) ((rd_image){ 0x80000000u | (t).id })   // a target drawn as an image (a 3D camera's picture)

typedef struct rd_vtx { float x, y, u, v; uint8_t rgba[4]; } rd_vtx;   // rgba: straight alpha, times the image

// how an item's pixels go onto the target's (the colours premultiplied by their alpha first): over it (alpha),
// added (light: glows, fire, sparks), multiplied (shade: shadows, tints), screened (lighter, never past white)
typedef enum { RD_BLEND_ALPHA, RD_BLEND_ADD, RD_BLEND_MULTIPLY, RD_BLEND_SCREEN, RD_BLEND_SOFT, RD_BLENDS } rd_blend;   // soft: alpha, no depth written (smoke)

// a material's fragment shader (2D items): GLSL compiled offline (editor/tools/shaders.py) to SPIR-V and MSL, written
// against editor/render/shaders/material.glsl: one sampler (the item's image), one uniform block (rd_material_ubo)
typedef struct { uint32_t id; } rd_shader;          // 0: none (the built-in one)
enum { RD_SHADER_2D, RD_SHADER_3D };
typedef struct rd_material_ubo { float time[4]; float params[8]; float size[4]; } rd_material_ubo;   // size: w, h, 1/w, 1/h of the image

typedef struct rd_item {                            // a list of triangles (3 vertices each)
    const rd_vtx *v; int count;
    float xform[6];                                 // x' = a x + b y + c, y' = d x + e y + f (clip space, y up)
    rd_image image;                                 // sampled at the vertices' u, v (0..1, top-down)
    bool smooth;                                    // bilinear; false: nearest (pixel art)
    uint8_t blend;                                  // rd_blend (0: alpha)
    rd_shader shader;                               // a material's (0: the built-in: the image times the colour)
    float params[8];                                // the material's numbers (rd_material_ubo.params)
} rd_item;

// 3D: a mesh is vertices and triangles (indices), kept in the backend; an item is a mesh where a model matrix
// puts it, in a colour (times an image), solid or its edges (wire); a pass draws items with depth into a
// target from a camera (view, projection), lit by the sun (a direction, a colour; ambient for the rest), in
// its shadow when shadows are on (a shadow map rendered first, from the sun: light_vp). Matrices: column-major,
// clip space y up, depth 0..1 (editor/engine/mat4.h).
typedef struct { uint32_t id; } rd_mesh;            // 0: none
typedef struct rd_vtx3 { float p[3], n[3], uv[2]; uint8_t rgba[4]; } rd_vtx3;   // rgba: the vertex's colour (times the item's)
// an animated mesh's vertices, posed on the GPU: up to 4 joints and their weights (65535: 1), and where its blend shapes' moves
// start (rd_backend.mesh_skin's moves: a vec4 a position, one a normal, a shape), or RD_NO_MORPH
typedef struct rd_vtx_skin { uint16_t j[4], w[4]; uint32_t morph; } rd_vtx_skin;
#define RD_NO_MORPH 0xffffffffu
typedef struct rd_item3 {
    rd_mesh mesh;
    float model[16];
    uint8_t rgba[4];                                // straight alpha
    rd_image image;                                 // times the colour, at the vertices' uv (0: none)
    bool wire, unlit, smooth;                       // edges only; no lighting (the colour as it is); bilinear
    uint8_t blend;                                  // rd_blend: other than alpha, it writes no depth and casts no shadow
    rd_shader shader;                               // a 3D material's (RD_SHADER_3D; 0: the built-in)
    float params[8];                                // its numbers
    bool foliage;                                   // its mesh's uv: how far each vertex sways (m), whole up to (m)
    int pose, njoints, nmorphs;                     // a mesh_skin's: its pose in the pass's poses, from that vec4 (3 rows a joint, then the shapes' weights, 4 a vec4)
} rd_item3;
typedef struct rd_pass3 {
    rd_target target;
    float clear_rgba[4];
    float view_proj[16];
    float sun_dir[3], sun_rgb[3], ambient_rgb[3];   // the sun's direction (where its light goes), 0..1 colours
    bool shadows;
    int shadow_res;                                 // the shadow map's pixels a side (0: 1024)
    float light_vp[16];                             // the sun's view-projection (an orthographic box over the scene)
    float shadow_bias;
    const rd_item3 *items; int count;
    const float *poses; int nposes;                 // the animated items' poses: nposes vec4s
    const rd_vtx3 *lines; int nlines;               // lines over it (debug): 2 vertices a line, their rgba, unlit
    int nlines_over;                                // the last ones of them drawn over everything (x-ray: no depth test)
    float time;                                     // seconds, for materials (and foliage's sway)
    float eye[3];                                   // where it's seen from (foliage's fading)
} rd_pass3;

typedef struct rd_pass {
    rd_target target;
    bool clear; float clear_rgba[4];
    float time;                                     // seconds: materials' rd_material_ubo.time[0]
    const rd_item *items; int count;
} rd_pass;

typedef struct rd_desc {
    void *window;                                   // SDL_Window*; NULL: offscreen only (tests)
    bool vsync, debug;
} rd_desc;

typedef struct rd_backend rd_backend;
struct rd_backend {
    const char *name;
    void *self;                                     // the backend's own state
    bool (*init)(rd_backend *, const rd_desc *);
    void (*shutdown)(rd_backend *);
    // a target of w x h pixels (RGBA8); with t.id set: that one, resized (contents lost) when the size differs
    rd_target (*target)(rd_backend *, rd_target t, int w, int h);
    void (*target_size)(rd_backend *, rd_target, int *w, int *h);
    void (*frame_begin)(rd_backend *);
    void (*pass)(rd_backend *, const rd_pass *);
    // an image: w x h RGBA8 pixels, top-down, straight alpha. With old.id set: that one, its pixels replaced
    // (and resized when the size differs)
    rd_image (*image)(rd_backend *, rd_image old, int w, int h, const void *rgba);
    void (*image_free)(rd_backend *, rd_image);
    // a material's fragment shader, from its compiled forms (the backend takes the one its GPU wants; either can
    // be NULL). With old.id set: that one, replaced. 0: not made (rd_error says why)
    // kind: RD_SHADER_2D (editor/render/shaders/material.glsl's) or RD_SHADER_3D (material3d.glsl's)
    rd_shader (*shader)(rd_backend *, rd_shader old, int kind, const void *spv, size_t spv_n, const void *msl, size_t msl_n);
    void (*shader_free)(rd_backend *, rd_shader);
    // a mesh: nv vertices, ni indices (3 a triangle); with old.id set: that one, replaced
    rd_mesh (*mesh)(rd_backend *, rd_mesh old, const rd_vtx3 *v, int nv, const uint32_t *idx, int ni);
    // the same, posed on the GPU by each item (rd_item3.pose): skin: nv of them; moves: nmoves vec4s (blend shapes; NULL: none)
    rd_mesh (*mesh_skin)(rd_backend *, rd_mesh old, const rd_vtx3 *v, int nv, const uint32_t *idx, int ni, const rd_vtx_skin *skin, const float *moves, int nmoves);
    void (*mesh_free)(rd_backend *, rd_mesh);
    void (*pass3)(rd_backend *, const rd_pass3 *);
    // the target to the window (scaled to fill it) and the frame finished
    void (*present)(rd_backend *, rd_target);
    // top-down RGBA8, w*h*4 bytes; waits for the GPU
    bool (*read_pixels)(rd_backend *, rd_target, void *rgba);
    // the last 3D pass: its items, and the draws they took (instanced: a run of the same mesh and image, one draw)
    void (*stats)(rd_backend *, int *items3, int *draws3);
};

extern char rd_sdl_gpu[160];              // the GPU it found and its driver ("NVIDIA GeForce RTX 3060, vulkan")
rd_backend rd_sdl(void);

const char *rd_error(void);                         // why the last init failed
void rd_set_error(const char *fmt, ...);
