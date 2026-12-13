// gen.h: level generators (Replay's plugins/terrain and plugins/dungeon gen.lua, in C): settings (a value object)
// -> a map: { w, h, tile: 16, layers: [{ name: "ground", rows }, { name: "decor", rows }] } (rows: two hex digits a
// cell, ".." none: the tilemap plugin's tiles.png) and what was made (the dungeon's rooms: [{ x, y, w, h, cx, cy }]).
//   terrain: seed, w, h, scale, octaves, island, water, beach, hills, snow, dry, trees, flowers, shores
//   dungeon: seed, w, h, rooms, room_min, room_max, loops, theme ("stone" "cave" "crypt" "wood"), torches, clutter,
//            doors, auto_walls
// The same seed, the same map (Replay's terrain to the character; its dungeon too, the same random stream).
#pragma once
#include <stdbool.h>
#include "value.h"

bool gen_terrain(const value *settings, value *out);
bool gen_dungeon(const value *settings, value *out);
