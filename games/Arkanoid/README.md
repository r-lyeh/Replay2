# Arkanoid

Replay's `games/arkanoid.lua` (a Breakout demo: one script, ball physics, keys or mouse) as a Replay² world.

A / D or the arrows move the paddle, or the mouse (it follows the pointer); Space or a click launches the ball, and
starts again after the end. The ball moves in small steps, so it never jumps through the paddle or a brick; where
it lands on the paddle sets its angle. Systems: `paddle`, `ball`, `hud` (C², in systems/). The wall is made from
/data/rules' bricks (rows, columns, sizes, colours) when the game starts, under /entities (never saved).
