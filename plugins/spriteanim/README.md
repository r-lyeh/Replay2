# Sprite animator

*plugins/spriteanim*, in the Plugins menu under **Graphics**.

The sprite animator (Replay's plugins/spriteanim): .anim files, a spritesheet's animations frame by
frame (JSON5, Replay's version 2):
    { version: 2, sheet: "slime.png", anims: [ { name: "idle", frames: [
        { rect: [0, 0, 32, 32], pivot: [16, 29], pause: 160, hits: [[5, 14, 27, 30]], jump: 1, events: ['sound("x")'] } ] } ] }
rect: x0, y0, x1, y1 in the sheet; pivot: the anchor, from the rect's top left; pause: ms; jump: where it goes after
the frame ("" the next frame, after the last it ends; 1 the first: a loop; "idle 2" another animation's frame);
events: sent as the frame shows; hits: up to 10 hitboxes, from the rect's top left.
In a game: a node's anim: { file: "/assets/x.anim", play: "idle" } (docs/SYSTEMS.md; games/Slime).
Left: the animations (+, rename, delete) and the frames of the one picked. Middle: the sheet (the wheel zooms,
the middle button pans); Frames tool: drag on nothing a new frame, drag the one picked to move it, its corner to
size it, right-click: its anchor there; Hitboxes tool: drag a new hitbox on the frame picked. Right: the preview
(Space: play / pause) at its anchor, and the frame's fields. Ctrl+Z / Ctrl+Y, Ctrl+S.

Opens: .anim.

Templates (Plugins > Graphics > Sprite animator > New, New from...; Assets > New): `slime.anim`, `sprite.anim`.

Beside them, copied with a new file when it isn't there yet: `LICENSE-slime.txt`, `slime.png`.

Its code: `plugin.c2` (C², compiled when it's first needed; saved, it compiles again: Plugins > its menu > Source, Reload). docs/PLUGINS.md says how plugins work.
