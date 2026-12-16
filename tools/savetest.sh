#!/bin/bash
# Save and load test on the Controller Pak file in a scratch data folder (shots/data-savetest-<program>),
# never the owner's build/userdata. "save" starts it fresh; the others keep it.
# Usage: tools/savetest.sh save   level 1, forced level end, save a new note in slot 1
#        tools/savetest.sh load   Story Mode > Load Saved Game > note 1, then 20 s in the level
#        tools/savetest.sh over   save over the note in slot 1
#        tools/savetest.sh delete delete the note in slot 1
#        tools/savetest.sh notes  list the notes in the pak file
# "save" needs an empty slot 1 (the confirm box is then "save new note?").
# Screenshots: shots/save<t>.png, shots/load<t>.png.
cd "$(dirname "$0")/.."
. tools/region.sh
notes() {
check_data   # never reads a pak through a link out of shots/
python -P - "$DATA/$PAK" <<'EOF'
import sys
d = open(sys.argv[1], 'rb').read()
used = 0
for i in range(16):
    e = d[0x300 + i * 32:0x300 + i * 32 + 32]
    if any(e):
        used += 1
        print('note %d: game %s company %s first page %d' % (i + 1, e[0:4].decode('ascii', 'replace'), e[4:6].decode('ascii', 'replace'), e[7]))
free = sum(1 for p in range(5, 128) if d[0x100 + p * 2 + 1] == 3 and d[0x100 + p * 2] == 0)
print('%d notes, %d pages free' % (used, free))
EOF
}
MENU="36000:START;36300:-;41000:START;41300:-;47000:START;47300:-;53000:A;53300:-;59000:START;59300:-"
# Its own folder: the other playshots-based scripts empty shots/data-<program> each run.
export SP_DATA=shots/data-savetest-$EXE SP_KEEP_DATA=1
DATA=$SP_DATA
case "$1" in
save)
    clear_data
    BASE=$(cat tools/level1.padscript)
    # START leaves LEVEL COMPLETE, A = continue, A = yes (save), A = SAVE, A = note 1,
    # UP + A = yes (new note), A = return to game.
    SP_LEVEL_END=135000 SP_PAD_SCRIPT="$BASE;150000:START;150300:-;156000:A;156200:-;162000:A;162200:-;168000:A;168200:-;174000:A;174200:-;179000:UP;179100:-;181000:A;181200:-;192000:A;192200:-" \
        tools/playshots.sh 204 "147 159 165 185 198" save > /dev/null || exit 1
    ;;
load)
    # A = Story Mode, DOWN = Load Saved Game, A, A = LOAD, A = note 1, A = ok, START = level card.
    SP_PAD_SCRIPT="$MENU;66000:A;66200:-;72000:DOWN;72050:-;75000:A;75200:-;81000:A;81200:-;87000:A;87200:-;93000:A;93200:-;104000:START;104300:-" \
        tools/playshots.sh 132 "79 91 99 118 128" load > /dev/null || exit 1
    ;;
over)
    # Needs a note in slot 1. As "save", but the confirm box is "save over note?".
    BASE=$(cat tools/level1.padscript)
    SP_LEVEL_END=135000 SP_PAD_SCRIPT="$BASE;150000:START;150300:-;156000:A;156200:-;162000:A;162200:-;168000:A;168200:-;174000:A;174200:-;179000:UP;179100:-;181000:A;181200:-;192000:A;192200:-"         tools/playshots.sh 200 "177 180 186 196" over > /dev/null || exit 1
    ;;
delete)
    # Needs a note in slot 1. Pak screen: DOWN = DELETE, A, A = note 1, UP + A = yes.
    BASE=$(cat tools/level1.padscript)
    SP_LEVEL_END=135000 SP_PAD_SCRIPT="$BASE;150000:START;150300:-;156000:A;156200:-;162000:A;162200:-;168000:DOWN;168100:-;170000:A;170200:-;174000:A;174200:-;178000:UP;178100:-;180000:A;180200:-"         tools/playshots.sh 190 "172 176 179 184" delete > /dev/null || exit 1
    ;;
notes)
    notes
    exit 0
    ;;
*)
    echo "usage: tools/savetest.sh save|load|over|delete|notes"
    exit 1
    ;;
esac
echo "$1: $(grep -c 'crash\]\|Failed to find\|stalled' run.log) problem lines"
notes
