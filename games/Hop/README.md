# Hop

A very small platform game (Replay's hop, in C²): one screen, six gems, a door.

- Left / right (or A / D) run, Space / Up / W / Z jump (hold it: higher). A gamepad: the d-pad or the left
  stick to run, A to jump.
- Take the gems; with all of them the door appears: go through it.
- Lava and falling off: back to the start. After a win it starts again in 5 s (space or A: at once).

How it's made:

- `assets/level1.tmap`: the level, a tile map with four layers: `ground` (solid), `hazard` (lava), `decor`,
  `items` (the gems and the door). Double-click it in Assets to edit it: save, and the game plays the new one.
  `objects/level` draws it (its `tilemap` component).
- `config/actions.json5`: the actions (jump, left, right, again) and their keys and pad buttons.
- `systems/level`: a round: the map's changes put back, the gems counted, the door taken off the map.
- `systems/player`: running and jumping (`rp_axis`, `rp_pressed`, `rp_action`), stopped by the ground layer
  (`rp_map_move`), hurt by the hazard layer (`rp_map_solid`), gems taken off the items layer (`rp_set_tile`).
  The map's changes are its node's `tiles` component, so they save, rewind and replay.
- `systems/hud`: the gems, the banner, and the lens (`objects/hud/lens`, a `view2d`: the world around the
  player, twice as big), drawn through a material (`assets/lens.frag`: bulged, darker at the edge, a glint;
  compiled with `python editor/tools/shaders.py games/Hop`).
- `assets/*.sfx`: its sounds (sfxr's: open one in Assets to change it).
