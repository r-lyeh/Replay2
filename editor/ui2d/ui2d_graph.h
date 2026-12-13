// ui2d_graph.h: a node graph view on ui2d (ui2d.h): nodes with input and output pins, wires between them, pan and
// zoom, selection (click, Ctrl / Shift + click, a box), dragging, wiring by dragging from a pin, and an overview
// (minimap). C99, ui2d its only dependency. Public domain (unlicense).
//
// Immediate mode, like ui2d: every frame the host declares its nodes and its links; the view keeps only what the
// mouse is doing (and the selection), and tells the host what changed through events (a wire made, removed, nodes
// deleted). The graph's data stays the host's: nodes' positions are the host's floats, moved in place.
//
// Big graphs: a node out of view costs a few multiplications and its pins' positions (kept for its wires): no
// triangles, no text, no hit tests. A wire is skipped before any curve when its control points' hull is out of view.
// The overview counts nodes into a grid of cells and draws the cells, so 100,000 nodes cost the same to show there.
// Zoomed far out, nodes are drawn as plain boxes (no text, no pins), as they'd be unreadable anyway.
//
//   ui2d_graph *g = ui2d_graph_new();                     // once
//   ui2d_graph_begin(g, u, area, &view, font, NULL);      // each frame (NULL: ui2d_graph_style_default's look)
//   for each node:
//       ui2d_graph_node_begin(g, id, &x, &y, "Title", 170);
//       ui2d_graph_input(g, pin_id, "in", type);          // rows, in the order given: pins, or lines of text
//       ui2d_graph_text(g, "a setting: 3", color);
//       ui2d_graph_output(g, pin_id, "out", type);
//       ui2d_graph_node_end(g);
//   for each link: ui2d_graph_link(g, link_id, from_output_pin, to_input_pin);
//   ui2d_graph_end(g);
//   while (ui2d_graph_link_created(g, &from, &to)) ...    // then the events (until the next ui2d_graph_begin)
//
// Mouse: left on a node selects it and drags (every node selected moves); on a pin, a wire (let go on a pin of the
// other kind and the same type: link_created; from an input already wired: the wire comes off, link_removed, and
// follows the mouse); on the background, a selection box (or a wire: selects it); right or middle drag: pans; the
// wheel zooms about the mouse; a right click on the background: ui2d_graph_context (a menu to add a node there).
// Keys are the host's: Delete calls ui2d_graph_delete_selected; Ctrl / Shift, ui2d_graph_set_add.
#pragma once
#include "ui2d.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ui2d_graph ui2d_graph;
typedef struct ui2d_graph_view { float x, y, zoom; } ui2d_graph_view;   // the canvas's origin in the area, its scale

typedef struct ui2d_graph_style {
    ui2d_color background, grid, grid_major, node, node_edge, header, title, text, dim, selected, hovered, box, wire_hover;
    ui2d_color types[8];                  // a pin's and a wire's colour by its type (0..7)
    float header_h, row_h, pad, pin_r, wire, text_size, grid_step, round;
    bool minimap;                         // the overview, bottom right
    float flow;                           // > 0: dots run along the flow's wires (type 0), this many canvas units a second
    double time;                          // (the host's clock, seconds: for the dots)
} ui2d_graph_style;

typedef struct ui2d_graph_stats { int nodes, nodes_drawn, links, links_drawn; } ui2d_graph_stats;

ui2d_graph *ui2d_graph_new(void);
void ui2d_graph_free(ui2d_graph *g);
void ui2d_graph_style_default(ui2d_graph_style *s);

// area: where in u's units; view: the host's (kept across frames, changed here as it pans and zooms)
void ui2d_graph_begin(ui2d_graph *g, ui2d_ctx *u, ui2d_rect area, ui2d_graph_view *view, const ui2d_font *font, const ui2d_graph_style *style);
// true on the frame it's pressed (picked); x, y: its top left in the canvas (moved while it's dragged)
bool ui2d_graph_node_begin(ui2d_graph *g, uint64_t id, float *x, float *y, const char *title, float width);
void ui2d_graph_input(ui2d_graph *g, int pin, const char *name, int type);
void ui2d_graph_output(ui2d_graph *g, int pin, const char *name, int type);
void ui2d_graph_text(ui2d_graph *g, const char *text, ui2d_color c);   // a row of text (c.a 0: the style's dim)
void ui2d_graph_flow(ui2d_graph *g, int in_pin, int out_pin);   // flow pins on the header's edges (type 0; 0: none),
                                          // declared right after node_begin, before the rows
void ui2d_graph_pin_color(ui2d_graph *g, ui2d_color c);          // the pin just declared (and its wires, an output's): this colour, not its type's
void ui2d_graph_header_color(ui2d_graph *g, ui2d_color c);       // this node's header (by its kind, say)
// a box behind the nodes (a function, a group): between ui2d_graph_begin and the nodes (c.a 0: a faint white)
void ui2d_graph_frame(ui2d_graph *g, ui2d_rect r, const char *title, ui2d_color c);
void ui2d_graph_node_end(ui2d_graph *g);
void ui2d_graph_link(ui2d_graph *g, int id, int from_pin, int to_pin);
void ui2d_graph_link_via(ui2d_graph *g, int id, int from_pin, int to_pin, const ui2d_vec2 *pts, int n);   // through points (ties)
void ui2d_graph_link_via_dir(ui2d_graph *g, int id, int from_pin, int to_pin, const ui2d_vec2 *pts, const ui2d_vec2 *dirs, int n);   // and the way it goes through each (units)
void ui2d_graph_link_tint(ui2d_graph *g, ui2d_color c);   // the wire just declared: towards this colour (by its alpha)
void ui2d_graph_curve(ui2d_vec2 a, ui2d_vec2 ta, bool pin_a, ui2d_vec2 b, ui2d_vec2 tb, bool pin_b, ui2d_vec2 *c1, ui2d_vec2 *c2);   // a stretch's handles, as drawn
// folded (Blender's): the node drawn as its header alone, its pins on the header's edges (its wires kept); a triangle
// on the header folds and unfolds it: ui2d_graph_fold_toggled says which (the host keeps which are folded)
void ui2d_graph_node_fold(ui2d_graph *g, bool folded);
bool ui2d_graph_fold_toggled(ui2d_graph *g, uint64_t *id);
void ui2d_graph_node_alpha(ui2d_graph *g, float a);   // this node: see-through (1: not)
void ui2d_graph_end(ui2d_graph *g);

// events (from ui2d_graph_end to the next ui2d_graph_begin), each returned once
bool ui2d_graph_link_created(ui2d_graph *g, int *from_pin, int *to_pin);
bool ui2d_graph_link_removed(ui2d_graph *g, int *link);
bool ui2d_graph_node_deleted(ui2d_graph *g, uint64_t *node);
bool ui2d_graph_context(ui2d_graph *g, ui2d_vec2 *at);   // a right click on the background, there (canvas units)
bool ui2d_graph_node_context(ui2d_graph *g, uint64_t *id, ui2d_vec2 *at);   // a right click on a node: which, where
int ui2d_graph_hovered_link(const ui2d_graph *g);   // the wire under the mouse (its id, last frame; 0 none)
bool ui2d_graph_node_opened(ui2d_graph *g, uint64_t *node);   // a node double-clicked   // (0: the background)

// the selection
bool ui2d_graph_is_selected(const ui2d_graph *g, uint64_t node);
void ui2d_graph_select(ui2d_graph *g, uint64_t node, bool add);   // add false: only it (node 0: none)
int  ui2d_graph_selection(const ui2d_graph *g, uint64_t *out, int max);
void ui2d_graph_delete_selected(ui2d_graph *g);   // node_deleted for each (and link_removed for a wire picked)
void ui2d_graph_set_add(ui2d_graph *g, bool add);
// how a left press on a pin wires: 0 (the default) a wired input's wire comes off and follows the mouse; 1 an input
// starts a wire of its own (let go on an output: link_created, that output into it); 2 no wiring (the host's: an
// Alt+click). snap: pixels on screen within which the nearest pin takes the wire (0: the pin's own size)
void ui2d_graph_set_wiring(ui2d_graph *g, int mode, float snap);
int ui2d_graph_hovered_pin(const ui2d_graph *g);   // the pin under the mouse (its id, last frame; 0 none)
void ui2d_graph_pan_start(ui2d_graph *g);  // (between begin and end) the host's item pressed with the right or middle button: panning from here, as on the background
void ui2d_graph_set_pan(ui2d_graph *g, bool pan);  // false: the right button's the host's (no panning, no context)  // Ctrl or Shift held (before ui2d_graph_begin): clicks add, boxes add

// every node in view (as the last frame had them): a view for an area of size w, h
void ui2d_graph_fit(const ui2d_graph *g, ui2d_graph_view *view, float w, float h, float max_zoom);
ui2d_graph_stats ui2d_graph_get_stats(const ui2d_graph *g);

#ifdef __cplusplus
}
#endif
