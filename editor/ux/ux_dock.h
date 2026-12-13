// ux_dock.h: docked panels on ux (editor/ux): the editor's frame in place of CUI's dockspace.
//
// A layout is a tree: a split (h: side by side, v: one over the other, at a ratio) of two parts, or a leaf (a strip of
// tabs, one in front). Its text is CUI's: "dock1 h0.16([*Scene],h0.76(v0.68([*Viewport],[*Code,Asset]),[*Inspector]))"
// (* the tab in front, - a closed one). A panel is shown while show[i]; closed (its x, a middle click): show[i] false,
// its place kept. A leaf with nothing shown takes no room. Its splitters dragged: the ratio (the arrows cursor). A tab
// dragged: onto a strip (at a place: a line shows it; its own strip: reordered), onto a marker of the leaf under the
// mouse (its middle: a tab there; a side: that side split) or of the layout's edges (the whole width or height there).
// A leaf's pin (its strip's right, or its tab's menu): unpinned ("[~...]" in the text), it folds to its strip (a side's:
// a column of icons) and comes out over its neighbour while the mouse is on it, or a click was in it last.
#pragma once
#include "ux.h"

typedef struct ux_dock ux_dock;
typedef struct ux_dock_panel { const char *title, *icon; bool dirty; const char *label; } ux_dock_panel;   // (title: its name in the layout; label: shown, else the title)

ux_dock *ux_dock_new(void);
void ux_dock_free(ux_dock *d);
bool ux_dock_load(ux_dock *d, const char *text, const ux_dock_panel *panels, int n);   // false: not a layout (kept)
int  ux_dock_save(const ux_dock *d, const ux_dock_panel *panels, int n, char *out, int cap);
void ux_dock_front(ux_dock *d, int panel);   // its tab in front (show it too)

// a frame: the layout in r, its strips and splitters drawn and used; -> the leaves shown. Then for each (k < that)
// ux_dock_leaf: its front panel and where to draw it; then ux_dock_end: a dragged tab, and where it'd go
int  ux_dock_begin(ux *x, ux_dock *d, ui2d_rect r, const ux_dock_panel *panels, bool *show, int n);
bool ux_dock_leaf(const ux_dock *d, int k, int *panel, ui2d_rect *body);
int  ux_dock_leaf_base(const ux_dock *d, int k);
// the pins' look: a pair of icons (pinned, unpinned) of UX_DOCK_PIN_LOOKS (0: Lucide's pin, pin-off); ux_dock_draw_pin: one drawn
enum { UX_DOCK_PIN_LOOKS = 8 };
void ux_dock_set_pin_look(int look);
int  ux_dock_pin_look(void);
void ux_dock_draw_pin(ux *x, ui2d_rect r, int look, bool unpinned, ui2d_color col);   // the layer base to draw that leaf's panel on (4: unpinned and out, over its neighbour; else 0)
void ux_dock_end(ux *x, ux_dock *d);
int  ux_dock_asked(ux_dock *d);   // a panel tab's menu (right click: Close, Close the others here, Reset layout): 1 reset asked
