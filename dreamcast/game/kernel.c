/*
 * KERNEL.C  the parts of the game that were SH-2 assembler or CPS3 hardware
 *
 * tasksw.src (task switch), intr.src (vertical blank and DMA interrupts), simmram.src and simmram_10.src (block
 * allocators), sh2_sub.src, fixed_addr.src, the serial EEPROM and the start of the video DMAs.
 *
 * Interrupts are taken when the game lowers the interrupt mask, not at any instruction: the vertical blank comes
 * once a whole pass of the scheduler has found nothing to run. A run is then the same on every machine.
 */

#include "structs.h"
#include "work.h"
#include "romdata.h"
#include "extern.h"
#include "fighter.h"
#include "hw.h"
#include "load.h"
#include "train.h"

/* ---- memory map */

#define ASM_STR(s) #s
#define ASM_STR2(s) ASM_STR(s)
#define ASM_NAME(n) ASM_STR2(__USER_LABEL_PREFIX__) n
#define ALIGN(n) __attribute__((aligned(n)))
u8 hw_sprite_ram[0x80000] ALIGN(4096);
u16 hw_sprite_list[0x1000] ALIGN(32) = { 0x8000 };
u8 hw_color_ram[0x40000] ALIGN(32);
u8 hw_video_reg[0x100] ALIGN(32);
u8 hw_sound_reg[0x220] ALIGN(32);
u8 hw_io_reg[0x10] ALIGN(32) = { [0 ... 15] = 0xFF };       /* a pressed switch reads 0 */
u8 hw_ext_sw[0x210] ALIGN(32) = { [0 ... 0x20F] = 0xFF };
u8 hw_ss_ram[0x10000] ALIGN(32);
u8 hw_ss_reg[0x30] ALIGN(32);
u8 hw_misc[0x20] ALIGN(32);
u16 hw_dma_status;

/* The CPU writes CHARACTER RAM in two places: the blank slot (sys_config_3.c) and the DMA request list (dma_que.c),
   both in slots 1 to 3. The rest is the video DMA's, which the platform keeps in its own form. */
static u8 character_ram[0x4000] ALIGN(32);

u32 hw_character_ram(void) {
    return (u32)character_ram;
}

#define VREG(ofs) (*(volatile u16*)(hw_video_reg + (ofs)))

/* the settings the BIOS leaves for the game: region 1 (Japan), no CD */
u8 bios_region_code = 0x01;
u8 bios_cd_flags = 0x0B;
u8 bios_area_code = 0;

/* The start of the BIOS, the SH-2 vector table, which the game reads through null table pointers (HW_NULL): the address of
 * the common handler, 0x400, but for these. */
#define V(a) 0x0000, a
#define V4 V(0x400), V(0x400), V(0x400), V(0x400)
static const u16 bios_start[HW_NULL_KNOWN / 2] = {
    V(0x0400), 0x0208, 0x0000, V(0x0400), 0x0208, 0x0000,
    V(0x0000), V(0x0400), V(0x1F84), V(0x0400), V(0x0400), V(0x1F9C), V(0x1FB4), V(0x0400),
    V4, V4, V4, V4, V4, V4, V4, V4, V4, V4, V4, V4, V4,
    V(0x0400), V(0x0400), V(0x0400), V(0x1D24), V(0x1D98), V(0x1C24), V(0x1C76), V(0x1CD2),
    V(0x0400), V(0x0400), V(0x1EE0), V(0x0400), V4, V(0x1DE6), V(0x1E20), V(0x1E78), V(0x0400),
    V4, V4, V4, V4, V4, V4, V4, V4, V4, V4, V4,
    V(0x2072), 0x0208, 0x0000, V(0x20C2), 0x0208, 0x0000,
    V4, V4, V4, V4, V4, V4, V4, V4, V4, V4, V4, V4, V4, V4, V4,
    V4, V4, V4, V4, V4, V4, V4, V4, V4, V4, V4, V4, V4, V4, V4,
};

s32 hw_call_se_deep;

const void* hw_null(u32 ofs) {
    if (ofs + 16 > sizeof(bios_start)) {
        plat_warn("null table read past the known BIOS words", ofs);
        ofs = 0;
    }
    return (const u8*)bios_start + ofs;
}

/* The same bytes laid out as a SA_WORK, in this machine's byte order: ok is 4, not -1, and store is 0x400. */
const SA_WORK bios_as_sa __asm__(ASM_NAME("hw_null_sa")) = {
    .nmsa_g_ix = 0x04, .exs2_g_ix = 0x02, .nmsa_a_ix = 0x08, .ok = 0x04, .ex = 0x02, .dtm_mul = 0x08, .gauge_len = 0x0400,
    .gauge.i = 0x1F84, .dtm = 0x0400, .store = 0x0400, .ex4th_full = 0x1F, .ex4th_exec = 0x9C, .bacckup_g_h = 0x1FB4,
};

u32 hw_frame;

/* ---- sh2_sub.src */

char* hw_strcpy(char* dst, const char* src) {
    char* d = dst;
    while ((*d++ = *src++) != 0) {
    }
    return dst;
}

void delay_cycles(s32 n) {
}

volatile u32* dma0_transfer_wait(u32 src, u32 dst, u32 count, u32 size) {
    __builtin_memcpy((void*)dst, (void*)src, count << size);
    return 0;
}

/* ---- the serial EEPROM: 64 words, blank at the start, so the game writes its default settings */

static u16 eeprom[64];

s8 eeprom_read(s16 n, volatile u16* rom, u16* buf) {
    s32 i;
    for (i = 0; i < n; i++) {
        buf[i] = eeprom[((u32)rom / 2 + i) & 63];
    }
    return 0;
}

s8 eeprom_write(n, dst, src)
s16 n;
u16* dst;
u16* src;
{
    s32 i;
    for (i = 0; i < n; i++) {
        eeprom[((u32)dst / 2 + i) & 63] = src[i];
    }
    return 0;
}

signed char hw_setting[HW_SETTINGS] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };

/* the offsets are those of SYS_SETTINGS (work.h) and of SETTINGS (structs.h) */
void hw_settings(unsigned char* sys, unsigned char* game) {
    const signed char* s = hw_setting;
    if (s[HW_FREE_PLAY] >= 0) {
        sys[1] = 18;            /* the coin mode that the test menu calls free play */
        sys[8] = 1;
    }
    if (s[HW_SOUND_MONO] >= 0) sys[4] = s[HW_SOUND_MONO];
    if (s[HW_DEMO_SOUND] >= 0) sys[5] = s[HW_DEMO_SOUND];
    if (s[HW_DIFFICULTY] >= 0) game[1] = s[HW_DIFFICULTY];
    if (s[HW_DAMAGE] >= 0) game[2] = s[HW_DAMAGE];
    if (s[HW_TIMER] >= 0) game[3] = s[HW_TIMER];
    if (s[HW_ROUNDS_1P] >= 0) game[4] = (game[4] & ~3) | s[HW_ROUNDS_1P];
    if (s[HW_ROUNDS_2P] >= 0) game[4] = (game[4] & ~0x30) | s[HW_ROUNDS_2P] << 4;
    if (s[HW_BONUS] >= 0) game[7] = s[HW_BONUS];
    if (s[HW_EVENT] >= 0) game[5] = s[HW_EVENT];
}

/* ---- simmram.src, simmram_10.src: link[] is a chain of byte offsets, owner[] is { kind, count } for each block */

#define LINK(ofs) (*(s16*)((u8*)link + (ofs)))

static void pool_init(s16* link, s16* owner, s16* used, s32 end) {
    s32 i;
    for (i = 0; i < end / 2; i++) {
        link[i] = i * 2 + 2;
        owner[i * 2] = owner[i * 2 + 1] = 0;
    }
    for (i = 0; i < 64; i++) {
        used[i] = 0;
    }
}

/* count blocks on end; page: the run starts on a multiple of it (offset 2, or 0x42 for 64) */
static s32 pool_alloc(s16* link, s16* owner, s16* used, s32 end, s32 count, s32 kind, u32 first, u32 step, u32 limit) {
    s32 at = 0;
    s32 prev;
    s32 start;
    s32 n;
    for (;;) {
        prev = at;
        start = LINK(prev);
        if (start == end) {
            return 0;
        }
        if (step) {
            if ((u32)start > first) {
                first += step;
                if (first > limit) {
                    return 0;
                }
                at = prev;
                continue;
            }
            if ((u32)start != first) {
                at = start;
                continue;
            }
        }
        at = start;
        n = count;
        for (;;) {
            if (--n == 0) {
                LINK(prev) = LINK(at);
                owner[start] = kind;
                owner[start + 1] = count;
                used[kind] += count;
                return start >> 1;
            }
            if (at == end - 2) {
                return 0;
            }
            if (LINK(at) - 2 != at) {
                break;
            }
            at += 2;
        }
    }
}

/* sprite_list_clear frees slots from before the pool was set up again: a count of 0, which leaves the chain as it is */
static void pool_free(s16* link, s16* owner, s16* used, s32 slot) {
    s32 ofs = slot << 1;
    s32 prev;
    s32 next = 0;
    s32 kind;
    s32 count;
    if (slot <= 0) {
        plat_fatal("simmram: freeing slot 0");
        return;
    }
    do {
        prev = next;
        next = LINK(prev);
    } while (ofs > next);
    LINK(prev) = ofs;
    kind = (u16)owner[ofs];
    count = (u16)owner[ofs + 1];
    owner[ofs] = owner[ofs + 1] = 0;
    LINK(ofs + count * 2 - 2) = next;
    used[kind] -= count;
}

static s32 pool_purge(s16* link, s16* owner, s16* used, s32 kind) {
    s32 slot;
    s32 freed = 0;
    for (slot = 0; used[kind] != 0; slot++) {
        if (owner[slot * 2 + 1] != 0 && owner[slot * 2] == kind) {
            freed = 1;
            pool_free(link, owner, used, slot);
        }
    }
    return freed;
}

s16 simm40_owner[3970];
s16 simm40_link[1986];
s16 simm40_used[64];
s16 simm10_owner[4098];
s16 simm10_link[2050];
s16 simm10_used[64];

u32 simmram_freelist_init(void) {
    pool_init(simm40_link, simm40_owner, simm40_used, 0xF82);
    return 0;
}

s16 simmram_block_alloc_40(s32 blocks, s32 kind) {
    return pool_alloc(simm40_link, simm40_owner, simm40_used, 0xF82, blocks, kind, 0, 0, 0);
}

u32 simmram_big_page_alloc_40(s32 kind) {
    return pool_alloc(simm40_link, simm40_owner, simm40_used, 0xF82, 64, kind, 0x42, 0x80, 0xEC2);
}

u32 simmram_small_page_alloc_40(s32 kind) {
    return pool_alloc(simm40_link, simm40_owner, simm40_used, 0xF82, 16, kind, 0x02, 0x20, 0xF62);
}

void simmram_block_free_40(s32 blk) {
    pool_free(simm40_link, simm40_owner, simm40_used, blk);
}

s32 simmram_purge_by_owner_40(s32 kind) {
    return pool_purge(simm40_link, simm40_owner, simm40_used, kind);
}

u32 simmram_freelist_init_10(void) {
    pool_init(simm10_link, simm10_owner, simm10_used, 0x1002);
    return 0;
}

s32 simmram_block_alloc_10(s32 blocks, s32 kind) {
    return pool_alloc(simm10_link, simm10_owner, simm10_used, 0x1002, blocks, kind, 0, 0, 0);
}

void simmram_block_free_10(s16 blk) {
    pool_free(simm10_link, simm10_owner, simm10_used, blk);
}

s32 simmram_purge_by_owner_10(s32 kind) {
    return pool_purge(simm10_link, simm10_owner, simm10_used, kind);
}

/* ---- intr.src */

static s32 imask = 15;
static s32 in_interrupt;

/* the DMA a register write has started: done at once, then its interrupt sends the next one in the queue */
static void video_dma_run(void) {
    CHR_DMA* p;
    u32 len;
    for (;;) {
        if (VREG(0x98) & 0x40) {
            VREG(0x98) &= ~0x40;
            p = (CHR_DMA*)(hw_character_ram() + (chr_dma_list_ofs & 0xFFFFF));
            for (; !(p->ctrl & 0x01000000); p++) {
                plat_chr_dma(p->ctrl, p->dst, p->src);
            }
        } else if (VREG(0xAE) & 2) {
            len = (u32)(VREG(0xAE) & 1) << 16 | VREG(0xAC);
            VREG(0xAE) = 0;
            plat_color_dma((u32)VREG(0xA0) << 16 | VREG(0xA2), (u32)VREG(0xA4) << 16 | VREG(0xA6), len,
                           (u32)VREG(0xA8) << 16 | VREG(0xAA));
        } else {
            return;
        }
        dma_queue_drain_wait();
    }
}

static void hw_copy(u16* dst, u8* src, u32 bytes) {
    u32* d = (u32*)dst;
    u32* s = (u32*)src;
    for (bytes /= 4; bytes; bytes--) {
        *d++ = *s++;
    }
}

/* whole: with the switches and the sound */
static void vblank_interrupt(s32 whole) {
    BGW* bgw;

    vsync_flag = 1;
    system_timer++;
    frt_tick_count = 0;
    dma_queue_drain_try();
    Irl_Family();
    *(u16*)(IO_REG + 8) = coin_out_latch | 0xC000;
    /* with 9 credits the lockout coils return the coins (bits 0 and 1 clear): the switches do not see them */
    *(u16*)IO_REG |= (~coin_out_latch & 3) << 8;
    screen_window_regs_update();
    sprite_dma_start();
    hw_copy(hw_sprite_list, hw_sprite_ram, sizeof(hw_sprite_list));
    scroll_layers_finalize_frame();
    zoom_regs_update();
    if (!Cd_Error_Flag) {
        if (whole) {
            switch_read_six_button();
        }
        dispenser_sw_read();
        dispenser_control();
        coin_in_sound_request();
        if (!test_flag) {
            coin_sw_shift();
            coin_chutes_update(0);
            coin_lockout_update();
            coin_sw_sample();
            coin_sw_shift();
            coin_chutes_update(1);
            service_coin_check();
            coin_lockout_update();
        }
    }
    if (task_tick_mode != 1 && task_tick_mode != 3 && !(task_tick_mode == 2 && (task_tick_mask & system_timer))) {
        task_sleep_tick();
    }
    if (system_ctrl_flag & 2) {
        vblank_user_hook();
    }
    sprite_dma_end_wait();
    if (bg_vbl_trans_flag) {
        bgw = &bg_w.bgw[1];
        oh_opening_demo(bgw->bg_address, 32, 32, 0x1800, 16, 64, bgw->r_limit);
    }
    sprite_display_list_build();
    frame_ready = 0;
    if (whole) {
        sound_driver_tick();
        plat_sound();
    }
    /* the free-running timer's compare interrupt, twice a frame: the second one samples the coins */
    frt_tick_count = 2;
    if (!test_flag) {
        coin_sw_sample();
    }
    hw_frame++;
}

/* The menu of the training mode is open: the same picture again and again, and the sound, but not the game */
static void stand_still(void) {
    while (train_on && train_paused()) {
        sound_driver_tick();
        plat_sound();
        hw_frame++;
        plat_frame();
        plat_vblank_wait();
        plat_controls();
    }
}

void hw_set_imask(s32 level) {
    imask = level;
    if (level >= 10 || in_interrupt) {
        return;
    }
    in_interrupt = 1;
    video_dma_run();
    if (vsync_flag == 0 && frame_pass_count >= 3 && task_ran_flag == 0) {
        /* The arcade's order is: blank, switches and picture, game. What is sent does not depend on the switches just read, so
           with plat_controls_late the picture is made as soon as the game has finished, and the switches are read after the
           wait: what is pressed shows two frames before. The game cannot tell. The sound keeps its beat, at the blank. */
        if (plat_controls_late) {
            vblank_interrupt(0);
            video_dma_run();
            plat_frame();
            plat_vblank_wait();
            plat_controls();
            stand_still();
            if (!Cd_Error_Flag) {
                switch_read_six_button();
            }
            sound_driver_tick();
            plat_sound();
        } else {
            plat_vblank_wait();
            vblank_interrupt(1);
            video_dma_run();
            plat_frame();
            stand_still();
        }
    }
    in_interrupt = 0;
}

s32 hw_get_imask(void) {
    return imask;
}

/* ---- tasksw.src */

#ifndef TASK_STACK
#define TASK_STACK 0x4000       /* the arcade's 1 KB is too little for GCC's frames */
#endif
/* of the 8 tasks of the arcade, 1 and 7 are never made */
static u8 stacks[6][TASK_STACK] ALIGN(32);
static const s8 stack_of[8] = { 0, -1, 1, 2, 3, 4, 5, -1 };
static u32 scheduler_sp;
static u32 dead_sp;

/* task->sp is the top of its arcade stack until the task first runs, then a stack in stacks[] */
static void task_first_run(void) {
    current_task->entry();
    destroy_current_task();
}

void task_dispatch(TCB* task) {
    s32 n = stack_of[task - task_tbl];
    if (n < 0) {
        plat_fatal("a task without a stack");
    }
    if (task->sp == task->stack_top) {
        *(u32*)stacks[n] = 0x5AFE57AC;
        task->sp = (u32*)task_stack_make(stacks[n] + TASK_STACK, task_first_run);
    }
    task_switch(&scheduler_sp, (u32)task->sp);
    if (*(u32*)stacks[n] != 0x5AFE57AC) {
        plat_fatal("task stack overflow");
    }
}

static void task_leave(void) {
    task_switch((u32*)&current_task->sp, scheduler_sp);
}

void task_sleep(s32 frames) {
#ifdef LATE_TICKS
    if (plat_late(current_task - task_tbl)) {     /* here the arcade is still busy when the frame ends: the task sleeps after it */
        in_interrupt = 1;
        video_dma_run();
        vblank_interrupt(1);
        video_dma_run();
        plat_frame();
        in_interrupt = 0;
    }
#endif
    current_task->status = frames ? 1 : 5;
    current_task->state = frames;
    task_leave();
}

void task_wait(void) {
    current_task->wait = 0;
    current_task->status = 2;
    task_leave();
}

void task_exit_to_system(void) {
    task_switch(&dead_sp, scheduler_sp);
}

/* ---- the pattern table (tools/mkcg.py): numbers from 9000 on stay in memory, a fighter's come from the disc when the
   game first asks for one, all of them at once. The game's time stands still meanwhile, so nothing in it changes. */

#define CG_GROUP 0x600
#define CG_GROUPS 20
#define CG_COMMON 0x9000
#define CG_COMMON_END 0xE800
#define CG_PAGE 0x8000
#define CG_FRAMES 36            /* the two largest fighters take 33 */

typedef struct {
    u16 group_page[CG_GROUPS + 1];
    u16 page_first[256];
    u16 page_of[CG_GROUP * CG_GROUPS / 8];
} CG_DIR;

#define cg_dir ((const CG_DIR*)cg_data)
#define cg_common ((CharGfxEntry*)(cg_data + ((sizeof(CG_DIR) + 31) & ~31)))
extern u8 cg_data[];
static u8 cg_frame[CG_FRAMES][CG_PAGE] ALIGN(32);
static u16 cg_frame_page[CG_FRAMES];                /* the page it holds + 1 */
static u8 cg_page_frame[256];                       /* the frame a page is in + 1 */
static u32 cg_group_used[CG_GROUPS];                /* hw_frame + 1 when the group was last asked for */

static void cg_relocate(CharGfxEntry* table, u32 count) {
    u32 i;
    for (i = 0; i < count; i++) {
        if (table[i].set) {
            table[i].set = (CharGfxSet*)((u32)table[i].set + (u32)table);
        }
    }
}

static s32 cg_page_group(u32 page) {
    return cg_dir->page_first[page] / CG_GROUP;
}

/* a free frame, or one of the fighter not seen for longest */
static s32 cg_find_frame(void) {
    u32 oldest = 0xFFFFFFFF;
    s32 best = -1;
    s32 i;
    for (i = 0; i < CG_FRAMES; i++) {
        u32 used;
        if (cg_frame_page[i] == 0) {
            return i;
        }
        used = cg_group_used[cg_page_group(cg_frame_page[i] - 1)];
        if (used < oldest) {
            oldest = used;
            best = i;
        }
    }
    if (oldest + 1 > hw_frame) {
        plat_fatal("too many fighters on screen for CG_FRAMES");
    }
    cg_page_frame[cg_frame_page[best] - 1] = 0;
    return best;
}

static void cg_put(u32 page, s32 f) {
    u32 group = cg_page_group(page), first = cg_dir->page_first[page];
    u32 end = page + 1 < cg_dir->group_page[group + 1] ? cg_dir->page_first[page + 1] : (group + 1) * CG_GROUP;
    cg_relocate((CharGfxEntry*)cg_frame[f], end - first);
    cg_frame_page[f] = page + 1;
    cg_page_frame[page] = f + 1;
}

/* load.c: a page that is on its way holds its frame, but is not to be found yet */
static s32 cg_coming_page, cg_coming_frame;

static void cg_arrived(void) {
    cg_put(cg_coming_page, cg_coming_frame);
}

s32 cg_ahead(u32 group, JOB* job) {
    u32 page;
    s32 i;
    for (page = cg_dir->group_page[group]; page < cg_dir->group_page[group + 1] && cg_page_frame[page]; page++) {
    }
    if (page == cg_dir->group_page[group + 1]) {
        return 0;
    }
    cg_group_used[group] = hw_frame + 1;
    for (i = 0; i < CG_FRAMES && cg_frame_page[i]; i++) {
    }
    if (i == CG_FRAMES) {       /* only what has not been on screen for a while may go */
        for (i = 0; i < CG_FRAMES && cg_group_used[cg_page_group(cg_frame_page[i] - 1)] + 60 > hw_frame; i++) {
        }
        if (i == CG_FRAMES) {
            return 0;
        }
        cg_page_frame[cg_frame_page[i] - 1] = 0;
    }
    cg_coming_page = page;
    cg_coming_frame = i;
    cg_frame_page[i] = page + 1;
    job->file = FILE_CGCHAR;
    job->page = page;
    job->count = 1;
    job->to[0] = (u8*)cg_frame[i];
    job->arrived = cg_arrived;
    return 1;
}

static void cg_load(u32 page) {
    s32 f = cg_find_frame();
    plat_cg_read(page * CG_PAGE, cg_frame[f], CG_PAGE);
    cg_put(page, f);
}

/* is it one of those about to fight? Some stages show a pattern or two of somebody else's */
static s32 fighting(u32 group) {
    s32 i;
    for (i = 0; i < 2; i++) {
        if ((My_char[i] > 14 ? My_char[i] - 1 : My_char[i]) == group) {
            return !(G_No0 == G0_GAME && G_No1 == G1_FIGHT && G_No2 == G2_FIGHT);
        }
    }
    return G_No0 == G0_GAME && G_No1 == G1_BONUS && group == 12;     /* Sean and his basketballs */
}

/* a pattern is missing: read its page, and at the start of a fight everything of its fighter */
static void cg_miss(u32 group, u32 page) {
    load_wait();
    if (cg_page_frame[page] == 0) {
        cg_load(page);
    }
    if (fighting(group)) {
        plat_fighter(group);
        for (page = cg_dir->group_page[group]; page < cg_dir->group_page[group + 1]; page++) {
            if (cg_page_frame[page] == 0) {
                cg_load(page);
            }
        }
    }
}

CharGfxEntry* cg_at(u32 id) {
    static CharGfxEntry none;
    u32 page;
    id &= 0xFFFF;
    if (id >= CG_COMMON) {
        return id < CG_COMMON_END ? &cg_common[id - CG_COMMON] : &none;
    }
    if (id >= CG_GROUP * CG_GROUPS) {
        return &none;
    }
    cg_group_used[id / CG_GROUP] = hw_frame + 1;
    page = cg_dir->page_of[id / 8];
    if (cg_page_frame[page] == 0) {
        cg_miss(id / CG_GROUP, page);
    }
    return (CharGfxEntry*)cg_frame[cg_page_frame[page] - 1] + (id - cg_dir->page_first[page]);
}

/* ---- the fighters' tables (tools/mkchar.py): scripts and hit boxes, 90 to 220 KB each. There is room for the two
   largest, at the two ends of the pool, so that the one that stays never splits the room for the other. */

#ifdef CHARS
#define CHAR_FAKE 0x40000000
#define CHAR_STEP 0x100000
#define CHAR_COUNT 21
extern const struct { u32 page, bytes, relocs; } hw_char_dir[CHAR_COUNT];
extern const u32 hw_char_pool_pages;
extern u8 hw_char_pool[];

static struct { u32 who, at, pages, got, used; } resident[4];       /* who: + 1; got: pages that have come */
static s32 char_coming, char_coming_count;

static u32 char_at_fake(u32 p) {
    return p - CHAR_FAKE < CHAR_COUNT * CHAR_STEP ? (p - CHAR_FAKE) / CHAR_STEP + 1 : 0;
}

/* the tables of a character by the number of My_char: + 1 */
static u32 char_of(s32 c) {
    return c >= 0 && c < 24 ? char_at_fake((u32)char_init_data[plid_data[c]].nmca) : 0;
}

static s32 char_free(u32 at, u32 pages) {
    s32 i;
    for (i = 0; i < 4; i++) {
        if (resident[i].who && at < resident[i].at + resident[i].pages && resident[i].at < at + pages) {
            return 0;
        }
    }
    return at + pages <= hw_char_pool_pages;
}

/* one of the two that fight, or the bonus stage's: there Sean is in the place of who lost, whom My_char still names when it begins */
static s32 char_kept(u32 who) {
    if (G_No0 == G0_GAME && G_No1 == G1_BONUS) {
        return who == char_of(My_char[WINNER]) || Bonus_Type == BONUS_PARRY && who == char_of(PL_SEAN);
    }
    return who == char_of(My_char[0]) || who == char_of(My_char[1]);
}

/* a place for them, or -1. evict: 1: a scene begins: those who are not to fight go first, and then, as nobody
   has their addresses yet, one of the two that is in the middle of the room and leaves none for the other: it comes back at an
   end. 2: anybody, the one not asked for for longest */
static s32 char_place(u32 who, s32 evict) {
    u32 pages = (hw_char_dir[who - 1].bytes + hw_char_dir[who - 1].relocs * 2 + CG_PAGE - 1) / CG_PAGE, at, n;
    s32 i, k, best, kept, best_kept;
    for (;;) {
        for (n = 0; n <= hw_char_pool_pages - pages + 1; n++) {
            at = n == 0 ? 0 : n == 1 ? hw_char_pool_pages - pages : n - 1;
            if (char_free(at, pages)) {
                for (i = 0; resident[i].who; i++) {
                }
                resident[i].who = who;
                resident[i].at = at;
                resident[i].pages = pages;
                resident[i].got = 0;
                resident[i].used = hw_frame;
                return i;
            }
        }
        best = -1;
        best_kept = 0;
        for (i = 0; i < 4; i++) {
            if (resident[i].who == 0) {
                continue;
            }
            kept = char_kept(resident[i].who);
            if (best < 0 || kept < best_kept || kept == best_kept && resident[i].used < resident[best].used) {
                best = i;
                best_kept = kept;
            }
        }
        if (evict == 0 || best < 0 || best_kept && evict < 2 && !(char_kept(who) && resident[best].at && resident[best].at + resident[best].pages < hw_char_pool_pages)) {
            return -1;
        }
#ifdef LATE_TICKS       /* on the PC, whoever still looks there shall be noticed */
        for (k = 0; k < resident[best].pages * CG_PAGE; k++) {
            hw_char_pool[resident[best].at * CG_PAGE + k] = 0xA5;
        }
#endif
        resident[best].who = 0;
    }
}

static void char_arrive(s32 i, u32 count) {
    u32 who = resident[i].who - 1, k;
    u8* p = hw_char_pool + resident[i].at * CG_PAGE;
    const u16* r = (const u16*)(p + hw_char_dir[who].bytes);
    resident[i].got += count;
    if (resident[i].got == resident[i].pages) {
        for (k = 0; k < hw_char_dir[who].relocs; k++) {
            ((u32*)p)[r[k]] += (u32)p;
        }
    }
}

static void char_arrived(void) {
    char_arrive(char_coming, char_coming_count);
}

s32 char_ahead(u32 group, s32 gate, JOB* job) {
    s32 i, k, c = group < 15 ? group : group + 1;
    u32 who;
    for (i = 0; i < 2; i++) {           /* Gouki has two */
        if ((My_char[i] > 14 ? My_char[i] - 1 : My_char[i]) == group) {
            c = My_char[i];
        }
    }
    who = char_of(c);
    if (who == 0) {
        return 0;
    }
    for (i = 0; i < 4 && resident[i].who != who; i++) {
    }
    if (i == 4 && (i = char_place(who, gate)) < 0 || resident[i].got == resident[i].pages) {
        return 0;
    }
    job->file = FILE_CGCHAR;
    job->page = hw_char_dir[who - 1].page + resident[i].got;
    job->count = resident[i].pages - resident[i].got;
    if (job->count > JOB_PARTS) {
        job->count = JOB_PARTS;
    }
    for (k = 0; k < job->count; k++) {
        job->to[k] = hw_char_pool + (resident[i].at + resident[i].got + k) * CG_PAGE;
    }
    char_coming = i;
    char_coming_count = job->count;
    job->arrived = char_arrived;
    return 1;
}

/* where they are; if they are not there the game waits, and its time stands still */
static u8* char_need(u32 who) {
    s32 i;
    u32 rest;
    for (i = 0; i < 4 && resident[i].who != who; i++) {
    }
    if (i == 4 || resident[i].got < resident[i].pages) {
        load_wait();
        if (i == 4) {
            i = char_place(who, 2);
        }
        rest = resident[i].pages - resident[i].got;
        if (rest) {
            plat_cg_read((hw_char_dir[who - 1].page + resident[i].got) * CG_PAGE, hw_char_pool + (resident[i].at + resident[i].got) * CG_PAGE, rest * CG_PAGE);
            char_arrive(i, rest);
        }
    }
    resident[i].used = hw_frame;
    return hw_char_pool + resident[i].at * CG_PAGE;
}

u32 hw_char_ptr(u32 p) {
    u32 who = char_at_fake(p);
    return who ? (u32)char_need(who) + (p - CHAR_FAKE) % CHAR_STEP : p;
}

const CHAR_INIT_ROM* hw_char_rom(s32 id) {
    static CHAR_INIT_ROM row;
    u32* p = (u32*)&row;
    s32 i;
    row = char_init_data[id];
    for (i = 0; i < 24; i++) {          /* the pointers come first */
        p[i] = hw_char_ptr(p[i]);
    }
    return &row;
}
#else
s32 char_ahead(u32 group, s32 gate, JOB* job) {
    return 0;
}

u32 hw_char_ptr(u32 p) {
    return p;
}
#endif

void hw_init(void) {
    cg_relocate(cg_common, CG_COMMON_END - CG_COMMON);
}

void main_thunk(void) {
    Game_Task();
}

void* const vector_table[1];

void vector_restart(void) {
    plat_fatal("vector_restart");
}

void bios_vector_restart(s32 mode, s32 arg) {
    plat_fatal("bios_vector_restart");
}
