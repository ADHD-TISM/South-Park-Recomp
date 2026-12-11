"""Copy N64Recomp's output to RecompiledFuncs/ so that only code that changed is compiled again.

usage: python tools/reshard.py <N64Recomp output dir> <RecompiledFuncs dir>

N64Recomp puts every 50 functions in a file and includes the full function list
(funcs.h) everywhere, so one new function recompiles the whole game. Here a
function's file depends on its name alone, each file declares only the functions
it uses, and a file whose text did not change keeps its time stamp.
The functions themselves are copied as they are.
"""
import os, re, sys, zlib
FILES = 64

def write_changed(path, text):
    try:
        with open(path, encoding='utf-8') as f:
            if f.read() == text: return 0
    except (OSError, UnicodeDecodeError): pass
    with open(path, 'w', encoding='utf-8') as f: f.write(text)
    return 1

def main(src, dst):
    read = lambda n: open(os.path.join(src, n), encoding='utf-8').read()
    names = os.listdir(src)
    parts = sorted((n for n in names if re.fullmatch(r'funcs_\d+\.c', n)), key=lambda n: int(n[6:-2]))
    if not parts: sys.exit(f'{src}: no funcs_N.c files')
    known = set(re.findall(r'^void (\w+)\(uint8_t\* rdram, recomp_context\* ctx\);', read('funcs.h'), re.M))
    start = re.compile(r'^RECOMP_FUNC void (\w+)\(uint8_t\* rdram, recomp_context\* ctx\) \{', re.M)
    head = None; files = {}; seen = set()
    for n in parts:
        t = read(n); ms = list(start.finditer(t))
        h = t[:ms[0].start()] if ms else t
        if head is None: head = h
        if h.strip() != head.strip(): sys.exit(f'{n}: its first lines differ from the other files')
        for k, m in enumerate(ms):
            if m[1] in seen: sys.exit(f'{m[1]} is defined twice')
            seen.add(m[1])
            body = t[m.start():ms[k + 1].start() if k + 1 < len(ms) else len(t)].rstrip() + '\n\n'
            files.setdefault(zlib.crc32(m[1].encode()) % FILES, []).append((m[1], body))
    if '#include "funcs.h"' not in head: sys.exit('no #include "funcs.h" to replace: N64Recomp has changed its output')
    os.makedirs(dst, exist_ok=True)
    out = {}
    for k in range(FILES):    # always the same files, so CMake's list stays valid
        code = ''.join(b for _, b in sorted(files.get(k, [])))
        used = sorted(known & set(re.findall(r'\b[A-Za-z_]\w*\b', code)))
        decl = ''.join(f'void {u}(uint8_t* rdram, recomp_context* ctx);\n' for u in used)
        out[f'shard_{k:02d}.c'] = head.replace('#include "funcs.h"\n', decl) + code
    for n in names:
        if n not in parts and os.path.isfile(os.path.join(src, n)): out[n] = read(n)
    changed = sum(write_changed(os.path.join(dst, n), t) for n, t in out.items())
    for n in os.listdir(dst):
        if re.fullmatch(r'funcs_\d+\.c', n): os.remove(os.path.join(dst, n))   # the old layout
    print(f'{len(seen)} functions, {changed} of {len(out)} files changed')

if __name__ == '__main__':
    if len(sys.argv) != 3: sys.exit(__doc__)
    main(*sys.argv[1:])
