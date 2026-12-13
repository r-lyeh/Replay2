// 3rdlib.c: the libraries that come as a header each, compiled: this file, ufbx.c and Monocypher's two make 3rd.lib / lib3rd.a,
// built once (Make.bat, Makefile), optimized whatever replay2 itself is built with, and linked by it as c2.lib is: the engine's
// own sources include their headers only, and their macros and names stay in here. SDL3 is a library of its own.
// What's defined before a header here and changes what it declares is defined before it in the engine's source too.

// pictures (image.c): stb_image, stb_image_write (public domain), koi (QOI, public domain), tiny_webp (WebP, BSD-3)
#include <limits.h>                       // (koi_image.h uses INT_MAX without it)
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_ONLY_TGA
#define STBI_ONLY_GIF
#define STBI_NO_STDIO                     // (read by SDL: UTF-8 paths on every system)
#include "3rd/stb/stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "3rd/stb/stb_image_write.h"
#define KOI_IMAGE_IMPLEMENTATION
#define KOI_NO_STDIO
#include "3rd/koi/koi_image.h"
#define KOI_IMAGE_WRITE_IMPLEMENTATION
#define KOI_WRITE_NO_STDIO
#include "3rd/koi/koi_image_write.h"
#if defined(_MSC_VER) && !defined(__clang__)
#pragma optimize("", off)                 // (tiny_webp is functions of thousands of lines, all of them forced inline: MSVC's optimizer may take many minutes)
#endif
#define twp_IMPLEMENTATION
#include "3rd/webp/tiny_webp.h"
#if defined(_MSC_VER) && !defined(__clang__)
#pragma optimize("", on)
#endif

// text (font.c): stb_truetype (public domain)
#define STB_TRUETYPE_IMPLEMENTATION
#include "3rd/stb/stb_truetype.h"

// models (meshes.c): cgltf (MIT); ufbx is a file of its own
#define CGLTF_IMPLEMENTATION
#include "3rd/cgltf/cgltf.h"

// sounds (sound_file.c): dr_wav, dr_mp3, dr_flac (public domain / MIT-0), stb_vorbis (public domain)
#define DR_WAV_IMPLEMENTATION
#include "3rd/dr_libs/dr_wav.h"
#define DR_MP3_IMPLEMENTATION
#include "3rd/dr_libs/dr_mp3.h"
#define DR_FLAC_IMPLEMENTATION
#include "3rd/dr_libs/dr_flac.h"
#define STB_VORBIS_NO_PUSHDATA_API
#include "3rd/stb/stb_vorbis.c"

// videos (video.c): minih264 (CC0). Last: what it defines breaks the system's headers
#define H264E_MAX_THREADS 0
#define H264E_SVC_API 0
#define H264E_ENABLE_DENOISE 0
#define MINIH264_IMPLEMENTATION
#include "3rd/minih264/minih264e.h"
