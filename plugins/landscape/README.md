# Landscape editor

*plugins/landscape*, in the Plugins menu under **Levels**.

The landscape editor, .landscape files (Replay's plugins/landscape). A height field over an area, as UE5's:
its base made by rules (the generator: hills or flat; a seed, a height, the hills' size, detail, ridges, a sea
level), then the brushes on top: Sculpt (Shift lowers), Smooth, Flatten (to the height where the stroke began),
Erase (back to the generator's). The middle shows it in 3D, coloured as a game draws it (low to high ground, rock
where steep, snow up high): the left button paints with the brush (a ring on the ground shows where), the right
one drags round it, the middle one pans, the wheel zooms, a double click puts the view back. A stroke is one undo
step (Ctrl+Z / Ctrl+Y). The bar: start from Flat, Hills, Peaks or Dunes, the grid, the points the brushes moved
(Clear the edits). The side: the brush, the area (size, cells), the generator, the colours. Changing the
generator keeps the brushes' work on top of it; another grid size stretches it over the new one.
The height field: editor/engine/landscape.h (Replay's runtime/landscape.lua, the same numbers).

Opens: .landscape.

Templates (Plugins > Levels > Landscape editor > New, New from...; Assets > New): `landscape.landscape`.

Its code: `plugin.c2` (C², compiled when it's first needed; saved, it compiles again: Plugins > its menu > Source, Reload). docs/PLUGINS.md says how plugins work.
