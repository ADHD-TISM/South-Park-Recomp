#!/bin/bash
# Pack a release from the current build. Build both programs first (build.bat SouthParkRecompiled
# and build.bat br SouthParkBrazilRecompiled).
# Usage: tools/release.sh v<version>   the tag about to be made; it must equal version_string in src/main.cpp
# Makes, in dist/:
#   SouthParkRecompiled-v<version>-Windows-x64.zip         the USA program, DLLs, recomplauncher.json, README, licences
#   SouthParkBrazilRecompiled-v<version>-Windows-x64.zip   the same for the Brazilian program (its own GitHub repository)
#   SouthParkRecompiled-v<version>-source.zip        this project's own source and library patches
# Never packs the ROM, userdata, the .pdb, or the recompiled game code (RecompiledFuncs).
cd "$(dirname "$0")/.."
python -P tools/release.py "$@"
