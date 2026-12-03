# Shin Onimusha: Dawn of Dreams — PC port

[繁體中文](README.zh-TW.md)

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

A native Windows build of the PlayStation 2 game *Shin Onimusha: Dawn of Dreams*, made by static recompilation
([PS2Recomp-Fixer](https://github.com/w1284603830/PS2Recomp-Fixer)). PCSX2's hardware GS (DX11/DX12) draws the
picture, PCSX2's microVU runs VU1 and the game's own IOP modules run unmodified.

**This repository contains no game content.** The game's code is generated on your machine from your own disc image;
the generated code and the `dod.exe` built from it contain the game's program: do not upload or share them.

## Disc you need

The Japanese release:

| | Serial | Version | Redump |
|---|---|---|---|
| Disc 1 | SLPM-66275 | VER 1.02 | [32488](http://redump.org/disc/32488/) |
| Disc 2 | SLPM-66276 | VER 1.02 | [32487](http://redump.org/disc/32487/) |

- Chinese editions built on the Japanese release are accepted too (two discs, or the single-image PC disc).
- **The US and European releases are not supported** (their program differs; the PC code is generated from the
  Japanese one).
- The check reads `SYSTEM.CNF` and the boot program: it must be byte-identical to the Redump Japanese program; a
  Chinese edition's program changes three words of it (disc check, prologue subtitles) and must be identical once
  those are put back. The image is only read, never changed.
- Check a disc yourself: `python -I tools/prepare_game.py check <image>`.

## Players: download the launcher

Get the launcher from [Releases](../../releases) and pick your disc image. On the first start it:

1. checks the disc (above) and shows "Japanese release" or "Chinese edition", or why the disc is not supported;
2. generates the game's code from the disc's program (a few minutes);
3. compiles the game on your machine. That needs Microsoft's **Visual Studio 2022 Build Tools** ("Desktop development
   with C++"); without them the launcher opens Microsoft's own installer. The first build takes a while; after that
   the game starts directly.

Releases carry the launcher, the engine (GS DLL, ps2_recomp, …) and source code only: no game program or files.

### With RecompLauncher

[RecompLauncher](https://recomplauncher.com) can install and set up the game too (Windows only). It asks for Disc 1
and, unless you have the single-image PC disc, Disc 2 (optional: without it the game stops at the disc change), then
runs the same build without a window (`DodLauncher.exe --prepare`) and Play starts the game directly
(`DodLauncher.exe --play`). Install the Visual Studio 2022 Build Tools ("Desktop development with C++",
[installer](https://aka.ms/vs/17/release/vs_BuildTools.exe)) first: RecompLauncher does not install them. After an
update the build is only redone when the game's code changed. Saves (`savedata\`), settings (`dod.ini`) and logs
(`logs\`) stay in the game folder. Not tried on Linux / Proton or the Steam Deck; the build needs Visual Studio, which
does not run there.

## Building it yourself

Windows 10/11 x64, Visual Studio 2022 (or its Build Tools) with C++ desktop development, Git, Python 3.9+. In
PowerShell:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File fetch_deps.ps1     # pinned dependencies, SHA256-checked
powershell -NoProfile -ExecutionPolicy Bypass -File build_all.ps1      # kzvu, pcsx2gs.dll, ps2_recomp
python -I tools/prepare_game.py generate <disc 1 image> --boot-files dist/game/discA
powershell -NoProfile -ExecutionPolicy Bypass -File build_all.ps1 -Part game
powershell -NoProfile -ExecutionPolicy Bypass -File build_all.ps1 -Part install   # into dist\
```

`prepare_game.py generate` puts a Chinese edition's program back to the Japanese one, runs `ps2_recomp` with
`recomp/functions.csv` (the Ghidra function list) and `recomp/dod.toml.in`, writes the generated code into
`third_party/src/PS2Recomp/ps2xRuntime/src/runner` and applies the port's fixes in `tools/patches/` (story movies,
widescreen, cheat-menu switches, late input sampling, HD movies, dispatch table; prologue subtitles for Chinese
editions).

Then put a `dod.ini` into `dist\` (the launcher writes it for you):

```ini
disc_a = D:\Games\SLPM-66275.iso
disc_b = D:\Games\SLPM-66276.iso
aspect = 16:9
window = 1600x900
fullscreen = 0
```

For the single-image PC disc use `disc_merged = <image>` instead of `disc_a` / `disc_b`.

The player download is packed from a clean clone (after `fetch_deps.ps1` and `build_all.ps1`, before any
`prepare_game.py generate`) with `tools/make_release.ps1 -Version <x.y.z>`; it refuses to run when generated code is
present.

## Optional: clang-cl / PGO build

The official build is MSVC. If you want to try a build made with LLVM's clang-cl, optionally with profile-guided
optimisation (PGO, trained on your own play), `tools/build_clang.ps1` builds one and installs it over `dod.exe`.
It needs everything above plus [LLVM](https://github.com/llvm/llvm-project/releases) 19 or newer (the Windows
installer `LLVM-<version>-win64.exe`; `clang-cl`, `lld-link`, `llvm-lib`, and `llvm-profdata` for PGO). Run it from
the repository folder, or from the `source` folder of the launcher download with `-Dist ..` (the game folder):

```powershell
# plain clang-cl build
powershell -NoProfile -ExecutionPolicy Bypass -File tools\build_clang.ps1 -Dist ..
# PGO, step 1: an instrumented build (runs slower); play for a while (fights, story scenes, menus) and quit normally:
#              each run adds to dod-*.profraw next to dod.exe
powershell -NoProfile -ExecutionPolicy Bypass -File tools\build_clang.ps1 -Mode generate -Dist ..
# PGO, step 2: merges those profiles and builds the optimised game
powershell -NoProfile -ExecutionPolicy Bypass -File tools\build_clang.ps1 -Mode use -Dist ..
```

LLVM elsewhere than `C:\Program Files\LLVM`: add `-Llvm <folder with clang-cl.exe>`. Back to the official build:
`powershell -NoProfile -ExecutionPolicy Bypass -File build_all.ps1 -Part install -Dist ..` (or the launcher's
regenerate button). The clang build uses the same options as the MSVC one plus SSE4.1 (the runtime's minimum CPU).

## What is in it

- Widescreen (`aspect = 16:9`, Hor+ projection), internal resolution and SSAA, fullscreen / window
- Gamepads (SDL2) and keyboard, two players, an in-game menu (hold Esc or the controller's START)
- F2 cheat menu, story-movie deinterlacing and pacing, optional HD movies (bring your own)

Not included: any game files, HD textures, translations, and the character / combat MODs made during development
(their code holds data from other games and is not published; it is compiled out with `DOD_WITH_MODS`, and the GS
side's MOD artwork is replaced by data-free stand-ins).

## License

GPL-3.0 (`LICENSE`); see [THIRD_PARTY.md](THIRD_PARTY.md) for every component. The icon is an original abstract mark
(`launcher/Assets/make_icon.py`).

*Onimusha* is a trademark of CAPCOM; PlayStation 2 is a trademark of Sony Interactive Entertainment. This project is
not affiliated with CAPCOM, Sony or the PCSX2 team.
