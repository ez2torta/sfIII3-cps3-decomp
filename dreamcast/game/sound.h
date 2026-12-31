/*
 * SOUND.H  the CPS3 sound chip on the Dreamcast's (sound.c), and what plays it (dc.c, or sbench.c on the PC)
 */
#ifndef SOUND_H
#define SOUND_H

#include "types.h"

#define SOUND_RAM       0x200000
#define SOUND_STORE     0x60000         /* at most, of main RAM, for voices that do not fit there */
extern u32 sound_ram_end;
#define CHIP_RATE       (42954545.0 / 3 / 384)  /* the arcade's samples per second; the Dreamcast's are 44100 */

#define SOUND_QUIET     16              /* 6 dB less, in the AICA's steps: 16 loud voices together go past its limit */

void sound_start(void);
void sound_tick(void);                  /* after the game's sound driver: 60 times a second */
void sound_yield(s32 on);               /* what sounds may be thrown out meanwhile */
void sound_hush(void);                  /* silence until the next tick */
void sound_code(u32 code);              /* the game starts a sound: have its samples */
void sound_match(const u8* groups, u32 count, const u16* music, const u16* codes);       /* who fights next, and what else plays */
void sound_fighter(u32 group);          /* the same for a fighter and for what every match uses */

typedef struct {
    u32 loads, bytes, evictions, late, again, unknown, lost, stored, brought, copy_us, copy_bytes;     /* the last two: the most in a tick */
} SOUND_STATS;
extern s32 sound_waited;        /* the game stood still to load music: do not make up for that time */
extern SOUND_STATS sound_stats;
extern u32 sound_lower;         /* the console's volume setting, in the AICA's steps */
extern u32 sound_lower_music, sound_lower_effects;      /* besides; 255: nothing is heard */
extern s32 sound_alone;         /* the music that starts now is only to be listened to: the fighters' samples are not needed */

/* ---- the back end */
void sb_write(u32 channel, u32 reg, u32 value);         /* 64 channels, registers at 0, 4, 8... */
u32 sb_time(void);                                      /* microseconds */
s32 sb_keyed(u32 channel);                              /* its key bit, which the chip clears when it stops */
void sb_settle(void);                                   /* let the chip see what was written so far */
void sb_load(u32 ram, const u8* src, u32 bytes);        /* multiples of 4 */

#endif
