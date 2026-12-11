#!/bin/bash
# Regenerate symbols, recomp config and recompiled code. Run after editing names.txt or southpark.us.toml.in
# (names.br.txt or southpark.br.toml.in for the Brazilian ROM).
# Usage: ./regen.sh        USA: symbols.toml, functions.txt, RecompiledFuncs/
#        ./regen.sh br     Brazil: symbols.br.toml, functions.br.txt, RecompiledFuncs.br/, rsp.br/
cd "$(dirname "$0")" || exit 1
case "${1:-us}" in
us) export SP_REGION=us; rom="South Park (USA).z64"; dot="" ;;
br) export SP_REGION=br; rom="South Park (Brazil).z64"; dot=".br" ;;
*) echo "usage: ./regen.sh [us|br]"; exit 1 ;;
esac
out="RecompiledFuncs$dot"
rm -f "$out.new"/funcs_*.c   # a shorter run must not leave old files
python -P tools/mksyms.py "$rom" lib/n64sym/src/builtin_signatures.sig "symbols$dot.toml" "functions$dot.txt" > /dev/null || exit 1
./lib/N64Recomp/build/N64Recomp.exe "southpark.$SP_REGION.toml" > recomp.log 2>&1 || { tail -5 recomp.log; exit 1; }
tail -1 recomp.log
# only code that changed gets a new time stamp, so only that is compiled again
python -P tools/reshard.py "$out.new" "$out" || exit 1
if [ "$SP_REGION" = br ]; then
    mkdir -p rsp.br
    ./lib/N64Recomp/build/RSPRecomp.exe aspMain.br.toml >> recomp.log 2>&1 || { tail -5 recomp.log; exit 1; }
fi
