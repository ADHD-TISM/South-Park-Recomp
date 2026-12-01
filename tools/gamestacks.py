"""Print the [dump] thread stacks from run.log that contain game code.
Usage: gamestacks.py run.log
Run the game with SP_DUMP_AT=<seconds> to produce the dump."""
import re
import sys

text = open(sys.argv[1], encoding='utf-8', errors='replace').read()
blocks = re.split(r'(?m)^\[dump\] thread ', text)[1:]
for block in blocks:
    lines = block.split('\n')
    frames = [l.strip() for l in lines[1:] if l.startswith('    ')]
    if any(re.match(r'(func_|.*_recomp|sp_|recomp_entrypoint|.*_sp\+)', f) for f in frames):
        print('thread', lines[0])
        for f in frames:
            print('   ', f)
