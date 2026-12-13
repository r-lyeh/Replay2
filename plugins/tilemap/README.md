# Tilemap editor

*plugins/tilemap*, in the Plugins menu under **Levels**.

The tile map editor (Replay's plugins/tilemap; editor/engine/tilemap.h). A `.tmap` opens in its tab: the tools,
the layers and the tileset on the left, the map on the right.

  LMB         the tool: Paint (the stamp), Rect (drag: the stamp over it), Fill (the cells like it, touching),
              Erase, Pick (the tile under it: the stamp)
  RMB         erases;  Alt+LMB: picks
  MMB drag    pans; the wheel zooms at the mouse; Fit
  Areas (A)   drag out a named rectangle; drag it to move it, its corner to size it; RMB or Delete: gone
  Paths (C)   click points, Enter (or the same place twice) ends it, Esc drops it; drag a point to move it
  B R F E I   the tools; Ctrl+Z / Ctrl+Y undo, redo (the map's own); Ctrl+S saves

The tileset: click a tile, or drag over several: a stamp. Auto-tiles (the map's `auto` kinds: water's shores,
stone walls, lava, grass in tiles.png): paint any of a kind and the cells about the edit take the tile that fits
(untick Auto-tiles to paint exactly what's picked). Layers: a tick shows one; the one edited is lit, the ones
above it faded. A map whose tileset "tiles.png" isn't there gets this plugin's (CC0) copied beside it.

Areas and paths are for the game (docs/SYSTEMS.md: `rp_map_in`, `rp_map_area`, `rp_map_route`): a name, and props (`team: 1, boss: true`). They
snap to half a cell (Shift: free). A layer of decals (the picture button by Layers): a click places the tile picked, or picks one: drag it, `,` `.` turn
it, H flips it, `-` `=` size it, Delete; its Picture: a file beside the map instead of the tile.

Opens: .tmap .tmx.

A `.tmx` is Tiled's: its tile layers (CSV, base64, zlib or gzip), its first tileset's picture, its objects as areas and paths with their
properties. What couldn't come along is in the Log. Ctrl+S writes a `.tmap` beside it and leaves the `.tmx` as it was. One to try: `samples/island.tmx`.

Templates (Plugins > Levels > Tilemap editor > New, New from...; Assets > New): `map.tmap`.

Beside them, copied with a new file when it isn't there yet: `LICENSE-tiles.txt`, `tiles.png`.

Its code: `plugin.c2` (C², compiled when it's first needed; saved, it compiles again: Plugins > its menu > Source, Reload). docs/PLUGINS.md says how plugins work.
