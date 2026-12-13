// thumbs.h: a game's picture for the content browser (Replay's thumb_capture, docs/DESIGN.md §79).
//
//   Taken once a play, 3 s into it, when the game has none yet (or one was asked for again: the browser's
//   right-click > Regenerate thumbnail): the game view's middle, square (the central 85% of its short side), each
//   pixel the average of its box, over the editor's background where it's see-through. Kept in replay.ini's
//   [thumbnails] section, one line a game: "<its folder> = 64x64z:<digits>": a pixel a byte (RGB332: rrrgggbb),
//   the 4096 bytes deflated (a zlib stream, stb's: image_deflate), then two bytes three base62 digits (0-9A-Za-z),
//   an odd last byte two; about 0.5 to 1.5 KB a game. "64x64:<digits>" (the bytes not deflated) is read too.
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { THUMB_SIZE = 64 };

// the picture of the game in that folder: THUMB_SIZE x THUMB_SIZE, RGBA. false: none (or a line that doesn't read)
bool thumbs_get(const char *ini, const char *dir, uint8_t rgba[THUMB_SIZE * THUMB_SIZE * 4]);
bool thumbs_has(const char *ini, const char *dir);
// a game view's pixels (w x h, RGBA, top row first) made its picture and kept (replay.ini written). false: not written
bool thumbs_take(const char *ini, const char *dir, const uint8_t *rgba, int w, int h);
bool thumbs_same(const char *a, const char *b);   // the same folder (as keys)
unsigned thumbs_generation(void);         // (moves when a picture is kept: the browser makes its tiles again)

// the parts, for tests: RGBA <-> RGB332, bytes <-> base62 text (-> its length / the bytes read, -1: not base62)
uint8_t thumbs_rgb332(uint8_t r, uint8_t g, uint8_t b);
void    thumbs_rgb332_rgba(uint8_t v, uint8_t out[4]);
int     thumbs_base62(const uint8_t *bytes, int n, char *out, int cap);
int     thumbs_unbase62(const char *text, uint8_t *bytes, int cap);
