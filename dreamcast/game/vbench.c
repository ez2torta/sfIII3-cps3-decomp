/*
 * VBENCH.C  a PowerVR of sorts for the test bench: draws video.c's quads with its atlases, and nothing else,
 * so that the result can be compared with soft.c's
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hw.h"
#include "video.h"
#include "soft.h"
#include "load.h"
#include "train.h"

static u8 tex[ATLASES][65536];          /* in the PowerVR's order */
static u16 pal[ATLASES][256];
static u8 chr[512][64];
static u16 chr_pal[32][16];
static u16 pix[448][1024], depth[448][1024];
static u32 zoom_x, zoom_y;
static u16 text[224][384];

/* LOAD=1: what the PowerVR would have to hold for each picture, at 640 across: bytes of vertex data and, in each tile of
 * 32x32 pixels and each list, the number of objects (a tile has room for 15, then takes more blocks of 15) */
static u16 bins[2][15][20];
static u32 layer, objects;
u32 overlay;                            /* quads of the training mode in this picture */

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

const u8* vb_spare_at(u32 n) {
    return spare[n];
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
    memset(bins, 0, sizeof(bins));
    objects = overlay = 0;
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

void vb_tile_packed(u32 a, u32 n, const u8* record, u32 sub) {
    u8 dots[256];
    s32 i;
    packed_dots(record, dots);
    for (i = 0; i < 256; i++) {
        tex[a][n * 256 + i] = dots[i] | sub << 6;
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
    s32 sl = (l < 0 ? 0 : l) * 640 / (s32)((384 * zoom_x) >> 6), sr = (r * 640 - 1) / (s32)((384 * zoom_x) >> 6);
    s32 st = 16 + (t < 0 ? 0 : t) * 448 / (s32)((224 * zoom_y) >> 6), sb = 16 + (b * 448 - 1) / (s32)((224 * zoom_y) >> 6);
    objects++;
    for (j = st / 32; j <= sb / 32 && j < 15 && r > 0 && b > 0; j++) {
        for (i = sl / 32; i <= sr / 32 && i < 20; i++) {
            bins[layer][j][i]++;
        }
    }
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

void vb_strip(u32 a, u32 row, u32 col, u32 cols, u32 top, u32 lines, s32 x, s32 y, u32 flip, u32 order) {
    s32 i, j, w = cols * 16, h = lines, r = x + w, b = y + h;
    s32 sl = (x < 0 ? 0 : x) * 640 / (s32)((384 * zoom_x) >> 6), sr = (r * 640 - 1) / (s32)((384 * zoom_x) >> 6);
    s32 st = 16 + (y < 0 ? 0 : y) * 448 / (s32)((224 * zoom_y) >> 6), sb = 16 + (b * 448 - 1) / (s32)((224 * zoom_y) >> 6);
    objects++;
    for (j = st / 32; j <= sb / 32 && j < 15 && r > 0 && b > 0; j++) {
        for (i = sl / 32; i <= sr / 32 && i < 20; i++) {
            bins[layer][j][i]++;
        }
    }
    for (j = y < 0 ? 0 : y; j < b && j < 448; j++) {
        for (i = x < 0 ? 0 : x; i < r && i < 1024; i++) {
            s32 tx = flip & FLIP_X ? w - 1 - (i - x) : i - x, ty = top + (flip & FLIP_Y ? h - 1 - (j - y) : j - y);
            u32 c = pal[a][tex[a][order_of(col + tx / 16, row) * 256 + order_of(tx % 16, ty)]];
            if (c & 0x8000 && order >= depth[j][i]) {
                pix[j][i] = c & 0x7FFF;
                depth[j][i] = order;
            }
        }
    }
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

void vb_fill(s32 l, s32 t, s32 r, s32 b, u32 rgb) {
    s32 x, y;
    if (l < 0 || t < 0 || r > 384 || b > 224) {
        plat_fatal("a fill out of the picture");
    }
    overlay++;
    for (y = t; y < b; y++) {
        for (x = l; x < r; x++) {
            text[y][x] = 0x8000 | (rgb >> 19 & 31) | (rgb >> 11 & 31) << 5 | (rgb >> 3 & 31) << 10;
        }
    }
}

void vb_glyph(u32 c, s32 x, s32 y, u32 rgb) {
    u8 dots[64];
    s32 i, j;
    train_glyph(c, dots);
    overlay++;
    for (j = 0; j < 8; j++) {
        for (i = 0; i < 8; i++) {
            if (dots[j * 8 + i] && (u32)(y + j) < 224 && (u32)(x + i) < 384) {
                text[y + j][x + i] = 0x8000 | (dots[j * 8 + i] == 2 ? 0 : (rgb >> 19 & 31) | (rgb >> 11 & 31) << 5 | (rgb >> 3 & 31) << 10);
            }
        }
    }
}

/* the picture as drawn, with what the training mode puts over it */
void vbench_save(const char* name) {
    FILE* f = fopen(name, "wb");
    s32 x, y;
    fprintf(f, "P6\n384 224\n255\n");
    for (y = 0; y < 224; y++) {
        for (x = 0; x < 384; x++) {
            u32 c = text[y][x] ? text[y][x] : pix[y * (zoom_y << 10) >> 16][x * (zoom_x << 10) >> 16];
            u8 o[3] = { (c & 31) << 3, (c >> 5 & 31) << 3, (c >> 10 & 31) << 3 };
            fwrite(o, 1, 3, f);
        }
    }
    fclose(f);
}

void vb_layer(u32 holes) {
    layer = holes != 0;
}

void vb_end(void) {
    u32 i, j, k, extra = 0, most = 0, pointers = 0;
    if (!getenv("LOAD")) {
        return;
    }
    for (k = 0; k < 2; k++) {
        for (j = 0; j < 15; j++) {
            for (i = 0; i < 20; i++) {
                u32 n = bins[k][j][i];
                pointers += n;
                most = n > most ? n : most;
                extra += n > 15 ? (n - 1) / 15 : 0;
            }
        }
    }
    fprintf(stderr, "LOAD %u quads %u vertex %u pointers %u blocks %u most %u\n", hw_frame, objects, objects * 76, pointers, extra, most);
}

/* a number for the picture as drawn, to see that a change in video.c leaves every one as it was */
u32 vbench_sum(void) {
    u32 s = 2166136261u;
    s32 x, y;
    for (y = 0; y < 224; y++) {
        for (x = 0; x < 384; x++) {
            s = (s ^ (text[y][x] ? text[y][x] : pix[y * (zoom_y << 10) >> 16][x * (zoom_x << 10) >> 16])) * 16777619u;
        }
    }
    return s;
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
