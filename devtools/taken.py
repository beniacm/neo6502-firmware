#!/usr/bin/env python3
# taken.py ELF: the functions whose address is taken (found as a word, with the Thumb bit, in
# any section that is loaded: driver tables, callbacks, literal pools), one "name file" a
# line, for stackrun.sh. Needs arm-none-eabi-nm on the PATH.
import struct, subprocess, sys

elf = sys.argv[1]
data = open(elf, 'rb').read()
assert data[:4] == b'\x7fELF' and data[4] == 1, 'a 32 bit ELF file'
shoff, = struct.unpack_from('<I', data, 0x20)
shentsize, shnum = struct.unpack_from('<HH', data, 0x2E)
words = set()
for i in range(shnum):
    name, typ, flags, addr, off, size = struct.unpack_from('<IIIIII', data, shoff + i * shentsize)
    if typ != 1 or not (flags & 2):                                     # PROGBITS, ALLOC
        continue
    for o in range(off, off + size - 3, 2):                             # (literals may be 2-aligned
        words.add(struct.unpack_from('<I', data, o)[0])                 #  in packed tables)

funcs = {}
nm = subprocess.run(['arm-none-eabi-nm', '-l', elf], capture_output=True, text=True).stdout
for line in nm.split('\n'):
    p = line.split()
    if len(p) >= 3 and p[1] in 'tTW':
        where = p[3].split(':')[0].split('/')[-1] if len(p) >= 4 else '?'
        funcs.setdefault(int(p[0], 16), (p[2], where))
for a, (n, where) in sorted(funcs.items()):
    if (a | 1) in words:
        print(n, where)
