#!/usr/bin/env python3
"""mkgfx.py <sfiii3.zip> <gfx.bin> : the graphics SIMMs (3 to 6) in one file, as the video chip addresses them"""
import sys, zipfile

with zipfile.ZipFile(sys.argv[1]) as z, open(sys.argv[2], "wb") as out:
    for simm in range(3, 7):
        for chip in range(0, 8, 2):
            pair = bytearray(0x400000)
            pair[0::2] = z.read(f"sfiii3-simm{simm}.{chip}")
            pair[1::2] = z.read(f"sfiii3-simm{simm}.{chip + 1}")
            out.write(pair)
