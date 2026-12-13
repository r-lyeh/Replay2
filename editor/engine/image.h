// image.h: pictures read and written, as RGBA (4 bytes a pixel): Replay's editor/images.h.
//   Read (by what the bytes start with): PNG, JPEG, BMP, TGA, GIF's first frame (stb_image), QOI (koi), WebP lossy
//   and lossless, not animated (tiny_webp), PUG (a JPEG's colour + a PNG's alpha + a 12-byte footer, "pug1").
//   Written (by the kind or the path's extension): .png, .jpg / .jpeg (quality), .bmp, .tga (stb_image_write),
//   .qoi (koi), .pug (quality: its JPEG's). The libraries: editor/engine/3rd/stb, koi, webp.
#pragma once
#include <stdbool.h>
#include <stddef.h>
bool image_readable(const char *path);     // a name image_read reads by its extension: .png .jpg .jpeg .bmp .tga .gif .qoi .webp .pug
unsigned char *image_read(const char *path, int *w, int *h);   // RGBA (image_release it; NULL: can't)
unsigned char *image_decode(const void *data, int size, int *w, int *h);   // the same, from a file's bytes
void image_release(unsigned char *rgba);
struct SDL_Surface *image_surface(const char *path);
struct SDL_Surface *image_surface_mem(const void *data, size_t n);   // ... from a file's bytes   // a picture as an RGBA32 SDL surface of its own (NULL: can't)
// RGBA (stride: bytes a row, 0: w * 4) -> a file's bytes of that kind ("png", "x.jpg"...), quality 1..100 (0: 85).
// -> malloc'd (free()), its size in *out_n; NULL: can't (an unknown kind)
unsigned char *image_encode(const char *kind, const void *rgba, int w, int h, int stride, int quality, size_t *out_n);
bool image_write(const char *path, const void *rgba, int w, int h, int stride, int quality);   // by its extension
bool image_write_png(const char *path, const void *rgba, int w, int h, int stride);   // RGBA as a PNG file (SDL_SavePNG)
// zlib streams (stb's): bytes -> compressed (thumbs.c), and back. malloc'd (free()); NULL: can't
unsigned char *image_deflate(const void *data, int n, int *out_n);
unsigned char *image_inflate(const void *data, int n, int *out_n);
unsigned char *image_inflate_raw(const void *data, int n, int *out_n);   // (deflate alone, no zlib header: a gzip's inside)
