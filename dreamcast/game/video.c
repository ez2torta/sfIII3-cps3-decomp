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
#include "train.h"

#define ALIGN(n) __attribute__((aligned(n)))
#define NONE 0xFFFF
#define TILES 0x8000
/* Before a frame is drawn its list is gone through once without drawing, to unpack the tiles that are missing. When that
   takes too long the screen keeps the frame before and the rest is left for the next: the game and its music go on. */
static s32 preparing, unready;
static s32 warming;                     /* ahead of need, in the time left: takes what is there and asks for nothing; 2: makes nothing either */
/* In a super art preparing takes longer than a frame has, and a picture left for later was tried again four times, and
   then drawn walking the scene twice: one picture shown in five. Now the one after a picture that was left takes the time
   it takes, and so do those of the next half second. */
static s32 rushed;

VIDEO_STATS video_stats;
static u32 now = 8;     /* frame number, for the least recently used */

/* ---- compressed graphics by pages */

static u8 frame_mem[GFX_FRAMES][GFX_PAGE] ALIGN(32);
static u16 frame_page[GFX_FRAMES];
static u32 frame_used[GFX_FRAMES];
static u16 page_frame[GFX_PAGES];
static u32 page_tick = 1;
s32 spares = GFX_SPARE_LEAST;           /* as many as there is video memory for */
static u16 spare_page[GFX_SPARE];
static u8 page_spare[GFX_PAGES];        /* where a page is there, + 1 */
static u32 spare_used[GFX_SPARE];
static u16 spare_hits[GFX_SPARE];      /* tiles read from it since it is there */

static s32 frames = GFX_FRAMES; /* without those lent */

/* When a match does not fit, what is loaded and not used yet must not be the first to go: the oldest page is the one
   whose time without use, divided by this for the worth of the page, is the longest. */
static u8 page_worth[GFX_PAGES];        /* 0: only passing by; 1: a fighter's that is hardly ever shown ... WORTHS - 1 */
static const u8 worth_shift[WORTHS] = { 0, 1, 3, 5 };
#define COMING 0xFFFFFFFF

/* The spare pages are in video memory, which the processor reads slowly: to bring one back takes 5 ms on the console. A
   tile made ready is read from there alone; what is read all over, graphics as they were and directories (the pages before
   this one), is the last to go there. */
static u32 blocks_page;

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
        if (page == frame_page && page[i] < blocks_page && page_worth[page[i]] && age > 256 && age != COMING) {
            age = (age - 257) / 16 + 257;
        }
        if (age > most) {
            most = age;
            f = i;
        }
    }
    return f;
}

static void spare_leave(s32 s) {
    if (spare_page[s] != NONE) {
        page_spare[spare_page[s]] = 0;
        spare_page[s] = NONE;
    }
}

/* a frame for a page: what it had goes to the oldest place of the spare memory */
static s32 frame_take(u32 page) {
    s32 f = oldest(frame_page, frame_used, frames), s;
    if (frame_page[f] != NONE) {
        s = oldest(spare_page, spare_used, spares);
        spare_leave(s);
        spare_page[s] = frame_page[f];
        page_spare[spare_page[s]] = s + 1;
        spare_used[s] = frame_used[f];
        spare_hits[s] = 0;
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
    return page_spare[page] - 1;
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

/* a page on its way out of video memory: all of it at once (page_get), or a piece at a time (page_promote) */
static u8 swap[GFX_PAGE] ALIGN(32);
static u16 promoting = NONE;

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
            s32 f, i;
            promoting = NONE;       /* what had been brought of it is written over */
            vb_spare_get(s, swap);
            spare_leave(s);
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

const u8* video_page(u32 page) {
    return page_get(page);
}

/* The same to read only a little of it: it may stay in the spare memory. */
static const u8* page_look(u32 page) {
    s32 s;
    if (page_frame[page] == NONE && (s = spare_find(page)) >= 0) {
        spare_used[s] = ++page_tick;
        spare_hits[s] += spare_hits[s] < 1000;
        video_stats.looks++;
        return vb_spare_at(s);
    }
    return page_get(page);
}

/* In the time that a frame has left, those that are read again and again come back, a piece each time. 0: nothing to do. */
#define PIECE 1024
static s32 page_promote(void) {
    static u32 at;
    s32 s, i, f;
    if (promoting != NONE && (page_frame[promoting] != NONE || (s = spare_find(promoting)) < 0)) {
        promoting = NONE;            /* it has come by itself, or gone */
    }
    if (promoting == NONE) {
        for (i = 0, s = -1; i < spares; i++) {
            if (spare_page[i] != NONE && spare_hits[i] >= 24 && (s < 0 || spare_hits[i] > spare_hits[s])) {
                s = i;
            }
        }
        if (s < 0) {
            return 0;
        }
        promoting = spare_page[s];
        at = 0;
    }
    if (at < GFX_PAGE) {
        const u32* from = (const u32*)(vb_spare_at(s) + at);
        for (i = 0; i < PIECE / 4; i++) {
            ((u32*)(swap + at))[i] = from[i];
        }
        at += PIECE;
        return 1;
    }
    spare_leave(s);
    spare_used[s] = spare_hits[s] = 0;
    f = frame_take(promoting);
    for (i = 0; i < GFX_PAGE / 4; i++) {
        ((u32*)frame_mem[f])[i] = ((u32*)swap)[i];
    }
    video_stats.promoted++;
    promoting = NONE;
    return 1;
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
#define PACKED_LISTS
#include "packed.h"
#define PACKED_BUDGET 250       /* pages: with more, the largest pairs waited for the disc in the fight. What does not fit goes by use, as other pages */
/* the same with the stage. The largest pairs do without: in eight matches the disc was waited for in 50 pictures, 79 with 250 here */
#define STAGE_BUDGET 215
u32 stage_budget = STAGE_BUDGET;
/* Where the last blocks of ready-made tiles were found. To look for one takes two searches through memory that is in no
   cache, for each new tile, and four of five have been looked for just before: they come in groups of sixteen. */
#define FOUND 1024
static struct { u32 key, pos; } found[FOUND];

u32 video_fight;                        /* load.c: two are fighting: a bit for the group of each, and the highest */
u32 packed_budget = PACKED_BUDGET, packed_on, strips_off;
static u32 packed_used, packed_plan;    /* pages of the fighters that are on; a new plan is being made */
static u32 unpacked_used;               /* and of those that are not */
static unsigned long long stages_on;    /* a bit for each stage (44 with those of 2nd Impact and New Generation), for the title, for the menus, for Q's art, for the two bonus stages and for Gill */
static u8 packed_groups[sizeof(packed_size) / sizeof(packed_size[0]) + 1] = { 0xFF };   /* all that are on, and 0xFF */

#define PACKED_COMMON (1 << 20)
#define PACKED_STAGE 21                 /* the group of the first stage */

/* The title and the menus go first, so that they do not wait for the directories of the fighters, which come later (in a fight
   theirs is left out if it is not there). Then the stages: a look at their range is enough for the rest. */
void packed_changed(void) {
    u32 g, n = 0;
    for (g = 21; g < 23; g++) {
        if (stages_on >> g & 1) {
            packed_groups[n++] = PACKED_STAGE + g;
        }
    }
    for (g = 0; g < sizeof(packed_size) / sizeof(packed_size[0]) - PACKED_STAGE; g++) {
        if (stages_on >> g & 1 && g != 21 && g != 22) {
            packed_groups[n++] = PACKED_STAGE + g;
        }
    }
    for (g = 0; g < 21; g++) {      /* 20, the effects, last: it has those of the fighters too, but not at hand */
        if (packed_on >> g & 1) {
            packed_groups[n++] = g;
        }
    }
    packed_groups[n] = 0xFF;
    for (n = 0; n < FOUND; n++) {
        found[n].key = 0xFFFFFFFF;
    }
}

/* a fighter's graphics come packed if they fit beside the others' */
static void packed_choose(u32 group) {
    if (packed_plan) {
        packed_plan = 0;
        packed_on = packed_used = unpacked_used = stages_on = 0;
    }
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    if (packed_budget && !(packed_on & PACKED_COMMON)) {
        packed_on |= PACKED_COMMON;
        packed_used += packed_size[20];
    }
#endif
    if (packed_budget && !(packed_on >> group & 1) && packed_used + packed_size[group] <= packed_budget + spares - GFX_SPARE_LEAST) {
        packed_on |= 1 << group;
        packed_used += packed_size[group];
    } else if (!(packed_on >> group & 1)) {
        const u16* p;
        for (p = fighter_pages[group][0]; p[0]; p += 2) {
            unpacked_used += p[1];
        }
    }
    packed_changed();
}

/* the first page of a fighter's tiles made ready; 0 if it goes without them in this match */
u32 video_packed_first(u32 group) {
    return packed_on >> group & 1 ? fighter_packed[group][0][0] : 0;
}

static const u16* pages_of(u32 group, u32 tier) {
    return packed_on >> group & 1 ? fighter_packed[group][tier] : fighter_pages[group][tier];
}

/* what most matches use: shadows, gauges, names; and hit marks, dust and sparks, which mktiles.py makes ready */
static const u16 common_pages[] = { 1376, 1, 1394, 1, 1397, 3, 1401, 1, 1485, 1, 1421, 4, 1433, 4, 1961, 2, 0 };
static const u16 effect_pages[] = { 1399, 1, 1430, 2, 1450, 3, 1485, 2, 1959, 2, 0 };

static const u16* effects(void) {
    return packed_on & PACKED_COMMON ? fighter_packed[20][0] : effect_pages;
}

void video_fighter(u32 group) {
    const u16* p;
    for (p = common_pages; p[0]; p += 2) {
        video_preload(p[0], p[1]);
    }
    packed_choose(group);
    for (p = effects(); p[0]; p += 2) {
        video_preload(p[0], p[1]);
    }
    for (p = pages_of(group, 0); p[0]; p += 2) {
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
        for (k = 0; k < spares; k++) {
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
    return worth == WORTHS - 1 && (video_pages_ahead(common_pages, job) || video_pages_ahead(effects(), job)) || video_pages_ahead(pages_of(group, WORTHS - 1 - worth), job)
        || (worth < WORTHS - 1 && packed_on & PACKED_COMMON && video_pages_ahead(fighter_packed[20][WORTHS - 1 - worth], job));
}

/* another plan: what its pages are worth */
void video_plan(void) {
    u32 i;
    packed_plan = 1;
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
    packed_choose(group);
    video_plan_pages(effects(), WORTHS - 1);
    for (i = 0; i < WORTHS - 1; i++) {
        video_plan_pages(pages_of(group, i), WORTHS - 1 - i);
        if (i && packed_on & PACKED_COMMON) {
            video_plan_pages(fighter_packed[20][i], WORTHS - 1 - i);
        }
    }
}

/* a stage: ready in part too if there is room after the fighters. raw: its pages if it is not */
static const u16* stage_pages(u32 stage, const u16* raw) {
    return stages_on >> stage & 1 ? fighter_packed[PACKED_STAGE + stage][0] : raw;
}

void video_plan_stage(u32 stage, const u16* raw) {
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    if (!(stages_on >> stage & 1) && packed_budget && packed_used + unpacked_used + packed_size[PACKED_STAGE + stage] <= stage_budget + spares - GFX_SPARE_LEAST) {
        stages_on |= 1ULL << stage;
        packed_used += packed_size[PACKED_STAGE + stage];
        packed_changed();
    }
#endif
    video_plan_pages(stage_pages(stage, raw), WORTHS - 1);
}

s32 video_stage_ahead(u32 stage, const u16* raw, JOB* job) {
    return video_pages_ahead(stage_pages(stage, raw), job);
}

/* What a tile needs is not there: it is asked for, and until it comes the screen keeps the frame before. The game and
   its music go on meanwhile, as when there is no time to unpack. */
static u16 want[16];
static u32 wants, missing;

static s32 page_at_hand(u32 page) {
    return page_frame[page] != NONE || spare_find(page) >= 0;
}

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
    page_worth[page] = WORTHS - 1;      /* a blow that is used once is used again: it does not go first any more */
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
static u8 slot_kind[ATLASES * 256];     /* TILE_* */
enum { TILE_EMPTY, TILE_HOLES, TILE_SOLID };    /* nothing to see; some dots let what is under be seen; none does */

static u16 changed[TILES / 16];     /* times that the tiles of each block of 16 have been given other graphics */

static void shape_forget(u32 first, u32 count);
static void tile_forget(u32 tile) {
    u32 s;
    for (s = tile_slot[tile]; s != NONE; s = slot_next[s]) {
        slot_tile[s] = NONE;
    }
    tile_slot[tile] = NONE;
}

/* Unpack n bytes of 6 bit graphics: 80-FF are pairs from the dictionary, 40-7F repeat the last colour. out may be 0. */
static inline __attribute__((always_inline)) void unpack_as(RESUME* r, u32 dict, u8* out, u32 n) {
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
    /* what was left of a repetition; then code by code, of which most are a dot */
    k = run < n ? run : n;
    run -= k;
    n -= k;
    if (out) {
        while (k--) {
            *out++ = last;
        }
    }
    while (n) {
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
        if (!(c & 0x40)) {
            last = c & 0x3F;
            if (out) {
                *out++ = last;
            }
            n--;
        } else {
            run = (c & 0x3F) + 1;
            k = run < n ? run : n;
            run -= k;
            n -= k;
            if (out) {
                do {
                    *out++ = last;
                } while (--k);
            }
        }
    }
    r->src = src + (p - start);
    r->last = last;
    r->run = run;
    r->second = second;
}

/* the same made twice: one that writes, and one that only finds where a block ends */
static __attribute__((noinline)) void unpack(RESUME* r, u32 dict, u8* out, u32 n) {
    unpack_as(r, dict, out, n);
}

static __attribute__((noinline)) void skip(RESUME* r, u32 dict, u32 n) {
    unpack_as(r, dict, 0, n);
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
                skip(&r, s->dict, 4096);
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
    return page_promote() || warm_shades();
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
    for (i = first >> 4; i <= (first + count - 1) >> 4; i++) {
        changed[i]++;
    }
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

/* ---- tiles made ready in part */

static const u8* packed_at(u32 pos, const STREAM* s, u32 at) {
    const u32* block = (const u32*)(page_look(pos / GFX_PAGE) + pos % GFX_PAGE);
    if (block[0] == s->dict && block[1] >= s->count) {
        const u16* where = (const u16*)(block + 2) + (at & 15);
        if (page_frame[pos / GFX_PAGE] == NONE) {       /* in video memory: it is read once, by words */
            static u32 copy[PACKED_MOST / 4 + 1] ALIGN(32);
            u32 from = where[0], n = (where[1] - (from & ~3) + 3) >> 2, i;
            const u32* w = (const u32*)((const u8*)block + (from & ~3));
            for (i = 0; i < n; i++) {
                copy[i] = w[i];
            }
            return (const u8*)copy + (from & 3);
        }
        return (const u8*)block + where[0];
    }
    return 0;
}

/* The record of a tile of a stream, if the stream is in the directory. 0: it is not; wait: a page is on its way. */
static const u8* packed_record(const STREAM* s, u32 at, u32* wait) {
    u32 g, low, high, mid, pos, key = s->src + (at >> 4), h = (key ^ key >> 10) % FOUND;
    const u8 *on, *r;
    const u32* e;
    s32 later;
    *wait = 0;
#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
    return 0;           /* the big endian bench unpacks them all */
#endif
    if (found[h].key == key) {
        pos = found[h].pos;
        if (preparing && !page_here(pos / GFX_PAGE)) {
            *wait = 1;
            return 0;
        }
        if ((r = packed_at(pos, s, at))) {
            return r;
        }
    }
    /* in the directory of the stage, in that of each fighter that is on, two at most, and in that of the effects */
    for (on = packed_groups; (g = *on) != 0xFF; on++) {
        if (key < packed_range[g][0] || key > packed_range[g][1]) {
            continue;
        }
        for (low = 0, high = packed_directory[g][1]; high - low > 1;) {
            mid = (low + high) / 2;
            if (packed_keys[packed_directory[g][2] + mid] <= key) {
                low = mid;
            } else {
                high = mid;
            }
        }
        pos = packed_directory[g][0] + low;
        /* What comes after a match is in the plan once it is decided (the menus, a bonus stage and Sean for it), and some of
           its graphics are the effects' too: the last blows must not wait for it. */
        later = video_fight && (g < 20 ? !(video_fight >> g & 1) : g == PACKED_STAGE + 21 || g == PACKED_STAGE + 22 || g == PACKED_STAGE + 24
                || g == PACKED_STAGE + 25);
        if (later && !page_at_hand(pos)) {
            continue;
        }
        if (preparing && !page_here(pos)) {
            *wait = 1;
            return 0;
        }
        e = (const u32*)page_look(pos);
        for (low = 0, high = GFX_PAGE / 8; high - low > 1;) {
            mid = (low + high) / 2;
            if (e[mid * 2] <= key) {
                low = mid;
            } else {
                high = mid;
            }
        }
        if (e[low * 2] != key) {
            continue;
        }
        pos = e[low * 2 + 1];
        if (later && !page_at_hand(pos / GFX_PAGE)) {
            continue;
        }
        if (preparing && !page_here(pos / GFX_PAGE)) {
            *wait = 1;
            return 0;
        }
        if ((r = packed_at(pos, s, at))) {
            found[h].key = key;
            found[h].pos = pos;
            return r;
        }
    }
    return 0;
}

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
    {
        /* the dots in their places, for who looks at them (the shapes of the shadows) */
        static u8 dots[256], out[256];
        const u8* record = packed_record(s, at, &i);
        if (i) {
            return 0;
        }
        if (record) {
            packed_dots(record, dots);
            for (i = 0; i < 256; i++) {     /* x is in the odd bits of the number, y in the even */
                u32 x = (i >> 1 & 1) | (i >> 2 & 2) | (i >> 3 & 4) | (i >> 4 & 8);
                u32 y = (i & 1) | (i >> 1 & 2) | (i >> 2 & 4) | (i >> 3 & 8);
                out[y * 16 + x] = dots[i];
            }
            return out;
        }
    }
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
            if (preparing && (unready || (unready = !warming && !rushed && plat_time_up()))) {
                return 0;
            }
            if (preparing && !(page_here(from->src / GFX_PAGE) && page_here(s->dict / GFX_PAGE))) {
                return 0;
            }
            r = *from;
            skip(&r, s->dict, 4096);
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
    u8 strips, rows, epoch; /* it is for strips (fill is 256: no single tiles), rows given; times that it was emptied */
} ATLAS;
static ATLAS atlas[ATLASES];
static u8 pal_home[PALETTES];     /* atlas * 4 + quarter where a palette's next tile goes; valid if pal_has */
static u8 pal_has[PALETTES];
static u32 quarter_used[ATLASES][4];    /* last frame in which each quarter's tiles were asked for */
static u32 pal_moved[PALETTES];         /* and in which a palette was given another's quarters */

/* in use by this frame. What is only made ahead stays free to be taken, after whatever is older */
static inline void atlas_touch(u32 a) {
    u32 t = warming ? now - 4 : now;
    if (atlas[a].used < t) {
        atlas[a].used = t;
    }
}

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
    atlas[a].rows = atlas[a].strips = 0;
    atlas[a].epoch++;
}

/* the atlas least used of late, emptied, or -1. The strips of a background stay longer: a stage that moves takes turns with
   several pictures, over 300 tiles each when one comes back, while a fighter's pose is seldom seen again soon. */
#define STRIPS_STAY 120
static s32 atlas_free(void) {
    s32 a, i;
    u32 best = ~0u;
    for (a = 0, i = -1; a < ATLASES; a++) {
        u32 t = atlas[a].used + (atlas[a].strips ? STRIPS_STAY : 0);
        if (atlas[a].used + 3 <= now && t < best) {
            best = t;
            i = a;
        }
    }
    if (i < 0) {
        return -1;              /* the frames still on their way to the screen use them all */
    }
    if (atlas[i].fill) {
        video_stats.atlas_evictions++;
    }
    atlas_empty(i);
    return i;
}

/* a quarter of an atlas with room for one more tile of this palette, or -1 */
static s32 home_for(u32 pal) {
    s32 a, i, best = -1;
    if (pal_has[pal] && atlas[pal_home[pal] >> 2].fill < 256) {
        return pal_home[pal];
    }
    /* a quarter that has it already, as those that changed hands: twice in an atlas, one of them would not get its colours */
    for (a = 0; a < ATLASES; a++) {
        for (i = 0; i < 4 && atlas[a].fill < 256; i++) {
            if (atlas[a].pal[i] == pal) {
                pal_home[pal] = a * 4 + i;
                pal_has[pal] = 1;
                return a * 4 + i;
            }
        }
    }
    /* an atlas in use with a free quarter and a good part of its room left */
    for (a = 0; a < ATLASES && best < 0; a++) {
        if (atlas[a].used + (warming ? 8 : 3) > now && atlas[a].fill < 160) {
            for (i = 0; i < 4; i++) {
                if (atlas[a].pal[i] == NONE) {
                    best = a * 4 + i;
                    break;
                }
            }
        }
    }
    if (best < 0) {
        i = atlas_free();
        if (i < 0) {
            return -1;
        }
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


static u32 sub_of(u32 s, u32 pal) {
    u32 sub;
    for (sub = 0; atlas[s >> 8].pal[sub] != pal; sub++) {
    }
    return sub;
}

/* A drawing may stay while the game goes from one palette to another for it: the rays behind the K.O., 345 tiles, take
   another every 11 frames. The dots are the same, so the quarter that has them is given to the new palette, tiles and all.
   Not if the old one has been used in this frame, nor if the new one has a place already: both are shown then, as in the
   trails of a super art, and would take it from each other in every frame. */
static u32 slot_move(u32 tile, u32 pal) {
    u32 s, a, i, was, sub;
    if (warming || (pal_has[pal] && pal_moved[pal] != now)) {
        return NONE;
    }
    for (s = tile_slot[tile]; s != NONE; s = slot_next[s]) {
        a = s >> 8;
        was = slot_pal[s];
        sub = sub_of(s, was);
        if ((was ^ pal) & 0x200 || quarter_used[a][sub] == now) {
            continue;
        }
        for (i = 0; i < 4 && atlas[a].pal[i] != pal; i++) {
        }
        if (i < 4) {
            continue;
        }
        for (i = a * 256; i < a * 256 + atlas[a].fill; i++) {
            if (slot_pal[i] == was) {
                slot_pal[i] = pal;
            }
        }
        if (pal_has[was] && pal_home[was] == a * 4 + sub) {
            pal_has[was] = 0;
        }
        /* its next tiles go where there is room */
        if (!pal_has[pal] || atlas[pal_home[pal] >> 2].fill == 256) {
            pal_home[pal] = a * 4 + sub;
            pal_has[pal] = 1;
        }
        pal_moved[pal] = now;
        atlas[a].pal[sub] = pal;
        atlas[a].checked[sub] = 0;
        return s;
    }
    return NONE;
}

/* the slot of a tile in a palette if it is there, or -1 */
static s32 slot_there(u32 tile, u32 pal) {
    u32 s;
    for (s = tile_slot[tile]; s != NONE && slot_pal[s] != pal; s = slot_next[s]) {
    }
    return s == NONE ? -1 : (s32)s;
}

/* The tile is there in the shade and is wanted in the light, or the other way round: its quarter goes over, unless this picture
   shows some of it as it is (shown: a bit for each quarter of each atlas). */
static void slot_turn(u32 tile, u32 pal, const u8* shown) {
    u32 was = pal ^ 0x200, s, a, i, sub;
    for (s = tile_slot[tile]; s != NONE; s = slot_next[s]) {
        a = s >> 8;
        if (slot_pal[s] != was || shown[a] >> (sub = sub_of(s, was)) & 1) {
            continue;
        }
        for (i = 0; i < 4 && atlas[a].pal[i] != pal; i++) {
        }
        if (i < 4) {
            continue;
        }
        for (i = a * 256; i < a * 256 + atlas[a].fill; i++) {
            if (slot_pal[i] == was) {
                slot_pal[i] = pal;
            }
        }
        if (pal_has[was] && pal_home[was] == a * 4 + sub) {
            pal_has[was] = 0;
        }
        if (!pal_has[pal] || atlas[pal_home[pal] >> 2].fill == 256) {
            pal_home[pal] = a * 4 + sub;
            pal_has[pal] = 1;
        }
        atlas[a].pal[sub] = pal;
        atlas[a].checked[sub] = 0;
        return;
    }
}

/* the clock is slow to read: once in eight tiles */
static s32 time_up(void) {
    return !(video_stats.tiles & 7) && plat_time_up();
}

static u32 kind_of(const u8* p) {
    u32 i, dots = 0;
    for (i = 0; i < 256; i++) {
        dots += p[i] != 0;          /* colour 0 is the hole, whatever the palette */
    }
    return dots == 0 ? TILE_EMPTY : dots == 256 ? TILE_SOLID : TILE_HOLES;
}

/* the slot of a tile in a palette, unpacking it if needed; -1: nothing to draw */
static s32 slot_get(u32 tile, u32 pal) {
    u32 s;
    s32 q;
    const u8* p;
    const u8* record;
    tile &= TILES - 1;
    for (s = tile_slot[tile]; s != NONE; s = slot_next[s]) {
        if (slot_pal[s] == pal) {
            break;
        }
    }
    if (s == NONE) {
        s = slot_move(tile, pal);
    }
    if (s == NONE) {
        if (warming == 2) {
            return -1;
        }
        if (preparing && (unready || (unready = !warming && !rushed && time_up()))) {
            return -1;
        }
        record = 0;
        p = 0;
        if (tile_stream[tile] != NONE) {
            u32 wait;
            record = packed_record(&stream[tile_stream[tile]], tile - stream[tile_stream[tile]].first, &wait);
            if (wait) {
                return -1;
            }
        }
        if (!record && !(p = tile_pixels(tile))) {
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
        if (record) {
            vb_tile_packed(s >> 8, s & 255, record, q & 3);
            slot_kind[s] = PACKED_KIND(record);
        } else {
            vb_tile(s >> 8, s & 255, p, q & 3);
            slot_kind[s] = kind_of(p);
        }
        video_stats.tiles++;
    }
    atlas_touch(s >> 8);
    q = sub_of(s, pal);
    if (!warming) {
        quarter_used[s >> 8][q] = now;
    }
    if (!preparing) {
        colours_check(s >> 8, q);
    }
    return s;
}

static u32 palette_of(u32 attr, u32 is64) {
    return is64 ? attr & 0x1FF : (attr & 0x1FF) << 2 & 0x7FF;
}

static s32 view_w, view_h;

/* ---- what the preparing pass finds, to be drawn as it is: going through the sprite list again took the console as long
 * as the drawing itself */

enum { Q_PART = 4, Q_SOLID = 8, Q_STRIP = 16, Q_LATER = 32, Q_VOID = 64, Q_DIM = 128 };     /* over the two FLIP bits of flags */
/* Q_LATER: in the frame before it was in the shade as a whole, so its own colours are not looked for until it is known that
   it is not: slot is its (first) tile in under[], and sub the first column of a strip. Q_DIM, with it: a strip in the shade that
   is not ready in those colours, see later_end(). Q_VOID: nothing to draw after all */
/* of a strip: slot is atlas * 256 + row * 16 + first column, w the columns and sub a bit for each palette of the atlas */
typedef struct {
    u16 slot, order;
    s16 x, y;
    u16 rect;                                       /* of a part: what is shown of the quad; of a strip: its seed */
    u8 w, h, top, lines, flags, sub;
} QUAD;                                             /* 16 bytes: main RAM is nearly full */
#define QUADS 3072                                  /* the fullest picture seen had 2292, without the text */
#define RECTS 1536                 /* 919 seen */
static QUAD quads[QUADS] __attribute__((aligned(4)));
static struct { s16 l, t, r, b; } rects[RECTS];
static u32 quads_n, rects_n, quads_full;
#define STRIPS 512
static u32 strip_seed[STRIPS], strips_n;            /* where in the maps the strips of this frame are */

/* gives the number of the quad, or one of these */
enum { QUAD_NONE = 0xFFFF, QUAD_EMPTY = 0xFFFE };
static u32 note(s32 s, u32 pal, u32 order, u32 top, u32 lines, s32 x, s32 y, s32 w, s32 h, u32 flags, s32 l, s32 t, s32 r, s32 b) {
    QUAD* q;
    if (slot_kind[s] == TILE_EMPTY) {
        video_stats.hidden++;
        return QUAD_EMPTY;
    }
    if (quads_n == QUADS || rects_n == RECTS) {
        quads_full = 1;
        return QUAD_NONE;
    }
    q = &quads[quads_n++];
    q->slot = s; q->order = order; q->sub = sub_of(s, pal); q->flags = flags | (slot_kind[s] == TILE_SOLID ? Q_SOLID : 0);
    q->top = top; q->lines = lines; q->w = w; q->h = h; q->x = x; q->y = y;
    if (flags & Q_PART) {
        q->rect = rects_n;
        rects[rects_n].l = l; rects[rects_n].t = t; rects[rects_n].r = r; rects[rects_n++].b = b;
    }
    return quads_n - 1;
}

static void strip_colours(u32 a, u32 subs) {
    u32 sub;
    for (sub = 0; subs; sub++, subs >>= 1) {
        if (subs & 1) {
            colours_check(a, sub);
        }
    }
}

static void quad_draw(const QUAD* q) {
    if (q->flags & Q_STRIP) {
        strip_colours(q->slot >> 8, q->sub);
        vb_strip(q->slot >> 8, q->slot >> 4 & 15, q->slot & 15, q->w, q->top, q->lines, q->x, q->y, q->flags & 3, q->order);
        video_stats.quads++;
        return;
    }
    colours_check(q->slot >> 8, q->sub);
    if (q->flags & Q_PART) {
        vb_part(q->slot >> 8, q->slot & 255, q->top, q->lines, q->x, q->y, q->w, q->h, q->flags & 3, q->order, rects[q->rect].l, rects[q->rect].t, rects[q->rect].r,
                rects[q->rect].b);
    } else {
        vb_quad(q->slot >> 8, q->slot & 255, q->top, q->lines, q->x, q->y, q->w, q->h, q->flags & 3, q->order);
    }
    video_stats.quads++;
}

/* first the solid tiles, for the list where the PowerVR shades only what is seen; then those with holes. The parts of a
 * shadow go with the latter: they have the depth of the tile they are on, and are to win over it. */
static void quads_draw(void) {
    u32 i, holes = 0, solid = 0;
    for (i = 0; i < quads_n; i++) {
        if (quads[i].flags & Q_VOID) {
            continue;
        }
        if ((quads[i].flags & (Q_SOLID | Q_PART)) == Q_SOLID) {
            if (!solid++) {
                vb_layer(0);
            }
            quad_draw(&quads[i]);
        } else {
            holes++;
        }
    }
    vb_layer(1);
    for (i = 0; holes; i++) {
        if ((quads[i].flags & (Q_SOLID | Q_PART)) != Q_SOLID && !(quads[i].flags & Q_VOID)) {
            quad_draw(&quads[i]);
            holes--;
        }
    }
}

/* ---- shadows
 *
 * A shadow does not mix colours: what is under it takes them from the palettes that are 0x8000 colours further on, where
 * each stage has its colours as they look in the shade. So what is under it is drawn again with those, only where the
 * shadow is: each quad below is cut into the rectangles of it that are in the shade.
 * One that is in the shade as a whole is not drawn twice: its quad takes the other palettes. The flash of a super art darkens
 * the whole screen, and was two thousand quads more. */

typedef struct {
    s16 x, y;
    u16 tile, pal, order;
    u8 w, h, top, lines, flip, layer;
} UNDER;
#define UNDERS 4096         /* 3460 seen; a tile beyond them would not be shaded */
static UNDER under_of[2][UNDERS] __attribute__((aligned(4))), *under = under_of[0];         /* of this frame and of the one before */
static u16 under_quad[UNDERS];           /* the quad that shows it, found by the preparing pass */
static u32 dark_of[2][UNDERS / 32], *dark = dark_of[0], *dark_had = dark_of[1];      /* a bit for each: in the shade as a whole */
static u32 unders, orders, laters;
static u32 warm_at;
static s32 in_layer;

#define SHADE_LINES 224             /* the whole picture, but when it is zoomed out */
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
#define PARTS 3072          /* more than 2560 seen */
typedef struct { u16 under, batch; s16 l, t, r, b; } PART;        /* l: WHOLE and r: so many tiles, a strip if more than one */
static PART part_of[2][PARTS], *part = part_of[0];
static u32 parts, batch;

#define WHOLE 0x7FFF        /* in l: all that is seen of it */

static void later_find(QUAD* q);

static void part_draw(const UNDER* q, s32 l, s32 t, s32 r, s32 b) {
    s32 s;
    if (preparing) {
        u32 k = under_quad[q - under];
        if (k < quads_n && quads[k].flags & Q_LATER) {
            later_find(&quads[k]);          /* before the part, which is to win over it */
        }
        if (parts < PARTS) {
            part[parts].under = q - under; part[parts].batch = batch;
            part[parts].l = l; part[parts].t = t; part[parts].r = r; part[parts++].b = b;
        } else {
            parts_good = 0;
        }
    }
    s = slot_get(q->tile, q->pal | 0x200);
    if (s >= 0 && preparing) {
        note(s, q->pal | 0x200, q->order, q->top, q->lines, q->x, q->y, q->w, q->h, q->flip | Q_PART, l, t, r, b);
    } else if (s >= 0) {
        vb_part(s >> 8, s & 255, q->top, q->lines, q->x, q->y, q->w, q->h, q->flip, q->order, l, t, r, b);
        video_stats.quads++;
    }
}

typedef struct {
    u32 sum, made, seed;        /* of what the run was made of, without its colours; the frame in which it was; where its map is */
    u32 quarters;               /* the quarter of each tile's colours, two bits each */
    u16 row;                    /* atlas * 16 + row */
    u8 epoch, subs, what, hot;
} SEGMENT;
enum { SEG_NONE, SEG_HOLES, SEG_SOLID, SEG_EMPTY, SEG_NOT };
static const SEGMENT* strip_get(const u16* m, u32 seed);
#define SEED_SHADE 0x1000000

/* the tiles of one strip that are in the shade as a whole, until all of them are: they come one after the other */
static u32 whole_first, whole_n, whole_quad = QUAD_NONE;

static void quad_slot(QUAD* q, s32 s, u32 pal) {
    if (s < 0 || slot_kind[s] == TILE_EMPTY) {
        q->flags = Q_VOID;
        return;
    }
    q->slot = s;
    q->sub = sub_of(s, pal);
    q->flags = (q->flags & ~(Q_LATER | Q_DIM | Q_SOLID)) | (slot_kind[s] == TILE_SOLID ? Q_SOLID : 0);
}

static void quad_segment(QUAD* q, const SEGMENT* g) {
    u32 col = q->flags & Q_LATER ? q->sub : q->slot & 15;
    if (g->what == SEG_EMPTY) {
        q->flags = Q_VOID;
        return;
    }
    q->slot = (g->row >> 4) << 8 | (g->row & 15) << 4 | col;
    q->sub = g->subs;
    q->flags = (q->flags & ~(Q_LATER | Q_DIM | Q_SOLID)) | (g->what == SEG_SOLID ? Q_SOLID : 0);
}

static const SEGMENT* seed_get(u32 seed) {
    return strip_get((const u16*)(hw_sprite_ram + ((seed & (SEED_SHADE - 1)) >> 1)), seed);
}

static s32 strip_there(u32 seed);

/* a strip in the shade as a whole, whose first tile is no: at once if it is ready, else once all the picture is known */
static void strip_dim(QUAD* q, u32 no) {
    if (strip_there(strip_seed[q->rect] | SEED_SHADE) >= 0) {
        const SEGMENT* g = seed_get(strip_seed[q->rect] | SEED_SHADE);
        if (g) {
            laters -= (q->flags & Q_LATER) != 0;
            quad_segment(q, g);
            return;
        }
    }
    if (!(q->flags & Q_LATER)) {
        q->sub = q->slot & 15;
        laters++;
    }
    q->slot = no;
    q->flags |= Q_LATER | Q_DIM;
}

/* it is not in the shade as a whole: its own colours. Or it is, and was not ready */
static void later_find(QUAD* q) {
    u32 first = q->slot, n = q->w, i, dim = q->flags & Q_DIM ? 0x200 : 0;
    const SEGMENT* g;
    laters--;
    if (!(q->flags & Q_STRIP)) {
        quad_slot(q, slot_get(under[first].tile, under[first].pal | dim), under[first].pal | dim);
        return;
    }
    if (q->rect != QUAD_NONE && (g = seed_get(strip_seed[q->rect] | (dim ? SEED_SHADE : 0)))) {
        quad_segment(q, g);
        return;
    }
    q->flags = Q_VOID;
    for (i = first; i < first + n && i < unders; i++) {
        const UNDER* u = &under[i];
        s32 s = slot_get(u->tile, u->pal | dim);
        under_quad[i] = s < 0 ? QUAD_NONE : note(s, u->pal | dim, u->order, u->top, u->lines, u->x, u->y, u->w, u->h, u->flip, 0, 0, 0, 0);
    }
}

static void whole_part(const UNDER* q) {
    s32 r = q->x + q->w, b = q->y + q->h;
    u32 k = parts;
    part_draw(q, q->x > 0 ? q->x : 0, q->y > 0 ? q->y : 0, r < view_w ? r : view_w, b < view_h ? b : view_h);
    parts = k;              /* it is noted down as a whole */
}

static void whole_end(void) {
    u32 i;
    for (i = 0; i < whole_n; i++) {
        whole_part(&under[whole_first + i]);
    }
    whole_n = 0;
    whole_quad = QUAD_NONE;
}

static void whole_draw(u32 no) {
    const UNDER* u = &under[no];
    u32 k = under_quad[no];
    QUAD* q = k < QUAD_EMPTY ? &quads[k] : 0;
    s32 s;
    if (parts < PARTS) {
        part[parts].under = no; part[parts].batch = batch;
        part[parts].r = 1;
        part[parts++].l = WHOLE;
    } else {
        parts_good = 0;
    }
    if (whole_n && (k != whole_quad || no != whole_first + whole_n)) {
        whole_end();
    }
    if (k == QUAD_EMPTY) {
        return;
    }
    dark[no >> 5] |= 1u << (no & 31);
    if (k == QUAD_NONE) {
        whole_part(u);
    } else if (!(q->flags & Q_STRIP)) {
        if (q->flags & Q_VOID) {
            return;
        }
        if (slot_there(u->tile, u->pal | 0x200) >= 0) {
            s = slot_get(u->tile, u->pal | 0x200);
            laters -= (q->flags & Q_LATER) != 0;
            quad_slot(q, s, u->pal | 0x200);
        } else {                    /* once all the picture is known, as a strip */
            laters += !(q->flags & Q_LATER);
            q->slot = no;
            q->flags |= Q_LATER | Q_DIM;
        }
    } else {
        if (whole_n == 0) {
            whole_first = no;
            whole_quad = k;
        }
        if (++whole_n == q->w) {
            if (q->rect != QUAD_NONE) {
                strip_dim(q, whole_first);
                whole_n = 0;
                whole_quad = QUAD_NONE;
            } else {
                whole_end();
            }
        }
    }
}

/* the n tiles from no on are a strip and all in the shade: it takes the other palettes, or goes tile by tile in the shade. It is
   never drawn under them in its own: the console let some lines of it through, as light bricks in the dark */
static void strip_draw(u32 no, u32 n) {
    QUAD* q = &quads[under_quad[no]];
    u32 i;
    if (parts < PARTS) {
        part[parts].under = no; part[parts].batch = batch;
        part[parts].r = n;
        part[parts++].l = WHOLE;
    } else {
        parts_good = 0;
    }
    for (i = no; i < no + n; i++) {
        dark[i >> 5] |= 1u << (i & 31);
    }
    if (q->rect != QUAD_NONE) {
        strip_dim(q, no);
        return;
    }
    laters -= (q->flags & Q_LATER) != 0;
    q->flags = Q_VOID;
    for (i = no; i < no + n; i++) {
        const UNDER* u = &under[i];
        s32 s = slot_get(u->tile, u->pal | 0x200);
        under_quad[i] = s < 0 ? QUAD_NONE : note(s, u->pal | 0x200, u->order, u->top, u->lines, u->x, u->y, u->w, u->h, u->flip, 0, 0, 0, 0);
    }
}

/* how many tiles the strip that starts at no has, if it can be shaded as one; else 0 */
static u32 strip_from(u32 no) {
    u32 k = under_quad[no], n, i;
    if (k >= quads_n || !(quads[k].flags & Q_STRIP)) {
        return 0;
    }
    n = quads[k].w;
    if (n < 2 || no + n > unders || under_quad[no + n - 1] != k || (no && under_quad[no - 1] == k)) {
        return 0;
    }
    for (i = no; i < no + n; i++) {
        if (under[i].pal & 0x200) {
            return 0;
        }
    }
    return n;
}

/* are all the dots of the screen from l to r and from t to b in the shade, whose first line is y0 */
static s32 all_shade(s32 l, s32 t, s32 r, s32 b, s32 y0) {
    s32 x, y;
    for (y = t; y < b; y++) {
        for (x = l; x < r; x = (x | 31) + 1) {
            u32 want = ~0u << (x & 31) & (r - (x & ~31) < 32 ? (1u << (r & 31)) - 1 : ~0u);
            if ((shade[y - y0][x >> 5] & want) != want) {
                return 0;
            }
        }
    }
    return 1;
}

/* A quad under the shade in the lines from y0 to y1 of the screen: each block of dots in the shade, as wide and then as
   high as it goes. Most are whole tiles. */
static void shade_quad(const UNDER* q, s32 y0, s32 y1) {
    s32 t = q->y > y0 ? q->y : y0, b = q->y + q->h < y1 ? q->y + q->h : y1, l = q->x > 0 ? q->x : 0, r = q->x + q->w < view_w ? q->x + q->w : view_w;
    s32 x, y, asked = 0;
    u32 line[SHADE_LINES], any, every;
    if (l >= r) {
        return;
    }
    if (preparing && q->y >= y0 - (y0 == 0 ? 0x4000 : 0) && (q->y + q->h <= y1 || y1 == view_h)) {
        /* most often a whole tile, or nothing of it */
        if (all_shade(l, t, r, b, y0)) {
            whole_draw(q - under);
            return;
        }
    }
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
    dark_had = dark_of[!k];
    dark = dark_of[k];
    for (k = 0; k < UNDERS / 32; k++) {
        dark[k] = 0;
    }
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
        part[parts].batch = batch;
        if (p->l == WHOLE) {
            if (p->r > 1) {                 /* which notes it down */
                if (whole_n) {
                    whole_end();
                }
                strip_draw(p->under, p->r);
            } else {
                whole_draw(p->under);
            }
            continue;
        }
        parts++;
        {
            static s32 s;
            const UNDER* q;
            if (p->under != was) {
                was = p->under;
                s = slot_get(under[was].tile, under[was].pal | 0x200);
            }
            q = &under[was];
            if (s >= 0) {
                note(s, q->pal | 0x200, q->order, q->top, q->lines, q->x, q->y, q->w, q->h, q->flip | Q_PART, p->l, p->t, p->r, p->b);
            }
        }
    }
    if (whole_n) {
        whole_end();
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
                u32 n = preparing && (q->y >= from || from == 0) && (q->y + q->h <= from + lines || from + lines == view_h) ? strip_from(i) : 0;
                if (n) {
                    s32 r = q->x + (s32)n * 16;
                    if (all_shade(q->x > 0 ? q->x : 0, q->y > 0 ? q->y : 0, r < view_w ? r : view_w, q->y + q->h < view_h ? q->y + q->h : view_h, from)) {
                        if (whole_n) {
                            whole_end();
                        }
                        strip_draw(i, n);
                        i += n - 1;
                        continue;
                    }
                }
                shade_quad(q, from, from + lines);
            }
        }
        if (whole_n) {
            whole_end();
        }
    }
    if (preparing && batch <= BATCHES) {
        cuts->batch[batch - 1].parts = parts - cuts->batch[batch - 1].part;
    }
    shade_count = 0;
}

static inline void under_add(u32 tile, u32 pal, u32 order, u32 top, u32 lines, s32 x, s32 y, s32 w, s32 h, u32 flip, u32 quad);

static u32 later_note(u32 order, u32 top, u32 lines, s32 x, s32 y, s32 w, s32 h, u32 flags) {
    QUAD* q = &quads[quads_n++];
    q->slot = unders; q->order = order; q->flags = flags | Q_LATER; q->rect = QUAD_NONE;
    q->top = top; q->lines = lines; q->w = w; q->h = h; q->x = x; q->y = y;
    laters++;
    return quads_n - 1;
}

static void strips_turn(const u8* turn);

/* Those that no shade covered this time, and those in the shade that are not ready in it. The flash of a super art darkens the
   background from one frame to the next and later gives it back: the same dots in other colours, over 300 tiles. So an atlas
   of strips that this picture shows nothing of as it is goes over to the other colours, whole. */
static void later_end(void) {
    static u8 shown[ATLASES], turn[ATLASES];
    u32 i, any = 0;
    s32 a;
    if (!laters) {
        return;
    }
    for (i = 0; i < ATLASES; i++) {
        shown[i] = turn[i] = 0;
    }
#define PAL_OF(q) (under[(q)->slot].pal | ((q)->flags & Q_DIM ? 0x200 : 0))
#define SEED_OF(q) (strip_seed[(q)->rect] | ((q)->flags & Q_DIM ? SEED_SHADE : 0))
    for (i = 0; i < quads_n; i++) {
        const QUAD* q = &quads[i];
        if (q->flags & Q_VOID) {
            continue;
        }
        if (!(q->flags & Q_STRIP)) {
            if (!(q->flags & Q_LATER)) {
                shown[q->slot >> 8] |= 1 << q->sub;
            } else if ((a = slot_there(under[q->slot].tile, PAL_OF(q))) >= 0) {
                shown[a >> 8] |= 1 << sub_of(a, PAL_OF(q));
            }
        } else if (!(q->flags & Q_LATER)) {
            shown[q->slot >> 8] = 1;
        } else if (q->rect != QUAD_NONE && (a = strip_there(SEED_OF(q))) >= 0) {
            shown[a] = 1;
        }
    }
    for (i = 0; i < quads_n; i++) {
        const QUAD* q = &quads[i];
        if ((q->flags & (Q_STRIP | Q_LATER)) == (Q_STRIP | Q_LATER) && q->rect != QUAD_NONE && strip_there(SEED_OF(q)) < 0
            && (a = strip_there(SEED_OF(q) ^ SEED_SHADE)) >= 0 && !shown[a]) {
            turn[a] = any = 1;
        }
    }
    if (any) {
        strips_turn(turn);
    }
    for (i = 0; i < quads_n; i++) {
        const QUAD* q = &quads[i];
        if ((q->flags & (Q_STRIP | Q_LATER)) == Q_LATER && slot_there(under[q->slot].tile, PAL_OF(q)) < 0) {
            slot_turn(under[q->slot].tile, PAL_OF(q), shown);
            if ((a = slot_there(under[q->slot].tile, PAL_OF(q))) >= 0) {
                shown[a >> 8] |= 1 << sub_of(a, PAL_OF(q));
            }
        }
    }
    for (i = 0; laters && i < quads_n; i++) {
        if (quads[i].flags & Q_LATER) {
            later_find(&quads[i]);
        }
    }
}

/* a tile at a place, or a part of its lines */
static void place(u32 tile, u32 pal, u32 top, u32 lines, s32 x, s32 y, s32 w, s32 h, u32 flip, s32 alpha) {
    s32 s;
    u32 quad = QUAD_NONE;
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
    if (preparing && unders < UNDERS && quads_n < QUADS && dark_had[unders >> 5] >> (unders & 31) & 1) {
        quad = later_note(++orders, top, lines, x, y, w, h, flip);
        under_add(tile, pal, orders, top, lines, x, y, w, h, flip, quad);
        return;
    }
    s = slot_get(tile, pal);
    orders++;
    if (s >= 0 && preparing) {
        quad = note(s, pal, orders, top, lines, x, y, w, h, flip, 0, 0, 0, 0);
    } else if (s >= 0) {
        vb_quad(s >> 8, s & 255, top, lines, x, y, w, h, flip, orders);
        video_stats.quads++;
    }
    under_add(tile, pal, orders, top, lines, x, y, w, h, flip, quad);
}

/* The flash of a super art darkens the whole background from one frame to the next, more than 300 tiles: the background's
   tiles are unpacked in the shade too in the time that the frames before leave, and while it lasts their own colours are
   kept, for when it ends. One tile at most; 0: nothing to do. */
static s32 warm_shades(void) {
    s32 i, s, made = 0, how;
    if (unready || missing || warm_at == unders) {
        return 0;               /* the picture itself comes first */
    }
    /* only while some atlases have had no use for a while: the fighters' own tiles are worth more */
    for (i = s = 0; i < ATLASES; i++) {
        s += atlas[i].used + 45 < now || atlas[i].fill == 0;
    }
    how = s < 2 ? 2 : 1;            /* else what is there is kept, no more */
    for (i = 0; i < 64 && !made && warm_at < unders; i++, warm_at++) {
        const UNDER* q = &under[warm_at];
        u32 had = video_stats.tiles, k, lit = dark[warm_at >> 5] >> (warm_at & 31) & 1;
        if (!q->layer || q->pal & 0x200) {
            continue;
        }
        warming = how;
        preparing = 1;
        s = missing;
        k = under_quad[warm_at];
        if (k < quads_n && quads[k].flags & Q_STRIP && quads[k].rect != QUAD_NONE) {
            /* strips change colours when the time comes (later_end): a second copy only took the atlases of the stage's other pictures */
            for (; warm_at + 1 < unders && under_quad[warm_at + 1] == k; warm_at++) {
            }
        } else if (k != QUAD_EMPTY) {
            slot_get(q->tile, lit ? q->pal : q->pal | 0x200);
        }
        missing = s;
        warming = preparing = 0;
        made = video_stats.tiles != had;
    }
    return warm_at < unders;
}

/* ---- the sprite list */

#define VREG(o) (*(u16*)(hw_video_reg + (o)))

/* ---- strips
 *
 * A layer that scrolls line by line, as the floor of a stage, comes in bands of one to three lines, and tile by tile they
 * were well over a thousand quads. So a run of 16 tiles of a row of the map is put side by side in a row of an atlas, and
 * a band of it is one quad. */

#define SHADED 512              /* more, for those in the shade */
#define SEGMENTS 1024           /* runs of 16 tiles, found by where they are in their map: a background may take turns with two */
static SEGMENT segment[SEGMENTS + SHADED];
static u16 seg_like[2][256];    /* in the light and in the shade, by the sum of its dots, the strip that was made last: 1 more than its number */
static u32 seg_checked[SEGMENTS + SHADED], tries;        /* tries: one more in each video_draw */

/* a place in a strips' atlas for 16 tiles of these palettes: the row, or -1; bit: which of its palettes each one is. An
 * atlas has four, and a layer may use many: the runs go to whichever atlas has theirs, and these are only so many, so
 * that the single tiles are not left without. */
#define STRIP_ATLASES 20
#define SHADE_SPARE 8           /* atlases left for the rest */
#define SHADE_ATLASES 16        /* and those in the shade, while there is room to spare */

static s32 strip_row(const u16* pals, u32 pals_n, u8* bit) {
    u32 i, k, more, least = 5, have = 0, dark = pals[0] & 0x200, spare = 0;
    s32 a, best = -1, old = -1;
    for (a = 0; a < ATLASES; a++) {
        /* those free even when all that is ready in the shade gets shown */
        spare += atlas[a].used + 3 <= now && !(atlas[a].used + 8 > now && atlas[a].pal[0] != NONE && atlas[a].pal[0] & 0x200);
        if (!atlas[a].strips || (atlas[a].pal[0] & 0x200) != dark) {
            continue;
        }
        have++;
        if (old < 0 || atlas[a].used < atlas[old].used) {
            old = a;
        }
        if (atlas[a].rows == 16) {
            continue;
        }
        for (i = more = 0; i < pals_n; i++) {
            for (k = 0; k < 4 && atlas[a].pal[k] != pals[i]; k++) {
            }
            more += k == 4;
        }
        for (k = i = 0; k < 4; k++) {
            i += atlas[a].pal[k] == NONE;
        }
        if (more <= i && more < least) {
            least = more;
            best = a;
        }
    }
    if (best < 0) {
        if (dark ? have < SHADE_ATLASES && spare > SHADE_SPARE : have < STRIP_ATLASES) {
            best = atlas_free();
        } else if (old >= 0 && atlas[old].used + 60 <= now) {      /* not one of a background that takes turns: tile by tile */
            atlas_empty(old);
            best = old;
        }
        if (best < 0) {
            return -1;
        }
        atlas[best].fill = 256;
        atlas[best].strips = 1;
    }
    atlas_touch(best);
    for (i = 0; i < pals_n; i++) {
        for (k = 0; k < 4 && atlas[best].pal[k] != pals[i] && atlas[best].pal[k] != NONE; k++) {
        }
        if (atlas[best].pal[k] != pals[i]) {
            atlas[best].pal[k] = pals[i];
            atlas[best].checked[k] = 0;
        }
        bit[i] = k;
    }
    return best * 16 + atlas[best].rows;
}

/* A strip with the same dots as before: 1 if the colours are the same too, or if its quarters could be given to the new ones,
   as in slot_move(): the stage takes other palettes again and again when it comes back from a K.O. */
static s32 strip_recolour(const SEGMENT* g, const u16* m, u32 shade) {
    u32 a = g->row >> 4, i, k, pal;
    u16 to[4] = { NONE, NONE, NONE, NONE };
    for (i = 0; i < 16; i++) {
        k = g->quarters >> (2 * i) & 3;
        pal = palette_of(m[i * 2 + 1], m[i * 2 + 1] & 0x200) | shade;
        if (to[k] != NONE && to[k] != pal) {
            return 0;
        }
        to[k] = pal;
    }
    for (k = 0; k < 4; k++) {
        if (to[k] != NONE && to[k] != atlas[a].pal[k] && (warming || quarter_used[a][k] == now || (to[k] ^ atlas[a].pal[k]) & 0x200)) {
            return 0;
        }
    }
    for (k = 0; k < 4; k++) {
        if (to[k] != NONE && to[k] != atlas[a].pal[k]) {
            atlas[a].pal[k] = to[k];
            atlas[a].checked[k] = 0;
        }
    }
    return 1;
}

static void strip_touch(const SEGMENT* g) {
    u32 a = g->row >> 4, k;
    atlas_touch(a);
    for (k = 0; k < 4 && !warming; k++) {
        if (g->subs >> k & 1) {
            quarter_used[a][k] = now;
        }
    }
}

static u32 strip_no(u32 seed) {
    u32 run = (seed & (SEED_SHADE - 1)) >> 7, no = run ^ (run >> 6) * 21;
    return seed & SEED_SHADE ? SEGMENTS + (no & (SHADED - 1)) : no & (SEGMENTS - 1);
}

/* the atlas with the strip, if one was made and is there yet, or -1 */
static s32 strip_there(u32 seed) {
    const SEGMENT* g = &segment[strip_no(seed)];
    return g->seed == seed && g->what != SEG_NONE && g->what != SEG_NOT && atlas[g->row >> 4].epoch == g->epoch ? g->row >> 4 : -1;
}

/* the strips of these atlases go from their own colours to those in the shade, or back */
static void strips_turn(const u8* turn) {
    static u8 moved[(SEGMENTS + SHADED) / 8];
    u32 i, k;
    for (i = 0; i < sizeof(moved); i++) {
        moved[i] = 0;
    }
    for (i = 0; i < SEGMENTS + SHADED; i++) {
        SEGMENT* g = &segment[i];
        if (g->what == SEG_NONE || g->what == SEG_NOT || !turn[g->row >> 4] || atlas[g->row >> 4].epoch != g->epoch || moved[i / 8] >> (i & 7) & 1) {
            continue;
        }
        k = strip_no(g->seed ^ SEED_SHADE);
        segment[k] = *g;
        segment[k].seed ^= SEED_SHADE;
        seg_checked[k] = seg_checked[i];
        moved[k / 8] |= 1 << (k & 7);
        g->what = SEG_NONE;
    }
    for (i = 0; i < ATLASES; i++) {
        for (k = 0; k < 4 && turn[i]; k++) {
            if (atlas[i].pal[k] != NONE) {
                atlas[i].pal[k] ^= 0x200;
                atlas[i].checked[k] = 0;
            }
        }
    }
}

/* the run of 16 tiles at m as a strip, made if it is not there; 0: it has to be drawn tile by tile */
static const SEGMENT* strip_get(const u16* m, u32 seed) {
    u32 shade = seed & SEED_SHADE ? 0x200 : 0, no = strip_no(seed);
    SEGMENT* g;
    u32 i, k, sum = seed & 1, whole = seed, flips, pals_n = 0, dots = 0, any = 0;
    u16 pals[4];
    u8 of[16], bit[4];
    s32 row;
    g = &segment[no];
    if (seg_checked[no] != tries || g->seed != seed) {     /* once in a frame: a band has the same as the one before */
        for (i = 0; i < 16; i++) {
            const u16* c = m + i * 2;
            u32 v = (u32)c[1] << 16 | c[0], times = changed[(c[0] >> 1 & (TILES - 1)) >> 4];
            sum = (sum ^ (v & 0xFC00FFFF)) * 16777619u + times;       /* a product carries only upwards: the tile is below */
            whole = (whole ^ v) * 16777619u + times;
        }
        if (g->what == SEG_NOT ? g->sum == whole : g->what != SEG_NONE && g->sum == sum && atlas[g->row >> 4].epoch == g->epoch && strip_recolour(g, m, shade)) {
            seg_checked[no] = tries;
            g->seed = seed;
        } else if (!warming && (k = seg_like[shade != 0][(sum ^ sum >> 8 ^ sum >> 16) & 255]) != 0) {
            /* or the same is in another part of the maps: so come the rays of the K.O. with each of their palettes */
            const SEGMENT* o = &segment[k - 1];
            if (o != g && o->sum == sum && o->what != SEG_NONE && o->what != SEG_NOT && atlas[o->row >> 4].epoch == o->epoch
                && strip_recolour(o, m, shade)) {
                *g = *o;
                seg_checked[no] = tries;
                g->seed = seed;
            }
        }
    }
    if (seg_checked[no] == tries && g->seed == seed) {
        if (g->what == SEG_NOT) {
            return 0;
        }
        strip_touch(g);
        return g;
    }
    if (warming == 2) {
        return 0;
    }
    /* one that changes all the time, as graphics that move, is better tile by tile: each is kept for when it comes back */
    if (g->made && now - g->made < 8) {
        if (g->hot >= 2) {
            return 0;
        }
    } else if (!g->made || now - g->made > 120) {
        g->hot = 0;
    }
    if (preparing && (unready || (unready = !warming && !rushed && time_up()))) {
        return 0;
    }
    flips = m[1] & 0x1800;
    for (i = 0; i < 16; i++) {
        const u16* c = m + i * 2;
        u32 pal = palette_of(c[1], c[1] & 0x200) | shade;
        for (k = 0; k < pals_n && pals[k] != pal; k++) {
        }
        if ((c[1] & 0x1800) != flips || c[1] & 0x400 || k == 4) {
            g->sum = whole; g->what = SEG_NOT; g->seed = seed;
            seg_checked[no] = tries;
            return 0;
        }
        if (k == pals_n) {
            pals[pals_n++] = pal;
        }
        of[i] = k;
    }
    row = strip_row(pals, pals_n, bit);
    if (row < 0) {
        return 0;
    }
    for (i = 0; i < 16; i++) {
        /* in the atlas as they are on the screen once the quad is turned over */
        static const u8 nothing[256];
        u32 tile = m[i * 2] >> 1 & (TILES - 1), gx = (seed & 1 ? 15 - i : i) ^ (!(flips & 0x1000) == !(seed & 1) ? 0 : 15), gy = row & 15, n, d;
        const u8* p = nothing;
        const u8* record = 0;
        if (tile_stream[tile] != NONE) {
            record = packed_record(&stream[tile_stream[tile]], tile - stream[tile_stream[tile]].first, &k);
            if (k || (!record && !(p = tile_pixels(tile)))) {
                return 0;       /* what was written goes unused, and the row is given again */
            }
        }
        for (n = d = 0; n < 4; n++) {
            d |= (gy >> n & 1) << (2 * n) | (gx >> n & 1) << (2 * n + 1);
        }
        if (record) {
            vb_tile_packed(row >> 4, d, record, bit[of[i]]);
            d = PACKED_KIND(record);
            d = d == TILE_SOLID ? 256 : d == TILE_HOLES;
        } else {
            vb_tile(row >> 4, d, p, bit[of[i]]);
            for (k = 0, d = 0; k < 256; k++) {
                d += p[k] != 0;
            }
        }
        dots += d;
        any |= d;
        video_stats.tiles++;
    }
    atlas[row >> 4].rows++;
    g->hot += g->hot < 2;
    g->made = now;
    g->sum = sum;
    seg_like[shade != 0][(sum ^ sum >> 8 ^ sum >> 16) & 255] = no + 1;
    g->seed = seed;
    g->row = row;
    g->epoch = atlas[row >> 4].epoch;
    g->quarters = 0;
    for (i = k = 0; i < 16; i++) {
        k |= 1 << bit[of[i]];
        g->quarters |= (u32)bit[of[i]] << (2 * i);
    }
    g->subs = k;
    strip_touch(g);
    g->what = !any ? SEG_EMPTY : dots == 16 * 256 ? SEG_SOLID : SEG_HOLES;
    seg_checked[no] = tries;
    return g;
}

/* what the shadows need to know of a tile that is on the screen */
static inline void under_add(u32 tile, u32 pal, u32 order, u32 top, u32 lines, s32 x, s32 y, s32 w, s32 h, u32 flip, u32 quad) {
    if (unders < UNDERS) {
        under_quad[unders] = quad;
        UNDER* q = &under[unders++];
        q->x = x; q->y = y; q->w = w; q->h = h;
        q->tile = tile; q->pal = pal; q->order = order;
        q->top = top; q->lines = lines; q->flip = flip; q->layer = in_layer;
    }
}

static u32 seed_note(u32 seed) {
    if (strips_n && strip_seed[strips_n - 1] == seed) {
        return strips_n - 1;
    }
    if (strips_n == STRIPS) {
        return QUAD_NONE;
    }
    strip_seed[strips_n] = seed;
    return strips_n++;
}

/* in the frame before, the n tiles from here on were in the shade as a whole */
static s32 were_dark(u32 n) {
    u32 i;
    for (i = unders; i < unders + n; i++) {
        if (i >= UNDERS || !(dark_had[i >> 5] >> (i & 31) & 1)) {
            return 0;
        }
    }
    return 1;
}

/* n tiles of a strip from x on, the first of them the s0th of its run */
static u32 strip_place(const SEGMENT* g, u32 s0, u32 n, u32 top, u32 lines, s32 x, s32 y, u32 flip) {
    u32 col = flip & FLIP_X ? 16 - s0 - n : s0;
    if (g->what == SEG_EMPTY) {
        video_stats.hidden += n;
        return QUAD_EMPTY;
    }
    if (!preparing) {
        strip_colours(g->row >> 4, g->subs);
        vb_strip(g->row >> 4, g->row & 15, col, n, top, lines, x, y, flip, orders + 1);
        video_stats.quads++;
    } else if (quads_n == QUADS) {
        quads_full = 1;
    } else {
        QUAD* q = &quads[quads_n++];
        q->slot = (g->row >> 4) << 8 | (g->row & 15) << 4 | col;
        q->order = orders + 1; q->x = x; q->y = y; q->w = n; q->h = lines; q->top = top; q->lines = lines; q->sub = g->subs;
        q->flags = flip | Q_STRIP | (g->what == SEG_SOLID ? Q_SOLID : 0);
        q->rect = seed_note(g->seed);
        return quads_n - 1;
    }
    return QUAD_NONE;
}

/* the lines from y0 to y1 of a scroll layer */
static void draw_layer(const u16* r, s32 y0, s32 y1) {
    u32 sy = r[1] + 4, map = (r[4] & 0x7F) << 12, table = (r[4] >> 8 & 0x7F) << 12;
    u32 mirror = r[3] & 0x800 ? 63 : 0, turn = r[3] & 0x400 ? 0x3FF : 0;
    s32 y, next, x;
    if (!(r[3] & 0x8000)) {
        return;
    }
    for (y = y0; y < y1; y = next) {
        u32 line = ((y + sy) & 0x3FF) ^ turn, sx = r[0], row = (line / 16 + 1) & 63, top, n, i, later, quad = QUAD_NONE;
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
        for (x = -(s32)(sx % 16); x < view_w; x += n * 16) {
            u32 screen = (x + sx) / 16 & 63, col = screen ^ mirror, at = map + row * 256, s0 = screen & 15, a, flip;
            const SEGMENT* g;
            /* so many are left of the run of 16 and of the line */
            n = 16 - s0;
            if (n > (u32)(view_w - x + 15) / 16) {
                n = (view_w - x + 15) / 16;
            }
            if (shade_count) {
                shades_draw();
            }
            a = ((const u16*)(hw_sprite_ram + at + col * 4))[1];
            flip = (a & 0x1000 ? FLIP_X : 0) ^ (mirror ? FLIP_X : 0) | (a & 0x800 ? FLIP_Y : 0);
            later = 0;
            if (preparing && !strips_off && quads_n < QUADS && strips_n < STRIPS && were_dark(n)) {
                for (i = 0; i < n && !(((const u16*)(hw_sprite_ram + at + (mirror ? col - i : col + i) * 4))[1] & 0x400); i++) {
                }
                later = i == n;             /* none is itself a shadow */
            }
            if (later) {
                quad = later_note(orders + 1, a & 0x800 ? 16 - top - (next - y) : top, next - y, x, y, n, next - y, flip | Q_STRIP);
                quads[quad].sub = flip & FLIP_X ? 16 - s0 - n : s0;
                quads[quad].rect = seed_note((at + (col & 48) * 4) << 1 | (mirror != 0));
            }
            g = strips_off || later ? 0 : strip_get((const u16*)(hw_sprite_ram + at + (col & 48) * 4), (at + (col & 48) * 4) << 1 | (mirror != 0));
            if (g) {
                quad = strip_place(g, s0, n, a & 0x800 ? 16 - top - (next - y) : top, next - y, x, y, flip);
            }
            for (i = 0; i < n; i++) {
                const u16* c = (const u16*)(hw_sprite_ram + at + (mirror ? col - i : col + i) * 4);
                u32 tile = c[0] >> 1 & (TILES - 1), pal;
                a = c[1];
                flip = (a & 0x1000 ? FLIP_X : 0) ^ (mirror ? FLIP_X : 0) | (a & 0x800 ? FLIP_Y : 0);
                pal = palette_of(a, a & 0x200);
                if (g || later) {
                    under_add(tile, pal, ++orders, a & 0x800 ? 16 - top - (next - y) : top, next - y, x + i * 16, y, 16, next - y, flip, quad);
                } else {
                    place(tile, pal, a & 0x800 ? 16 - top - (next - y) : top, next - y, x + i * 16, y, 16, next - y, flip, a & 0x400);
                }
            }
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
    laters = unders = orders = shade_count = batch = warm_at = 0;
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
    if (preparing) {
        later_end();
    }
}

s32 video_draw(void) {
    static u32 again, hurry, crowded;
    u32 lost = video_stats.lost, zx = VREG(0x6E) & 0xFF, zy = VREG(0x7E) & 0xFF;
    if (!again) {
        now++;
    }
    video_stats.quads = video_stats.palettes = video_stats.tiles = video_stats.unpacked = video_stats.hidden = 0;
    tries++;
    zx = zx > 128 ? 128 : zx < 1 ? 64 : zx;
    zy = zy > 128 ? 128 : zy < 1 ? 64 : zy;
    view_w = (384 * zx + 32) >> 6;
    view_h = (224 * zy + 32) >> 6;
    preparing = 1;
    unready = missing = 0;
    rushed = hurry != 0;
    hurry -= rushed;
    quads_n = rects_n = quads_full = strips_n = 0;
    draw_list();
    preparing = 0;
    /* a page takes a while to come; time does not get better by waiting when the picture is another in each frame */
    if ((missing && again < 12) || (unready && again < 4)) {
        again++;
        if (missing) {
            video_stats.no_page++;
        } else {
            video_stats.no_time++;
            hurry = 30;
        }
        return 0;
    }
    again = 0;
    /* no atlas free, as those of the frames on their way are not: they will be in a frame or two */
    if (video_stats.lost != lost && !unready && !missing && crowded < 3) {
        crowded++;
        video_stats.lost = lost;
        video_stats.no_time++;
        return 0;
    }
    crowded = 0;
    if (unready || missing || quads_full) {
        /* given up waiting, or too much to note down: once more, drawing as it goes, whatever it takes */
        vb_begin(zx, zy, *(u16*)hw_color_ram);
        vb_layer(1);
        draw_list();
    } else {
        vb_begin(zx, zy, *(u16*)hw_color_ram);
        quads_draw();
    }
    draw_text();
    if (train_on) {
        train_draw(zx, zy);
    }
    vb_end();
    return 1;
}

void video_init(void) {
    u32 i;
    for (i = 0; i < sizeof(packed_directory) / sizeof(packed_directory[0]); i++) {
        u32 end = packed_directory[i][0] + packed_directory[i][1];
        blocks_page = end > blocks_page ? end : blocks_page;
    }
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
