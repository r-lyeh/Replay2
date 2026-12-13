# Localization

*plugins/localization*, in the Plugins menu under **Gameplay**.

A game's texts in several languages (Replay's plugins/localization): .loc files, CSV (UTF-8):
    key,en,es,#note
    title,My game,Mi juego,the window's title
    lives|one,{n} life,{n} vida
    lives|other,{n} lives,{n} vidas
The first row names the languages (en, es, pt-br...); a column starting with # is a note. A key with |one,
|other... is a plural form. A .loc opens as a table: a row a key, a column a language (the first is the source
the others translate). Red: missing; orange: much longer than the source (it may not fit). The header says how
many are missing in each language. Click a row: its key and texts on the right, to type. Find filters by key or
text. + Key, Delete, Make plural (|one and |other), + Language, Remove (the last one). Ctrl+Z / Ctrl+Y, Ctrl+S.

Opens: .loc.

Templates (Plugins > Gameplay > Localization > New, New from...; Assets > New): `strings.loc`.

Its code: `plugin.c2` (C², compiled when it's first needed; saved, it compiles again: Plugins > its menu > Source, Reload). docs/PLUGINS.md says how plugins work.
