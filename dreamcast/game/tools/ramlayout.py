# gdb -batch -x ramlayout.py <elf> : every scalar in .data and .bss as "name address size kind", to ramlayout.<elf name>
import gdb, os
elf = gdb.objfiles()[0].filename
base, end = (int(gdb.parse_and_eval(f"(unsigned long)&{n}")) for n in ("__data_start", "_end"))
out = open(os.environ["OUT"], "w")
print("BASE", base, 0, "x", file=out)
SKIP = ("stacks", "script", "ram_", "bios_as_sa", "hw_sprite", "hw_color", "hw_ss_ram", "character_ram", "cg_data")


def walk(name, t, a):
    t = t.strip_typedefs()
    c = t.code
    if c == gdb.TYPE_CODE_ARRAY:
        e = t.target()
        lo, hi = t.range()
        for i in range(hi - lo + 1):
            walk(f"{name}[{i}]", e, a + i * e.sizeof)
    elif c == gdb.TYPE_CODE_UNION:
        f = next(f for f in t.fields() if f.type.sizeof == t.sizeof)
        walk(f"{name}.{f.name}", f.type, a)
    elif c == gdb.TYPE_CODE_STRUCT:
        for f in t.fields():
            if not f.bitsize:
                walk(f"{name}.{f.name}", f.type, a + f.bitpos // 8)
    else:
        print(name, a, t.sizeof, "p" if c in (gdb.TYPE_CODE_PTR, gdb.TYPE_CODE_FUNC) else "i", file=out)


seen = set()
for line in gdb.execute("info variables -q", to_string=True).split("\n"):
    if line.startswith("File "):
        src = line[5:-1]
    if "gen-" not in locals().get("src", "") and "kernel.c" not in locals().get("src", ""):
        continue
    if not line[:1].isdigit():
        continue
    import re
    m = re.search(r"([A-Za-z_]\w*)(?:\[[^\]]*\])*(?:\)\([^;]*\))?;$", line)
    if not m or m[1] in seen or m[1].startswith(SKIP):
        continue
    seen.add(m[1])
    try:
        v = gdb.parse_and_eval(f"'{os.path.basename(src)}'::{m[1]}")
        a = int(v.address)
    except Exception:
        continue
    if base <= a < end:
        walk(m[1], v.type, a)
