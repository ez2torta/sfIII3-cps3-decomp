#!/usr/bin/env python3
"""mkscenes.py <trace>... > ../game/scenes.h : the graphics pages and the sounds of each scene, for load.c

The traces are what `PGLOG=1 game-le ... -g gfx.bin -Q -a -w dir/` writes: demo loop, matches (STAGE=n for each stage),
bonus stages and endings (-f). Only page numbers and sound codes come out.
"""
import collections, re, sys

NAMES = ["OPENING", "TITLE", "MENUS", "FIGHT", "CAR", "SEAN"] + [f"STAGE + {n}" for n in range(21)] + [f"ENDING + {n}" for n in range(21)]
MENUS = {(0, 4), (0, 6), (1, 1), (1, 3), (1, 5), (1, 6), (1, 7), (1, 10)}
# in video.c already: each fighter's, and what most matches use
FIGHTERS = set(range(256, 1392)) - {1021, 1022, 1023}
COMMON = {1376, 1394, 1397, 1398, 1399, *range(1421, 1425), 1430, 1431, *range(1433, 1437), 1485, 1486, 1959, 1960, 1961}
STAGES = range(1776, 1952)          # the backgrounds

# seen in longer traces than the ones the table was made from: the end of the car, and its music
MORE_PAGES = {"CAR": [169, *range(1437, 1441), 1445, 1446, 1505, 2007, 2029], "SEAN": [169],
              "MENUS": [1472, 1473, 1482]}      # the pictures of the winner, and of the next stage
MORE_CODES = {"CAR": [100, 143, 169, 120]}

pages, codes = collections.defaultdict(lambda: collections.defaultdict(set)), collections.defaultdict(lambda: collections.defaultdict(set))
first, runs = {}, collections.defaultdict(set)
line = re.compile(r"PG ([UC]) (\d+) (\d+) G(\d+)\.(\d+)\.(\d+) stage (\d+)\.\d+ bonus (\d+) end (\d+)")
for name in sys.argv[1:]:
    for l in open(name, errors="replace"):
        m = line.match(l)
        if not m:
            continue
        kind, (frame, n, g0, g1, g2, stage, bonus, end) = m[1], map(int, m.groups()[1:])
        g = g0, g1
        if g in MENUS:
            scene = "MENUS"
        elif g in ((0, 0), (0, 1)):
            scene = "OPENING"
        elif g in ((0, 2), (1, 0)):
            scene = "TITLE"
        elif g in ((1, 2), (0, 3), (0, 5)):
            of_stage = n < 64 if kind == "C" else n in STAGES
            if g2 == 0 or g0 == 0 and stage == 0:
                continue                    # not set up yet
            scene = f"STAGE + {stage}" if of_stage else "FIGHT"
        elif g == (1, 9) and bonus:
            scene = {21: "CAR", 22: "SEAN"}[bonus]
        elif g == (1, 8):
            scene = f"ENDING + {end}"
        else:
            continue
        runs[scene].add(name)
        (codes if kind == "C" else pages)[scene][n].add(name)
        first[kind, scene, n] = min(frame, first.get((kind, scene, n), 1 << 30))

print("/* made by ../tools/mkscenes.py: for each scene its pages (first, count, ..., 0) and sound codes (..., 0) */")
print("static const SCENE scenes[SCENES] = {")
for s in NAMES:
    # music plays only in some rounds, a fight's own things only in some matches: take what a good part of the runs have
    least = len(runs[s]) * (0.25 if s == "FIGHT" else 0.1 if s == "MENUS" else 0)
    p = sorted(n for n, r in pages[s].items() if n not in FIGHTERS and not (n in COMMON and s[:5] in ("FIGHT", "STAGE")) and len(r) >= least)
    c = sorted((n for n, r in codes[s].items() if len(r) >= least and not (s in ("CAR", "SEAN", "FIGHT") and 256 <= n < 992)
                and not (s.startswith("STAGE") and n < 10)), key=lambda n: first["C", s, n])
    if s.startswith("STAGE"):
        c = [min(c), min(c) + 1]            # the music of the odd and the even rounds
    elif s.startswith("ENDING") and 46 not in c:
        c.append(46)                        # the staff roll, when the trace ended before
    p = sorted({*p, *MORE_PAGES.get(s, [])})
    c += [n for n in MORE_CODES.get(s, []) if n not in c]
    out = []
    for n in p:
        if out and n == sum(out[-1]):
            out[-1][1] += 1
        else:
            out.append([n, 1])
    print(f"    [SCENE_{s}] = {{ (const u16[]){{ {''.join(f'{a}, {b}, ' for a, b in out)}0 }}, (const u16[]){{ {''.join(f'{n}, ' for n in c)}0 }} }},")
    print(f"{s}: {len(runs[s])} runs, {len(p)} pages, {len(c)} codes", file=sys.stderr)
print("};")
