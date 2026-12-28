# Modern port status

Where South Park: Recompiled stands against `docs/modern-port-checklist.md` (the checklist shared by all the
recomps). Section numbers match the checklist. Status as of local main 64e6e31 (2026-12-15), from the README, `NOTES.md` and a search of `src/`. "Not found" means a search did
not find it, not that it is proven absent. N64Recomp and RT64 give this game several features the PS1 and PS2
recomps build by hand. Items marked "(unreleased)" were in no release when that row
was written; v0.3.8 (2026-12-27) has them all. The menu's page names are those of v0.3.8.

| Mark | Meaning |
|------|---------|
| Done | Built and checked. |
| Partial | Some of the section exists. The "Missing" column lists the rest. |
| None | Not started, or not found. |

## P0

| # | Section | Status | Have | Missing |
|---|---------|--------|------|---------|
| 1 | Settings menu | Partial | In-game menu (`sp_menu.cpp`): Escape or Select (Back) / PS (Guide); volume, window mode, picture shape, render resolution, anti-aliasing, frame rate, stick layout, look direction, turn speed, look speed, FPS counter, in 5 sections (Game, Display, Sound, Controls, Help), Reset settings and Exit game (2 presses each), a default for each row; Remap controls page with a drawn gamepad, rebinding of keys and pad buttons, and Reset for the controls; changed lines written back to `settings.cfg`. The keys that close the menu no longer reach the game; the menu redraw no longer races the game on Resume; Test rumble, Dead zone, Monitor, Log detail, Copy log, About (version and licences) | Undo changes; a performance page; the menu shows a chosen MSAA level even when the GPU cannot do it and MSAA is off |
| 2 | Graphics API | Partial | RT64: D3D12 and Vulkan (`api` setting); graphics card choice (`gpu` setting) | NVIDIA and Intel checks |
| 3 | Display and window | Partial | Windowed and fullscreen (F11, Alt+Enter), frame rate original (30), Native 60 (default; the game itself at 60 in story levels); 60/120/240 or the display rate (in-between pictures) from `settings.cfg` only; monitor picker by the monitor's own name (`monitor` setting and Display > Monitor; default `primary`; `auto` keeps the old 3440x1440 rule; `primary` and an unknown name not run), version in the window title (both unreleased) | VRR and HDR not checked; the `primary` default not run on a real start |
| 4 | Resolution scaling | Partial | Render resolution that follows the window, 1x, 2x, 4x, 8x (unreleased): 4x and 8x hold 30/30 at 3440x1440 widescreen on the RX 7900 XTX, on D3D12 and Vulkan; upscale artifacts checked in level 1 at 1x and 8x: no texture seams, sprite gaps or HUD jitter; 2D layers checked with `aspect = expand` at 1x, 4x and 8x (D3D12): HUD, title, menu signs, Select Kid text and backdrop, pause sign all placed the same at those scales with no seams (2x and Match window not checked); RT64's default (upscale scaled 2D only) is kept; HUD pixels identical frame to frame while the 3D view turns at 4x (no shimmer); cutscene pictures stay 4:3 by design; output filter `filter` = sharp (default, RT64 pixel scaling), fsr (FSR 1 EASU, added to RT64's present shader), bilinear, nearest, in settings and the menu (unreleased); FSR 1 tested at 1x (D3D12, Vulkan) and 4x (D3D12), 30/30 | FSR 1 sharpening pass (RCAS) needs a window-sized buffer; FSR 2/3, DLSS, XeSS need per-pixel motion vectors RT64's raster path does not make (finding and steps in `docs/motion-vectors.md`; not built, the user decides); a polygon crack in the level 1 ground (bright dots at 1x, a thin bright line at 8x) is in the game's mesh at every scale and is not fixed |
| 5 | Widescreen | Partial | `aspect = expand`: wider 3D view, HUD and menus kept in the 4:3 centre; LEVEL COMPLETE, pak, credit and cutscene screens drawn 4:3 | A check of every level at 21:9 and 32:9 (the widescreen level chain reached every level end at 16:9 with 0 problem log lines); FOV slider |
| 9 | Save files | Partial | Controller Pak as a standard 32 KB pak file, written block by block in place; a failed block write is undone on disk too, else the whole image is written through a temporary file, flushed to disk, and a write-through rename (test switch `SP_PAK_FAIL`); before the first write of each run the pak is copied to `.bak1`, older copies moving to `.bak2` and `.bak3` (skipped when the pak still equals `.bak1`; tested in a throwaway data folder over 4 runs) (unreleased) | A kill-during-save test; in-place block writes are flushed by the C++ stream only, not to the disk |
| 10 | Controllers | Partial | Up to 4 gamepads (SDL2), twin-stick or N64 layout, inverted look, turn and look speed, keyboard and mouse play (mouse capture, aim, mouse buttons), rebinding in the Remap controls page and in `settings.cfg`, rumble from the game's pulses (felt by the user, wired and wireless, 2026-12-01); hot-plug handled in code; PlayStation names in our menus' pad rows and a letter-free controller picture, `deadzone` setting (0..50 %, Controls > Dead zone; past it the push is rescaled from the game's own dead zone to full, from 10 %; not tried on a real pad), pause in the settings menu when a player's pad (used in the last minute) is unplugged, Controller report issue form (all unreleased) | Hot-plug, the unplug pause, the Remap controls page and PlayStation pads not checked by hand with real pads (the hand-test sheet is kept outside git, in the owner's `work` folder) |
| 11 | Optimizations | Partial | Frame interpolation option; FPS counter (game frames and pictures shown; "Shown" counts successful presents only) | Frame-time graph; 99th percentile measured |
| 14 | Disc handling | Partial | `.z64`, `.n64`, `.v64` and zipped ROMs; an XXH3-64 check of the ROM with a "Wrong ROM" message (it names the SHA-1); a ROM copy that could not be saved (disk full) now gives a message instead of a crash at start; RecompLauncher matches CRC32; a RecompLauncher setup step (`--prepare`) checks the ROM once, keeps a copy and tells Easy Setup when the ROM is wrong, so Play needs only the kept copy (since v0.2.2); each program (USA, Brazil) refuses the other release's ROM and names the other download | Distinct messages for a bad dump and a modified dump |
| 15 | Logging and crashes | Partial | Crash handler (`sp_crash.cpp`): exception and stack to stderr (names only with the `.pdb`, which releases do not ship); one lock for all DbgHelp use and a watchdog that ends a stuck report with exit code 4; `southpark.log` and `.prev.log`; a small minidump (`logs\southpark.dmp`, kept on the PC, previous one as `.prev.dmp`), `log_level = verbose` (a frame-rate line; pad changes in `logs\southpark.pad.log`), the user folder written as %USERPROFILE% in the log, the "Something broke" issue form (log, crash files in a zip); Help > Copy log (about 56 KB: the start and the end of a long log); a stack overflow reported and dumped by a writer thread made at start; a crash box (a second run of the program with `--crash-box`) that names the folder and opens it, not under RecompLauncher (all unreleased; the `[pad]` lines, Copy log's real clipboard write and the crash box's window not checked by hand, scripted runs show no box; a test run with `SP_CRASHBOX_TEST` writes its text to that file; that the watchdog keeps running during a dump is not proven by a test) | "Open log folder" |
| 16 | Regression tests | Partial | `SP_PAD_SCRIPT`, `SP_MENU_SCRIPT`, `SP_AUTOPLAY`, `SP_PAD_RECORD`, `SP_PAK_FAIL`, `tools/tour.sh`, `soak.sh`, `chain.sh`, `savetest.sh`, `keytest.ps1`, screenshots | A golden-image compare tool; a frame-time check |
| 17 | Config versioning | Partial | A `settings.cfg` that exists but cannot be read is kept, not overwritten with defaults; menu saves write only the changed keys; a `version` line (format 1; no line = format 0): the first menu save of a file without the line (an older game's, or one RecompLauncher wrote) keeps it as `settings.cfg.v0.bak` and adds the line, a file from a newer game (or with an unreadable version) is read but never overwritten by the game; each save re-reads the version, holds `settings.cfg.lock` from read to rename and replaces the file only if it still holds what was read; a UTF-8 BOM is kept (tested in throwaway data folders: old, newer, missing, BOM, duplicate and bad version lines, backup name taken by a folder, file changed mid-run, lock held by another process) (unreleased) | Clamping on load (out-of-range values are rejected to the default today); a text editor saving in the microseconds between the last check and the rename is overwritten (accepted) |
| 18 | Licences | Partial | GPL-3.0 `LICENSE`; `licenses/third-party.txt` lists every library compiled into the program (taken from the build's dependency list) and every DLL beside it, with version or commit and licence; the release packs all their texts (the DXC licence, MIT text and third-party notices for `dxcompiler.dll`, and Microsoft's terms for `dxil.dll`, included; the DXC pair is v1.10.2611 from `tools/fetch_dxc.py`) and `tools/release.py` refuses a licence file the list does not name (unreleased); About page in the menu (unreleased) | A release that carries it all. The owner accepted the distribution terms of `dxil.dll` on 2026-12-15 (Microsoft Software License Terms, DXC v1.10.2611: the release must add significant functionality, end users must agree to terms that protect Microsoft at least as much, the distributor indemnifies Microsoft; no distribution that puts it under a licence requiring source disclosure, next to this GPL-3.0 program; the zip has no distributables file list) |

## P1 and P2

| # | Section | Status | Have | Missing |
|---|---------|--------|------|---------|
| 6 | Anti-aliasing | Partial | MSAA 2x to 8x; a level the GPU rejects turns MSAA off, at start and in the menu; FXAA (`fxaa`, and in the Anti-aliasing row with or without MSAA) in RT64's present shader, 30/30 at 1x D3D12 and Vulkan and 4x D3D12 (unreleased) | FXAA also softens the HUD (RT64 draws it in the same picture); no FXAA with FSR 1; SMAA; the edge fix after review not yet run |
| 12 | Audio | Partial | Master volume; catch-up after a stall keeps left and right in order; the mixer is C++ (`src/sp_audio.cpp`), not recompiled microcode | Music and effects volumes, device picker |
| 13 | Quality-of-life | Partial | Exit game in the menu; F12 screenshot (PNG in `screenshots`, without the menu) (unreleased) | `skip_intro = after_first` (P0 in the checklist; scripted runs press Start at 36, 41 and 47 s to get past the logos) |
| 19 | Packaging and updates | Partial | RecompLauncher catalog entry (USA), two Windows zips from one commit (USA here, Brazil in ADHD-TISM/South-Park-Recomp-Brazil), `tools/pkgtest.ps1` (15/15 for each v0.3.0 zip), VirusTotal 0 for v0.3.0 | Catalog entry for the Brazil download; VirusTotal scan of v0.2.0 |
| 20 | Linux and Steam Deck | Partial | Released for USA since v0.3.7: `tools/package-linux.sh`, start script `tools/linux/play.sh`; v0.3.6-test3 passed the owner's hand test on a Steam Deck LCD, Desktop and Gaming Mode (2026-12-23); test4 passed in Desktop Mode (2026-12-24, 12 min, Native 60, 0 late pictures) | Brazil; a start through RecompLauncher on the Deck; NVIDIA and Intel; crash window and F12 |
| 29 | Platform integration | Partial | Achievements built on a local branch only (8 rules, Recomp Achievements SDK): shelved, not on GitHub | The SDK authors' licence answer (GPL-3.0); a real RecompLauncher session; release |
| 7, 8, 21–28 | ReShade, RT, latency, patch database, textures, localization, mods, photo mode, frame generation, online | None | — | — |

## Open review findings

From the Codex review of v0.2.0 (2026-12-07). All 11 findings are fixed on `main` (the keyboard read race: the
window thread publishes a key snapshot; the menu redraw race: the redraw waits for the game's main loop; see
NOTES.md).

- Older than the review (found in its follow-up): with the settings menu open, Return held, focus lost and
  regained, Windows' first key repeat can reach the menu as a fresh Enter and choose the current row.

## Work list

In this order.

1. A full play-through by hand (the README's open item), with a real pad and mouse on the Remap controls page.
2. RecompLauncher checks on the released builds: Free Up Space, an update rerun, and the Brazil download's
   setup step.
3. The open review finding (Return repeat after a focus change), with real-key tests.
4. Licences (18, P0): the texts are in (unreleased); the DXC DLL pair is now v1.10.2611 from `tools/fetch_dxc.py`, with `dxil.dll`'s Microsoft terms in `licenses/DXC-LICENSE-MS.txt` (unreleased); the owner accepted those terms on 2026-12-15; left: the release.
5. `skip_intro = after_first` (13).
6. Config versioning (17): clamping on load (the version line and migration are in, unreleased).
7. Crash reports (15): "Open log folder" in the menu; a hand check of the crash box window and its folder opening (the box and the stack-overflow dump are in, unreleased).
8. Save safety (9): a kill-during-save test (the flush before the rename and 3 backups are done).
   Then the hand test of the controller work (the owner's hand-test sheet, kept outside git).
9. Menu (1): Undo changes.
10. Widescreen check (5): every level at 21:9 and 32:9.
11. Golden-image tests (16, medium): the tour route with screenshots compared against stored ones.
