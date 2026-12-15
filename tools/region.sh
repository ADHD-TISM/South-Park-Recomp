# Sourced by the test scripts. SP_REGION=br in the environment tests the Brazilian program.
# Sets PAK (Controller Pak file), BUILD (folder), EXE (without .exe), ROM (file in the project folder), DATA (scratch data folder;
# never build/userdata, which holds the owner's saves).
case "${SP_REGION:-us}" in
br) BUILD=build-br; EXE=SouthParkBrazilRecompiled; ROM="South Park (Brazil).z64"; PAK=controllerpak-br.mpk; DATA=shots/data-$EXE ;;
*) BUILD=build; EXE=SouthParkRecompiled; ROM="South Park (USA).z64"; PAK=controllerpak.mpk; DATA=shots/data-$EXE ;;
esac
[ -n "$SP_DATA" ] && DATA=$SP_DATA   # a caller's own scratch folder (tools/savetest.sh)
export SP_EXE=$EXE   # tools/shot.ps1 and tools/burst.ps1 look for this program
