# FullImmersion: notes for agents

- The plan lives in the Claude Doc linked from README.md. Read it before changing the architecture.
- Windows only for now (WGC, D3D11, SendInput). Build: `cmake --preset windows` then `cmake --build --preset release`.
- `src/common` is shared by every program and has no OpenXR in it. Dependencies point down only.
- Input into real windows must always check it lands on the window meant (`fi::click` refuses otherwise).
  Agents never send input into Milk's windows without a grant she gave.
- Milk is she/her; call her Milk (or Fox).
- Your body (and any NPC's) is a sophont of RZ Engine's: `src/core/sophont.h`, over `src/rz` (vendored, unchanged;
  see `src/rz/VENDORED.md`). It finds RZ's folder via FI_RZ_ROOT, `%APPDATA%\FullImmersion\rz_root.txt`, or
  `E:\RZ Engine Optimized`, and wears the look in RZ's newest rz-settings.txt. `sophont_check` (FI_RZ_AVATAR=<its
  avatars\rzcore>) loads, walks and skins one without a GPU.
- On a map you move as RZ Engine's player does: `src/core/mover.h` runs RZ's `move_player` (vendored, `src/rz/game`)
  over the map's triangles, each a thin brush. Keep its numbers RZ's: a change to how it feels belongs in RZ.
