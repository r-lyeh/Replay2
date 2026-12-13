# Progress: Replay → Replay² (59% = 144/246)

What Replay (github.com/r-lyeh/replay, `docs/FEATURES.md`) has, and whether Replay² has it yet.
`- [x]` ported (or done another way, said after it), `- [ ]` to do. Replay's Lua-only parts are listed apart,
at the end: they have no place in a C / C² engine, or something else took their place.

## World model and files

- [x] A tree of nodes by paths; components as data on a node (`world.c`)
- [x] Folder worlds: a node a folder, a component a `<name>.json5` file (JSON5, not Lua); safe names
- [x] Saving writes only what changed; reading is all or nothing (`file: error`)
- [x] The layout: `/config`, `/assets`, `/data`, `/classes`, `/objects`, `/systems`
- [x] The run order: `systems/order.json5`
- [ ] Path patterns in queries: `/a/*`, `/a/**`, `*` and `?` in a segment
- [ ] `/classes/<name>`: a component's defaults filled in when spawned
- [ ] `/entities`: what's spawned while playing, never saved; `/tmp`: never saved, never in a snapshot
- [ ] Save / load / diff / patch of any subtree, mounted anywhere
- [ ] Pull: a folder edited on disk applied to the live world (files changed outside the editor)
- [ ] Typed fields of a component's own (meta): ranges, enums, drop-downs in the inspector
- [ ] Classes in the inspector: described members, editing a class upgrades its nodes
- [ ] `/saves`: savegames on disk

## Systems and code

- [x] Systems in C² (`systems/<name>/system.c2`), compiled again when saved, running on
- [x] A compile error keeps the old code; a crash stops that system only, with the line
- [x] Sandboxed: the engine's API only (`rp_*`), no files or sockets
- [x] A world's `lib/` of shared C² code
- [x] Per-node systems (`requires`) and key handlers (`on_key`)
- [x] Nodes made and removed while playing (`rp_spawn`, `rp_remove`)
- [x] Events (a system tells others something happened: `rp_emit`, `on_event`)
- [x] Input actions (named actions bound to keys and pads: `config/actions.json5`, `rp_action`, `rp_pressed`, `rp_axis`)
- [x] Savegames (`rp_save`, `rp_load`, `rp_saved`: a subtree in a slot, in the player's folder)
- [ ] Rebinding actions per machine (`w:bind`, saves/bindings.sav)
- [x] Gamepads (as keys: `"pad a"`, the d-pad and the left stick as `"pad left"`...; pad n is player n)
- [ ] The mouse and analog sticks' in-between values in games
- [x] Collision helpers (`editor/engine/c2/collide.c2`: overlaps, sweeps, rays, reflect, slide, nodes' shapes)
- [ ] A spatial grid (`collide.grid`)
- [ ] Pathfinding (`path.lua`)
- [ ] Boids (`flock.lua`)
- [x] Tile maps in games: read and changed by systems (`rp_tile`, `rp_set_tile`), solid layers (`rp_map_solid`, `rp_map_move`)
- [ ] A tile map's areas and paths (`tmap.area`, `tmap.spline`), decals layers
- [x] Sprite animation (`anim` component: atlas frames at a rate, looping or once)
- [ ] Sandbox budgets (time, memory)
- [ ] C² kernels (`runtime/kernels`)

## Time

- [x] Play in the editor, Stop puts the world back
- [x] Fixed ticks; Pause, Step (one tick), speed (x0.25 to x4)
- [x] The timeline: snapshots, seeking, scrubbing, rewinding
- [x] Replays (record, play back, the same hash)
- [x] Headless runs (`--headless`, `--ticks`, `--record`, `--replay`)
- [ ] REC: a video of a session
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
- [ ] Project picker; New project (from a template); a renamed exe is that game
- [x] The tree's menu: new node, duplicate, rename (F2), delete (Del); drag a node onto another to move it
- [x] Tree filter; how many components a node holds (the note at its right)
- [x] Error overlay in the game view (systems that don't compile or crashed)
- [x] Play checks that the code compiles first
- [ ] Play uses unsaved code
- [x] A poor man's profiler in the tree (time per system: its average, and its peak when far above)
- [ ] Tests from the editor (they're `--test` only)
- [ ] ESC menu and Shift+F1 in games
- [x] Export (`--export dir`: the game on its own; a renamed executable plays the world beside it)
- [x] `--help`; a model's file opens the model viewer (`replay2 ship.glb`)
- [x] No console window on Windows (release builds; started from a console, it prints there)
- [ ] Retina / HiDPI checked on macOS
- [ ] Toolbar volume
- [x] Markdown viewer (docs inside the editor: `plugins/markdown`, its menu opens docs/*.md); Help pages, the tutorial to do

## Code editing

- [x] The Code panel: a system's file, syntax colours, Ctrl+S compiles, errors marked on their line
- [x] Find (Ctrl+F), go to line (Ctrl+G)
- [x] Ctrl+M: the matching bracket or quote; Ctrl+D and Alt+click: more carets
- [x] Several files open, tabs; any text file of the world (Open: its systems, lib/, data, config, docs)
- [x] Go to definition (F12, Ctrl+click: this file, the open ones, the world's systems and lib/, replay.h read only)
- [ ] Doc tooltips on calls
- [x] Breakpoints, debugging in the text (they follow their statement as the file changes, and are kept between sessions)
- [ ] The node graph (Replay's `plugins/nodegraph`: the code as a graph, both ways; reading, editing, annotations (//@node, //@frame, //@comment, //@tie), ties, breakpoints (C²'s debugger), diffs, expression nodes (//@expr), type annotations (///@param, ///@return): plugins/nodegraph, editor/engine/codegraph.c)
- [ ] Gizmos in the game view: 2D (move, turn, scale handles) and 3D (move, turn, scale arrows and rings; today only a selected 3D node's axes)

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
- [ ] `tris`: thick lines and arcs
- [x] TrueType text (`font` component: a .ttf of the world's at a size; stb_truetype, Latin-1)
- [ ] Texture formats besides PNG in games (JPEG, BMP, WEBP, QOI...: the browser shows them, the engine doesn't)
- [x] Tile maps drawn (`tilemap` component: layers, z, auto-tiles)
- [ ] Tile maps: decal layers
- [ ] Sprite animator (an editor for `anim`)

## 3D

- [x] Meshes: built-in shapes, OBJ files; `transform3d`, `camera3d`
- [x] On SDL_GPU; a CPU renderer for tests
- [x] Shadows (a sun)
- [x] 3D views inside the 2D scene; picking; the model viewer (`games/Viewer`)
- [x] glTF models (.glb, .gltf: cgltf; vertex colours, base colour picture)
- [x] glTF skins, morph targets and animations; FBX (ufbx: skins, blend shapes, animation stacks); animlists (sub-clips)
- [ ] MagicaVoxel (.vox)
- [x] GPU instancing (the copies of a mesh that share an image: one draw; games/Field3d)
- [x] Skinning, blend shapes (`animator`: a clip at t, a second blended over it, blend shapes by name; posed on the CPU)
- [x] The skeleton drawn in the viewer (B: `rp_joint`, x-ray debug lines); playback keys (pause, a frame, speed); clips listed in the inspector
- [ ] GPU skinning (many characters); events at a clip's times
- [x] Debug lines (`rp_debug_line`, `rp_debug_line2d`); frustum culling
- [ ] Billboards
- [ ] Levels of detail; impostors
- [ ] Landscapes (terrain), foliage
- [ ] Particles in 3D
- [x] Materials (3D: a world's GLSL)
- [ ] Replay's material editor

## Sound

- [x] sfxr sounds (`.sfx`, the same as Replay's to float precision), `.wav`
- [x] Playing from systems (`rp_sound`, `rp_sound_ex`: volume, pan, pitch), 16 voices
- [ ] `.ogg`, `.mp3`, `.flac`; music streams; buses and volumes
- [ ] `.wav` via drwav (as it handles adpcm codecs gracefully)
- [x] Sound graph (`soundgraph.lua` and its editor: editor/engine/soundgraph.c, plugins/soundgraph)

## Assets

- [x] Content browser: tiles with previews, list view, folders, search, rename, duplicate, delete to `.trash/`
- [x] Thumbnails: pictures, meshes, sounds, particle effects
- [x] Hot reload: pictures, atlases, meshes, effects, sounds when their file changes
- [x] Fast startup: systems and plugins compiled when needed (Play, a file opened, idle)
- [ ] Systems compiled in parallel (C² 1.0.3: built in, `--threads N`; one at a time by default until C² keeps a
  crash's call stack for code compiled on another thread)
- [ ] Audio thumbnails should have a ▶️/⏸️ play/resume button
- [ ] Assets read off the main thread
- [ ] An atlas's frames as tiles (drag one frame)

## Plugins

- [x] The plugin host: `plugins/<name>/plugin.c2`, compiled again when changed, crashes contained, templates
- [x] Plugins' own menu items (`menu()`), `ed_open()`
- [x] Particle editor (`plugins/particles`)
- [x] sfxr editor (`plugins/sfxr`)
- [x] Texture viewer (`texviewer`: `plugins/pictures`)
- [x] Atlas packer, cut atlases (`atlaspacker`: `plugins/atlas`)
- [x] Tilemap editor (`tilemap`: Paint, Rect, Fill, Erase, Pick, layers, auto-tiles, its own undo)
- [ ] Tilemap editor: areas, splines, decal layers, Tiled's .tmx, the Path finder
- [x] Sprite animator (`spriteanim`: `.anim` v2, frames, anchors, pauses, jumps, events, hitboxes, the preview; Aseprite import to do)
- [x] Bullet patterns editor (`bullets`: editor/engine/bullets.c, Replay's stages to the bit; a game component and Starfall to do)
- [x] Dialog editor (`dialog`: the text, its chart, Play talks it through; the chart's own box positions and ties to do)
- [x] Localization (`localization`: `.loc` CSV, the table, missing and long texts, keys, plurals, languages; .po import / export to do)
- [x] Options menu (`options`: editor/engine/options.c, Replay's runtime/options.lua plus pages, drawn with ui2d; games showing it to do)
- [x] Dungeon generator (`dungeon`), terrain generator (`terrain`): `plugins/levels`, Replay's maps cell for cell
- [ ] Landscape (`landscape`), foliage (`foliage`)
- [x] Flock / boids editor (`flock`: editor/engine/flock.c, Replay's boids to the bit; a game component to do)
- [x] Hex editor (`hexedit`)
- [x] Markdown viewer (`markdown`)
- [x] Model viewer plugin (`modelview`: `plugins/models`: orbit, zoom, edges, bones, clips, playback; thumbnails and a benchmark to do)
- [ ] Materials (`materials`)
- [x] Sound graph (`soundgraph`: editor/engine/soundgraph.c, all 22 kinds, Replay's samples to the bit on every OS (editor/engine/rmath.c); its graph drawn by ui2d_graph; games playing a .soundgraph by name to do)
- [x] Node graph (`nodegraph`, its first level: C and C² read as a graph, from the Code panel's Graph button; editing through it, ties, breakpoints to do)
- [ ] Review: authors, proposals, reviews (`review`)
- [ ] Content tools (`content`), game view tab (`gameview`)
- [ ] VCS

## Network

- [ ] UDP transport (the UUDP / WDP protocol, being designed)
- [ ] Online play: host and join, seats, the lobby, a LAN lobby
- [ ] Through home routers: an introducer, hole punching, relays, port prediction, UPnP
- [ ] Ports by name; peer IDs (Ed25519)
- [ ] Replication: replicas, peers by tags, prediction per node, interpolation, lag compensation
- [ ] A binary, field-level network; sending less
- [ ] Watching a session; admin nodes online

## Demos

- [x] Pong
- [x] Asteroids
- [x] LCD (Parcels)
- [x] Particles, Shapes3d, Coins3d, Viewer
- [ ] pong for two (online)
- [ ] scene (the layout's demo: shots as entities)
- [x] Snake (events, a saved best score, an animated sprite, TrueType text)
- [x] Island (a tile map)
- [x] Hop (a platformer: tile map, sounds, actions, a pad)
- [ ] Hop's options menu (needs the options plugin)
- [ ] orbitbreak
- [ ] starfall (bullet patterns, a boss)
- [ ] arkanoid
- [ ] fairy / fairyland (dialog)
- [ ] deepisle (dungeon and terrain generators)
- [ ] blocks, mochi, flocking, tutorial
- [x] Kgirls3d (an FBX character, FWK v1's controller)
- [ ] 3D: fire3d, spin3d, meadow3d, landscape3d, lod3d, impostors3d

## Replay's details: parity (studied in its code, 2026-12)

What it does is the guideline until it's ported: its behaviour came out of many UX / QA passes, and most of it lives in
its code, not its docs (editor/tgizmo.h, editor/render.h, plugins/nodegraph/*.lua). How things look: ours (DESIGN §51).

The 3D gizmo (Replay: editor/tgizmo.h)
- [ ] Dragged by rays through the camera's picture (the same math as picking): a move follows the mouse exactly under
      perspective (ours: screen-projected deltas)
- [ ] Its size constant on screen (points a metre where it is), smaller only where it would reach the camera; an axis
      seen end-on drawn shorter and not grabbed (under 15% of its length)
- [ ] World / Local: the axes it moves and turns along (the world's, or the node's own); scale always its own
- [ ] Move in a plane: the XY / XZ / YZ squares between two axes (the colour of the axis they face); the middle box:
      free, in the plane facing the camera
- [ ] Rotate: the outer ring (orange, a true circle on screen) turns about the line to the camera; the three rings
      drawn as their near semicircles only (the one dragged whole), round on screen at any angle (ours look squashed);
      turned by Rodrigues about the axis, then back to rx ry rz (Ry Rx Rz), the nearer of the two equivalent sets
      (no flips), gimbal lock folded into ry
- [ ] Scale: a box on each axis and a bigger white middle box (all of it, evenly); dragged along each axis exactly
- [ ] Snap: a button (a click: the next step, past the biggest: off), Ctrl flips it, the wheel over it picks the step:
      3D 0.1 / 0.25 / 0.5 / 1 m, 2D 2 / 8 / 16 / 32 px, 5 / 15 / 30 / 45 degrees, x0.05 / 0.1 / 0.25 / 0.5
- [ ] The ground grid (y = 0) under the camera3d: 1 m, every 5th brighter, fading out by 12 m, the x axis red and z
      blue; a 2D grid at the snap step (doubled until 8 points apart, fine lines fading in)
- [ ] Several selected: they move, turn and scale together; Center (round their middle) or Pivot (each round itself)
- [ ] A 2D gizmo for 2D nodes (transform): the same, from the front (no z arrow, no x / y rings)
- [ ] Its buttons in the view (bottom left: Move Rotate Scale, World / Local, Snap and its step, the grid, Pivot), with
      tooltips; Space the next mode (done); End: the selection dropped onto the ground
- [ ] The selected 3D node outlined (yellow); picking exact (its triangles, or a bounds3d box / sphere)

The node graph (Replay: plugins/nodegraph: draw.lua, input.lua, view.lua, edits.lua, ties.lua, diff.lua)
- [ ] Wires as Blender's: a dark outline round a coloured core, blending into the input's colour; hovering a pin lights
      its wires and the pins at their other ends, off the pins every wire under the mouse
- [ ] Nodes: a shadow, the selected / hovered one's outline behind it, a syntax error's node haloed red (pulsing), far
      out plain boxes (no text, pins or shadow)
- [ ] Edit in place: double-click an expression (only kept if the file still parses), a title that declares names:
      rename them, every use following (refused if a name would capture another)
- [ ] Rewire: drag from an input to an output (or back); Alt+click a pin or wire: disconnect (its reads become nil /
      NULL); Delete as UE: what it's wired to disconnected first, the statements after it float
- [ ] Menus: popups with submenus (hovering opens them), colour swatches, the Add menu with a fuzzy search box over
      every submenu ("math e": Math expression); a menu taller than the view scrolls
- [ ] Find (Ctrl+F): a box top-right, fuzzy over titles, code and pin names, the best shown at once (the camera
      glides there, the text follows); up / down, F3 / Shift+F3 next / previous
- [ ] Keys: arrows move the selection on the grid (its corner snaps first); Ctrl+A all (again: none), Ctrl+D none;
      nothing selected, the keys scroll the camera (eased, adding up); wheel scrolls, Shift+wheel sideways, Ctrl+wheel
      zooms; double-click the background: all of it; never scrolled out of sight
- [ ] Folding (Blender's): a node into its header (its pins on its edges, the wires kept), a function into its header
      (its frame shrinks), a comment box into its headline; kept with the workspace
- [ ] Pinned references: RMB on a variable, "Pin references of x": every node declaring, writing, reading it outlined
      with a crosshair across the view, a colour each; kept across edits
- [ ] Go to definition / Go back (Alt+Left) from a node, the camera gliding there
- [ ] The running world on the graph: the lines that ran (how many times), the locals' values on pins, an expression
      node's value, the flow wires that ran (orange), beads sliding along them (backwards when rewinding)
- [ ] "N errors / N warnings" top-left: a click glides to the next one; refusals in red top-left, warnings on the
      bottom line (their variable's references pinned 10 s)
- [ ] Comment boxes resized from any edge or corner; headlines edited in place (Shift+Enter: a new line)
- [ ] Text and graph as one: a click in the text selects the innermost node there (an expression before its
      statement); rebuilt at once when the graph made the change, else when typing pauses (0.2 s); a tab not shown
      isn't built
- [ ] Inline widgets on nodes (the samples in next/ui): sliders, dropdowns, checkboxes, vectors, pins shaped by type

The editor's feel (to study next in Replay's code: editor/bar.h, side.h, columns.h, overlay.h, menus.h, ui.h)
- [ ] Tabs, spacing and padding as tight as Replay's (Lite's); floating context menus and submenus anywhere; tabs with
      a second icon (DESIGN §51: our own UI stack)
- [x] The inspector: fields changed since the last save marked (a bar beside them), each with its own revert (an arrow
      icon); vectors as x / y / z fields with their axis colour (the samples in next/ui): editor/ux (DESIGN §52)
- [x] Each widget's time alive and its dt (its own animations)
- [ ] Each widget's own undo / redo of its values (its history, not only its saved value)
- [x] The Scene tree on our UI stack: a filter box, Windows' lines, an inline rename, its menu (DESIGN §52)
- [ ] The tree as Replay's still: several selected (Ctrl+click, Shift+click), a drag reordering among siblings, a node
      hovered outlined in the game, tooltips after the mouse rests, /assets' previews as thumbnails
- [x] The asset browser on our UI stack: its bar, New's submenus, search, size slider, menus, inline rename (DESIGN §52)
- [x] UI text as readable as CUI's: its sizes, snapped to pixels, the UI fonts' gamma (DESIGN §52)
- [x] The Log and the Console on our UI stack: levels, search, follow, copy, selection; a file:line opens in Code;
      the console's history (DESIGN §52)
- [x] Long paths and names cut in their middle (the file's name shown), the hex of a colour whole
- [x] Text as CUI's: sizes in ems, glyphs placed to a third of a pixel, kerning, CUI's gamma (DESIGN §52)
- [x] The Code panel on our UI stack: tabs with second icons, its bar, the editor (ux_code: CUI's keys, find, go
      to line, colours, marks, breakpoints in the gutter, its menu) (DESIGN §52)
- [ ] ux_code: several carets (Ctrl+D again, Alt+click), as CUI's had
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
- [ ] The dock's keys (Ctrl+Tab, Ctrl+W)
- [ ] Help > Send feedback (docs/IDEAS.md); the widgets ux still lacks: a colour picker, toasts, disabled everywhere,
      keyboard navigation in panels (docs/IDEAS.md: made when needed)
- [ ] Help > Test UI: every widget and its states in one window, for people (docs/IDEAS.md)
- [ ] Go through Replay's editor/*.h for the rest of these details, item by item, and list them here

## Not ported: Lua-only, or done another way

- Lua code leaves, the Lua sandbox, `ecs.system` in scripts: systems are C² files
- Hurdy and Teal (`.hurdy`, `.tl` leaves, Teal's checker): C² is typed already
- Script worlds (`scene1.lua`, `pong.lua`) and overrides on top of them: worlds are folders
- Lite (the text editor and its tabs, draw commands, menus, fonts): CUI's widgets and code editor instead
- The Lua runtime's msgpack, `ed25519.lua`, `teal.lua`: in C when the network comes
