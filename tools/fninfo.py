"""Per-function summary. Usage: fninfo.py ROM functions.txt LO HI"""
import struct, sys, collections
d = open(sys.argv[1], 'rb').read()
fl = []
for l in open(sys.argv[2]):
    p = l.split()
    fl.append((int(p[0], 16), int(p[1], 16), p[2]))
names = {v: n for v, s, n in fl}
def rom(v): return v - 0x200400 + 0x1000 if v < 0x400000 else v - 0x400000 + 0xC4000
def w(v): return struct.unpack_from('>I', d, rom(v))[0]
callers = collections.Counter()
for v, s, n in fl:
    for a in range(v, v + s, 4):
        x = w(a)
        if x >> 26 == 3: callers[(x & 0x3ffffff) << 2] += 1
lo, hi = int(sys.argv[3], 16), int(sys.argv[4], 16)
for v, s, n in fl:
    if not lo <= v < hi: continue
    cal = []; luis = []; hi16 = {}
    for a in range(v, v + s, 4):
        x = w(a)
        if x >> 26 == 3:
            t = (x & 0x3ffffff) << 2
            c = names.get(t, '%X' % t).replace('func_00', '')
            if c not in cal: cal.append(c)
        if x >> 26 == 15:
            im = x & 0xffff
            if im >= 0xa000 or im in (0x8000,):
                # pair with next use
                nx = w(a + 4)
                lo16 = (nx & 0xffff) - (0x10000 if nx & 0x8000 else 0) if (nx >> 26) in (9, 13, 35, 43, 8) else 0
                if (nx >> 26) == 13: lo16 = nx & 0xffff
                val = '%08X' % (((im << 16) + lo16) & 0xffffffff)
                if val not in luis: luis.append(val)
    print('%08X %4X %-22s n=%-3d %s | %s' % (v, s, n if not n.startswith('func_') else '.', callers[v], ' '.join(luis), ' '.join(cal)))
