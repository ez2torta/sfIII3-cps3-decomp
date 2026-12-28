/*
 * SBENCH.C  the sound of the test bench: the arcade's chip with the formulas of MAME's driver, and the part of the AICA
 * that sound.c uses, fed only by what sound.c writes. Both at 44100 Hz, to compare them.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#undef EOF
#include "structs.h"
#include "work.h"
#include "hw.h"
#include "soft.h"
#include "sound.h"

#define PER_TICK 735
extern u32 hw_key_off;

/* ---- the arcade's */
static struct { double pos; u32 key, start; } arc[16];
static s32 smooth, same_pitch;          /* read between samples as the AICA does; round the pitch as the AICA does */

static s32 rom_s8(u32 p) {
    static u8* rom;
    if (!rom) {
        rom = malloc(0x800000);
        soft_rom_read(0, rom, 0x800000);
    }
    if (p >= 0x4000000) {                           /* the music of 2nd Impact, after the ROM */
        static u8 page[8][0x8000];
        static u32 have[8];
        u32 n = p / 0x8000, k = n % 8;
        if (have[k] != n) {
            soft_rom_read(n * 0x8000, page[k], 0x8000);
            have[k] = n;
        }
        return (s8)page[k][p % 0x8000 ^ 1];
    }
    return p < 0x800000 ? (s8)rom[p ^ 1] : 0;       /* the video chip's order, and this is the sound's */
}

static double rounded(double r) {
    double o = floor(log2(r)), f = floor((r / pow(2, o) - 1) * 1024 + 0.5);
    return pow(2, o) * (1 + f / 1024);
}

static void arcade(float (*out)[2]) {
    const SNDREGS* r = (const SNDREGS*)SOUND_REG;
    u32 key = *(u16*)SOUND_KEY_ON, v, i;
    for (v = 0; v < 16; v++, r++) {
        u32 start = ((u32)r->sample_start_high << 16 | r->sample_start_low) - 0x400000, on = key >> v & 1;
        u32 end = ((u32)r->sample_end_high_a << 16 | r->sample_end_low_a) - 0x400000;
        u32 loop = ((u32)r->sample_loop_high << 16 | r->sample_loop_low) - 0x400000;
        double step = r->pitch / 4096.0 * CHIP_RATE / 44100;
        if (on && (!arc[v].key || hw_key_off >> v & 1)) {
            arc[v].pos = 0;
        }
        arc[v].key = on;
        if (!on) {
            continue;
        }
        if (same_pitch && step > 0) {
            step = rounded(step);
        }
        for (i = 0; i < PER_TICK; i++) {
            u32 p = start + (u32)arc[v].pos;
            double s;
            if (p >= end) {
                if (!(r->sample_loop_enable & 1) || loop >= end) {
                    break;
                }
                arc[v].pos -= end - loop;
                p = start + (u32)arc[v].pos;
            }
            s = rom_s8(p);
            if (smooth) {
                u32 q = p + 1 < end ? p + 1 : loop < end ? loop : 0;
                s += ((q ? rom_s8(q) : 0) - s) * (arc[v].pos - floor(arc[v].pos));
            }
            out[i][0] += s * (s16)r->volume_left / (128.0 * 32768);
            out[i][1] += s * (s16)r->volume_right / (128.0 * 32768);
            arc[v].pos += step;
        }
    }
}

/* ---- the AICA */
static u8 ram[SOUND_RAM];
static u32 reg[64][32];
static struct { s32 playing; double pos; } ch[64];

void sb_load(u32 at, const u8* src, u32 bytes) {
    if (at + bytes > SOUND_RAM || at & 3 || bytes & 3) {
        plat_fatal("sb_load");
    }
    memcpy(ram + at, src, bytes);
}

s32 sb_keyed(u32 channel) {
    return 1;
}

void sb_settle(void) {
}

static unsigned long long now_us;
u32 sb_time(void) {
    return now_us;
}

void sb_write(u32 c, u32 r, u32 v) {
    u32 i;
    reg[c][r / 4] = v & 0xFFFF & (r == 0 ? 0x7FFF : 0xFFFF);
    if (r == 0 && v & 0x8000) {
        for (i = 0; i < 64; i++) {
            if (!(reg[i][0] & 0x4000)) {
                ch[i].playing = 0;
            } else if (!ch[i].playing) {        /* also one whose sample has ended */
                ch[i].playing = 1;
                ch[i].pos = 0;
            }
        }
    }
}

static void aica(float (*out)[2]) {
    u32 c, i;
    for (c = 0; c < 64; c++) {
        u32* r = reg[c], at = (r[0] & 0x7F) << 16 | r[1], lsa = r[2], lea = r[3];
        s32 oct = r[6] >> 11 & 15;
        double step = pow(2, oct & 8 ? oct - 16 : oct) * (1 + (r[6] & 1023) / 1024.0), g = pow(2, -((double)(r[10] >> 8) - SOUND_QUIET) / 16);
        for (i = 0; i < PER_TICK && ch[c].playing; i++) {
            u32 p = ch[c].pos;
            double f = ch[c].pos - p, s;
            if (p >= lea) {
                if (!(r[0] & 0x200)) {
                    ch[c].playing = 0;
                    break;
                }
                ch[c].pos -= lea - lsa;
                p = ch[c].pos;
            }
            s = (s8)ram[at + p] + ((s8)ram[at + p + 1] - (s8)ram[at + p]) * f;
            out[i][(r[9] & 0x1F) == 0x0F] += s / 128 * g;
            ch[c].pos += step;
        }
    }
}

/* ---- both */
static FILE* wav[2];
static u32 frames, clipped[2];
static double err, sig, peak[2];
static u32 level_hist[64];

static void wav_header(FILE* f, u32 n) {
    u32 h[11] = { 0x46464952, 36 + n * 4, 0x45564157, 0x20746D66, 16, 0x20001, 44100, 44100 * 4, 0x100004, 0x61746164, n * 4 };
    rewind(f);
    fwrite(h, 1, 44, f);
}

void sbench_open(const char* dir) {
    char name[300];
    s32 i;
    smooth = getenv("NEAREST") == 0;
    same_pitch = getenv("SAMEPITCH") != 0;
    for (i = 0; dir && i < 2; i++) {
        snprintf(name, sizeof(name), "%s/%s.wav", dir, i ? "aica" : "arcade");
        wav[i] = fopen(name, "wb");
        wav_header(wav[i], 0);
    }
}

void sbench_tick(void) {
    float mix[2][PER_TICK][2];
    double e[2] = { 0, 0 };
    s32 i, k, c;
    memset(mix, 0, sizeof(mix));
    now_us += 16667;
    arcade(mix[0]);
    sound_tick();
    aica(mix[1]);
    for (i = 0; i < PER_TICK; i++) {
        for (c = 0; c < 2; c++) {
            double d = mix[0][i][c] - mix[1][i][c];
            err += d * d;
            sig += mix[0][i][c] * mix[0][i][c];
            for (k = 0; k < 2; k++) {
                double a = fabs(mix[k][i][c]);
                e[k] += a * a;
                peak[k] = a > peak[k] ? a : peak[k];
                clipped[k] += a > 1;
            }
        }
    }
    e[0] = 10 * log10(e[0] / PER_TICK / 2 + 1e-12);
    e[1] = 10 * log10(e[1] / PER_TICK / 2 + 1e-12);
    if (e[0] > -50 || e[1] > -50) {     /* loudness of each tick, in steps of 0.25 dB */
        i = fabs(e[0] - e[1]) * 4;
        level_hist[i > 63 ? 63 : i]++;
        if (i > 15 && getenv("SLOG")) {
            fprintf(stderr, "SL %u arcade %.1f dB aica %.1f dB key %04x\n", hw_frame, e[0], e[1], *(u16*)SOUND_KEY_ON);
        }
    }
    for (k = 0; k < 2; k++) {
        for (i = 0; wav[k] && i < PER_TICK; i++) {
            s16 s[2];
            for (c = 0; c < 2; c++) {
                double v = mix[k][i][c] * 32767;
                s[c] = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
            }
            fwrite(s, 2, 2, wav[k]);
        }
    }
    frames += PER_TICK;
}

void sbench_report(void) {
    u32 i, n = 0, all = 0, p50 = 0, p99 = 0;
    for (i = 0; i < 64; i++) {
        all += level_hist[i];
    }
    for (i = 0; i < 64; i++) {
        n += level_hist[i];
        if (!p50 && n * 2 >= all) p50 = i + 1;
        if (!p99 && n * 100ull >= all * 99ull) p99 = i + 1;
    }
    fprintf(stderr,
            "SOUND ticks with sound %u; loudness within %.2f dB in half of them, %.2f dB in 99%%, over 4 dB in %u; error %.1f dB below the signal; "
            "peaks %.2f %.2f, clipped %u %u; loads %u (%u KB) evictions %u late %u unknown %u lost %u; store %u KB, brought %u, at most %u bytes in a tick\n",
            all, p50 / 4.0, p99 / 4.0, ({ for (n = 0, i = 16; i < 64; i++) n += level_hist[i]; n; }), 10 * log10(sig / (err + 1e-9)), peak[0], peak[1], clipped[0], clipped[1],
            sound_stats.loads, sound_stats.bytes >> 10, sound_stats.evictions, sound_stats.late, sound_stats.unknown, sound_stats.lost, sound_stats.stored >> 10, sound_stats.brought, sound_stats.copy_bytes);
    for (i = 0; i < 2; i++) {
        if (wav[i]) {
            wav_header(wav[i], frames);
            fclose(wav[i]);
        }
    }
}
