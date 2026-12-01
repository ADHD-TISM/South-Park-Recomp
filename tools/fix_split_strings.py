"""Rejoin C string literals that were split by a stray real newline.
A broken literal looks like:   fprintf(stderr, "text<NL>", args);
Usage: fix_split_strings.py FILE...
"""
import sys

for path in sys.argv[1:]:
    lines = open(path, encoding='utf-8').read().split('\n')
    out = []
    i = 0
    fixed = 0
    while i < len(lines):
        line = lines[i]
        # odd number of unescaped quotes: the literal continues on the next line
        if line.replace('\\"', '').count('"') % 2 == 1 and i + 1 < len(lines) and lines[i + 1].startswith('"'):
            out.append(line + '\\n' + lines[i + 1])
            i += 2
            fixed += 1
            continue
        out.append(line)
        i += 1
    if fixed:
        open(path, 'w', encoding='utf-8').write('\n'.join(out))
    print(path, 'fixed', fixed)
