# Lod3d

Replay's `games/lod3d.lua` as a Replay² world: levels of detail, a crowd far into the distance. `/config`'s `lod`
(`{ distances: [6, 14, 28], cull: 60, debug: true }`): past 6, 14 and 28 m a node's mesh is a simpler copy of itself
(made for it, editor/engine/draw3d.c: vertex clustering; an animated one's clusters found at rest, its posed copy's
positions averaged anew), past 60 m it isn't drawn. A system reads each node's level as last drawn (`rp_lod`): the
title counts them. Everyone loops the long take from a moment of their own. The crowd is made by the `play`
system when it starts playing (under /objects/view/crowd: Stop takes it away).

Keys: D: each level tinted (white, green, yellow, orange) on / off, L: levels of detail on / off, left / right: turn,
up / down: nearer / further. Models: games/Kgirls3d's kgirl (assets/kgirl/kgirls01.license), games/Viewer's crate.
