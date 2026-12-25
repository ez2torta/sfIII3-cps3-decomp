/*
 * LOAD.H  reading the disc ahead of time, while the game goes on (load.c)
 */
#ifndef LOAD_H
#define LOAD_H

#include "types.h"

enum { FILE_GFX, FILE_CGCHAR };
#define JOB_PARTS 4

/* one reading: up to four pieces of 32 KB in a row, each to its place */
typedef struct {
    u32 file, page, count;
    u8* to[JOB_PARTS];
    void (*arrived)(void);
} JOB;

void load_poll(void);                   /* every frame: watch who has been chosen, and keep the disc busy */
void load_wait(void);                   /* before any other reading: finish the one going on */
void load_forget(u32 group);            /* a fighter's data has just been loaded in full */

/* the next thing that a fighter lacks; 0: nothing, or no room for it now */
s32 cg_ahead(u32 group, JOB* job);
s32 video_ahead(u32 group, JOB* job);
s32 sound_ahead(u32 group, JOB* job);

/* ---- the back end: one reading at a time */
void lb_start(const JOB* job);
s32 lb_done(void);
void lb_wait(void);

#endif
