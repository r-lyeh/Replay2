# kgirls3d

An animated FBX character you play: FWK v1's character controller (r-lyeh/FWK, demos/99-controller.c), number
by number, as Replay's games/Kgirls3d.lua.

Arrows / WASD / IJKL: run (against the camera: up goes away from it). Z: jump. X: punch (again late in it: a
combo); in the air, a kick. Q / E: turn the camera round her.

- `systems/control`: the stick, the jump (expo up, circ down), the punch's dash, the way she goes smoothed a frame
  at a time; her `animator` plays the take by FWK's frames (idle 0..59, run 65..85, punch 90..101, jump 184..202,
  kick 203..220).
- Her face: a yell and mad eyes while she punches or kicks, a blink now and then (her animator's `morphs`, her
  blend shapes); else the take's own.
- `systems/sounds`: her steps and punches, from events at her clips' times
  (`assets/kgirl/kgirls01.fbx@events.json5`).
- `systems/camera`: FWK's camera, 1% of the way a frame: it lags, then catches up. Her name tag: `rp_project3d`.

The model: `assets/kgirl/kgirls01.fbx` ("kgirls01" by nanofactory, CC BY-NC-ND 4.0: not for commercial games, and
not to be changed: kgirls01.license), cut into 26 clips by its animlist.txt. Text: Inter (SIL OFL: LICENSE-Inter.txt).
