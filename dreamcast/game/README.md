# The game on the Dreamcast

The arcade's own code (`src/`, `data/`), compiled for the SH-4. Nothing in `src/`, `data/` or `include/` is changed:
`prep.py` writes edited copies to `build/dreamcast/gen-*`, and stops if an edit no longer matches.

| File | What it is |
|---|---|
| `prep.py` | byte order (big-endian to little-endian) and the places where the program depends on the SH-2, its compiler or the BIOS |
| `kernel.c`, `hw.h` | task switch, interrupts, block allocators, EEPROM and the memory map, in C |
| `dc.c` | the Dreamcast: KallistiOS, controls, text layer |
| `host.c` | the same game on a PC without a screen, to check it |
| `video.c` | the picture, as quads; the same on the PC and the console |
| `soft.c`, `vbench.c` | the reference picture, and the PC's drawing of the quads |
| `../tools/mkgfx.py` | `gfx.bin`, the graphics ROMs |
| `sound.c` | the sound chip's voices on the AICA |
| `load.c`, `scenes.h`, `fighters.h`, `../tools/mkscenes.py`, `../tools/mkfighters.py` | reading the disc ahead of time |
| `force.c` | short cuts to the bonus stages and the endings, for the tests |
| `sbench.c` | the reference sound, and a simulation of the AICA |
| `cg_data.S`, `../tools/mkcg.py` | the pattern table, made from your own `sfiii3.zip`: the common part stays in memory, the fighters go to `CGCHAR.BIN` on the disc |
| `tools/` | `mkin.py` random matches, `ramlayout.py` and `ramdiff.py` compare all variables of two builds |

## Build

    make HOST=dc prep && make -j8 HOST=dc cdi       # in the KallistiOS image
    make HOST=le prep && make -j8 HOST=le           # PC, little-endian; be: big-endian; san: reports overruns

`CHECK=n` prints a line of check sums every n frames on the serial port, `SCRIPT=file` plays an input script,
`LOG=1` prints times, disc readings and the pad.
The results contain ROM data: do not distribute them.

## Picture

`video.c` turns the arcade's sprite list, scroll layers and text into textured quads. A character DMA is only noted down;
a 16x16 tile is unpacked when a frame first shows it, into an atlas that has the tile's palette among its colours.
On the PowerVR an atlas is a VQ texture whose 2x2 blocks are one pixel each, so its code book works as 256 colours of
its own: a scene uses up to 50 palettes of 64, and the hardware has room for 16. `dc.c` draws the quads.

`soft.c` draws the same frame pixel by pixel, from the behaviour of the video chip that MAME documents, and `vbench.c`
draws the quads on the PC. `game-le <frames> -g gfx.bin -q` compares both on every frame.

Shadows are the arcade's: what is under one is drawn again, only there, with the palettes 0x8000 colours further on
(`shades_draw`). The flash of a super art
puts the whole background in the shade at once, so its tiles are unpacked in those palettes ahead, in idle time (`warm_shades`). The quads give the reference renderer's picture dot for dot in the scenes compared (`-q`).

## Display and controls

| Cable | Mode |
|---|---|
| VGA | 480p, each line of the game twice |
| RGB, S-Video, composite | 240p, line for line; 480i when B is held while the game starts |

The signal has a few lines more than the standard one, to run at the arcade's 59.60 Hz instead of 59.94 (480i: 59.71);
A held while the game starts keeps the standard. The arcade shows 384x224 as 4:3. Lines keep a whole scale; across, the PowerVR draws 1280 pixels and averages pairs.
The picture is 600x448 (600x224 in 240p); it can also be 640 wide, or fill all the screen with uneven lines.

X, Y and L are the punches, A, B and R the kicks. On an arcade stick, Z is L and C is R. Both triggers and Start, then let go: a coin. Meanwhile, left and
right change the size of the picture, and up and down switch the scanlines (480p and 480i). `VIDEO=n` presets them.

## Sound

The arcade's sound driver runs as it is, once a frame, and writes to 16 voices that play 8 bit samples. `sound.c` copies
the voices to the AICA after each tick: the same samples, not compressed, with two channels for each voice (left and
right). The ARM processor is not used. Sound RAM holds the samples of the common effects, both fighters and the music;
`../tools/mksnd.py` works out which each sound needs, and they are read from `GFX.BIN`, where the arcade has them too.
The addresses there are multiples of 32, which the copy needs, and the key bits are written last and checked: the chip clears
them by itself when a channel ends.

A match has its samples laid out in advance, without holes (`sound_match`): what every match uses, the announcer, both
fighters and the music of both rounds. For about a fifth of the pairs that is too much, by up to 310 KB (Hugo and Urien). Some of
their voices then stay in main RAM, not compressed, in pages that the graphics lend for that match (`video_lend`), and take turns
in the last 64 KB of sound RAM: 4 KB are copied before the note starts, and 4 KB more each tick while it plays.
`PAIR=a,b` and `SOUNDCUT=<KB>` try it on the PC.

`sbench.c` mixes on the PC what the arcade's chip would play, with the formulas of MAME's driver, and what the AICA's
registers would: `game-le <frames> -g gfx.bin -w <dir>` compares the loudness of every tick and writes both as WAV.

The chip reads the two bytes of each 16 bit word of the sample ROM the other way round from the video chip, whose order
`GFX.BIN` has: `sound.c` copies `p ^ 1`. The test menu's EXTERNAL sound is stereo and JAMMA is mono; the arcade leaves the
factory in JAMMA, and this port in EXTERNAL.

Known differences: the AICA rounds the pitch to 1/1024 of an octave's base and interpolates between samples; everything
is 6 dB quieter, to leave room for loud mixes; the two samples longer than 65535 are kept at half their rate.

## Loading

`load.c` guesses from the phase of the game what comes next (fighters, stage, menus, bonus stage, ending and their sounds)
and reads it in the background, with a thread that only waits for the drive. What each scene needs is in `scenes.h`,
made by `../tools/mkscenes.py` from traces of the game (`PGLOG=1 game-le ... -Q -a -w <dir>/`). What has not arrived is read
when it is needed, with the game stopped, so its logic never depends on the speed of the disc; only sound effects do not
stop it, and are heard some frames late instead. `game-le ... -q -w <dir> -a` does the same on the PC, and its `PG R` lines
of the trace are the pages that the console would wait for, about 15 ms each.

A scene does not begin until what it needs is there (`load_gate`): the opening, the selection, each match, the bonus stages
and the endings wait up to about a second, with "NOW LOADING..." on the screen if it takes more than a tenth.

## Time

The sound driver advances one step for each frame of the game, so a late frame is heard as a wrong rhythm. The game
therefore never waits for the picture: when a frame takes too long its drawing is left out and the game catches up
(`plat_vblank_wait` in `dc.c`). New graphics are unpacked before the drawing, for at most 9 ms of each frame; if that is
not enough the screen keeps the frame before (`video_draw`), and long streams are gone through ahead in idle time
(`video_idle`). The opening's sound stays within 5 ms of MAME's.

`make cdi PERF=1` builds one with a strip at the foot of the screen: pictures in the last second, the longest preparing, drawing,
GPU and game times in ms, and the pictures left out because the frame was late (L), there was no time to unpack (T) or a page was
missing (P). Under it a bar code has the same numbers for that very picture; `../tools/perfread.py <video>` reads them from a
recording, so what the disc drew can be told from what the emulator or the recorder lost. `make cdi DIAG=1` builds a disc that checks its own copies and shows the counters on the screen; `STAGE=n` (PC) and the
third number of `FORCE` choose the stage.

## Memory

The disc has the graphics ROMs (`GFX.BIN`, 64 MB, still compressed) and the fighters' patterns (`CGCHAR.BIN`). Both are
read by 32 KB pages, the fighters' between the selection and the match. 202 graphics pages fit in main RAM and 64 more
in video RAM, next to 56 atlases of unpacked tiles.
`fighters.h`, made by `../tools/mkfighters.py`, has each fighter's pages by how often matches use them: the most used are
read first and thrown out last, and those that no trace has shown are read after the fight has begun. A page that is
missing when a frame needs it is asked for, and the screen keeps the frame before until it comes: the game goes on.
Main RAM is nearly full: `GFX_FRAMES` in `video.h` is what gives way.

The scripts and hit boxes of the 21 fighters (2.6 MB) are not in the program either. `../tools/mkchar.py` takes them out of the
compiled objects into packages at the end of `CGCHAR.BIN`, and `kernel.c` keeps two, the largest pair needs 416 KB. The game
finds them only through `char_init_data`, in `CHARID.c`, where `hw_char_rom` reads what is missing. In the program their names
are addresses without memory behind, so any other use of them stops the PC build, which also fills with A5 what it throws out.
What effects, super art flashes, stages and menus use stays in memory.

## How it is checked

`HOST=be` keeps the arcade's byte order and needs no byte-order edits, so it is the reference. Every frame, both PC
builds print the game state and check sums of sprite RAM, text RAM, video registers and DMA requests; the
first line that differs is a bug. The Dreamcast prints the same line.

The reference is this source compiled by GCC, not the arcade board: the next section compares it with MAME. Colour RAM
is not checked yet (the colour DMA is not done). Some arguments the program leaves out are guesses, marked "Not settled" in `prep.py`.

### Against the arcade in MAME

`../tools/mamecmp.lua` runs in MAME with the user's ROMs, presses the buttons of the same script and records, tick by tick,
the phase of the game, the random counters, both fighters' structures and check sums of the video memories.
`game-be -c file -t 2 -l "$(mamecmp.py late arcade)" -i script` records the same, and `mamecmp.py cmp` compares them.
`-t 2` is what the arcade's boot takes (the random numbers start from that timer) and `-l` repeats the few ticks, all in
changes of screen, that the arcade does not finish in time and the port does. MAME shows the text layer one frame ahead of
the sprites; the port shows both at once.

`-f 2 0`, `-f 5 0` and `-f 10 <fighter>` (`CMP_FORCE="2 0"`... in MAME, `FORCE=2,0`... for the Dreamcast) go to the car, to
Sean's basketballs and to a fighter's ending. The game reads through null pointers there, which on the board gives the vector
table of the BIOS (`bios_start` in `kernel.c`), and takes the position of two sounds from its stack (`Call_Se` in `prep.py`).

## State

It plays whole in Flycast. All 21 endings, with the staff roll, and both bonus stages match MAME tick by tick (phases,
random numbers, fighters, sound registers) with one input script; in Flycast, both bonus stages and Ryu's and Akuma's endings
were run too. Not tried: a real console.
