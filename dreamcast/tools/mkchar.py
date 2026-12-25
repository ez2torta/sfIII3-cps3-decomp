#!/usr/bin/env python3
"""mkchar.py <obj dir> <order.txt> <first page> <out.bin> <out.S> : the tables of each fighter, to be read from the disc

A fighter's scripts and hit boxes (data/<name>_{char,yuca,hitbox,attbox,attr}.c) are used by nothing but the
fighter, and found only through char_init_data (CHARID.C). This takes them out of the compiled objects: a package for each,
in whole 32 KB pages, with its pointers as offsets and the list of where they are. In the program their names become
addresses that no memory has, 0x40000000 + fighter * 0x100000 + offset, which kernel.c (hw_char_rom) turns into real ones.
"""
import struct, sys
from pathlib import Path

NAMES = "gill alex ryu yun dudley necro hugo ibuki elena oro yang ken sean urien gouki1 gouki2 chun makoto q no12 remy".split()
KINDS = "char yuca hitbox attbox attr".split()
PAGE, FAKE, STEP = 0x8000, 0x40000000, 0x100000
PAST = 128          # some tables are read past their end: what the arcade has there comes along

objdir, page = Path(sys.argv[1]), int(sys.argv[3])
order = [l.strip() for l in Path(sys.argv[2]).read_text().split() if l.startswith("data/")]


def read(module):
    """bytes, relocations [(offset, symbol)], symbols {name: offset} of an object that has nothing but constants"""
    d = (objdir / module).with_suffix(".o").read_bytes()
    assert d[:6] == b"\x7fELF\1\1"
    at, = struct.unpack_from("<I", d, 32)
    size, count, _ = struct.unpack_from("<HHH", d, 46)
    sec = [struct.unpack_from("<10I", d, at + i * size) for i in range(count)]
    name = lambda t, o: d[sec[t][4] + o:d.index(b"\0", sec[t][4] + o)].decode()
    names = [name(count_names, s[0]) for count_names in [struct.unpack_from("<H", d, 50)[0]] for s in sec]
    full = [i for i, s in enumerate(sec) if s[2] & 2 and s[5]]              # allocated and not empty
    if len(full) != 1 or not names[full[0]].startswith(".rodata"):
        sys.exit(f"mkchar.py: {module}: expected constants only, found {[names[i] for i in full]}")
    ro = full[0]
    data = bytearray(d[sec[ro][4]:sec[ro][4] + sec[ro][5]])
    tab = names.index(".symtab")
    syms = [struct.unpack_from("<IIIBBH", d, sec[tab][4] + i * 16) for i in range(sec[tab][5] // 16)]
    relocs = []
    for s in sec:
        if s[1] in (4, 9) and s[7] == ro:
            step = 12 if s[1] == 4 else 8
            for o in range(s[4], s[4] + s[5], step):
                where, info = struct.unpack_from("<II", d, o)
                if info & 255 != 1:                 # R_SH_DIR32 and R_386_32 are both 1
                    sys.exit(f"mkchar.py: {module}: relocation {info & 255}")
                add, = struct.unpack_from("<i", d, o + 8) if s[1] == 4 else struct.unpack_from("<i", data, where)
                sym = syms[info >> 8]
                if sym[5] != ro:
                    sys.exit(f"mkchar.py: {module} needs {name(sec[tab][6], sym[0])}")
                relocs.append((where, sym[1] + add))
    return data, relocs, {name(sec[tab][6], s[0]): s[1] for s in syms if s[5] == ro and s[3] >> 4 == 1}


out, table, defs, pages = b"", [], [], []
for k, fighter in enumerate(NAMES):
    pack, where = bytearray(), []
    for kind in KINDS:
        module = f"data/{fighter}_{kind}.c"
        data, relocs, syms = read(module)
        pack += bytes(-len(pack) % 4)
        base = len(pack)
        for o, to in relocs:
            struct.pack_into("<I", data, o, base + to)
            where.append(base + o)
        defs += [f"\t.globl {s}\n\t.set {s}, {FAKE + k * STEP + base + o:#x}" for s, o in sorted(syms.items())]
        pack += data
        after, relocs, _ = read(order[order.index(module) + 1])
        pack += after[:min([PAST] + [o for o, _ in relocs])]
    pack += bytes(-len(pack) % 4)
    assert not any(o & 3 for o in where) and len(pack) <= 0x40000
    body = bytes(pack) + struct.pack(f"<{len(where)}H", *(o >> 2 for o in where))
    n = -(-len(body) // PAGE)
    table.append((page + len(out) // PAGE, len(pack), len(where)))
    pages.append(n)
    out += body + bytes(n * PAGE - len(body))
pool = sum(sorted(pages)[-2:])
under = "_" if any(d.split()[1].startswith("_alex") for d in defs) else ""
Path(sys.argv[4]).write_bytes(out)
Path(sys.argv[5]).write_text("\n".join([f"/* made by mkchar.py */", *defs, "\t.section .rodata", "\t.balign 4",
    f"\t.globl {under}hw_char_dir", f"{under}hw_char_dir:", *(f"\t.long {a}, {b}, {c}" for a, b, c in table),
    f"\t.globl {under}hw_char_pool_pages", f"{under}hw_char_pool_pages:", f"\t.long {pool}",
    "\t.section .bss", "\t.balign 32", f"\t.globl {under}hw_char_pool", f"{under}hw_char_pool:", f"\t.space {pool * PAGE}", ""]))
print(f"mkchar.py: {sum(b for _, b, _ in table):,} bytes in {len(out) // PAGE} pages; {pool} pages of memory for the largest two")
