#!/bin/bash
# Level chain: start Story Mode, then let SP_AUTOPLAY end each level through the game's own
# level end and pass every screen in between. Tests level changes, cutscenes and the ending.
# Usage: tools/chain.sh LEVELS [play_ms=8000] [total_seconds] [shot_step=20]
# Screenshots: shots/chain<t>.png every shot_step seconds from 130 s. Log copy: run.chain.log.
cd "$(dirname "$0")/.."
levels=${1:-3}
play=${2:-8000}
total=${3:-$((130 + levels * 75))}
step=${4:-20}
BASE=$(cat tools/level1.padscript)
shots=""
for t in $(seq 130 "$step" $((total - 6))); do shots="$shots $t"; done
rm -f shots/chain*.png
SP_AUTOPLAY="124000,$play,$levels" SP_PAD_SCRIPT="$BASE" tools/playshots.sh "$total" "$shots" chain > /dev/null
cp run.log run.chain.log
echo "chain $levels levels: $(grep -c 'autoplay.*level end' run.log) level ends, $(grep -c 'crash\]\|Failed to find\|stalled' run.log) problem lines, ${total}s"
grep 'Failed to find\|stalled\|crash\] code\|crash\] rdram\|crash\] #0' run.log | head -8 | cut -c1-220
