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
#define GFX_SPARE   64              /* and more of them in video memory, to copy back when needed */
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
void vb_tile_packed(u32 a, u32 n, const u32* record, u32 sub);

/* the pages of its packed tiles that a match may keep: a fighter beyond that is unpacked from the graphics as before */
extern u32 packed_budget;
extern u32 packed_on;           /* a bit for each fighter, and one for the effects of every match */
void packed_changed(void);      /* after changing it */
extern u32 strips_off;          /* 1: the backgrounds tile by tile */

/* the 256 dots of a record, in the order of the PowerVR */
static inline void packed_dots(const u32* record, u8* dots) {
    u32 head = *record, form = head & 3, there = head >> 16, i, k;
    const u8* colour = (const u8*)(record + 1);
    const u8* c = colour + (form == 0 ? 4 : form == 1 ? 16 : 0);
    for (i = 0; i < 256; i += 16) {
        if (!(there >> (i / 16) & 1)) {
            for (k = 0; k < 16; k++) {
                dots[i + k] = 0;
            }
        } else if (form == 0) {
            for (k = 0; k < 16; k++) {
                dots[i + k] = colour[c[k / 4] >> (k % 4 * 2) & 3];
            }
            c += 4;
        } else if (form == 1) {
            for (k = 0; k < 16; k++) {
                dots[i + k] = colour[c[k / 2] >> (k % 2 * 4) & 15];
            }
            c += 8;
        } else {
            for (k = 0; k < 16; k += 4, c += 3) {
                u32 w = c[0] | c[1] << 8 | c[2] << 16;
                dots[i + k] = w & 63; dots[i + k + 1] = w >> 6 & 63; dots[i + k + 2] = w >> 12 & 63; dots[i + k + 3] = w >> 18;
            }
        }
    }
}
void vb_end(void);

#endif
