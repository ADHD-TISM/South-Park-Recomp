"""List code addresses that are loaded as constants (lui + addiu) or stored in data,
point into the text ranges, and are not function starts. These are candidate
function-pointer targets the sweep missed. Usage: ptrscan.py ROM functions.txt"""
import bisect
import struct
import sys

d = open(sys.argv[1], 'rb').read()
fl = [(int(l.split()[0], 16), int(l.split()[1], 16), l.split()[2]) for l in open(sys.argv[2])]
starts = {f[0] for f in fl}
st = sorted(starts)
TEXT = [(0x00200400, 0x002A72D8), (0x00400000, 0x00414AA0)]


def rom(v):
    return v - 0x200400 + 0x1000 if v < 0x400000 else v - 0x400000 + 0xC4000


def in_text(v):
    return any(lo <= v < hi for lo, hi in TEXT) and v % 4 == 0


def owner(v):
    i = bisect.bisect_right(st, v) - 1
    return '%08X+%X' % (st[i], v - st[i])


found = {}
for v, s, n in fl:
    hi = {}
    for a in range(v, v + s, 4):
        w = struct.unpack_from('>I', d, rom(a))[0]
        op = w >> 26
        if op == 15:
            hi[(w >> 16) & 31] = (w & 0xFFFF, a)
        elif op == 9 and ((w >> 21) & 31) in hi:
            h, at = hi[(w >> 21) & 31]
            if a - at <= 16:
                lo = w & 0xFFFF
                val = ((h << 16) + (lo - 0x10000 if lo & 0x8000 else lo)) & 0xFFFFFFFF
                if in_text(val) and val not in starts:
                    found.setdefault(val, []).append('la@%08X' % a)
for lo_rom, hi_rom, base in [(0xA7ED8, 0xC2C00, 0x800A72D8), (0xD8AA0, 0xDAF10, 0x00414AA0)]:
    for o in range(lo_rom, hi_rom, 4):
        val = struct.unpack_from('>I', d, o)[0]
        if in_text(val) and val not in starts:
            found.setdefault(val, []).append('data@%08X' % (base + o - lo_rom))
for val in sorted(found):
    refs = found[val]
    w = struct.unpack_from('>I', d, rom(val))[0]
    prev = struct.unpack_from('>I', d, rom(val - 8))[0]
    after_ret = prev == 0x03E00008
    print('%08X in %s after_jr_ra=%d word=%08X refs=%d %s' % (val, owner(val), after_ret, w, len(refs), ' '.join(refs[:3])))
