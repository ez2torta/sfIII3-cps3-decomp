#!/usr/bin/env python3
"""Make the pattern data (cg_data_tbl, 06800000 on the arcade) for the port.

    mkcg.py <sfiii3.zip> <cg.bin> <cgchar.bin> le|be

cg.bin stays in memory: a directory (CG_DIR in kernel.c) and the patterns from 9000 on, shared by the whole game.
cgchar.bin is read from the disc: the fighters, 600 numbers each, in 32 KB pages that stand alone. A page starts with
the CharGfxEntry of its numbers; set pointers are offsets from the start of the page (of the common part), 0 stays 0.
"""
import struct, sys, zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import cps3rom

GROUP, GROUPS, COMMON, COMMON_END = 0x600, 20, 0x9000, 0xE800
PAGE, UNIT, MAX_PAGES = 0x8000, 8, 256
BASE, END = cps3rom.CG_START, cps3rom.CG_END
with zipfile.ZipFile(sys.argv[1]) as z:
    src = bytes(cps3rom.read_simm(z, 2, BASE))[:END - BASE]
to = {"le": "<", "be": ">"}[sys.argv[4]]
entry = lambda n: struct.unpack_from(">hhI", src, n * 8)


def pack_set(adr):
    ofs = adr - BASE
    slot, size, count, cells, prep = struct.unpack_from(">HHHHI", src, ofs)
    out = struct.pack(to + "HHHHI", slot, size, count, cells, prep)
    for i in range(count):
        out += struct.pack(to + "IHH", *struct.unpack_from(">IHH", src, ofs + 12 + i * 8))
    n = ofs + 12 + count * 8
    return out + struct.pack(f"{to}{cells * 4}h", *struct.unpack_from(f">{cells * 4}h", src, n))


def pack(first, count):
    """The entries and sets of a range of numbers."""
    table, sets, where = b"", b"", {0: 0}
    for n in range(first, first + count):
        x, y, adr = entry(n)
        if adr not in where:
            where[adr] = count * 8 + len(sets)
            sets += pack_set(adr)
        table += struct.pack(to + "hhI", x, y, where[adr])
    return table + sets


used = [n for n in range((cps3rom.CG_END - BASE) // 8) if n < 0x10000 and entry(n)[2]]
if any(GROUP * GROUPS <= n < COMMON or n >= COMMON_END for n in used):
    sys.exit("mkcg.py: patterns outside the known ranges")
pages, page_first, page_of, group_page = [], [], [], []
for g in range(GROUPS):
    group_page.append(len(pages))
    at, end = g * GROUP, (g + 1) * GROUP
    while at < end:
        n, size, seen = 0, 0, {0}
        while at + n < end:
            new = {entry(k)[2] for k in range(at + n, at + n + UNIT)} - seen
            more = UNIT * 8 + sum(12 + 8 * sum(struct.unpack_from(">HH", src, a - BASE + 4)) for a in new)
            if size + more > PAGE:
                break
            n, size, seen = n + UNIT, size + more, seen | new
        p = pack(at, n)
        assert n and len(p) == size
        page_first.append(at)
        page_of += [len(pages)] * (n // UNIT)
        pages.append(p + bytes(PAGE - len(p)))
        at += n
group_page.append(len(pages))
assert len(pages) <= MAX_PAGES
page_first += [0] * (MAX_PAGES - len(pages))
each = sorted((b - a for a, b in zip(group_page, group_page[1:])), reverse=True)
common = pack(COMMON, COMMON_END - COMMON)
head = struct.pack(f"{to}{GROUPS + 1}H{MAX_PAGES}H{len(page_of)}H", *group_page, *page_first, *page_of)
head += bytes(-len(head) % 32)
Path(sys.argv[2]).write_bytes(head + common)
Path(sys.argv[3]).write_bytes(b"".join(pages))
print(f"{len(used)} patterns; always in memory {len(head) + len(common):,} bytes; fighters {len(pages)} pages, "
      f"the two largest {each[0] + each[1]}")
