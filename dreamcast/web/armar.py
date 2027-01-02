"""armar.py: the Python side of the page (runs in Pyodide, or on a PC for probar.mjs).

identify() takes whatever zips the user gave, finds each chip that is needed by its CRC (the names of the zips and of the
files inside do not matter), and writes the sets the tools expect. build() runs the same tools as the Makefile does.
"""
import hashlib, runpy, sys, zipfile, zlib
from pathlib import Path


def identify(manifest, given, roms):
    """manifest: {set: [[name, crc], ...]}; given: paths of the user's zips. -> {set: names missing}"""
    have = {}
    for path in given:
        try:
            with zipfile.ZipFile(path) as z:
                for i in z.infolist():
                    have.setdefault(i.CRC, (path, i.filename))
        except zipfile.BadZipFile:
            pass
    Path(roms).mkdir(parents=True, exist_ok=True)
    missing = {}
    for name, members in manifest.items():
        lost = [m for m, crc in members if crc not in have]
        missing[name] = lost
        if lost:
            continue
        with zipfile.ZipFile(Path(roms) / f"{name}.zip", "w", zipfile.ZIP_STORED) as out:
            for member, crc in members:
                path, inside = have[crc]
                with zipfile.ZipFile(path) as z:
                    out.writestr(member, z.read(inside))
    return missing


def tool(root, name, *args):
    sys.argv = [name, *map(str, args)]
    for module in ("cps3rom", "cps3gfx", "sndset", "extratune"):       # each tool on its own, as make runs them: some
        sys.modules.pop(module, None)                                   # leave the keys of another game set in them
    for p in (f"{root}/tools", f"{root}/dreamcast/tools"):
        if p not in sys.path:
            sys.path.insert(0, p)
    runpy.run_path(f"{root}/dreamcast/tools/{name}", run_name="__main__")


def build(root, roms, out, extras, say):
    """extras: which of sfiii2, sfiii to use. Makes gfx.bin, cg-le.bin, cgchar-le.bin, snd-le.bin in out."""
    Path(out).mkdir(parents=True, exist_ok=True)
    say("patrones de los personajes")
    tool(root, "mkcg.py", f"{roms}/sfiii3.zip", f"{out}/cg-le.bin", f"{out}/cgchar-le.bin", "le")
    say("gráficos (lo más largo)")
    tool(root, "mktiles.py", f"{roms}/sfiii3.zip", out, *[f"{roms}/{e}.zip" for e in extras])
    say("sonido")
    tool(root, "mksnd.py", f"{roms}/sfiii3nr1.zip", f"{out}/snd-le.bin", "le", f"{out}/extra_sets.txt")


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()
