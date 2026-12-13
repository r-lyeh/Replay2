// code.h: a world's systems, in C² and C (docs/DESIGN.md §7, docs/SYSTEMS.md).
//
//   A system is a folder of the world's systems/ folder with a system.c2 (or system.c) in it, compiled by C²
//   (editor/engine/3rd/c2) into code of its own: a C² instance each, with its own memory (an arena), sandboxed (it
//   writes no files, starts no programs), deterministic (the same results on every machine). It reaches the
//   world through the rp_* functions (editor/engine/c2/replay.c2, replay.h) and defines what it does:
//     const char *requires(void)                     the components a node needs for run ("transform vel")
//     void run(rp_world *w, rp_node *n, double dt)   once a tick for each node that has them, in tree order
//     void tick(rp_world *w, double dt)              once a tick (before run)
//     void on_key(rp_world *w, const char *key, bool down, int player)   a key ("w", "space", "up")
//   Systems tick in the order the /systems node's order component lists them (systems/order.json5), then
//   the others, by name. Code they share goes in the world's lib/ folder, as C² modules (`#import "space"`:
//   lib/space.c2); saving one there compiles every system again.
//   Saved while the game runs, a system compiles again and goes on with the world as it is; one that doesn't
//   compile keeps its last code. A crash (a bad pointer, a division by zero) stops that system, not the
//   engine: its writes of that call are dropped, the log says where, and it runs again once it compiles.
#pragma once
#include "world.h"

typedef struct code code;

typedef enum { SYS_NEW, SYS_OK, SYS_ERROR, SYS_CRASHED } sys_state;   // ERROR: doesn't compile (the last code runs, if any)
typedef struct code_system {
    char name[64];
    char file[1024];                      // systems/<name>/system.c2
    sys_state state;
    bool loaded;                          // has code that runs
    char requires[256];
    char message[2048];                   // the compile errors, or what the crash was
    double compile_ms;
    int compiles;                         // how many times it compiled
    double tick_ms, tick_peak;            // its tick (and runs) lately: an average (the last ~second), the most in it
} code_system;

code *code_new(world *w);                 // the systems of the world's folder (world_dir), compiled
void  code_free(code *);
int   code_poll(code *);                  // new, changed or removed systems: compiled again. -> how many compiled
// a system's text as the editor has it, unsaved: compiled in place of its file's until code_texts_clear (Play uses
// what's in the editor; nothing is written). file: any path to the system's file. Its next poll compiles it again
void  code_set_text(code *, const char *file, const char *text);
void  code_add_symbols(void *c2);       // the rp_* functions, given to a C² of yours (a C2 *: checking a system's text)
int   code_texts_clear(code *);           // back to the files (those that had a text compile again). -> how many there were

// breakpoints (C²'s debugger, systems compiled with it): a line of a system's file; its tick stops there. Stopped,
// the host's loop runs (code_break_loop: frames drawn, no ticks) until code_break_go: 1 continue, 2 into (the next
// statement), 3 over (the next at this depth), 4 out (once this function returned). While stopped nothing compiles.
void code_break_loop(code *, void (*loop)(void *ud), void *ud);
bool code_break_set(code *, const char *file, int line, bool on);   // file: any path to it (its systems/ part counts)
bool code_break_has(code *, const char *file, int line);
int  code_breaks(code *, const char *file, int *lines, int max);
bool code_stopped(code *, char *file, int cap, int *line);           // stopped at a breakpoint (or a step)? where
bool code_break_waiting(code *);                                     // stopped, not told to go yet (the host's loop runs while so)
void code_break_go(code *, int how);
void code_break_release(code *);         // stopped: on, and no stops until code_break_hold (the tick to its end: Stop, Step)
void code_break_hold(code *);
bool code_break_released(code *);
void code_interrupt(int ctx);             // from the main thread: the system's call going on elsewhere (stage.h's rp_ctx) stopped at its next statement, as if it crashed
void code_interrupt_clear(int ctx);       // (it ended by itself)
struct net;
void code_net(code *, struct net *);      // the session this game is in (net.h), NULL: none: rp_online, rp_player... answer by it
void code_event(code *, const char *name, const char *data);   // an event given to every system's on_event, now
void code_rerun(code *, node_h root, double dt);   // that node's (and below) per-node systems once more, silent: a player's command replayed
void code_resting(code *);                // no world, only a folder of files shown: its systems not looked for
void code_threaded(void);                 // systems run on several threads: once, before them
void code_thread_begin(void);             // a thread that will run systems (the stage, a worker): first
void code_thread_end(void);               // a worker thread done with systems (before it ends)
bool code_break_local_set(code *, int i, const char *text);          // the i-th of those lines' variable, a number or true / false (false: can't)
// the console while stopped: a line with the stopped function's variables, read and changed, as well as w and n; the file's own types too
// (not its functions nor what it keeps between calls). false: an error, in out
bool code_break_eval(code *, const char *line, node_h n, char *out, int cap);
int  code_break_locals(code *, char *out, int cap);                  // the stopped function's variables, "hp = 75" a line
// the probe: what a system's file did in the last tick (its node graph's wires). Asked for each frame it's shown: recorded
// from then on, until nobody asks for 2 s. text: what's shown (its layout lines, //@node..., may differ) -> 1 recorded, 0 nothing yet, -1 what
// runs is another text (its lines wouldn't match). A line's runs, a variable's value there ("0.5"), its i-th ("dt = 0.5")
unsigned code_text_hash(const char *text, size_t len, int **ann, int *nann);
int  code_probe(code *, const char *file, const char *text, int len);
int  code_probe_count(code *, const char *file, int line);
bool code_probe_value(code *, const char *file, int line, const char *name, char *out, int cap);
bool code_probe_local(code *, const char *file, int line, int i, char *out, int cap);
void code_probe_clear(code *);
bool code_break_same(const char *a, const char *b);                  // two paths to the same system's file
// they follow their statements (a file changed: each goes to the nearest line with its text), and can be kept:
int  code_break_count(code *);
void code_break_follow(code *, const char *file);                    // (its file changed: done by code_poll; tests)
bool code_break_at(code *, int i, char *abs, int cap, int *line);    // the i-th: its file (full path), its line
int  code_break_version(code *);                                     // changes when one's set, taken off or moved

// go to definition: where name is declared in text (a byte offset, or -1): the nearest declaration at or before `before` (a local
// hides a global), else the first after; -1 before means the first. code_word_at: the identifier at a byte offset, into out, and
// its start (-1 none). code_engine_dir: editor/engine/c2 (replay.h, replay.c2), code_lib_dir: the world's lib/, or NULL.
int  code_definition(const char *text, const char *name, int before);
int  code_word_at(const char *text, int at, char *out, int cap);
const char *code_engine_dir(code *);
const char *code_lib_dir(code *);
// the editor's: systems found, not compiled until code_compile (Play compiles the rest; the editor compiles one a
// frame while nobody's busy; a system's code opened compiles it). Changed ones compile again at once, as always.
code *code_new_lazy(world *w);
int   code_compile(code *, int max);       // up to max waiting ones compiled (-1: all). -> how many
int   code_pending(code *);               // how many wait
bool  code_compile_one(code *, const char *name);   // that one, if it waits
void  code_tick(code *, double dt);       // every system, once
void  code_key(code *, const char *key, bool down, int player);
void  code_reset(code *);                 // the game's clock back to 0 (a new play)
double code_time(code *);
void  code_set_time(code *, double t);    // the game's clock (rp_time): the timeline sets it a tick at a time
void  code_let_save(bool on);              // off: rp_save writes nothing (an assistant's headless editor: the saves are the player's)
void  code_quiet(code *, bool on);        // rp_log says nothing (re-running ticks already run once)
void  code_detached(code *, bool on);     // no editor for it (a game played unseen: a thumbnail): rp_editor says "", rp_point_at and rp_memo do nothing
void  code_saves(code *, const char *dir); // rp_save / rp_load use this folder's .saves/, not the world's (tests; NULL: back)
char *code_setting(code *, const char *name);   // an option of ours kept with the player's (JSON5, free it. NULL: none)
void  code_setting_put(code *, const char *name, const char *json5);
void  code_settings(code *);              // a game someone plays (after tl_begin): the keys they rebound and their options, as they left them
                                          // (.saves/_settings.json5), and kept from now on. Without it: neither (tests, --headless, replays)
void  code_settings_net(code *);          // (the timeline's: online, our own keys as the player we are there)
void  code_threads(int n);                 // systems compiled at once, at most (0: one a CPU; 1: one at a time, the default for now)
void  code_set_world(code *, world *w);   // another world of the same folder (the systems are the same: tests)
// the console: a line of C² on the world, with w the world and n a node: an expression (its value into out:
// rp_num(n, "transform.x") -> 120) or statements (rp_set_num(n, "vel.x", 500);). false: out has the error
bool  code_eval(code *, const char *line, node_h n, char *out, int cap);
bool  code_eval_kept(code *, const char *line, node_h n, char *out, int cap);   // the same, for a line run each frame: kept compiled, whatever the console runs
int   code_count(code *);
const code_system *code_at(code *, int i);   // in tick order
const code_system *code_find(code *, const char *name);

// the editor, as systems hear it: what happened (their on_editor(w, what, data)); what rp_editor answers (fn: "state",
// "selected", "file", "line", "text"); where rp_point_at points (a part: "play", "game", "tree", "props", "timeline",
// "code"; and the card's note), cleared on a world's change
void code_editor(code *, const char *what, const char *data);
void code_editor_info(const char *(*fn)(void *ud, const char *what), void *ud);
bool code_point(char *part, int pcap, char *note, int ncap);
void code_point_clear(void);
