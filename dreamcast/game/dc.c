/*
 * DC.C  the game on the Dreamcast (KallistiOS): what kernel.c calls
 *
 * The game, its picture (video.c's quads) and its sound (sound.c's voices).
 * Built with CHECK=n it prints host.c's line every n frames, to compare with the PC (see README.md), and
 * SCRIPT=file plays an input script in the format of host.c's -i.
 */

#include <kos.h>
#include <dc/minifont.h>
#include <malloc.h>
#include <math.h>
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
#include "video.h"
#include "sound.h"
#include "load.h"
#include "train.h"
#include "menu.h"

extern s16 G_No0, G_No1, G_No2, G_No3;

KOS_INIT_FLAGS(INIT_DEFAULT);

static u32 scenes_sent, frame_late;     /* this frame began after its blank */
#ifdef PERF
static u32 lag_sum, lag_count;
#endif
static u32 frame_us, frame_max, frame_sum;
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
    pvr_shutdown();
    vid_set_start(0);
    bfont_draw_str(vram_s + 640 * 40 + 40, 640, 1, why);
    for (;;) {
        thd_sleep(1000);
    }
}

void plat_warn(const char* what, u32 value) {
    printf("frame %u: %s (%x)\n", hw_frame, what, value);
}

/* A fault of the processor, on a console, would leave the last picture on the screen as if the game had stopped to
 * wait: say what and where instead. A photo of it with the game's ELF (sh-elf-addr2line) finds the line. */
static char crash_text[3][48];
static void crash_screen(void) {
    s32 i;
    pvr_shutdown();
    vid_set_mode(DM_640x480, PM_RGB565);
    vid_clear(64, 0, 0);
    for (i = 0; i < 3; i++) {
        bfont_draw_str(vram_s + 640 * (48 + 24 * i) + 40, 640, 1, crash_text[i]);
    }
    for (;;) {
        thd_sleep(1000);
    }
}

/* the exception only notes what happened and returns to crash_screen, which can then draw as any code */
static void crashed(irq_t code, irq_context_t* context, void* data) {
    snprintf(crash_text[0], 48, "ERROR %03x frame %u", (u32)code, hw_frame);
    snprintf(crash_text[1], 48, "pc %08x pr %08x", (u32)context->pc, (u32)context->pr);
    snprintf(crash_text[2], 48, "address %08x", *(volatile u32*)0xFF00000C);
    printf("FATAL %s, %s, %s\n", crash_text[0], crash_text[1], crash_text[2]);
    context->pc = (u32)crash_screen;
}

static void crashes_show(void) {
    static const irq_t codes[] = { EXC_DATA_ADDRESS_READ, EXC_DATA_ADDRESS_WRITE, EXC_ILLEGAL_INSTR, EXC_SLOT_ILLEGAL_INSTR };
    u32 i;
    for (i = 0; i < sizeof(codes) / sizeof(*codes); i++) {
        irq_set_handler(codes[i], crashed, 0);
    }
}

#ifdef ALIGNCHECK
/* ALIGNCHECK=1: every access of the game is checked, to find in Flycast what would stop a console */
void __ubsan_handle_type_mismatch_v1(struct { const char* file; u32 line, col; void* type; u8 log_align, kind; }* at, u32 address) {
    static void* seen[512];
    static u32 n;
    u32 i;
    if (!address || !(address & ((1u << at->log_align) - 1))) {
        return;
    }
    for (i = 0; i < n; i++) {
        if (seen[i] == at) {
            return;
        }
    }
    if (n < 512) {
        seen[n++] = at;
        printf("UNALIGNED %s:%u:%u %u bytes at %x frame %u\n", at->file, at->line, at->col, 1u << at->log_align, address, hw_frame);
    }
}
#endif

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

void plat_chr_dma(u32 ctrl, u32 dst, u32 src) {
    dma_sum = mix(mix(mix(dma_sum, ctrl), dst), src);
    dma_count++;
    video_chr_dma(ctrl, dst, src);
}

void plat_color_dma(u32 src, u32 dst, u32 count, u32 fade) {
    dma_sum = mix(mix(mix(mix(dma_sum, src), dst), count), fade);
    dma_count++;
    video_color_dma(src, dst, count, fade);
}

/* ---- picture: video.c's back end on the PowerVR
 *
 * An atlas is a VQ texture of 512x512 in which each 2x2 block is one pixel of the game: the code book is then a table
 * of 256 colours that belongs to the texture, which the hardware's own palettes (16 of 64) could not cover.
 * The text layer uses those: 32 of 16 colours. */

#define VQ_BOOK 2048
#define VQ_SIZE (VQ_BOOK + 65536)
static pvr_ptr_t atlas_mem, char_mem, spare_mem;
static u32 last_state;
/* those of the atlases and of the text's palettes never change: they are made once */
static pvr_sprite_hdr_t atlas_hdr[2][ATLASES], char_hdr[32];
static u32 layer;                   /* the list that is open: PVR_LIST_OP_POLY or PVR_LIST_PT_POLY */
static s32 list_open;
static void headers_init(void);
static u8 twiddle[256];
static float scale_x, scale_y;
static float across = 1;    /* from the 1280 columns that positions are given in to those that are drawn */
static pvr_dr_state_t dr;
static u32 wait_us, draw_us, draw_max, draw_sum, tiles_max;
static u32 drawing_us = 5000;   /* the last picture, without the preparing */
static uint64_t draw_start;
static uint64_t vblank;         /* when the frame began */
static uint64_t asked;          /* and when the pads were asked before it */
static int asked_count;         /* answers until then */
#ifdef PERF
static uint64_t perf_from;
static u32 began_us, pads_us;
#endif

static inline u32 argb(u32 c) {
    return 0x8000 | (c & 31) << 10 | (c & 0x3E0) | (c >> 10 & 31);
}

/* The game's 384x224 on the screen. Lines are never resampled, unless the picture fills the screen: one for one in 240p,
 * two for one in 480i (so both fields are the same picture, and it does not flicker) and 480p. Across there is no whole
 * scale to 4:3. The menu chooses: 640 pixels drawn, where some columns of the game are wider than others, or 1280 averaged
 * in pairs, which hides that but takes the console twice the time to draw: 24 ms a picture in a fight, against 13. */
enum { SIZE_4_3, SIZE_WIDE, SIZE_FULL, SIZES };
/* VIDEO=n, for tests: bits 0-3 1: 480i on a TV, bits 4-7 size, bit 8 scanlines */
static s32 lines_out, size_now, scanlines, doubled;
static float pic_x, pic_y, pic_w, pic_h;
static pvr_ptr_t scan_mem;

static void picture_size(void) {
    /* 4:3 would be 597.3 pixels, but 1200 / 384 is 25 / 8: edges fall on eighths, and 1/16 more keeps them all away from
     * the points where the PowerVR looks at a texture, which could then show the tile next to it as a thin line */
    pic_w = size_now == SIZE_4_3 ? 1200 : 1280;
    pic_h = size_now == SIZE_FULL ? lines_out : lines_out / 240 * 224;
    pic_x = (1280 - pic_w) / 2 + (size_now == SIZE_4_3 ? 1 / 16.0f : 0) + setup.move_x * 2;
    pic_y = (lines_out - pic_h) / 2 + (doubled ? setup.move_y / 2 : setup.move_y);
}

/* A VGA cable gives 480p, and each line of the game is there twice. The chip that sends the picture can do that by itself:
 * then 240 are drawn, the same picture for half of the PowerVR's work. Not for scanlines, nor to fill the screen. */
static void video_lines(void) {
    vid_mode_t m = vid_builtin[DM_640x480_VGA];
    if (vid_check_cable() != CT_VGA || setup.all_lines || setup.scanlines || setup.size == SIZE_FULL) {
        return;
    }
    doubled = 1;
    lines_out = 240;
    m.height = 240;
    m.flags |= VID_LINEDOUBLE;
    m.scanlines = 262;                  /* it takes them twice: 524, as in 480p */
    m.pm = PM_RGB565;
    vid_set_mode_ex(&m);
    if (setup.arcade_hz) {
        PVR_SET(PVR_SCAN_CLK, 527 << 16 | 857);
    }
}

/* A VGA cable gives 480p. A television gives 240p, or 480i. */
void video_mode(s32 arcade_hz) {
    u32 total = 528;
    if (vid_check_cable() == CT_VGA) {
        lines_out = 480;
        vid_set_mode(DM_640x480, PM_RGB565);
    } else if (setup.interlace) {
        lines_out = 480;
        total = 527;                    /* odd, or it would not be interlaced: 59.71 Hz */
        vid_set_mode(DM_640x480_NTSC_IL, PM_RGB565);
    } else {
        vid_mode_t m = vid_builtin[DM_320x240_NTSC];
        lines_out = 240;
        total = 264;
        m.width = 640;
        m.flags &= ~VID_PIXELDOUBLE;
        m.pm = PM_RGB565;
        m.bitmapy = 18;                 /* as in 480i: from 24, 240 lines go past the 262 of the signal */
        m.bordery1 = 18;
        m.bordery2 = 258;
        vid_set_mode_ex(&m);
    }
    /* The arcade draws 59.60 pictures a second, not 59.94, and the game and its music go by them. A few more lines after
     * the picture give 27 MHz / 858 / 528 = 59.5996 Hz. Not every screen or converter takes that. */
    if (arcade_hz) {
        PVR_SET(PVR_SCAN_CLK, (total - 1) << 16 | 857);
    }
    printf("BOOT video %d lines, cable %d, arcade rate %d\n", (int)lines_out, vid_check_cable(), (int)arcade_hz);
}

void plat_home(void) {
    sound_hush();
    load_wait();
    pvr_wait_ready();
    arch_reboot();
}

s32 plat_keep(const s8* options, u32 best) {
    s32 ok;
    sound_hush();
    load_wait();
    ok = menu_keep(options, best);
    sound_waited = 1;           /* the game stood still: that time is not made up for */
    return ok;
}

/* the menu, and what it chose; the builds for tests go straight to the game */
static void settings(void) {
#if defined(SCRIPT) || defined(FORCE) || defined(VIDEO)
    menu_defaults();
#ifdef VIDEO
    setup.interlace = (VIDEO & 15) != 0;
    setup.size = VIDEO >> 4 & 15;
    setup.scanlines = VIDEO >> 8 & 1 ? 2 : 0;
#endif
    video_mode(0);
#else
    menu_run();
#endif
    video_lines();
    size_now = setup.size;
    scanlines = setup.scanlines;
    static const u8 lower[] = { 0, 7, 16, 32, 255 };
    sound_lower = lower[setup.volume];
    sound_lower_music = lower[setup.music];
    sound_lower_effects = lower[setup.effects];
    if (setup.trained && !menu_tour) {          /* the tests are always the same */
        train_kept(setup.train);
    }
    train_best = setup.best;
    memcpy(hw_setting, setup.game, sizeof(hw_setting));
#ifdef TOUR
    menu_tour = TOUR;
#endif
    tour_begin(menu_tour);
#ifdef TRAIN
    menu_train = TRAIN;
#endif
    train_begin(menu_tour == 4 ? 1 : menu_tour ? 0 : menu_train);
    strips_off = setup.whole_tiles;
    if (setup.old_packing) {
        packed_budget = 0;
    }
    picture_size();
}

static void scanlines_load(void) {
    static u16 scan[64] __attribute__((aligned(32)));
    s32 i;
    for (i = 0; i < 64; i++) {
        /* every second line darker: at 3/4, 1/2 or 1/4 of its light */
        scan[i] = i & 8 ? scanlines == 1 ? 0xC618 : scanlines == 3 ? 0x4208 : 0x8410 : 0xFFFF;
    }
    pvr_txr_load(scan, scan_mem, 128);
}

/* A vertex buffer or a table of tiles that overflows leaves the PowerVR waiting for ever: no more pictures, while the
 * game goes on, one frame each 100 ms. So quads stop before the end of the buffer, and if it happens all the same, the
 * screen says where it was */
static u32 quads_room, quads_sent, quads_cut, stuck;
static u32 over;                /* quads of the training mode so far in this picture */

static void render_watch(void);
static void blank_note(uint32_t code, void* data);
static void letters_load(void);
static void picture_init(void) {
    static pvr_init_params_t params = {
        { PVR_BINSIZE_16, PVR_BINSIZE_0, PVR_BINSIZE_8, PVR_BINSIZE_0, PVR_BINSIZE_16 }, 384 * 1024, 0, 1, 0, 2, 0
    };
    s32 i, b;
    params.fsaa_enabled = setup.smooth;
    params.opb_sizes[0] = setup.smooth ? PVR_BINSIZE_0 : PVR_BINSIZE_16;
    across = setup.smooth ? 1 : 0.5f;
    /* a quad takes 76 bytes of the vertex buffer. 1280 across has no video memory left for a bigger one */
    params.vertex_buf_size = setup.smooth ? 384 * 1024 : 352 * 1024;     /* 4500 quads: the list has 3072, and the text and meter 600 */
    quads_room = params.vertex_buf_size / 80;
    pvr_init(&params);
    render_watch();
    vblank_handler_add(blank_note, 0);
    pvr_set_pal_format(PVR_PAL_ARGB1555);
    for (i = 0; i < 256; i++) {
        s32 x = 0, y = 0;
        for (b = 0; b < 4; b++) {
            y |= (i >> (2 * b) & 1) << b;
            x |= (i >> (2 * b + 1) & 1) << b;
        }
        twiddle[i] = y * 16 + x;
    }
    atlas_mem = pvr_mem_malloc(ATLASES * VQ_SIZE);
    char_mem = pvr_mem_malloc(512 * 32);
    if (train_on) {
        letters_load();
    }
    spares = ((s32)pvr_mem_available() - 96 * 1024) / GFX_PAGE;     /* the rest is for what the tests show */
    spares = spares > GFX_SPARE ? GFX_SPARE : spares < GFX_SPARE_LEAST ? GFX_SPARE_LEAST : spares;
    spare_mem = pvr_mem_malloc(spares * GFX_PAGE);
    scan_mem = pvr_mem_malloc(128);
    printf("BOOT %d pages in video memory\n", (int)spares);
    printf("BOOT video memory free %u, atlases at %p\n", (u32)pvr_mem_available(), atlas_mem);
    if (!atlas_mem || !char_mem || !spare_mem || !scan_mem) {
        plat_fatal("video memory");
    }
    headers_init();
    scanlines_load();
}

#ifdef DIAG
/* DIAG=1: everything that goes to the disc's buffers, the video memory and the sound chip is read back and compared; the
 * counts are shown over the picture. For machines that cannot be watched from here. */
extern const u32 diag_sums[];
__asm__("   .section .rodata\n   .balign 4\n_diag_sums:\n   .incbin \"" DIAG_SUMS "\"\n   .text\n");
static struct { u32 disc, disc_bad, disc_twice, wave, wave_bad, reg, reg_bad, tile, tile_bad, pal, pal_bad, spare, spare_bad, first;     u32 packed;
} diag;
static u32 spare_sum[GFX_SPARE];
static u32 diag_sum(const volatile u32* p) {
    u32 i, s = 0;
    for (i = 0; i < GFX_PAGE / 4; i += 2) {
        s += p[i] * 2 + p[i + 1];
    }
    return s;
}
static void diag_bad(u32* count) {
    if (!diag.first) {
        diag.first = hw_frame + 1;
    }
    ++*count;
}
#endif

void vb_spare_put(u32 n, const u8* page) {
    pvr_txr_load(page, (pvr_ptr_t)((u32)spare_mem + n * GFX_PAGE), GFX_PAGE);
#ifdef DIAG
    spare_sum[n] = diag_sum((const u32*)page);
#endif
}

const u8* vb_spare_at(u32 n) {
    return (const u8*)((u32)spare_mem + n * GFX_PAGE);
}

void vb_spare_get(u32 n, u8* page) {
    const volatile u32* s = (const volatile u32*)((u32)spare_mem + n * GFX_PAGE);
    u32* d = (u32*)page;
    u32 i;
    for (i = 0; i < GFX_PAGE / 4; i++) {
        *d++ = *s++;
    }
#ifdef DIAG
    diag.spare++;
    if (diag_sum((const u32*)page) != spare_sum[n]) diag_bad(&diag.spare_bad);
#endif
}

static inline u32 atlas_at(u32 a) {
    return (u32)atlas_mem + a * VQ_SIZE;
}

/* what a frame shows first is not what the frame before still draws: video.c gives new places to new tiles */
/* Emulators keep converted copies of the textures, and Flycast makes them in another thread: what is written to one while
 * it is being copied goes unnoticed, and the new tiles stay black. So each atlas written to is written to again, the
 * same, late in the frame and in the next two, when nothing is being copied. */
static u8 atlas_stale[ATLASES], chars_stale[512];

static void touch(u32 at) {
    volatile u32* p = (volatile u32*)at;
    *p = *p;
}

static void textures_touch(void) {
    u32 i;
    for (i = 0; i < ATLASES; i++) {
        if (atlas_stale[i]) {
            atlas_stale[i]--;
            touch(atlas_at(i));
        }
    }
    for (i = 0; i < 512; i++) {
        if (chars_stale[i]) {
            chars_stale[i]--;
            touch((u32)char_mem + i * 32);
        }
    }
}

void vb_tile(u32 a, u32 n, const u8* p, u32 sub) {
    atlas_stale[a] = 3;
    const u8* t = twiddle;
    u32 bank = sub * 0x40404040u;
    u32* q = (u32*)sq_lock((void*)(0x11000000 | ((atlas_at(a) + VQ_BOOK + n * 256) & 0x7FFFFF)));
    s32 line, i;
    for (line = 0; line < 8; line++, q += 8) {
        for (i = 0; i < 8; i++, t += 4) {
            q[i] = (p[t[0]] | p[t[1]] << 8 | p[t[2]] << 16 | p[t[3]] << 24) | bank;
        }
        sq_flush(q);
    }
    sq_unlock();
#ifdef DIAG
    {
        const volatile u32* v = (const volatile u32*)(atlas_at(a) + VQ_BOOK + n * 256);
        for (t = twiddle, i = 0; i < 64 && v[i] == ((p[t[0]] | p[t[1]] << 8 | p[t[2]] << 16 | p[t[3]] << 24) | bank); i++, t += 4) {
        }
        diag.tile++;
        if (i < 64) diag_bad(&diag.tile_bad);
    }
#endif
}

/* the same from a record of the packed tiles, straight into video memory */
static inline __attribute__((always_inline)) u32 spread(u32 c) {
    c |= c << 8;
    return c | c << 16;
}

void vb_tile_packed(u32 a, u32 n, const u8* record, u32 sub) {
    /* four dots of a bit each: FF where it is 1 */
    static const u32 mask[16] = { 0, 0xFF, 0xFF00, 0xFFFF, 0xFF0000, 0xFF00FF, 0xFFFF00, 0xFFFFFF, 0xFF000000, 0xFF0000FF, 0xFF00FF00,
                                  0xFF00FFFF, 0xFFFF0000, 0xFFFF00FF, 0xFFFFFF00, 0xFFFFFFFF };
    u32 bank = sub * 0x40404040u, form = record[0] & 3, there = record[1] | record[2] << 8, i, ways = 0;
    u32* q = (u32*)sq_lock((void*)(0x11000000 | ((atlas_at(a) + VQ_BOOK + n * 256) & 0x7FFFFF)));
    const u8 *p = record + 3, *c;
    __builtin_prefetch(record + 32);
    atlas_stale[a] = 3;
    if (form) {
        u32 at = 0;
        for (i = there; i; at++) {      /* a byte for every four squares */
            if (!(at & 3)) {
                ways |= *p++ << at * 2;
            }
            i &= i - 1;
        }
    }
    c = p;
    p += form < 2 ? (record[0] >> 4) + 1 : 0;
#define FOUR(v) (own[(v) & 3] | own[(v) >> 2 & 3] << 8 | own[(v) >> 4 & 3] << 16 | own[(v) >> 6] << 24 | bank)
    /* sixteen squares of 4x4 dots, two to a store queue */
    for (i = 0; i < 16; i++, q += 4, there >>= 1) {
        if (!(there & 1)) {
            q[0] = q[1] = q[2] = q[3] = bank;
        } else if (form == 0) {
            const u8* own = c;
            u32 v0 = p[0], v1 = p[1], v2 = p[2], v3 = p[3];
            q[0] = FOUR(v0); q[1] = FOUR(v1); q[2] = FOUR(v2); q[3] = FOUR(v3);
            p += 4;
        } else {
            u32 way = ways & 3;
            ways >>= 2;
            if (way == WAY_ONE) {
                u32 v = *p++;
                q[0] = q[1] = q[2] = q[3] = spread(form == 1 ? c[v] : v) | bank;
            } else if (way == WAY_TWO) {
                u32 x, y, v0, v1;
                if (form == 1) {
                    x = c[p[0] & 15]; y = c[p[0] >> 4]; p++;
                } else {
                    x = p[0]; y = p[1]; p += 2;
                }
                y = spread(x ^ y);
                x = spread(x) | bank;
                v0 = p[0]; v1 = p[1]; p += 2;
                q[0] = x ^ (mask[v0 & 15] & y); q[1] = x ^ (mask[v0 >> 4] & y);
                q[2] = x ^ (mask[v1 & 15] & y); q[3] = x ^ (mask[v1 >> 4] & y);
            } else if (way == WAY_FOUR) {
                u32 own[4], v0, v1, v2, v3;
                if (form == 1) {
                    own[0] = c[p[0] & 15]; own[1] = c[p[0] >> 4]; own[2] = c[p[1] & 15]; own[3] = c[p[1] >> 4]; p += 2;
                } else {
                    own[0] = p[0]; own[1] = p[1]; own[2] = p[2]; own[3] = p[3]; p += 4;
                }
                v0 = p[0]; v1 = p[1]; v2 = p[2]; v3 = p[3]; p += 4;
                q[0] = FOUR(v0); q[1] = FOUR(v1); q[2] = FOUR(v2); q[3] = FOUR(v3);
            } else if (form == 1) {
#define PAIRS(a, b) (c[(a) & 15] | c[(a) >> 4] << 8 | c[(b) & 15] << 16 | c[(b) >> 4] << 24 | bank)
                u32 v0 = p[0], v1 = p[1], v2 = p[2], v3 = p[3];
                q[0] = PAIRS(v0, v1); q[1] = PAIRS(v2, v3);
                v0 = p[4]; v1 = p[5]; v2 = p[6]; v3 = p[7];
                q[2] = PAIRS(v0, v1); q[3] = PAIRS(v2, v3);
                p += 8;
            } else {
#define SIX(v) (((v) & 63) | ((v) >> 6 & 63) << 8 | ((v) >> 12 & 63) << 16 | (v) >> 18 << 24 | bank)
                u32 k;
                for (k = 0; k < 4; k++, p += 3) {
                    u32 v = p[0] | p[1] << 8 | p[2] << 16;
                    q[k] = SIX(v);
                }
            }
        }
        if (i & 1) {
            sq_flush(q - 4);
        }
    }
    sq_unlock();
#ifdef DIAG
    {
        /* what video memory has, against the same record unpacked the slow way */
        static u8 want[256];
        const volatile u32* v = (const volatile u32*)(atlas_at(a) + VQ_BOOK + n * 256);
        u32 k;
        packed_dots(record, want);
        for (k = 0; k < 64 && v[k] == ((want[k * 4] | want[k * 4 + 1] << 8 | want[k * 4 + 2] << 16 | (u32)want[k * 4 + 3] << 24) | bank); k++) {
        }
        diag.tile++;
        diag.packed++;
        if (k < 64) diag_bad(&diag.tile_bad);
    }
#endif
}

void vb_palette(u32 a, u32 sub, const u16* c) {
    atlas_stale[a] = 3;
    u32* q = (u32*)sq_lock((void*)(0x11000000 | ((atlas_at(a) + sub * 512) & 0x7FFFFF)));
    s32 line, i, n = 0;
    for (line = 0; line < 16; line++, q += 8) {
        for (i = 0; i < 8; i += 2, n++) {
            u32 v = n ? argb(c[n]) : 0;
            q[i] = q[i + 1] = v << 16 | v;
        }
        sq_flush(q);
    }
    sq_unlock();
#ifdef DIAG
    {
        const volatile u32* p = (const volatile u32*)(atlas_at(a) + sub * 512);
        for (n = 0; n < 64; n++) {
            u32 v = n ? argb(c[n]) : 0;
            if (p[n * 2] != (v << 16 | v)) break;
        }
        diag.pal++;
        if (n < 64) diag_bad(&diag.pal_bad);
    }
#endif
}

void vb_begin(u32 zx, u32 zy, u16 back) {
    draw_start = timer_us_gettime64();
    if (pvr_wait_ready() < 0) {
        if (++stuck == 20) {
            snprintf(crash_text[0], 48, "GPU STUCK frame %u quads %u cut %u", hw_frame, quads_sent, quads_cut);
            snprintf(crash_text[1], 48, "vertex %x %x %x", (u32)PVR_GET(PVR_TA_VERTBUF_START), (u32)PVR_GET(PVR_TA_VERTBUF_POS), (u32)PVR_GET(PVR_TA_VERTBUF_END));
            snprintf(crash_text[2], 48, "tables %x %x %x", (u32)PVR_GET(PVR_TA_OPB_START), (u32)PVR_GET(PVR_TA_OPB_POS) << 2, (u32)PVR_GET(PVR_TA_OPB_END));
            printf("FATAL %s, %s, %s\n", crash_text[0], crash_text[1], crash_text[2]);
            crash_screen();
        }
    } else {
        stuck = 0;
    }
    wait_us = timer_us_gettime64() - draw_start;
    quads_sent = 0;
    scale_x = pic_w / 384.0f * 64.0f / zx;
    scale_y = pic_h / 224.0f * 64.0f / zy;
    last_state = ~0u;
    pvr_set_bg_color((back & 31) / 31.0f, (back >> 5 & 31) / 31.0f, (back >> 10 & 31) / 31.0f);
    pvr_scene_begin();
    over = 0;
    list_open = 0;
}

static void header_make(pvr_sprite_hdr_t* hdr, u32 list, u32 format, u32 size, u32 mem) {
    pvr_sprite_cxt_t cx;
    pvr_sprite_cxt_txr(&cx, list, format, size, size, (pvr_ptr_t)mem, PVR_FILTER_NONE);
    cx.gen.culling = PVR_CULLING_NONE;
    if (list == PVR_LIST_OP_POLY) {
        cx.depth.comparison = PVR_DEPTHCMP_GEQUAL;  /* as in the punch through list: of two at one depth, the later */
    }
    if (list == PVR_LIST_TR_POLY) {
        cx.blend.src = PVR_BLEND_DESTCOLOR;     /* the scanlines: the picture times the texture */
        cx.blend.dst = PVR_BLEND_ZERO;
    }
    pvr_sprite_compile(hdr, &cx);
}

static void header_send(const pvr_sprite_hdr_t* hdr) {
    pvr_sprite_hdr_t* out = (pvr_sprite_hdr_t*)pvr_dr_target(dr);
    *out = *hdr;
    pvr_dr_commit(out);
}

static void header(u32 state, u32 list, u32 format, u32 size, u32 mem) {
    pvr_sprite_hdr_t hdr;
    if (state == last_state) {
        return;
    }
    last_state = state;
    header_make(&hdr, list, format, size, mem);
    header_send(&hdr);
}

#define ATLAS_FORMAT (PVR_TXRFMT_ARGB1555 | PVR_TXRFMT_VQ_ENABLE | PVR_TXRFMT_TWIDDLED)

static void headers_init(void) {
    u32 i;
    for (i = 0; i < ATLASES; i++) {
        header_make(&atlas_hdr[0][i], PVR_LIST_OP_POLY, ATLAS_FORMAT, 512, atlas_at(i));
        header_make(&atlas_hdr[1][i], PVR_LIST_PT_POLY, ATLAS_FORMAT, 512, atlas_at(i));
    }
    for (i = 0; i < 32; i++) {
        header_make(&char_hdr[i], PVR_LIST_PT_POLY, PVR_TXRFMT_PAL4BPP | PVR_TXRFMT_4BPP_PAL(i) | PVR_TXRFMT_TWIDDLED, 8, (u32)char_mem);
    }
}

void vb_layer(u32 holes) {
    holes |= setup.smooth;      /* 1280 across has no video memory left for the opaque list: all goes in one */
    if (list_open && holes && layer == PVR_LIST_PT_POLY) {
        return;
    }
    if (list_open) {
        pvr_dr_finish();
        pvr_list_finish();
    }
    layer = holes ? PVR_LIST_PT_POLY : PVR_LIST_OP_POLY;
    pvr_list_begin(layer);
    pvr_dr_init(&dr);
    list_open = 1;
    last_state = ~0u;
}

/* Each order is a little nearer than the one before by the same proportion, 0.27%, and a shaded part by half of that: as the
   orders were, 1/1024 apart, the console did not always tell a part from the strip under it. Up to 64000 */
static float depth(u32 halves) {
    static union { float f; u32 i; } step[512];
    union { float f; u32 i; } z;
    if (step[0].f == 0) {
        u32 i;
        for (i = 0; i < 512; i++) {
            step[i].f = powf(2, i / 512.0f);
        }
    }
    halves = halves < 8190 ? halves : 8190;
    z.i = step[halves & 511].i + (halves >> 9 << 23);
    return z.f;
}

static void quad(float l, float t, float r, float b, float z, float u0, float v0, float u1, float v1) {
    pvr_sprite_txr_t* v = (pvr_sprite_txr_t*)pvr_dr_target(dr);
    float* o;
    v->flags = PVR_CMD_VERTEX_EOL;
    l *= across; r *= across;
    v->ax = l; v->ay = b; v->az = z;
    v->bx = l; v->by = t; v->bz = z;
    v->cx = r;
    pvr_dr_commit(v);
    o = (float*)pvr_dr_target(dr);
    o[0] = t; o[1] = z; o[2] = r; o[3] = b;
    ((u32*)o)[4] = 0;
    ((u32*)o)[5] = PVR_PACK_16BIT_UV(u0, v1);
    ((u32*)o)[6] = PVR_PACK_16BIT_UV(u0, v0);
    ((u32*)o)[7] = PVR_PACK_16BIT_UV(u1, v0);
    pvr_dr_commit(o);
}

void vb_part(u32 a, u32 n, u32 top, u32 lines, s32 x, s32 y, s32 w, s32 h, u32 flip, u32 order, s32 l, s32 t, s32 r, s32 b) {
    u32 at = twiddle[n];            /* the same order for tiles in an atlas as for pixels in a tile */
    float u0 = (at & 15) / 16.0f, v0 = ((at >> 4) * 16 + top) / 256.0f, du = 1 / 16.0f, dv = lines / 256.0f, z = depth(order * 2);
    if (quads_sent + (train_on ? 1200 : 600) >= quads_room) {      /* the last 600 are for the text */
        quads_cut++;
        return;
    }
    quads_sent++;
    if (a != last_state) {
        last_state = a;
        header_send(&atlas_hdr[layer == PVR_LIST_PT_POLY][a]);
    }
    if (flip & FLIP_X) {
        u0 += du; du = -du;
    }
    if (flip & FLIP_Y) {
        v0 += dv; dv = -dv;
    }
    if (l != x || t != y || r != x + w || b != y + h) {
        du /= w; dv /= h;
        quad(pic_x + l * scale_x, pic_y + t * scale_y, pic_x + r * scale_x, pic_y + b * scale_y, depth(order * 2 + 1),
             u0 + (l - x) * du, v0 + (t - y) * dv, u0 + (r - x) * du, v0 + (b - y) * dv);
        return;
    }
    quad(pic_x + x * scale_x, pic_y + y * scale_y, pic_x + (x + w) * scale_x, pic_y + (y + h) * scale_y, z, u0, v0, u0 + du, v0 + dv);
}

void vb_strip(u32 a, u32 row, u32 col, u32 cols, u32 top, u32 lines, s32 x, s32 y, u32 flip, u32 order) {
    float u0 = col / 16.0f, du = cols / 16.0f, v0 = (row * 16 + top) / 256.0f, dv = lines / 256.0f, z = depth(order * 2);
    if (quads_sent + (train_on ? 1200 : 600) >= quads_room) {
        quads_cut++;
        return;
    }
    quads_sent++;
    if (a != last_state) {
        last_state = a;
        header_send(&atlas_hdr[layer == PVR_LIST_PT_POLY][a]);
    }
    if (flip & FLIP_X) {
        u0 += du; du = -du;
    }
    if (flip & FLIP_Y) {
        v0 += dv; dv = -dv;
    }
    quad(pic_x + x * scale_x, pic_y + y * scale_y, pic_x + (x + (s32)cols * 16) * scale_x, pic_y + (y + (s32)lines) * scale_y, z, u0, v0, u0 + du, v0 + dv);
}

void vb_quad(u32 a, u32 n, u32 top, u32 lines, s32 x, s32 y, s32 w, s32 h, u32 flip, u32 order) {
    vb_part(a, n, top, lines, x, y, w, h, flip, order, x, y, x + w, y + h);
}

void vb_char(u32 no, const u16* p) {
    static u16 out[16] __attribute__((aligned(32)));
    s32 i, t, x, y;
    for (i = 0; i < 16; i++) {
        u32 v = 0;
        for (t = 0; t < 4; t++) {
            x = twiddle[i * 4 + t] & 15;
            y = twiddle[i * 4 + t] >> 4;
            v |= (p[y * 4 + x / 2] >> (x & 1 ? 4 : 0) & 15) << (4 * t);
        }
        out[i] = v;
    }
    pvr_txr_load(out, (pvr_ptr_t)((u32)char_mem + no * 32), 32);
    chars_stale[no] = 3;
}

void vb_char_palette(u32 pal, const u16* c) {
    s32 i;
    for (i = 0; i < 16; i++) {
        pvr_set_pal_entry(pal * 16 + i, i ? argb(c[i]) : 0);
    }
}

void vb_char_quad(u32 no, u32 pal, s32 x, s32 y, u32 flip) {
    const float sx = pic_w / 384.0f, sy = pic_h / 224.0f;     /* the text does not zoom */
    float u0 = flip & FLIP_X ? 1 : 0, v0 = flip & FLIP_Y ? 1 : 0;
    if (quads_sent + 50 >= quads_room) {
        quads_cut++;
        return;
    }
    quads_sent++;
    if (last_state != (0x10000 | no << 5 | pal)) {
        pvr_sprite_hdr_t hdr = char_hdr[pal];
        last_state = 0x10000 | no << 5 | pal;
        hdr.mode3 += no * 32 >> 3;          /* the texture's address, in steps of 8 bytes */
        header_send(&hdr);
    }
    quad(pic_x + x * sx, pic_y + y * sy, pic_x + (x + 8) * sx, pic_y + (y + 8) * sy, 100000.0f, u0, v0, 1 - u0, 1 - v0);
}

/* ---- over the picture: the training mode's rectangles and letters */

static pvr_ptr_t letter_mem;
static pvr_sprite_hdr_t letter_hdr, fill_hdr;

static void letters_load(void) {
    static u16 out[TRAIN_GLYPHS][16] __attribute__((aligned(32)));
    u8 dots[64];
    u32 c, i;
    pvr_sprite_cxt_t cx;
    letter_mem = pvr_mem_malloc(sizeof(out));
    if (!letter_mem) {
        plat_fatal("video memory for the letters");
    }
    for (c = 0; c < TRAIN_GLYPHS; c++) {
        train_glyph(c, dots);
        for (i = 0; i < 64; i++) {
            out[c][i / 4] |= dots[(twiddle[i] >> 4) * 8 + (twiddle[i] & 15)] << i % 4 * 4;
        }
    }
    pvr_txr_load(out, letter_mem, sizeof(out));
    pvr_set_pal_entry(32 * 16, 0);              /* after the 32 palettes of the text layer */
    pvr_set_pal_entry(32 * 16 + 1, 0xFFFF);
    pvr_set_pal_entry(32 * 16 + 2, 0x8000);
    header_make(&letter_hdr, PVR_LIST_PT_POLY, PVR_TXRFMT_PAL4BPP | PVR_TXRFMT_4BPP_PAL(32) | PVR_TXRFMT_TWIDDLED, 8, (u32)letter_mem);
    pvr_sprite_cxt_col(&cx, PVR_LIST_PT_POLY);
    cx.gen.culling = PVR_CULLING_NONE;
    pvr_sprite_compile(&fill_hdr, &cx);
}

static void over_quad(pvr_sprite_hdr_t* hdr, s32 l, s32 t, s32 r, s32 b, u32 rgb) {
    const float sx = pic_w / 384.0f, sy = pic_h / 224.0f;
    if (quads_sent + 50 >= quads_room) {
        quads_cut++;
        return;
    }
    quads_sent++;
    last_state = ~0u;
    hdr->argb = 0xFF000000 | rgb;
    header_send(hdr);
    quad(pic_x + l * sx, pic_y + t * sy, pic_x + r * sx, pic_y + b * sy, 110000.0f + over++ * 32, 0, 0, 1, 1);
}

void vb_fill(s32 l, s32 t, s32 r, s32 b, u32 rgb) {
    over_quad(&fill_hdr, l, t, r, b, rgb);
}

void vb_glyph(u32 c, s32 x, s32 y, u32 rgb) {
    pvr_sprite_hdr_t hdr = letter_hdr;
    hdr.mode3 += c * 32 >> 3;
    over_quad(&hdr, x, y, x + 8, y + 8, rgb);
}

/* what sticks out of the picture goes under a black frame */
static void frame_draw(void) {
    pvr_sprite_cxt_t cx;
    pvr_sprite_hdr_t hdr, *out;
    if (size_now == SIZE_FULL && !setup.move_x && !setup.move_y) {
        return;
    }
    pvr_sprite_cxt_col(&cx, PVR_LIST_PT_POLY);
    cx.gen.culling = PVR_CULLING_NONE;
    pvr_sprite_compile(&hdr, &cx);
    hdr.argb = 0xFF000000;
    out = (pvr_sprite_hdr_t*)pvr_dr_target(dr);
    *out = hdr;
    pvr_dr_commit(out);
    quad(0, 0, 1280, pic_y, 200000.0f, 0, 0, 0, 0);
    quad(0, pic_y + pic_h, 1280, lines_out, 200000.0f, 0, 0, 0, 0);
    if (pic_x > 0) {
        quad(0, 0, pic_x, lines_out, 200000.0f, 0, 0, 0, 0);
    }
    if (pic_x + pic_w < 1280) {
        quad(pic_x + pic_w, 0, 1280, lines_out, 200000.0f, 0, 0, 0, 0);
    }
}

static s32 loading;             /* say so over the picture */

static void loading_draw(void) {
    static u16 pic[16 * 128] __attribute__((aligned(32)));
    static pvr_ptr_t mem;
    s32 i;
    if (!mem) {
        mem = pvr_mem_malloc(sizeof(pic));
        if (!mem) {
            return;
        }
        minifont_draw_str(pic + 4, 128, "NOW LOADING...");
        for (i = 0; i < 16 * 128; i++) {
            pic[i] = pic[i] ? 0xFFFF : 0x8000;
        }
        pvr_txr_load(pic, mem, sizeof(pic));
    }
    pvr_sprite_cxt_t cx;
    pvr_sprite_hdr_t hdr, *out;
    last_state = ~0u;
    pvr_sprite_cxt_txr(&cx, PVR_LIST_PT_POLY, PVR_TXRFMT_ARGB1555 | PVR_TXRFMT_NONTWIDDLED, 128, 16, mem, PVR_FILTER_NONE);
    cx.gen.culling = PVR_CULLING_NONE;
    pvr_sprite_compile(&hdr, &cx);
    out = (pvr_sprite_hdr_t*)pvr_dr_target(dr);
    *out = hdr;
    pvr_dr_commit(out);
    quad(940, lines_out * 0.88f, 940 + 256, lines_out * 0.88f + 16 * lines_out / 480, 260000.0f, 0, 0, 1, 1);
}

#ifdef DIAG
static void diag_draw(void) {
    static pvr_ptr_t mem;
    u16* pic;                   /* written in video memory: main memory is short of room */
    pvr_sprite_cxt_t cx;
    pvr_sprite_hdr_t hdr, *out;
    char s[4][40];
    s32 i;
    if (!mem && !(mem = pvr_mem_malloc(64 * 256 * 2))) {
        plat_fatal("video memory for DIAG");
    }
    pic = (u16*)mem;
    if (hw_frame % 30 == 0) {
        for (i = 0; i < 64 * 256; i++) pic[i] = diag.first ? 0x9000 : 0x0200;
        snprintf(s[0], 32, "DISC %u BAD %u/%u", diag.disc, diag.disc_bad, diag.disc_twice);
        snprintf(s[1], 32, "SND %u BAD %u REG %u BAD %u", diag.wave, diag.wave_bad, diag.reg / 1000, diag.reg_bad);
        snprintf(s[2], 32, "TEX %u NEW %u BAD %u PAL %u SP %u", diag.tile, diag.packed, diag.tile_bad, diag.pal_bad, diag.spare_bad);
        snprintf(s[3], 32, "F%u 1ST %u LATE %u AGAIN %u LOST %u", hw_frame, diag.first, sound_stats.late, sound_stats.again, sound_stats.lost + video_stats.lost);
        for (i = 0; i < 4; i++) minifont_draw_str(pic + i * 16 * 256, 256, s[i]);
    }
    last_state = ~0u;
    pvr_sprite_cxt_txr(&cx, PVR_LIST_PT_POLY, PVR_TXRFMT_RGB565 | PVR_TXRFMT_NONTWIDDLED, 256, 128, mem, PVR_FILTER_NONE);
    cx.gen.culling = PVR_CULLING_NONE;
    pvr_sprite_compile(&hdr, &cx);
    out = (pvr_sprite_hdr_t*)pvr_dr_target(dr);
    *out = hdr;
    pvr_dr_commit(out);
    quad(100, lines_out * 0.62f, 100 + 256 * 3, lines_out * 0.62f + 64 * lines_out / 480 * 2, 250000.0f, 0, 0, 1, 0.5f);
}
#endif

#ifdef PERF
/* PERF=1: a strip at the foot of the screen with the times of the last second, and a bar code of this very frame that
 * ../tools/perfread.py reads from a recording: 4 rows of 40 cells, the first one fixed, then 8 bit numbers, high bit first */
static struct {
    u32 prep, draw, wait, game, gpu, start;     /* us */
    u32 late, no_time, no_page, shown;
} perf, perf_worst;

static void perf_draw(void) {
    static u16 bars[64 * 8] __attribute__((aligned(32))), text[512 * 16] __attribute__((aligned(32)));
    static pvr_ptr_t bars_mem[4], text_mem;
    static u32 turn, late, no_time, no_page, second;
    pvr_sprite_cxt_t cx;
    pvr_sprite_hdr_t hdr, *out;
    pvr_stats_t st;
    char s[80];
    u32 v[15], i, k;
    if (!text_mem) {
        text_mem = pvr_mem_malloc(sizeof(text));
        for (i = 0; i < 4; i++) {
            bars_mem[i] = pvr_mem_malloc(sizeof(bars));
        }
        if (!text_mem || !bars_mem[3]) {
            plat_fatal("video memory for PERF");
        }
    }
    pvr_get_stats(&st);
    perf.gpu = st.rnd_last_time / 1000;
    perf.prep = draw_start - perf_from;
    perf.start = perf_from - vblank;
    perf.wait = wait_us;
    perf.shown++;
#define WORST(f) perf_worst.f = perf.f > perf_worst.f ? perf.f : perf_worst.f
    WORST(prep); WORST(draw); WORST(gpu); WORST(game);
    v[0] = hw_frame >> 8;
    v[1] = hw_frame;
    v[2] = (perf.late - late < 15 ? perf.late - late : 15) << 4 | (video_stats.no_time - no_time < 15 ? video_stats.no_time - no_time : 15);
    v[3] = (video_stats.no_page - no_page < 15 ? video_stats.no_page - no_page : 15) << 4 | (video_stats.page >> 8 & 15);
    v[4] = video_stats.page;
    v[5] = perf.prep / 100;
    v[6] = perf.draw / 100;             /* of the picture before */
    v[7] = perf.game / 20;
    v[8] = perf.gpu / 100;
    v[9] = video_stats.tiles / 2;
    v[10] = tour_mode ? tour_match + 1 : perf.wait / 100;
    v[11] = perf.start / 100;
    /* why a frame began late, in 0.2 ms: until the wait for the blank was left, and from there until the pads were read */
    v[12] = (began_us / 200 < 15 ? began_us / 200 : 15) << 4 | (pads_us / 200 < 15 ? pads_us / 200 : 15);
    v[13] = G_No1 << 4 | (G_No2 & 15);
    v[14] = 0x5A;
    late = perf.late;
    no_time = video_stats.no_time;
    no_page = video_stats.no_page;
    for (i = 0; i < 15; i++) {
        v[i] = v[i] > 255 && i >= 5 && i != 13 ? 255 : v[i] & 255;
        v[14] ^= i < 14 ? v[i] : 0;
    }
    for (i = 0; i < 40; i++) {
        bars[i] = i & 1 ? 0 : 0xFFFF;
        for (k = 0; k < 3; k++) {
            bars[(k + 1) * 64 + i] = v[k * 5 + i / 8] >> (7 - i % 8) & 1 ? 0xFFFF : 0;
        }
    }
    turn = (turn + 1) & 3;
    pvr_txr_load(bars, bars_mem[turn], sizeof(bars));
    if (hw_frame - second >= 60) {
        snprintf(s, 64, "FPS%3u PREP%2u.%u DRAW%2u.%u GPU%2u.%u GAME%2u.%u L%u T%u P%u LAG%u.%02u", perf.shown * 60 / (hw_frame - second), perf_worst.prep / 1000, perf_worst.prep / 100 % 10,
                 perf_worst.draw / 1000, perf_worst.draw / 100 % 10, perf_worst.gpu / 1000, perf_worst.gpu / 100 % 10, perf_worst.game / 1000, perf_worst.game / 100 % 10, perf.late - perf_worst.late,
                 video_stats.no_time - perf_worst.no_time, video_stats.no_page - perf_worst.no_page, lag_count ? lag_sum / lag_count : 0, lag_count ? lag_sum * 100 / lag_count % 100 : 0);
        lag_sum = lag_count = 0;
        if (tour_mode && (G_No1 != 2 || (hw_frame / 60 & 3) == 0)) {
            tour_name(s);
        }
        memset(text, 0, sizeof(text));
        minifont_draw_str(text, 512, s);
        pvr_txr_load(text, text_mem, sizeof(text));
        memset(&perf_worst, 0, sizeof(perf_worst));
        perf_worst.late = perf.late;
        perf_worst.no_time = video_stats.no_time;
        perf_worst.no_page = video_stats.no_page;
        perf.shown = 0;
        second = hw_frame;
    }
    for (i = 0; i < 2; i++) {
        const float line = lines_out / 480.0f;
        last_state = ~0u;
        pvr_sprite_cxt_txr(&cx, PVR_LIST_PT_POLY, PVR_TXRFMT_RGB565 | PVR_TXRFMT_NONTWIDDLED, i ? 512 : 64, i ? 16 : 8, i ? text_mem : bars_mem[turn], PVR_FILTER_NONE);
        cx.gen.culling = PVR_CULLING_NONE;
        pvr_sprite_compile(&hdr, &cx);
        out = (pvr_sprite_hdr_t*)pvr_dr_target(dr);
        *out = hdr;
        pvr_dr_commit(out);
        if (i) {
            if (lines_out == 240) {     /* the letters need as many lines as they have */
                quad(0, 212, 1024, 224, 250000.0f, 0, 2 / 16.0f, 1, 14 / 16.0f);
            } else {
                quad(0, 432, 1024, 448, 250000.0f, 0, 0, 1, 1);
            }
        } else {
            quad(0, 448 * line, 1280, 480 * line, 250000.0f, 0, 0, 40 / 64.0f, 0.5f);
        }
    }
}
#endif

void vb_end(void) {
    u32 scan = scanlines && lines_out == 480 && size_now != SIZE_FULL;
    frame_draw();
    if (loading) {
        loading_draw();
    }
#ifdef DIAG
    diag_draw();
#endif
#ifdef PERF
    perf_draw();
#endif
    pvr_dr_finish();
    pvr_list_finish();
    if (scan) {
        pvr_list_begin(PVR_LIST_TR_POLY);
        pvr_dr_init(&dr);
        last_state = ~0u;
        header(0x20000, PVR_LIST_TR_POLY, PVR_TXRFMT_RGB565 | PVR_TXRFMT_NONTWIDDLED, 8, (u32)scan_mem);
        quad(0, 0, 1280, 480, 300000.0f, 0, 0, 160, 60);
        pvr_dr_finish();
        pvr_list_finish();
    }
    pvr_scene_finish();
    scenes_sent++;
}

/* the compressed graphics, from the disc */
static file_t disc_file[2] = { FILEHND_INVALID, FILEHND_INVALID };
static void disc_read(file_t* file, const char* name, u32 ofs, void* dst, u32 bytes) {
    s32 tries;
    for (tries = 0; tries < 5; tries++) {
        if (*file == FILEHND_INVALID) {
            *file = fs_open(name, O_RDONLY);
        }
        if (*file != FILEHND_INVALID && fs_seek(*file, ofs, SEEK_SET) == (off_t)ofs && fs_read(*file, dst, bytes) == (ssize_t)bytes) {
#ifdef DIAG
            if (file == &disc_file[FILE_GFX]) {
                diag.disc += tries == 0;
                if (diag_sum(dst) != diag_sums[ofs / GFX_PAGE]) {
                    diag_bad(tries ? &diag.disc_twice : &diag.disc_bad);
                    if (tries < 3) continue;
                }
            }
#endif
            return;
        }
        if (*file != FILEHND_INVALID) {
            fs_close(*file);
            *file = FILEHND_INVALID;
        }
    }
    plat_fatal(name);
}

static u32 disc_us, disc_pages;
static const char* const disc_name[2] = { "/cd/GFX.BIN", "/cd/CGCHAR.BIN" };

void vb_page_read(u32 page, u32 count, u8* const* dst) {
    uint64_t t = timer_us_gettime64();
    for (disc_pages += count; count; count--, page++) {
        disc_read(&disc_file[FILE_GFX], disc_name[FILE_GFX], page * GFX_PAGE, *dst++, GFX_PAGE);
    }
    disc_us += timer_us_gettime64() - t;
}

void plat_cg_read(u32 ofs, void* dst, u32 bytes) {
    uint64_t t = timer_us_gettime64();
    disc_read(&disc_file[FILE_CGCHAR], disc_name[FILE_CGCHAR], ofs, dst, bytes);
    disc_us += timer_us_gettime64() - t;
    disc_pages++;
}

/* load.c's readings, in a thread of the same priority: the drive writes to memory by itself, and the thread only looks
 * now and then whether it has finished. The files are never used by both threads: load_wait comes before. */
static JOB reading;
static volatile s32 reading_done = 1;
static semaphore_t reading_go = SEM_INITIALIZER(0);
static u32 ahead_pages;

static void* disc_thread(void* arg) {
    for (;;) {
        u32 i;
        sem_wait(&reading_go);
        for (i = 0; i < reading.count; i++) {
            disc_read(&disc_file[reading.file], disc_name[reading.file], (reading.page + i) * GFX_PAGE, reading.to[i], GFX_PAGE);
        }
        reading_done = 1;
    }
    return arg;
}

void lb_start(const JOB* job) {
    reading = *job;
    reading_done = 0;
    ahead_pages += job->count;
    sem_signal(&reading_go);
}

s32 lb_done(void) {
    return reading_done;
}

void plat_loading(u32 readings) {
    if (readings == 6) {        /* a tenth of a second: shorter waits are not worth a word */
        loading = 1;
        while (!video_draw()) {
        }
        loading = 0;
    }
}

void lb_wait(void) {
    uint64_t t = timer_us_gettime64();
    while (!reading_done) {
        thd_pass();
    }
    disc_us += timer_us_gettime64() - t;
}

void plat_fighter(u32 group) {
    video_fighter(group);
    sound_fighter(group);
}

/* ---- sound: sound.c's back end on the AICA. Its ARM processor sleeps; the registers are written from here */

static u32 sound_us, sound_max;

void sb_write(u32 channel, u32 reg, u32 value) {
    g2_fifo_wait();
    g2_write_32(0xA0700000 + channel * 0x80 + reg, value);
#ifdef DIAG
    g2_fifo_wait();
    diag.reg++;
    {
        u32 wrong = (g2_read_32(0xA0700000 + channel * 0x80 + reg) ^ value) & (reg ? 0xFFFF : 0x7FFF);
        /* the chip takes back the key bit of a sound that does not loop when it is over: that is not an error */
        if (wrong && !(!reg && wrong == 0x4000 && (value & 0x4000) && !(value & 0x200))) diag_bad(&diag.reg_bad);
    }
#endif
}

s32 sb_keyed(u32 channel) {
    g2_fifo_wait();
    return g2_read_32(0xA0700000 + channel * 0x80) >> 14 & 1;
}

void sb_settle(void) {
    g2_fifo_wait();
    timer_spin_delay_us(50);            /* two samples */
}

u32 sb_time(void) {
    return timer_us_gettime64();
}

void sb_load(u32 at, const u8* src, u32 bytes) {
    spu_memload_sq(at, (void*)src, bytes);
#ifdef DIAG
    u32 i;
    g2_fifo_wait();
    for (i = 0; i + 4 <= bytes && g2_read_32(0xA0800000 + at + i) == *(const u32*)(src + i); i += 4) {
    }
    diag.wave++;
    if (i + 4 <= bytes) diag_bad(&diag.wave_bad);
#endif
}

void hw_sound_code(u32 code) {
    sound_code(code);
}

void plat_sound(void) {
    uint64_t t = timer_us_gettime64();
    sound_tick();
    sound_us = timer_us_gettime64() - t;
    sound_max = sound_us > sound_max ? sound_us : sound_max;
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
    if (force_hands_off) {
        io[0] = io[1] = io[2] = 0xFFFF;
        return;
    }
    io[0] = ~now[3];
    io[1] = ~(now[2] << 8 | now[1]);
    io[2] = ~now[4];
}
#else
#define TRIGGER 160     /* of 255 */
/* X Y L punches, A B R kicks, unless the menu says otherwise; Start starts, both triggers and Start is a coin. The arcade stick has Z for L and C for R; it
 * has no triggers, and Flycast says that they are at 128. */

/* A pad is a player's for as long as the console is on: if it goes, the other does not take its place. One in a port that is
 * nobody's is for the first player without a pad, so that it may be moved to another port */
static cont_state_t* player_pad(s32 n) {
    static s8 port[2] = { -1, -1 };
    maple_device_t* dev;
    s32 p;
    if (port[n] < 0 || !(dev = maple_enum_dev(port[n], 0)) || !(dev->info.functions & MAPLE_FUNC_CONTROLLER)) {
        pads_gone |= port[n] >= 0 ? 1 << n : 0;
        for (p = 0; p < MAPLE_PORT_COUNT; p++) {
            dev = maple_enum_dev(p, 0);
            if (dev && dev->info.functions & MAPLE_FUNC_CONTROLLER && p != port[!n]) {
                port[n] = p;
                break;
            }
        }
        if (p == MAPLE_PORT_COUNT) {
            return 0;
        }
    }
    pads_gone &= ~(1 << n);
    return (cont_state_t*)maple_dev_status(dev);
}

static void read_controls(u16* io) {
    static const u8 lk[2] = { 0x08, 0x10 }, mk[2] = { 0x04, 0x20 };
    /* Both triggers and Start: let go, they are a coin, a short pulse, because the game takes a switch held for 50 frames
     * for a stuck one. Left or right meanwhile change the size of the picture, up or down the scanlines, and no coin.
     * Each coin needs the triggers pressed again: one that is stuck must not make a coin of every Start,
     * and then Start alone must still be Start. */
    static u8 held[2], used[2], pulse[2], pad[2], armed[2];
    u32 sys = 0, p[2] = { 0, 0 }, kicks = 0;
    s32 n;
    for (n = 0; n < 2; n++) {
        cont_state_t* c = player_pad(n);
        s32 reach = stick_reach[setup.stick];           /* 255: never */
        if (!c) {
            continue;
        }
        if (c->buttons & CONT_DPAD_UP || c->joyy < -reach) p[n] |= 1;
        if (c->buttons & CONT_DPAD_DOWN || c->joyy > reach) p[n] |= 2;
        if (c->buttons & CONT_DPAD_LEFT || c->joyx < -reach) p[n] |= 4;
        if (c->buttons & CONT_DPAD_RIGHT || c->joyx > reach) p[n] |= 8;
        /* no lever goes both ways at once, and the game was not made for it: none of the two */
        if ((p[n] & 3) == 3) p[n] &= ~3;
        if ((p[n] & 12) == 12) p[n] &= ~12;
        if (pulse[n]) {
            pulse[n]--;
            sys |= 0x100 << n;
        }
        s32 left = c->ltrig > TRIGGER || c->buttons & CONT_Z, right = c->rtrig > TRIGGER || c->buttons & CONT_C;
        if (!left || !right) {
            armed[n] = 1;
        }
        if (c->buttons & CONT_START && (held[n] || (armed[n] && left && right))) {
            u32 now = p[n] & ~pad[n];
            held[n] = 1;
            armed[n] = 0;
            if (now) {
                size_now = (size_now + (now & 8 ? 1 : now & 4 ? SIZES - 1 : 0)) % SIZES;
                if (now & 3) {
                    scanlines = (scanlines + (now & 2 ? 1 : 3)) % 4;
                    scanlines_load();
                }
                used[n] = 1;
                picture_size();
            }
            pad[n] = p[n];
            p[n] = 0;
            continue;
        }
        pad[n] = 15;
        if (held[n]) {
            pulse[n] = used[n] ? 0 : 6;
            held[n] = used[n] = 0;
        }
        if (c->buttons & CONT_START) {
            sys |= 0x1000 << n;
        } else {
            const u32 down[BUTTONS] = { c->buttons & CONT_X, c->buttons & CONT_Y, left, c->buttons & CONT_A, c->buttons & CONT_B, right };
            u32 does = 0, i;
            for (i = 0; i < BUTTONS; i++) {
                if (down[i]) does |= action_bits[setup.map[n][i]];
            }
            p[n] |= (does & 7) << 4;                    /* LP MP HP */
            if (does & 8) kicks |= lk[n];
            if (does & 16) kicks |= mk[n];
            if (does & 32) {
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

/* The game and its music go by the clock: a frame whose picture takes too long is made up for by not drawing the next.
 * Only after a long stop, waiting for the disc, does it go on from where it was. */
#define BEHIND 15
static u32 last;
static u32 skipped;


/* Since then. The PowerVR starts with a picture as soon as it has it, if the one before is on the screen, and that one is
 * shown at the next blank: so a picture may be sent after the frame's end, as long as the PowerVR has finished it by the end
 * of the next. The frame after begins late, and makes up for it, as most take a third of their time. */
static u32 gpu_us = 10000;      /* the longest of late */
s32 plat_time_up(void) {
    s32 limit = 15900 - (s32)drawing_us, more = 2 * 16683 - 1700 - (s32)gpu_us - (s32)drawing_us;
    limit = limit > 11500 ? 11500 : limit;
    more = more > 20500 ? 20500 : more;
    return (int64_t)(timer_us_gettime64() - vblank) > (more > limit ? more : limit);
}

/* how many blanks after its switches were read a picture is shown: 1, or 2 when the GPU has not finished at the first */

/* Told by the PowerVR itself: at the start of a frame, the last picture sent is done, or it has waited for the blank to begin.
 * The count of pictures shown, which KallistiOS keeps, went wrong by one for whole fights. */
static volatile u32 renders_done;
static volatile uint64_t render_at;
static asic_evt_handler_entry_t render_old;

static void render_done(uint32_t code, void* data) {
    (void)data;
    renders_done++;
    render_at = timer_us_gettime64();
    render_old.hdl(code, render_old.data);
}

static void render_watch(void) {
    render_old = asic_evt_set_handler(ASIC_EVT_PVR_RENDERDONE_TSP, render_done, NULL);
}

/* When the last blank was. A frame that begins late cannot tell by looking at the clock, and to count one period for
 * each did not do: on a TV at 240p a period is not the 16683 us of the other signals, and a game that stays one blank
 * behind, as it does while the PowerVR sets its pace, ran ahead of the blanks. It took itself to have all the time in
 * the world, and the next picture with much to prepare, as when a super art begins, ran over. */
static volatile uint64_t blank_at;

static void blank_note(uint32_t code, void* data) {
    (void)code;
    (void)data;
    blank_at = timer_us_gettime64();
}

/* two halves, and the interrupt may come between them */
static uint64_t blank_last(void) {
    uint64_t at;
    do {
        at = blank_at;
    } while (at != blank_at);
    return at;
}

static void lag_time(void) {
#ifdef PERF
    static u32 before;
    if (scenes_sent != before && !frame_late) {
        lag_sum += renders_done == scenes_sent && render_at < vblank ? 1 : 2;
        lag_count++;
    }
    before = scenes_sent;
#endif
}

static void gpu_time(void) {
    pvr_stats_t st;
    u32 us;
    pvr_get_stats(&st);
    us = st.rnd_last_time / 1000;
    lag_time();
    us = us > 40000 ? 40000 : us;
    gpu_us = us > gpu_us ? us : gpu_us - (gpu_us - us) / 32;
}

#define TOUCH_US 11000          /* after the vertical blank, which starts the drawing of the frame before */

/* KallistiOS asks the pads at the blank, and the answer takes a millisecond in which nothing else can be done: so they are
 * asked just before too, as its handler does */
static void pads_ask(void) {
    maple_driver_t* d;
    int irq = irq_disable();
    if (!maple_state.dma_in_progress) {
        LIST_FOREACH(d, &maple_state.driver_list, drv_list) {
            if (d->periodic) {
                d->periodic(d);
            }
        }
        maple_queue_flush();
    }
    irq_restore(irq);
}

void plat_vblank_wait(void) {
    s32 touched = 0, late = (u32)pvr_get_vbl_count() != last;
    while ((u32)pvr_get_vbl_count() == last) {  /* the time left goes to the disc; a late frame does not wait again */
        if (!touched && timer_us_gettime64() - vblank > TOUCH_US) {
            touched = 1;
            textures_touch();
        }
        if (asked < vblank && timer_us_gettime64() - vblank > 16683 - 1500) {
            asked = timer_us_gettime64();
            asked_count = maple_state.dma_cntr;
            pads_ask();
        }
        load_poll();
        if (!video_idle()) {
            thd_pass();
        }
    }
    if (!touched) {
        textures_touch();
    }
#ifdef LOG
    if ((u32)pvr_get_vbl_count() - last > 2) {
        printf("LATE frame %u: %u behind; game %u us, draw %u us, pages back %u, scanned %u, unpacked %u\n", hw_frame, (u32)pvr_get_vbl_count() - last,
               frame_us, draw_us, video_stats.page_backs, video_stats.scanned, video_stats.unpacked);
    }
#endif
    last++;
    if (sound_waited || (u32)pvr_get_vbl_count() - last > BEHIND) {
        sound_waited = 0;
        last = pvr_get_vbl_count();
        late = 0;
    }
    /* the blank that this frame is counted from: the last one, or one before if the game is further behind */
    vblank = blank_last() - ((u32)pvr_get_vbl_count() - last) * 16683ULL;
    frame_late = late;
    gpu_time();
#ifdef PERF
    began_us = timer_us_gettime64() - vblank;
#endif
}

/* The pads are asked at the blank, and take under a millisecond to answer: worth the wait, for what is there is a frame old */
int plat_controls_late = 1;
void plat_controls(void) {
    /* a frame that began late has not asked before the blank: then it waits for the answer to KallistiOS's */
    s32 early = asked < vblank && vblank - asked < 3000;
    while ((!early || maple_state.dma_cntr == asked_count) && maple_state.dma_in_progress && timer_us_gettime64() - vblank < 2000) {
    }
    if (tour_mode == 4) {
        show_frame((u16*)hw_io_reg);
        train_controls((u16*)hw_io_reg);
    } else if (tour_mode) {
        tour_frame((u16*)hw_io_reg);
    } else {
        read_controls((u16*)hw_io_reg);
        train_controls((u16*)hw_io_reg);
    }
    frame_start = timer_us_gettime64();
#ifdef PERF
    pads_us = frame_start - vblank - began_us;
#endif
}

void plat_frame(void) {
    frame_us = timer_us_gettime64() - frame_start;
    if (hw_frame > 2) {
        frame_sum += frame_us;
        if (frame_us > frame_max) {
            frame_max = frame_us;
        }
    }
#ifdef FORCE
    static const s32 forced[6] = { FORCE };         /* fight, ending, stage (-1: any), two fighters, and a super art (0: none) */
    force_fight = forced[0];
    force_ending = forced[1];
    force_stage = forced[2];
    force_pair[0] = forced[3];
    force_pair[1] = forced[4];
    force_super = forced[5];
    force_frame();
#endif
#ifdef CHECK
    if (hw_frame % CHECK == 0)
    printf("%u G%d.%d.%d.%d dma%u:%08x spr%08x col%08x ss%08x vid%08x snd%08x\n", hw_frame, G_No0, G_No1, G_No2, G_No3, dma_count, dma_sum,
           sum16(hw_sprite_ram, sizeof(hw_sprite_ram)), sum16(hw_color_ram, sizeof(hw_color_ram)),
           sum16(hw_ss_ram, sizeof(hw_ss_ram)), sum16(hw_video_reg, sizeof(hw_video_reg)), sum16(hw_sound_reg, 0x202));
#endif
#ifdef LOG       /* the serial port is slow: a line costs a frame */
    static u32 gpu_us;
    pvr_stats_t st;
    pvr_get_stats(&st);
    gpu_us = st.rnd_last_time / 1000 > gpu_us ? st.rnd_last_time / 1000 : gpu_us;
    if (hw_frame % 60 == 0) {
        printf("TIME frame %u G%d.%d.%d.%d at %u ms: game %u us average, %u us longest; draw %u average, %u longest; %u quads, tiles %u at most, lost %u; pages back %u; skipped %u; sound %u us, late %u, lost %u, store %u, brought %u, copy %u us; heap %u; GPU %u us\n", hw_frame, G_No0, G_No1, G_No2,
               G_No3, (u32)timer_ms_gettime64(), frame_sum / 60, frame_max, draw_sum / 60, draw_max, video_stats.quads, tiles_max, video_stats.lost, video_stats.page_backs, skipped, sound_max, sound_stats.late, sound_stats.lost, sound_stats.stored, sound_stats.brought, sound_stats.copy_us, mallinfo().arena, gpu_us);
        sound_max = gpu_us = 0;
        frame_sum = frame_max = draw_sum = draw_max = tiles_max = 0;
    }
#endif
    if (load_gate()) {
        last = pvr_get_vbl_count();
    }
#ifdef PERF
    perf_from = timer_us_gettime64();
    perf.game = frame_us;
#endif
    if ((u32)pvr_get_vbl_count() != last) {
        skipped++;
#ifdef PERF
        perf.late++;
#endif
        draw_start = timer_us_gettime64();
        wait_us = 0;
    } else if (!video_draw()) {
        skipped++;
        drawing_us = 4400;          /* this picture is lost: the next try may take longer, rather than lose more */
        draw_start = timer_us_gettime64();
        wait_us = 0;
    } else {
        drawing_us = timer_us_gettime64() - draw_start - wait_us;
#ifdef PERF
        perf.draw = drawing_us;
#endif
        drawing_us = drawing_us > 6900 ? 6900 : drawing_us;     /* so that preparing is left some time */
    }
    load_poll();
    draw_us = timer_us_gettime64() - draw_start - wait_us;
    draw_sum += draw_us;
    draw_max = draw_us > draw_max ? draw_us : draw_max;
    tiles_max = video_stats.tiles > tiles_max ? video_stats.tiles : tiles_max;
#ifdef LOG
    if (disc_pages || disc_us > 1000) {
        printf("DISC frame %u: %u pages, %u ms; ahead %u\n", hw_frame, disc_pages, disc_us / 1000, ahead_pages);
        disc_pages = disc_us = ahead_pages = 0;
    }
#endif
#ifdef LOG
    {
        static u16 was[3];
        if (memcmp(was, hw_io_reg, 6)) {
            memcpy(was, hw_io_reg, 6);
            printf("PAD frame %u: %04x %04x %04x\n", hw_frame, was[0], was[1], was[2]);
        }
    }
#endif
}

int main(int argc, char** argv) {
    extern u8 end[];
    crashes_show();
    settings();
    vid_clear(0, 0, 0);
    picture_init();
    video_init();
    spu_disable();
    sound_start();
    printf("BOOT program ends at %p\n", end);
    /* the game's tasks have their own stacks, below this thread's: let KallistiOS's overflow check accept them */
    thd_get_current()->stack = (void*)0x8C010000;
    thd_get_current()->stack_size = 0x8D000000 - 0x8C010000;
    thd_detach(thd_create(1, disc_thread, 0));
    hw_init();
    printf("BOOT tables ready\n");
    reset_entry();
    return 0;
}
