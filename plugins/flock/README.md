# Flock editor

*plugins/flock*, in the Plugins menu under **Gameplay**.

The flock editor (Replay's plugins/flock): .flock files, boids (editor/engine/flock.h: the simulation
games use). The flock flies in the middle, inside its field; hold the left button: a goal where the mouse is.
Above it: the kinds (birds, fish, bats, bees, sheep: each a set of the settings), Play / Pause (Space), Restart,
a predator after the mouse, rocks to fly round. On the right every setting; the flock changes as you drag.
Ctrl+Z / Ctrl+Y undo and redo a change; Ctrl+S saves.

Opens: .flock.

Templates (Plugins > Gameplay > Flock editor > New, New from...; Assets > New): `bats.flock`, `bees.flock`, `birds.flock`, `fish.flock`, `sheep.flock`.

Its code: `plugin.c2` (C², compiled when it's first needed; saved, it compiles again: Plugins > its menu > Source, Reload). docs/PLUGINS.md says how plugins work.
