// world.h: the world (docs/DESIGN.md §6): a tree of nodes holding components, kept in columns.
//
//   Nodes: handles that say when they're stale (an index and a generation), a name, a parent, children in
//   order. Paths: "/objects/left" ("/" is the root).
//   Components: a kind each, by name. A kind with a schema (typed fields: numbers, booleans, interned
//   strings, colours) keeps its rows in blocks of 1024 that never move; a kind without one keeps a value
//   (editor/engine/value.h) a row. Every row has a version, bumped by each write: what changed is known without
//   comparing anything (the renderer, the timeline, saving).
//   Writes go through world_set / world_set_value: each one is recorded with what it replaced, in commits,
//   for undo and redo (a commit: the writes of one edit, as QRE's proposal groups them).
//   On disk: a folder a node, a <component>.json5 file a component (§6.4); saving writes only what changed.
#pragma once
#include "value.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct world world;
typedef struct { uint32_t idx, gen; } node_h;          // idx 0: none
#define NODE_NONE ((node_h){ 0, 0 })

// ---- schemas ----
typedef enum { F_F32, F_I32, F_BOOL, F_STR, F_RGBA, F_F64, F_I64, F_NODE } field_type;   // F_STR: an interned string id
                                          // (uint32); F_NODE: a node's path, kept as F_STR is (saved as the path)
typedef struct field {
    const char *name;
    field_type type;
    uint16_t offset;
    double def;                           // the default (numbers, booleans; F_RGBA: 0xRRGGBBAA)
    const char *def_s;                    // F_STR's default
    double lo, hi;                        // (the inspector's: a number's range, a slider; the same: none)
    const char *options;                  // (and a text's choices, "idle|chase|flee": a list to pick from; NULL: none)
} field;
enum { SCHEMA_FIELDS = 64 };
typedef struct schema {
    const char *name;
    int nfields;
    field fields[SCHEMA_FIELDS];
    uint16_t size;                        // a row's bytes
    bool whole;                           // one field, written as the value itself ([r,g,b] for a colour, true)
} schema;

world      *world_new(void);
void        world_free(world *);

// component kinds: built in (editor/engine/components.c) or a value each (any other name)
int           world_kind(world *, const char *name, bool create);   // -1: none
int           world_kinds(world *);
const char   *world_kind_name(world *, int kind);
const schema *world_schema(world *, int kind);                      // NULL: a value kind
int           world_register(world *, const schema *s);            // a kind with fields -> its id. A kind that
                                          // has rows (a value kind, or other fields): its components migrated, each read
                                          // as a value and written with the new fields (what doesn't fit: the default)
// a schema from text (a game's own kind: rp_component): "player:i32=1 up:str=w speed:f32=300 hp:f64 owner:node
// tint:rgba=#ff8000ff on:bool=true". Types: f32 f64 i32 i64 bool str rgba node. -> false: err says why
bool          world_schema_parse(const char *name, const char *spec, schema *out, char *err, int errcap);
const char   *world_field_type_name(field_type t);
uint32_t      world_schema_epoch(world *);
int           world_kinds_from_config(world *);   // config/kinds.json5 ({ <kind>: "<fields>" }) registered (world_load does)  // (moves when a kind's fields change: older snapshots skip those rows)

// strings
uint32_t      world_intern(world *, const char *s);
const char   *world_str(world *, uint32_t id);

// nodes
node_h      world_root(world *);
bool        world_alive(world *, node_h);
node_h      world_child(world *, node_h parent, const char *name, bool create);
node_h      world_at(world *, const char *path);                   // NODE_NONE: none
// path patterns: "/a/*" (its children), "/a/**" (all below it, and itself), "/**", * and ? within a name ("/data/p?",
// "/objects/rock*"). world_select: the matching nodes in tree order (out may be NULL with max 0: just counted)
bool        world_match(const char *pattern, const char *path);
int         world_select(world *, const char *pattern, node_h *out, int max);
// the layout's rules: /tmp is never saved, snapshotted, hashed nor restored; /entities (spawned while playing) is
// never saved, and its folder on disk is never read. kept: neither of those
bool        world_kept(world *, node_h);
bool        world_temporary(world *, node_h);
const char *world_name(world *, node_h);
node_h      world_parent(world *, node_h);
node_h     *world_ordered(world *, node_h, int *n);   // its children as its `order` component (a list of names) puts them, the rest after (free it); NULL: it has none, they go as world_first, world_next
node_h      world_first(world *, node_h);
node_h      world_next(world *, node_h);
int         world_path(world *, node_h, char *buf, int cap);       // its length
int         world_node_count(world *);
// nodes made and removed, recorded (undo): world_spawn makes the path's missing nodes (-> the last one);
// world_remove takes a node, its children and their components (their files and folders go at the next save).
// A node's index is never reused: children stay in the order they were made, and one brought back by undo or
// a snapshot goes back to its place.
node_h      world_spawn(world *, const char *path);
void        world_remove(world *, node_h);

// a node's components
int         world_ncomps(world *, node_h);
int         world_comp(world *, node_h, int i);                    // its i-th component's kind
bool        world_has(world *, node_h, int kind);
const void *world_get(world *, node_h, int kind);                  // a typed row (read only), NULL: none
const value *world_get_value(world *, node_h, int kind);           // a value kind's, NULL: none
uint32_t    world_version(world *, node_h, int kind);              // 0: none
// the tree's shape: changes whenever a node is made, removed or moved, or a component attached or detached (what a
// query's answer depends on: caches of them compare it)
uint32_t    world_shape(world *);
void       *world_add(world *, node_h, int kind);                  // added with defaults (or the one there): not recorded
bool        world_attach(world *, node_h, int kind);               // added with defaults, recorded (undo); false: had it
bool        world_detach(world *, node_h, int kind);               // removed, recorded; its file goes at the next save

// writes: recorded (undo), versions bumped
void        world_set(world *, node_h, int kind, int field, const void *data);   // a typed field's bytes
void        world_set_value(world *, node_h, int kind, const value *v);          // a copy is kept
void        world_set_f(world *, node_h, int kind, const char *field, float f); // by name, for tests and tools

// undo: writes between two world_commit calls are one step; a field written again in the same step is one
// change (it keeps what was there first), however many other writes came between
void        world_commit(world *, const char *label);
bool        world_undo(world *);
bool        world_redo(world *);
const char *world_undo_label(world *);   // what world_undo would take back ("" none)
const char *world_redo_label(world *);
int         world_undo_depth(world *);   // changes that undo can take back (a play session: did it write?)
bool        world_changed(world *);      // writes since the last load or save
uint32_t    world_writes(world *);       // how many: a play session puts it back when its writes are undone
void        world_set_writes(world *, uint32_t n);

// a component as JSON5 (canonical) and back
value       world_to_value(world *, node_h, int kind);
bool        world_from_value(world *, node_h, int kind, const value *v, char *err, int errcap);   // not recorded
bool        world_assign_value(world *, node_h, int kind, const value *v, char *err, int errcap); // recorded (undo, Stop)
// who hears every write, before it happens: the node, the kind (-1 for a node's own), what (the timeline's journal)
enum { WORLD_OBS_SET, WORLD_OBS_ATTACH, WORLD_OBS_DETACH, WORLD_OBS_NEW, WORLD_OBS_DEL };
typedef void (*world_observer)(void *ud, node_h h, int kind, int what);
void        world_set_observer(world *, world_observer fn, void *ud);

// folders: a node a folder, a component a <kind>.json5 file
bool        world_load(world *, const char *dir, char *err, int errcap);
int         world_save(world *, const char *dir, bool all);  // files written (all: every component), -1: an error
const char *world_dir(world *);                              // the folder it was loaded from
void world_set_dir(world *, const char *dir);                // (an empty world's, not loaded: a folder of files)
// pulling: component files changed on disk since the last pull (another editor, a script, git) applied to the world,
// live (playing too). The first call after a load only looks. A component edited here and not saved is kept, unless
// force (playing: the game's writes give way). A file gone: its component too (if saved as it is). Not recorded
// (the disk is how it is: nothing to save). what: a line a change ("~ objects/ball/transform.json5"). -> how many
int         world_pull(world *, bool force, char *what, int cap);

// subtrees as values (Replay's ecs.save / load / diff / patch): a node is { c: { <kind>: value }, n: { <child>: node } }
// (empty parts left out; /tmp never in one). Mounted anywhere (its missing nodes made); writes recorded (undo).
// A diff: [{ op: "set", path, kind, value }, { op: "unset", path, kind }, { op: "add", path }, { op: "remove", path }],
// paths from the subtree's top ("/" itself): world_patch(w, mount, world_diff(a, b)) on a's mount makes it b
// classes: the components of /classes/<cls> a node hasn't, added (recorded); a member description there
// ({ type, value, min, max... }) gives its value. -> how many
int         world_class_fill(world *, node_h, const char *cls);
value       world_save_subtree(world *, node_h);
bool        world_load_at(world *, const char *path, const value *v, char *err, int errcap);
value       world_diff(const value *a, const value *b);
bool        world_patch(world *, const char *mount, const value *ops, char *err, int errcap);

// snapshots (docs/DESIGN.md §7): which nodes are alive, and every component of every node, copied (rows' bytes,
// values). Restoring one makes, removes and writes the differences through world_spawn's and world_remove's
// records, world_set, world_set_value, world_attach and world_detach: recorded like any write, so a restore
// inside a play session is taken back by Stop with the rest.
typedef struct world_snap world_snap;
world_snap *world_snapshot(world *);
world_snap *world_snapshot_since(world *, const world_snap *prev);   // rows unchanged since prev: shared with it (free in any order)
void        world_restore(world *, const world_snap *);
void        world_snap_free(world_snap *);
size_t      world_snap_bytes(const world_snap *);
// a hash of the world's state: every node's path and its components' data, in kind order (strings by their text,
// values by their canonical JSON5): equal hashes, equal worlds, on any machine (FNV-1a, 64 bits)
uint64_t    world_hash(world *);

// built-in component kinds (editor/engine/components.c)
void        components_register(world *);
