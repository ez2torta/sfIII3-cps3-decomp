#!/usr/bin/env python3
"""mksnd.py <sfiii3nr1.zip> <snd.bin> le|be <extra_sets.txt> : which samples each sound code, fighter and match needs (SOUND_SETS in sound.c)"""
import struct, sys, zipfile
import sndset, extratune

CODES = 4096
GROUPS = ["Gill", "Alex", "Ryu", "Yun", "Dudley", "Necro", "Hugo", "Ibuki", "Elena", "Oro", "Yang", "Ken", "Sean", "Urien", "Akuma",
          "Chun-Li", "Makoto", "Q", "Twelve", "Remy"]

with zipfile.ZipFile(sys.argv[1]) as z:
    d = bytes(sndset.cps3rom.read_simm(z, 1, 0x06000000))
need = sndset.sequences(d)
assert max(need) < extratune.CODE, max(need)
voice, common, _, music, _ = sndset.users(need)
for i, line in enumerate(open(sys.argv[4])):       # the music of 2nd Impact
    need[extratune.CODE + i] = set(map(int, line.split()))
lists, ofs = [], []
for s in [need.get(c, set()) for c in range(CODES)] + [voice[g] - common for g in GROUPS] + [common]:
    ofs.append(len(lists))
    lists += sorted(s)
ofs.append(len(lists))
stage = [0, 0]
for c, (_, who) in music.items():
    if "stage music" in who:
        stage[c >> 5] |= 1 << (c & 31)
e = "<" if sys.argv[3] == "le" else ">"
with open(sys.argv[2], "wb") as f:
    f.write(struct.pack(f"{e}{len(ofs)}I2I{len(lists)}H", *ofs, *stage, *lists))
print(len(need), "codes,", len(lists), "entries")
