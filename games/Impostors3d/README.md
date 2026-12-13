# Impostors3d

Replay's `games/impostors3d.lua` as a Replay² world: fly over a forest of every kind of tree, the far ones drawn as
impostors. A node's `impostor` component (`{ from: 25, axes: "xy", views: 16, cell: 128, debug: false }`): past 25 m
its mesh is a quad facing the camera, its picture taken once from the view nearest the camera's direction
(editor/engine/draw3d.c; "xy": views round it and over it, as a fly camera looks down on them too).

The trees: every built-in plant (`tree`, `pine`, `bush`, four of each: `"pine:2"`), placed by staggered concentric
intersection (Casey Muratori, caseymuratori.com/blog_0012, The Witness's ground cover). A clearing in the middle,
kgirls walking and idling in it (their pictures: the rest pose).

- Fly: W / S forward / back, A / D sideways, E / Q up / down, the arrows or a drag (left button) to look, SHIFT
  faster, R back to the start, I: Y inverted or not.
- + / - (or Page Up / Page Down): a bigger / smaller forest (8 sizes). SPACE: which ones are impostors, in turn:
  none, far (past 25 m), all. T: tint them (red: which ones are pictures), V: the views (4, 8, 16, 32).

Models: games/Kgirls3d's kgirl (assets/kgirl/kgirls01.license).
