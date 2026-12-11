"""Map addresses of the USA game to another release of it (written for the Brazilian ROM).

Usage: python -P tools/mapaddr.py USA_ROM USA_SYMBOLS_TOML OTHER_ROM OTHER_PAGED_ROM ADDR...
       python -P tools/mapaddr.py ... names            names.txt with the addresses moved (stdout)
       python -P tools/mapaddr.py ... changed          functions with no instruction-for-instruction match

Code addresses (0x002xxxxx, 0x0040xxxx) map through the functions: the code is the same once the
address fields are masked. Data addresses (0x80xxxxxx, 0x0041xxxx) map by vote: the lui + load/store
pairs of matching code that form the address in one ROM form the mapped one in the other.
"""
import bisect, collections, difflib, os, re, struct, sys

U = open(sys.argv[1], 'rb').read()
B = open(sys.argv[3], 'rb').read()
PAGED_B = int(sys.argv[4], 0)
W = lambda r, a, n: list(struct.unpack_from('>%dI' % n, r, a))


def mask(w):
    o = w >> 26
    if o in (2, 3): return w & 0xFC000000
    if o in (8, 9, 13, 15) or o >= 32: return w & 0xFFFF0000
    return w


pairs = []       # (usa vram, other vram) per matching code word, per section
changed = []
text = open(sys.argv[2]).read()
for s in re.split(r'\[\[section\]\]', text)[1:]:
    rom = int(re.search(r'^rom = (\S+)', s, re.M)[1], 0)
    vram = int(re.search(r'^vram = (\S+)', s, re.M)[1], 0)
    brom = rom if rom == 0x1000 else PAGED_B
    fs = [(n, int(v, 0), int(z, 0)) for n, v, z in re.findall(r'name = "(\w+)", vram = (\S+), size = (\S+) \}', s)]
    limit = fs[-1][1] + fs[-1][2] - vram + 0x2000
    bw = W(B, brom, limit // 4)
    bm = struct.pack('>%dI' % len(bw), *map(mask, bw))
    pos = 0; gap = []; anchors = []
    for n, v, z in fs:
        um = struct.pack('>%dI' % (z // 4), *map(mask, W(U, rom + v - vram, z // 4)))
        p = bm.find(um, pos, pos + 0x1800 + z + sum(x[2] for x in gap)) if z >= 0x20 else -1
        while p >= 0 and p % 4: p = bm.find(um, p + 1)
        if p < 0: gap.append((n, v, z)); continue
        anchors.append((v - vram, p, z)); pos = p + z; gap = []
    ends = anchors + [(fs[-1][1] + fs[-1][2] - vram, None, 0)]
    pu = pb = 0
    for a, p, z in ends:
        if p is None: p = min(pb + (a - pu) + 0x400, limit)
        if a > pu:       # code between two matched functions: align it word by word
            x = list(map(mask, W(U, rom + pu, (a - pu) // 4))); y = list(map(mask, bw[pb // 4:p // 4]))
            for i, j, k in difflib.SequenceMatcher(None, x, y, False).get_matching_blocks():
                pairs += [(vram + pu + (i + q) * 4, vram + pb + (j + q) * 4) for q in range(k)]
            if x != y:
                changed += [(n, v, fz) for n, v, fz in fs if pu <= v - vram < a
                            and struct.pack('>%dI' % (fz // 4), *map(mask, W(U, rom + v - vram, fz // 4))) not in bm]
        pairs += [(vram + a + q, vram + p + q) for q in range(0, z, 4)]
        pu, pb = a + z, p + z

code = dict(pairs)
off = lambda r, v: (v - 0x200400 + 0x1000) if v < 0x400000 else v - 0x400000 + (0xC4000 if r is U else PAGED_B)
sx = lambda w: (w & 0xFFFF) - ((w & 0x8000) << 1)
votes = collections.defaultdict(collections.Counter)
hi = {}; last = 0
for a, b in pairs:
    if a != last + 4: hi = {}
    last = a
    x, = W(U, off(U, a), 1); y, = W(B, off(B, b), 1)
    o = x >> 26; rs = x >> 21 & 31; rt = x >> 16 & 31
    if o == 15: hi[rt] = (x & 0xFFFF, y & 0xFFFF)
    elif (o in (8, 9) or o >= 32) and rs in hi:
        votes[((hi[rs][0] << 16) + sx(x)) & 0xFFFFFFFF][((hi[rs][1] << 16) + sx(y)) & 0xFFFFFFFF] += 1
        if o in (8, 9) and rt == rs: del hi[rs]
known = sorted(v for v in votes if v >> 28 == 8 or 0x400000 <= v < 0x420000)


def data(v):
    if v in votes: return votes[v].most_common(3)
    i = bisect.bisect(known, v)
    return [('%08X->%08X' % (k, votes[k].most_common(1)[0][0]), 'near') for k in known[max(0, i - 2):i + 2]]


if sys.argv[5] == 'changed':
    for n, v, z in changed: print('%s %X' % (n, z))
elif sys.argv[5] == 'names':
    move = lambda h: '%08X' % code[int(h, 16)] if int(h, 16) in code else '??' + h
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    for line in open(os.path.join(root, 'names.txt')):
        p = line.split()
        if p and p[0] == 'range':
            hi_end = '%08X' % (code[int(p[2], 16) - 4] + 4) if int(p[2], 16) - 4 in code else '??' + p[2]
            line = 'range %s %s %s\n' % (move(p[1]), hi_end, ' '.join(p[3:]))
        elif p and re.fullmatch('[0-9A-F]{8}', p[0]):
            line = line.replace(p[0], move(p[0]), 1)
            if re.fullmatch('func_' + p[0], p[1]): line = line.replace(p[1], 'func_' + move(p[0]))
        sys.stdout.write(line)
else:
    for t in sys.argv[5:]:
        v = int(t, 16)
        if v in code: print('%08X code %08X' % (v, code[v]))
        else: print('%08X data' % v, [('%08X' % k if isinstance(k, int) else k, c) for k, c in data(v)])
