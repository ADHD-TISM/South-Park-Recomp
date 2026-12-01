"""Disassemble the South Park boot image. Usage: dis.py ROM VADDR COUNT
Main image: ROM 0x1000 -> vram 0x00200400 (TLB) == 0x80000400 (KSEG0)."""
import sys, capstone
rom = open(sys.argv[1], 'rb').read()
va = int(sys.argv[2], 16); n = int(sys.argv[3])
base = 0x00200400 if va < 0x80000000 else 0x80000400
off = 0x1000 + (va - base)
md = capstone.Cs(capstone.CS_ARCH_MIPS, capstone.CS_MODE_MIPS64 | capstone.CS_MODE_BIG_ENDIAN)
md.skipdata = True
for i in md.disasm(rom[off:off + n * 4], va):
    print('%08x  %-8s %s' % (i.address, i.mnemonic, i.op_str))
