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

void load_poll(void);                   /* often: guess what comes next, and keep the disc busy */
s32 load_gate(void);                    /* once a frame: if a scene begins, wait for all of it. 1: it did wait */
void load_wait(void);                   /* before any other reading: finish the one going on */

/* the next thing that a fighter lacks; 0: nothing, or no room for it now */
s32 char_ahead(u32 group, s32 gate, JOB* job);  /* gate: a scene begins, and those of the one before may go */
s32 cg_ahead(u32 group, JOB* job);
s32 video_ahead(u32 group, u32 worth, JOB* job);
s32 sound_ahead(u32 group, JOB* job);
/* the same for a scene: pages (first, count, ..., 0) and sound codes (..., 0) */
void video_pass(void);                  /* before going through them all, the most wanted first */
s32 video_pages_ahead(const u16* runs, JOB* job);
void sound_keep(const u16* codes);              /* these are in use now: what is read ahead does not take their place */
s32 sound_codes_ahead(const u16* codes, JOB* job);
void video_plan(void);                  /* a new plan; then what it has, to know what to keep when not all fits */
void video_plan_pages(const u16* runs, u32 worth);
void video_plan_fighter(u32 group);
void video_plan_stage(u32 stage, const u16* raw);       /* after the fighters; raw: its pages of the graphics as they were */
s32 video_stage_ahead(u32 stage, const u16* raw, JOB* job);
s32 video_missing(JOB* job);            /* the graphics that the screen is waiting for */
s32 sound_missing(JOB* job);            /* the sound effects that the game has asked for already */

/* ---- the back end: one reading at a time */
void lb_start(const JOB* job);
s32 lb_done(void);
void lb_wait(void);
void plat_loading(u32 readings);        /* the game waits, and has waited for this many readings */

#endif
