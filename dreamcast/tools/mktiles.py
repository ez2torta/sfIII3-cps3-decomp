#!/usr/bin/env python3
"""mktiles.py <sfiii3.zip> <dir> : gfx.bin, packed.h and gfxsums.bin

gfx.bin is the graphics SIMMs as the video chip addresses them (2048 pages of 32 KB), and after them the fighters' tiles
made ready in part, so that the console has little to do with them:

    directory pages  4096 entries of (where the transfer is in the graphics, where its block is in this file), by the first
    block pages      a block for each character DMA that a fighter's patterns ask for, none across two pages:
                         u32 dictionary, u32 tiles, u16 where each record is (in bytes from the block's start), and where
                         the last one ends
                         a record for each tile, in bytes:
                             bits 0-1 form, bits 2-3 kind (nothing to see, holes, no holes), bits 4-7 colours - 1 (forms 0, 1)
                             2: which squares of 4x4 dots have something
                             forms 1 and 2: 2 bits for each of those squares, its way, up to a whole byte
                             forms 0 and 1: the tile's colours, up to 4 or 16
                             the squares, their dots in the order the PowerVR wants them. In form 0, 2 bits a dot. In the
                             others, as they are (4 bits a dot in form 1, 6 in form 2) or with colours of their own: one,
                             two and a bit a dot, or four and 2 bits a dot. A colour takes 4 bits in form 1, a byte in form 2

A transfer of more than 16 tiles has a block for each 16, and the nth is in the directory as n bytes further on.

After the fighters come the effects of every match, as one more, and then the stages, one each. The blocks of each are together, those of the graphics that are used most first (../game/fighters.h says which).
"""
import array, re, struct, sys
from pathlib import Path

from cps3gfx import Gfx, REPO, twiddle_order

PAGE, ROM_PAGES, ENTRIES, FIGHTERS, NUMBERS, TIERS, STAGES = 0x8000, 2048, 4096, 20, 0x600, 3, 24
GROUPS = FIGHTERS + 1 + STAGES      # and one for what every match uses, and one for each stage, the title, the menus and Q's third super art
# pages of the ROM with the effects of every match: hit marks, dust, the sparks and beams of the super arts
# and the words and letters of the K.O. and of the end of a round
COMMON = {1390, 1395, 1399, 1430, 1431, 1450, 1451, 1452, *range(1412, 1420), *range(1485, 1497)}
# and of one fighter, among the patterns of the effects: Makoto's lightning
OWN = {16: set(range(876, 886))}
KO = 0x209F880, 0x209F800, 0x14FF   # the rays behind the K.O. (akebono_initialize): source, dictionary, size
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
WAY_FULL, WAY_ONE, WAY_TWO, WAY_FOUR = range(4)
squares = {}


def square(dots, form):
    """the way of a square of 16 dots and its bytes, the shortest; dots: numbers of the tile's colours in form 1"""
    r = squares.get((dots, form))
    if r is None:
        own = sorted(set(dots))
        if len(own) <= 4:
            way, bits = (WAY_ONE, 0) if len(own) == 1 else (WAY_TWO, 1) if len(own) == 2 else (WAY_FOUR, 2)
            own += own[-1:] * ({WAY_ONE: 1, WAY_TWO: 2, WAY_FOUR: 4}[way] - len(own))
            if form == 2:
                head = bytes(own)
            else:
                head = bytes([own[0]]) if way == WAY_ONE else bytes(own[i] | own[i + 1] << 4 for i in range(0, len(own), 2))
            r = way, head + sum(own.index(c) << i * bits for i, c in enumerate(dots)).to_bytes(2 * bits, "little")
        else:
            bits = 4 if form == 1 else 6
            r = WAY_FULL, sum(c << i * bits for i, c in enumerate(dots)).to_bytes(2 * bits, "little")
        squares[dots, form] = r
    return r


def record(tile):
    r = records.get(tile)
    if r is None:
        dots = bytes(tile[order[k]] for k in range(256))
        colours = sorted(set(dots))
        holes = dots.count(0)
        kind = 0 if holes == 256 else 2 if holes == 0 else 1
        # the squares of 4x4 dots with something in them: 16 dots in a row in the PowerVR's order
        there = [i for i in range(16) if dots[i * 16:i * 16 + 16] != bytes(16)]
        at = {c: i for i, c in enumerate(colours)}
        tries = []
        for form in ([0] if len(colours) <= 4 else []) + ([1] if len(colours) <= 16 else [2]):
            t = struct.pack("<BH", form | kind << 2 | (len(colours) - 1 if form < 2 else 0) << 4, sum(1 << i for i in there))
            if form == 0:
                t += bytes(colours)
                for i in there:
                    t += sum(at[c] << k * 2 for k, c in enumerate(dots[i * 16:i * 16 + 16])).to_bytes(4, "little")
            else:
                parts = [square(bytes(at[c] for c in dots[i * 16:i * 16 + 16]) if form == 1 else dots[i * 16:i * 16 + 16], form) for i in there]
                t += sum(way << 2 * k for k, (way, _) in enumerate(parts)).to_bytes((len(parts) + 3) // 4, "little")
                t += (bytes(colours) if form == 1 else b"") + b"".join(p for _, p in parts)
            tries.append(t)
        r = records[tile] = min(tries, key=len)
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


def add_long(taken, src, prep, size):
    ofs = (src << 1) - 0x400000
    taken[ofs] = (0, ofs, src, prep, (size + 16) // 16, (prep << 1) - 0x400000)


# Of the effects, those that the matches of different fighters used, in 38 matches played by tour.c (two with every fighter):
# 10 pages of 33. Then those that only one group of them used, some fighter's own. The rest was never seen: it is read ahead
# only if there is room.
EFFECTS_HOT = [
    (0x2b9883a, 0x2b988cc), (0x2b99264, 0x2b99264), (0x2bb801e, 0x2bbb188), (0x2bbd400, 0x2bbe18e),
    (0x2c45100, 0x2c4624e), (0x2c48ada, 0x2c48ada), (0x2c4f632, 0x2c5277e), (0x2c5ccd4, 0x2c5f87c),
    (0x2cb165a, 0x2cba036), (0x2cba088, 0x2cba530), (0x2cbacba, 0x2cbb856), (0x2cbc716, 0x2cbcdae),
    (0x2d51100, 0x2d53fa8), (0x2d53ffe, 0x2d5be42), (0x2d5beb0, 0x2d5c638), (0x2d5c6f0, 0x2d5c74e),
    (0x2d5c7c0, 0x2d5d498), (0x2d5d4e8, 0x2d5da68), (0x2d5dac0, 0x2d5e11e), (0x2d5e1be, 0x2d5e208),
    (0x2d5e266, 0x2d5f21e), (0x2d5f238, 0x2d5f2a4), (0x2d5f2c2, 0x2d5f3d2), (0x2d5f422, 0x2d60094),
    (0x2d60140, 0x2d63832), (0x2d6445e, 0x2d653e8), (0x2e6f2c6, 0x2e74da6), (0x2ebd100, 0x2ebd5a8),
    (0x3d3f100, 0x3d3f100),
]
EFFECTS_SEEN = [
    (0x2b72900, 0x2b72ad0), (0x2b72b52, 0x2b73e1a), (0x2b73e54, 0x2b73ec2), (0x2b73f10, 0x2b73fd4),
    (0x2b74014, 0x2b75f92), (0x2b761d6, 0x2b762ba), (0x2b76382, 0x2b7640c), (0x2b9883a, 0x2b99354),
    (0x2bb801e, 0x2bbc1e2), (0x2bbd400, 0x2bbe18e), (0x2c2ac26, 0x2c2c51e), (0x2c30cc6, 0x2c315d6),
    (0x2c31cd2, 0x2c321ae), (0x2c32762, 0x2c3289a), (0x2c32a42, 0x2c32ea8), (0x2c351c0, 0x2c3b11c),
    (0x2c3ff88, 0x2c4a1a6), (0x2c4c7d0, 0x2c4dbdc), (0x2c4f632, 0x2c52cce), (0x2c52cf2, 0x2c59fa8),
    (0x2c5ccd4, 0x2c5f87c), (0x2cb165a, 0x2cba036), (0x2cba088, 0x2cba530), (0x2cbacba, 0x2cbb856),
    (0x2cbc716, 0x2cbcdae), (0x2d51100, 0x2d5be42), (0x2d5beb0, 0x2d5c638), (0x2d5c6f0, 0x2d5c74e),
    (0x2d5c7c0, 0x2d5d498), (0x2d5d4e8, 0x2d5da68), (0x2d5dac0, 0x2d5e11e), (0x2d5e1be, 0x2d5e208),
    (0x2d5e266, 0x2d5f21e), (0x2d5f238, 0x2d5f2a4), (0x2d5f2c2, 0x2d5f3d2), (0x2d5f422, 0x2d60094),
    (0x2d60140, 0x2d63832), (0x2d6445e, 0x2d653e8), (0x2e6f2c6, 0x2e75df6), (0x2e79076, 0x2e79772),
    (0x2e79ea8, 0x2e7a396), (0x2e7bb1e, 0x2e7e91c), (0x2eaafee, 0x2eaafee), (0x2eae990, 0x2eaeb08),
    (0x2eaeb7e, 0x2eaec4c), (0x2eaec7e, 0x2eb09b6), (0x2eb0c12, 0x2eb324e), (0x2eb3312, 0x2eb3438),
    (0x2eb347e, 0x2eb3d42), (0x2eb3eca, 0x2eb421e), (0x2eb4282, 0x2eb4c38), (0x2eb4d76, 0x2eb4f5c),
    (0x2eb4fba, 0x2eb57ca), (0x2eb5930, 0x2eb5b46), (0x2eb5b86, 0x2eb6312), (0x2eb63ba, 0x2eb6880),
    (0x2eb68e4, 0x2eb6b6c), (0x2eb6bce, 0x2ebd6d2), (0x3d3f100, 0x3d3f100),
]
for ofs, t in transfers[FIGHTERS].items():
    tier = next((n for n, runs in enumerate((EFFECTS_HOT, EFFECTS_SEEN)) if any(a <= ofs <= b for a, b in runs)), 2)
    transfers[FIGHTERS][ofs] = (tier,) + t[1:]

add_long(transfers[FIGHTERS], *KO)

# the stages: the one transfer of each one's background, and the patterns that are in its pages of the graphics
text = (REPO / "data" / "bg000_tbl.c").read_text(encoding="latin1")
text = text[text.index("const BG_GFX bg_gfx_tbl"):]
background = [[int(n, 0) for n in m] for m in re.findall(r"\{ (\w+), (\w+), (\w+), 1 \}", text[:text.index("\n};")])]
text = (REPO / "data" / "bg_data.c").read_text(encoding="latin1")
index = re.findall(r"\{ (\d+), \d+, \d+ \}", text[text.index("const s16 bg_index_tbl["):])
stage_pages = []
for n, runs_text in re.findall(r"\[SCENE_STAGE \+ (\d+)\] = \{ \(const u16\[\]\)\{([^}]*)\}", (REPO / "dreamcast" / "game" / "scenes.h").read_text()):
    v = [int(p) for p in runs_text.split(",") if p.strip()]
    stage_pages.append({p for a, b in zip(v[0:-1:2], v[1:-1:2]) for p in range(a, a + b)})
    prep, size, src = background[int(index[int(n)])]
    transfers.append({})
    add_long(transfers[-1], src, prep, size)
# the title and the menus: the long transfers in their pages (where the dictionary is, tiles; the tiles are 256 bytes on)
SCREENS = [(0x3658000, 5707), (0x3df0000, 1322), (0x3e40000, 1974), (0x3da8000, 1289), (0x37c0000, 1317), (0x3e22000, 852),
           (0x3d90000, 753), (0x3d60000, 539), (0x3d04000, 2974), (0x1ff8000, 541)]
for name in "TITLE", "MENUS":
    runs_text = re.search(rf"\[SCENE_{name}\] = \{{ \(const u16\[\]\)\{{([^}}]*)\}}", (REPO / "dreamcast" / "game" / "scenes.h").read_text())[1]
    v = [int(p) for p in runs_text.split(",") if p.strip()]
    stage_pages.append({p for a, b in zip(v[0:-1:2], v[1:-1:2]) for p in range(a, a + b)})
    transfers.append({})
    for dictionary, count in SCREENS:
        if dictionary // PAGE in stage_pages[-1]:
            add_long(transfers[-1], (dictionary + 0x400100) >> 1, (dictionary + 0x400000) >> 1, count * 16 - 1)
stage_pages.append(set(range(490, 511)))       # Q with the third super art, among the patterns of the effects
transfers.append({})
assert len(stage_pages) == STAGES
for cg in range(FIGHTERS * NUMBERS, 0x10000):
    p = gfx.pattern(cg)
    for src, size, _ in p[4] if p else ():
        ofs = (src << 1) - 0x400000
        for g, pages_here in enumerate(stage_pages, FIGHTERS + 1):
            if ofs // PAGE in pages_here and ofs not in transfers[g]:
                try:
                    gfx.dec6(src, p[3], (size + 16) // 16 * 256)
                except ValueError:
                    continue
                add_long(transfers[g], src, p[3], size)

# what is left to read of each stage's pages: those that none of its transfers touches
stage_left = []
for g, pages_here in enumerate(stage_pages, FIGHTERS + 1):
    left = set(pages_here)
    for _, ofs, src, prep, count, dictionary in transfers[g].values():
        left -= set(range(ofs // PAGE, (ofs + gfx.dec6(src, prep, count * 256)[2] - 1) // PAGE + 1)) | {dictionary // PAGE}
    stage_left.append(sorted(left))
transfers = [sorted(taken.values()) for taken in transfers]

directory_count = [(sum((t[4] + 15) // 16 for t in mine) + ENTRIES - 1) // ENTRIES for mine in transfers]
directory_first = [ROM_PAGES + sum(directory_count[:g]) for g in range(GROUPS)]
blocks_first = ROM_PAGES + sum(directory_count)
blocks, directory, keys = bytearray(), bytearray(), []
runs = [[None] * TIERS for _ in range(GROUPS)]
for g, mine in enumerate(transfers):
    where = {}                      # ofs -> byte of the file
    for tier in range(TIERS):
        blocks += bytes(-len(blocks) % PAGE)
        start = len(blocks) // PAGE
        room = []                   # of the pages of this tier so far: a block goes to the first where it fits
        for t, ofs, src, prep, count, dictionary in mine:
            if t != tier:
                continue
            data, _, used = gfx.dec6(src, prep, count * 256)
            assert (count - 1) // 16 < used
            for part in range(0, count, 16):
                here = min(16, count - part)
                recs = [record(bytes(data[i * 256:(i + 1) * 256])) for i in range(part, part + here)]
                head = 8 + 2 * (here + 1)
                offs, at = [], head
                for r in recs:
                    offs.append(at)
                    at += len(r)
                block = struct.pack("<II", dictionary, count) + struct.pack(f"<{here + 1}H", *offs, at) + b"".join(recs)
                block += bytes(-len(block) % 4)
                n = next((n for n, free in enumerate(room) if free >= len(block)), len(room))
                if n == len(room):
                    room.append(PAGE)
                    blocks += bytes(PAGE)
                at = (start + n + 1) * PAGE - room[n]
                room[n] -= len(block)
                assert ofs + part // 16 not in where
                where[ofs + part // 16] = blocks_first * PAGE + at
                blocks[at:at + len(block)] = block
        end = (len(blocks) + PAGE - 1) // PAGE
        runs[g][tier] = [(blocks_first + start, end - start)] if end > start else []
    mine_keys = sorted(where)
    keys.append(mine_keys)
    section = b"".join(struct.pack("<II", k, where[k]) for k in mine_keys)
    directory += section + b"\xff" * (directory_count[g] * PAGE - len(section))
    runs[g][0].append((directory_first[g], directory_count[g]))     # it comes with what is used most
blocks += bytes(-len(blocks) % PAGE)
for g, left in enumerate(stage_left, FIGHTERS + 1):
    runs[g][0] += [(p, 1) for p in left]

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
     "/* for each fighter, for the effects of every match, and for each stage: the first page of its directory, how many, and where their first keys are */",
     f"static const u16 packed_directory[{GROUPS}][3] = {{",
     "    " + " ".join(f"{{ {directory_first[g]}, {directory_count[g]}, {sum(directory_count[:g])} }}," for g in range(GROUPS)), "};",
     "/* where its transfers are in the graphics, and the pages of its blocks that are used in matches; of a stage, how many more they are */",
     f"static const u32 packed_range[{GROUPS}][2] = {{", "    " + " ".join(f"{{ {k[0]:#x}, {k[-1]:#x} }}," for k in keys), "};",
     f"static const u16 packed_size[{GROUPS}] = {{", "    " + " ".join(
         f"{max(0, sum(b for r in runs[g][:1 if g == FIGHTERS else 2] for a, b in r) - (len(stage_pages[g - FIGHTERS - 1]) if g > FIGHTERS else 0))}," for g in range(GROUPS)), "};",
     f"static const u16* const fighter_packed[{GROUPS}][WORTHS - 1] = {{"]
for g in range(GROUPS):
    h.append("    { " + ", ".join("(const u16[]){ " + "".join(f"{a}, {b}, " for a, b in r) + "0 }" for r in runs[g]) + " },")
h += ["};", "#endif", ""]
(out / "packed.h").write_text("\n".join(h))
size = [sum(b for r in runs[g] for a, b in r) * PAGE / 1048576 for g in range(FIGHTERS)]
print(f"effects of every match: {sum(b for r in runs[FIGHTERS] for a, b in r)} pages", file=sys.stderr)
print(f"{sum(map(len, keys))} transfers, {pages} pages ({len(data) / 1048576:.0f} MB); MB per fighter {min(size):.1f} to {max(size):.1f}", file=sys.stderr)
