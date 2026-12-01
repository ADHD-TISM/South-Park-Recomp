#!/bin/bash
# Level tour: go to Story Mode level 1, then use the level select cheat to visit levels
# one after another, with pseudo-random play in each. Finds crashes in later levels.
# Usage: tools/tour.sh FIRST COUNT [play_seconds=35] [seed=1]
#   FIRST = number of "next level" steps from level 1 for the first level visited (0 = stay).
# Screenshots: shots/tour<N>a.png (mid play) and shots/tour<N>b.png (end of play), N = step count.
# Log copy: run.tour.log. Needs SP_CHEATS / SP_CHEATS_ON (set here).
cd "$(dirname "$0")/.."
first=${1:-1}
count=${2:-4}
play=${3:-35}
seed=${4:-1}
BASE=$(cat tools/level1.padscript)
OUT=$(python -P - "$first" "$count" "$play" "$seed" <<'EOF'
import random, sys
first, count, play, seed = (int(a) for a in sys.argv[1:5])
random.seed(seed)
steps = []
shots = []
def press(t, what, hold=100):
    steps.append('%d:%s' % (t, what))
    steps.append('%d:-' % (t + hold))
moves = ['CU', 'CU', 'CU', 'CU+LEFT', 'CU+RIGHT', 'CD', 'CL', 'CR', 'LEFT', 'RIGHT', 'CU+UP', 'CU+DOWN']
extras = ['', '', '+Z', '+Z', '+A', '+B', '+R', '+L']
t = 128000
for n in range(count):
    presses = first if n == 0 else 1
    if presses > 0:
        press(t, 'START', 300)            # pause
        press(t + 2000, 'DOWN')           # LEVEL SELECT
        press(t + 4000, 'A')              # open it; cursor on NEXT LEVEL
        t += 6000
        for i in range(presses):
            press(t, 'A')
            t += 1000
        press(t + 1000, 'DOWN')
        press(t + 2500, 'DOWN')           # GO BACK
        press(t + 4000, 'A')              # loads the chosen level
        press(t + 18000, 'START', 300)    # level card
        t += 24000
    end = t + play * 1000
    shots.append((t + play * 500, '%da' % (first + n)))
    shots.append((end - 2000, '%db' % (first + n)))
    while t < end - 1500:
        steps.append('%d:%s' % (t, random.choice(moves) + random.choice(extras)))
        t += random.choice([300, 600, 1200, 2500])
    steps.append('%d:-' % (end - 1000))
    t = end
print(';'.join(steps))
print(' '.join('%d' % (ms // 1000) for ms, name in shots))
print(' '.join(name for ms, name in shots))
print(t // 1000 + 4)
EOF
)
script=$(echo "$OUT" | sed -n 1p)
times=$(echo "$OUT" | sed -n 2p)
names=($(echo "$OUT" | sed -n 3p))
total=$(echo "$OUT" | sed -n 4p)
SP_CHEATS=1FF SP_CHEATS_ON=${SP_CHEATS_ON:-81} SP_PAD_SCRIPT="$BASE;$script" tools/playshots.sh "$total" "$times" tourtmp > /dev/null
i=0
for t in $times; do
    [ -f "shots/tourtmp$t.png" ] && mv "shots/tourtmp$t.png" "shots/tour${names[$i]}.png"
    i=$((i + 1))
done
cp run.log run.tour.log
echo "tour first=$first count=$count: $(grep -c 'crash\]\|Failed to find\|stalled' run.log) problem lines, ${total}s"
grep 'Failed to find\|stalled\|crash\] code\|crash\] rdram\|crash\] #0' run.log | head -8 | cut -c1-220
