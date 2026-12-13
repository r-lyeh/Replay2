# viewer

Replay²'s model viewer: a mesh (an OBJ, glTF or FBX file, editor/engine/meshes.h) on a floor, lit by a sun with shadows, an orbit
camera round it. Its model is `assets/model.obj` (a trefoil knot, made by a script).

    replay2 --view ship.obj     this world, with ship.obj (centred, scaled to fit) in place of the knot
    replay2 games/Viewer        as it is

Arrows: turn round it. Q / E: nearer / farther. W: wireframe. Space: spin on / off. R: back to the start.
An animated model (a skin, blend shapes) plays its clips (systems/anim: its animator's t goes on). C: the next clip;
P: pause; , and .: a frame back and on; [ and ]: slower, faster; B: its bones.
The model's file is watched: saved again (from Blender, say), it's loaded again.
