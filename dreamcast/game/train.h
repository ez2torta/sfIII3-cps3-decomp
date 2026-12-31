/*
 * TRAIN.H  the training mode (train.c)
 */
#ifndef TRAIN_H
#define TRAIN_H

extern s32 train_stage;                 /* the match is in a stage of 2nd Impact: which, + 1 */
extern s32 train_on;                    /* the mode chosen in the menu: 0 the arcade's, or one of these */
#define TRAIN_EVENT 2                   /* fights with the stage and the music that one likes */
#define TRAIN_SURVIVAL 3                /* one fight after another against the CPU: it is the event underneath */
#define TRAIN_KEPT 48                    /* room for the options on the memory card */
void train_kept(const s8* from);        /* the options as they were kept: before train_begin */
extern s32 train_best;                  /* survival */
extern u16 train_tune[2];               /* load.c: these samples are in use */
extern u32 pads_gone;                   /* 1, 2: the pad of this player was there and is not now */
s32 plat_keep(const s8* options, u32 best);     /* dc.c: to the memory card; the game stands still. 0: it could not */
s32 train_music(u16* codes, u16* page);
void plat_home(void);                   /* dc.c: start the console again, which goes to the first menu */
void train_begin(s32 mode);
void train_controls(u16* io);           /* the switches as read: takes the pads for its menu and gives player 2 its own */
void train_option(s32 n, s32 value);     /* for the tests: as numbered in train.c */
s32 train_paused(void);                 /* its menu is open: the game stands still */
void train_draw(u32 zoom_x, u32 zoom_y);        /* over the picture, just before vb_end */

/* what the game calls, by prep.py */
void train_hits(s32 after);             /* before and after the hits of a frame are looked for */

void show_frame(u16* io);               /* "lo nuevo": writes the switches that train_controls reads next */
const char* show_name(void);            /* the part of it that is on */

/* the letters: 8x8 dots of 0 (see through), 1 (the colour) or 2 (black). 1 to 9: the directions, as on a number pad */
#define TRAIN_GLYPHS 96
void train_glyph(u32 c, u8* dots);

/* back end (dc.c, vbench.c), in pixels of the arcade's 384x224, without zoom; what comes later goes on top */
void vb_fill(s32 l, s32 t, s32 r, s32 b, u32 rgb);
void vb_glyph(u32 c, s32 x, s32 y, u32 rgb);

#endif
