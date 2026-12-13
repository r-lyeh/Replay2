# asteroids

Replay's asteroids as a Replay² world folder: two ships against rocks that never stop coming. Whoever lives longest
wins the round; the longest life so far is the record, shown top-centre under the round's time.

`replay2 games/Asteroids` (F5 plays) or `replay2 games/Asteroids --standalone`.
A / D turn, W thrusts, SPACE fires (arrows and S / down work too). Player 2 is the computer (a coop AI: it shoots
the rocks too). Shots don't hurt ships; a rock does. A ship blinks while it's safe, at the start of a round. When
both are gone: space, enter or escape (or wait `data/rules/restart_after` seconds) plays again.

- The pictures are `assets/*.png` (`ship.png`, `flame.png`, `rocks/*.png`, `shot.png`, `spark.png`, `space.png`).
  A node draws one with its `image` component: `{ value: "/assets/ship.png", w: 36, h: 36, color: [120, 220, 255, 255] }`
  (color tints it: the ships are the same picture, tinted). Change a file on disk and the game shows the new one.
- `systems/*/system.c2`: input, ships (with the AI), rocks, shots, sparks, director (the round: new rocks, who won,
  the record), hud; C² ports of Replay's Lua systems. `lib/space.c2` is what they share (`#import "space"`).
- The rocks, shots and sparks are nodes the systems make and remove (`/entities/...`): the timeline goes back
  through them, and Stop takes them all away.
- Layers (`data/layers/order.json5`): sparks and shots (`fx`) over the ships, the HUD on top.

Not here yet (Replay has them): the record kept between runs (a savegame), the network (Replay's online play:
replication, prediction, the host deciding), the debug drawing, a second local player.

Sounds: assets/shoot.sfx, explosion.sfx and die.sfx (made with the sfxr plugin: open one from the Assets panel),
played by the systems with rp_sound. They aren't world state: the replay's hash doesn't change with them.
