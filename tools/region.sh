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
export SP_EXE=$EXE   # tools/shot.ps1 and tools/burst.ps1 look for this program
