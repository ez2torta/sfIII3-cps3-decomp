/*
 * VBENCH.C  a PowerVR of sorts for the test bench: draws video.c's quads with its atlases, and nothing else,
 * so that the result can be compared with soft.c's
 */
#include <stdio.h>
#include <string.h>
#include "hw.h"
#include "video.h"
#include "soft.h"
#include "load.h"

static u8 tex[ATLASES][65536];          /* in the PowerVR's order */
static u16 pal[ATLASES][256];
static u8 chr[512][64];
static u16 chr_pal[32][16];
static u16 pix[448][1024], depth[448][1024];
static u32 zoom_x, zoom_y;
static u16 text[224][384];

void vb_page_read(u32 page, u32 count, u8* const* dst) {
    for (; count; count--, page++) {
        plat_trace('R', page);
        soft_rom_read(page * GFX_PAGE, *dst++, GFX_PAGE);
    }
}

void plat_page_check(u32 page, const u8* data) {
    static u8 want[GFX_PAGE];
    soft_rom_read(page * GFX_PAGE, want, GFX_PAGE);
    if (memcmp(want, data, GFX_PAGE)) {
        plat_fatal("a page of graphics is not what it should be");
    }
}

static u8 spare[GFX_SPARE][GFX_PAGE];
void vb_spare_put(u32 n, const u8* p) {
    memcpy(spare[n], p, GFX_PAGE);
}

void vb_spare_get(u32 n, u8* p) {
    memcpy(p, spare[n], GFX_PAGE);
}

void vb_begin(u32 zx, u32 zy, u16 back) {
    s32 x, y;
    zoom_x = zx;
    zoom_y = zy;
    for (y = 0; y < 448; y++) {
        for (x = 0; x < 1024; x++) {
            pix[y][x] = back & 0x7FFF;
            depth[y][x] = 0;
        }
    }
    memset(text, 0, sizeof(text));
}

static u32 order_of(u32 x, u32 y) {
    u32 i, n = 0;
    for (i = 0; i < 8; i++) {
        n |= (y >> i & 1) << (2 * i) | (x >> i & 1) << (2 * i + 1);
    }
    return n;
}

void vb_tile(u32 a, u32 n, const u8* p, u32 sub) {
    s32 x, y;
    for (y = 0; y < 16; y++) {
        for (x = 0; x < 16; x++) {
            tex[a][n * 256 + order_of(x, y)] = p[y * 16 + x] | sub << 6;
        }
    }
}

void vb_palette(u32 a, u32 sub, const u16* c) {
    s32 i;
    for (i = 0; i < 64; i++) {
        pal[a][sub * 64 + i] = i ? 0x8000 | (c[i] & 0x7FFF) : 0;
    }
}

void vb_part(u32 a, u32 n, u32 top, u32 lines, s32 x, s32 y, s32 w, s32 h, u32 flip, u32 order, s32 l, s32 t, s32 r, s32 b) {
    s32 i, j, dx = (16 << 16) / w, dy = (lines << 16) / h;
    for (j = t < 0 ? 0 : t; j < b && j < 448; j++) {
        for (i = l < 0 ? 0 : l; i < r && i < 1024; i++) {
            s32 tx = (flip & FLIP_X ? w - 1 - (i - x) : i - x) * dx >> 16, ty = top + ((flip & FLIP_Y ? h - 1 - (j - y) : j - y) * dy >> 16);
            u32 c = pal[a][tex[a][n * 256 + order_of(tx, ty)]];
            if (c & 0x8000 && order >= depth[j][i]) {
                pix[j][i] = c & 0x7FFF;
                depth[j][i] = order;
            }
        }
    }
}

void vb_quad(u32 a, u32 n, u32 top, u32 lines, s32 x, s32 y, s32 w, s32 h, u32 flip, u32 order) {
    vb_part(a, n, top, lines, x, y, w, h, flip, order, x, y, x + w, y + h);
}

void vb_char(u32 no, const u16* p) {
    s32 i;
    for (i = 0; i < 64; i++) {
        chr[no][i] = p[i / 2] >> (i & 1 ? 4 : 0) & 15;
    }
}

void vb_char_palette(u32 n, const u16* c) {
    memcpy(chr_pal[n], c, 32);
}

void vb_char_quad(u32 no, u32 n, s32 x, s32 y, u32 flip) {
    s32 i, j;
    for (j = 0; j < 8; j++) {
        for (i = 0; i < 8; i++) {
            u32 c = chr[no][(flip & FLIP_Y ? 7 - j : j) * 8 + (flip & FLIP_X ? 7 - i : i)];
            if (c) {
                text[y + j][x + i] = 0x8000 | chr_pal[n][c];
            }
        }
    }
}

void vb_end(void) {
}

/* pixels that are not soft.c's: all, and those more than 2 of 31 levels away. diff: draw them (white) */
void vbench_compare(const u8 (*want)[512][3], u32* any, u32* far, const char* diff) {
    static u8 out[224][384][3];
    s32 x, y, i;
    *any = *far = 0;
    memset(out, 0, sizeof(out));
    for (y = 0; y < 224; y++) {
        for (x = 0; x < 384; x++) {
            u32 c = text[y][x] ? text[y][x] : pix[y * (zoom_y << 10) >> 16][x * (zoom_x << 10) >> 16], d = 0;
            for (i = 0; i < 3; i++) {
                s32 e = (s32)(c >> (5 * i) & 31) - (want[y][x][i] >> 3);
                e = e < 0 ? -e : e;
                d = e > d ? e : d;
            }
            *any += d != 0;
            *far += d > 2;
            out[y][x][0] = out[y][x][1] = out[y][x][2] = d > 2 ? 255 : d ? 90 : 0;
            if (d <= 2) {
                out[y][x][2] = (c & 31) * 4;
            }
        }
    }
    if (diff) {
        FILE* f = fopen(diff, "wb");
        fprintf(f, "P6\n384 224\n255\n");
        fwrite(out, 1, sizeof(out), f);
        fclose(f);
    }
}
