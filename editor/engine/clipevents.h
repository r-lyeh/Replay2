// clipevents.h: events at a clip's times (a footstep, a hit): beside a model, <file>@events.json5, for every node that
// plays it:
//   { fps: 30,                              // (if given: the times are frames; else seconds)
//     Run: [[4, "step", { foot: "left" }], [14, "step"]], "Kick x3": [[9, "hit"]] }
// and a node's own, its animator's `events`, the same. A sub-clip's are heard too when the clip it's cut from plays there.
// The tick (code.c) sends them to the systems (on_event) as the animator's t goes past them
#pragma once
#include <stdbool.h>
#include "value.h"
#include "meshes.h"

typedef struct clip_event { double t; const char *name; const value *data; } clip_event;   // t: seconds into the clip asked about
enum { CLIP_EVENTS = 128 };
char *clip_events_file(const char *model, char *out, int cap);    // its path
// a clip's events in v (either kind), in no order. -> how many (at most max)
int   clip_events_of(const value *v, const mesh_data *m, int clip, clip_event *out, int max);
// is an event at time e (of a clip len seconds long) passed between was and now? started: nothing was playing (or another
// clip). A jump (backwards, or much farther than a tick, dt, goes) only hears what's around where it lands
bool  clip_event_passed(double e, double len, bool loop, bool started, double was, double now, double dt);
// the editor's: one put at t of that clip in the model's file, or the one of that name nearest t taken off. false: not written (err)
bool  clip_event_edit(const char *model, const mesh_data *m, int clip, double t, const char *name, bool put, char *err, int cap);
