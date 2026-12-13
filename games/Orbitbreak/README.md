# Orbitbreak

Replay's `games/orbitbreak.lua` (a Super Hexagon-like game, drawn shapes only) as a Replay² world, with the same
rules and numbers. Rings close in on the core, each with a gap: turn around the orbit to be in it when the ring
passes. A pass builds the combo; the gold spark in each gap fills the pulse (Space), which breaks the rings close to
you. The arena spins, flips and changes colour as it gets faster.

Keys: A / D or the arrows turn, Space pulses, R (or Space) plays again; a pad too. Systems: `play` (the rules, the
state in /data/state), `draw` (what's seen: `tris` components, triangles in a node's colour).
