# The game on the Dreamcast

The arcade's own code (`src/`, `data/`), compiled for the SH-4. Nothing in `src/`, `data/` or `include/` is changed:
`prep.py` writes edited copies to `build/dreamcast/gen-*`, and stops if an edit no longer matches.

| File | What it is |
|---|---|
| `prep.py` | byte order (big-endian to little-endian) and the places where the program depends on the SH-2, its compiler or the BIOS |
| `kernel.c`, `hw.h` | task switch, interrupts, block allocators, EEPROM and the memory map, in C |
| `dc.c` | the Dreamcast: KallistiOS, controls, text layer |
| `host.c` | the same game on a PC without a screen, to check it |
| `menu.c` | the settings screen before the game |
| `train.c` | the training mode |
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
    make HOST=le prep && make -j8 HOST=le           # PC, little-endian; be: big-endian; san: reports overruns, unaligned

`../build.sh` does both in Docker (see [`../README.md`](../README.md)).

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
puts the whole background in the shade at once, over 300 tiles: the dots are the same, so an atlas that the picture shows nothing of
in its own colours goes over to the others, and back when the flash ends (`later_end`, `strips_turn`, `slot_turn`). Copies in the shade made ahead took
7 to 12 of the 56 atlases, and stages that take turns with several pictures were unpacked again for lack of them; strips now also
stay longer than single tiles (`STRIPS_STAY`). In seven heavy matches on the PC, pictures with 300 tiles or more to unpack went from 32 to 20.
The quads give the reference renderer's picture dot for dot in the scenes compared (`-q`).

A picture is gone through once. The pass that unpacks what is missing also notes each quad down (`QUAD` in `video.c`),
and that list is what gets drawn: first the tiles with no hole in them, in the PowerVR's opaque list, then the rest in
the punch through one (drawing 1280 across, all go in the latter: video memory is short). Tiles with nothing in them, 16% of Ibuki's stage, are left out. Leaving out those that others
cover whole was tried: 2 to 5% of them, which did not pay for finding them.

`PICSUM=1 game-le ... -g gfx.bin -q` prints a number for each picture, to see that a change here leaves all as they were.

`LOAD=1 game-le ... -g gfx.bin -Q` prints for each picture its quads and what they would take of the PowerVR's vertex buffer
and tables of tiles. On the console, a red screen "GPU STUCK" means that one of the two overflowed.

## Display and controls

| Cable | Mode |
|---|---|
| VGA | 480p, each line of the game twice: 240 are drawn and the chip doubles them, or 480 with scanlines, SIZE_FULL or the menu's option |
| RGB, S-Video, composite | 240p, line for line; 480i when B is held while the game starts |

Before the game, `menu.c` shows the settings: rate, TV signal, size, scanlines, position, sound, the arcade's game options
and the buttons, in sections (`items` in `menu.c`: each `TITLE` begins one). All start as the arcade has them, except the rate: 59.94 Hz, the console's standard signal. The arcade's
59.60 Hz (480i: 59.71) takes a few more lines, which not every screen or converter takes; it is shown first and kept only
if A is pressed. The settings can be saved on a memory card; Y held at the start leaves them unread. Builds with `SCRIPT`,
`FORCE` or `VIDEO` go straight to the game. The arcade shows 384x224 as 4:3. Lines keep a whole scale.
The picture is 600x448 (600x224 in 240p); it can also be 640 wide, or fill all the screen with uneven lines.
The menu draws 640 pixels across unless told to draw 1280: on the console, `../tools/pvrbench.c` (about 1000 tiles) took
13 ms a picture at 640 and 24 ms at 1280. 16 bit textures in place of VQ gained 1 ms or less, and the opaque list 1 to 2.

"Peleas solas: lo nuevo" (or `TOUR=4`) is a test of what is not a match, in `train.c` (`show_frame`): the stages of 2nd Impact and New Generation,
the red parry drill, save and load, and a tied round for the judges, round and round, about five minutes each time.

`tour.c` plays by itself (menu: "Peleas solas"; `TOUR=1` to 3 at build time, or in the environment of the PC bench with
`FROM=n`): the six heaviest pairs, a pair for each fighter, or all 171, each on both sides, with super arts and a K.O. at the
end. Match n is always the same match. The meter (`PERF=1`) shows its name and puts its number in the byte of the wait.

The switches are read after the blank and the picture of what they do is made in the same frame (`plat_controls_late`), two
frames earlier than in the arcade's order, which the PC bench keeps unless `LATEPAD=1`: the game goes through the same
states. LAG in the meter is how many blanks later the picture is shown, told by the PowerVR's own interrupt. Once one is late, KOS
keeps all at 2 from then on, and it is left so: at 2 a picture that takes 20 ms is not noticed, and at 1 one or two in each
second would be seen late. Discs 27 to 30 left pictures out to come back to 1; it did not last, and each was a step. A switch is in the first list of sprites made after it is read.

A pad keeps its player (`player_pad` in `dc.c`): if one goes, the other does not become player 1, and a pad in a port that is nobody's
goes to the first player without one. `pads_gone` opens the menu of `train.c` in a fight (`PADGONE=frame` on the bench). Opposite directions at once
are none.

The settings file is `SF36`; one of `SF35` is read too, as the first part of it. `train.c`'s options are in it by their number, so new
ones go last in the list; the survival's record is written by itself when the end of one is on the screen (`plat_keep`).

Unless the menu says otherwise, X, Y and L are the punches, A, B and R the kicks. On an arcade stick, Z is L and C is R. Both triggers and Start, then let go: a coin. Meanwhile, left and
right change the size of the picture, and up and down switch the scanlines (480p and 480i). `VIDEO=n` presets them, for tests.

## Training

`train.c` (menu: "Modo", ENTRENAMIENTO; `TRAIN=1` at build time; `TRAIN="1:2 5:3"`, option:value, in the environment of the PC
bench). Controller 1 picks both fighters; Start in a fight opens its menu. `prep.py` adds three calls to the game: before and after
`hit_check_main_process`, and before life is taken away. With the mode off they do nothing.

- **Boxes**: what the game tests, copied just before it does. The picture is one frame behind, so those of the frame before are drawn.
  Some do not fit the drawing (the landing of a jumping attack keeps standing boxes): that is the game's own data.
- **Meter**: startup counts the first active frame; frames stopped by a hit are not counted. Advantage is who can act first.
- **Dummy**: guard and parry are put in the command work for the hit test only. Five recordings of 900 frames of controller 1;
  "ESPACIO DE GRABACION" AL AZAR draws one of those that have something for each round, and records into the first empty one.
- **Counter** ("CONTRAATAQUE", "CUANDO CONTRAATACA"): after a knockdown or a throw, a guard or a hit, the dummy does one of its own
  specials (shown by its command, read from `pl_CMD`), its super art, a jump, a throw, a low jab or a recording. A special is
  kept entered in its command work while the stun lasts and a button goes down or up every picture, so it starts on the first
  free picture (PC bench: Ken after a sweep, a guard and a hit). A recording starts one picture later. Throws and normals
  take only a press, not a release, and may be a picture late.
- **Parry help** ("AYUDA DE PARRY"): the four parry windows of pad 1 as they run (forward, down, air, against a jump) and, for
  each blow that arrives, parried and how long before, early, late or no tap.
- **Charge meter** ("MEDIDOR DE CARGA"): the game's own counters for the down and back charges. **Distance** ("DISTANCIA"):
  between the two fighters' positions, in pixels of the arcade.
- "MAREO" SE SACUDE: while it is stunned the dummy gives a new lever direction and three new buttons every picture.
- **Survival** ("Modo": SURVIVAL; `TRAIN_SURVIVAL`): the special event underneath (`train_on` 2) with `surv.on`, one round against the
  CPU. `event_over` keeps the count and picks the next foe, `train_controls` chooses both fighters again after the first fight, and
  the life left plus 48 of 160 is given at the start of the next. A drawn round gives the whole life back. On the PC bench:
  `TRAIN=x SURVIVAL=1`.
- **Special event** ("Modo": EVENTO ESPECIAL; `train_on` 2 in `train.c`): the game's own fights between two pads, or against the CPU, with
  the stage, the music (all the fights', both bonus stages' and 2nd Impact's) and the rounds that one chooses. Start opens its menu
  over the player select and in a fight. After the winner scene (`event_over`, called by Game03 and Game04) it asks, fights again, or
  goes to the player select. In the fights the arcade's own event mode is on, so nobody is asked to continue. "EXTRAS DE 2ND IMPACT"
  takes those stages and tunes out of the lists. On the bench: `EVENT=1 TRAIN="20:1 22:1"`, options as numbered in `train.c`.
- "EJERCICIO: PARRY ROJO" judges pad 1's taps against each blow that arrives while it is in guard stun: a red parry, how many
  pictures early or late, or that the lever went back (which takes the parry away). The window is the one the game gave. A KEN
  rival left "PARADO" comes close and does his strong rising punch by himself; with others, record the attack.
- "EJERCICIO: MOMENTO 37": pad 1 is KEN and CHUN-LI does her second super art by pad presses, after a wait drawn each time, from
  no farther than `M37_REACH`. A parry is counted when a blow arrives and KEN is in a parry state; any hit or guard fails the
  try. Complete: `M37_WHOLE` (15) without one. The other dummy options do not apply; both gauges are kept full. The life is not
  left at a pixel, as in the match it is named after: a guarded blow would end the round. At the select the cursors, fighters
  and super arts are given (`m37_give`), and other fighters in a fight are sent there.
- "EJERCICIO: HIT CONFIRM": a try begins when a blow of pad 1 arrives. The dummy guards it or not as drawn after the try before;
  after a hit it guards what comes once it has recovered, so a late super art is blocked. The super art is seen in `sa->ok`
  turning -1. A try ends when the super art arrives, or with both free for 12 pictures; one done within 90 pictures of that is
  still counted as late. Any fighter and super art; the gauges are kept full.
- "ANTIAEREO", "CASTIGO", "ESCAPAR AGARRES" (`drill_watch`, `drill_hands`): the dummy acts after a wait drawn each time. A jump
  in is a win if it takes a blow before it lands without having hit; a punish is a blow that arrives after its move could hit
  and before it is itself again (one that arrives earlier is said apart); a throw is escaped if pad 1 is let go with its life
  whole.
- "GUARDAR SITUACION" / "CARGAR SITUACION" (training): the two places, the camera, life, super art and stun; not what the fighters
  are doing, for which the whole memory of the game would be needed. Loading holds them there, and the camera in its place, for a moment; the
  loaded life is the one refilled until "VIDA" is changed, and a recording begins again. Forgotten at the player select.
- Late in a round Necro, Hugo, Makoto and Chun-Li show pages that are in none of their animations (`late_pages` in `load.c`); with two
  large fighters they had been pushed out by then. PC bench, 58 matches decided by time over with a winner: no waiting picture.
  A tied round with two large fighters can still wait, the memory is full. These lists, and the judges', count from the first
  page of the fighter (`video_packed_first`): the numbers of the pages made ready change each time `mktiles.py` packs something
  more, and numbers written down had come to name other fighters' pages. The people who run past in stage 9 (`passers`) are
  read before the first round.
- The judges of a tied round (`judges_gate` in `load.c`): the word "JUDGEMENT" and their cards are read with the fight, the
  rest while the screen is black before they come on, which stays black until it is in. What is read ahead after that
  leaves theirs in place.
- "PAUSA EN PELEA" NO: a press of Start does nothing in a fight, the menu opens when it is held for 2 seconds. "ESCENARIO" AL AZAR
  (event only) draws one at each player select, never the one before; rematches keep it.
- "VOLVER AL MENU INICIAL" starts the console again. On a TV in 240p the first menu uses the training mode's letters.
- **Stages of 2nd Impact** ("ESCENARIO AL ELEGIR", left of the first): San Francisco, Hong Kong, London and the red palace, only if
  `rom/sfiii2.zip` was there when `gfx.bin` was made. The list is `SECOND_IMPACT` in `mktiles.py`, which adds after the ROM's pages
  the colours, map and graphics of each, and writes `extra.h`. They are background 18 of the game's tables, which no stage uses, with
  the original's speeds and camera limits; the rest of the game takes them for a stage of its own. Nothing in
  them moves by itself yet, so what an object covered may show (the cut table of Hong Kong). A stage may have 32 attributes in its map.
- Six of them: San Francisco, Hong Kong, London, the red palace, the hot springs and the pirate ship (`SECOND_IMPACT` in
  `mktiles.py`; only stages of two layers). The hot springs keep their camera limits around 0, not 512: 512 is added. A track of
  their tune chooses no bank and takes the one left by the tune before, always 0 there: `extra_sequence` sets it.
- **Stages of New Generation**, only with `rom/sfiii.zip`: nine, listed in `NEW_GENERATION` of `mktiles.py`, after those of 2nd
  Impact. Its program is all encrypted (`tools/cps3rom.py` has the mask; its keys are others) and its tables have the shape of
  2nd Impact's. Most have three layers, the far one behind (`extra_layers`); layers of 6 cells start half a cell in. They have no
  music of their own: the fighter's stage they stand for gives it. Left out: Ryu's (256 colours), the ship (grey patches), the
  one of a single layer, Gill's and the waterfall (half an elephant, the rest is objects). Without their objects, some edges show black.
- **Their music** is 2nd Impact's, played by the third game's own driver, which has the same tables of volume and pitch and reads the same
  sequences. `../tools/extratune.py` makes a block of each tune (its instruments and its sequence), in the second page of the
  stage; `train.c` copies it to memory and gives it when the game asks for the stage's music. The samples come after the stages in
  `gfx.bin`, with numbers from 733 on. A tune needs 362 to 509 KB of sound RAM, against 265 at most here, so more pairs use the store;
  five pairs with Urien in London and the palace are up to 42 KB over even so, and a few of their voices may start late.
- The tunes of its other stages come too (`SECOND_TUNES`), a page each at `EXTRA_TUNE_PAGE`, without names: "2I TEMA n" in the
  menu, in that order.
- Main RAM is nearly full: the DIAG build stops at the start when the program grows by some 25 KB. That is why the maps are on the disc.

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

Music and effects have a volume each: a voice is the music's while the driver has no effect in it, looked at when a note starts.
A on "MUSICA" over the player select plays the tune (`listen` in `train.c`); its samples stay where they are until the menu closes
(`train_tune`).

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
read by 32 KB pages, the fighters' between the selection and the match. 191 graphics pages fit in main RAM and 64 to 90 more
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

`../build.sh probar` runs all the checks of the PC bench (`../tools/probar.py`: short round, or `probar todo`), except those against MAME.

`HOST=be` keeps the arcade's byte order and needs no byte-order edits, so it is the reference. Every frame, both PC
builds print the game state and check sums of sprite RAM, text RAM, video registers and DMA requests; the
first line that differs is a bug. The Dreamcast prints the same line.

The reference is this source compiled by GCC, not the arcade board: the next section compares it with MAME. Colour RAM
is not checked yet (the colour DMA is not done). Some arguments the program leaves out are guesses, marked "Not settled" in `prep.py`.

### What only a console shows

The SH-4 stops at a 2 or 4 byte access to an odd address, which Flycast allows: the first disc that ran on a console froze
at the first coin, clearing `judge_item`. `prep.py` gives each variable the alignment that its address on the board has.
`HOST=san` reports unaligned accesses on the PC, and `make cdi ALIGNCHECK=1` (after removing `obj-dc`) on the Dreamcast,
with a smaller graphics cache to fit. A fault shows a red screen with the frame and the addresses, which `sh-elf-addr2line`
reads with the disc's ELF; Flycast shows it only with its framebuffer emulation on.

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
were run too. It runs on a real console; the state of what has been measured there is in [`../README.md`](../README.md).

## Packed tiles

`../tools/mktiles.py` writes `gfx.bin`: the graphics as they were, then the fighters' tiles unpacked one by one and kept
in 2, 4 or 6 bits a dot, without their empty 4x4 squares, with a directory for each fighter. A square with one, two or up to four
colours is kept with those alone, in 0, 1 or 2 bits a dot: a fighter takes 1.6 to 3.2 MB instead of 2.0 to 4.3. The game takes a tile from
there instead of unpacking it from the start of its transfer (on the console, 11.7 µs a tile instead of 25, measured
before the empty squares were left out). The picture is the same: `PACKED=all PICSUM=1` on the PC gives the numbers of the
build without them. `PACKED=n` sets the pages a match may keep (0: none). A diagnostic build reads every packed tile back
from video memory (`TEX .. NEW n BAD n`).

## Strips

A layer that scrolls line by line (Ibuki's stage) comes in bands of one to three lines, and tile by tile they were well
over a thousand quads. `video.c` puts each run of 16 tiles of a map row side by side in an atlas, and draws a band of it as
one quad. The picture is the same (`PICSUM=1` with and without `WHOLE=1`). The menu can turn them off, and the packed
tiles too, to compare on the console.

The lists of a picture (quads, shadow cuts, tiles under shadows) were too small for a super over that stage: the scene
was walked twice, and tiles past the end were not shaded.

## The flash of a super art

It darkens the whole screen, which the arcade does as one large shadow. Every tile was drawn in its colours and again in
the shade: up to 4784 quads. Now a tile or a strip that is in the shade as a whole is drawn once, with the shade's palettes
(`whole_draw`), and if it was so in the frame before, its own colours are not even looked for (`Q_LATER`), which leaves
atlases free. The picture is the same: 45500 pictures of ten scenes give the same `PICSUM`, and `-q` finds no dot that is
not the reference's in three of them. The most quads in those supers are 2552. On the console the worst second of a super went from 15 pictures to 32, and the PowerVR
never took more than 15 ms.

A strip is shaded as one (`strip_draw`), and is never left in its own colours under tiles in the shade: on the console some
lines of it showed through as light bricks. Depths grow by a proportion now (`depth` in `dc.c`), for the parts that do go over a strip.

The hit marks, dust, sparks and beams that every match uses are ready in part too, as one more "fighter" in `mktiles.py`
(`COMMON`), and so is the lightning of Makoto's super.

## Stages made ready

The background of a stage is one transfer of 780 to 4665 tiles (`bg_gfx_tbl`), unpacked sixteen at a time as it came into view.
`mktiles.py` now has a group for each of the 21 stages too, with that transfer and the patterns of the stage's own pages; a
transfer of more than 16 tiles has a block for each 16, found at its source + n. A stage takes 1 to 6 pages more than before, and it
is used ready if it fits with the fighters in `STAGE_BUDGET` (215 pages): the largest pairs keep the old way, for with 250 the disc was
waited for in 79 pictures of eight matches instead of 50 (disc 23: 74). `STAGEB=n` sets it on the PC. The rays of the K.O. and the
effects of Ibuki's supers are ready in part as well, and blocks fill the pages better.

In those eight matches, pictures with more than 60 tiles to unpack the slow way went from 274 to 178 (144 of them Q against Hugo, a
pair that is too large). `-q` finds no dot that is not the reference's in 2700 pictures of each stage.

In a diagnostic build, `REG .. BAD` may count a few: the chip clears the key bit of a sound that ends before it is read back.

## Steps of 5 ms, and the time a picture has

The recording of disc 24 has 134 pictures lost by the game in 190 s of fights, and about 85 shown twice, which the meter does not count
(they show when the time between pictures is compared with their frame numbers). Two causes:

- Of the 33 pages of effects that every match had ready, 8 are of everybody; the others are packed with the fighters that use them,
  and what no match used of the five largest fighters comes last (`tools/usage.txt`, from some 200 matches of tour.c).
- The two bonus stages have their graphics made ready as the stages do: the car took 50,000 to 80,000 tiles by the slow way.
- In a fight nothing waits for the graphics of what comes after it (`video_fight`).
- Gill was never read ahead, for his number is also that of nobody: 35 to 60 pictures of the last fight waited for the disc. What only
  he shows (how he comes, and how he goes) is made ready too.
- The tables of the fighters: one left in the middle of their room by an earlier match gave no place for a large one, and the
  other of the two was thrown out while the game used it. Now that is settled before the scene begins (`char_place`). A page missed once in a fight is kept.
- With 240 lines the smaller pictures leave room for up to 90 pages in video memory (`spares`), and 64 with 480 (`SPARES=64` in the bench).
  Q's third super art is a group of its own, made ready only when it is chosen. The pads are asked 1.5 ms before the blank.
- 64 of the 255 pages of graphics are in video memory, and one was brought back whole (32 KB, 5.2 ms) to use a tile of some 200 bytes
  of it: preparing took 5, 10 or 15 ms more, with few tiles. `page_look` reads the tile where it is; pages that are read again
  and again come back in idle time (`page_promote`), and graphics as they were and directories are the last to go there. On the PC, in
  twelve fights, pages brought back in a hurry went from 122 to 16; pictures that wait for the disc from 73 to 79.
- Preparing gave up at 11.5 ms, though the PowerVR may get a picture after the end of the frame and still have it in time
  (`plat_time_up`). Now the limit is what the PowerVR leaves of the two frames, 20.5 ms at most. Not measured yet.

Reading the pages of a fighter's next poses ahead, found in the animation script, was tried: 95 pictures waited instead of 79.

## Everything there before the fight

With the smaller fighters the largest pair (Q and Hugo) is in memory whole, and there is room for the words of the K.O. and more
effects (`COMMON`); what is hardly ever shown is read before the fight too (`load_gate`). On the PC, each fighter with each super art
against one of six others, with a K.O. (57 matches, 88350 pictures): the picture before was held for the disc in 5. In twelve matches of
the heaviest pairs, 21 of about 23400 instead of 73. How long the new squares take to unpack on the console is not measured yet.

## The rays behind the K.O.

One drawing that fills the screen, about 345 tiles, which the game shows with another palette every 11 frames, some of the
time from another part of the maps. The cache went by palette and place, and unpacked it whole each time: on the console the
worst second of a match, 42 pictures. Now the tiles stay and the quarter of the atlas gets the new colours (`slot_move`,
`strip_recolour`), and a strip is also looked for by its dots (`seg_like`). `KO=<frame>` with `SUPER=n` on the PC lets a super
finish the match from that frame on. In the six fights tried this way, pictures with more than 300 tiles to unpack went from
28 to 5; `-q` finds no dot that is not the reference's in the three compared.

When no atlas is free (seen in Ibuki's super on her stage, where tiles were left out), the picture before is held for a frame or two instead.

Reading the other pages of the K.O. (1390, 1395, 1413, 1414) before each match was tried: seven fights then waited for the
disc in 94 pictures instead of 72, for the largest pairs have no room to spare.
