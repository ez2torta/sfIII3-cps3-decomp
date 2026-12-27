#!/usr/bin/env python3
"""mkunpack.py <sfiii3.zip> <dir> : the data of unpackbench.c, 4096 tiles of one fighter in three forms

today.bin  as the game keeps them: the streams of the graphics ROM with their dictionaries
mid.bin    each tile by itself, in the order the PowerVR wants its dots: up to 4 colours, 2 bits a dot; up to 16, 4 bits;
           more, 6 bits
ready.bin  256 bytes a tile, as they go into video memory
"""
import struct, sys
from pathlib import Path
from cps3gfx import Gfx, script_patterns, twiddle_order

TILES, GROUP = 4096, 15             # Chun-Li
gfx, out = Gfx(sys.argv[1]), Path(sys.argv[2])
order = twiddle_order(4)            # as twiddle[] in dc.c
dicts, streams, seen = {}, [], set()
packed, ready, mid, where, kinds = bytearray(), bytearray(), bytearray(), [], [0, 0, 0]
tiles = 0
for cg in script_patterns("chun"):
    p = gfx.pattern(cg)
    if not p or not GROUP * 0x600 <= cg < (GROUP + 1) * 0x600:
        continue
    for src, size, _ in p[4]:
        n = (size + 1) * 16
        if (src, p[3]) in seen or tiles == TILES:
            continue
        seen.add((src, p[3]))
        try:
            data, ofs, used = gfx.dec6(src, p[3], n)
        except ValueError:
            continue
        count = min(len(data) // 256, TILES - tiles)
        if count == 0:
            continue
        if p[3] not in dicts:
            dicts[p[3]] = len(packed)
            packed += gfx.dictionary(p[3])
        streams.append((dicts[p[3]], len(packed), count))
        packed += gfx.rom[ofs:ofs + used]
        for i in range(count):
            t = bytes(data[i * 256 + order[k]] for k in range(256))
            ready += t
            colours = sorted(set(t))
            kind, bits = (0, 2) if len(colours) <= 4 else (1, 4) if len(colours) <= 16 else (2, 6)
            kinds[kind] += 1
            where.append(len(mid))
            mid += struct.pack("<I", kind)
            if kind < 2:
                mid += bytes(colours + [0] * ((4 if kind == 0 else 16) - len(colours)))
                index = [colours.index(c) for c in t]
            else:
                index = list(t)
            v = 0
            for k, c in enumerate(index):
                v |= c << k * bits
            mid += v.to_bytes(256 * bits // 8, "little")
        tiles += count
assert tiles == TILES, tiles
(out / "today.bin").write_bytes(packed + bytes(-len(packed) % 4))
(out / "mid.bin").write_bytes(mid)
(out / "ready.bin").write_bytes(ready)
(out / "where.bin").write_bytes(struct.pack(f"<{tiles}I", *where))
(out / "streams.bin").write_bytes(b"".join(struct.pack("<III", *s) for s in streams))
print(f"{tiles} tiles in {len(streams)} streams; 2/4/6 bits: {kinds}; bytes: today {len(packed)}, mid {len(mid)}, ready {len(ready)}")
