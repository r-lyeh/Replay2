# Material editor

*plugins/materials*, in the Plugins menu under **Graphics**.

A material editor, .material files as node graphs (Replay's plugins/materials). Colours, values, UVs and
images go through Mix, Multiply and Scale into one Material Output (albedo, roughness, metallic, emission, alpha).
Pins have types: yellow a colour, grey a value, blue a UV; a wire joins pins of the same type (drag from an output
to an input; from a wired input: the wire comes off). A box or Ctrl+click picks several, dragged together; Delete
removes what's picked; a right click on the background: what to add there (the editor's menus: type to filter);
on a node: its menu (Duplicate, Disconnect, Delete); right or middle drag pans, the wheel zooms. The node picked
shows its settings in the Inspector (a colour picker, a value, an image); over the graph's bottom left corner (the
minimap: the right) a preview, a ball lit with the material, drawn again as it changes (a click: bigger or
smaller). Ctrl+Z / Ctrl+Y, Ctrl+S.
A .material file is JSON5: { nodes: [ { id, kind, x, y, data } ], links: [ { from, out, to, input } ] }, data a
colour's [ r, g, b ], a value's { value }, an image's { image } (beside the .material), as Replay wrote them.

Opens: .material.

Templates (Plugins > Graphics > Material editor > New, New from...; Assets > New): `material.material`, `sample.material`.

Beside them, copied with a new file when it isn't there yet: `sample.png`.

Its code: `plugin.c2` (C², compiled when it's first needed; saved, it compiles again: Plugins > its menu > Source, Reload). docs/PLUGINS.md says how plugins work.
