#!/bin/bash
# Regenerate symbols, recomp config and RecompiledFuncs/. Run after editing names.txt or southpark.us.toml.in.
cd "$(dirname "$0")" || exit 1
rm -f RecompiledFuncs.new/funcs_*.c   # a shorter run must not leave old files
python -P tools/mksyms.py "South Park (USA).z64" lib/n64sym/src/builtin_signatures.sig symbols.toml functions.txt > /dev/null || exit 1
./lib/N64Recomp/build/N64Recomp.exe southpark.us.toml > recomp.log 2>&1 || { tail -5 recomp.log; exit 1; }
tail -1 recomp.log
# only code that changed gets a new time stamp, so only that is compiled again
python -P tools/reshard.py RecompiledFuncs.new RecompiledFuncs || exit 1
