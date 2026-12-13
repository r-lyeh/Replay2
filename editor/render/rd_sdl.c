// rd_sdl.c: rd on SDL3 (docs/DESIGN.md §8.5), Kit's dual setup.
//
//   One SDL_GPUDevice. The SDL_Renderer is created on it (SDL_CreateGPURenderer) and owns the window's
//   swapchain. Everything else draws offscreen into SDL_GPUTextures (rd targets) in one command buffer a
//   frame; present() submits it, then the SDL_Renderer puts the chosen target on screen. Each target is
//   wrapped once as an SDL_Texture (SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER): no copies.
//   The editor's UI (ui2d) draws into a target as 2D items (pass); a target is an image as it is
//   (RD_TARGET_IMAGE).
//
//   Shaders: SPIR-V and MSL from editor/render/shaders/shaders.h (editor/tools/shaders.py); DXIL once dxc is used.
#include "rd.h"
#include "shaders/shaders.h"
#include <SDL3/SDL.h>
#include <stdarg.h>
#include "../engine/mat4.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MAX_TARGETS = 64 };

typedef struct rds_tex {                  // an image's texture, and the first member of a target
    SDL_GPUTexture *tex;
    int w, h, bpp;
} rds_tex;

typedef struct rds_target {
    rds_tex t;                            // first: its texture
    SDL_Texture *wrap;                    // the same texture for the SDL_Renderer
    SDL_GPUTexture *depth;                // made by the first 3D pass into it
    bool used;
} rds_target;

typedef struct rds_mesh { SDL_GPUBuffer *v, *i; int ni; uint32_t vn; SDL_GPUBuffer *sk, *mo; } rds_mesh;   // sk, mo: an animated one's joints and weights, its shapes' moves
//   // vn: its vertex buffer's bytes
// a 3D item as an instance (editor/render/shaders/mesh.vert's slot 1): its model matrix, normal matrix, colour, flags
typedef struct rds_inst { float model[16], normal[12], color[4], flags[4]; } rds_inst;

typedef struct rds_buf { SDL_GPUBuffer *buf; uint32_t cap; } rds_buf;

typedef struct rds {
    SDL_Window *win;
    SDL_GPUDevice *dev;
    SDL_Renderer *ren;
    SDL_GPUShaderFormat fmt;
    SDL_GPUGraphicsPipeline *quad_pipe[RD_BLENDS];
    SDL_GPUShader *quad_vs;               // (kept: materials' pipelines are made with it)
    struct rds_material { SDL_GPUShader *fs; SDL_GPUGraphicsPipeline *pipe[2][RD_BLENDS]; bool used, d3; } *mats;   // rd_shader id = index + 1
    int nmats;
    SDL_GPUSampler *linear, *nearest;
    rds_tex **images; int nimages;        // rd_image id = index + 1 (NULL: free)
    rds_tex *white;                       // an item with no image samples this
    // 3D
    SDL_GPUGraphicsPipeline *mesh_pipe, *wire_pipe, *shadow_pipe, *line_pipe, *line_over_pipe;
    SDL_GPUShader *mesh_vs, *mesh_fs;
    SDL_GPUShader *skin_vs, *skin_shadow_vs, *shadow_fs;   // the animated meshes', and theirs (the pipelines made when first used)
    SDL_GPUGraphicsPipeline *skin_pipe[RD_BLENDS], *skin_wire, *skin_shadow;
    SDL_GPUBuffer *no_moves;              // (a mesh with no blend shapes: something bound all the same)
    SDL_GPUGraphicsPipeline *mesh_blend[RD_BLENDS];   // (made when first used; [0] unused: mesh_pipe)
    SDL_GPUTextureFormat depth_fmt;
    SDL_GPUTexture *shadow; int shadow_res;
    rds_mesh *meshes; int nmeshes;
    SDL_GPUCommandBuffer *cmd, *up_cmd;
    SDL_GPUCopyPass *up_copy;
    rds_target targets[MAX_TARGETS];      // id = index + 1
    rds_buf quad_v, inst, lines, poses;
    int draws3, items3;                   // the last 3D pass's draws (instanced: fewer than its items), items
    SDL_GPUTransferBuffer *up; uint32_t up_cap;
    SDL_GPUTransferBuffer *down; uint32_t down_n;   // (read_pixels', and its size)
} rds;

static rds *S(rd_backend *b) { return b->self; }

static char rd_err[512];
const char *rd_error(void) { return rd_err; }
void rd_set_error(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); vsnprintf(rd_err, sizeof rd_err, fmt, ap); va_end(ap);
}

// ---- shaders and pipelines ----------------------------------------------------------------------

static SDL_GPUShader *shader(rds *s, SDL_GPUShaderStage stage, const unsigned char *spv, size_t spv_n,
                             const unsigned char *msl, size_t msl_n, int samplers, int ubufs, int storage) {
    SDL_GPUShaderCreateInfo ci = { .stage = stage, .num_samplers = (Uint32)samplers, .num_uniform_buffers = (Uint32)ubufs, .num_storage_buffers = (Uint32)storage };
    if (s->fmt & SDL_GPU_SHADERFORMAT_SPIRV) {
        ci.format = SDL_GPU_SHADERFORMAT_SPIRV; ci.code = spv; ci.code_size = spv_n; ci.entrypoint = "main";
    } else if (s->fmt & SDL_GPU_SHADERFORMAT_MSL) {
        ci.format = SDL_GPU_SHADERFORMAT_MSL; ci.code = msl; ci.code_size = msl_n - 1; ci.entrypoint = "main0";
    } else {
        rd_set_error("rd_sdl: the GPU takes none of our shader formats (SPIR-V, MSL)");
        return NULL;
    }
    SDL_GPUShader *sh = SDL_CreateGPUShader(s->dev, &ci);
    if (!sh) rd_set_error("rd_sdl: SDL_CreateGPUShader: %s", SDL_GetError());
    return sh;
}
#define SHADER(s, st, name, samplers, ubufs) \
    shader(s, st, name##_spv, sizeof name##_spv, name##_msl, sizeof name##_msl, samplers, ubufs, 0)
#define SHADER_SKIN(s, name) shader(s, SDL_GPU_SHADERSTAGE_VERTEX, name##_spv, sizeof name##_spv, name##_msl, sizeof name##_msl, 0, 1, 2)

// an rd_blend as SDL_GPU's (the shaders' colour premultiplied: ONE is "over")
static SDL_GPUColorTargetBlendState blend_of(rd_blend blend) {
    SDL_GPUBlendFactor sc = SDL_GPU_BLENDFACTOR_ONE, dc = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    SDL_GPUBlendFactor sa = SDL_GPU_BLENDFACTOR_ONE, da = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    switch (blend) {
    case RD_BLEND_ADD: dc = SDL_GPU_BLENDFACTOR_ONE; sa = SDL_GPU_BLENDFACTOR_ZERO; da = SDL_GPU_BLENDFACTOR_ONE; break;
    case RD_BLEND_MULTIPLY: sc = SDL_GPU_BLENDFACTOR_DST_COLOR; sa = SDL_GPU_BLENDFACTOR_ZERO; da = SDL_GPU_BLENDFACTOR_ONE; break;
    case RD_BLEND_SCREEN: dc = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR; sa = SDL_GPU_BLENDFACTOR_ZERO; da = SDL_GPU_BLENDFACTOR_ONE; break;
    default: break;
    }
    return (SDL_GPUColorTargetBlendState){ .enable_blend = true, .src_color_blendfactor = sc, .dst_color_blendfactor = dc, .color_blend_op = SDL_GPU_BLENDOP_ADD,
                                           .src_alpha_blendfactor = sa, .dst_alpha_blendfactor = da, .alpha_blend_op = SDL_GPU_BLENDOP_ADD };
}

static SDL_GPUGraphicsPipeline *pipeline(rds *s, SDL_GPUShader *vs, SDL_GPUShader *fs,
                                         const SDL_GPUVertexAttribute *attrs, int nattrs, Uint32 stride,
                                         bool premultiplied, rd_blend blend, bool keep_shaders) {
    if (!vs || !fs) return NULL;
    SDL_GPUColorTargetDescription ct = { .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM };
    if (premultiplied) ct.blend_state = blend_of(blend);
    SDL_GPUVertexBufferDescription vb = { .slot = 0, .pitch = stride, .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX };
    SDL_GPUGraphicsPipelineCreateInfo ci = {
        .vertex_shader = vs, .fragment_shader = fs,
        .vertex_input_state = { .vertex_buffer_descriptions = &vb, .num_vertex_buffers = 1,
                                .vertex_attributes = attrs, .num_vertex_attributes = (Uint32)nattrs },
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = { .fill_mode = SDL_GPU_FILLMODE_FILL, .cull_mode = SDL_GPU_CULLMODE_NONE },
        .target_info = { .color_target_descriptions = &ct, .num_color_targets = 1 },
    };
    SDL_GPUGraphicsPipeline *p = SDL_CreateGPUGraphicsPipeline(s->dev, &ci);
    if (!p) rd_set_error("rd_sdl: SDL_CreateGPUGraphicsPipeline: %s", SDL_GetError());
    if (!keep_shaders) { SDL_ReleaseGPUShader(s->dev, vs); SDL_ReleaseGPUShader(s->dev, fs); }
    return p;
}

// the 3D pipelines: meshes with depth (solid, and their edges: fill mode line), and the shadow map (depth only).
// A blend other than alpha (light added, shade multiplied) tests depth but doesn't write it
static bool pipe_skin;                    // (set around making an animated mesh's: its third vertex buffer)
static bool pipe_xray;                    // (set around making the x-ray line pipeline: no depth test)
static SDL_GPUGraphicsPipeline *pipeline3b(rds *s, SDL_GPUShader *vs, SDL_GPUShader *fs, SDL_GPUFillMode fill, bool color, SDL_GPUPrimitiveType prim,
                                           rd_blend blend, bool keep_shaders) {
    if (!vs || !fs) return NULL;
    SDL_GPUVertexAttribute attrs[16] = {  // slot 0: the mesh's vertices; slot 1: an instance (rds_inst)
        { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(rd_vtx3, p) },
        { 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(rd_vtx3, n) },
        { 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(rd_vtx3, uv) },
        { 3, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 0 }, { 4, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 16 },
        { 5, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 32 }, { 6, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 48 },
        { 7, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 64 }, { 8, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 80 },
        { 9, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 96 }, { 10, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 112 },
        { 11, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 128 },
        { 12, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(rd_vtx3, rgba) },
        { 13, 2, SDL_GPU_VERTEXELEMENTFORMAT_USHORT4, offsetof(rd_vtx_skin, j) }, { 14, 2, SDL_GPU_VERTEXELEMENTFORMAT_USHORT4_NORM, offsetof(rd_vtx_skin, w) },
        { 15, 2, SDL_GPU_VERTEXELEMENTFORMAT_UINT, offsetof(rd_vtx_skin, morph) },   // (slot 2: an animated mesh's)
    };
    SDL_GPUVertexAttribute shadow_attrs[] = { attrs[0], attrs[3], attrs[4], attrs[5], attrs[6], attrs[11], attrs[13], attrs[14], attrs[15] };
    SDL_GPUColorTargetDescription ct = { .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, .blend_state = blend_of(blend) };
    SDL_GPUVertexBufferDescription vb[3] = { { .slot = 0, .pitch = sizeof(rd_vtx3), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX },
                                             { .slot = 1, .pitch = sizeof(rds_inst), .input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE },
                                             { .slot = 2, .pitch = sizeof(rd_vtx_skin), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX } };
    SDL_GPUGraphicsPipelineCreateInfo ci = {
        .vertex_shader = vs, .fragment_shader = fs,
        .vertex_input_state = { .vertex_buffer_descriptions = vb, .num_vertex_buffers = pipe_skin ? 3 : 2, .vertex_attributes = color ? attrs : shadow_attrs,
                                .num_vertex_attributes = color ? pipe_skin ? 16 : 13 : pipe_skin ? 9 : 5 },
        .primitive_type = prim,
        .rasterizer_state = { .fill_mode = fill, .cull_mode = SDL_GPU_CULLMODE_NONE,
                              .enable_depth_bias = !color, .depth_bias_constant_factor = 1.0f, .depth_bias_slope_factor = 1.5f },
        .depth_stencil_state = { .enable_depth_test = !pipe_xray, .enable_depth_write = blend == RD_BLEND_ALPHA && !pipe_xray, .compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL },
        .target_info = { .color_target_descriptions = &ct, .num_color_targets = color ? 1 : 0,
                         .depth_stencil_format = s->depth_fmt, .has_depth_stencil_target = true },
    };
    SDL_GPUGraphicsPipeline *p = SDL_CreateGPUGraphicsPipeline(s->dev, &ci);
    if (!keep_shaders) { SDL_ReleaseGPUShader(s->dev, vs); SDL_ReleaseGPUShader(s->dev, fs); }
    return p;
}
static SDL_GPUGraphicsPipeline *pipeline3(rds *s, SDL_GPUShader *vs, SDL_GPUShader *fs, SDL_GPUFillMode fill, bool color, SDL_GPUPrimitiveType prim) {
    return pipeline3b(s, vs, fs, fill, color, prim, RD_BLEND_ALPHA, false);
}

static bool make_pipelines(rds *s) {
    SDL_GPUVertexAttribute quad[] = {
        { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(rd_vtx, x) },
        { 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(rd_vtx, u) },
        { 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(rd_vtx, rgba) },
    };
    SDL_GPUShader *qv = SHADER(s, SDL_GPU_SHADERSTAGE_VERTEX, quad_vert, 0, 1), *qf = SHADER(s, SDL_GPU_SHADERSTAGE_FRAGMENT, quad_frag, 1, 0);
    for (int b = 0; b < RD_BLENDS; b++)   // (a pipeline a blend: the same shaders)
        s->quad_pipe[b] = pipeline(s, qv, qf, quad, 3, sizeof(rd_vtx), true, (rd_blend)b, true);
    s->quad_vs = qv;
    if (qf) SDL_ReleaseGPUShader(s->dev, qf);
    // 3D: a depth format that can be a target and be sampled (the shadow map is both)
    SDL_GPUTextureFormat fmts[] = { SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTUREFORMAT_D16_UNORM, SDL_GPU_TEXTUREFORMAT_D24_UNORM };
    s->depth_fmt = SDL_GPU_TEXTUREFORMAT_D16_UNORM;
    for (int i = 0; i < 3; i++)
        if (SDL_GPUTextureSupportsFormat(s->dev, fmts[i], SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER)) { s->depth_fmt = fmts[i]; break; }
    s->mesh_pipe = pipeline3(s, SHADER(s, SDL_GPU_SHADERSTAGE_VERTEX, mesh_vert, 0, 1), SHADER(s, SDL_GPU_SHADERSTAGE_FRAGMENT, mesh_frag, 2, 1), SDL_GPU_FILLMODE_FILL, true, SDL_GPU_PRIMITIVETYPE_TRIANGLELIST);
    s->mesh_vs = SHADER(s, SDL_GPU_SHADERSTAGE_VERTEX, mesh_vert, 0, 1);   // (kept: the blends' and materials' 3D pipelines, made when used)
    s->mesh_fs = SHADER(s, SDL_GPU_SHADERSTAGE_FRAGMENT, mesh_frag, 2, 1);
    s->wire_pipe = pipeline3(s, SHADER(s, SDL_GPU_SHADERSTAGE_VERTEX, mesh_vert, 0, 1), SHADER(s, SDL_GPU_SHADERSTAGE_FRAGMENT, mesh_frag, 2, 1), SDL_GPU_FILLMODE_LINE, true, SDL_GPU_PRIMITIVETYPE_TRIANGLELIST);
    s->line_pipe = pipeline3(s, SHADER(s, SDL_GPU_SHADERSTAGE_VERTEX, mesh_vert, 0, 1), SHADER(s, SDL_GPU_SHADERSTAGE_FRAGMENT, mesh_frag, 2, 1), SDL_GPU_FILLMODE_FILL, true, SDL_GPU_PRIMITIVETYPE_LINELIST);
    pipe_xray = true;                     // (lines over everything: bones seen through the model)
    s->line_over_pipe = pipeline3(s, SHADER(s, SDL_GPU_SHADERSTAGE_VERTEX, mesh_vert, 0, 1), SHADER(s, SDL_GPU_SHADERSTAGE_FRAGMENT, mesh_frag, 2, 1), SDL_GPU_FILLMODE_FILL, true, SDL_GPU_PRIMITIVETYPE_LINELIST);
    pipe_xray = false;
    s->shadow_pipe = pipeline3(s, SHADER(s, SDL_GPU_SHADERSTAGE_VERTEX, shadow_vert, 0, 1), SHADER(s, SDL_GPU_SHADERSTAGE_FRAGMENT, shadow_frag, 0, 0), SDL_GPU_FILLMODE_FILL, false, SDL_GPU_PRIMITIVETYPE_TRIANGLELIST);
    s->skin_vs = SHADER_SKIN(s, mesh_skin_vert); s->skin_shadow_vs = SHADER_SKIN(s, shadow_skin_vert);
    s->shadow_fs = SHADER(s, SDL_GPU_SHADERSTAGE_FRAGMENT, shadow_frag, 0, 0);
    s->no_moves = SDL_CreateGPUBuffer(s->dev, &(SDL_GPUBufferCreateInfo){ .usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, .size = 32 });
    if (!s->wire_pipe) SDL_Log("rd_sdl: no line fill mode here (%s): wireframes drawn solid", SDL_GetError());
    if (!s->mesh_pipe || !s->shadow_pipe) rd_set_error("rd_sdl: the 3D pipelines: %s", SDL_GetError());
    return s->quad_pipe[0] && s->quad_pipe[1] && s->quad_pipe[2] && s->quad_pipe[3] && s->mesh_pipe && s->shadow_pipe;
}

// ---- uploads -------------------------------------------------------------------------------------

static void *staging(rds *s, uint32_t n) {         // the upload buffer, mapped, n bytes (cycled)
    if (n > s->up_cap) {
        if (s->up) SDL_ReleaseGPUTransferBuffer(s->dev, s->up);
        s->up_cap = n < 65536 ? 65536 : n + n / 2;
        s->up = SDL_CreateGPUTransferBuffer(s->dev, &(SDL_GPUTransferBufferCreateInfo){
            .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = s->up_cap });
    }
    return s->up ? SDL_MapGPUTransferBuffer(s->dev, s->up, true) : NULL;
}

static bool buffer_fit(rds *s, rds_buf *b, uint32_t n, SDL_GPUBufferUsageFlags usage) {
    if (n <= b->cap) return true;
    if (b->buf) SDL_ReleaseGPUBuffer(s->dev, b->buf);
    b->cap = n + n / 2;
    b->buf = SDL_CreateGPUBuffer(s->dev, &(SDL_GPUBufferCreateInfo){ .usage = usage, .size = b->cap });
    return b->buf != NULL;
}

// copies data into GPU buffers through one copy pass in the frame's command buffer

// meshes on their way (posed ones, a hundred a frame): one command buffer for all, handed in before the frame that draws them
static SDL_GPUCopyPass *up_pass(rds *s) {
    if (!s->up_cmd) { s->up_cmd = SDL_AcquireGPUCommandBuffer(s->dev); s->up_copy = SDL_BeginGPUCopyPass(s->up_cmd); }
    return s->up_copy;
}
static void up_done(rds *s) {
    if (!s->up_cmd) return;
    SDL_EndGPUCopyPass(s->up_copy);
    SDL_SubmitGPUCommandBuffer(s->up_cmd);
    s->up_cmd = NULL; s->up_copy = NULL;
}

// pixels into a texture, in a command buffer of its own (textures are made and updated mid-frame)
static void upload_texture(rds *s, rds_tex *t, int x, int y, int w, int h, const void *pixels, int stride) {
    uint32_t row = (uint32_t)(w * t->bpp);
    uint8_t *m = staging(s, row * (uint32_t)h);
    if (!m) return;
    for (int j = 0; j < h; j++) memcpy(m + row * j, (const uint8_t *)pixels + (size_t)stride * j, row);
    SDL_UnmapGPUTransferBuffer(s->dev, s->up);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(s->dev);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
    SDL_UploadToGPUTexture(cp, &(SDL_GPUTextureTransferInfo){ .transfer_buffer = s->up, .pixels_per_row = (Uint32)w, .rows_per_layer = (Uint32)h },
                           &(SDL_GPUTextureRegion){ .texture = t->tex, .x = (Uint32)x, .y = (Uint32)y, .w = (Uint32)w, .h = (Uint32)h, .d = 1 }, false);
    SDL_EndGPUCopyPass(cp);
    SDL_SubmitGPUCommandBuffer(cmd);
}

// ---- textures (images'; bpp 1: a mask, 4: RGBA) ---------------------------------------------------

static rds_tex *tex_create(rds *s, int w, int h, int bpp, const void *pixels) {
    rds_tex *t = calloc(1, sizeof *t);
    if (!t) return 0;
    t->w = w; t->h = h; t->bpp = bpp == 1 ? 1 : 4;
    t->tex = SDL_CreateGPUTexture(s->dev, &(SDL_GPUTextureCreateInfo){
        .type = SDL_GPU_TEXTURETYPE_2D,
        .format = t->bpp == 1 ? SDL_GPU_TEXTUREFORMAT_R8_UNORM : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER, .width = (Uint32)w, .height = (Uint32)h, .layer_count_or_depth = 1, .num_levels = 1 });
    if (!t->tex) { free(t); return 0; }
    if (pixels) upload_texture(s, t, 0, 0, w, h, pixels, w * t->bpp);
    return t;
}
static void tex_destroy(rds *s, rds_tex *t) {
    for (int i = 0; i < MAX_TARGETS; i++) if (&s->targets[i].t == t) return;   // a target's: its own
    if (t) { SDL_ReleaseGPUTexture(s->dev, t->tex); free(t); }
}

// ---- targets -------------------------------------------------------------------------------------

static rds_target *target_of(rds *s, rd_target t) {
    return t.id >= 1 && t.id <= MAX_TARGETS && s->targets[t.id - 1].used ? &s->targets[t.id - 1] : NULL;
}

static void target_free(rds *s, rds_target *t) {
    if (t->wrap) SDL_DestroyTexture(t->wrap);
    if (t->t.tex) SDL_ReleaseGPUTexture(s->dev, t->t.tex);
    if (t->depth) SDL_ReleaseGPUTexture(s->dev, t->depth);
    t->wrap = NULL; t->t.tex = NULL; t->depth = NULL;
}

static rd_target target(rd_backend *b, rd_target id, int w, int h) {
    rds *s = S(b);
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    rds_target *t = target_of(s, id);
    if (!t) {
        for (int i = 0; i < MAX_TARGETS && !t; i++) if (!s->targets[i].used) { t = &s->targets[i]; id.id = (uint32_t)i + 1; }
        if (!t) { rd_set_error("rd_sdl: more than %d targets", MAX_TARGETS); return (rd_target){ 0 }; }
        memset(t, 0, sizeof *t);
        t->used = true;
    }
    if (t->t.tex && t->t.w == w && t->t.h == h) return id;
    target_free(s, t);
    t->t.w = w; t->t.h = h; t->t.bpp = 4;
    t->t.tex = SDL_CreateGPUTexture(s->dev, &(SDL_GPUTextureCreateInfo){
        .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
        .width = (Uint32)w, .height = (Uint32)h, .layer_count_or_depth = 1, .num_levels = 1 });
    if (!t->t.tex) { rd_set_error("rd_sdl: target %dx%d: %s", w, h, SDL_GetError()); t->used = false; return (rd_target){ 0 }; }
    if (s->ren) {                         // wrapped once: the SDL_Renderer blits it with no copy
        SDL_PropertiesID p = SDL_CreateProperties();
        SDL_SetPointerProperty(p, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, t->t.tex);
        SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_ABGR8888);   // RGBA bytes
        SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC);
        SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, w);
        SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, h);
        t->wrap = SDL_CreateTextureWithProperties(s->ren, p);
        SDL_DestroyProperties(p);
        if (!t->wrap) SDL_Log("rd_sdl: wrapping a target for SDL_Renderer: %s", SDL_GetError());
        else SDL_SetTextureBlendMode(t->wrap, SDL_BLENDMODE_NONE);
    }
    return id;
}

static void target_size(rd_backend *b, rd_target id, int *w, int *h) {
    rds_target *t = target_of(S(b), id);
    *w = t ? t->t.w : 0; *h = t ? t->t.h : 0;
}

// ---- frames and passes ---------------------------------------------------------------------------

static void frame_begin(rd_backend *b) {
    rds *s = S(b);
    if (!s->cmd) s->cmd = SDL_AcquireGPUCommandBuffer(s->dev);
}

// ---- materials: a fragment shader of a game's, with the quad vertex shader; a pipeline a blend, made when used ---
static void material_drop(rds *s, struct rds_material *m) {
    for (int k = 0; k < 2; k++) for (int b = 0; b < RD_BLENDS; b++) if (m->pipe[k][b]) SDL_ReleaseGPUGraphicsPipeline(s->dev, m->pipe[k][b]);
    if (m->fs) SDL_ReleaseGPUShader(s->dev, m->fs);
    memset(m, 0, sizeof *m);
}
static rd_shader shader_make(rd_backend *b, rd_shader old, int kind, const void *spv, size_t spv_n, const void *msl, size_t msl_n) {
    rds *s = S(b);
    bool d3 = kind == RD_SHADER_3D;       // (3D: the image and the shadow map; the light and the material's numbers)
    SDL_GPUShaderCreateInfo ci = { .stage = SDL_GPU_SHADERSTAGE_FRAGMENT, .num_samplers = d3 ? 2 : 1, .num_uniform_buffers = d3 ? 2 : 1 };
    if ((s->fmt & SDL_GPU_SHADERFORMAT_SPIRV) && spv && spv_n) {
        ci.format = SDL_GPU_SHADERFORMAT_SPIRV; ci.code = spv; ci.code_size = spv_n; ci.entrypoint = "main";
    } else if ((s->fmt & SDL_GPU_SHADERFORMAT_MSL) && msl && msl_n) {
        ci.format = SDL_GPU_SHADERFORMAT_MSL; ci.code = msl; ci.code_size = msl_n; ci.entrypoint = "main0";
    } else { rd_set_error("rd_sdl: a material: none of its compiled forms is one this GPU takes"); return (rd_shader){ 0 }; }
    SDL_GPUShader *fs = SDL_CreateGPUShader(s->dev, &ci);
    if (!fs) { rd_set_error("rd_sdl: a material: SDL_CreateGPUShader: %s", SDL_GetError()); return (rd_shader){ 0 }; }
    uint32_t id = old.id;
    if (!id || id > (uint32_t)s->nmats || !s->mats[id - 1].used) {
        for (id = 1; id <= (uint32_t)s->nmats && s->mats[id - 1].used; id++) {}
        if (id > (uint32_t)s->nmats) { s->mats = realloc(s->mats, sizeof *s->mats * id); memset(&s->mats[id - 1], 0, sizeof *s->mats); s->nmats = (int)id; }
    } else material_drop(s, &s->mats[id - 1]);   // (SDL_GPU keeps what recorded passes use until they're done)
    s->mats[id - 1] = (struct rds_material){ .fs = fs, .used = true, .d3 = d3 };
    return (rd_shader){ id };
}
static void shader_free(rd_backend *b, rd_shader sh) {
    rds *s = S(b);
    if (!sh.id || sh.id > (uint32_t)s->nmats || !s->mats[sh.id - 1].used) return;
    material_drop(s, &s->mats[sh.id - 1]);
}
static SDL_GPUGraphicsPipeline *skin_make(rds *s, SDL_GPUGraphicsPipeline **p, SDL_GPUShader *vs, SDL_GPUShader *fs, SDL_GPUFillMode fill, bool color, int blend) {
    if (*p || !vs) return *p;
    pipe_skin = true;
    *p = pipeline3b(s, vs, fs, fill, color, SDL_GPU_PRIMITIVETYPE_TRIANGLELIST, (rd_blend)blend, true);
    pipe_skin = false;
    if (!*p) SDL_Log("rd_sdl: an animated mesh's pipeline: %s", SDL_GetError());
    return *p;
}
static SDL_GPUGraphicsPipeline *material_pipe3(rds *s, rd_shader sh, int blend, bool skin) {
    if (!sh.id || sh.id > (uint32_t)s->nmats || !s->mats[sh.id - 1].used || !s->mats[sh.id - 1].d3) return NULL;
    struct rds_material *m = &s->mats[sh.id - 1];
    if (skin) return skin_make(s, &m->pipe[1][blend], s->skin_vs, m->fs, SDL_GPU_FILLMODE_FILL, true, blend);
    if (!m->pipe[0][blend]) {
        m->pipe[0][blend] = pipeline3b(s, s->mesh_vs, m->fs, SDL_GPU_FILLMODE_FILL, true, SDL_GPU_PRIMITIVETYPE_TRIANGLELIST, (rd_blend)blend, true);
        if (!m->pipe[0][blend]) { SDL_Log("rd_sdl: a 3D material: %s", SDL_GetError()); material_drop(s, m); return NULL; }
    }
    return m->pipe[0][blend];
}
static SDL_GPUGraphicsPipeline *mesh_blend_pipe(rds *s, int blend) {   // (a plain mesh, blended)
    if (!blend) return s->mesh_pipe;
    if (!s->mesh_blend[blend]) s->mesh_blend[blend] = pipeline3b(s, s->mesh_vs, s->mesh_fs, SDL_GPU_FILLMODE_FILL, true, SDL_GPU_PRIMITIVETYPE_TRIANGLELIST, (rd_blend)blend, true);
    return s->mesh_blend[blend] ? s->mesh_blend[blend] : s->mesh_pipe;
}
static SDL_GPUGraphicsPipeline *material_pipe(rds *s, rd_shader sh, int blend) {
    if (!sh.id || sh.id > (uint32_t)s->nmats || !s->mats[sh.id - 1].used || s->mats[sh.id - 1].d3) return NULL;
    struct rds_material *m = &s->mats[sh.id - 1];
    if (!m->pipe[0][blend]) {
        SDL_GPUVertexAttribute quad[] = {
            { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(rd_vtx, x) },
            { 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(rd_vtx, u) },
            { 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(rd_vtx, rgba) },
        };
        m->pipe[0][blend] = pipeline(s, s->quad_vs, m->fs, quad, 3, sizeof(rd_vtx), true, (rd_blend)blend, true);
        if (!m->pipe[0][blend]) { SDL_Log("%s", rd_error()); material_drop(s, m); return NULL; }   // (a bad one: never again)
    }
    return m->pipe[0][blend];
}

static void pass(rd_backend *b, const rd_pass *p) {
    rds *s = S(b);
    rds_target *t = target_of(s, p->target);
    if (!t) return;
    frame_begin(b);
    uint32_t total = 0;
    for (int i = 0; i < p->count; i++) total += (uint32_t)p->items[i].count;
    if (total) {
        if (!buffer_fit(s, &s->quad_v, total * sizeof(rd_vtx), SDL_GPU_BUFFERUSAGE_VERTEX)) return;
        uint8_t *m = staging(s, total * sizeof(rd_vtx));
        if (!m) return;
        uint32_t at = 0;
        for (int i = 0; i < p->count; i++) {
            memcpy(m + at, p->items[i].v, (size_t)p->items[i].count * sizeof(rd_vtx));
            at += (uint32_t)p->items[i].count * sizeof(rd_vtx);
        }
        SDL_UnmapGPUTransferBuffer(s->dev, s->up);
        SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(s->cmd);
        SDL_UploadToGPUBuffer(cp, &(SDL_GPUTransferBufferLocation){ s->up, 0 }, &(SDL_GPUBufferRegion){ s->quad_v.buf, 0, at }, true);
        SDL_EndGPUCopyPass(cp);
    }
    SDL_GPUColorTargetInfo ct = {
        .texture = t->t.tex,
        .clear_color = { p->clear_rgba[0], p->clear_rgba[1], p->clear_rgba[2], p->clear_rgba[3] },
        .load_op = p->clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD, .store_op = SDL_GPU_STOREOP_STORE };
    SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(s->cmd, &ct, 1, NULL);
    if (total) {
        int bound = -1;
        SDL_BindGPUVertexBuffers(rp, 0, &(SDL_GPUBufferBinding){ s->quad_v.buf, 0 }, 1);
        uint32_t first = 0;
        for (int i = 0; i < p->count; i++) {
            int bl = p->items[i].blend < RD_BLENDS ? p->items[i].blend : 0;
            SDL_GPUGraphicsPipeline *mp = material_pipe(s, p->items[i].shader, bl);
            int key = mp ? (int)(p->items[i].shader.id * RD_BLENDS + bl + RD_BLENDS) : bl;   // (what's bound: a material's, or the built-in's)
            if (key != bound) { SDL_BindGPUGraphicsPipeline(rp, mp ? mp : s->quad_pipe[bl]); bound = key; }
            const float *x = p->items[i].xform;
            float rows[8] = { x[0], x[1], x[2], 0, x[3], x[4], x[5], 0 };
            SDL_PushGPUVertexUniformData(s->cmd, 0, rows, sizeof rows);
            uint32_t im = p->items[i].image.id;
            rds_tex *tex = im && im <= (uint32_t)s->nimages && s->images[im - 1] ? s->images[im - 1] : s->white;
            if (im & 0x80000000u) { rds_target *src = target_of(s, (rd_target){ im & 0x7fffffffu }); tex = src ? &src->t : s->white; }
            SDL_BindGPUFragmentSamplers(rp, 0, &(SDL_GPUTextureSamplerBinding){ tex->tex, p->items[i].smooth ? s->linear : s->nearest }, 1);
            if (mp) {
                rd_material_ubo u = { { p->time, 0, 0, 0 }, { 0 }, { (float)tex->w, (float)tex->h, tex->w ? 1.0f / tex->w : 0, tex->h ? 1.0f / tex->h : 0 } };
                memcpy(u.params, p->items[i].params, sizeof u.params);
                SDL_PushGPUFragmentUniformData(s->cmd, 0, &u, sizeof u);
            }
            SDL_DrawGPUPrimitives(rp, (Uint32)p->items[i].count, 1, first, 0);
            first += (uint32_t)p->items[i].count;
        }
    }
    SDL_EndGPURenderPass(rp);
}

// images: textures of their own, uploaded at once
static rd_image image(rd_backend *b, rd_image old, int w, int h, const void *rgba) {
    rds *s = S(b);
    if (w <= 0 || h <= 0) return (rd_image){ 0 };
    uint32_t id = old.id;
    rds_tex *t = id && id <= (uint32_t)s->nimages ? s->images[id - 1] : NULL;
    if (t && (t->w != w || t->h != h)) { tex_destroy(s, t); t = NULL; s->images[id - 1] = NULL; }
    if (t) { upload_texture(s, t, 0, 0, w, h, rgba, w * 4); return old; }
    t = tex_create(s, w, h, 4, rgba);
    if (!t) return (rd_image){ 0 };
    if (!id || id > (uint32_t)s->nimages) {
        for (id = 1; id <= (uint32_t)s->nimages && s->images[id - 1]; id++) {}
        if (id > (uint32_t)s->nimages) { s->images = realloc(s->images, sizeof *s->images * id); s->nimages = (int)id; }
    }
    s->images[id - 1] = t;
    return (rd_image){ id };
}
static void image_free(rd_backend *b, rd_image im) {
    rds *s = S(b);
    if (!im.id || im.id > (uint32_t)s->nimages || !s->images[im.id - 1]) return;
    tex_destroy(s, s->images[im.id - 1]);
    s->images[im.id - 1] = NULL;
}

// ---- 3D ------------------------------------------------------------------------------------------------

static rd_mesh mesh_skin(rd_backend *b, rd_mesh old, const rd_vtx3 *v, int nv, const uint32_t *idx, int ni, const rd_vtx_skin *sk, const float *moves, int nmoves) {
    rds *s = S(b);
    if (nv <= 0 || ni <= 0) return (rd_mesh){ 0 };
    uint32_t id = old.id;
    if (!id || id > (uint32_t)s->nmeshes) {
        for (id = 1; id <= (uint32_t)s->nmeshes && s->meshes[id - 1].v; id++) {}
        if (id > (uint32_t)s->nmeshes) { s->meshes = realloc(s->meshes, sizeof *s->meshes * id); s->meshes[id - 1] = (rds_mesh){ 0 }; s->nmeshes = (int)id; }
    }
    rds_mesh *m = &s->meshes[id - 1];
    uint32_t vn = (uint32_t)(nv * sizeof(rd_vtx3)), in = (uint32_t)(ni * 4);
    uint32_t sn = sk ? (uint32_t)(nv * sizeof *sk) : 0, mn = sk && moves ? (uint32_t)nmoves * 16 : 0;
    bool same = m->v && m->i && m->vn == vn && m->ni == ni && !m->sk && !sk;   // (the same sizes: its buffers kept, written again (cycled):
    if (!same) {                                               //  a posed mesh, each frame)
        if (m->v) SDL_ReleaseGPUBuffer(s->dev, m->v);
        if (m->i) SDL_ReleaseGPUBuffer(s->dev, m->i);
        if (m->sk) SDL_ReleaseGPUBuffer(s->dev, m->sk);
        if (m->mo) SDL_ReleaseGPUBuffer(s->dev, m->mo);
        m->sk = sn ? SDL_CreateGPUBuffer(s->dev, &(SDL_GPUBufferCreateInfo){ .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = sn }) : NULL;
        m->mo = mn ? SDL_CreateGPUBuffer(s->dev, &(SDL_GPUBufferCreateInfo){ .usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, .size = mn }) : NULL;
        m->v = SDL_CreateGPUBuffer(s->dev, &(SDL_GPUBufferCreateInfo){ .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = vn });
        m->i = SDL_CreateGPUBuffer(s->dev, &(SDL_GPUBufferCreateInfo){ .usage = SDL_GPU_BUFFERUSAGE_INDEX, .size = in });
    }
    m->ni = ni; m->vn = vn;
    uint8_t *up = staging(s, vn + in + sn + mn);
    if (!m->v || !m->i || !up || (sn && !m->sk) || (mn && !m->mo)) { rd_set_error("rd_sdl: a mesh: %s", SDL_GetError()); return (rd_mesh){ 0 }; }
    memcpy(up, v, vn);
    memcpy(up + vn, idx, in);
    if (sn) memcpy(up + vn + in, sk, sn);
    if (mn) memcpy(up + vn + in + sn, moves, mn);
    SDL_UnmapGPUTransferBuffer(s->dev, s->up);
    SDL_GPUCopyPass *cp = up_pass(s);
    SDL_UploadToGPUBuffer(cp, &(SDL_GPUTransferBufferLocation){ s->up, 0 }, &(SDL_GPUBufferRegion){ m->v, 0, vn }, same);
    SDL_UploadToGPUBuffer(cp, &(SDL_GPUTransferBufferLocation){ s->up, vn }, &(SDL_GPUBufferRegion){ m->i, 0, in }, same);
    if (sn) SDL_UploadToGPUBuffer(cp, &(SDL_GPUTransferBufferLocation){ s->up, vn + in }, &(SDL_GPUBufferRegion){ m->sk, 0, sn }, false);
    if (mn) SDL_UploadToGPUBuffer(cp, &(SDL_GPUTransferBufferLocation){ s->up, vn + in + sn }, &(SDL_GPUBufferRegion){ m->mo, 0, mn }, false);
    return (rd_mesh){ id };
}
static rd_mesh mesh(rd_backend *b, rd_mesh old, const rd_vtx3 *v, int nv, const uint32_t *idx, int ni) { return mesh_skin(b, old, v, nv, idx, ni, NULL, NULL, 0); }
static void mesh_free(rd_backend *b, rd_mesh me) {
    rds *s = S(b);
    if (!me.id || me.id > (uint32_t)s->nmeshes) return;
    rds_mesh *m = &s->meshes[me.id - 1];
    if (m->v) SDL_ReleaseGPUBuffer(s->dev, m->v);
    if (m->i) SDL_ReleaseGPUBuffer(s->dev, m->i);
    if (m->sk) SDL_ReleaseGPUBuffer(s->dev, m->sk);
    if (m->mo) SDL_ReleaseGPUBuffer(s->dev, m->mo);
    *m = (rds_mesh){ 0 };
}

static SDL_GPUTexture *depth_texture(rds *s, int w, int h, bool sampled) {
    return SDL_CreateGPUTexture(s->dev, &(SDL_GPUTextureCreateInfo){
        .type = SDL_GPU_TEXTURETYPE_2D, .format = s->depth_fmt,
        .usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | (sampled ? SDL_GPU_TEXTUREUSAGE_SAMPLER : 0),
        .width = (Uint32)w, .height = (Uint32)h, .layer_count_or_depth = 1, .num_levels = 1 });
}

static void pass3(rd_backend *b, const rd_pass3 *p) {
    rds *s = S(b);
    rds_target *t = target_of(s, p->target);
    if (!t) return;
    frame_begin(b);
    if (!t->depth) t->depth = depth_texture(s, t->t.w, t->t.h, false);
    int res = p->shadow_res > 0 ? p->shadow_res : 1024;
    if (p->shadows && (!s->shadow || s->shadow_res != res)) {
        if (s->shadow) SDL_ReleaseGPUTexture(s->dev, s->shadow);
        s->shadow = depth_texture(s, res, res, true);
        s->shadow_res = res;
    }
    bool shadows = p->shadows && s->shadow;
    mat4 vp, lvp;
    memcpy(vp.m, p->view_proj, 64);
    memcpy(lvp.m, p->light_vp, 64);
    // the items as instances, uploaded at once; then a draw a run of items that share a mesh, an image and a
    // pipeline (draw3d puts the opaque ones in that order)
    int n = p->count, nl = p->lines && s->line_pipe ? p->nlines * 2 : 0;
    if (n > 0 || nl) {                    // (and one more instance: the lines', as they are, unlit)
        uint32_t ib = (uint32_t)((n + 1) * sizeof(rds_inst)), lb = (uint32_t)(nl * sizeof(rd_vtx3)), pb = p->poses && p->nposes > 0 ? (uint32_t)p->nposes * 16 : 0;
        if (pb && !buffer_fit(s, &s->poses, pb, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ)) return;
        if (!buffer_fit(s, &s->inst, ib, SDL_GPU_BUFFERUSAGE_VERTEX)) return;
        if (nl && !buffer_fit(s, &s->lines, lb, SDL_GPU_BUFFERUSAGE_VERTEX)) return;
        uint8_t *up = staging(s, ib + lb + pb);
        if (!up) return;
        rds_inst *in = (rds_inst *)up;
        for (int i = 0; i < n; i++) {
            const rd_item3 *it = &p->items[i];
            mat4 model, nm;
            memcpy(model.m, it->model, 64);
            nm = m4_transpose(m4_inverse(model));
            memcpy(in[i].model, model.m, 64);
            for (int c = 0; c < 3; c++) { in[i].normal[c * 4] = nm.m[c * 4]; in[i].normal[c * 4 + 1] = nm.m[c * 4 + 1]; in[i].normal[c * 4 + 2] = nm.m[c * 4 + 2]; in[i].normal[c * 4 + 3] = 0; }
            for (int c = 0; c < 4; c++) in[i].color[c] = it->rgba[c] / 255.0f;
            in[i].flags[0] = it->unlit || it->wire ? 1.0f : 0.0f; in[i].flags[1] = it->foliage ? 1.0f : 0.0f; in[i].flags[2] = (float)it->pose; in[i].flags[3] = (float)(it->njoints * 256 + it->nmorphs);
        }
        mat4 id = m4_identity();
        memset(&in[n], 0, sizeof in[n]);
        memcpy(in[n].model, id.m, 64);
        in[n].normal[0] = in[n].normal[5] = in[n].normal[10] = 1;
        for (int c = 0; c < 4; c++) in[n].color[c] = 1;
        in[n].flags[0] = 1;
        if (nl) memcpy(up + ib, p->lines, lb);
        if (pb) memcpy(up + ib + lb, p->poses, pb);
        SDL_UnmapGPUTransferBuffer(s->dev, s->up);
        SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(s->cmd);
        SDL_UploadToGPUBuffer(cp, &(SDL_GPUTransferBufferLocation){ s->up, 0 }, &(SDL_GPUBufferRegion){ s->inst.buf, 0, ib }, true);
        if (nl) SDL_UploadToGPUBuffer(cp, &(SDL_GPUTransferBufferLocation){ s->up, ib }, &(SDL_GPUBufferRegion){ s->lines.buf, 0, lb }, true);
        if (pb) SDL_UploadToGPUBuffer(cp, &(SDL_GPUTransferBufferLocation){ s->up, ib + lb }, &(SDL_GPUBufferRegion){ s->poses.buf, 0, pb }, true);
        SDL_EndGPUCopyPass(cp);
    }
    s->draws3 = 0; s->items3 = n;
    #define DRAWN(it) ((it)->mesh.id && (it)->mesh.id <= (uint32_t)s->nmeshes && s->meshes[(it)->mesh.id - 1].v && (!s->meshes[(it)->mesh.id - 1].sk || s->poses.buf))
    if (shadows) {                        // the sun's view first: depth only (what's lit and solid casts)
        SDL_GPUDepthStencilTargetInfo dt = { .texture = s->shadow, .clear_depth = 1, .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE,
                                             .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE, .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE };
        SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(s->cmd, NULL, 0, &dt);
        SDL_GPUGraphicsPipeline *bound = NULL;
        SDL_PushGPUVertexUniformData(s->cmd, 0, lvp.m, 64);
        for (int i = 0; i < n;) {
            const rd_item3 *it = &p->items[i];
            if (it->wire || it->unlit || it->blend || !DRAWN(it)) { i++; continue; }
            int e = i + 1;
            while (e < n && p->items[e].mesh.id == it->mesh.id && !p->items[e].wire && !p->items[e].unlit && !p->items[e].blend) e++;
            rds_mesh *m = &s->meshes[it->mesh.id - 1];
            SDL_GPUGraphicsPipeline *pipe = m->sk ? skin_make(s, &s->skin_shadow, s->skin_shadow_vs, s->shadow_fs, SDL_GPU_FILLMODE_FILL, false, 0) : s->shadow_pipe;
            if (!pipe) { i = e; continue; }
            if (pipe != bound) { SDL_BindGPUGraphicsPipeline(rp, pipe); bound = pipe; }
            SDL_GPUBufferBinding vb[3] = { { m->v, 0 }, { s->inst.buf, (Uint32)(i * sizeof(rds_inst)) }, { m->sk, 0 } };
            SDL_BindGPUVertexBuffers(rp, 0, vb, m->sk ? 3 : 2);
            if (m->sk) SDL_BindGPUVertexStorageBuffers(rp, 0, (SDL_GPUBuffer *[]){ s->poses.buf, m->mo ? m->mo : s->no_moves }, 2);
            SDL_BindGPUIndexBuffer(rp, &(SDL_GPUBufferBinding){ m->i, 0 }, SDL_GPU_INDEXELEMENTSIZE_32BIT);
            SDL_DrawGPUIndexedPrimitives(rp, (Uint32)m->ni, (Uint32)(e - i), 0, 0, 0);
            i = e;
        }
        SDL_EndGPURenderPass(rp);
    }
    SDL_GPUColorTargetInfo ct = {
        .texture = t->t.tex, .clear_color = { p->clear_rgba[0], p->clear_rgba[1], p->clear_rgba[2], p->clear_rgba[3] },
        .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE };
    SDL_GPUDepthStencilTargetInfo dt = { .texture = t->depth, .clear_depth = 1, .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_DONT_CARE,
                                         .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE, .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE };
    SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(s->cmd, &ct, 1, &dt);
    struct { mat4 vp, light_vp; float eye_time[4]; } vu = { vp, lvp, { p->eye[0], p->eye[1], p->eye[2], p->time } };
    SDL_PushGPUVertexUniformData(s->cmd, 0, &vu, sizeof vu);
    struct { float sun_dir[4], sun_rgb[4], ambient[4], shadow[4]; } fu = {
        { p->sun_dir[0], p->sun_dir[1], p->sun_dir[2], 0 }, { p->sun_rgb[0], p->sun_rgb[1], p->sun_rgb[2], 0 },
        { p->ambient_rgb[0], p->ambient_rgb[1], p->ambient_rgb[2], 0 },
        { shadows ? 1.0f : 0.0f, 1.0f / res, p->shadow_bias > 0 ? p->shadow_bias : 0.002f, 0 } };
    SDL_PushGPUFragmentUniformData(s->cmd, 0, &fu, sizeof fu);
    SDL_GPUGraphicsPipeline *bound = NULL;
    for (int i = 0; i < n;) {
        const rd_item3 *it = &p->items[i];
        if (!DRAWN(it)) { i++; continue; }
        bool wire = it->wire && s->wire_pipe;
        int bl = it->blend < RD_BLENDS ? it->blend : 0;
        int e = i + 1;                    // (the run: the same mesh, image, filter, fill, blend, material and numbers)
        while (e < n && p->items[e].mesh.id == it->mesh.id && p->items[e].image.id == it->image.id
               && p->items[e].smooth == it->smooth && (p->items[e].wire && s->wire_pipe) == wire && p->items[e].blend == it->blend
               && p->items[e].shader.id == it->shader.id && (!it->shader.id || !memcmp(p->items[e].params, it->params, sizeof it->params))) e++;
        rds_mesh *m = &s->meshes[it->mesh.id - 1];
        SDL_GPUGraphicsPipeline *mp = wire ? NULL : material_pipe3(s, it->shader, bl, m->sk != NULL);
        SDL_GPUGraphicsPipeline *pipe = wire ? s->wire_pipe : mp ? mp : mesh_blend_pipe(s, bl);
        if (m->sk && !mp) pipe = wire ? skin_make(s, &s->skin_wire, s->skin_vs, s->mesh_fs, SDL_GPU_FILLMODE_LINE, true, 0) : skin_make(s, &s->skin_pipe[bl], s->skin_vs, s->mesh_fs, SDL_GPU_FILLMODE_FILL, true, bl);
        if (!pipe) { i = e; continue; }
        if (pipe != bound) { SDL_BindGPUGraphicsPipeline(rp, pipe); bound = pipe; }
        uint32_t im = it->image.id;
        rds_tex *tex = im && im <= (uint32_t)s->nimages && s->images[im - 1] ? s->images[im - 1] : s->white;
        if (im & 0x80000000u) { rds_target *src = target_of(s, (rd_target){ im & 0x7fffffffu }); tex = src ? &src->t : s->white; }
        SDL_GPUTextureSamplerBinding tb[2] = { { tex->tex, it->smooth ? s->linear : s->nearest }, { shadows ? s->shadow : s->white->tex, s->nearest } };
        SDL_BindGPUFragmentSamplers(rp, 0, tb, 2);
        if (mp) {                         // (a material's numbers: its second uniform block)
            rd_material_ubo u = { { p->time, 0, 0, 0 }, { 0 }, { (float)tex->w, (float)tex->h, tex->w ? 1.0f / tex->w : 0, tex->h ? 1.0f / tex->h : 0 } };
            memcpy(u.params, it->params, sizeof u.params);
            SDL_PushGPUFragmentUniformData(s->cmd, 1, &u, sizeof u);
        }
        SDL_GPUBufferBinding vb[3] = { { m->v, 0 }, { s->inst.buf, (Uint32)(i * sizeof(rds_inst)) }, { m->sk, 0 } };
        SDL_BindGPUVertexBuffers(rp, 0, vb, m->sk ? 3 : 2);
        if (m->sk) SDL_BindGPUVertexStorageBuffers(rp, 0, (SDL_GPUBuffer *[]){ s->poses.buf, m->mo ? m->mo : s->no_moves }, 2);
        SDL_BindGPUIndexBuffer(rp, &(SDL_GPUBufferBinding){ m->i, 0 }, SDL_GPU_INDEXELEMENTSIZE_32BIT);
        SDL_DrawGPUIndexedPrimitives(rp, (Uint32)m->ni, (Uint32)(e - i), 0, 0, 0);
        s->draws3++;
        i = e;
    }
    if (nl) {                             // the lines: over the meshes, hidden behind them (depth tested); the last
        int over = p->nlines_over < 0 ? 0 : p->nlines_over > p->nlines ? p->nlines : p->nlines_over;   //  ones over all
        SDL_GPUTextureSamplerBinding tb[2] = { { s->white->tex, s->nearest }, { s->white->tex, s->nearest } };
        SDL_GPUBufferBinding vb[2] = { { s->lines.buf, 0 }, { s->inst.buf, (Uint32)(n * sizeof(rds_inst)) } };
        if (nl - over * 2 > 0) {
            SDL_BindGPUGraphicsPipeline(rp, s->line_pipe);
            SDL_BindGPUFragmentSamplers(rp, 0, tb, 2);
            SDL_BindGPUVertexBuffers(rp, 0, vb, 2);
            SDL_DrawGPUPrimitives(rp, (Uint32)(nl - over * 2), 1, 0, 0);
        }
        if (over && s->line_over_pipe) {
            SDL_BindGPUGraphicsPipeline(rp, s->line_over_pipe);
            SDL_BindGPUFragmentSamplers(rp, 0, tb, 2);
            SDL_BindGPUVertexBuffers(rp, 0, vb, 2);
            SDL_DrawGPUPrimitives(rp, (Uint32)(over * 2), 1, (Uint32)(nl - over * 2), 0);
        }
    }
    SDL_EndGPURenderPass(rp);
}

#undef DRAWN

static void stats(rd_backend *b, int *items3, int *draws3) { rds *s = S(b); if (items3) *items3 = s->items3; if (draws3) *draws3 = s->draws3; }

static void submit(rds *s) {
    up_done(s);
    if (s->cmd) SDL_SubmitGPUCommandBuffer(s->cmd);
    s->cmd = NULL;
}

static void present(rd_backend *b, rd_target id) {
    rds *s = S(b);
    submit(s);                            // our passes first, on the same queue as the renderer's
    if (!s->ren) return;
    if (SDL_GetWindowFlags(s->win) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED)) {   // (nobody sees it: SDL's renderer, given no swapchain picture, never lets go of what it queues)
        SDL_WaitForGPUIdle(s->dev);
        return;
    }
    rds_target *t = target_of(s, id);
    SDL_SetRenderDrawColor(s->ren, 0, 0, 0, 255);
    SDL_RenderClear(s->ren);
    if (t && t->wrap) SDL_RenderTexture(s->ren, t->wrap, NULL, NULL);
    SDL_RenderPresent(s->ren);
}

static bool read_pixels(rd_backend *b, rd_target id, void *rgba) {
    rds *s = S(b);
    rds_target *t = target_of(s, id);
    if (!t) return false;
    bool was_open = s->cmd != NULL;
    uint32_t n = (uint32_t)(t->t.w * t->t.h * 4);
    if (s->down_n != n) {                 // (kept from one to the next: a new one each time was never given back, a picture's size of memory each)
        if (s->down) SDL_ReleaseGPUTransferBuffer(s->dev, s->down);
        s->down = SDL_CreateGPUTransferBuffer(s->dev, &(SDL_GPUTransferBufferCreateInfo){ .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = n });
        s->down_n = s->down ? n : 0;
    }
    SDL_GPUTransferBuffer *down = s->down;
    if (!down) return false;
    frame_begin(b);                       // the frame so far, then the copy, in one buffer
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(s->cmd);
    SDL_DownloadFromGPUTexture(cp, &(SDL_GPUTextureRegion){ .texture = t->t.tex, .w = (Uint32)t->t.w, .h = (Uint32)t->t.h, .d = 1 },
                               &(SDL_GPUTextureTransferInfo){ .transfer_buffer = down, .pixels_per_row = (Uint32)t->t.w, .rows_per_layer = (Uint32)t->t.h });
    SDL_EndGPUCopyPass(cp);
    up_done(s);
    SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(s->cmd);
    s->cmd = NULL;
    bool ok = f && SDL_WaitForGPUFences(s->dev, true, &f, 1);
    if (f) SDL_ReleaseGPUFence(s->dev, f);
    void *m = ok ? SDL_MapGPUTransferBuffer(s->dev, down, false) : NULL;
    if (m) { memcpy(rgba, m, n); SDL_UnmapGPUTransferBuffer(s->dev, down); }
    if (was_open) frame_begin(b);
    return m != NULL;
}

// ---- init ----------------------------------------------------------------------------------------

static void shutdown_(rd_backend *b) {
    rds *s = S(b);
    if (!s) return;
    if (s->dev) {
        submit(s);
        SDL_WaitForGPUIdle(s->dev);
        for (int i = 0; i < MAX_TARGETS; i++) if (s->targets[i].used) target_free(s, &s->targets[i]);
        rds_buf *bufs[] = { &s->quad_v, &s->inst, &s->lines, &s->poses };
        for (int i = 0; i < 4; i++) if (bufs[i]->buf) SDL_ReleaseGPUBuffer(s->dev, bufs[i]->buf);
        if (s->up) SDL_ReleaseGPUTransferBuffer(s->dev, s->up);
        if (s->down) SDL_ReleaseGPUTransferBuffer(s->dev, s->down);
        if (s->linear) SDL_ReleaseGPUSampler(s->dev, s->linear);
        if (s->nearest) SDL_ReleaseGPUSampler(s->dev, s->nearest);
        if (s->no_moves) SDL_ReleaseGPUBuffer(s->dev, s->no_moves);
        for (int b = 0; b < RD_BLENDS; b++) if (s->skin_pipe[b]) SDL_ReleaseGPUGraphicsPipeline(s->dev, s->skin_pipe[b]);
        if (s->skin_wire) SDL_ReleaseGPUGraphicsPipeline(s->dev, s->skin_wire);
        if (s->skin_shadow) SDL_ReleaseGPUGraphicsPipeline(s->dev, s->skin_shadow);
        if (s->skin_vs) SDL_ReleaseGPUShader(s->dev, s->skin_vs);
        if (s->skin_shadow_vs) SDL_ReleaseGPUShader(s->dev, s->skin_shadow_vs);
        if (s->shadow_fs) SDL_ReleaseGPUShader(s->dev, s->shadow_fs);
        for (int i = 0; i < s->nmeshes; i++) { if (s->meshes[i].sk) SDL_ReleaseGPUBuffer(s->dev, s->meshes[i].sk); if (s->meshes[i].mo) SDL_ReleaseGPUBuffer(s->dev, s->meshes[i].mo); if (s->meshes[i].v) SDL_ReleaseGPUBuffer(s->dev, s->meshes[i].v); if (s->meshes[i].i) SDL_ReleaseGPUBuffer(s->dev, s->meshes[i].i); }
        free(s->meshes);
        if (s->shadow) SDL_ReleaseGPUTexture(s->dev, s->shadow);
        if (s->mesh_pipe) SDL_ReleaseGPUGraphicsPipeline(s->dev, s->mesh_pipe);
        if (s->wire_pipe) SDL_ReleaseGPUGraphicsPipeline(s->dev, s->wire_pipe);
        if (s->line_pipe) SDL_ReleaseGPUGraphicsPipeline(s->dev, s->line_pipe);
        if (s->line_over_pipe) SDL_ReleaseGPUGraphicsPipeline(s->dev, s->line_over_pipe);
        for (int b = 0; b < RD_BLENDS; b++) if (s->mesh_blend[b]) SDL_ReleaseGPUGraphicsPipeline(s->dev, s->mesh_blend[b]);
        if (s->mesh_vs) SDL_ReleaseGPUShader(s->dev, s->mesh_vs);
        if (s->mesh_fs) SDL_ReleaseGPUShader(s->dev, s->mesh_fs);
        if (s->shadow_pipe) SDL_ReleaseGPUGraphicsPipeline(s->dev, s->shadow_pipe);
        for (int i = 0; i < s->nimages; i++) if (s->images[i]) tex_destroy(s, s->images[i]);
        free(s->images);
        if (s->white) tex_destroy(s, s->white);
        for (int b = 0; b < RD_BLENDS; b++) if (s->quad_pipe[b]) SDL_ReleaseGPUGraphicsPipeline(s->dev, s->quad_pipe[b]);
        for (int i = 0; i < s->nmats; i++) if (s->mats[i].used) material_drop(s, &s->mats[i]);
        free(s->mats);
        if (s->quad_vs) SDL_ReleaseGPUShader(s->dev, s->quad_vs);
    }
    if (s->ren) SDL_DestroyRenderer(s->ren);
    if (s->dev) SDL_DestroyGPUDevice(s->dev);
    free(s);
    b->self = NULL;
}
char rd_sdl_gpu[160];

static bool init(rd_backend *b, const rd_desc *d) {
    rds *s = calloc(1, sizeof *s);
    if (!s) return false;
    b->self = s;
    s->win = d->window;
    SDL_GPUShaderFormat want = SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_MSL;   // + DXIL when shaders.h has it
    s->dev = SDL_CreateGPUDevice(want, d->debug, NULL);
    if (!s->dev) { rd_set_error("rd_sdl: SDL_CreateGPUDevice: %s", SDL_GetError()); shutdown_(b); return false; }
    s->fmt = SDL_GetGPUShaderFormats(s->dev);
    if (s->win) {
        s->ren = SDL_CreateGPURenderer(s->dev, s->win);   // the 2D renderer on our device: it owns the swapchain
        if (!s->ren) { rd_set_error("rd_sdl: SDL_CreateGPURenderer: %s", SDL_GetError()); shutdown_(b); return false; }
        SDL_SetRenderVSync(s->ren, d->vsync ? 1 : 0);
    }
    s->linear = SDL_CreateGPUSampler(s->dev, &(SDL_GPUSamplerCreateInfo){
        .min_filter = SDL_GPU_FILTER_LINEAR, .mag_filter = SDL_GPU_FILTER_LINEAR, .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE, .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE });
    s->nearest = SDL_CreateGPUSampler(s->dev, &(SDL_GPUSamplerCreateInfo){
        .min_filter = SDL_GPU_FILTER_NEAREST, .mag_filter = SDL_GPU_FILTER_NEAREST, .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE, .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE });
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    s->white = tex_create(s, 1, 1, 4, white);
    if (!s->linear || !s->nearest || !s->white || !make_pipelines(s)) { shutdown_(b); return false; }
    SDL_snprintf(rd_sdl_gpu, sizeof rd_sdl_gpu, "%s, %s", SDL_GetStringProperty(SDL_GetGPUDeviceProperties(s->dev), SDL_PROP_GPU_DEVICE_NAME_STRING, "a GPU"), SDL_GetGPUDeviceDriver(s->dev));
    SDL_Log("rd_sdl: %s, GPU driver %s, 2D renderer %s", rd_sdl_gpu, SDL_GetGPUDeviceDriver(s->dev), s->ren ? SDL_GetRendererName(s->ren) : "(none)");
    return true;
}

rd_backend rd_sdl(void) {
    return (rd_backend){ .name = "sdl", .init = init, .shutdown = shutdown_, .target = target, .target_size = target_size,
                         .frame_begin = frame_begin, .pass = pass, .image = image, .image_free = image_free,
                         .shader = shader_make, .shader_free = shader_free,
                         .mesh = mesh, .mesh_skin = mesh_skin, .mesh_free = mesh_free, .pass3 = pass3,
                         .present = present, .read_pixels = read_pixels, .stats = stats };
}

// (this file's macros end with it: Replay2 builds as one translation unit, replay.c)
#undef SHADER
