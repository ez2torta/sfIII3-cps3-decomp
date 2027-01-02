/*
 * SOUND.C  the CPS3 sound chip on the Dreamcast's
 *
 * The arcade's driver runs as it is and writes to 16 voices that play 8 bit samples straight from the ROM. After each of
 * its ticks the voices are copied here to the AICA, which plays the same samples from 2 MB of its own. Its volume steps
 * are fine but its panning is coarse, so each voice takes two channels, one for each side.
 */

#include <string.h>
#ifdef TRACE
#include <stdio.h>
#endif
#include "structs.h"
#include "work.h"
#include "romdata.h"
#include "hw.h"
#include "video.h"
#include "sound.h"
#include "load.h"
#include "train.h"

#define ALIGN(n) __attribute__((aligned(n)))
#define VOICES 16
#define SAMPLES 816             /* the arcade's 768, of which the last are empty, and there those of 2nd Impact's music */
#define MUSIC(code) ((code) < 64 || (code) >= 4000)
#define NONE 0xFFFF
#define RAM_FIRST 0x1000

SOUND_STATS sound_stats;
u32 sound_lower, sound_lower_music, sound_lower_effects;
s32 sound_alone;
u32 hw_key_off;                 /* voices whose key was off at some time since the last tick */

/* made by ../tools/mksnd.py: positions in list for each code, each fighter, and the common samples */
typedef struct {
    u32 code[4096], group[20], common, end;
    u32 stage[2];               /* bit set: the music of a stage */
    u16 list[];                 /* as long as mksnd.py makes it */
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
static u32 cut;                 /* voices that a gate has silenced for good: their sample is gone */
static s32 yield;               /* a gate: nothing that sounds has to be kept */
static u32 home[SAMPLES];       /* where a sample of the coming match goes; 0: anywhere */
static u16 voice_sample[VOICES];
static float voice_pos[VOICES]; /* where each voice must be, in samples */
static float voice_step[VOICES];       /* samples per microsecond */
static u32 voice_ended;
static u32 pair_now[2];         /* the fighters of the match */
/* The samples of the tune that is playing, unless it is a stage's. They are not in the coming match's set, so its layout
   would push them out while the tune goes on, as it does on the screen before a fight, and notes would be missing until
   they are read again. They stay until the stage's music begins, or a gate. */
static u8 tune_has[SAMPLES];

u32 sound_ram_end = SOUND_RAM;  /* the test bench makes it smaller */
static u32 limit = SOUND_RAM;   /* the end of the part for samples that stay */

static u32 length_of(u32 id) {
    return snd_sample_rom_tbl[id].end - snd_sample_rom_tbl[id].start;
}

/* The AICA counts to 65535. The two longer samples are kept at half their rate. */
static u32 halves(u32 id) {
    return length_of(id) > 65535;
}

static s32 sounding(u32 id) {
    u32 v;
    if (tune_has[id] && !yield) {
        return 1;
    }
    for (v = 0; v < VOICES && !yield; v++) {
        if (key_now >> v & 1 && voice_sample[v] == id) {
            return 1;
        }
    }
    return 0;
}

/* in 32s, and so all the addresses: the store queues that copy it write no other way */
static u32 size_of(u32 id) {
    return ((length_of(id) >> halves(id)) + 4 + 31) & ~31;
}

static void put_both(u32 v, u32 reg, u32 value);
static u16 sent[VOICES * 2][32];

static void drop(u32 n) {
    u32 v;
    for (v = 0; v < VOICES; v++) {
        if (key_now >> v & 1 && voice_sample[v] == by_place[n]) {
            put_both(v, 0, sent[v * 2][0] & ~0x4000);
            sb_write(0, 0, sent[0][0] | 0x8000);
            key_now &= ~(1 << v);
            cut |= 1 << v;
        }
    }
    place[by_place[n]].size = 0;
    for (placed--; n < placed; n++) {
        by_place[n] = by_place[n + 1];
    }
}

/* room for a sample; the ones unused for longest give theirs. 0: everything there is sounding, or used since keep */
static s32 copying(u32 id);

static void insert(u32 n, u32 id, u32 at, u32 size) {
    u32 i;
    for (i = placed++; i > n; i--) {
        by_place[i] = by_place[i - 1];
    }
    by_place[n] = id;
    place[id].at = at;
    place[id].size = size;
}

/* the same at its home: what is there gives way */
static u32 room_home(u32 id, u32 size, u32 keep) {
    u32 n, at = home[id];
#define THERE(p) ((p)->at < at + size && (p)->at + (p)->size > at)
    for (n = 0; n < placed; n++) {
        const PLACE* p = &place[by_place[n]];
        if (THERE(p) && (sounding(by_place[n]) || copying(by_place[n]) 
                         || (p->used >= keep && (home[by_place[n]] == 0 ? !yield : p->at == home[by_place[n]])))) {     /* not one that has to move */
            return 0;
        }
    }
    for (n = 0; n < placed && place[by_place[n]].at < at + size;) {
        if (THERE(&place[by_place[n]])) {
            drop(n);
            sound_stats.evictions++;
        } else {
            n++;
        }
    }
    insert(n, id, at, size);
    return at;
}

static u32 room(u32 id, u32 size, u32 keep, u32 low, u32 high) {
    for (;;) {
        u32 n, at = low, best = NONE, gap = 0, gap_n = 0;
        for (n = 0; n <= placed; n++) {
            u32 next = n < placed ? place[by_place[n]].at : high, end = next < high ? next : high;
            if (end >= at + size) {
                gap = end - size;       /* the last there is: the homes of fighters begin at the other end */
                gap_n = n;
            }
            if (n < placed && next + place[by_place[n]].size > at) {
                at = next + place[by_place[n]].size;
            }
        }
        if (gap) {
            insert(gap_n, id, gap, size);
            return gap;
        }
        for (n = 0; n < placed; n++) {
            const PLACE* p = &place[by_place[n]];
            if (p->at < high && p->at + p->size > low && (best == NONE || p->used < place[by_place[best]].used) && !sounding(by_place[n])
                && !copying(by_place[n])) {
                best = n;
            }
        }
        if (best == NONE || place[by_place[best]].used >= keep) {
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
static s32 fill_store;          /* it goes to the store and not to sound RAM */

static s32 present(u32 id) {
    return place[id].size != 0 && (id != filling || fill_store);
}

/* ---- the store
 *
 * What the largest pairs of fighters need, with the music of their rounds, does not fit in sound RAM. Some of their voices
 * then stay in main RAM, as they are, and the end of sound RAM is for those that sound: the first 4 KB are copied before
 * the note starts and the rest a piece each tick, much faster than the chip plays it. */
#define ROTATE 0x10000
#define PIECE 4096
#define COPIES 8
static u8* store;              /* lent by the graphics (video_lend) while a match needs it */
static u16 store_at[SAMPLES];   /* in 32s */
static u8 chosen[SAMPLES], stored[SAMPLES];
static struct { u16 id; u32 done; } copies[COPIES];     /* done 0: free */

static s32 copying(u32 id) {
    u32 i;
    for (i = 0; i < COPIES && !(copies[i].done && copies[i].id == id); i++) {
    }
    return i < COPIES;
}

static u32 copy_us, copy_bytes;        /* since the last tick */

static void copy_piece(u32 i) {
    u32 id = copies[i].id, done = copies[i].done == 1 ? 0 : copies[i].done, n = place[id].size - done;
    u32 from = sb_time();
    n = n > PIECE ? PIECE : n;
    sb_load(place[id].at + done, store + store_at[id] * 32 + done, n);
    copy_us += sb_time() - from;
    copy_bytes += n;
    done += n;
    copies[i].done = done < place[id].size ? done : 0;
}

/* have a sample of the store in sound RAM, or on its way there. 0: it is not in the store, or all the room is sounding */
static s32 bring(u32 id) {
    u32 i;
    if (present(id)) {
        return 1;
    }
    for (i = 0; i < COPIES && copies[i].done; i++) {
    }
    if (!stored[id] || i == COPIES || room(id, size_of(id), ~0u, limit, sound_ram_end) == 0) {
        return 0;
    }
    place[id].used = tick;
    copies[i].id = id;
    copies[i].done = 1;
    copy_piece(i);
    sound_stats.brought++;
    return 1;
}

/* It is where it has to be before a match. One left in the part that is now for the store's goes out, unless it sounds. */
static s32 ready(u32 id) {
    if (chosen[id]) {
        return stored[id];
    }
    if (train_tune[0]) {                /* a tune is being listened to: its samples stay where they are until it ends */
        return present(id);
    }
    if (present(id) && (home[id] ? place[id].at != home[id] : place[id].at + place[id].size > limit) && !sounding(id)) {
        u32 n;
        for (n = 0; by_place[n] != id; n++) {
        }
        drop(n);
    }
    return present(id);
}

/* Copy as much as the page in memory allows. Returns the page it needs next, or NONE when the sample is complete. */
static u32 fill(void) {
    const SNDSAMPLE* s = &snd_sample_rom_tbl[filling];
    u32 half = halves(filling), count = length_of(filling) >> half, size = size_of(filling), i = fill_done, n = part_fill;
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
            if (fill_store) {
                memcpy(store + store_at[filling] * 32 + i + 1 - n, part, n);
            } else {
                sb_load(place[filling].at + i + 1 - n, part, n);
            }
            n = 0;
        }
    }
    sound_stats.loads++;
    sound_stats.bytes += size;
    stored[filling] |= fill_store;
    filling = NONE;
    return NONE;
}

static u32 middle_low = RAM_FIRST, middle_high = SOUND_RAM;     /* no homes there */

static u32 place_for(u32 id, u32 keep) {
    u32 size = size_of(id), at = 0;
    if (home[id]) {
        at = room_home(id, size, keep);
        return at || keep != ~0u ? at : room(id, size, keep, RAM_FIRST, limit);
    }
    if (middle_high > middle_low + size) {
        at = room(id, size, keep < tick ? keep : tick, middle_low, middle_high);
    }
    return at ? at : room(id, size, keep, RAM_FIRST, limit);
}

static s32 fill_begin(u32 id, u32 keep) {
    if (chosen[id]) {
        if (stored[id]) {
            return 0;
        }
    } else if (place_for(id, keep) == 0) {
        return 0;
    }
    fill_store = chosen[id];
    filling = id;
#ifdef TRACE
    plat_trace(home[id] ? 'H' : chosen[id] ? 'S' : 'F', id);
#endif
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
    if (ready(id)) {
        return;
    }
    if (!fill_begin(id, ~0u)) {
        sound_stats.lost++;
        return;
    }
    fill_finish();
}

static void page_arrived(void) {
    page_have = page_coming;
}

/* ---- load.c: go on with the first sample missing, up to the next page that it needs */

#define MISSING 32
static u16 missing[MISSING];    /* of sound effects that should be sounding */
static u32 missing_n;

static void missing_add(u32 id) {
    u32 i;
    for (i = 0; i < missing_n && missing[i] != id; i++) {
    }
    if (i == missing_n && i < MISSING) {
        missing[missing_n++] = id;
    }
}

static u32 next_missing(void) {
    while (missing_n && (present(missing[0]) || bring(missing[0]))) {
        u32 i;
        for (missing_n--, i = 0; i < missing_n; i++) {
            missing[i] = missing[i + 1];
        }
    }
    return missing_n ? missing[0] : NONE;
}

static u32 refused[SAMPLES], pass;      /* no room for it now */

/* what is missing of n ranges of the sets' list; the rest is marked as used, so that loading one does not throw it out */
static u32 (*ahead)[2], ahead_n;
static u32 next_ahead(void) {
    u32 id = NONE, k, i;
    for (k = 0; k < ahead_n; k++) {
        for (i = ahead[k][0]; i < ahead[k][1]; i++) {
            if (!chosen[sound_sets.list[i]]) {
                place[sound_sets.list[i]].used = tick;
            }
            if (!ready(sound_sets.list[i]) && id == NONE && refused[sound_sets.list[i]] != pass) {
                id = sound_sets.list[i];
            }
        }
    }
    return id;
}

static s32 ahead_job(u32 (*next)(void), u32 keep, JOB* job) {
    u32 page;
    pass++;
    for (;;) {
        if (filling == NONE) {
            u32 id = next();
            if (id == NONE || (next != next_ahead && !fill_begin(id, keep))) {
                return 0;
            }
            if (filling == NONE && !fill_begin(id, keep)) {
                refused[id] = pass;
                continue;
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

s32 sound_missing(JOB* job) {
    if (next_missing() == NONE) {
        return 0;
    }
    if (ahead_job(next_missing, ~0u, job)) {
        return 1;
    }
    missing_n = 0;              /* there is no room for it, or nothing is left */
    return 0;
}

s32 sound_ahead(u32 group, JOB* job) {
    u32 r[2][2];
    r[0][0] = sound_sets.common;
    r[0][1] = sound_sets.end;
    r[1][0] = sound_sets.group[group];
    r[1][1] = (&sound_sets.group[group])[1];
    ahead = r;
    ahead_n = 2;
    return ahead_job(next_ahead, tick, job);     /* what load.c wants more has just been marked with this tick */
}

void sound_keep(const u16* codes) {
    u32 i;
    for (; *codes; codes++) {
        for (i = sound_sets.code[*codes]; i < (&sound_sets.code[*codes])[1]; i++) {
            place[sound_sets.list[i]].used = tick;
        }
    }
}

s32 sound_codes_ahead(const u16* codes, JOB* job) {
    u32 r[64][2];
    for (ahead_n = 0; codes[ahead_n] && ahead_n < 64; ahead_n++) {
        r[ahead_n][0] = sound_sets.code[codes[ahead_n]];
        r[ahead_n][1] = (&sound_sets.code[codes[ahead_n]])[1];
    }
    ahead = r;
    return ahead_job(next_ahead, tick, job);
}

/* mark first, so that loading one does not throw out another of the same set */
s32 sound_waited;

static void want(u32 first, u32 end) {
    u32 i;
    tick++;
    for (i = first; i < end; i++) {
        if (!chosen[sound_sets.list[i]]) {
            place[sound_sets.list[i]].used = tick;
        }
    }
    for (i = first; i < end; i++) {
        if (!ready(sound_sets.list[i])) {
            sound_waited = 1;
            load(sound_sets.list[i]);
        }
    }
}

static void mark(u8* set, u32 first, u32 end, u32 value) {
    for (; first < end; first++) {
        set[sound_sets.list[first]] = value;
    }
}

static u32 home_common(void) {
    u32 i, low = RAM_FIRST;
    for (i = sound_sets.common; i < sound_sets.end; i++) {
        home[sound_sets.list[i]] = low;
        low += size_of(sound_sets.list[i]);
    }
    middle_low = low;
    middle_high = limit;
    return low;
}

/* The next match is known: work out whether everything fits, and if not which voices go to the store: from the largest of
   up to 16 KB down, as many as are too much, plus the room that they need to sound. */
void sound_match(const u8* groups, u32 count, const u16* codes, const u16* fight) {
    static u8 set[SAMPLES], pick[SAMPLES];
    static u32 had = ~0u;
    u32 i, id, total = 0, sum = 0, most = 0, now = 0;
    for (i = 0; i < count; i++) {
        now = now * 32 + groups[i] + 1;
    }
    for (i = 0; codes[i]; i++) {
        now = now * 67 + codes[i];
    }
    if (now == had) {
        return;
    }
    had = now;
    memset(set, 0, sizeof(set));
    memset(pick, 0, sizeof(pick));
    for (i = 0; i < count; i++) {
        mark(set, sound_sets.group[groups[i]], (&sound_sets.group[groups[i]])[1], 1);
    }
    for (i = 0; fight[i]; i++) {        /* the announcer */
        mark(set, sound_sets.code[fight[i]], (&sound_sets.code[fight[i]])[1], 1);
    }
    mark(set, sound_sets.common, sound_sets.end, 2);
    for (i = 0; codes[i]; i++) {
        mark(set, sound_sets.code[codes[i]], (&sound_sets.code[codes[i]])[1], 2);
    }
    for (id = 0; id < SAMPLES; id++) {
        total += set[id] ? size_of(id) : 0;
    }
    if (total > sound_ram_end - RAM_FIRST) {
        most = total - (sound_ram_end - RAM_FIRST) + ROTATE;
        while (sum < most) {
            u32 best = NONE;
            for (id = 0; id < SAMPLES; id++) {
                if (set[id] == 1 && !pick[id] && size_of(id) <= 0x4000 && sum + size_of(id) <= SOUND_STORE
                    && (best == NONE || size_of(id) > size_of(best))) {
                    best = id;
                }
            }
            if (best == NONE) {
                break;
            }
            pick[best] = 1;
            sum += size_of(best);
        }
    }
    if (memcmp(pick, chosen, sizeof(pick))) {
        fill_finish();
        for (i = 0; i < COPIES; i++) {
            while (copies[i].done) {
                copy_piece(i);
            }
        }
        store = video_lend((sum + GFX_PAGE - 1) / GFX_PAGE);
        for (id = 0, i = 0; id < SAMPLES; id++) {
            chosen[id] = pick[id];
            stored[id] = 0;
            store_at[id] = i / 32;
            i += pick[id] ? size_of(id) : 0;
        }
    }
    limit = most ? sound_ram_end - ROTATE : sound_ram_end;
#ifdef TRACE
    fprintf(stderr, "MATCH %u count %u groups %u %u codes %u %u %u total %u most %u sum %u\n", hw_frame, count, groups[0], groups[1], codes[0], codes[1], codes[2], total, most, sum);
#endif
    /* A place for each, without holes between: what every match uses first, always the same; the fighters; the music from
       the other end. */
    memset(home, 0, sizeof(home));
    {
        u32 low = home_common(), high = limit, k;
        for (i = 0; fight[i]; i++) {
        }
        for (k = 0; k < i + count + 1; k++) {
            const u32* g = k < i ? &sound_sets.code[fight[k]] : k < i + count ? &sound_sets.group[groups[k - i]] : 0;
            u32 j = g ? g[0] : 0, end = g ? g[1] : SAMPLES;
            for (; j < end; j++) {
                id = g ? sound_sets.list[j] : j;
                if (!set[id] || home[id] || chosen[id]) {
                    continue;
                }
                if (low + size_of(id) > high) {
#ifdef TRACE
                    fprintf(stderr, "NOHOME %u %u\n", id, size_of(id));
#endif
                    continue;
                }
                if (g) {
                    home[id] = low;
                    low += size_of(id);
                } else {
                    high -= size_of(id);
                    home[id] = high;
                }
            }
        }
        middle_low = low;
        middle_high = high;
    }
    sound_stats.stored = sum;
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

static void tune_keep(u32 code) {
    u32 i = sound_sets.code[code], end = (&sound_sets.code[code])[1];
    s32 stage = code >= 4000 || sound_sets.stage[code >> 5] >> (code & 31) & 1;
    if (i == end && !stage) {          /* an order to the driver, not a tune */
        return;
    }
    memset(tune_has, 0, sizeof(tune_has));
    for (; !stage && i < end; i++) {
        tune_has[sound_sets.list[i]] = 1;
    }
}

void sound_code(u32 code) {
    u32 i;
    if (code >= 4096) {
        return;
    }
    if (MUSIC(code)) {
        tune_keep(code);
    }
    if (!sound_alone && (code >= 4000 || code < 64 && sound_sets.stage[code >> 5] >> (code & 31) & 1)) {
        want_match();
    }
    if (MUSIC(code)) {          /* music: its first notes would be lost */
        want(sound_sets.code[code], (&sound_sets.code[code])[1]);
        return;
    }
    tick++;
    for (i = sound_sets.code[code]; i < (&sound_sets.code[code])[1]; i++) {
        place[sound_sets.list[i]].used = tick;
        if (!present(sound_sets.list[i]) && !bring(sound_sets.list[i])) {
            missing_add(sound_sets.list[i]);
#ifdef TRACE
            plat_trace('M', code);
#endif
        }
    }
}

/* ---- the voices */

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

static u32 level(u32 volume, u32 lower) {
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
    oct += level_tbl[(volume - 0x4000) >> 5] + SOUND_QUIET + sound_lower + lower;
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

/* Voices whose sample is still on its way. One that the game lets go meanwhile sounds later for as long as it had. */
#define TOO_LATE 45
static u32 waiting, held;
static u8 voice_lower[VOICES];
static u32 wait_since[VOICES], wait_gate[VOICES], hold_until[VOICES];

void sound_tick(void) {
    const SNDREGS* r = (const SNDREGS*)SOUND_REG;
    u32 key = *(u16*)SOUND_KEY_ON, start, stop, v, i;
    tick++;
    for (i = 0; i < COPIES; i++) {
        if (copies[i].done > 1) {
            copy_piece(i);
        }
    }
    for (v = 0; v < VOICES; v++) {
        if (tick >= hold_until[v]) {
            held &= ~(1 << v);
        }
        if (waiting >> v & 1) {
            if (key & hw_key_off & 1 << v) {            /* another note took the voice */
                waiting &= ~(1 << v);
                sound_stats.lost++;
            } else if (!(key >> v & 1) && wait_gate[v] == 0) {
                wait_gate[v] = tick - wait_since[v];
            }
        }
    }
    if (copy_us > sound_stats.copy_us) {
        sound_stats.copy_us = copy_us;
    }
    if (copy_bytes > sound_stats.copy_bytes) {
        sound_stats.copy_bytes = copy_bytes;
    }
    copy_us = copy_bytes = 0;
    cut &= key & ~hw_key_off;
    start = (key & ((~key_now & ~cut) | hw_key_off | held)) | waiting;
    held &= ~start;
    stop = (key_now & ~key & ~held) | start;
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
                waiting &= ~(1 << v);
                continue;
            }
            place[id].used = tick;
            if (!present(id) && !bring(id)) {
                if (!(waiting >> v & 1)) {
                    waiting |= 1 << v;
                    wait_since[v] = tick;
                    wait_gate[v] = 0;
                    sound_stats.late++;
#ifdef TRACE
                    plat_trace('L', id);
#endif
                } else if (tick - wait_since[v] > TOO_LATE) {
                    wait_since[v] = tick;
                    if (!(key >> v & 1)) {
                        waiting &= ~(1 << v);
                        sound_stats.lost++;
                    }
                }
                missing_add(id);
                start &= ~(1 << v);
                continue;
            }
            if (waiting >> v & 1) {
                waiting &= ~(1 << v);
                if (!(key >> v & 1)) {
                    held |= 1 << v;
                    hold_until[v] = tick + wait_gate[v];
                }
            }
            voice_sample[v] = id;
            key_now |= 1 << v;
            voice_ended &= ~(1 << v);
            voice_pos[v] = 0;
            /* as the driver shares a voice: the music has it while no effect does. Its volume goes on until the next note */
            voice_lower[v] = se_voice[v].status & 0x80 ? sound_lower_music : sound_lower_effects;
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
            /* a voice that starts gets its key bit last of all, below */
            put_both(v, 0, ((voice_ended | start) >> v & 1 ? 0 : REG0_KEY) | (loops ? REG0_LOOP : 0) | REG0_8BIT | at >> 16);
            put_both(v, 0x18, pitch(r->pitch, half));
            put(v * 2, 0x28, level(r->volume_left, voice_lower[v]) << 8 | 0x20);
            put(v * 2 + 1, 0x28, level(r->volume_right, voice_lower[v]) << 8 | 0x20);
        }
    }
    /* The note before is still fading in its channels, and they go on through the sample. When one reaches the end, or the
       new end that it has just been given, the chip stops it and clears its key bit: set before that, the note would be
       lost, often on one side only. So they get time to notice, the bits go right before the order, and are looked at. */
    for (i = 0; start && i < 4; i++) {
        u32 again = 0;
        sb_settle();
        for (v = 0; v < VOICES; v++) {
            if (start >> v & 1) {
                put_both(v, 0, sent[v * 2][0] | REG0_KEY);
            }
        }
        sb_write(0, 0, sent[0][0] | REG0_DO);
        for (v = 0; v < VOICES; v++) {
            if (start >> v & 1 && !(sb_keyed(v * 2) && sb_keyed(v * 2 + 1))) {
                again |= 1 << v;                        /* both sides, so that they sound together */
                put_both(v, 0, sent[v * 2][0] & ~REG0_KEY);
            }
        }
        if (again) {
            sound_stats.again++;
            sb_write(0, 0, sent[0][0] | REG0_DO);
        }
        start = again;
    }
}

void sound_yield(s32 on) {
    yield = on;
}

void sound_hush(void) {
    u32 c;
    for (c = 0; c < VOICES * 2; c++) {
        put(c, 0x28, 0xFF20);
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
    home_common();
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
