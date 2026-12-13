# Sound effects (sfxr)

*plugins/sfxr*, in the Plugins menu under **Audio**.

The sound effect editor (.sfx files; editor/engine/sfxr.h: DrPetter's sfxr). The seven generators, Randomize and
Mutate on the left; the sound's wave on a strip (Play, or space; Export .wav); its 22 sliders on the right, in
their groups. A change plays it again once the slider is let go. A game plays it with rp_sound(w, "name", 1).

Opens: .sfx.

Templates (Plugins > Audio > Sound effects (sfxr) > New, New from...; Assets > New): `sound.sfx`.

Its code: `plugin.c2` (C², compiled when it's first needed; saved, it compiles again: Plugins > its menu > Source, Reload). docs/PLUGINS.md says how plugins work.
