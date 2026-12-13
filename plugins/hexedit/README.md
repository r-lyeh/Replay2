# Hex editor

*plugins/hexedit*, in the Plugins menu under **Code**.

The hex editor (Replay's plugins/hexedit): any file's bytes, to look at, find, replace and change.
The offset, the bytes in hex, the same as text (CUI's hex view). Type hex digits over a byte to change it (the
changed ones tinted); Undo (Ctrl+Z) takes the last change back. Find: `DE AD BE EF`, `deadbeef`, or text
(`"quoted"` for text that looks like hex): every match tinted, Next / Previous (F3 / Shift+F3). Replace all: the
same length changes those bytes; another length makes the file again. Go to: `0x1F00`, `1F00h`, `8000`, `+16`,
`-16`. Under the bytes: the value at the cursor (u8 .. f64, little or big endian). Ctrl+S saves.
Its view is its own (on our widgets, editor/ux): a click puts the cursor on a byte, a drag (or Shift) chooses
some; the arrows, Page Up / Down, Home / End move it; the wheel and the bar on the right scroll.

Opens: .bin, .dat, .rom, .sav, .img, .iso, .dll, .exe, .so, .dylib, .pak, .sfs, .hex.

Its code: `plugin.c2` (C², compiled when it's first needed; saved, it compiles again: Plugins > its menu > Source, Reload). docs/PLUGINS.md says how plugins work.
