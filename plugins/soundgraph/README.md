# Sound graph

*plugins/soundgraph*, in the Plugins menu under **Audio**.

Sound effects as node graphs (Replay's plugins/soundgraph; editor/engine/soundgraph.h renders them,
the same samples as Replay's). Tones, noise, envelopes, slides and LFOs go through filters, echoes, a reverb, a
vocoder... into one Output. Every change renders it again and plays it (Play on change). Blue pins carry sound,
yellow ones control values (octaves, 0..1): drag from an output to an input to wire them (from a wired input: the
wire comes off); a box or Ctrl+click picks several, dragged together; Delete removes what's picked; a right click
on the background adds a node there; right or middle drag pans, the wheel zooms. The graph is drawn by ui2d
(editor/ui2d/ui2d_graph.h): big graphs cost only what's in view. The node picked shows its settings in the Inspector;
a right click: what to add there, or a node's menu (Duplicate, Disconnect, Delete): the editor's menus, typed to filter.
Add puts a node in too; Export .wav writes the sound
beside it. Ctrl+Z / Ctrl+Y, Ctrl+S. A game plays assets/laser.soundgraph as a sound named "laser" (to do).

Opens: .soundgraph.

Templates (Plugins > Audio > Sound graph > New, New from...; Assets > New): `bell.soundgraph`, `explosion.soundgraph`, `laser.soundgraph`, `pad.soundgraph`, `robot.soundgraph`, `soundgraph.soundgraph`.

Its code: `plugin.c2` (C², compiled when it's first needed; saved, it compiles again: Plugins > its menu > Source, Reload). docs/PLUGINS.md says how plugins work.
