#!/bin/bash
# Motion fault survey: drive the story with SP_AUTOPLAY (see tools/chain.sh) and, every STEP
# seconds, grab a burst of frames from the window. Flicker shows as pixels that change and then
# change back (A, B, A) while the camera stands still; tools/flickerscore.ps1 ranks the bursts.
# Usage: [PLAY_MS=8000] [SP_WINDOW=x,y,w,h] tools/flickerhunt.sh LEVELS [total_s=400] [step_s=15] [extra args for the game]
# Bursts: shots/fl/<t>_NN.png (24 frames, 25 ms apart). Log copy: run.flicker.log.
cd "$(dirname "$0")/.."
levels=${1:-10}
total=${2:-400}
step=${3:-15}
args=${4:-}
SP_REGION=us SP_DATA= . tools/region.sh; DATA=shots/data-flickerhunt; clear_data
rm -rf shots/fl
mkdir -p shots/fl
BASE=$(cat tools/level1.padscript)
# A fresh scratch data folder each run, never build/userdata (the owner's saves); last, so it wins.
(cd build && SP_VOLUME=${SP_VOLUME:-50} SP_NOPAD=1 SP_NOACTIVATE=1 SP_MONITOR=${SP_MONITOR:-auto} SP_WINDOW=${SP_WINDOW:-2760,40,640,480} \
    SP_AUTOPLAY="124000,${PLAY_MS:-8000},$levels" SP_PAD_SCRIPT="$BASE" \
    timeout "$total" ./SouthParkRecompiled.exe --rom "../South Park (USA).z64" $args --data ../shots/data-flickerhunt > ../run.log 2>&1 &)
begin=$(date +%s)
for t in $(seq 126 "$step" $((total - 6))); do
    wait=$((begin + t - $(date +%s)))
    [ "$wait" -gt 0 ] && sleep "$wait"
    powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools/burst.ps1 -Count 24 -DelayMs 25 -Save "shots/fl/${t}_" > /dev/null 2>&1
done
wait=$((begin + total + 2 - $(date +%s)))
[ "$wait" -gt 0 ] && sleep "$wait"
cp run.log run.flicker.log
echo "flickerhunt $levels levels: $(grep -c 'autoplay.*level end' run.log) level ends, $(grep -c 'crash\]\|Failed to find\|stalled' run.log) problem lines"
