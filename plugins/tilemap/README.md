# Tilemap editor

*plugins/tilemap*, in the Plugins menu under **Levels**.

The tile map editor (Replay's plugins/tilemap; editor/engine/tilemap.h). A `.tmap` opens in its tab: the tools,
the layers and the tileset on the left, the map on the right.

  LMB         the tool: Paint (the stamp), Rect (drag: the stamp over it), Fill (the cells like it, touching),
              Erase, Pick (the tile under it: the stamp)
  RMB         erases;  Alt+LMB: picks
  MMB drag    pans; the wheel zooms at the mouse; Fit
  B R F E I   the tools; Ctrl+Z / Ctrl+Y undo, redo (the map's own); Ctrl+S saves

The tileset: click a tile, or drag over several: a stamp. Auto-tiles (the map's `auto` kinds: water's shores,
stone walls, lava, grass in tiles.png): paint any of a kind and the cells about the edit take the tile that fits
(untick Auto-tiles to paint exactly what's picked). Layers: a tick shows one; the one edited is lit, the ones
above it faded. A map whose tileset "tiles.png" isn't there gets this plugin's (CC0) copied beside it.

Opens: .tmap.

Templates (Plugins > Levels > Tilemap editor > New, New from...; Assets > New): `map.tmap`.

Beside them, copied with a new file when it isn't there yet: `LICENSE-tiles.txt`, `tiles.png`.

Its code: `plugin.c2` (C², compiled when it's first needed; saved, it compiles again: Plugins > its menu > Source, Reload). docs/PLUGINS.md says how plugins work.
