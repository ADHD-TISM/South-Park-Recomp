# Find game state variables by comparing RAM dumps (made with SP_RAM_DUMP=ms,ms,...).
# Usage: python -P tools/ramdiff.py DIR --a 126000,131000 --b 62000,90000,139000 [--lo 800A0000] [--hi 80200000]
# Prints every 32-bit word that holds one value in all "a" dumps and never that value in a "b" dump.
# Dumps keep the game's words in host order, so a little-endian read gives the game's value.
import argparse
import struct
import sys

parser = argparse.ArgumentParser()
parser.add_argument('dir')
parser.add_argument('--a', required=True)
parser.add_argument('--b', required=True)
parser.add_argument('--lo', default='80000400')
parser.add_argument('--hi', default='80200000')
parser.add_argument('--max', type=int, default=80)
args = parser.parse_args()


def load(ms):
    with open('%s/ram_%s.bin' % (args.dir, ms), 'rb') as f:
        data = f.read()
    return struct.unpack('<%dI' % (len(data) // 4), data)


a_dumps = [load(ms) for ms in args.a.split(',')]
b_dumps = [load(ms) for ms in args.b.split(',')]
lo = (int(args.lo, 16) & 0x7FFFFF) // 4
hi = min((int(args.hi, 16) & 0xFFFFFF) // 4, len(a_dumps[0]))
found = 0
for i in range(lo, hi):
    value = a_dumps[0][i]
    if any(d[i] != value for d in a_dumps[1:]):
        continue
    if any(d[i] == value for d in b_dumps):
        continue
    found += 1
    if found <= args.max:
        others = ' '.join('%08X' % d[i] for d in b_dumps)
        print('%08X: a=%08X  b=%s' % (0x80000000 + i * 4, value, others))
print('%d words' % found, file=sys.stderr)
