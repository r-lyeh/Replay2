# field3d

1024 cubes in a wave: one mesh drawn many times. Press F5 (Play): `systems/field` makes them (32 x 32, under
`/objects/view/field`) and moves them each tick. rd_sdl draws all the copies of a mesh that share an image as one
instanced draw (each copy's matrix and colour an instance), and their shadows as one more. Stop takes them away.
