/*
 * DC.C  the game on the Dreamcast (KallistiOS): what kernel.c calls
 *
 * The game, its picture (video.c's quads) and its sound (sound.c's voices).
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
#include "video.h"
#include "sound.h"

extern s16 G_No0, G_No1, G_No2, G_No3;

KOS_INIT_FLAGS(INIT_DEFAULT);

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
static u8 twiddle[256];
static float scale_x, scale_y, depth;
static pvr_dr_state_t dr;
static struct { u16 a, n; s16 x, y, w, h; u8 top, lines, flip; float z; } shadows[1024];
static u32 shadow_count;
static u32 wait_us, draw_us, draw_max, draw_sum, tiles_max;
static uint64_t draw_start;

static inline u32 argb(u32 c) {
    return 0x8000 | (c & 31) << 10 | (c & 0x3E0) | (c >> 10 & 31);
}

static void picture_init(void) {
    static pvr_init_params_t params = {
        { PVR_BINSIZE_0, PVR_BINSIZE_0, PVR_BINSIZE_8, PVR_BINSIZE_0, PVR_BINSIZE_32 }, 384 * 1024, 0, 0, 0, 3, 0
    };
    s32 i, b;
    pvr_init(&params);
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
    spare_mem = pvr_mem_malloc(GFX_SPARE * GFX_PAGE);
    printf("BOOT video memory free %u, atlases at %p\n", (u32)pvr_mem_available(), atlas_mem);
    if (!atlas_mem || !char_mem || !spare_mem) {
        plat_fatal("video memory");
    }
}

void vb_spare_put(u32 n, const u8* page) {
    pvr_txr_load(page, (pvr_ptr_t)((u32)spare_mem + n * GFX_PAGE), GFX_PAGE);
}

void vb_spare_get(u32 n, u8* page) {
    const volatile u32* s = (const volatile u32*)((u32)spare_mem + n * GFX_PAGE);
    u32* d = (u32*)page;
    u32 i;
    for (i = 0; i < GFX_PAGE / 4; i++) {
        *d++ = *s++;
    }
}

static inline u32 atlas_at(u32 a) {
    return (u32)atlas_mem + a * VQ_SIZE;
}

/* what a frame shows first is not what the frame before still draws: video.c gives new places to new tiles */
void vb_tile(u32 a, u32 n, const u8* p, u32 sub) {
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
}

void vb_palette(u32 a, u32 sub, const u16* c, s32 shadow) {
    u32* q = (u32*)sq_lock((void*)(0x11000000 | ((atlas_at(a) + sub * 512) & 0x7FFFFF)));
    s32 line, i, n = 0;
    for (line = 0; line < 16; line++, q += 8) {
        for (i = 0; i < 8; i += 2, n++) {
            u32 v = n || shadow ? argb(c[n]) : 0;
            q[i] = q[i + 1] = v << 16 | v;
        }
        sq_flush(q);
    }
    sq_unlock();
}

void vb_begin(u32 zx, u32 zy, u16 back) {
    draw_start = timer_us_gettime64();
    pvr_wait_ready();
    wait_us = timer_us_gettime64() - draw_start;
    scale_x = 640.0f / 384.0f * 64.0f / zx;
    scale_y = 480.0f / 224.0f * 64.0f / zy;
    depth = 1.0f;
    last_state = ~0u;
    shadow_count = 0;
    pvr_set_bg_color((back & 31) / 31.0f, (back >> 5 & 31) / 31.0f, (back >> 10 & 31) / 31.0f);
    pvr_scene_begin();
    pvr_list_begin(PVR_LIST_PT_POLY);
    pvr_dr_init(&dr);
}

static void header(u32 state, u32 list, u32 format, u32 size, u32 mem) {
    pvr_sprite_cxt_t cx;
    pvr_sprite_hdr_t hdr, *out;
    if (state == last_state) {
        return;
    }
    last_state = state;
    pvr_sprite_cxt_txr(&cx, list, format, size, size, (pvr_ptr_t)mem, PVR_FILTER_NONE);
    cx.gen.culling = PVR_CULLING_NONE;
    if (list == PVR_LIST_TR_POLY) {
        cx.blend.src = PVR_BLEND_DESTCOLOR;     /* a shadow: the picture times the texture */
        cx.blend.dst = PVR_BLEND_ZERO;
    }
    pvr_sprite_compile(&hdr, &cx);
    out = (pvr_sprite_hdr_t*)pvr_dr_target(dr);
    *out = hdr;
    pvr_dr_commit(out);
}

static void quad(float l, float t, float r, float b, float z, float u0, float v0, float u1, float v1) {
    pvr_sprite_txr_t* v = (pvr_sprite_txr_t*)pvr_dr_target(dr);
    float* o;
    v->flags = PVR_CMD_VERTEX_EOL;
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

static void atlas_quad(u32 a, u32 n, u32 top, u32 lines, s32 x, s32 y, s32 w, s32 h, u32 flip, float z, u32 list) {
    u32 at = twiddle[n];            /* the same order for tiles in an atlas as for pixels in a tile */
    float u0 = (at & 15) / 16.0f, v0 = ((at >> 4) * 16 + top) / 256.0f, u1 = u0 + 1 / 16.0f, v1 = v0 + lines / 256.0f, s;
    header(a | list << 8, list, PVR_TXRFMT_ARGB1555 | PVR_TXRFMT_VQ_ENABLE | PVR_TXRFMT_TWIDDLED, 512, atlas_at(a));
    if (flip & FLIP_X) {
        s = u0; u0 = u1; u1 = s;
    }
    if (flip & FLIP_Y) {
        s = v0; v0 = v1; v1 = s;
    }
    quad(x * scale_x, y * scale_y, (x + w) * scale_x, (y + h) * scale_y, z, u0, v0, u1, v1);
}

void vb_quad(u32 a, u32 n, u32 top, u32 lines, s32 x, s32 y, s32 w, s32 h, u32 flip, s32 shadow) {
    depth += 1 / 1024.0f;
    if (shadow) {
        if (shadow_count < 1024) {
            shadows[shadow_count].a = a; shadows[shadow_count].n = n;
            shadows[shadow_count].x = x; shadows[shadow_count].y = y; shadows[shadow_count].w = w; shadows[shadow_count].h = h;
            shadows[shadow_count].top = top; shadows[shadow_count].lines = lines; shadows[shadow_count].flip = flip;
            shadows[shadow_count++].z = depth;
        }
        return;
    }
    atlas_quad(a, n, top, lines, x, y, w, h, flip, depth, PVR_LIST_PT_POLY);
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
}

void vb_char_palette(u32 pal, const u16* c) {
    s32 i;
    for (i = 0; i < 16; i++) {
        pvr_set_pal_entry(pal * 16 + i, i ? argb(c[i]) : 0);
    }
}

void vb_char_quad(u32 no, u32 pal, s32 x, s32 y, u32 flip) {
    const float sx = 640.0f / 384.0f, sy = 480.0f / 224.0f;     /* the text does not zoom */
    float u0 = flip & FLIP_X ? 1 : 0, v0 = flip & FLIP_Y ? 1 : 0;
    header(0x10000 | no << 5 | pal, PVR_LIST_PT_POLY, PVR_TXRFMT_PAL4BPP | PVR_TXRFMT_4BPP_PAL(pal) | PVR_TXRFMT_TWIDDLED, 8,
           (u32)char_mem + no * 32);
    quad(x * sx, y * sy, (x + 8) * sx, (y + 8) * sy, 100.0f, u0, v0, 1 - u0, 1 - v0);
}

void vb_end(void) {
    u32 i;
    pvr_dr_finish();
    pvr_list_finish();
    if (shadow_count) {
        pvr_list_begin(PVR_LIST_TR_POLY);
        pvr_dr_init(&dr);
        last_state = ~0u;
        for (i = 0; i < shadow_count; i++) {
            atlas_quad(shadows[i].a, shadows[i].n, shadows[i].top, shadows[i].lines, shadows[i].x, shadows[i].y, shadows[i].w, shadows[i].h,
                       shadows[i].flip, shadows[i].z, PVR_LIST_TR_POLY);
        }
        pvr_dr_finish();
        pvr_list_finish();
    }
    pvr_scene_finish();
}

/* the compressed graphics, from the disc */
static void disc_read(file_t* file, const char* name, u32 ofs, void* dst, u32 bytes) {
    s32 tries;
    for (tries = 0; tries < 5; tries++) {
        if (*file == FILEHND_INVALID) {
            *file = fs_open(name, O_RDONLY);
        }
        if (*file != FILEHND_INVALID && fs_seek(*file, ofs, SEEK_SET) == (off_t)ofs && fs_read(*file, dst, bytes) == (ssize_t)bytes) {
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

void vb_page_read(u32 page, u32 count, u8* const* dst) {
    static file_t file = FILEHND_INVALID;
    uint64_t t = timer_us_gettime64();
    for (disc_pages += count; count; count--, page++) {
        disc_read(&file, "/cd/GFX.BIN", page * GFX_PAGE, *dst++, GFX_PAGE);
    }
    disc_us += timer_us_gettime64() - t;
}

void plat_cg_read(u32 ofs, void* dst, u32 bytes) {
    static file_t file = FILEHND_INVALID;
    uint64_t t = timer_us_gettime64();
    disc_read(&file, "/cd/CGCHAR.BIN", ofs, dst, bytes);
    disc_us += timer_us_gettime64() - t;
    disc_pages++;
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
    printf("%u G%d.%d.%d.%d dma%u:%08x spr%08x col%08x ss%08x vid%08x snd%08x\n", hw_frame, G_No0, G_No1, G_No2, G_No3, dma_count, dma_sum,
           sum16(hw_sprite_ram, sizeof(hw_sprite_ram)), sum16(hw_color_ram, sizeof(hw_color_ram)),
           sum16(hw_ss_ram, sizeof(hw_ss_ram)), sum16(hw_video_reg, sizeof(hw_video_reg)), sum16(hw_sound_reg, 0x202));
#endif
    if (hw_frame % 60 == 0) {
        printf("TIME frame %u G%d.%d.%d.%d at %u ms: game %u us average, %u us longest; draw %u average, %u longest; %u quads, tiles %u at most, lost %u; pages back %u; sound %u us, late %u, lost %u\n", hw_frame, G_No0, G_No1, G_No2,
               G_No3, (u32)timer_ms_gettime64(), frame_sum / 60, frame_max, draw_sum / 60, draw_max, video_stats.quads, tiles_max, video_stats.lost, video_stats.page_backs, sound_max, sound_stats.late, sound_stats.lost);
        sound_max = 0;
        frame_sum = frame_max = draw_sum = draw_max = tiles_max = 0;
    }
    video_draw();
    draw_us = timer_us_gettime64() - draw_start - wait_us;
    draw_sum += draw_us;
    draw_max = draw_us > draw_max ? draw_us : draw_max;
    tiles_max = video_stats.tiles > tiles_max ? video_stats.tiles : tiles_max;
    if (disc_pages) {
        printf("DISC frame %u: %u pages, %u ms\n", hw_frame, disc_pages, disc_us / 1000);
        disc_pages = disc_us = 0;
    }
    read_controls((u16*)hw_io_reg);
    frame_start = timer_us_gettime64();
}

int main(int argc, char** argv) {
    extern u8 end[];
    vid_set_mode(DM_640x480, PM_RGB565);
    vid_clear(0, 0, 0);
    picture_init();
    video_init();
    spu_disable();
    sound_start();
    printf("BOOT program ends at %p\n", end);
    /* the game's tasks have their own stacks, below this thread's: let KallistiOS's overflow check accept them */
    thd_get_current()->stack = (void*)0x8C010000;
    thd_get_current()->stack_size = 0x8D000000 - 0x8C010000;
    hw_init();
    printf("BOOT tables ready\n");
    reset_entry();
    return 0;
}
