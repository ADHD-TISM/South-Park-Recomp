# Modern port status

Where South Park: Recompiled stands against `docs/modern-port-checklist.md` (the checklist shared by all the
recomps). Section numbers match the checklist. Status as of v0.1.1 (2026-12-03), from the README, `NOTES.md` and a
search of `src/`. "Not found" means a search did not find it, not that it is proven absent. N64Recomp and RT64 give
this game several features the PS1 and PS2 recomps build by hand. Items marked "(local)" are in commits on the local
`main` that were not yet pushed when this was written (up to 94485de).

| Mark | Meaning |
|------|---------|
| Done | Built and checked. |
| Partial | Some of the section exists. The "Missing" column lists the rest. |
| None | Not started, or not found. |

## P0

| # | Section | Status | Have | Missing |
|---|---------|--------|------|---------|
| 1 | Settings menu | Partial | In-game menu (`sp_menu.cpp`): Escape or Back/Guide; volume, window mode, picture shape, render resolution, anti-aliasing, frame rate, stick layout, look direction, Test rumble, Quit game; changed lines written back to `settings.cfg` | Undo / Reset to defaults; a controls page in the game (keyboard keys are set in RecompLauncher or `settings.cfg`, pad bindings in `settings.cfg`); performance page |
| 2 | Graphics API | Partial | RT64: D3D12 and Vulkan (`api` setting); graphics card choice (`gpu` setting, local) | NVIDIA and Intel checks |
| 3 | Display and window | Partial | Windowed and fullscreen, frame rate original (30) or interpolated to the display | Monitor picker by name, VRR and HDR not checked |
| 4 | Resolution scaling | Partial | Render resolution that follows the window, 1x, 2x | A fixed 4x and 8x choice; output filter choice |
| 5 | Widescreen | Partial | `aspect = expand`: wider 3D view, HUD and menus kept in the 4:3 centre | A check of every level at 21:9 and 32:9 (the widescreen level chain reached every level end at 16:9 with 0 problem log lines; pictures noted in NOTES, such as the Chef cutscene bar, are still to be judged); FOV slider |
| 9 | Save files | Partial | Controller Pak as a standard 32 KB pak file | A kill-during-save test; 3 backups; saves under the user profile checked |
| 10 | Controllers | Partial | Up to 4 gamepads (SDL2), twin-stick or N64 layout, inverted look, key and pad bindings in `settings.cfg`, rumble from the game's pulses (felt by the user on throws and hits, wired and wireless, 2026-12-01) | Stick deadzone setting; in-menu rebinding; hot-plug check |
| 11 | Optimizations | Partial | Frame interpolation option | Frame-time graph; 99th percentile measured |
| 14 | Disc handling | Partial | `.z64`, `.n64`, `.v64` and zipped ROMs; an XXH3-64 check of the ROM with a "Wrong ROM" message (it names the SHA-1); RecompLauncher matches CRC32 | Distinct messages for a bad dump and a modified dump; the README and NOTES still say zipped ROMs do not work |
| 15 | Logging and crashes | Partial | Crash handler (`sp_crash.cpp`): exception and stack to stderr (names only with the `.pdb`, which releases do not ship); `southpark.log` and `.prev.log` | Minidump and a crash dialog with the folder; "Open log folder" |
| 16 | Regression tests | Partial | `SP_PAD_SCRIPT`, `SP_MENU_SCRIPT`, `SP_AUTOPLAY`, `SP_PAD_RECORD` (local), `tools/tour.sh`, `soak.sh`, `chain.sh`, screenshots | A golden-image compare tool; a frame-time check |
| 17 | Config versioning | None | — | A version line in `settings.cfg`, migration with a backup, clamping on load |
| 18 | Licences | Partial | GPL-3.0 `LICENSE`; the release packs a `licenses/` folder (GPL-3.0, N64Recomp, RT64, SDL2, miniz, o1heap) and `release/README.txt` names those six | Licence texts for the DirectX Shader Compiler DLLs the release ships (`dxcompiler.dll`, `dxil.dll`) and for the libraries RT64 and N64ModernRuntime compile in (D3D12MemoryAllocator, VulkanMemoryAllocator, volk, xxHash and others: check which are linked); library versions in the list; About page |

## P1 and P2

| # | Section | Status | Have | Missing |
|---|---------|--------|------|---------|
| 6 | Anti-aliasing | Partial | MSAA 2x to 8x | FXAA or SMAA |
| 12 | Audio | Partial | Master volume | Music and effects volumes, device picker |
| 13 | Quality-of-life | Partial | Quit game in the menu | `skip_intro = after_first` (P0 in the checklist; scripted runs press Start at 36, 41 and 47 s to get past the logos); a screenshot key |
| 19 | Packaging and updates | Done | RecompLauncher catalog entry, Windows zip, `tools/pkgtest.ps1` | — |
| 20 | Linux and Steam Deck | None | — | A Linux build (Windows only so far) |
| 29 | Platform integration | None | — | Achievements |
| 7, 8, 21–28 | ReShade, RT, latency, patch database, textures, localization, mods, photo mode, frame generation, online | None | — | — |

## Work list

In this order.

1. A full play-through by hand (the README's open item).
2. Licences (18, P0): add the texts for the DXC DLLs and for every library linked in from RT64 and N64ModernRuntime.
3. `skip_intro = after_first` (13).
4. Config versioning (17).
5. Crash reports (15): minidump and a dialog next to the stack trace; the README's zipped-ROM line corrected.
6. Save safety (9): a kill-during-save test, then 3 backups.
7. Menu (1): Undo changes, Reset to defaults, a controls page.
8. Widescreen check (5): every level at 21:9 and 32:9.
9. Golden-image tests (16, medium): the tour route with screenshots compared against stored ones.
