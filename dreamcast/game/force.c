/*
 * force.c  Short cuts to the bonus stages and the endings, for the tests (host.c's -f, FORCE= on the Dreamcast)
 *
 * Player 1 wins every fight at the first hit, as if it was fight number force_fight (2 and 5: a bonus stage follows; 10: the
 * ending, of the fighter force_ending; -2: the fights in their order, the whole of the arcade's game). No buttons during the ending. ../tools/mamecmp.lua does the same to the arcade.
 */
#include "structs.h"
#include "work.h"
#include "hw.h"

s32 force_fight = -1, force_ending;
s32 force_hands_off;
s32 force_stage = -1;          /* the matches are there */
s32 force_pair[2];             /* and between these, if not 0 */
s32 force_super;               /* 1 to 3: player 1 has this super art, always ready, and nobody loses health */
u32 force_ko;                  /* but from this frame on player 2 has next to none, if not 0: to see a K.O. by a super art */

void force_frame(void) {
    if (force_stage >= 0 && G_No0 == G0_GAME && (G_No1 == G1_SELECT || G_No1 == G1_NEXT_CPU)) {
        bg_w.stage = Battle_Country = force_stage;    /* the player select puts Battle_Country in bg_w.stage */
    }
    if (force_pair[0] && G_No0 == G0_GAME && (G_No1 == G1_SELECT || G_No1 == G1_NEXT_CPU)) {
        My_char[0] = force_pair[0];
        My_char[1] = force_pair[1];
    }
    if (force_super && G_No0 == G0_GAME) {
        Super_Arts[0] = force_super - 1;
        if (G_No1 == G1_FIGHT && Allow_a_battle_f) {
            if (super_arts[0].store == 0 && super_arts[0].gauge.s.h < super_arts[0].gauge_len - 1) {
                super_arts[0].gauge.s.h = super_arts[0].gauge_len - 1;
            }
            plw[0].wu.vital_new = 160;
            if (!force_ko || hw_frame < force_ko) {
                plw[1].wu.vital_new = 160;
            } else if (plw[1].wu.vital_new > 1) {
                plw[1].wu.vital_new = 1;
            }
        }
    }
    if (force_fight == -1) {
        return;
    }
    if (G_No0 == 1 && G_No1 == G1_FIGHT && Allow_a_battle_f) {
        if (force_fight >= 0 && My_char[1] != 0) {      /* after fight 8 comes Gill, and the end */
            VS_Index[0] = force_fight;
        }
        if (plw[1].wu.vital_new > 1) {
            plw[1].wu.vital_new = 1;
        }
        if (plw[0].wu.vital_new >= 0) {
            plw[0].wu.vital_new = 160;
        }
    }
    if (force_fight >= 0 && G_No0 == 1 && G_No1 == G1_ENDING && G_No2 < 2) {
        End_PL = force_ending;
    }
    force_hands_off = G_No0 == 1 && G_No1 == G1_ENDING;
}
