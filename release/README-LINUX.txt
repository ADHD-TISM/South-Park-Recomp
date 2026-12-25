South Park: Recompiled for Linux and the Steam Deck - TEST BUILD

WARNING: This build is a test. The test build before it passed a short test on 1 Steam Deck.
Keep a copy of your saves before you use them here.

YOU NEED
- A 64-bit PC with glibc 2.35 or later (Ubuntu 22.04, Fedora 36, SteamOS 3.5 or later).
- A graphics card with a Vulkan driver.
- Your own South Park ROM for the Nintendo 64, USA release: .z64, .n64, .v64 or a .zip with one.
  No ROM is included.

LINUX PC, AND STEAM DECK IN DESKTOP MODE
1. Unpack the archive into your home folder. Do not unpack it onto a FAT or exFAT card.
2. Copy your ROM into the unpacked folder, beside play.sh.
3. Start play.sh. If a double-click opens a text editor, open a terminal in the folder and type:
       ./play.sh
4. If nothing starts, read userdata/logs/play.log.

WITH RECOMPLAUNCHER (https://recomplauncher.com)
1. Unpack the archive into your home folder.
2. Add the unpacked folder in RecompLauncher, pick your ROM on the setup screen, press Play.
3. Saves, settings and logs are then in recompdata/, not in userdata/.
4. If you choose Skip Easy Setup, name the ROM "South Park (USA).z64" and put it beside play.sh.

STEAM DECK IN GAMING MODE
1. Do the steps above first, in Desktop Mode. The game must start 1 time there.
2. Steam does not accept play.sh itself ("Unsupported file type"). Make a shortcut file for it:
   open a terminal in the unpacked folder and paste this line:
       printf '[Desktop Entry]\nType=Application\nName=South Park Recompiled\nExec="%s/play.sh"\n' "$PWD" > SouthPark.desktop
   Then right-click SouthPark.desktop and choose "Add to Steam".
   If you move the folder later, do this step again.
3. In the game's Properties, Compatibility: leave the Proton box OFF. This is a Linux program.
4. Go back to Gaming Mode and start it from the Library, Non-Steam.
5. Use the controller layout "Gamepad" (not "Gamepad with Mouse Trackpad" or a desktop layout).

KEYS
- Escape, or Select on a gamepad: settings menu.
- F11: fullscreen on or off.

FILES
- Saves and settings: userdata/. Log: userdata/logs/play.log (the run before it: play.log.old).

NOT IN THIS BUILD
- Crash report window, F12 screenshot, Direct3D 12.

LICENCES
- The program is under the GPL version 3. All licences: licenses/third-party.txt.
- The libraries in lib/ come from Ubuntu 22.04: licenses/lib-*.txt.
- The SDL2.dll and DXC files named there are not in this Linux archive.
