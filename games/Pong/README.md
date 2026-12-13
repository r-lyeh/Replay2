# pong

Replay's pong as a Replay² world folder: a folder a node, a `<component>.json5` file a component.
Converted from Replay's `games/Pong` (`editor/tools/lua2json5.py`, then `replay2 --resave games/Pong`).

Its systems are in `systems/`, one folder each, in C²: Replay's `games/pong_c2` systems (input, paddles, ball,
score, banner), unchanged. `systems/order.json5` is the order they tick in. See docs/SYSTEMS.md.

`replay2` opens it in the editor (F5 plays: W and S move the left paddle, the computer plays the right one);
`replay2 --standalone` plays it. Edit a system while it plays and save: it compiles again and runs on.
