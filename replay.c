// replay.c: Replay², a game engine and editor in C and C² (docs/DESIGN.md): main (the editor, a game on its own,
// the tests, headless runs, --export).
//
// Usage: USAGE below (replay2 --help).
//
// Build: Make.bat (MSVC) or make (gcc/clang). SDL3 and C² are in editor/engine/3rd/.
#if !defined(_WIN32) && !defined(__APPLE__) && !defined(_XOPEN_SOURCE)
#define _XOPEN_SOURCE 700                 // (sigaltstack: stage.c)
#endif
#include "editor/render/rd.h"
#include "editor/editor.h"
#include "editor/plugins.h"
#include "editor/thumbs.h"
#include "editor/build.h"
#include "editor/mcp.h"
#include "editor/style.h"
#include "editor/rec.h"
#include "editor/engine/particles.h"
#include "editor/engine/world.h"
#include "editor/engine/draw2d.h"
#include "editor/engine/components.h"
#include "editor/engine/meshes.h"
#include "editor/engine/audio.h"
#include "editor/engine/video.h"
#include "editor/engine/draw3d.h"
#include "editor/engine/assets.h"
#include "editor/engine/escmenu.h"
#include "editor/strings.h"
#include "editor/engine/code.h"
#include "editor/engine/timeline.h"
#include "editor/engine/pads.h"
#include "editor/engine/debug.h"
#include "editor/engine/image.h"
#include "editor/engine/font.h"
#include "editor/engine/stage.h"
#include "editor/engine/watch.h"
#include "editor/engine/net.h"
#include "editor/tests/tests.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/stat.h>
#endif

// a 3D scene's picking and gizmo, as drawn (256 x 256, the camera fills it): its checks failed (printed)
static int test_pick3d(world *scene, assets *pics, const char *backend) {
    int failed = 0;
    node_h cube = world_at(scene, "/view/cube"), ball = world_at(scene, "/view/ball"), view = world_at(scene, "/view");
    draw2d_view dv = { .assets = pics, .selected = cube };
    cam3d c;
    vec3 ndc = { 0 };
    float gw = 256, gh = 256;
    if (!draw3d_camera(scene, view, gw, gh, &c)) { tests_note("  rd_%s: no camera3d", backend); return 1; }
    struct { node_h want; vec3 at; const char *what; } picks[] = {
        { cube, v3(-1, 0.5f, 0), "the cube's middle: the cube" }, { ball, v3(1.2f, 0.5f, -0.5f), "the ball's: the ball" },
    };
    for (int i = 0; i < 2; i++) {
        m4_project(c.vp, picks[i].at, &ndc);
        float px = (ndc.x * 0.5f + 0.5f) * 256, py = (0.5f - ndc.y * 0.5f) * 256;
        node_h hit = draw2d_pick(scene, &dv, 256, 256, px, py);
        if (hit.idx != picks[i].want.idx) { tests_note("  rd_%s: picking at %s: got %s", backend, picks[i].what, hit.idx ? world_name(scene, hit) : "nothing"); failed++; }
    }
    node_h sky = draw2d_pick(scene, &dv, 256, 256, 128, 2);   // (the sky: the camera node itself)
    if (sky.idx != view.idx) { tests_note("  rd_%s: picking the sky: not the camera", backend); failed++; }
    draw2d_gizmo g;
    m4_project(c.vp, v3(-1, 0.5f, 0), &ndc);
    float ox = (ndc.x * 0.5f + 0.5f) * 256, oy = (0.5f - ndc.y * 0.5f) * 256;
    if (!draw2d_gizmo_of(scene, &dv, 256, 256, &g) || SDL_fabsf(g.v.o[0] - ox) > 1 || SDL_fabsf(g.v.o[1] - oy) > 1 || g.v.dir[0][0] <= 0 || g.v.dir[1][1] >= 0) {
        tests_note("  rd_%s: the cube's gizmo: not at the cube (x to the right, y up)", backend); failed++;
    }
    // the outline: the cube's edges turning away from the eye (around it on screen), its box, rays down, a bounds3d
    const float (*segs)[6] = NULL;
    int ns = draw3d_outline(pics, scene, view, &c, cube, &segs), near = 0;
    for (int i = 0; i < ns; i++) near += v3_len(v3_sub(v3(segs[i][0], segs[i][1], segs[i][2]), v3(-1, 0.5f, 0))) < 0.9f;
    if (ns < 6 || ns > 12 || near != ns) { tests_note("  rd_%s: the cube's outline: %d edges (%d near it), not its 6 to 12 silhouette edges", backend, ns, near); failed++; }
    vec3 lo, hi;
    if (!draw3d_bounds(pics, scene, view, cube, &lo, &hi) || SDL_fabsf(lo.y) > 1e-4f || SDL_fabsf(hi.y - 1) > 1e-4f) { tests_note("  rd_%s: the cube's bounds: not 0..1 high", backend); failed++; }
    float d1 = -1, d2 = -1;
    node_h down = draw3d_ray(pics, scene, view, v3(-1, 2, 0), v3(0, -1, 0), NODE_NONE, &d1);
    node_h past = draw3d_ray(pics, scene, view, v3(-1, 2, 0), v3(0, -1, 0), cube, &d2);
    if (down.idx != cube.idx || SDL_fabsf(d1 - 1) > 1e-3f || past.idx != world_at(scene, "/view/floor").idx || SDL_fabsf(d2 - 2) > 1e-3f) {
        tests_note("  rd_%s: a ray down onto the cube (%g m), then past it onto the floor (%g m): wrong", backend, d1, d2); failed++;
    }
    node_h mark = world_child(scene, view, "marker", true);   // (no mesh: picked by its bounds3d sphere)
    kinds k = components_kinds(scene);
    c_transform3d *mt = world_add(scene, mark, k.transform3d);
    *mt = (c_transform3d){ 2, 1.5f, 1, 0, 0, 0, 1, 1, 1, 1 };
    int kb = world_kind(scene, "bounds3d", true);
    value bv;
    char err[100];
    value_parse("{ r: 0.3 }", &bv, err, sizeof err);
    world_add(scene, mark, kb);
    world_set_value(scene, mark, kb, &bv);
    value_free(&bv);
    m4_project(c.vp, v3(2.2f, 1.5f, 1), &ndc);
    node_h hm = draw2d_pick(scene, &dv, 256, 256, (ndc.x * 0.5f + 0.5f) * 256, (0.5f - ndc.y * 0.5f) * 256);
    if (hm.idx != mark.idx) { tests_note("  rd_%s: a bounds3d sphere (no mesh): not picked", backend); failed++; }
    world_remove(scene, mark);
    return failed;
}

// a scene drawn by rd_sdl (256 x 256, offscreen), against its picture in editor/tests/ (<name>.png, made by
// `--test --golden` on lavapipe): GPUs differ a little at edges and in lighting, so a share of pixels may be
// off by more than `tol`. Written as test_<name>.png beside it, to look at.
static bool golden;                       // --golden: the pictures in editor/tests/ written again from this GPU
static char app_name[256] = "replay";     // the executable's name, without .exe
static bool game_alone;                   // a game on its own (an executable renamed after a world beside it)
static int last_culled;                   // (the last scene's meshes left out by draw3d)
static int test_scene(bool debug, world *(*make)(void), const char *what, const char *name, int tol, double most, int max_draws) {
    enum { replay__W = 256, replay__H = 256 };
    tests_start(what);
    world *scene = make ? make() : NULL;  // (none: ui2d's scene, tests_ui2d_scene)
    static uint8_t px[replay__W * replay__H * 4];
    rd_backend b = rd_sdl();
    if (!b.init(&b, &(rd_desc){ .debug = debug })) { world_free(scene); return tests_end(false, "rd_sdl: %s", rd_error()); }
    rd_target t = b.target(&b, (rd_target){ 0 }, replay__W, replay__H);
    char root[1100] = "";                 // (the folder holding editor/: "/editor/tests/x.frag", "/games/..." are there)
    if (tests_file("render2d.png", root, sizeof root)) { char *t = strstr(root, "editor/tests/render2d.png"); if (!t) t = strstr(root, "editor\\tests\\render2d.png"); if (t) *t = 0; }
    if (!*root) SDL_strlcpy(root, ".", sizeof root);
    assets *pics = assets_new(&b, root);
    if (scene && !*world_dir(scene)) world_set_dir(scene, root);   // (a .anim is read from its world's folder)
    uint8_t checker[8 * 8 * 4];           // an 8x8 picture, half transparent squares: images, nearest, blending
    for (int p = 0; p < 64; p++) {
        bool on = ((p % 8) / 2 + (p / 8) / 2) % 2;
        uint8_t c[4] = { on ? 250 : 30, on ? 240 : 60, on ? 40 : 200, on ? 255 : 128 };
        memcpy(checker + p * 4, c, 4);
    }
    assets_put(pics, "/test.png", 8, 8, checker);
    b.frame_begin(&b);
    if (scene) draw2d(&b, t, scene, &(draw2d_view){ .assets = pics });
    else tests_ui2d_scene(&b, t, pics);
    bool ok = b.read_pixels(&b, t, px);
    int items3 = 0, draws3 = 0;
    b.stats(&b, &items3, &draws3);
    last_culled = draw3d_culled;
    int failed_picks = scene && world_at(scene, "/view/cube").idx ? test_pick3d(scene, pics, b.name) : 0;
    b.present(&b, t);
    assets_free(pics);
    font_forget(NULL);
    b.shutdown(&b);
    if (scene) world_free(scene);
    if (!ok) return tests_end(false, "read_pixels failed");
    char file[1100], ref[1100];
    SDL_snprintf(file, sizeof file, "test_%s.png", name);
    image_write_png(file, px, replay__W, replay__H, replay__W * 4);
    SDL_snprintf(file, sizeof file, "%s.png", name);
    if (golden) {
        SDL_snprintf(ref, sizeof ref, "editor/tests/%s", file);
        bool w = image_write_png(ref, px, replay__W, replay__H, replay__W * 4);
        return tests_end(w, "%s %s", w ? "written to" : "can't write", ref);
    }
    SDL_Surface *g = tests_file(file, ref, sizeof ref) ? SDL_LoadPNG(ref) : NULL;
    SDL_Surface *rgba = g ? SDL_ConvertSurface(g, SDL_PIXELFORMAT_RGBA32) : NULL;
    if (!rgba || rgba->w != replay__W || rgba->h != replay__H) {
        SDL_DestroySurface(g); SDL_DestroySurface(rgba);
        return tests_end(false, "editor/tests/%s missing or not %dx%d", file, replay__W, replay__H);
    }
    int worst = 0, off = 0;
    for (int y = 0; y < replay__H; y++)
        for (int x = 0; x < replay__W; x++) {
            const uint8_t *a = px + (y * replay__W + x) * 4, *r = (const uint8_t *)rgba->pixels + y * rgba->pitch + x * 4;
            int m = 0;
            for (int k = 0; k < 4; k++) m = SDL_max(m, abs(a[k] - r[k]));
            worst = SDL_max(worst, m);
            if (m > tol) off++;
        }
    SDL_DestroySurface(g); SDL_DestroySurface(rgba);
    double share = 100.0 * off / (replay__W * replay__H);
    bool batched = !max_draws || draws3 <= max_draws;
    bool pass = share < most && !failed_picks && batched;
    char draws[96] = "";
    if (max_draws) SDL_snprintf(draws, sizeof draws, ", %d meshes in %d draws%s", items3, draws3, batched ? "" : " (too many)");
    return tests_end(pass, "%dx%d against editor/tests/%s: %d pixels off by more than %d (%.2f%%), largest %d%s%s",
                     replay__W, replay__H, file, off, tol, share, worst, failed_picks ? ", picking failed" : "", draws);
}
// the blends: a square of each over a known colour, against the sums (rd.h's rd_blend)
static int test_blends(bool debug) {
    enum { replay__W = 64, replay__H = 16 };
    const float bg[3] = { 0.2f, 0.4f, 0.6f };
    const uint8_t col[4] = { 200, 120, 40, 128 };
    static const char *names[RD_BLENDS] = { "alpha", "add", "multiply", "screen" };
    int failed = 0;
    tests_start("blends (alpha, add, multiply, screen)");
    rd_backend b[1] = { rd_sdl() };
    for (int i = 0; i < 1; i++) {
        if (!b[i].init(&b[i], &(rd_desc){ .debug = debug })) return tests_end(false, "rd_%s: %s", b[i].name, rd_error());
        rd_target t = b[i].target(&b[i], (rd_target){ 0 }, replay__W, replay__H);
        rd_vtx v[RD_BLENDS][6];
        rd_item items[RD_BLENDS];
        for (int k = 0; k < RD_BLENDS; k++) {   // a quarter of the target each, left to right
            float x0 = -1 + k * 0.5f, x1 = x0 + 0.5f;
            float q[6][2] = { { x0, -1 }, { x1, -1 }, { x1, 1 }, { x0, -1 }, { x1, 1 }, { x0, 1 } };
            for (int j = 0; j < 6; j++) v[k][j] = (rd_vtx){ q[j][0], q[j][1], 0, 0, { col[0], col[1], col[2], col[3] } };
            items[k] = (rd_item){ v[k], 6, { 1, 0, 0, 0, 1, 0 }, { 0 }, false, (uint8_t)k };
        }
        b[i].frame_begin(&b[i]);
        b[i].pass(&b[i], &(rd_pass){ .target = t, .clear = true, .clear_rgba = { bg[0], bg[1], bg[2], 1 }, .items = items, .count = RD_BLENDS });
        static uint8_t px[replay__W * replay__H * 4];
        bool ok = b[i].read_pixels(&b[i], t, px);
        b[i].present(&b[i], t);
        b[i].shutdown(&b[i]);
        for (int k = 0; ok && k < RD_BLENDS; k++) {
            const uint8_t *p = px + ((replay__H / 2) * replay__W + k * (replay__W / 4) + replay__W / 8) * 4;
            float a = col[3] / 255.0f;
            for (int c = 0; c < 3; c++) {
                float s = col[c] / 255.0f * a, d = bg[c], want;   // (premultiplied)
                switch (k) {
                case RD_BLEND_ADD: want = s + d; break;
                case RD_BLEND_MULTIPLY: want = s * d + d * (1 - a); break;
                case RD_BLEND_SCREEN: want = s + d * (1 - s); break;
                default: want = s + d * (1 - a); break;
                }
                int w8 = (int)(SDL_min(1.0f, want) * 255 + 0.5f);
                if (abs(p[c] - w8) > 2) { tests_note("  rd_%s: %s: channel %d is %d, not %d", b[i].name, names[k], c, p[c], w8); failed++; }
            }
        }
        if (!ok) failed++;
    }
    return tests_end(!failed, NULL);
}

// a material (editor/tests/material.frag, compiled: editor/tools/shaders.py tests): its numbers, the clock and the image's size
// reach it; drawn through a pass, the pixel read back
static int test_material(bool debug) {
    char spvf[1100], mslf[1100];
    size_t ns = 0, nm = 0;
    tests_start("a material (params, clock, image size)");
    void *spv = tests_file("material.frag.spv", spvf, sizeof spvf) ? SDL_LoadFile(spvf, &ns) : NULL;
    void *msl = tests_file("material.frag.msl", mslf, sizeof mslf) ? SDL_LoadFile(mslf, &nm) : NULL;
    if (!spv && !msl) return tests_end(false, "editor/tests/material.frag.spv missing");
    rd_backend b = rd_sdl();
    if (!b.init(&b, &(rd_desc){ .debug = debug })) { SDL_free(spv); SDL_free(msl); return tests_end(false, "%s", rd_error()); }
    rd_target t = b.target(&b, (rd_target){ 0 }, 16, 16);
    uint8_t pic[8 * 8 * 4];
    for (int i = 0; i < 64; i++) { pic[i * 4] = 64; pic[i * 4 + 1] = 128; pic[i * 4 + 2] = 255; pic[i * 4 + 3] = 255; }
    rd_image im = b.image(&b, (rd_image){ 0 }, 8, 8, pic);
    rd_shader sh = b.shader(&b, (rd_shader){ 0 }, RD_SHADER_2D, spv, ns, msl, nm);
    SDL_free(spv); SDL_free(msl);
    int failed = !sh.id;
    if (!sh.id) tests_note("  rd_sdl: the material: %s", rd_error());
    float q[6][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, -1 }, { 1, 1 }, { -1, 1 } };
    rd_vtx v[6];
    for (int j = 0; j < 6; j++) v[j] = (rd_vtx){ q[j][0], q[j][1], 0.5f, 0.5f, { 255, 255, 255, 255 } };
    rd_item it = { v, 6, { 1, 0, 0, 0, 1, 0 }, im, false, RD_BLEND_ALPHA, sh, { 0.5f, 1.0f, 0, 0, 0, 0, 0, 0 } };
    b.frame_begin(&b);
    b.pass(&b, &(rd_pass){ .target = t, .clear = true, .clear_rgba = { 0, 0, 0, 1 }, .time = 2.25f, .items = &it, .count = 1 });
    static uint8_t px[16 * 16 * 4];
    bool ok = b.read_pixels(&b, t, px);
    b.present(&b, t);
    b.shader_free(&b, sh);
    b.image_free(&b, im);
    b.shutdown(&b);
    const uint8_t *p = px + (8 * 16 + 8) * 4;
    int want[3] = { (int)((1 - 64 / 255.0f) * 0.5f * 255 + 0.5f), (int)((1 - 128 / 255.0f) * 255 + 0.5f), 64 };
    for (int c = 0; ok && sh.id && c < 3; c++)
        if (abs(p[c] - want[c]) > 2) { tests_note("  the material: channel %d is %d, not %d", c, p[c], want[c]); failed++; }
    if (!ok) failed++;
    return tests_end(!failed, NULL);
}

static int test_render(bool debug) {
    int r = test_blends(debug);
    r |= test_material(debug);
    r |= test_scene(debug, tests_scene, "2D", "render2d", 8, 1.0, 0);
    // 3D: meshes, a texture, wireframes, shadows; picking and the gizmo
    r |= test_scene(debug, tests_scene3d, "3D", "render3d", 8, 2.0, 0);
    // culling: a cube behind the camera, past the sun's box: left out, the picture as render3d.png
    r |= test_scene(debug, tests_scene_culled, "3D, a cube behind the camera", "render3d", 8, 2.0, 0);
    tests_start("culling");
    r |= tests_end(last_culled == 1, "%d mesh left out", last_culled);
    // 3D materials and blends: a striped ball (editor/tests/stripes3d.frag), the cube added, the ring multiplied
    r |= test_scene(debug, tests_scene_material3d, "3D materials, blends", "render_material3d", 8, 2.0, 0);
    // debug lines: 3D (in the camera's view, behind meshes where they're behind) and 2D (over the game)
    r |= test_scene(debug, tests_scene_debug, "debug lines (3D, 2D)", "render_debug", 8, 2.0, 0);
    debug_clear();
    // instancing: 400 cubes and a floor, in 2 draws (the cubes one, the floor one)
    r |= test_scene(debug, tests_scene_many, "3D, 400 cubes", "render_many", 8, 2.0, 2);
    // animated meshes: posed on the CPU (an FBX's skin and picture, a glTF's skin, blend shapes)
    r |= test_scene(debug, tests_scene_anim, "3D, animated", "render_anim", 8, 2.0, 0);
    // billboards: pictures that face the camera, a .anim's frame on one
    r |= test_scene(debug, tests_scene_billboard, "3D, billboards", "render_billboard", 8, 2.0, 0);
    assets_cpu_poses = true;              // (the same picture, posed by the CPU: what a backend with no mesh_skin draws)
    r |= test_scene(debug, tests_scene_anim, "3D, animated by the CPU", "render_anim", 8, 2.0, 0);
    assets_cpu_poses = false;
    // ui2d (editor/ui2d) through rd: shapes, text, a picture, clips, a zoomed canvas
    r |= test_scene(debug, NULL, "ui2d, drawn", "render_ui2d", 8, 1.0, 0);
    return r;
}

// the window's icon: <the executable's name>.png beside it (asteroids.png for asteroids.exe), else replay.png
// (beside it, else in the current folder), at 256 px and smaller
// copies for the title bar and taskbar, each halved down from the picture (better than one big jump)
static SDL_Surface *icon_size(SDL_Surface *src, int n) {
    SDL_Surface *s = src;
    while (s->w / 2 >= n) {
        SDL_Surface *h = SDL_ScaleSurface(s, s->w / 2, s->h / 2, SDL_SCALEMODE_LINEAR);
        if (s != src) SDL_DestroySurface(s);
        if (!h) return NULL;
        s = h;
    }
    SDL_Surface *out = SDL_ScaleSurface(s, n, n, SDL_SCALEMODE_LINEAR);
    if (s != src) SDL_DestroySurface(s);
    return out;
}
static void set_icon(SDL_Window *win, const char *name) {   // name: the executable's ("asteroids": asteroids.png first)
    char path[1024];
    const char *base = SDL_GetBasePath();
    SDL_snprintf(path, sizeof path, "%s%s.png", base ? base : "", name);
    SDL_Surface *png = SDL_LoadPNG(path);
    if (!png) { SDL_snprintf(path, sizeof path, "%sreplay.png", base ? base : ""); png = SDL_LoadPNG(path); }
    if (!png) png = SDL_LoadPNG("replay.png");
    if (!png) { SDL_Log("icon: %s.png, replay.png: %s", name, SDL_GetError()); return; }
    SDL_Surface *icon = icon_size(png, 256);
    static const int smaller[] = { 128, 64, 48, 32, 16 };
    for (int i = 0; icon && i < (int)SDL_arraysize(smaller); i++) {
        SDL_Surface *alt = icon_size(png, smaller[i]);
        if (alt) { SDL_AddSurfaceAlternateImage(icon, alt); SDL_DestroySurface(alt); }
    }
    if (icon) SDL_SetWindowIcon(win, icon);
    SDL_DestroySurface(icon);
    SDL_DestroySurface(png);
}

// the world folder to open: the one given, else games/Pong beside the executable, else in the current folder
static const char *default_world_named(const char *name, char *buf, size_t cap) {
    const char *base = SDL_GetBasePath();
    SDL_PathInfo info;
    SDL_snprintf(buf, cap, "%sgames/%s", base ? base : "", name);
    if (SDL_GetPathInfo(buf, &info) && info.type == SDL_PATHTYPE_DIRECTORY) return buf;
    SDL_snprintf(buf, cap, "games/%s", name);
    return buf;
}
static const char *default_world(char *buf, size_t cap) { return default_world_named("Pong", buf, cap); }

// a folder or file inside a world: the world (the nearest folder up with config/ or systems/), and where in it the
// path was ("assets/rocks/big.png", "objects/ship1"; "" the world itself). A path in no world: itself, as given.
static bool is_world(const char *dir) {
    char p[1200];
    SDL_PathInfo info;
    SDL_snprintf(p, sizeof p, "%s/config", dir);
    if (SDL_GetPathInfo(p, &info) && info.type == SDL_PATHTYPE_DIRECTORY) return true;
    SDL_snprintf(p, sizeof p, "%s/systems", dir);
    return SDL_GetPathInfo(p, &info) && info.type == SDL_PATHTYPE_DIRECTORY;
}
static const char *find_world(const char *given, char *buf, size_t cap, char *inside, size_t icap) {
    inside[0] = 0;
    char p[1024];
    SDL_strlcpy(p, given, sizeof p);
    for (char *c = p; *c; c++) if (*c == '\\') *c = '/';
    size_t n = strlen(p);
    while (n > 1 && p[n - 1] == '/') p[--n] = 0;
    while (n >= 2 && !strcmp(p + n - 2, "/.")) { p[n -= 2] = 0; while (n > 1 && p[n - 1] == '/') p[--n] = 0; }   // ("rocks/.")
    if (!strcmp(p, ".")) { char *cwd = SDL_GetCurrentDirectory(); if (cwd) { SDL_strlcpy(p, cwd, sizeof p); SDL_free(cwd); } n = strlen(p); while (n > 1 && (p[n - 1] == '/' || p[n - 1] == '\\')) p[--n] = 0; for (char *c = p; *c; c++) if (*c == '\\') *c = '/'; }
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(p, &info) || is_world(p)) return given;   // (missing: the error says so; a world: as given)
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 1) {                  // (again from the absolute path: "assets" from inside a world)
            if (p[0] == '/' || (p[0] && p[1] == ':')) break;
            char *cwd = SDL_GetCurrentDirectory();
            if (!cwd) break;
            char q[1024];
            SDL_snprintf(q, sizeof q, "%s%s", cwd, p);
            SDL_free(cwd);
            for (char *c = q; *c; c++) if (*c == '\\') *c = '/';
            SDL_strlcpy(p, q, sizeof p);
        }
        char d[1024];
        SDL_strlcpy(d, p, sizeof d);
        for (int up = 0; up < 12; up++) {
            char *s = strrchr(d, '/');
            if (!s || s == d) break;
            *s = 0;
            if (d[0] && is_world(d)) {
                SDL_strlcpy(buf, d, cap);
                SDL_strlcpy(inside, p + strlen(d) + 1, icap);
                return buf;
            }
        }
    }
    return given;
}

// Work with a world of its own, on a thread (stage.h: beside the open one, which goes on): a game being opened (its files
// read, its systems compiled), or played 3 s for its picture. Done, the main thread takes what it made.
enum { THUMB_LONG = 60 };                 // (s: a game that takes longer to play 3 s: given up)
typedef struct job {
    SDL_Thread *t;
    SDL_AtomicInt done, stop;
    int ctx;
    char dir[1400], in[1024], err[512];
    Uint64 t0;
    world *w;                             // (NULL: it didn't load: err)
    code *c;
    timeline *tl;
    bool compile;
    unsigned writes;                      // (the open world's, when this was asked for)
} job;
static job THUMB = { .ctx = RP_THUMB }, OPENING = { .ctx = RP_LOAD };
static void job__do(job *j) {
    j->w = world_new();
    if (!world_load(j->w, j->dir, j->err, sizeof j->err)) { world_free(j->w); j->w = NULL; return; }
    assets_ahead(j->w, &j->stop);
    if (j->ctx == RP_LOAD) {
        j->c = code_new_lazy(j->w);
        if (j->compile) code_compile(j->c, -1);
        return;
    }
    j->c = code_new(j->w);
    code_quiet(j->c, true);               // (its logs and sounds: none)
    code_detached(j->c, true);            // (and no editor: the Tutorial's cards don't come up over the one open)
    j->tl = tl_new(j->w, j->c);
    world_commit(j->w, "play");
    tl_begin(j->tl);
    for (int i = 0; i < 180 && !SDL_GetAtomicInt(&j->stop); i++) tl_tick(j->tl);   // (3 s: as a play's picture is taken)
}
static int SDLCALL job__thread(void *ud) {
    job *j = ud;
    rp_ctx = j->ctx;
    code_thread_begin();
    job__do(j);
    code_thread_end();
    SDL_SetAtomicInt(&j->done, 1);
    return 0;
}
static void job_start(job *j, const char *dir) {
    SDL_strlcpy(j->dir, dir, sizeof j->dir);
    j->err[0] = 0;
    j->w = NULL; j->c = NULL; j->tl = NULL;
    j->t0 = SDL_GetTicksNS();
    SDL_SetAtomicInt(&j->done, 0); SDL_SetAtomicInt(&j->stop, 0);
    j->t = stage_thread(job__thread, j->ctx == RP_LOAD ? "open" : "thumbnail", j);
    if (!j->t) { job__do(j); SDL_SetAtomicInt(&j->done, 1); }   // (no thread: here)
}
static bool job_going(job *j) { return j->t || SDL_GetAtomicInt(&j->done); }
static bool job_take(job *j, bool wait) {   // done: the thread ended, what it made here
    if (!SDL_GetAtomicInt(&j->done) && !(wait && j->t)) return false;
    if (j->t) SDL_WaitThread(j->t, NULL);
    j->t = NULL;
    SDL_SetAtomicInt(&j->done, 0);
    code_interrupt_clear(j->ctx);
    return true;
}
static void job_free(job *j) { if (j->tl) { tl_end(j->tl); tl_free(j->tl); } code_free(j->c); if (j->w) world_free(j->w); j->w = NULL; j->c = NULL; j->tl = NULL; }
static void job_drop(job *j) {            // (closing, or another asked for)
    if (!job_going(j)) return;
    SDL_SetAtomicInt(&j->stop, 1);
    code_interrupt(j->ctx);
    if (job_take(j, true)) job_free(j);
}

// Regenerate thumbnail (the Assets panel's right-click on a game's folder): that game, played for 3 s of game time,
// silent and unseen, by a worker; here one frame of it drawn into a target of its own, read back and kept (thumbs.h).
static void thumb_draw(rd_backend *rd, rd_target *t, job *j, const char *ini) {
    world *w = j->w;
    if (!w) { SDL_Log("thumbnail: %s: %s", j->dir, j->err); return; }
    if (SDL_GetAtomicInt(&j->stop)) { SDL_Log("thumbnail: %s: NOT taken: its first 3 s take over %d s", j->dir, THUMB_LONG); job_free(j); return; }
    Uint64 t1 = SDL_GetTicksNS();
    int vw = 640, vh = 360;               // its window's size (config/window.json5), at least 256 on its short side
    node_h cfg = world_at(w, "/config");
    int kw = world_kind(w, "window", false);
    const value *win = cfg.idx && kw >= 0 ? world_get_value(w, cfg, kw) : NULL;
    const value *ww = win ? value_get(win, "w") : NULL, *wh = win ? value_get(win, "h") : NULL;
    if (ww && wh && ww->kind == V_NUM && wh->kind == V_NUM && ww->n > 0 && wh->n > 0) { vw = (int)ww->n; vh = (int)wh->n; }
    while ((vw < vh ? vw : vh) < 256) { vw *= 2; vh *= 2; }
    while ((vw > vh ? vw : vh) > 1920) { vw /= 2; vh /= 2; }
    assets *pics = assets_new(rd, world_dir(w));
    *t = rd->target(rd, *t, vw, vh);
    draw2d_view dv = { .assets = pics, .time = code_time(j->c) };
    fx_warm_seconds = 3;                  // (its effects as 3 s into a play: they run by the wall clock)
    draw2d(rd, *t, w, &dv);
    fx_warm_seconds = 0;
    uint8_t *px = malloc((size_t)vw * vh * 4);
    bool ok = px && rd->read_pixels(rd, *t, px) && thumbs_take(ini, j->dir, px, vw, vh);
    free(px);
    assets_free(pics);                    // (its fonts with it; not the editor's: this frame's text is drawn with them yet)
    job_free(j);
    Uint64 t2 = SDL_GetTicksNS();
    SDL_Log("thumbnail: %s: %s (%dx%d view, %.0f ms beside, %.0f ms here)", j->dir, ok ? "taken unseen" : "NOT taken", vw, vh, (t1 - j->t0) / 1e6, (t2 - t1) / 1e6);
}

// the stage works (stage.h) and the main thread waits, alive: the window's events heard (they're for the next frame), and
// a tick over a second says so in the title, Esc (or closing the window) stopping the system that doesn't end
static struct { Uint64 most; bool alone; SDL_Window *win; char title[300]; rd_backend *rd; rd_target shown; } STAGE;   // (rd: between frames: shown, the last one, put up again meanwhile)
static void stage_waits(void *ud, Uint64 ms) {
    (void)ud;
    SDL_PumpEvents();
    if (STAGE.rd && ms > 30) STAGE.rd->present(STAGE.rd, STAGE.shown);   // (the window resized, uncovered: drawn)
    if (ms < 1000 || !STAGE.win) return;
    if (!STAGE.title[0]) {
        SDL_strlcpy(STAGE.title, SDL_GetWindowTitle(STAGE.win), sizeof STAGE.title);
        char t[400];
        SDL_snprintf(t, sizeof t, "%s - working (Esc stops it)", STAGE.title);
        SDL_SetWindowTitle(STAGE.win, t);
        SDL_FlushEvent(SDL_EVENT_KEY_DOWN);   // (an Esc from before isn't an answer)
    }
    SDL_Event ev[32];
    int n = SDL_PeepEvents(ev, 32, SDL_PEEKEVENT, SDL_EVENT_QUIT, SDL_EVENT_QUIT);
    n += SDL_PeepEvents(ev, 32, SDL_PEEKEVENT, SDL_EVENT_WINDOW_CLOSE_REQUESTED, SDL_EVENT_WINDOW_CLOSE_REQUESTED);
    int k = SDL_PeepEvents(ev, 32, SDL_PEEKEVENT, SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_DOWN);
    for (int i = 0; i < k; i++) n += ev[i].key.key == SDLK_ESCAPE;
    if (STAGE.most > 0 && ms > STAGE.most * 1000) n++;   // (/config's limits: nobody has to press it)
    if (n > 0) code_interrupt(RP_OPEN);
}
static void stage_waited(void) {          // (after it: as it was)
    if (!STAGE.title[0]) return;
    SDL_SetWindowTitle(STAGE.win, STAGE.title);
    STAGE.title[0] = 0;
    SDL_FlushEvent(SDL_EVENT_KEY_DOWN);   // (the Esc that stopped it isn't the game's)
    code_interrupt_clear(RP_OPEN);
}
typedef struct ticks_job { timeline *tl; int n; } ticks_job;
static double ticks_ms;                   // (how long a frame's ticks take, lately)
static void ticks_fn(void *ud) {
    ticks_job *j = ud;
    Uint64 t0 = SDL_GetTicksNS();
    tl_ticks(j->tl, j->n);
    ticks_ms += ((double)(SDL_GetTicksNS() - t0) / 1e6 - ticks_ms) * 0.1;
}
static ticks_job BEGUN;
static void limits_read(world *w) {       // /config's `limits` (config/limits.json5): { seconds: 10 }: a system that takes longer is stopped (0: only by Esc; none said: 20 in an editor with no window)
    int k = w ? world_kind(w, "limits", false) : -1;
    const value *v = k >= 0 ? world_get_value(w, world_at(w, "/config"), k) : NULL, *s = v ? value_get(v, "seconds") : NULL;
    STAGE.most = s && s->kind == V_NUM ? (Uint64)SDL_clamp(s->n, 0, 3600) : STAGE.alone ? 20 : 0;
}
static void ticks_run(timeline *tl, int n) { ticks_job j = { tl, n }; if (n > 0 && tl) stage_run(ticks_fn, &j); }
static void stage_begins(void *ud) { (void)ud; code_thread_begin(); }
static void stage_ends(void *ud) { (void)ud; code_thread_end(); }

static const char USAGE[] =
    "Usage:  replay [folder] [options]\n"
    "  A model's file (.glb, .gltf, .fbx, .obj, .vox) opens the model viewer; a picture or another file in no world opens it\n"
    "  alone (its plugin); a folder that isn't a world shows it in the Assets panel. An executable renamed after a\n"
    "  world beside it (asteroids.exe and asteroids/; elsewhere asteroids and asteroids.world/) plays that world,\n"
    "  with no editor: what --export makes.\n"
    "\n"
    "  folder            a world folder to open (a node a folder, a component a <name>.json5 file);\n"
    "                    default: games/Pong beside the executable (or in the current folder)\n"
    "                    a folder or file inside a world opens that world, showing it (assets/...: the Assets panel)\n"
    "  --standalone      just the game, playing, filling the window (no editor; closing the window quits)\n"
    "  --play            the editor, playing (F5 stops)\n"
    "  --host [port]     hosted for others: they join as players 2 to 4 (its status bar and the Log say where)\n"
    "  --join [address]  joined: 192.168.1.20, 192.168.1.20:21345, name:21345; none: whoever hosts it on this network\n"
    "  --mcp             an assistant's server (MCP, on its input and output): it drives the running editor, once that's let\n"
    "                    (Help > Let an assistant drive it, or --assistant)\n"
    "  --hidden          an editor with no window for an assistant (its open tool, headless: true, starts it)\n"
    "  --mcpb file       writes replay.mcpb: the extension that adds the above to Claude's desktop app (opened or dragged there)\n"
    "  --watch [address] the same as --join, to look on: not a player, its keys do nothing\n"
    "  --open            (with --host) the home router asked to open the port: joined from the internet, the Log says where\n"
    "  --via room@host   (with --host) joined from anywhere as room@host: host runs an introducer. --via @host: the room is this computer's id\n"
    "  --introducer [port]  finds each other for games behind home routers (no window; on a computer both can reach)\n"
    "  --style           the editor with its Style screen open\n"
    "  --select path     the editor with that node selected (\"/objects/ball\")\n"
    "  --stopped         the editor opens worlds stopped (by default a game opened starts playing)\n"
    "  --thumbnail dir   that game's picture taken (played 3 s unseen) into replay.ini, then exit\n"
    "  --shot f.png      save what the window shows after --frames N frames (default 30), then exit\n"
    "  --frames N        frames to run, then exit (0: until closed)\n"
    "  --view f.obj      the model viewer (games/Viewer) with f.obj (or .glb, .gltf, .fbx, .vox) in place of its model, centred, scaled to fit\n"
    "                    (a model's file given as the folder does the same: replay ship.glb)\n"
    "  --resave folder   load a world folder and write every component back in canonical JSON5, then exit\n"
    "  --headless        no window: play the world for --ticks N (default 600), print its hash, exit. With it:\n"
    "    --key k@T[-U]   key k down before tick T, up before tick U (default T+1): --key w@10-40 --key space@300\n"
    "    --record f      save the run as a replay file (the keys, the tick count, the hash)\n"
    "    --replay f      run a replay file and compare the hashes: exit code 0 the same, 1 not (CI)\n"
    "  --video f.mp4     with --replay f: that play again as a video, its sound too (made unseen, as fast as it can). With it:\n"
    "    --size WxH      its size (default: the game's window's shape, 720 lines)\n"
    "    --fps 30        half the pictures (default 60)\n"
    "    --from S --to S only those seconds of it\n"
    "  --test            the tests (the world, systems, time, games, 3D, plugins, tile maps, rendering against the\n"
    "                    pictures in editor/tests/): a line each, then a summary; exit code 0: all passed\n"
    "  --plugins         compile every plugin (plugins/<name>/plugin.c2) and say how each went; exit code 1: one failed\n"
    "  --golden          with --test: write the pictures in editor/tests/ again from this GPU\n"
    "  --verbose         with --test: the engine's log too (else only its warnings and errors)\n"
    "  --debug           SDL_GPU's validation layers\n"
    "  --threads N       compile a world's systems N at once at most (0: one a CPU; default 1: one at a time,\n"
    "                    until C² keeps a crash's call stack for code compiled on another thread)\n"
    "  --export dir      a world packed to run on its own: dir/<world>(.exe), dir/<world>/ (.world/), the\n"
    "                    engine's C² modules and the libraries beside it; the copy runs the game, no editor\n"
    "  --help            this\n"
    "\n";

// ---- --export: a world packed to run on its own ------------------------------------------------------------------
typedef struct copying { const char *from, *to; int files; long long bytes; bool ok; bool world; } copying;
static SDL_EnumerationResult SDLCALL copy_entry(void *user, const char *dir, const char *name) {
    copying *c = user;
    if (name[0] == '.') return SDL_ENUM_CONTINUE;   // (.trash, .git...: not the game's)
    size_t l = strlen(name);
    if (c->world && l > 13 && !strcmp(name + l - 13, ".replay.json5")) return SDL_ENUM_CONTINUE;
    char src[1400], dst[1400];
    SDL_snprintf(src, sizeof src, "%s%s", dir, name);
    const char *rel = src + strlen(c->from);
    SDL_snprintf(dst, sizeof dst, "%s%s", c->to, rel);
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(src, &info)) return SDL_ENUM_CONTINUE;
    if (info.type == SDL_PATHTYPE_DIRECTORY) {
        SDL_CreateDirectory(dst);
        char sub[1400];
        SDL_snprintf(sub, sizeof sub, "%s/", src);
        SDL_EnumerateDirectory(sub, copy_entry, c);
    } else if (SDL_CopyFile(src, dst)) { c->files++; c->bytes += (long long)info.size; }
    else { SDL_Log("export: %s: %s", src, SDL_GetError()); c->ok = false; }
    return SDL_ENUM_CONTINUE;
}
static bool replay__copy_tree(const char *from, const char *to, bool world, int *files, long long *bytes) {   // (from, to: ending in /)
    copying c = { from, to, 0, 0, true, world };
    SDL_CreateDirectory(to);
    if (!SDL_EnumerateDirectory(from, copy_entry, &c)) { SDL_Log("export: %s: %s", from, SDL_GetError()); return false; }
    *files += c.files; *bytes += c.bytes;
    return c.ok;
}
static const char *exe_name(const char *argv0, char *buf, size_t cap) {   // (this executable's file name)
    const char *slash = strrchr(argv0, '/'), *bs = strrchr(argv0, '\\');
    if (bs > slash) slash = bs;
    SDL_strlcpy(buf, slash ? slash + 1 : argv0, cap);
#ifdef _WIN32
    size_t l = strlen(buf);
    if (l < 4 || SDL_strcasecmp(buf + l - 4, ".exe")) SDL_strlcat(buf, ".exe", cap);
#endif
    return buf;
}
static const char *replay_argv0 = "replay";   // (main's argv[0]: the editor's World > Export copies this executable)
static char replay_export_msg[600];     // (how the last export went: the editor's toast)
static int export_world(const char *argv0, const char *world_dir, const char *out) {
    char w[1024], dst[1400], src[1400], exe[256];
    SDL_strlcpy(w, world_dir, sizeof w);
    for (char *c = w; *c; c++) if (*c == '\\') *c = '/';
    size_t l = strlen(w);
    while (l > 1 && w[l - 1] == '/') w[--l] = 0;
    if (!is_world(w)) { fprintf(stderr, "export: %s: not a world (no config/ or systems/)\n", w); return 2; }
    const char *slash = strrchr(w, '/'), *name = slash ? slash + 1 : w;
    const char *base = SDL_GetBasePath();
    int files = 0;
    long long bytes = 0;
    bool ok = SDL_CreateDirectory(out);
    exe_name(argv0, exe, sizeof exe);
    const char *dot = strrchr(exe, '.');
    SDL_snprintf(src, sizeof src, "%s%s", base ? base : "", exe);   // the executable, renamed after the world
    SDL_snprintf(dst, sizeof dst, "%s/%s%s", out, name, dot && !SDL_strcasecmp(dot, ".exe") ? ".exe" : "");
    SDL_PathInfo info;
    if (SDL_CopyFile(src, dst)) {
        files++;
        if (SDL_GetPathInfo(dst, &info)) bytes += (long long)info.size;
#ifndef _WIN32
        chmod(dst, 0755);                 // (SDL_CopyFile doesn't keep it runnable)
#endif
    } else { fprintf(stderr, "export: %s: %s\n", src, SDL_GetError()); ok = false; }
    char **libs = SDL_GlobDirectory(base ? base : ".", "*", 0, NULL);   // the libraries beside it (SDL3...), the icon
    for (int i = 0; libs && libs[i]; i++) {
        const char *f = libs[i];
        size_t fl = strlen(f);
        bool lib = (fl > 4 && !SDL_strcasecmp(f + fl - 4, ".dll")) || strstr(f, ".so") || (fl > 6 && !SDL_strcasecmp(f + fl - 6, ".dylib"));
        if (!lib) continue;
        SDL_snprintf(src, sizeof src, "%s%s", base ? base : "", f);
        SDL_snprintf(dst, sizeof dst, "%s/%s", out, f);
        if (SDL_GetPathInfo(src, &info) && info.type == SDL_PATHTYPE_FILE && SDL_CopyFile(src, dst)) { files++; bytes += (long long)info.size; }
    }
    SDL_free(libs);
    // its icon: <name>.png (the world's own icon.png, else replay.png: change it, it's the window's)
    SDL_snprintf(src, sizeof src, "%s/icon.png", w);
    if (!SDL_GetPathInfo(src, &info)) SDL_snprintf(src, sizeof src, "%sreplay.png", base ? base : "");
    SDL_snprintf(dst, sizeof dst, "%s/%s.png", out, name);
    if (SDL_CopyFile(src, dst)) { files++; if (SDL_GetPathInfo(dst, &info)) bytes += (long long)info.size; }
    const char *roots[3] = { base ? base : "", "../", "" };   // the engine's C² modules: where code.c finds them
    char root[1200] = "";                 // (its engine/ folder's parent: editor/ in the editor's tree)
    for (int i = 0; i < 6 && !root[0]; i++) {
        char probe[1400], at[1300];
        const char *in = i % 2 ? "" : "editor/";
        if (i / 2 == 1) SDL_snprintf(at, sizeof at, "%s../%s", base ? base : "", in);
        else SDL_snprintf(at, sizeof at, "%s%s", roots[i / 2], in);
        SDL_snprintf(probe, sizeof probe, "%sengine/c2/replay.c2", at);
        if (SDL_GetPathInfo(probe, &info)) { SDL_strlcpy(root, at, sizeof root); if (!root[0]) SDL_strlcpy(root, "./", sizeof root); }
    }
    if (!root[0]) { fprintf(stderr, "export: editor/engine/c2 not found (beside the executable, a folder up, or here)\n"); ok = false; }
    else {
        SDL_snprintf(src, sizeof src, "%sengine/c2/", root); SDL_snprintf(dst, sizeof dst, "%s/engine/c2/", out);
        SDL_CreateDirectory(dst);
        ok &= replay__copy_tree(src, dst, false, &files, &bytes);
        SDL_snprintf(src, sizeof src, "%sstrings.csv", root); SDL_snprintf(dst, sizeof dst, "%s/engine/strings.csv", out);   // (the Esc menu's words)
        if (SDL_CopyFile(src, dst)) { files++; if (SDL_GetPathInfo(dst, &info)) bytes += (long long)info.size; }
        SDL_snprintf(src, sizeof src, "%sengine/3rd/c2/runtime/", root); SDL_snprintf(dst, sizeof dst, "%s/engine/3rd/c2/runtime/", out);
        SDL_CreateDirectory(dst);
        ok &= replay__copy_tree(src, dst, false, &files, &bytes);
    }
    bool win_exe = dot && !SDL_strcasecmp(dot, ".exe");   // (the world: <name>/ beside <name>.exe; else <name>.world/)
    SDL_snprintf(src, sizeof src, "%s/", w); SDL_snprintf(dst, sizeof dst, "%s/%s%s/", out, name, win_exe ? "" : ".world");
    ok &= replay__copy_tree(src, dst, true, &files, &bytes);
    printf("export: %s -> %s: %d files, %lld KB%s; run %s/%s%s\n", w, out, files, bytes / 1024, ok ? "" : " (some failed: above)",
           out, name, dot && !SDL_strcasecmp(dot, ".exe") ? ".exe" : "");
    SDL_snprintf(replay_export_msg, sizeof replay_export_msg, "%s: %d files, %lld KB to %s%s", ok ? "Exported" : "Exported, some failed (the log says which)", files, bytes / 1024, out, ok ? "" : "");
    return ok ? 0 : 1;
}

// a 3D model's file (what the model viewer shows: replay2 ship.glb is replay2 --view ship.glb)
static bool is_model(const char *path) {
    const char *dot = strrchr(path, '.');
    SDL_PathInfo info;
    return dot && (!SDL_strcasecmp(dot, ".obj") || !SDL_strcasecmp(dot, ".glb") || !SDL_strcasecmp(dot, ".gltf") || !SDL_strcasecmp(dot, ".fbx") || !SDL_strcasecmp(dot, ".vox"))
        && SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_FILE;
}

// --view: the viewer's model, a file instead (its path made absolute), centred and scaled to fit 2 m
static void view_model(world *w, const char *file) {
    char path[1200], *abs = NULL;
    if (file[0] == '/' || file[0] == '\\' || (file[0] && file[1] == ':')) SDL_strlcpy(path, file, sizeof path);
    else { abs = SDL_GetCurrentDirectory(); SDL_snprintf(path, sizeof path, "%s%s", abs ? abs : "", file); }
    SDL_free(abs);
    mesh_data m;
    char err[160] = "", note[256];
    if (!mesh_file(path, &m, err, sizeof err, note, sizeof note)) { SDL_Log("view: %s: %s", path, err); return; }
    node_h n = world_at(w, "/objects/view/model");
    kinds k = components_kinds(w);
    const c_mesh *me = n.idx ? world_get(w, n, k.mesh) : NULL;
    const c_transform3d *t = n.idx ? world_get(w, n, k.transform3d) : NULL;
    if (me && t) {
        char name[1220];
        SDL_snprintf(name, sizeof name, "file:%s", path);
        uint32_t v = world_intern(w, name);
        world_set(w, n, k.mesh, 0, &v);
        const char *dot = strrchr(path, '.');
        if (dot && (!SDL_strcasecmp(dot, ".glb") || !SDL_strcasecmp(dot, ".gltf") || !SDL_strcasecmp(dot, ".fbx") || !SDL_strcasecmp(dot, ".vox"))) {
            static const uint8_t white[4] = { 255, 255, 255, 255 };   // (a glTF, FBX or .vox has its own colours: not tinted)
            world_set(w, n, k.mesh, 1, white);
        }
        float ext = 0;
        for (int i = 0; i < 3; i++) ext = SDL_max(ext, m.hi[i] - m.lo[i]);
        float s = ext > 0 ? 2 / ext : 1, p[3];
        for (int i = 0; i < 3; i++) p[i] = -(m.lo[i] + m.hi[i]) / 2 * s;
        for (int i = 0; i < 3; i++) world_set(w, n, k.transform3d, i, &p[i]);
        world_set(w, n, k.transform3d, 6, &s);
        world_commit(w, "view");
        SDL_Log("view: %s, %d triangles%s%s", path, m.ni / 3, *note ? ": " : "", note);
    } else SDL_Log("view: no /objects/view/model (mesh, transform3d) in this world");
    mesh_data_free(&m);
}

// a standalone game's window title: its config/window.json5 title (else its folder's name); a game on its own
// (renamed after its world) its executable's name. (The editor titles its window itself.)
static void title_window(SDL_Window *win, world *w) {
    if (game_alone) { SDL_SetWindowTitle(win, app_name); return; }
    char name[256] = "";
    int kw = w ? world_kind(w, "window", false) : -1;
    const value *cfg = kw >= 0 ? world_get_value(w, world_at(w, "/config"), kw) : NULL, *t = cfg ? value_get(cfg, "title") : NULL;
    if (t && t->kind == V_STR && *t->s) SDL_strlcpy(name, t->s, sizeof name);
    else if (w && *world_dir(w)) {        // (its folder's last part)
        char dir[1024];
        SDL_strlcpy(dir, world_dir(w), sizeof dir);
        size_t n = strlen(dir);
        while (n > 1 && (dir[n - 1] == '/' || dir[n - 1] == '\\')) dir[--n] = 0;
        const char *a = strrchr(dir, '/'), *b = strrchr(dir, '\\');
        SDL_strlcpy(name, (b > a ? b : a) ? (b > a ? b : a) + 1 : dir, sizeof name);
    }
    SDL_SetWindowTitle(win, *name ? name : "Replay\xc2\xb2");
}

// --video: a replay file played again, unseen, as fast as this computer draws it, into an .mp4: each tick a picture and the sound
// that goes with it, so a slow computer's is as smooth. Its progress on the standard output (the editor reads it)
typedef struct video_step { timeline *t; bool more; } video_step;
static void video_step_fn(void *ud) { video_step *s = ud; s->more = tl_replay_tick(s->t); }
static void window_size(world *w, int *vw, int *vh) {   // its window's (config/window.json5), else 1280 x 720
    node_h cfg = world_at(w, "/config");
    int kw = world_kind(w, "window", false);
    const value *win = cfg.idx && kw >= 0 ? world_get_value(w, cfg, kw) : NULL;
    const value *ww = win ? value_get(win, "w") : NULL, *wh = win ? value_get(win, "h") : NULL;
    *vw = 1280; *vh = 720;
    if (!ww || !wh || ww->kind != V_NUM || wh->kind != V_NUM || ww->n < 1 || wh->n < 1) return;
    *vh = 720; *vw = (int)lround(720 * ww->n / wh->n);   // (720 lines of its shape; a tall one: as wide as that)
    if (*vw < 720) { *vw = 720; *vh = (int)lround(720 * wh->n / ww->n); }
    *vw = SDL_clamp(*vw, 64, 3840) & ~1; *vh = SDL_clamp(*vh, 64, 2160) & ~1;
}
static int video_run(rd_backend *rd, world *w, code *c, timeline *tl, assets *pics, const char *replay, const char *out, int vw, int vh, int fps, double from, double to) {
    char err[512] = "";
    uint64_t want = 0;
    for (int i = 0; i < code_count(c); i++)
        if (code_at(c, i)->state != SYS_OK) { printf("video: system %s: %s\n", code_at(c, i)->name, code_at(c, i)->message); return 2; }
    if (!tl_replay_open(tl, replay, &want, err, sizeof err)) { printf("video: %s\n", err); return 2; }
    if (vw < 1) window_size(w, &vw, &vh);
    int every = fps == 30 ? 2 : 1;
    int64_t a = (int64_t)(from * 60 + 0.5), b = to > 0 ? SDL_min((int64_t)(to * 60 + 0.5), tl_last(tl)) : tl_last(tl);
    if (b <= a) { printf("video: nothing between %.2f and %.2f s\n", a / 60.0, b / 60.0); return 2; }
    video *v = video_open(out, vw, vh, 60 / every, 48000, err, sizeof err);
    uint8_t *px = malloc((size_t)vw * (size_t)vh * 4);
    if (!v || !px) { printf("video: %s\n", err); video_close(v); free(px); return 2; }
    audio_offline();
    video_step st = { tl, true };
    rd_target t = { 0 };
    float snd[1600];
    bool ok = true;
    int said = -1;
    for (int64_t k = 0; k < b && ok; k++) {
        code_quiet(c, k < a - 300);       // (before the part asked for: run through; its last 5 s heard, for the sounds under way)
        stage_run(video_step_fn, &st);
        if (!st.more) break;
        fx_clock = (uint64_t)(k + 1) * 50000000 / 3 + 1;
        audio_mix(snd, 800);
        SDL_PumpEvents();
        if (k < a) continue;
        video_sound(v, snd, 800);
        if (k % every == 0) {
            rd->frame_begin(rd);
            t = rd->target(rd, t, vw, vh);
            draw2d_view dv = { .assets = pics, .time = code_time(c) };
            draw2d(rd, t, w, &dv);
            ok = rd->read_pixels(rd, t, px) && video_picture(v, px);
            rd->present(rd, t);           // (unseen: it only waits for the GPU, which lets go of what each picture took; without it, some MB each)
        }
        int pct = (int)((k + 1 - a) * 100 / (b - a));
        if (pct != said) { said = pct; printf("video: %d%%\n", pct); fflush(stdout); }
    }
    fx_clock = 0;
    bool same = tl_now(tl) != tl_last(tl) || world_hash(w) == want;   // (the whole of it: as it was played?)
    double secs = video_seconds(v), mb = (double)video_bytes(v) / 1e6;
    ok = video_close(v) && ok;
    free(px);
    if (!ok) { printf("video: %s can't be written\n", out); return 2; }
    printf("video: %s: %dx%d, %.1f s, %.1f MB%s\n", out, vw, vh, secs, mb, same ? "" : " (it came out different from the play: edits not saved?)");
    return same ? 0 : 1;
}

// --headless: the world played with no window for some ticks, the keys from the command line (or a replay
// file's); its hash printed (and checked, for a replay)
typedef struct key_at { char key[32]; long long down, up; } key_at;
static int headless(const char *folder, long long ticks, const key_at *keys, int nkeys, const char *record, const char *replay) {
    code_let_save(false);                 // (the same run anywhere: nothing written for the next one to read)
    world *w = world_new();
    char err[512];
    if (!world_load(w, folder, err, sizeof err)) { printf("headless: %s: %s\n", folder, err); world_free(w); return 2; }
    code *c = code_new(w);
    for (int i = 0; i < code_count(c); i++)
        if (code_at(c, i)->state != SYS_OK) { printf("headless: system %s: %s\n", code_at(c, i)->name, code_at(c, i)->message); code_free(c); world_free(w); return 2; }
    timeline *t = tl_new(w, c);
    world_commit(w, "play");
    char hex[17], hex2[17];
    int r = 0;
    if (replay) {
        uint64_t want = 0, got = 0;
        if (!tl_replay(t, replay, &want, &got, err, sizeof err)) { printf("headless: %s\n", err); r = 2; }
        else {
            tl_hash_text(want, hex); tl_hash_text(got, hex2);
            printf("headless: %s: %lld ticks, hash %s, expected %s: %s\n", replay, (long long)tl_now(t), hex2, hex, want == got ? "the same" : "DIFFERENT");
            r = want == got ? 0 : 1;
        }
    } else {
        tl_begin(t);
        for (long long k = 0; k < ticks; k++) {
            for (int i = 0; i < nkeys; i++) {
                if (keys[i].down == k) tl_key(t, keys[i].key, true, 1);
                if (keys[i].up == k) tl_key(t, keys[i].key, false, 1);
            }
            tl_tick(t);
        }
        tl_hash_text(world_hash(w), hex);
        printf("headless: %s: %lld ticks, %d keys, hash %s\n", folder, (long long)tl_now(t), tl_inputs(t), hex);
        printf("headless: %d snapshots, %.1f KB\n", tl_snaps(t), tl_bytes(t) / 1024.0);
        if (record) {
            const char *slash = strrchr(folder, '/'), *bs = strrchr(folder, '\\');
            if (bs > slash) slash = bs;
            bool ok = tl_save(t, record, slash ? slash + 1 : folder);
            printf("headless: replay %s %s\n", record, ok ? "written" : "NOT written");
            if (!ok) r = 2;
        }
    }
    tl_free(t);
    code_free(c);
    world_free(w);
    return r;
}

static escmenu *ESC;                      // (a game on its own: what Esc opens)
static void replay__pad_key(const char *key, bool down, int player, void *tl) {   // (a pad: the menu's while it's open, else the game's)
    if (escmenu_key(ESC, key, down)) { if (!down && tl) tl_key(tl, key, false, player); return; }
    if (tl) tl_key(tl, key, down, player);
}

#ifdef _WIN32                             // (a release build: /SUBSYSTEM:WINDOWS, no console of its own)
__declspec(dllimport) int __stdcall AttachConsole(unsigned long pid);
__declspec(dllimport) void *__stdcall GetConsoleWindow(void);
#endif

// stopped at a breakpoint (code.h): the world mid-tick, inside a system. Frames are drawn as the main loop draws
// them, without its ticks and without compiling (the stopped code is running), until the editor says go on (or the
// window closes: then the tick finishes and the main loop ends).
static mcp_host MCP;                      // (mcp.h: what an assistant's tools work on)
static struct { rd_backend *rd; editor *ed; world **w; code **systems; assets **pics; rd_target *game, *ui; bool *running; SDL_Window *win; } STOP;

// in the background, a sleep a frame: unfocused, ten of the display's frames (1000 / (hz / 10) ms: about a tenth of its
// rate); minimized, half a second. Not for shots and recordings (their frames are the point).
static void background_wait(SDL_Window *win) {
    SDL_WindowFlags wf = SDL_GetWindowFlags(win);
    if (wf & SDL_WINDOW_MINIMIZED) SDL_Delay(500);
    else if (!(wf & SDL_WINDOW_INPUT_FOCUS)) {
        const SDL_DisplayMode *dm = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(win));
        float hz = dm && dm->refresh_rate > 0 ? dm->refresh_rate : 60;
        SDL_Delay((Uint32)(1000.0f / (hz / 10)));
    }
}

// a frame's time: whole frames of the display's, where it's near that (the clock says 15 ms, then 18: on the screen both are
// one): else a tick is done twice in one frame and not at all in the next, and what moves stutters. A display at about 60
// is taken as the game's 60
static float display_hz(SDL_Window *win) {
    static float hz;
    static int n;
    if (n++ % 120 == 0) {
        const SDL_DisplayMode *dm = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(win));
        float was = hz;
        hz = dm && dm->refresh_rate > 0 ? dm->refresh_rate : 60;
        if (was != hz) SDL_Log("display: %g Hz", hz);
        if (SDL_fabsf(hz - 60) < 1) hz = 60;
    }
    return hz;
}
static float frame_time(float dt, float hz) {
    float f = dt * hz, k = SDL_roundf(f);
    return k >= 1 && k <= 4 && SDL_fabsf(f - k) < 0.3f ? k / hz : dt;
}

static void stopped_loop(void *ud) {
    (void)ud;
    Uint64 last = SDL_GetPerformanceCounter();
    while (*STOP.running && code_break_waiting(*STOP.systems)) {
        background_wait(STOP.win);
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) *STOP.running &= editor_event(STOP.ed, &ev);
        Uint64 now = SDL_GetPerformanceCounter();
        float dt = (float)(now - last) / (float)SDL_GetPerformanceFrequency();
        last = now;
        audio_update();
        STOP.rd->frame_begin(STOP.rd);
        int gw, gh;
        editor_frame(STOP.ed, dt, *STOP.game, &gw, &gh);
        *STOP.game = STOP.rd->target(STOP.rd, *STOP.game, gw, gh);
        draw2d_view dv = editor_view(STOP.ed);
        dv.assets = *STOP.pics;
        draw2d(STOP.rd, *STOP.game, *STOP.w, &dv);
        int uw, uh;
        SDL_GetWindowSizeInPixels(STOP.win, &uw, &uh);
        *STOP.ui = STOP.rd->target(STOP.rd, *STOP.ui, uw, uh);
        editor_shell_draw(STOP.ed, *STOP.ui);
        mcp_poll(&MCP, true);
        STOP.rd->present(STOP.rd, *STOP.ui);
    }
    if (!*STOP.running) code_break_go(*STOP.systems, 1);   // (closing: the tick finishes)
}

int main(int argc, char **argv) {
    SDL_SetMemoryFunctions(malloc, calloc, realloc, free);   // (first: SDL's memory and ours are one heap everywhere. With MinGW they were two,
                                          // and something of one given back to the other spoiled it: c2_thread_end_again)
    replay_argv0 = argc > 0 ? argv[0] : "replay";
#ifdef _WIN32
    if (!GetConsoleWindow() && AttachConsole((unsigned long)-1)) {   // (started from a console: it prints there)
        freopen("CONOUT$", "w", stdout);
        freopen("CONOUT$", "w", stderr);
    }
#endif
    bool standalone = false, test = false, verbose = false, debug = false, style = false, play = false, head = false;
    bool assistant = false, hidden = false;   // (hidden: an assistant's own, with no window, no sound, the user's settings and saves left alone)
    int net_how = 0;                      // (--host 1, --join 2, --watch 3)
    const char *net_at = NULL, *net_room = NULL;
    bool net_open = false;
    const char *video_to = NULL;          // (--video f.mp4, with --replay: that play as a video, then out)
    int video_w = 0, video_h = 0, video_fps = 60, video_rc = 0;
    double video_from = 0, video_end = 0;
    const char *thumb_cli = NULL;         // (--thumbnail <game>: its picture taken unseen, then out)
    const char *shot = NULL, *folder = NULL, *resave = NULL, *select = NULL, *record = NULL, *replay = NULL, *view = NULL, *export_to = NULL;
    int frames = 0, nkeys = 0;
    long long ticks = 600;
    static key_at keys[256];
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--golden")) golden = true;
        else if (!strcmp(argv[i], "--verbose")) verbose = true;
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h") || !strcmp(argv[i], "/?")) { fputs(USAGE, stdout); return 0; }
        else if (!strcmp(argv[i], "--export") && i + 1 < argc) export_to = argv[++i];
        else if (!strcmp(argv[i], "--standalone")) standalone = true;
        else if (!strcmp(argv[i], "--test")) { test = true; editor_autoplay_on = false; editor_thumbs_on = false; }
        else if (!strcmp(argv[i], "--stopped")) editor_autoplay_on = false;
        else if (!strcmp(argv[i], "--plugins")) {   // the plugins compiled, each one's result: for whoever writes one
            plugins *ps = plugins_new();
            int bad = 0;
            for (int p = 0; p < plugins_count(ps); p++) {
                const plugin_info *pi = plugins_at(ps, p);
                printf("%-12s %s (%.0f ms) opens: %s%s%s\n", pi->name, pi->state == PLUG_OK ? "ok" : "FAILED", pi->compile_ms,
                       pi->files[0] ? pi->files : "-", pi->state == PLUG_OK ? "" : "\n", pi->state == PLUG_OK ? "" : pi->message);
                bad += pi->state != PLUG_OK;
            }
            if (!plugins_count(ps)) printf("no plugins/ folder (beside the executable, a folder up, or here)\n");
            plugins_free(ps);
            return bad ? 1 : 0;
        }
        else if (!strcmp(argv[i], "--debug")) debug = true;
        else if (!strcmp(argv[i], "--style")) style = true;
        else if (!strcmp(argv[i], "--play")) play = true;
        else if (!strcmp(argv[i], "--host")) { net_how = 1; if (i + 1 < argc && SDL_isdigit((unsigned char)argv[i + 1][0]) && !strchr(argv[i + 1], '/')) net_at = argv[++i]; }
        else if (!strcmp(argv[i], "--join") || !strcmp(argv[i], "--watch")) { net_how = argv[i][2] == 'j' ? 2 : 3; if (i + 1 < argc && argv[i + 1][0] != '-' && (SDL_isdigit((unsigned char)argv[i + 1][0]) || strchr(argv[i + 1], ':') || strchr(argv[i + 1], '@'))) net_at = argv[++i]; }
        else if (!strcmp(argv[i], "--mcp")) return mcp_bridge(argv[0]);
        else if (!strcmp(argv[i], "--mcpb") && i + 1 < argc) { bool ok = mcp_extension(argv[i + 1]); printf("%s: %s\n", argv[i + 1], ok ? "written" : SDL_GetError()); return !ok; }
        else if (!strcmp(argv[i], "--assistant")) assistant = true;
        else if (!strcmp(argv[i], "--hidden")) { assistant = hidden = true; ini_kept = true; code_let_save(false); mcp_headless(); SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy"); }
        else if (!strcmp(argv[i], "--open")) net_open = true;
        else if (!strcmp(argv[i], "--via") && i + 1 < argc) { net_room = argv[++i]; if (!net_how) net_how = 1; }
        else if (!strcmp(argv[i], "--introducer")) {
            netintro *in = net_introducer(i + 1 < argc ? atoi(argv[i + 1]) : 0);
            char at[64];
            if (!in) { fprintf(stderr, "replay2: the port can't be opened\n"); return 1; }
            net_introducer_at(in, at, sizeof at);
            printf("introducer at %s (UDP: that port and the next 9; its relays use others): hosts: --host --via room@this, players: --join room@this\n", at);
            fflush(stdout);
            for (;;) { net_introducer_poll(in); SDL_Delay(2); }
        }
        else if (!strcmp(argv[i], "--headless")) head = true;
        else if (!strcmp(argv[i], "--ticks") && i + 1 < argc) ticks = atoll(argv[++i]);
        else if (!strcmp(argv[i], "--threads") && i + 1 < argc) code_threads(atoi(argv[++i]));
        else if (!strcmp(argv[i], "--record") && i + 1 < argc) record = argv[++i];
        else if (!strcmp(argv[i], "--replay") && i + 1 < argc) replay = argv[++i];
        else if (!strcmp(argv[i], "--video") && i + 1 < argc) { video_to = argv[++i]; standalone = hidden = true; ini_kept = true; code_let_save(false); editor_thumbs_on = false; }
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) { if (SDL_sscanf(argv[++i], "%dx%d", &video_w, &video_h) != 2) { fprintf(stderr, "replay2: --size 1280x720 expected\n"); return 2; } video_w &= ~1; video_h &= ~1; }
        else if (!strcmp(argv[i], "--fps") && i + 1 < argc) video_fps = SDL_atoi(argv[++i]) == 30 ? 30 : 60;
        else if (!strcmp(argv[i], "--from") && i + 1 < argc) video_from = SDL_atof(argv[++i]);
        else if (!strcmp(argv[i], "--to") && i + 1 < argc) video_end = SDL_atof(argv[++i]);
        else if (!strcmp(argv[i], "--key") && i + 1 < argc && nkeys < 256) {
            const char *spec = argv[++i], *at = strrchr(spec, '@');
            key_at *k = &keys[nkeys];
            if (!at || at == spec) { fprintf(stderr, "replay2: --key %s: key@tick or key@tick-tick expected\n", spec); return 2; }
            SDL_snprintf(k->key, sizeof k->key, "%.*s", (int)(at - spec), spec);
            char *end;
            k->down = strtoll(at + 1, &end, 10);
            k->up = *end == '-' ? strtoll(end + 1, NULL, 10) : k->down + 1;
            nkeys++;
        }
        else if (!strcmp(argv[i], "--shot") && i + 1 < argc) { shot = argv[++i]; if (!frames) frames = 30; if (!getenv("REPLAY_THUMBS")) editor_thumbs_on = false; }
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--thumbnail") && i + 1 < argc) { thumb_cli = argv[++i]; if (!frames) frames = 2; }
        else if (!strcmp(argv[i], "--resave") && i + 1 < argc) resave = argv[++i];
        else if (!strcmp(argv[i], "--view") && i + 1 < argc) view = argv[++i];
        else if (!strcmp(argv[i], "--select") && i + 1 < argc) select = argv[++i];
        else if (argv[i][0] != '-' && !folder) folder = argv[i];
        else { fprintf(stderr, "replay2: unknown option %s (replay2 --help)\n", argv[i]); return 2; }
    }
    SDL_SetAppMetadata("Replay2", "0.1.0", "com.r-lyeh.replay2");
    if (folder && !view && is_model(folder)) { view = folder; folder = NULL; }   // (a model: the model viewer, as --view)
    {                                     // the executable's name ("asteroids"): its icon (asteroids.png), a game's title
        char exe[256];
        exe_name(argv[0], exe, sizeof exe);
        SDL_strlcpy(app_name, exe, sizeof app_name);
        char *dot = strrchr(app_name, '.');
        if (dot) *dot = 0;
    }
    if (!folder && !view && !test && !head && !resave && !export_to) {   // renamed after a world beside it: that game, playing
        char stem[256], probe[1400];
        SDL_strlcpy(stem, app_name, sizeof stem);
        const char *base = SDL_GetBasePath();
        SDL_snprintf(probe, sizeof probe, "%s%s", base ? base : "", stem);
        if (!is_world(probe)) SDL_snprintf(probe, sizeof probe, "%s%s.world", base ? base : "", stem);   // (no .exe: <name>.world/)
        if (SDL_strcasecmp(stem, "replay2") && SDL_strcasecmp(stem, "replay") && is_world(probe)) {
            static char game[1400];
            SDL_strlcpy(game, probe, sizeof game);
            folder = game; standalone = true; game_alone = true;
        }
    }
    if (export_to) {
        char wh[1024];
        return export_world(argv[0], folder ? folder : default_world(wh, sizeof wh), export_to);
    }
    char where[1024];
    bool no_world = !folder && !view;     // (the editor, no world given: the games/ folder in the Assets panel)
    char home[1024];                      // (games/: World > Close world)
    {
        char d[1024], db[1024], di[1024];
        SDL_strlcpy(home, find_world(default_world(d, sizeof d), db, sizeof db, di, sizeof di), sizeof home);
        for (char *c = home; *c; c++) if (*c == '\\') *c = '/';
        size_t n = strlen(home);
        while (n > 1 && home[n - 1] == '/') home[--n] = 0;
        char *sl = strrchr(home, '/');
        if (sl) *sl = 0; else SDL_strlcpy(home, "games", sizeof home);
    }
    if (!folder) folder = view ? default_world_named("Viewer", where, sizeof where) : default_world(where, sizeof where);
    char world_at[1024], inside[1024];    // (a folder or file in a world: that world, and that place shown)
    folder = find_world(folder, world_at, sizeof world_at, inside, sizeof inside);
    if (resave) {                          // no window needed
        world *w = world_new();
        char err[512];
        bool ok = world_load(w, resave, err, sizeof err);
        int n = world_save(w, resave, true);
        printf("resave: %s: %d files written%s%s\n", resave, n, ok ? "" : "; loading: ", ok ? "" : err);
        world_free(w);
        return ok && n >= 0 ? 0 : 1;
    }
    if (video_to && !replay) { fprintf(stderr, "replay2: --video wants --replay <file>: the play it shows (--record writes one; in the editor: Play > Save a video)\n"); return 2; }
    if (head) return headless(folder, ticks, keys, nkeys, record, replay);
    if (test) {
        if (!verbose) SDL_SetLogPriorities(SDL_LOG_PRIORITY_WARN);   // (the tests print their own lines; the engine's chatter: off)
        tests_init(verbose);
        code_threaded();
        stage_start(NULL, NULL);          // (as in the editor: ticks on the game's thread)
        stage_run(stage_begins, NULL);
        int r = tests_world(folder);
        r |= tests_code(folder);
        r |= tests_time(folder);
        r |= tests_games(folder);
        r |= tests_3d(folder);
        r |= tests_gizmo3d();
        r |= tests_plugins(folder);
        r |= tests_browser();
        r |= tests_atlas();
        r |= tests_tilemap(folder);
        r |= tests_hop(folder);
        r |= tests_snake(folder);
        r |= tests_anim(folder);
        r |= tests_ui2d();
        r |= tests_ux();
        r |= tests_ux_code();
        r |= tests_ux_md();
        r |= tests_ui2d_graph();
        r |= tests_codegraph(folder);
        r |= tests_breakpoints(folder);
        r |= tests_threads(folder);
        r |= tests_net(folder);
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) { tests_start("rendering"); r |= tests_end(false, "SDL_Init: %s", SDL_GetError()); }
        else r |= test_render(debug);
        tests_done();
        stage_run(stage_ends, NULL);
        stage_stop();
        SDL_Quit();
        r |= tests_summary();
        return r ? 1 : 0;
    }
    Uint64 t0 = SDL_GetTicksNS();         // (startup: how long each part takes, logged)
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) { fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); return 1; }

    SDL_Window *win = SDL_CreateWindow(game_alone ? app_name : "Replay\xc2\xb2", 1280, 800, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
    if (!win) { fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError()); return 1; }

    rd_backend rd = rd_sdl();
    rd_desc desc = { .window = win, .vsync = !shot, .debug = debug };
    if (!rd.init(&rd, &desc)) {           // (no GPU driver SDL_GPU can use: say so, rather than a black window)
        char msg[1024];
        SDL_snprintf(msg, sizeof msg, "%s\n\nReplay\xc2\xb2 draws with SDL_GPU (Vulkan, Metal or D3D12). Update the graphics "
                     "driver, or install a software Vulkan driver (lavapipe or SwiftShader).", rd_error());
        SDL_Log("%s", msg);
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Replay\xc2\xb2: no GPU", msg, win);
        return 1;
    }
    if (!shot && !video_to) audio_init();             // (sounds: the editor's and the game's; a shot is silent)
    set_icon(win, app_name);             // before the window shows: it opens with its icon
    if (!hidden) SDL_ShowWindow(win);

    Uint64 t_gpu = SDL_GetTicksNS();
    code_threaded();
    STAGE.win = win;
    STAGE.alone = hidden;
    stage_start(stage_waits, NULL);       // (the game's thread; none: its ticks run here)
    stage_run(stage_begins, NULL);
    if (!shot && !video_to) watch_start();             // (files saved while it runs, seen by a thread)
    editor *ed = standalone ? NULL : editor_create(&rd, win);
    if (!standalone && !ed) { SDL_Log("editor_create failed"); return 1; }
    SDL_Log("Replay\xc2\xb2 M7: rd_%s%s", rd.name, standalone ? ", standalone" : "");
    world *w = world_new();
    char err[512], loose_dir[1024] = "", loose_file[1024] = "";
    SDL_PathInfo pinfo;                   // a file in no world: an empty world, the file's folder shown, it opened
    bool plain_dir = !inside[0] && SDL_GetPathInfo(folder, &pinfo) && pinfo.type == SDL_PATHTYPE_DIRECTORY && !is_world(folder);
    if (ed && (no_world || plain_dir) && !play && !shot && !style) {   // no world (or a folder that isn't one, games/): shown, its worlds to open
        SDL_strlcpy(loose_dir, folder, sizeof loose_dir);
        for (char *c = loose_dir; *c; c++) if (*c == '\\') *c = '/';
        size_t n = strlen(loose_dir);
        while (n > 1 && loose_dir[n - 1] == '/') loose_dir[--n] = 0;
        if (no_world) SDL_strlcpy(loose_dir, home, sizeof loose_dir);   // (the default: games/ itself, not pong in it)
        world_set_dir(w, loose_dir);
        SDL_strlcpy(loose_file, loose_dir, sizeof loose_file);   // (a folder: shown, nothing opened)
        SDL_Log("folder: %s (not a world: double-click one in the Assets panel, or World > Open)", loose_dir);
    } else if (ed && !inside[0] && SDL_GetPathInfo(folder, &pinfo) && pinfo.type == SDL_PATHTYPE_FILE) {
        SDL_strlcpy(loose_file, folder, sizeof loose_file);
        for (char *c = loose_file; *c; c++) if (*c == '\\') *c = '/';
        SDL_strlcpy(loose_dir, loose_file, sizeof loose_dir);
        char *sl = strrchr(loose_dir, '/');
        if (sl) *sl = 0; else SDL_strlcpy(loose_dir, ".", sizeof loose_dir);
        world_set_dir(w, loose_dir);
        SDL_Log("file: %s (in no world: its folder shown)", loose_file);
    } else if (world_load(w, folder, err, sizeof err)) SDL_Log("world: %s, %d nodes", folder, world_node_count(w));
    else SDL_Log("world: %s: %s", folder, err);
    if (view) view_model(w, view);
    if (!ed) title_window(win, w);
    Uint64 t_world = SDL_GetTicksNS();
    code *systems = ed ? code_new_lazy(w) : code_new(w);   // systems/<name>/system.c2 (the editor's: compiled when needed)
    Uint64 t_code = SDL_GetTicksNS();
    timeline *tl = tl_new(w, systems);    // their ticks, snapshots and keys
    assets *pics = assets_new(&rd, world_dir(w));   // its pictures (assets/), as rd images
    if (ed) {
        if (loose_file[0]) { editor_open_file(ed, loose_dir, loose_file); code_resting(systems); assets_resting(pics); }
        editor_set_world(ed, w);
        editor_set_timeline(ed, tl);
        editor_set_assets(ed, pics);
        if (style) editor_style(ed);
        if (select) editor_select(ed, select);
        if (inside[0]) {                  // where the path pointed: in assets/, the browser there; else its node
            SDL_Log("world: %s (from %s)", folder, inside);
            if (!strncmp(inside, "assets/", 7) || !strcmp(inside, "assets")) editor_browse(ed, inside[6] ? inside + 7 : "");
            else {
                char node[1100];
                SDL_snprintf(node, sizeof node, "/%s", inside);
                char *dot = strrchr(node, '.'), *slash = strrchr(node, '/');
                if (dot && slash && dot > slash) {   // (a component's file: its node)
                    if (slash == node) node[1] = 0; else *slash = 0;
                }
                editor_select(ed, node);
            }
        }
        if (play) editor_play(ed, PLAY_RUNNING);
    } else { world_commit(w, "play"); tl_begin(tl); code_settings(systems); }
    if (net_how && ed) { if ((net_how == 3 ? editor_watch(ed, net_at) : editor_net(ed, net_how == 1, net_at)) && net_room && net_how == 1 && !net_via(tl_net(tl), net_room, err, sizeof err)) SDL_Log("net: %s", err); }
    else if (net_how) {
        const char *d = world_dir(w), *a1 = strrchr(d, '/'), *a2 = strrchr(d, '\\');
        if (a2 > a1) a1 = a2;
        net *n = net_how == 1 ? net_host(w, systems, a1 ? a1 + 1 : d, net_at ? SDL_atoi(net_at) : 0, err, sizeof err) : (net_how == 3 ? net_watch : net_join)(w, systems, a1 ? a1 + 1 : d, net_at, err, sizeof err);
        if (n && net_room && net_how == 1 && !net_via(n, net_room, err, sizeof err)) SDL_Log("net: %s", err);
        if (n) tl_set_net(tl, n); else SDL_Log("net: %s", err);
    }
    if (net_open && tl_net(tl)) net_open_port(tl_net(tl));
    if (!ed && escmenu_wanted(w, systems)) {
        char sp[1100];
        const char *base = SDL_GetBasePath(), *in[3] = { "editor/strings.csv", "engine/strings.csv", "" };   // (beside the program; an exported game's)
        for (int i = 0; i < 2; i++) { SDL_snprintf(sp, sizeof sp, "%s%s", base ? base : "", in[i]); if (strings_load(sp)) break; }
        strings_set_lang("");             // (the system's language)
        ESC = escmenu_new(systems, tl_net(tl) != NULL);
        if (escmenu_full(ESC) && !hidden && !shot) SDL_SetWindowFullscreen(win, true);
    }
    const double TICK = TL_DT;            // the game's step: fixed, so every run (and machine) plays the same
    double behind = 0;

    rd_target game = { 0 }, ui = { 0 }, thumb_t = { 0 };
    Uint64 last = SDL_GetPerformanceCounter();
    bool running = true;
    if (ed) {                             // (breakpoints: stopped, frames go on from here)
        STOP.rd = &rd; STOP.ed = ed; STOP.w = &w; STOP.systems = &systems; STOP.pics = &pics; STOP.game = &game; STOP.ui = &ui; STOP.running = &running; STOP.win = win;
        code_break_loop(systems, stopped_loop, NULL);
        MCP = (mcp_host){ ed, &w, &systems, &tl, &rd, &game, &ui, ticks_run };
        mcp_here();
        if (assistant) mcp_start();
    }
    // where a slow frame's time went (over 200 ms, while focused), in the Log: one line a second at most
    enum { PH_EVENTS, PH_OPEN, PH_POLL, PH_TICKS, PH_EDITOR, PH_DRAW, PH_THUMBS, PH_SHELL, PH_PRESENT, PHASES };
    static const char *const phase_names[PHASES] = { "events", "opening the world", "files and compiles", "ticks", "editor", "game drawn", "thumbnails", "panels drawn", "present" };
    Uint64 slow_said = 0, ours = 0;       // (ours: the CPU's time the last frame took; the rest of a slow one: waiting, other programs)
    int slow_more = 0;
    int due = 0;                          // (ticks to begin at this frame's end)
    if (video_to) { video_rc = video_run(&rd, w, systems, tl, pics, replay, video_to, video_w, video_h, video_fps, video_from, video_end); running = false; }
    for (int frame = 1; running; frame++) {
        if (stage_going()) {              // (the last frame's ticks, begun as it was put on screen)
            STAGE.rd = &rd;
            stage_join();
            STAGE.rd = NULL;
            stage_waited();
        }
        if (hidden) {                     // (nobody's screen paces it: 60 a second; ten while nothing goes on)
            static Uint64 next;
            Uint64 t = SDL_GetTicksNS(), step = ed && editor_play_state(ed) != PLAY_RUNNING && !mcp_busy() ? 100 * SDL_NS_PER_MS : 16666667;
            if (next > t && next - t < SDL_NS_PER_SECOND) SDL_DelayNS(next - t);
            next = SDL_max(next, t) + step;
            if (mcp_done()) break;
        } else if (!shot && !record && !tl_net(tl) && !mcp_busy()) background_wait(win);   // (online: the others wait for nobody)
        Uint64 ph[PHASES] = { 0 }, ph_t = SDL_GetTicksNS(), ph_0 = ph_t;
        int ph_ticks = 0;
        Uint64 cpu_0 = stage_cpu();
        #define PHASE(k) do { Uint64 t_ = SDL_GetTicksNS(); ph[k] += t_ - ph_t; ph_t = t_; } while (0)
        SDL_Event ev;
        static SDL_Event kept;            // (the editor: one press or release of the mouse a frame, the rest wait for the next: in a slow
        static bool has_kept;             //  frame a whole double-click can come at once, and its panels see the buttons a frame at a time)
        int presses = 0;
        while (has_kept || SDL_PollEvent(&ev)) {
            if (has_kept) { ev = kept; has_kept = false; }
            if (ed && (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev.type == SDL_EVENT_MOUSE_BUTTON_UP) && presses++) { kept = ev; has_kept = true; break; }
            if (ev.type == SDL_EVENT_WINDOW_FOCUS_GAINED) watch_look();
            if (ed) running &= editor_event(ed, &ev);
            else if (ev.type == SDL_EVENT_QUIT) running = false;
            else if (pads_event(&ev, replay__pad_key, tl)) {}
            else if ((ev.type == SDL_EVENT_KEY_DOWN || ev.type == SDL_EVENT_KEY_UP) && !ev.key.repeat) {   // the game's
                char name[64];
                SDL_strlcpy(name, SDL_GetKeyName(ev.key.key), sizeof name);
                for (char *c = name; *c; c++) *c = (char)SDL_tolower((unsigned char)*c);
                bool down = ev.type == SDL_EVENT_KEY_DOWN;
                if (down && (ev.key.key == SDLK_RETURN || ev.key.key == SDLK_KP_ENTER) && (ev.key.mod & SDL_KMOD_ALT)) SDL_SetWindowFullscreen(win, !(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN));
                else if (*name && (!escmenu_key(ESC, name, down) || !down)) tl_key(tl, name, down, 1);   // (let go: the game's too, it may have been held as the menu opened)
            }
            else if (escmenu_is_open(ESC) && (ev.type == SDL_EVENT_MOUSE_MOTION || ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev.type == SDL_EVENT_MOUSE_BUTTON_UP)) {
                int pw, ph, ww, wh;
                bool motion = ev.type == SDL_EVENT_MOUSE_MOTION, left = !motion && ev.button.button == SDL_BUTTON_LEFT, down = ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
                SDL_GetWindowSizeInPixels(win, &pw, &ph); SDL_GetWindowSize(win, &ww, &wh);
                float k = ww > 0 ? (float)pw / ww : 1;
                if (motion) escmenu_mouse(ESC, ev.motion.x * k, ev.motion.y * k, pw, ph, 0, (ev.motion.state & SDL_BUTTON_LMASK) != 0);
                else if (left) { escmenu_mouse(ESC, ev.button.x * k, ev.button.y * k, pw, ph, down ? 1 : 0, down); if (!down) tl_key(tl, "mouse left", false, 1); }
            }
            else if (tl && ev.type == SDL_EVENT_MOUSE_MOTION) {   // the mouse: where it is in the game's units, half units
                int pw, ph, ww, wh;
                SDL_GetWindowSizeInPixels(win, &pw, &ph); SDL_GetWindowSize(win, &ww, &wh);
                float k = ww > 0 ? (float)pw / ww : 1, gx, gy;
                draw2d_to_world(w, NULL, pw, ph, ev.motion.x * k, ev.motion.y * k, &gx, &gy);
                char key[32];
                SDL_snprintf(key, sizeof key, "mouse@%g,%g", SDL_roundf(gx * 2) / 2, SDL_roundf(gy * 2) / 2);
                tl_key(tl, key, true, 1);
            }
            else if (tl && (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN || ev.type == SDL_EVENT_MOUSE_BUTTON_UP)) {
                const char *b = ev.button.button == SDL_BUTTON_LEFT ? "mouse left" : ev.button.button == SDL_BUTTON_RIGHT ? "mouse right" : "mouse middle";
                tl_key(tl, b, ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN, 1);
            }
        }
        if (!running) break;              // (closing: no more frames)
        PHASE(PH_EVENTS);
        const char *other = ed ? editor_take_world(ed) : NULL;   // the menu opened another world: this one let go
        if (other) {                      // read and compiled by a worker; the one open goes on till it's ready
            char at[1024];
            job_drop(&OPENING);
            const char *dir = !strcmp(other, ":games") ? home : find_world(other, at, sizeof at, OPENING.in, sizeof OPENING.in);
            SDL_PathInfo di;
            if (SDL_GetPathInfo(dir, &di) && di.type == SDL_PATHTYPE_DIRECTORY && !is_world(dir)) {   // (a folder of worlds, games/: shown, not read as one)
                char show[1024];
                SDL_strlcpy(show, dir, sizeof show);
                for (char *c = show; *c; c++) if (*c == '\\') *c = '/';
                size_t n = strlen(show);
                while (n > 1 && show[n - 1] == '/') show[--n] = 0;
                if (editor_play_state(ed) != PLAY_STOPPED) editor_play(ed, PLAY_STOPPED);
                editor_set_world(ed, NULL);
                editor_set_timeline(ed, NULL);
                editor_set_assets(ed, NULL);
                tl_free(tl); code_free(systems); assets_free(pics); world_free(w);
                w = world_new();
                world_set_dir(w, show);
                systems = code_new_lazy(w);
                tl = tl_new(w, systems);
                pics = assets_new(&rd, world_dir(w));
                editor_open_file(ed, show, show);
                code_resting(systems); assets_resting(pics);
                editor_set_world(ed, w);
                editor_set_timeline(ed, tl);
                editor_set_assets(ed, pics);
                SDL_Log("folder: %s (double-click a world in the Assets panel)", show);
                behind = 0;
                goto opened;
            }
            OPENING.compile = editor_autoplay_on;   // (it starts playing: its systems too)
            OPENING.writes = world_writes(w);
            job_start(&OPENING, dir);
        opened:;
        }
        if (job_take(&OPENING, false)) {
            job *j = &OPENING;
            if (!j->w) { SDL_Log("world: %s: %s", j->dir, j->err); }
            else if (editor_play_state(ed) == PLAY_STOPPED && world_writes(w) != j->writes && world_changed(w)) {   // (changed meanwhile: asked about first)
                job_free(j);
                editor_ask_world(ed, j->dir);
            } else {
                editor_set_world(ed, NULL);
                editor_set_timeline(ed, NULL);
                editor_set_assets(ed, NULL);
                tl_free(tl); code_free(systems); assets_free(pics); world_free(w);
                w = j->w;
                systems = j->c;
                j->w = NULL; j->c = NULL;
                tl = tl_new(w, systems);
                pics = assets_new(&rd, world_dir(w));
                editor_set_world(ed, w);
                editor_set_timeline(ed, tl);
                editor_set_assets(ed, pics);
                SDL_Log("world: %s, %d nodes (%.0f ms beside)", j->dir, world_node_count(w), (SDL_GetTicksNS() - j->t0) / 1e6);
                if (j->in[0] && (!strncmp(j->in, "assets/", 7) || !strcmp(j->in, "assets"))) editor_browse(ed, j->in[6] ? j->in + 7 : "");
                behind = 0;
            }
        }
        if (ed) editor_working(ed, job_going(&OPENING), job_going(&THUMB), (double)ours / 1e9);
        PHASE(PH_OPEN);
        Uint64 now = SDL_GetPerformanceCounter();
        float dt = (float)(now - last) / (float)SDL_GetPerformanceFrequency();
        last = now;
        float hz = display_hz(win);
        if (shot) dt = 1 / 60.0f;         // shots are the same every run
        else if (!hidden) dt = frame_time(dt, hz);

        code_poll(systems);               // a system saved: compiled again, running on
        assets_ahead_drop(false);
        assets_poll(pics);                // a picture saved: loaded again
        audio_update();                   // (finished sounds freed)
        net_chimes(tl_net(tl));           // (somebody came in, somebody left: heard)
        PHASE(PH_POLL);
        play_state ps = ed ? editor_play_state(ed) : escmenu_is_open(ESC) && !tl_net(tl) ? PLAY_PAUSED : PLAY_RUNNING;
        limits_read(w);
        switch (escmenu_step(ESC, dt, (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) != 0)) {
        case ESC_QUIT: running = false; break;
        case ESC_AGAIN: tl_seek(tl, 0); break;
        case ESC_FULL: SDL_SetWindowFullscreen(win, true); break;
        case ESC_WINDOW: SDL_SetWindowFullscreen(win, false); break;
        }
        if (ps == PLAY_RUNNING) {         // as many ticks as the time that passed, at the timeline's speed (a stall isn't caught up)
            behind += dt * (ed ? editor_speed(ed) : 1);
            int n = 0, most = ed ? 5 * (int)SDL_max(1, editor_speed(ed)) : 5;
            if (tl_net(tl)) most = 15;    // (a quarter of a second caught up: the others' ticks go on)
            while (behind >= TICK - 1e-9 && n < most) { behind -= TICK; n++; }
            // ticks over 3 ms: not waited for: they run while this frame is put on screen, and show in the next (shorter ones: at once,
            // their keys seen a frame sooner)
            bool beside = ticks_ms > 3 && !shot && !record && !frames;
            if (beside) due = n; else ticks_run(tl, n);
            if (n == most) behind = tl_net(tl) ? SDL_min(behind, TICK) : 0;
            ph_ticks = n;
        } else {
            int steps = ed ? editor_take_steps(ed) : 0;
            if (tl_net(tl)) {             // online: the game goes on, whatever tick is looked at (a step: the next of those)
                if (steps) tl_seek(tl, SDL_min(tl_now(tl) + steps, tl_last(tl) - 1));
                behind += dt;
                int n = 0;
                while (behind >= TICK - 1e-9 && n < 15) { behind -= TICK; n++; }
                if (n == 15) behind = SDL_min(behind, TICK);
                ticks_run(tl, n);
                ph_ticks = n;
            } else {
                behind = 0;
                ticks_run(tl, ph_ticks = steps);
            }
        }
        stage_waited();
        PHASE(PH_TICKS);

        rd.frame_begin(&rd);
        int gw, gh;
        if (ed) editor_frame(ed, dt, game, &gw, &gh);
        else SDL_GetWindowSizeInPixels(win, &gw, &gh);
        PHASE(PH_EDITOR);
        game = rd.target(&rd, game, gw, gh);
        draw2d_view dv = ed ? editor_view(ed) : (draw2d_view){ .assets = pics, .time = systems ? code_time(systems) : 0 };   // (the editor's: its selection, its camera)
        dv.assets = pics;
        if (ed && rec_plain()) {          // (being taken with no overlay: the editor's camera stays, its marks don't)
            dv.selected = NODE_NONE; dv.also = NULL; dv.nalso = 0;
            dv.gizmo2d = dv.grid = false; dv.grid2d = 0;
        }
        draw2d(&rd, game, w, &dv);
        escmenu_draw(ESC, &rd, game, pics, gw, gh);
        PHASE(PH_DRAW);
        if (!job_going(&THUMB)) {         // (Regenerate thumbnail: a game at a time)
            const char *tjob = thumb_cli && frame == 1 ? thumb_cli : ed ? editor_take_thumb_job(ed) : NULL;
            if (tjob) job_start(&THUMB, tjob);
        } else if (!SDL_GetAtomicInt(&THUMB.done) && SDL_GetTicksNS() - THUMB.t0 > (Uint64)THUMB_LONG * SDL_NS_PER_SECOND) { SDL_SetAtomicInt(&THUMB.stop, 1); code_interrupt(RP_THUMB); }
        if (job_take(&THUMB, thumb_cli != NULL)) {
            char ini[1100];
            const char *base = SDL_GetBasePath();
            SDL_snprintf(ini, sizeof ini, "%sreplay.ini", base ? base : "");
            thumb_draw(&rd, &thumb_t, &THUMB, ed ? editor_ini(ed) : ini);
        }
        if (ed && editor_thumb_wanted(ed)) {   // (3 s into a play, no picture yet: the game view's, into replay.ini)
            uint8_t *tp = malloc((size_t)gw * gh * 4);
            if (tp && rd.read_pixels(&rd, game, tp)) editor_thumb_take(ed, tp, gw, gh);
            free(tp);
        }
        PHASE(PH_THUMBS);
        rd_target shown = game;
        if (ed) {
            int uw, uh;                   // (the editor's frame: the window's pixels)
            SDL_GetWindowSizeInPixels(win, &uw, &uh);
            ui = rd.target(&rd, ui, uw, uh);
            editor_shell_draw(ed, ui);
            editor_rec(ed, ui, game);
            mcp_poll(&MCP, false);        // (an assistant's asks: the frame just drawn is what it sees)
            stage_waited();
            shown = ui;
        }
        PHASE(PH_SHELL);
        if (due) {
            if (!ed || editor_play_state(ed) == PLAY_RUNNING) { BEGUN = (ticks_job){ tl, due }; stage_begin(ticks_fn, &BEGUN); }
            due = 0;
        }
        STAGE.shown = shown;
        bool last_frame = frames && frame >= frames;
        if (last_frame && shot) {
            int sw, sh;
            rd.target_size(&rd, shown, &sw, &sh);
            uint8_t *px = malloc((size_t)sw * sh * 4);
            bool ok = px && rd.read_pixels(&rd, shown, px) && image_write_png(shot, px, sw, sh, sw * 4);
            SDL_Log("shot: %s %dx%d %s", shot, sw, sh, ok ? "written" : "FAILED");
            free(px);
        }
        rd.present(&rd, shown);
        PHASE(PH_PRESENT);
        #undef PHASE
        ours = stage_cpu() - cpu_0;
        mcp_frame((double)(ph_t - ph_0) / 1e6);
        if (ed && frame > 2 && (hidden ? ph_t - ph_0 > 60 * SDL_NS_PER_MS : ph_t - ph_0 > 200 * SDL_NS_PER_MS && (SDL_GetWindowFlags(win) & SDL_WINDOW_INPUT_FOCUS) != 0)) {
            bool mine = ours > (ph_t - ph_0) / 2;   // (the computer busy with other programs: said every 30 s at most)
            if (!hidden && slow_said && ph_t - slow_said < (Uint64)(mine ? 1 : 30) * SDL_NS_PER_SECOND) slow_more++;
            else {
                char said[400];
                int k = 0;
                for (int i = 0; i < PHASES; i++) if (ph[i] > 5 * SDL_NS_PER_MS && k < 340) k += SDL_snprintf(said + k, sizeof said - k, "%s%s %.0f", k ? ", " : "", phase_names[i], ph[i] / 1e6);
                const char *parts = editor_parts(ed);
                if (*parts && k < 340) SDL_snprintf(said + k, sizeof said - k, "; the editor's: %s", parts);
                SDL_Log("slow frame: %.0f ms, %.0f of them this program's work (%s; %d tick%s)%s", (ph_t - ph_0) / 1e6, ours / 1e6, k ? said : "-", ph_ticks, ph_ticks == 1 ? "" : "s", slow_more ? "; others before it, since the last line" : "");
                slow_said = ph_t; slow_more = 0;
            }
        }
        if (frame == 1 || frame == 2) {   // (startup's parts, in the Log)
            Uint64 t = SDL_GetTicksNS();
            if (frame == 1) SDL_Log("startup: %.0f ms: window and GPU %.0f, editor and world %.0f, systems %.0f, first frame %.0f", (t - t0) / 1e6, (t_gpu - t0) / 1e6, (t_world - t_gpu) / 1e6, (t_code - t_world) / 1e6, (t - t_code) / 1e6);
            else SDL_Log("startup: second frame at %.0f ms", (t - t0) / 1e6);
        }
        if (last_frame) running = false;
    }
    // closing: what's being written first (a tick's rp_save; the rest is written as it's asked), then the window goes at once, and what
    // takes its time is done unseen: a world still opening given up, systems and plugins freed, the GPU's end
    Uint64 t_end = SDL_GetTicksNS();
    stage_join();
    audio_bus_volume(NULL, 0);
    if (!hidden) { SDL_HideWindow(win); SDL_PumpEvents(); }
    Uint64 t_hid = SDL_GetTicksNS();
    for (int i = 0; i < 1200 && build_state() == 1; i++) SDL_Delay(100);   // (Replay² being built: a build that fails puts the program back)
    job_drop(&OPENING);
    job_drop(&THUMB);
    assets_ahead_drop(true);
    if (ed && editor_play_state(ed) != PLAY_STOPPED) editor_play(ed, PLAY_STOPPED);
    if (ed && w && world_changed(w)) SDL_Log("world: unsaved changes dropped (Ctrl S saves)");
    mcp_stop();
    rec_end();                            // (a video being recorded: written whole)
    editor_destroy(ed);
    escmenu_free(ESC);
    audio_quit();
    tl_free(tl);
    assets_free(pics);
    font_forget(NULL);
    code_free(systems);
    world_free(w);
    stage_run(stage_ends, NULL);
    stage_stop();
    watch_stop();
    rd.shutdown(&rd);
    SDL_Log("closed: the window gone in %.0f ms, the rest done in %.0f ms", (t_hid - t_end) / 1e6, (SDL_GetTicksNS() - t_hid) / 1e6);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return video_rc;
}

// ---- the program's other units: Replay2 is one translation unit (cl replay.c, cc replay.c; Make.bat, Makefile) ----------
// Each unit #undefs its own macros at its end, so none reaches the next; a unit's static names are its own, kept apart
// from the others' by their names. The libraries of editor/engine/3rd aren't here: c2.lib and 3rd.lib (c2lib.c, 3rdlib.c).
#include "editor/render/rd_sdl.c"
#include "editor/editor.c"
#include "editor/style.c"
#include "editor/strings.c"
#include "editor/plugins.c"
#include "editor/browser.c"
#include "editor/thumbs.c"
#include "editor/rec.c"
#include "editor/feedback.c"
#include "editor/build.c"
#include "editor/mcp.c"
#include "editor/engine/stage.c"
#include "editor/engine/watch.c"
#include "editor/engine/world.c"
#include "editor/engine/value.c"
#include "editor/engine/components.c"
#include "editor/engine/draw2d.c"
#include "editor/engine/draw3d.c"
#include "editor/engine/gizmo3d.c"
#include "editor/engine/vox.c"
#include "editor/engine/meshes.c"
#include "editor/engine/clipevents.c"
#include "editor/engine/sprites.c"
#include "editor/engine/particles.c"
#include "editor/engine/flock.c"
#include "editor/engine/landscape.c"
#include "editor/engine/foliage.c"
#include "editor/engine/soundgraph.c"
#include "editor/engine/bullets.c"
#include "editor/engine/ui2d_rd.c"
#include "editor/engine/options.c"
#include "editor/engine/gamemenu.c"
#include "editor/engine/escmenu.c"
#include "editor/engine/rmath.c"
#include "editor/engine/codegraph.c"
#include "editor/engine/cgscope.c"
#include "editor/ui2d/ui2d.c"
#include "editor/ui2d/ui2d_graph.c"
#include "editor/ux/ux.c"
#include "editor/ux/ux_code.c"
#include "editor/ux/ux_dock.c"
#include "editor/engine/atlas.c"
#include "editor/engine/tilemap.c"
#include "editor/engine/tmx.c"
#include "editor/engine/dialog.c"
#include "editor/engine/gen.c"
#include "editor/engine/pads.c"
#include "editor/engine/debug.c"
#include "editor/engine/font.c"
#include "editor/engine/sfxr.c"
#include "editor/engine/review.c"
#include "editor/engine/sound_file.c"
#include "editor/engine/audio.c"
#include "editor/engine/assets.c"
#include "editor/engine/code.c"
#include "editor/engine/net.c"
#include "editor/engine/timeline.c"
#include "editor/tests/tests.c"
#include "editor/engine/image.c"
#include "editor/engine/video.c"
