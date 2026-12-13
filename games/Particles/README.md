# particles

Particle effects in a 2D world (editor/engine/particles.h): a node's `particles` component plays an effect where the node
is. `"torch.pfx"` is this world's assets/torch.pfx (open it from the editor's Assets panel: the particles plugin
edits it, and a save shows here at once); `"smoke"` is a preset; `{ value: "fountain", rate: 80 }` is a preset
with a field of its own. The comet moves (a system): its particles stay where they were made.
