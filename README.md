# PourFX

<p align="center">
  <a href="https://github.com/crajjjj/PourFX/releases/latest"><img src="https://img.shields.io/github/v/release/crajjjj/PourFX?label=release" alt="Latest release"></a>
  <img src="https://img.shields.io/badge/Skyrim-SE%2FAE%2FVR-orange" alt="Skyrim SE/AE/VR">
  <img src="https://img.shields.io/badge/plugin-SKSE%20(CommonLibSSE--NG)-8A2BE2" alt="SKSE plugin">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0-blue" alt="License: GPL-3.0"></a>
</p>

Liquid poured from any point in Skyrim: a stream that thins as it falls, breaks into
drops, splashes, and leaves a puddle that follows the floor and dries up. Water, ale, wine,
milk, honey, blood, oil and diluted milk (plain, yellowish, greenish) are included.

It is a framework: nothing pours until a script or the console asks. No plugin file,
nothing stored in saves.

Needs SKSE and Address Library. The console commands need
[ConsoleUtil Extended](https://www.nexusmods.com/skyrimspecialedition/mods/133569).

## Try it

Open the console, type a command, close the console. Commands act on the reference you
clicked, or on you.

| Command | What it does |
|---|---|
| `pour start` | water from the right hand for 8 seconds |
| `pour start wine 60 10` | wine, 60 ml a second, 10 seconds |
| `pour jug ale 1000 250` | empties a litre: strong at first, dripping at the end |
| `pour above honey 40 10` | straight down, a step in front of you |
| `pour aim water 200 8 WEAPON 0 0 1 0.5 3` | an arc, forward and up at 3 m/s |
| `pour stop`, `pour clear` | close every pour; remove everything at once |
| `pour status`, `pour reload` | what is running; read the settings again |

## Scripts

```papyrus
Int h = PourFX.Pour(akActor, "WEAPON", "wine", 80.0, 5.0)     ; node, liquid, ml/s, seconds
PourFX.PourVolume(akBarrel, "", "ale", 2000.0, 300.0)         ; drains 2 litres

h = PourFX.Start(akActor, "WEAPON", "water", 120.0)           ; pours until stopped
PourFX.Stop(h)                                                ; or PourFX.StopFrom(akActor)
```

### Emptying a container

`PourVolume` takes the amount and the starting flow, and weakens by itself as the container
runs dry. The flow sets how fast it goes: it lasts about 2 x volume / flow seconds.

```papyrus
PourFX.PourVolume(akActor, "WEAPON", "water", 1000.0, 400.0)  ; a litre in 5 seconds
PourFX.PourVolume(akActor, "WEAPON", "water", 1000.0, 200.0)  ; in 10
PourFX.PourVolume(akActor, "WEAPON", "water", 1000.0, 100.0)  ; in 20

; a container that is only half full starts weaker
PourFX.PourVolume(akActor, "WEAPON", "water", 1000.0 * 0.5, 200.0 * Math.sqrt(0.5))
```

`SetFlow(h, 80.0)` changes the strength of any running pour, `GetPoured(h)` tells how much has
come out. Read it before `Stop`: it is 0 once the pour has ended. `SetPuddles(h, False)` keeps a
pour from leaving puddles.

`PourFX.psc` documents every function; `PourEx` sets direction, speed and offset.

## SKSE plugins

The same functions are C exports of `PourFX.dll` (`PourFX_Start`, `PourFX_Stop` and so on).
Copy `include\API\PourFXAPI.h`, which explains them, and look them up with `GetProcAddress`.

## Settings

`SKSE\Plugins\PourFX.toml` explains each value. Put your changes in
`PourFX_User.toml` beside it. The ones that matter most: `[stream] width` (streams look
thin at 1, which is true to life), `splash`, and `[puddle] lift` if puddles flicker.
Every liquid takes a `width` of its own as well.

A mod that needs a liquid of its own ships it as `SKSE\Plugins\PourFX\<ModName>.toml`,
with `[liquid.<name>]` tables in the format of `PourFX.toml`. Those files are read after
`PourFX.toml` in filename order, only their liquids count, and `PourFX_User.toml` is read
last. `mesh = "milk"` borrows the look of a liquid PourFX ships.

## Build

    git submodule update --init --recursive
    xmake f -m release
    xmake build release                     # DLL, scripts, Release\PourFX-<version>.zip
    xmake build fluidtest
    xmake run fluidtest <folder>            # checks the fluid, writes posed frames
    python tools/preview.py <folder>        # draws them into <folder>\preview.png

## License

PourFX, Copyright (C) 2026 crajjjj. Source code: https://github.com/crajjjj/PourFX

PourFX is free software: you can redistribute it and/or modify it under the terms of
the GNU General Public License, version 3, as published by the Free Software
Foundation. It is distributed in the hope that it will be useful, but WITHOUT ANY
WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A
PARTICULAR PURPOSE. The full license is in LICENSE (PourFX-LICENSE.txt in the mod
archive).

Some parts are adapted from OStrands (GPL-3.0). The DLL links CommonLibSSE-NG
(GPL-3.0-or-later, with a modding and a linking exception), spdlog (MIT), rapidcsv
(BSD 3-Clause) and toml++ (MIT). NOTICE.txt (PourFX-NOTICE.txt in the mod archive)
names them and carries their license texts.
