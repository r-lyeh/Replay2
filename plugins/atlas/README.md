# Atlas packer

*plugins/atlas*, in the Plugins menu under **Graphics**.

The atlas packer (Replay's plugins/atlaspacker; editor/engine/atlas.h). A `.atlas` file packs the pictures beside
it into one sheet (`<name>.atlas.png`): New > sprites.atlas (in the Assets panel) packs the folder's *.png.
Its tab: the pictures on the left (untick one: left out), the sheet in the middle (as it will be written: hover
a frame for its name, click to select), the settings below (sources, padding, the most size, power of two).
Every change packs again at once, and so does a picture changed on disk; Ctrl+S writes the sheet and the
frames. A cut atlas (`cut: "lcd_on.png"`, or an atlas with no sources: games/LCD's) is the named parts of one
picture: Find segments, drag on the picture for a part, rename or delete the selected one.

Opens: .atlas.

Templates (Plugins > Graphics > Atlas packer > New, New from...; Assets > New): `sprites.atlas`.

Its code: `plugin.c2` (C², compiled when it's first needed; saved, it compiles again: Plugins > its menu > Source, Reload). docs/PLUGINS.md says how plugins work.
