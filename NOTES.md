# South Park (N64) static recompilation — working notes

ROM: `South Park (USA).z64`, big-endian, 16 MB, ID `NDTE` v0,
SHA-1 `42D7350D1F9040C5546F481C4D650B99A23AADBC`, XXH3-64 `0x79EF0861E009BE64`.
Iguana / Acclaim, Turok 2 engine.

## Resume here (2026-12-15 evening, owner decisions built)

- Local `main` holds everything since v0.3.0 (list, reviews and owner steps: `work/release-next-contents.md`;
  draft notes: `work/release-notes-draft.md`; hand-test sheet: `work/hand-test-controllers.md`; `work/` is not
  tracked). Last commit before this note: 64e6e31. Nothing pushed, tagged or released.
- GitHub `main` has 6207074 "Add .recomp.json for recomp.board" (the owner's), not in local `main`: merge it before
  the next push.
- Reviews: on 2026-12-15 Codex was not called (owner's order); every commit of that day has a Claude review
  (code-review-gatekeeper, opus) and owes a Codex pass, as do e7a539c and 64492f1 from 2026-12-12.
- Owner decisions built in the evening: Copy log about 56 KB (7e9b258); monitor default `primary` (ee2821d);
  DXC v1.10.2611 DLL pair via `tools/fetch_dxc.py` (bdb9fbe); dead zone rescale (fbcb91d); stack-overflow dump
  and crash box (00cac1b); `wip/settings-version` merged (64e6e31). Achievements stay held on their branch.
- Set-up after pulling: `python tools/fetch_dxc.py` (32.5 MB, SHA-256 checked) and reconfigure `build` and
  `build-br` once (`cmake -S . -B build`, `cmake -S . -B build-br`, inside the Build Tools environment): new
  source files and the DXC folder are read at configure time. release.py refuses any other DXC pair.
- Test aids: `SP_CRASH_AT=ms` (write to address 0) or `ms,overflow` (stack overflow), `SP_PAD_UNPLUG_AT=ms`,
  SP_MENU_SCRIPT step `shot` (F12), `SP_MONITOR=<value>` (overrides the monitor setting; the test scripts set
  `auto` so their windows stay on the 3440x1440 monitor), `SP_NOCRASHBOX`, `SP_CRASHBOX_TEST=<file>` (the crash
  box writes its text there). `SP_MENU_SCRIPT` never writes the clipboard; `SP_NOPAD` or `SP_NOACTIVATE` runs,
  and runs whose log is redirected, show no crash box. `SP_CRASHBOX_TEST` takes the box's text in an `SP_NOPAD` or
  `SP_NOACTIVATE` run, but only when the game writes its own log: with the log redirected there is no text.
- Decided 2026-12-15: the owner accepted the Microsoft terms of `dxil.dll` (DXC v1.10.2611). The next release
  ships it with `licenses/DXC-LICENSE-MS.txt` in the zip's `licenses` folder (release.py packs the folder and
  fails if `licenses/third-party.txt` names a text it did not pack); README.txt and README.br.txt name the file.
- Open for the owner: a hand test of the new pad, monitor, Copy log and crash items (sheet; the settings version migration was tested in scratch folders only).
- Tests never use the real `build/userdata` for saves: closing the menu saves settings.cfg, and
  a scripted run can write the pak. Scripted runs use `--data <scratch folder>`: the tools/ scripts use
  `shots/data-<name>`, fresh each run (tools/savetest.sh keeps `shots/data-savetest-<program>` between its
  runs). So since 2026-12-15 scripted runs use default settings, not those in build/userdata (msaa 8 there):
  perf.sh and fpscheck.ps1 numbers from before are not comparable.

## Status

- 2026-11-30: boots and runs through logos, intro, title, main menu, Select Kid, the
  Story Mode opening cutscene and into level 1 (HUD, pause menu). Verified by scripted
  input and screenshots (`shots/`), one 146-second run. No crash in that run.
- Also verified by script (2026-11-30): Options screen, Enter Cheat screen, and a
  2-player split-screen multiplayer match with pause menu (`SP_PORTS=2`).
- Soak (2026-11-30): `tools/soak.sh 480 1`, 8 minutes of random input in level 1.
  No crash, no stall, score rose to 40.
- Level tour (2026-11-30, `tools/tour.sh`, level select cheat): all 19 level-select steps
  after level 1 load and run in 4:3, 30 s of random play each (`shots/t43/`,
  `shots/toursheet*.png`). 0 crashes, 0 stalls, 0 missing functions, pictures look right,
  cutscenes play. Widescreen tour (`shots/tws/`, `shots/wsheet*.png`): 0 problem lines in
  19 minutes, pictures look right; the script lost step after a cutscene, so it did not
  reach every level. Levels were entered, not finished.
- Audio verified by capture, not by ear: `SP_AUDIO_DUMP=file` + `tools/audiocheck.py`.
  70 s run gave 69.5 s of 22050 Hz stereo, sane levels, no clipping, no click jumps.
  Logos are silent for the first 16 s.
- User play check (2026-11-30): level 1 cleared by play, and the save after it works.
- Checks on 2026-12-01 (scripted, 0 problem lines each):
  - Vulkan (`--set api=vulkan`): title, level 1 and the settings menu draw right (`shots/vksheet.png`).
  - Big Picture start (`RECOMPLAUNCHER_MODE=bigpicture`): 3440x1440 fullscreen, the settings menu
    shows Window mode = Fullscreen and draws right there (`shots/bpsheet.png`).
  - 4 players (`SP_PORTS=4`): Multiplayer > START GAME gives a 4-way split, the timer runs, the
    pause menu opens (`shots/mpsheet.png`). 3 players (`SP_PORTS=3`): 3 views (`shots/mp3sheet.png`).
    Menu path: main menu, 50 ms DOWN, A (Multiplayer; cursor starts on START GAME), A, A (the
    Rumble Pak notice), then the match. Only port 1 was driven.
  - Rumble. User report (2026-12-01): no rumble felt. Cause: the game sets strength by pulse
    density. `func_0022D1B0` runs 60 times a second and either starts or stops the motor
    (accumulator at +0xE0 of the player's rumble block against the float at 0x800A81A0; only
    in game mode 13 and when +0xD4 is set). Measured with `SP_TRACE_RUMBLE=1`: walking gives
    one 17 ms "on" every 400 ms, stronger effects 2 or 3 pulses close together. A gamepad
    motor does not move in 17 ms. `set_rumble` (`main.cpp`) now turns the pulses into a level
    (rise per pulse, about 110 ms fall, at least 45 % on a pulse), drives both motors, refreshes
    every 120 ms with a 300 ms limit, and logs once if SDL refuses rumble. The first 8 "on"
    requests go to the log. Trigger: the player taking damage (health 100 to 77 with red
    flashes at the pulse times, `shots/rmsheet.png`); walking gives none. The user's own
    sessions logged 0 requests, so whether they were hit is open. The settings menu has a
    "Test rumble" row: half a second on every gamepad, outcome in the log (SDL said "sent" for
    the user's Xbox One pad). Gamepads are opened even with `SP_NOPAD`, so scripted runs can
    rumble a connected pad. Not yet felt on a real gamepad. Port 1 reports a Controller Pak
    and a Rumble Pak at once.
- Work on 2026-12-01, RELEASED as v0.1.1 the same day (tag at 6aa44f9, Latest; Windows zip
  sha256 8422b145..., VirusTotal 0 of 66, program 0 of 69). Listed in the RecompLauncher catalog
  as `south-park-recomp` (https://recomplauncher.com/game/south-park-recomp); the README badge
  links there.
  - Level chain. `SP_AUTOPLAY="start_ms,play_ms,levels"` (`main.cpp`) drives the game with no
    player: in gameplay (mode 13, no menu) it waits, then asks for the game's own level end
    (`sp::level_end_request`, served in `osSpTaskStartGo_sp`); elsewhere it presses START and A
    in turn; on the save question and the pak screen it goes to row 2 (NO / EXIT).
    `tools/chain.sh LEVELS [play_ms] [total_s] [shot_step]`. Result: 89 level ends in 1150 s,
    0 problem lines; the end credits were reached twice (game mode 15 at 432 s and 901 s) and the
    story restarted in between (modes 10 main menu, 11 Select Kid, 12 load, 14 level complete).
    The story is 32 level ends long: episode stages with a town defence stage between them.
    Stages were ended by force, not played. `shots/chainsheet.png`.
  - Open menus: 0x800CC4B0 points at the top menu block; +0x00 top half = cursor row, +0x14 =
    row count, +0x18 = table address (0x00415DD0 LEVEL COMPLETE, 0x00416EE8 unlock box,
    0x00416A60 save question: question / yes / no, 0x00415EA0 pak screen: SAVE / DELETE /
    EXIT); 0x800CC4C0 is the menu depth. `SP_AUTOPLAY_DUMP=1` prints a menu's words and text.
  - Pause under the settings menu. `ultramodern_hold_retrace` (events.cpp, in the runtime
    patch) holds back the retrace message, so the main loop and scheduler stand still.
    `RT64Context::update_screen` draws the last display list again each VI. The menu is not in
    that list: `sp_menu_draw.cpp` draws it on the CPU at the window's size, and `sp_overlay.cpp`
    lays it over each picture through RT64's render hooks (no change in lib/). RT64 shows a
    picture only when the game's part of it changed, so the redraw flips `lastScreenHash`.
    Only the FPS counter is still put into the game's list. `sp::stall_reset` keeps the stall detector quiet on resume. Checked: frozen frame,
    moving cursor, play resumes (`shots/pssheet.png`). Sound during the pause was not heard.
    A menu that is not shown within 700 ms lets the game run again; a minimized window does not count.
  - Zipped ROMs: `--rom file.zip` takes the first .z64/.n64/.v64 of 1 to 64 MB out with miniz
    to `<data>/rom_from_zip.tmp`, selects it, deletes it. A zip with no ROM exits 3. The
    launcher file lists zip; RecompLauncher's own check of a zipped ROM was not tried.
  - Save over a note and delete a note work on a test pak (`tools/savetest.sh over`, `delete`;
    `shots/ovsheet.png`, `shots/dlsheet.png`). The user's own pak was put back
    (`controllerpak.user.mpk` is the copy).
  - Remapping: settings `key_*` (18, keyboard, SDL key names, up to 4 each) and `pad_*` (A, B,
    Z, Start, L, R; SDL gamepad names). `build_bindings` in `main.cpp`; unknown names are
    logged and left out. RecompLauncher shows the keyboard keys (bindings setting).
    `tools/keytest.ps1` presses real keys in the focused window: with `key_a=p`, P skipped the
    intro and opened Options, S moved the cursor (`shots/keysheet.png`). Arrow keys in that
    test need the extended-key flag, so it uses S. Gamepad rebinding was not tried on a pad.
  - `framerate = display`: `tools/fpscheck.ps1` (Windows PowerShell 5) counts distinct window
    grabs while the camera turns: original 29.5 per second, display 90.8 per second at 120
    grabs per second on the 120 Hz monitor. 4 pictures in display mode look right
    (`shots/fdsheet.png`).
  - `SP_NOPAD` no longer opens gamepads, so scripted runs neither read nor shake a pad.
  - Seen, not looked into: the Chef cutscene shows a black band across the picture in two
    captures (`shots/chainsheet.png`, around 334 s and 442 s).
- Rumble, user report 2026-12-01 morning: the pad rumbles on hits when wired, not when
  wireless (Xbox Series X Controller). "Test rumble" (one 500 ms command) shakes on both.
  Reading: the level code sent a new strength on nearly every 17 ms frame; a wireless pad
  queues them and the last, "off", wins. `set_rumble` now sends on "on" frames only, at
  most one command per 100 ms (sooner for a clearly stronger effect), each 220 ms long, and
  never sends "off" (SDL ends the command). Not yet confirmed wireless.
  Rumble comes from throws as well as hits. Diagnostics: "Test rumble" dumps the game's
  rumble state; every 10 s of gameplay one `rumble state` line goes to the log (40 at most).
  Controller blocks: 0x800E3C60 + n * 0x250; player 1's is 0x800E3EB0 (+0x00 present, +0x04
  channel byte, +0xD4 rumble enabled, +0xD8 active in a level).
- Rumble, second finding (2026-12-01): in the user's sessions the game's "active" switch
  (+0xD8 of the controller blocks, 0x800E3EB0 + n * 0x230; set for all four by
  `func_0022D3DC(flag)`) stayed 0 through 60 s and more of play, so `func_0022D1B0` never
  started the motor: 0 "on" requests in the log. That, not the wireless link, is why hits
  gave nothing; the wired session only rumbled after the switch came on at 182 s. In scripted
  runs the game clears the switch when a pausing menu opens (level card, pause) and sets it
  when that menu closes. Why it stays off in the user's play is not found. Guard in
  `get_input`: an enabled block that is inactive for 3 s of real gameplay (mode 13, menu depth
  0, 0x800CD360 = 0) is switched on. Every change of the switch is logged (`rumble active`,
  `rumble switched active by the port`). The guard also fires in the opening cutscene.
  CONFIRMED by the user (2026-12-01): throws and hits rumble, wired and wireless.
- Player report on v0.1.0 (2026-12-01, RecompLauncher): "Minor graphical glitches throughout
  some levels", Windows, no details. Survey: `tools/chain.sh 34 6000 560 6` in a 1600x900
  window, 71 pictures each in 4:3 (`shots/gl43/`, `shots/gl*.png`) and widescreen
  (`shots/gw*.png`). 4:3: nothing wrong found at that size. Widescreen: after every level the
  LEVEL COMPLETE, TOWN SAVED, unlock box and save question screens (game mode 14) showed the
  main-menu town and a black strip beside their 4:3 picture: the picture is laid over a 3D
  scene it is meant to hide. Fix: `wide_now` in `main.cpp`; modes 14 and 15 (credits) are
  drawn 4:3 even with `aspect = expand` (`update_gfx` switches the graphics config on the mode
  change). Checked: `shots/gfix.png`. One or two dim frames at each switch still show the old
  shape. Not known: whether the player used widescreen, or meant something else.
  Candidates not judged: the Chef cutscene has a black bar across the counter (may be a tray
  rail); in widescreen, cutscene sets end at the 4:3 edges (Chef: a green wedge at the left).
- Codex review before v0.1.1 (2026-12-01, range v0.1.0..HEAD, verdict "fix first"). Fixed:
  - Pause redraw. It was racy: it only showed when the held game's last display list happened to
    target the buffer on screen (the game swaps after a retrace, which the hold withholds). Now
    the redraw waits 4 screen updates after the last list (the game's threads are then blocked),
    and `update_screen` points the VI origin at the list's real target. The target is the
    colour image in force at the list's FullSync, from the menu's own walk
    (`sp::menu::last_target`); the last one in the top-level list alone is a different buffer.
    Checked 2 runs in level 1 and 1 at the main menu: menu shown, cursor moves, play resumes.
    `SP_MENU_DEBUG=1`, `SP_MENU_GATE=n`, `SP_MENU_NO_ORIGIN=1` are test switches for this.
  - If no picture with the menu was shown for 700 ms, the game is not held (no frozen picture).
  - `pads_mutex`: gamepad handles are opened and closed on the window thread and used on the
    game thread; a pad that disconnected mid-read could leave a closed handle in use.
  - `save_settings`: keeps a comment after the value, refuses to replace a file it could not
    read, writes a temporary `settings.cfg.<pid>.<tick>.<n>.new` and renames it (since 64e6e31 under
    `settings.cfg.lock`, with a `version` line and a `.v0.bak` of an older file).
  - Zip: archives over 128 MB are refused before loading; the temporary ROM is named per process.
  - Rumble guard: each port by itself, present and enabled blocks only.
  - Display list walk: 8-byte aligned addresses only, never past the 16 MB the renderer reads;
    the redraw reads call or branch from the patched command.
  - `pad_*` cannot be bound to Back or Guide (they open the settings menu).
  Not changed: the redraw still replays the list from game memory (a retained frame would be
  the stricter design); zip extraction takes the first ROM-named member.
- After v0.1.1 (2026-12-01):
  - Widescreen cutscenes. Word 0x800B0D34 is 1 while a cutscene or intro movie plays (logos
    and intro: game modes 5 to 9; level 1 opening; the Chef cutscene) and 0 in play and menus.
    Found with RAM dumps (`SP_RAM_DUMP`, cutscene vs play) and the new `SP_WATCH=addr,addr` test
    aid (logs each change). In a 14-stage watch run it was never set in play. `update_gfx`
    draws 4:3 while it is set (read as a relaxed atomic). Checked: `shots/cutsheet.png`. Its
    only setter is in RecompiledFuncs/funcs_42.c near 6993 (Codex); not proven never set in
    play, so a level that flips to 4:3 mid-play would point here.
  - Chef cutscene black bar across the counter: not judged. No reference picture found; it may
    be the sneeze guard's top rail.
  - Motion survey: `tools/flickerhunt.sh LEVELS [total_s] [step_s] [game args]` takes 24-frame
    bursts during the level chain; `tools/flickerscore.ps1` ranks them by A, B, A pixels. 10
    stages each in widescreen and 4:3: the top scores are character animation (blinking faces,
    the snowball bob, turkeys), no frame flicker seen. Bursts are 25 ms apart in a 640x480
    window, so a fault shorter than that or only at high resolution would be missed.
- Codex bug hunt over all of src/ (2026-12-01, two follow-up Codex reviews of the fixes). Fixed:
  Controller Pak written block by block in place (was: whole 32 KB truncated and rewritten per
  32-byte block); an unreadable pak file is moved to `controllerpak.mpk.bad-<time>[-n]`, and if
  it cannot be moved it is never written (saving off until restart); a failed block write is
  undone in memory and returns PFS error 4; start-up quit no longer throws from
  `current_game.value()` or `init_saving` (runtime patch); audio FIFO count changed with
  compare-exchange, count read before the bytes left, one AI event per drained buffer;
  `main_volume`, sample rates (port and runtime) atomic; `get_graphics_config` returns a copy
  (runtime patch); F11 sets the setting under the menu lock; closing the window with the menu
  open saves; a failed menu save keeps its keys; settings temp file per process plus a read
  error check; menu stick latch per pad, erased on disconnect; Escape/F11 not bindable; the
  per-frame list scan for the debug ring only with SP_RING_DUMP/SP_TRACE/SP_MENU_DEBUG; backdrop
  grouping by one stable sort. Not changed: two game copies saving settings to one folder at
  once (not supported); the audio count can still be off by one in a rare overlap (suspected,
  no stall seen). Checked: save, over, delete on a fresh pak; damaged pak twice (two backups);
  audio capture 144.6 s in a 146 s run, no clicks in play; 34-stage widescreen chain, 0 problem
  lines; widescreen star sky full width; window close with the menu open saves.
- Player report on v0.1.1 (2026-12-01): "some visual glitches with widescreen and match display
  frame rate". Found:
  - Hang. With `aspect = expand` and `framerate = display`, 1 start in about 14 froze for good
    (the game thread waits; trace ends at "dl begin" with no "dl end"). Cause in RT64
    (`WorkloadQueue::threadConfigurationUpdate`): a config change that resets framebuffers (each
    automatic 4:3 / wide switch) waited for the last interpolated batch to be presented. When no
    present was ever queued for that batch, the present thread sat in `waitForWorkloadId` for the
    stuck workload itself: a cycle. Fix (RT64 patch, design from Codex review): the present
    thread counts finished presents (`completedPresentId`); before a framebuffer reset the workload
    waits, with the config lock released, until every present queued before it has finished, then
    reads the settings, clears both interpolated counter sets and destroys the targets. No timeout.
    `setUserConfig` keeps a pending reset (`fbConfigChanged ||= discardFBs`). Shutdown ends the wait.
    Test aid `SP_ASPECT_FLIP=ms` flips the shape every ms. Stress (250 ms flips, 50 s runs): before
    7 hangs in 12 runs; after 0 in 26; window close during 100 ms flips: 9 of 9 clean exits; 4-level
    widescreen Match display chain: 4 level ends, 0 problem lines. Three Codex review rounds.
    Left as found (upstream RT64): teardown destroys the workload queue before stopping the present
    queue; the reset waits through swap chain pacing, not only the last target read.
  - Smear on near trees while turning: also at the original 30 fps (`shots/md/sheet_orig.png`).
    It is the game's low-resolution tree texture seen close, not frame interpolation. Turning
    tile interpolation off changed nothing (`sheet_base.png`, `sheet_notile.png`).
- GPU choice (2026-12-02). Both v0.1.1 picture reports came from NVIDIA users; all testing had
  been on the RX 7900 XTX. A GTX 1080 is now in the PC (plus AMD integrated graphics). Setting
  `gpu` = auto, nvidia, amd, intel, or part of the card's name (`--set gpu=...`, settings.cfg,
  RecompLauncher "Graphics card"). main.cpp passes it to RT64 as `RT64_PREFERRED_GPU` (cleared for
  auto, so an inherited value is ignored). RT64 patch: `RenderDeviceMatchesPreference` (rhi
  header); D3D12 and Vulkan rank a matching card first, then by their usual rule (video memory,
  device type). Log line: `RT64: D3D12 device: <name> (gpu setting)`. Checked: auto, nvidia,
  "gtx 1080", amd, an unknown name, on D3D12 and Vulkan: all picks right.
  On the GTX 1080: 3-level widescreen Match display survey, no visible faults, flicker scores like
  AMD; hang stress (250 ms aspect flips) 0 in 12 runs over D3D12, Vulkan, MSAA off.
  Codex review left as found: RT64's D3D12 shader-model check can continue with released pointers
  (upstream); Vulkan checks extensions only after picking, so a chosen card that lacks them stops
  start-up (set gpu = auto). The GTX 1080 is Pascal; players likely have RTX cards.
- Player video 2026-12-02 (stage 1-4, dark): flicker on the hand, a tall spike and a dashed seam
  line across the ground. Not reproduced: scripted autoplay stalls in town defence before 1-4.
  Waiting for the user's 60 fps recordings (fog level, ground, ladders) and whether Frame rate =
  Original removes it.
- Player report 2026-12-02: "geometry popping in and out ... mountains in the intro song, and all
  geometry at the periphery as I turn". Findings (level 1 camera turn, `shots/md`, `shots/rec`):
  - Only with `framerate = display`, in 4:3 and widescreen. At 30 fps: 0 A-B-A pixels.
  - On screen (ffmpeg gdigrab recording of the desktop), not a capture fault: some presented pictures
    show another camera position and a cliff segment missing (sky colour), every 2nd to 4th picture.
  - Not the game's culling: `SP_CULL_EXTRA_DEG=30` (test aid in `sp_widen_cull`) changes nothing.
  - Not RT64's camera blend or matrix split: `SP_RT64_NO_CAMERA_LERP=1` and `SP_RT64_DEPTH_FIT=1`
    (test aids in the RT64 patch) do not remove it. All model matrices come from one address
    (0x801C7088); the camera is baked into the projection (RT64 splits it).
  - The game triple buffers (0x80600000, 0x80654600, 0x806A8C00), one graphics task per frame, and
    drops to 20 fps in the forest. `SP_RT64_LOG_PRESENT=1` logs each present: the shown buffer and the
    batch target agree; RT64's rate estimate flips between 30 and 20 (`rates 30/60`, `20/60`, target
    60 on this window), batches of 2 and 3 pictures. Suspect: RT64's Display-mode pacing with this
    uneven, triple-buffered frame timing (skipped extra frames leave stale slots?). Not proven.
  - `SP_PRESENT_MODE=console|skip|early` (test aid): console removes it but also all extra frames
    (30.3 pictures per second); RT64's default is skip (57.8 per second). `enable_instant_present`
    (PresentEarly) is never called by the runtime.
  - The intro (4:3, letterboxed) shows no popping at 30 fps. Workaround for players: Frame rate =
    Original.
  - Correction: PrintWindow grabs (`tools/burst.ps1`) mislead in Match display (they showed the jumps
    even with camera blending off). Use a desktop recording: `smear_rec.sh` (ffmpeg gdigrab, scratch)
    and count holes (sky-coloured pixels for one picture between two non-sky ones). On screen, camera
    blending off (`SP_RT64_NO_CAMERA_LERP=1`) removes it: the camera blend is the cause.
  - Cause found: RT64 `matrixDecomposeViewProj` took P[2][2] from the X axis alone (vp[0][2] /
    -vp[0][3]). In 216 of 1500 camera matrices vp[0][3] is exactly 0 (camera along an axis, 16.16), the
    split was NaN and fell back to an unsplit matrix for that frame, and interpolation blended a split
    camera with an unsplit one. Near 0 the quotient is noisy: each frame rebuilds exactly (P[3][2]
    absorbs it) but consecutive frames disagree. Fix (RT64 patch): fit P[2][2] over all three axes;
    use it when it rebuilds vp within 1e-4 relative, else the old quotient, else the unsplit fallback,
    now flagged (`viewProjUnsplit`) so the projection processor never blends across it. After: 0 NaN
    splits in 7889; hole pixels on 10 s desktop recordings of the turn 71k to 230k (6 runs), before
    241k and 399k; 30 fps noise floor ~30k. Not all gone: frame 389 of `fw3` still shows a sky hole.
    Runs differ by scene (load timing) and by hits (flash, shake), so the counts are rough.
    Frame rate unchanged (58 pictures per second). Codex reviews: 3 rounds; left as found (upstream):
    a perspective camera with vp[3][3] == 0 is stored as a plain projection; an unsplit entry is not
    refreshed after a later projection MUL or ViewProj INSERT.
  - Present diagnostics (shown buffer vs batch target, slot writer stamps) were used and removed:
    batches and slots matched (3 stale slots in 600, 1 replay in 300).
  - Second hunt (2026-12-02). Measuring: gdigrab tears and undercounts. Use Desktop Duplication
    (ffmpeg `ddagrab=output_idx=1` = the Dell only; output 0 is the primary screen, never record it),
    script `turn_dda.sh` (scratch), and count holes. 10 s turn, widescreen: 30 fps ~100k hole pixels;
    Match display 1.0M to 1.9M. Showing only the last picture of each batch: ~100k (the in-between
    picture is the odd one). Camera blend off: 0.55M to 0.8M; object blend off: 0.85M to 0.96M; both
    off: 51k. Frame pairing and weights are right (prev = N-1, weights 0.5 and 1.0).
  - Found: the landscape shares one placement matrix (scale -0.35, about 60 distinct static object
    matrices per frame); one-to-one transform matching paired newly visible pieces with other objects.
  - Tried, not proven, kept out of the build in `patches/wip-popping-experiments.patch` (apply on
    top of `patches/rt64.patch`): world-space camera eye blend (`SP_RT64_EYE_LERP`), exact-matrix
    match pass with reuse, 150-unit match distance limit, plus test switches (NO_WORLD_LERP,
    NO_DECOMPOSE, NOTILE, ONLY_LAST, LOG_TRIS). Best runs 0.41M to 0.64M, others no better.
    Not it: tile blend, entry-by-entry object blend, wider game culling (+30 degrees), RT64 culling
    (G_CULLDL is a TODO in RT64, nothing is culled).
  - Measurement flaw found last: in these runs turkeys hit the player (health 100 to 93), and each hit
    shakes the camera. Match display blends between shake positions, which the A-B-A and hole counters
    score as faults; 30 fps does not. A clean test needs a run without hits (player health address
    to freeze, or a spot without enemies) before judging the experiments.
  - Hit-free (`SP_CHEATS=1 SP_CHEATS_ON=1`, the `assman` invincibility; health stays 100): 30 fps
    141k, Match display 1.13M and 1.15M; experiments 0.74M to 1.18M: no clear gain.
  - The A-B-A and hole counters are biased: at 30 fps each picture repeats, so a pixel cannot change
    and change back over 3 grabs; with Match display every picture is new and a forest of similar
    trees sweeping past makes that pattern by itself. Only Match display builds compare fairly with
    each other. Judge by eye at the problem spots instead.
  - Route recorder for that (main.cpp): `SP_PAD_RECORD=file` writes controller 1's final state on
    each change as `#read:BUTTONS@x,y` (counted in controller reads, about 59 per second);
    `SP_PAD_SCRIPT_FILE=file` replays it (`//` comments allowed; `#n` and `@x,y` also work in
    SP_PAD_SCRIPT). Checked: a scripted route recorded and replayed reached the same spot and view.
    Record with invincibility on, from start-up, without opening the settings menu.
  - User route 1 (2026-12-03, 21.5 min, read-based, with video `LEVEL 3.mp4` of stage 1-3): replays
    diverged (Kyle picked once, Cartman once; then into the Options screen). The game reads the pad at
    the VI rate (about 59 reads per second against 20 to 30 game frames), so read counts drift. Also,
    the user's session saved to the pak: replays need the pak from before (copy of
    `controllerpak.user.mpk`; the user's newest pak is `controllerpak.user3.mpk`, put back after).
  - Recorder now writes `!frame:` steps: game frames = graphics tasks the game submitted
    (`sp::gfx_tasks`, counted in osSpTaskStartGo_sp). A walking route replayed twice ends near, not on,
    the original spot (the game likely scales movement by frame time), so long routes drift; keep
    routes short and start them from a level start (level select cheat).
  - Video `LEVEL 3.mp4` at 122.6 s (score 24940, the cave): the green slope and purple sky on the right
    vanish for one frame while the camera barely moves. A popping candidate to check in a replay.
  - Videos `LEVEL 1/2/3.mp4` (2026-12-03): most jumps are game effects (throw flash with a blue ring,
    hit flashes, dust, turkeys at the camera). Real: `LEVEL 2.mp4` 487.9 s (score 22020, end of 1-2,
    snowy canyon): a flat grey, untextured ground polygon for 1 to 2 frames (fog colour: likely the
    "fog flicker"). Stage 1-3 start, 12 s of turning in Match display: no fault in 120 sampled frames.
  - Test aid `--set start=E-S` (main.cpp `apply_start`, setting `start`): switches the level select
    cheat on and, once Story Mode gameplay runs (mode 13, no menu, no cutscene, 3 s), opens the pause
    menu, LEVEL SELECT, presses NEXT LEVEL until 0x800C4200/0x800C4204 show the target (they follow
    the cursor at once), then GO BACK. The level card is left to the player. Level select order:
    1-1, 1-2, 1-3, 1-4, town defence, 2-1, town defence, 2-2, 2-3, town defence, 3-1, town defence,
    3-2 (measured with `tools/tour.sh 1 12`). Checked: start=1-4 and start=1-2 from a new game.
    Do not press buttons while it drives the menu (a stray A hit PREVIOUS LEVEL in a test).
- Controls (2026-12-05, user request: full pad mapping, keyboard and mouse, a controls page with
  a gamepad picture). Branch `controls-mapping`, built in its own worktree.
  - Settings: all 14 N64 buttons bindable on the pad (`pad_c_*`, `pad_d_*` added; defaults keep the
    old layout: C from a stick, D from the D-pad). `pad_stick` / `pad_c_stick` = auto | left | right
    | none; auto follows `sticks` (`sp::resolved_pad_stick`). The main page's "Gamepad sticks" row sets
    both back to auto and shows "Custom" when they are not. Mouse: `mouse` (on), `mouse_sensitivity`
    (1..100, 50), `mouse_invert_y`, `mouse_left/_middle/_right` = one N64 action (z, a, r) or none.
  - `build_bindings` runs again on every change from the menu, under `pads_mutex` (get_input reads
    the tables on the game thread under the same lock). Mouse values reach the game thread as atomics.
  - Game menus (word 0x800CC4C0 != 0): pad A, B, Start, D-pad and either stick are fixed; bindings
    whose source is one of those buttons are skipped there; other bindings still apply. Mouse motion
    and buttons are ignored in game menus.
  - Mouse: a click in the focused window (settings menu closed, mouse on) turns on SDL relative mode;
    that click does not reach the game. Motion accumulates in `mouse_dx/dy` (window thread) and
    get_input (port 1) turns it into stick deflection: d * sensitivity * 0.0015 plus 0.08 past the
    dead zone, averaged with the previous read, added after invert_look (mouse up looks up). Escape,
    focus loss, the settings menu opening and mouse = off release it.
  - History from here to "Modern look": v0.3.8 replaced the drawing (`sp_menu_draw.cpp`, on the CPU at
    window size; see "Pause under the settings menu"). The strips carry only the FPS counter now.
    `draw_art`, the picture at 0xC50000..0xCA78A0, `round_rect` and `draw_panel` are gone, and the
    page is called Remap controls.
    Still true: what the rows do, the capture rules, `pad_items`, and the picture's source and licence.
  - CONTROLS page (`sp_menu.cpp`, `page == 1`): view switch row, then items, then Reset and Back.
    Gamepad view: a controller picture (below; first version was fillrects and discs),
    18 labels on leader lines (Back is shown, fixed). Left / Right
    cycles a control's action (Nothing, A .. D-pad right); OK then another button swaps the two
    (`capture_pad`); sticks cycle aim / move / nothing and the other stick takes the old role.
    Keyboard view: 18 key rows (OK then a key: that key alone, removed from other actions;
    `capture_key`; a mouse button clicked instead takes the action too: `capture_mouse`) and 6 mouse rows. While it waits, main.cpp passes the next key / pad button /
    trigger to the menu; Escape, Back or Guide cancels. Strips: 64 now (0xC10000..0xC50000; the picture follows them); the
    Writer stops before the strips (list area 0xC00000..0xC10000); long lines are split into
    strips side by side (`text_width`, GDI).
  - `SP_MENU_SCRIPT` takes `pad=NAME` and `key=NAME` (SDL names) for the capture steps.
  - Picture (user request, same day): the drawn gamepad was replaced by a stock controller picture,
    "360 controller.svg" by Alphathon (Wikimedia Commons, CC BY-SA 3.0; labels and Guide logo
    removed; the adaptation is CC BY-SA 4.0). Source in `art/` (svg + 2000x925 png render), credit in
    `art/README.md`, `README.md`, `release/README.txt`; licence texts in `licenses/` (packed by
    `tools/release.py`, with `art/README.md` as `licenses/controller-picture.txt`). Do not name the
    maker in program text. `tools/mkcontrollerart.py` (Pillow) makes `src/sp_controller_art.inc`:
    flood fill of the outside from the border (a barrier over the D-pad ring, whose white band joins
    inside and outside), crop x 425..1575, y 108..815, 540x332 texels, RGBA 5551 run-length coded,
    outside alpha 0 (16-bit colour cannot match the panel colour). Unpacked once to physical
    0xC50000..0xCA78A0. `draw_art` loads 64x32 tiles (4 KB TMEM) and draws 63x31 of each, so bilinear
    filtering has its neighbour at every seam; 196 layout units wide at x 142, centred on y 158.
    `pad_items` hold centres and ring radii in svg units (`art_layout`). Leader lines stop at the
    control's edge; the selected control gets a ring in the accent colour.
  - Modern look (user request "make it more modern", same day; both menu pages): `look::` colours
    in `sp_menu.cpp` (opaque dark panel 24,26,36; one accent 64,150,255; muted and faint greys).
    `round_rect` builds rounded rectangles from whole-pixel rows (no overlapping pieces, so see-through
    colours stay even); `draw_panel` (shadow, panel, title top left, divider), `draw_focus` (soft
    accent pill and a solid marker). CONTROLS page: the view switch is a two-segment control at the
    top right; Reset and Back are buttons; footer divider and note. Main page row "Controls..." is now
    "Controls" with a ">" value; Quit game in soft red. The panel was 246 alpha at first: the game's
    menu sign showed through in widescreen, so it is opaque. Checked: `shots/m_*.png` (4:3),
    `shots/mx_*.png` (widescreen), `shots/ms_12.png` (640x480).
  - Action names (user request, same day): the page shows what a button does, not its N64 name
    (`action_label` in `sp_menu.cpp`). Source: the game's manual, scan "South Park (USA).pdf" in the
    archive.org item Nintendo64Manuals_201812, control diagrams on manual pages 9 and 10:
    A next kid/gadget, B previous, Z fire gadget, R jump, L not labelled, Start pause, D-pad toggles
    primary/secondary fire and the sniper chicken's zoom. TO-ROCK (game default, "Turok"): stick
    looks and turns, C up/down move forward/back, C left/right sidestep. BROWN-EYE: stick moves and
    turns, C up looks DOWN, C down looks UP, C left/right sidestep.
  - CONTROL TYPE in RAM: byte 0x800CD240 (0 TO-ROCK, 1 BROWN-EYE) for player 1; found with
    SP_RAM_DUMP on the Options screen, toggled 3 times (`shots/opt_sheet.png`, `tools/ramdiff.py`).
    Players 2 to 4: not found (0x800CD241 is the index of the controller that pressed A or Start,
    per Codex's trace in funcs_51.c), so they count as TO-ROCK. `sp::control_type(port)` in
    `sp_game.h`; the game writes the byte with a plain store, the port reads it relaxed (one byte).
  - Because of it, get_input: invert_look flips the stick only in TO-ROCK; in BROWN-EYE (the stick
    walks there) it swaps C up and C down (after the mouse buttons, so a click bound to C up swaps
    too). Mouse up/down: the stick in TO-ROCK; in BROWN-EYE it adds up and presses C up / C down one
    step at a time (the manual: the head stays where it was looked). Not tried in play.
  - Codex review of the action names: 6 findings, all handled (players 2-4 byte, mouse click swap order,
    slow BROWN-EYE mouse, label widths, kid/gadget and zoom wording; the plain-store byte read is kept).
  - Checked by script: TO-ROCK and BROWN-EYE labels on both views (`shots/act_*.png`, `shots/be_*.png`).
  - Turn and look speed (user request, same day): `turn_sensitivity`, `look_sensitivity` (10..200 %,
    100), rows "Turn speed" / "Look speed" on the main settings page (now 15 rows, pitch 16.4),
    launcher sliders. get_input scales the pad and keyboard stick right after the pad block, gameplay
    only: x always, y for player 1 in TO-ROCK only. Only the part past the game's dead zone (magnitude
    5 of 80, funcs_13.c) is scaled, so 10 % still moves; at 100 % nothing is touched. ultramodern
    `convert_to_n64_range` caps the stick at magnitude 1 (about 82 N64 units) and the game clamps
    each axis to +-80 (funcs_13.c, per Codex), so a faster top speed is not possible from the port.
    Codex review: 6 findings handled (dead zone, default untouched, per-axis clamp noted, player 1
    only for look, menu steps, wording).
  - Checked by script (1600x900 window, `shots/d43_*.png` 4:3 at the logos, `shots/w_*.png`
    widescreen main menu): page fits the 4:3 centre in both; swap LB/RB, a stick role change and
    key_a = p were written to settings.cfg. NOT checked: a real gamepad, a real mouse, capture
    and release, game-menu fixed buttons with a remapped pad.
- User report 2026-12-05 (controls test build, Frame rate = Match display, Picture shape = 4:3): "visual
  glitches" in the intro movie, at the kids at the bus stop and Mr. Garrison with the bus: uneven /
  stuttering motion, and flicker or black frames.
  - Found: stutter in Match display only. The intro runs a steady 20 fps (RT64 rate 20 on every frame,
    present events every 50.0 ms), so each game frame should give 3 pictures at 60 Hz. RT64 gave 3, 3, 2:
    one refresh in 9 repeated a picture, a judder about 7 times a second. Cause: `frameReduction` in
    `WorkloadQueue::threadLoop`. It was set whenever the workload had to wait for the present queue to
    free an interpolated target, and then cut one picture from the next frame. The game triple-buffers,
    so its next display list always arrives while the previous frame's pictures are still on their way:
    the wait is normal here and the cut repeats forever. Fix (RT64 patch): the wait no longer cuts
    pictures; the dead reduction code is gone. The wait itself and the time-budget skip stay.
    Codex review: target vector growth now holds `interpolatedMutex` (the present queue reads a slot under
    it; growth could move slots under it, likelier now that 3-picture batches follow 2-picture ones).
  - Measured (temporary logs `[rt64f]`/`[rt64p]`, removed): before, batches 3, 3, 2 and present gaps of 1 to
    46 ms; after, every batch 3 and 3571 of 3600 presents 16.7 ms apart. On screen (Desktop Duplication at
    120 fps, output 1 only, the bus front edge per picture): before 9 double steps in 120 pictures, after
    none on D3D12 4:3, D3D12 widescreen and Vulkan. Original rate is unchanged (one ~37 px step per game
    frame). Clip: `shots/intro_stutter_before_after.mp4` (top before, bottom after, half speed; the runs are
    ~0.5 s apart).
  - Flicker / black frames: not found. Brightness per picture has no single-picture dips (the black parts
    are the movie's own fades, also at Original). A-B-A pixel counts in Match display come from animation
    and are no use here (see the bias note above). A "black wedge" from Mr. Garrison is his guitar neck
    at an angle; Original shows it too. The judder may be what read as flicker; not confirmed with the user.
  - Ruled out on the way: RT64's rate estimate (steady 20 here, so `logicalRateFromFactors` is not involved);
    present pacing (a fixed-grid pacer was tried and is not needed once the cut is gone); per-projection
    camera mapping (`matchScene` maps only the first projection of a scene and copies it to the rest; the
    intro loads three per frame, P00 1.81 / 1.70 / 1.70, but the bus edge showed no back-and-forth either
    way, so it was left as found).
  - Environment: the Dell (where test windows go) runs at 60 Hz here, the primary at 120 Hz. With RT64's
    sleep removed, presents came 8.4 ms apart: on this mixed setup vsync follows the faster screen.
    RT64's target rate is 60, from the window's monitor.
  - Checked after the fix: 6 x 50 s runs with `SP_ASPECT_FLIP=250` (4 D3D12, 2 Vulkan): 0 stalls; scripted
    run into level 1, widescreen Match display: 0 stalls, picture right. Gameplay smoothness at 30 fps was
    not measured. Codex, left as found (upstream): no hard one-batch latency bound when presentation really
    falls behind; RT64 still sleeps one target period between pictures, which on a mixed 60/120 Hz setup
    may mis-pace if the target rate is the faster screen's.
- v0.2.0 (2026-12-05): controls page, full pad mapping, mouse play, turn/look speed, modern menu
  look, Match display intro fix. `version_string` 0.2.0; zips from `tools/release.sh` (hashes in the
  release notes, `dist/notes_v0.2.0.md`), `tools/pkgtest.ps1` 13 of 13. Not VirusTotal-scanned at
  release time.
- v0.2.1 (released 2026-12-11, tag at 19220e7; VirusTotal zip 0/67, exe 0/61): the 11 fixes from the v0.2.0 Codex review and the lost graphics
  device fix (issue 1), both below. `version_string` 0.2.1; READMEs: exit codes 4 and 6 added, zipped ROMs work. Zips from `tools/release.sh`
  (hashes in `dist/notes_v0.2.1.md`), `tools/pkgtest.ps1` 13 of 13.
- v0.2.2 (packed 2026-12-11): the RecompLauncher setup step (below). `tools/pkgtest.ps1` runs the step, then
  Play without the ROM. A data folder named outside the ANSI code page crashed v0.2.1 at start (path::string());
  v0.2.2 runs. Before packing, delete `build/SouthParkRecompiled.exe` and `.ilk` and build: the incremental
  link leaves old pieces in the program. Free Up Space cannot be tested on a local build (RecompLauncher
  never offers it there): check it on the released build.
- Not verified: gamepad rebinding on a pad, sound during the pause,
  frame pacing by eye, a full play-through by hand.
- Lighting may differ from hardware: the Acclaim F3DEX2 build is treated as plain F3DEX2.
- Controller Pak: port 1 has a file-backed pak (`src/sp_pak.cpp`,
  `build/userdata/controllerpak.mpk`, standard 32 KB image, created formatted). The game's
  recompiled osPfs code runs on top of `__osContRamRead/Write`. With it the game shows
  "Start New Game / Load Saved Game". `SP_NOPAK=1` removes the pak.
- Save and load VERIFIED (2026-11-30, `tools/savetest.sh`), 0 problem lines. Save: after
  LEVEL COMPLETE the game asks "do you want to save?", opens its pak screen (123 pages
  free, 2 needed), "save new note?" (cursor starts on NO), "note saved successfully";
  the file then holds note 1 (game code NDTE, company 51, pages 5 and 6). Load, in a new
  process: Story Mode > Load Saved Game > LOAD > note 1 > "note loaded successfully" >
  Episode 1 Stage 2 card > gameplay in stage 2. The level end was forced (below), not
  played. A pak with the test note was kept as `build/userdata/controllerpak.savetest.mpk`;
  the live pak was put back to empty. (Since 2026-12-15 savetest.sh uses a scratch folder.)
- Level end flow: `func_004078AC(player)` (player struct pointer at 0x800CBE68) fills the
  result variables (0x80103698..0x80103750) and asks for game mode 14. Mode request:
  `func_00209B5C(0x800C2760, mode)` writes the mode to 0x800CD344 and 2 to half
  0x800CD348. Mode table at 0x002AB6D0, 3 handlers per mode. Mode 14 is LEVEL COMPLETE
  (menu 0x00415DD0, START runs `func_004073C8`), which opens the unlock box (menu
  0x00416EE8) or "do you want to save?" (menu 0x00416A60) through `func_0040F028`.
  A bare mode 14 request skips the set-up and crashes on START (null 0x801036E4).
  Test aids: `SP_LEVEL_END=ms` calls `func_004078AC` once (gameplay only);
  `SP_POKE="ms:addr:size:value;..."` writes game memory once (hex addr and value).
- Menu path from boot (pad script times): START at 36, 41, 47 s (logos), A at 53 s (skips
  the intro), START at 59 s (title), then the main menu. A = Story Mode. In the main and
  Story Mode menus a 100 ms stick press moves 2 rows; use 50 ms for 1 row.
- Performance (2026-11-30, `tools/perf.sh`): level 1 holds 30.0 fps, the game's own rate,
  at 0.14 CPU cores and 225 MB. No CPU work is needed.
- Settings: `build/userdata/settings.cfg` (`src/sp_settings.cpp`), created with comments
  on first run. Keys: volume, fullscreen, msaa, resolution, aspect, framerate, sticks, invert_look, api.
  Every key also works as `--set key=value`. F11 or Alt+Enter toggles fullscreen.
- `aspect = expand` (widescreen): the 3D view fills the window, the HUD stays in the 4:3
  centre. Fixed 2026-11-30:
  - Culling. The camera set-up func_0025B68C builds a 5-point culling frustum from
    half angle = fovy * aspect * pi/360 (0x0025C114..0x0025C21C). Hook `sp_widen_cull`
    (before 0x0025C160, `src/sp_os.cpp`) widens that angle to the window shape plus 4 %.
    `sp::window_aspect` is written by the window thread; 0 means 4:3, hook does nothing.
  - Edge lines. The game frames the picture with black border fillrects (x 0..2 and
    478..480, full height). RT64 stretched the top and bottom ones but left the columns
    at the 4:3 edges. RT64 patch in `RDP::drawRect` anchors untextured rects up to 4 px
    wide and 100 px tall at x = 0 / x = width to the screen edges. HUD ratio mode is
    `Full` so the anchor is the real edge, not the 16:9 mark.
  - Star sky (title, main menu, the star screen before the title). The game draws it as a
    flat grid of about 100 identical tiles (13 x 8 or 11 x 9), one model matrix load and one
    display list call each, sized for 4:3. `widen_backdrop` (`src/sp_render.cpp`, run from
    `send_dl` in expand mode only) finds such a grid in the top-level display list and
    redirects each tile call to a stub that draws the tile, then copies shifted by the grid
    width to each side. Stubs and shifted matrices live at physical 0x800000..0xBFFFFF:
    above the game's 8 MB, below the recomp heap at 16 MB, inside RT64's 16 MB reach.
    A grid qualifies only with 40+ calls of one list, one rotation, one vertical plane,
    4+ even columns of equal size, and edges near the 4:3 picture edges (0.6..1.6 NDC).
    Tiles may be shifted a little along the wall, so columns are clusters.
    `SP_NO_BACKDROP_WIDEN=1` turns it off.
  - `SP_DL_RECTS=ms` dumps rects, scissors, viewports of the first frame after ms.
    Add `SP_DL_GEOM=1` for matrices, vertex loads, display list calls, textures.
  - `tools/memref.py` finds lui + load/store references to a data address.
  - `tools/level1.padscript` holds the menu path to level 1.
- `framerate` = 60, 120, 240 (RT64 RefreshRate::Manual, capped at the monitor rate) or display: in-between pictures, the game still runs 30. Measured on a 120 Hz screen 2026-12-21: 59.6 / 114.4 / 111 (240 capped) / 112.6 shown a second. The setting applies in gameplay only (mode 13, cutscene word 0); the intro movie (20 fps), title, menus, cutscenes and level end screens stay at their own rate (owner, 2026-12-21).

- Upstream RT64 bug, fixed here (2026-12-21): TransformProcessor::upload() did not test `frameMap.workloads[w].mapped` as process() does, so the first unmatched frame after interpolation stops uploaded worldTransforms.size() matrices from the empty lerp/prev vectors (crash in a BufferUploader thread at a level start, 2 of 4 runs). Candidate for upstream; keep on an RT64 rebase.
- Wrong-place objects with in-between pictures (owner's recordings 2026-12-21, 120 FPS: a fence across the middle of the picture, a store at the top left, for one picture): RT64 transform matching paired a newly seen model with an identical one's old place (rows of fences/houses 153.6/307.2 units apart). Temporary match log on level 1: 24,839 pairs at distance 0, ~130 at 20-100 (taken as real, not checked), 2,530 above 200 (up to 7,400). Fix in `rt64_game_frame.cpp`: no pair over 100 units (`MaxMatchDistance`, the smaller of the raw and the velocity-predicted distance) unless it stays within 10 units relative to the camera (`MaxCameraHeldDistance`); a refused object is drawn unblended. A wider game cull (10 degrees, tried and reverted the same day; 30 degrees on 12-02) does not help.
- Held arm vanished for one in-between picture while turning (owner 2026-12-21, also in builds before that day). RT64 `RigidBody::updateLinear` (AUTO) turned translation blending off for one frame when an object started moving or reversed (speed-ratio test; 627 times in a 140 s turn run) while the camera kept blending. Now always blends (`rt64_rigid_body.cpp`). The 100-unit pair limit now takes the smaller of the raw and the velocity-predicted distance (a fast reversal refused the arm's own pair). Ruled out by log: unsplit cameras (only the orthographic HUD), far pairs at the same screen place.
- Linux launcher (2026-12-27, owner's hand test of test package 9 passed on the Steam Deck): `launcher/`, SDL2 + the ImGui of RT64. `launcher/games.json` lists the
  game folders; all texts, settings and commands come from each game's `recomplauncher.json`. Choose ROM (`play.sh --prepare`), Play (closes its window, restarts
  with `--after <code>`), settings (edits `settings.cfg`), Add to Steam (.desktop file), updates (GitHub latest, asset `*-Linux-x86_64.tar.xz`, needs its
  sha256 digest; `renameat2` exchange with undo; mark `.update/swapping` while files are mixed).
  Build and test in WSL: `LAUNCHER_TEST=1 bash launcher/build.sh out`, `bash launcher/test.sh out` (22 checks, 42 scripted tests); package:
  `tools/package-linux.sh <game build> <out> <version> <launcher out>`. 5 review rounds; open: a button on 2 actions (hand-edited file) names only 1 of
  them when both lose it, and the 150 ms rule for a doubled press can fail with frames slower than 145 ms. The second copy of an answering press is ignored for 250 ms.
  The Keyboard and Gamepad pages write the same `key_*` / `pad_*` keys as the in-game menu; the gamepad list is in `launcher/games.json`, because RecompLauncher's `bindings` knows keys only. Game = v0.3.7 source built by gcc:
  audio_mixer_test 20000 lists, 0 differ; scripted run to level 1 on the Deck drawn correctly. The Vulkan "pipeline stalled" line in WSL is normal (llvmpipe).
  Not checked: ImGui with other pads, other Linux systems, Flatpak Steam. The update from test 9 to the released v0.3.7 worked on the Deck (2026-12-27; every file equal to the package).
- Linux build (USA only, test build, 2026-12-23): Ubuntu 22.04 in WSL (GCC 11, glibc 2.35), in a copy of this folder on the Linux disk with the libraries
  patched and `RecompiledFuncs/` and `rsp/` already made on Windows. Packages: build-essential cmake libsdl2-dev libx11-dev libxrandr-dev libdbus-1-dev.
  `cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && make -C build -j12 SouthParkRecompiled`, then `tools/package-linux.sh build <out> <version>`.
  POSIX parts are in `src/sp_posix.h`. A Valve gamepad in use blocks keys for 250 ms (`valve_pad_in_use`), as Steam's desktop layout sends each control
  twice; known limit: player 2 on a Valve pad also blocks the keyboard of player 1. SteamOS 3.9.5 "Add to Steam" refuses play.sh: README-LINUX.txt has a .desktop step.
- Frame rate choice (2026-12-23, owner): the menu and RecompLauncher offer Native 60 (default for a new settings.cfg) and Original 30. 60, 120, 240
  and display work from settings.cfg only: they felt sluggish, as the game reacts 30 times a second there. A file without the key stays original.
- Frame pacing (2026-12-23, issue 4): `enqueue_action` (ultramodern events.cpp) keeps the graphics queue in order; the `+ 1us` in `vi_thread_func`
  must stay, or each retrace runs twice.
- Native 60, held jump, snowball and dodgeball equal to 30 (2026-12-23): a held jump was 59.6 high (30: 52.3) and throws came every 417 ms (433). Hooks `sp_jump_hold` and
  `sp_jump_release` (state 4 of the player, USA func_002334F8, Brazil func_002335C4) and the restart rule in `sp_native60_frame`, which replaces the
  dodgeball special case described below. Measure with `SP_TRACE_STEP` (test builds).
  Weapons 2 to 8 not measured. Calculated from the code: weapon 7 fires 16.3 shots a second (30: 12.8), weapon 5 every 250 ms (267).
- Crisp HUD (2026-12-24): `sampleTextureCrisp` (rt64 `TextureSampler.hlsli`) enlarges flat textured rectangles (map, digits, letters, boards) with
  sharp edges instead of the N64 three-point filter. Off at render resolution 1x, and at 2x too: RT64 halves the scale for this 480x360 picture.
  Rules: no loops (re-spirv crashes, so `[unroll]`), and only shader constants in the outer `if`, or every 3D Vulkan shader keeps the block. After an
  edit of a `.hlsli`, touch `RasterPS.hlsl`: the build does not track includes. The map's white direction arrow is not reached (one jagged edge).
  Not measured: speed on a Steam Deck (title and boards cost most).
- Native 60 (2026-12-22, from rea\south-park-prototype): frame rate value `native`. Hook `sp_native60_frame` (sp_os.cpp) in the main loop (USA func_002074B0 before 0x002078EC, Brazil func_002074E0 before 0x0020791C), after the game sets retraces per update (USA 0x800CD380, Brazil 0x800CF870; max(2, its load estimate), rewritten every pass) and the step (float, USA 0x800AB698, Brazil 0x800AB6B8, 0.25 a retrace). In story play (mode 13, no cutscene, menu or pause, episode 1-5, stage 1-4) it sets 1 retrace and step 0.25 (only when the step was 0.25 x retraces). Held dodgeball: phase 7.0 repeats one quarter step (throws 500 ms apart as stock, not 483). RT64 refresh stays Original (no in-between pictures). Owner hand test 2026-12-22, USA and Brazil (logs show framerate native): plays well. Not checked: bosses, town defence, a PC that cannot keep 60 (the game then runs slower), mouse look while climbing. The 1.5x view distance of the prototype is not in.
- v0.3.6 RT64 changes not described above (all in `patches/rt64.patch`):
  - GPU "device hung" after a window size or fullscreen change (players: RTX 4060, RTX 4070 SUPER, RX 9060 XT; here GTX 1080, 15 of 15): RT64 freed the render targets of a framebuffer reset at once. `WorkloadQueue::retireTargets` keeps them 60 workloads (freed early after 10 when more than 2 batches or a quarter of video memory are kept); a size change resets only after the size held 5 workloads. After: 0 hangs.
  - Interpolation race on a second present of one workload: `repeatedTarget` (rt64_present_queue.cpp) shows only the last finished in-between picture once; the workload queue also waits on the other counter set (`otherFrameCounters`); `workloadMutex` is taken around the present's framebuffer operations.
  - `FillRect`: the clear rectangle is clamped to the target; an empty one is skipped.
  - Held arm with in-between pictures: `TransformMap::cameraHeld` marks a pair that moved in the world but stayed within 10 units relative to the camera; TransformProcessor blends it relative to the camera and places it with the projection processor's blended view (skipped when that view is nearly singular). Known: the arm can still blink for one picture on very fast turns at 60/120/240/display (seen by the owner, cause not found; a picture recorder was planned). Native 60 has no in-between pictures.
- v0.3.6 game-side changes: the game's texture list per picture (func_0020ED10 USA / func_0020ED40 Brazil, limit 100, table 0x800D2028) moved to 0x80F00000 with limit 300 (`SP_TEXTURE_LIMIT`, `SP_TEXTURE_LIST`): roofs and windows went missing in widescreen at 100. `limit_exit` (sp_crash.cpp): a quit that does not finish in 15 s (plus a 1 s second check) ends the process; test aid `SP_STALL_QUIT`.
- Windows version information (`src/sp_version.rc`, own target `sp_version`; `CMAKE_NINJA_CMCLDEPS_RC OFF`, as cmcldeps made rc.exe fail with RC1107): name, version, licence. Keep its version in step with `version_string` in main.cpp. Without it v0.3.6 scored Bkav on both zips and Microsoft Wacatac.B!ml on the Brazil program; with it USA 0/68 and 0/70, Brazil zip 0/67, Brazil program 1/70 (Microsoft, reported).
- Start-up reuses the checked ROM copy in `userdata/` instead of re-reading 16 MB.
- Soak after these changes: `tools/soak.sh 300 7`, no crash, no stall.
- Gamepads: up to four, in connection order, ports 1 to 4. Keyboard is port 1 only.
  Multiplayer is greyed out with one port. `SP_PORTS=n` fakes n connected ports.
- A missed function start shows up at run time as "Failed to find function at 0x...".
  Two were fixed so far (see "Function finding"). More may appear deeper in the game.
- Release packaging and RecompLauncher (2026-11-30). `tools/release.sh` packs, in `dist/`,
  `SouthParkRecompiled-v<version>-Windows-x64.zip` (program, SDL2.dll, dxcompiler.dll,
  dxil.dll, `recomplauncher.json`, README.txt from `release/`, `licenses/`) and
  `...-source.zip` (own source and `patches/`; GPL-3.0 because of N64ModernRuntime).
  Never packed: ROM, userdata, .pdb, `RecompiledFuncs/`. The script refuses a program older
  than `src/` or one that holds this PC's user folder path. Version: `version_string` in
  `src/main.cpp`.
  - `recomplauncher.json` (project top): input `game` (.z64/.n64/.v64, check ids `NDTE`,
    dumps from the No-Intro list as mirrored by libretro-database: .z64 CRC32 7d666b9e,
    .v64 faae9aa3), start `--data {data} --rom {input:game}`, config `{data}/settings.cfg`
    as ini, 9 settings, saves = pak file + settings, logs folder, exit codes 0 ok / 3 ROM.
    `repo` is `ADHD-TISM/South-Park-Recomp` (public, created 2026-11-30; the tracked files
    are the own source only, see `.gitignore`).
  - SUBMITTED to the RecompLauncher catalog on 2026-11-30 (recomplauncher.com/submit, as the
    repository owner's developer account). Art and the field sheet: `dist/catalog-art/`
    (`tools/catalogart.ps1`, `tools/cutlogo.py`). The form wants in-game screenshots, not menus.
    After it is listed: point the README badge at the game's page.
  - RELEASED v0.1.0 on 2026-11-30 (tag at 1c406b6, Latest): Windows zip sha256 6d4e1653..., source
    zip 18fdf2d2.... Release notes in `dist/notes_v0.1.0.md`.
  - VirusTotal for the released Windows zip (2026-11-30, `vtcheck.py --inner --upload`, report
    saved beside the zip): zip 1/66, program 1/67, Rising only (Trojan.Kryptik@AI.82);
    SDL2.dll 0/71, dxcompiler.dll 0/69, dxil.dll 0/71. Not reported to Rising yet.
  - Game changes for it: `--data <dir>` (else `RECOMPLAUNCHER_DATA`, else `userdata` beside
    the program); log file `<data>/logs/southpark.log` (+ `southpark.prev.log`) when there
    is no console or redirect, and always under `RECOMPLAUNCHER=1`; exit code 3 for a
    missing or wrong ROM; no message box under RecompLauncher; `RECOMPLAUNCHER_MODE=bigpicture`
    starts fullscreen unless `--set fullscreen=` is given; `--rom` and `--data` read the wide
    command line.
  - Build changes: GUI subsystem (`/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup`), so no console
    window; `-fmacro-prefix-map` and `/PDBALTPATH` keep the build path out of the program.
    Output still reaches a redirect, so the test scripts work as before.
  - Checked: `tools/schemacheck.py` 0 errors (schema fetched from recomplauncher.com);
    `tools/pkgtest.ps1` 13 of 13 on the unpacked zip: launcher-style start to the main menu
    (`shots/pkgtestA.png`), window close exits 0, log file, pak file, settings file left
    alone, nothing written beside the program, wrong and missing ROM exit 3, .v64 and .n64
    ROMs run, plain start with the ROM beside the program. Big Picture start gave a
    3440x1440 window. `dist/pkgtest` is the clean unpacked build.
  - RecompLauncher check (2026-11-30, driven by computer use): Settings > Developers >
    Developer tools on > Add a Build > `dist/pkgtest`. Developer tab: "Everything checks out"
    after the first start (before it, 3 yellow notes: pak and settings files not made yet).
    Easy Setup took the .z64 and showed "Matches the verified USA (No-Intro, .z64) disc".
    Play started `SouthParkRecompiled.exe --data <pkgtest>/recompdata --rom <ROM>`; the game ran,
    wrote the pak, the log and the ROM copy under recompdata. Close Game ended it with no
    crash report. Game Settings shows all 9 settings and read volume 50 from the file; a
    change of Anti-aliasing wrote `msaa = 4` to settings.cfg.
    Not checked there: Big Picture mode, the exit code 3 message, the Saves tab, cloud saves.
  - NOT checked:
    zipped ROMs (not supported), Linux (no build).
  - VirusTotal 2026-11-30 (zip uploaded by hand, zip sha256 63d5ff23...): zip 1/67, program 1/68,
    Rising only (Trojan.Kryptik@AI.82, a machine-learning verdict). Same as the earlier test
    build. Not reported to Rising yet. The user-level VT_API_KEY is wrong (10 characters).
  - A full rebuild takes about 75 s.
- FIXED 2026-11-30: intermittent freeze or interpreter crash in level 1 (3 runs in 11).
  ultramodern sent SP done before RT64 had read the display list. This game treats SP
  done as "frame data is free" (the main loop gets message type 2 on it) and rebuilds
  its dynamic buffers at once, so RT64 read a list that was being overwritten. SP done
  is now sent after `send_dl`. After the fix: 8 scripted 232-second runs, no stall, no crash.
  `sp_debug3` writes `build/stall.log` (last 4000 events) if the frame pipeline stalls;
  `tools/stallhunt.sh N` repeats the level-1 run N times.
- User report (2026-11-30): flicker in menus and videos. Two fixes that could explain it:
  the SP done order above (garbage frames), and the VI origin: the game's VI modes use
  origin offset 0 and are interlaced (status 0x3246, 480x360); RT64 subtracts one row
  from the origin, which pointed into the previous frame buffer. ultramodern `update_vi`
  now reports the origin one row in. Neither is confirmed by eye yet.
- User report (2026-11-30, second): fog background flicker in levels, slight flicker in the
  intro movie. Cause found in the event trace: the game rotates three frame buffers
  (0x80600000, 0x80654600, 0x806A8C00) and starts drawing into a buffer at the retrace
  where the VI leaves it. ultramodern queued each screen update before `update_vi()`,
  one retrace late, so RT64 still presented a buffer while the next frame was being drawn
  into it (clear and sky first, scenery later). `events.cpp` now queues the screen update
  after `update_vi()`. Trace check: no display list targets the presented buffer any more.
  Not confirmed by eye; the capture tools cannot see a half-drawn frame.
  Trace tools: `SP_RING_DUMP=ms` writes the event ring to `build/ring.log` (events
  "vi swap buffer", "screen update origin", "dl begin" with its colour image).
  `tools/framediff.ps1` shows where saved burst frames differ (`-Flicker`: A, B, A pixels).
- `invert_look = yes` flips the aim stick's up and down (original: stick up = look down).
  Applied in `get_input` after the pad script, in gameplay only: the stick also moves menu
  cursors. Gameplay test: word 0x800CC4C0 is 0 in gameplay and 1 in every menu and on the
  pause screen (0x800CC4B0 holds the open menu's pointer). Found with `SP_RAM_DUMP=ms,...`
  (2 MB dumps to `build/ram_<ms>.bin`) and `tools/ramdiff.py`. Checked: level 1 look
  direction flips, pause menu cursor does not.
- Cheats. Table at 0x800BD958: 12-byte entries (code string, message, bit). Codes are plain
  lower-case text in the ROM: `bobbybird` master (1FF), `theearthmoved` level select (80),
  `assman` invincibility (1), `fatknacker` all weapons (4), `fatterknacker` unlimited ammo (8),
  `omgtkkyb` all characters (2). Unlocked bits: word 0x800CD224. Switched-on bits: word
  0x800CD220. Test aids: `SP_CHEATS=hex` ORs the unlocked word, `SP_CHEATS_ON=hex` ORs the
  switched-on word (never 100: that rolls the credits).
- Level select (bit 80 on): pause menu gets LEVEL SELECT. Inside: NEXT LEVEL, PREVIOUS LEVEL,
  GO BACK. A on NEXT steps the episode/stage shown; GO BACK then loads that level.
  Menu rows: a 100 ms stick press moves one row; a 300 ms press moves two.
- `tools/tour.sh FIRST COUNT [play_s] [seed]` visits COUNT levels through level select with
  random play in each and keeps two screenshots per level (`shots/tour<N>a/b.png`).
- Lighting: game code only writes the standard light slots (move-memory 0x60A light 1,
  0x90A ambient, 0x00A/0x30A look-at). No Acclaim point-light slots are built by code.
- User report (2026-11-30, third): could not reach the menu to change controller settings.
  The menus read the analog stick only, which is the right stick in the twin layout; the
  left stick and D-pad did nothing there. Now, while a menu is open (word 0x800CC4C0 not 0),
  either stick and the D-pad move the cursor and pad B is N64 B; the left stick sends no C
  buttons in menus. Not tested with a real gamepad. By script: Options opens, CONTROL TYPE
  switches TO-ROCK / BROWN-EYE with left, right, A and Start (`shots/ctlsheet.png`).
- In-game settings menu (2026-11-30, user request: "a menu like the other games"),
  `src/sp_menu.cpp`. Escape, or Back / Guide on a gamepad, opens it anywhere. Rows: Resume,
  Volume, Window mode, Picture shape, Render resolution, Anti-aliasing, Frame rate, Gamepad
  sticks, Look up and down, Quit game. Changes apply at once (`apply_live_settings` in
  `main.cpp`) and the changed keys are written to `settings.cfg` when the menu closes
  (`sp::save_settings` keeps comments and order; `--set` overrides are not written).
  - Drawing: N64 display list commands at physical 0xC00000, text strips (256 x 24 I4,
    rendered with GDI, Segoe UI) from 0xC10000. `sp::menu::draw` runs in `send_dl`, follows
    the game's list to its FullSync (0xE9) and replaces it with a call to the menu list,
    which ends with FullSync. So it works on D3D12 and Vulkan and shows in screenshots.
    Layout is 480 x 360 units, scaled by the colour image width.
  - Pitfall: a 320-texel strip scrambled the right end of the lower text lines. LoadBlock's
    line counter (dxt) only stays exact when the words per line divide 2048; 256 texels do.
  - The game keeps running under the menu and gets no input. It is not paused.
  - Test aid: `SP_MENU_SCRIPT="ms:key;..."`, keys toggle, up, down, left, right, ok, back.
  - Checked by script: main menu (`shots/hm73.png`), level 1 in a 1280x540 widescreen
    window (`shots/hgsheet.png`), value changes saved to the file, Quit game exits, 0 problem
    lines. The user confirmed it works with a real gamepad (2026-11-30). Not checked:
    fullscreen, Vulkan.
- Gamepad sticks: left stick = C buttons (move), right stick = analog (aim), as the user
  asked. `SP_STICKS=n64` restores left = analog, right = C.
- Fixes after the v0.2.0 Codex review (2026-12-07; 4 Codex rounds on the fixes):
  - Closing the settings menu: the game buttons held at that moment (Enter or A on Resume)
    stay away from the game until each is let go (`swallow_ports`, `held_back` in main.cpp).
    Before, Enter also arrived as N64 Start and opened the game's pause menu. Alt+Enter:
    Return is no game key while Alt is down, nor after the chord until Return comes up.
    Checked with real keys (Enter held on Resume, a fresh Enter, Alt+Enter, Alt let go first).
    Accepted limit: a new button pressed in the few ms between the close and the game's next
    controller read is held back too, until it is let go.
  - Audio catch-up queues whole stereo frames (half a frame swapped left and right).
  - MSAA: a menu change to a sample count the GPU rejects turns MSAA off, the rule RT64's
    start-up check uses. Accepted limit (as before at start-up): the menu still shows and
    saves the chosen value.
  - ROM copy: after select_rom, the copy is checked again; a short copy (disk full) exits
    with a message instead of crashing at boot. A refused delete of a bad copy no longer throws.
  - FPS counter: "Shown" counts successful presents only (rt64.patch) and restarts its
    window after the menu ("--" until the first new reading).
  - settings.cfg that exists but cannot be read (locked, read denied): kept as it is. The
    run uses the defaults and the log says so. Before, it was treated as missing and
    truncated to the defaults. The file is read with Win32 calls, which tell "missing" from
    "cannot read" and a read error from the end of the file. Defaults are written only when
    the file is absent: to a new temporary file (`CREATE_NEW`), then renamed through the
    same handle without replacing (a file that appears meanwhile is kept); write, short
    write and close failures are reported. Saves keep the file's line ends (CRLF, or LF if
    the file has LF only). Later
    saves: the menu writes only the keys the player changed, merged into the file, and
    refuses while the file still cannot be read. Checked on a test copy: read denied (error
    5) and locked (error 32), each with a menu change: file unchanged, save refused; readable
    file with a menu change: only `volume` changed, other lines kept. Accepted limit: an
    edit made to the file by another program while the menu saves can be lost.
  - Crash reporter: one lock for all DbgHelp use (first-chance report, unhandled filter,
    `SP_DUMP_AT` dump). First-chance only tries the lock: a second faulting thread skips its
    report. The unhandled filter prints the header, waits 3 s at most for the lock, then
    prints why the stack was skipped.
    A thread that faults while it holds the lock never waits on itself; `__finally` frees
    the lock if an exception unwinds through a report. A second thread that crashes during
    a report waits for it instead of ending the process mid-report. Reports write to the
    OS handle behind stderr (no CRT stream lock), with CRLF line ends like the rest of the
    log. A watchdog thread ends the process if a crash report runs over 15 s, or a
    first-chance report over 60 s (those also run in healthy games: the runtime throws and
    catches a C++ exception when a thread ends, and the first report loads the .pdb). Exit
    code 4 (3 means "ROM missing" to RecompLauncher), nothing printed. The dump resumes each
    thread before it prints and pauses 10 ms between threads, so a crash can take the lock.
    Checked with a test program that includes `sp_crash.cpp` (8 threads faulting together,
    re-entry, lock held by another thread, a stuck report, two threads crashing together).
- Controller Pak partial write (v0.2.0 Codex review, 2026-12-07; 5 Codex rounds on the fix,
  `src/sp_pak.cpp`). A block write that failed after some bytes reached the file left the new
  bytes on disk while the game got error 4 and RAM was rolled back. Now a failed block write
  puts the old block back in RAM and on disk: first the old 32 bytes in place, else the whole
  image through `controllerpak.mpk.new-<pid>` and a rename. If both fail, the pak is marked
  stale: every later block write, and every 64th read, rewrites the whole image until one
  works. The normal path is still one 32-byte write per block. Whole-image writes keep any
  bytes past 32 KB (copied in 64 KB pieces, a short read aborts). A new pak is only ever
  created with a no-replace move; if a pak appears meanwhile, saving stops for that run.
  A bad pak is moved aside with a no-replace move too.
  On POSIX the no-replace move is a hard link plus unlink: a new pak counts as saved once
  linked; a leftover `.new-<pid>` name is removed before reuse, so it can never truncate the pak.
  Test switch `SP_PAK_FAIL=N[:S]`: in-place block write N gets inverted bytes on disk and
  fails; S=1 the in-place restore works, S=2 it fails and the whole image is written,
  S=3 that fails too (stale). The log then says whether disk and image agree.
  Checked (`tools/savetest.sh save`, N=17 = block 8, the inode table): fresh start; S=1 and
  S=2 "disk matches image" (S=2 on a 64 KB pak, tail kept); S=3 "disk DIFFERS" then "stale
  file repaired by a write"; the game retried and saved note 1 each time; then save and load,
  0 problem lines. Known limit: two game copies on one pak at once are not locked against
  each other (a swap of the file between the tail read and the rename is not caught).
- Keyboard read race (v0.2.0 Codex review, 2026-12-07; `src/main.cpp`). `get_input` (game
  thread) read SDL's key array and the window focus flag while the window thread pumped
  events and changed them. Now `update_gfx` publishes a `KeySnapshot` after its event loop each
  pass (about every 1 ms): the whole key array, focus, `skip_return` and `menu_open`, under
  `key_snapshot_mutex`. `get_input` reads only that copy. Every key in a copy has had its event
  handled, so an Alt+Enter Return never shows down before `return_held_back` is set. An SDL
  event watch (`on_sdl_event`) takes a released key, or the focus, out of the copy at once:
  while the window is dragged or resized Windows runs its own loop and `update_gfx` does not
  publish, so a key let go then would otherwise stay down for the game. It only removes keys.
  `return_held_back` is now window-thread only. The Alt+Enter key event sets it (the same branch
  that toggles fullscreen). Main Return's native Windows messages end it
  (`SDL_SetWindowsMessageHook`, `on_windows_message`): a key-up, or a fresh press (previous
  state up; this also covers Return let go in another window). Keypad Enter does not count.
  SDL's own key events cannot end it: on focus loss SDL sends a Return key-up while the key is
  still held, and the first repeat after focus returns comes as a new press. Known limit: if Alt+Enter, its release
  and a new Return press all land in one pump (about 1 ms), that new press is held back until
  let go (no Start leaks). Settings menu: `menu_key` arms the swallow bits and sets
  `menu_open` under the snapshot lock before the key goes to the menu; `get_input` counts the
  menu as open until the next copy, and claims its swallow bit under the same lock as the copy
  it uses, so the held closing key is always in the keys it holds back. 7 Codex rounds.
  Checked with real key presses (`SP_PAD_RECORD`): Enter held on Resume does not select, a fresh
  Enter does, Alt+Enter twice and Alt let go first do not (one Start recorded in each run);
  `tools/keytest.ps1` reaches Options; `tools/chain.sh 4 8000 280 600`: 4 level ends,
  0 problem lines. `tools/keytest.ps1` misses its 53 s key on some runs, old build included
  (same recording): test timing, not this change.
- Menu redraw race (v0.2.0 Codex review, 2026-12-08; `src/sp_render.cpp`, runtime patch). While
  the settings menu holds the game, `update_screen` redraws the last display list from live
  RDRAM (`sp::menu::draw` writes the menu into it, then RT64 reads it and presents). The hold
  only withholds retraces, so the game's main loop (`func_00207044`) could still act on a
  message during a redraw: a retrace let through just before the hold, a frame done message
  (its handler rebuilds the dynamic buffers), or the first retrace after Resume. Now the redraw
  waits for the main loop: `recomp::set_recv_watch` (runtime patch, `osRecvMesg_recomp`) calls
  a hook before and after the main loop's receive on queue 0x800CD398. A redraw starts only while
  the loop waits in that receive. If a message arrives during a redraw, the loop does not act on
  it until the redraw and its present are done; meanwhile it yields 1 ms at a time
  (`yield_self_1ms`), as if busy: game threads of a higher priority still run. The menu music
  plays on (checked with `SP_AUDIO_DUMP`). Only the main loop receives from that queue
  (`func_0020957C` also does, but nothing calls it). The hold and its release are unchanged. Rejected on the way (Codex): a mutex
  taken by the hold release (does not cover pause entry), a retrace-count gate (a guess), a
  native wait in the hook (stops the whole cooperative game if RT64 stalls). Known limit: a
  present stalled inside RT64 keeps the loop waiting; the stalled gfx thread stops the game at
  its next frame anyway (SP done comes after `send_dl`). 5 Codex rounds. Checked: `SP_MENU_SCRIPT`
  open/close stress (open 90 to 400 ms, closed with Back or with Resume), 70 cycles in level 1
  and 60 on the main menu, screenshots every 4 s, 0 problem lines, no bad frames; the cursor
  still moves while held; quit with the menu open (window close and Quit game): exit 0 in
  about 0.4 s; real-key swallow test (held Enter on Resume, fresh Enter, Alt+Enter) passes;
  `tools/chain.sh 4 8000 280 600`: 4 level ends, 0 problem lines.
- The menu flashed up once more after closing (owner, 2026-12-19): it was painted into the held game's newest picture, which
  the game shows only after its older one. Now that picture is drawn again without the menu before the game goes on
  (`sp::menu::erase_owed`). Measured at 120 pictures a second: gone 50 ms, back 50 ms, gone before; 0 of 34 closes after,
  at 30 fps, Match display with the FPS counter, GTX 1080 and 1x.
- Widescreen stretched while the settings menu was open, or all the time with the FPS counter on (user recording,
  2026-12-19): both set a full 480x360 scissor, wider than the game's own, and RT64 widens a 3D scene only if it spans
  every scissor of the picture. Now each sets only its own area (`Writer::clip`). Anything drawn into the game's list
  must do the same. Checked: main menu and 1-1, both frame rates, FPS counter on, 4:3 at 1x (`zoom.sh`, scratch).
- Player report on v0.3.2 (2026-12-19, RTX 4070 SUPER, 2560x1440): menu unusable, crash in fullscreen, slow turn and
  shoot, textures popping with black boxes. The log has no crash, stall or device loss.
  - Menu (v0.3.3): it ignored the mouse; a held stick or D-pad moved one row. Now `sp::menu::point` (hit boxes recorded by
    each draw) and a 400 / 90 ms repeat (`menu_repeat`). A held Left / Right key switched Window mode 30 times a second:
    it now repeats on number rows only.
  - Slow controls: older settings files stay N64. The menu now opens once on Control style
    (`sp::menu::ask_control_style`, only if the file has no `control_style`). The log names the style. An unseen
    question is no answer; an answer that cannot be saved is logged once and asked again at the next start.
  - `sp::menu::place()` changes with every opening, page, tab or key wait: it ends held directions and the rest of a
    double click. Test aids: `SP_MENU_NO_DRAW=1`, `mouse=N,x,y,2` in SP_MENU_SCRIPT.
  - Not reproduced on the GTX 1080 and RX 7900 XTX: the fullscreen crash (13 switches, and 150 in 5 s) and the black
    boxes (5 level changes, 4 picture setups, 15 still pictures looked at). Needed: the player's picture settings and a screenshot.
- For v0.3.3 (2026-12-19): the 8 minor points of the v0.3.2 reviews, and more in the log when the graphics card stops.
  - Log: `[gpu]` line with the picture settings at start, driver version in the `RT64: ... device` line; on a lost
    device also the time, game mode, level and game frames. With `log_level = verbose`, or when the last run lost the
    card (`logs\gpu-lost.txt`, removed by a normal end), D3D12 records the card's last steps (DRED, RT64's
    `renderDeviceTrace`) and the log names the step each unfinished command list stopped at. Test: `SP_GPU_LOST=N` (Windows
    gives no steps for a device the program removed itself, only after a real hang: 0 lists there is right).
  - Mouse buttons named in a key list ("mouse left", "mouse middle", "mouse right": RecompLauncher's Keyboard row) work.
- Issue 6 (8BitDo 64), after v0.3.8: SDL gives an N64-style pad's C buttons to View, X, Y and none. `src/sp_n64pad.h`
  makes them the right stick (`map_n64_pad`, before the pad is opened); it covers SDL2, sdl2-compat and SDL's Switch
  driver. On such a pad `c_up`, `c_down`, `c_left`, `c_right` are names for the `pad_*` lists: a listed one does that
  action and leaves the stick, the others stay the stick. `n64_pad_name`: Z fires in both styles, B is B in the N64
  style. The N64 style lays the pad out as the N64 (the row Gamepad sticks does not change it). Remap controls:
  `n64_pad_items`. Tests: `build.bat n64_pad_test`; `SP_BUTTON_DEBUG=1` logs player 1's N64 buttons. Checked on the
  Deck with virtual pads (057E:2019 and 2DC8:3019), every control; the player of issue 6 confirmed both modes and a remapped C button on a real pad (2026-12-28).
  Modern style: the action L (nothing in the game, the B button) is the previous kid/gadget on such a pad. The Linux launcher's
  Gamepad page uses the same code (`src/sp_n64pad_sdl.h`): C buttons, and the N64 names while such a pad is connected.
- Window mode, after v0.3.8 (owner's wish, all systems): `fullscreen = no | yes | borderless`. Fullscreen minimizes when
  another window gets the focus, Borderless stays in view; until v0.3.8 `yes` stayed in view. F11 goes to a window and back to
  the last of the two. Big Picture mode uses borderless. Linux: `yes` is SDL's own fullscreen at the desktop's size,
  `borderless` is FULLSCREEN_DESKTOP, and a hint sets the minimizing. Windows: both are RT64's borderless window of the
  monitor's size (RT64 has no exclusive fullscreen), and `main.cpp` minimizes it on SDL_WINDOWEVENT_FOCUS_LOST.
- Linux launcher, after v0.3.8: all gamepads work in it (ImGui's `AutoAll`). Before, only the first one did: on a Steam
  Deck that is the Deck itself, so a pad beside it did nothing. `launcher/test.sh` needs SDL2 itself: with sdl2-compat its
  made-up file drops crash (use the packaged `lib` as `LD_LIBRARY_PATH`).
- Linux on X11, after v0.3.8: the game no longer closes when the screen turns off. Mesa then answers
  VK_ERROR_DEVICE_LOST to vkWaitForPresentKHR, and `rt64.patch` took that for a lost device. A device that is really lost
  still fails the next submit or fence wait. X11 is what plain SDL2 uses; sdl2-compat uses Wayland, where it did not happen.
- After v0.3.8, on `main`: F11 and Alt+Enter save `fullscreen` (at once, or with the menu when it is open). Before,
  only the menu row did. Big Picture mode still starts fullscreen whatever is saved.
- RELEASED v0.3.8 on both repositories 2026-12-27 (USA tag at 0f2ecab; Brazil tag in its own repository): the full-window
  settings menu, and the pause kept while the window is minimized. Zips: USA sha256 a418ae29..., Brazil 9f1de7ee..., source
  acf50a2d..., Linux package (USA) 653b3e2c...; VirusTotal USA 0/68, Brazil 0/68, Linux 0/62. pkgtest 0 failures each;
  chains: 2 level ends each, 0 problem lines; the Linux package started on a Steam Deck in Desktop Mode. Owner hand test of
  the menu passed on Windows and the Deck; the minimized-window and F11 pointer fixes came after it, tested by script only.
- PLANNED for the next release (owner, 2026-12-27): longer draw distance, asked for in issue 4 (closed 2026-12-27; its stutter part is
  confirmed fixed by the player, RTX 3090). Not started. The prototype in rea\south-park-prototype has a 1.5x view distance to start from.
- RELEASED v0.3.7 on both repositories 2026-12-25 (USA tag at e309fc5; Brazil tag in its own repository). The USA Linux package
  (sha256 bf20144d..., VirusTotal 0/61, launcher from f192bcc) was added to that release 2026-12-27.
  Zips: USA sha256 d06c748c..., Brazil dcbdbe51..., source 3f78bbd7...; VirusTotal zips USA 0/68, Brazil 0/58.
  pkgtest 0 failures each; chains: 7 level ends USA (Native 60 Modern, Original 30 N64), 4 Brazil, 0 problem lines.
  Owner hand test passed in Native 60 on both; Original 30 by script only. Not checked: NVIDIA, Intel, Linux.
- RELEASED v0.3.6 on both repositories 2026-12-22 (USA tag at b7e987b; Brazil tag in its own repository). v0.3.5 was
  never released: its fixes and Native 60 went out together as v0.3.6. Windows zips: USA sha256 902913c4..., Brazil
  7c7ce2a7..., source d4ea273e...; VirusTotal USA 0/68 and 0/70, Brazil zip 0/67, Brazil program 1/70 (Microsoft
  Wacatac.B!ml, reported; the notes say so). pkgtest 0 failures each; chains: 4 levels Modern, N64 and Native 60,
  2 in Brazil, 0 problem lines. Owner hand test passed (USA, Brazil, GTX 1080).
- RELEASED v0.3.4: USA 2026-12-19 (tag at 669d60a), Brazil 2026-12-21 (tag in its own repository; held 2 days for a
  Microsoft `Wacatac.B!ml` flag on VirusTotal that went away by itself). Windows zips: USA sha256 85293014..., Brazil
  1afc043c..., source 77a8adf9...; VirusTotal 0 for every file; pkgtest 15/15 each; chains of 4 levels in each style and
  2 in the Brazil program, 0 problem lines.
- For v0.3.4 (2026-12-19): the minor points of the v0.3.3 reviews (the question's text stays, one lock, held keys per key and
  per visit to a page, click hints per row, gpu-lost.txt of another copy kept, a card reset found at the end), and a
  data folder that cannot be written and has no `mods` folder no longer crashes the start (N64ModernRuntime patch).
  - Hang at quit (Codex, 2026-12-19; in v0.3.2, v0.3.3 and likely before): a fullscreen change (F11, menu row) in the same
    moment as a quit. The graphics thread's SetWindowPos waited for the window thread, which waited in join. Fix:
    `ultramodern::join_answering_window` (N64ModernRuntime patch) answers sent messages while it waits. Tests (scratch
    `hunt`): menu row + Quit in one pass: old 8 of 8 hung, new 0 of 32; F11 + close command: v0.3.3 13 of 16, new 0 of 32
    (D3D12 and Vulkan, both cards). 15 ms apart the old ones quit. Not shown to be the RTX 4070 player's "crash".
  - Log: `[sp] window WxH at N ms` at each window size change, `settings menu open / closed`, and the DLL's name before
    each nameless function in a stack (a player's log had only "Ordinal241").
  - Hunt for the RTX 4070 SUPER report (v0.3.2 program; scripts in scratch `hunt`): 12 level visits with turning in 4 picture
    setups, 36000 pictures at 60 a second, 0 brief dark blocks (2 false alarms by camera sweeps). 2 x 40 steps of F11, minimise,
    tiny sizes and restore on the GTX 1080 and RX 7900 XTX: no crash, no hang. Neither fault reproduced.
  - The black bar in the Chef cutscene is the frame of the glass guard over the food counter: right as it is.
- RELEASED v0.3.3 on 2026-12-19, both repositories (USA tag at df8d736; Brazil tag in its own repository): mouse in the
  settings menu, widescreen and menu picture faults, the one-time controls question, more in the log. Windows zips: USA
  sha256 973e20b0..., Brazil 83615371..., source f574c97a...; VirusTotal 0 for every file (USA program: 47 engines only);
  pkgtest 15/15 each; chains of 4 levels in each style and 2 in the Brazil program, 0 problem lines.
- RELEASED v0.3.2 on 2026-12-18, both repositories (USA tag at 6039eb2; Brazil tag in its own repository): Modern
  controls and frame pacing. Windows zips: USA sha256 071bf54e..., Brazil 153cf70d..., source 00e98ea3...; VirusTotal
  0 for every file; pkgtest 15/15 each; chains of 4 levels in each style and 2 levels in the Brazil program, 0 problem
  lines. Two reviews, only minor points left (for v0.3.3).
- Modern controls (2026-12-18, user request, for v0.3.2): `control_style = n64 | modern`, "Control style" row,
  `src/sp_modern.cpp`, hooks in both `.toml.in` files. N64 code behind the sluggish feel, measured with
  `SP_TRACE_AIM=ms`: the pad block (0x800E3EB0 + n * 0x230) smooths the stick by half per read (+0x18 = 0.5,
  result in +0x1C / +0x20, func_0022C1F8); func_0022BDA0 (pad to player actions at player + 0xAF4) runs at the end of
  a frame for the next one; yaw (player + 0x70) and pitch (+0xB60, radians, up is above 0) go through the
  smoothing step func_0021587C, pitch by 9 % of the gap per frame and back to 0 with the stick; walk speed (+0xB20,
  +0xB24 sidestep) reaches full in 12 frames (func_00231D50, func_00232290). Modern: the actions are mapped right
  before the update, the turn is made at once in func_0021587C's hook, walking speeds up 4 times as fast.
  Frame time: float at 0x800AB698 in 1/15 s. Each style has its own saved controls: N64's under
  key_* / pad_* / mouse_*, Modern's under modern_ + the same names (`control_key`); a switch converts nothing. Test aids: `SP_MENU_SCRIPT` `move=x,y` and `wheel=1`.
  Climbing (state 14, func_00234424) keeps the N64 look; climbable triangles have flags 0x18, the first are in 1-2.
  Default (owner, 2026-12-18): Modern for a new settings.cfg, also one RecompLauncher makes (`config.new`); a file
  without `control_style` is an older player's and stays N64. Accepted: a player who lost settings.cfg but kept a
  save starts in Modern.
  `SP_WARP`, `SP_TRACE_AIM` and `SP_AUDIO_COMPARE` exist only with
  `cmake -DSP_TEST_AIDS=ON build`. Settings test: `build.bat control_style_test`, then `build/control_style_test.exe`.
  Known limit of the frame wait (send_dl): when one frame takes over 200 ms to draw, pictures can still be dropped.
  `lib/N64Recomp/build` had been deleted: rebuild it with cmake before `regen.sh`.
- RELEASED v0.3.1 on 2026-12-18, both repositories (USA tag at 1d9503f; Brazil tag in its own
  repository). Windows zips: USA sha256 54db987d..., Brazil 419d6e91..., source 93e85f5a...; VirusTotal 0
  for every file; pkgtest 15/15 each; chain of 4 levels, 0 problem lines. Next: v0.3.2, first item the
  frame pacing fix (at most one game frame waits to be drawn).
- Input fixes from the v0.3.1 hand test (2026-12-18). One Xbox pad switched on 15 s after start was
  player 1 and player 2, so the menu moved two rows per press: SDL 2.26 reports it from RAWINPUT and from
  Windows.Gaming.Input (SDL issues 4914, 7948; the off switch SDL_HINT_JOYSTICK_WGI needs 2.28.2).
  `open_pad` drops the Windows.Gaming.Input copy (and never opens one pad on two ports) and logs each pad with its SDL driver (r = RAWINPUT,
  w = Windows.Gaming.Input, h = HIDAPI). "frame pipeline stalled" was also logged by Quit game from the
  settings menu (the menu holds the game): not a stall, fixed with `stall_reset` in both quit paths.
- Graphics device lost (issue 1, player crash on v0.1.1, 2026-12-09; RT64 patch + `sp::gpu_lost`
  in `src/sp_crash.cpp`). The report's stack (decoded from the v0.1.1 exe) is RT64's "RT64 Buffer"
  thread copying into a mapped upload buffer that is null: D3D12 `Map` failed, which RT64 never
  checked. That fits a lost device (driver reset, hang or crash); why it was lost is not in the
  report. Not v0.1.1 only: v0.2.0 has it too; fixed in v0.2.1. Now RT64 calls `renderDeviceLostHandler` when a call
  fails and the device is gone (present, resize, signal, textures, pipelines; on Vulkan VK_ERROR_DEVICE_LOST),
  and on any failed buffer map or buffer allocation. Fence and frame-latency waits check for it too. The game logs `[gpu] graphics device lost:`
  with the call, its code and the removal reason, shows a message (not under RecompLauncher) and
  exits with code 6 (in `recomplauncher.json`). It does not go on playing: that would need RT64 to
  make every GPU object again. Test aid `SP_GPU_LOST=N` (D3D12): removes the device at picture N.
  Checked: N=900 without the handler crashes like the report (C0000005, null mapped buffer); with
  it, message then exit 6, and exit 6 without a box with RECOMPLAUNCHER set; 25 to 30 s runs with
  the device kept, D3D12 and Vulkan. Codex points declined: replacement textures (not used here), one pak
  file replacement per 32-byte block. Not checked: a real driver reset, a lost device on Vulkan.
- RecompLauncher setup step (2026-12-08/09, merged into `main` 2026-12-11; for the release after
  v0.2.1). `recomplauncher.json` gains `prepare`: `SouthParkRecompiled.exe --prepare --data {data}
  --rom={game}`, `done` = the kept copy `{data}/southpark.n64.us.1.0.z64` and `{data}/setup.done`,
  `keeps_copy`, `folders.game` = `{data}` (the launcher only reads it to find what was kept);
  `start` no longer passes the ROM, so Play needs only the kept copy (the player may delete their
  ROM: Free Up Space). New exit code 5 = the kept copy could not be read (another program holds
  it); in `exit_codes` and release/README.txt.
  - `--prepare` (`run_prepare` in `main.cpp`): no window, no audio, no log file, no settings file;
    prints `progress <0-1> <text>` lines to stdout and ends with `_exit` so the reason is the last
    line. It does not use the runtime's `check_all_stored_roms`/`select_rom` (they delete a copy
    they could not read and write the copy in place). `check_kept_copy()` reads the kept copy
    (`_wfsopen` shared, fread/ferror, at most 16 MB + 1, retried about 2 s) and hashes it with the
    runtime's `check_hash`: Missing, Good, Damaged or Unreadable. Good: "Already built" whatever
    `--rom` names (the launcher reruns the step after every update with the first ROM, which may
    have changed). Unreadable: exit 1, nothing touched. Otherwise the pick is read once (bounded),
    size 16777216, .v64/.n64 put in .z64 order, hashed; wrong = `wrong-input game <reason>`, exit
    3. The copy goes to `<data>/sprom.<pid>.tmp`, is read back, `MoveFileExW` replaces the kept
    copy, then `setup.done` (temp name + rename). A zip is unpacked into the step's TEMP
    (`spzip.<pid>.tmp`). Old temp files (> 10 min) are removed at the start. `--rom=` and
    `--data=` one-argument forms added (the launcher drops the whole `{game}` argument with
    keeps_copy).
  - Normal start: if the runtime finds no good copy, `check_kept_copy()` decides. Unreadable (or
    Good on a second look but still refused by the runtime) exits 5 and keeps copy and marker.
    Damaged is deleted (the runtime keeps an empty file); then setup.done is removed so the
    launcher asks for setup again; a repair with a good `--rom` writes it back.
  - Runtime patch (`librecomp/src/recomp.cpp`): `read_file` returns nothing on a failed read; the
    stored copy is deleted only when it was read and its hash is wrong; a failed late load
    (`load_stored_rom` in `wait_for_game_started`) exits 5 instead of booting with no ROM (box only
    outside RecompLauncher).
  - 9 Codex rounds. Accepted limits: a zip holding several ROMs where an earlier one is another
    release; two programs changing one data folder at once (a second setup run may fail with "try
    again"); a restore that leaves an empty or folder-shaped kept copy beside setup.done before the
    next Play; a ROM path with a character the ANSI code page turns into a quote.
  - Checked: 26 `--prepare` cases (good .z64/.v64/.n64/.zip, wrong size, wrong game, damaged dump,
    random 16 MB, missing, no ROM with and without a kept copy, damaged kept copy, same ROM again
    in every format without a rewrite, wrong pick over a good setup, two runs at once, stale temp
    files, a data folder named outside the ANSI code page, a read-only setup.done); 6 normal starts
    (after setup with no ROM near the program, no setup = 3, damaged copy = 3 and marker removed,
    empty copy, repair with --rom restores the marker, the old --rom start); the copy held by
    another program (FileShare.Delete only: start 5, setup 1, both keep copy and marker; held for
    writing with read sharing: works). RecompLauncher 0.90.0-beta.70, developer build: the check
    lists "Setup step: SouthParkRecompiled.exe"; Easy Setup with the .z64 runs the step ("Ready to
    Play", copy and setup.done written), Play starts `--data` only and the game runs (log: 2 vm
    region lines, 0 problem lines); a damaged ROM shows "Setup Didn't Finish" with the reason and
    "Try Another Copy" (this launcher version shows the `wrong-input` line as text; its current
    source reopens the row); a zipped ROM sets up. Not checked: Free Up Space and an update rerun
    in the launcher itself.

Scripted path to level 1 (times in ms from start, 640x480 corner window):

    SP_PAD_SCRIPT="36000:START;36300:-;41000:START;41300:-;47000:START;47300:-;53000:A;53300:-;59000:START;59300:-;66000:A;66300:-;73000:A;73300:-;80000:A;80300:-;94000:A;94300:-;100000:A;100300:-;106000:START;106300:-;112000:START;112300:-;118000:A;118300:-" tools/playshots.sh 146 "98 104 110 116 122 128 133 140" g

Title at about 56 s, main menu 62 s, Select Kid 92 s, in level by 122 s.

## Brazilian ROM (2026-12-11)

ROM: `South Park (Brazil).z64`, ID `NDTB`, SHA-1 `26623418F8C6F271BA36B68EAECB18DB19563B2B`,
XXH3-64 `0x9BEF8AC4D8B4B0DB` (No-Intro CRC32 235caec6 for .z64, 40ac4211 for .v64). Portuguese text.

- Same source, second program. `./regen.sh br` makes `RecompiledFuncs.br/`, `rsp.br/` and
  `symbols.br.toml`; `build.bat br SouthParkBrazilRecompiled` builds in `build-br/`. Hand-edited inputs:
  `names.br.txt`, `southpark.br.toml.in`, `aspMain.br.toml`. The USA generated code is unchanged.
- `src/sp_game.h` holds the layout and game variable addresses, one set per release
  (`SP_REGION_BR`). Everywhere else in these notes the addresses are the USA ones.
  `tools/mapaddr.py` gives the Brazilian one for any USA address, and made `names.br.txt`:
  `python -P tools/mapaddr.py "South Park (USA).z64" symbols.toml "South Park (Brazil).z64" 0xC4000 800CD344`
- Differences that mattered: paged section 0x16EA0 bytes (ROM 0xC4000, as USA); BSS
  0x800C4000..0x80120000; main text ends at 0x002A7320. The stubbed debugger range holds a jump table
  whose Brazilian words are not valid instructions (mksyms.py now accepts any word in a stub range);
  the table of func_00408D24 runs on into other tables (two forced starts in `names.br.txt`).
- Saves: `controllerpak-br.mpk`, settings.cfg shared with the USA game. The note carries game code NDTB.
- Two downloads (2026-12-11): players download only the release they play. Each zip holds only its own
  program: `SouthParkRecompiled-v<v>-Windows-x64.zip` (this repository's releases) and
  `SouthParkBrazilRecompiled-v<v>-Windows-x64.zip` (releases of ADHD-TISM/South-Park-Recomp-Brazil, which holds
  no code: its README points here, and each release carries this repository's source zip). One version number
  for both, packed from one commit by `tools/release.sh`. Manifests: `recomplauncher.json` (USA) and
  `recomplauncher.br.json` (packed as recomplauncher.json); READMEs `release/README.txt`, `release/README.br.txt`.
  RecompLauncher allows one Windows zip per release, so the two downloads need two repositories (two catalog
  entries). Each program refuses the other release's ROM (exit 3; in the setup step `wrong-input`) and names
  the other download: `sp::other_rom_code`, `other_download` in `sp_game.h`. An earlier design with one entry,
  where the USA program handed a Brazilian ROM on to the other program and `setup.done` named the game, was
  dropped for this. The setup step is otherwise main's; `setup.done` still names its game and an untrue one
  becomes `setup.last` (harmless with one game per data folder).
- Tests: `SP_REGION=br tools/<script>.sh` runs the Brazilian program (`tools/region.sh`: playshots,
  chain, savetest, tour, soak). `pwsh -File tools/regiontest.ps1 -Work <scratch>`: each program and its setup
  step refuse the other ROM (18 checks: also zips holding both ROMs, in both orders, and a setup run again
  after setup with the other ROM given, which keeps using the kept copy, and a plain start after setup with the other ROM given, which plays the kept copy as v0.2.2 did). `tools/pkgtest.ps1 -Program SouthParkBrazilRecompiled -RomName
  "South Park (Brazil).z64"` tests the Brazilian zip.
- Results (2026-12-11, scripted, 0 problem lines each): boot, menus, level 1 (`shots/brsheet.png`); save and load of a
  note (`shots/savesheet.png`); 40-stage level chain, 40 level ends, credits reached (`shots/brchain.png`); 34-stage
  chain in widescreen with Match display, 34 level ends; the settings menu in widescreen play
  (`shots/bwsheet.png`), a changed volume saved to settings.cfg; hand-off test 8 of 8 (the hand-off was dropped later: see "Two downloads"). Levels were ended by force, not played.
  USA: `symbols.toml` unchanged, a 4-stage chain with 4 level ends, `tools/pkgtest.ps1` 13 of 13 on a zip with
  both programs.
- Codex, 2 rounds: all addresses confirmed by its own disassembly; hand-off points fixed. Declined: a zip with
  another game's ROM first, a damaged Brazilian ROM second and a USA ROM third starts the Brazilian program.
- The ROM's own text faults, not the port's: after a save it says "nota gravada deletada" (the line
  "successfully." was translated as "deletada." (deleted) and is shared); accented letters are smaller than their neighbours;
  the credits and "(EMPTY)" stay English.
- Not checked: a play-through by hand, a real gamepad, RecompLauncher itself, sound by ear.

## Commands

| Task | Command |
| --- | --- |
| Regenerate symbols and C code | `./regen.sh` |
| Build | `build.bat SouthParkRecompiled` (from cmd), or `./run.sh` builds first |
| Build and run N seconds | `./run.sh 20` (log in `run.log`) |
| Screenshot the window | `powershell -File tools/shot.ps1 -Out shots/x.png` |
| Run with timed screenshots | `tools/playshots.sh TOTAL "T1 T2 ..." prefix` |
| Measure CPU and frame rate | `tools/perf.sh` |
| Hunt intermittent stalls | `tools/stallhunt.sh N` |
| Random-input soak in level 1 | `tools/soak.sh SECONDS SEED` |
| Visit levels through level select | `tools/tour.sh FIRST COUNT [play_s] [seed]` |
| Save and load test, list pak notes | `tools/savetest.sh save`, `load`, `notes` |
| Contact sheet of screenshots | `powershell -File tools/sheet.ps1 -Out shots/x.png -Files a.png,b.png` |
| Flicker burst capture | `powershell -File tools/burst.ps1 -Count 20 -Save shots/x_` |
| Pack the release zips | `tools/release.sh v<version>` (build first; the tag must equal `version_string`) |
| Test a release zip | `pwsh -File tools/pkgtest.ps1 -Zip dist/...zip -Rom "South Park (USA).z64" -Work <scratch>` |
| Check `recomplauncher.json` | `python -P tools/schemacheck.py <schema.json> recomplauncher.json` |
| List missed pointer targets | `python -P tools/ptrscan.py "South Park (USA).z64" functions.txt` |

`tools/shot.ps1` uses PrintWindow, so it captures the game even when another window
covers it. `playshots.sh` passes `$SP_ARGS` to the game and opens a 640x480 window in the top right of the display and
does not take focus (`SP_WINDOW`, `SP_NOACTIVATE`), so it does not disturb other work.

Keyboard: arrows or WASD stick, X = A, C = B, Z or Space = Z, Enter = Start, Q/E = L/R,
IJKL = C buttons, TFGH = D-pad. Gamepad: A, X = B, triggers = Z, right stick = C.

Environment switches for the game: `SP_VOLUME=0..100`, `SP_NOPAD=1` (ignore gamepads),
`SP_PAD_SCRIPT` (scripted input, format in `src/main.cpp`), `SP_WINDOW=x,y,w,h`,
`SP_MENU_SCRIPT`, `SP_AUTOPLAY`, `SP_TRACE_RUMBLE=1`, `SP_STICKS=n64`, `SP_PORTS=n`, `SP_NOPAK=1`, `SP_PAK_FAIL=N[:S]` (test: fail pak block write N), `SP_GPU_LOST=N` (test: lose the D3D12 device at picture N), `SP_LEVEL_END=ms`, `SP_POKE=...`, `SP_AUDIO_DUMP=file`, `SP_TRACE_VI=1`,
`SP_DISPLAY=n` (wins over `SP_MONITOR`), `SP_MONITOR=<monitor setting>`, `SP_CRASH_AT=ms[,overflow]` (test: a null
write or a stack overflow), `SP_PAD_UNPLUG_AT=ms` (test: port 1's pad unplugged), `SP_NOCRASHBOX=1`,
`SP_CRASHBOX_TEST=file` (the crash box text goes to the file), `SP_TRACE=1` (PI DMA, RSP task log), `SP_TRACE_DL=1` (display list
address check), `SP_DUMP_AT=n` (thread stacks after n seconds; read with
`python -P tools/gamestacks.py run.log`), `SP_RT64_DEV=1`.

Inputs to edit by hand: `names.txt` (function names and flags) and `southpark.us.toml.in`.
Never edit `southpark.us.toml`, `symbols.toml` or `RecompiledFuncs/`; they are generated.

WARNING: do not pass backslash escapes through a bash heredoc in this environment.
`\n` and `\\` get rewritten. Use the editor tools, or `tools/fix_split_strings.py` to repair.

## Toolchain

- Recompiler tools (N64Recomp, RSPRecomp): `C:\RecompDev\Toolchain` clang, mingw target.
- Game + runtime + RT64: clang-cl front end with the MSVC ABI. The toolchain has no
  clang-cl, so `tools/bin/clang-cl.exe` is a launcher (`tools/clang_cl_launcher.c`) that
  runs the toolchain clang in cl mode. `build.bat` loads `vcvars64.bat` (Build Tools 18).
- Library sources are in `lib/` at these commits, with local patches saved in `patches/`:
  - N64Recomp `598ce20` + `patches/N64Recomp.patch`
  - N64ModernRuntime `e4342ae` + `patches/N64ModernRuntime.patch`
  - rt64 `23cab60` (the commit Zelda64Recomp pins) + `patches/rt64.patch`
  - n64sym `ccf4600` (signatures only), Zelda64Recomp (reference only)
  - `lib/dxc/`: dxcompiler.dll + dxil.dll from DXC release v1.10.2611, written by
    `python tools/fetch_dxc.py [zip]` (SHA-256 checked); CMake copies them beside the program (run
    cmake again after fetching), else RT64's v1.7.2212 pair with a warning. release.py refuses any
    other pair in build/ or build-br/. The two DLLs must match: the new dxil.dll with the old
    dxcompiler.dll hangs at start (2026-12-12).

## Memory layout (the hard part)

- The boot image is ROM 0x1000..0x101000, loaded at KSEG0 0x80000400.
- The boot stub at 0x80000400 writes TLB entry 31: virtual 0x00200000..0x003FFFFF
  maps to physical 0..0x1FFFFF. It then jumps to 0x0022BCE8.
- All game code is linked at virtual 0x00200400 (`jal` targets are 0x002xxxxx),
  but data is addressed through KSEG0 (0x800Axxxx..0x800Fxxxx). Same bytes, two views.
- Code ends near 0x002A72D8. Data follows. BSS is cleared up to 0x8011E000.
- "paged" code segment: ROM 0xC4000, size 0x16F10, linked at virtual 0x00400000.
  With 8 MB the game loads it whole (to 0x80780000) and calls
  `osMapTLB(0, 256K pages, 0x00400000, ...)`. With 4 MB it would demand-page it.
- The paged segment also holds libultra objects (the `osPfs*` family, 0x0040F3xx..0x004120xx).
- VM regions: the VM thread (`func_00290B10`) hands out virtual ranges from 0x00480000 up
  that mirror ROM ranges (seen: ROM 0x100000 size 0x36DCC, ROM 0x8BC1B4 size 0x10CD48).
  On hardware pages arrive through TLB miss faults (pool at 0x80106000).

How the runtime handles it (`recomp.cpp`, `sp_os.cpp`):

- Recompiled code reads memory at `rdram + addr - 0xFFFFFFFF80000000`, so a kuseg
  address V lands at `rdram + 0x80000000 + V`, inside the 4 GB reservation.
- RDRAM is a pagefile section in a placeholder reservation. `recomp::map_tlb_view`
  maps extra views of it (entry 31 at boot; the paged segment when `osMapTLB` is called).
- VM regions are plain committed memory (`recomp::commit_virtual`) filled from the ROM
  when the region is registered (hook in `func_00290978`). No faults are needed.
- Display lists seen so far carry only KSEG0 addresses. If a list ever points into a
  VM region, RT64 cannot read it (it masks addresses into RDRAM).

## Fixes that were needed (in order found)

1. `alias_vram` in N64Recomp: jump tables addressed through KSEG0.
2. Boot: `recomp_entrypoint` is native. It maps TLB 31, registers functions at the TLB
   addresses, clears BSS, calls `osInitialize` and the game main (0x00209C34). The
   original boot function re-reads the boot image from the cart through KSEG1.
3. `osPiRawStartDma` and the `OS_EVENT_PI` message: the game has no PI manager; its own
   thread (`func_0021EF2C`) does raw DMA and waits for the PI event.
4. FPU mode: the code is GCC `-mips3` and uses odd FPU registers independently.
   Every thread context is switched to FR=1 (`sp::enable_fr_mode`). Without it all
   float math is wrong (the audio frame size came out as garbage).
5. AI: the audio thread fills buffers until `osAiGetStatus` says FIFO full, and wakes on
   `OS_EVENT_AI`. The runtime returned 0 and sent the AI event every VI. Replaced by a
   two-buffer FIFO model (`osAiGetStatus_sp`, `osAiSetNextBuffer_sp`, `sp::audio_vi_tick`).
6. ultramodern `update_vi`: the retrace event did not take effect before the first
   `osViSetMode`. This game sets its mode after the first retrace.
7. ultramodern `thread_queue_remove`: only handled the queue head. `osSetThreadPri` on
   another thread corrupted the run queue ("No threads left to run!").
8. RT64: "F3DEX2.NoN.fifo 2.05 (Acclaim)" was marked unsupported. Mapped to F3DEX2.
   L3DEX2 (Acclaim) is still unsupported; not seen in use yet.
9. `func_0027D7F0` (hand-written asm) starts in the delay slot of the previous
   function's `jr ra`. Flag `o` in `names.txt` makes the two functions overlap.

## Function finding (`tools/mksyms.py`)

- Linear sweep; a function ends at `jr ra` / `j` once no forward branch passes it.
- Jump tables (`lui`/`lw`/`jr reg`) extend the function to their furthest target.
- "Filler words": object files are 8-byte aligned and the pad word is junk, not a nop.
  The sweep skips one word when the next word is a known start or a prologue.
- `names.txt` flags: `i` ignored (native or unused), `s` stub, `o` overlap.
  `range LO HI flag prefix` flags a whole address range.
- A stack prologue right after `jr ra` + delay slot always starts a new function.
- `lui`/`addiu` constants and data words that point into text count as known starts.
- A function pointer to an address the sweep did not split gives
  "Failed to find function at 0x...". Add that address to `names.txt` and regenerate.
- libultra here is a GCC build (libgultra). Only about 90 n64sym signatures match.
  The rest were named by call pattern and hardware register use.
  `tools/fninfo.py` prints those features. `tools/xref.py` finds references.

## Game facts

- Scheduler: stock `osScMain` at `func_00258D38` (messages 0x29A retrace, 0x29B SP done,
  0x29C DP done). Main loop: `func_00207044`, queue 0x800CD398 (1 retrace, 2 frame done).
- Audio thread: `func_0026E43C`. Audio lock: 0x800E7920. 22050 Hz, 368 samples per frame.
- Idle thread: `func_00209510`. VM thread: `func_00290B10`; page loader: `func_00290BFC`.
- Graphics: frame buffer 480x360 with 8 MB. Audio microcode: standard aspMain
  (text ROM 0xBAE78, size 0xE20; command table ROM 0xBC4B8), config `aspMain.us.toml`.
- Sound mixer (2026-12-24): `src/sp_audio.cpp` does the microcode's work in plain C++, bit for bit; the program no longer holds the recompiled
  microcode (`rsp/aspMain.cpp`). USA and Brazil have the same microcode and the same tables. The resampler's filter table is read from the
  game's memory (microcode data + 0xC0), not stored in the source. Known differences, all in values that nothing reads or that the microcode takes from
  its scratch memory: bytes 12 to 15 of the resampler's state, the filter's (command 14) first two history samples after an INIT, and the work
  buffer, which starts at zero in each task (heard at the end of a sound at most: the resampler reads a few samples past the data, where the
  microcode finds old bytes). Buffers that overlap (other than a move down) differ too; the sound library sends none.
  Tests: `build.bat audio_mixer_test`, then `build/audio_mixer_test.exe "South Park (USA).z64" [lists]` (random command lists, both mixers);
  in a `-DSP_TEST_AIDS=ON` build `SP_AUDIO_COMPARE=1` runs both on each of the game's own tasks and logs the count that differs.
- 0x002A3420..0x002A5BF8 is a dev-cart debugger stub (0xB1FFxxxx I/O). Stubbed.
- `0x0026A944` is the game's own memset; libultra calls it too.

## Debug aids

- `sp_crash.cpp`: crash stack with file and line (needs the .pdb), first-chance
  exception report, thread dump.
- `[[patches.hook]]` in `southpark.us.toml.in` can call `sp_debug3(label, a, b, c)`
  at any instruction. Two examples are kept as comments in that file.
