// image.c: pictures read and written (image.h), as Replay's editor/images.h: stb_image and stb_image_write
// (public domain), koi (QOI, public domain), tiny_webp (WebP, BSD-3: see its notice), PUG (r-lyeh's)
#include "image.h"
#include <SDL3/SDL.h>
#include <limits.h>                       // (koi_image.h uses INT_MAX without it)
#include <stdlib.h>
#include <string.h>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_ONLY_TGA
#define STBI_ONLY_GIF
#define STBI_NO_STDIO                     // (read by SDL: UTF-8 paths on every system)
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#endif
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4996 4244 4456 4457)
#endif
#include "3rd/stb/stb_image.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#define KOI_IMAGE_STATIC
#define KOI_IMAGE_IMPLEMENTATION
#define KOI_NO_STDIO
#define KOI_IMAGE_WRITE_STATIC
#define KOI_IMAGE_WRITE_IMPLEMENTATION
#define KOI_WRITE_NO_STDIO
#define twp_STATIC
#define twp_IMPLEMENTATION
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wunused-result"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#endif
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4996 4244 4456 4457 4100 4267)
#endif
#include "3rd/stb/stb_image_write.h"
#include "3rd/koi/koi_image.h"
#include "3rd/koi/koi_image_write.h"
#include "3rd/webp/tiny_webp.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

static unsigned image__le32(const unsigned char *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24); }

unsigned char *image_decode(const void *data, int size, int *w, int *h) {
    const unsigned char *d = data;
    int n = 0, iw = 0, ih = 0;
    if (!d || size <= 0) return NULL;
    unsigned char *rgba = NULL;
    if (size >= 4 && !memcmp(d, "qoif", 4)) rgba = koi_load_from_memory(d, size, &iw, &ih, &n, 4);
    else if (size >= 12 && !memcmp(d, "RIFF", 4) && !memcmp(d + 8, "WEBP", 4)) rgba = twp_read_from_memory((void *)d, size, &iw, &ih, twp_FORMAT_RGBA, 0);
    else {
        rgba = stbi_load_from_memory(d, size, &iw, &ih, &n, 4);   // (a PUG starts with its JPG: this reads the colour)
        if (rgba && size > 12 && !memcmp(d + size - 4, "pug1", 4)) {
            unsigned color = image__le32(d + size - 12), alpha = image__le32(d + size - 8);
            if ((unsigned long long)color + alpha + 12 <= (unsigned)size) {
                int aw = 0, ah = 0, an = 0;
                unsigned char *a = stbi_load_from_memory(d + color, (int)alpha, &aw, &ah, &an, 1);
                if (a && aw == iw && ah == ih) for (int i = 0; i < aw * ah; i++) rgba[i * 4 + 3] = a[i];
                if (a) stbi_image_free(a);
            }
        }
    }
    if (rgba) { if (w) *w = iw; if (h) *h = ih; }
    return rgba;
}

unsigned char *image_read(const char *path, int *w, int *h) {
    size_t n = 0;
    void *data = path ? SDL_LoadFile(path, &n) : NULL;
    if (!data) return NULL;
    unsigned char *px = image_decode(data, (int)n, w, h);
    SDL_free(data);
    return px;
}

static SDL_Surface *image__surface(unsigned char *px, int w, int h);
SDL_Surface *image_surface_mem(const void *data, size_t n) {
    int w = 0, h = 0;
    unsigned char *px = image_decode(data, (int)n, &w, &h);   // (first: w and h are set by it)
    return image__surface(px, w, h);
}
SDL_Surface *image_surface(const char *path) {
    int w = 0, h = 0;
    unsigned char *px = image_read(path, &w, &h);
    return image__surface(px, w, h);
}
static SDL_Surface *image__surface(unsigned char *px, int w, int h) {
    if (!px) return NULL;
    SDL_Surface *s = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32);
    for (int y = 0; s && y < h; y++) memcpy((unsigned char *)s->pixels + (size_t)y * s->pitch, px + (size_t)y * w * 4, (size_t)w * 4);
    image_release(px);
    return s;
}

typedef struct { unsigned char *p; size_t n, cap; } image__buf;
static void image__put(void *ctx, void *data, int size) {
    image__buf *b = ctx;
    if (size <= 0) return;
    if (b->n + (size_t)size > b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 65536;
        while (cap < b->n + (size_t)size) cap *= 2;
        unsigned char *q = realloc(b->p, cap);
        if (!q) return;
        b->p = q; b->cap = cap;
    }
    memcpy(b->p + b->n, data, (size_t)size);
    b->n += (size_t)size;
}
static const char *image__kind(const char *path) {   // a path's extension, or the kind itself ("png")
    const char *dot = strrchr(path ? path : "", '.');
    return dot ? dot + 1 : path ? path : "";
}

unsigned char *image_encode(const char *kind, const void *rgba, int w, int h, int stride, int quality, size_t *out_n) {
    if (!rgba || w < 1 || h < 1 || !out_n) return NULL;
    kind = image__kind(kind);
    if (quality <= 0 || quality > 100) quality = 85;
    const unsigned char *px = rgba;
    unsigned char *packed = NULL;
    if (stride && stride != w * 4) {      // (rows apart: packed first)
        packed = malloc((size_t)w * h * 4);
        if (!packed) return NULL;
        for (int y = 0; y < h; y++) memcpy(packed + (size_t)y * w * 4, px + (size_t)y * stride, (size_t)w * 4);
        px = packed;
    }
    image__buf b = { 0 };
    int ok = 0;
    if (!SDL_strcasecmp(kind, "qoi")) ok = koi_write_qoi_to_func(image__put, &b, w, h, 4, px);
    else if (!SDL_strcasecmp(kind, "jpg") || !SDL_strcasecmp(kind, "jpeg")) ok = stbi_write_jpg_to_func(image__put, &b, w, h, 4, px, quality);
    else if (!SDL_strcasecmp(kind, "bmp")) ok = stbi_write_bmp_to_func(image__put, &b, w, h, 4, px);
    else if (!SDL_strcasecmp(kind, "tga")) ok = stbi_write_tga_to_func(image__put, &b, w, h, 4, px);
    else if (!SDL_strcasecmp(kind, "pug")) {   // (its colour a JPG, its alpha a grey PNG, then the footer)
        ok = stbi_write_jpg_to_func(image__put, &b, w, h, 4, px, quality);
        size_t color = b.n;
        unsigned char *a = malloc((size_t)w * h);
        if (ok && a) {
            for (int i = 0; i < w * h; i++) a[i] = px[i * 4 + 3];
            ok = stbi_write_png_to_func(image__put, &b, w, h, 1, a, w);
            size_t alpha = b.n - color;
            unsigned char foot[12] = { (unsigned char)color, (unsigned char)(color >> 8), (unsigned char)(color >> 16), (unsigned char)(color >> 24),
                                       (unsigned char)alpha, (unsigned char)(alpha >> 8), (unsigned char)(alpha >> 16), (unsigned char)(alpha >> 24),
                                       'p', 'u', 'g', '1' };
            image__put(&b, foot, 12);
        } else ok = 0;
        free(a);
    } else if (!SDL_strcasecmp(kind, "png")) ok = stbi_write_png_to_func(image__put, &b, w, h, 4, px, w * 4);
    free(packed);
    if (!ok || !b.n) { free(b.p); return NULL; }
    *out_n = b.n;
    return b.p;
}

bool image_write(const char *path, const void *rgba, int w, int h, int stride, int quality) {
    size_t n = 0;
    unsigned char *bytes = image_encode(path, rgba, w, h, stride, quality, &n);
    bool ok = bytes && SDL_SaveFile(path, bytes, n);
    free(bytes);
    return ok;
}

unsigned char *image_deflate(const void *data, int n, int *out_n) {
    return stbi_zlib_compress((unsigned char *)data, n, out_n, 8);
}
unsigned char *image_inflate(const void *data, int n, int *out_n) {
    return (unsigned char *)stbi_zlib_decode_malloc((const char *)data, n, out_n);
}
void image_release(unsigned char *rgba) { stbi_image_free(rgba); }

// (stb_image's own, not to reach the units after this one)

bool image_write_png(const char *path, const void *rgba, int w, int h, int stride) {
    SDL_Surface *sf = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, (void *)rgba, stride);
    bool ok = sf && SDL_SavePNG(sf, path);   // (as before: shots and the tests' reference pictures stay the same bytes)
    SDL_DestroySurface(sf);
    return ok;
}
#undef STB_IMAGE_STATIC
#undef STB_IMAGE_IMPLEMENTATION
#undef STBI_ONLY_PNG
#undef STBI_ONLY_JPEG
#undef STBI_ONLY_BMP
#undef STBI_ONLY_TGA
#undef STBI_ONLY_GIF
#undef STBI_NO_STDIO

// (and the macros stb_image defines inside: none reaches the next unit)
#undef FAST_BITS
#undef STBIDEF
#undef STBI_ASSERT
#undef STBI_EXTERN
#undef STBI_FREE
#undef STBI_HAS_LROTL
#undef STBI_INCLUDE_STB_IMAGE_H
#undef STBI_MALLOC
#undef STBI_MAX_DIMENSIONS
#undef STBI_NOTUSED
#undef STBI_NO_BMP
#undef STBI_NO_GIF
#undef STBI_NO_HDR
#undef STBI_NO_JPEG
#undef STBI_NO_PIC
#undef STBI_NO_PNG
#undef STBI_NO_PNM
#undef STBI_NO_PSD
#undef STBI_NO_SIMD
#undef STBI_NO_TGA
#undef STBI_NO_ZLIB
#undef STBI_REALLOC
#undef STBI_REALLOC_SIZED
#undef STBI_SIMD_ALIGN
#undef STBI_SSE2
#undef STBI_THREAD_LOCAL
#undef STBI_VERSION
#undef STBI__BYTECAST
#undef STBI__CASE
#undef STBI__COMBO
#undef STBI__HDR_BUFLEN
#undef STBI__IDCT_1D
#undef STBI__MARKER_none
#undef STBI__PNG_TYPE
#undef STBI__RESTART
#undef STBI__X64_TARGET
#undef STBI__X86_TARGET
#undef STBI__ZFAST_BITS
#undef STBI__ZFAST_MASK
#undef STBI__ZNSYMS
#undef dct_bfly32o
#undef dct_const
#undef dct_interleave16
#undef dct_interleave8
#undef dct_long_mac
#undef dct_long_mul
#undef dct_pass
#undef dct_rot
#undef dct_trn16
#undef dct_trn32
#undef dct_trn64
#undef dct_trn8_16
#undef dct_trn8_32
#undef dct_trn8_8
#undef dct_wadd
#undef dct_widen
#undef dct_wsub
#undef stbi__DNL
#undef stbi__EOI
#undef stbi__SOF
#undef stbi__SOF_progressive
#undef stbi__SOI
#undef stbi__SOS
#undef stbi__de_iphone_flag
#undef stbi__div16
#undef stbi__div4
#undef stbi__err
#undef stbi__errpf
#undef stbi__errpuc
#undef stbi__f2f
#undef stbi__float2fixed
#undef stbi__float2int
#undef stbi__fsh
#undef stbi__unpremultiply_on_load
#undef stbi__vertically_flip_on_load
#undef stbi_inline
#undef stbi_lrot
