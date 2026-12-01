#!/bin/bash
# Repeat the scripted level-1 run until the frame pipeline stalls (build/stall.log appears).
# Usage: tools/stallhunt.sh [max_runs]
cd "$(dirname "$0")/.."
rm -f build/stall.log
BASE="36000:START;36300:-;41000:START;41300:-;47000:START;47300:-;53000:A;53300:-;59000:START;59300:-;66000:A;66300:-;73000:A;73300:-;80000:A;80300:-;94000:A;94300:-;100000:A;100300:-;106000:START;106300:-;112000:START;112300:-;118000:A;118300:-"
PLAY="126000:CU;134000:CU+Z;134300:CU;138000:CU+RIGHT;140000:CU;146000:CU+Z;146300:CU+LEFT;149000:CU;156000:Z;156300:-;158000:CU+RIGHT;161000:CU;170000:CU+Z;170300:CU;180000:CU+LEFT;183000:CU;190000:Z;190300:CU;200000:CU+RIGHT;203000:CU;215000:Z;215300:CU"
for i in $(seq 1 "${1:-6}"); do
    SP_PAD_SCRIPT="$BASE;$PLAY" tools/playshots.sh 232 "228" hunt > /dev/null
    cp run.log "run.hunt$i.log"
    if [ -f build/stall.log ]; then
        echo "stall on run $i: $(grep stalled run.log)"
        exit 0
    fi
    echo "run $i: no stall ($(grep -c 'crash\|Failed' run.log) crash lines)"
done
echo "no stall in ${1:-6} runs"
