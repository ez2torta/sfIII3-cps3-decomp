#!/usr/bin/env python3
"""Compare the port's logic with the arcade's, tick by tick.

    mamecmp.py pack <pipe from mamecmp.lua> <out>      memories to check sums, the format of game-be -c
    mamecmp.py late <packed file>                      the ticks that the arcade did not finish in time, for game-be -l
    mamecmp.py cmp <game-be -c file> <packed file>

"""
import struct, sys, zlib

PLW = 2352
SND = 0x200
REC = 28 + 16 + PLW + SND
MEM = (0x80000, 0x40000, 0x10000)

if sys.argv[1] == "pack":
    size = 16 + 16 + PLW + SND + sum(MEM)
    with open(sys.argv[2], "rb") as f, open(sys.argv[3], "wb") as out:
        while len(r := f.read(size)) == size:
            n, t, passes, task = struct.unpack_from(">4I", r)
            p, crc = 32 + PLW + SND, []
            for m in MEM:
                crc.append(zlib.crc32(r[p:p + m]))
                p += m
            out.write(struct.pack(">7I", n, t, *crc, passes, task) + r[16:32 + PLW + SND])
    sys.exit()


def load(name):
    d, r = open(name, "rb").read(), {}
    for p in range(0, len(d) - REC + 1, REC):
        h = struct.unpack_from(">7I", d, p)
        r[h[1]] = h[0], h[2:5] + h[5:7], struct.unpack_from(">4h", d, p + 28), struct.unpack_from(">4h", d, p + 36), d[p + 44:p + 44 + PLW], d[p + 44 + PLW:p + REC]
    return r


if sys.argv[1] == "late":
    b = load(sys.argv[2])
    print(*(f"{t - 2}:{(b[t][1][4] - 0x200D794) // 64}" for t in sorted(b) if b[t][1][3] == 0 and t > 2))
    sys.exit()

a, raw = load(sys.argv[2]), load(sys.argv[3])
# the two sides are sampled at different points of a tick: take the distance at which the phases of the game agree most
shift = min(range(-3, 4), key=lambda s: sum(a[t][2] != raw[t + s][2] for t in a if t + s in raw))
b = {t - shift: r for t, r in raw.items()}
# the sound registers are written in the interrupt that ends a tick: the arcade shows them in the next record
b = {t: r[:5] + (b[t + 1][5],) for t, r in b.items() if t + 1 in b}
print("the arcade's records are taken", shift, "ticks away")
both = sorted(a.keys() & b.keys())
print(len(a), "ticks of the port,", len(b), "of the arcade,", len(both), "in both, up to", both[-1])
# words that hold an address in the arcade (work RAM, ROM, ...) are other addresses in the port
ptr = set()
for t in both:
    for o in range(0, PLW, 4):
        if (b[t][4][o] == 6 or b[t][4][o] in (2, 4, 5) and b[t][4][o + 1] < 0x80) and a[t][4][o] >= 0x10 and o not in ptr:
            ptr.add(o)
print(len(ptr), "of", PLW // 4, "words of the fighters are addresses, not compared")
keep = [o for o in range(0, PLW, 4) if o not in ptr]
for name, f in (("phase of the game", lambda r: r[2]), ("random counters", lambda r: r[3]), ("fighters", lambda r: [r[4][o:o + 4] for o in keep]),
                ("sound registers", lambda r: r[5]), ("sprite RAM", lambda r: r[1][0]), ("colour RAM", lambda r: r[1][1]), ("text RAM", lambda r: r[1][2])):
    bad = [t for t in both if f(a[t]) != f(b[t])]
    print(f"{name}: {len(bad)} ticks differ", bad[:6] if bad else "")
    if bad and name == "sound registers":
        print("   voice/halfword port arcade", [(f"{i // 16}/{i % 16}", a[bad[0]][5][i * 2:i * 2 + 2].hex(), b[bad[0]][5][i * 2:i * 2 + 2].hex()) for i in range(256) if a[bad[0]][5][i * 2:i * 2 + 2] != b[bad[0]][5][i * 2:i * 2 + 2]][:6])
    if bad and name in ("phase of the game", "random counters"):
        print("   port", f(a[bad[0]]), "arcade", f(b[bad[0]]))
    if bad and name == "fighters":
        for t in bad[:3]:
            print("   tick", t, [(f"{o % (PLW // 2):x}/{o // (PLW // 2) + 1}P", a[t][4][o:o + 4].hex(), b[t][4][o:o + 4].hex()) for o in keep if a[t][4][o:o + 4] != b[t][4][o:o + 4]][:6])
lag = [(both[i], b[both[i]][0] - b[both[i - 1]][0]) for i in range(1, len(both)) if b[both[i]][0] - b[both[i - 1]][0] != both[i] - both[i - 1]]
print("ticks in which the arcade took more than a frame:", len(lag), lag[:10])
