// debug.h: lines systems draw to see what they're doing (a ray, a path, a box round what collided). Kept until
// the next tick (systems draw them again each tick); not part of the world (not saved, not replayed: drawn as the
// game runs). 3D ones in every camera3d's picture (its world's units), 2D ones over the game (its units).
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct debug_line { float a[3], b[3]; uint8_t rgba[4]; bool d3, over; } debug_line;   // over: 3D, seen through everything (x-ray)
void debug_line3(const float a[3], const float b[3], const uint8_t rgba[4]);
void debug_line3_over(const float a[3], const float b[3], const uint8_t rgba[4]);
void debug_line2(float x0, float y0, float x1, float y1, const uint8_t rgba[4]);
void debug_clear(void);                   // (a tick begins)
int  debug_lines(const debug_line **out); // -> how many
