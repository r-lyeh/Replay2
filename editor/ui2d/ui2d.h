// ui2d.h: a 2D drawing and interaction library for custom views (node graphs, charts, game menus, HUDs) that any
// renderer can present. C99, no dependencies but libc; one header, one source (ui2d.c). Public domain (unlicense).
//
// A frame: ui2d_begin (the view's size, the input), then draw (rects, rounded rects, lines, polylines, Béziers,
// circles, triangles, convex shapes, images, text) and interact (ui2d_item: hover, press, click, drag), then ui2d_end.
// What comes out: vertices (x, y, u, v, rgba), three a triangle, and commands (a texture, a range of those vertices).
// The renderer draws the commands in order, alpha-blended. No scissor, no state: the triangles come already clipped.
//
// Culling, early: a view may hold far more than it shows (a node graph of thousands of nodes, a long list). So:
//   * every primitive is tested against the clip (its bounds, before its triangles are made): outside, it costs a
//     few comparisons and nothing goes out; inside, its triangles go out as they are; across the edge, only those
//     triangles are cut (exactly: positions, uvs and colours interpolated);
//   * ui2d_visible(ctx, rect) says whether a rect would show at all: a node, a window, a list row outside it is
//     skipped whole (its contents never submitted). ui2d_push_clip returns the same: false, nothing inside shows;
//   * the clip and the transform stack: a window's contents are clipped to it, a graph's canvas is panned and zoomed
//     (a uniform scale), sizes in the canvas's units, the culling in the view's pixels.
// ui2d_stats counts what was submitted, culled, cut and sent.
//
// Text: through a font the host gives (ui2d_font: its texture and a glyph callback); sizes in pixels, scaled from
// the size it was baked at. Antialiasing: a one-pixel fringe on edges (ui2d_set_aa).
//
//   ui2d_ctx *u = ui2d_new();
//   ui2d_begin(u, w, h, &input);
//   ui2d_push_transform(u, pan_x, pan_y, zoom);
//   for each node: if (ui2d_visible(u, node_rect)) { ui2d_rect_fill(u, node_rect, 6, color); ... }
//   ui2d_end(u);
//   draw ui2d_commands(u, &n) with ui2d_vertices(u, NULL)
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ui2d_vec2 { float x, y; } ui2d_vec2;
typedef struct ui2d_rect { float x, y, w, h; } ui2d_rect;
typedef struct ui2d_color { uint8_t r, g, b, a; } ui2d_color;   // straight alpha
typedef struct ui2d_vertex { float x, y, u, v; uint8_t rgba[4]; } ui2d_vertex;
typedef struct ui2d_cmd { uintptr_t texture; int first, count; } ui2d_cmd;   // texture 0: none (plain colour)

typedef struct ui2d_glyph { float x0, y0, x1, y1;   // its quad, from the pen on the baseline (y down), at the font's px
                            float u0, v0, u1, v1;   // in its texture
                            float advance; } ui2d_glyph;
typedef struct ui2d_font {
    void *user;
    uintptr_t texture;                    // the glyphs' picture (white, the glyphs in its alpha)
    float px, ascent, line;               // the size it was baked at; above the baseline; a line's height (at px)
    bool (*glyph)(void *user, uint32_t codepoint, ui2d_glyph *out);   // false: none (drawn as '?')
    // optional, a font for screens (the editor's): glyphs drawn a pixel to a pixel at their place to a 1/subs of a
    // pixel (glyph_sub's sub), the pairs kerned (kern: pixels at px); drawn at about its size (ks within 8%) only
    bool (*glyph_sub)(void *user, uint32_t codepoint, int sub, ui2d_glyph *out);
    float (*kern)(void *user, uint32_t a, uint32_t b);
    int subs;
} ui2d_font;

typedef struct ui2d_input {
    float mouse_x, mouse_y;               // in the view's pixels
    bool mouse_in;                        // the mouse over the view
    bool down[3];                         // left, right, middle
    float wheel_x, wheel_y;
    double time;                          // seconds (double-clicks)
} ui2d_input;

typedef struct ui2d_stats {
    int submitted;                        // primitives asked for
    int culled;                           // ...outside the clip: nothing made
    int cut;                              // triangles cut at the clip's edge
    int skipped;                          // ui2d_visible / ui2d_push_clip said no
    int vertices, commands;
} ui2d_stats;

typedef struct ui2d_item {                // what the mouse does to an item (ui2d_item)
    bool hovered, pressed, clicked, double_clicked, released, dragging;
    int button;                           // the one pressed (0 left, 1 right, 2 middle)
    ui2d_vec2 mouse;                      // in the item's units (the transform undone)
    ui2d_vec2 drag;                       // while dragging: moved since the press, in the item's units
} ui2d_item;

typedef struct ui2d_ctx ui2d_ctx;

ui2d_ctx *ui2d_new(void);
void ui2d_free(ui2d_ctx *u);
void ui2d_begin(ui2d_ctx *u, float w, float h, const ui2d_input *in);
void ui2d_end(ui2d_ctx *u);
// layers: what's drawn in layer 0 is under layer 1's, and so on, whatever the order it was drawn in (a graph's wires
// under its nodes, though known after them; a window's shadow under it). Merged at ui2d_end; ui2d_begin: layer 0.
#define UI2D_LAYERS 16
void ui2d_layer(ui2d_ctx *u, int n);   // over the base (drawn in order): a panel 0..3, ux overlays (menus, tips) 4..7; a modal window the same from 8
int ui2d_layer_base(ui2d_ctx *u, int base);   // layers from here up (0, or 8: a modal window's, over every panel's and their menus); the one it was
int  ui2d_get_layer(const ui2d_ctx *u);
const ui2d_vertex *ui2d_vertices(const ui2d_ctx *u, int *count);
const ui2d_cmd *ui2d_commands(const ui2d_ctx *u, int *count);
ui2d_stats ui2d_get_stats(const ui2d_ctx *u);
void ui2d_set_aa(ui2d_ctx *u, bool on);
int ui2d_set_inert(ui2d_ctx *u, int inert);   // > 0: interactions take no input (disabled widgets; still hiding what's under them) -> the one before
float ui2d_set_alpha(ui2d_ctx *u, float a);   // what's drawn from now on faded by a (0..1; ui2d_begin: 1) -> the one before

// the transform: x' = x * scale + dx, composed with the one in place
void ui2d_push_transform(ui2d_ctx *u, float dx, float dy, float scale);
void ui2d_pop_transform(ui2d_ctx *u);
ui2d_vec2 ui2d_to_view(const ui2d_ctx *u, ui2d_vec2 p);      // the units in place -> the view's pixels
ui2d_vec2 ui2d_from_view(const ui2d_ctx *u, ui2d_vec2 p);    // the view's pixels -> the units in place
float ui2d_scale(const ui2d_ctx *u);

// the clip: intersected with the one in place (in the units in place). false: nothing inside shows (pop it still)
bool ui2d_push_clip(ui2d_ctx *u, ui2d_rect r);
void ui2d_pop_clip(ui2d_ctx *u);
bool ui2d_visible(ui2d_ctx *u, ui2d_rect r);                 // false: skip it (counted)
ui2d_rect ui2d_clip_rect(const ui2d_ctx *u);                 // the clip, in the units in place

// drawing (in the units in place)
void ui2d_rect_fill(ui2d_ctx *u, ui2d_rect r, float radius, ui2d_color c);
void ui2d_rect_fill_v(ui2d_ctx *u, ui2d_rect r, ui2d_color top, ui2d_color bottom);   // a vertical gradient
void ui2d_rect_stroke(ui2d_ctx *u, ui2d_rect r, float radius, float thickness, ui2d_color c);
void ui2d_line(ui2d_ctx *u, ui2d_vec2 a, ui2d_vec2 b, float thickness, ui2d_color c);
void ui2d_polyline(ui2d_ctx *u, const ui2d_vec2 *p, int n, bool closed, float thickness, ui2d_color c);
void ui2d_bezier(ui2d_ctx *u, ui2d_vec2 p0, ui2d_vec2 p1, ui2d_vec2 p2, ui2d_vec2 p3, float thickness, ui2d_color c);
void ui2d_circle_fill(ui2d_ctx *u, ui2d_vec2 c, float r, ui2d_color col);
void ui2d_circle_stroke(ui2d_ctx *u, ui2d_vec2 c, float r, float thickness, ui2d_color col);
void ui2d_triangle_fill(ui2d_ctx *u, ui2d_vec2 a, ui2d_vec2 b, ui2d_vec2 c, ui2d_color col);
void ui2d_convex_fill(ui2d_ctx *u, const ui2d_vec2 *p, int n, ui2d_color c);
void ui2d_image(ui2d_ctx *u, uintptr_t texture, ui2d_rect r, ui2d_rect uv, ui2d_color tint);
void ui2d_image_quad(ui2d_ctx *u, uintptr_t texture, const ui2d_vec2 p[4], ui2d_rect uv, ui2d_color tint);   // its corners anywhere (turned, flipped): top left, top right, bottom right, bottom left
// text: its top left at pos (size: pixels in the units in place) -> its width. len < 0: up to the NUL
float ui2d_text(ui2d_ctx *u, const ui2d_font *f, ui2d_vec2 pos, float size, ui2d_color c, const char *text, int len);
ui2d_vec2 ui2d_text_size(const ui2d_font *f, float size, const char *text, int len);

// interaction: an item at r (the units in place), id: yours, unique in the view (0: none). The topmost one (the
// last drawn) under the mouse is hovered (a frame late: the order is known at ui2d_end). Only what shows can be hit.
ui2d_item ui2d_interact(ui2d_ctx *u, uint64_t id, ui2d_rect r);
uint64_t ui2d_id(const char *s);          // a string's id (FNV-1a)
uint64_t ui2d_hot(const ui2d_ctx *u);     // what the mouse was over last frame (0: nothing: the background)
uint64_t ui2d_active(const ui2d_ctx *u);  // what's pressed (0: nothing)
ui2d_vec2 ui2d_mouse(const ui2d_ctx *u);  // in the units in place
const ui2d_input *ui2d_get_input(const ui2d_ctx *u);
bool ui2d_mouse_pressed(const ui2d_ctx *u, int button);
bool ui2d_mouse_released(const ui2d_ctx *u, int button);

#ifdef __cplusplus
}
#endif
