# Replay²

A game engine and editor in C and C², after [Replay](https://github.com/r-lyeh/replay)'s ideas, without Lua.
SDL3 for the platform, SDL_GPU + SDL_Renderer for drawing, our own UI stack for the editor. The migration plan: [DESIGN.md](DESIGN.md).

<img width="1920" height="1128" alt="image" src="https://github.com/user-attachments/assets/71f32951-dad6-4fa2-ba41-3906fbcc40ac" />

## Status: M6 under way, plugins

- Editor plugins: a folder of `plugins/` with a `plugin.c2`, compiled by C² and compiled again when you save it,
  while the editor runs. It gets the editor's widgets (ux), ui2d and the icons, and opens files: the Assets panel shows the world's `assets/`, a
  click opens one in the Asset panel, in the plugin's tab. How to write one: [PLUGINS.md](PLUGINS.md).
- Open a world, or any folder or file inside one (`replay games/Asteroids/assets/ship.png`): the world opens
  with that file shown in the Assets panel (or that node selected).
- The code editor: Ctrl+M to the matching bracket or quote, Ctrl+D (and Alt+click) for more carets.
- The Assets panel, a content browser: tiles with previews (pictures, meshes rendered, a sound's wave, an effect a
  second in) or a list; folders, Back / Up, a path bar; a search of the folder and below (`*.png` works); New
  (a folder, a plugin's template); Rename, Duplicate, Delete (to the world's `.trash/`), Copy path, Show in folder.
  Drag a file onto the game view: a node that shows it, there (a picture, a `.pfx`; a mesh onto a 3D view, on the
  ground), an undo step.
- Starts at once: systems and plugins compile when needed (Play, a file of theirs, idle moments). A picture
  anywhere (`replay C:/pics/a.png`) opens in the viewer, its folder in the Assets panel.
- `replay` alone shows the games/ folder in the Assets panel: double-click a world to open it.
- `editor/ui2d`: ui2d, a portable 2D drawlist library (C99, no dependencies, public domain): shapes, text, clips,
  pan and zoom, hit testing; what's out of view is dropped before any triangle is made, so huge node graphs stay
  cheap. Plugins draw with it through `ed_view`; `plugins/options` (a game's options menu, pages for submenus) is
  the first.
- `editor/ui2d/ui2d_graph`: a node graph view on ui2d (portable too): pins, wires, pan and zoom, boxes, wiring by
  dragging, an overview; 50,000 nodes cost only the ones in view. The sound graph editor uses it.
- The node graph: a system's code as a graph (the Code panel's Graph button; `plugins/nodegraph`): a node per
  statement, the flow left to right, an if's branches and a loop's body on rows of their own, variables wired from
  where they're declared to where they're read. Double-click a node: the Code panel shows that line. Edit a
  statement's code, move it earlier or later, delete it, add one from a right click where you want it, drag a flow
  wire onto another statement to move it there: the file is changed where it is and saved (Ctrl+Z undoes), and
  the system compiles again. The graph's look lives in the code as comments (`//@node dx= dy= color=`, `//@frame`,
  `//@comment` boxes, `//@tie` ties that bundle wires), like Replay's. N changes: every state it was made from, any
  one diffed against now. F9: a breakpoint (in the graph or the Code panel): the world stops in its tick there, the
  Code panel shows the line and the variables (F5 on, F10 over, F11 into, Shift+F11 out).
- Deterministic math (`editor/engine/rmath.c`, fdlibm): sin, exp, pow... with the same bits on every OS and
  compiler, so simulations (boids, bullets, sounds, replays, netplay) give the same results everywhere.
- Tile maps: a `.tmap` (layers of cells, auto-tiles), drawn by a node's `tilemap` component, edited by
  `plugins/tilemap` (games/Island). Tiled's `.tmx` are read too (plugins/tilemap/samples).
- The menus: the burger (top left) shows World (open, recent worlds, save), Edit, Play, View, Plugins (each plugin's
  own items), Help.
- `plugins/pictures`: the texture viewer. `plugins/atlas`: the atlas packer (an `.atlas` packs the pictures beside
  it into one sheet; or the named parts of one picture).
- `plugins/particles`: the particle effect editor (`.pfx`), with a live preview and Replay's presets. A node's
  `particles: "fire.pfx"` plays an effect in the game (`games/Particles`).
- `plugins/sfxr`: the sound effect editor (`.sfx`, DrPetter's sfxr: its generators, Randomize, Mutate, the 22
  sliders, Export .wav). Systems play sounds with `rp_sound(w, "jump", 1)`; asteroids has three.

## Done in M5, 3D

- Meshes (`mesh`: a built-in shape, or an OBJ, glTF (.glb, .gltf), FBX or MagicaVoxel (.vox) file from `assets/`), `transform3d`, and `camera3d` nodes: each a 3D
  viewport drawn in the 2D scene, with a sun, ambient light and shadows.
- In the editor, a click in a 3D view picks the mesh under it (boxed); arrows on it move it along an axis.
- Instancing: the copies of a mesh that share an image are one draw (and one for their shadows): games/Field3d's
  1024 cubes.
- The editor's camera: hold the right mouse button in a 3D view to fly (the mouse looks; WASD, Q / E move;
  Shift: faster; the wheel: speed); F frames the selected mesh, Home or "Game camera" goes back to the scene's own.
  It's the editor's view only: the world, the game and its replays don't change.
- `games/Viewer`: the model viewer (`replay --view ship.obj`); `games/Coins3d`: a 3D game; `games/Shapes3d`.
- Animated models: glTF skins, morph targets and animations, and FBX files (ufbx: skins, blend shapes, animation
  stacks), posed by a node's `animator` (`{ clip: "Run", t: 0.3 }`: the game moves t; a second clip blended over it;
  blend shapes by name). `replay kgirls01.fbx` plays its clips in the model viewer (C: the next).
  `games/Kgirls3d`: an FBX character you play (FWK v1's controller: run, jump, punch, kick); "kgirls01" by
  nanofactory, CC BY-NC-ND 4.0 (not for commercial games, not to be changed: assets/kgirl/kgirls01.license).

## Done in M4, 2D games

- Pictures: a node's `image` (a PNG from the world's `assets/`, or a frame of an atlas; sized, tinted, faded),
  layers, the game area from `/config`; pictures reload when their files change. A node's `blend`
  (`"add"`, `"multiply"`, `"screen"`; its children too) mixes it with what's under it: games/Particles' torch glows.
  A node's `view2d` (`{ w, h, x, y, zoom, of }`) shows part of the world, drawn into a picture of its own: a
  minimap, a split screen, hop's lens. A node's `material` (`{ shader: "/assets/lens.frag", params: [...] }`)
  draws it, and its children, with a fragment shader of the world's own (GLSL, `editor/render/shaders/material.glsl`,
  compiled offline: `python editor/tools/shaders.py games/Hop`); on a view it's a post effect (hop's lens bulges).
- Systems make and remove nodes (`rp_spawn`, `rp_remove`), undone by Stop and replayed by the timeline; worlds share
  code between their systems in `lib/` (C² modules).
- `games/Asteroids` and `games/LCD`: Replay's, their systems in C² (offline). `games/Hop`: Replay's platformer
  (a tile map its systems read and change, actions for keys and pads, sounds).
- `games/Snake`: systems that talk through events (`rp_emit`, `on_event`), a best score saved for the player
  (`rp_save`, `rp_load`), an animated sprite (`anim`) and TrueType text (`font`).
- The editor: a Code panel (the selected system's file: Ctrl+S compiles it again while it plays) and a Console (a
  line of C² on the world: `rp_num(n, "transform.x")`, `rp_set_num(n, "vel.x", 500);`).

## Done in M3, time

- A play session's timeline: snapshots every half second of game time and a log of the keys, so any tick can be
  reached again (restore, then run the ticks with the logged keys). Under the viewport: scrub, back to the start,
  speed (x0.25 to x4), save the replay. Playing on from an earlier tick is a new branch.
- Replays: the keys and the world's hash in a JSON5 file; `replay --headless --replay editor/tests/pong.replay.json5`
  runs one without a window and exits 1 if the world comes out different (pong is bit-exact: CI).

## Done in M2, systems in C²

- Systems: game code, a folder each in the world's `systems/` (`system.c2`, or `system.c`), compiled by
  [C²](https://github.com/r-lyeh/C2) (editor/engine/3rd/c2) into code of their own: sandboxed, deterministic, a crash
  stopping that system only. They reach the world through `rp_*` (editor/engine/c2/replay.c2: Replay's names, so
  Replay's C² systems port unchanged). Save one while the game runs and it compiles again and runs on. How to
  write one: [SYSTEMS.md](SYSTEMS.md).
- `games/Pong` plays: Replay's five pong_c2 systems. In the editor, F5 plays and stops (Stop gives back the world
  as it was; Redo, as the game left it); Pause and Step beside it. Text is drawn (an 8x8 font).

## Done in M1, the world

- The world (editor/engine/world.h): a tree of nodes holding components. Components with a schema (`transform`, `color`,
  `rect`, `circle`, `text`, `vel`, `paddle`, `hidden`: editor/engine/components.h) keep their rows in blocks of 1024 that
  never move; any other name keeps a JSON5 value. Every write bumps the row's version and goes in the undo log,
  grouped in commits (a drag is one step).
- Folder worlds: a folder a node, a `<component>.json5` file a component. Saving writes only the components that
  changed, in canonical JSON5 (editor/engine/value.h), so an untouched file keeps its bytes and a saved one always has the
  same bytes for the same data.
- `games/Pong`: Replay's pong, its data converted (`editor/tools/lua2json5.py`).
- The editor: Scene (the tree), Viewport (rects and circles drawn through `rd`; a click selects, outlined),
  Inspector (the selected node's components: typed fields, or the value's numbers, strings and booleans), Log.
  Save, Undo, Redo in the toolbar and as Ctrl S, Ctrl Z, Ctrl Y (or Ctrl Shift Z); `*` in the title means unsaved.

## Done in M0

- `rd`, the rendering interface (editor/render/rd.h), and its backend `rd_sdl`: one SDL_GPU device; the SDL_Renderer made
  on it (`SDL_CreateGPURenderer`) owns the window. Everything draws offscreen into targets wrapped once as
  SDL_Textures, and the renderer shows one. Without a GPU: a software Vulkan driver (lavapipe, SwiftShader).
- The editor's UI (then CUI's core, drawn by `rd`; since 2026-12 our own ux on ui2d: DESIGN §53).
- The window's icon: `replay.png` beside the executable, set before the window shows.
- The Style screen (the palette button): every part of the theme (mode, accent, corner radii, sizes and text,
  motion, shadows, colours, tones), live. Save writes the `[theme]` section of `replay.ini` beside the executable (read at start; its other sections are kept),
  Preset applies one of a few looks (or the saved file, or what it was on opening), Cancel puts it back.
- The editor's dockspace: Scene, Viewport, Log and Inspector.

## Build

Everything is in `editor/engine/3rd/`: SDL3 3.5.2 (headers in `editor/engine/3rd/sdl3`; Windows: `editor/engine/3rd/sdl3/x64/SDL3.dll` and its `SDL3.lib`, the DLL
copied beside `replay.exe` by the build) and
C² 1.0.8 in `editor/engine/3rd/c2` (`c2.h`, MIR in `3rd/`, its `runtime/`), built once into `c2.lib` / `libc2.a`
(about a minute). The rest (pictures, sounds, models, text, videos, signatures: `editor/engine/3rdlib.c`, ufbx, Monocypher) is built
once too, into `3rd.lib` / `lib3rd.a`. Both are optimized whatever replay itself is built with, and built again when their
files change. replay needs `editor/engine/c2/` and `editor/engine/3rd/c2/runtime/` at run time (systems `#import` them).

```
Make.bat              Windows, Visual Studio (found by vswhere: no Developer Prompt needed)
make                  Linux, macOS, MinGW

  release             optimized (Make.bat: /Ox /GL ...; make: -O3)
  debug               make only: -O0 -g
  test                build, then replay --test
  shaders             editor/render/shaders/*.vert|frag -> shaders.h
  c2, 3rd             Make.bat only: build c2.lib, or 3rd.lib, again, then replay
  tidy                remove what a build made (c2.lib and 3rd.lib too: the next build makes them again)
```

`Make.bat` passes anything else to `cl` (`Make.bat /Zi`), as Replay's does.

## Run

```
replay                   the editor, the games/ folder in the Assets panel
replay  <folder>         the editor on another world folder
replay  --standalone     just the game, playing (closing the window quits)
replay  --play           the editor, playing
replay  --headless       no window: --ticks N, --key w@10-40, --record f.json5 or --replay f.json5 (prints the hash)
replay  --style          the editor with its Style screen open
replay  --select /path   the editor with that node selected
replay  --view f.obj     the model viewer with that OBJ file
replay  --resave <dir>   rewrite a world folder's files in canonical JSON5
replay  --test           the world's, systems', time's, games' and 3D tests (replays bit-exact), then rendering (blends; 2D and 3D against editor/tests/render2d.png, render3d.png)
replay  --test --golden  the same, writing editor/tests/render2d.png and render3d.png again from this GPU
replay  --test --verbose the same, with the engine's log (else its warnings and errors only)
replay  --export out games/Asteroids   the game on its own in out/ (asteroids.exe and asteroids/: run it)
replay  ship.glb         the model viewer with that model (a .glb, .gltf, .fbx, .obj, .vox)
replay  --plugins        compile every plugin and say how each went (for whoever writes one)
replay  --help           the options
replay  --shot f.png     a screenshot after 30 frames (--frames N)
```

Porting a Replay folder world: `python editor/tools/lua2json5.py <replay>/games/x games/x`, then `replay --resave games/x`.

Materials (a world's `assets/*.frag`): `python editor/tools/shaders.py <world folder>` compiles each to `.frag.spv` and
`.frag.msl` beside it (checked in with the world; the running game loads them again when they change).
Shaders: edit `editor/render/shaders/*.vert|frag`, then `python editor/tools/shaders.py` (glslangValidator and spirv-cross from the
Vulkan SDK; dxc too for DXIL). The generated `shaders.h` is checked in.
