#!/bin/bash
# Pack the Linux program (USA) as one folder in a .tar.xz. Run on Linux, after the build.
# Usage: tools/package-linux.sh <build folder> <output folder> <version text> <launcher build folder (launcher/build.sh)>
# Never packs the ROM, userdata or the recompiled game code.
set -euo pipefail
root=$(dirname "$(dirname "$(readlink -f "$0")")")
build=$(readlink -f "$1"); out=$(readlink -f "$2"); version=$3; launcher=$(readlink -f "$4")
name=SouthParkRecompiled-$version-Linux-x86_64
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
dir=$work/$name
mkdir -p "$dir/lib" "$dir/licenses" "$dir/launcher"
strip -o "$dir/SouthParkRecompiled" "$build/SouthParkRecompiled"
if grep -qaF "$HOME" "$dir/SouthParkRecompiled"; then echo "the program holds the path of this user folder"; exit 1; fi
if grep -qaE 'SP_WARP|SP_TRACE_AIM' "$dir/SouthParkRecompiled"; then echo "a test build: run cmake -DSP_TEST_AIDS=OFF and build again"; exit 1; fi
strip -o "$dir/SouthParkLauncher" "$launcher/SouthParkLauncher"
if grep -qaE "LAUNCHER_TEST|$HOME" "$dir/SouthParkLauncher"; then echo "a test launcher, or it holds the path of this user folder"; exit 1; fi
cp "$root"/launcher/{games.json,icon.svg,Roboto-Medium.ttf} "$dir/launcher/"
echo "${version#v}" > "$dir/launcher/version.txt"
tr -d '\r' < "$root/tools/linux/play.sh" > "$dir/play.sh"
tr -d '\r' < "$root/release/README-LINUX.txt" > "$dir/README.txt"
# Linux has one window mode more.
tr -d '\r' < "$root/recomplauncher.json" | sed 's/{ "label": "Fullscreen", "set": { "fullscreen": "yes" } }/&,\n        { "label": "Borderless", "set": { "fullscreen": "borderless" } }/; s/"F11 or Alt+Enter switches while playing\./"Borderless is fullscreen that stays in view when you use another window. F11 or Alt+Enter switches while playing./' > "$dir/recomplauncher.json"
if [ "$(grep -ci borderless "$dir/recomplauncher.json")" != 2 ]; then echo "recomplauncher.json: no place for Borderless"; exit 1; fi
# SDL2 and those of its libraries that a small system may lack (play.sh uses them only without a system SDL2).
for pair in libSDL2-2.0.so.0:libsdl2-2.0-0 libXss.so.1:libxss1 libdecor-0.so.0:libdecor-0-0 libXxf86vm.so.1:libxxf86vm1 libXinerama.so.1:libxinerama1; do
    cp -L "/usr/lib/x86_64-linux-gnu/${pair%%:*}" "$dir/lib/"
    cp -L "/usr/share/doc/${pair##*:}/copyright" "$dir/licenses/lib-${pair##*:}.txt"
done
# The licence texts: the same list as the Windows zips (tools/release.py).
grep -oE "\('[^']+', 'licenses/[^']+'\)" "$root/tools/release.py" | tr -d "()'," | while read -r from to; do
    cp "$root/$from" "$dir/$to"
done
cp "$root"/licenses/* "$dir/licenses/"
chmod -R u=rwX,go=rX "$dir"; chmod 644 "$dir"/README.txt "$dir"/recomplauncher.json "$dir"/licenses/* "$dir"/lib/* "$dir"/launcher/*; chmod 755 "$dir/play.sh" "$dir/SouthParkRecompiled" "$dir/SouthParkLauncher"
tar -C "$work" --sort=name --owner=0 --group=0 --numeric-owner --mtime=2026-01-01 -cf - "$name" | xz -9 -T0 > "$out/$name.tar.xz"
sha256sum "$out/$name.tar.xz"
