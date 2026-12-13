# Bullet editor

*plugins/bullets*, in the Plugins menu under **Gameplay**.

The bullet-hell editor (Replay's plugins/bullets; editor/engine/bullets.h plays them, Replay's steps):
.bullets files, what a shoot'em up's ships fire (patterns), its ships, the waves they come in and the boss with its
phases. Left: the lists (a click picks, + adds, Duplicate, Delete). Middle: the play field. Show pattern: the
pattern picked, fired from the top at the player (the orange triangle: drag it, aimed patterns follow it). Show
stage: the waves on their paths, then the boss through its phases (it weakens by itself); Time jumps (the stage
played again up to there). Right: what's picked. Renaming a pattern or a ship renames it where it's used.
Space pauses, Ctrl+Z / Ctrl+Y, Ctrl+S.

Opens: .bullets.

Templates (Plugins > Gameplay > Bullet editor > New, New from...; Assets > New): `stage.bullets`, `starfall.bullets`.

Its code: `plugin.c2` (C², compiled when it's first needed; saved, it compiles again: Plugins > its menu > Source, Reload). docs/PLUGINS.md says how plugins work.
