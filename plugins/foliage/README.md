# Foliage editor

*plugins/foliage*, in the Plugins menu under **Levels**.

The foliage editor, .foliage files (Replay's plugins/foliage): what's scattered over an area in 3D (grass,
flowers, bushes, rocks, trees), a layer for each kind, each with its mesh; scattered by rules, painted with a
brush, or both. The middle shows it in 3D (drawn on the CPU: editor/engine/foliage.c's plants made by rules):
right drag turns round it (the left one too while the brush is off), middle drag pans, the wheel zooms, a double
click puts the view back; Above looks straight down.
The brush, on the picked layer: Copies puts copies by hand round the mouse, up to "A m²" a square metre within the
radius (never nearer than the layer's spacing), turned at random or along the stroke; Density paints where the
layer's scatter grows (its mask: a new one starts empty, so only what's painted grows; Everywhere / Nowhere reset
it). The left button paints, Shift+left erases; a stroke is one undo step.
The side: the layers with their counts (a click picks one; Up, Down, Remove; Add a layer), the area (size,
height, seed), the ground (flat, or a landscape: a .landscape beside it or in the world's assets/: every copy stands on
it, and each layer has rules: leans with it, slopes, heights), then the picked layer's settings.
The scatter: editor/engine/foliage.h (Replay's runtime/foliage.lua, the same copies).

Opens: .foliage.

Templates (Plugins > Levels > Foliage editor > New, New from...; Assets > New): `foliage.foliage`.

Its code: `plugin.c2` (C², compiled when it's first needed; saved, it compiles again: Plugins > its menu > Source, Reload). docs/PLUGINS.md says how plugins work.
