# Model viewer

*plugins/models*, in the Plugins menu under **Graphics**.

The model viewer in the Asset panel (Replay's, and replay's own `replay ship.glb`): a 3D model (.obj,
.glb, .gltf, .fbx, .vox) lit, with its picture, turning slowly; an animated one plays its first clip as it opens.
Drag: turn it round (the spin stops); the wheel: nearer, farther; double-click: as it was. A clip from the list,
Play / Pause, its speed, the time (drag it: paused there); Edges (wireframe), Bones (its skeleton, over it).
Events (<model>@events.json5: a name sent to the game's on_event as the clip goes past it: a step, a hit): marks on
the time; a name and Add puts one where it is; on one, Remove takes it off.
It's drawn by the editor (ed_model: editor/engine/draw3d, the game's renderer), shown again when its file changes.

Opens: .obj, .glb, .gltf, .fbx, .vox (MagicaVoxel's).

Its code: `plugin.c2` (C², compiled when it's first needed; saved, it compiles again: Plugins > its menu > Source, Reload). docs/PLUGINS.md says how plugins work.
