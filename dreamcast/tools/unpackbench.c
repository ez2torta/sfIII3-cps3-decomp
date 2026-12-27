/*
 * UNPACKBENCH.C  how long the console takes to put tiles in video memory, from three forms of keeping them (mkunpack.py)
 *
 * Run once on a console and photograph the table. Flycast's times mean nothing; its "same dots" line does.
 */
#include <kos.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
typedef uint32_t u32;
typedef int32_t s32;

#define TILES 4096
#define ROUNDS 4
#define VRAM 0x400000           /* far from the screen */
#define SLOTS 256               /* one atlas of tiles, again and again */
#define BANK 0x40404040u

#define BIN(name, file) \
    extern const u8 name[], name##_end[]; \
    __asm__(".section .rodata\n.balign 32\n_" #name ":\n.incbin \"" file "\"\n_" #name "_end:\n.text\n")
BIN(today_bin, "today.bin");
BIN(mid_bin, "mid.bin");
BIN(ready_bin, "ready.bin");
BIN(where_bin, "where.bin");
BIN(streams_bin, "streams.bin");

static u8 twiddle[256];
static u8 block[4096] __attribute__((aligned(32)));

static u32* slot_open(u32 n) {
    return (u32*)sq_lock((void*)(0x11000000 | (VRAM + n % SLOTS * 256)));
}

/* ---- as the game does today: video.c's unpack_as on a flat stream, then dc.c's vb_tile */
typedef struct { const u8* p; u32 last, run, second; } RESUME;

static __attribute__((noinline)) void unpack(RESUME* r, const u8* d, u8* out, u32 n) {
    const u8* p = r->p;
    u32 last = r->last, run = r->run, second = r->second, c, k;
    k = run < n ? run : n;
    run -= k;
    n -= k;
    while (k--) {
        *out++ = last;
    }
    while (n) {
        if (second != 0x100) {
            c = second;
            second = 0x100;
        } else {
            c = *p++;
            if (c & 0x80) {
                const u8* e = d + (c & 0x7F) * 2;
                c = e[0];
                second = e[1];
            }
        }
        if (!(c & 0x40)) {
            last = c & 0x3F;
            *out++ = last;
            n--;
        } else {
            run = (c & 0x3F) + 1;
            k = run < n ? run : n;
            run -= k;
            n -= k;
            do {
                *out++ = last;
            } while (--k);
        }
    }
    r->p = p;
    r->last = last;
    r->run = run;
    r->second = second;
}

static void upload(u32 n, const u8* p) {
    const u8* t = twiddle;
    u32* q = slot_open(n);
    s32 line, i;
    for (line = 0; line < 8; line++, q += 8) {
        for (i = 0; i < 8; i++, t += 4) {
            q[i] = (p[t[0]] | p[t[1]] << 8 | p[t[2]] << 16 | p[t[3]] << 24) | BANK;
        }
        sq_flush(q);
    }
    sq_unlock();
}

/* send: 0 only unpacks */
static void run_today(u32 send) {
    const u32* s = (const u32*)streams_bin;
    u32 n = 0, i, k;
    for (; (const u8*)s < streams_bin_end; s += 3) {
        const u8* d = today_bin + s[0];
        RESUME r = { today_bin + s[1], 0, 0, 0x100 };
        for (i = 0; i < s[2]; i += 16) {
            u32 count = s[2] - i < 16 ? s[2] - i : 16;
            unpack(&r, d, block, count * 256);
            for (k = 0; k < count; k++, n++) {
                if (send) {
                    upload(n, block + k * 256);
                }
            }
        }
    }
}

/* ---- each tile by itself */
static void run_mid(u32 send) {
    const u32* where = (const u32*)where_bin;
    u32 n, i;
    for (n = 0; n < TILES; n++) {
        const u32* s = (const u32*)(mid_bin + where[n]);
        u32 kind = *s++;
        u32* q = slot_open(n);
        if (kind == 0) {
            const u8* c = (const u8*)s;
            s++;
            for (i = 0; i < 64; i += 4) {
                u32 v = *s++;
#define TWO(a) (c[(a) & 3] | c[(a) >> 2 & 3] << 8 | c[(a) >> 4 & 3] << 16 | c[(a) >> 6 & 3] << 24 | BANK)
                q[0] = TWO(v); q[1] = TWO(v >> 8); q[2] = TWO(v >> 16); q[3] = TWO(v >> 24);
                q += 4;
                if ((i & 7) == 4) {
                    sq_flush(q - 8);
                }
            }
        } else if (kind == 1) {
            const u8* c = (const u8*)s;
            s += 4;
            for (i = 0; i < 64; i += 2) {
                u32 v = *s++;
#define FOUR(a) (c[(a) & 15] | c[(a) >> 4 & 15] << 8 | c[(a) >> 8 & 15] << 16 | c[(a) >> 12 & 15] << 24 | BANK)
                q[0] = FOUR(v); q[1] = FOUR(v >> 16);
                q += 2;
                if ((i & 7) == 6) {
                    sq_flush(q - 8);
                }
            }
        } else {
            for (i = 0; i < 64; i += 4) {
                u32 a = *s++, b = *s++, c = *s++;
#define SIX(v) (((v) & 63) | ((v) >> 6 & 63) << 8 | ((v) >> 12 & 63) << 16 | ((v) >> 18 & 63) << 24 | BANK)
                q[0] = SIX(a); q[1] = SIX(a >> 24 | b << 8); q[2] = SIX(b >> 16 | c << 16); q[3] = SIX(c >> 8);
                q += 4;
                if ((i & 7) == 4) {
                    sq_flush(q - 8);
                }
            }
        }
        sq_unlock();
    }
    (void)send;
}

/* ---- ready */
static void run_ready(u32 send) {
    const u32* s = (const u32*)ready_bin;
    u32 n, line, i;
    for (n = 0; n < TILES; n++) {
        u32* q = slot_open(n);
        for (line = 0; line < 8; line++, q += 8) {
            for (i = 0; i < 8; i++) {
                q[i] = *s++ | BANK;
            }
            sq_flush(q);
        }
        sq_unlock();
    }
    (void)send;
}

/* the last SLOTS tiles, as video memory has them: the same after each way */
static u32 dots(void) {
    const volatile u32* v = (const volatile u32*)(0xa4000000 + VRAM);
    u32 i, s = 2166136261u;
    for (i = 0; i < SLOTS * 64; i++) {
        s = (s ^ v[i]) * 16777619u;
    }
    return s;
}

static u32 timed(void (*f)(u32), u32 send) {
    uint64_t from;
    u32 i, us = 0;
    for (i = 0; i < ROUNDS; i++) {      /* the last round counts */
        dcache_purge_all();
        from = timer_us_gettime64();
        f(send);
        us = timer_us_gettime64() - from;
    }
    return us;
}

static s32 line_no;
static void say(const char* s) {
    printf("%s\n", s);
    bfont_draw_str(vram_s + 640 * (24 + 28 * line_no++) + 24, 640, 1, s);
}

int main(void) {
    static const struct { const char* name; void (*f)(u32); const u8 *from, *to; } way[3] = {
        { "1 como hoy     ", run_today, today_bin, today_bin_end },
        { "2 intermedio   ", run_mid, mid_bin, mid_bin_end },
        { "3 listo        ", run_ready, ready_bin, ready_bin_end },
    };
    u32 us[3], sum[3], only, i, b;
    char s[80];
    for (i = 0; i < 256; i++) {
        u32 x = 0, y = 0;
        for (b = 0; b < 4; b++) {
            y |= (i >> (2 * b) & 1) << b;
            x |= (i >> (2 * b + 1) & 1) << b;
        }
        twiddle[i] = y * 16 + x;
    }
    vid_set_mode(DM_640x480, PM_RGB565);
    vid_clear(0, 0, 0);
    bfont_draw_str(vram_s + 640 * 220 + 200, 640, 1, "midiendo...");
    for (i = 0; i < 3; i++) {
        us[i] = timed(way[i].f, 1);
        sum[i] = dots();
    }
    only = timed(run_today, 0);
    vid_clear(0, 0, 0);
    say("UNPACKBENCH 1: 4096 cuadros de 16x16 (Chun-Li)");
    say("forma            us/cuadro  cuadros en 4 ms  KB");
    for (i = 0; i < 3; i++) {
        snprintf(s, sizeof(s), "%s %5lu.%02lu %10lu %10lu", way[i].name, us[i] / TILES, us[i] % TILES * 100 / TILES,
                 (u32)(4000ull * TILES / us[i]), (u32)(way[i].to - way[i].from) / 1024);
        say(s);
    }
    snprintf(s, sizeof(s), "de la forma 1, solo descomprimir: %lu.%02lu", only / TILES, only % TILES * 100 / TILES);
    say(s);
    say(sum[0] == sum[1] && sum[1] == sum[2] ? "mismos puntos: SI" : "mismos puntos: NO");
    say("sacale una foto");
    for (;;) {
        thd_sleep(1000);
    }
}
