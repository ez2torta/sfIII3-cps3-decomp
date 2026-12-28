/*
 * MENU.H  the settings of the console, chosen on a screen before the game starts (menu.c)
 */
#ifndef MENU_H
#define MENU_H

/* what a button does: one bit for each of the game's six, LP MP HP LK MK HK */
#define BUTTONS 6       /* X Y L A B R */

typedef struct {
    u8 arcade_hz, interlace, size, scanlines;
    u8 all_lines;                       /* a VGA cable: draw the 480 lines, not 240 that the chip sends twice */
    u8 smooth;                          /* draw 1280 across and average, not 640 */
    u8 whole_tiles, old_packing;        /* to compare: backgrounds tile by tile, fighters unpacked as before */
    s8 move_x, move_y;                  /* of the picture: in 1/1280 of the width pairs, and in lines */
    u8 volume, stick;
    u8 map[2][BUTTONS];                 /* an index of action_bits, for each player */
    s8 game[HW_SETTINGS];               /* kernel.c's: -1 as the arcade has it */
} SETUP;

extern SETUP setup;
extern s32 menu_tour;           /* tour_begin's mode */
extern u8 menu_train;            /* the training mode, not the arcade's game */
extern const u8 action_bits[];

void menu_defaults(void);
void menu_run(void);            /* returns with the video mode that was chosen */
void video_mode(s32 arcade_hz); /* dc.c */

#endif
