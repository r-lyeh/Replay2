// image.h: pictures read from files (PNG, JPEG, BMP, TGA, GIF's first frame), as RGBA: stb_image (editor/engine/3rd/stb)
#pragma once
unsigned char *image_read(const char *path, int *w, int *h);   // RGBA, 4 bytes a pixel (image_release it; NULL: can't)
void image_release(unsigned char *rgba);
#include <stdbool.h>
bool image_write_png(const char *path, const void *rgba, int w, int h, int stride);   // RGBA as a PNG file (SDL_SavePNG)
