# Deepisle

Replay's `games/deepisle.lua` as a Replay² world: a small roguelite. You wake on an island. Three stairs lead down into
dungeons, and some dungeons go deeper. Kill every monster in every dungeon to win.

- Arrows / WASD (a gamepad: d-pad, left stick) walk. Walk into a monster to hit it with your weapon: each hit wears
  the weapon down, and a broken one leaves you your fists. Walk into chests to open them, over bones to search them;
  E / Space (a pad's A) takes a weapon lying on the ground (yours is left in its place). Potions heal, gold is gold.
  Stairs take you down, and back up. R starts a new island when it's over.

How it's made: the world is made when the game starts, from a seed: the island by the terrain generator, each dungeon
level by the dungeon generator (`rp_generate`: editor/engine/gen.c, Replay's plugins/terrain and plugins/dungeon).
Their tiles are the tilemap plugin's (`assets/tiles.png`: auto-tiles for the shores and the walls), drawn by inline
maps (a node's `map`: `{ tileset, tile, rows }`); the hero, the monsters and the loot are `assets/deepisle.png`, its
frames named in `assets/deepisle.atlas`. Each level is a node under `/entities/world/levels` (hidden unless you're
there), its monsters and things nodes under it; the rules are data (`/data/rules`: weapons, monsters, depths...),
`/data/state` the rest. All of it saves and rewinds; Stop takes the island away (it's made again on Play).
Systems: `play`, `draw`; `lib/isle.c2` what they share.
