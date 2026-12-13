// atlas.h: texture atlases (Replay's plugins/atlaspacker): many pictures packed into one sheet, or the named parts of
// one picture (a "cut" atlas). The file, `<name>.atlas` (JSON5), next to the pictures it packs:
//
//     { sources: ["*.png", "rocks"], exclude: ["space.png"],         // what it packs (beside it: files, folders, *)
//       padding: 2, max_size: 2048, power_of_two: true,
//       image: "/assets/ships.atlas.png", w: 256, h: 128,             // the sheet (written with it)
//       frames: [{ name: "rocks/big", x: 0, y: 0, w: 96, h: 96 }, ...] }
//
// A frame's name: its picture's path beside the atlas, without the extension ("ship", "rocks/big"); an `image`
// component draws it with { value: "/assets/ships.atlas", frame: "rocks/big" } (or "big": a name's end).
// A cut atlas has no `sources`: `cut` names the picture (or `image` does), and its frames are parts of it
// (`games/LCD`: lcd.atlas). Packing: MaxRects (best short side fit), the biggest pictures first; with
// power_of_two the sides are 32, 64, 128...; without, the sheet is cut to what's used.
#pragma once
#include <stdbool.h>

enum { ATLAS_SOURCES = 32, ATLAS_EXCLUDE = 256 };
typedef struct atlas_frame { char name[128]; int x, y, w, h; } atlas_frame;
typedef struct atlas_def {
    char sources[ATLAS_SOURCES][256];     // beside the atlas: "ship.png", "rocks" (a folder: all of it), "*.png"
    int nsources;
    char exclude[ATLAS_EXCLUDE][256];     // left out (the same names as the frames', with the extension)
    int nexclude;
    int padding, max_size;
    bool power_of_two;
    char cut[256];                        // a cut atlas: its picture, beside it ("": a packed one)
    char image[512];                      // the sheet: "/assets/ships.atlas.png"
    int w, h;
    atlas_frame *frames;                  // (malloc'd: atlas_free)
    int nframes;
    char comment[1024];                   // the // lines the file starts with (kept when saved)
} atlas_def;

void  atlas_defaults(atlas_def *d);
bool  atlas_load(atlas_def *d, const char *path, char *err, int errcap);   // (frees what d had)
bool  atlas_save(const atlas_def *d, const char *path);                    // the text only
void  atlas_free(atlas_def *d);
bool  atlas_is_cut(const atlas_def *d);
// packs the sources into d->frames, d->w, d->h, d->image; the sheet's pixels in *rgba (RGBA8, malloc'd: free it).
// -> pictures packed (-1: an error, in err; some that didn't fit: packed what fits and says so in err)
int   atlas_pack(atlas_def *d, const char *atlas_path, unsigned char **rgba, char *err, int errcap);
// the pictures it would pack (their names beside the atlas, with extensions), excluded ones too: *out malloc'd
int   atlas_list(const atlas_def *d, const char *atlas_path, char (**out)[256], bool **excluded);
double atlas_sources_time(const atlas_def *d, const char *atlas_path);    // the newest of its pictures (seconds)
bool  atlas_write_png(const unsigned char *rgba, int w, int h, const char *path);
// a cut atlas: every patch of its picture that shows (touching pixels, transparent round them) a frame more,
// "seg1", "seg2"... (frames already there kept; a patch inside one isn't added). -> how many added
int   atlas_segments(atlas_def *d, const char *atlas_path, char *err, int errcap);
// a frame more (the engine's memory: a plugin can't realloc it), and one less
void  atlas_add_frame(atlas_def *d, const char *name, int x, int y, int w, int h);
void  atlas_remove_frame(atlas_def *d, int i);
// a path of the world ("/assets/x.png") as a file: world_dir + it
void  atlas_world_file(const char *atlas_path, const char *world_path, char *out, int cap);
// every .atlas under assets/ that packs: packed and written. -> how many
int   atlas_pack_all(const char *world_dir);
