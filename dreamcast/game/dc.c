/*
 * DC.C  the game on the Dreamcast (KallistiOS): what kernel.c calls
 *
 * So far it runs the game and shows its text layer; sprites, backgrounds and sound come next.
 * Built with CHECK=n it prints host.c's line every n frames, to compare with the PC (see README.md), and
 * SCRIPT=file plays an input script in the format of host.c's -i.
 */

#include <kos.h>
#include <stdio.h>
#include <string.h>

/* the game's types; its types.h would redefine those of the C library */
#define TYPES_H
typedef signed char s8;
typedef unsigned char u8;
typedef short s16;
typedef unsigned short u16;
typedef int s32;
typedef unsigned int u32;
#include "hw.h"

extern s16 G_No0, G_No1, G_No2, G_No3;

KOS_INIT_FLAGS(INIT_DEFAULT);

static u32 frame_us, frame_max, frame_sum, text_us;
static uint64_t frame_start;

/* ---- task switch: r8-r14, pr and fr12-fr15 are what a call keeps */

void task_switch(u32* save, u32 to);
__asm__(
    "   .text\n   .align 5\n   .globl _task_switch\n_task_switch:\n"
    "   sts.l   pr, @-r15\n"
    "   mov.l   r8, @-r15\n   mov.l   r9, @-r15\n   mov.l   r10, @-r15\n   mov.l   r11, @-r15\n"
    "   mov.l   r12, @-r15\n   mov.l   r13, @-r15\n   mov.l   r14, @-r15\n"
    "   fmov.s  fr12, @-r15\n   fmov.s  fr13, @-r15\n   fmov.s  fr14, @-r15\n   fmov.s  fr15, @-r15\n"
    "   mov.l   r15, @r4\n"
    "   mov     r5, r15\n"
    "   fmov.s  @r15+, fr15\n   fmov.s  @r15+, fr14\n   fmov.s  @r15+, fr13\n   fmov.s  @r15+, fr12\n"
    "   mov.l   @r15+, r14\n   mov.l   @r15+, r13\n   mov.l   @r15+, r12\n"
    "   mov.l   @r15+, r11\n   mov.l   @r15+, r10\n   mov.l   @r15+, r9\n   mov.l   @r15+, r8\n"
    "   lds.l   @r15+, pr\n"
    "   rts\n   nop\n");

u32 task_stack_make(u8* top, void (*start)(void)) {
    u32* sp = (u32*)top;
    s32 i;
    *--sp = (u32)start;
    for (i = 0; i < 11; i++) {
        *--sp = 0;
    }
    return (u32)sp;
}

/* ---- errors */

void plat_fatal(const char* why) {
    printf("FATAL at frame %u: %s (caller %p)\n", hw_frame, why, __builtin_return_address(0));
    bfont_draw_str(vram_s + 640 * 40 + 40, 640, 1, why);
    for (;;) {
        thd_sleep(1000);
    }
}

void plat_warn(const char* what, u32 value) {
    printf("frame %u: %s (%x)\n", hw_frame, what, value);
}

/* ---- check sums, as host.c has them */

static u32 dma_sum = 1, dma_count;

static inline u32 mix(u32 h, u32 v) {
    return (h ^ v) * 16777619u;
}

#ifdef CHECK
static u32 sum16(const u8* ram, u32 bytes) {
    const u16* p = (const u16*)ram;
    u32 h = 2166136261u;
    for (bytes /= 2; bytes; bytes--) {
        h = mix(h, *p++);
    }
    return h;
}
#endif

/* the fighters' patterns, from the disc; 32 KB at a time to a 32-byte aligned address, so without a copy in between */
void plat_cg_read(u32 ofs, void* dst, u32 bytes) {
    static file_t file = FILEHND_INVALID;
    static u32 last_frame, total;
    uint64_t t = timer_us_gettime64();
    s32 tries;
    for (tries = 0; tries < 5; tries++) {
        if (file == FILEHND_INVALID) {
            file = fs_open("/cd/CGCHAR.BIN", O_RDONLY);
        }
        if (file != FILEHND_INVALID && fs_seek(file, ofs, SEEK_SET) == (off_t)ofs && fs_read(file, dst, bytes) == (ssize_t)bytes) {
            if (last_frame != hw_frame) {
                last_frame = hw_frame;
                total = 0;
            }
            total += timer_us_gettime64() - t;
            printf("DISC frame %u page %u, %u us so far in this frame\n", hw_frame, ofs / 0x8000, total);
            return;
        }
        if (file != FILEHND_INVALID) {
            fs_close(file);
            file = FILEHND_INVALID;
        }
    }
    plat_fatal("cannot read CGCHAR.BIN from the disc");
}

void plat_chr_dma(u32 ctrl, u32 dst, u32 src) {
    dma_sum = mix(mix(mix(dma_sum, ctrl), dst), src);
    dma_count++;
}

void plat_color_dma(u32 src, u32 dst, u32 count, u32 fade) {
    dma_sum = mix(mix(mix(mix(dma_sum, src), dst), count), fade);
    dma_count++;
}

/* ---- picture: the text layer only, 8x8 characters of 16 levels (its colours need the colour DMA) */

#define VIEW_X ((640 - 384) / 2)
#define VIEW_Y ((480 - 224) / 2)
static u32 text_seen[28][48];

static void draw_text(void) {
    const u16* map = (const u16*)hw_ss_ram;
    s32 x, y, i, j;
    for (y = 0; y < 28; y++) {
        for (x = 0; x < 48; x++) {
            const u16* cell = map + (y * 64 + x) * 2;
            const u16* chr = (const u16*)(hw_ss_ram + 0x8000) + (cell[0] & 0x1FF) * 32;
            u32 h = 1;
            for (i = 0; i < 32; i++) {
                h = mix(h, chr[i]);
            }
            h = mix(h, cell[1]);
            if (h == text_seen[y][x]) {
                continue;
            }
            text_seen[y][x] = h;
            for (j = 0; j < 8; j++) {
                u16* out = vram_s + (VIEW_Y + y * 8 + j) * 640 + VIEW_X + x * 8;
                for (i = 0; i < 8; i++) {
                    u32 fx = cell[1] & 0x80 ? 7 - i : i;
                    u32 fy = cell[1] & 0x40 ? 7 - j : j;
                    u32 v = chr[fy * 4 + fx / 2] >> (fx & 1 ? 4 : 0) & 15;
                    out[i] = v * 2 << 11 | v * 4 << 5 | v * 2;
                }
            }
        }
    }
}

/* ---- controls */

#ifdef SCRIPT
extern const char script_text[];
__asm__("   .section .rodata\n_script_text:\n   .incbin \"" SCRIPT "\"\n   .byte 0\n   .text\n");
static const char* script = script_text;
static u32 script_at[5] = { 0xFFFFFFFF };

static void read_controls(u16* io) {
    static u32 now[5];
    s32 used;
    while (script) {
        if (script_at[0] == 0xFFFFFFFF) {
            if (sscanf(script, "%u %x %x %x %x%n", &script_at[0], &script_at[1], &script_at[2], &script_at[3], &script_at[4],
                       (int*)&used) != 5) {
                script = 0;
                break;
            }
            script += used;
        }
        if (script_at[0] > hw_frame) {
            break;
        }
        memcpy(now, script_at, sizeof(now));
        script_at[0] = 0xFFFFFFFF;
    }
    io[0] = ~now[3];
    io[1] = ~(now[2] << 8 | now[1]);
    io[2] = ~now[4];
}
#else
/* X Y L punches, A B R kicks; Start starts, both triggers and Start is a coin */
static void read_controls(u16* io) {
    static const u8 lk[2] = { 0x08, 0x10 }, mk[2] = { 0x04, 0x20 };
    u32 sys = 0, p[2] = { 0, 0 }, kicks = 0;
    s32 n;
    for (n = 0; n < 2; n++) {
        maple_device_t* dev = maple_enum_type(n, MAPLE_FUNC_CONTROLLER);
        cont_state_t* c = dev ? (cont_state_t*)maple_dev_status(dev) : 0;
        if (!c) {
            continue;
        }
        if (c->buttons & CONT_DPAD_UP || c->joyy < -48) p[n] |= 1;
        if (c->buttons & CONT_DPAD_DOWN || c->joyy > 48) p[n] |= 2;
        if (c->buttons & CONT_DPAD_LEFT || c->joyx < -48) p[n] |= 4;
        if (c->buttons & CONT_DPAD_RIGHT || c->joyx > 48) p[n] |= 8;
        if (c->buttons & CONT_START) {
            sys |= (c->ltrig > 64 && c->rtrig > 64 ? 0x100 : 0x1000) << n;
        } else {
            if (c->buttons & CONT_X) p[n] |= 0x10;
            if (c->buttons & CONT_Y) p[n] |= 0x20;
            if (c->ltrig > 64) p[n] |= 0x40;
            if (c->buttons & CONT_A) kicks |= lk[n];
            if (c->buttons & CONT_B) kicks |= mk[n];
            if (c->rtrig > 64) {
                if (n == 0) kicks |= 2;
                else sys |= 0x400;
            }
        }
    }
    io[0] = ~sys;
    io[1] = ~(p[1] << 8 | p[0]);
    io[2] = ~kicks;
}
#endif

/* ---- the frame */

void plat_vblank_wait(void) {
    frame_us = timer_us_gettime64() - frame_start;
#ifndef CHECK
    vid_waitvbl();
#endif
}

void plat_frame(void) {
    if (hw_frame > 2) {
        frame_sum += frame_us;
        if (frame_us > frame_max) {
            frame_max = frame_us;
        }
    }
#ifdef CHECK
    if (hw_frame % CHECK == 0)
    printf("%u G%d.%d.%d.%d dma%u:%08x spr%08x col%08x ss%08x vid%08x\n", hw_frame, G_No0, G_No1, G_No2, G_No3, dma_count, dma_sum,
           sum16(hw_sprite_ram, sizeof(hw_sprite_ram)), sum16(hw_color_ram, sizeof(hw_color_ram)),
           sum16(hw_ss_ram, sizeof(hw_ss_ram)), sum16(hw_video_reg, sizeof(hw_video_reg)));
#endif
    if (hw_frame % 60 == 0) {
        printf("TIME frame %u G%d.%d.%d.%d at %u ms: game %u us average, %u us longest; text %u us\n", hw_frame, G_No0, G_No1, G_No2,
               G_No3, (u32)timer_ms_gettime64(), frame_sum / 60, frame_max, text_us);
        frame_sum = frame_max = 0;
    }
    text_us = timer_us_gettime64();
#ifdef CHECK
    if (hw_frame % 60 == 0)         /* Flycast is slow when the program writes to the frame buffer */
#endif
    draw_text();
    text_us = timer_us_gettime64() - text_us;
    read_controls((u16*)hw_io_reg);
    frame_start = timer_us_gettime64();
}

int main(int argc, char** argv) {
    extern u8 end[];
    vid_set_mode(DM_640x480, PM_RGB565);
    vid_clear(0, 0, 0);
    printf("BOOT program ends at %p\n", end);
    /* the game's tasks have their own stacks, below this thread's: let KallistiOS's overflow check accept them */
    thd_get_current()->stack = (void*)0x8C010000;
    thd_get_current()->stack_size = 0x8D000000 - 0x8C010000;
    hw_init();
    printf("BOOT tables ready\n");
    reset_entry();
    return 0;
}
