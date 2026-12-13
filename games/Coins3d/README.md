# coins3d

Replay²'s 3D sample game: get all 12 coins, keep away from the rolling balls. 3 lives.

WASD or the arrows: move. R: start again.

It's data and systems like the 2D games: the camera is a node (`/objects/view`, a camera3d: its eye follows the
player), the arena, player, coins and balls its children (transform3d, mesh). Systems: input (keys held, data),
player (moves, blinks while safe, R), balls (roll, bounce, hit), coins (spin, got), camera (follows), hud.
Deterministic: `editor/tests/coins3d.replay.json5` plays it back bit-exact (`--test`).
