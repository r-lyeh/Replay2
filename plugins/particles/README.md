# Particle editor

*plugins/particles*, in the Plugins menu under **Graphics**.

The particle effect editor (.pfx files; editor/engine/particles.h). The effect plays on the left (drag
to move the emitter, right-click: back to the middle, space: pause), its settings on the right; a preset
starts from one of Replay's (fire, smoke, sparks...). Saved, a game's `particles: "x.pfx"` plays it.

Opens: .pfx.

Templates (Plugins > Graphics > Particle editor > New, New from...; Assets > New): `effect.pfx`.

Its code: `plugin.c2` (C², compiled when it's first needed; saved, it compiles again: Plugins > its menu > Source, Reload). docs/PLUGINS.md says how plugins work.
