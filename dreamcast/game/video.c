/*
 * VIDEO.C  the CPS3 picture out of textured quads
 *
 * The arcade unpacks graphics into 8 MB of character RAM and gives every 16x16 tile any of 2048 palettes. Neither fits
 * the PowerVR, so a character DMA is only noted down here: a tile is unpacked when a frame first shows it, from the
 * compressed graphics kept in memory by pages, into an atlas that has the tile's palette among its colours.
 * The order of the sprite list is the depth of the quads. See video.h for the back end that draws them.
 */

#include "hw.h"
#include "video.h"
#include "load.h"

#define ALIGN(n) __attribute__((aligned(n)))
#define NONE 0xFFFF
#define TILES 0x8000
/* Before a frame is drawn its list is gone through once without drawing, to unpack the tiles that are missing. When that
   takes too long the screen keeps the frame before and the rest is left for the next: the game and its music go on. */
static s32 preparing, unready;
static s32 warming;                     /* ahead of need, in the time left: takes what is there and asks for nothing */

VIDEO_STATS video_stats;
static u32 now = 8;     /* frame number, for the least recently used */

/* ---- compressed graphics by pages */

static u8 frame_mem[GFX_FRAMES][GFX_PAGE] ALIGN(32);
static u16 frame_page[GFX_FRAMES];
static u32 frame_used[GFX_FRAMES];
static u16 page_frame[GFX_PAGES];
static u32 page_tick = 1;
static u16 spare_page[GFX_SPARE];
static u32 spare_used[GFX_SPARE];

static s32 frames = GFX_FRAMES; /* without those lent */

/* When a match does not fit, what is loaded and not used yet must not be the first to go: the oldest page is the one
   whose time without use, divided by this for the worth of the page, is the longest. */
static u8 page_worth[GFX_PAGES];        /* 0: only passing by; 1: a fighter's that is hardly ever shown ... WORTHS - 1 */
static const u8 worth_shift[WORTHS] = { 0, 1, 3, 5 };
#define COMING 0xFFFFFFFF

static u32 page_age(u32 page, u32 used) {
    u32 age = page_tick - used;
    /* what is being used now goes after everything else, and in its order: its caller may still be reading it */
    return used == COMING ? 0 : page == NONE ? COMING : age < 256 ? age + 1 : (age >> worth_shift[page_worth[page]]) + 257;
}

static s32 oldest(const u16* page, const u32* used, s32 count) {
    s32 i, f = 0;
    u32 age, most = 0;
    for (i = 0; i < count; i++) {
        age = page_age(page[i], used[i]);
        if (age > most) {
            most = age;
            f = i;
        }
    }
    return f;
}

/* a frame for a page: what it had goes to the oldest place of the spare memory */
static s32 frame_take(u32 page) {
    s32 f = oldest(frame_page, frame_used, frames), s;
    if (frame_page[f] != NONE) {
        s = oldest(spare_page, spare_used, GFX_SPARE);
        spare_page[s] = frame_page[f];
        spare_used[s] = frame_used[f];
        vb_spare_put(s, frame_mem[f]);
        page_frame[frame_page[f]] = NONE;
    }
    frame_page[f] = page;
    page_frame[page] = f;
    frame_used[f] = ++page_tick;
    return f;
}

u8* video_lend(u32 pages) {
    s32 f;
    load_wait();
    frames = GFX_FRAMES - pages;
    for (f = frames; f < GFX_FRAMES; f++) {
        if (frame_page[f] != NONE) {
            page_frame[frame_page[f]] = NONE;
            frame_page[f] = NONE;
        }
        frame_used[f] = 0;
    }
    return pages ? frame_mem[frames] : 0;
}

static s32 spare_find(u32 page) {
    s32 s;
    for (s = 0; s < GFX_SPARE; s++) {
        if (spare_page[s] == page) {
            return s;
        }
    }
    return -1;
}

/* make room for up to count pages from page on, and read them in one go */
static void pages_load(u32 page, u32 count) {
    static u8* to[GFX_FRAMES];
    u32 i;
    for (i = 0; i < count; i++) {
        to[i] = frame_mem[frame_take(page + i)];
    }
    video_stats.page_loads += count;
    load_wait();
    vb_page_read(page, count, to);
}

static const u8* page_get(u32 page) {
    if (page >= GFX_PAGES) {
        plat_fatal("graphics past the end of the ROM");
    }
    if (page_frame[page] == NONE) {
        s32 s = spare_find(page);
        if (s < 0) {
            load_wait();            /* it may be the one on its way */
            if (page_frame[page] == NONE) {
                pages_load(page, 1);
            }
        } else {
            static u8 swap[GFX_PAGE] ALIGN(32);
            s32 f, i;
            vb_spare_get(s, swap);
            spare_page[s] = NONE;
            spare_used[s] = 0;
            f = frame_take(page);
            for (i = 0; i < GFX_PAGE / 4; i++) {
                ((u32*)frame_mem[f])[i] = ((u32*)swap)[i];
            }
            video_stats.page_backs++;
        }
    }
#ifdef TRACE
    plat_trace('U', page);
    plat_page_check(page, frame_mem[page_frame[page]]);
#endif
    frame_used[page_frame[page]] = ++page_tick;
    return frame_mem[page_frame[page]];
}

void video_preload(u32 first, u32 count) {
    u32 end = first + count, n;
    s32 s;
    load_wait();
    while (first < end) {
        if (page_frame[first] != NONE) {
            frame_used[page_frame[first++]] = ++page_tick;
            continue;
        }
        if ((s = spare_find(first)) >= 0) {
            spare_used[s] = ++page_tick;
            first++;
            continue;
        }
        for (n = 1; first + n < end && n < 32 && page_frame[first + n] == NONE && spare_find(first + n) < 0; n++) {
        }
        pages_load(first, n);
        first += n;
    }
}

/* where each fighter's graphics are: for each worth, from the pages most used to the least, first, count, ..., 0 */
#include "fighters.h"
/* what most matches use: hit marks, dust, shadows, gauges, names */
static const u16 common_pages[] = { 1376, 1, 1394, 1, 1397, 3, 1421, 4, 1430, 2, 1433, 4, 1450, 3, 1485, 2, 1959, 4, 0 };

void video_fighter(u32 group) {
    const u16* p;
    for (p = common_pages; p[0]; p += 2) {
        video_preload(p[0], p[1]);
    }
    for (p = fighter_pages[group][0]; p[0]; p += 2) {
        video_preload(p[0], p[1]);
    }
}

/* load.c: pages on their way hold their frames, out of reach of the others */
static u32 coming_page, coming_count;
static s32 coming_frame[JOB_PARTS];

static void pages_arrived(void) {
    u32 i;
    for (i = 0; i < coming_count; i++) {
        s32 f = coming_frame[i];
        frame_page[f] = coming_page + i;
        page_frame[coming_page + i] = f;
        frame_used[f] = ++page_tick;
    }
}

/* what is there already is marked, so that what load.c wants less does not take its place */
static u32 pass_tick;
void video_pass(void) {
    pass_tick = page_tick;
}

static s32 pages_read(u32 first, u32 count, JOB* job) {
    u32 i;
    for (i = 0; i < count; i++) {
        s32 f = frame_take(first + i);
        page_frame[first + i] = NONE;
        frame_page[f] = NONE;
        frame_used[f] = COMING;
        coming_frame[i] = f;
        job->to[i] = frame_mem[f];
    }
    coming_page = first;
    coming_count = count;
    job->file = FILE_GFX;
    job->page = first;
    job->count = count;
    job->arrived = pages_arrived;
    return 1;
}

static s32 pages_ahead(u32 first, u32 count, JOB* job) {
    u32 i;
    s32 s;
    for (; count; first++, count--) {
        if (page_frame[first] != NONE) {
            frame_used[page_frame[first]] = ++page_tick;
        } else if ((s = spare_find(first)) >= 0) {
            spare_used[s] = ++page_tick;
        } else {
            break;
        }
    }
    for (i = 0; i < count && i < JOB_PARTS && page_frame[first + i] == NONE && spare_find(first + i) < 0; i++) {
    }
    if (i == 0) {
        return 0;
    }
    {
        u32 k, old = 0;
        for (k = 0; k < GFX_SPARE; k++) {
            old += spare_used[k] <= pass_tick;
        }
        if (old < i) {
            return 0;
        }
    }
    return pages_read(first, i, job);
}

s32 video_pages_ahead(const u16* runs, JOB* job) {
    for (; runs[0]; runs += 2) {
        if (pages_ahead(runs[0], runs[1], job)) {
            return 1;
        }
    }
    return 0;
}

s32 video_ahead(u32 group, u32 worth, JOB* job) {
    return worth == WORTHS - 1 && video_pages_ahead(common_pages, job) || video_pages_ahead(fighter_pages[group][WORTHS - 1 - worth], job);
}

/* another plan: what its pages are worth */
void video_plan(void) {
    u32 i;
    for (i = 0; i < GFX_PAGES; i++) {
        page_worth[i] = 0;
    }
}

void video_plan_pages(const u16* runs, u32 worth) {
    u32 i;
    for (; runs[0]; runs += 2) {
        for (i = 0; i < runs[1]; i++) {
            if (page_worth[runs[0] + i] < worth) {
                page_worth[runs[0] + i] = worth;
            }
        }
    }
}

void video_plan_fighter(u32 group) {
    u32 i;
    video_plan_pages(common_pages, WORTHS - 1);
    for (i = 0; i < WORTHS - 1; i++) {
        video_plan_pages(fighter_pages[group][i], WORTHS - 1 - i);
    }
}

/* What a tile needs is not there: it is asked for, and until it comes the screen keeps the frame before. The game and
   its music go on meanwhile, as when there is no time to unpack. */
static u16 want[16];
static u32 wants, missing;

static s32 page_here(u32 page) {
    u32 i;
    if (page >= GFX_PAGES || page_frame[page] != NONE || spare_find(page) >= 0) {
        return 1;
    }
    if (warming) {
        return 0;
    }
    for (i = 0; i < wants && want[i] != page; i++) {
    }
    if (i == wants && wants < sizeof(want) / sizeof(want[0])) {
        want[wants++] = page;
    }
    missing = 1;
    video_stats.page = page;
    return 0;
}

s32 video_missing(JOB* job) {
    while (wants) {
        u32 page = want[--wants];
        if (page_frame[page] == NONE && spare_find(page) < 0) {
#ifdef TRACE
            plat_trace('M', page);
#endif
            return pages_read(page, 1, job);
        }
    }
    return 0;
}

/* ---- what each tile of character RAM holds */

#define STREAMS 12288
typedef struct {
    u32 src, dict;          /* byte offsets in the ROM */
    u16 first, count;       /* tiles */
    u16 live;               /* how many still hold this */
    u16 next;               /* free list */
} STREAM;
static STREAM stream[STREAMS];
static u16 stream_free;
static u16 tile_stream[TILES];
static u32 dict_now;

/* the unpacker's state at the start of each block of 16 tiles, for the streams longer than that */
typedef struct {
    u32 src;
    u16 owner;
    u8 last, run;
    u16 second;             /* the other half of a pair, or 0x100 */
} RESUME;
static RESUME resume[TILES / 16 + 1];

/* cached copies: slot = atlas * 256 + n */
static u16 tile_slot[TILES];        /* first copy of a tile */
static u16 slot_next[ATLASES * 256];
static u16 slot_pal[ATLASES * 256];
static u16 slot_tile[ATLASES * 256];

static void shape_forget(u32 first, u32 count);
static void tile_forget(u32 tile) {
    u32 s;
    for (s = tile_slot[tile]; s != NONE; s = slot_next[s]) {
        slot_tile[s] = NONE;
    }
    tile_slot[tile] = NONE;
}

/* Unpack n bytes of 6 bit graphics: 80-FF are pairs from the dictionary, 40-7F repeat the last colour. out may be 0. */
static void unpack(RESUME* r, u32 dict, u8* out, u32 n) {
    const u8* d = page_get(dict / GFX_PAGE) + dict % GFX_PAGE;
    const u8* p = page_get(r->src / GFX_PAGE) + r->src % GFX_PAGE;
    const u8* end = p + (GFX_PAGE - r->src % GFX_PAGE);
    const u8* start = p;
    u32 src = r->src, last = r->last, run = r->run, second = r->second, c, k;
    static u8 dict_copy[256];
    static u32 dict_of = ~0u;
    if (dict_of != dict) {
        for (k = 0; k < 256; k++) {
            if (dict % GFX_PAGE + k == GFX_PAGE) {
                d = page_get(dict / GFX_PAGE + 1) - k;
                d -= dict % GFX_PAGE + k - GFX_PAGE;
            }
            dict_copy[k] = d[k];
        }
        dict_of = dict;
        p = page_get(src / GFX_PAGE) + src % GFX_PAGE;
        end = p + (GFX_PAGE - src % GFX_PAGE);
        start = p;
    }
    d = dict_copy;
    for (;;) {
        if (run) {
            k = run < n ? run : n;
            run -= k;
            n -= k;
            if (out) {
                do {
                    *out++ = last;
                } while (--k);
            }
        }
        if (n == 0) {
            break;
        }
        if (second != 0x100) {
            c = second;
            second = 0x100;
        } else {
            if (p == end) {
                src += p - start;
                start = p = page_get(src / GFX_PAGE);
                end = p + GFX_PAGE;
            }
            c = *p++;
            if (c & 0x80) {
                const u8* e = d + (c & 0x7F) * 2;
                c = e[0];
                second = e[1];
            }
        }
        if (c & 0x40) {
            run = (c & 0x3F) + 1;
        } else {
            last = c & 0x3F;
            if (out) {
                *out++ = last;
            }
            n--;
        }
    }
    r->src = src + (p - start);
    r->last = last;
    r->run = run;
    r->second = second;
}

#define SCANS 64
static u16 scan_list[SCANS];
static u32 scan_in, scan_out, scan_at;

/* A long stream has just come: where its blocks start is found out when they are needed. */
static void stream_begin(u32 id) {
    STREAM* s = &stream[id];
    u32 i;
    for (i = 0; i * 16 < s->count; i++) {
        resume[(s->first >> 4) + i].owner = NONE;
    }
    scan_list[scan_in++ % SCANS] = id;
}

/* In the time that a frame has left: one more block of the streams that came last. 0: nothing to do. */
static s32 warm_shades(void);
s32 video_idle(void) {
    if (scan_in - scan_out > SCANS) {
        scan_out = scan_in - SCANS;
    }
    for (; scan_out != scan_in; scan_out++, scan_at = 0) {
        u32 id = scan_list[scan_out % SCANS];
        STREAM* s = &stream[id];
        RESUME* to = &resume[s->first >> 4];
        RESUME r = { s->src, id, 0, 0, 0x100 };
        if (s->live == 0) {
            continue;
        }
        if (scan_at) {
            to += scan_at;
            if (to[-1].owner != id) {
                continue;
            }
            r = to[-1];
            if (to->owner != id) {
                /* only with what is in memory: up to 4 KB, and the dictionary */
                if (page_frame[r.src / GFX_PAGE] == NONE || page_frame[(r.src + 4096) / GFX_PAGE] == NONE || page_frame[s->dict / GFX_PAGE] == NONE
                    || page_frame[(s->dict + 255) / GFX_PAGE] == NONE) {
                    continue;
                }
                unpack(&r, s->dict, 0, 4096);
                r.owner = id;
                *to = r;
            }
        } else if (to->owner != id) {
            *to = r;
        }
        if (++scan_at * 16 < s->count) {
            return 1;
        }
    }
    return warm_shades();
}

void video_chr_dma(u32 ctrl, u32 dst, u32 src) {
    u32 cmd = ctrl >> 21 & 7, first = dst >> 5, count = ((ctrl & 0x1FFFFF) + 32) >> 5, ofs = (src << 1) - 0x400000, i, id, old;
    STREAM* s;
    if (cmd == 4) {
        dict_now = ofs;
        return;
    }
    if (cmd != 2 || dst & 31 || count == 0 || first + count > TILES) {
        plat_warn("character DMA not supported", ctrl);
        return;
    }
    old = tile_stream[first];
    if (old != NONE) {
        s = &stream[old];
        if (s->src == ofs && s->dict == dict_now && s->first == first && s->count == count && s->live == count) {
            return;         /* it is there already */
        }
    }
    id = stream_free;
    if (id == NONE) {
        plat_fatal("too many character DMA streams");
    }
    s = &stream[id];
    stream_free = s->next;
    s->src = ofs;
    s->dict = dict_now;
    s->first = first;
    s->count = s->live = count;
    shape_forget(first, count);
    for (i = first; i < first + count; i++) {
        old = tile_stream[i];
        if (old != NONE && --stream[old].live == 0) {
            stream[old].next = stream_free;
            stream_free = old;
        }
        tile_stream[i] = id;
        if (tile_slot[i] != NONE) {
            tile_forget(i);
        }
    }
    if (count > 16) {
        stream_begin(id);
    }
}

/* fade: for red, green and blue, bit 6 on, bit 5 towards white, bits 0-4 the level */
static u32 fade_one(u32 c, u32 f) {
    if (f & 0x40) {
        c = f & 0x20 ? (((c ^ 31) * (~f & 31)) >> 5) ^ 31 : c * (f & 31) >> 5;
    }
    return c;
}

void video_color_dma(u32 src, u32 dst, u32 count, u32 fade) {
    u16* ram = (u16*)hw_color_ram;
    u32 p = (src << 1) - 0x400000;
    const u8* s = 0;
    static u8 r[32], g[32], b[32];
    u32 i;
    for (i = 0; i < 32; i++) {
        r[i] = fade_one(i, fade >> 24);
        g[i] = fade_one(i, fade >> 16);
        b[i] = fade_one(i, fade);
    }
    for (; count; count--, dst++, p += 2) {
        u32 v;
        if (s == 0 || p % GFX_PAGE == 0) {
            s = page_get(p / GFX_PAGE);
        }
        v = s[p % GFX_PAGE] << 8 | s[p % GFX_PAGE + 1];
        ram[dst & 0x1FFFF] = (v & 0x8000) | r[v & 31] | g[v >> 5 & 31] << 5 | b[v >> 10 & 31] << 10;
    }
}

/* the last blocks unpacked */
#define BLOCKS 16
static u8 block_mem[BLOCKS][4096] ALIGN(32);
static struct { u32 src, first, used; u16 id; } block[BLOCKS];
static u32 block_tick;

static const u8* tile_pixels(u32 tile) {
    u32 id = tile_stream[tile], at, first, i, old = 0, n;
    STREAM* s;
    RESUME r;
    if (id == NONE) {
        return 0;
    }
    s = &stream[id];
    at = tile - s->first;
    first = at & ~15;
    for (i = 0; i < BLOCKS; i++) {
        if (block[i].used && block[i].id == id && block[i].src == s->src && block[i].first == first) {
            block[i].used = ++block_tick;
            return block_mem[i] + (at - first) * 256;
        }
        if (block[i].used < block[old].used) {
            old = i;
        }
    }
    if (s->count > 16) {
        /* from the nearest block before it that is known; another stream may have shared a block with this one */
        RESUME* to = &resume[(s->first + first) >> 4];
        RESUME* from = to;
        RESUME* start = &resume[s->first >> 4];
        while (from > start && from->owner != id) {
            from--;
        }
        if (from->owner != id) {
            RESUME begin = { s->src, id, 0, 0, 0x100 };
            *from = begin;
        }
        for (; from < to; from++) {
            if (preparing && (unready || (unready = !warming && plat_time_up()))) {
                return 0;
            }
            if (preparing && !(page_here(from->src / GFX_PAGE) && page_here(s->dict / GFX_PAGE))) {
                return 0;
            }
            r = *from;
            unpack(&r, s->dict, 0, 4096);
            r.owner = id;
            from[1] = r;
            video_stats.scanned += 16;
        }
        r = *to;
    } else {
        RESUME begin = { s->src, 0, 0, 0, 0x100 };
        r = begin;
    }
    n = s->count - first < 16 ? s->count - first : 16;
    /* and the page after, if it goes on there as graphics usually shrink */
    if (preparing && !(page_here(r.src / GFX_PAGE) & page_here(s->dict / GFX_PAGE) & page_here((r.src + n * 64) / GFX_PAGE))) {
        return 0;
    }
    unpack(&r, s->dict, block_mem[old], n * 256);
    video_stats.unpacked += n;
    block[old].id = id;
    block[old].src = s->src;
    block[old].first = first;
    block[old].used = ++block_tick;
    return block_mem[old] + (at - first) * 256;
}

/* ---- atlases */

typedef struct {
    u16 pal[4];             /* palette in each quarter of the colours, or NONE */
    u16 fill;               /* tiles given out */
    u32 used;
    u32 checked[4];         /* frame in which the colours were last compared */
    u16 colour[4][64];      /* as sent */
} ATLAS;
static ATLAS atlas[ATLASES];
static u8 pal_home[PALETTES];     /* atlas * 4 + quarter where a palette's next tile goes; valid if pal_has */
static u8 pal_has[PALETTES];

static void atlas_empty(u32 a) {
    u32 i, t, s;
    u16* link;
    for (i = 0; i < atlas[a].fill; i++) {
        t = slot_tile[a * 256 + i];
        if (t == NONE) {
            continue;
        }
        for (link = &tile_slot[t]; *link != a * 256 + i; link = &slot_next[*link]) {
        }
        *link = slot_next[a * 256 + i];
        slot_tile[a * 256 + i] = NONE;
    }
    for (i = 0; i < 4; i++) {
        s = atlas[a].pal[i];
        if (s != NONE && pal_has[s] && pal_home[s] == a * 4 + i) {
            pal_has[s] = 0;
        }
        atlas[a].pal[i] = NONE;
    }
    atlas[a].fill = 0;
}

/* a quarter of an atlas with room for one more tile of this palette, or -1 */
static s32 home_for(u32 pal) {
    s32 a, i, best = -1;
    if (pal_has[pal] && atlas[pal_home[pal] >> 2].fill < 256) {
        return pal_home[pal];
    }
    /* an atlas in use with a free quarter and a good part of its room left */
    for (a = 0; a < ATLASES && best < 0; a++) {
        if (atlas[a].used + 3 > now && atlas[a].fill < 160) {
            for (i = 0; i < 4; i++) {
                if (atlas[a].pal[i] == NONE) {
                    best = a * 4 + i;
                    break;
                }
            }
        }
    }
    if (best < 0) {
        for (a = 1, i = 0; a < ATLASES; a++) {
            if (atlas[a].used < atlas[i].used) {
                i = a;
            }
        }
        if (atlas[i].used + 3 > now) {
            return -1;          /* the frames still on their way to the screen use them all */
        }
        if (atlas[i].fill) {
            video_stats.atlas_evictions++;
        }
        atlas_empty(i);
        best = i * 4;
    }
    a = best >> 2;
    atlas[a].pal[best & 3] = pal;
    atlas[a].checked[best & 3] = 0;
    pal_home[pal] = best;
    pal_has[pal] = 1;
    return best;
}

/* send the colours if they changed since the last time */
static void colours_check(u32 a, u32 sub) {
    ATLAS* t = &atlas[a];
    const u32* ram;
    u32* had = (u32*)t->colour[sub];
    u32 i, first = t->checked[sub] == 0;
    if (t->checked[sub] == now) {
        return;
    }
    t->checked[sub] = now;
    ram = (const u32*)(hw_color_ram + t->pal[sub] * 128);
    for (i = 0; i < 32 && ram[i] == had[i]; i++) {
    }
    if (i < 32 || first) {
        for (i = 0; i < 32; i++) {
            had[i] = ram[i];
        }
        vb_palette(a, sub, t->colour[sub]);
        video_stats.palettes++;
    }
}


/* the slot of a tile in a palette, unpacking it if needed; -1: nothing to draw */
static s32 slot_get(u32 tile, u32 pal) {
    u32 s;
    s32 q;
    const u8* p;
    tile &= TILES - 1;
    for (s = tile_slot[tile]; s != NONE; s = slot_next[s]) {
        if (slot_pal[s] == pal) {
            break;
        }
    }
    if (s == NONE) {
        if (preparing && (unready || (unready = !warming && plat_time_up()))) {
            return -1;
        }
        p = tile_pixels(tile);
        if (!p) {
            return -1;
        }
        q = home_for(pal);
        if (q < 0) {
            video_stats.lost++;
            return -1;
        }
        s = (q >> 2) * 256 + atlas[q >> 2].fill++;
        slot_pal[s] = pal;
        slot_tile[s] = tile;
        slot_next[s] = tile_slot[tile];
        tile_slot[tile] = s;
        vb_tile(s >> 8, s & 255, p, q & 3);
        video_stats.tiles++;
    }
    atlas[s >> 8].used = now;
    if (preparing) {
        return -1;
    }
    {
        u32 sub;
        for (sub = 0; atlas[s >> 8].pal[sub] != pal; sub++) {
        }
        colours_check(s >> 8, sub);
    }
    return s;
}

static u32 palette_of(u32 attr, u32 is64) {
    return is64 ? attr & 0x1FF : (attr & 0x1FF) << 2 & 0x7FF;
}

static s32 view_w, view_h;

/* ---- shadows
 *
 * A shadow does not mix colours: what is under it takes them from the palettes that are 0x8000 colours further on, where
 * each stage has its colours as they look in the shade. So what is under it is drawn again with those, only where the
 * shadow is: each quad below is cut into the rectangles of it that are in the shade. */

typedef struct {
    s16 x, y;
    u16 tile, pal, order;
    u8 w, h, top, lines, flip, layer;
} UNDER;
#define UNDERS 2048
static UNDER under_of[2][UNDERS] __attribute__((aligned(4))), *under = under_of[0];         /* of this frame and of the one before */
static u32 unders, orders;
static u32 warm_at;
static s32 in_layer;

#define SHADE_LINES 128
#define SHADE_WORDS 24
static u32 shade[SHADE_LINES][SHADE_WORDS];
#define SHADES 512
typedef struct { s16 x, y; u16 tile; u8 w, h, top, lines, flip, none; } SHADE;
static SHADE shades[SHADES] __attribute__((aligned(4)));
static u32 shade_count;

/* the shape of the shadows' tiles, a bit for each dot: some screens have more than a hundred of them, and unpacking them for
   every frame took too long */
#define SHAPES 512
static s32 parts_good;
static u32 shapes_changed;             /* counts the changes of tiles whose shape was known */
static struct { u16 known, line[16]; } shape[SHAPES];      /* by the low bits of the tile; known: the tile + 1 */

static void shape_forget(u32 first, u32 count) {
    u32 i;
    for (i = first; i < first + count; i++) {
        if (shape[i % SHAPES].known == i + 1) {
            shape[i % SHAPES].known = 0;
            shapes_changed++;
        }
    }
}

static const u16* shape_get(u32 tile) {
    u32 i, k;
    u16* line = shape[tile % SHAPES].line;
    const u8* p;
    if (shape[tile % SHAPES].known == tile + 1) {
        return line;
    }
    p = tile_pixels(tile);
    if (!p) {
        parts_good = 0;
        return 0;
    }
    shape[tile % SHAPES].known = tile + 1;
    for (i = 0; i < 16; i++) {
        u32 bits = 0;
        for (k = 0; k < 16; k++) {
            bits |= (*p++ & 1) << k;
        }
        line[i] = bits;
    }
    return line;
}

static s32 slot_get(u32 tile, u32 pal);

/* The passes that prepare a frame and draw it find the same: what the first cut is kept for the second. */
#define PARTS 1024
typedef struct { u16 under, batch; s16 l, t, r, b; } PART;
static PART part_of[2][PARTS], *part = part_of[0];
static u32 parts, batch, part_at;

static void part_draw(const UNDER* q, s32 l, s32 t, s32 r, s32 b) {
    s32 s;
    if (preparing) {
        if (parts < PARTS) {
            part[parts].under = q - under; part[parts].batch = batch;
            part[parts].l = l; part[parts].t = t; part[parts].r = r; part[parts++].b = b;
        } else {
            parts_good = 0;
        }
        return;
    }
    s = slot_get(q->tile, q->pal | 0x200);
    if (s >= 0) {
        vb_part(s >> 8, s & 255, q->top, q->lines, q->x, q->y, q->w, q->h, q->flip, q->order, l, t, r, b);
        video_stats.quads++;
    }
}

/* A quad under the shade in the lines from y0 to y1 of the screen: each block of dots in the shade, as wide and then as
   high as it goes. Most are whole tiles. */
static void shade_quad(const UNDER* q, s32 y0, s32 y1) {
    s32 t = q->y > y0 ? q->y : y0, b = q->y + q->h < y1 ? q->y + q->h : y1, l = q->x > 0 ? q->x : 0, r = q->x + q->w < view_w ? q->x + q->w : view_w;
    s32 x, y, asked = 0;
    u32 line[SHADE_LINES], any, every;
    for (; l < r; l += 32) {
        u32 all = r - l < 32 ? (1u << (r - l)) - 1 : ~0u;
        for (any = 0, every = all, y = t; y < b; y++) {
            const u32* m = &shade[y - y0][l >> 5];
            u32 v = m[0] >> (l & 31);
            if (l & 31 && l >> 5 < SHADE_WORDS - 1) {
                v |= m[1] << (32 - (l & 31));
            }
            any |= line[y - t] = v & all;
            every &= v;
        }
        if (any == 0) {
            continue;
        }
        if (preparing && !asked) {
            asked = 1;
            slot_get(q->tile, q->pal | 0x200);
        }
        if (every == all) {
            part_draw(q, l, t, l + 32 < r ? l + 32 : r, b);
            continue;
        }
        for (y = 0; y < b - t; y++) {
            while (line[y]) {
                u32 run;
                s32 end, down;
                for (x = 0; !(line[y] >> x & 1); x++) {
                }
                for (end = x; end < 32 && line[y] >> end & 1; end++) {
                }
                run = (end < 32 ? (1u << end) - 1 : ~0u) & ~((1u << x) - 1);
                for (down = y; down < b - t && (line[down] & run) == run; down++) {
                    line[down] &= ~run;
                }
                part_draw(q, l + x, t + y, l + end, t + down);
            }
        }
    }
}

/* a line of a shadow's tile, w dots wide on the screen from x on: which of the words of a line of shade it fills */
static u32 wide[SHADE_WORDS];
static s32 wide_from, wide_to;

static void shade_line(u32 bits, s32 w, s32 dx, u32 flip, s32 x) {
    s32 i, a, b, end, l = x < 0 ? 0 : x, r = x + w < view_w ? x + w : view_w;
    wide_from = l >> 5;
    wide_to = (r - 1) >> 5;
    for (i = wide_from; i <= wide_to; i++) {
        wide[i] = 0;
    }
    for (i = 0; i < 16; i = end) {
        for (end = i + 1; end < 16 && (bits >> end & 1) == (bits >> i & 1); end++) {
        }
        if (!(bits >> i & 1)) {
            continue;
        }
        /* dot n of the screen shows dot n * dx >> 16 of the tile; dividing is slow, and most lines are full */
        a = i == 0 ? 0 : ((i << 16) + dx - 1) / dx;
        b = end == 16 ? w : ((end << 16) + dx - 1) / dx;
        a = a < w ? a : w;
        b = end == 16 || b > w ? w : b;
        if (flip) {
            s32 k = w - b;
            b = w - a;
            a = k;
        }
        a = a + x < l ? l : a + x;
        b = b + x > r ? r : b + x;
        while (a < b) {
            s32 n = 32 - (a & 31) < b - a ? 32 - (a & 31) : b - a;
            wide[a >> 5] |= (n < 32 ? (1u << n) - 1 : ~0u) << (a & 31);
            a += n;
        }
    }
}

/* What the frame before had, and the parts it was cut into. While a super art's flash darkens the screen nothing in the
   background moves, and the cut, 3 ms, comes out the same. */
#define BATCHES 16
static struct {
    u32 batches, shades, changed;       /* shades: in all */
    s32 good, w, h;
    struct { u32 unders, shade, shades, part, parts; } batch[BATCHES];
    SHADE shade[SHADES];
} cuts_of[2], *cuts = &cuts_of[0];
static u32 same_unders;                 /* so many of the frame's are those of the frame before */

static s32 same_words(const void* a, const void* b, u32 bytes) {
    const u32 *p = a, *q = b;
    for (; bytes; bytes -= 4) {
        if (*p++ != *q++) {
            return 0;
        }
    }
    return 1;
}

/* a new frame: this one becomes the one before */
static void cuts_begin(void) {
    u32 k = cuts == &cuts_of[0];
    cuts->batches = batch;
    cuts->good = parts_good && batch <= BATCHES && cuts->shades <= SHADES;
    cuts = &cuts_of[k];
    cuts->changed = shapes_changed;     /* now: the game changes them between two frames */
    cuts->w = view_w;
    cuts->h = view_h;
    under = under_of[k];
    part = part_of[k];
    cuts->shades = 0;
    same_unders = 0;
}

/* notes a batch down; 1: it was the same in the frame before, and its parts are copied */
static s32 cuts_same(void) {
    u32 k = cuts == &cuts_of[0], n = batch - 1, i, was = 0xFFFF;
    __typeof__(cuts) old = &cuts_of[k];
    if (n >= BATCHES || cuts->shades + shade_count > SHADES) {
        cuts->shades = SHADES + 1;
        return 0;
    }
    cuts->batch[n].unders = unders;
    cuts->batch[n].shade = cuts->shades;
    cuts->batch[n].shades = shade_count;
    cuts->batch[n].part = parts;
    for (i = 0; i < shade_count; i++) {
        cuts->shade[cuts->shades++] = shades[i];
    }
    if (!old->good || old->changed != shapes_changed || old->w != view_w || old->h != view_h || n >= old->batches || old->batch[n].unders != unders
        || old->batch[n].shades != shade_count || !same_words(old->shade + old->batch[n].shade, shades, shade_count * sizeof(SHADE))) {
        return 0;
    }
    while (same_unders < unders && same_words(under + same_unders, under_of[k] + same_unders, sizeof(UNDER))) {
        same_unders++;
    }
    if (same_unders < unders || parts + old->batch[n].parts > PARTS) {
        return 0;
    }
    for (i = 0; i < old->batch[n].parts; i++) {
        const PART* p = &part_of[k][old->batch[n].part + i];
        part[parts] = *p;
        part[parts++].batch = batch;
        if (p->under != was) {
            was = p->under;
            slot_get(under[was].tile, under[was].pal | 0x200);
        }
    }
    cuts->batch[n].parts = old->batch[n].parts;
    return 1;
}

/* the shadows noted down since the last thing that was not one: all their dots together, so that two darken once */
static void shades_draw(void) {
    s32 low = 0x7FFF, high = -0x7FFF, from, y, x, i;
    if (shade_count == 0) {
        return;
    }
    batch++;
    if (!preparing && parts_good) {
        for (; part_at < parts && part[part_at].batch == batch; part_at++) {
            part_draw(&under[part[part_at].under], part[part_at].l, part[part_at].t, part[part_at].r, part[part_at].b);
        }
        shade_count = 0;
        return;
    }
    if (preparing && cuts_same()) {
        shade_count = 0;
        return;
    }
    for (i = 0; i < shade_count; i++) {
        low = shades[i].y < low ? shades[i].y : low;
        high = shades[i].y + shades[i].h > high ? shades[i].y + shades[i].h : high;
    }
    low = low < 0 ? 0 : low;
    high = high > view_h ? view_h : high;
    for (from = low; from < high; from += SHADE_LINES) {
        s32 lines = high - from < SHADE_LINES ? high - from : SHADE_LINES;
        for (y = 0; y < lines; y++) {
            for (x = 0; x < SHADE_WORDS; x++) {
                shade[y][x] = 0;
            }
        }
        for (i = 0; i < shade_count; i++) {
            s32 w = shades[i].w, h = shades[i].h, dx = (16 << 16) / w, dy = (shades[i].lines << 16) / h;
            s32 had = -1, had_bits = -1;
            const u16* p;
            if (shades[i].y >= from + lines || shades[i].y + h <= from || !(p = shape_get(shades[i].tile))) {
                continue;
            }
            for (y = 0; y < h; y++) {
                s32 to = shades[i].y + y - from, line = shades[i].top + ((shades[i].flip & FLIP_Y ? h - 1 - y : y) * dy >> 16);
                if (to < 0 || to >= lines || p[line] == 0) {
                    continue;
                }
                if (line != had) {      /* a tile made larger has the same line several times */
                    had = line;
                    if (p[line] != had_bits) {
                        had_bits = p[line];
                        shade_line(had_bits, w, dx, shades[i].flip & FLIP_X, shades[i].x);
                    }
                }
                for (x = wide_from; x <= wide_to; x++) {
                    shade[to][x] |= wide[x];
                }
            }
        }
        for (i = 0; i < unders; i++) {
            const UNDER* q = &under[i];
            if (q->y < from + lines && q->y + q->h > from && !(q->pal & 0x200)) {
                shade_quad(q, from, from + lines);
            }
        }
    }
    if (preparing && batch <= BATCHES) {
        cuts->batch[batch - 1].parts = parts - cuts->batch[batch - 1].part;
    }
    shade_count = 0;
}

/* a tile at a place, or a part of its lines */
static void place(u32 tile, u32 pal, u32 top, u32 lines, s32 x, s32 y, s32 w, s32 h, u32 flip, s32 alpha) {
    s32 s;
    tile &= TILES - 1;
    if (alpha) {
        if (shade_count == SHADES) {
            shades_draw();
        }
        shades[shade_count].x = x; shades[shade_count].y = y; shades[shade_count].w = w; shades[shade_count].h = h;
        shades[shade_count].top = top; shades[shade_count].lines = lines; shades[shade_count].flip = flip;
        shades[shade_count++].tile = tile;
        return;
    }
    if (shade_count) {
        shades_draw();
    }
    s = slot_get(tile, pal);
    orders++;
    if (s >= 0) {
        vb_quad(s >> 8, s & 255, top, lines, x, y, w, h, flip, orders);
        video_stats.quads++;
    }
    if (unders < UNDERS) {
        UNDER* q = &under[unders++];
        q->x = x; q->y = y; q->w = w; q->h = h;
        q->tile = tile; q->pal = pal; q->order = orders;
        q->top = top; q->lines = lines; q->flip = flip; q->layer = in_layer;
    }
}

/* The flash of a super art darkens the whole background from one frame to the next, more than 300 tiles: the background's
   tiles are unpacked in the shade too in the time that the frames before leave. One tile at most; 0: nothing to do. */
static s32 warm_shades(void) {
    s32 i, s, made = 0;
    if (unready || missing || warm_at == unders) {
        return 0;               /* the picture itself comes first */
    }
    /* only while some atlases have had no use for a while: the fighters' own tiles are worth more */
    for (i = s = 0; i < ATLASES; i++) {
        s += atlas[i].used + 45 < now || atlas[i].fill == 0;
    }
    if (s < 2) {
        warm_at = unders;
        return 0;
    }
    for (i = 0; i < 64 && !made && warm_at < unders; i++, warm_at++) {
        const UNDER* q = &under[warm_at];
        u32 had = video_stats.tiles;
        if (!q->layer || q->pal & 0x200) {
            continue;
        }
        warming = preparing = 1;
        s = missing;
        slot_get(q->tile, q->pal | 0x200);
        missing = s;
        warming = preparing = 0;
        made = video_stats.tiles != had;
    }
    return warm_at < unders;
}

/* ---- the sprite list */

#define VREG(o) (*(u16*)(hw_video_reg + (o)))

/* the lines from y0 to y1 of a scroll layer */
static void draw_layer(const u16* r, s32 y0, s32 y1) {
    u32 sy = r[1] + 4, map = (r[4] & 0x7F) << 12, table = (r[4] >> 8 & 0x7F) << 12;
    u32 mirror = r[3] & 0x800 ? 63 : 0, turn = r[3] & 0x400 ? 0x3FF : 0;
    s32 y, next, x;
    if (!(r[3] & 0x8000)) {
        return;
    }
    for (y = y0; y < y1; y = next) {
        u32 line = ((y + sy) & 0x3FF) ^ turn, sx = r[0], row = (line / 16 + 1) & 63, top;
        /* lines that show the same row of tiles with the same scroll go together */
        next = y + (turn ? line % 16 + 1 : 16 - line % 16);
        if (next > y1) {
            next = y1;
        }
        if (r[3] & 0x4000) {
            const u16* t = (const u16*)(hw_sprite_ram + table);
            u32 add = t[((line + 16) & 0x3FF) * 2] & 0x3FF;
            for (x = y + 1; x < next; x++) {
                if ((t[((((x + sy) & 0x3FF) ^ turn) + 16 & 0x3FF) * 2] & 0x3FF) != add) {
                    next = x;
                }
            }
            sx += add;
        }
        top = turn ? line % 16 - (next - y - 1) : line % 16;
        for (x = -(s32)(sx % 16); x < view_w; x += 16) {
            u32 col = ((x + sx) / 16 & 63) ^ mirror, a, flip;
            const u16* c = (const u16*)(hw_sprite_ram + map + row * 256 + col * 4);
            a = c[1];
            flip = (a & 0x1000 ? FLIP_X : 0) ^ (mirror ? FLIP_X : 0) | (a & 0x800 ? FLIP_Y : 0);
            place(c[0] >> 1, palette_of(a, a & 0x200), a & 0x800 ? 16 - top - (next - y) : top, next - y, x, y, 16, next - y, flip, a & 0x400);
        }
    }
}

static s32 wrap(s32 v) {
    v &= 0x3FF;
    return v & 0x200 ? v - 0x400 : v;
}

static void draw_sprite(const u16* l, const u16* g, const u16* e) {
    static const u8 tiles_of[4] = { 8, 1, 2, 4 };
    u32 a = e[1], hd = (e[4] >> 8 & 0x7F) + 1, wd = (e[4] & 0x7F) + 1, ny = tiles_of[e[5] >> 2 & 3], nx = tiles_of[e[5] & 3];
    u32 pal, fx, fy, u, v, n = 0, xi = (wd << 16) / nx, yi = (hd << 16) / ny, xs = xi / 16, ys = yi / 16;
    s32 x, y, w, h, alpha = (l[4] | a) >> 10 & 1;
    fx = (a ^ l[4]) >> 12 & 1;
    fy = (a ^ l[4]) >> 11 & 1;
    /* sizes and positions with the chip's roundings: a tile that is not a whole number of dots grows a little */
    if (xs & 0xFFFF) xs += 0x1000;
    if (ys & 0xFFFF) ys += 0x1000;
    w = (xs * 16 + 0x8000) >> 16;
    h = (ys * 16 + 0x8000) >> 16;
    x = (l[2] & 0x3FF) + (e[2] & 0x3FF) + (g[0] & 0x3FF) + 1;
    y = (l[3] & 0x3FF) + (e[3] & 0x3FF) + (g[1] & 0x3FF) + hd / 2;
    if (fx) {
        x += (s32)((nx - 1) * xi >> 16) - (s32)(wd / 2);
    } else {
        x += (s32)(wd / 2) - (s32)(nx * xi >> 16);
    }
    if (fy) {
        y -= (ny - 1) * yi >> 16;
    }
    pal = palette_of(l[4] & 0x2000 ? l[4] : a, (l[4] & 0x4000 ? l[4] : a) & 0x200);
    for (u = 0; u < nx; u++) {
        s32 px = wrap(x + (fx ? -(s32)(u * xi >> 16) : (s32)(u * xi >> 16)));
        if (px >= view_w || px + w <= 0) {
            n += ny;
            continue;
        }
        for (v = 0; v < ny; v++, n++) {
            s32 py = wrap(0x3FF - 17 - (y + (fy ? (s32)(v * yi >> 16) : -(s32)(v * yi >> 16))));
            if (py >= view_h || py + h <= 0) {
                continue;
            }
            if (w > 0 && h > 0) {
                place((e[0] >> 1) + n, pal, 0, 16, px, py, w, h, (fx ? FLIP_X : 0) | (fy ? FLIP_Y : 0), alpha);
            }
        }
    }
}

/* ---- the text layer */

static u32 char_seen[512], char_pal_seen[32];
static u16 char_had[512][32];
static u16 char_pal_had[32][16];

static void draw_text(void) {
    const u16* cell = (const u16*)SS_PAGE;
    s32 x, y;
    u32 i;
    for (y = 0; y < 28; y++, cell += 32) {
        for (x = 0; x < 48; x++, cell += 2) {
            u32 no = (cell[0] & 0xFF) | (cell[1] & 1) << 8, pal = cell[1] >> 1 & 31;
            const u16* p = (const u16*)(hw_ss_ram + 0x8000) + no * 32;
            static u8 blank[512];
            if (char_seen[no] != now) {
                u32 any = 0, changed = char_seen[no] == 0;
                char_seen[no] = now;
                for (i = 0; i < 32; i++) {
                    any |= p[i] & 0xFF;
                    if (char_had[no][i] != p[i]) {
                        char_had[no][i] = p[i];
                        changed = 1;
                    }
                }
                blank[no] = any == 0;
                if (changed && any) {
                    vb_char(no, p);
                }
            }
            if (blank[no]) {
                continue;
            }
            if (char_pal_seen[pal] != now) {
                const u16* c = (const u16*)hw_color_ram + 0x1FE00 + pal * 16;
                u32 changed = char_pal_seen[pal] == 0;
                char_pal_seen[pal] = now;
                for (i = 0; i < 16; i++) {
                    if (char_pal_had[pal][i] != c[i]) {
                        char_pal_had[pal][i] = c[i];
                        changed = 1;
                    }
                }
                if (changed) {
                    vb_char_palette(pal, c);
                }
            }
            vb_char_quad(no, pal, x * 8, y * 8, (cell[1] & 0x80 ? FLIP_X : 0) | (cell[1] & 0x40 ? FLIP_Y : 0));
            video_stats.quads++;
        }
    }
}

static void draw_list(void) {
    const u16* l = hw_sprite_list;
    u32 i, j;
    if (preparing) {
        cuts_begin();
    }
    unders = orders = shade_count = batch = part_at = warm_at = 0;
    if (preparing) {
        parts = 0;
        parts_good = 1;
    }
    for (i = 0; i < 0x200 && !(l[0] & 0x8000); i++, l += 8) {
        const u16* g = (const u16*)(hw_video_reg + (l[0] >> 12 & 7) * 4);
        const u16* e = (const u16*)(hw_sprite_ram + ((l[1] & 0x7FF0) >> 4) * 256);
        for (j = l[0] & 0x1FF; j; j--, e += 8) {
            if (!(e[5] & 0xC)) {
                continue;
            }
            if (e[5] & 3) {
                draw_sprite(l, g, e);
            } else {
                /* a band of a scroll layer, from its bottom line up; it may wrap round the 1024 lines */
                s32 h = (e[4] >> 8 & 0x7F) + 1, y0 = wrap(-(s32)((e[3] & 0x3FF) + (g[1] & 0x3FF)) - 19), y1 = y0 + h;
                if (y0 < 0) y0 = 0;
                if (y1 > view_h) y1 = view_h;
                if (y0 < y1) {
                    in_layer = 1;
                    draw_layer((const u16*)(hw_video_reg + 0x20 + (e[5] >> 4 & 3) * 16), y0, y1);
                    in_layer = 0;
                }
            }
        }
    }
    shades_draw();
}

s32 video_draw(void) {
    static u32 again;
    u32 zx = VREG(0x6E) & 0xFF, zy = VREG(0x7E) & 0xFF;
    if (!again) {
        now++;
    }
    video_stats.quads = video_stats.palettes = video_stats.tiles = video_stats.unpacked = 0;
    zx = zx > 128 ? 128 : zx < 1 ? 64 : zx;
    zy = zy > 128 ? 128 : zy < 1 ? 64 : zy;
    view_w = (384 * zx + 32) >> 6;
    view_h = (224 * zy + 32) >> 6;
    preparing = 1;
    unready = missing = 0;
    draw_list();
    preparing = 0;
    /* a page takes a while to come; time does not get better by waiting when the picture is another in each frame */
    if ((missing && again < 12) || (unready && again < 4)) {
        again++;
        if (missing) {
            video_stats.no_page++;
        } else {
            video_stats.no_time++;
        }
        return 0;
    }
    again = 0;
    vb_begin(zx, zy, *(u16*)hw_color_ram);
    draw_list();
    draw_text();
    vb_end();
    return 1;
}

void video_init(void) {
    u32 i;
    for (i = 0; i < GFX_FRAMES; i++) {
        frame_page[i] = NONE;
    }
    for (i = 0; i < GFX_SPARE; i++) {
        spare_page[i] = NONE;
    }
    for (i = 0; i < GFX_PAGES; i++) {
        page_frame[i] = NONE;
    }
    for (i = 0; i < TILES; i++) {
        tile_stream[i] = tile_slot[i] = NONE;
    }
    for (i = 0; i < STREAMS; i++) {
        stream[i].next = i + 1 < STREAMS ? i + 1 : NONE;
    }
    for (i = 0; i <= TILES / 16; i++) {
        resume[i].owner = NONE;
    }
    for (i = 0; i < ATLASES; i++) {
        atlas[i].pal[0] = atlas[i].pal[1] = atlas[i].pal[2] = atlas[i].pal[3] = NONE;
    }
    for (i = 0; i < ATLASES * 256; i++) {
        slot_tile[i] = NONE;
    }
}
