#!/usr/bin/env python3
"""ramdiff.py <layout le> <dumps le> <layout be> <dumps be> [max]: the variables that differ between the two machines.

Layouts come from ramlayout.py, dumps are the directories game -m wrote to. Pointers are only compared as 0 / not 0.
"""
import os
import sys


def layout(f):
    base, out = 0, {}
    for l in open(f):
        n, a, s, k = l.rsplit(" ", 3)
        if n == "BASE":
            base = int(a)
        else:
            out[n] = (int(a) - base, int(s), k.strip())
    return out


la, lb = layout(sys.argv[1]), layout(sys.argv[3])
limit = int(sys.argv[5]) if len(sys.argv) > 5 else 40
fields = [(n, la[n], lb[n]) for n in la if n in lb and not n.startswith(("hw_", "frw["))]        # those are raw storage
print(len(fields), "variables;", len(set(la) ^ set(lb)), "in only one of them")
B = 64
blocks = [{}, {}]            # block number: the fields in it, for each machine
for i, (_, le, be) in enumerate(fields):
    for m, (x, s, _) in enumerate((le, be)):
        blocks[m].setdefault(x // B, []).append(i)
        if (x + s - 1) // B != x // B:
            blocks[m].setdefault((x + s - 1) // B, []).append(i)
known, differ, last = set(), {}, [b"", b""]
for name in sorted(os.listdir(sys.argv[2])):
    if not name.endswith(".ram"):
        continue
    now = [open(os.path.join(d, name), "rb").read() for d in (sys.argv[2], sys.argv[4])]
    a, b = now
    todo = set()
    for m in (0, 1):
        n, o = now[m], last[m]
        for big in range(0, len(n), 4096):
            if n[big:big + 4096] != o[big:big + 4096]:
                for x in range(big, big + 4096, B):
                    if n[x:x + B] != o[x:x + B]:
                        todo.update(blocks[m].get(x // B, ()))
    last = now
    for i in todo:
        n, (x, s, k), (y, t, _) = fields[i]
        p, q = a[x:x + s], b[y:y + t]
        if any(p) != any(q) if k == "p" else p != q[::-1]:
            differ[i] = (n, p[::-1].hex(), q.hex())
        else:
            differ.pop(i, None)
    fresh = [differ[i] for i in sorted(differ) if i not in known]
    known.update(differ)
    print(name, len(differ), "differ,", len(fresh), "new")
    for v in fresh[:limit]:
        print("   %-50s le %s be %s" % v)
