#!/bin/bash
# Measure CPU use and frame rate in Story Mode level 1 (scripted walk).
# Usage: tools/perf.sh   -> prints CPU seconds per wall second and frames per second.
cd "$(dirname "$0")/.."
BASE="36000:START;36300:-;41000:START;41300:-;47000:START;47300:-;53000:A;53300:-;59000:START;59300:-;66000:A;66300:-;73000:A;73300:-;80000:A;80300:-;94000:A;94300:-;100000:A;100300:-;106000:START;106300:-;112000:START;112300:-;118000:A;118300:-"
PLAY="126000:CU;134000:CU+RIGHT;136000:CU;146000:CU+LEFT;149000:CU;158000:CU+RIGHT;161000:CU;170000:-"
# A fresh scratch data folder each run, never build/userdata (the owner's saves); last, so it wins.
SP_REGION=us SP_DATA= . tools/region.sh; DATA=shots/data-perf; clear_data
(cd build && SP_DUMP_AT=168 SP_PAD_SCRIPT="$BASE;$PLAY" SP_VOLUME=${SP_VOLUME:-50} SP_NOPAD=1 SP_NOACTIVATE=1 SP_MONITOR=${SP_MONITOR:-auto} SP_WINDOW=${SP_WINDOW:-2760,40,640,480} timeout 172 ./SouthParkRecompiled.exe --rom "../South Park (USA).z64" --data ../shots/data-perf > ../run.log 2>&1 &)
sleep 132
powershell.exe -NoProfile -Command "\$p = Get-Process SouthParkRecompiled; \$a = \$p.TotalProcessorTime.TotalSeconds; Start-Sleep 30; \$p.Refresh(); \$b = \$p.TotalProcessorTime.TotalSeconds; 'cpu: {0:F2} core-seconds per second, working set {1:F0} MB' -f ((\$b - \$a) / 30), (\$p.WorkingSet64 / 1MB)" | tr -d '\r'
sleep 12
# frames per second from the event ring: main loop message type 2 = one finished frame
grep "\[ring\].*main msg type: 00000002" run.log | awk '{print $2}' | awk 'NR==1{first=$1} {last=$1; n++} END {if (n>1) printf "fps: %.1f over %.1f s (%d frames)\n", (n-1)*1000/(last-first), (last-first)/1000, n}'
