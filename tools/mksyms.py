"""Find functions in a South Park ROM and write an N64Recomp symbol file.

Usage: mksyms.py ROM SIGFILE OUT_TOML [OUT_LIST]
SP_REGION=us (default) or br in the environment picks the release: its layout, names file
(names.txt, names.br.txt), config (southpark.<region>.toml.in) and output folder.

Layout, USA (see NOTES.md):
  main   rom 0x001000  vram 0x00200400  (TLB mirror of KSEG0 0x80000400)
  paged  rom 0x0C4000  vram 0x00400000  (demand-paged code, 0x16F10 bytes)
"""
import os
import struct
import sys
import zlib
from collections import defaultdict

ROM = open(sys.argv[1], 'rb').read()
REGION = os.environ.get('SP_REGION', 'us')
LAYOUTS = {
    # main size to sweep, main text end, paged size, paged text end
    'us': (0xC2000 - 0x400, 0x002A72D8, 0x16F10, 0x00414AA4),
    'br': (0xC3000, 0x002A7320, 0x16EA0, 0x00414C1C),
}
MAIN_SIZE, MAIN_TEXT_END, PAGED_SIZE, PAGED_TEXT_END = LAYOUTS[REGION]
NAMES_PATH = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'names.br.txt' if REGION == 'br' else 'names.txt')

def _name_lines():
    for l in open(NAMES_PATH):
        p = l.split('#')[0].split()
        if p and p[0] != 'range':
            yield int(p[0], 16), p[1], p[2] if len(p) > 2 else ''


# every address in names.txt is a forced function start, except flag 'o'
FORCED = {a for a, n, f in _name_lines() if 'o' not in f}
# flag 'o' (overlap): hand-written code where a function starts in the delay slot
# of the previous function's `jr ra`. The function swept from ADDR+4 is pulled back
# to ADDR; the previous function keeps the shared instruction as its delay slot.
OVERLAPS = {a for a, n, f in _name_lines() if 'o' in f}
# 'range LO HI flag prefix' lines flag every function in [LO, HI)
RANGES = [(int(p[1], 16), int(p[2], 16), p[3], p[4]) for p in
          (l.split() for l in open(NAMES_PATH)) if p and p[0] == 'range']

SECTIONS = [
    # name, rom, vram, max size to sweep
    ('main', 0x1000, 0x00200400, MAIN_SIZE),
    ('paged', 0xC4000, 0x00400000, PAGED_SIZE),
]


def word(rom_off):
    return struct.unpack_from('>I', ROM, rom_off)[0]


# ---------------------------------------------------------------- decoding
def op(w): return w >> 26
def rs(w): return (w >> 21) & 31
def rt(w): return (w >> 16) & 31
def rd(w): return (w >> 11) & 31
def fn(w): return w & 63
def simm(w): return (w & 0xFFFF) - 0x10000 if w & 0x8000 else w & 0xFFFF


def is_branch(w):
    o = op(w)
    if o in (4, 5, 6, 7, 20, 21, 22, 23):
        return True
    if o == 1 and rt(w) in (0, 1, 2, 3, 16, 17, 18, 19):
        return True
    if o == 17 and rs(w) == 8:  # bc1f/bc1t
        return True
    return False


VALID_SPECIAL = {0, 2, 3, 4, 6, 7, 8, 9, 12, 13, 15, 16, 17, 18, 19, 20, 22, 23,
                 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39,
                 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 54, 56, 58, 59, 60,
                 62, 63}
VALID_OPS = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17,
             20, 21, 22, 23, 24, 25, 26, 27, 32, 33, 34, 35, 36, 37, 38, 39,
             40, 41, 42, 43, 44, 45, 46, 47, 49, 53, 55, 57, 61, 63}


def plausible(w):
    o = op(w)
    if o not in VALID_OPS:
        return False
    if o == 0:
        return fn(w) in VALID_SPECIAL
    return True


# ---------------------------------------------------------------- sweep
def jump_table_targets(sec_rom, sec_vram, start, pc):
    """pc is a `jr $reg` (non-ra). Look back for lui/lw that loads the target
    from a table and return the table's code targets."""
    reg = None
    w = word(sec_rom + pc - sec_vram)
    reg = rs(w)
    lo = None
    base = None
    p = pc - 4
    hi_reg = None
    for _ in range(12):
        if p < start:
            break
        x = word(sec_rom + p - sec_vram)
        if lo is None and op(x) == 35 and rt(x) == reg:  # lw reg, lo(base)
            lo = simm(x)
            hi_reg = rs(x)
        elif lo is not None and op(x) == 15 and rt(x) == hi_reg:
            base = ((x & 0xFFFF) << 16) + lo
            break
        elif lo is not None and op(x) == 15 and rt(x) == 1:
            base = ((x & 0xFFFF) << 16) + lo
            break
        p -= 4
    if base is None:
        return []
    base &= 0xFFFFFFFF
    # table lives in the image; reach it through either mapping
    rom_off = vaddr_to_rom(base)
    if rom_off is None:
        return []
    out = []
    while rom_off + 4 <= len(ROM):
        t = word(rom_off)
        if not (start <= t < start + 0x8000) or t & 3:
            break
        out.append(t)
        rom_off += 4
    return out


def vaddr_to_rom(v):
    if 0x80000400 <= v < 0x80100400:
        return v - 0x80000400 + 0x1000
    if 0x00200400 <= v < 0x00300400:
        return v - 0x00200400 + 0x1000
    if 0x00400000 <= v < 0x00400000 + PAGED_SIZE:
        return v - 0x00400000 + 0xC4000
    return None


def known_starts():
    """jal targets, data words and lui/addiu constants that point into the text ranges."""
    def in_text(v):
        return not v & 3 and (0x00200400 <= v < MAIN_TEXT_END or 0x00400000 <= v < PAGED_TEXT_END)

    k = set()
    for name, sec_rom, sec_vram, size in SECTIONS:
        hi = {}
        for o in range(0, size, 4):
            w = word(sec_rom + o)
            o_ = op(w)
            if o_ == 3:
                k.add((sec_vram & 0xF0000000) | ((w & 0x3FFFFFF) << 2))
            elif in_text(w):
                k.add(w)
            # function pointers built in code: lui rX, hi ; addiu rX, rX, lo
            if o_ == 15:
                hi[rt(w)] = (w & 0xFFFF, o)
            elif o_ == 9 and rs(w) in hi and o - hi[rs(w)][1] <= 16:
                val = ((hi[rs(w)][0] << 16) + simm(w)) & 0xFFFFFFFF
                if in_text(val):
                    k.add(val)
    return k


def sweep(name, sec_rom, sec_vram, size, known=frozenset()):
    funcs = []  # (vram, size)
    pc = sec_vram
    end = sec_vram + size

    def wd(v):
        return word(sec_rom + v - sec_vram)

    while pc < end:
        # choose where the next function starts (see NOTES.md, "filler words")
        if pc not in known:
            if pc % 8 == 4 and pc + 4 in known:
                pc += 4
            elif wd(pc) == 0:
                while pc < end and wd(pc) == 0:
                    pc += 4
            elif pc % 8 == 4 and pc + 8 < end and wd(pc) >> 16 != 0x27BD and wd(pc + 4) >> 16 == 0x27BD:
                pc += 4
        if pc >= end:
            break
        start = pc
        far = pc  # furthest known in-function address
        ok = True
        while pc < end:
            if pc in FORCED and pc != start:
                break
            w = wd(pc)
            # A stack prologue right after `jr ra` + delay slot is a new function,
            # even when a (possibly over-read) jump table says this one goes on.
            if pc - 8 > start and w >> 16 == 0x27BD and w & 0x8000 and wd(pc - 8) == 0x03E00008:
                break
            # stubbed ranges may hold jump tables between the functions: any word will do
            if not plausible(w) and not any(lo <= pc < hi and 's' in f for lo, hi, f, _ in RANGES):
                ok = False
                break
            if is_branch(w):
                tgt = pc + 4 + simm(w) * 4
                if tgt > far and tgt < end:
                    far = tgt
            o = op(w)
            if o == 2:  # j
                tgt = (pc & 0xF0000000) | ((w & 0x3FFFFFF) << 2)
                if start <= tgt < start + 0x10000 and tgt > far and tgt > pc:
                    # forward jump inside the function body
                    far = tgt
                if pc + 4 >= far:
                    pc += 8
                    break
            if o == 0 and fn(w) == 8:  # jr
                if rs(w) == 31:
                    if pc + 4 >= far:
                        pc += 8
                        break
                else:
                    tg = jump_table_targets(sec_rom, sec_vram, start, pc)
                    for t in tg:
                        if t > far:
                            far = t
                    if not tg and pc + 4 >= far:
                        # jr through a register with no table: tail call
                        pc += 8
                        break
            pc += 4
        if not ok:
            return funcs, start
        funcs.append((start, pc - start))
    return funcs, end


# ---------------------------------------------------------------- signatures
def load_sigs(path):
    sigs = []
    cur = None
    for line in open(path, encoding='latin-1'):
        if not line.strip() or line.startswith('#'):
            continue
        parts = line.split()
        if line[0] in ' \t':
            if cur is None:
                continue
            typ = parts[0]
            for off in parts[2:]:
                cur['relocs'].append((int(off, 16), typ, parts[1]))
        else:
            cur = {'name': parts[0], 'size': int(parts[1], 16),
                   'crcA': int(parts[2], 16), 'crcB': int(parts[3], 16),
                   'relocs': []}
            sigs.append(cur)
    for s in sigs:
        s['relocs'].sort()
    return sigs


def strip(data, relocs):
    b = bytearray(data)
    for off, typ, _ in relocs:
        if off + 4 > len(b):
            continue
        if typ == '.targ26':
            b[off] &= 0xFC
            b[off + 1] = b[off + 2] = b[off + 3] = 0
        else:
            b[off + 2] = b[off + 3] = 0
    return bytes(b)


def match_sigs(sigs, funcs_by_sec):
    """Scan every word offset of every section, like n64sym does."""
    by_crca = defaultdict(list)
    for s in sigs:
        if s['size'] >= 8:
            by_crca[s['crcA']].append(s)
    found = defaultdict(list)  # vram -> [sig]
    extra = {}  # vram -> name (from targ26 relocs)
    for name, sec_rom, sec_vram, size in SECTIONS:
        for o in range(0, size - 8, 4):
            ro = sec_rom + o
            w0 = ROM[ro:ro + 4]
            w1 = ROM[ro + 4:ro + 8]
            if w0 == b'\x00\x00\x00\x00':
                continue
            v0 = {w0, w0[:2] + b'\x00\x00', bytes([w0[0] & 0xFC, 0, 0, 0])}
            v1 = {w1, w1[:2] + b'\x00\x00', bytes([w1[0] & 0xFC, 0, 0, 0])}
            seen = set()
            for a in v0:
                for b in v1:
                    for s in by_crca.get(zlib.crc32(a + b) & 0xFFFFFFFF, ()):
                        if id(s) in seen or o + s['size'] > size:
                            continue
                        seen.add(id(s))
                        data = strip(ROM[ro:ro + s['size']], s['relocs'])
                        if zlib.crc32(data) & 0xFFFFFFFF == s['crcB']:
                            found[sec_vram + o].append(s)
    for vram, lst in found.items():
        for s in lst:
            for off, typ, rname in s['relocs']:
                if typ == '.targ26':
                    ro = vaddr_to_rom(vram) + off
                    t = (vram & 0xF0000000) | ((word(ro) & 0x3FFFFFF) << 2)
                    extra.setdefault(t, set()).add(rname)
    return found, extra


def main():
    funcs_by_sec = {}
    known = known_starts()
    for name, sec_rom, sec_vram, size in SECTIONS:
        funcs, stop = sweep(name, sec_rom, sec_vram, size, known)
        funcs = [(v - 4, s + 4) if v - 4 in OVERLAPS else (v, s) for v, s in funcs]
        funcs_by_sec[name] = funcs
        print('%s: %d functions, sweep stopped at %08X' % (name, len(funcs), stop))
    sigs = load_sigs(sys.argv[2])
    found, extra = match_sigs(sigs, funcs_by_sec)
    print('signature matches: %d functions' % len(found))

    names = {}
    used = set()
    manual = {}
    flags = {}
    for line in open(NAMES_PATH):
        line = line.split('#')[0].split()
        if len(line) >= 2 and line[0] != 'range':
            manual[int(line[0], 16)] = line[1]
            flags[line[1]] = line[2] if len(line) > 2 else ''
    used.update(manual.values())
    for name, _, _, _ in SECTIONS:
        for vram, size in funcs_by_sec[name]:
            n = None
            if vram in manual:
                names[vram] = manual[vram]
                continue
            rng = [r for r in RANGES if r[0] <= vram < r[1]]
            if rng:
                names[vram] = '%s_%08X' % (rng[0][3], vram)
                flags[names[vram]] = rng[0][2]
                continue
            if vram in found:
                cand = sorted({s['name'] for s in found[vram]})
                n = cand[0] if len(cand) == 1 else None
                if n is None:
                    # ambiguous: prefer the name a caller's reloc gave us
                    pick = sorted(extra.get(vram, set()) & set(cand))
                    n = pick[0] if len(pick) == 1 else None
                    names.setdefault(('amb', vram), cand)
            if n is None or n in used or '_text_' in n or size < 0x18 or n == '__osGetSR':
                n = 'func_%08X' % vram
            used.add(n)
            names[vram] = n

    with open(sys.argv[3], 'w') as f:
        for name, sec_rom, sec_vram, size in SECTIONS:
            fl = funcs_by_sec[name]
            f.write('[[section]]\nname = "%s"\nrom = 0x%X\nvram = 0x%08X\nsize = 0x%X\n\nfunctions = [\n'
                    % (name, sec_rom, sec_vram, size))
            if name == 'main':
                # KSEG0 view of the same bytes; data and jump tables use it.
                f.seek(f.tell() - len('\nfunctions = [\n'))
                f.write('alias_vram = 0x80000400\n\nfunctions = [\n')
            for vram, sz in fl:
                f.write('    { name = "%s", vram = 0x%08X, size = 0x%X },\n' % (names[vram], vram, sz))
            f.write(']\n\n')
    # recomp config: ignored / stub lists come from names.txt flags
    tpl = open(os.path.join(os.path.dirname(NAMES_PATH), 'southpark.%s.toml.in' % REGION)).read()
    present = {n for k, n in names.items() if isinstance(k, int)}
    # N64Recomp already ignores the libultra names in its own lists, and
    # rejects a config that repeats them.
    import re
    lists = open(os.path.join(os.path.dirname(NAMES_PATH), 'lib', 'N64Recomp', 'src', 'symbol_lists.cpp')).read()
    present -= set(re.findall(r'"([^"]+)"', lists))
    ign = sorted(n for n, f in flags.items() if 'i' in f and n in present)
    stb = sorted(n for n, f in flags.items() if 's' in f and n in present)
    tpl = tpl.replace('@IGNORED@', ',\n'.join('    "%s"' % n for n in ign))
    tpl = tpl.replace('@STUBS@', ',\n'.join('    "%s"' % n for n in stb))
    open(os.path.join(os.path.dirname(NAMES_PATH), 'southpark.%s.toml' % REGION), 'w').write(tpl)
    # funcs.h leaves out ignored functions, but game code may still call them.
    # Declare them all: project natives by their own name, libultra names in
    # N64Recomp's lists with the "_recomp" suffix it adds.
    listed = set(re.findall(r'"([^"]+)"', lists))
    everything = {n for k, n in names.items() if isinstance(k, int)}
    decl = set(ign)
    decl |= {n + '_recomp' for n in everything if n in listed}
    out_dir = os.path.join(os.path.dirname(NAMES_PATH), 'RecompiledFuncs.br.new' if REGION == 'br' else 'RecompiledFuncs.new')   # tools/reshard.py copies it to RecompiledFuncs
    os.makedirs(out_dir, exist_ok=True)
    with open(os.path.join(out_dir, 'sp_natives.h'), 'w') as f:
        f.write('/* Generated by tools/mksyms.py. Do not edit. */\n#ifndef SP_NATIVES_H\n#define SP_NATIVES_H\n\n')
        f.write('#ifdef __cplusplus\nextern "C" {\n#endif\n\n')
        for n in sorted(decl):
            f.write('void %s(uint8_t* rdram, recomp_context* ctx);\n' % n)
        f.write('\n#ifdef __cplusplus\n}\n#endif\n\n#endif\n')
    if len(sys.argv) > 4:
        with open(sys.argv[4], 'w') as f:
            for name, _, _, _ in SECTIONS:
                for vram, sz in funcs_by_sec[name]:
                    amb = names.get(('amb', vram))
                    f.write('%08X %5X %s%s\n' % (vram, sz, names[vram],
                                                  '  # ' + '|'.join(amb) if amb else ''))


if __name__ == '__main__':
    main()
