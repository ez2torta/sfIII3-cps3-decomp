#!/usr/bin/env python3
"""hacer.py [-k] : makes the static site of the builder in build/dreamcast/web. Needs Docker and all four ROM sets in rom/.

For each combination of the optional games it builds the disc as build.sh does, then takes out of it all that comes from
the ROMs: the graphics, the fighters' patterns and the sets of sounds. What is left is the template that the page fills
with the same things, made in the browser from the visitor's own ROMs. It also keeps the sums of the whole disc, so that
the page can tell that what it made is the same, byte for byte. -k keeps the builds (build/dreamcast/web-tmp).
"""
import gzip, hashlib, json, os, shutil, struct, subprocess, sys, tarfile, urllib.request, zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
OUT = ROOT / "build/dreamcast"
SITE, TMP = OUT / "web", OUT / "web-tmp"
IMAGE = os.environ.get("IMAGE", "kallistios/dc-kos-toolchain:15.1.0-dev-amd64")
PYODIDE = "314.0.8"
SECTOR = 2336
VARIANTS = {"base": [], "2i": ["sfiii2"], "ng": ["sfiii"], "2i-ng": ["sfiii2", "sfiii"]}
# what of the repository the page's tools read
SOURCES = ["tools/cps3rom.py", "dreamcast/game/fighters.h", "dreamcast/game/scenes.h", "data/bg000_tbl.c", "data/bg_data.c", "data/snd_seq.c",
           *[f"dreamcast/tools/{n}" for n in ("mktiles.py", "mkcg.py", "mksnd.py", "sndset.py", "extratune.py", "cps3gfx.py", "usage.txt")]]


def sha(data):
    return hashlib.sha256(data).hexdigest()


def scramble(data):         # as in disco.js
    out, seed, at, left = bytearray(), len(data) & 0xFFFF, 0, len(data)
    chunk = 0x200000
    while chunk >= 32:
        while left >= chunk:
            idx = list(range(chunk // 32))
            for i in range(len(idx) - 1, -1, -1):
                seed = (seed * 2109 + 9273) & 0x7FFF
                x = ((seed + 0xC000 & 0xFFFF) * i) >> 16
                idx[i], idx[x] = idx[x], idx[i]
                out += data[at + 32 * idx[i]:at + 32 * idx[i] + 32]
            at += chunk
            left -= chunk
        chunk >>= 1
    return bytes(out + data[at:])


def symbols(elf):
    """name -> address, of a 32 bit little endian ELF; and where it is loaded"""
    d = elf.read_bytes()
    assert d[:6] == b"\x7fELF\x01\x01"
    shoff, = struct.unpack_from("<I", d, 32)
    size, count = struct.unpack_from("<HH", d, 46)
    sections = [struct.unpack_from("<10I", d, shoff + i * size) for i in range(count)]
    found = {}
    for s in sections:
        if s[1] == 2:               # the symbol table
            names = sections[s[6]]
            for at in range(s[4], s[4] + s[5], 16):
                n, value = struct.unpack_from("<II", d, at)
                end = d.index(b"\0", names[4] + n)
                found[d[names[4] + n:end].decode("latin-1")] = value
    first = min(s[3] for s in sections if s[2] & 2 and s[5])      # the first that is loaded
    return found, first


def extent(image, data, name):
    """Where a file is in the image: it is in consecutive sectors"""
    at = image.find(data[:2048]) - 8
    while at >= 0:
        if all(image.startswith(data[k:k + 2048], at + 8 + k // 2048 * SECTOR) for k in range(0, len(data), 2048)):
            return at
        at = image.find(data[:2048], at + 9) - 8
    sys.exit(f"hacer.py: {name} is not where expected in the disc")


def blank(image, at, length):
    for s in range((length + 2047) // 2048):
        image[at + s * SECTOR + 8:at + (s + 1) * SECTOR] = bytes(SECTOR - 8)


def variants(name, games):
    """The templates of the game as it is played and of the one with the performance meter"""
    work = TMP / name
    roms = work / "rom"
    roms.mkdir(parents=True, exist_ok=True)
    for game in ["sfiii3", "sfiii3nr1", *games]:
        if not (roms / f"{game}.zip").exists():
            os.link(ROOT / "rom" / f"{game}.zip", roms / f"{game}.zip")
    made_here = {}
    for kind in ("normal", "medidor"):      # the second time only dc.c is compiled again
        made_here[name if kind == "normal" else f"{name}-medidor"] = variant(work, roms, games, kind)
    if "-k" not in sys.argv:
        shutil.rmtree(work)
    return made_here


def variant(work, roms, games, kind):
    inside = lambda p: "/repo/" + str(p.relative_to(ROOT))
    subprocess.run(["docker", "run", "--rm", "--network", "none", "-e", f"J={os.cpu_count()}", "-e", f"OUT={inside(work / 'out')}",
                    "-e", f"ROMS={inside(roms)}", "-v", f"{ROOT}:/repo", IMAGE, "sh", "/repo/dreamcast/build.sh", "inner-dc", kind], check=True)
    out = work / "out"
    program = bytearray((out / "game-dc.bin").read_bytes())
    disc = bytearray((out / f"discos/sf3-{kind}.cdi").read_bytes())
    finished = sha(disc)
    made = {k: (out / f).read_bytes() for k, f in (("gfx", "gfx.bin"), ("cg", "cg-le.bin"), ("cgchar", "cgchar-le.bin"), ("snd", "snd-le.bin"))}
    everything = (out / "cgall-dc.bin").read_bytes()
    assert everything.startswith(made["cgchar"])
    chars = everything[len(made["cgchar"]):]         # the fighters' tables of the program
    found, base = symbols(out / f"discos/sf3-{kind}.elf")
    patches = {}
    for key, symbol in (("cg", "_cg_data"), ("snd", "_sound_sets")):
        at = found[symbol] - base
        assert program[at:at + len(made[key])] == made[key], symbol
        patches[key] = at
    places = {}
    for file, data in (("1ST_READ.BIN", scramble(bytes(program))), ("CGCHAR.BIN", everything), ("GFX.BIN", made["gfx"])):
        places[file] = extent(disc, data, file), len(data)
    for file, (at, length) in places.items():
        blank(disc, at, length)
    for key, at in patches.items():
        program[at:at + len(made[key])] = bytes(len(made[key]))
    name = work.name if kind == "normal" else f"{work.name}-medidor"
    d = SITE / "plantillas" / name
    d.mkdir(parents=True, exist_ok=True)
    for file, data in (("disco.gz", disc), ("programa.gz", program), ("chars.gz", chars)):
        (d / file).write_bytes(gzip.compress(bytes(data), 9, mtime=0))
    info = {"games": games, "meter": kind == "medidor", "disc": len(disc), "files": {f: {"at": a, "size": n} for f, (a, n) in places.items()}, "patch": patches,
            "sha": {k: sha(v) for k, v in made.items()}, "result": finished}
    return info


def pyodide():
    to = SITE / "pyodide"
    if (to / "pyodide.mjs").exists():
        return
    url = f"https://github.com/pyodide/pyodide/releases/download/{PYODIDE}/pyodide-core-{PYODIDE}.tar.bz2"
    pack = TMP / "pyodide.tar.bz2"
    TMP.mkdir(parents=True, exist_ok=True)
    urllib.request.urlretrieve(url, pack)
    with tarfile.open(pack) as t:
        t.extractall(SITE, filter="data")
    pack.unlink()


def main():
    for game in ("sfiii3", "sfiii3nr1", "sfiii2", "sfiii"):
        if not (ROOT / f"rom/{game}.zip").exists():
            sys.exit(f"Falta rom/{game}.zip: para hacer el sitio se necesitan los cuatro.")
    SITE.mkdir(parents=True, exist_ok=True)
    manifest = {"sets": {}, "variants": {}}
    for game in ("sfiii3", "sfiii3nr1", "sfiii2", "sfiii"):
        with zipfile.ZipFile(ROOT / f"rom/{game}.zip") as z:
            manifest["sets"][game] = [[i.filename, i.CRC] for i in z.infolist()]
    pyodide()
    for name, games in VARIANTS.items():
        print(f"==== plantilla {name}", flush=True)
        manifest["variants"].update(variants(name, games))
    with zipfile.ZipFile(SITE / "fuentes.zip", "w", zipfile.ZIP_DEFLATED) as z:
        for f in SOURCES:
            z.write(ROOT / f, f)
        z.write(HERE / "armar.py", "armar.py")
    for f in ("index.html", "app.js", "worker.js", "disco.js", "dec6.js"):
        shutil.copy(HERE / f, SITE / f)
    (SITE / "manifest.json").write_text(json.dumps(manifest))
    (SITE / ".nojekyll").write_text("")
    shutil.copy(ROOT / "LICENSE", SITE / "LICENSE.txt")
    if "-k" not in sys.argv:
        shutil.rmtree(TMP, ignore_errors=True)
    print(f"Listo: {SITE}  ({sum(p.stat().st_size for p in SITE.rglob('*') if p.is_file()) / 1e6:.0f} MB)")


main()
