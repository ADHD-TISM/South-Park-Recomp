# Sourced by the test scripts. SP_REGION=br in the environment tests the Brazilian program.
# Sets PAK (Controller Pak file), BUILD (folder), EXE (without .exe), ROM (file in the project folder), DATA (scratch data folder;
# never build/userdata, which holds the owner's saves).
case "${SP_REGION:-us}" in
br) BUILD=build-br; EXE=SouthParkBrazilRecompiled; ROM="South Park (Brazil).z64"; PAK=controllerpak-br.mpk; DATA=shots/data-$EXE ;;
*) BUILD=build; EXE=SouthParkRecompiled; ROM="South Park (USA).z64"; PAK=controllerpak.mpk; DATA=shots/data-$EXE ;;
esac
# A caller's own scratch folder (tools/savetest.sh). Only under shots/: playshots.sh deletes it.
case "$SP_DATA" in
"") ;;
*..*|*\\*) echo "region.sh: SP_DATA must be a folder under shots/, not $SP_DATA" >&2; exit 1 ;;
shots/[!/.]*) DATA=$SP_DATA ;;
*) echo "region.sh: SP_DATA must be a folder under shots/, not $SP_DATA" >&2; exit 1 ;;
esac
# Empties $DATA for a fresh run. The name check above is text only: this one resolves junctions
# and links (pwd -P), so a link under shots/ can never lead the delete into build/userdata.
# Nothing is created before the check: the nearest folder of $DATA that exists is resolved.
# (rm -rf removes a junction inside $DATA without following it.)
clear_data() {
    mkdir -p shots || exit 1
    local here top probe real
    here=$(pwd -P) && top=$(cd shots && pwd -P) || exit 1
    if [ "$top" != "$here/shots" ]; then
        echo "region.sh: shots/ is a link ($top): nothing deleted" >&2; exit 1
    fi
    probe=$DATA
    while [ ! -d "$probe" ]; do probe=$(dirname "$probe"); done
    real=$(cd "$probe" && pwd -P) || exit 1
    case "$real" in
    "$top"/?*) ;;
    "$top") [ -d "$DATA" ] && real="shots/ itself" ;;   # fine only as the parent of a new $DATA
    *) ;;
    esac
    case "$real" in
    "$top"/?*|"$top") rm -rf "$DATA" ;;
    *) echo "region.sh: $DATA leads to $real, outside shots/: nothing deleted" >&2; exit 1 ;;
    esac
}
export SP_EXE=$EXE   # tools/shot.ps1 and tools/burst.ps1 look for this program
