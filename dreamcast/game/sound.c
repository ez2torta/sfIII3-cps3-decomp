/*
 * SOUND.C  the CPS3 sound chip on the Dreamcast's
 *
 * The arcade's driver runs as it is and writes to 16 voices that play 8 bit samples straight from the ROM. After each of
 * its ticks the voices are copied here to the AICA, which plays the same samples from 2 MB of its own. Its volume steps
 * are fine but its panning is coarse, so each voice takes two channels, one for each side.
 */

#include "structs.h"
#include "work.h"
#include "romdata.h"
#include "hw.h"
#include "video.h"
#include "sound.h"
#include "load.h"

#define ALIGN(n) __attribute__((aligned(n)))
#define VOICES 16
#define SAMPLES 768
#define NONE 0xFFFF
#define RAM_FIRST 0x1000

SOUND_STATS sound_stats;
u32 hw_key_off;                 /* voices whose key was off at some time since the last tick */

/* made by ../tools/mksnd.py: positions in list for each code, each fighter, and the common samples */
typedef struct {
    u32 code[4096], group[20], common, end;
    u32 stage[2];               /* bit set: the music of a stage */
    u16 list[1];
} SOUND_SETS;
extern const SOUND_SETS sound_sets;

/* ---- samples in sound RAM */

typedef struct {
    u32 at, size;               /* size 0: not there */
    u32 used;
} PLACE;
static PLACE place[SAMPLES];
static u16 by_place[SAMPLES];   /* those there, in order */
static u32 placed, tick = 1;
static u32 key_now;
static u16 voice_sample[VOICES];
static float voice_pos[VOICES]; /* where each voice must be, in samples */
static float voice_step[VOICES];       /* samples per microsecond */
static u32 voice_ended;
static u32 pair_now[2];         /* the fighters of the match */

static u32 length_of(u32 id) {
    return snd_sample_rom_tbl[id].end - snd_sample_rom_tbl[id].start;
}

/* The AICA counts to 65535. The two longer samples are kept at half their rate. */
static u32 halves(u32 id) {
    return length_of(id) > 65535;
}

static s32 sounding(u32 id) {
    u32 v;
    for (v = 0; v < VOICES; v++) {
        if (key_now >> v & 1 && voice_sample[v] == id) {
            return 1;
        }
    }
    return 0;
}

static void drop(u32 n) {
    place[by_place[n]].size = 0;
    for (placed--; n < placed; n++) {
        by_place[n] = by_place[n + 1];
    }
}

/* room for a sample; the ones unused for longest give theirs. 0: everything there is sounding */
static u32 room(u32 id, u32 size) {
    for (;;) {
        u32 n, at = RAM_FIRST, best = NONE;
        for (n = 0; n <= placed; n++) {
            u32 end = n < placed ? place[by_place[n]].at : SOUND_RAM;
            if (end - at >= size) {
                u32 i;
                for (i = placed++; i > n; i--) {
                    by_place[i] = by_place[i - 1];
                }
                by_place[n] = id;
                place[id].at = at;
                place[id].size = size;
                return at;
            }
            if (n < placed) {
                at = end + place[by_place[n]].size;
            }
        }
        for (n = 0; n < placed; n++) {
            if ((best == NONE || place[by_place[n]].used < place[by_place[best]].used) && !sounding(by_place[n])) {
                best = n;
            }
        }
        if (best == NONE) {
            return 0;
        }
        drop(best);
        sound_stats.evictions++;
    }
}

/* The samples are in the graphics ROM's first 8 MB, but the sound chip takes the two bytes of each 16 bits the other
 * way round than the video chip. The lists go by address, so a page serves several. */
static u8 page_mem[GFX_PAGE] ALIGN(32);
static u32 page_have = NONE, page_coming;

/* the sample being copied, how far, and the part of it not sent yet */
static u32 filling = NONE, fill_done, part_fill;
static u8 part[2048] ALIGN(32);

static s32 present(u32 id) {
    return place[id].size != 0 && id != filling;
}

/* Copy as much as the page in memory allows. Returns the page it needs next, or NONE when the sample is complete. */
static u32 fill(void) {
    const SNDSAMPLE* s = &snd_sample_rom_tbl[filling];
    u32 half = halves(filling), count = length_of(filling) >> half, size = place[filling].size, i = fill_done, n = part_fill;
    s32 loops = s->loop < s->end;
    for (; i < size; i++) {
        if (i < count || loops) {
            /* past the end: what the chip may read between the last sample and the next */
            u32 p = i < count ? s->start + (i << half) : s->loop + ((i - count) << half) % (s->end - s->loop);
            if (p / GFX_PAGE != page_have) {
                fill_done = i;
                part_fill = n;
                return p / GFX_PAGE;
            }
            p %= GFX_PAGE;
            /* both long samples start at an even address, so a pair is in one page */
            part[n++] = half ? ((s8)page_mem[p] + (s8)page_mem[p + 1]) >> 1 : page_mem[p ^ 1];
        } else {
            part[n++] = 0;
        }
        if (n == sizeof(part) || i + 1 == size) {
            sb_load(place[filling].at + i + 1 - n, part, n);
            n = 0;
        }
    }
    sound_stats.loads++;
    sound_stats.bytes += size;
    filling = NONE;
    return NONE;
}

static s32 fill_begin(u32 id) {
    u32 size = ((length_of(id) >> halves(id)) + 4 + 3) & ~3;
    if (room(id, size) == 0) {
        return 0;
    }
    filling = id;
    fill_done = part_fill = 0;
    return 1;
}

static void fill_finish(void) {
    u32 page;
    load_wait();
    while (filling != NONE && (page = fill()) != NONE) {
        u8* to = page_mem;
        page_have = page;
        vb_page_read(page, 1, &to);
    }
}

static void load(u32 id) {
    fill_finish();          /* one left half way by sound_ahead, perhaps this one */
    if (present(id)) {
        return;
    }
    if (!fill_begin(id)) {
        sound_stats.lost++;
        return;
    }
    fill_finish();
}

static void page_arrived(void) {
    page_have = page_coming;
}

/* load.c: go on with the first sample missing, up to the next page that it needs */
s32 sound_ahead(u32 group, JOB* job) {
    u32 from[2], to[2], k, i, page;
    from[0] = sound_sets.common;
    to[0] = sound_sets.end;
    from[1] = sound_sets.group[group];
    to[1] = (&sound_sets.group[group])[1];
    for (;;) {
        if (filling == NONE) {
            u32 id = NONE;
            for (k = 0; k < 2 && id == NONE; k++) {
                for (i = from[k]; i < to[k]; i++) {
                    place[sound_sets.list[i]].used = tick;
                    if (id == NONE && !present(sound_sets.list[i])) {
                        id = sound_sets.list[i];
                    }
                }
            }
            if (id == NONE || !fill_begin(id)) {
                return 0;
            }
        }
        page = fill();
        if (page != NONE) {
            break;
        }
    }
    page_have = NONE;
    page_coming = page;
    job->file = FILE_GFX;
    job->page = page;
    job->count = 1;
    job->to[0] = page_mem;
    job->arrived = page_arrived;
    return 1;
}

/* mark first, so that loading one does not throw out another of the same set */
static void want(u32 first, u32 end) {
    u32 i;
    tick++;
    for (i = first; i < end; i++) {
        place[sound_sets.list[i]].used = tick;
    }
    for (i = first; i < end; i++) {
        if (!present(sound_sets.list[i])) {
            load(sound_sets.list[i]);
        }
    }
}

static void want_match(void) {
    u32 i;
    for (i = 0; i < 2; i++) {
        if (pair_now[i] < 20) {
            want(sound_sets.group[pair_now[i]], (&sound_sets.group[pair_now[i]])[1]);
        }
    }
    want(sound_sets.common, sound_sets.end);
}

void sound_fighter(u32 group) {
    if (pair_now[1] != group) {
        pair_now[0] = pair_now[1];
        pair_now[1] = group;
    }
    want_match();
}

void sound_code(u32 code) {
    if (code >= 4096) {
        return;
    }
    if (code < 64 && sound_sets.stage[code >> 5] >> (code & 31) & 1) {
        want_match();
    }
    want(sound_sets.code[code], (&sound_sets.code[code])[1]);
}

/* ---- the voices */

static u16 sent[VOICES * 2][32];

static void put(u32 channel, u32 reg, u32 value) {
    if (sent[channel][reg / 4] != value) {
        sent[channel][reg / 4] = value;
        sb_write(channel, reg, value);
    }
}

static void put_both(u32 v, u32 reg, u32 value) {
    put(v * 2, reg, value);
    put(v * 2 + 1, reg, value);
}

/* 16 steps are half the volume */
static u8 level_tbl[512];

static u32 level(u32 volume) {
    u32 oct = 0;
    volume &= 0xFFFF;
    if (volume & 0x8000) {              /* the chip driver takes it as signed, which the game never uses */
        volume = 0x7FFF;
    }
    if (volume < 8) {
        return 255;
    }
    while (volume < 0x4000) {
        volume <<= 1;
        oct += 16;
    }
    oct += level_tbl[(volume - 0x4000) >> 5] + SOUND_QUIET;
    return oct > 255 ? 255 : oct;
}

/* step: 4096 is one sample of the ROM for each of the arcade's */
static u32 pitch(u32 step, u32 half) {
    s32 oct = 0;
    /* 37286.93 / 44100 of the ratio step / 4096, where 4194304 is 1 */
    u32 f = (u32)(((unsigned long long)step * 3546320ull) >> 12);
    f >>= half;
    if (f == 0) {
        return 0x4000;                  /* the slowest there is */
    }
    while (f >= 8388608) {
        f >>= 1;
        oct++;
    }
    while (f < 4194304) {
        f <<= 1;
        oct--;
    }
    f = (f - 4194304 + 2048) >> 12;
    if (f > 1023) {
        f = 0;
        oct++;
    }
    if (oct > 7) {
        oct = 7;
        f = 1023;
    }
    if (oct < -8) {
        oct = -8;
        f = 0;
    }
    return (oct & 15) << 11 | f;
}

#define REG0_KEY    0x4000
#define REG0_DO     0x8000              /* act on every channel's key bit */
#define REG0_LOOP   0x0200
#define REG0_8BIT   0x0080

/* The chip starts again a sample that has ended, whenever any voice is started, unless its key bit is off by then */
static void voices_follow(void) {
    static u32 last;
    const SNDREGS* r = (const SNDREGS*)SOUND_REG;
    u32 t = sb_time(), v;
    float us = t - last;
    last = t;
    for (v = 0; v < VOICES; v++, r++) {
        const SNDSAMPLE* s = &snd_sample_rom_tbl[voice_sample[v]];
        if (!(key_now >> v & 1) || voice_ended >> v & 1) {
            continue;
        }
        voice_pos[v] += voice_step[v] * us;
        if (sent[v * 2][0] & REG0_LOOP) {
            float loop = s->end - s->loop, over = voice_pos[v] - (s->end - s->start);
            if (over >= 0) {
                voice_pos[v] -= loop * (1 + (s32)(over / loop));
            }
        } else if (voice_pos[v] + 2000 * voice_step[v] >= s->end - s->start) {     /* 2 ms early rather than late */
            voice_ended |= 1 << v;
            put_both(v, 0, sent[v * 2][0] & ~REG0_KEY);
        }
    }
}

void sound_tick(void) {
    const SNDREGS* r = (const SNDREGS*)SOUND_REG;
    u32 key = *(u16*)SOUND_KEY_ON, start, stop, v, i;
    tick++;
    start = key & (~key_now | hw_key_off);
    stop = (key_now & ~key) | start;
    hw_key_off = 0;
    voices_follow();
    for (v = 0; v < VOICES; v++) {
        if (stop >> v & 1) {
            put_both(v, 0, sent[v * 2][0] & ~REG0_KEY);
        }
    }
    if (stop) {
        sb_write(0, 0, sent[0][0] | REG0_DO);
    }
    key_now &= ~stop;
    for (v = 0; v < VOICES; v++, r++) {
        u32 id = voice_sample[v];
        if (start >> v & 1) {
            u32 from = (u32)r->sample_start_high << 16 | r->sample_start_low, end = (u32)r->sample_end_high_a << 16 | r->sample_end_low_a;
            from -= 0x400000;
            end -= 0x400000;
            for (id = 0; id < SAMPLES && (snd_sample_rom_tbl[id].start != from || snd_sample_rom_tbl[id].end != end); id++) {
            }
            voice_sample[v] = NONE;
            if (id == SAMPLES || end <= from) {
                sound_stats.unknown++;
                start &= ~(1 << v);
                continue;
            }
            place[id].used = tick;
            if (!present(id)) {
                sound_stats.late++;
                load(id);
            }
            if (!present(id)) {
                start &= ~(1 << v);
                continue;
            }
            voice_sample[v] = id;
            key_now |= 1 << v;
            voice_ended &= ~(1 << v);
            voice_pos[v] = 0;
        }
        if (id == NONE || !(key_now >> v & 1)) {
            continue;
        }
        place[id].used = tick;
        {
            const SNDSAMPLE* s = &snd_sample_rom_tbl[id];
            u32 half = halves(id), at = place[id].at, loops = r->sample_loop_enable & 1;
            if (start >> v & 1) {
                put_both(v, 4, at & 0xFFFF);
                put_both(v, 8, loops ? (s->loop - s->start) >> half : 0);
                put_both(v, 12, (s->end - s->start) >> half);
            }
            voice_step[v] = r->pitch * (37286.93f / 4096 / 1000000);
            put_both(v, 0, (voice_ended >> v & 1 ? 0 : REG0_KEY) | (loops ? REG0_LOOP : 0) | REG0_8BIT | at >> 16);
            put_both(v, 0x18, pitch(r->pitch, half));
            put(v * 2, 0x28, level(r->volume_left) << 8 | 0x20);
            put(v * 2 + 1, 0x28, level(r->volume_right) << 8 | 0x20);
        }
    }
    if (start) {
        sb_settle();
        sb_write(0, 0, sent[0][0] | REG0_DO);
    }
}

void sound_start(void) {
    u32 i, c;
    /* 16 * log2(32768 / volume) for the top half, by steps of 32: count how many sixteenths of an octave are left */
    static const u16 edge[17] = {       /* 32768 * 2^(-(n + 0.5) / 16) */
        32066, 30706, 29404, 28158, 26964, 25821, 24726, 23678, 22674, 21713, 20792, 19911, 19067, 18258, 17484, 16743, 0,
    };
    for (i = 0; i < 512; i++) {
        for (c = 0; 0x4000 + i * 32 + 16 < edge[c]; c++) {
        }
        level_tbl[i] = c;
    }
    for (i = 0; i < VOICES; i++) {
        voice_sample[i] = NONE;
    }
    pair_now[0] = pair_now[1] = NONE;
    for (c = 0; c < VOICES * 2; c++) {
        for (i = 0; i < 32; i++) {
            sent[c][i] = 0xFFFF;
        }
        put(c, 0, 0);
        put(c, 0x10, 31);               /* envelope: open at once and stay */
        put(c, 0x14, 15 << 10 | 31);    /* and close at once */
        put(c, 0x18, 0);
        put(c, 0x1C, 0);
        put(c, 0x20, 0);
        put(c, 0x24, 0xF00 | (c & 1 ? 0x0F : 0x1F));    /* all to one side */
        put(c, 0x28, 0xFF20);
        for (i = 0x2C; i < 0x3C + 4; i += 4) {
            put(c, i, 0x1FFF);
        }
        put(c, 0x40, 0);
        put(c, 0x44, 0);
    }
    sb_write(0, 0, REG0_DO);
}
