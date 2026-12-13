// editor.h: the editor (docs/DESIGN.md §9), on our widgets (editor/ux), in the engine's window and renderer.
// Scene (the world's tree), Viewport (the world drawn; a click selects), Inspector (the selected node's
// components, edited; a system's state), Log; Save, Undo, Redo (Ctrl S, Ctrl Z, Ctrl Y / Ctrl Shift Z); the
// Style screen. M2: Play, Pause, Step, Stop (F5 plays and stops): while it plays the keys are the game's, and
// what the systems and edits change is taken back by Stop (one undo step, "play": Redo brings it back).
// M3: the timeline under the viewport while a session lasts: scrub (any tick, back or forth), back to the start,
// speed, save the session's replay; playing on from a tick behind the furthest is a new branch.
#pragma once
#include "render/rd.h"
#include "engine/world.h"
#include "engine/code.h"
#include "engine/timeline.h"
#include "engine/assets.h"
#include "engine/draw2d.h"

typedef struct editor editor;
typedef struct SDL_Window SDL_Window;
typedef union SDL_Event SDL_Event;

editor *editor_create(rd_backend *rd, SDL_Window *win);
void    editor_destroy(editor *);
void    editor_set_world(editor *, world *w);                  // the world it shows and edits (not owned)
void    editor_set_timeline(editor *, timeline *t);            // its systems and their time (not owned): Play runs them
void    editor_set_assets(editor *, assets *a);               // its pictures (not owned): picking images
typedef enum { PLAY_STOPPED, PLAY_RUNNING, PLAY_PAUSED } play_state;
extern bool editor_thumbs_on;              // the game's picture taken 3 s into a play when it has none (default true)
bool editor_thumb_wanted(editor *e);      // this frame's game view wanted (once a play): read it, editor_thumb_take
void editor_thumb_take(editor *e, const uint8_t *rgba, int w, int h);   // -> replay.ini [thumbnails] (thumbs.h)
const char *editor_take_thumb_job(editor *e);   // a game's folder whose picture was asked for again (NULL: none)
const char *editor_ini(editor *e);              // replay.ini's path
extern bool editor_autoplay_on;            // a world opened in the editor starts playing (default true; --stopped: false)
play_state editor_play_state(editor *);
void    editor_play(editor *, play_state to);              // Play (from stopped: a new session), Pause, Stop
int     editor_take_steps(editor *);                       // ticks asked for by Step (paused), since the last call
double  editor_speed(editor *);                            // the timeline's speed: 0.25 .. 4
bool    editor_event(editor *, const SDL_Event *);          // false: quit
// builds the UI; *game_w, *game_h: the viewport's size in pixels (what the game target should be)
void    editor_frame(editor *, float dt, rd_target game, int *game_w, int *game_h);
void    editor_shell_draw(editor *, rd_target t);          // after editor_frame: the editor's frame drawn into t (the window's size in pixels)
void    editor_rec(editor *, rd_target window, rd_target game);   // after it: REC's screenshot or video, this frame of it (rec.h)
void    editor_log(editor *, int level, const char *text); // 0 trace .. 4 error
void    editor_style(editor *);                            // opens the Style screen
node_h  editor_selected(editor *);
draw2d_view editor_view(editor *);         // how the viewport draws the world: the selection, the editor's camera
void    editor_select(editor *, const char *path);
void    editor_browse(editor *, const char *where);
const char *editor_take_world(editor *);
bool editor_video(editor *, const char *file, double from, double to, int w, int h, char *said, int cap);   // this play as an .mp4, made by another process (from .. to, seconds; to 0: its end; w 0: its own shape); false: said why
int  editor_video_state(editor *, char *said, int cap);         // 0 none yet, 1 under way (said: how far), 2 done, 3 failed
bool editor_watch(editor *, const char *address);            // joined only to look on (NULL: whoever hosts it on this network)
bool editor_net(editor *, bool host, const char *address);   // the game hosted (address: a port, NULL: its own), or joined (NULL: whoever hosts it on this network)
void editor_ask_world(editor *, const char *dir);   // opened as the menu does: unsaved changes asked about first
const char *editor_parts(editor *);        // where the last editor_frame's time went, if it was long ("" else)
void editor_working(editor *, bool opening, bool thumbing, double ours);   // what's going on beside: a world being opened, a picture taken; and how many seconds of the last frame were this program's work (its busy line)
void    editor_open_file(editor *, const char *folder, const char *file);   // a file outside any world: opened, its folder shown                    // a world the menu asked to open (once), else NULL             // the Assets panel at a folder or file of assets/ ("rocks/big.png")
void    editor_save(editor *);
void    editor_undo(editor *);
void    editor_redo(editor *);
