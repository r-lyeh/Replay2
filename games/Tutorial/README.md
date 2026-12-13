# Tutorial

Replay's `games/tutorial.lua` as a Replay² world: **light the beacon**, a little game you finish by using the editor.
A keeper, a dark beacon, a ship lost at sea. Each step is a card that says what to do and waits until it sees you do
it: Play, walk, select the beacon in the tree, its intensity and pulse speed changed while it runs, time rewound,
the keeper's code opened at its speed (systems/keeper/system.c2, line 6), the number changed in the Edit
panel, and the game run with it (the editor's text runs, saved or not).

The part of the editor to use pulses yellow and the card is beside it, in the editor's own font (`rp_point_at`).
Nothing asks you to save: the world on disk stays as it is, for the next time (and the next person). Quiet on
purpose: no sounds.

How it hears the editor: a system's `on_editor(w, what, data)` is called as things happen there, playing or not
("playing", "paused", "stopped", "select", "seek", "cursor", "code", "start"), and `rp_editor(w, "selected")` (or
"state", "file", "line", "text") asks. Where you are is kept while the editor runs (through Stop and reloads), not on
disk: the next run starts from the first card (`rp_memo`).

The beacon's values are a class's members (`/classes/beacon`: intensity and pulse speed 0..100, its fire a colour):
the inspector shows sliders and a swatch, and a member's value changed there changes the nodes that kept it.

The cards' words are in `assets/strings.loc` (English, Spanish, French; the localization plugin edits it; L changes
the language). The steps are data: `/data/tutorial` (an id each, and what to point at).

Not ported (Replay's editor has them, Replay²'s doesn't yet): the picking toggle, the eye (the game over the code),
the window maximized, the node graph beside the text and wiring it.
