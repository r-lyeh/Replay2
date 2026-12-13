# Snake

The arrows (or WASD, a pad) turn it; apples make it longer and faster. A wall or itself: over; Space again.

How it's made, and what it shows of Replay²:

- `systems/snake`: the game. It tells the others what happened with **events**: `rp_emit(w, "ate", ...)`,
  `rp_emit(w, "died", ...)`.
- `systems/score`: hears them (`on_event`): a sound each, and the best score **saved** (`rp_save(w, "best",
  "/data/best")`, in the player's folder) and read back when a game starts (`rp_load`).
- `objects/apple`: an **animated sprite**: its `anim` component plays frames of `assets/apple.atlas`.
- `objects/hud`: **TrueType text**: each line's `font` component, `assets/Inter-Medium.ttf` (SIL OFL:
  LICENSE-Inter.txt).
