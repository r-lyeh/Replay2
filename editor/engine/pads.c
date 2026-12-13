// pads.c - gamepads as keys (pads.h)
#include "pads.h"
#include <string.h>

enum { PADS = 4 };
static struct { SDL_Gamepad *g; SDL_JoystickID id; bool dir[4], trig[2]; } P[PADS];   // dir: up down left right

static int slot_of(SDL_JoystickID id) { for (int i = 0; i < PADS; i++) if (P[i].g && P[i].id == id) return i; return -1; }

static const char *button(int b) {
    switch (b) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return "pad a";
    case SDL_GAMEPAD_BUTTON_EAST: return "pad b";
    case SDL_GAMEPAD_BUTTON_WEST: return "pad x";
    case SDL_GAMEPAD_BUTTON_NORTH: return "pad y";
    case SDL_GAMEPAD_BUTTON_START: return "pad start";
    case SDL_GAMEPAD_BUTTON_BACK: return "pad back";
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return "pad lb";
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return "pad rb";
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return "pad ls";
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return "pad rs";
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return "pad up";
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return "pad down";
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return "pad left";
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return "pad right";
    }
    return NULL;
}

// a held state that changed: told (with hysteresis: on past 1/2, off under 1/3)
static void level(bool *held, int v, const char *name, int player, pads_fn fn, void *user) {
    bool now = *held ? v > 32767 / 3 : v > 32767 / 2;
    if (now != *held) { *held = now; fn(name, now, player, user); }
}

bool pads_event(const SDL_Event *ev, pads_fn fn, void *user) {
    switch (ev->type) {
    case SDL_EVENT_GAMEPAD_ADDED: {
        if (slot_of(ev->gdevice.which) >= 0) return true;
        for (int i = 0; i < PADS; i++)
            if (!P[i].g) {
                memset(&P[i], 0, sizeof P[i]);
                if ((P[i].g = SDL_OpenGamepad(ev->gdevice.which))) {
                    P[i].id = ev->gdevice.which;
                    SDL_Log("pad %d: %s", i + 1, SDL_GetGamepadName(P[i].g));
                }
                break;
            }
        return true;
    }
    case SDL_EVENT_GAMEPAD_REMOVED: {
        int s = slot_of(ev->gdevice.which);
        if (s < 0) return true;
        static const char *dirs[4] = { "pad up", "pad down", "pad left", "pad right" };   // (let go of what it held)
        for (int d = 0; d < 4; d++) if (P[s].dir[d]) fn(dirs[d], false, s + 1, user);
        if (P[s].trig[0]) fn("pad lt", false, s + 1, user);
        if (P[s].trig[1]) fn("pad rt", false, s + 1, user);
        SDL_CloseGamepad(P[s].g);
        memset(&P[s], 0, sizeof P[s]);
        return true;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: case SDL_EVENT_GAMEPAD_BUTTON_UP: {
        int s = slot_of(ev->gbutton.which);
        const char *name = button(ev->gbutton.button);
        if (s >= 0 && name) fn(name, ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN, s + 1, user);
        return true;
    }
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        int s = slot_of(ev->gaxis.which), v = ev->gaxis.value;
        if (s < 0) return true;
        switch (ev->gaxis.axis) {
        case SDL_GAMEPAD_AXIS_LEFTX: level(&P[s].dir[2], -v, "pad left", s + 1, fn, user); level(&P[s].dir[3], v, "pad right", s + 1, fn, user); break;
        case SDL_GAMEPAD_AXIS_LEFTY: level(&P[s].dir[0], -v, "pad up", s + 1, fn, user); level(&P[s].dir[1], v, "pad down", s + 1, fn, user); break;
        case SDL_GAMEPAD_AXIS_LEFT_TRIGGER: level(&P[s].trig[0], v, "pad lt", s + 1, fn, user); break;
        case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: level(&P[s].trig[1], v, "pad rt", s + 1, fn, user); break;
        }
        return true;
    }
    }
    return false;
}

void pads_quit(void) { for (int i = 0; i < PADS; i++) if (P[i].g) { SDL_CloseGamepad(P[i].g); P[i].g = NULL; } }
