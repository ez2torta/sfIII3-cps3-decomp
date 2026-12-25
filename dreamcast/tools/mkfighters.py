#!/usr/bin/env python3
"""mkfighters.py <sfiii3.zip> <trace>... > ../game/fighters.h : the graphics pages of each fighter by use, for video.c

What a fighter can show comes from its animation scripts, and how often from traces of matches, as for mkscenes.py
(`PAIR=a,b PGLOG=1 game-le ... -g gfx.bin -Q`). Three lists for each: the pages that a third of its matches use, those
that some match used, and the rest. Only page numbers come out.
"""
import collections, re, sys
from cps3gfx import Gfx, REPO, script_patterns

NAMES = "gill alex ryu yun dudley necro hugo ibuki elena oro yang ken sean urien gouki chun makoto q no12 remy".split()
GROUP, PAGE = 0x600, 15
gfx = Gfx(sys.argv[1])
shown = set()
for f in (REPO / "data").glob("*_char.c"):
    if f.name != "gouki2_char.c":           # Shin Gouki
        shown |= set(script_patterns(f.name[:-7]))


def pages(cg):
    p = gfx.pattern(cg)
    if not p:
        return
    prep = (p[3] << 1) - 0x400000
    yield from range(prep >> PAGE, (prep + 255 >> PAGE) + 1)
    for src, size, _ in p[4]:
        try:
            _, ofs, used = gfx.dec6(src, p[3], (size + 1) * 16)
        except ValueError:
            continue
        yield from range(ofs >> PAGE, (ofs + used - 1 >> PAGE) + 1)


can = [{q for cg in range(g * GROUP, (g + 1) * GROUP) if cg in shown for q in pages(cg)} for g in range(20)]
runs, used = collections.Counter(), [collections.Counter() for _ in range(20)]
line = re.compile(r"PG U \d+ (\d+) G1\.2\.[1-9].* char (\d+) (\d+)")
for name in sys.argv[2:]:
    seen = collections.defaultdict(set)
    for l in open(name, errors="replace"):
        m = line.match(l)
        if m:
            for c in {int(m[2]), int(m[3])} - {15}:
                seen[c - (c > 15)].add(int(m[1]))
    for g, s in seen.items():
        runs[g] += 1
        used[g].update(s)
# shown by the program and not by a script (parts of an entrance): among the fighter's own, in half of the matches
for g in range(20):
    can[g] |= {q for q in range(min(can[g]), max(can[g])) if used[g][q] * 2 >= runs[g] > 0}

print("/* made by ../tools/mkfighters.py: first, count, ..., 0 */")
print("static const u16* const fighter_pages[20][WORTHS - 1] = {")
for g, name in enumerate(NAMES):
    tiers = [[], [], []]
    for q in sorted(can[g]):
        tiers[0 if used[g][q] * 3 >= runs[g] > 0 else 1 if used[g][q] else 2].append(q)
    out = []
    for t in tiers:
        r = []
        for q in t:
            if r and q == sum(r[-1]):
                r[-1][1] += 1
            else:
                r.append([q, 1])
        out.append("(const u16[]){ " + "".join(f"{a}, {b}, " for a, b in r) + "0 }")
    print(f"    /* {name} */ {{ {', '.join(out)} }},")
    print(f"{name}: {runs[g]} matches, {len(can[g])} pages: {', '.join(str(len(t)) for t in tiers)}", file=sys.stderr)
print("};")
