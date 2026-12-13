// dialog.h: .dialog files (Replay's runtime/dialog.lua): conversations with a character, the dialog plugin's
// format, read and run by games (rp_dialog_* in code.c):
//
//     0 Hi! Is this your first visit? [1,2]   line 0: said; the player picks line 1 or 2
//     1 Yes, I just arrived -> 3              a line, then line 3 (a choice: picking it goes there)
//     3 Awesome! Have fun!                    no arrow: the talk ends after it
//     12 Please! -> 5                         back to an earlier line: the talk ends; the next one starts at 5
//     13 Oh hi -> 13                          leads to itself: the talk ends, and the next starts here
//     --                                      the end of a conversation (a scene): a line past it starts the next talk
//     #monster It is said... {...} Scary!     the answer to "Tell me more about monster" (once the player knows #monster)
//
// In a line: #word (a topic: the player learns it on hearing it), :name: (an emote), {...} (three dots, slowly),
// {wait 2} (2 s), // a comment. The talk's state is a value object (kept in the world: it saves and rewinds):
//   { at: line n | "#topic" | "?" (the player's questions), part, typed, shown, wait, pick, start, known: { topic: true },
//     emote, done }
#pragma once
#include <stdbool.h>
#include "value.h"

enum { DLG_TEXT, DLG_EMOTE, DLG_WAIT, DLG_TOPIC };
typedef struct dlg_part { int kind; char *text; double wait; } dlg_part;   // text: the words, the emote's, the topic's
typedef struct dlg_line {
    int n, row, scene, next;              // next: -1 none
    int *choices, nchoices;               // (NULL: no choices)
    char *topic;                          // a #topic's answer: its name (n: -1)
    dlg_part *parts; int nparts;
} dlg_line;
typedef struct dialog { dlg_line *lines; int nlines; int start; char err[200]; } dialog;

bool dialog_parse(dialog *d, const char *text);
void dialog_free(dialog *d);
const dlg_line *dialog_line(const dialog *d, int n);
const dlg_line *dialog_topic(const dialog *d, const char *name);
// running a talk (st: a value object)
void dialog_begin(const dialog *d, value *st);
bool dialog_update(const dialog *d, value *st, double dt, double cps);   // typing it out: true while typing
bool dialog_typing(const dialog *d, value *st);                          // still typing the line?
void dialog_typed(const dialog *d, const value *st, char *out, int cap); // the text shown so far
int  dialog_choices(const dialog *d, const value *st, char texts[][160], int max);   // -1: none (the line just goes on)
void dialog_finish(const dialog *d, value *st);
bool dialog_advance(const dialog *d, value *st);                         // false: the talk ended
