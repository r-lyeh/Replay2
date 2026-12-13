# Scene

Replay's `games/scene1.lua` (and `games/scene2`, the same world as a folder) as a Replay² world: transforms
composing down a tree (a sun, the earth round it, the moon round the earth), a fleet of five instances of one asset
(`ref`: /assets/ship, a `lines` outline and a `tris` flame), three invaders (`ref` to a `sprite`: ASCII art with a
palette), a box, a title, data nodes with no visuals (/data/players, /data/rules), and shots spawned while playing
under /entities/shots from /classes/shot, never saved.

/assets' nodes are hidden: they're drawn only where a `ref` points at them.

Keys: Escape toggles the title. Systems: `spin`, `fly`, `fire`, `shots`, `debug` (arrows on the dev overlay), `title`.
