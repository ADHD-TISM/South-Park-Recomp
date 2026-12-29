# South Park: Recompiled

<a href="https://recomplauncher.com/game/south-park-recomp"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

Static recompilation of South Park (Nintendo 64, USA, game code NDTE) for Windows 10 or later, and for Linux
and the Steam Deck (64-bit; Linux is new and was tested on 1 Steam Deck only). The Brazilian
release (Portuguese text, game code NDTB) is built from the same source, for Windows only, and has its own download:
[South Park: Recompiled (Brazil)](https://github.com/ADHD-TISM/South-Park-Recomp-Brazil).

The game's MIPS code is translated to C ahead of time with [N64Recomp](https://github.com/N64Recomp/N64Recomp) and
linked against [N64ModernRuntime](https://github.com/N64Recomp/N64ModernRuntime) and the
[RT64](https://github.com/rt64/rt64) renderer. No game code or assets are stored here: the recompiled code
(`RecompiledFuncs/`, `rsp/aspMain.cpp`) and the symbol lists are produced from your own ROM and are not in the
repository. The repository does carry a few game-specific numbers: function addresses and names (`names.txt`), hook
addresses and memory addresses in the runtime and tools. You need your own copy of the game. This project is not
affiliated with or endorsed by Comedy Central, Acclaim, Iguana Entertainment or Nintendo; South Park is a trademark
of Comedy Central.

Early work in progress. Checked by scripted runs: boot to Story Mode, all 20 levels load and run, a 2-player match,
saving to and loading from the Controller Pak. Not yet checked: a full play-through by hand.

## How to play

1. You need your own ROM. USA release: South Park (USA), game code NDTE, as a `.z64`, `.n64` or `.v64` file
   (as a `.z64`: SHA-1 `42D7350D1F9040C5546F481C4D650B99A23AADBC`). A `.zip` that holds one of these files works too.
   For the Brazilian release (game code NDTB, SHA-1 `26623418F8C6F271BA36B68EAECB18DB19563B2B`), use the
   [Brazilian download](https://github.com/ADHD-TISM/South-Park-Recomp-Brazil/releases) instead.
2. In RecompLauncher: add the game, pick your ROM on its setup screen, and press Play. Settings show on the game's page.
3. Without RecompLauncher, on Windows: unzip a release, put the ROM beside `SouthParkRecompiled.exe` as `South Park (USA).z64`
   (or pass `--rom <path>`), and start the program.
4. Without RecompLauncher, on Linux and the Steam Deck: unpack the `Linux-x86_64.tar.xz` file into your home folder and
   start `SouthParkLauncher`. Press Choose ROM, then Play. It also has settings, key and button changes, Add to Steam
   and updates. Steps and limits: [release/README-LINUX.txt](release/README-LINUX.txt).

Controls, saving, settings and the data folder are described in [release/README.txt](release/README.txt), which ships
in every Windows release.

## Features

- Widescreen (`aspect = expand`): a wider 3D view, with the HUD and menus kept in the 4:3 centre.
- Render resolution that follows the window, 2x to 8x anti-aliasing.
- Up to 4 gamepads, twin-stick layout (left stick moves, right stick aims) or the N64 layout, optional inverted look.
- An in-game settings menu: Escape, or Select (Back) / the PS (Guide) button on a gamepad. It also has Exit game.
- The menus name gamepad buttons the PlayStation way (Cross, Circle, Square, Triangle, L1, R1, L2, R2, L3, R3,
  Select, Start), whatever pad is attached; keyboard rows show key names.
- Controller Pak saves in a standard 32 KB pak file.
- A `recomplauncher.json` for one-click setup in [RecompLauncher](https://recomplauncher.com).

## Gamepads

Tested with Xbox pads. PlayStation pads (DualShock 4, DualSense) should work but are untested. An N64-style
pad (8BitDo 64, Nintendo's N64 pad for the Switch; an 8BitDo 64 tested by a player on Linux, on Windows not tested) works like an N64 pad in the
N64 control style. In the Modern style its C buttons look around and B is the previous kid or gadget. Remap controls shows its own buttons, and each
C button can have its own action. If a pad acts wrong when the game is started from Steam, turn off Steam Input for the game (Properties > Controller).
Tell us how your pad works with the [Controller report](../../issues/new?template=controller-report.yml) form.

## Build

These steps are for Windows; the Linux build (USA only) is under "Linux build" in `NOTES.md`. `NOTES.md` is the working log: toolchain, library commits, memory layout, every fix and every
test command.

1. Clone N64Recomp, N64ModernRuntime, rt64 and n64sym into `lib/` at the commits listed under "Toolchain" in
   `NOTES.md`, and apply the patches in `patches/`. Then `python tools/fetch_dxc.py` puts the DirectX Shader
   Compiler DLL pair the release ships (v1.10.2611, a 32.5 MB download, checked by SHA-256) in `lib/dxc/`.
2. Put `South Park (USA).z64` in the project folder.
3. `./regen.sh` writes the symbol lists and `RecompiledFuncs/` from the ROM. RSPRecomp with `aspMain.us.toml` writes
   the audio microcode (`rsp/aspMain.cpp`). Only test builds use it: the game's sound mixer is `src/sp_audio.cpp`.
4. `build.bat SouthParkRecompiled` builds the game (clang in cl mode, MSVC Build Tools, Ninja).
   For the Brazilian program: put `South Park (Brazil).z64` in the project folder, run `./regen.sh br`, then
   `build.bat br SouthParkBrazilRecompiled`. `tools/release.sh` packs one zip per program.
5. `tools/release.sh v<version>` (the tag, the same as `version_string`) packs the release zips into `dist/`;
   `tools/pkgtest.ps1` tests a zip.

## Licence

GNU General Public License version 3 (see `LICENSE`), because the program links N64ModernRuntime (GPL-3.0).
N64Recomp and RT64 are MIT; SDL2 is zlib. `licenses/third-party.txt` lists every library built into the program
or shipped beside it, with its version or commit and its licence; the release zips carry those licence texts.

Controller picture adapted from "360 controller.svg" by Alphathon
([Wikimedia Commons](https://commons.wikimedia.org/wiki/File:360_controller.svg)), CC BY-SA 3.0; labels, button
letters and logo removed, face buttons made grey. The adapted picture (`art/`, `src/sp_controller_art.inc`) is under CC BY-SA 4.0; licence texts in `licenses/`.
