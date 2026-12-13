# Fire3d

Replay's `games/fire3d.lua` as a Replay² world: particles in 3D, campfires round a clearing at night. Each fire is a
node with `particles3d: { value: "fire.pfx", scale: 0.014 }` (the particles plugin's effects, editor/engine/particles.c:
the effect's px as m times scale): quads facing the camera, flames added (blend "add"), smoke over them, sparks; logs
under them (cylinders). A torch circles the clearing: a moving emitter, its flames left behind as it goes.

Keys: Space: another fire somewhere, left / right: turn round the clearing, up / down: nearer / further.
