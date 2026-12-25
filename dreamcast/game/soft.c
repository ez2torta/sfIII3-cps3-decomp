/*
 * SOFT.C  the reference picture (test bench only): what the CPS3 video chip shows, pixel by pixel
 *
 * Written from the behaviour that MAME's cps3 driver documents. The Dreamcast's picture is compared with this one.
 * soft_draw also counts what a frame uses, which decides how the console can draw it.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#undef EOF
#include "structs.h"
#include "work.h"
#include "hw.h"
#include "soft.h"

#define W 512
static u8 chr[0x800000];
static u32 pix[W * 2][W * 2];       /* colour numbers: [y][x] */
static u8 soft_rom_ok;
static u8* rom;
static u32 rom_size, table;

typedef struct { u32 tiles, pals, pairs, cells, alpha, pixels, layers, bpp8, zoomed, scaled; } SOFT_STATS;
static SOFT_STATS st;
static u8 seen_tile[0x8000], seen_pal[0x800];
static u8 seen_pair[0x8000 * 64 / 8 * 8 / 8];

void soft_open(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) {
        plat_fatal("cannot open the graphics file");
    }
    fseek(f, 0, SEEK_END);
    rom_size = ftell(f);
    rewind(f);
    rom = malloc(rom_size);
    fread(rom, 1, rom_size, f);
    fclose(f);
    soft_rom_ok = 1;
}

u8 soft_out[224][W][3];
#define out soft_out

void soft_rom_read(u32 ofs, u8* dst, u32 bytes) {
    memcpy(dst, rom + ofs, bytes);
}

static u32 rd(u32 p) {
    return p < rom_size ? rom[p] : 0;
}

/* character DMA; returns the compressed bytes read */
u32 soft_chr_dma(u32 ctrl, u32 dst, u32 src) {
    u32 cmd = ctrl >> 21 & 7, len = ((ctrl & 0x1FFFFF) + 1) << 3, d = dst << 3, p = (src << 1) - 0x400000, s = p, end = d + len;
    s32 i, k;
    if (!soft_rom_ok) {
        return 0;
    }
    if (cmd == 4) {
        table = p;
    } else if (cmd == 0) {
        for (; d < end; d++) {
            chr[d & 0x7FFFFF] = rd(p++);
        }
    } else if (cmd == 2) {
        u32 last = 0;
        while (d < end) {
            u32 c = rd(p++), q[2], n = 1;
            q[0] = c;
            if (c & 0x80) {
                q[0] = rd(table + (c & 127) * 2);
                q[1] = rd(table + (c & 127) * 2 + 1);
                n = 2;
            }
            for (i = 0; i < n && d < end; i++) {
                if (q[i] & 0x40) {
                    for (k = (q[i] & 63) + 1; k && d < end; k--) {
                        chr[d++ & 0x7FFFFF] = last & 63;
                    }
                } else {
                    chr[d++ & 0x7FFFFF] = last = q[i];
                }
            }
        }
    } else if (cmd == 3) {
        s32 a = 0xFFFE, b = 0xFFFF;
        while (d < end) {
            u32 bits = rd(p++), n, q[2];
            s32 j;
            for (i = 0; i < 8 && d < end; i++, bits <<= 1) {
                q[0] = rd(p++);
                n = 1;
                if (bits & 0x80) {
                    u32 e = table + (q[0] & 127) * 2;
                    q[0] = rd(e);
                    q[1] = rd(e + 1);
                    n = 2;
                }
                for (j = 0; j < n; j++) {
                    if (a == b) {
                        for (k = (q[j] + 1) & 255; k; k--) {
                            chr[d++ & 0x7FFFFF] = a;
                        }
                        b = 0xFFFF;
                    } else {
                        b = a;
                        a = q[j];
                        chr[d++ & 0x7FFFFF] = q[j];
                    }
                }
            }
        }
    } else {
        plat_warn("character DMA command", cmd);
    }
    return p - s;
}

static u32 fade1(u32 c, u32 f) {
    if (f & 0x40) {
        c = f & 0x20 ? (((c ^ 31) * (~f & 31)) >> 5) ^ 31 : c * (f & 31) >> 5;
    }
    return c;
}

void soft_color_dma(u32 src, u32 dst, u32 count, u32 fade) {
    u16* ram = (u16*)hw_color_ram;
    u32 p = (src << 1) - 0x400000, i;
    if (!soft_rom_ok) {
        return;
    }
    for (i = 0; i < count; i++) {
        u32 v = rd(p + i * 2) << 8 | rd(p + i * 2 + 1);
        ram[(dst + i) & 0x1FFFF] =
            (v & 0x8000) | fade1(v & 31, fade >> 24) | fade1(v >> 5 & 31, fade >> 16) << 5 | fade1(v >> 10 & 31, fade) << 10;
    }
}

/* one tile, sizes in 16.16 as the chip driver has them */
static void tile(u32 no, u32 pal, u32 gran, s32 fx, s32 fy, s32 sx, s32 sy, s32 alpha, u32 xs, u32 ys, s32 x1, s32 y0, s32 y1) {
    const u8* t = chr + (no & 0x7FFF) * 256;
    u32 base = (pal * gran) & 0x1FFFF;
    s32 w = (xs * 16 + 0x8000) >> 16, h = (ys * 16 + 0x8000) >> 16, x, y, dx, dy, any = 0;
    if (!w || !h) {
        return;
    }
    dx = (16 << 16) / w;
    dy = (16 << 16) / h;
    for (y = 0; y < h; y++) {
        s32 py = sy + y, ty = (fy ? h - 1 - y : y) * dy >> 16;
        if (py < y0 || py >= y1) {
            continue;
        }
        for (x = 0; x < w; x++) {
            s32 px = sx + x, c;
            if (px < 0 || px >= x1) {
                continue;
            }
            any = 1;
            c = t[ty * 16 + ((fx ? w - 1 - x : x) * dx >> 16)];
            if (c) {
                st.pixels++;
                if (!alpha) {
                    pix[py][px] = c | base;
                } else if (gran == 64) {
                    pix[py][px] |= (c & 15) << 13;
                } else {
                    pix[py][px] |= (c & 1) << 15 | (pal & 1) << 16;
                }
            }
        }
    }
    if (any) {
        no &= 0x7FFF;
        st.cells++;
        if (!seen_tile[no]) {
            seen_tile[no] = 1;
            st.tiles++;
        }
        if (!alpha && !seen_pal[base >> 6]) {
            seen_pal[base >> 6] = 1;
            st.pals++;
        }
        st.alpha += alpha;
        st.bpp8 += gran == 256;
        st.scaled += w != 16 || h != 16;
    }
}

static void layer_line(const u16* r, s32 y, s32 x1) {
    u32 sx = r[0], sy = r[1] + 4, line, map, lt, x, row;
    if (!(r[3] & 0x8000)) {
        return;
    }
    map = (r[4] & 0x7F) << 12;
    lt = (r[4] >> 8 & 0x7F) << 12;
    line = (y + sy) & 0x3FF;
    if (r[3] & 0x400) {
        line ^= 0x3FF;
    }
    if (r[3] & 0x4000) {
        sx += *(u16*)(hw_sprite_ram + lt + ((line + 16) & 0x3FF) * 4) & 0x3FF;
    }
    row = (line / 16 + 1) & 63;
    for (x = 0; x < x1 / 16 + 2; x++) {
        u32 col = ((x + sx / 16) & 63) ^ (r[3] & 0x800 ? 63 : 0);
        const u16* c = (const u16*)(hw_sprite_ram + map + row * 256 + col * 4);
        u32 a = c[1];
        tile(c[0] >> 1, a & 0x1FF, a & 0x200 ? 64 : 256, !!(a & 0x1000) ^ !!(r[3] & 0x800), !!(a & 0x800), x * 16 - sx % 16, y - line % 16,
             !!(a & 0x400), 0x10000, 0x10000, x1, y, y + 1);
    }
}

#define VREG16(o) (*(u16*)(hw_video_reg + (o)))

static s32 wrap(s32 v) {
    v &= 0x3FF;
    return v & 0x200 ? v - 0x400 : v;
}

void soft_draw(const char* ppm, s32 stats) {
    static const u8 tiles_of[4] = { 8, 1, 2, 4 };
    const u16* l = hw_sprite_list;
    u32 width = VREG16(0x64) - VREG16(0x62), zx = VREG16(0x6E) & 0xFF, zy = VREG16(0x7E) & 0xFF, fx, fy;
    s32 rx, ry, x, y, i, j;
    memset(&st, 0, sizeof(st));
    memset(seen_tile, 0, sizeof(seen_tile));
    memset(seen_pal, 0, sizeof(seen_pal));
    if (width == 0 || width > 496) {
        width = 384;
    }
    zx = zx > 128 ? 128 : zx;
    zy = zy > 128 ? 128 : zy;
    fx = (zx << 16) / 64;
    fy = (zy << 16) / 64;
    rx = (width * fx + 0x8000) >> 16;
    ry = (224 * fy + 0x8000) >> 16;
    st.zoomed = zx << 8 | zy;
    memset(pix, 0, sizeof(pix));
    for (i = 0; i < 0x200; i++, l += 8) {
        const u16* e;
        const u16* g = (const u16*)(hw_video_reg + (l[0] >> 12 & 7) * 4);
        if (l[0] & 0x8000) {
            break;
        }
        e = (const u16*)(hw_sprite_ram + ((l[1] & 0x7FF0) >> 4) * 256);
        for (j = 0; j < (l[0] & 0x1FF); j++, e += 8) {
            u32 a = e[1], hd = (e[4] >> 8 & 0x7F) + 1, wd = (e[4] & 0x7F) + 1, ny = e[5] >> 2 & 3, nx = e[5] & 3;
            s32 x2 = e[2] & 0x3FF, y2 = e[3] & 0x3FF, flx, fly, n = 0, u, v;
            u32 xi, yi, xs, ys;
            if (!ny) {
                continue;
            }
            if (!nx) {
                st.layers++;
                for (v = 0; v < hd; v++) {
                    y = (~(y2 + (g[1] & 0x3FF) - v) - 18) & 0x3FF;
                    if (y < ry) {
                        layer_line((const u16*)(hw_video_reg + 0x20 + (e[5] >> 4 & 3) * 16), y, rx);
                    }
                }
                continue;
            }
            ny = tiles_of[ny];
            nx = tiles_of[nx];
            xi = (wd << 16) / nx;
            yi = (hd << 16) / ny;
            xs = xi / 16;
            ys = yi / 16;
            if (xs & 0xFFFF) xs += 0x1000;
            if (ys & 0xFFFF) ys += 0x1000;
            flx = !!(a & 0x1000) ^ !!(l[4] & 0x1000);
            fly = !!(a & 0x800) ^ !!(l[4] & 0x800);
            x2 += flx ? -(s32)(wd / 2) : (s32)(wd / 2);
            y2 += hd / 2;
            x2 += flx ? (s32)(((nx - 1) * xi) >> 16) : -(s32)((nx * xi) >> 16);
            if (fly) {
                y2 -= ((ny - 1) * yi) >> 16;
            }
            for (u = 0; u < nx; u++) {
                s32 px = wrap((l[2] & 0x3FF) + x2 + (flx ? -(s32)((u * xi) >> 16) : (s32)((u * xi) >> 16)) + (g[0] & 0x3FF) + 1);
                for (v = 0; v < ny; v++) {
                    s32 py = (l[3] & 0x3FF) + y2 + (fly ? (s32)((v * yi) >> 16) : -(s32)((v * yi) >> 16)) + (g[1] & 0x3FF);
                    py = wrap(0x3FF - py - 17);
                    tile((e[0] >> 1) + n++, l[4] & 0x2000 ? l[4] & 0x1FF : a & 0x1FF, (l[4] & 0x4000 ? l[4] : a) & 0x200 ? 64 : 256, flx, fly,
                         px, py, (l[4] | a) >> 10 & 1, xs, ys, rx, 0, ry);
                }
            }
        }
    }
    if (stats) {
        fprintf(stderr, "ST %u G%d.%d.%d.%d w%u zoom%04x tiles %u pals %u cells %u scaled %u alpha %u bpp8 %u layers %u px %u\n", hw_frame, G_No0, G_No1,
                G_No2, G_No3, width, st.zoomed, st.tiles, st.pals, st.cells, st.scaled, st.alpha, st.bpp8, st.layers, st.pixels);
    }
    for (y = 0; y < 224; y++) {
        for (x = 0; x < width; x++) {
            u32 c = pix[y * fy >> 16][x * fx >> 16], t, v;
            const u16* cell = (const u16*)(hw_ss_ram + (y / 8 * 64 + x / 8) * 4);
            const u16* ch = (const u16*)(hw_ss_ram + 0x8000) + ((cell[0] & 0xFF) | (cell[1] & 1) << 8) * 32;
            s32 cx = cell[1] & 0x80 ? 7 - x % 8 : x % 8, cy = cell[1] & 0x40 ? 7 - y % 8 : y % 8;
            t = ch[cy * 4 + cx / 2] >> (cx & 1 ? 4 : 0) & 15;
            if (t) {
                c = 0x1FE00 + (cell[1] >> 1 & 31) * 16 + t;
            }
            v = ((u16*)hw_color_ram)[(c & 0x1FFFF)];
            out[y][x][0] = (v & 31) << 3;
            out[y][x][1] = (v >> 5 & 31) << 3;
            out[y][x][2] = (v >> 10 & 31) << 3;
        }
    }
    if (ppm) {
        FILE* f = fopen(ppm, "wb");
        if (!f) {
            plat_fatal(ppm);
        }
        fprintf(f, "P6\n%u 224\n255\n", width);
        for (y = 0; y < 224; y++) {
            fwrite(out[y], 3, width, f);
        }
        fclose(f);
    }
}
