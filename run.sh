#!/bin/bash
# Build and run for N seconds (default 15). Output goes to run.log. Usage: ./run.sh [seconds]
cd "$(dirname "$0")"
. tools/region.sh   # SP_REGION=br: the Brazilian program
cmd.exe //c ".\build.bat $([ "$SP_REGION" = br ] && echo br) $EXE" > build.log 2>&1 || { grep -n "error" build.log | grep -v "Wno-error\|error_private\|_CRT_SECURE" | cut -c1-300 | head -30; exit 1; }
cd "$BUILD" && SP_VOLUME=${SP_VOLUME:-50} SP_NOPAD=1 timeout ${1:-15} "./$EXE.exe" --rom "../$ROM" > ../run.log 2>&1
echo "exit=$?"
