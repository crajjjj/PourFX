# CLAUDE.md

PourFX: an SKSE plugin (C++23, CommonLibSSE-NG v15.2.0 submodule) that draws poured
liquid. See README.md for use and build.

- `src/fluid` is the simulation: metres, z up, no game headers. `Stream` is a chain of
  free-falling nodes, not a particle solver; the width comes from the volume between two
  nodes, breakup from Weber's jet formula. `Puddle` probes the floor along 12 spokes.
  `Pose` turns both into bone poses. Change it with `fluidtest` and `tools/preview.py`.
- `src/Pours` owns the pours. Natives only queue requests or read a snapshot; the scene
  graph is touched from `Update` alone, on the main thread, from `src/Hooks.cpp`.
- That hook runs before the skeletons move, so node positions are last frame's; `Place`
  extrapolates by one frame.
- Bone names and counts are shared by `src/fluid/Pose.h` and `tools/make_meshes.py`, the
  texture repeat by `kTubeRepeat` and `TUBE_REPEAT`. Change both sides, regenerate.
- The `no_auto_install` rule in `xmake.lua` keeps CommonLib from installing each build into
  `XSE_TES5_MODS_PATH`. Do not remove it.
- Never add a parameter to a released native: the VM rejects old callers. Add a function.
- `src/API.cpp` mirrors the natives as C exports: a new one goes into `exports.def` and
  `include/API/PourFXAPI.h` too, and raises `PourFX_GetInterfaceVersion`. Never change or
  remove a released one.
- Version: `PROJECT_VERSION` in `xmake.lua`. Release tags are `v<version>`.
