# Modern port status

Where South Park: Recompiled stands against `docs/modern-port-checklist.md` (the checklist shared by all the
recomps). Section numbers match the checklist. Status as of v0.2.0 plus the fixes on `main` after it (2026-12-08,
up to the merge of this file), from the README, `NOTES.md` and a search of `src/`. "Not found" means a search did
not find it, not that it is proven absent. N64Recomp and RT64 give this game several features the PS1 and PS2
recomps build by hand. Items marked "(main)" are on `main` but in no release yet.

| Mark | Meaning |
|------|---------|
| Done | Built and checked. |
| Partial | Some of the section exists. The "Missing" column lists the rest. |
| None | Not started, or not found. |

## P0

| # | Section | Status | Have | Missing |
|---|---------|--------|------|---------|
| 1 | Settings menu | Partial | In-game menu (`sp_menu.cpp`): Escape or Back/Guide; volume, window mode, picture shape, render resolution, anti-aliasing, frame rate, stick layout, look direction, turn speed, look speed, FPS counter, Test rumble, Quit game; CONTROLS page with a drawn gamepad, rebinding of keys and pad buttons, and Reset for the controls; changed lines written back to `settings.cfg`. The keys that close the menu no longer reach the game (main); the menu redraw no longer races the game on Resume (main) | Undo changes and Reset to defaults for the whole menu; a performance page; the menu shows a chosen MSAA level even when the GPU cannot do it and MSAA is off (main) |
| 2 | Graphics API | Partial | RT64: D3D12 and Vulkan (`api` setting); graphics card choice (`gpu` setting) | NVIDIA and Intel checks |
| 3 | Display and window | Partial | Windowed and fullscreen (F11, Alt+Enter), frame rate original (30) or interpolated to the display | Monitor picker by name, VRR and HDR not checked |
| 4 | Resolution scaling | Partial | Render resolution that follows the window, 1x, 2x | A fixed 4x and 8x choice; output filter choice |
| 5 | Widescreen | Partial | `aspect = expand`: wider 3D view, HUD and menus kept in the 4:3 centre; LEVEL COMPLETE, pak, credit and cutscene screens drawn 4:3 | A check of every level at 21:9 and 32:9 (the widescreen level chain reached every level end at 16:9 with 0 problem log lines); FOV slider |
| 9 | Save files | Partial | Controller Pak as a standard 32 KB pak file, written block by block in place; a failed block write is undone on disk too, else the whole image is written through a temporary file and a rename (main, test switch `SP_PAK_FAIL`) | A kill-during-save test; 3 backups; the temporary file is not flushed to disk before the rename (a power cut can damage the pak) |
| 10 | Controllers | Partial | Up to 4 gamepads (SDL2), twin-stick or N64 layout, inverted look, turn and look speed, keyboard and mouse play (mouse capture, aim, mouse buttons), rebinding in the CONTROLS page and in `settings.cfg`, rumble from the game's pulses (felt by the user, wired and wireless, 2026-12-01); hot-plug handled in code | Stick deadzone setting; hot-plug and the CONTROLS page not checked by hand with a real pad and mouse |
| 11 | Optimizations | Partial | Frame interpolation option; FPS counter (game frames and pictures shown; "Shown" counts successful presents only, main) | Frame-time graph; 99th percentile measured |
| 14 | Disc handling | Partial | `.z64`, `.n64`, `.v64` and zipped ROMs; an XXH3-64 check of the ROM with a "Wrong ROM" message (it names the SHA-1); a ROM copy that could not be saved (disk full) now gives a message instead of a crash at start (main); RecompLauncher matches CRC32; a RecompLauncher setup step (`--prepare`) checks the ROM once, keeps a copy and tells Easy Setup when the ROM is wrong, so Play needs only the kept copy (branch `recomplauncher-setup`, for the release after v0.2.1) | Distinct messages for a bad dump and a modified dump |
| 15 | Logging and crashes | Partial | Crash handler (`sp_crash.cpp`): exception and stack to stderr (names only with the `.pdb`, which releases do not ship); one lock for all DbgHelp use and a watchdog that ends a stuck report with exit code 4 (main); `southpark.log` and `.prev.log` | Minidump and a crash dialog with the folder; "Open log folder"; `release/README.txt` lists exit codes 0, 1 and 3 but not 4 |
| 16 | Regression tests | Partial | `SP_PAD_SCRIPT`, `SP_MENU_SCRIPT`, `SP_AUTOPLAY`, `SP_PAD_RECORD`, `SP_PAK_FAIL` (main), `tools/tour.sh`, `soak.sh`, `chain.sh`, `savetest.sh`, `keytest.ps1`, screenshots | A golden-image compare tool; a frame-time check |
| 17 | Config versioning | Partial | A `settings.cfg` that exists but cannot be read is kept, not overwritten with defaults; menu saves write only the changed keys (main) | A version line in `settings.cfg`, migration with a backup, clamping on load |
| 18 | Licences | Partial | GPL-3.0 `LICENSE`; the release packs a `licenses/` folder (GPL-3.0, N64Recomp, RT64, SDL2, miniz, o1heap, and CC BY-SA 3.0 / 4.0 for the controller picture); `release/README.txt` names them | Licence texts for the DirectX Shader Compiler DLLs the release ships (`dxcompiler.dll`, `dxil.dll`) and for the libraries RT64 and N64ModernRuntime compile in (D3D12MemoryAllocator, VulkanMemoryAllocator, volk, xxHash and others: check which are linked); library versions in the list; About page |

## P1 and P2

| # | Section | Status | Have | Missing |
|---|---------|--------|------|---------|
| 6 | Anti-aliasing | Partial | MSAA 2x to 8x; a level the GPU rejects turns MSAA off, at start and in the menu (main) | FXAA or SMAA |
| 12 | Audio | Partial | Master volume; catch-up after a stall keeps left and right in order (main) | Music and effects volumes, device picker |
| 13 | Quality-of-life | Partial | Quit game in the menu | `skip_intro = after_first` (P0 in the checklist; scripted runs press Start at 36, 41 and 47 s to get past the logos); a screenshot key |
| 19 | Packaging and updates | Done | RecompLauncher catalog entry, Windows zip, `tools/pkgtest.ps1` (13/13 for v0.2.1) | VirusTotal scan of v0.2.0 and v0.2.1 |
| 20 | Linux and Steam Deck | None | — | A Linux build (Windows only so far) |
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

1. A full play-through by hand (the README's open item), with a real pad and mouse on the CONTROLS page.
2. Publish v0.2.1 (zips, notes and package test done; the "(main)" items ship in it); scan it and v0.2.0 on
   VirusTotal. The v0.2.1 exe is 1/60 on VirusTotal (Microsoft Defender, Wacatac.B!ml); a false-positive
   report was sent to Microsoft on 2026-12-09: publish after it is cleared.
2a. Merge the RecompLauncher setup step (branch `recomplauncher-setup`) for the next release; check Free Up
   Space and an update rerun in RecompLauncher itself.
3. The open review finding (Return repeat after a focus change), with real-key tests.
4. Licences (18, P0): add the texts for the DXC DLLs and for every library linked in from RT64 and N64ModernRuntime.
5. `skip_intro = after_first` (13).
6. Config versioning (17): a version line and migration.
7. Crash reports (15): minidump and a dialog next to the stack trace.
8. Save safety (9): flush the temporary pak file before the rename, a kill-during-save test, then 3 backups.
9. Menu (1): Undo changes and Reset to defaults for the whole menu.
10. Widescreen check (5): every level at 21:9 and 32:9.
11. Golden-image tests (16, medium): the tour route with screenshots compared against stored ones.
