# Fairyland

Replay's `games/fairyland` as a Replay² world: a room drawn with the tilemap (`assets/room.tmap`) and a fairy to talk
to, whose words are a `.dialog` file (`assets/fairy.dialog`, the dialog plugin's sample), Animal Crossing style.

- Arrows / WASD (a gamepad: d-pad or left stick) walk; near the fairy, **Space** (or Enter, E, a pad's A) talks.
  Space goes on (or shows a line being typed all at once); up / down choose an answer.
- Her answers follow the file, a conversation (a scene, up to a `--`) per talk: the first time she asks if it's your
  first visit; talk again and she asks to be friends; then she just says *Oh hi*. Pick up the **bananas** (walk over
  them): at the end of a talk you can ask her *Tell me more about bananas* (her `#bananas` line answers).
- Once she's your friend (say *Yes* when she asks), the fairy follows you round the walls and furniture
  (`systems/follow`: `rp_map_path` over the room's solid layers), a little way off; she waits while you talk. Till
  then she stays put (`friend` in `data/rules`: the dialog line that makes you friends).
- Edit `assets/fairy.dialog` while it plays: the next line said is the new one. Edit the room in the tilemap
  editor: its walls are solid at once.

How it's made: `systems/talk` runs the conversation with `rp_dialog_begin`, `rp_dialog_update`, `rp_dialog_advance`
and `rp_dialog_choices` (editor/engine/dialog.c: Replay's runtime/dialog.lua); its state, `/data/state`'s `talk`, is
world data: it saves and rewinds. `systems/hud` fills the box; the people are `sprite`s (ASCII art with a palette).
