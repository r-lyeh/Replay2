# Level generator

*plugins/levels*, in the Plugins menu under **Levels**.

The level generators (Replay's plugins/dungeon and plugins/terrain, which shared a tab: plugins/genview).
A .dungeon or a .terrain holds a generator's settings (JSON5); the tab shows the tile map they make, made again on
every change; Write map (and Ctrl+S, with the settings) saves it as a .tmap beside it (the tilemap plugin's: Open map). The same settings make
the same map, cell for cell (Replay's generators: the same random stream, the same noise).
  dungeon: rooms placed at random, joined by corridors (a tree, then `loops` more), walls round them (stone walls
           as auto-tiles), doors, torches, crates and barrels. Themes: stone, cave, crypt, wood.
  terrain: land and sea from layered noise (an island: water all round), beaches, grass and dry land, hills and
           snow, bushes, flowers, cacti, rocks; the sea's shores as auto-tiles.
The middle: the map (the wheel zooms at the mouse, a drag pans, double-click fits); the right: the settings.

Opens: .dungeon, .terrain.

Templates (Plugins > Levels > Level generator > New, New from...; Assets > New): `crypt.dungeon`, `dungeon.dungeon`, `islands.terrain`, `terrain.terrain`.

Its code: `plugin.c2` (C², compiled when it's first needed; saved, it compiles again: Plugins > its menu > Source, Reload). docs/PLUGINS.md says how plugins work.
