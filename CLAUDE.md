# CLAUDE.md

PourFX: an SKSE plugin (C++23, CommonLibSSE-NG v22.7.0 submodule) that draws poured
liquid. See README.md for use and build.

- `src/fluid` is the simulation: metres, z up, no game headers. `Stream` is a chain of
  free-falling nodes, not a particle solver; the width comes from the volume between two
  nodes, breakup from Weber's jet formula. `Puddle` probes the floor along 12 spokes.
  `Pose` turns both into bone poses. Change it with `fluidtest` and `tools/preview.py`.
- `src/Pours` owns the pours. Natives only queue requests or read a snapshot; the scene
  graph is touched from `Update` alone, on the main thread, from `src/Hooks.cpp`.
- That hook runs before the skeletons move, so node positions are last frame's; `Place`
  extrapolates by one frame.
- `src/Ground.cpp` is the only ray into the world. A floor hit on the landscape (no
  reference, layer `ground` or `terrain`) is moved to `TES::GetLandHeight`, the height the
  landscape is drawn at: its squares are drawn split in a checkerboard and the collision
  lies a few units off that on a hillside. Such a contact carries `Ground::kLand` as its
  layer (`land` in `[puddle.lifts]`), and `Pours::Drape` then puts every bone of that
  puddle on the drawn height (kept per puddle until its radius changes by `[puddle]
  remeasure` percent, 5 as shipped). Ask for the height only through
  `Ground::LandHeight`: the game's query reads through a null for some cells, and the
  guard is there.
- `Settings::Fields()` (`src/Settings.cpp`) is the one table of the `[general]`, `[stream]`
  and `[puddle]` values: the toml reader, the menu and the writer of `PourFX_User.toml`
  go by it, so a new value is one row there plus its line in the shipped toml.
  `[puddle.lifts]` and the liquids are read on their own.
- `src/Menu.cpp` is the SKSE Menu Framework menu (optional at run time, probed export by
  export) and the only file that includes `vendor/SKSEMenuFramework`. It runs on the
  render thread: it edits through `Settings::Set` / `SetLift` (a new snapshot, so the
  main thread sees it next frame) and asks `Pours` only for what is queued or a snapshot.
  `Settings::Save` splices the changed values into `PourFX_User.toml` (`src/UserFile.h`
  over `src/TomlEdit.h`, a byte copy of AudioUtil's) through one exclusive handle; the
  player's comments and liquids stay. `xmake run fluidtest` covers the text side.
- Bone names and counts are shared by `src/fluid/Pose.h` and `tools/make_meshes.py`, the
  texture repeat by `kTubeRepeat` and `TUBE_REPEAT`. Change both sides, regenerate.
- The `no_auto_install` rule in `xmake.lua` keeps CommonLib from installing each build into
  `XSE_TES5_MODS_PATH`. Do not remove it.
- Never add a parameter to a released native: the VM rejects old callers. Add a function.
- `src/API.cpp` mirrors the natives as C exports: a new one goes into `exports.def` and
  `include/API/PourFXAPI.h` too, and raises `PourFX_GetInterfaceVersion`. Never change or
  remove a released one.
- Version: `PROJECT_VERSION` in `xmake.lua`. Release tags are `v<version>`.
