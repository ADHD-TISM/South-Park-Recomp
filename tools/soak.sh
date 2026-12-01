#!/bin/bash
# Soak test: go to Story Mode level 1, then feed pseudo-random input for a while.
# Usage: tools/soak.sh [play_seconds=480] [seed=1]
# Prints the crash / stall lines at the end and keeps the log as run.soak.log.
cd "$(dirname "$0")/.."
play=${1:-480}
seed=${2:-1}
# Menu path with a Controller Pak present (Story Mode -> Start New Game -> kid -> skip cutscene).
BASE="36000:START;36300:-;41000:START;41300:-;47000:START;47300:-;53000:A;53300:-;59000:START;59300:-;66000:A;66300:-;73000:A;73300:-;80000:A;80300:-;94000:A;94300:-;100000:A;100300:-;106000:START;106300:-;112000:START;112300:-;118000:A;118300:-"
PLAY=$(python -P - "$play" "$seed" <<'EOF'
import random, sys
play, seed = int(sys.argv[1]), int(sys.argv[2])
random.seed(seed)
t = 126000
end = t + play * 1000
moves = ['CU', 'CU', 'CU', 'CU+LEFT', 'CU+RIGHT', 'CD', 'CL', 'CR', 'LEFT', 'RIGHT', 'UP', 'DOWN', 'CU+UP', 'CU+DOWN']
extras = ['', '', '', '+Z', '+Z', '+A', '+B', '+R', '+L']
steps = []
while t < end:
    state = random.choice(moves) + random.choice(extras)
    steps.append('%d:%s' % (t, state))
    t += random.choice([300, 600, 1200, 2500, 4000])
    if random.random() < 0.3:
        steps.append('%d:-' % t)
        t += 200
steps.append('%d:-' % end)
print(';'.join(steps))
EOF
)
total=$((126 + play + 6))
shots=""
for t in $(seq 150 60 $((total - 8))); do shots="$shots $t"; done
[ -n "$SOAK_SHOTS" ] && shots="$SOAK_SHOTS"   # SOAK_SHOTS="t1 t2 ...": own screenshot times
SP_PAD_SCRIPT="$BASE;$PLAY" tools/playshots.sh "$total" "$shots" soak > /dev/null
cp run.log run.soak.log
echo "soak seed $seed, ${play}s play: $(grep -c 'crash\]\|Failed to find\|stalled' run.log) problem lines"
grep 'Failed to find\|stalled\|crash\] code\|crash\] rdram\|crash\] #0' run.log | head -8 | cut -c1-220
md5sum shots/soak*.png | awk '{print substr($1,1,6)}' | uniq -c | awk '{printf "%s ", $1} END {print "(runs of identical screenshots)"}'
