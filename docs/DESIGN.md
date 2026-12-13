# Replay² — design (draft 2, 2026-12)

> Working name. A game engine and editor in C and C², after Replay's ideas, without Lua.
> SDL3 for the platform, SDL3 + SDL_GPU for drawing (Kit's dual setup), our own UI stack (ux on ui2d) for the
> editor's UI (CUI until 2026-12: §53).
> Rendering sits behind a narrow interface so a custom rendering API can replace the SDL one later
> (that API is another agent's job: §8.4 is the contract it has to meet).

## 1. In one paragraph

The game is a **tree of nodes holding components**, as in Replay. Systems are **C or C² functions**, compiled
in memory by C² and **reloaded when you save**. The world's data lives in a **native store** (columns
in C, described by C² reflection), so the engine knows every write: the renderer redraws only what changed,
the timeline copies only what changed, and the network sends only what changed. The editor is a **CUI app**
with the game running inside it: play, pause, stop, rewind, inspect and edit. It is 2D and 3D from the start.

## 2. Goals and non-goals

**Goals**

- Replay's loop: edit while it runs, the world as a tree, rewind and resume, play-in-editor, and code that
  doesn't compile keeps the last good version running.
- One language family: C (portable, AOT-able) and C² (`.c2`, for comfort: methods, defer, f-strings,
  reflection). Systems, kernels, editor plugins and tools are all in the same languages.
- 2D and 3D with equal priority, in one world (2D and 3D cameras are just nodes).
- A render-agnostic engine: game code never touches SDL or a GPU API.
- Determinism: the same inputs give the same world, bit for bit, on one machine (replays, netplay, tests).
- Headless runs for CI (no window, N ticks, scripted inputs, exit code).
- Small and buildable with one compiler command, as Replay is.

**Non-goals (for now)**

- A scripting VM. C² *is* the scripting.
- Running untrusted code. C²'s sandbox stops mistakes, not attackers, so code never travels over the network.
- Collaborative editing (Replay's rule stays: p2p is for games, not for the editor).
- Consoles and mobile in v1. The path is there (§5.6) but not wired up.

## 3. Replay → Replay²: what carries over, what changes

| | Replay | Replay² |
|---|---|---|
| World's truth | Lua tables (Gate 1: a native store was 500x+ faster, but Lua paid for proxies) | **Native store**. With no Lua, the proxy cost is gone (Gate 1, row C: 0.02 ms/tick for 10k entities) |
| Systems | Lua, Teal, Hurdy, plus C²/C via `replay.h` (path A) | **C and C²**, same `rp_*` API as docs/C_GAMES.md, so pong_c2 ports as-is |
| Component layout | dynamic tables; typed ones in `columns.h` | **schemas from reflection** (C²: `reflect`; C: `RP_COMPONENT`), columns for all |
| Data on disk | Lua literals, folder worlds | **JSON5** (C²'s `serial`/`doc`), folder worlds (node = folder, component = file) |
| Console | Lua on the live world | **C² REPL** on the live world (C² eval by name and expressions) |
| Text editor | lite (Lua) | **CUI `cui_code_editor`** + C² diagnostics in the gutter |
| Editor UI | custom, SDL_Renderer | **ux** on **ui2d** (editor/ux, editor/ui2d), drawn by `rd` (CUI's core until §53) |
| 3D | SDL_GPU + SDL_CreateGPURenderer, CPU fallback | same idea, behind `rd` (§8) |
| Kernels | C² called from Lua | there is no difference left: a kernel is just a system or a helper |
| Crash containment | C2_guard per kernel, arenas | the same for every system; game in its own process later (§10) |

## 4. Layers

```
  editor/     CUI app: dock, panels, play/stop, timeline, inspector, code, console, plugins
  ───────────────────────────────────────────────────────────────────────────────────────
  game code   systems/*.c, *.c2  (rp_* API: by path, typed views, batch columns)
  ───────────────────────────────────────────────────────────────────────────────────────
  editor/engine/     world (tree + store + change log)   time (tick, snapshots, replays)
              code (C² instances, reload, guard)   assets   input   audio   jobs   net
  ───────────────────────────────────────────────────────────────────────────────────────
  editor/render/     extract (render components → draw lists)   rd.h (the interface)
              rd_sdl (SDL_GPU + SDL_Renderer)   rd_cpu (dropped, §29)   rd_custom (pending)
  ───────────────────────────────────────────────────────────────────────────────────────
  platform    SDL3 (window, events, audio, fs, threads), C² (MIR JIT)
```

Rules: arrows only point down. `editor/engine/` never includes SDL_gpu or UI headers; `editor/render/` never knows the editor.
The editor reaches the game only through the engine's API (which is what lets the game move to its own
process later).

## 5. Code

### 5.1 A system

The same shape as docs/C_GAMES.md, with functions found by name:

```c
// games/Pong/systems/paddles.c2
#include "replay.h"

const char *requires(void) { return "transform paddle rect"; }

void run(rp_world *w, rp_node *n, double dt) {
    transform *t = rp_get(n, transform);          // a pointer into the store: no copy
    paddle *p = rp_get(n, paddle);
    double dy = rp_held(w, p->player, p->up) ? -p->speed : rp_held(w, p->player, p->down) ? p->speed : 0;
    t->y = clamp(t->y + dy * dt, -p->limit, p->limit);
}
```

| entry point | when |
|---|---|
| `void tick(rp_world*, double dt)` | once a tick |
| `requires()` + `void run(rp_world*, rp_node*, double dt)` | once a tick per node that has those components |
| `requires()` + `void batch(rp_world*, rp_cols*, int n, double dt)` | **once a tick, all matching rows at once** (new: Gate 1's fast path) |
| `on_key`, `on_action`, `on_event`, `on_add`, `on_remove` | as in Replay |
| `double interval(void)` | runs every that many seconds |

`batch` gets column pointers (`cols->transform.x[i]`...) for rows that match, gathered per block. This is the
"0.02 ms" path; `run` stays for convenience.

### 5.2 Three levels of access, one API (`replay.h`, plain C)

1. **By path**: `rp_num(n, "transform.y")`, `rp_set_num(...)`, `rp_node_at(w, "/data/rules")`. No declarations.
   It's slow, but fine for rules and glue.
2. **Typed views**: `rp_get(n, transform)` is now a **pointer into the store**, not a copy written back. Writes are seen
   through the block's dirty bit (§6.3), and the row's version is bumped when the call returns.
3. **Columns**: `batch()`, or `rp_cols(w, "transform vel")` from a `tick`.

The rules from C_GAMES.md stay: nothing is kept between calls, `rp_random` and `rp_time` only (no `rand`/`time`), and
state lives in components. `[[persist]]` globals are only for caches that can be rebuilt.

### 5.3 Modules and reload

- One **C² instance per module** (a system file, or a folder of them that `#import` each other). It is compiled on
  a worker thread with a 16 MB stack (C² request #10).
- `C2_safe_reload` + `C2_keep_previous`: a save compiles a new version, and the old one keeps running until the new one links.
  A compile error leaves the old one running, with the error shown at its line (`C2_diagnostics` goes to the code panel's gutter).
- `C2_set_arena` per instance (no instance limit now) and `C2_guard` around every call into game code. A crash
  marks that system broken (error overlay at its line), and the rest keep running. Its arena is frozen and dropped on the next good compile.
- Host functions are registered once with `C2_add_function` (the `rp_*` API), and the same table is used for C and C².
- `C2_set_deterministic(c2, 1)` for game modules.

### 5.4 Schemas from code

Components are declared in code, next to the systems that use them:

```c
// .c2: reflection gives the fields
struct paddle { int player; char up[16], down[16]; double speed, limit; };
// .c: name the fields once
struct paddle { int player; char up[16], down[16]; double speed, limit; };
RP_COMPONENT(paddle, player, up, down, speed, limit);
```

After each compile the engine reads the module's struct tables (`__c2_types` / the `RP_COMPONENT` tables) and
**registers or migrates** each component schema (§6.2).

### 5.5 Debugging

C²'s hooks (`C2_set_hook`, breakpoints, `C2_frame`, `C2_local`) are used as Replay uses them today. A watched file is
recompiled with `C2_set_debug`. Without Lua coroutines, a breakpoint pauses the **tick** by running game code on a
fiber (minicoro, as Replay does now). That is C² request #5: ask for `C2_HOOK_YIELD` / `C2_resume` before
building this.

### 5.6 Shipping

- Desktop: the same JIT, with the editor left out (`--standalone`), or code built AOT.
- AOT: `.c` builds with any compiler, and `.c2` goes through `c2 -C` (C² → C). This is the only path for iOS and consoles.
- Hot-reload state (`[[persist]]`, instances) is compiled out in AOT builds.

## 6. The world

### 6.1 Nodes

- A node has: a stable **handle** (`u32` index + `u32` generation), a name, a parent, ordered children, a
  component **bitset** (up to 256 component kinds per world, which can grow), flags (hidden, class/instance...).
- Paths (`/scene/ball`) resolve through a name index per parent. Patterns (`/scene/*/enemy*`) work as in Replay.
- Classes and instances (Replay's `ref`, overrides) stay: an instance stores only its overridden fields (a
  per-row mask), and reads fall through to the class's row.

### 6.2 Store

- **One column store per component**: rows in **blocks of 1024 that never move** (from editor/columns.h), plus
  a sparse map from node to row. It is not archetypes: in an editor, components are added and removed all the time, and rows must stay
  put for handles, views and the renderer's retained lists.
- Field types: `i8..i64, u8..u64, f32, f64, bool`, fixed `char[N]`, interned strings (`rp_str` IDs), asset refs,
  node refs (handles, saved as paths), and **fixed arrays**. Variable-length data (polylines, tile layers) goes into
  **blobs**: a per-world, versioned byte arena with copy-on-write, referenced by ID.
- **Schema changes while running** (a field added, renamed, or retyped after a save): a new layout is built and rows are
  converted **by field name** with the JSON5 load rules (a missing field gets its default, an unknown one is dropped, and numbers convert),
  `[[name("old")]]` handles renames. Old blocks are kept until the timeline no longer refers to them.

### 6.3 Change tracking

- Each row has a **version** (u32), each block a **dirty bitset**, and the world keeps a **change log** per tick (node created,
  removed, reparented, component added or removed, row written).
- Writes through typed views can't be intercepted, so the engine marks a block dirty when it hands out
  a mutable view or column (`rp_get` vs `rp_get_const`, and `batch()` declares what it writes in `requires`:
  `"transform:w vel:r"`).
- The renderer (§8.2), the timeline (§7) and the network (§11) all read the change log.

### 6.4 On disk

- **Folder world**: node = folder, component = `<name>.json5`, systems = `.c`/`.c2` files under `systems/`.
  Edits to files show up live, as in Replay.
- **Single-file world / snapshot**: one `.json5` document, `{ version, nodes: [...] }`.
- **Diffs / patches**: lists of path operations (`set /scene/ball transform.x 3.5`, `add`, `remove`, `move`),
  used for undo, review, replication and tests. Undo is grouped by commit, as in the QRE proposal.

## 7. Time

- Fixed tick (60 Hz default), with rendering interpolated between ticks.
- **Snapshots** every 0.5 s of game time: copy-on-write of the **dirty blocks** since the last snapshot, plus
  the change log, so a snapshot of a still world costs almost nothing. The timeline (scrub, blend between snapshots,
  speed x0.01..x4) works as in Replay.
- **Replays**: snapshot + input log → re-simulated. This needs determinism (§5.3): it is the test harness and
  netplay's base.
- Play / Stop = play-in-editor: Play forks the authored world (copy-on-write blocks, so it's cheap), and Stop
  drops the fork. File edits made while playing are kept.
- `--headless --ticks N --key "space@30" --type "expr@600"`: the same CI hooks, with C² expressions in place of Lua.

## 8. Rendering

### 8.1 Render components (what games write)

2D: `transform`, `color`, `sprite`, `image`, `rect`, `circle`, `lines`, `tris`, `text`, `tilemap`, `camera2d`.
3D: `transform3d`, `mesh`, `material`, `light`, `camera3d`, `particles`, `landscape`.
Same names and meanings as Replay (docs/APIs.md §3), so worlds port over. A camera node is a viewport. 2D and 3D cameras
are composited in tree order.

### 8.2 Extract: world → draw lists (engine side, API-free)

Per camera, a **retained draw list** (Replay's retain2d/retain3d): a node is looked at again only if its rows'
versions or its subtree changed. Output: sorted **draw items** (pipeline key, material, mesh/sprite, transform,
instance data) in plain structs. This is the only place render components are interpreted.

### 8.3 `rd.h`: the interface

Small, handle-based and stateless between frames, so any API can sit behind it:

```c
typedef struct { uint32_t id; } rd_tex, rd_buf, rd_mesh, rd_pipe, rd_target;

typedef struct rd_backend {
    const char *name;
    bool  (*init)(rd_backend *, const rd_desc *);           // window handle, size, vsync, debug
    void  (*shutdown)(rd_backend *);
    rd_tex  (*tex_create)(rd_backend *, const rd_tex_desc *);    // 2D, array, cube, render target, depth
    void    (*tex_update)(rd_backend *, rd_tex, const rd_region *, const void *, int stride);
    rd_buf  (*buf_create)(rd_backend *, const rd_buf_desc *);    // vertex, index, storage, uniform
    rd_pipe (*pipe_create)(rd_backend *, const rd_pipe_desc *);  // shaders by name from the shader pack
    void    (*destroy)(rd_backend *, uint32_t kind, uint32_t id);
    void    (*frame_begin)(rd_backend *);
    void    (*pass)(rd_backend *, const rd_pass *);              // target(s), clear, a list of draw items
    void    (*present)(rd_backend *, rd_target);                 // which target goes to the screen
    void   *(*native_tex)(rd_backend *, rd_tex);                 // for the editor: e.g. an SDL_Texture* for CUI
    void    (*read_pixels)(rd_backend *, rd_target, void *rgba); // tests, thumbnails
} rd_backend;
```

The engine submits **passes made of draw items**, not GL-style state changes. That's what lets a custom API batch,
reorder, or run on another thread without the engine noticing.

### 8.4 The contract for the custom rendering API (pending, another agent)

To plug in, it has to provide an `rd_backend` with:

- the resource kinds and formats listed in `rd.h` (RGBA8, R8, RGBA16F, D32F; depth always `D32_FLOAT`, per Replay's macOS notes);
- render-to-texture with at least 4 color targets + depth, plus MSAA resolve;
- instancing (per-instance data in a storage buffer) and indirect draw optional;
- shaders by **name** from a shader pack (the backend decides the format: SPIR-V, DXIL, MSL, its own);
- `native_tex` so the editor can show a target inside CUI (or a readback fallback);
- deterministic `read_pixels` order (top-down RGBA8) for tests.

Anything beyond this goes through `rd_backend.ext(name)` (an optional query), so the engine never has to change for it.

### 8.5 `rd_sdl`: the first backend (Kit's dual setup)

- One `SDL_GPUDevice` (formats asked: `SPIRV | DXIL | MSL`, then filtered by `SDL_GetGPUShaderFormats`).
- `SDL_Renderer` created **on that device** (`"gpu"` driver + `SDL_PROP_RENDERER_CREATE_GPU_DEVICE_POINTER`).
  It owns the window's swapchain.
- 3D and post-fx passes render **offscreen** into `SDL_GPUTexture`s, each wrapped **once** as an `SDL_Texture`
  (`SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER`) and composited with `SDL_RenderTexture`, as in kit.gpu/app.c
  and kit.fx.
- Simple 2D (sprites, shapes, text) can go straight through `SDL_RenderGeometry`, or through GPU passes when lit or
  post-processed. That choice is per camera.
- **CUI is drawn by `rd` too**, not by the SDL_Renderer: its shapes need its SDF shader (rounded rects, borders,
  shadows, text coverage: CUI's docs/rendering.md), which `SDL_RenderGeometry` can't do. `rd_sdl` has a UI pipeline
  with CUI's reference shader that draws CUI's draw data into a target, and the SDL_Renderer puts that target on
  screen. A `cui_texture` is a pointer to `rd_sdl`'s texture record, so a game target goes into `cui_draw_image()`
  as it is: no copies. CUI's `cui_app` (and the CUI-SDL3 platform backend) isn't used: the engine owns the window and
  feeds CUI SDL's events itself (editor/editor.c).
- Fallback when the renderer isn't `"gpu"`: GPU→CPU readback into a streaming texture (kit.fx's path B).
- Shaders: HLSL or GLSL sources, compiled to SPIR-V/MSL (glslang + spirv-cross) and DXIL (DXC), and checked in as headers
  (Replay's §9.2 build).

### 8.6 `rd_cpu` (dropped, §29)

A ~400-line rasterizer (flat/Gouraud, z-buffer, nearest textures) plus CUI's software renderer for the UI. It covered
CI, headless shots, pixel tests, and the "black window" fallback. Dropped once shaders of our own were coming: a
software Vulkan driver (lavapipe, SwiftShader) covers machines without a GPU, and runs the tests.

## 9. The editor

### 9.1 Shape

A CUI app (`cui_app` on SDL3) with a **dockspace** (`cui_dockspace_begin`). Default layout, as Replay's:

| panel | CUI pieces | notes |
|---|---|---|
| Tree | `cui_tree*` (tree table) | paths, search, drag to reparent, right-click menu standard (Replay PLUGINS.md) |
| Viewport(s) | `cui_image` of the camera target | game opacity over the editor (Replay's eye), gizmos drawn by the engine's debug-draw |
| Inspector | widgets generated from the schema (reflection) | numbers/bools/strings/enums/colors/asset refs/node refs; overrides shown per field |
| Code | `cui_code_editor` | opens at an error, a node's component file, or a system; C² diagnostics in the gutter |
| Timeline + bar | custom canvas | play/pause/stop/rewind/speed, snapshots, fps equalizer |
| Console | text field + log | **C² REPL** with `w` and `sel` predeclared; `ls("/scene")`, expressions, calls by name |
| Log / errors | list | click to jump to `file:line` |
| Profiler | `cui_flame` | per system, per pass, GPU share |
| Assets | `cui_files` | content browser, thumbnails rendered by `rd` |
| Node graph | `cui_nodes` | later: Replay's C graph mode (cparse) |

Replay's input rules carry over: ESC short/long, Ctrl+keys always to the editor, mixed mode (mouse to the editor, keys to the game).

### 9.2 Editor ↔ game

- The editor only talks to the engine API: `world`, `time`, `code`, `render` handles. No shared globals.
- Picking: right-click on the viewport → `rd` ID buffer (a target with node handles) or ray picks for 3D (Replay §21).
- Edits made while stopped go to the authored world (saved to disk). Edits while playing are live only.

### 9.3 Plugins

An editor plugin is a folder with `plugin.c2` (hot-reloaded like systems) that may define:
`panel(cui_ctx*)`, `files()` (extensions it opens), `open(path)`, `menu(...)`, `inspect(component, field)`.
They get the CUI API and the engine API (`C2_add_function`), but no raw SDL. Replay's plugins (tilemap, atlas, sfxr,
particles, landscape...) are ported one at a time, and their C² kernels already exist.

## 10. Crash containment and process split

1. **v1**: in-process, with `C2_guard` + arenas per module. A crashed system is set aside and the editor survives.
2. **Later** (Replay roadmap b): the game runs in its own process. Blocks (the store) live in **shared memory**, so the
   editor reads the world without copies. Frames go through a shared GPU texture or readback. A crash restarts the game
   from its last snapshot. The block design (§6.2) is chosen so this split doesn't change the API.

## 11. Input, audio, assets, jobs, net

- **Input**: SDL3 events → per-player action maps (Kit's expression input, now with a small C evaluator in place of Lua),
  logged per tick for replays.
- **Audio**: SDL3 audio streams; sfxr and soundgraph ported from Replay's kernels.
- **Assets**: by path, hot-reloaded, read on jobs (Replay §36) with placeholders. Importers: PNG/QOI, glTF, FBX (ufbx), Tiled.
- **Jobs**: editor/jobs.h's rules (a job owns its copies; results applied on the main thread).
- **Net**: Replay's model (host decides, prediction, interpolation, lag compensation) over **UUDP**. It comes after v1, but the
  tick, input log and change log are designed for it from day one.

## 12. Repository layout and build

```
replay2/
  replay.c           main: args, app loop (editor, --standalone, --test, --shot)
  editor/engine/            world.c value.c components.c draw2d.c code.c c2lib.c font8x8.h (later time, assets, input, audio, jobs, net)
  editor/engine/c2/         replay.c2 (#import "replay") and replay.h: the game API (rp_*), C² and plain C
  editor/render/            rd.h rd_sdl.c (later extract2d.h extract3d.h)
  editor/render/shaders/    *.vert *.frag (GLSL 450) -> shaders.h (editor/tools/shaders.py: SPIR-V, MSL, DXIL with dxc)
  editor/            editor.c (later panels/*.c2 plugins/)
  editor/tools/             shaders.py
  editor/engine/3rd/cui/    CUI 1.5.0 amalgamated (cui.h + cui.c), built with CUI_NO_APP
  editor/engine/3rd/sdl3/   SDL3 3.4 headers, x64/SDL3.dll + SDL3.lib
  editor/engine/3rd/c2/     C² 1.0.2 wip: c2.h (the API and the compiler), 3rd/ (MIR, minicoro, stb_sprintf), runtime/
  games/             pong/ (its systems in C²; later pong_c/ in C, asteroids/, a 3D sample)
  editor/tests/             headless tests, pixel tests (rd_sdl against editor/tests/*.png)
  docs/
```

SDL3 is vendored in `editor/engine/3rd/sdl3` (headers; Windows: `x64/SDL3.dll` and its import library `SDL3.lib`, the DLL copied
beside `replay2.exe` by the build, as Replay does). CUI is vendored amalgamated in `editor/engine/3rd/cui` (regenerate with CUI's `editor/tools/amalgamate.py`; `cui.c` builds
once, about half a minute). Build: `Make.bat` (MSVC) or `make` (gcc/clang, `SDL_DIR=` or pkg-config). C² builds once into `c2.lib` / `libc2.a`
(about a minute; `make tidy` drops it), and replay2 links with `/STACK:8388608` as Replay does. At run time the
systems need `editor/engine/c2/` and `editor/engine/3rd/c2/runtime/` beside the executable (or a folder up, or in the current folder).
Editor panels written in C² are JIT-compiled at start too: dogfooding.

## 13. Milestones

| | what | done when |
|---|---|---|
| M0 | skeleton: SDL3 window, `rd_sdl` dual init, CUI drawn by `rd`, a dockspace, a GPU-rendered quad shown in a CUI viewport panel | **built 2026-12**: Linux (lavapipe) checked, `--test` 0 pixels differ; Windows build untested |
| M1 | world + store + JSON5 folder worlds; tree and inspector panels | **built 2026-12** (§15): pong's data loads, shows and edits; saves byte-exact; undo |
| M2 | C² modules: systems (`tick`/`run`/`batch`), reload, guard, arenas, schemas from reflection | **built 2026-12** (§16): `games/Pong` plays (its five Replay systems, unchanged); a save while playing reloads; a crash stops one system; `batch` and schemas from reflection moved on |
| M3 | time: play/stop fork, snapshots, timeline, rewind, replays, headless | **built 2026-12** (§17): pong replays bit-exact from an input log (`editor/tests/pong.replay.json5`, `--headless --replay`); the timeline scrubs, rewinds and branches; Play/Stop is an undo step, not a fork |
| M4 | 2D render components complete + retained lists; code panel + console (C² REPL) | **built 2026-12** (§18): asteroids and lcd ported (systems in C², pictures, atlases, layers, nodes made and removed); code panel and console. Retained lists not done |
| M5 | 3D: meshes, materials, lights, shadows, cameras, picking, gizmo | the model viewer + a 3D sample game (§19) |
| M6 | plugins API + first ports (atlas, tilemap, particles, sfxr) | **built 2026-12** (§20 to §25): plugins hot-reload inside the editor; particles, sfxr, the asset browser, atlases, tile maps |
| M7 | rendering: blends, render targets for systems, materials with their own shaders (GLSL), instancing | **built 2026-12**: blends (§28); rd_cpu dropped (§29); views (§30); materials (§31); instancing (§32). (`rd_sdl` is SDL3 GPU; the game is drawn into a target the editor shows as a texture, §27) |

2D and 3D share M0–M3. M4 and M5 can run in parallel.

## 14. Open questions

1. **Name** (Replay² is only a working name) and the API prefix: keep `rp_` so C_GAMES.md games port unchanged?
2. **Repo**: a new repo, or a `v2` branch or folder of Replay?
3. ~~**Interned strings vs `char[N]`**~~: interned (decided in M1, §15).
4. **Typed-view writes**: mark blocks dirty when a mutable view is taken (proposed), or diff blocks at snapshot time (simpler, slower)?
5. **Kit's input expressions**: a small C evaluator, or a C² expression compiled per binding?
6. **CUI**: upstream it as-is plus your SDL3 backend patch, or vendor a fork? (Your backend isn't upstream yet.)
7. ~~**Shader language**~~: GLSL 450, compiled offline to SPIR-V and MSL (decided, §29).
8. Ask C² for #5 (suspend/resume from a hook) before M2's debugger, and confirm `c2 -C` covers reflection for AOT.

## 15. M1: what was built (2026-12)

- **editor/engine/value.c**: JSON5 read and written by its own code, not Kit's parser (kit.data's `3rd_json5.h`): that one
  asserts on bad input, takes only an object or list at the top (Replay's rules are a lone `720` or `true`), reads
  `1e5` as 1 and keeps escapes as they are. The fixes are the same ones C²'s `runtime/doc.c2` made to it, so the
  format doesn't change when C² takes over in M2. Canonical output: unquoted keys, shortest exact numbers, one line
  up to 100 columns, else one item a line.
- **editor/engine/world.c**: nodes in an array (index 1 the root) with generations; children in insertion order (folders
  load sorted by name); a column a kind; a typed row's file holds only its fields that aren't the default
  (`{ x: -280 }`); a `whole` schema is written as its one value (`color` as `[r, g, b]`, `hidden` as `true`); a text
  given as a lone string is its `value`. Strings are interned (open question 3: decided). Undo keeps a field's bytes
  (typed) or the whole value (value kinds) before and after; a write to the same field in the same commit merges (a
  drag); a write after undo drops the redo. Fields a typed file has that its schema hasn't are reported and dropped
  (M2: kept aside).
- **editor/engine/draw2d.c**: rect, circle, color (inherited), transform (2x3, relative to the parent), hidden; tree order,
  so pong's net is drawn over the ball, as in its folder order; one rd item a frame; picking by the same walk.
- Not yet: nodes added, renamed, moved or removed from the editor (the API has no removal yet), text drawn (M4),
  systems (M2), the timeline (M3).
- (M2) Text is drawn now, with an 8x8 font (§16); the net is still drawn over the ball.

## 16. M2: what was built (2026-12)

How to write a system: docs/SYSTEMS.md.

- **C²** is vendored in `editor/engine/3rd/c2` (1.0.2 wip, commit 19b2bdb: `c2.h` is now the compiler too, stb-style) and
  built once into `c2.lib` / `libc2.a` (`editor/engine/c2lib.c` + MIR's `mir.c`, `mir-gen.c`), as `cui.dll` is: a
  rebuild of the engine doesn't compile MIR. Make.bat links with `/STACK:8388608`, as C²'s own build does.
- **editor/engine/code.c**: a system is `systems/<name>/system.c2` (or `.c`); one C² instance each, sandboxed,
  deterministic, with debug info (a crash names its line) and an arena of its own (64 MB). The `rp_*` functions are
  handed over with `C2_add_symbol`, and `editor/engine/c2/replay.c2` declares them (`[[export]]`, as Replay's
  `runtime/c2/replay.c2`), so Replay's `games/pong_c2` systems compile unchanged. `requires`, `run`, `tick` and
  `on_key` are found by name after each compile. Every call goes through `C2_guard`. The folder is polled 4 times
  a second (mtime), and a changed file is compiled again with `C2_compile_file`: a failed compile keeps the old
  program (C²'s rule), and a good one replaces it between ticks, so `C2_safe_reload` and `C2_keep_previous`
  aren't needed.
  - Differences from §5: compiles run on the main thread (about 0.2-0.3 s a system, most of it the runtime's
    `#import`), so opening pong takes about 1.3 s. A worker thread comes when that matters (C2 isn't thread-safe,
    but one instance a thread is fine). Typed views are **copies** written back when the call returns, as in
    Replay, not pointers into the store (§5.2): rows are `float`, views are `double`. `batch()` and schemas from
    reflection are not done: pong's components are the engine's (`editor/engine/components.c`) or value kinds.
- **Paths** (`rp_num(n, "transform.y")`): the first name is the component; then a typed field by name, or `[i]` for
  the i-th field (`text[0]`) or a colour's channel (`color[2]`); a value component's keys and indexes, as deep as
  they go. Writing adds a missing component (recorded); `rp_unset(n, "hidden")` removes it.
- **editor/engine/world.c**: components are added and removed in the undo log now (`world_attach`, `world_detach`; their
  files are deleted at the next save). A write merges with the same field's earlier write anywhere in the same
  commit (a hash a commit), not only the last one, so a play session is one change a field, however long it plays
  (pong: under 200). A save leaves a file alone when its bytes are already there. A node with no components is still
  a folder (`systems/ball/`).
- **Play** (§7) is an undo step, not a fork: Play commits `play`; every write until Stop goes in that one step
  (the editor's edits too); Stop undoes it and puts back the world's unsaved-changes count. Fork and snapshots come
  with M3's timeline. Undo, redo and save are off while playing. The tick is fixed (1/60 s); a frame runs as many
  ticks as the time that passed, 5 at most.
- **Keys**: while playing, the editor gives the game SDL's key names in lower case (`on_key`), unless a text field
  has the keyboard or Ctrl is held. F5 plays and stops. Standalone gives the game every key; Esc is pong's (play
  again), so closing the window quits.
- **draw2d**: text, with an 8x8 font (SDL's debug font: the public-domain VGA font, `editor/engine/font8x8.h`), size units
  a pixel, from the node's origin at its top left (as Replay's `centre()` expects). Pong's score and banner show.
- **Tests** (`--test`, 41 more checks): pong's systems compile in order; the ball moves; `w` moves the left paddle
  (`/data/input/p1 held.w`); the computer moves the right one; a point is scored and the HUD shows it; the game ends,
  the banner shows (its `hidden` removed), space plays again; Stop gives the world exactly as loaded, with nothing
  to save; Redo gives it back as played. A small world checks that a compile error is reported with its line, that a
  crash stops one system and the others go on, and that saving two systems reloads them (the crashed one runs again).
  Linux: everything passes, with ASan and UBSan clean (only SDL's X11 leaks).
- Not yet: `batch`, `on_add` / `on_remove` / `interval`, components from reflection, `rp_spawn` / `rp_remove` (node
  removal isn't in the world yet: M3), `rp_random`, players 2-4 locally, the debugger (§5.5), the code panel (M4).

## 17. M3: what was built (2026-12)

- **editor/engine/timeline.c**: a play session's time. Tick 0 is a snapshot; so is every 30th tick (0.5 s of game time).
  Keys given to the game are logged with the tick they came before. Seeking to a tick restores the last snapshot
  at or before it and runs the ticks from there with the logged keys (quietly: `rp_log` was heard the first time),
  or just runs on when the tick is ahead and no snapshot is closer. Going on from a tick behind the furthest (a key,
  a tick) starts a branch: the log and snapshots after it are dropped. The game's clock (`rp_time`) is the tick
  times 1/60, never a sum, so a seek and a straight run give the same value.
- **Snapshots** (`world_snapshot`, `world_restore`) copy every row (typed: its bytes; values: a copy). They are not
  §6.3's copy-on-write blocks yet: pong's is about 6 KB, so a minute is about 0.7 MB. Restoring writes only the
  differences, through the recorded writes, so a session that seeked and branched is still one undo step: Stop
  gives back the world exactly. Nodes aren't made or removed by systems yet, so a snapshot's nodes are the world's.
- **`world_hash`**: FNV-1a over every node's path and its components in kind order (strings as text, values as their
  canonical JSON5, rows as bytes): what replays compare.
- **Replays**: `{ world, ticks, hash, inputs: [[tick, "key", down, player], ...] }` (JSON5). The editor's timeline
  saves one beside the world's folder (`games/Pong.replay.json5`). `replay2 --headless` plays without a window:
  `--ticks N --key w@10-40 --record f` makes one, and `--replay f` runs one and exits 1 when the hash differs (CI).
  `editor/tests/pong.replay.json5` (3600 ticks, 16 keys, a game over and a restart) was recorded on Linux, and `--test`
  replays it: on Windows it checks that C²'s determinism holds across systems and compilers (an -O1 sanitizer build
  gives the same hash on Linux).
- **The editor**: while a session lasts, a strip under the viewport: back to the start, the scrub bar (dragging
  pauses; Play goes on from there, as a branch), the time (orange when behind the furthest tick), speed (x0.25 to
  x4) and save the replay. Interpolation between ticks (§7) isn't done: frames show the last tick.
- **Tests** (`--test`, 23 more checks): 900 ticks with keys; seeking to 237, 100, 900, 0, 600, 237 and 900 gives the
  hashes of the straight run; a saved replay run in another world gives the same hash, and so does the checked-in
  one; a branch at 300 drops the later keys and snapshots; Stop after all that gives the world as loaded.
  Headless: 3600 ticks in under a second (after the systems' compile). ASan and UBSan clean.
- Not yet: copy-on-write snapshots (§6.3), interpolation, snapshots thinned out over long sessions, a replay's
  keys shown on the timeline, player 2-4 input, nodes made or removed by systems (then snapshots must hold the
  node tree too).

## 18. M4: what was built (2026-12)

- **rd**: images (`rd->image`: RGBA8 pictures, replaced in place when changed; `image_free`). Vertices carry uv;
  an item has an image (none: white) and nearest or bilinear sampling. The 2D pipeline blends premultiplied (the
  shader multiplies colour by alpha); rd_cpu samples and blends the same way (`--test`'s pixel test has an image
  now: 34 pixels of 65536 differ, at edges).
- **editor/engine/assets.c**: `/assets/x.png` from the world's folder (SDL_LoadPNG), loaded when first drawn, loaded again
  when the file changes; atlases (`x.atlas`: `{ image, frames: [{ name, x, y, w, h }] }`, JSON5 but not `.json5`, so
  the world doesn't take one for a component).
- **draw2d**: the `image` component (a picture or an atlas frame; w, h; a tint and alpha; `at: "sheet"` puts a
  frame where it is on its sheet; smooth); layers (a `layer` value, inherited, drawn in `/data/layers`' order); the
  game area from `/config`'s `window` (`{ w, h }`), and what crosses its edge is cut; one rd item a run of one image.
- **Nodes made and removed** (`world_spawn`, `world_remove`), recorded: a removal records its components' values
  first, so undo puts the subtree back, at its place: siblings stay in index order and indexes are never reused.
  Snapshots hold which nodes are alive, and a restore makes and removes the differences (recorded too), so the
  timeline seeks through a game that makes and removes hundreds of nodes. Merging a field's writes stops at a
  component added to or removed from that node (it was any node's before: asteroids broke it).
- **Systems**: `rp_spawn`, `rp_remove`, `rp_name`, `rp_set_json`, `rp_key`. A world's `lib/` folder holds shared C²
  modules (`#import "space"`); saving one compiles every system again. `run(n)`'s views are written back as each
  `run` returns. `requires()`'s components are looked up by name each tick (made if none has them yet: a system
  can require rocks before the first rock).
- **asteroids and lcd**, ported: `editor/tools/lua2json5.py` now copies assets, converts atlases and keeps
  `systems/order`; their Lua systems were written again in C² (asteroids 7 and a module, about 450 lines; lcd 3).
  Offline only: Replay's online play (replication, prediction), events (`w:event`: the sparks are made where they
  burst instead), savegames and the debug drawing aren't here yet.
- **The editor**: a Code panel (the selected system's file in CUI's code editor; Ctrl+S saves and it compiles
  again; an error's or crash's line marked, a button goes there; reloaded when the file changes and nothing is
  unsaved) and a Console (a line of C²: an expression's value printed, else statements; `w` and `n`, the selected
  node; sandboxed and guarded as a system; an undo step of its own when stopped).
- **Tests** (`--test`: 139 checks, and the pixel test): the deliberate errors are caught and counted, not printed, and the engine logs
  only warnings while testing; pong is compiled once for every test. New: nodes spawned, removed, undone, at their
  place; lcd played (a key moves the worker, segments lit, beats and misses, Stop); asteroids played (rocks,
  sparks and shots made and removed, over 60 nodes at once), seeked back and forth to the same hashes, and Stop takes
  every made node away; `editor/tests/asteroids.replay.json5` replayed; the console. ASan and UBSan clean.
- **Costs** (Linux): each compiled system takes about 20 MB (MIR's context and C²'s runtime): asteroids' 7 make
  the process 172 MB before it plays. Ten minutes of asteroids grow it by about 115 MB (the play's undo step and
  the snapshots: copy-on-write blocks would shrink both). Headless it runs about 70 times faster than real time.
- Not yet: retained draw lists (§8.2: draw2d still walks the tree each frame; fine at this size), lines and
  cameras, real fonts, sound, gamepads, a second local player, the assets in the tree (a texture viewer).

## 19. M5: what was built (2026-12)

- **rd**: meshes (`rd->mesh`: vertices `{ p, n, uv }` and 32-bit indices, replaced in place; `mesh_free`) and
  `pass3`: one 3D pass into a target, `rd_item3`s (a mesh, its model matrix, a colour, an image, wire, unlit),
  a view-projection, a sun (direction, colour), ambient light, and shadows (a light view-projection, a map size, a
  bias). A target is an image too (`RD_TARGET_IMAGE(t)`), so a 3D picture is drawn by the 2D pass like a picture.
  - rd_sdl: a depth texture a target (D32_FLOAT where it can be sampled, else D16 or D24), three pipelines
    (meshes, the same with fill mode line for wireframes, and a depth-only one for the shadow map, with slope-scaled
    depth bias), one shadow map (sampled, 3x3 PCF), shaders `mesh.vert|frag` and `shadow.vert|frag`. No culling:
    OBJ files' windings vary.
  - rd_cpu: the same in software: a depth buffer, clipping at the near plane, perspective-correct uvs and
    normals, Lambert, a shadow map biased as rd_sdl's pipeline is, edges for wireframes. The pixel test has a 3D
    scene now (a textured floor, a cube, a ball, a wire torus, shadows): 15 pixels of 65536 differ.
- **editor/engine/meshes.c**: the built-in shapes (Replay's: cube, sphere, cylinder, cone, capsule, torus, triangle,
  plane; 1 m, centred) and OBJ files (v, vt, vn, f: polygons as fans, negative indices; no normals: flat ones).
  **assets** keeps them as it keeps pictures: `mesh: "cube"`, `"/assets/x.obj"` (reloaded when the file changes),
  or `"file:<path>"`; and the camera targets (one a camera node; rd has no target_free yet: they live as long as
  the assets).
- **Components**: `transform3d` (x, y, z; rx, ry, rz, radians, applied y, x, z; s, and sx, sy, sz), `mesh` (its
  name, color, texture, wire, unlit) and `camera3d` (a value: Replay's fields, editor/engine/draw3d.h). A camera3d node is
  a 3D viewport: draw2d asks draw3d for its picture (its subtree's meshes, from its eye) and draws it at the node,
  w x h units; its subtree isn't drawn in 2D. One sun, shadows in a box round `at`. Several cameras: several pictures.
- **Picking**: a click in a camera's picture casts a ray through it, against the meshes' bounds and then their
  triangles; the nearest mesh node is selected (none: the camera). **The gizmo**: a selected 3D node with a
  transform3d gets three arrows (its parent's axes, a fixed share of the view); dragging one moves it along that
  axis, recorded as one undo step a drag; the selected mesh is boxed (its bounds, wire).
- **The editor's camera** (after §19's first build): a camera3d node seen from the editor's own eye, kept in the
  editor (`draw2d_view.fly`: drawing, picking and the gizmo use it; the world isn't written, so undo, saving and
  replays don't see it). Right mouse held in the viewport flies it (relative mouse mode; WASD, Q / E, Shift, the
  wheel for speed); F frames the selection; Home or "Game camera" drops it. While flying, keys aren't the game's.
- **Games**: `games/Viewer`, the model viewer (an orbit camera round a model on a floor; its model, a trefoil knot,
  made by a script; `replay2 --view f.obj` opens it with any OBJ centred and scaled to fit); `games/Coins3d`, a 3D
  game (a cube to steer, 12 coins, 3 rolling balls, 3 lives, a follow camera, a HUD on its own layer) and
  `games/Shapes3d` (Replay's: the built-in shapes, solid and wire).
- **Tests** (`--test`: 167 checks, and two pixel tests): the shapes' sizes and indices; OBJ parsing (a quad,
  negative indices, flat normals, uvs, bounds, errors with their line); the viewer's model; coins3d compiled and
  `editor/tests/coins3d.replay.json5` played back bit-exact (coins got and hidden, a life lost), then seeked; picking and
  the gizmo's place on both backends. ASan and UBSan clean.
- Not yet: materials beyond a colour and a texture (no specular, normal maps or PBR), point and spot lights, one
  shadow map for one sun (no cascades), glTF, skinned meshes, a rotate and scale gizmo, frustum culling (every mesh
  is drawn: fine at this size), MSAA.

## 20. M6: what was built so far (2026-12)

- **Plugins** (editor/plugins.c, docs/PLUGINS.md): a folder of `plugins/` with a `plugin.c2`, compiled by C² into a
  program of its own (an arena, a crash guard, its call stack in errors), compiled again when a file of its folder
  changes. CUI's API comes from `C2_load("cui.h", cui.dll)`: the header as C² reads it, the functions from the very
  library the editor uses, so a plugin builds its UI with the editor's own context. Not sandboxed (it saves files)
  and not deterministic (it's a tool, not the game). A failed compile keeps the last code running, with its errors
  shown; a crash stops it until it compiles. Documents: `files()`, `open()`, `tab()`, `save()`, `close()`; their
  memory is the plugin's arena's, kept across reloads. `ed_canvas` wraps cui_canvas so that painting is guarded too.
- **The editor**: an Assets panel (the world's `assets/`, a plugin's name beside what it opens; New: the plugins'
  `templates/`) and an Asset panel (a tab an open document, Save and Close; Ctrl+S saves when it was clicked last).
  CUI has no call to bring a dock tab forward: the layout's text is saved, its `*` moved, and loaded again.
- **Particles** (editor/engine/particles.c): Replay's effects (the same settings, eight presets, a Lehmer generator, its
  check), `.pfx` files in JSON5 (saved canonical). draw2d plays a node's `particles` (`"fire.pfx"`, `"smoke"`,
  or `{ value, <fields> }`), one emitter a node, visual only (the wall clock steps it; it isn't world state), its
  particles where they were made. assets reads effects as it does pictures, again when their files change, so a
  save in the plugin shows in the game at once. `games/Particles` is a demo. Not yet: additive blending (shown a
  little brighter), 3D particles (Replay's particles3d), the preview's zoom and pan.
- **plugins/particles**: the first port, about 180 lines of C²: the live preview, the settings in inspector groups
  (rate, burst, cycle, shape, life, angle, spread, speed, gravity, drag, spin, size, colours, blend, squares), the
  presets, unsaved changes shown, a template.
- **Tests** (`--test`: plugins, 16 checks): presets, an effect's defaults and limits, a broken file, a save read
  back byte-exact, the same seed giving the same particles, a rate's count, a burst; every plugin compiles; the
  particles plugin opens, saves and closes a document through the host. ASan and UBSan clean.
- **sfxr** (editor/engine/sfxr.c): DrPetter's sfxr from Replay's runtime/sfxr.lua: the parameters, the seven generators,
  Randomize, Mutate (Replay's seeded generator) and the synth. Its output matches the Lua's: every length, sample
  and parameter of 23 sounds compared, the same to float precision. `.sfx` files in JSON5, `.wav` export.
- **Sound** (editor/engine/audio.c): SDL3, a stream a sound (SDL mixes them), 16 at once (the oldest gives way), volume,
  pan, pitch. Sounds are cached by file, rendered once (an .sfx) or converted (a .wav), read again when changed.
  Systems: `rp_sound` / `rp_sound_ex` (docs/SYSTEMS.md); not world state, so a replay's hash doesn't see them;
  silent while the timeline re-runs ticks (code_quiet) and with no device. The editor and the player open the
  device; headless and `--shot` don't. games/Asteroids plays a shot, a rock breaking (panned, pitched by size)
  and a ship hit. Not yet: .ogg / .mp3 / .flac (Replay's dr_* and stb_vorbis), music streams, buses.
- **plugins/sfxr**: the editor: generators, Randomize, Mutate, wave and volume; the wave drawn (the sound across,
  half a second at least); the sliders in their groups; play on release; Export .wav (beside the .sfx). In a
  narrow panel the wave goes above, the generators and sliders side by side below.
- **Tests** (`--test` plugins: now 30): sfxr against Replay's values, a .sfx round trip, limits, wave by name, a
  .wav; the sfxr plugin opens and saves; sounds through SDL's dummy driver (an .sfx, a .wav, a missing one, 20
  at once with 16 voices, stop all) and rp_sound silent while quiet. UBSan found a qsort of no systems (fixed).

## 21. The asset browser (2026-12)

Moved ahead of M6's atlas and tilemap (asked for). The Assets panel is a content browser like UE5's, docked below
the game view beside Log and Console (editor/browser.c, `browser_panel`: the editor gives it CUI, rd, assets,
plugins and the world's folder, and gets back a file to open and a file dragged).

- **Tiles or a list.** A tile: a preview, the name (cut with … when long), a strip in its kind's colour (folder,
  picture, mesh, particles, sound, data, file). The list: icon, name, kind (and the plugin that opens it), size.
  A slider sizes the tiles. The line under the files: the selected file's path, size, and a picture's pixels or a
  sound's length.
- **Previews**, made a few a frame and again when the file changes: a picture scaled to 192 px at most (pixel art
  drawn in whole steps); a mesh rendered once into a target of its own (rd's pool) and shown with `ui_texture`; an
  effect's particles one second in; a sound's peaks across its length (an .sfx rendered, a .wav converted).
  Others: an icon and the extension.
- **Moving about.** A double-click (or Enter) opens a folder or a file (the plugin that claims it); Back
  (Alt+Left), Up (Backspace), the path bar's segments. The search looks in the folder and below: a part of the
  name, any case, or with `*` / `?` the whole of it. The folder is read again each second (new files show up).
- **Files.** Right-click: Open, Rename (F2, typed in a field), Duplicate (`ship2.png`), Copy path
  (`/assets/...`), Show in folder (the system's file manager), Delete (Del: moved to the world's `.trash/`, to put
  back by hand; the browser hides dot folders). New: a folder, or a plugin's template. Renaming doesn't change the
  paths nodes use (said in the log).
- **Drag and drop.** A file dragged onto the game view (stopped) becomes a node that shows it where it's let go, an
  undo step ("place ship"), selected: a picture an `image` node under /objects at that point (whole units), a
  `.pfx` a `particles` node; a `.obj` goes into the 3D view under the mouse (a child of its camera3d node) where the
  ray meets the ground (y = 0; `draw2d_ground`). A sound says how to play it (`rp_sound`); others say no node
  shows them.
- **Tests** (`--test` browser: 10): the search's matching, a drop's game point at two target sizes, the ground
  point under a 3D view's centre against the camera's ray, and nothing outside the view.
- **Not yet**: thumbnails cached on disk, several selected, dragging files into folders, a picture viewer plugin
  (a double-clicked PNG has no editor yet), an atlas frame as a tile.

## 22. Opening a path in a world; the code editor's carets (2026-12)

- **A path inside a world opens that world.** `replay2 games/Asteroids/assets` (or `assets/rocks/big.png`, or
  `objects/ship1`, or `objects/ship1/image.json5`, or `.` from inside one) opens the nearest folder up that has
  `config/` or `systems/`, and shows where the path pointed: in `assets/`, the Assets panel at that folder with
  the file selected; elsewhere, its node selected (a component's file: its node). A path in no world opens as
  before (replay2.c `find_world`; the editor's `editor_browse`, the browser's `browser_show`).
- **Ctrl+M** jumps to the matching bracket or quote: beside one, to beside its partner on the same side, so
  pressing again comes back; between brackets, to just inside the one that opens them; Shift+Ctrl+M selects.
  Quotes: `'`, `"`, `` ` `` on the same line, backslash escapes skipped.
- **Ctrl+D**: at a caret, selects its word; with a selection, adds a caret on the next place with the same text
  (case counts; whole words when the first Ctrl+D picked a word; wrapping round), which becomes the main one.
  **Alt+click** adds a caret. Typing, Backspace, Delete, Enter, Tab, the moves, copy (every selection, a line
  each), cut and paste (as many lines as carets: one at each) act at every caret, the furthest on first, as one
  undo step; Esc or a click goes back to one caret; undo goes back to one too.
- Both are in CUI's code editor (every one: the Code panel, plugins'), patched in editor/engine/3rd/cui/cui.c and cui.h;
  the change as a patch for CUI: editor/engine/3rd/cui/cui-editor-carets.patch. cui.dll has to be built again.

## 23. Menus, the texture viewer, the atlas packer (2026-12)

- **The menus**: the burger (top left) shows or hides a menu bar: World (Open world... and Ctrl+O: the system's
  folder dialog; the recent ones, `replay2.ini`'s `[recent]`; Save; the world's folder; Quit), Edit (Undo, Redo,
  with what they take back), Play (Play / Pause, Step, Stop), View (the panels, checked; Reset layout; Style...),
  Plugins (each plugin: its name and the files it opens, its own items, its folder), Help. The panel toggles left
  the toolbar for View. Another world opened: unsaved changes ask first (Save, Don't save, Cancel); replay2.c lets
  the old world, its systems, timeline and pictures go and loads the new one (`editor_take_world`).
- **Plugins' menus**: `void menu(cui_ctx *ui)` in a plugin adds its items to Plugins (called while the menu is
  open, guarded like the rest). `ed_open(path)` opens a file in the Asset panel; `ed_file_time(path)`.
- **plugins/pictures**: the texture viewer (Replay's texviewer): zoom, pan, fit, 1:1, a checkerboard; shown again
  when the file changes. A picture on the command line (`replay2 games/Asteroids/assets/ship.png`) opens in it.
- **editor/engine/atlas.c**: atlases packed (MaxRects, best short side fit; the biggest first; padding between and none
  at the edges; power-of-two sides 32x16, 32x32, 64x32... as small as fits, else squares growing by 16 and cut to
  what's used; too many for max_size: what fits, said). A frame's name is its picture's path beside the atlas
  without the extension; an image component asks for it by name or a name's end ("big" for "rocks/big"). Sheets
  are `<name>.atlas.png` and never packed themselves. A cut atlas's segments: 8-connected patches of the picture
  that aren't transparent, `seg1`, `seg2`..., none added inside one already there. The file keeps its first `//`
  comment lines when written.
- **plugins/atlas**: the pictures (sorted; a tick each: untick, left out), the sheet as it will be written (hover a
  frame for its name, size and place; click selects), the sources, padding, most size, power of two. Narrow panels
  put the list under the sheet. Packed again on every change and when a picture changes on disk (checked each
  second). A cut atlas: Find segments, a part dragged on the picture (`part1`...), rename, delete (Del).
- **Tests** (`--test` atlas: 16; plugins: 35): packing six generated pictures (one excluded) into 128x128, inside,
  2 px apart, named, their pixels where their frames are; written and read back (the comment kept); not a power of
  two: cut to what's used; too small: what fits and why; a cut picture's three segments (a diagonal touch joins),
  none new the second time; every atlas of a world packed. Which plugin opens what; the atlas plugin's menu.

## 24. Startup: compiled when needed (2026-12)

Measured (asteroids, Linux): 2.4 s to the first frame, of which 1.5 s compiling its 7 systems and 0.6 s its 4
plugins. Now 0.16 s (the world), 0.34 s (a picture: the pictures plugin compiled, the rest not). The Log says how
long each part took (`startup: ...`).

- **Systems** (the editor's: `code_new_lazy`): found, not compiled. Compiled when needed: Play compiles the ones
  waiting first ("play: 7 systems compiled first"); a system shown in the Code panel compiles; a changed one
  compiles at once, as ever. Headless runs, `--standalone`, shots and the tests compile all at the start.
- **Plugins** (`plugins_new_lazy`): what each opens is read from its text (`files(void) { return "png jpg"; }`)
  without compiling it; a plugin compiles when a file of its opens, when the Plugins menu opens (their items), or
  when idle. One that can't be read that way compiles at once.
- **Idle**: after 0.7 s with no input and not playing, one waiting system or plugin compiles a frame (systems first),
  so they're ready before they're needed, without a pause while someone works.
- **A file in no world** (`replay2 C:/pics/ship.png`): an empty world in that folder (nothing read), the Assets panel
  showing the folder, the file opened; not a recent world.
- **The texture viewer** draws itself now (the wheel zooms at the mouse from a quarter of fitting to 64x; dragging
  pans at any size, a corner kept in view; double-click: 1:1 there, again: fit; a pixel grid from 8x; the pixel
  under the mouse). CUI's viewer kept a picture smaller than the view centred, so it couldn't be dragged.
- **Tests**: games 41 (lazy systems: none compiled, one asked for, the rest), plugins 39 (lazy plugins: what they
  open known, a picture opened compiles only pictures, the rest).

## 25. Tile maps; no world given: games/ (2026-12)

- **editor/engine/tilemap.c** (Replay's plugins/tilemap map.lua): a `.tmap` (JSON5): `tileset` (beside it, or
  "/assets/..."), `tile` (px), `w`, `h` (cells, at most 512), `auto` (auto-tile kinds: `{ shore: { first: 64, n: 47
  } }`), `layers` (`name`, `visible`, `z`, `rows`: two hex digits a cell, `..` none; `digits: 4` past 255). Edits:
  set, a stamp painted, a rect (the stamp repeated, or erased), a fill (the cells like it, touching), resize (top
  left kept), layers added and removed (one always stays), the drawing order (by z, then place), copies.
  Auto-tiles as Replay's: a cell's mask sums its neighbours of the same kind (N 1, NE 2, E 4, SE 8, S 16, SW 32,
  W 64, NW 128; a corner only with both its sides; off the map counts as the same), and the 47 masks that can be,
  in order, give the tile (16: the older 4-neighbour sets).
- **The `tilemap` component**: `{ value: "/assets/island.tmap", layer: "", color, smooth }`, drawn by draw2d with
  its top left at the node (every visible layer by z, or the one named), a quad a cell; picked by its rectangle,
  framed when selected. assets.c reads a map once and again when its file changes (a bad edit: the last good one
  stays).
- **plugins/tilemap**: the tools (Paint, Rect, Fill, Erase, Pick; B R F E I), the layers (a tick shows one; + and
  the bin; a click on the selected one renames it), Auto-tiles, the tileset (a click, or a drag: a stamp); the map
  (LMB the tool, RMB erases, Alt+LMB picks, MMB pans, the wheel zooms at the mouse, Fit; the layers above the one
  edited faded; a grid when the cells are big; the stamp shown where it would go); the cell under the mouse (its
  tile, its auto kind), the size (Resize). Its own undo (48 steps: the map copied before each edit; the editor
  leaves the Asset panel's Ctrl+Z / Ctrl+Y to it). Narrow panels: the map on top, the rest under it. A map whose
  tileset is "tiles.png" and missing gets the plugin's copied beside it. Its tiles.png and the island map are
  Replay's (CC0, LICENSE-tiles.txt), the island converted from Lua to JSON5.
- **games/Island**: a node with the island's tilemap; edit the map, save, the game view shows it at once.
- **No world given** (`replay2` alone): the games/ folder in the Assets panel, nothing loaded; a double-click on a
  folder that's a world (config/ or systems/ in it) opens it, here and in any folder.
- **Plugins' API**: tile maps (`tmap_*`), `ed_plugin_dir()`, `ed_copy_file()`.
- **Tests** (`--test` tilemap: 20): a stamp, painting, a rect, a fill, erasing; auto-tiles (alone, in a 3 x 3, the
  map's edge); z order; saved and read back (4 digits too); resize; layers; copies; games/Island's map, its
  tileset, its node.
- **Startup, measured further**: a C² compile costs ~75 ms (150 with debugging on) even for an empty file: the
  runtime (runtime/*.c2, 18 files) is imported into every .c2 program and compiled again for every instance; the
  file itself is a few ms. C² compiles from one thread at a time (its front end keeps ~245 globals).

## 26. A folder that isn't a world; 2D nodes dragged (2026-12)

- `replay2 games/` (any folder with no config/ or systems/, in no world) is shown like `replay2` alone: the folder
  in the Assets panel, its worlds opened by a double-click. (It loaded as one world before: every game's nodes.)
- In the game view, stopped: press on a 2D node (one with a transform) and move the mouse over 3 points: it follows
  (x, y in whole units; Ctrl: steps of 8), selected, one undo step a drag ("transform.x, y of /objects/ship1"). A
  click without moving still just selects. (Its parent's own scale and rotation aren't undone: the mouse's move is
  taken as the node's.)
- M6 is done (§20 to §25: the plugin host, particles, sfxr, the asset browser, atlases, tile maps).

## 27. Input actions and pads; tile maps and collisions in games; hop; M7 (2026-12)

- **Keys in the world.** Every key and pad button the game gets goes into `/input/p<player>`: `held`, and for one
  tick `pressed` or `released` (value components, key name -> true; cleared after the tick). So input saves,
  rewinds and replays like the rest, and systems need no input system of their own (`on_key` still runs).
  `rp_key_down`, `rp_key_pressed`, `rp_key_released`.
- **Actions** (Replay's): `/config`'s `actions` (`config/actions.json5`), names for lists of keys. `rp_action`,
  `rp_pressed`, `rp_released`, `rp_axis`. Player 0: any player. Not yet: rebinding per machine.
- **Pads** (`editor/engine/pads.c`): SDL's gamepad events turned into keys (`"pad a"`, `"pad left"`...) and given to
  the timeline as keys are (`tl_key`), so a pad records and replays the same. The left stick and the triggers
  are buttons past half way (back under a third). Pad n (in the order they're plugged in) is player n. In the
  editor they're the game's while it plays.
- **Tile maps in games.** A node with a `tilemap` is the map systems ask about: `rp_tile`, `rp_set_tile`,
  `rp_map_size`, `rp_map_cell`, `rp_map_point`, `rp_map_solid`, `rp_map_move`. The file stays the editor's; the
  game's changes are the node's `tiles` component (`{ "items:13,13": -1 }`), drawn over the file's cells by
  draw2d and read the same way by `rp_tile`: saved, rewound, replayed, and gone on Stop. Solid is a layer: hop
  has `ground` (solid), `hazard` (lava), `decor`, `items`. `rp_map_move` moves a box an axis at a time in steps
  under half a cell, so nothing goes through a wall at any speed. The engine reads the map file itself (code.c,
  again when it changes), not through the drawing's assets.
- **Collisions**: `editor/engine/c2/collide.c2`, a C² module (`#import "collide"`), Replay's collide.lua as C²: plain
  math, compiled with the systems that import it. The console imports it.
- **games/Hop**: Replay's platformer, its three systems in C² (level, player, hud). Not ported: its options menu.
- Three checked-in replays (pong, asteroids, coins3d) have new hashes: their worlds now hold `/input`.
- **M7.** The plan's M7 (a custom rendering API through `rd_backend`) is already the case: `rd_sdl` is SDL3's GPU
  API (D3D12, Vulkan, Metal), `rd_cpu` is a second backend that passes the same pixel tests, and the game is drawn
  into its own target (`rd_target`) that the Viewport panel shows as a CUI texture (`ui_texture`), so it is
  composited with the editor's panels. What could come next on rendering: additive and other blend modes per
  node, materials with their own shaders (HLSL through SDL_shadercross, or GLSL), instancing for particles and
  tiles, render targets for systems (a minimap, post effects).

## 28. M7 (as redefined): blend modes (2026-12)

- `rd_item.blend` (`rd_blend`): alpha (over: ONE, ONE_MINUS_SRC_ALPHA), add (ONE, ONE), multiply (DST_COLOR,
  ONE_MINUS_SRC_ALPHA), screen (ONE, ONE_MINUS_SRC_COLOR), on the shaders' premultiplied colour; add, multiply and
  screen keep the target's alpha. rd_sdl: a quad pipeline a blend (the same shaders), bound when an item's blend
  differs from the last; rd_cpu: the same sums in software.
- A node's `blend` component (a string: "alpha", "add", "multiply", "screen") holds for it and its subtree (a
  child's own wins), for everything 2D it draws: images, shapes, text, tile maps, a 3D camera's picture. The
  editor's marks (the selection frame, the gizmo) stay "alpha". draw2d splits its runs by blend as it does by
  image.
- Particles with `blend: "add"` are added now (they were drawn a little brighter instead). The particles
  plugin's preview, drawn by CUI, still fakes it.
- rd_cpu's triangles follow a fill rule now (edges worked out the same way for both triangles that share them,
  top-left edges own the pixels on them), so a quad's diagonal isn't drawn twice (it showed with add): the 2D
  GPU vs CPU test went from 34 differing pixels to 8.
- Tests: `test: blends` (each mode over a known colour, on both backends, against the sums); the 2D GPU vs CPU
  scene has an added, a multiplied and a screened rectangle.
- games/Particles: the torch has a glow (`objects/torch/glow`: a soft picture, `blend: "add"`).
- Not yet: blends for 3D items (they'd need their own pipelines, no depth writes).
- Next for M7, to decide: materials with their own shaders (which language: open question 7; SDL_shadercross at
  run time, or shaders compiled by editor/tools/shaders.py only), render targets for systems (a minimap, split screen,
  post effects), instancing.

## 29. rd_cpu dropped; shaders stay GLSL (2026-12)

- **rd_cpu is gone** (editor/render/rd_cpu.c). It couldn't follow rd_sdl once materials have shaders of their own, and
  SDL_GPU needs none: without a GPU, a software Vulkan driver does it (lavapipe, on Linux and in the tests here;
  SwiftShader). `--cpu` is gone; when SDL_GPU can't start, a message box says why, instead of falling back.
- **The rendering tests** draw with rd_sdl only: the blends against their sums, and the 2D and 3D scenes against
  pictures checked in (editor/tests/render2d.png, render3d.png; written by `replay2 --test --golden`, here on lavapipe).
  GPUs differ a little at edges and in lighting, so up to 1% (2D) and 2% (3D) of the pixels may be off by more
  than 8. The picture made is written as test_render2d.png, test_render3d.png. Picking and the gizmo as before.
- **Shaders: GLSL 450, compiled offline** (editor/tools/shaders.py: SPIR-V by glslangValidator, MSL by spirv-cross; DXIL
  when dxc is there), as Replay ended with (its editor/shaders/*.vert|frag, GLSL 450 to SPIR-V; Vulkan on
  Windows too). Open question 7 is decided. Materials' shaders will be compiled the same way, not at run time.

## 30. M7: views (render targets for 2D) (2026-12)

- A node's `view2d` component: `{ w, h, x, y, zoom, of, clear }`. draw2d draws the world (or the subtree `of`
  names) around x, y into a target of its own (assets_target, keyed by the node; as many pixels as it covers on
  screen, up to 4096 a side), with its own walk (layers, blends, the same code), then shows the target where the
  node is, w x h units, tinted by its colour. The view's pass is recorded before the main one, so it's ready when
  sampled. Inside a view no view is drawn (no picture of itself). Picked as its rectangle; outlined when selected.
- Systems move it like any component (`view2d.x`, `.y`, `.zoom`): games/Hop has a lens in its HUD on the player.
- Tests: the 2D reference scene has a view (`/mini`: /a, twice as big); editor/tests/render2d.png written again.
- Not yet: a view's target is kept after its node is gone (rd_sdl has 64 targets); 3D cameras are drawn inside a
  view as elsewhere; post effects on a view wait for materials' shaders (next), then instancing.

## 31. M7: materials (2026-12)

- **A material** is a fragment shader of the world's: `assets/<name>.frag`, GLSL 450, written against
  `editor/render/shaders/material.glsl` (it `#include`s it and defines `vec4 material(vec2 uv, vec4 color)`; the header
  has `main`, which premultiplies). It gets the item's image (`tex(uv)`), `u_time`, `param(0..7)`, `u_size`,
  `u_texel` (rd.h's `rd_material_ubo`: one uniform block, set 3; the image, set 2).
- **Compiled offline**: `python editor/tools/shaders.py <world folder>` turns each `.frag` under it into `.frag.spv`
  (glslangValidator) and `.frag.msl` (spirv-cross) beside it; those are checked in with the world. No shader
  compiler in the engine.
- **rd**: `rd->shader(spv, msl)` makes an `rd_shader` (the backend takes the form its GPU wants), `shader_free`;
  `rd_item.shader` and `.params[8]`; `rd_pass.time`. rd_sdl keeps the quad vertex shader and makes a material's
  pipelines (one a blend) when first used; a pipeline that won't build drops the material (drawn plain, logged).
- **assets_shader(a, "/assets/lens.frag")** loads the compiled files, again when the `.spv` changes (recompile while
  the game plays: it shows at once); a bad one keeps the last good one.
- **draw2d**: a node's `material` component (`{ shader, params }`) holds for it and its subtree, as `blend` does
  (`shader: ""`: the built-in again). Runs split by shader and numbers too. The editor's marks stay plain. The
  clock is the game's while it plays (code_time), else the wall clock's (draw2d_view.time).
- **Post effects**: a material on a `view2d` node is applied to the view's picture: games/Hop's lens.
- Tests: `test: a material` (editor/tests/material.frag, compiled and checked in: its numbers, the clock and the
  image's size reach it, the pixel read back).
- Not yet: materials for 3D meshes; a pass over the whole game picture (a material on a view that fills the
  screen does it); compiling from the editor (a menu item running editor/tools/shaders.py).

## 32. M7: instancing; M7 done (2026-12)

- **The 3D shaders are instanced**: mesh.vert reads the mesh's vertices from slot 0 and, from slot 1 (an instance
  each), the copy's model matrix, normal matrix, colour and flags (unlit); shadow.vert its model matrix. The
  per-item uniforms went: the pass pushes view-projection and the sun's once (vertex), and the light (fragment).
  shaders.h generated again (editor/tools/shaders.py).
- **rd_sdl's pass3** uploads every item as an instance (`rds_inst`, 144 bytes) in one copy, then draws a run of
  items that share a mesh, an image, the filter and the fill as one `SDL_DrawGPUIndexedPrimitives` with that many
  instances (the instance buffer bound at the run's first); the shadow pass the same over what casts.
  `rd->stats(&items3, &draws3)`: the last 3D pass's items and draws.
- **draw3d orders the items** for it: the opaque ones by mesh, image, fill and filter (stable: the tree's order
  within), then the see-through ones in the tree's order, after the opaque (so they're over what's behind them;
  before, the tree's order alone).
- Tests: `3D, 400 cubes` (tests_scene_many: 401 meshes must take 2 draws; editor/tests/render_many.png). render3d.png is
  unchanged (the largest difference 1).
- games/Field3d: 32 x 32 cubes made by a system when it plays, in a wave: one draw, one more for the shadows.
- **M7 is done**: blends (§28), rd_cpu dropped (§29), views (§30), materials (§31), instancing (§32).
- Not yet: materials and blends for 3D meshes; instances made without nodes (a system drawing many copies of a
  mesh straight, a `mesh` with a list of transforms): today each copy is a node.

## 33. The tests' report (2026-12)

- `replay2 --test` prints a line a test: `[    ] test: world` while it runs, then `[ ok ] test: world: 33 checks`
  or `[fail] ...` over it (a carriage return). What a test says on the way (a failed check, a warning from the log)
  goes on lines of their own under it. At the end: `100% passed: 15/15 tests`, or `93% passed: 14/15 tests
  (failed: 2D)`; the exit code is 1 when any failed.
- tests.h: tests_init(verbose), tests_start, tests_note, tests_end, tests_summary; CHECK's failures are notes.
  The engine's info lines are off during the tests (`--verbose`: on).

## 34. [4] 3D content: glTF, 3D materials and blends, debug lines, culling (2026-12)

- **glTF** (`.glb`, `.gltf`; editor/engine/3rd/cgltf, the 1.14 Replay vendors): every mesh where its node puts it, as one
  mesh (the scene's pose); vertex colours (COLOR_0) times each material's base colour; the base colour picture
  (a PNG, in the file or beside it) when every textured part shares it. Animations and skins: not played (the
  rest pose; logged). `mesh_file` picks OBJ or glTF by the extension: assets, `--view`, the browser's thumbnails,
  a file dropped on a 3D view. games/Viewer/assets has Replay's samples (ship, crate, arm, blob: CC0).
- **Vertex colours**: `rd_vtx3.rgba` (white for shapes and OBJ), times the item's colour in mesh.vert.
- **3D blends and materials**: `rd_item3.blend`, `.shader`, `.params`; `rd_pass3.time`. rd_sdl makes a mesh pipeline
  a blend (other than alpha: depth tested, not written) and a 3D material's pipelines when first used.
  `rd->shader(kind)`: RD_SHADER_2D or RD_SHADER_3D (two samplers: the image and the shadow map; two uniform
  blocks: the light, the material's numbers). editor/render/shaders/material3d.glsl gives `lit()`, `shadowed()`.
  `assets_shader3`. draw3d inherits a node's `blend` and `material` down the tree, as draw2d does; blended items go
  after the opaque ones and cast no shadow; a wireframe is drawn plain.
- **Debug lines** (editor/engine/debug.c): systems' `rp_debug_line` / `rp_debug_line2d`, cleared as a tick begins (not
  while the timeline runs ticks again); 3D ones in every camera's pass (a line-list pipeline, depth tested),
  2D ones over the game.
- **Frustum culling**: a mesh whose box is out of the camera's view, and (with shadows) out of the sun's box, is
  left out (`draw3d_culled`).
- Tests: glTF (crate's picture, ship's colours over two meshes, arm's note) in `3d`; `3D materials, blends`
  (editor/tests/stripes3d.frag; render_material3d.png), `debug lines (3D, 2D)` (render_debug.png), `culling`.
- Files renamed: replay2.c is replay.c, replay2.ini replay.ini (copied from replay2.ini once, if there),
  replay2.png replay.png. The executable is still replay2(.exe).

## 35. [1] Editor basics, [5] shipping (2026-12)

- **The tree's menu** (right click a node): New node (a child "node", "node2"...), Duplicate (its subtree, beside
  it), Rename (F2: a dialog; Enter), Delete (Del). A node dragged onto another moves under it (its subtree too).
  Each is one undo step. Renaming and moving copy the subtree under the new name or parent and remove the old one,
  so the node goes last among its siblings. Not while the game plays.
- **2D nodes turned and scaled** in the game view: Alt held when pressed, the drag turns the node round its middle
  (Ctrl: 15 degree steps); Shift, it scales by how far from its middle the mouse goes (Ctrl: quarters). As the
  plain drag, one undo step. (Its middle: its parents' x, y and its own; their turns aren't taken into account.)
- **The game view shows the systems' errors** (red, at its top: those that don't compile or crashed), and **Play
  doesn't start** while one doesn't compile (the log says which and why).
- **`--help`** (`USAGE` in replay.c); **a model's file** opens the model viewer (`replay2 ship.glb`, as --view).
- **`--export dir [world]`**: the executable (renamed after the world), the libraries beside it (.dll, .so,
  .dylib) and replay.png, the engine's C² modules (editor/engine/c2, editor/engine/3rd/c2/runtime) and the world (no dot
  files, no .replay.json5). **An executable named after a world beside it plays it on its own** (asteroids.exe and
  asteroids/; without .exe, asteroids and asteroids.world/).
- **Windows release builds** (`make release`: /DNDEBUG) link /SUBSYSTEM:WINDOWS: no console window; started from
  a console, they attach to it and print there.
- **The executable is `replay`** (replay.exe: Make.bat, as you renamed it; Makefile too). Its usage says `replay`.

## 36. [2] Game features: events, savegames, sprite animation, TrueType text; snake (2026-12)

- **Events** (editor/engine/code.c): `rp_emit(w, name, data)` queues it; after each system's tick (and each on_key) the
  queue is drained: every system's `on_event(w, name, data)`, in the systems' order. Handlers may emit more
  (drained in the same pass; at most 4096 a tick, then dropped and logged). Nothing is kept in the world: replays
  and seeking run the same ticks, so the same events.
- **Savegames**: `rp_save(w, slot, path)` writes a subtree's components as JSON5 (`{ "/data/best": { score: {
  value: 12 } } }`) to `SDL_GetPrefPath("Replay2", <world>)saves/<slot>.json5`; `rp_load(w, slot)` spawns the nodes
  and sets the components; `rp_saved`. A slot is a plain name. Quiet ticks (the timeline running ticks again)
  don't write. `code_saves(c, dir)` points them elsewhere (the tests).
- **Sprite animation** (editor/engine/draw2d.c, `draw2d_anim`): an `anim` component picks the image's atlas frame by
  the game's clock: `{ frames, fps: 8, loop: true, start: 0 }`.
- **TrueType** (editor/engine/font.c, editor/engine/3rd/stb/stb_truetype.h 1.28): a `font` component (`{ file, size }`) on a
  text node. The font is baked per (file, pixel size) into a picture of Latin-1's 32..255 (the smallest square it
  fits, 128..4096), the pixel size being the text's height on screen, so it stays sharp when the game area is
  scaled. Without a renderer (headless) it is only laid out. Kept until the assets are freed.
- **games/Snake**: the three systems talk through events (snake emits "ate" and "died"; score plays sounds and
  saves the best score; hud shows it in Inter, SIL OFL), the apple an animated atlas sprite. Tests: the "snake"
  suite (21 checks).
- **Exported games' window**: a game played on its own (an executable named after a world beside it) titles its
  window after the executable (`asteroids`) and takes its icon from `<name>.png` beside it (export writes it from
  the world's icon.png, else replay.png), before the window shows.
- Noted for later: **2D and 3D gizmos** in the editor's game view (handles to move, turn, scale).

## 37. Animated meshes: ufbx, skins, clips, blend shapes; kgirls3d (2026-12)

- **The library:** ufbx 0.23.1 (MIT or public domain, Replay's copy) in editor/engine/3rd/ufbx, its own unit (ufbx.c in
  Make.bat and the Makefile). Sanitizer builds define `UFBX_UBSAN` (its inflate shifts past 64 on purpose on x64).
- **The data** (editor/engine/meshes.h, Replay's mesh3d.h forms): `mesh_data.anim` (NULL: not animated) holds the joints
  (parent, rest pose, a root's ancestors as `base`), the binds (a joint and its inverse bind matrix: glTF a bind a
  joint, FBX a cluster), 4 binds and weights a vertex, blend shapes (offsets over a vertex range) and clips
  (channels: translation, rotation, scale a joint; a blend shape's weight). Sub-clips point into their source clip.
- **glTF** (cgltf): the first skin a mesh node has (its vertices stay in bind space: a skinned node's own
  transform is ignored), morph targets a node's target (names from `targetNames`, default weights from the
  mesh), animations' channels on the skin's joints and the morphs' nodes (cubic: the key's value, as linear).
- **FBX** (`mesh_fbx`): y up, right-handed, meters (ufbx converts). Visible meshes, triangulated, a vertex a
  corner, placed by `geometry_to_world`; uv flipped; materials' base colours times the vertex colours, the base
  colour texture (embedded, as written, or its name beside the model: PNG) as the mesh's picture (one a mesh, as
  glTF's). The joints: every cluster's bone and its ancestors, parents first; a bind's inverse bind:
  `geometry_to_bone` x the node's place inverted. The 4 heaviest weights, normalized. Blend channels: their last
  keyframe's shape at full weight. Each animation stack sampled a frame at a time at the file's rate.
- **Animlists**: `<file>@animlist.txt`, then `animlist.txt` beside it: `frame: 66-85 Run (Loop)` makes a clip of
  those frames of the first one (glTF: 30 a second); "(Loop)" sets `loops`; the whole take again, or a name
  there already, is left out.
- **Posing** (`mesh_pose`): blend shapes' weights (defaults, the clip's, a second clip's mixed in, then the ones
  set), their offsets added, then the skin: the clip sampled (slerp; binary search for the key), a second clip
  mixed (translation and scale linear, rotation slerped), parents first, each bind's joint x its inverse bind, a
  vertex by its 4 weighted matrices (its normal too, normalized). kgirl: 0.25 ms (9426 vertices).
- **Drawn** (`draw3d_node_mesh`, `assets_posed`): a mesh node with an `animator` gets a posed copy of its own
  (keyed by the node), posed and uploaded again only when its pose changes (a hash of the clip, t, the blend,
  the blend shapes) or the file is read again; its bounds the posed ones (culling, picking: the posed
  triangles). Let go when not drawn for 3 s. rd_sdl keeps a mesh's buffers when it's replaced at the same sizes
  (the upload cycles them). GPU skinning: later, for many characters.
- **The animator** (`{ clip, t, loop, blend: { clip, t, w, loop }, morphs: { name: w } }`) is plain data: the
  game moves t. Systems: `rp_clips`, `rp_clip`, `rp_clip_length` (a mesh node's file read once for them, kept
  by its modification time); `rp_project3d` (a camera's point in the game's 2D units: its picture centred on the
  node). `font.align` ("center", "right") for TrueType text.
- **The model viewer** opens `.fbx` too, and plays an animated model's clips (systems/anim; C: the next); its
  help text is on a "hud" layer now (the 3D picture covered it).
- **games/Kgirls3d**: Replay's, its systems in C²: FWK v1's controller number by number (the stick against the
  camera, the way she goes smoothed a frame at a time, the jump's expo / circ, the punch dash and combo, the kick),
  FWK's lagging camera (Q / E turn it), her name tag over her head (rp_project3d), Inter for the text. The model:
  "kgirls01" by nanofactory, CC BY-NC-ND 4.0: credited, unchanged, not for commercial games.
- **Tests:** the suite "anim" (29 checks: arm.glb's bend and a blend at 45 degrees, blob.glb's blend shapes,
  kgirls01's counts, Run = the take from frame 66, mouthO and half of it, the game running and jumping her,
  rp_clips, rp_project3d) and "3D, animated" (editor/tests/render_anim.png: kgirl running, the arm bent, the blob squashed).

## 38. Small things: titles, text alignment, kgirl's face, the viewer's playback and bones, the clip list (2026-12)

- **The window's title** (standalone): the world's `config/window.json5` title, else its folder's name ("Snake",
  "kgirls3d"); a game on its own (renamed after its world) keeps its executable's name. The editor titles its
  window itself, as before.
- **`text.align`** ("", "center", "right"): a field of the `text` component now, for both fonts (the 8x8 font's
  text measured first, then drawn from its left end); picking and the selection's box follow it. `font.align`
  (from §37) moved here. Snake's banner and kgirls3d's lines use it. The world's hash covers the new field, so
  the recorded replays' hashes were written again (the games play the same: with `align` left out of the hash,
  the old hashes came back).
- **kgirl's face** (games/Kgirls3d's control): `animator.morphs` is `{ mouthyell: 1, eyesmad: 1 }` while she
  punches or kicks, `{ eyesclose: 1 }` for a blink (every 3.4 s by the game's clock, now and then twice), `{}` else
  (the take's own face). Written only when it changes (`girl.face`).
- **The viewer's playback**: P pauses; `,` and `.` step 1/30 s (paused); `[` and `]` halve and double the speed
  (an eighth to 4 times); the clip, its time and the speed on a line of their own, the keys under it. t stays in
  the clip (looped), so stepping and the time shown make sense.
- **Key names**: `.`, `[` and `]` were all stored as `_` in the input's fields (so they were one key); they're
  `period`, `lbracket` and `rbracket` now (`rp_key_pressed(w, ".", 0)` as before).
- **Bones** (B in the viewer): `rp_joints(n)`, `rp_joint(n, i, &x, &y, &z)` -> its parent: the joints posed as
  the node's animator says (`mesh_joints`: the joints without skinning the vertices; `draw3d_pose_of` reads an
  animator for draw3d and code.c alike), in its camera's units; worked out once a call into a system. The mesh
  file's data is kept by the clip cache for it. Drawn with **x-ray debug lines** (`rp_debug_line_over`: rd_pass3's
  last `nlines_over` lines go through a line pipeline with no depth test), cyan bones and white joints.
- **The inspector** shows an `animator`'s `clip` as a list of its mesh's clips ("(rest pose)" first).
- Tests: "anim" 42 checks (her joints, her yell, the viewer's keys and bones), "snake" 22 (text.align by picking).

## 39. C² 1.0.3: systems compiled in parallel (2026-12)

- **The new C²** (169801a, 1.0.3 wip): each thread compiles its own instances, several at once, and a program
  compiled on one thread may run on another; what C² keeps between compiles is the thread's (~35 MB with the
  runtime), given back by `C2_thread_end()`. Built as before (`editor/engine/c2lib.c` + MIR's two files: libc2.a,
  c2.lib); the tests pass with it unchanged.
- **code.c** compiles in two halves: `compile_build` (a C2 instance set up, `C2_compile_file`: any thread) and
  `compile_finish` (the main thread: its functions looked up, `requires()` run, the log). `compile_many` gives a
  batch (a world's systems at load, the lazy `code_compile`) to worker threads (8 MB stacks, as C² asks; at most
  one a CPU, 16), each taking the next system and calling `C2_thread_end` when done; one system: the main
  thread, as before. `code_threads(n)` / `--threads N` set how many (0: one a CPU).
- **One at a time by default, for now.** C² binds three of a script's symbols at link time to the compiling
  thread's thread-locals: `__c2_dbg_top` (`&host_dbg_top`, C2_set_debug's call stack), `__c2_dbg_hook` and
  `__c2_throwing` (try/throw, a sandboxed exit()). A system compiled on a worker and run on the main thread
  pushes its frames into the worker's slot: a crash's report has no call stack (the test "systems" caught it:
  "and says where"), and once the worker has ended (C2_thread_end, its exit) the script writes into freed
  memory. A repro without Replay² was given to C²'s side (compile on a thread, run on another, C2_backtrace from
  inside: empty). When C² binds them to the running thread's (a function giving this thread's slot, or the
  frame's push and pop as calls): `max_workers = 0` in code.c, and a test compiling with several threads.
- Measured (2 CPUs, asteroids' 7 systems): one at a time 1,053 ms, two at once 721 ms (the same hashes).

## 40. The model viewer plugin; the editor's folders (2026-12)

- **Models in the Assets panel.** A file opens in the Asset panel through the plugin that takes its extension;
  none took models, so `kgirls01.fbx` said "no plugin opens", while `replay kgirls01.fbx` worked (replay.c loads
  the viewer world for a model). `plugins/models` takes `.obj .glb .gltf .fbx`, drawn by the engine through
  `ed_model` (editor/plugins.c): a preview world of its own (a camera, a node with the mesh, its animator), drawn
  by draw3d into a target of its own (`draw3d_target_key`: the camera's handle and the world, so a preview never
  shares a game camera's target), without the debug lines (`draw3d_debug(false)`). It opens playing: turning, the
  first clip running; the info line, Spin, Edges, Bones (the joints drawn over it), the clip, Play/Pause, speed,
  the time slider (taken only while dragged: its snapping paused playback).
- **Opened means working.** The plugins start at once: a model turns and plays, an effect runs, a sound plays
  once (sfxr's `open`).
- **The title:** `Replay²`, `Replay² - <game>`, then `*` when changed (stopped), ` ▶️` playing, ` ⏸️` paused.
- **The folders:** `engine/`, `render/`, `tests/`, `tools/` are now under `editor/` (the top: replay.c, the
  build files, docs/, games/, plugins/, issues/). The includes, the Makefile and Make.bat follow; the engine's
  C² modules (`editor/engine/c2`), CUI's header and C²'s runtime for plugins are found under `editor/` (an
  exported game keeps `engine/c2` beside it, which code.c finds too); the tests' files are
  `editor/tests/...`, and a test world's `/editor/tests/x.frag` from the repository's top.
- **issues/c2-threads/**: §39's bug for C²'s side, `repro.c` and `issue.md`.

## 41. Plugins, many at once (2026-12)

- Ported from Replay (Lua tabs in Lite) to C² plugins on CUI: `markdown`, `hexedit`, `levels` (Replay's `dungeon` and
  `terrain`, which shared a tab: one plugin opens both), `flock`, `localization`, `dialog`, `spriteanim`. Each opens
  playing / working (a flock flies, a dialog can be talked through, an animation plays) and stacks its panels when
  the Asset panel is narrow.
- **For plugins:** JSON5 through value.h (`value_parse`, `value_write`, `value_get`...: their formats canonical, as the
  engine's), `ed_read_file` / `ed_write_file` (a copy, then renamed over it), `ed_num` / `ed_str` / `ed_bool`,
  `ed_open_url`. `replay --plugins` compiles them all and says how each went.
- **Formats:** Replay's, in JSON5 where Replay wrote Lua data (`.dungeon`, `.terrain`, `.flock`, `.anim` v2); `.loc`
  stays CSV, `.dialog` stays text. Saving a `.dungeon` or `.terrain` writes its map too.
- **The same results:** the generators and the boids are Replay's step for step (its random stream, its noise, its
  neighbour order): the tests compare hashes of what Replay's Lua makes for five levels and three flocks.
- **flock.c** is in the engine (as particles), for a game component later.
- **Left for later:** landscape and foliage (3D), materials and the sound graph (node editors), bullets and options
  (with their game side), the node graph, review, the game view; Aseprite import, `.po` files, the dialog chart's
  own positions.

## 42. Sound graphs and bullets (2026-12)

- **editor/engine/soundgraph.c**: Replay's runtime/soundgraph.lua in C: the 22 kinds of node (RBJ biquads,
  Freeverb, a channel vocoder, Paulstretch with its FFT...), the graph run from the Output back, a sample a step, the
  same arithmetic in the same order in doubles. Sample and Paulstretch read a .wav, an .sfx (sfxr) or another
  .soundgraph (4 deep) beside the file. The tests hash every sample of Replay's five (pad: bell through Paulstretch,
  a chorus and a reverb) against what Replay's Lua makes: the same, to the bit.
- **editor/engine/bullets.c**: runtime/bullets.lua's patterns, emitters, splits, paths and stage (waves, then the
  boss's phases by its hp), its random stream; the tests play the template and Starfall's file for 30 s and compare.
- **plugins/soundgraph**: CUI's node editor (blue pins sound, yellow control: wires only between the same kind), the
  node picked's settings on the right, a render on every change once the mouse is let go (and played), Export .wav.
- **plugins/bullets**: the lists (patterns, ships, waves, the boss's phases), the play field (Show pattern at the
  player, dragged; Show stage, the boss weakening by itself, a Time slider), what's picked on the right; renames
  follow where a name is used.
- Files: JSON5 (Replay's were Lua data; the templates are Replay's samples, converted). Still to do: games playing a
  `.soundgraph` as a sound and a bullets component (Starfall), the options menu, landscape and foliage, materials
  (Replay's .mat graph made nothing: here it would write a material's GLSL), the node graph, review, the game view.

## 43. ui2d: a drawlist of our own; the options menu (2026-12)

- Why: CUI (like Lite in Replay) draws widgets well, but a node graph of thousands of nodes, a game's menu drawn
  the same in the editor and in the game, or a window of its own clipping what's in it need a 2D renderer we
  control. The editor's panels stay CUI's; such a rectangle is a *view*: drawn with ui2d into a texture, shown by
  CUI as a picture. CUI is then only the presenter of views.
- **editor/ui2d/** (ui2d.h, ui2d.c): portable C99 (C++ too), no dependencies, public domain: a library for others
  as well, Lite's renderer without the Lua. It makes a drawlist: vertices (x, y, u, v, rgba) and commands
  (a texture, a range): anything that draws textured triangles shows it. Rectangles (rounded, gradients),
  strokes, lines, polylines, Béziers, circles, convex shapes, pictures, text (through the host's font: a callback
  giving glyphs), a transform stack (a move and a scale: pan and zoom), clips, and hovering, pressing, dragging
  and clicking items (the topmost one, decided from the frame before).
- Clipping early, so a giant graph can't flood it (UE4's struggle with big graphs in Slate): every shape's
  bounds are tested against the clip *before* any triangle is made, so what's outside costs a test; what crosses
  the edge is cut there (Sutherland–Hodgman), so the output has no scissor rectangles and every vertex is inside.
  `ui2d_push_clip` (false: nothing of it can show) and `ui2d_visible` let callers skip whole windows, nodes and
  their children before drawing them. The test: 40,000 nodes, 16 in sight: 16 drawn, 39,984 skipped, in ~5 ms.
- **editor/engine/ui2d_rd.c**: the drawlist into an `rd` target (the same vertex layout as `rd_vtx`, checked at
  compile time), and fonts baked by the engine's font.c. A golden picture (render_ui2d.png) tests it.
- **ed_view** (plugins): `ed_view_begin` gives a ui2d context sized to a CUI rectangle in CUI's units (the
  screen's DPI applied inside), with the mouse in it (held: kept while dragged out); `ed_view_end` draws it.
- **editor/engine/options.c**: Replay's runtime/options.lua (Lyra's style of settings screen: tabs, sections,
  values not applied until Apply, Reset, Discard, the ask on Back, sliders that snap, key bindings, held keys
  repeating), drawn with ui2d, plus pages: an item opening a submenu of its own sections (Back: out of it), its path
  in the title. The `opt_menu` wrapper is what a game or plugin holds. **plugins/options** edits `.options` files
  (an outline, the picked one's fields, undo, the menu live in the middle).
- Next: games showing their options menu (C² bindings; exports carry editor/ui2d/fonts), then a node graph view on
  ui2d (the sound graph moved onto it), landscape and foliage.

## 44. The same bits everywhere; ui2d's node graph (2026-12)

- Found on Windows: the flock, sound graph and bullet hashes (Replay's, made with its Lua on Linux) failed there.
  The C libraries' sin, cos, tan, exp, log, pow and atan2 may differ in their last bit (glibc, MSVC's UCRT, Apple's;
  glibc even by CPU), and those bits grow over thousands of steps. sqrt, floor, fmod, round and fabs are exact in
  IEEE arithmetic, so they're the same everywhere.
- **editor/engine/rmath.c** (`rp_sin`... `rp_atan2`): fdlibm 5.3 (Sun's notice kept), as SDL3 carries it in
  src/libm, in one file. Only +, -, *, / inside, with FP_CONTRACT off (no fused multiply-adds), and it refuses to
  build with -ffast-math. Checked: the one file against the 18 it came from on 40 million inputs, 0 differences;
  GCC -O2, GCC -O0 and clang give the same hashes. Engine code that must replay, run over the network or match
  Replay uses it (flock, sound graphs, bullets now).
- Replay's hashes are now made by Replay's own Lua with rmath under it (LD_PRELOAD in place of libm's), so the
  checks still prove the ports follow Replay's code step for step, and they hold on every OS.
- Also: a key whose name has a dot (".") can't be a field's name: the games' input systems don't keep it as held.
- **ui2d layers** (`ui2d_layer(u, 0..3)`): a layer's triangles over the ones below, whatever the order they came
  in; merged at ui2d_end. A graph's wires go under its nodes though they're declared after.
- **editor/ui2d/ui2d_graph** (portable, on ui2d): immediate mode like CUI's node editor (node_begin, pins, text
  rows, node_end, links, end; then events: a wire made or taken off, nodes deleted, a right click there).
  Culling: a node out of view costs its pins' positions (its wires need them) and nothing else; a wire is
  skipped by its control points' hull; zoomed out, nodes are plain boxes; the overview counts nodes into a grid of
  cells, so it draws the same at any size. Tested: 50,000 nodes and 49,999 wires, 20 of each drawn, ~8 ms; and
  wiring, taking a wire off, dragging at zoom 2, boxes, Ctrl+click, Delete, the wheel about the mouse, panning,
  the right click, fitting.
- **plugins/soundgraph** moved onto it (its wires, node dragging, Delete and Fit as they were; new: boxes,
  Ctrl+click, a right click adds a node there, from a menu drawn in the view).
- Next: Replay's nodegraph (the code as a graph) on ui2d_graph; landscape and foliage; games showing the options
  menu and playing .soundgraph files.

## 45. The node graph, first level: code read as a graph (2026-12)

- Replay's plugins/nodegraph is 13,700 lines of Lua: parsers, a layout, a 3,500-line engine of edits that write
  the code back, ties, breakpoints, diffs. Its own first level ("step 1, read-only") is the base the rest stands
  on, so that's this wave; editing through the graph comes next.
- **editor/engine/codegraph.c** (headless, like Replay's graph.lua): C and C² (f-strings, `.data()`) lexed and
  read into statements (if / else if / else, for, while, do, switch and its cases, return, break, continue,
  goto, labels, blocks spliced in line, declarations, calls, assignments); the file's other things (#import,
  globals, typedefs, structs) in a frame on top; each function a frame, one under the other.
- The layout is Replay's: the flow left to right; an if's then on its row to its right, else on the row below;
  a loop's (and a switch's) body under it, its last statements wired back; return, break, continue, goto end
  the flow; a long function wraps onto a new row.
- Variables: scopes kept (a block's names end with it, a for's with its loop); a statement that declares a
  name has an output for it, wired to each later statement reading it. Replay's chips: parameters, names read
  4 times or more, and reads 40 lines or more below get no wire (the code shows them).
- **ui2d_graph** gained what code needs: frames (boxes behind nodes, with a title), flow pins on a node's
  header (triangles, white wires), a header's colour by kind, and a double-click event. Far out, only the flow's
  wires are drawn (thin): the variables' would be a blur.
- **plugins/nodegraph** opens .c2 .c .h files; the **Code panel's Graph button** opens its system there (saving
  first). Pick a node: its code as written, what it declares and reads; double-click it: `ed_code_goto` (new for
  plugins), the Code panel comes forward at that line. Saved: made again, the view kept. Nodes can be dragged
  to look around them; the positions aren't kept (the code is the truth; Replay keeps them as --@node comments,
  part of the editing level).
- Found and fixed: `c->st[st].a = parse_stmt(...)`, where parse_stmt can realloc c->st: C may take the left
  side's address first. A big function's loop bodies were written to freed memory and left unplaced.
- Tested: a snippet with every kind (its flow, the loop's wire back, then / else, break ending the flow, wires,
  chips, block scopes, the layout: branches, the body under a loop, no overlaps, frames stacked); and every
  system, plugin and engine source here (78 files, 19,319 nodes, ~40 ms), none left unplaced.
- Next: editing through the graph (Replay's edits.lua: moving, rewiring, adding statements, written back into
  the text it touches, positions as --@node comments); then landscape and foliage.

## 46. The node graph edits the code (2026-12)

- The code stays the truth: an edit in the graph is an edit of the text, only where the statement is, saved; the
  graph is made again from the file, and the system compiles again (an error: the Code panel and the Inspector
  say so, the last good code runs on, Ctrl+Z puts it back).
- **codegraph** knows each statement's whole extent (`full_end`: an if or a loop with its body, a function to its
  `}`) and its siblings (`prev` / `next`: the statements of the same block; a `{ }` block's own aren't the ones
  around it). Edits: `cg_replace` (a statement's code; a compound's header), `cg_delete` (the whole statement),
  `cg_swap` (two siblings), `cg_insert_after` (a new statement on its own line, its sibling's indent, a `;` when it
  has none). Whole lines when a statement has its lines to itself (a comment at its end goes with it); its bytes
  alone when it shares a line.
- **plugins/nodegraph**: the picked node's code in a field (Apply), Earlier / Later, Delete (the key too: every
  node picked, the last first so the others' places hold, none inside another one picked), Add after; Ctrl+Z /
  Ctrl+Y (the file's text before each edit, up to 32). Every write is read back and compared. A move that would
  put a declaration after a statement reading it is refused (deletes aren't: they're meant, and the compiler says
  what they broke).
- Not while the Code panel has unsaved edits of the same file (`ed_code_dirty`): its save would undo the graph's. (Since §51: no longer; the graph edits the Code panel's text itself.)
- Tried in the editor on pong's score system: a move (and the refusal), an edit and Apply, Delete; each written,
  compiled (or its error shown), undone back to the original bytes. Tested: siblings and extents, and each edit's
  exact text.
- Next: Replay's other edits (rewiring the flow by dragging, adding a node from a menu at a place, kept
  positions as comments), then landscape and foliage.

## 47. The node graph: rewiring, adding at a place, kept positions (2026-12)

- Rewiring the flow: a statement's flow out (its header's triangle) dropped on another's flow in moves that one
  to come right after it: `cg_move_after` cuts its lines and puts them after the other's, re-indented to its
  indent (into a loop's body or a branch too). Refused: into itself, one sharing its line, across functions.
  A branch's own outputs (then, else, body) and the variables' wires say how to do it instead (the variables
  follow the code).
- Adding at a place: a right click inside a function's frame offers a call, a declaration, if, for, while,
  return; it goes after the statement to the click's left (`cg_insert_after`), or first in the function when
  there's none (`cg_insert_first`: after its `{`, its indent and 4 more).
- Kept positions: Replay writes `--@node` comments into the code; here the code stays as it is and the places go
  beside it, `<file>.graph` (JSON5): `{ "function/title#n": [dx, dy] }`, offsets from where the code's layout puts
  each node, by its function, its title and which one of that title it is, so they hold across edits elsewhere.
  Saved when a drag is let go (read back and compared); applied after every build.
- Tried in the editor on pong's score system: a call added after a declaration (compiled), moved by dropping a
  wire (compiled), a node dragged and kept across a Reload. Tested: moves (after a loop, into a loop's body,
  refusals) and the function's first statement, each one's exact text.
- Found while trying it: the menu's call was `rp_log("here")`, but Replay²'s takes the world first; fixed
  (`rp_log(w, "here")`), the compiler having said so.

## 48. The node graph's pillars: annotations, ties, diffs, breakpoints (2026-12)

- **Annotations in the code** (Replay's `--@` comments, as `//@`; my `<file>.graph` sidecar of the wave before
  is gone): `//@node dx= dy= color=#rrggbb alpha= via=` on its own line right above a statement; `//@frame dx= dy=`,
  `//@comment dx= dy= w= h= [color=] title=...` and `//@tie id= dx= dy=` in a function's body. The lexer keeps them;
  offsets are from where the layout puts things (a frame moves all of it; comments and ties are placed from the
  function's header), so a placed node stays put relative to its neighbours when code elsewhere changes. Deleting,
  swapping, moving a statement takes its //@node line with it. `cg_tag_line` writes one (changed, added with its
  statement's indent, or taken off). The graph writes them: nodes dragged (on let go, all of them, one undo step),
  a function dragged by its title bar, comment boxes (a right click; their bar moves them, their corner sizes them;
  title and colour on the right), a node's colour and Faded.
- **Frames grow** to hold their nodes, comments and ties wherever they are (`cg_frame_fit`, live while dragging).
- **Ties** (Replay's ties.lua): Shift + right drag a line across wires (ui2d_graph_set_pan hands the right button to
  the host): across one, a point it bends through; across several, a tie they run side by side through, in the
  order of their starts; across a tie, they join it. In the code: a `//@tie` line, and each wire's input node's
  `via=<input>:t1/t2,@flow:t3` (the flow's: @flow). Drag a tie to move it; Alt + click or Delete unties (the wires
  stay). ui2d_graph draws a wire through points (`ui2d_graph_link_via`: a curve each stretch, each culled alone).
- **Diffs** (Replay's diff.lua): every text the graph is made from is kept (64; the first, as opened, always). "N
  changes" lists them, newest first; a click diffs that state against the graph as it is: added nodes outlined
  green, changed amber, removed ones drawn where they were in red, moved ones' old places grey. Nodes pair by
  function, kind, title and which one of the alike.
- **Breakpoints** (Replay's breaks.lua), on C²'s debugger (systems are compiled with C2_set_debug): a line of a
  system's file (`code_break_set`; C2_breakpoint matches by the file's end, so by its systems/... part). C²'s hook
  runs inside the script, on the main thread where ticks run: stopped, it calls the host's loop (replay.c's
  stopped_loop: the editor and the world drawn as they are, no ticks, nothing compiling) until it's told to go on:
  continue (F5), over (F10: the next statement at this depth), into (F11), out (Shift+F11), by C2_depth on the
  line hook. Plugins run C² too: only systems' files stop. The Code panel: breakpoint lines marked, F9 at the caret,
  the stopped line, its function's variables (C2_local_text), the buttons. The graph: F9 or Breakpoint on the
  picked node, a red dot, the stopped node outlined. While stopped, Play / Stop and the game's keys are held off
  (found trying it: F5 was also Play / Stop, and stopping restored the world under the running tick).
- **editor/engine/vector.h**: a growable array as a plain pointer (stb_ds style, macros, header only, C99 and
  C++; plugins include it too: their include path has editor/engine now). The graph's undo / redo and history use
  it (as many steps as edits, not 32).
- The plugin checks its copies of codegraph's structs against the engine's (`cg_sizeof`) when it opens.
- Tested: annotations read and applied, frames growing, tags carried by edits, tag lines written; breakpoints on
  pong's score system headless (a stop at the line, over to the next, its variables, nothing compiling while
  stopped, on, again next tick, taken off while stopped, then through). Tried in the editor: each annotation
  edit, a tie made, moved and untied, a diff, a breakpoint hit while playing, stepped, continued, taken off.

## 49. The graph's expressions and types; breakpoints kept; the editor's comforts (2026-12)

- **Expression nodes** (Replay's slots, the part worth having in C): a statement that is a call (`f(...);`), sets
  one (`x = f(...)`, `double k = f(...)`) or returns one has a node of its own (CG_EXPR) for each argument that's
  more than a name, a member (`a.b->c`), a literal or `-1` / `&x`: `f(a + b, g(c))` has two. Its variables are
  wired into it, not into the statement; its value is wired into the statement's input for that argument ("arg
  2"). Laid out under the statement and left of it, so the value flows right and up into it (clear of the column
  before; what leads into a row, a function's header or an if, counts as taken). Out of the flow; not statements
  (the counts don't change). `//@expr slot=2 dx= dy= [color= alpha= via=]` moves one: right above its statement,
  with its //@node in any order; deleting, moving the statement takes them all (`tags_pos`: where its tag lines
  start). In the graph: dragged, it writes its //@expr; Apply edits its code in place; Delete and Add are off (an
  argument isn't a statement). A call with more than one call in it (`f(x) + g(y)`) stays one statement: later.
- **Type annotations** (Replay's `---@param` / `---@return`, as `///@`): right above a function, `///@param speed
  [what it is]` gives its header an output "speed: double" (the type from the signature, else the line's next
  word), in the signature's order; `///@return name` gives its returns an input so named, and expression nodes
  that call it their value so named. Parameters stay chips (no wires): the outputs say what they are.
- **Breakpoints follow their statement**: each keeps its line's text; when the file changes on disk, it moves to
  the nearest line with that text (C2_breakpoint moved with it); none: it stays where it was. **Kept between
  sessions**: replay.ini's [breakpoints], `N = <file> @ <line>` with the file under the world's folder (other
  worlds' lines kept), read when a world's code opens, written when one's set, taken off or moved.
- **A poor man's profiler**: each system's tick timed (SDL's performance counter; not while stopped at a
  breakpoint), an average (5% a tick) and a peak (falling 2% a tick); the tree shows "ball 0.02 ms" beside a system
  while it plays, and "(up to ...)" when the peak is twice the average.
- **Code tabs**: up to 12 files open in the Code panel, each its own editor (caret, scroll, undo: their ids pushed
  by file), unsaved edits kept per tab (a dot; a tab with them doesn't close, and isn't the one dropped when a 13th
  opens). Open lists the world's systems, lib/, data, classes, config and its .json5 / .md / .txt. Undone back to
  what's saved, a file isn't dirty (the saved text's hash). The tree's system opens its tab when the selection
  changes; errors and the graph's "show in code" open theirs.
- **Go to definition**: F12 or Ctrl+click on a name. Where it's declared, by its shape (`code_definition`: after
  #define, after `}` (a typedef), or led by types alone and followed by `(` with a body or `;` after its `)`, `=`,
  `;`, `,`, `[`, `)`, or `{` after struct / union / enum; comments and strings skipped, the language's own words
  never): this file first, the nearest before the caret (a local hides a global), then the open files, the world's
  systems and lib/, then the engine's replay.h, replay.c2, collide.c2, opened read only ("engine/c2/replay.h (read
  only)"). The name is selected there.
- **3D gizmos**: W / E / R over the view (stopped, not flying) or the strip under it pick move, rotate, scale.
  Rotate: a ring round each of what rx, ry, rz turn about (m4_trs is Ry Rx Rz: the parent's y, x turned by ry, the
  node's own z), the far halves dimmed; a ring is turned by the angle the mouse goes round the middle (its sense
  from whether the axis faces the eye; Ctrl: 15 degree steps). Scale: a box on each of the node's own axes (sx, sy,
  sz stretch it along them; Ctrl: tenths), the middle box all of it (`s`, right and up grow it). The part dragged
  is lit. Each drag one undo step, as moving.
- Tested: definitions found (a define, a typedef, a function's body before its declaration, a local hiding a
  global, a parameter, a for's variable); breakpoints following their statement and listed; expression nodes (which
  arguments get one, their wires, where they go, //@expr, deleting with their tags); ///@param and ///@return.
  Tried in the editor: tabs (switching keeps edits, close refused while dirty, Open), F12 / Ctrl+click into
  replay.h and onto a local, a ring turned (ry 0.64), a box dragged (sx 1.64) and undone, an expression dragged
  (its //@expr written above its statement, kept on rebuild).

## 50. One translation unit (2026-12)

- `Make.bat` is `cl replay.c [options] cui.lib c2.lib ...` and the Makefile `cc replay.c ...`: replay.c includes the
  program's other .c files at its end (the list there is the build's list). CUI (cui.dll / libcui.so: plugins load
  it) and C² (c2.lib / libc2.a: MIR wants its own flags) stay libraries of their own, built once as before.
- No unit exports a macro: each #undefs its own at its end. rmath.c, whose shims stand for SDL's (SDL_assert,
  SDL_arraysize...) and whose names stand for the C library's (sin, fabs, floor...), saves them first
  (`#pragma push_macro`) and gives them back at its end (`pop_macro`), its warning and float pragmas too (push / pop;
  its FP_CONTRACT off stays, which is the default anyway). ufbx (a library as it comes) is included last.
- Static names two units both had (num, grow, KINDS, walk, find... 58 of them) are `<unit>__name` now, as rmath.c's
  `rmath__` names: `flock__num`, `codegraph__grow`, `sfxr__KINDS`. A unit's names that no other has keep theirs.
  Renamed by tokens (strings, comments, members after `.` / `->` and members declared in a struct left alone).
- gcc sees across the units now (inlining): it found three spots in tests.c to tighten. A full build here is about
  half a minute at -O2 (it was the same work in several processes).


## 51. Rules: Save writes, Replay's behaviour, our looks; the UI stack ahead (2026-12)

- **Nothing goes to disk but by a Save.** Typing in the Code panel, a graph's edit (a node dragged, a tie, a function
  moved, Apply, Delete, Undo), anything a plugin changes: all in memory, the file marked (a dot on the Code tab, " *" on
  the asset's), until its Save button (or Ctrl+S). The node graph edits the Code panel's own text (ed_code_text /
  ed_code_set / ed_code_version / ed_code_unsaved / ed_code_save, plugins.h's plugins_code_hooks): both show the same
  unsaved text, either's Save writes it, and the graph follows typing at once (the text's version). The Graph button
  no longer saves first. A file changed outside while it has unsaved edits: theirs kept (as before).
- **Functionality and UX: Replay's, until it's ported. Looks: ours.** Replay iterated much longer; its behaviour (how a
  gizmo is grabbed, what a key does, how a menu opens) is the guideline, studied in its code, not guessed from its docs.
  How things look (themes, colours, fonts, icons, bold / regular, the animated docks): Replay²'s, tighter. PROGRESS's
  "Replay's details" lists what's been found so far (the gizmo, the graph, the editor's feel).
- **The viewport's keys** (stopped or paused, the mouse over the view): WASD fly the editor's camera, no button needed
  (it starts from the game camera's eye at the first key); E up, Q down, C as Q; the right mouse looks; F frames the 3D
  node nearest the middle of the view (what's there, else the closest on screen); Space the gizmo's next mode (Move,
  Rotate, Scale: its buttons, no letter keys); Home the game camera again. Playing, the keys are the game's.
- **In the background**: a sleep each frame, unfocused ten of the display's frames (1000 / (hz / 10) ms), minimized
  500 ms; not for --shot or --record.
- **Our own UI stack, replacing CUI over time: yes.** CUI got us a good-looking editor fast, but it now decides what we
  can do: no floating context menus or submenus anywhere, no tabs with a second icon, its spacing, its widgets' state
  out of reach (a code editor's text set from outside means a new editor). Replay's UX was better because it was ours
  (Lite's, forked). The plan, so the editor keeps working all the way:
  1. A widget layer on ui2d (its draw list, clipping, fonts and the rd backend we already have; ui2d_graph is its first
     user): immediate mode, each widget's state kept by id: its time alive (t) and dt, hot / active times (for its
     animations), and its values' history (undo / redo per widget; a revert arrow on the ones changed since the last
     save; the "changed" bar beside the field).
  2. CUI's looks carried over as data: its theme tokens (colours, radii, the bold / regular faces), its fonts and icons
     (the same files), the dock's animation; spacing tightened to Replay's.
  3. What CUI can't: popups and submenus anywhere (from a node, a tab, the view), tabs with their own icons, menus
     that scroll, tooltips everywhere, drag and drop between panels.
  4. Panels moved one at a time behind the same editor calls (the Inspector first: the samples in next/ui, the dirty
     fields and vec3 rows; then the tree, the asset browser, the docks; the code editor last, ours by then).
  5. CUI dropped when no panel uses it; plugins' cui_* calls mapped (or kept by a thin layer) so they don't all change
     at once.

## 52. Our UI stack, its first stage: ux and the Inspector (2026-12)

- **editor/ux** (ux.h, ux.c): our widgets on ui2d. Immediate mode; each widget's state kept by id (the ids pushed,
  then its label): `t` (how long it's been alive), the frame's `dt`, a hover's fade, a group's opening, and its value's
  base: what it showed at the last save (taken when first seen since). A field whose value differs from its base is
  marked: its label in Medium, a bar beside it (the samples in next/ui), and a revert arrow at its right that puts
  the base back (a change like any: the world's undo has it). `ux_saved` (the editor's Save): every base taken again.
  Changes made while a field isn't shown aren't marked when it is (its base is taken then): to come, from the world's
  saved state itself.
- Widgets so far: text (cut with "..."), a wrapped paragraph (the editor's ux_lines), buttons, icon buttons, groups
  that fold (animated, the height eased), scroll areas (the wheel, eased; a thin bar), and properties: numbers
  (dragged sideways: 0.1 a point, Shift 1, Ctrl 0.01; clicked: typed, all chosen first), vectors (x y z w in a row,
  each with its axis colour: red, green, blue), checkboxes (the tick fading in), text, colours (a swatch on checks,
  #RRGGBB[AA] typed), lists (a dropdown) and read-only labels. Popups: menus at the mouse (ux_context: a right click
  on a row), items with icons, submenus opened by hovering (closed by hovering another item), a click away closes
  them all; drawn above everything (ui2d's layers 2 and 3), the mouse theirs while over them.
- Keys: SDL's events go to ux first (editor_event): while one of its fields is being typed in, every key and all text
  are its (Enter or Tab apply, Escape drops, arrows, Home / End, Ctrl+A / C / X / V, Backspace and Delete by words
  with Ctrl); `keys_taken` (CUI's or ux's) is what the editor's shortcuts check now.
- Looks: CUI's theme followed every frame while both run (its colour tokens, its motion), so the Style panel still
  works; the fonts are files now (editor/ui2d/fonts: Inter Regular and Medium, Geist Medium for headings, Geist Mono for
  numbers, Lucide for icons: unpacked from cui.c, LICENSES.md), baked by face and size (plugins_face_font; font.c bakes
  any range of code points: font_get_range, for the icons). Tighter than CUI: 22-point rows, 2 apart.
- Hosting, for now: a ux panel is drawn like a plugin's view (plugins_view_begin / end: ui2d into a target shown in its
  CUI dock), so its popups stay inside its panel. When the docks and the window are ours, they go anywhere.
- **The Inspector** is the first panel on it: the node's path, a system's state (its messages whole, wrapped), each
  component a group (folded or not, kept), typed fields by their schema (P+x, P+y, P+z as one row: position,
  rotation, scale or P), untyped values unfolded, an animator's clip from its mesh's clips (a dropdown).
- Tested (tests_ux, no window: its own mouse and keys): a number dragged, reverted, typed (Enter applies, Escape
  doesn't, Tab does); a text field's typing replacing what was chosen; a vector's one axis; a checkbox; Save (nothing
  to revert to); folding keeping ids; a menu from a right click, a submenu by hovering, an item in it, a click away.
  Tried in the editor: shapes3d's cube moved by dragging y, reverted, z typed, wire ticked, mesh folded, Ctrl+Z, Ctrl+S.
- Next: the tree (Scene), then the asset browser, the docks and tabs (with their second icons), the menus everywhere;
  each widget's own undo / redo of its values (its history, beside its base); then the code editor.
- **The Scene tree** is the second panel on ux (its own ux: each panel's frame its own dt). As Replay's (sidetab.lua):
  a filter box on top (typed, it filters at once: a node shown if its name has the text, case aside, or one inside it
  does; their parents shown open; Escape empties it), rows with Windows' lines (each level's line down, a short one
  into the row, the last one's ending halfway), a fold box, the icon (a folder, a node, a system's code or its
  error), the name, and on the right, dimmer, the components' count or a system's tick time (the profiler). A click
  selects (on release, not after a drag); dragged past 4 points onto another row (lit, as a target) it moves under
  it; a right click opens its menu (ux's: New node, Duplicate, Rename F2, Delete in red; greyed while playing or on
  the root); Rename, from the menu or F2, types the name in its row (Enter, Escape), no dialog.
- **Fixed**: the faces' and the views' fonts were cached by pointer; another world's assets freed them (font_forget:
  their pictures' ids given to the next ones, the icons'), so text drew bits of other pictures. font_generation()
  changes when fonts are freed: both caches start over.
- **Readability** (the user's capture: ux's text thin and dim beside CUI's): ux takes CUI's sizes (the theme's body
  and small text, rows 1.85 times the text, 22 at least); text starts on a device pixel (snapped by ui2d_scale), so
  glyphs aren't blurred between two; numbers in fields at body size; labels nearer the text's colour. font.c gives
  the UI's fonts (loaded from files) a gamma of 0.62 on their coverage, as CUI's look: games' fonts unchanged. The
  ui2d test's reference redrawn (only its text heavier).
- **The Assets panel** is the third on ux (browser.c, its own ux): the bar (back, up, the path as buttons, New: a
  folder or a submenu per plugin with its templates, tiles or a list), a search box, the tiles' size as a slider; the
  tiles as before (previews: pictures, meshes rendered, sounds' waves, colours by kind under them) now ui2d images;
  a click selects, a double click opens, a right click its menu (Open, Rename F2, Duplicate, Copy path, Show in
  folder, Delete to .trash/ in red), on empty space New's menu; rename typed in the tile; dragged to the game view as
  before; keys (Alt+Left, Backspace, Enter, F2, Delete) while the mouse is over it. JPEG files show an icon, no
  preview (the engine doesn't load them yet). Menus kept inside their view, both ways.
- **Long values** (the user's capture: "/assets/spa...", "#F..."): a path or a name too long is cut in its middle
  ("/ass...ce.png", ux_text_in's align -2 and 2), so its end, the file's name, shows; the labels' column a third of
  the width (56 points at least); a colour's swatch no wider than a third of its field, so its hex shows whole.
- **The Log and the Console** are the fourth and fifth panels on ux. ux_log is the ring of lines (ux's own, CUI's
  log buffer gone: the oldest dropped when its lines or its text are full; a message of several lines is that many
  lines, a compiler's errors each its own). Its view (ux_log_show): a bar (each level a chip with its count, a
  search that filters and lights the match, "N found"; follow, copy, clear), the lines in view only (time, the
  level's icon, the text; warnings and errors tinted), a click selects, Shift+click a range, the mouse over it:
  Ctrl+C, Ctrl+A, Escape, Home, End; scrolling up stops following, the bottom follows again. As Replay's (lite's
  Log): a line naming a file and a line (systems/director/system.c2:12: error...) double-clicked opens it in Code
  there, its system picked (any other line: copied). The Console: a command line (ux_line: mono, Enter runs it and
  keeps the keyboard, Up and Down walk the last 32 lines run), its output under it (no bar, no icons).
- ux gained: ux_key (the keys since the last frame, seen by every panel, taken by none unless a field has them),
  ux_mouse_over, ux_text_w, ux_chip, ux_scroll_get / set, ux_line, ux_focus.
- **Text as CUI's** (the user: ours poorer than CUI's with the same fonts). CUI's text (cui_text.c, stb_truetype as
  ours) differed in four ways, now ours too (font.c's font_get_ui, the editor's fonts on disk; a game's unchanged):
  1. its sizes are ems (stbtt_ScaleForMappingEmToPixels): a 13 an em of 13 pixels; ours were a line's height
     (ScaleForPixelHeight), about a fifth smaller at the same number; the faces of ux now ems (ed_view_font, the
     plugins', keeps its line heights: their layouts as they were);
  2. each glyph rendered by itself at its size, in three places between two pixels (a third each,
     stbtt_MakeGlyphBitmapSubpixel), and placed to a third of a pixel, a pixel to a pixel (ui2d_text's crisp path:
     a font with glyph_sub, drawn within 8% of its size; the baseline on a pixel): ours were stb's baked chars, at
     whole pixels, stretched by the size's rounding (blurred);
  3. kerning from the file (stbtt_GetGlyphKernAdvance, GPOS's too): ours none;
  4. a gamma of 0.82 on the edges (icons none): ours 0.62 (last wave's guess).
  The faces bake U+0020..U+21FF (punctuation: • … – and arrows; the glyphs a face lacks: none). SDL_ttf not needed.
- **The Code panel on ux**: its tabs (ux_tabs: each file's icon, its name, a second icon, unsaved a dot, hovered an x;
  a middle click closes; the shown one's line slides to it), Open's menu (the world's text files), its bar (the
  file, Save, an error's line or "compiled", Graph; tips), stopped at a breakpoint (Continue / Over / Into / Out,
  the variables), and the editor: **ux_code** (editor/ux/ux_code.c), ours in place of cui_code_editor. As CUI's keys
  (ux_code.h lists them: words, lines, pages, Tab / Shift+Tab on lines, Enter's indentation, } back a level,
  Ctrl+/ comments, Ctrl+D, Ctrl+M, undo in steps (a word typed, a paste, an indent)), a find bar (Ctrl+F: the
  matches boxed, "3 of 14", F3 / Shift+F3) and go to line (Ctrl+G); C / C² and JSON coloured (keywords, types,
  calls, strings, f"" strings, numbers, comments (/* */ carried line to line), #import / #include), plain text for
  .md .txt .ini; the line an error names lit red, where it stopped yellow with an arrow; the gutter's left edge:
  a breakpoint (a click; F9 still), the rest of it: the line; the caret's bracket and its partner boxed; double /
  triple click, drag (scrolling past the edges); its menu (Cut, Copy, Paste, Select all, Find, Go to line, Comment,
  Go to definition); Ctrl+click and F12 go to a definition. Each file (and each text a plugin sets) its own editor
  (caret, scroll, undo): 16 kept. The keyboard: ux_keys_take (a widget's own: every key and text event while it
  has them; a click anywhere else, in any panel, takes them back).
- ux gained: ux_tabs, ux_button_in (where asked: icon, label, tint, primary, disabled), ux_tip, ux_keys_*.
- **Why our text still read worse (the user, again: "bolder, more compact" in CUI's)**: not the fonts (the same
  files, settings now as CUI's) but how a panel of ours reaches the screen. A view (plugins_view: ux's panels,
  plugins' graphs) is drawn into a target cleared to nothing, its colours premultiplied (rd's blending), then shown
  by CUI as a picture; CUI's image shader takes a picture's colour as straight and multiplies it by its alpha again
  (ui.frag: t.rgb * t.a): every edge of the text, partly covered, faded twice (a half-covered pixel a quarter
  bright): thin, dim, and looking wider apart. Now a view is cleared to the panels' background, opaque (alpha 1:
  nothing to multiply twice): its text the same weight as CUI's beside it.
- **The Asset panel's tabs on ux** (a strip of its own: the files, unsaved a dot, x or a middle click closes, Save).
  **Plugins on ux**: a plugin may define tab_ux(ux *x, void *doc, ui2d_rect area) (PLUGINS.md): the editor hosts it
  (a view, its ux, the theme, the keys), its ids under the document's path; Save (and Ctrl+S) re-base its fields. ux
  is declared to C² (DECLS: ux, its faces, tokens, theme, tabs; FUNCS: the widgets). For plugins ux gained layout:
  ux_column_begin / end (rows in a rectangle), ux_cut (rect cuts), ux_click, ux_mouse_down, ux_mouse, and
  ux_prop_range (a number within lo..hi: filled that far, a drag across the field its whole range, Ctrl finer).
  sfxr is the first: its generators, the wave (a click or space plays), its 22 sliders as ranges in their groups.
  Next: the other plugins, a few a wave (their CUI widgets as ux's: tables, a hex view, markdown, images), then
  the docks, their tabs and the menu bar: CUI gone.
- **Four more plugins on ux**: particles, flock, pictures, models (their tabs as before: the bar over the preview,
  the settings beside it, narrow: under it). ux gained what they needed: ux_canvas (a preview's mouse: down and
  which button, the drag's step, double clicks, the wheel over it), ux_check and ux_enum_in (a checkbox, a list,
  where asked), ux_prop_num (CUI's .min .max .step: kept in range, a point dragged a step; Shift 10x, Ctrl a
  tenth) and ux_prop_int_in. Pictures for ui2d: ed_image_load / create / update / free (editor/engine/image.c:
  stb_image, as CUI had it, a copy in editor/engine/3rd/stb, read through SDL: UTF-8 paths; its macros #undef'd at
  the unit's end), and ed_model_image (ed_model's picture as ui2d's: its target).
- **Three more**: soundgraph (its graph, ui2d_graph, drawn straight into the tab's ux: no view of its own), bullets
  (the lists, the field, the fields; Show pattern / stage), options (the outline, the menu live, the fields; the
  preview's keys by SDL's codes). ux gained ux_segmented (one of a few, the lit one sliding), ux_item / ux_item_note
  (a list's rows), ux_separator, ux_mods. Fields of each picked thing (a node, a pattern, an entry) under an id of
  their own, so their changed-since-saved bars are theirs.
- **nodegraph on ux**: the graph straight into the tab (ui2d_graph, as soundgraph's), the details beside it: the
  node's code, Apply / Earlier / Later / Delete, Add after, its colour as swatches, Faded; ties, comment boxes,
  the changes since opened. ux gained ux_paragraph (words wrapped to the column, its own lines kept with their
  indentation: code shown as written).
- **atlas, levels, tilemap, spriteanim on ux**: their pictures through ed_image_* (ui2d's), drawn straight into the
  tab; the views on ux_canvas (the wheel zooms at the mouse, the middle button pans; tilemap: Alt picks, the right
  button erases, strokes and rects as before; spriteanim: the right button sets the anchor). Their lists as ux_item /
  ux_item_note, renames in place (ux_edit_inline: a second click on tilemap's layer), groups as ux_group. spriteanim's
  events: a field a line and an empty one under them for another (emptied: gone), no textarea needed. Narrow tabs
  stack as before (tilemap under 620 px, spriteanim under 900). Plugins also get ux_edit_begin / ux_edit_inline /
  ux_editing.
- **A table on ux** (ux_table_begin / row / cell / reveal / end): the header's titles on a raised strip, the line
  between two columns dragged (a width each, kept in the column's state; double-click: equal shares again), the rows
  under it scrolled, striped, hovered and selected lit as ux_item's; rows out of view neither drawn nor clicked.
  **localization on ux**: Find (Enter keeps it), the counts, Undo / Redo, the table (missing red, too long orange,
  notes dimmer), the row's fields beside it (one undo step while typing in one), Key / Delete / Make plural, the
  languages (Add, Enter too; Remove the last). Up and down move the row, brought into view.
- **hexedit on ux**: the view is its own (the plugin's, on ui2d): the offset, 16, 8 or 4 bytes a row as fit, the
  text; tints for the choice, the matches (the current stronger) and the changed bytes; a line under the digit
  being typed. Click, drag or Shift chooses; arrows, Page Up / Down, Home / End (Ctrl: the file's); hex digits type
  over the byte; the wheel and the bar on the right scroll. Find (Enter: the next), Replace all, Go to, the values
  at the cursor and Big endian under it.
- **Markdown on ux** (ux_markdown(x, id, text, size) -> the link clicked): block by block, line by line (headings
  1-6, sizes 1.7x down to 0.95x, the first two underlined; paragraphs joined, two spaces or \ at a line's end a break;
  - * + and 1. lists, nested by indentation, bullets by level; > quotes with a bar; ``` and ~~~ code blocks in a box,
  too long lines wrapped and their rest indented; rules; | tables | with their columns as wide as their text, shrunk
  to fit, cells wrapped, the header raised). Inline: **bold** (the head face), *emphasis* (the medium face; _ only at
  a word's edges, so snake_case stays), `code` (mono on a raised fill), [links](url) and <https://...> (accent, a
  hovered one lit and underlined, every part of it), ![alt](src) as its alt text. Words wrap at spaces; a word longer
  than the line is cut where it fits. Only lines in the clip are drawn; the rest only measured.
- **markdown on ux**: A- A+, Find (Enter, F3 or Next: the next section with it), the contents beside the text
  (the section in view lit; a click scrolls to it), links followed as before.
- **dialog on ux**: its text in ux_code (plugins have ux_code_new / show / goto / forget / free now), a line with an
  error marked, the errors (or the counts) under it. The chart is the plugin's own: a box a line, laid out in columns
  (what follows further down and in the same talk: a column to the right), a band a talk, the topics in a row under
  them; arrows as curves, to another talk faint; the wheel zooms at the mouse, a drag pans, Fit; a click on a box
  lights it and its arrows and puts the text's caret on its line. Play: the talk as markdown, the answers as buttons
  under it (Go on: primary).
- **The shell: the bar on top on ux**, the first of the editor's frame that isn't CUI's. A ux of its own draws into a
  ui2d of its own the size of the window (points, the window's scale), after CUI's frame; replay.c draws it over CUI's
  picture (editor_shell_draw, ui2d_rd_draw with no clear). CUI's column keeps an empty box where the bar is. The mouse:
  the shell's over the bar, while one of its menus is open (a click away closes it, and isn't CUI's), and from a press
  on it until every button is let go; CUI's from a press of its own until let go; while the shell has it CUI is told
  the mouse left. Keys reach the shell's ux as the panels' (Esc closes a menu). The bar: the burger (the titles shown
  or not), World Edit Play View Plugins Help (flat; a click opens the menu under its title, the same title closes it,
  another hovered while one is open opens its), undo / redo / save, play / step / stop as flat icons (off: dim, no
  hover) with their tips, the time while playing, the renderer's name on the right. Menus: ux's popups, with
  ux_menu_open_at (under a title), ux_menu_label (Recent; a plugin's name), ux_menu_check (a tick in the icon's place:
  the open world, the panels shown). Plugins: a submenu each (their menu_ux items, then Show its folder).
- **Windows on ux** (ux_window_begin(x, id, title, &open, w, h) .. ux_window_end): modal: drawn last, after the rest,
  on layer 0 (so over it), the view dimmed and not clicked (a ui2d_interact over all of it); the box in the middle (a
  little above), its title in the head face, an x and Esc close it (*open false); what's in it a column in a scroll,
  as tall as it was last frame (h 0) up to the view's; its footer under a line: ux_window_button from the right
  (primary: the accent), ux_window_footer the rest (Preset's menu button). The unsaved-changes question (Save, Don't
  save, Cancel) and the Style screen (its groups of ux_prop_num / enum / color: every field with its revert arrow;
  Save, Cancel, Preset's menu opening upward) are windows of the shell's.
- **The docks on ux** (editor/ux/ux_dock.h): a tree of up to 64 nodes, a split (h side by side, v one over the other,
  its ratio) or a leaf (its panels' tabs, in order, the one in front); its text is CUI's ("dock1 h0.16([*Scene],...)",
  * in front, - closed), loaded and saved. A frame: ux_dock_begin lays it out in r (a part with nothing shown takes no
  room: the other has it all; 5 points between parts, the grip over the gap lit when hovered, the accent while
  dragged: its ratio, at least 60 points a side), draws each leaf's card (its strip, raised; its body, the panels'
  background) and its tabs (ux_tabs_ex: shown on press, a drag reported past 6 points, the x and a middle click close
  it: show[i] false, its place kept); then ux_dock_leaf gives each leaf's front panel and body; ux_dock_end: while a
  tab is dragged, where it'd go (a leaf's middle or strip: a tab there; a quarter at an edge: that side split, 30% for
  it) lit in the accent and the tab's name by the mouse; let go: moved (its old leaf gone if nothing's left in it, its
  split replaced by the other part). Not where it is: dropping it back on its own leaf's middle, or splitting a leaf
  beside itself alone.
- **Every panel in the shell's ui2d**: e->host is the leaf's body (points, in the window); host_begin pushes a
  transform to its corner and a clip to its size, so each panel draws as it did in its own view (its corner the
  origin); the ux of each panel has its own seed (ux_set_seed) so their ids don't meet in the one ui2d. The Asset panel
  is two hosts: its files' strip and the plugin's tab under it. The viewport: the game's target drawn as a ui2d image
  (RD_TARGET_IMAGE), the systems' errors over its top, its strips under it on ux (the timeline: back, a slider, the
  time, the speeds, save; the editor's camera: Game camera; the gizmo's modes), its mouse from ux_canvas (pressed held,
  clicked let go: the gizmo, 2D drags and picks as before); e->view its picture in the window (the game's size, files
  dropped on it). The mouse is all the shell's; CUI gets its keys still (the panels ask it for F2, Delete, F10...),
  and draws only the window's background under ours.
- **Menus, Replay's way**: they fade in (ui2d_set_alpha: what's drawn after it faded, every vertex's alpha times it)
  and slide 6 points up into place; a menu never measured (its width and height unknown) is drawn faded out, so its
  first frame (at 160 points wide, its height a guess) isn't seen: no flicker. Taller than the view: as tall as it fits,
  its items scrolled by the wheel over it, a thin bar at its right; items scrolled out of its box aren't hovered. While
  one is open its ux takes what's typed: a filter, shown on top of the root menu (a search icon, the text), its items
  without it (case aside) left out, labels and separators too (submenus stay: their items are filtered); Backspace
  takes a character, Esc empties it, Esc again closes. Up and Down move a highlighted item among the root menu's
  enabled ones (the mouse moving onto one makes it that one), Enter picks it; with a filter the first match is lit,
  so typing and Enter is enough. A click outside closes them, as before.
- **Windows fade in** too, rising 10 points into place (never measured: not seen); their backdrop darkens with them.
- **Hyperlinks: ux_link**, a button drawn as words: the accent, lighter and underlined while hovered, the hand cursor.
- **The mouse's look**: each ux has a cursor for the frame (ux_begin: the arrow); a widget under the mouse asks for one
  (ux_set_mouse_look: links and markdown's links the hand, text fields and lines the caret, splitters the arrows, a
  dragged tab the move one). The editor takes the first asked of its ux (the shell's first) and sets SDL's system
  cursor once it changes (not while flying). CUI's cursor callback does nothing now.
- **Keys from ux**: the editor's shortcuts read the shell's ux (ux_key, ux_mods: it sees every key while no field has
  them): F2, Delete, F (frame), Space (the gizmo's mode), Home, F10, F11, Ctrl+O; the Assets panel reads its own (Enter,
  F2, Delete, Backspace, Alt+Left). Typed text is always on (SDL_StartTextInput at start), for fields and filters.
- **Docks: reordering, markers, the layout's edges.** A tab dragged over a strip (its own or another's) goes before the
  tab whose middle is past the mouse (a line shows where; let go: moved there, or along its own strip). Over a leaf's
  body a compass of five markers (30 points, 36 apart) shows at its middle: the middle (a tab there) and its sides
  (that side split, 30% for it); four more sit at the middle of the layout's edges (22 points in): the whole width or
  height on that side (the root split: 25% for it). A marker draws a panel's picture with the part the tab would get;
  hovered, the place it'd take is lit in the accent under them. Let go anywhere else: nothing. Not where it is: a lone
  tab dropped on its own leaf.
- **Text files in the Code panel**: a file no plugin takes opens there when it's text: by its extension (txt ini lua
  json json5 md csv tsv cfg conf log xml yml yaml toml glsl frag vert comp hlsl msl c h c2 cpp hpp js ts py sh bat cmake
  mk html css), or by a look at its first 4 KB (no NUL; under 2% control characters besides tab, newline, CR, form
  feed). C and its kin are coloured as C, JSON as JSON, the rest plain (no colours).
- **games/**: each game's folder starts with a capital letter (Asteroids, Coins3d, Field3d, Hop, Island, Kgirls3d,
  LCD, Particles, Pong, Shapes3d, Snake, Viewer); the default world is games/Pong, `--view` games/Viewer.
- **Markdown: raw HTML lines** (`<img ...>`, `<!-- -->`) are skipped, not shown as text.


## 53. CUI out; the layout kept (2026-12)

- **CUI is gone.** The editor's UI is ours alone: ux on ui2d. The window is cleared to the theme's background and the
  shell (the bar, the docks, the windows, the menus) is drawn into it by `editor_shell_draw`; `rd_sdl` has no UI pass
  any more (`tex_create` / `tex_destroy` are what's left of it, for the editor's textures). The build has no cui.dll /
  cui.lib / libcui.so, no `-DCUI_SHARED`; editor/engine/3rd/cui and editor/cui_ext.* aren't used (to delete).
  Screenshots and the tests' pictures are written by `image_write_png` (SDL_SavePNG).
- **The theme** (editor/style.c): CUI's colours, as tables: the bases by mode (light, dark) and eight accents (neutral,
  violet, blue, green, amber, orange, coral, rose), each its accent, its subtle one, what's on it and the focus ring.
  `style_theme` gives the ux theme (the font scale applied: rows at 1.85 the text, 22 points at least). replay.ini's
  [theme] keeps mode, accent, font scale, the sizes and every colour (`color.<token> = #rrggbbaa`); the names CUI wrote
  there before (text_body, surface_raised, surface_muted, foreground, focus_ring) are read too. With no [theme] the
  editor follows the system's light or dark, accent neutral (as CUI did).
- **Icons**: `UX_ICON_*` (editor/ux/ux_icons.h: Lucide's, the code points CUI used); `UX_ICONS_EACH(X)` lists them, and
  plugins get them as `#define`s declared to C² before their source.
- **View > Save layout** writes replay.ini's [layout]: `dock = <the dock's text>` and `hidden = <titles>`. Read when
  the editor starts; written only by that command (Reset layout goes back to the default, unsaved).
- **Docks**: the place a dragged tab would take is drawn where it was and eases to where it is now (fading in and out),
  as CUI's did. A tab strip's line under the active tab (and a segmented bar's lit part) keeps its place from the
  strip's left: a strip moved (a window resized, a splitter dragged fast) takes it along, with no wobble.
