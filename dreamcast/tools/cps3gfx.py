"""CPS3 graphics ROM access for the Dreamcast asset tools: SIMM layout, pattern directory, palettes, decoding.

Addresses: a character DMA source is a word address and a colour source a byte address; both count from
0x400000, where SIMM 3 starts. dec6 is the 6 bit decompressor in cps3dec.c (built on first use).
"""
import ctypes, re, struct, subprocess, sys, tempfile, zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import cps3rom

GFX_BASE = 0x400000
CG_BASE = 0x06800000


class Gfx:
    def __init__(self, romset):
        with zipfile.ZipFile(romset) as z:
            self.simm2 = bytes(cps3rom.read_simm(z, 2, CG_BASE))
            rom = bytearray()
            for simm in range(3, 7):
                for chip in range(0, 8, 2):
                    pair = bytearray(0x400000)
                    pair[0::2] = z.read(f"sfiii3-simm{simm}.{chip}")
                    pair[1::2] = z.read(f"sfiii3-simm{simm}.{chip + 1}")
                    rom += pair
        self.rom = bytes(rom)
        self.lib = None
        if sys.platform == "emscripten":        # in the browser (../web): there is no compiler, and dec6.js does it
            return
        so = Path(tempfile.mkdtemp()) / "cps3dec.so"
        subprocess.run(["gcc", "-O2", "-shared", "-fPIC", "-o", so, Path(__file__).with_name("cps3dec.c")], check=True)
        self.lib = ctypes.CDLL(str(so))
        self.lib.dec6.restype = ctypes.c_uint32

    def dec6(self, src, prep, size):
        """Unpack size bytes; returns (data, source byte offset, compressed length)."""
        ofs = (src << 1) - GFX_BASE
        if self.lib is None:
            import js
            if getattr(self, "given", None) is not self.rom:      # mktiles changes it for the other games' stages
                self.given = self.rom
                js.dec6Rom(self.rom)
            data = js.dec6Run(ofs, (prep << 1) - GFX_BASE, size).to_py()
            used = data[0]
            if not used:
                raise ValueError(f"cannot unpack {src:#x}")
            return bytes(data[1]), ofs, used
        out = ctypes.create_string_buffer(size)
        used = self.lib.dec6(self.rom, len(self.rom), ofs, (prep << 1) - GFX_BASE, out, size)
        if not used:
            raise ValueError(f"cannot unpack {src:#x}")
        return out.raw, ofs, used

    def dictionary(self, prep):
        ofs = (prep << 1) - GFX_BASE
        return self.rom[ofs:ofs + 256]

    def colors(self, src, count):
        """count colours at byte address src, as ARGB1555 with colour 0 of each 64 transparent."""
        out = []
        for i, v in enumerate(struct.unpack_from(f">{count}H", self.rom, src - GFX_BASE)):
            argb = 0x8000 | (v & 31) << 10 | (v & 0x3E0) | (v >> 10 & 31)
            out.append(argb if i & 63 else 0)
        return out

    def pattern(self, cg):
        """(origin x, origin y, tile bytes, prep, chunks, cells) of a pattern, or None."""
        x, y, adr = struct.unpack_from(">hhI", self.simm2, cg * 8)
        if not adr:
            return None
        ofs = adr - CG_BASE
        slot, size, chunks, cells, prep = struct.unpack_from(">HHHHI", self.simm2, ofs)
        ch = [struct.unpack_from(">IHH", self.simm2, ofs + 12 + i * 8) for i in range(chunks)]
        ofs += 12 + chunks * 8
        ce = [struct.unpack_from(">HHhH", self.simm2, ofs + i * 8) for i in range(cells)]
        return x, y, (size + 1) * 128, prep, ch, ce, adr


def source_table(name, start):
    """Text of the C table whose definition starts with start, in data/name."""
    text = (REPO / "data" / name).read_text(encoding="latin1")
    text = text[text.index(start):]
    text = text[text.index("= {") + 3:]
    return text[:text.index("\n};")]


def script_patterns(fighter):
    """The pattern numbers a fighter's animation scripts show, in order."""
    text = (REPO / "data" / f"{fighter}_char.c").read_text(encoding="latin1")
    seen = {}
    for m in re.finditer(r"\bL[246]\(([^()]*)\)", text):
        try:
            seen[int(m[1].split(",")[7], 0) & 0xFFFF] = 1
        except ValueError:
            pass
    return list(seen)


def twiddle_order(bits):
    """Linear index of each texel of a (1 << bits) square in PowerVR order (y is the low bit)."""
    out = []
    for i in range(1 << 2 * bits):
        x = y = 0
        for b in range(bits):
            y |= (i >> 2 * b & 1) << b
            x |= (i >> 2 * b + 1 & 1) << b
        out.append(y << bits | x)
    return out
