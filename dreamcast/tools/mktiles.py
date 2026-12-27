#!/usr/bin/env python3
"""mktiles.py <sfiii3.zip> <dir> : gfx.bin, packed.h and gfxsums.bin

gfx.bin is the graphics SIMMs as the video chip addresses them (2048 pages of 32 KB), and after them the fighters' tiles
made ready in part, so that the console has little to do with them:

    directory pages  4096 entries of (where the transfer is in the graphics, where its block is in this file), by the first
    block pages      a block for each character DMA that a fighter's patterns ask for, none across two pages:
                         u32 dictionary, u32 tiles, u16 where each record is (in words from the block's start)
                         a record for each tile: u32 head (bits 0-1: 2, 4 or 6 bits a dot; bits 8-9: nothing to see, holes,
                         no holes; bits 16-31: which squares of 4x4 dots have something), its 4 or 16 colours, and the
                         dots of those squares in the order the PowerVR wants them

After the fighters come the effects of every match, as one more. The blocks of each are together, those of the graphics that are used most first (../game/fighters.h says which).
"""
import array, re, struct, sys
from pathlib import Path

from cps3gfx import Gfx, REPO, twiddle_order

PAGE, ROM_PAGES, ENTRIES, FIGHTERS, NUMBERS, TIERS = 0x8000, 2048, 4096, 20, 0x600, 3
GROUPS = FIGHTERS + 1               # and one for what every match uses
# pages of the ROM with the effects of every match: hit marks, dust, the sparks and beams of the super arts
COMMON = {1399, 1430, 1431, 1450, 1451, 1452, 1485, 1486}
# and of one fighter, among the patterns of the effects: the lightning of Makoto's
OWN = {16: {876, 877}}
gfx, out = Gfx(sys.argv[1]), Path(sys.argv[2])
order = twiddle_order(4)            # as twiddle[] in dc.c

# the tier of each page of the ROM, for each fighter
tier_of = []
for line in (REPO / "dreamcast" / "game" / "fighters.h").read_text().splitlines():
    if "(const u16[])" not in line:
        continue
    tiers = {}
    for tier, runs in enumerate(re.findall(r"\(const u16\[\]\)\{([^}]*)\}", line)):
        numbers = [int(n) for n in runs.split(",") if n.strip()]
        for first, count in zip(numbers[0:-1:2], numbers[1:-1:2]):
            for p in range(first, first + count):
                tiers[p] = tier
    tier_of.append(tiers)
assert len(tier_of) == FIGHTERS

records = {}


def record(tile):
    r = records.get(tile)
    if r is None:
        dots = bytes(tile[order[k]] for k in range(256))
        colours = sorted(set(dots))
        form, bits = (0, 2) if len(colours) <= 4 else (1, 4) if len(colours) <= 16 else (2, 6)
        holes = dots.count(0)
        kind = 0 if holes == 256 else 2 if holes == 0 else 1
        # the squares of 4x4 dots with something in them: 16 dots in a row in the PowerVR's order
        there = [i for i in range(16) if dots[i * 16:i * 16 + 16] != bytes(16)]
        r = struct.pack("<I", form | kind << 8 | sum(1 << i for i in there) << 16)
        if form < 2:
            r += bytes(colours + [0] * ((4 if form == 0 else 16) - len(colours)))
            at = {c: i for i, c in enumerate(colours)}
        for i in there:
            v = 0
            for c in reversed(dots[i * 16:i * 16 + 16]):
                v = v << bits | (at[c] if form < 2 else c)
            r += v.to_bytes(2 * bits, "little")
        records[tile] = r
    return r


# what each fighter can ask for: (byte where it is in the graphics) -> (dictionary, tiles). Some share graphics (Gill and
# Urien), and each has its own copy and its own directory, so that what a fighter needs is all in its pages
transfers = []
for g in range(FIGHTERS):
    taken = {}
    for cg in range(g * NUMBERS, (g + 1) * NUMBERS):
        p = gfx.pattern(cg)
        if not p:
            continue
        for src, size, _ in p[4]:
            ofs, dictionary, count = (src << 1) - 0x400000, (p[3] << 1) - 0x400000, (size + 16) // 16    # tiles, as video_chr_dma
            if ofs in taken:
                continue
            assert 0 < count <= 16, count
            try:
                gfx.dec6(src, p[3], count * 256)
            except ValueError:
                continue
            taken[ofs] = (tier_of[g].get(ofs // PAGE, TIERS - 1), ofs, src, p[3], count, dictionary)
    transfers.append(taken)
transfers.append({})
for cg in range(FIGHTERS * NUMBERS, 0x10000):
    p = gfx.pattern(cg)
    for src, size, _ in p[4] if p else ():
        ofs, dictionary, count = (src << 1) - 0x400000, (p[3] << 1) - 0x400000, (size + 16) // 16
        for g, taken in enumerate(transfers):
            if ofs // PAGE in (COMMON if g == FIGHTERS else OWN.get(g, ())) and ofs not in taken and count <= 16:
                try:
                    gfx.dec6(src, p[3], count * 256)
                except ValueError:
                    continue
                taken[ofs] = (0 if g == FIGHTERS else 1, ofs, src, p[3], count, dictionary)
transfers = [sorted(taken.values()) for taken in transfers]

directory_count = [(len(mine) + ENTRIES - 1) // ENTRIES for mine in transfers]
directory_first = [ROM_PAGES + sum(directory_count[:g]) for g in range(GROUPS)]
blocks_first = ROM_PAGES + sum(directory_count)
blocks, directory, keys = bytearray(), bytearray(), []
runs = [[None] * TIERS for _ in range(GROUPS)]
for g, mine in enumerate(transfers):
    where = {}                      # ofs -> byte of the file
    for tier in range(TIERS):
        blocks += bytes(-len(blocks) % PAGE)
        start = len(blocks) // PAGE
        for t, ofs, src, prep, count, dictionary in mine:
            if t != tier:
                continue
            data = gfx.dec6(src, prep, count * 256)[0]
            recs = [record(bytes(data[i * 256:(i + 1) * 256])) for i in range(count)]
            head = 8 + 2 * (count + (count & 1))
            offs, at = [], head
            for r in recs:
                offs.append(at // 4)
                at += len(r)
            block = struct.pack("<II", dictionary, count) + struct.pack(f"<{count}H", *offs)
            block += bytes(head - len(block)) + b"".join(recs)
            if len(blocks) % PAGE + len(block) > PAGE:
                blocks += bytes(-len(blocks) % PAGE)
            where[ofs] = blocks_first * PAGE + len(blocks)
            blocks += block
        end = (len(blocks) + PAGE - 1) // PAGE
        runs[g][tier] = [(blocks_first + start, end - start)] if end > start else []
    mine_keys = sorted(where)
    keys.append(mine_keys)
    section = b"".join(struct.pack("<II", k, where[k]) for k in mine_keys)
    directory += section + b"\xff" * (directory_count[g] * PAGE - len(section))
    runs[g][0].append((directory_first[g], directory_count[g]))     # it comes with what is used most
blocks += bytes(-len(blocks) % PAGE)

data = gfx.rom + bytes(directory) + bytes(blocks)
pages = len(data) // PAGE
assert len(gfx.rom) == ROM_PAGES * PAGE and pages < 0xFFFF
(out / "gfx.bin").write_bytes(data)
sums = array.array("I")
for p in range(pages):
    words = array.array("I", data[p * PAGE:(p + 1) * PAGE])     # as diag_sum in dc.c
    sums.append((2 * sum(words[0::2]) + sum(words[1::2])) & 0xFFFFFFFF)
(out / "gfxsums.bin").write_bytes(sums.tobytes())

firsts = [k[i] for k in keys for i in range(0, len(k), ENTRIES)]
h = ["/* made by ../tools/mktiles.py */", f"#define GFX_PAGES {pages}          /* of gfx.bin */", "#ifdef PACKED_LISTS",
     "static const u32 packed_keys[] = {      /* the first of each page of the directories */",
     "    " + " ".join(f"{k:#x}," for k in firsts), "};",
     "/* for each fighter, and for the effects of every match: the first page of its directory, how many, and where their first keys are */",
     "static const u16 packed_directory[21][3] = {",
     "    " + " ".join(f"{{ {directory_first[g]}, {directory_count[g]}, {sum(directory_count[:g])} }}," for g in range(GROUPS)), "};",
     "/* where its transfers are in the graphics, and the pages of its blocks that are used in matches */",
     "static const u32 packed_range[21][2] = {", "    " + " ".join(f"{{ {k[0]:#x}, {k[-1]:#x} }}," for k in keys), "};",
     "static const u16 packed_size[21] = {", "    " + " ".join(f"{sum(b for r in runs[g][:2] for a, b in r)}," for g in range(GROUPS)), "};",
     "static const u16* const fighter_packed[21][WORTHS - 1] = {"]
for g in range(GROUPS):
    h.append("    { " + ", ".join("(const u16[]){ " + "".join(f"{a}, {b}, " for a, b in r) + "0 }" for r in runs[g]) + " },")
h += ["};", "#endif", ""]
(out / "packed.h").write_text("\n".join(h))
size = [sum(b for r in runs[g] for a, b in r) * PAGE / 1048576 for g in range(FIGHTERS)]
print(f"effects of every match: {sum(b for r in runs[FIGHTERS] for a, b in r)} pages", file=sys.stderr)
print(f"{sum(map(len, keys))} transfers, {pages} pages ({len(data) / 1048576:.0f} MB); MB per fighter {min(size):.1f} to {max(size):.1f}", file=sys.stderr)
