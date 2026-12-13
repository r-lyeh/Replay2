# Progress: Replay → Replay² (93% = 299/322)

What Replay (github.com/r-lyeh/replay, `docs/FEATURES.md`) has, and whether Replay² has it yet.
`- [x]` ported (or done another way, said after it), `- [ ]` to do. Replay's Lua-only parts are listed apart,
at the end: they have no place in a C / C² engine, or something else took their place.

## World model and files

- [x] A tree of nodes by paths; components as data on a node (`world.c`)
- [x] Folder worlds: a node a folder, a component a `<name>.json5` file (JSON5, not Lua); safe names
- [x] Saving writes only what changed; reading is all or nothing (`file: error`)
- [x] The layout: `/config`, `/assets`, `/data`, `/classes`, `/objects`, `/systems`
- [x] The run order: `systems/order.json5`
- [x] Path patterns in queries: `/a/*`, `/a/**`, `*` and `?` in a segment (`world_select`, `rp_select`, the Scene's filter)
- [x] `/classes/<name>`: a component's defaults filled in when spawned (`rp_spawn`'s `class`; members' `value`)
- [x] `/entities`: what's spawned while playing, never saved; `/tmp`: never saved, never in a snapshot (nor the hash)
- [x] Save / load / diff / patch of any subtree, mounted anywhere (`world_save_subtree`, `world_load_at`, `world_diff`, `world_patch`)
- [x] Pull: a folder edited on disk applied to the live world (files changed outside the editor: component files twice a
      second, playing too; an unsaved edit here kept while stopped; systems, lib/ and assets reload as before)
- [x] Typed fields of a component's own (meta): ranges, enums, drop-downs in the inspector (`speed:f32=300[50..600]`, `mode:str=idle[idle|chase]`; config/fields.json5 for any)
- [x] Classes in the inspector: described members, editing a class upgrades its nodes
- [x] A component file's comments and layout kept when it is saved (only the changed values rewritten)
- [x] Snapshots kept by what changed (rows shared between snapshots)
- [x] The journal: outside writes re-applied by seeks and replays, kept in replay files
- [x] Games' pictures for the content browser (taken at 3 s, Regenerate thumbnail)
- [x] Pictures in every format Replay reads and writes (QOI, WebP, PUG with stb_image / stb_image_write)
- [x] Games' own typed kinds (rp_component, config/kinds.json5), 64-bit fields, node refs, 64 fields a kind
- [x] The node graph's scope map (names to declarations, same_bindings)
- [x] Node graph edits kept only if names keep their meaning
- [x] Node graph: rename by scope (captures refused)
- [x] Node graph: floating code (`/*@float*/`): parked out of the flow, wired back in, added where clicked
- [x] Node graph: expression trees (calls in arguments, in turn; //@expr slot=2.1 paths)
- [x] Node graph: the Add menu's Replay API library (by section, typed to filter); diagnostics on nodes, "N errors" a link
- [x] Node graph: copy, cut, paste (floating at the mouse); the Code panel's caret picks its node
- [x] `.saves/`: savegames in the world's own folder (the author's choice, 2027-01-01; where it can't be written, the player's folder)

## Systems and code

- [x] Systems in C² (`systems/<name>/system.c2`), compiled again when saved, running on
- [x] A compile error keeps the old code; a crash stops that system only, with the line
- [x] Sandboxed: the engine's API only (`rp_*`), no files or sockets
- [x] A world's `lib/` of shared C² code
- [x] Per-node systems (`requires`) and key handlers (`on_key`)
- [x] Nodes made and removed while playing (`rp_spawn`, `rp_remove`)
- [x] Events (a system tells others something happened: `rp_emit`, `on_event`)
- [x] Input actions (named actions bound to keys and pads: `config/actions.json5`, `rp_action`, `rp_pressed`, `rp_axis`)
- [x] Savegames (`rp_save`, `rp_load`, `rp_saved`, `rp_unsave`, `rp_slot`: a subtree in a slot, in `.saves/`)
- [x] Rebinding actions per machine, each player's (`rp_bind`, `rp_bound`, options menus' keys: `.saves/_settings.json5`, the menus' values too)
- [x] Gamepads (as keys: `"pad a"`, the d-pad and the left stick as `"pad left"`...; pad n is player n)
- [x] The mouse in games (`rp_mouse`, its buttons as keys; logged, so it replays); analog sticks' in-between values to do
- [x] Collision helpers (`editor/engine/c2/collide.c2`: overlaps, sweeps, rays, reflect, slide, nodes' shapes)
- [ ] A spatial grid (`collide.grid`)
- [x] Pathfinding (`path.lua`): `rp_map_path` (A*, 8 ways, no corners cut, straightened) over a map's layers
- [x] Boids (`flock.lua`: editor/engine/flock.c, Replay's to the bit, plugins/flock; games: `rp_flock`)
- [x] Tile maps in games: read and changed by systems (`rp_tile`, `rp_set_tile`), solid layers (`rp_map_solid`, `rp_map_move`)
- [x] A tile map's areas and paths (`tmap.area`, `tmap.spline`), decals layers
- [x] Sprite animation (`anim` component: atlas frames at a rate, looping or once)
- [ ] Sandbox budgets (time: `/config`'s `limits`, done; memory)
- [ ] C² kernels (`runtime/kernels`)

## Time

- [x] Play in the editor, Stop puts the world back
- [x] Fixed ticks; Pause, Step (one tick), speed (x0.25 to x4)
- [x] The timeline: snapshots, seeking, scrubbing, rewinding
- [x] Replays (record, play back, the same hash)
- [x] Headless runs (`--headless`, `--ticks`, `--record`, `--replay`)
- [x] REC: a video of a session (`--video`, Play > Save a video, MCP's video: .mp4, H.264 and AAC)
- [x] The REC button: screenshots and videos of the screen, with Replay's choices (editor, mouse, overlay, audio, fps)
- [ ] Earlier saves, per node

## The editor

- [x] Panels in a dock: Scene (the tree), Viewport, Code, Log, Console, Inspector, Assets, Asset
- [x] The tree; the inspector (property editor)
- [x] Undo and redo, one step per edit (a drag, typing)
- [x] Save (Ctrl+S)
- [x] Standalone mode (`--standalone`)
- [x] The window's icon
- [x] Style screen (`replay.ini`'s `[theme]`)
- [x] Main menu: the burger toggles World, Edit, Play, View, Plugins, Help
- [x] Ctrl+O: the system's folder dialog; recent worlds (`replay.ini`'s `[recent]`)
- [x] Opening a folder or file inside a world (the world, that place shown)
- [x] Console: a line of C²
- [x] Selecting in the game view (2D and 3D picking by rays)
- [x] The move gizmo for 3D nodes; the fly camera (right mouse + WASD)
- [x] Drag a file from the Assets panel onto the game view: a node
- [x] Drag 2D nodes in the game view (whole units; Ctrl: 8s; an undo step a drag)
- [x] 2D nodes turned (Alt+drag) and scaled (Shift+drag); Ctrl: steps
- [x] Rotate and scale gizmos in 3D (W / E / R over the view: move, rotate, scale; Ctrl: steps; an undo step a drag)
- [x] No world given: games/ in the Assets panel, a world opened by a double-click
- [x] Project picker: the Assets panel at games/ is it (the author's decision, 2027-01-01: no other)
- [x] New project (New > Project in games/: editor/template, a small game that runs, copied and named in place); a renamed exe is that game
- [x] Closing asks about unsaved changes, (World > "Ask before closing": on unless unticked; opening another world too)
- [x] World > Close world: games/ again; a folder of worlds opened is shown, not read as a world
- [x] The tree's menu: new node, duplicate, rename (F2), delete (Del); drag a node onto another to move it
- [x] Tree filter; how many components a node holds (the note at its right)
- [x] Error overlay in the game view (systems that don't compile or crashed)
- [x] Play checks that the code compiles first
- [x] Play uses unsaved code (the Code panel's unsaved systems played as they are there, not written; lib/ modules: saved ones)
- [x] A poor man's profiler in the tree (time per system: its average, and its peak when far above)
- [x] Tests from the editor: Help > Run tests (replay --test in another process; its lines in the Log, the summary in a toast)
- [x] ESC menu in games on their own (continue, volume, fullscreen, start again, quit: editor/engine/escmenu.c; Alt+Enter)
- [ ] Shift+F1 in games
- [x] Export (`--export dir`: the game on its own; a renamed executable plays the world beside it)
- [x] `--help`; a model's file opens the model viewer (`replay2 ship.glb`)
- [x] No console window on Windows (release builds; started from a console, it prints there)
- [x] A busy line (1 px, the status bar's top): thumbnails (done of all), tests, slow frames (creeping); then full, fading out
- [ ] Retina / HiDPI checked on macOS
- [x] Toolbar volume (the master bus: a click mutes, the wheel sets it)
- [x] Markdown viewer (docs inside the editor: `plugins/markdown`, its menu opens docs/*.md); Help pages, the tutorial to do

## Code editing

- [x] The Code panel: a system's file, syntax colours, Ctrl+S compiles, errors marked on their line
- [x] Find (Ctrl+F), go to line (Ctrl+G)
- [x] Ctrl+M: the matching bracket or quote; Ctrl+D and Alt+click: more carets
- [x] Several files open, tabs; any text file of the world (Open: its systems, lib/, data, config, docs)
- [x] Go to definition (F12, Ctrl+click: this file, the open ones, the world's systems and lib/, replay.h read only)
- [x] Doc tooltips on calls: Replay's functions, else any name's declaration where go to definition finds it (its comments above), else C's and C²'s own (sqrt), coloured as code; graph nodes calling one
- [x] Breakpoints, debugging in the text (they follow their statement as the file changes, and are kept between sessions)
- [ ] The node graph (Replay's `plugins/nodegraph`: the code as a graph, both ways; reading, editing, annotations (//@node, //@frame, //@comment, //@tie), ties, breakpoints (C²'s debugger), diffs, expression nodes (//@expr), type annotations (///@param, ///@return): plugins/nodegraph, editor/engine/codegraph.c)
- [x] Gizmos in 3D: move arrows, rotate rings, scale boxes (W / E / R, Space; Ctrl: steps)
- [x] Gizmos in 2D: move arrows (its parent's axes), a ring, scale boxes (its own axes) on the selected node; the same modes and keys

## 2D

- [x] Atlases packed (`editor/engine/atlas.c`: MaxRects; frames by path, or a name's end)
- [x] rect, circle, text (8x8 font), image (a picture, an atlas frame; tint, alpha), colour inherited, hidden
- [x] Layers (draw order)
- [x] Atlases (`.atlas`: frames by name; `at: "sheet"`)
- [x] Particles in games (`particles` component)
- [x] Blending: a node's `blend` ("add", "multiply", "screen"; its subtree's too), additive particles
- [x] Views (`view2d`): part of the world drawn into a picture of its own (minimaps, lenses, split screens)
- [x] Materials (`material`: a GLSL fragment shader of the world's, compiled offline; its numbers, the clock)
- [x] Post effects on a view (a material on a `view2d` node: hop's lens)
- [x] Materials and blends for 3D meshes (`material3d.glsl`; a blended mesh writes no depth, casts no shadow)
- [x] `tris`: triangles in a node's colour (thick lines and arcs made of them: Orbitbreak)
- [x] TrueType text (`font` component: a .ttf of the world's at a size; stb_truetype, Latin-1)
- [x] Texture formats besides PNG in games (JPEG, BMP, TGA, GIF, QOI, WebP, PUG: image.h's, in games, atlases and drops on the view)
- [x] Tile maps drawn (`tilemap` component: layers, z, auto-tiles)
- [x] Tile maps: decal layers
- [x] Sprite animator (an editor for `anim`: plugins/spriteanim)

## 3D

- [x] Meshes: built-in shapes, OBJ files; `transform3d`, `camera3d`
- [x] On SDL_GPU; a CPU renderer for tests
- [x] Shadows (a sun)
- [x] 3D views inside the 2D scene; picking; the model viewer (`games/Viewer`)
- [x] glTF models (.glb, .gltf: cgltf; vertex colours, base colour picture)
- [x] glTF skins, morph targets and animations; FBX (ufbx: skins, blend shapes, animation stacks); animlists (sub-clips)
- [x] MagicaVoxel (.vox: editor/engine/vox.c: the scene's groups, turns and hidden layers, the palette, only the faces that show)
- [x] GPU instancing (the copies of a mesh that share an image: one draw; games/Field3d)
- [x] Skinning, blend shapes (`animator`: a clip at t, a second blended over it, blend shapes by name; posed on the GPU)
- [x] The skeleton drawn in the viewer (B: `rp_joint`, x-ray debug lines); playback keys (pause, a frame, speed); clips listed in the inspector
- [x] GPU skinning (many characters: joints, blend shapes, every level, shadows; one draw for each level of a mesh)
- [x] `.anim` files played in games (the sprite animator's: pauses, jumps, events, hitboxes; `anim: { file, play }`, `rp_anim_play`, `rp_anim_done`, `rp_anim_hit`; games/Slime)
- [x] Events at a clip's times and a sprite's frames (`<model>@events.json5`, `animator.events`, `anim.events`; added and removed in the model viewer)
- [x] Debug lines (`rp_debug_line`, `rp_debug_line2d`); frustum culling
- [x] Billboards (`billboard`: a picture or a `.anim` that faces the camera, upright or not; drawn far to near, picked, outlined; games/Grove3d)
- [x] Levels of detail (`/config` lod: vertex clustering, animated ones too, cull, debug tints, `rp_lod`); impostors (`impostor`: pictures from views round / over it)
- [x] Landscapes (terrain), foliage (landscape3d, foliage3d; foliage sways and fades on the GPU)
- [x] Particles in 3D (`particles3d`: the effects' quads facing the camera, soft discs, add / soft blends, trails)
- [x] Materials (3D: a world's GLSL)
- [x] Replay's material editor (plugins/materials)

## Sound

- [x] sfxr sounds (`.sfx`, the same as Replay's to float precision), `.wav`
- [x] Playing from systems (`rp_sound`, `rp_sound_ex`: volume, pan, pitch), 16 voices
- [x] `.ogg`, `.mp3`, `.flac`; music streams; buses and volumes (editor/engine/sound_file.c: dr_libs, stb_vorbis; `rp_music`, `rp_volume`)
- [x] `.wav` via drwav (as it handles adpcm codecs gracefully)
- [x] Sound graph (`soundgraph.lua` and its editor: editor/engine/soundgraph.c, plugins/soundgraph)

## Assets

- [x] Content browser: tiles with previews, list view, folders, search, rename, duplicate, delete to `.trash/`
- [x] Thumbnails: pictures, meshes, sounds, particle effects
- [x] Hot reload: pictures, atlases, meshes, effects, sounds when their file changes
- [x] Fast startup: systems and plugins compiled when needed (Play, a file opened, idle)
- [x] Systems compiled in parallel (one worker a CPU; `--threads N`)
- [x] Audio thumbnails have a ▶️/⏸️ play/resume button (over the tile or while playing: played to its end, paused where it was)
- [x] Assets read off the main thread (what a world being opened names; what a game asks for later is read when asked)
- [ ] The editor drawn while a tick runs (a copy of the world a frame)
- [ ] An atlas's frames as tiles (drag one frame)

## Plugins

- [x] The plugin host: `plugins/<name>/plugin.c2`, compiled again when changed, crashes contained, templates
- [x] Plugins' own menu items (`menu()`), `ed_open()`
- [x] Particle editor (`plugins/particles`)
- [x] sfxr editor (`plugins/sfxr`)
- [x] Texture viewer (`texviewer`: `plugins/pictures`)
- [x] Atlas packer, cut atlases (`atlaspacker`: `plugins/atlas`)
- [x] Tilemap editor (`tilemap`: Paint, Rect, Fill, Erase, Pick, layers, auto-tiles, its own undo)
- [x] Tilemap editor: Tiled's .tmx read; areas, splines, decal layers
- [ ] Tilemap editor: the Path finder
- [x] Sprite animator (`spriteanim`: `.anim` v2, frames, anchors, pauses, jumps, events, hitboxes, the preview; Aseprite import to do)
- [x] Bullet patterns editor (`bullets`: editor/engine/bullets.c, Replay's stages to the bit; games: `rp_stage`, Starfall)
- [x] Dialog editor (`dialog`: the text, its chart, Play talks it through; the chart's own box positions and ties to do)
- [x] Localization (`localization`: `.loc` CSV, the table, missing and long texts, keys, plurals, languages; .po import / export to do)
- [x] Options menu (`options`: editor/engine/options.c, Replay's runtime/options.lua plus pages, drawn with ui2d; games showing it to do)
- [x] Dungeon generator (`dungeon`), terrain generator (`terrain`): `plugins/levels`, Replay's maps cell for cell
- [x] Flock / boids editor (`flock`: editor/engine/flock.c, Replay's boids to the bit; games: `rp_flock`, Flocking)
- [x] Hex editor (`hexedit`)
- [x] Markdown viewer (`markdown`)
- [x] Model viewer plugin (`modelview`: `plugins/models`: orbit, zoom, edges, bones, clips, playback; thumbnails and a benchmark to do)
- [x] Materials (`materials`: .material node graphs, Replay's kinds and typed pins, settings in the Inspector, the editor's menus, a lit ball as preview)
- [x] Sound graph (`soundgraph`: editor/engine/soundgraph.c, all 22 kinds, Replay's samples to the bit on every OS (editor/engine/rmath.c); its graph drawn by ui2d_graph; games playing a .soundgraph by name to do)
- [x] Node graph (`nodegraph`: C and C² read as a graph, structural edits, ties, breakpoints, history; edits kept only if
      the code still compiles; NODEGRAPH_PARITY.md's guide for the rest: a scope map, renames, rewiring, floating code)
- [x] Landscape (`landscape`: .landscape height fields: editor/engine/landscape.c, Replay's numbers to the bit; Sculpt,
      Smooth, Flatten, Erase; Flat / Hills / Peaks / Dunes; area, generator, colours; drawn in 3D)
- [x] Foliage (`foliage`: editor/engine/foliage.c, Replay's scatter to float precision; layers, the Copies and Density
      brushes, samples, a landscape for ground with its rules; plants made by rules, drawn in 3D)
- [x] Games: landscape3d and foliage3d (a .landscape and a .foliage made meshes by meshes.c: the GPU draws them, shadows and
      all), rp_land_height; games/Landscape3d (Replay's landscape3d.lua); foliage's wind and fading (DESIGN §73)
- [x] Review: authors, proposals, reviews (`review`: Ed25519 with Monocypher, proposals as files in <world>.review/, DESIGN §74)
- [x] The Plugins menu as Replay's main menu: by category (Audio, Code, Docs, Gameplay, Graphics, Levels, Online,
      Other), each plugin's menu: New (its template, in the world's assets/), Open... (its files only), its items,
      what it opens, About (its README), its folder; the plugin of the tab in view and its category marked
- [ ] Content tools (`content`), game view tab (`gameview`)
- [ ] VCS

## Network

- [x] UDP transport (net.c: plain UDP, IPv4, messages in pieces; the UUDP / WDP protocol, when it's designed, takes its place)
- [x] Online play: host and join (Play menu, console, --host / --join), seats, kick; joining finds the host on the LAN
- [x] A lobby: the hosts found on this network (Play > Join...); a game's other version isn't let in
- [x] A Players button (who's in, kick)
- [x] Through home routers: an introducer (--introducer), rooms (--via, --join room@host), hole punching, relays
- [x] Routers asked to open the port (PCP, NAT-PMP, UPnP), when asked to
- [x] Port prediction for symmetric routers
- [x] Ports by name
- [x] Peer IDs (Ed25519); IPv6
- [x] Looking back while online: the timeline scrubbed as the game goes on (the last minute); Resume: back in it
- [x] Sounds as players come and go (editor/join.sfx); an assistant plays against its user (`key` with `when`)
- [x] Replication by tags (`replicate`): ownership, commands, prediction and reconciliation, interpolation, lag compensation, events
- [x] A binary network (MessagePack), deltas by component from the last state each has
- [x] A node's own rate (`replicate.rate`)
- [x] Priorities and a budget, interest
- [x] Watching a session
- [ ] Admin nodes online
- [x] An assistant driving the editor (MCP: docs/MCP.md; Replay hasn't it)

## Demos

- [x] Pong
- [x] Asteroids (for two online)
- [x] LCD (Parcels)
- [x] Particles, Shapes3d, Coins3d, Viewer
- [x] pong for two (online)
- [x] scene (the layout's demo: shots as entities): games/Scene (`ref`, `lines`, `sprite`)
- [x] Snake (events, a saved best score, an animated sprite, TrueType text)
- [x] Island (a tile map)
- [x] Hop (a platformer: tile map, sounds, actions, a pad)
- [x] Hop's options menu: `options` component, `rp_options` (keys, mouse, buses, bindings, language), `rp_tr`
- [x] Orbitbreak (rings, the pulse, `tris` triangles)
- [x] Starfall (bullet patterns, waves, a boss: `rp_stage`, the `bullets` sprites component, the mouse)
- [x] Arkanoid (keys or the mouse)
- [x] fairy / fairyland (dialog): games/Fairyland (`rp_dialog_*`, `rp_map_path`)
- [x] deepisle (dungeon and terrain generators): games/Deepisle (`rp_generate`, inline maps, `rp_copy`)
- [x] Blocks (a lib/ module), Mochi (pictures, savegames, drag and drop), Flocking (`rp_flock`)
- [x] tutorial: games/Tutorial (`on_editor`, `rp_editor`, `rp_point_at`, `rp_memo`; Replay²'s editor steps: no picking toggle, eye, maximize, graph wiring yet)
- [x] Kgirls3d (an FBX character, FWK v1's controller)
- [x] Landscape3d (a .landscape and crates standing on it)
- [x] Spin3d, Meadow3d
- [x] 3D: fire3d (particles in 3D), lod3d (levels of detail), impostors3d: games/Fire3d, games/Lod3d, games/Impostors3d

## Wave 40 (2026-12)

- The colour picker by hue and saturation, lightness beside (HSV the other view); pin looks in Style, pins all but
  gone until looked for; Ctrl / Shift+click types numbers; limited numbers dragged under the mouse; Ctrl+click
  toggles by state (Assets, Scene). Waves 38-39: lazy plugin compiling (the c2 agent's), C² from compiler.c.

## Wave 37 (2026-12)

- Ctrl+Left / Right by words; number and slider click rules; changes counted 1..N; upright dim pins; Shift / Ctrl /
  right click picking in Assets (Delete N); World > Export...; editor/strings.csv, | between cells.

## Wave 36 (2026-12)

- Unpinned panels fold away (pin); custom accent colour; assets: click picks (sounds preview 2 s), double-click
  edits; bookmarks by a click on ribbons (graph, code gutter); find keys (Ctrl+F, Up / Down, Enter, Escape); links
  reordered; dim minimaps; quick click types ranges; folder and multi-file pickers.

## Wave 35 (2026-12)

- Ties on statements sharing a line (`//@node at=K`); new comments typed at once; find box stays (Enter / Shift+Enter);
  < undo / redo > links; code bookmark ribbons; ranges set by a press; ten more widgets (min / max, curve,
  gradient, angle, X / Y pad, spin with units, key chord, path, tags, sparkline / histogram, search, text area).

## Wave 34 (2026-12)

- Ties count both ends; file-level comments keep their place on reload; graph find (Ctrl+F, F3) with lines to
  matches; breakpoint / bookmark / changes links; bigger bookmarks that follow edits; tabular figures in progress
  bars; ranges and sliders under the mouse exactly; hover line on limited numbers; pill outline fix (scroll bar
  line); check / switch edges; "View widgets".

## Wave 33 (2026-12)

- Ties wire to wire (reach back), comment rename in place, comments round directives, Inspector focus kept, graph
  bookmarks, Go to graph from code; scroll bar line, list motion, check / switch colours, thin progress bars.

## Wave 32 (2026-12)

- Replay1's gaps: quick open, commands, find in files, TODOs; the code editor's extras and line tools; status bar;
  Beside panel; session tabs; the graph's Code button. Widgets: no click-through, disabled state, scroll bar fixes,
  text undo, sliding selections, draggable enums. Node graph: multi-selection menu, comment boxes round nodes,
  colours on comments, legend placement, inline editing, ties turned the way their wires go, Tidy.
- Not yet: per-keyword node shapes; values edited in the Locals menu; ties' bars in the minimap.

## Wave 31 (2026-12)

- Menus over every panel (16 layers, modal base 8), submenu clip fix; node graph menus as ux menus, legend adds by kind,
  picked node in the Inspector (inspector_ux), zoomed-out tiers; ties: left drag from a wire, hints, several picked,
  align; tab menus (Edit and panels); debugger value tips; Style > Widgets gallery; plugins compiled on worker threads.
- Not yet: a find-in-files, a quick open, a command palette, autocomplete, bookmarks, the whitespace / indent guides
  (see the Replay1 gaps in the wave's notes).

## Wave 30 (2026-12)

- Edit panel: Code + Asset merged, documents as tabs beside the code's. Strings to translate (strings.csv, TR, Style >
  Language, editor/tools/strings.py; EN + ES). Number fields evaluate expressions. Stop / Step at a breakpoint.
  Minimap: see-through overlay in syntax colours; debugger links floating. Profiler notes "N.NN ms". C² on threads.
  Widgets: toasts, switch, radio, progress, spinner. Node graph: node menu, colours far out, flow dots, coloured
  minimap, legend line, side panel only when picked, revert from the changes.
- Not yet: the node graph's per-keyword nodes and Locals' values edited in place; F11 steps into C² functions, not into
  the engine's natives (space_wrap, rp_num are C: stepped over).

## Replay's details: parity (studied in its code, 2026-12)

What it does is the guideline until it's ported: its behaviour came out of many UX / QA passes, and most of it lives in
its code, not its docs (editor/tgizmo.h, editor/render.h, plugins/nodegraph/*.lua). How things look: ours (DESIGN §51).

The 3D gizmo (Replay: editor/tgizmo.h)
- [x] Dragged by rays through the camera's picture (the same math as picking): a move follows the mouse exactly under
      perspective (gizmo3d.c: the nearest point of the axis to each ray, where the ray meets a plane)
- [x] Its size constant on screen (points a metre where it is), smaller only where it would reach the camera; an axis
      seen end-on drawn shorter and not grabbed (under 15% of its length)
- [x] World / Local: the axes it moves and turns along (the world's, or the node's own); scale always its own
- [x] Move in a plane: the XY / XZ / YZ squares between two axes (the colour of the axis they face); the middle box:
      free, in the plane facing the camera
- [x] Rotate: the outer ring (orange, a true circle on screen) turns about the line to the camera; the three rings
      drawn as their near semicircles only (the one dragged whole), round on screen at any angle; turned by Rodrigues
      about the axis, then back to rx ry rz (Ry Rx Rz), the nearer of the two equivalent sets (no flips), gimbal lock
      folded into ry
- [x] Scale: a box on each axis and a bigger white middle box (all of it, evenly: s); dragged along each axis exactly
      (the grabbed point stays under the mouse)
- [x] Snap: a button (a click: the next step, past the biggest: off), Ctrl flips it, the wheel over it picks the step:
      3D 0.1 / 0.25 / 0.5 / 1 m, 2D 2 / 8 / 16 / 32, 5 / 15 / 30 / 45 degrees, x0.05 / 0.1 / 0.25 / 0.5 (the 2D gizmo too)
- [x] The ground grid (y = 0) under each camera3d, stopped: 1 m, every 5th brighter, fading out by 12 m, the x axis red
      and z blue, depth tested in the picture; Grid: on / off
- [x] A 2D grid at the snap step (doubled until 8 points apart, fine lines fading in)
- [x] Several selected (the tree's Ctrl / Shift+click, Ctrl+click in the view): they move, turn and scale together;
      Center (round their middle, the gizmo there) or Pivot (each round itself); one undo step a drag
- [x] A 2D gizmo for 2D nodes (transform): the same, from the front (no z arrow, no x / y rings)
- [x] Its buttons in the view (bottom left: Move Rotate Scale, World / Local, Snap and its step, Grid, Pivot / Center),
      with tooltips; W / E / R, Space the next mode; End: the selection dropped onto what's under it (else y = 0)
- [x] The selected 3D nodes outlined (yellow, 2 px: their meshes' silhouette edges); picking exact (their triangles,
      or a bounds3d box / sphere: { w, h, d } / { r }, x, y, z)

The node graph (Replay: plugins/nodegraph: draw.lua, input.lua, view.lua, edits.lua, ties.lua, diff.lua)
- [x] Wires as Blender's: a dark outline round a coloured core (its variable's type: real, whole, bool, text, pointer; the same at
      both ends, so nothing to blend); hovering a pin lights its wires and the pins at their other ends, the rest dim
- [x] Nodes: a shadow, the selected / hovered one's outline behind it, a syntax error's node haloed red (pulsing), far
      out plain boxes (no text, pins or shadow)
- [x] Edit in place: double-click an expression (only kept if the file still parses), a title that declares names:
      rename them, every use following (refused if a name would capture another)
- [x] Rewire: drag from an input to an output (or back), snapped within 22 px; Alt+click a pin or wire: disconnect
      (its reads become 0 / false / "" / NULL / (T){ 0 } by type; a write stays)
- [x] Collapse to function (C's: one value back); a function's parameters added, removed, its calls following
- [x] A void function given a type to return; struct fields added, removed, retyped (retyped: its code typed on the node)
- [x] What's cut from the flow (Alt+click, a delete) floats where it was on screen
- [x] Delete as UE: only it goes; the statements after it, an if's or a loop's bodies, the expressions feeding it float
- [x] Menus: popups with submenus (hovering opens them), colour swatches, the Add menu with a fuzzy search box over
      every submenu ("math e": Math expression); a menu taller than the view scrolls
- [x] Find (Ctrl+F): a box top-right, fuzzy over titles, code and pin names, the best shown at once (the camera
      glides there, the text follows); up / down, F3 / Shift+F3 next / previous
- [x] Keys: arrows move the selection on the grid (its corner snaps first); Ctrl+A all (again: none), Ctrl+D none;
      nothing selected, the keys scroll the camera (eased, adding up); double-click the background: all of it; never
      scrolled out of sight (the wheel zooms, as ours always did)
- [x] Folding (Blender's): a node into its header (its pins on its edges, the wires kept), a function into its header
      (its frame shrinks), a comment box into its headline; kept with the workspace (nodes and functions: done; comments, the workspace: to do)
- [x] Pinned references: RMB on a variable, "Pin references of x": every node declaring, writing, reading it outlined
      with a crosshair across the view, a colour each; kept across edits
- [x] Go to definition / Go back (Alt+Left) from a node, the camera gliding there
- [x] The running world on the graph: the lines that ran (how many times), the locals' values on pins, the flow wires that
      ran (orange), beads sliding along them
- [x] An expression node's value on the graph (pure functions only), the beads backwards when rewinding (no beads backwards)
- [x] "N errors / N warnings" top-left: a click glides to the next one; refusals in red top-left, warnings on the
      bottom line (their variable's references pinned 10 s)
- [x] Comment boxes resized from any edge or corner (resize cursors); moved, the nodes inside them with them; their titles big and bold
- [x] Comments' headlines edited in place (Shift+Enter: a new line)
- [x] Text and graph linked: turning a tab picks the innermost node at the caret, and back
- [ ] Text and graph as one, side by side; rebuilt at once when the graph made the change, else when typing pauses (0.2 s); a tab not shown
      isn't built
- [x] Inline widgets on nodes (the samples in next/ui): sliders, dropdowns, checkboxes, vectors, pins shaped by type (numbers dragged or typed, true / false clicked, text typed, where they're written)

The editor's feel (to study next in Replay's code: editor/bar.h, side.h, columns.h, overlay.h, menus.h, ui.h)
- [ ] Tabs, spacing and padding as tight as Replay's (Lite's); floating context menus and submenus anywhere; tabs with
      a second icon (DESIGN §51: our own UI stack)
- [x] The inspector: fields changed since the last save marked (a bar beside them), each with its own revert (an arrow
      icon); vectors as x / y / z fields with their axis colour (the samples in next/ui): editor/ux (DESIGN §52)
- [x] Each widget's time alive and its dt (its own animations)
- [ ] Each widget's own undo / redo of its values (its history, not only its saved value)
- [x] The Scene tree on our UI stack: a filter box, Windows' lines, an inline rename, its menu (DESIGN §52)
- [ ] The tree as Replay's still (several selected: done): (a drag reordering among siblings: done) a node
      hovered outlined in the game, tooltips after the mouse rests, /assets' previews as thumbnails
- [x] The asset browser on our UI stack: its bar, New's submenus, search, size slider, menus, inline rename (DESIGN §52)
- [x] UI text as readable as CUI's: its sizes, snapped to pixels, the UI fonts' gamma (DESIGN §52)
- [x] The Log and the Console on our UI stack: levels, search, follow, copy, selection; a file:line opens in Code;
      the console's history (DESIGN §52)
- [x] Long paths and names cut in their middle (the file's name shown), the hex of a colour whole
- [x] Text as CUI's: sizes in ems, glyphs placed to a third of a pixel, kerning, CUI's gamma (DESIGN §52)
- [x] The Code panel on our UI stack: tabs with second icons, its bar, the editor (ux_code: CUI's keys, find, go
      to line, colours, marks, breakpoints in the gutter, its menu) (DESIGN §52)
- [x] ux_code: several carets (Ctrl+D: the next of what's chosen; Alt+click: one more); typing, deleting, moving, Enter,
      Tab and paste at each, one undo step; Ctrl+C copies them all; Esc or a click: one again (DESIGN §54)
- [x] Views composited opaque (CUI's image shader multiplied their premultiplied edges twice: thin text) (DESIGN §52)
- [x] The Asset panel's tabs on our UI stack; plugins may draw their tab with ux (tab_ux, PLUGINS.md); sfxr moved
- [x] particles, flock, pictures, models on ux (ux_canvas, ux_check, ux_enum_in, ux_prop_num; ed_image_*, ed_model_image)
- [x] soundgraph, bullets, options on ux (ux_segmented, ux_item, ux_separator, ux_mods)
- [x] nodegraph on ux (ux_paragraph)
- [x] atlas, levels, tilemap, spriteanim on ux (ux_edit_begin / ux_edit_inline / ux_editing given to plugins)
- [x] localization on ux (ux_table: a header with columns dragged wider, rows scrolled; the arrows move the row,
      typing in a field one undo step); hexedit on ux (its own hex view: click, drag, Shift, arrows, pages, the bar)
- [x] markdown on ux (ux_markdown: headings, paragraphs with bold / emphasis / code / links, lists, quotes, code
      blocks wrapped, rules, tables; only what's in view drawn; test: ux markdown); dialog on ux (its text in ux_code,
      errors marked; its chart laid out in columns, a band a scene; Play with ux_markdown). Every plugin's tab is on
      ux now
- [x] The bar on top on ux (the shell): its menus (World, Edit, Play, View, Plugins with a submenu a plugin, Help),
      undo / redo / save, play / step / stop and the time, the renderer's name; drawn over CUI's frame in a ui2d of
      its own; the mouse its over the bar, while a menu is open, and from a press on it until let go. Plugins' menu
      hook is menu_ux(ux *x) now
- [x] Windows over everything on ux (ux_window_begin / button / footer / end: modal, a title and an x, Esc, the footer's
      buttons from the right): the unsaved-changes question and the Style screen (its presets a menu over Preset)
- [x] The docks on ux (editor/ux/ux_dock): the layout tree in CUI's text, splitters dragged, tab strips (a tab dragged
      onto a leaf's middle or strip: a tab there; onto an edge: that side split), closed tabs keeping their place.
      Every panel draws into the shell's ui2d in its leaf (a transform, a clip; each ux its own ids: ux_set_seed); the
      viewport's picture is the game's target as a ui2d image, its strips (timeline, editor camera, gizmo) on ux.
      CUI draws only its background now, and keeps the theme, the keys asked of it and the fonts' look
- [x] Keys from ux: F2, Delete, F, Space, Home, F10, F11, Ctrl+O, the Assets panel's (Enter, F2, Delete, Backspace,
      Alt+Left) read from our ux (ux_key, ux_mods), none from CUI; typed text always on (SDL_StartTextInput)
- [x] The mouse's look (ux_mouse_look): the hand over links (ux_link, markdown's), the caret over text fields, the
      arrows over splitters, the move one while a tab is dragged
- [x] Menus like Replay's: they fade in and slide a little (no first frame drawn unmeasured: no flicker), a scroll bar
      and the wheel when taller than the window, typing filters their items (shown on top; Backspace, Esc clears it,
      Esc again closes), Up / Down / Enter pick an item; a click outside closes them (and isn't the panel's under it)
- [x] Windows (modals) fade in, rising a little
- [x] Hyperlinks: ux_link, a button seen as words (the accent, underlined while hovered, the hand)
- [x] Docks: tabs reordered in their strip (a line where it'd go), dropped into another strip at a place; markers
      while a tab is dragged (a compass on the leaf under the mouse: its middle, its four sides; four at the layout's
      edges: the whole width or height), the place lit before it's let go
- [x] Text files no plugin takes (.txt, .ini, .lua, .json, .md, .csv, .glsl..., or anything that looks like text)
      open in the Code panel (C and its kin coloured as C, JSON as JSON, the rest plain)
- [x] games/ renamed with a capital letter (Asteroids, Hop, LCD, Pong, Viewer...), every path to them too
- [x] CUI out: the theme ours (editor/style: CUI's colours and accents as tables, read and written as [theme]), the
      window cleared and drawn by our shell alone, CUI's renderer pass gone, cui.dll / cui.lib dropped from the build;
      icons as UX_ICON_* (editor/ux/ux_icons.h: plugins get them too) (DESIGN §53)
- [x] The dock's layout kept between sessions: View > Save layout writes replay.ini's [layout] (the panels hidden too),
      read when the editor starts (DESIGN §53)
- [x] Docks: the place a dragged tab would take eases from where it was to where it is now; the active tab's line
      moves with its strip (a window resized, a splitter dragged: no wobble)
- [x] Submenus shown again (the Plugins menu's): beside the menu, out of its clip (DESIGN §54)
- [x] Menus' filters fuzzy (the letters in order, any case): submenus' items among the root's while filtering
      ("particles > Show particles's folder"); the keys go to an open menu alone, never to a field under it
- [x] Scroll bars dragged (their thumb; a click on the track brings it there), wider while hovered: scroll areas, menus,
      the code editor (ux_vbar)
- [x] The caret's cursor over the code editor's text (the arrow over its gutter: breakpoints)
- [x] A colour picker: a colour's swatch opens it (saturation and value, the hue, the alpha, the old colour (a click:
      back to it) and the new; Esc or a click outside closes it); every ux_prop_color has it, plugins' too
- [x] The Scene's multi-selection: Ctrl+click (one more or less), Shift+click (the rows between); Delete, Duplicate and
      a drag act on all of them, one undo step
- [x] The Scene: a click on a folder opens or closes it; open folders' icon the open one; a new world: its top open
- [x] The Scene's profiler: a bar behind each row (its share of a tick, 1/60 s), folders adding up what's inside them
- [x] A file clicked once in Assets opens (its tab in front); Play brings the Viewport to the front
- [x] The timeline's back: 0 s, paused; again there: plays from it. Step: started and paused first if it isn't
- [x] Off icons fainter (the bar's, the menus'); a tab's dot and x no longer flicker while hovered
- [x] The Asset panel's tabs with the Code panel's padding; a new world: the speed x1 again, one selected, no filter
- [x] The dock's keys (Ctrl+Tab, Ctrl+W): over a panel, its next tab in front (Ctrl+Shift+Tab: the one before), its tab closed; Ctrl+Shift+T: the last closed, open again
- [x] The Inspector's untyped values grouped: lists of 2..4 numbers a vector row (a colour's: the picker), of 9 / 12 / 16
      a matrix's rows, of words one field (a comma between); x y z w, w h, width height, r g b a side by side (DESIGN §56)
- [x] Menus: the filter row always shown ("Type to filter"); the best match picked by Enter (at the start, then a
      word's start, then inside, then scattered); a menu not drawn lately closes; the newest open one takes the keys;
      letters taken from the keys when the window takes no text
- [x] The Scene: a rename of several selected renames them all (name, name2...); a double click on a system opens its
      code, on anything else brings the viewport forward (3D: framed); replay with no world: the content browser first
- [x] A modal window (Style, unsaved changes) takes the mouse and the wheel from the panels under it
- [x] The debugger's commands as links beside "Stopped at line N" (Continue F5, Over F10, Into F11, Out Shift F11), its
      locals in a menu (Locals) instead of lines over the code; the code editor's minimap (click or drag: the view there)
- [ ] The debugger: a variable's value hovered (and changed), the scope's others with it; the console as a debugger's
      while stopped (locals typed, x.print()); locals as values (strings, nodes' print: C²'s C2_local_text); F11 into C²
      functions (natives: over) (done: values hovered, listed, changed, the console; to do: F11 into C²)
- [x] A breakpoint hit: the tab where it was set in front (Code at its file:line, or the graph at its node)
- [x] One editing panel: Code's files as the Asset panel's tabs (renamed <> Edit), with plugins' documents
- [ ] The node graph: keyword nodes for C and C², colours kept zoomed out, flow on wires, right click (a node's menu,
      new nodes on empty space), properties and values edited in nodes, coloured comments, a sharp coloured minimap,
      a one-line legend in place of the side panel, diff off and the history's reverts working
- [x] The Style screen: sliders, Animations a checkbox (its length a slider), accents a menu (a swatch, its name, its
      hex); gaps from -4; rows' height (x the text) and least height, the top bar's height (DESIGN §56)
- [x] A breakpoint set in a graph: hit, the graph's tab in front at its node (glided to, picked)
- [ ] The editor's strings from a .csv loaded at start (ID, comment, EN, ES...): translations and fixes by hand
- [x] Help > Send feedback (the project's new-issue page in the browser, written: editor/feedback.c)
- [ ] The widgets ux still lacks: toasts, disabled everywhere,
      keyboard navigation in panels (docs/IDEAS.md: made when needed)
- [x] Help > Test UI: every widget and its states in one window, for people (docs/IDEAS.md)
- [ ] Go through Replay's editor/*.h for the rest of these details, item by item, and list them here

## Not ported: Lua-only, or done another way

- Lua code leaves, the Lua sandbox, `ecs.system` in scripts: systems are C² files
- Hurdy and Teal (`.hurdy`, `.tl` leaves, Teal's checker): C² is typed already
- Script worlds (`scene1.lua`, `pong.lua`) and overrides on top of them: worlds are folders
- Lite (the text editor and its tabs, draw commands, menus, fonts): CUI's widgets and code editor instead
- The Lua runtime's msgpack, `teal.lua`: in C when the network comes (`ed25519.lua`: Monocypher's, for review)
