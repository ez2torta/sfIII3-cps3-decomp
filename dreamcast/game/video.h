/*
 * VIDEO.H  the CPS3 picture out of textured quads (video.c), and what draws them (dc.c, or vbench.c on the PC)
 */
#ifndef VIDEO_H
#define VIDEO_H

#include "types.h"

#define GFX_PAGE    0x8000          /* the compressed graphics are read from the disc in pages of this size */
#include "packed.h"           /* GFX_PAGES: the ROM, 2048, and the fighters' tiles made ready in part (mktiles.py) */
#define WORTHS      4               /* how much each page is wanted in memory: 3 the most, 0 not in the plan */
#ifndef GFX_FRAMES
#define GFX_FRAMES  191             /* pages in memory at once */
#endif

#ifndef GFX_SPARE
#define GFX_SPARE   90              /* and more of them in video memory, to copy back when needed */
#define GFX_SPARE_LEAST 64          /* 480 lines drawn leave room for no more */
extern s32 spares;
extern u32 video_fight;
#endif

/* An atlas is a 256x256 picture of 256 tiles of 16x16, with 256 colours of its own: four palettes of 64.
   Tile n of an atlas is at the position whose bits are n's, taken in turn (the PowerVR's order), y first. */
#ifndef ATLASES
#define ATLASES     56
#endif
#define PALETTES    2048

enum { FLIP_X = 1, FLIP_Y = 2 };

void video_init(void);
void video_chr_dma(u32 ctrl, u32 dst, u32 src);
void video_color_dma(u32 src, u32 dst, u32 count, u32 fade);
void video_preload(u32 first, u32 count);       /* pages to have in memory before they are needed */
void video_fighter(u32 group);                  /* the most used graphics of a fighter, and those of every match */
u32 video_packed_first(u32 group);             /* the first page of its tiles made ready, 0 if it has none now */
u8* video_lend(u32 pages);                      /* the last pages of that memory for another use, from now on; 0: all back */
s32 video_draw(void);                           /* the frame, from hw.h's memories; 0 if left for the next */
s32 video_idle(void);                           /* a little work ahead (0.5 ms); 0 if there is none */
s32 plat_time_up(void);                         /* the frame's time for unpacking is over */

typedef struct {
    u32 page_loads, page_backs, looks, promoted, unpacked, scanned, tiles, palettes, quads, atlas_evictions, lost, hidden;
    u32 no_time, no_page, page;     /* pictures left for the next frame since the start, by why; the last page that was missing */
} VIDEO_STATS;
extern VIDEO_STATS video_stats;                 /* of the last frame, plus the loads since the one before */

void plat_trace(s32 kind, u32 n);                /* the test bench only, see host.c */
void plat_page_check(u32 page, const u8* data);  /* and this: stops if it is not what the ROM has */

/* ---- the back end */
void vb_page_read(u32 page, u32 count, u8* const* dst);
void vb_spare_put(u32 n, const u8* page);
void vb_spare_get(u32 n, u8* page);
const u8* vb_spare_at(u32 n);           /* to read it there, slowly */
void vb_begin(u32 zoom_x, u32 zoom_y, u16 back);         /* zoom: 64 is 1:1, less shows less, larger */
void vb_tile(u32 atlas, u32 n, const u8* pixels, u32 sub);              /* 256 colours of 0-63, for palette sub */
void vb_palette(u32 atlas, u32 sub, const u16* colours);                /* 64, 0BGR */
void vb_quad(u32 atlas, u32 n, u32 top, u32 lines, s32 x, s32 y, s32 w, s32 h, u32 flip, u32 order);
/* cols tiles side by side in row of an atlas (16 to a row), from column col on; flip turns the whole over */
void vb_strip(u32 atlas, u32 row, u32 col, u32 cols, u32 top, u32 lines, s32 x, s32 y, u32 flip, u32 order);
/* only what is inside of l, t, r, b; over the quad of the same order and under the next one */
void vb_part(u32 atlas, u32 n, u32 top, u32 lines, s32 x, s32 y, s32 w, s32 h, u32 flip, u32 order, s32 l, s32 t, s32 r, s32 b);
void vb_char(u32 no, const u16* pixels);                /* 8x8 of 4 bits, two in each 16-bit word, left one low */
void vb_char_palette(u32 pal, const u16* colours);      /* 16 */
void vb_char_quad(u32 no, u32 pal, s32 x, s32 y, u32 flip);
void vb_layer(u32 holes);                               /* what follows: solid quads, or those with holes (and the text) */

/* the same as vb_tile from a record of ../tools/mktiles.py */
void vb_tile_packed(u32 a, u32 n, const u8* record, u32 sub);

/* the pages of its packed tiles that a match may keep: a fighter beyond that is unpacked from the graphics as before */
extern u32 packed_budget;
extern u32 packed_on;           /* a bit for each fighter, and one for the effects of every match */
void packed_changed(void);      /* after changing it */
extern u32 strips_off;          /* 1: the backgrounds tile by tile */

/* a record of a tile (../tools/mktiles.py says how it is made): nothing to see, holes, no holes */
#define PACKED_KIND(record) ((record)[0] >> 2 & 3)
#define PACKED_MOST 256         /* no record is longer */
enum { WAY_FULL, WAY_ONE, WAY_TWO, WAY_FOUR };      /* of a square of 4x4 dots */

/* its 256 dots, in the order of the PowerVR */
static inline void packed_dots(const u8* r, u8* dots) {
    static const u8 ways[4][2] = { { 0, 0 }, { 1, 0 }, { 2, 1 }, { 4, 2 } };        /* colours, bits a dot */
    u32 form = r[0] & 3, colours = (r[0] >> 4) + 1, there = r[1] | r[2] << 8, i, k, n = 0;
    const u8 *way = r + 3, *colour, *c;
    for (i = there; i; i &= i - 1) {
        n++;
    }
    colour = way + (form ? (n + 3) / 4 : 0);
    c = colour + (form < 2 ? colours : 0);
    for (n = i = 0; i < 256; i += 16) {
        u8* d = dots + i;
        u32 w, own, bits;
        if (!(there >> (i / 16) & 1)) {
            for (k = 0; k < 16; k++) {
                d[k] = 0;
            }
            continue;
        }
        w = form ? way[n / 4] >> n % 4 * 2 & 3 : WAY_FULL;
        n++;
        own = ways[w][0];
        bits = own ? ways[w][1] : 2 + form * 2;
        {
            const u8* table = c;
            c += form == 2 ? own : (own + 1) / 2;
            for (k = 0; k < 16; k++) {
                u32 v = 0, b = k * bits;
                if (bits) {
                    v = (c[b / 8] | (b % 8 + bits > 8 ? c[b / 8 + 1] << 8 : 0)) >> b % 8 & ((1 << bits) - 1);
                }
                if (own) {
                    v = form == 2 ? table[v] : table[v / 2] >> v % 2 * 4 & 15;
                }
                d[k] = form == 2 ? v : colour[v];
            }
            c += bits * 2;
        }
    }
}
void vb_end(void);

const u8* video_page(u32 page);         /* a page of gfx.bin, read now if it is not there. Good until another is asked for */

#endif
