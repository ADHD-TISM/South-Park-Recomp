"""List every libultra signature hit. Usage: sigscan.py ROM SIGFILE"""
import importlib.util
import sys

spec = importlib.util.spec_from_file_location('mk', __file__.replace('sigscan.py', 'mksyms.py'))
mk = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mk)

fb = {}
known = mk.known_starts()
for name, r, v, sz in mk.SECTIONS:
    fb[name], _ = mk.sweep(name, r, v, sz, known)
starts = {v for n in fb for v, _ in fb[n]}
sigs = mk.load_sigs(sys.argv[2])
found, extra = mk.match_sigs(sigs, fb)
print('match addrs', len(found), 'at func starts', len(set(found) & starts))
for v in sorted(found):
    names = sorted({s['name'] for s in found[v]})
    szs = sorted({s['size'] for s in found[v]})
    print('%08X %s %s %s' % (v, 'S' if v in starts else '-',
                              ','.join(hex(x) for x in szs[:3]), '|'.join(names[:6])))
