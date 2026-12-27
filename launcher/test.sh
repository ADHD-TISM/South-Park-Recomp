#!/bin/bash
# Drives the scripted launcher (LAUNCHER_TEST=1 launcher/build.sh <out>) with a stand-in game, a local update server and a
# stand-in Steam. No ROM, no window. Usage: launcher/test.sh <out> [folder for screenshots] [rom|settings|keys|steam|updates|games]
here=$(dirname "$(readlink -f "$0")"); out=$(readlink -f "$1"); shots=${2:-}
if [ -z "${3:-}" ]; then   # all groups at the same time
    jobs=(); for g in rom settings keys steam updates games; do bash "$0" "$out" "$shots" $g & jobs+=($!); done
    code=0; for j in "${jobs[@]}"; do wait "$j" || code=1; done; exit $code
fi
T=$(mktemp -d); trap 'kill $server 2>/dev/null; chmod -R u+w "$T"; rm -rf "$T"' EXIT
export SDL_VIDEODRIVER=dummy SDL_RENDER_DRIVER=software HOME=$T/home
unset XDG_DATA_HOME GAMESCOPE_WAYLAND_DISPLAY XDG_CURRENT_DESKTOP
pass=0; bad=0
ok() { if eval "$2"; then pass=$((pass+1)); else bad=$((bad+1)); echo "FAILED: $1"; sed 's/^/    /' "$T/log"; grep -h "^modern_pad" "$T/pkg/userdata/settings.cfg" 2>/dev/null; fi; }
package() {   # folder version
    mkdir -p "$1/launcher" "$1/licenses"; echo "$2" > "$1/launcher/version.txt"; echo "$2" > "$1/licenses/a.txt"
    cp "$out/SouthParkLauncher.test" "$1/SouthParkLauncher"
    cp "$here/games.json" "$here/Roboto-Medium.ttf" "$here/icon.svg" "$1/launcher/"; tr -d '\r' < "$here/../recomplauncher.json" > "$1/recomplauncher.json"
    cat > "$1/play.sh" <<'G'
#!/bin/sh
here=$(dirname "$(readlink -f "$0")"); d=$here/userdata; mkdir -p "$d"; echo "$*" >> "$d/calls"; echo "$(cat "$here/launcher/version.txt") $*" >> "$d/versions"
case "$*" in
  *--prepare*--rom=*slow*) sleep 2; exit 3;;
  *--prepare*--rom=*good*) : > "$d/southpark.n64.us.1.0.z64"; : > "$d/setup.done"; exit 0;;
  *--prepare*--rom=*) exit 3;;
  *--prepare*) : > "$d/setup.done"; exit 0;;
esac
exit $(cat "$here/code" 2>/dev/null || echo 0)
G
    chmod +x "$1/play.sh"
}
go() { LAUNCHER_TEST_SCRIPT="$1" timeout 30 "$T/pkg/SouthParkLauncher" > "$T/log" 2>&1 || echo "[exit $?]" >> "$T/log"; ! says "[exit 124]" || { bad=$((bad+1)); echo "FAILED: no end after 30 s: $1"; }; }
says() { grep -qF "$1" "$T/log"; }
fresh() { rm -rf "$T/pkg"; package "$T/pkg" "${1:-0.3.6}"; }
mkdir -p "$T/home/Downloads/Folder" "$T/bin" "$T/web/repos/ADHD-TISM/South-Park-Recomp/releases"; : > "$T/home/Downloads/good.z64"; : > "$T/home/Downloads/other.v64"; : > "$T/home/Downloads/slow.z64"; : > "$T/home/Downloads/note.txt"

# ROM and Play
rom() {
fresh
go "shot:$T/home.bmp drop:$HOME/Downloads/other.v64 wait:3 idle wait:3 quit"
ok "a wrong ROM is refused with the game's own words" 'says "not the USA release" && [ ! -e "$T/pkg/userdata/setup.done" ]'
# Choose ROM: focus goes to the list by keyboard: Back, then the places, then the files.
go "key:Return wait:5 shot:$T/rom.bmp key:Escape wait:3 drop:$HOME/Downloads/good.z64 idle wait:3 key:Return wait:3 shot:$T/ready.bmp quit"
ok "a good ROM is taken" 'says "Your ROM is ready" && [ -e "$T/pkg/userdata/setup.done" ]'
go "drop:$HOME/Downloads/other.v64 wait:3 quit"
ok "a file dropped on a finished setup is not taken" 'says "You already have a ROM"'
go "key:Return wait:9 quit"
ok "Play starts the game and the launcher comes back" 'grep -q -- "^--data $T/pkg/userdata$" "$T/pkg/userdata/calls" && ! says "[box]"'
: > "$T/pkg/userdata/calls"
( cd "$T/pkg" && LAUNCHER_TEST_SCRIPT="wait:5 key:Return wait:5 key:Return wait:9 quit" timeout 20 ./SouthParkLauncher --after 6 > "$T/log" 2>&1 )
ok "after a message at start, the focus is on Play" 'grep -q "^--data" "$T/pkg/userdata/calls"'
( cd "$T/pkg" && LAUNCHER_TEST_SCRIPT="wait:5 quit" timeout 20 ./SouthParkLauncher --after 6 > "$T/log" 2>&1 )
ok "a game error is shown" 'says "graphics driver stopped working"'
( cd "$T/pkg" && LAUNCHER_TEST_SCRIPT="wait:5 quit" timeout 20 ./SouthParkLauncher --after 139 > "$T/log" 2>&1 )
ok "an unknown end is shown" 'says "stopped with code 139"'
: > "$T/pkg/userdata/calls"
( cd "$T/pkg" && LAUNCHER_TEST_SCRIPT="wait:5 key:Return wait:4 drop:$HOME/Downloads/good.z64 wait:3 idle wait:3 quit" timeout 20 ./SouthParkLauncher --after 3 > "$T/log" 2>&1 )
ok "after a damaged copy a new ROM is taken" 'says "Your ROM is ready" && grep -q -- "--rom=.*good" "$T/pkg/userdata/calls"'
mv "$T/pkg/launcher/Roboto-Medium.ttf" "$T/font"; go "quit"; ok "a missing font is an error with words" 'says "Could not read" && says "[exit 1]"'; mv "$T/font" "$T/pkg/launcher/Roboto-Medium.ttf"
rm "$T"/pkg/userdata/*.*; go "drop:$HOME/Downloads/slow.z64 wait:3 key:Up key:Return wait:3 quit idle wait:3 quit"
ok "Quit during a job waits for it" 'says "not the USA release" && ! says "[exit"'
touch "$T/pkg/userdata/southpark.n64.us.1.0.z64"; go "idle wait:3 quit"
ok "files of an older version are checked without a new ROM" '[ -e "$T/pkg/userdata/setup.done" ]'

}

# Settings
settings() {
fresh
go "values key:Down key:Return wait:4 shot:$T/picture.bmp quit"
ok "without a settings file: the new file's values" 'says "[value] control_style=modern" && says "[value] framerate=native"'
mkdir -p "$T/pkg/userdata"; printf '# my note\nvolume = 35\nframerate = 120\n' > "$T/pkg/userdata/settings.cfg"
# Down 3: from the page tabs into the first row (Window mode); Right: Fullscreen.
go "key:Down key:Return wait:4 key:Down key:Right key:Return wait:4 values shot:$T/changed.bmp quit"
ok "a change is saved, the rest stays" 'grep -q "^# my note$" "$T/pkg/userdata/settings.cfg" && grep -q "^volume = 35$" "$T/pkg/userdata/settings.cfg" && grep -q "^framerate = 120$" "$T/pkg/userdata/settings.cfg" && grep -q "^fullscreen = yes$" "$T/pkg/userdata/settings.cfg"'
# The Sound page has 1 row: Volume. Space takes the slider, 3 presses, Space lets go.
go "key:Down key:Return wait:4 key:Right key:Return wait:4 key:Down key:Space wait:4 key:Right wait:4 key:Right wait:4 key:Right wait:4 key:Space wait:4 shot:$T/sound.bmp quit"
ok "a slider moves 1 step per press" 'grep -q "^volume = 50$" "$T/pkg/userdata/settings.cfg"'
rm "$T/pkg/userdata/settings.cfg"
go "key:Down key:Return wait:4 key:Down key:Right key:Return wait:4 key:Up key:Right key:Right key:Return wait:4 shot:$T/controls.bmp size:900x600 wait:5 shot:$T/small.bmp quit"
ok "the first change starts the file as RecompLauncher does" 'grep -q "^control_style = modern$" "$T/pkg/userdata/settings.cfg" && grep -q "^framerate = native$" "$T/pkg/userdata/settings.cfg"'
}

# New keys and buttons
keys() {
fresh; go "drop:$HOME/Downloads/good.z64 idle wait:3 quit"
# Pages: Picture, Sound, Controls, Keyboard, Gamepad. Down from the tab: the first action (next kid); 2 more: Fire.
board="key:Down key:Return wait:4 key:Right key:Right key:Right key:Return wait:4"; pads="$board key:Right key:Return wait:4"; cfg=$T/pkg/userdata/settings.cfg
line() { grep -qx "$1" "$cfg"; }
# With the gamepad only: A opens the row, A is the new button, and A does not open the row again.
go "pad: $pads shot:$T/gamepad.bmp pad:dpdown pad:dpdown pad:dpdown pad:a ms:200 shot:$T/press.bmp pad:a wait:4 shot:$T/taken.bmp pad:dpdown pad:dpdown pad:a ms:200 pad:back pad:dpdown pad:a ms:200 pad:b wait:4 quit"
ok "a new button for Fire; Jump had it and gets the old one" 'line "modern_pad_z = a" && line "modern_pad_r = b" && line "modern_pad_l = righttrigger"'
go "pad: $pads key:Down key:Down key:Down key:Return ms:200 pad:lefttrigger wait:4 key:Down key:Return ms:200 pad:back wait:4 quit"
ok "a trigger is taken, Select cancels" 'line "modern_pad_z = lefttrigger" && line "modern_pad_d_up = dpup" && ! grep -q "^modern_pad_start " "$cfg"'
go "$board shot:$T/keyboard.bmp key:Down key:Down key:Down key:Return ms:200 key:Down wait:3 key:Return ms:200 key:U wait:3 key:Return ms:200 key:F11 wait:3 key:Escape wait:15 quit"
ok "a key is taken and does not move the focus; F11 is refused, Escape cancels" 'line "modern_key_z = u" && line "modern_key_stick_down = Z, Left Ctrl" && [ $(grep -c "^modern_key" "$cfg") = 2 ]'
go "$pads key:Up key:Up key:Up key:Down key:Down key:Down $(printf 'key:Down %.0s' $(seq 10)) key:Return wait:4 shot:$T/reset.bmp quit"
ok "Reset this page brings the defaults back" 'line "modern_pad_z = righttrigger" && line "modern_pad_r = a" && line "modern_pad_a = rightshoulder, y" && line "modern_key_z = u"'
printf 'control_style = n64\n' > "$cfg"; go "pad: $pads key:Down key:Return ms:200 pad:b wait:4 quit"
ok "the N64 style has its own buttons" 'line "pad_a = b" && ! grep -q "^modern_pad" "$cfg"'
# Steam's desktop layout can send the pad's copy of a press after the key has answered.
rm "$cfg"; go "pad: $board key:Down key:Down key:Down key:Return ms:200 with:Return pad:a ms:300 wait:3 key:U wait:4 quit"
ok "the second copy of the answering press does not open the row again" 'line "modern_key_z = return"'
# Move forward has no button of its own to give back.
rm -f "$cfg"; go "pad: $pads $(printf 'key:Down %.0s' $(seq 7)) key:Return ms:200 drop:$HOME/Downloads/good.z64 wait:4 pad:a wait:4 shot:$T/lost.bmp quit"
ok "the action that lost its only button is named; a file dropped while a press is awaited is not taken" 'line "modern_pad_c_up = a" && says "\"Jump\" has no button now" && ! says "Your ROM is ready"'

}

# Steam
steam() {
fresh
steam="key:Down key:Down key:Return idle wait:4 quit"
printf '#!/bin/sh\necho "$1" >> "%s/steamcalls"\n' "$T" > "$T/bin/steam"; printf '#!/bin/sh\n[ -e "%s/on" ]\n' "$T" > "$T/bin/pgrep"; chmod +x "$T"/bin/*
PATH=$T/bin:$PATH go "$steam"; entry=$HOME/.local/share/applications/south-park-recompiled.desktop
ok "Steam not running: menu entry only" 'says "Steam is not running" && [ -x "$entry" ] && [ ! -e "$T/steamcalls" ]'
ok "the menu entry starts the launcher" 'grep -qF "Exec=\"$T/pkg/SouthParkLauncher\"" "$entry"'
: > "$T/on"; PATH=$T/bin:$PATH go "key:Down key:Down key:Return wait:4 key:Return idle wait:4 quit"
ok "a second time asks first, then tells Steam" 'says "Add it again?" && says "Sent to Steam" && grep -q "^steam://addnonsteamgame/%2F.*south-park-recompiled.desktop$" "$T/steamcalls"'

}

# Updates
updates() {
fresh
port=$((20000 + RANDOM % 20000)); python3 -m http.server -d "$T/web" -b 127.0.0.1 $port > /dev/null 2>&1 & server=$!
for _ in $(seq 50); do curl -s "http://127.0.0.1:$port/" > /dev/null && break; sleep 0.1; done
export LAUNCHER_TEST_API=http://127.0.0.1:$port
api=$T/web/repos/ADHD-TISM/South-Park-Recomp/releases/latest
release() {   # version, folder to pack (none: no Linux package), checksum in place of the right one
    if [ -z "$2" ]; then echo "{\"tag_name\":\"$1\",\"assets\":[]}" > "$api"; return; fi
    tar -C "$(dirname "$2")" -cJf "$T/web/p.tar.xz" "$(basename "$2")"
    echo "{\"tag_name\":\"$1\",\"assets\":[{\"name\":\"SP-$1-Linux-x86_64.tar.xz\",\"size\":$(stat -c %s "$T/web/p.tar.xz"),\"digest\":\"sha256:${3:-$(sha256sum "$T/web/p.tar.xz" | cut -c1-64)}\",\"browser_download_url\":\"$LAUNCHER_TEST_API/p.tar.xz\"}]}" > "$api"
}
check="key:Down key:Down key:Right key:Return idle wait:4"
version() { grep -q "$1" "$T/pkg/launcher/version.txt" && grep -q "$1" "$T/pkg/licenses/a.txt"; }
fresh; mkdir -p "$T/pkg/userdata"; echo save > "$T/pkg/userdata/controllerpak.mpk"; echo rom > "$T/pkg/mine.z64"
release v0.3.6 "";                      go "$check quit"; ok "same version" 'says "You have the newest version"'
LD_PRELOAD=/none.so go "$check quit"; ok "the loader's warnings under Steam do no harm" 'says "You have the newest version"'
release v0.3.7 "";                      go "$check quit"; ok "a release without Linux" 'says "No Linux package yet"'
package "$T/new/SP" 0.3.7
release v0.3.7 "$T/new/SP" "$(printf '0%.0s' $(seq 64))"
go "$check key:Return idle wait:4 quit"; ok "a wrong checksum is refused, the download is gone" 'says "wrong checksum" && [ -z "$(ls "$T/pkg/.update")" ] && grep -q 0.3.6 "$T/pkg/launcher/version.txt"'
mkdir "$T/new/SP/userdata"; release v0.3.7 "$T/new/SP"
go "$check key:Return idle wait:4 quit"; ok "a package with a save folder is refused" 'says "does not hold the files" && grep -q 0.3.6 "$T/pkg/launcher/version.txt"'
rmdir "$T/new/SP/userdata"; release v0.3.7 "$T/new/SP"
chmod 555 "$T/pkg/licenses"; go "$check key:Return idle wait:4 quit"
ok "a failed exchange is undone" 'says "Your version is unchanged" && grep -q 0.3.6 "$T/pkg/launcher/version.txt" && grep -q 0.3.6 "$T/pkg/licenses/a.txt" && [ ! -e "$T/pkg/.update/swapping" ]'
chmod 755 "$T/pkg/licenses"
go "$check shot:$T/update.bmp drop:$HOME/Downloads/slow.z64 wait:3 key:Return idle wait:4 quit"
ok "an update goes in and keeps save and ROM, a file dropped on the question does no harm" 'grep -q 0.3.7 "$T/pkg/launcher/version.txt" && grep -q 0.3.7 "$T/pkg/licenses/a.txt" && grep -q save "$T/pkg/userdata/controllerpak.mpk" && [ -e "$T/pkg/mine.z64" ]'
ok "the old version is cleared at the next start" '[ ! -e "$T/pkg/.update" ]'
# Stopped in the middle: new and old files are mixed.
mkdir "$T/pkg/.update"; : > "$T/pkg/.update/swapping"; echo 0.3.6 > "$T/pkg/licenses/a.txt"; mv "$T/web/p.tar.xz" "$T/web/away"
go "wait:3 key:Return wait:3 $check key:Return idle wait:4 quit"
ok "a stopped update is told, and a failed repair keeps the mark" 'says "An update did not finish" && says "still unfinished" && [ -e "$T/pkg/.update/swapping" ]'
mv "$T/web/away" "$T/web/p.tar.xz"; go "wait:3 key:Return wait:3 $check key:Return idle wait:4 quit"
ok "a stopped update is repaired by the same version" 'version 0.3.7 && [ ! -e "$T/pkg/.update" ]'
# Escape takes the focus away, then it goes to Play: that must not start the game during an update.
printf '#!/bin/bash\n[[ "$*" == *package.tar.xz* ]] && sleep 2\nexec %s "$@"\n' "$(command -v curl)" > "$T/bin/curl"; chmod +x "$T/bin/curl"
rm -r "$T/new/SP"; package "$T/new/SP" 0.3.8; release v0.3.8 "$T/new/SP"; : > "$T/pkg/userdata/southpark.n64.us.1.0.z64"; : > "$T/pkg/userdata/setup.done"
old() { echo 0.3.6 | tee "$T/pkg/launcher/version.txt" > "$T/pkg/licenses/a.txt"; : > "$T/pkg/userdata/versions"; }
old
PATH=$T/bin:$PATH go "$check key:Return wait:9 key:Escape wait:5 key:Return wait:5 shot:$T/busy.bmp idle wait:4 quit"
ok "Play does nothing during an update" '! grep -q "^0.3.6 --data" "$T/pkg/userdata/versions" && version 0.3.8'
# A restarted launcher would run the script again and find the newest version.
old; PATH=$T/bin:$PATH go "$check key:Return wait:9 close"; rm "$T/bin/curl"
ok "closing the window during an update ends the launcher after it" 'version 0.3.8 && ! says "You have the newest version" && ! says "[exit"'
release v0.3.9 "$T/new/SP"; exec 9< "$T/pkg"; flock 9; go "$check key:Return idle wait:4 quit"; exec 9<&-
ok "a second launcher does not update" 'says "Another launcher window"'
echo "<html>" > "$api"; go "$check quit"; ok "an answer that is not GitHub's is told in words" 'says "cannot read" && ! says "json"'
kill $server; go "$check quit"; ok "no network" 'says "Could not reach GitHub"'

}

# 2 games in the list
games() {
fresh; package "$T/two" 1.0; sed -i 's/South Park: Recompiled/Second Game: Recompiled/' "$T/two/recomplauncher.json"
echo '{"games":[{"folder":".."},{"folder":"../../two"}]}' > "$T/pkg/launcher/games.json"
go "shot:$T/two.bmp quit"; ok "2 games start" '! says "[box]" && [ -s "$T/two.bmp" ]'
rm "$T/pkg/launcher/games.json"; go "quit"; ok "a missing list is an error, not a crash" 'says "Could not read"'
}

$3
if [ -n "$shots" ] && ls "$T"/*.bmp > /dev/null 2>&1; then mkdir -p "$shots"; cp "$T"/*.bmp "$shots/"; fi
echo "$3: $pass passed, $bad failed"; [ $bad = 0 ]
