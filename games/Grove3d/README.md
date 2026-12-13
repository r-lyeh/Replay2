# Grove3d

A fox in a grove: bring home the eight mushrooms. WASD, the arrows or a pad's stick move it, space jumps.

- The fox, the mushrooms and the rocks are MagicaVoxel files (`assets/*.vox`): `mesh: { value: "/assets/fox.vox" }`. Open one in
  MagicaVoxel, save it, and it changes in the game.
- The trees are pictures that always face the camera: `billboard: { image: "/assets/oak.png", h: 3.4, upright: true,
  anchor: "bottom" }`.
- `systems/edge` puts the trees round the grove as it starts (`rp_spawn`); the ones inside are nodes of their own: move them in the
  editor.
- `systems/fox` moves it round the trees, `systems/mushrooms` finds those it touches, `systems/camera` follows.

Everything in `assets/` is CC0 (`assets/LICENSE-grove.txt`).
