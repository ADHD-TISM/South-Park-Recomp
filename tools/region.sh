# Sourced by the test scripts. SP_REGION=br in the environment tests the Brazilian program.
# Sets PAK (Controller Pak file), BUILD (folder), EXE (without .exe), ROM (file in the project folder), DATA (data folder).
case "${SP_REGION:-us}" in
br) BUILD=build-br; EXE=SouthParkBrazilRecompiled; ROM="South Park (Brazil).z64"; PAK=controllerpak-br.mpk; DATA=build-br/userdata ;;
*) BUILD=build; EXE=SouthParkRecompiled; ROM="South Park (USA).z64"; PAK=controllerpak.mpk; DATA=build/userdata ;;
esac
export SP_EXE=$EXE   # tools/shot.ps1 and tools/burst.ps1 look for this program
