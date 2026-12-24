#!/usr/bin/env python3
"""Build the prototype's data file from the user's ROM set.

    mkproto.py <sfiii3.zip> <out.bin> [stage] [fighter1 fighter2]

Fighters keep the ROM's own compressed graphics and are unpacked on the console, one pattern at a time. The
stage's 256x256 cells are drawn here into ARGB1555 PowerVR textures. The layout is struct FILE in proto.c.
"""
import re, struct, sys, zlib
from cps3gfx import Gfx, script_patterns, source_table, twiddle_order

FIGHTERS = {"hugo": 6, "q": 17, "ryu": 2}


def tile_map(cells, tiles):
    """Where each 16x16 tile goes so that every cell becomes one PowerVR texture."""
    where = [0xFFFF] * tiles
    for code, col, x, y in cells:
        w, h = (3, 0, 1, 2)[y >> 12 & 3], (3, 0, 1, 2)[y >> 14 & 3]
        base = code >> 1
        for i in range(1 << w + h):
            ty, tx = i & (1 << h) - 1, i >> h
            m = min(w, h)
            pos = 0
            for b in range(m):
                pos |= (ty >> b & 1) << 2 * b | (tx >> b & 1) << 2 * b + 1
            pos |= (ty >> m | tx >> m) << 2 * m
            if where[base + i] not in (0xFFFF, base + pos):
                raise ValueError("tile used by two cells of different shape")
            where[base + i] = base + pos
    return where


def fighter(gfx, name, blob, seen):
    poses, skipped = [], 0
    for cg in script_patterns(name):
        p = gfx.pattern(cg)
        if not p:
            continue
        ox, oy, size, prep, chunks, cells, adr = p
        tiles = size // 256
        try:
            where = tile_map(cells, tiles)
        except (ValueError, IndexError):
            skipped += 1
            continue
        crc = 0
        rec = []
        for src, sz, dst in chunks:
            n = (sz + 1) * 16
            data, ofs, used = gfx.dec6(src, prep, n)
            if (dst * 16) % 256 or n % 256:
                raise ValueError(f"{name} {cg:#x}: chunk not made of whole tiles")
            if ofs not in seen:
                seen[ofs] = len(blob)
                blob += gfx.rom[ofs:ofs + used]
            crc = zlib.crc32(data, crc)
            rec.append((seen[ofs], n // 256, dst // 16))
        if ("d", prep) not in seen:
            blob += bytes(-len(blob) % 4)
            seen["d", prep] = len(blob)
            blob += gfx.dictionary(prep)
        poses.append((cg, ox, oy, tiles, seen["d", prep], crc, rec, cells, where))
    print(f"{name}: {len(poses)} patterns, {skipped} skipped, largest {max(p[3] for p in poses) * 256} bytes")
    return poses


def pack_pose(p):
    cg, ox, oy, tiles, dic, crc, rec, cells, where = p
    out = struct.pack("<HhhHIIHH", cg, ox, oy, tiles, dic, crc, len(rec), len(cells))
    for r in rec:
        out += struct.pack("<IHH", *r)
    for code, col, x, y in cells:
        w, h = (8, 1, 2, 4)[y >> 12 & 3], (8, 1, 2, 4)[y >> 14 & 3]
        cy = ((y & 0xFFF) ^ 0x800) - 0x800
        out += struct.pack("<HHhhBBH", code >> 1, col, x, cy, w, h, 0)
    out += struct.pack(f"<{len(where)}H", *where)
    return out + bytes(-len(out) % 4)


def stage(gfx, n):
    ints = lambda t: [int(v, 0) for v in re.findall(r"0x[0-9A-Fa-f]+|\d+", re.sub(r"/\*.*?\*/", "", t))]
    prep, size, src, mode = ints(source_table("bg000_tbl.c", "const BG_GFX bg_gfx_tbl[23]"))[n * 4:n * 4 + 4]
    name = re.findall(r"\(u32\)(\w+)", source_table("bg000_tbl.c", "const u32 bg_cg_src_tbl[23]"))[n]
    pal = ints(source_table("bg_data2.c", "const u16 bg_palette_no_tbl[23]"))[n]
    psrc = ints(source_table("end_sub_tbl_b.c", "const XFER bg_color_tbl[46]"))[pal * 3]
    for f in ("scrn_data.c", "scene_char.c"):
        try:
            text = source_table(f, f"const u16 {name}[")
            break
        except ValueError:
            pass
    cellmap = [int(v, 16) for v in re.findall(r"0x([0-9A-Fa-f]{4})", text)]
    tiles, _, _ = gfx.dec6(src, prep, (size + 1) * 16)
    order = twiddle_order(8)
    pals, out, empty = {}, [], 0
    for c in range(1, 17):
        img = [0] * 65536
        for t in range(256):
            code, attr = cellmap[(c * 256 + t) * 2:][:2]
            tile = tiles[(code >> 1) * 256:(code >> 1) * 256 + 256]
            if len(tile) < 256 or not any(tile):
                continue
            p = attr & 0x1FF
            if p not in pals:
                pals[p] = gfx.colors(psrc + p * 128, 64)
            base = (t >> 4) * 4096 + (t & 15) * 16
            for i, v in enumerate(tile):
                if v:
                    x, y = i & 15, i >> 4
                    if attr & 0x1000:
                        x = 15 - x
                    if attr & 0x800:
                        y = 15 - y
                    img[base + y * 256 + x] = pals[p][v]
        if any(img):
            out.append(struct.pack("<65536H", *(img[i] for i in order)))
        else:
            out.append(None)
            empty += 1
    print(f"stage {n} ({name}): {16 - empty} cells, {len(pals)} palettes")
    return out


def main(romset, outfile, stage_no="4", a="hugo", b="q"):
    gfx = Gfx(romset)
    blob, seen = bytearray(), {}
    names = (a, b)
    poses = [fighter(gfx, n, blob, seen) for n in names]
    blob += bytes(-len(blob) % 4)
    rows = source_table("end_sub_tbl_b.c", "const XFER player_color_tbl[19]").strip("\n").split("\n")
    head = 4 * 4 + 2 * (8 + 128) + 16 * 4
    body = bytearray()
    entries = []
    for n, ps in zip(names, poses):
        table, recs = [], bytearray()
        for p in ps:
            table.append(len(recs))
            recs += pack_pose(p)
        start = head + len(body)
        first = start + 4 * len(ps)
        body += struct.pack(f"<{len(ps)}I", *(first + t for t in table)) + recs
        color = gfx.colors(int(re.search(r"0x\w+", rows[FIGHTERS[n]])[0], 16), 64)
        entries.append(struct.pack("<II64H", len(ps), start, *color))
    streams = head + len(body)
    body += blob
    body += bytes(-(head + len(body)) % 32)
    cells = []
    for c in stage(gfx, int(stage_no)):
        cells.append(head + len(body) if c else 0)
        body += c or b""
    total = head + len(body)
    out = struct.pack("<4sIII", b"SF3P", total, streams, len(blob)) + b"".join(entries) + struct.pack("<16I", *cells) + body
    open(outfile, "wb").write(out)
    print(f"{outfile}: {total} bytes, compressed graphics {len(blob)}")


if __name__ == "__main__":
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    main(*sys.argv[1:])
