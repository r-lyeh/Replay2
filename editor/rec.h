// rec.h: the REC button's work (the title bar's last): a screenshot, or a video of what's on the screen as it goes by, as
// Replay's editor/rec.h. (Play > Save a video is another thing: a play run again, unseen, every tick of it: editor_video.)
//
//   Screenshot: the next frame, into the world's .saves/shots/<game>_20270131_001.png and .jpg, a shutter's click (editor/camera.wav), the
//               picture on the clipboard.
//   Video:      into .saves/videos/, named as those: frames at the rate chosen, encoded on a thread of their own (video.h: .mp4, H.264 and AAC, no ffmpeg), the sound what's
//               heard; its path on the clipboard once it's written. A frame that's late, or that the encoder had no time for: the one
//               before it held longer, so the length and the sound stay right.
#pragma once
#include "render/rd.h"
#include <stdbool.h>

typedef struct rec_set { bool editor, mouse, overlay, audio; int fps; } rec_set;   // what goes in: the editor round the game, the pointer, the
extern rec_set REC;                        // selection, grid and gizmos over the game, the sound; frames a second
typedef struct rec_view { float mx, my; float x, y, w, h; } rec_view;   // in the window's pixels: the mouse, the game view
bool rec_on(void);                         // a video being recorded
bool rec_busy(void);                       // its end still being written
void rec_shot(void);                       // (taken the frame after the next: the menu gone by then)
void rec_start(void);
void rec_stop(void);
bool rec_plain(void);                      // the game view to be drawn without what's the editor's (while one's taken, `overlay` off)
void rec_frame(rd_backend *rd, rd_target window, rd_target game, const rec_view *v, const char *world, const char *name);   // each frame, once drawn
void rec_name(const char *world, const char *name, const char *ext, char *out, size_t cap);   // a new file's (ext: "png", "mp4", "json5": a replay), its folder made; world: its folder
int  rec_poll(char *said, int cap);        // 1: saved (said: the file), 2: it failed (why), 0: nothing new
void rec_end(void);                        // the program closing: what's being recorded finished, waited for
