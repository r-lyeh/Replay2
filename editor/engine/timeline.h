// timeline.h: a play session's time (docs/DESIGN.md §7): ticks, snapshots, the input log, seeking, replays.
//
//   A session starts at tick 0 with a snapshot of the world. Each tick runs the systems once (1/60 s); every
//   30 ticks (0.5 s of game time) another snapshot is taken. Keys given to the game are logged with the tick
//   they came before. So any tick can be reached again: restore the last snapshot before it, then run the
//   ticks from there with the logged keys (the systems are deterministic, and keep their state in the world).
//   That is seeking (the editor's timeline: scrub, rewind) and replaying (a log saved to a file and run again,
//   here or on another machine, must give the same world: the same world_hash).
//   Going on from a tick before the furthest one (a key, or a tick, after seeking back) starts a new branch:
//   the log and snapshots after it are dropped.
#pragma once
#include "world.h"
#include "code.h"
#include <stdint.h>

typedef struct timeline timeline;
typedef struct tl_input { int64_t tick; char key[32]; bool down; int player; } tl_input;

#define TL_DT (1 / 60.0)                  // a tick
enum { TL_SNAP_EVERY = 30 };              // ticks between snapshots

timeline *tl_new(world *w, code *c);      // neither owned
void      tl_free(timeline *);
struct net;
void      tl_set_net(timeline *, struct net *);   // a session joined or hosted (net.h), taken: freed at tl_end; NULL: left
struct net *tl_net(timeline *);           // NULL: none (or it ended: said in the Log, and the game goes on alone)
code     *tl_code(timeline *);
void      tl_begin(timeline *);           // a session: tick 0, its snapshot, an empty log
void      tl_end(timeline *);             // no session: snapshots and log dropped
bool      tl_active(timeline *);
void      tl_key(timeline *, const char *key, bool down, int player);   // to the game now, logged at this tick
void      tl_tick(timeline *);            // one tick (branching first if behind the furthest)
void      tl_ticks(timeline *, int n);    // n of them (online and looked back: the game's; the world still shows the tick looked at)
void      tl_seek(timeline *, int64_t tick);   // the world as it was at that tick (0..tl_last). Online the game goes on
                                          // meanwhile (the last minute is kept); tl_last or more: back in it
void      tl_look(timeline *);            // online: the world held at this tick, to look at, while the game goes on
bool      tl_looking(timeline *);         // (online) an earlier tick is shown
int64_t   tl_now(timeline *);             // ticks run
int64_t   tl_last(timeline *);            // the furthest tick of this branch
int       tl_snaps(timeline *);
size_t    tl_bytes(timeline *);           // the snapshots' memory
int       tl_inputs(timeline *);
const tl_input *tl_input_at(timeline *, int i);
int       tl_journal(timeline *);         // the journal's entries: writes from outside the ticks (editor edits,
                                          // files pulled), at the tick they came before, re-applied by seeks and replays

// replay files (JSON5): { world: "pong", ticks: 600, hash: "9f3a...", inputs: [[tick, "key", down, player], ...],
//   journal: [[tick, "set", path, kind, value] | [tick, "unset", path, kind] | [tick, "add" | "remove", path], ...] }
bool      tl_save(timeline *, const char *path, const char *world_name);   // the log up to now, and the hash now
// a session from a file's log, run to its tick count. -> the hash expected (*expected) and the one got (*got)
bool      tl_replay(timeline *, const char *path, uint64_t *expected, uint64_t *got, char *err, int errcap);
bool      tl_replay_open(timeline *, const char *path, uint64_t *expected, char *err, int errcap);   // the same, at tick 0: then
bool      tl_replay_tick(timeline *);     // a tick at a time, as played (drawn, heard: a video of it); false: no more
void      tl_hash_text(uint64_t h, char out[17]);
