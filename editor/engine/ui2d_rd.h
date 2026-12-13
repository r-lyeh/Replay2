// ui2d_rd.h: ui2d (editor/ui2d: the portable 2D drawing library) in Replay²: a frame's triangles drawn by the renderer
// (rd) into a target, and fonts from font.c. A ui2d texture is an rd_image's id (0: plain colour; a target's
// picture: RD_TARGET_IMAGE(t).id).
#pragma once
#include "../ui2d/ui2d.h"
#include "../render/rd.h"
#include "assets.h"

// the frame into target t (w x h pixels: the size ui2d_begin had); clear: first filled with that colour (0..1)
void ui2d_rd_draw(rd_backend *rd, rd_target t, const ui2d_ctx *u, int w, int h, const float *clear_rgba);
// a font for ui2d: file a world path ("/assets/Inter.ttf") or, with disk set, a path on disk; baked at px
bool ui2d_rd_font(assets *a, const char *file, bool disk, int px, ui2d_font *out);
// the editor's own (a file on disk): px an em (em, as CUI's sizes) or a line's height; its code points first.. (count)
bool ui2d_rd_font_ui(assets *a, const char *path, int px, int first, int count, bool em, ui2d_font *out);
// the engine's own UI font (Inter Medium, editor/ui2d/fonts), baked at px; false: not found
bool ui2d_rd_default_font(assets *a, int px, ui2d_font *out);
bool ui2d_rd_font_range(assets *a, const char *path, int px, int first, int count, ui2d_font *out);   // code points first..
bool ui2d_rd_font_path(const char *name, char *out, int cap);   // editor/ui2d/fonts/<name>, found
// a font for drawing in a world (no pixel snapping): a world path ("/assets/x.ttf") or "" (the engine's, Inter Medium), at px
bool ui2d_rd_world_font(assets *a, const char *file, int px, ui2d_font *out);
