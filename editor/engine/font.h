// font.h: TrueType text for games (editor/engine/3rd/stb/stb_truetype.h): a font file baked at a size into a picture of
// its glyphs (Latin-1: 32..255), kept per (file, pixels); text laid out as quads from it. A node's `font`
// component ({ file: "/assets/Inter.ttf", size: 24 }) draws its `text` with it (draw2d).
#pragma once
#include "assets.h"
#include <stdbool.h>

typedef struct font_quad { float x0, y0, x1, y1, u0, v0, u1, v1; } font_quad;
typedef struct font font;
// the font of that file (a world path: "/assets/Inter.ttf"), baked at px pixels (6..256); NULL: not there (logged)
font *font_get(assets *a, const char *file, int px);
font *font_get_file(assets *a, const char *path, int px);   // the same, a file anywhere (a path on disk)
font *font_get_range(assets *a, const char *path, int px, int first, int count);   // a file's code points first.. (icons)
rd_image font_image(const font *f);
void font_metrics(const font *f, int *px, float *ascent, float *line);
// a glyph (Latin-1) from the pen on the baseline: its quad, its advance; false: not baked
bool font_glyph(const font *f, int codepoint, font_quad *q, float *advance);
// the text's quads, its top left at 0, 0 (y down), a pixel a unit: -> how many (at most cap). w, h: its size
int  font_layout(const font *f, const char *utf8, font_quad *out, int cap, float *w, float *h);
// the editor's text (its fonts on disk): each glyph rendered as CUI's are, px an em (em) or a line's height; placed to
// a third of a pixel (font_subs places: font_glyph_sub's sub), kerned (font_kern, pixels)
font *font_get_ui(assets *a, const char *path, int px, int first, int count, bool em);
bool font_glyph_sub(const font *f, int codepoint, int sub, font_quad *q, float *advance);
int  font_subs(const font *f);
float font_kern(const font *f, int a, int b);
int  font_generation(void);               // changes when fonts are freed (font_forget): a cache of them starts over
void font_forget(assets *a);              // its fonts, their pictures freed (assets_free calls it); NULL: the editor's (files on disk), before its
                                          // backend ends: they stay from world to world (baking them took 50 ms and more each time one opened)
