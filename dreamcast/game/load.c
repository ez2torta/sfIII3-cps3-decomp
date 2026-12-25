/*
 * LOAD.C  reading the disc ahead of time
 *
 * The game asks for its fighters all at once, when the match begins. They are known 2 seconds or more before, so their
 * data is read in the background meanwhile, piece by piece. What has not arrived when it is needed is read there and
 * then, so this changes only how long the game waits.
 */

#include "structs.h"
#include "work.h"
#include "hw.h"
#include "load.h"

#define NOBODY 0xFF
static u8 wanted[2] = { NOBODY, NOBODY };       /* pattern group of each side */
static u8 seen[2];
static JOB job;
static s32 busy;
static s32 budget;      /* readings left: a pair too large for the memory would go round for ever */

/* My_char counts Shin Gouki apart; his patterns are Gouki's */
static u32 group_of(u32 fighter) {
    return fighter > 14 ? fighter - 1 : fighter;
}

void load_forget(u32 group) {
    s32 i;
    for (i = 0; i < 2; i++) {
        if (wanted[i] == group) {
            wanted[i] = NOBODY;
        }
    }
}

void load_wait(void) {
    if (busy) {
        lb_wait();
        busy = 0;
        job.arrived();
    }
}

void load_poll(void) {
    s32 i, any = 0;
    for (i = 0; i < 2; i++) {
        if (My_char[i] != seen[i]) {
            seen[i] = My_char[i];
            any |= My_char[i] != 0 && My_char[i] <= 20;         /* 0 is Gill, and also nobody yet */
        }
    }
    if (any) {
        budget = 150;
        /* both: a fighter that stays may have lost part of their data to a menu */
        for (i = 0; i < 2; i++) {
            wanted[i] = My_char[i] != 0 && My_char[i] <= 20 ? group_of(My_char[i]) : NOBODY;
        }
    }
    if (busy) {
        if (!lb_done()) {
            return;
        }
        load_wait();
    }
    for (i = 0; i < 2 && budget > 0; i++) {
        if (wanted[i] == NOBODY) {
            continue;
        }
        if (cg_ahead(wanted[i], &job) || video_ahead(wanted[i], &job) || sound_ahead(wanted[i], &job)) {
            busy = 1;
            budget--;
            lb_start(&job);
            return;
        }
    }
}
