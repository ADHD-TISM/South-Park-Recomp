"""Find lui + load/store/addiu references to a data address (KSEG0 or virtual).
Usage: memref.py ROM functions.txt ADDR [ADDR...]   (ADDR in KSEG0 form, e.g. 800A94EC)"""
import struct, sys, bisect
d = open(sys.argv[1], 'rb').read()
fl = [(int(l.split()[0], 16), int(l.split()[1], 16), l.split()[2]) for l in open(sys.argv[2])]
st = [f[0] for f in fl]
def owner(v):
    i = bisect.bisect_right(st, v) - 1
    return '%s+%X' % (fl[i][2], v - fl[i][0]) if i >= 0 and v < fl[i][0] + fl[i][1] else 'data'
NAMES = {9: 'addiu', 13: 'ori', 32: 'lb', 33: 'lh', 35: 'lw', 36: 'lbu', 37: 'lhu', 40: 'sb', 41: 'sh', 43: 'sw', 49: 'lwc1', 53: 'ldc1', 57: 'swc1', 61: 'sdc1'}
segs = [(0x1000, 0x00200400, 0xFFC00), (0xC4000, 0x00400000, 0x16F10)]
targets = [int(a, 16) for a in sys.argv[3:]]
for ro, va, sz in segs:
    lui = {}
    for o in range(0, sz, 4):
        x = struct.unpack_from('>I', d, ro + o)[0]; v = va + o; op = x >> 26
        if op == 15:
            lui[(x >> 16) & 31] = (x & 0xffff, v)
            continue
        if op in NAMES:
            rs = (x >> 21) & 31
            if rs in lui and v - lui[rs][1] <= 64:
                lo = x & 0xffff
                if op != 13 and lo & 0x8000: lo -= 0x10000
                val = ((lui[rs][0] << 16) + lo) & 0xffffffff
                if val in targets:
                    print('%08X %-5s %08X %s' % (v, NAMES[op], val, owner(v)))
