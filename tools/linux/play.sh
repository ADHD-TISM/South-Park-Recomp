#!/bin/sh
# Starts South Park: Recompiled on Linux and the Steam Deck. Options are passed on to the game.
# RecompLauncher starts it too (recomplauncher.json), for the setup step and for Play.
here=$(dirname "$(readlink -f "$0")")
cd "$here" || exit 1
exe=./SouthParkRecompiled
data=${RECOMPLAUNCHER_DATA:-userdata}
mkdir -p "$data/logs" || exit 1
log=$data/logs/play.log
[ -f "$log" ] && mv -f "$log" "$log.old"

# The system's own SDL2 knows its screen, sound and gamepads best; the copy in lib is for systems without one.
sdl=system
if ! PATH="$PATH:/usr/sbin:/sbin" ldconfig -p 2>/dev/null | grep -q 'libSDL2-2\.0\.so\.0.*x86-64'; then
    LD_LIBRARY_PATH="./lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
    export LD_LIBRARY_PATH
    sdl=bundled   # "./lib": a full path with a ":" in it would be split there
fi
# Steam's Gaming Mode has no window manager: start fullscreen there.
if [ "$XDG_CURRENT_DESKTOP" = gamescope ] || [ -n "$GAMESCOPE_WAYLAND_DISPLAY" ]; then
    export RECOMPLAUNCHER_MODE=bigpicture
fi
{
    echo "build $(sha256sum "$exe" | cut -c1-16), SDL2 $sdl, session ${XDG_SESSION_TYPE:-?} ${XDG_CURRENT_DESKTOP:-?}"
    (. /etc/os-release 2>/dev/null; echo "system ${PRETTY_NAME:-?}, kernel $(uname -r)")
    ldd "$exe" | grep 'not found'
} > "$log" 2>&1
# RecompLauncher gives the setup step the ROM, reads the output and ends the program itself: the game takes this script's place.
if [ -n "$RECOMPLAUNCHER" ]; then
    exec "$exe" "$@"
fi
# The first start needs the ROM: any ROM or zip file beside this script; the game checks it and keeps a copy.
if [ ! -f userdata/southpark.n64.us.1.0.z64 ]; then
    for rom in "South Park (USA).z64" *.[zZ]64 *.[nN]64 *.[vV]64 *.[zZ][iI][pP]; do
        if [ -f "$rom" ]; then
            set -- --rom "$rom" "$@"
            break
        fi
    done
fi
"$exe" "$@" >> "$log" 2>&1
code=$?
echo "exit code $code" >> "$log"
exit $code
