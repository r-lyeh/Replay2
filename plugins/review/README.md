# Review

*plugins/review*, in the Plugins menu under **Online**.

A world's review (Replay's runtime/review.lua): games have authors, changes are proposals, admins review them,
everything signed with your key (Ed25519, editor/engine/review.h). Plugins > Online > Review > This world's review
opens `<world>.review/game.review`, beside the world; the folder is made only when you author it.

- **You**: Make my key writes `replay.key` beside the editor, once (keep it, share it with nobody). Your public key
  is what others see.
- **This world**: its version now, the version accepted, its authors. Author it: its version now is the first one,
  you its author.
- **Changes**: what changed since the version accepted. A note and Propose: a file in `proposals/`, signed, to send
  to an admin.
- **Proposals**: each one's state (waiting, accepted, rejected, taken). An admin (a key in `admins.txt` beside the
  editor, or REPLAY_ADMINS) who isn't one of the authors accepts or rejects it, with a note. Update takes an
  accepted proposal from the version you have (its result checked first).

Nothing is written but by those buttons.

Opens: .review.

Its code: `plugin.c2` (C², compiled when it's first needed; saved, it compiles again: Plugins > its menu > Source, Reload). docs/PLUGINS.md says how plugins work.
