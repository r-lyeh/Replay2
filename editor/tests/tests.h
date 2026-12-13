// tests.h: replay2 --test
#pragma once
#include "../engine/world.h"
#include "../render/rd.h"
#include "../engine/assets.h"

int    tests_world(const char *pong_dir);   // 0: passed
int    tests_code(const char *pong_dir);    // the systems: pong played, a crash contained, a reload (0: passed)
int    tests_time(const char *pong_dir);    // the timeline: seeking, branching, replays bit-exact (0: passed)
int    tests_games(const char *pong_dir);   // nodes made and removed; lcd and asteroids played, seeked, stopped
int    tests_gizmo3d(void);                  // the 3D gizmo's geometry and drags (gizmo3d.h; 0: passed)
int    tests_3d(const char *pong_dir);      // meshes, OBJ files; coins3d played back bit-exact, seeked (0: passed)
int    tests_plugins(const char *pong_dir);  // particle effects; every plugins/ plugin compiled; particles' documents
int    tests_tilemap(const char *pong);    // tile maps: edits, auto-tiles, the file, games/Island
int    tests_hop(const char *pong);        // games/Hop: input actions, pads, tile maps in games, collide.c2
int    tests_anim(const char *pong);       // skins, clips, blend shapes (glTF, FBX); games/Kgirls3d
int    tests_ui2d(void);                   // editor/ui2d: culling, clipping, interaction
int    tests_ux_md(void);                  // editor/ux: markdown (headings, lists, code, tables, links)
int    tests_ux_code(void);                // editor/ux/ux_code: the Code panel's editor (typing, indenting, undo, comments)
int    tests_ux(void);                     // editor/ux: numbers dragged and typed, text, revert, saved, folding, menus
int    tests_codegraph(const char *pong);
int    tests_breakpoints(const char *pong);   // C²'s debugger on a system: stop, step over, variables, continue, taken off   // editor/engine/codegraph: C² as a graph (flow, wires, layout; every source here)
int tests_threads(const char *pongdir);   // worlds played on two threads at once, a system that never ends stopped, the folder watcher
int tests_net(const char *pongdir);       // online: packets, two players on a pretend network and on real sockets
int    tests_ui2d_graph(void);             // editor/ui2d/ui2d_graph: a big graph culled; wiring, dragging, boxes, panning
void   tests_ui2d_scene(rd_backend *b, rd_target t, assets *pics);   // (drawn into t, 256 x 256)
int    tests_snake(const char *pong);      // games/Snake: events, savegames, sprite animation, TrueType text
bool   tests_file(const char *name, char *out, int cap);   // editor/tests/<name>: beside the executable, else here
int    tests_atlas(void);                   // atlases: packing, the sheet, a cut one's segments
int    tests_browser(void);                 // the asset browser's search; a drop's place in the game, 2D and 3D
// the report: tests_start("name") (a line "[    ] test: name"), tests_note (a line under it: a failed check),
// tests_end(ok, "33 checks") ("[ ok ]" or "[fail]" over it; -> 0 ok, 1 not), tests_summary ("100% passed: 15/15
// tests"; -> 0 all passed). tests_init(verbose): the log's info lines shown (else only warnings and errors)
void   tests_init(bool verbose);
void   tests_start(const char *name);
void   tests_note(const char *fmt, ...);
int    tests_end(bool ok, const char *fmt, ...);
int    tests_summary(void);
void   tests_done(void);                    // what the tests kept (pong's compiled systems)
world *tests_scene(void);                    // a small world built in code: the pixel test's (an image: /test.png)
world *tests_scene3d(void);                  // a 3D scene: a camera3d (shadows), solid, wire and textured meshes
world *tests_scene_culled(void);             // tests_scene3d and a cube behind the camera (culled)
world *tests_scene_debug(void);              // tests_scene3d with debug lines, 3D and 2D
world *tests_scene_material3d(void);         // tests_scene3d: a 3D material (editor/tests/stripes3d.frag), added and multiplied meshes
world *tests_scene_anim(void);             // animated meshes posed: kgirls01 (FBX) running, arm.glb bent, blob.glb's blend shapes
world *tests_scene_billboard(void);        // pictures that face the camera: upright, tinted, a .anim's frame flipped, one that glows
world *tests_scene_many(void);               // 400 cubes on the floor of tests_scene3d (instancing)
