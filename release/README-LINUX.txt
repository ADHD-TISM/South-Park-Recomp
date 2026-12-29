South Park: Recompiled for Linux and the Steam Deck

WARNING: The Linux version is new. It was tested on 1 Steam Deck only, not on other Linux systems.
Keep a copy of your saves before you use them here.

YOU NEED
- A 64-bit PC with glibc 2.35 or later (Ubuntu 22.04, Fedora 36, SteamOS 3.5 or later).
- A graphics card with a Vulkan driver.
- Your own South Park ROM for the Nintendo 64, USA release: .z64, .n64, .v64 or a .zip with one.
  No ROM is included.

LINUX PC, AND STEAM DECK IN DESKTOP MODE
1. Unpack the archive into your home folder. Do not unpack it onto a FAT or exFAT card.
2. Start SouthParkLauncher.
3. Press Choose ROM and pick your ROM file. The game checks it and keeps a copy.
4. Press Play.
If the launcher does not start, copy your ROM beside play.sh, open a terminal in the folder and type:
       ./play.sh
If the game does not start, read userdata/logs/play.log.

STEAM DECK IN GAMING MODE
1. Do the steps above first, in Desktop Mode. The game must start 1 time there.
2. In the launcher, press Add to Steam. Steam must be running.
3. In the game's Properties, Compatibility: leave the Proton box OFF. This is a Linux program.
4. Go back to Gaming Mode and start it from the Library, Non-Steam.
5. Use the controller layout "Gamepad" (not "Gamepad with Mouse Trackpad" or a desktop layout).
If you move the folder later, press Add to Steam again and remove the old entry from Steam.

UPDATES
- Check for updates looks at GitHub only when you press it. Your saves, settings and ROM stay as they are.

WITH RECOMPLAUNCHER (https://recomplauncher.com)
1. Unpack the archive into your home folder.
2. Add the unpacked folder in RecompLauncher, pick your ROM on the setup screen, press Play.
3. Saves, settings and logs are then in recompdata/, not in userdata/.
4. If you choose Skip Easy Setup, name the ROM "South Park (USA).z64" and put it beside play.sh.

KEYS AND BUTTONS
- To change them: Settings in the launcher, page Keyboard or Gamepad. Each control style has its own.
- Escape, or Select on a gamepad: settings menu. Circle (B) or Escape goes back one level in it.
- F11: fullscreen on or off; the next start uses the same.
- Window mode (settings menu or launcher): Fullscreen, Windowed or Borderless.
  Borderless is fullscreen that stays in view when you use another window.

FILES
- Saves and settings: userdata/. Log: userdata/logs/play.log (the run before it: play.log.old).

NOT IN THE LINUX VERSION
- Crash report window, F12 screenshot, Direct3D 12.

LICENCES
- The program is under the GPL version 3. All licences: licenses/third-party.txt.
- The libraries in lib/ come from Ubuntu 22.04: licenses/lib-*.txt.
- The SDL2.dll and DXC files named there are not in this Linux archive.
