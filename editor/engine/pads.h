// pads.h - gamepads as keys: SDL's gamepad events turned into key names ("pad a", "pad left"...) for the
// timeline (tl_key), so pads record, rewind and replay like the keyboard. Pad n (in the order connected) is
// player n. The left stick and the d-pad both give pad up/down/left/right (past half way, back under a third);
// the triggers pad lt / pad rt.
#pragma once
#include <SDL3/SDL.h>
#include <stdbool.h>

typedef void (*pads_fn)(const char *key, bool down, int player, void *user);
bool pads_event(const SDL_Event *ev, pads_fn fn, void *user);   // true: it was a pad's (handled)
void pads_quit(void);
