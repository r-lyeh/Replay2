# lcd: Parcels

Replay's LCD handheld game as a Replay² world folder. Parcels come down three chutes, one step each beat; you are
the worker at the bottom, moving between the three spots (left / right, or A / D) to catch them on your tray. One
that reaches the ground breaks: a miss. Three misses and it's over; space or enter plays again. The beat quickens
as the score goes up.

`replay2 games/LCD` (F5 plays) or `replay2 games/LCD --standalone`.

How it's drawn, the way the real ones are:

- `assets/lcd_off.png`: the screen with nothing lit (the glass, the printed chutes and ground, every segment
  faintly). The root draws it (its `image.json5`).
- `assets/lcd_on.png`: every segment, dark, on nothing.
- `assets/lcd.atlas`: the segments of `lcd_on.png`, a frame each, where they are on it (JSON5; Replay's atlas,
  cut by its atlaspacker plugin): `man1`..`man3`, `box11`..`box34` for chute and row, `splat1`..`splat3`,
  `miss1`..`miss3`, `misslabel`, `over`, and the score's four seven-segment digits `d1a`..`d4g`.
- `objects/lcd/<segment>/image.json5`: a node a segment, each drawing its frame where it is on the sheet:
  `{ value: "/assets/lcd.atlas", frame: "man1", at: "sheet", smooth: false }`.
- `systems/game`: the game, on its state (`/data/game`: `state` and `rules`, the pace); `systems/lcd`: hides every
  segment that isn't lit. Stopped, nothing is hidden: the editor shows every segment, as a real one's power-on test.
