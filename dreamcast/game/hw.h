/*
 * HW.H  the CPS3 memory map as the port sees it (takes the place of include/cps3.h)
 *
 * The RAMs and register blocks the program writes are plain arrays; kernel.c acts on the registers that start
 * something (the video DMAs, the frame) and the platform (host.c, dc.c) reads the rest to draw and play.
 */

#ifndef HW_H
#define HW_H

#include "types.h"

extern u8 hw_sprite_ram[0x80000];
extern u16 hw_sprite_list[0x1000];     /* the list as the sprite DMA took it: what the frame shows */
extern u8 hw_color_ram[0x40000];
extern u8 hw_video_reg[0x100];
extern u8 hw_sound_reg[0x220];
extern u8 hw_io_reg[0x10];
extern u8 hw_ext_sw[0x210];
extern u8 hw_ss_ram[0x10000];
extern u8 hw_ss_reg[0x30];
extern u8 hw_misc[0x20];
extern u16 hw_dma_status;

#define SPRITE_RAM      ((u32)hw_sprite_ram)
#define COLOR_RAM       ((u32)hw_color_ram)
#define VIDEO_REG       ((u32)hw_video_reg)
#define SOUND_REG       ((u32)hw_sound_reg)
#define CHARACTER_RAM   (hw_character_ram())    /* the 1 MB bank that VIDEO_REG + 0x86 selects */
#define IO_REG          ((u32)hw_io_reg)
#define EXT_SW          ((u32)hw_ext_sw)
#define SS_RAM          ((u32)hw_ss_ram)
#define SS_RAM_CACHED   SS_RAM
#define SS_REG          ((u32)hw_ss_reg)
/* The text layer has two pages, the second 256 lines below: the game goes to it to hide the gauges. */
#define SS_PAGE         (hw_ss_ram + (-((*(u16*)(hw_ss_reg + 0x20) & 0xFF) | *(u16*)(hw_ss_reg + 0x22) << 8) >> 8 & 1) * 0x2000)
#define IRQ12_ACK       ((u32)hw_misc)
#define IRQ10_ACK       ((u32)hw_misc)
#define IRQ14_ACK       ((u32)hw_misc)

#define CRAM_BANK_REG   (VIDEO_REG + 0x86)
#define SIMM_BANK_REG   (VIDEO_REG + 0x88)
#define DMA_STATUS_REG  ((u32)&hw_dma_status)   /* + 0xC reads the status but writes a sprite origin; never busy here */
#define SPRITE_DMA_REG  (VIDEO_REG + 0x82)
#define SOUND_KEY_ON    (SOUND_REG + 0x200)

/* used by the hardware test pages only, which the port does not enter: SIMM, SRAM, CD and SH-2 access go nowhere */
#define WORK_RAM        ((u32)hw_misc)
#define SRAM            ((u32)hw_misc)
#define SIMM_WINDOW     ((u32)hw_misc)
#define CD_REG          ((u32)hw_misc)
#define EEP_ROM         ((u32)hw_misc)
/* settings of the arcade's test menu that the console's menu may override (kernel.c): -1 leaves them */
enum { HW_FREE_PLAY, HW_SOUND_MONO, HW_DEMO_SOUND, HW_DIFFICULTY, HW_DAMAGE, HW_TIMER, HW_ROUNDS_1P, HW_ROUNDS_2P, HW_BONUS, HW_EVENT, HW_SETTINGS };
extern signed char hw_setting[HW_SETTINGS];
void hw_settings(unsigned char* sys, unsigned char* game);     /* as the game takes them from the EEPROM */

#define EEP_ROM_WRITE   0       /* kernel.c's eeprom_read and eeprom_write take word addresses in the EEPROM */
#define EEP_ROM_READ    0
#define SH2_CCR         ((u32)hw_misc)
#define SH2_CHCR0       ((u32)hw_misc)
#define SH2_DRCR0       ((u32)hw_misc)
#define SH2_BCR1        ((u32)hw_misc)
#define SH2_WCR         ((u32)hw_misc)
#define CACHE_THRU      0

u32 hw_character_ram(void);
char* hw_strcpy(char* dst, const char* src);
void hw_set_imask(s32 level);
s32 hw_get_imask(void);

/* entry i of a table whose pointer may be 0 */
extern s32 force_fight, force_ending, force_hands_off, force_stage, force_pair[2], force_super;       /* force.c */
extern u32 force_ko;
void force_frame(void);
const void* hw_null(u32 ofs);
u32 hw_char_ptr(u32 p);
extern s32 hw_call_se_deep;             /* see Call_Se in prep.py */
/* the same for an address that is only noted, most of them never to be used: past the known words it stays as it is */
#define HW_NULL_AT(p, i) ((p) || ((i) + 1) * sizeof((p)[0]) > HW_NULL_KNOWN ? &(p)[i] : (__typeof__(&(p)[0]))hw_null((i) * sizeof((p)[0])))
#define HW_NULL_KNOWN 1008
#define HW_NULL(p, i) ((p) ? &(p)[i] : (__typeof__(&(p)[0]))hw_null((i) * sizeof((p)[0])))

/* a player's super art, or the BIOS seen as one while the pointer is 0 (read only) */
extern const u16 hw_null_sa[];
#define HW_SA(p) ((p) ? (p) : (__typeof__(p))hw_null_sa)

/* the arcade's division routines give 0 for a divisor of 0 */
#define HW_DIV(a, b) ((b) ? (a) / (b) : 0)

/* kernel.c: what the platform calls */
void hw_init(void);                 /* once, before reset_entry */
void reset_entry(void);
extern u32 hw_frame;                /* vertical blanks since the start */

/* host.c, dc.c: what kernel.c calls */
void plat_vblank_wait(void);        /* the game is idle: return at the next vertical blank */
extern int plat_controls_late;      /* 1: the switches are read after the picture is made, with plat_controls, which sets IO_REG */
void plat_controls(void);
void tour_begin(s32 mode);          /* tour.c: the game plays by itself */
void tour_frame(unsigned short* io);
void tour_name(char* s);
extern int tour_mode, tour_match, tour_arts;
void plat_frame(void);              /* the vertical blank work is done: draw, and set IO_REG for the next one */
void plat_chr_dma(u32 ctrl, u32 dst, u32 src);
extern u32 hw_key_off;                                   /* sound.c: voices whose key went off during a tick */
s32 plat_late(s32 task);                                 /* only in the test bench: a task takes more than its frame */
void plat_sound(void);                                  /* the sound driver has run */
void hw_sound_code(u32 code);                            /* it starts a sound */
void plat_fighter(u32 group);                            /* a match is about to need this fighter */
void plat_cg_read(u32 ofs, void* dst, u32 bytes);       /* from cgchar.bin */
void plat_color_dma(u32 src, u32 dst, u32 count, u32 fade);
void plat_fatal(const char* why);
void plat_warn(const char* what, u32 value);
void task_switch(u32* save, u32 to);        /* save the running stack in *save, run the one in to */
u32 task_stack_make(u8* top, void (*start)(void));

#endif
