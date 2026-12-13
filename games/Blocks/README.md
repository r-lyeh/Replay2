# Blocks

Replay's `games/blocks.tl` (falling blocks written in Teal: a typed module, typed systems) as a Replay² world, the
module and the systems in C²: `lib/blocks.c2` (pieces, turning, fitting, clearing: `#import "blocks"`), then
`input`, `step`, `draw`, `hud`. The board is a string of digits in /data/state, so it saves, rewinds and replays;
the blocks you see are nodes under /entities/cells (never saved).

Left / right move, up or X turns, Z turns back, down drops faster, Space drops it all the way. A full row clears;
ten rows, a level (faster). After a game over a new one starts in a few seconds (Space skips the countdown).
