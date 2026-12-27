#!/bin/bash
# Builds the Linux launcher and its test. Run on Linux: launcher/build.sh <output folder>
# LAUNCHER_TEST=1 also builds the scripted version that launcher/test.sh drives.
set -euo pipefail
# The old kind of rpath: it also finds the libraries that the SDL2 in lib/ needs.
here=$(dirname "$(readlink -f "$0")"); root=$(dirname "$here"); out=$1
imgui=$root/lib/rt64/src/contrib/imgui
mkdir -p "$out/obj"
flags="-std=c++20 -O2 -Wall -Wextra -ffile-prefix-map=$root=. -I$imgui -I$imgui/backends -I$root/lib/rt64/src/contrib/json $(sdl2-config --cflags)"
for f in "$imgui"/imgui.cpp "$imgui"/imgui_draw.cpp "$imgui"/imgui_tables.cpp "$imgui"/imgui_widgets.cpp \
         "$imgui"/backends/imgui_impl_sdl2.cpp "$imgui"/backends/imgui_impl_sdlrenderer2.cpp; do
    g++ $flags -c "$f" -o "$out/obj/$(basename "$f").o" &
done
link="-static-libstdc++ -static-libgcc -Wl,--disable-new-dtags,-rpath,\$ORIGIN/lib -lSDL2 -pthread"
g++ $flags -c "$here/main.cpp" -o "$out/obj/main.o" &
if [ -n "${LAUNCHER_TEST:-}" ]; then g++ $flags -DLAUNCHER_TEST -c "$here/main.cpp" -o "$out/obj/maintest.opp" & fi
g++ $flags "$here/test.cpp" -o "$out/launcher_test" &
for job in $(jobs -p); do wait "$job"; done
g++ "$out"/obj/*.o -o "$out/SouthParkLauncher" $link
if [ -n "${LAUNCHER_TEST:-}" ]; then
    mv "$out/obj/main.o" "$out/obj/main.keep"
    g++ "$out"/obj/*.o -x none "$out/obj/maintest.opp" -o "$out/SouthParkLauncher.test" $link
    mv "$out/obj/main.keep" "$out/obj/main.o"
fi
