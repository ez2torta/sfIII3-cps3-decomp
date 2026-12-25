#!/usr/bin/env python3
"""Which samples each match needs in sound RAM.

    sndset.py <sfiii3nr1.zip>

Walks every sequence track as sound_voice.c reads it (all branches, all instruments) and adds up the samples.
Who plays a sound code comes from the comment above its sequence in data/snd_seq.c.
"""
import re, struct, sys, zipfile
from cps3gfx import REPO
import cps3rom

BANKS, SAMPLES, SEQ = 0x788000, 0x78C000, 0x78F000
FIGHTERS = ["Gill", "Alex", "Ryu", "Yun", "Dudley", "Necro", "Hugo", "Ibuki", "Elena", "Oro", "Yang", "Ken", "Sean",
            "Urien", "Akuma", "Shin Akuma", "Chun-Li", "Makoto", "Q", "Twelve", "Remy"]
VOICES = ["Ibuki", "Ken", "Chun-Li", "Makoto", "Sean", "Ryu", "Remy", "Oro", "Yun", "Yang", "Elena", "Akuma", "Urien", "Q",
          "Necro", "Hugo", "Gill", "Dudley", "Alex", "Twelve"]
# requests that never happen during a fight: scenes, bonus stages, endings, menus
NOT_FIGHT = re.compile(r"\s*(scene|bonus|end_|op_|Sel_|Name_|Disp_Bonus|Loop_Demo|coin_in|Bonus_)")
ARGS = {0xC0: 0, 0xC1: 2, 0xCA: 0, 0xCB: 0, 0xE4: 2, 0xE5: 2, 0xE8: 2}
AICA_FREE = 2 * 1024 * 1024 - 128 * 1024        # the sound CPU's program, its queues and stream buffers


def track(d, start, starts, used):
    """Samples of one track. State is (position, bank, program); positions are followed down every branch."""
    todo, seen = [(start, 0, 0, True)], set()
    while todo:
        p, bank, prog, delta = todo.pop()
        while (p, bank, prog, delta) not in seen:
            seen.add((p, bank, prog, delta))
            if delta:
                while d[p] < 0x80:
                    p += 1
            delta = True
            ev = d[p]
            p += 1
            if ev < 0xC0:
                note = d[p] & 0x7F
                b = struct.unpack_from(">I", d, BANKS + bank * 4)[0]
                ok = False
                if b:
                    b -= 0x6000000
                    ofs = struct.unpack_from(">H", d, b + prog * 2)[0]
                    q = b + ofs
                    while ofs and d[q] < 0x80:
                        if note <= d[q]:
                            used.add(struct.unpack_from(">H", d, q + 4)[0] & 0x7FFF)
                            ok = True
                            break
                        q += 12
                p += 1
                while d[p] & 0x80:
                    p += 1
                p += 1
                continue
            if ev == 0xFF:
                break
            if ev == 0xC2:
                bank = d[p] & 15
            elif ev == 0xC4:
                prog = d[p] & 127
            if ev in (0xCC, 0xCD, 0xCE):
                rel = struct.unpack_from(">h", d, p)[0]
                todo.append((p + 2 + rel, bank, prog, True))
                if ev == 0xCE:
                    break
                p += 2
            elif ev == 0xCF:
                if starts.get(d[p]):
                    todo.append((starts[d[p]], bank, prog, True))
                break
            elif 0xD0 <= ev <= 0xD3:
                pass
            elif 0xD8 <= ev <= 0xDB:
                todo.append((p + 2 + struct.unpack_from(">H", d, p)[0], bank, prog, True))
                p += 2
            else:
                p += ARGS.get(ev, 1)


def sequences(d):
    """Samples of every sound code."""
    need = {}
    for c in range(struct.unpack_from(">H", d, SEQ)[0]):
        ofs = struct.unpack_from(">I", d, SEQ + 4 + c * 4)[0]
        if not ofs:
            continue
        used, s = set(), SEQ + ofs
        if d[s] < 0x80:
            tr = {i: s + t for i, t in enumerate(struct.unpack_from(">16H", d, s + 1)) if t}
            for t in tr.values():
                track(d, t, tr, used)
        need[c] = used
    return need


def users(need):
    """Who plays them: comments by code; samples by fighter, common to every match, unrequested, music, common by user."""
    text = (REPO / "data" / "snd_seq.c").read_text(encoding="latin1")
    owner = {int(m[1]): m[2] for m in re.finditer(r"^/\* (?:music|sound effect); sound code (\d+)(.*?)\*/", text, re.M | re.S)}
    voice, common, unused, music, shared = {f: set() for f in FIGHTERS}, set(), set(), {}, {}
    for c, s in need.items():
        o = owner.get(c, "")
        if c < 64:
            music[c] = (s, o)
            continue
        if "no request found" in o:
            unused |= s
            continue
        for who in o.lstrip(":; ").split(";"):
            name = re.sub(r" \(player \d\)", "", who.split(":")[0].strip())
            name = name.split(",")[0] if name.split(",")[0] in voice else name
            if name in voice:
                voice[name] |= s
            elif not NOT_FIGHT.match(who):
                common |= s
                shared.setdefault(name[:40], set()).update(s)
    # The comments miss what the program asks for through tables: the blows, and some of each fighter's voices. By code:
    # 256-319 is the blows, then 32 for each fighter, in this order; the same again 768 further on for player 2.
    for c, s in need.items():
        k = c - 768 if 1024 <= c < 1888 else c
        if 256 <= k < 320:
            common |= s
        elif 352 <= k < 992:
            name = VOICES[(k - 352) // 32]
            for f in ("Akuma", "Shin Akuma") if name == "Akuma" else (name,):
                voice[f] |= s
    # heard in matches, though the walk above does not find them: 86 with several stages' music, 42 in entrances
    common |= {42, 86}
    return voice, common, unused, music, shared


def main(romset):
    with zipfile.ZipFile(romset) as z:
        d = bytes(cps3rom.read_simm(z, 1, 0x06000000))
    smp = [struct.unpack_from(">IIIi", d, SAMPLES + i * 16) for i in range(768)]
    size = lambda s: sum(smp[i][2] - smp[i][0] for i in s)
    # samples that share ROM are counted once
    def merged(s):
        total, end = 0, -1
        for a, b in sorted((smp[i][0], smp[i][2]) for i in s):
            total += max(0, b - max(a, end))
            end = max(end, b)
        return total
    need = sequences(d)
    print("sequences", len(need), "samples used", len(set().union(*need.values())),
          "all together %.2f MB" % (merged(set().union(*need.values())) / 2**20))
    voice, common, unused, music, shared = users(need)
    kb = lambda n: n / 1024
    print("common effects %.0f KB; only in unrequested codes %.0f KB" % (kb(merged(common)), kb(merged(unused - common - set().union(*voice.values())))))
    print("largest common users, KB:", ", ".join(f"{n} {kb(merged(s)):.0f}" for n, s in sorted(shared.items(), key=lambda t: -merged(t[1]))[:14]))
    print("fighter, own samples not in common, KB:", ", ".join(f"{f} {kb(merged(voice[f] - common)):.0f}" for f in FIGHTERS))
    print("music KB:", ", ".join(f"{c}:{kb(merged(s)):.0f}" for c, (s, o) in music.items()))
    stage = [c for c, (s, o) in music.items() if "stage music" in o]
    worst = []
    for i, a in enumerate(FIGHTERS):
        for b in FIGHTERS[i:]:
            for m in stage:
                worst.append((merged(common | voice[a] | voice[b] | music[m][0]), a, b, m))
    worst.sort()
    for name, w in (("smallest", worst[0]), ("median", worst[len(worst) // 2]), ("largest", worst[-1])):
        print(f"{name} match {w[1]} v {w[2]}, music {w[3]}: 8 bit {kb(w[0]):.0f} KB, ADPCM {kb(w[0]) / 2:.0f} KB of {AICA_FREE // 1024}")
    print("matches that fit as 8 bit: %.0f%%" % (100 * sum(w[0] <= AICA_FREE for w in worst) / len(worst)))
    print("longest sample", max(smp[i][2] - smp[i][0] for s in need.values() for i in s), "bytes (AICA limit 65535)")


if __name__ == "__main__":
    main(*sys.argv[1:])
