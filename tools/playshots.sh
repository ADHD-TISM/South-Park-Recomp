#!/bin/bash
# Run the game for a while and take screenshots at given times.
# Usage: tools/playshots.sh TOTAL_SECONDS "T1 T2 T3..." [name-prefix]
# Set SP_PAD_SCRIPT (see main.cpp) to script the controller. Screenshots go to shots/.
cd "$(dirname "$0")/.."
. tools/region.sh
total=$1
prefix=${3:-p}
mkdir -p shots
# The scratch data folder (tools/region.sh), fresh each run unless SP_KEEP_DATA=1
# (tools/savetest.sh keeps its pak between runs); --data last, so it wins.
if [ "$SP_KEEP_DATA" = 1 ]; then check_data; else clear_data; fi
(cd "$BUILD" && SP_VOLUME=${SP_VOLUME:-50} SP_NOPAD=1 SP_NOACTIVATE=1 SP_MONITOR=${SP_MONITOR:-auto} SP_WINDOW=${SP_WINDOW:-2760,40,640,480} timeout "$total" "./$EXE.exe" --rom "../$ROM" $SP_ARGS --data "../$DATA" > ../run.log 2>&1 &)
# Shot times count from the launch, so the time each screenshot takes does not add up.
begin=$(date +%s)
last=0
for t in $2; do
    wait=$((begin + t - $(date +%s)))
    [ "$wait" -gt 0 ] && sleep "$wait"
    last=$t
    powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools/shot.ps1 -Out "shots/${prefix}${t}.png" | tr -d '\r'
done
wait=$((begin + total + 2 - $(date +%s)))
[ "$wait" -gt 0 ] && sleep "$wait"
grep -v "pi dma\|audio task\|gfx task" run.log | tail -12 | cut -c1-250
