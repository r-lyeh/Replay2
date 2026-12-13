# Options menu

*plugins/options*, in the Plugins menu under **Gameplay**.

The options menu editor (Replay's plugins/options): .options files, a game's settings screen
(editor/engine/options.h: the format, and how a game shows it). Left: its outline (tabs, sections, items; pages
hold sections of their own: a submenu); a click picks one. Middle: the menu as the game draws it (ui2d, the
engine's), to try: click a tab, a value, a slider, or the keys (arrows, Enter, Q / E for tabs, Escape: back,
typing in a text box). What you try there changes only the preview. Right: what's picked (the menu's title and
size when nothing is). Add: a tab, a section, an item of each kind after what's picked; Up, Down, Delete; Tabs:
the tab bar on or off. Ctrl+Z / Ctrl+Y, Ctrl+S.

Opens: .options.

Templates (Plugins > Gameplay > Options menu > New, New from...; Assets > New): `options.options`.

Its code: `plugin.c2` (C², compiled when it's first needed; saved, it compiles again: Plugins > its menu > Source, Reload). docs/PLUGINS.md says how plugins work.
