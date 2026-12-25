# The game on the Dreamcast

The arcade's own code (`src/`, `data/`), compiled for the SH-4. Nothing in `src/`, `data/` or `include/` is changed:
`prep.py` writes edited copies to `build/dreamcast/gen-*`, and stops if an edit no longer matches.

| File | What it is |
|---|---|
| `prep.py` | byte order (big-endian to little-endian) and the places where the program depends on the SH-2, its compiler or the BIOS |
| `kernel.c`, `hw.h` | task switch, interrupts, block allocators, EEPROM and the memory map, in C |
| `dc.c` | the Dreamcast: KallistiOS, controls, text layer |
| `host.c` | the same game on a PC without a screen, to check it |
| `cg_data.S`, `../tools/mkcg.py` | the pattern table, made from your own `sfiii3.zip`: the common part stays in memory, the fighters go to `CGCHAR.BIN` on the disc |
| `tools/` | `mkin.py` random matches, `ramlayout.py` and `ramdiff.py` compare all variables of two builds |

## Build

    make HOST=dc prep && make -j8 HOST=dc cdi       # in the KallistiOS image
    make HOST=le prep && make -j8 HOST=le           # PC, little-endian; be: big-endian; san: reports overruns

`CHECK=n` prints a line of check sums every n frames on the serial port, `SCRIPT=file` plays an input script.
The results contain ROM data: do not distribute them.

## Memory

Program, tables and work RAM take 11.1 MB of the 16; 5.6 MB are free for graphics. A fighter's patterns (6 to 17 pages
of 32 KB) are read when the game first asks for one, normally between the selection and the match; `cg_at` in
`kernel.c` does it, inside one frame of the game, so its logic does not notice. `CG_FRAMES` holds the two largest fighters.
If a scene ever shows more than fit at once, the program stops with a message.

## How it is checked

`HOST=be` keeps the arcade's byte order and needs no byte-order edits, so it is the reference. Every frame, both PC
builds print the game state and check sums of sprite RAM, text RAM, video registers and DMA requests; the
first line that differs is a bug. The Dreamcast prints the same line.

The reference is this source compiled by GCC, not the arcade board: a comparison with MAME is still to be done. Colour RAM
is not checked yet (the colour DMA is not done). Some arguments the program leaves out are guesses, marked "Not settled" in `prep.py`.

## State

It boots and plays; only the text layer is drawn, in grey. No sprites, backgrounds or sound yet.
