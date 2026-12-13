# Starfall

Replay's `games/starfall.lua` (a shoot'em up made with the bullets plugin: patterns, waves, mouse) as a Replay² world.

Fly the orange ship with the mouse (it follows the pointer, with some weight), hold the left button to fire; or
WASD / the arrows and Space, or a pad. Waves of blue ships come in, then a boss made of rocks. Only the small core
in the ship's middle is hit by bullets. What it plays is a stage file, `assets/starfall.bullets` (the bullets
plugin edits it: its patterns, ships, waves and the boss's phases): `rp_stage` plays it, kept in /data/stage.
Systems: `play` (the ship, the shots, the stage, the hits), `draw` (what's seen: `bullets` components draw many
sprites at once). The art is the asteroids game's.
