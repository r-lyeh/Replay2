// ux_dock.h: docked panels on ux (editor/ux): the editor's frame in place of CUI's dockspace.
//
// A layout is a tree: a split (h: side by side, v: one over the other, at a ratio) of two parts, or a leaf (a strip of
// tabs, one in front). Its text is CUI's: "dock1 h0.16([*Scene],h0.76(v0.68([*Viewport],[*Code,Asset]),[*Inspector]))"
// (* the tab in front, - a closed one). A panel is shown while show[i]; closed (its x, a middle click): show[i] false,
// its place kept. A leaf with nothing shown takes no room. Its splitters dragged: the ratio (the arrows cursor). A tab
// dragged: onto a strip (at a place: a line shows it; its own strip: reordered), onto a marker of the leaf under the
// mouse (its middle: a tab there; a side: that side split) or of the layout's edges (the whole width or height there).
#pragma once
#include "ux.h"

typedef struct ux_dock ux_dock;
typedef struct ux_dock_panel { const char *title, *icon; bool dirty; } ux_dock_panel;

ux_dock *ux_dock_new(void);
void ux_dock_free(ux_dock *d);
bool ux_dock_load(ux_dock *d, const char *text, const ux_dock_panel *panels, int n);   // false: not a layout (kept)
int  ux_dock_save(const ux_dock *d, const ux_dock_panel *panels, int n, char *out, int cap);
void ux_dock_front(ux_dock *d, int panel);   // its tab in front (show it too)

// a frame: the layout in r, its strips and splitters drawn and used; -> the leaves shown. Then for each (k < that)
// ux_dock_leaf: its front panel and where to draw it; then ux_dock_end: a dragged tab, and where it'd go
int  ux_dock_begin(ux *x, ux_dock *d, ui2d_rect r, const ux_dock_panel *panels, bool *show, int n);
bool ux_dock_leaf(const ux_dock *d, int k, int *panel, ui2d_rect *body);
void ux_dock_end(ux *x, ux_dock *d);
