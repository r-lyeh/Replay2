# Slime

A sprite animation made with the sprite animator (`assets/slime.anim`), played by a node: its `anim` is
`{ file: "/assets/slime.anim", play: "idle" }`. Arrows move, space hops; eat the apples.

- `systems/slime`: `rp_anim_play(n, "hop")`; the file's last frame goes back to "idle". The hop's first frame plays a sound, its last
  one sends an event (`on_event`).
- `systems/apples`: `rp_anim_hit(n, 0, ...)`: the frame's hitbox, where it is in the game.

The slime's picture: CC0 (`assets/LICENSE-slime.txt`).
