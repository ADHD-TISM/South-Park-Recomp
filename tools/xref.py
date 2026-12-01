"""Find references to an address. Usage: xref.py ROM functions.txt ADDR [ADDR...]"""
import struct, sys, bisect
d = open(sys.argv[1], 'rb').read()
fl = [(int(l.split()[0], 16), int(l.split()[1], 16), l.split()[2]) for l in open(sys.argv[2])]
st = [f[0] for f in fl]
def owner(v):
    i = bisect.bisect_right(st, v) - 1
    return '%s+%X' % (fl[i][2], v - fl[i][0]) if i >= 0 and v < fl[i][0] + fl[i][1] else 'data'
segs = [(0x1000, 0x00200400, 0xFFC00), (0xC4000, 0x00400000, 0x16F10)]
for a in sys.argv[3:]:
    t = int(a, 16)
    for ro, va, sz in segs:
        prev_lui = {}
        for o in range(0, sz, 4):
            x = struct.unpack_from('>I', d, ro + o)[0]; v = va + o; op = x >> 26
            if op in (2, 3) and ((x & 0x3ffffff) << 2) == (t & 0x0fffffff):
                print('%08X %s %s -> %X' % (v, 'jal' if op == 3 else 'j  ', owner(v), t))
            if x == t or x == (t | 0x80000000) - 0x200000 + 0 and False:
                print('%08X word %s' % (v, owner(v)))
            if op == 15: prev_lui[(x >> 16) & 31] = (x & 0xffff, v)
            if op in (9, 13) and ((x >> 21) & 31) in prev_lui:
                hi, pv = prev_lui[(x >> 21) & 31]
                if v - pv <= 32:
                    lo = x & 0xffff
                    val = ((hi << 16) + (lo - 0x10000 if (lo & 0x8000 and op == 9) else lo)) & 0xffffffff
                    if val == t: print('%08X la   %s' % (v, owner(v)))
