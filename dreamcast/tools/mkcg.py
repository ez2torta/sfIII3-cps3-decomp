#!/usr/bin/env python3
"""Make the pattern data (cg_data_tbl, 06800000 on the arcade) for the port.

    mkcg.py <sfiii3.zip> <cg.bin> le|be

The same layout as on the board, in the byte order asked for; set pointers become offsets from the start of the
file (0 stays 0), which the program turns into addresses when it starts.
"""
import struct, sys, zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import cps3rom

BASE, END = cps3rom.CG_START, cps3rom.CG_END
with zipfile.ZipFile(sys.argv[1]) as z:
    src = bytes(cps3rom.read_simm(z, 2, BASE))[:END - BASE]
dst = bytearray(src)
to = {"le": "<", "be": ">"}[sys.argv[3]]


def conv(fmt, ofs, fix=None):
    v = struct.unpack_from(">" + fmt, src, ofs)
    struct.pack_into(to + fmt, dst, ofs, *(fix(v) if fix else v))
    return v


first, n, sets = END - BASE, 0, set()
while n * 8 < first:
    x, y, adr = conv("hhI", n * 8, lambda v: (v[0], v[1], v[2] - BASE if v[2] else 0))
    if adr:
        if not BASE < adr < END:
            sys.exit(f"mkcg.py: entry {n:#x} points to {adr:#x}")
        first = min(first, adr - BASE)
        sets.add(adr - BASE)
    n += 1
for ofs in sets:
    slot, size, count, cells, prep = conv("HHHHI", ofs)
    for i in range(count):
        conv("IHH", ofs + 12 + i * 8)
    for i in range(cells):
        conv("hhhh", ofs + 12 + count * 8 + i * 8)
Path(sys.argv[2]).write_bytes(dst)
print(f"{n} patterns, {len(sets)} sets, {len(dst):,} bytes, {to}")
