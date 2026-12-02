# RZ Engine, vendored

Milk's RZ Engine's sophont, as FullImmersion's player body (and the task NPCs'): copied unchanged from
`Halycon5/RZ-Engine-Optimized` at 6f01cb84956c29c1db55bc6a0b9a57f6773d484d (2026-11-29), its `src/` paths kept.

- `core/`: math, text, rng, csg, json, jobs, and brushes and sweeping a box through them (`brush`, `collide`).
- `asset/`: the model loaders (glTF/VRM by cgltf, FBX by ufbx), the avatar's choices, cuts, pieces and body parts, and
  the procedural textures (`proc_texture`, `proc_texture_maps`: a look's patterns, baked from RZ's `textures/` recipes).
- `game/`: the body's procedural animation (`body_pose`, `gait`, `feet`) and its springy bones, and the player's
  movement (`movement`, `climb`: walking, running, sliding, hopping, ducking, jumping, climbing, skating, the triple
  jump; `src/core/mover.h` runs it over a map's triangles).

Only GPU-free code; FullImmersion draws with its own D3D11 renderer. `src/core/sophont.h` is the one door into it.
To update: copy the same files again from a newer RZ commit and change the hash above. Don't edit them here: a fix
belongs in RZ, then comes over.
