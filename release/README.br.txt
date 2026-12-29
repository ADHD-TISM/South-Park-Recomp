South Park: Recompiled (Brazil)
===============================

A static recompilation of South Park (Nintendo 64, Brazil: Portuguese text) for Windows 10
or later, 64-bit. No game data is included. You need your own ROM of the Brazilian release.
For the USA release, download South Park: Recompiled instead.

How to play
-----------
1. Unzip this folder anywhere. No install and no admin rights are needed.
2. Put your ROM beside SouthParkBrazilRecompiled.exe, named "South Park (Brazil).z64".
   Or start with:  SouthParkBrazilRecompiled.exe --rom "C:\path\to\your rom.z64"
   A .z64, .n64 or .v64 file works, also inside a .zip.
   The ROM must be South Park (Brazil), game code NDTB,
   SHA-1 26623418F8C6F271BA36B68EAECB18DB19563B2B (as a .z64).
3. Start SouthParkBrazilRecompiled.exe. After the first start the game keeps its own checked
   copy of the ROM in the data folder.

With RecompLauncher (https://recomplauncher.com): add this folder, pick your ROM on the
setup screen, press Play. Settings show on the game's page. Setup checks the ROM and keeps
a copy, so Play does not need your ROM file after that.

Controls
--------
There are two control styles (settings menu > Controls > Control style). New players start
with Modern; a settings.cfg from v0.3.1 or older keeps N64; the first start opens the
settings menu once to ask.

Modern
  Gamepad: left stick walks, right stick aims, Cross jumps, R2 fires, L2 or the D-pad is
    the other fire mode (and the zoom), L1 / R1 or Triangle change the weapon, Start pauses.
  Keyboard and mouse: WASD walks, the mouse or the arrow keys aim, Space jumps, left click
    or Z fires, right click or F is the other fire mode, Q / E or the wheel change the
    weapon, Enter pauses. Click in the window to capture the mouse; Escape lets it go.

N64 (and what is the same in both)
Gamepad (up to 4, ports 1 to 4 in connection order). Buttons are named the PlayStation way;
on an Xbox pad Cross = A, Circle = B, Square = X, Triangle = Y, L1/R1 = LB/RB, L2/R2 = LT/RT,
Select = Back. Default mapping to the N64 controller:
  Left stick   move (the N64 C buttons)      Right stick  aim (the N64 stick)
  Cross        N64 A                         Square       N64 B
  L2 and R2    N64 Z                         L1 / R1      N64 L / R
  Start        N64 Start                     D-pad        N64 D-pad
  PlayStation pads (DualShock 4, DualSense) should work but are untested. If a pad acts
  wrong when the game is started from Steam, turn off Steam Input for the game.
  Set "sticks = n64" for left stick = N64 stick, right stick = C buttons.
  An N64-style pad (8BitDo 64, Nintendo's N64 pad) uses its own C buttons. In Modern its B is
  the previous kid or gadget.
  Every gamepad button can be changed: settings menu > Controls > Remap controls (below).
Keyboard (player 1 only):
  Arrows or WASD  N64 stick      IJKL   C buttons      TFGH  D-pad
  X = A    C = B    Z or Space = Z    Enter = Start    Q / E = L / R
Mouse (player 1): click in the game window to capture the mouse. It then aims like the
  N64 stick. Left button = Z, right button = R, middle button = A.
  Escape lets the mouse go (and opens the settings menu); click again to capture it.
F11 or Alt+Enter switches fullscreen; the next start uses the same.
Window mode (settings menu > Display): Fullscreen, Windowed or Borderless. Fullscreen
minimizes when you use another window; Borderless stays in view.
F12 saves a screenshot of the window (without the settings menu) as a PNG in the
"screenshots" folder of the data folder.
In the game's own menus the gamepad always uses Cross (N64 A), Circle (N64 B), Start, the
D-pad and either stick, whatever the mapping.

Settings menu
-------------
Escape on the keyboard, or Select (Back) or the PS (Guide) button on a gamepad, opens the
settings menu at any time. The game stands still while it is open. The icons at the left are
its sections: Game, Display, Sound, Controls and Help.
- Up / down choose a row, left / right change it, Cross or Enter selects.
- L1 / R1 or Q / E change the section. Or go left from "Resume" to the icons; up / down
  choose there, right goes back to the rows. In a section up / down go round.
- Circle, Escape or Backspace goes back one level: from a row to the icons, from the icons
  to the game. On "Resume" it goes back to the game at once. Select closes the menu from
  anywhere.
- Triangle or Delete sets the chosen row to its default.
- Mouse: click a row for its next value, right-click for the one before; click on the
  volume bar to set the volume.
The settings apply at once and are saved to settings.cfg.
"Reset settings" (press twice) sets every row back to its default; your keys and buttons
stay. "Exit game" (press twice) ends the game.
"Test rumble" shakes every connected gamepad for half a second. "Dead zone" sets the gamepad
aim stick's dead zone (deadzone, below). "Monitor" picks the monitor the game opens on:
Primary (the default), Auto (a 3440x1440 monitor if there is one, else the primary), or one
by its name (from the next start).
Help: "Copy log" puts this run's log on the clipboard for a bug report (about 56 KB
at most: the start and the end of a long log; your user folder written as
%USERPROFILE%); "Log detail" set to Verbose adds player 1's gamepad presses and a
frame-rate line each second to the log, for a bug report (up to 15 MB an hour: attach
logs\southpark.log instead of Copy log; set it back afterwards); "About" shows the
version and the licences.

"Control style" switches between N64 (the game's own aiming and walking) and Modern. In
Modern the mouse and the right stick turn the view at once, the view stays where you
aim, and walking starts and stops quickly. Each style keeps its own keys and buttons; the
Remap controls page shows and changes those of the style in use. Both styles share the rest: the
sticks' jobs, the dead zone, mouse aim on or off, and all speeds. "Reset" sets the sticks'
jobs and the mouse settings back for both.

"Remap controls" opens a page of its own. The switch at its top shows one of two views:
- Gamepad: a picture of a gamepad with what each button does in the game beside it (fire,
  jump, next gadget, ...). Choose a button; left / right change what it does; Cross, then
  another gamepad button, swaps the two. Each stick can take the other stick's job or none.
- Keyboard and mouse: each action with its keys. Choose one, press Enter, then the new
  key, or click a mouse button (left, middle or right). Below them: mouse aim on or off, mouse speed, mouse up and down, mouse buttons.
"Reset" puts the shown view back to the defaults. Circle or Backspace goes back a page.
In the N64 style the actions follow the game's own CONTROL TYPE (game Options): TO-ROCK (the default: the
stick looks and turns, the C buttons move) or BROWN-EYE (the stick moves and turns, C up
and C down look). The page names the one in use. With BROWN-EYE, "Look up and down"
swaps C up and C down, and the mouse's up and down press them. The Modern style works the
same with both; the page then names "Modern".

Saving
------
The game saves to a Controller Pak after a finished level. The pak is the file
controllerpak-br.mpk in the data folder (a standard 32 KB pak image).
In the "save new note?" box the cursor starts on NO: move up, then accept. Gamepad: up, then
Cross (A on an Xbox pad). Keyboard: Up arrow, then E in the Modern style or X in the N64
style (unless you changed those keys).

Settings
--------
settings.cfg in the data folder, made on the first start, one commented line per option:
volume, fullscreen, msaa, fxaa (off or on; not with filter fsr, and nearest turns sharp with it), resolution, filter (sharp, fsr, bilinear or nearest), aspect (original or expand = widescreen),
framerate (native = Native 60, or original; 60, 120, 240 and display work only from this file),
control_style (modern or n64), modern_invert_look (yes: in the Modern style, push up to
look down), sticks, invert_look (the N64 style), api, gpu (auto, nvidia, amd, intel, or part of the card's
name, for PCs with more than one graphics card), fps_counter (on shows game frames and shown
pictures per second in the top-left corner; also in the in-game menu), monitor (primary,
auto, or a monitor's name or part of it, as the log lists them at start), log_level
(normal or verbose; "Log detail" in the menu; verbose can cost some speed).
Any option also works on the command line:  --set aspect=expand

Controls can be changed there too (the Modern style's have modern_ before the name, as in
modern_key_a): key_a, key_b, key_z, key_start, key_l, key_r, key_c_up,
key_c_down, key_c_left, key_c_right, key_d_up, key_d_down, key_d_left, key_d_right,
key_stick_up, key_stick_down, key_stick_left, key_stick_right take up to 4 key names each
(for example: key_a = x, left shift). pad_a, pad_b, pad_z, pad_start, pad_l, pad_r,
pad_c_up, pad_c_down, pad_c_left, pad_c_right, pad_d_up, pad_d_down, pad_d_left and
pad_d_right take gamepad control names (a, b, x, y, start, leftshoulder, rightshoulder,
leftstick, rightstick, lefttrigger, righttrigger, dpup, dpdown, dpleft, dpright).
pad_stick (the N64 stick) and pad_c_stick (the C buttons) name a stick: auto (follow
"sticks"), left, right or none. Mouse: mouse (on or off), mouse_sensitivity (1 to 100),
mouse_invert_y (yes: mouse up looks down), mouse_left, mouse_middle, mouse_right (one N64
button each: a, b, z, start, l, r, c_up, ..., d_right, or none).
turn_sensitivity and look_sensitivity (10 to 200, percent; also "Turn speed" and "Look
speed" in the in-game menu) scale the gamepad and keyboard stick. Modern style: 200 is twice
as fast, 50 half as fast, for every player. N64 style: below 100 slower, above 100 a gamepad
stick reaches the game's top speed with a smaller push (never faster; keys already push
fully), and Look speed applies to player 1 with the TO-ROCK control type.
deadzone (0 to 50, percent of a full push, default 15): the gamepad aim stick does
nothing until pushed this far, then moves from slow to full speed over the rest of the
push (0 and 5 leave only the game's own small dead zone). Raise it if the view creeps on
its own.
RecompLauncher shows the keyboard keys and the mouse settings on the game's page.

Data folder
-----------
"userdata" beside the program. Pass --data <folder> to use another one.
It holds settings.cfg, controllerpak-br.mpk, the checked ROM copy and logs\southpark.log.
If the game fails, send logs\southpark.log with your report.
If the graphics card stopped (exit code 6), start the game once more: that run records the
card's last steps (Direct3D 12 only; it can be a little slower), so if it stops again, the log
says more. gpu-lost.txt in the logs folder turns this on; a normal Direct3D 12 run removes it.
After a crash the logs folder also holds southpark.dmp, a small memory snapshot (under
1 MB, about 2 MB after a stack overflow) for finding the cause. It stays on this PC; nothing
is sent anywhere. It holds folder paths that can show your Windows user name, so send it only
when asked for it. A message then says where these files are and offers to open the folder
(not when RecompLauncher started the game: it shows its own message).

Exit codes: 0 normal, 1 start-up error, 3 ROM missing or wrong,
4 a crash report hung and was cut off (the report so far is in logs\southpark.log),
5 the ROM copy in the data folder could not be read (another program had it open: try again),
6 the graphics driver stopped working or ran out of memory.

Licences
--------
This program is built on N64Recomp (MIT), N64ModernRuntime (GPL-3.0), RT64 (MIT) and the
libraries they use; it ships SDL2 (zlib) and the DirectX Shader Compiler DLLs beside it.
dxil.dll is Microsoft's; its use is under the Microsoft Software License Terms in
licenses/DXC-LICENSE-MS.txt.
licenses/third-party.txt lists every one with its version or commit and its licence; the licence texts
are in the same "licenses" folder. The program as a whole is under the GNU General Public License version 3. The source for this build is in the
archive SouthParkRecompiled-<version>-source.zip published with it, and at
https://github.com/ADHD-TISM/South-Park-Recomp

Controller picture adapted from "360 controller.svg" by Alphathon (Wikimedia Commons,
https://commons.wikimedia.org/wiki/File:360_controller.svg), CC BY-SA 3.0; labels, button
letters and logo removed, face buttons made grey. The adapted picture is under CC BY-SA 4.0. Licence texts: licenses/CC-BY-SA-4.0.txt
and licenses/CC-BY-SA-3.0.txt; details in licenses/controller-picture.txt.

South Park is a trademark of Comedy Central. This project is not affiliated with or
endorsed by Comedy Central, Acclaim, Iguana Entertainment or Nintendo.
