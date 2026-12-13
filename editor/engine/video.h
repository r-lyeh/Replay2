// video.h: a video written as it's played: an .mp4 (H.264 pictures, AAC sound), what every player and site reads.
//
//   video *v = video_open("run.mp4", 1280, 720, 60, 48000, err, sizeof err);
//   video_picture(v, rgba);                // w x h, RGBA, the top row first: one a frame
//   video_sound(v, stereo, n);             // n pairs of floats (-1..1), at the rate given: what's heard meanwhile
//   bool ok = video_close(v);              // the file finished (false: it couldn't be written)
//
// The pictures: editor/engine/3rd/minih264 (public domain), constant work a frame, no thread of its own. The sound: an
// encoder of our own (AAC-LC, long windows, one step for the whole spectrum, about 190 kbps): enough for a game's.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct video video;
video *video_open(const char *path, int w, int h, int fps, int rate, char *err, int errcap);   // (w, h: made even; rate: 48000 or 44100)
bool   video_picture(video *, const uint8_t *rgba);
void   video_hold(video *, int n);        // the last picture, n frames longer (nothing to encode)
void   video_sound(video *, const float *stereo, int n);
bool   video_close(video *);
double video_seconds(const video *);      // how long it is so far
int64_t video_bytes(const video *);
