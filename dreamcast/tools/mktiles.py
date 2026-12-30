#!/usr/bin/env python3
"""mktiles.py <sfiii3.zip> <dir> [sfiii2.zip] [sfiii.zip] : gfx.bin, packed.h, extra.h, extra_samples.h, extra_sets.txt and gfxsums.bin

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
import array, bisect, re, struct, sys, zipfile
import extratune
from pathlib import Path

sys.path.append(str(Path(__file__).resolve().parents[2] / "tools"))
import cps3rom

from cps3gfx import Gfx, REPO, twiddle_order

PAGE, ROM_PAGES, ENTRIES, FIGHTERS, NUMBERS, TIERS, STAGES = 0x8000, 2048, 4096, 20, 0x600, 3, 27
GROUPS = FIGHTERS + 1 + STAGES      # and one for what every match uses, and one for each stage, the title, the menus, Q's third super art, the two bonus stages and what is only Gill's
# pages of the ROM with the effects of every match: hit marks, dust, the sparks and beams of the super arts
# and the words and letters of the K.O. and of the end of a round
COMMON = {1390, 1395, 1399, 1430, 1431, 1450, 1451, 1452, *range(1412, 1420), *range(1485, 1497)}
# and of one fighter, among the patterns of the effects: Makoto's lightning
OWN = {16: set(range(876, 886))}
KO = 0x209F880, 0x209F800, 0x14FF   # the rays behind the K.O. (akebono_initialize): source, dictionary, size
gfx, out = Gfx(sys.argv[1]), Path(sys.argv[2])


# the stages of 2nd Impact to bring: its number, the name in the menu, and whose stage the rest of the game takes it for (the music)
SECOND_IMPACT = ((12, "SAN FRANCISCO", "PL_KEN"), (3, "HONG KONG", "PL_YUN"), (4, "LONDRES", "PL_DUDLEY"), (11, "PALACIO ROJO", "PL_YUN"),
                 (2, "AGUAS TERMALES", "PL_RYU"), (6, "BARCO PIRATA", "PL_ELENA"))
# the tunes of its other stages, without them: by their stage's number there. train.c numbers them in this order
SECOND_TUNES = (0, 1, 5, 7, 8, 9, 10, 13, 14, 15, 16, 17)


# the stages of New Generation: its number, the name in the menu, and whose stage the rest of the game takes it for (the music).
# Not Ryu's (2), whose tiles are of 256 colours, the ship (10), which comes out with grey patches, the one of a single
# layer (14), Gill's, or the waterfall (15), where half of an elephant is in the tiles and the rest, probably, in moving
# objects that are not brought over
NEW_GENERATION = ((1, "NG NUEVA YORK", "PL_ALEX"), (3, "NG CEREZOS", "PL_IBUKI"), (4, "NG AGUAS TERMALES", "PL_RYU"),
                  (5, "NG HONG KONG", "PL_YUN"), (6, "NG SALON ROJO", "PL_YANG"), (7, "NG LLUVIA", "PL_DUDLEY"),
                  (9, "NG LABORATORIO", "PL_NECRO"), (11, "NG TEMPLO", "PL_IBUKI"),
                  (16, "NG CUEVA", "PL_ORO"))
def stage_entry(page, name, host, speeds, limits, layers, sizes, size):
    """The lines of extra.h for one stage. Its pages: the colours (by day, and at 0x2000 in the shade), the music, the map (8 cells
    of 16x16 tiles for each of its three layers, each tile its code and its attribute) and its transfer, with the dictionary in front"""
    return [f'    {{ "{name}", {host}, {{ {(page + 3) * (PAGE // 2) + 0x200000:#x}, {size:#x}, {(page + 3) * (PAGE // 2) + 0x200080:#x}, 1 }},',
            "      { " + ", ".join(f"{{ {speeds[2 * k]:#x}, {speeds[2 * k + 1]:#x} }}" for k in range(3)) + " },",
            "      { " + ", ".join("{ " + ", ".join(map(str, v)) + " }" for v in limits) + " },",
            f"      {{ {{ {page * PAGE + 0x400000:#x}, 0x4000, {sizes:#x} }}, {{ {page * PAGE + 0x402000:#x}, 0x14000, {sizes:#x} }} }}, {page}, {layers} }},"]


def full(data):
    return data + bytes(-len(data) % PAGE)


def stage_limits(limits):
    # some have their four sides around 0, the others around the middle of the map, as the camera here
    return [[v + 512 for v in row[:4]] + list(row[4:]) if row[0] < 0 else list(row) for row in limits]


def new_generation(path, page):
    """As second_impact, without music. Its program is all encrypted, and its tables are read through the mask"""
    stages, data = [], b""
    cps3rom.KEY1, cps3rom.KEY2 = 0xB5FE053E, 0xFC03925A
    with zipfile.ZipFile(path) as z:
        chips = [z.read(f"sfiii-simm1.{i}") for i in range(4)]
        word = lambda a: bytes(c[a >> 2] for c in chips)
        word = lambda a, raw=word: (int.from_bytes(raw(a), "big") ^ cps3rom.mask(0x6000000 + a)).to_bytes(4, "big")
        read = lambda form, at: struct.unpack_from(form, b"".join(map(word, range(at & ~3, at + struct.calcsize(form), 4))), at & 3)
        pairs = {}

        def graphics(at, n):
            r = bytearray()
            for a in range(at, at + n):
                chip = a >> 22 << 1 | a & 1
                if chip not in pairs:
                    pairs[chip] = z.read(f"sfiii-simm{3 + chip // 8}.{chip % 8}")
                r.append(pairs[chip][(a & 0x3FFFFF) >> 1])
            return bytes(r)

        assert read(">4I", 0x40BEEC + 16) == (0x1212160, 0x727F, 0x12121E0, 1), "not the sfiii.zip this was written for"
        for n, name, host in NEW_GENERATION:
            prep, size, src, kind = read(">4I", 0x40BEEC + 16 * n)
            assert src == prep + 0x80 and kind == 1
            colours = []
            for number, to in ((52 + n, 0x2000), (69 + n, 0x12000)):
                at, dst, bytes_ = read(">3I", 0x42D74C + 12 * number)
                assert dst == to
                colours.append(graphics(at - 0x400000, bytes_))
            assert len(colours[0]) == len(colours[1]) <= 0x2000
            tiles = graphics(prep * 2 - 0x400000, 0x100 + (size + 1) * 16)
            whole, gfx.rom = gfx.rom, tiles         # only to unpack it
            pixels, _, used = gfx.dec6(0x200080, 0x200000, (size + 1) * 16)
            gfx.rom = whole
            tiles = tiles[:0x100 + used]
            blank = next(t for t in range(len(pixels) // 256) if not any(pixels[t * 256:(t + 1) * 256]))
            counts = read(">4H", 0x40C184 + 8 * n)
            cell_map = read(">I", 0x40C25C + 4 * n)[0] - 0x6000000
            cells = []
            for layer in range(3):
                canvas = [struct.pack(">2H", 2 * blank, 0)] * (64 * 32)
                for k in range(counts[layer]):
                    # where it goes, as in the game's map: 4 bytes a tile, 64 of them a row. Layers of 6 cells start half a cell in
                    dst, cell = read(">2I", read(">I", 0x441924 + 16 * n + 4 * layer)[0] - 0x6000000 + 8 * k)
                    at = (dst - 0x2000) // 4
                    for t in range(256):
                        canvas[at + t // 16 * 64 + t % 16] = word(cell_map + cell * 1024 + 4 * t)
                cells += [b"".join(b"".join(canvas[y * 64 + x:y * 64 + x + 16]) for y in range(top, top + 16))
                          for top in (0, 16) for x in (0, 16, 32, 48)]
            speeds = read(">6i", 0x40BB9C + 32 * n)
            limits = stage_limits([read(">6h", 0x40CED0 + 48 * n + 12 * k) for k in range(3)])
            tiles = full(tiles)
            line = stage_entry(page, name, host, speeds, limits, 3 if counts[2] else 2, bytes_, size)
            block = full(colours[0] + bytes(0x2000 - len(colours[0])) + colours[1]) + bytes(PAGE) + full(b"".join(cells)) + tiles
            stages.append((page, len(block) // PAGE, size, line, False))
            data += block
            page += len(block) // PAGE
    return data, stages


def second_impact(path, page):
    """Each stage as more pages after the ROM. The first has its colours (by day, and at 0x2000 in the shade), at 0x4000 the map
    (16 cells of 16x16 tiles, the first layer's 8 and the second's, each tile its code and 5 bits for which attribute) and at 0x6000
    the attributes; the second, its music (extratune.py); then comes its transfer, with the dictionary in front. After all of them
    come the samples of the music. Returns the bytes, and for each stage the first page, how
    many, the size of the transfer and its lines of extra.h; and for the music, the rows of the samples and those of each stage"""
    stages, data, first_page, sets = [], b"", page, []
    with zipfile.ZipFile(path) as z:
        chips = [z.read(f"sfiii2-simm1.{i}") for i in range(4)]
        read = lambda form, at: struct.unpack(form, bytes(chips[a & 3][a >> 2] for a in range(at, at + struct.calcsize(form))))
        image = bytearray(4 * len(chips[0]))
        for i in range(4):
            image[i::4] = chips[i]
        tunes = extratune.Tunes(bytes(image))
        pairs = {}

        def graphics(at, n):
            r = bytearray()
            for a in range(at, at + n):
                chip = a >> 22 << 1 | a & 1
                if chip not in pairs:
                    pairs[chip] = z.read(f"sfiii2-simm{3 + chip // 8}.{chip % 8}")
                r.append(pairs[chip][(a & 0x3FFFFF) >> 1])
            return bytes(r)

        assert read(">4I", 0x162428 + 16 * 12) == (0x1218000, 0x66AF, 0x1218080, 1), "not the sfiii2.zip this was written for"
        for n, name, host in SECOND_IMPACT:
            prep, size, src, _ = read(">4I", 0x162428 + 16 * n)
            assert src == prep + 0x80
            colours = []
            for table, to in ((0x163334, 0x2000), (0x163310, 0x12000)):
                at, dst, bytes_ = read(">3I", 0x170C84 + 12 * (read(">H", table + 2 * n)[0] - 52))
                assert dst == to
                colours.append(graphics(at - 0x400000, bytes_))
            assert len(colours[0]) == len(colours[1]) <= 0x2000
            tiles = graphics(prep * 2 - 0x400000, 0x100 + (size + 1) * 16)
            whole, gfx.rom = gfx.rom, tiles         # only to see how long it is
            tiles = tiles[:0x100 + gfx.dec6(0x200080, 0x200000, (size + 1) * 16)[2]]
            gfx.rom = whole
            speeds = [*read(">4i", 0x162118 + 32 * n), 0, 0]
            limits = stage_limits([read(">6h", 0x162B78 + 48 * n + 12 * k) for k in (0, 1)] + [(0,) * 6])
            cells = read(">8192H", read(">I", 0x162680 + 4 * n)[0] - 0x6000000 + 1024)      # the first cell is blank
            tiles = full(tiles)
            line = stage_entry(page, name, host, speeds, limits, 2, bytes_, size)
            block, used = tunes.stage(n)
            sets.append(used)
            block = full(colours[0] + bytes(0x2000 - len(colours[0])) + colours[1]) + full(block) + full(struct.pack(">8192H", *cells)) + tiles
            stages.append((page, len(block) // PAGE, size, line, True))
            data += block
            page += len(block) // PAGE
        tune_page = page                            # a page each
        for n in SECOND_TUNES:
            block, used = tunes.stage(n)
            sets.append(used)
            data += block + bytes(PAGE - len(block))
            page += 1
        rows = []
        for n, here in tunes.number.items():            # in the order of here
            start, loop, end, pitch = tunes.row(n)
            assert end - start <= 65535 and start <= loop <= end
            move = first_page * PAGE + len(data) - (start & ~1)
            data += graphics(start & ~1, (end + 2 & ~1) - (start & ~1))         # the sound chip reads the two bytes of each 16 bits the other way round
            data += bytes(-len(data) % 4)
            rows.append(f"    [{here}] = {{ {start + move:#x}, {loop + move:#x}, {end + move:#x}, {pitch} }},")
        data += bytes(-len(data) % PAGE)
    return data, stages, rows, sets, tune_page


extra, extras, rows, sets, tune_page = b"", [], [], [], 0
roms = {Path(p).name: p for p in sys.argv[3:]}
if "sfiii2.zip" in roms:
    extra, extras, rows, sets, tune_page = second_impact(roms["sfiii2.zip"], ROM_PAGES)
if "sfiii.zip" in roms:             # after those, which have music
    more, stages = new_generation(roms["sfiii.zip"], ROM_PAGES + len(extra) // PAGE)
    extra, extras = extra + more, extras + stages
if extra:
    gfx.rom += extra
    ROM_PAGES += len(extra) // PAGE
    STAGES += len(extras)
    GROUPS += len(extras)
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


# What the matches used comes first. An effect of one fighter (or of two or three) is packed with that fighter's own graphics: of
# the 33 pages that every match had ready, 8 are of everybody. The five largest fighters do not fit in pairs, so what no match
# used of them is read ahead only if there is room.
usage = {}
for line in (REPO / "dreamcast" / "tools" / "usage.txt").read_text().splitlines():
    if line[0] != "#":
        name, runs_text = line.split(":")
        usage[name] = [(int(a, 16), int(a, 16) + int(b, 16)) for a, b in (r.split("+") for r in runs_text.split())]


def is_used(name, ofs):
    runs = usage[name]
    n = bisect.bisect_right(runs, (ofs, 1 << 32)) - 1
    return n >= 0 and runs[n][0] <= ofs <= runs[n][1]


for g in range(FIGHTERS):
    if f"fighter {g}" in usage:
        for ofs, t in transfers[g].items():
            transfers[g][ofs] = (0 if is_used(f"fighter {g}", ofs) else 1 if t[0] == 0 else 2,) + t[1:]
for ofs, t in list(transfers[FIGHTERS].items()):
    names = [n.split()[1] for n in usage if n.startswith("effects") and is_used(n, ofs)]
    transfers[FIGHTERS][ofs] = (0 if "all" in names else 1 if "some" in names else 2,) + t[1:]
    for n in names:
        if n not in ("all", "some"):
            for g in map(int, n.split(",")):
                transfers[g].setdefault(ofs, (0,) + t[1:])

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
# and those of the bonus stages
BONUS = [(0x3fa011a, 4015), (0x2cc8800, 3798), (0x3af8000, 1021), (0x3b2f000, 1082), (0x2bcc000, 479), (0x3b17000, 816), (0x2c6a000, 2790)]


def add_screen(name, long):
    runs_text = re.search(rf"\[SCENE_{name}\] = \{{ \(const u16\[\]\)\{{([^}}]*)\}}", (REPO / "dreamcast" / "game" / "scenes.h").read_text())[1]
    v = [int(p) for p in runs_text.split(",") if p.strip()]
    stage_pages.append({p for a, b in zip(v[0:-1:2], v[1:-1:2]) for p in range(a, a + b)})
    transfers.append({})
    for dictionary, count in long:
        if dictionary // PAGE in stage_pages[-1]:
            add_long(transfers[-1], (dictionary + 0x400100) >> 1, (dictionary + 0x400000) >> 1, count * 16 - 1)


add_screen("TITLE", SCREENS)
add_screen("MENUS", SCREENS)
stage_pages.append(set(range(490, 511)))       # Q with the third super art, among the patterns of the effects
transfers.append({})
add_screen("CAR", BONUS)
add_screen("SEAN", BONUS)
stage_pages.append({*range(652, 682), *range(764, 768)})     # Gill's, among the patterns of the effects: how he comes, and how he goes
transfers.append({})
for page, pages_, size, _, _ in extras:
    stage_pages.append(set(range(page, page + pages_)))
    transfers.append({})
    add_long(transfers[-1], ((page + 3) * PAGE + 0x400100) >> 1, ((page + 3) * PAGE + 0x400000) >> 1, size)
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
tuned = sum(e[4] for e in extras)
h = ["/* made by ../tools/mktiles.py: the stages of 2nd Impact and of New Generation, if their ROMs were there */", f"#define EXTRA_STAGES {len(extras)}"]
h += [f"#define EXTRA_TUNED {tuned}           /* the first ones, with music */", f"#define EXTRA_TUNES {len(sets) - tuned}", f"#define EXTRA_TUNE_PAGE {tune_page}"]
h += ["#define EXTRA_PAGES " + " ".join(f"{{ (const u16[]){{ {p}, {n}, 0 }}, (const u16[]){{ {extratune.CODE + i if music else 0}, 0 }} }}," for i, (p, n, _, _, music) in enumerate(extras))]
h += ["#ifdef EXTRA_DATA", "static const EXTRA extras[] = {"] + [l for e in extras for l in e[3]] + ["};", "#endif"]
(out / "extra.h").write_text("\n".join(h) + "\n")
(out / "extra_samples.h").write_text("\n".join(rows) + "\n")
(out / "extra_sets.txt").write_text("".join(" ".join(map(str, s)) + "\n" for s in sets))
size = [sum(b for r in runs[g] for a, b in r) * PAGE / 1048576 for g in range(FIGHTERS)]
print(f"effects of every match: {sum(b for r in runs[FIGHTERS] for a, b in r)} pages", file=sys.stderr)
print(f"{sum(map(len, keys))} transfers, {pages} pages ({len(data) / 1048576:.0f} MB); MB per fighter {min(size):.1f} to {max(size):.1f}", file=sys.stderr)
