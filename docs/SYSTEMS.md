# Systems: game code in C² and C

A world's code is its systems: a folder each in the world's `systems/` folder, with a `system.c2` (C²) or a
`system.c` (plain C, also compiled by C²) in it. `games/Pong/systems/` has five: input, paddles, ball, score, banner.

```c
// games/Pong/systems/paddles/system.c2
#import "replay"

struct transform { double x, y; };
struct rect { double w, h; };

const char *requires(void) { return "transform paddle rect"; }

void run(rp_world *w, rp_node *n, double dt) {
    transform *x = rp_get(n, transform);              // the component, as your struct (written back after the call)
    double lim = rp_num(rp_node_at(w, "/data/rules"), "arena.h") / 2 - rp_get(n, rect)->h / 2;
    x->y = fmax(-lim, fmin(lim, x->y));
}
```

## What a system defines

| function | called |
|---|---|
| `const char *requires(void)` | once after each compile: the components `run` wants, by name |
| `void run(rp_world *w, rp_node *n, double dt)` | once a tick for each node that has all of them, in tree order |
| `void tick(rp_world *w, double dt)` | once a tick, before `run` |
| `void on_key(rp_world *w, const char *key, bool down, int player)` | a key pressed or let go while the game plays: SDL's name in lower case (`"w"`, `"space"`, `"up"`, `"return"`, `"keypad enter"`; `.`, `[` and `]` too, each a key of its own) |
| `void on_event(rp_world *w, const char *name, const char *data)` | another system (or itself) called `rp_emit`: right after the tick or key handler that emitted it |

Any of them can be left out. A tick is 1/60 s, always (fixed: every run plays the same).
Systems tick in the order of `systems/order.json5` (`["input", "paddles", "ball", "score", "banner"]`), which is the
`/systems` node's `order` component: edit it in the inspector and the order changes at once. Systems not listed
follow, by name.

## The world, from a system

The functions are in `editor/engine/c2/replay.c2` (`#import "replay"`) and `editor/engine/c2/replay.h` (`#include "replay.h"`,
for `.c` systems). They have the same names as Replay's, so a Replay `system.c2` ports with few changes (pong's
five came over unchanged).

- **Nodes**: `rp_node_at(w, "/objects/ball")`, `rp_query(w, "paddle transform", out, max)`,
  `rp_select(w, "/data/input/*", out, max)`, `rp_children`, `rp_path`, `rp_name`. Made and removed:
  `rp_spawn(w, "/entities/rocks/7", "{ rock: { size: 'big' }, image: { value: '/assets/rocks/big.png' } }")`
  (the missing nodes on the path too; components from JSON5, added to what's there), `rp_remove(w, path)` (its
  children and components too). Both are undone by Stop and replayed by the timeline.
- **Fields by path**: `rp_num`, `rp_int`, `rp_bool`, `rp_str`, `rp_has`, `rp_count`; `rp_set_num`, `rp_set_int`,
  `rp_set_bool`, `rp_set_str`, `rp_unset`. A path is a component and what's inside it: `"transform.y"`,
  `"held.w"`, `"arena.h"` (a value component's keys, as deep as they go), `"color[0]"` (a colour's red),
  `"text[0]"` (a typed component's first field: the text's string). Reading what isn't there gives 0, false or
  `""`. Writing to a component the node hasn't got adds it; `rp_unset(n, "hidden")` takes the component away.
  `rp_set_json(n, "spent", "{}")` sets any value (a list, an object); `rp_key(n, "spent", i)` is an object's i-th
  key (`rp_count` of them).
  `rp_bool` is true for anything but nothing, `null` and `false` (as in Lua, so `over`, false or `"left"`, reads
  as a flag).
- **Typed views**: `rp_get(n, T)` reads the component named `T` into a `T` of yours, its fields by name (C²'s
  reflection: `[[name("x")]]` and `[[skip]]` work); `rp_get_as(n, "vel", vec2)` another component as a `T`;
  `rp_node_view(n, T)` the node's components as one struct (`rules`: `arena`, `serve_speed`...). Numbers, bools,
  enums, `const char *`, fixed arrays and nested structs. What changed is written back when the call into the
  system returns (each `run(n)` is a call of its own); the same view asked twice in a call is the same memory.
- **Input**: keys by the names `on_key` gets (`"a"`, `"space"`, `"left"`, `"return"`) and pads' (`"pad a"`,
  `"pad b"`, `"pad x"`, `"pad y"`, `"pad start"`, `"pad back"`, `"pad lb"`, `"pad rb"`, `"pad lt"`, `"pad rt"`,
  `"pad up"`, `"pad down"`, `"pad left"`, `"pad right"`: the d-pad and the left stick, past half way). Pad n is
  player n. `rp_key_down(w, "space", 1)`, `rp_key_pressed` and `rp_key_released` (this tick); player 0 is any
  player. The engine keeps them in the world (`/input/p1`'s `held`, `pressed`, `released`), so they save,
  rewind and replay. **Actions** are names for keys, the world's `config/actions.json5`
  (`{ jump: ["space", "w", "pad a"], left: ["a", "left", "pad left"] }`): `rp_action(w, "jump", 0)` (held),
  `rp_pressed`, `rp_released` (this tick), `rp_axis(w, "left", "right", 0)` (-1, 0, 1).
- **Tile maps**: a node with a `tilemap` component is a map (`rp_node_at(w, "/objects/level")`).
  `rp_tile(map, "ground", x, y)` (-1 none, -2 off the map; layer `""`: the node's `tilemap.layer`, else the first),
  `rp_set_tile(map, "items", x, y, -1)`: the change is the node's `tiles` component (`{ "items:13,13": -1 }`), drawn
  over the file and saved, rewound and replayed like the rest; `rp_unset(map, "tiles")` puts the file's cells back.
  `rp_map_size`, `rp_map_cell` (a point's cell), `rp_map_point` (a cell's middle). A layer of walls and floors is
  solid: `rp_map_solid(map, "ground", x, y, hw, hh)` (a box over any tile of it?) and
  `rp_map_move(map, "ground", &x, &y, hw, hh, dx, dy)` (moved by dx then dy, stopped at the tiles, never through
  them: what it touched, 1 left, 2 right, 4 ceiling, 8 floor). Points are the world's: the node's transforms' x
  and y (and its parents'), no turns or scales. The file is read again when it changes (save it in the tilemap
  editor while the game plays). games/Hop is the example.
- **Views**: a node's `view2d` (`{ w, h, x, y, zoom, of, clear }`) shows the world around x, y (zoom 2: twice as
  big), or only the subtree `of` names, in a w x h picture where the node is. Move it from a system:
  `rp_set_num(lens, "view2d.x", x)` (games/Hop's lens follows the player). Two of them make a split screen.
- **Materials**: a node's `material` (`{ shader: "/assets/lens.frag", params: [0.7] }`) draws it and its children
  with that shader (`shader: ""`: the built-in again, for a child). Systems change its numbers as any field:
  `rp_set_num(n, "material.params[0]", 0.4)`. The shader gets the game's clock (`u_time`). See editor/render/shaders/
  material.glsl and games/Hop/assets/lens.frag.
- **Debug lines**: `rp_debug_line(w, x0, y0, z0, x1, y1, z1, r, g, b)` in every 3D view (its units; hidden behind
  meshes), `rp_debug_line_over(...)` the same seen through everything (x-ray: a skeleton inside its model),
  `rp_debug_line2d(w, x0, y0, x1, y1, r, g, b)` over the game. Seen until the next tick: draw them each
  tick. Not part of the world (not saved, not replayed).
- **3D materials**: a mesh node's `material` names a shader written against editor/render/shaders/material3d.glsl
  (`vec4 material(vec2 uv, vec4 color, vec3 normal)`, `lit(c, normal)` for the sun and shadows); its `blend`
  ("add"...) as in 2D (a blended mesh writes no depth and casts no shadow).
- **Collisions**: `#import "collide"` (editor/engine/c2/collide.c2, as Replay's collide.lua): boxes (middle, half sizes)
  and circles: `collide_box_box`, `collide_circle_circle`, `collide_circle_box` (an `rp_hit`: `hit`, the normal
  `nx`, `ny` from the second to the first, the `depth` to push the first out), `collide_point_box`,
  `collide_point_circle`, rays and sweeps (`collide_ray_box`, `collide_ray_circle`, `collide_sweep_box_box`,
  `collide_sweep_circle_circle`, `collide_sweep_circle_box`: `t`, the part of the move where they touch),
  `collide_reflect(&vx, &vy, nx, ny, bounce)`, `collide_slide`, and nodes: `collide_shape(n)` (its rect or
  circle at its transform, scaled) and `collide_nodes(a, b)`. The console imports it too.
- **Events**: `rp_emit(w, "died", "{ score: 12 }")` tells every system with an `on_event` (in their order),
  as soon as the emitting system's tick (or on_key) returns. `data` is any text (JSON5 by habit). An event's
  handler may emit more (up to 4096 a tick). Events aren't kept in the world: what they change is.
- **Savegames**: `rp_save(w, "best", "/data/best")` writes that node and its subtree's components to a slot (a
  plain name) in the player's folder (SDL's: Replay2/<the world>/saves/best.json5); `rp_load(w, "best")` writes
  them back (nodes made if missing; false: none saved yet); `rp_saved(w, "best")`. While the timeline runs ticks
  again (seeking, replays) rp_save writes nothing: a save happens once.
- **Sprite animation**: an image node's `anim` (`{ frames: ["walk1", "walk2"], fps: 8, loop: true, start: 0 }`)
  shows its atlas frames in turn by the game's clock. To start one over: `rp_set_num(n, "anim.start", rp_time(w))`;
  `loop: false` stays on the last frame.
- **TrueType text**: a text node's `font` (`{ file: "/assets/Inter-Medium.ttf", size: 18 }`) draws it with that font,
  `size` units tall (times the text's own size). Latin-1. Without one: the 8x8 font. Either font: the text's
  `align` (`{ value: "Game over", align: "center" }`; "right") puts the node's x in its middle or at its right end.
- **The rest**: `rp_time` (the game's clock), `rp_log` (the editor's log), `rp_player(w, p)` (offline: player 1
  only, so pong's computer plays player 2). Online (`rp_online`, `rp_owns`, `rp_as_seen`...) answers as offline.

Handles and strings you're given are valid until your function returns: keep none. State lives in components,
where it is saved, undone, and taken back by Stop.

## Code they share

A world's `lib/` folder holds C² modules its systems import: `lib/space.c2` is `#import "space"` (asteroids'
helpers: wrap, delta, angle, rand, burst). In a module only what is `[[export]]`ed is seen by the systems. Saving
a module compiles every system again.

## While it runs

- **Save a system and it compiles again** (the folder is looked at 4 times a second), and goes on with the world as
  it is. A new folder is a new system; a removed one goes.
- **A compile error** goes to the log with its file and line (`systems/score/system.c2:7: error: ';' expected`), and
  the inspector shows it on the system's node; the last code that compiled keeps running.
- **A crash** (a bad pointer, a division by zero, `abort()`) stops that system only: the log says where
  (`tick(...) at systems/boom/system.c2:3`), its views of that call aren't written back (what it set with
  `rp_set_*` before the crash stays), and the other systems go on. Save it and it runs again.
- Each system has a C² of its own: its memory comes from its own arena (64 MB at most), it is **sandboxed** (no
  files written, no programs started, no libraries loaded) and **deterministic** (the same results on every machine:
  C²'s math functions, integer rules and IEEE floats).

## In the editor

F5 (or the toolbar's Play) plays: the systems tick, and the keys are the game's (Ctrl shortcuts and text fields
excepted). Pause, Step (one tick) and Stop are beside it. Everything the game changes while it plays, and what you
edit meanwhile, is one undo step, `play`: Stop takes it back, so the world is as it was before Play and there is
nothing to save. Redo brings back the world as the game left it.
`replay2 --play` opens the editor playing; `replay2 --standalone` is just the game.

While a session lasts, the timeline under the viewport goes back to any tick: the world is restored from a
snapshot and the ticks since run again with the keys you pressed (so a system must be deterministic: its state in
the world, no clocks or `rand` of its own; `rp_time` is the game's). Playing on from there is a new branch. The
session saves as a replay, which `replay2 <world> --headless --replay <file>` runs again and checks.

## The code panel and the console

Selecting a system (`/systems/<name>` in the tree) opens its file in the Code panel: edit it, Ctrl+S (or Save),
and it compiles again and runs on; an error or a crash marks its line (the button beside Save goes there).
The Console runs a line of C² on the world, with `w` the world and `n` the selected node: an expression prints its
value (`rp_num(n, "transform.x") * 2`), statements just run (`rp_set_num(n, "vel.x", 500);`). Stopped, each line
is an undo step of its own; playing, it's part of the play.

## Sound

`rp_sound(w, "jump", 1)` plays the world's `assets/jump.sfx` (a sound effect made with the sfxr plugin) at that
volume; `"hit.wav"` plays a .wav of assets/ (`.ogg`, `.mp3`, `.flac` too; ADPCM .wav files as well). `rp_sound_ex(w, name, volume, pan, pitch)`: pan -1 (left) .. 1
(right), pitch 1 as it is (2: an octave up). They return a handle (0: nothing played). A sound isn't world state:
nothing changes in the world, so replays stay the same; and nothing plays while the timeline runs ticks again (a
seek, a replay) or with no sound device (headless, the tests). A file changed is read again the next time it
plays. games/Asteroids plays three (a shot, a rock breaking, a ship hit).

Music: `rp_music(w, "theme", 0.8)` streams `assets/theme.ogg` (or a name with `.mp3`, `.flac`, `.wav`), looping,
one at a time: the same name again only sets its volume, another replaces it, `""` stops it. Buses:
`rp_volume(w, "music", 0.5)`, `"sfx"` (every sound), or a name of your own; 0..4, 1 as it is. The master bus is
the player's (the editor's bar: a click mutes, the wheel sets it). Stop in the editor stops the music and puts
the buses back.

The mouse: `rp_mouse(w, 1, &x, &y)` is where it is over the game (its units, y down; false until it's been there);
its buttons are keys, "mouse left", "mouse right" (`rp_key_down`, actions). It's logged with the keys: replays
replay it. Boids: `rp_flock(n, "birds.flock", "", dt, "{ goal: [x, y] }")` (games/Flocking). Bullet-hell stages:
`rp_stage(n, "starfall.bullets", 0, dt, x, y)` and the rest of `rp_stage_*` (games/Starfall). The computer's clock
for savegames: `rp_wall_time`, `rp_wall_date` (games/Mochi). Components to draw with: `tris` (triangles),
`bullets` (many sprites at once).

## 3D

A 3D scene is a `camera3d` node and its subtree (editor/engine/draw3d.h). Systems move it with the same calls:
`rp_set_num(n, "transform3d.ry", t)` turns a mesh node, `rp_set_num(cam, "camera3d.eye[0]", x)` moves the eye (a
value's list, by index), `rp_set_bool(n, "mesh.wire", true)` shows its edges, `rp_set_bool(n, "hidden", true)`
hides a node and its subtree. games/Coins3d's systems are a small example: a follow camera, collisions by distance.

**Animated meshes** (a glTF's or FBX's skin and blend shapes): the node's `animator` says its pose, and the game
moves it, so a pose is data (saved, rewound, replayed like any component):

    animator: { clip: "Run", t: 0.3, loop: true, blend: { clip: "Idle", t: 0, w: 0.5 }, morphs: { mouthO: 1 } }

`clip` is a name (or a number from 1); `t` seconds into it (wrapped when `loop`, else held at its ends); `blend`
mixes a second clip over it by `w` (a cross-fade: the old clip there, w going from 1 to 0); `morphs` sets blend
shapes by name (or what's after their last `_`). A system plays it with `rp_set_num(n, "animator.t",
rp_num(n, "animator.t") + dt)`. `rp_clips(n)`, `rp_clip(n, i)` and `rp_clip_length(n, "Run")` tell a mesh node's
clips (games/Viewer's anim system steps through them). A file's sub-clips come from `<file>@animlist.txt` or
`animlist.txt` beside it (`frame: 66-85 Run (Loop)`: frames of its first clip). Its skeleton: `rp_joints(n)`, and
`rp_joint(n, i, &x, &y, &z)` (the joint's place in its camera's units, as the animator poses it -> its parent, -1 a
root): a line from each joint to its parent draws the bones (games/Viewer's B, with `rp_debug_line_over`).

`rp_project3d(w, "/objects/view", x, y, z, &sx, &sy)` says where a camera's point shows in the game (2D units),
false when behind it or off its picture: games/Kgirls3d's name tag over her head.

Landscapes and foliage: a node's `landscape3d` (`"hills.landscape"`: the landscape editor's, in assets/) and `foliage3d`
(`"meadow.foliage"`: the foliage editor's; on its `ground` when it names a .landscape) draw them, as a `mesh` naming the
file would (`{ value: "/assets/hills.landscape" }`): read again when the file changes. `rp_land_height(w, "hills.landscape",
x, z)` is the ground's height there (its node's space): things stand on it (games/Landscape3d's crates).
Foliage sways in the wind and fades out far away on the GPU (its layer's Wind and Fade: the mesh's vertex shader, by
each vertex's height in its plant and its distance to the camera), so a still world still moves.

## Classes and files (wave 56)

- `class` component: the class a node was spawned from; its described members are inspector widgets
  (sliders, switches, swatches, picks); a class member's value edited upgrades nodes that kept the old one.
- Component files keep their comments and layout when saved (`value_patch`).
- A world opened in the editor starts playing (`--stopped`: it doesn't).
- Edits made while playing are journaled: seeking and replays apply them again at their tick.
- A game's picture is taken 3 s into its first play (replay.ini [thumbnails]); Assets > right-click a game folder >
  Regenerate thumbnail.
- Pictures: PNG, JPEG, BMP, TGA, GIF, QOI, WebP, PUG read everywhere; `image_write` (plugins) writes PNG, JPEG, BMP,
  TGA, QOI, PUG.
- `bool rp_component(w, name, fields)`: a game's own typed component kind ("player:i32=1 speed:f32=300"); the same
  from config/kinds.json5.

## Not yet

`batch()` (all matching rows at once), `on_add` / `on_remove`, components declared by
systems (schemas from reflection), the debugger (breakpoints, stepping), compiling on a worker thread:
see docs/DESIGN.md §16 and §18.

## Dialogs, paths, generators, menus, texts, the editor (wave 55)

- `rp_dialog_begin(file, node, field)`, `rp_dialog_update(file, node, field, dt, cps)`, `rp_dialog_advance`,
  `rp_dialog_text`, `rp_dialog_choices` / `rp_dialog_choice(i)`, `rp_dialog_typing`: a `.dialog` talk whose state is
  a node's field (Fairyland's `/data/state` `talk`; its `pick` the choice, 1-based).
- `rp_map_path(map, "walls decor", x0, y0, x1, y1, out, max)`: a way round a map's tiles, the goal last.
- `rp_generate(w, "terrain" | "dungeon", settings, node, field)` and `rp_copy(from, field, to, field)`; a node's `map`
  component draws rows as a tile map (Deepisle).
- `rp_options(w, node, dt)`, `rp_options_open`, `rp_options_is_open`: an options menu (Hop); `rp_tr(w, key, vars)`:
  assets/strings.loc in /config's language.
- `void on_editor(rp_world *w, const char *what, const char *data)`, `rp_editor(w, what)`, `rp_point_at(w, part,
  note)`, `rp_memo(w, key, json5)` / `rp_memo_get(w, key)`: the editor as a game hears it (the Tutorial).
- `rp_lod(w, node)`: a node's level of detail as last drawn (Lod3d).
