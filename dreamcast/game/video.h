/*
 * VIDEO.H  the CPS3 picture out of textured quads (video.c), and what draws them (dc.c, or vbench.c on the PC)
 */
#ifndef VIDEO_H
#define VIDEO_H

#include "types.h"

#define GFX_PAGE    0x8000          /* the compressed graphics are read from the disc in pages of this size */
#define GFX_PAGES   2048
#define WORTHS      4               /* how much each page is wanted in memory: 3 the most, 0 not in the plan */
#ifndef GFX_FRAMES
#define GFX_FRAMES  202             /* pages in memory at once */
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
    u32 page_loads, page_backs, unpacked, scanned, tiles, palettes, quads, atlas_evictions, lost;
    u32 no_time, no_page, page;     /* pictures left for the next frame since the start, by why; the last page that was missing */
} VIDEO_STATS;
extern VIDEO_STATS video_stats;                 /* of the last frame, plus the loads since the one before */

void plat_trace(s32 kind, u32 n);                /* the test bench only, see host.c */
void plat_page_check(u32 page, const u8* data);  /* and this: stops if it is not what the ROM has */

/* ---- the back end */
void vb_page_read(u32 page, u32 count, u8* const* dst);
void vb_spare_put(u32 n, const u8* page);
void vb_spare_get(u32 n, u8* page);
void vb_begin(u32 zoom_x, u32 zoom_y, u16 back);         /* zoom: 64 is 1:1, less shows less, larger */
void vb_tile(u32 atlas, u32 n, const u8* pixels, u32 sub);              /* 256 colours of 0-63, for palette sub */
void vb_palette(u32 atlas, u32 sub, const u16* colours);                /* 64, 0BGR */
void vb_quad(u32 atlas, u32 n, u32 top, u32 lines, s32 x, s32 y, s32 w, s32 h, u32 flip, u32 order);
/* only what is inside of l, t, r, b; over the quad of the same order and under the next one */
void vb_part(u32 atlas, u32 n, u32 top, u32 lines, s32 x, s32 y, s32 w, s32 h, u32 flip, u32 order, s32 l, s32 t, s32 r, s32 b);
void vb_char(u32 no, const u16* pixels);                /* 8x8 of 4 bits, two in each 16-bit word, left one low */
void vb_char_palette(u32 pal, const u16* colours);      /* 16 */
void vb_char_quad(u32 no, u32 pal, s32 x, s32 y, u32 flip);
void vb_end(void);

#endif
