// debug.c: lines systems draw (debug.h)
#include "debug.h"
#include "stage.h"
#include <stdlib.h>
#include <string.h>

enum { MAX_LINES = 65536 };               // (a system drawing a line a node: enough, and a bound)
static debug_line *L;
static int n, cap;

static void debug__add(debug_line l) {
    if (rp_ctx || n == MAX_LINES) return;   // (a worker's world: not seen)
    if (n == cap) { cap = cap ? cap * 2 : 256; L = realloc(L, sizeof *L * (size_t)cap); }
    L[n++] = l;
}
void debug_line3(const float a[3], const float b[3], const uint8_t rgba[4]) {
    debug_line l = { { a[0], a[1], a[2] }, { b[0], b[1], b[2] }, { rgba[0], rgba[1], rgba[2], rgba[3] }, true };
    debug__add(l);
}
void debug_line3_over(const float a[3], const float b[3], const uint8_t rgba[4]) {
    debug_line l = { { a[0], a[1], a[2] }, { b[0], b[1], b[2] }, { rgba[0], rgba[1], rgba[2], rgba[3] }, true, true };
    debug__add(l);
}
void debug_line2(float x0, float y0, float x1, float y1, const uint8_t rgba[4]) {
    debug_line l = { { x0, y0, 0 }, { x1, y1, 0 }, { rgba[0], rgba[1], rgba[2], rgba[3] }, false };
    debug__add(l);
}
void debug_clear(void) { if (!rp_ctx) n = 0; }
int debug_lines(const debug_line **out) { *out = L; return n; }
