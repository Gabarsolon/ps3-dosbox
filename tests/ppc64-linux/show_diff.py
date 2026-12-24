#!/usr/bin/env python3
"""show_diff.py <asm> <good.OUT> <bad.OUT> [max]: prints the blocks whose saved registers differ."""
import re
import struct
import sys

asm = open(sys.argv[1]).read()
blocks = re.split(r"; block \d+\n", asm.split("\nsave:")[0])[1:]
a, b = (open(p, "rb").read() for p in sys.argv[2:4])
limit = int(sys.argv[4]) if len(sys.argv) > 4 else 5
names = "edi esi ebp esp ebx edx ecx eax flags".split()
shown = 0
for i in range((len(a) - 0x2000) // 36):
    x, y = (struct.unpack_from("<9I", d, 0x2000 + 36 * i) for d in (a, b))
    if x == y:
        continue
    print("record", i, " ".join("%s %x/%x" % (n, p, q) for n, p, q in zip(names, x, y) if p != q and n != "esp"))
    print("   ", " | ".join(l.strip() for l in blocks[i % len(blocks)].strip().split("\n")[:-1]))
    shown += 1
    if shown >= limit:
        break
mem = [i for i in range(0x1000) if a[i] != b[i]]
print("memory differences:", len(mem), mem[:8])
