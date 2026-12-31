/*
 * HOST.C  the game on a Linux PC, without a screen: a test bench
 *
 *     game <frames> [-i script] [-d dir from to] [-g gfx.bin [-q] [-w dir] [-a] [-p dir step from to] [-s]] [-m prefix from to]
 *
 * Prints one line per frame: the state numbers and a checksum of each video RAM taken as 16-bit words, so that a
 * big-endian and a little-endian build give the same text. -d writes the RAMs of a range of frames (big-endian words).
 * -i: lines "frame p1 p2 system p34" (hex but the frame, pressed bits set: the four input words), each valid until the next. -g: the graphics
 * SIMMs, so that colours and pictures work: -p writes a picture every step frames, -q also draws with
 * video.c and compares, -a reads the disc ahead
 * (load.c; needs -q and -w), -w also plays with
 * sound.c, compares and writes arcade.wav and aica.wav, -s says what each frame and transfer uses.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <ucontext.h>
#include <unistd.h>

#undef EOF
#include "structs.h"
#include "work.h"
#include "hw.h"
#include "soft.h"
#include "video.h"
#include "sound.h"
#include "load.h"
#include "train.h"

static u32 frames_wanted;
static FILE* script;
static u32 script_at[5] = { 0xFFFFFFFF };
static const char* dump_dir;
static u32 dump_from, dump_to;
static s32 has_rom, stats, quads, sound, ahead;
void sbench_open(const char* dir);
void sbench_tick(void);
void sbench_report(void);
static const char* pic_dir;
static u32 pic_step, pic_from, pic_to;
static u32 dma_sum = 1, dma_count;

static ucontext_t contexts[9], *running = &contexts[8];

void task_switch(u32* save, u32 to) {
    ucontext_t* from = running;
    *save = (u32)from;
    running = (ucontext_t*)to;
    swapcontext(from, running);
}

u32 task_stack_make(u8* top, void (*start)(void)) {
    static u8* tops[8];
    s32 i;
    for (i = 0; tops[i] != 0 && tops[i] != top; i++) {
    }
    tops[i] = top;
    getcontext(&contexts[i]);
    contexts[i].uc_stack.ss_sp = top - (TASK_STACK - 64);
    contexts[i].uc_stack.ss_size = TASK_STACK - 64;
    contexts[i].uc_link = 0;
    makecontext(&contexts[i], start, 0);
    return (u32)&contexts[i];
}

static u32 mix(u32 h, u32 v) {
    return (h ^ v) * 16777619u;
}

static u32 sum16(const u8* ram, u32 bytes) {
    const u16* p = (const u16*)ram;
    u32 h = 2166136261u;
    for (bytes /= 2; bytes; bytes--) {
        h = mix(h, *p++);
    }
    return h;
}

static void dump(const char* name, const u8* ram, u32 bytes) {
    static u8 be[0x80000];
    char path[256];
    FILE* f;
    u32 i;
    for (i = 0; i < bytes; i += 2) {
        u16 v = *(const u16*)(ram + i);
        be[i] = v >> 8;
        be[i + 1] = v;
    }
    snprintf(path, sizeof(path), "%s/%05u.%s", dump_dir, hw_frame, name);
    f = fopen(path, "wb");
    if (!f) {
        plat_fatal(path);
    }
    fwrite(be, 1, bytes, f);
    fclose(f);
}

void plat_fatal(const char* why) {
    fflush(stdout);
    fprintf(stderr, "FATAL at frame %u: %s (caller %p)\n", hw_frame, why, __builtin_return_address(0));
    abort();
}

void plat_warn(const char* what, u32 value) {
    fprintf(stderr, "frame %u: %s (%x)\n", hw_frame, what, value);
}

static void on_signal(int sig) {
    static const char m[] = "SIGNAL (last frame above)\n";
    fflush(stdout);
    write(2, m, sizeof(m) - 1);
    signal(sig, SIG_DFL);
    raise(sig);
}

/* the name without its folders; the files of this one are compiled with none */
static const char* source(const char* path) {
    const char* slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

/* what -fsanitize=bounds calls (HOST=san): each place and index once */
typedef struct {
    const char* file;
    u32 line, col;
    struct { u16 kind, info; char name[]; } *array, *index;
} BOUNDS;
void __ubsan_handle_out_of_bounds(BOUNDS* at, u32 index) {
    static u32 seen[4096][2], n;
    u32 i;
    for (i = 0; i < n; i++) {
        if (seen[i][0] == (u32)at && seen[i][1] == index) {
            return;
        }
    }
    if (n < 4096) {
        seen[n][0] = (u32)at;
        seen[n++][1] = index;
        fprintf(stderr, "BOUNDS %s:%u:%u %s index %d frame %u\n", source(at->file), at->line, at->col, at->array->name, index,
                hw_frame);
    }
}

/* what -fsanitize=alignment calls: each unaligned access once. x86 allows them, the SH-4 stops at them */
typedef struct {
    const char* file;
    u32 line, col;
    void* type;
    u8 log_align, kind;
} MISMATCH;
void __ubsan_handle_type_mismatch_v1(MISMATCH* at, u32 address) {
    static u32 seen[4096], n;
    u32 i;
    if (!address || !(address & ((1u << at->log_align) - 1))) {
        return;                         /* a null pointer: the game reads the BIOS through them */
    }
    for (i = 0; i < n; i++) {
        if (seen[i] == (u32)at) {
            return;
        }
    }
    if (n < 4096) {
        seen[n++] = (u32)at;
        fprintf(stderr, "UNALIGNED %s:%u:%u %u bytes at %x frame %u\n", at->file, at->line, at->col, 1u << at->log_align, address, hw_frame);
    }
}

/* PGLOG=1: which pages of graphics each scene uses, the codes of its sounds (C), and which are
 * read while the game waits, for tools/pages.py */
static s32 trace_on, trace_ahead;
void plat_trace(s32 kind, u32 n) {
    static u32 last[8192];
    if (!trace_on || trace_ahead) {
        return;
    }
    if (kind == 'U') {
        u32 was = last[n];
        last[n] = hw_frame + 1;
        if (was && hw_frame + 1 - was < 30) {
            return;
        }
    }
    fprintf(stderr, "PG %c %u %u G%d.%d.%d stage %d.%d bonus %d end %d char %d %d\n", kind, hw_frame, n, G_No0, G_No1, G_No2, bg_w.stage, bg_w.area,
            Bonus_Type, End_PL, My_char[0], My_char[1]);
}

void hw_sound_code(u32 code) {
    plat_trace('C', code);
    if (sound) {
        sound_code(code);
    }
}

void plat_sound(void) {
    if (sound) {
        sbench_tick();
    }
    hw_key_off = 0;
}

void plat_fighter(u32 group) {
    if (sound) {
        sound_fighter(group);
    }
    if (quads) {
        video_fighter(group);
    }
}

static const char* cg_file;
void plat_cg_read(u32 ofs, void* dst, u32 bytes) {
    static FILE* f;
    if (!f && !(f = fopen(cg_file, "rb"))) {
        plat_fatal("no cgchar file next to the program");
    }
    fseek(f, ofs, SEEK_SET);
    if (fread(dst, 1, bytes, f) != bytes) {
        plat_fatal("cgchar file too short");
    }
    plat_trace('R', 2048 + ofs / 0x8000);
    if (getenv("CGLOG")) {
        fprintf(stderr, "CG frame %u page %u\n", hw_frame, ofs / 0x8000);
    }
}

/* the disc, as if it took a frame for each 32 KB */
static JOB reading;
static u32 ready_at, waited;

void lb_start(const JOB* job) {
    reading = *job;
    ready_at = hw_frame + job->count;
}

s32 lb_done(void) {
    return hw_frame >= ready_at;
}

void lb_wait(void) {
    u32 i;
    if (hw_frame < ready_at) {
        waited++;
        plat_trace('R', reading.page);
    }
    trace_ahead = 1;
    for (i = 0; i < reading.count; i++) {
        if (reading.file == FILE_GFX) {
            vb_page_read(reading.page + i, 1, &reading.to[i]);
        } else {
            plat_cg_read((reading.page + i) * GFX_PAGE, reading.to[i], GFX_PAGE);
        }
    }
    trace_ahead = 0;
}

static u32 gates, gate_readings;

/* TIGHT=n: only n tiles are unpacked in a frame, as when the console is short of time */
int plat_controls_late;         /* LATEPAD=1 */
void plat_controls(void) {
}

s32 plat_time_up(void) {
    static u32 frame, count;
    static s32 tight = -1;
    if (tight < 0) {
        tight = getenv("TIGHT") ? atoi(getenv("TIGHT")) : 0;
    }
    if (frame != hw_frame) {
        frame = hw_frame;
        count = 0;
    }
    return tight && ++count > tight;
}

void plat_vblank_wait(void) {
}

void plat_loading(u32 readings) {
    if (readings == 0) {
        gates++;
    }
    gate_readings++;
    if (getenv("PGLOG")) {
        fprintf(stderr, "GATE %u G%d.%d reading %u\n", hw_frame, G_No0, G_No1, readings);
    }
}

void plat_chr_dma(u32 ctrl, u32 dst, u32 src) {
    dma_sum = mix(mix(mix(dma_sum, ctrl), dst), src);
    dma_count++;
    if (has_rom) {
        u32 n = soft_chr_dma(ctrl, dst, src);
        if (quads) {
            video_chr_dma(ctrl, dst, src);
        }
        if (stats) {
            fprintf(stderr, "CD %u cmd%u src %07x dst %06x tiles %u packed %u\n", hw_frame, ctrl >> 21 & 7, src, dst << 3, ((ctrl & 0x1FFFFF) + 32) >> 5, n);
        }
    }
}

/* fade: per channel, bit 6 on, bit 5 towards white, bits 0-4 the level */
void plat_color_dma(u32 src, u32 dst, u32 count, u32 fade) {
    dma_sum = mix(mix(mix(mix(dma_sum, src), dst), count), fade);
    dma_count++;
    if (has_rom) {
        soft_color_dma(src, dst, count, fade);
        if (quads) {
            static u8 want[sizeof(hw_color_ram)];
            memcpy(want, hw_color_ram, sizeof(want));
            for (u32 i = 0; i < count; i++) {
                ((u16*)hw_color_ram)[(dst + i) & 0x1FFFF] = 0x1234;
            }
            video_color_dma(src, dst, count, fade);
            if (memcmp(want, hw_color_ram, sizeof(want))) {
                plat_fatal("video.c's colour DMA differs");
            }
        }
        if (stats) {
            fprintf(stderr, "PD %u src %07x dst %05x colours %u fade %06x\n", hw_frame, src, dst, count, fade);
        }
    }
}

/* -m prefix from to: the whole of .data and .bss after each of these frames, for ramdiff.py */
static const char* ram_prefix;
static u32 ram_from, ram_to;
static void ram_dump(void) {
    extern char __data_start[], _end[];
    char name[300];
    FILE* f;
    snprintf(name, sizeof(name), "%s%05u.ram", ram_prefix, hw_frame);
    f = fopen(name, "wb");
    fwrite(__data_start, 1, _end - __data_start, f);
    fclose(f);
}

/* -c file: what tools/mamecmp.py compares with the arcade in MAME, after each frame (big-endian build) */
static FILE* cmp_file;
static u32 crc32(const u8* p, u32 bytes) {
    static u32 tbl[256];
    u32 c = ~0u, i, k;
    if (!tbl[1]) {
        for (i = 0; i < 256; i++) {
            for (tbl[i] = i, k = 0; k < 8; k++) {
                tbl[i] = tbl[i] >> 1 ^ (tbl[i] & 1 ? 0xEDB88320 : 0);
            }
        }
    }
    while (bytes--) {
        c = tbl[(c ^ *p++) & 255] ^ c >> 8;
    }
    return ~c;
}

static void cmp_write(void) {
    extern u32 system_timer;
    u32 h[7] = { hw_frame, system_timer, crc32(hw_sprite_ram, sizeof(hw_sprite_ram)), crc32(hw_color_ram, sizeof(hw_color_ram)),
                 crc32(hw_ss_ram, sizeof(hw_ss_ram)), sizeof(plw), 0 };
    s16 g[8] = { G_No0, G_No1, G_No2, G_No3, Random_ix16_com, Random_ix32_com, Random_ix16_ex_com, Random_ix32_ex_com };
    fwrite(h, 1, sizeof(h), cmp_file);
    fwrite(g, 1, sizeof(g), cmp_file);
    fwrite(plw, 1, sizeof(plw), cmp_file);
    fwrite(hw_sound_reg, 1, 0x200, cmp_file);
}

/* -l "tick:task ...": end the frame inside these ticks, as mamecmp.py says that the arcade did */
static const char* late;
s32 plat_late(s32 task) {
    u32 tick;
    s32 t, used;
    if (late && sscanf(late, "%u:%d%n", &tick, &t, &used) == 2 && tick == hw_frame && t == task) {
        late += used;
        return 1;
    }
    return 0;
}

u32 vbench_sum(void);
void vbench_save(const char* name);
extern u32 overlay;
static u32 bad_count, frozen;
void plat_frame(void) {
    static u32 p1, p2, sys, kicks;
    alarm(30);       /* a frame that never ends; the PC may stop for some seconds by itself */
    printf("%u G%d.%d.%d.%d dma%u:%08x spr%08x col%08x ss%08x vid%08x snd%08x\n", hw_frame, G_No0, G_No1, G_No2, G_No3, dma_count, dma_sum,
           sum16(hw_sprite_ram, sizeof(hw_sprite_ram)), sum16(hw_color_ram, sizeof(hw_color_ram)),
           sum16(hw_ss_ram, sizeof(hw_ss_ram)), sum16(hw_video_reg, sizeof(hw_video_reg)), sum16(hw_sound_reg, 0x202));
    if (dump_dir && hw_frame >= dump_from && hw_frame <= dump_to) {
        dump("spr", hw_sprite_ram, sizeof(hw_sprite_ram));
        dump("col", hw_color_ram, sizeof(hw_color_ram));
        dump("ss", hw_ss_ram, sizeof(hw_ss_ram));
        dump("vid", hw_video_reg, sizeof(hw_video_reg));
        dump("ssr", hw_ss_reg, sizeof(hw_ss_reg));
    }
    if (has_rom && hw_frame >= pic_from && hw_frame <= pic_to) {
        char name[300];
        s32 want = pic_dir && hw_frame % pic_step == 0;
        snprintf(name, sizeof(name), "%s/%05u.ppm", pic_dir, hw_frame);
        if (want || stats || quads == 1) {
            soft_draw(want ? name : 0, stats);
        }
        if (quads) {
            u32 any, far;
            char bad[300];
            u32 loads = video_stats.page_loads, backs = video_stats.page_backs, scanned = video_stats.scanned;
            while (!video_draw()) {
                if (quads != 1) {       /* as on the console: the picture before stays */
                    frozen++;
                    if (getenv("PGLOG")) {
                        fprintf(stderr, "FROZEN %u G%d.%d.%d char %d %d\n", hw_frame, G_No0, G_No1, G_No2, My_char[0], My_char[1]);
                    }
                    break;
                }
                load_wait();
                load_poll();
            }
            snprintf(bad, sizeof(bad), "%s/%05u-bad.ppm", pic_dir, hw_frame);
            if (quads == 1) {
                vbench_compare(soft_out, &any, &far, 0);
            } else {
                any = far = 0;
            }
            if (far && pic_dir && ++bad_count <= 12) {
                soft_draw(name, 0);
                vbench_compare(soft_out, &any, &far, bad);
            }
            if (train_on && want) {
                vbench_save(name);
            }
            if (train_on) {
                static u32 most;
                static int seen[8];
                extern int train_seen[8];
                if (memcmp(seen, train_seen, sizeof(seen))) {
                    memcpy(seen, train_seen, sizeof(seen));
                    fprintf(stderr, "TRAIN %u move %d/%d/%d advantage %d; hit %d guarded %d parried %d escaped %d\n", hw_frame, seen[0], seen[1], seen[2], seen[3], seen[4], seen[5], seen[6], seen[7]);
                }
                if (overlay > most) {
                    most = overlay;
                    fprintf(stderr, "OVERLAY %u quads at %u\n", most, hw_frame);
                }
            }
            if (getenv("PICSUM")) {
                fprintf(stderr, "PIC %u %08x\n", hw_frame, vbench_sum());
            }
            fprintf(stderr, "VD %u G%d.%d.%d.%d differ %u far %u quads %u tiles %u unpacked %u palettes %u loads %u backs %u scanned %u looks %u promoted %u evictions %u lost %u hidden %u\n", hw_frame,
                    G_No0, G_No1, G_No2, G_No3, any, far, video_stats.quads, video_stats.tiles, video_stats.unpacked, video_stats.palettes, loads, backs,
                    scanned, video_stats.looks, video_stats.promoted, video_stats.atlas_evictions, video_stats.lost, video_stats.hidden);
            video_stats.page_loads = video_stats.page_backs = video_stats.scanned = video_stats.looks = video_stats.promoted = 0;
        }
    }
    if (cmp_file) {
        cmp_write();
    }
    force_frame();
    if (ram_prefix && hw_frame >= ram_from && hw_frame <= ram_to) {
        ram_dump();
    }
    if (ahead) {
        u32 n;
        for (n = 0; n < 10 && video_idle(); n++) {
        }
        load_gate();
        load_poll();
    }
    if (hw_frame >= frames_wanted) {
        fflush(stdout);
        if (sound) {
            sbench_report();
            fflush(0);
        }
        _exit(0);
    }
    while (script) {
        if (script_at[0] == 0xFFFFFFFF &&
            fscanf(script, "%u %x %x %x %x", &script_at[0], &script_at[1], &script_at[2], &script_at[3], &script_at[4]) != 5) {
            script = 0;
            break;
        }
        if (script_at[0] > hw_frame) {
            break;
        }
        p1 = script_at[1];
        p2 = script_at[2];
        sys = script_at[3];
        kicks = script_at[4];
        script_at[0] = 0xFFFFFFFF;
    }
    if (force_hands_off) {
        p1 = p2 = sys = kicks = 0;
    }
    if (getenv("PADGONE")) {            /* the pad of player 1 goes in this frame, for two seconds */
        u32 at = atoi(getenv("PADGONE"));
        pads_gone = hw_frame >= at && hw_frame < at + 120;
    }
    if (tour_mode == 4) {
        show_frame((u16*)hw_io_reg);
        train_controls((u16*)hw_io_reg);
        return;
    }
    if (tour_mode) {
        tour_frame((u16*)hw_io_reg);
        return;
    }
    ((u16*)hw_io_reg)[0] = ~sys;
    ((u16*)hw_io_reg)[1] = ~(p2 << 8 | p1);
    ((u16*)hw_io_reg)[2] = ~kicks;
    train_controls((u16*)hw_io_reg);
}

int main(int argc, char** argv) {
    int i;
    static char path[300];
    snprintf(path, sizeof(path) - 20, "%s", argv[0]);
    strcpy(strrchr(path, '/') + 1, CGCHAR);
    cg_file = path;
    frames_wanted = argc > 1 ? atoi(argv[1]) : 600;
    for (i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "-m")) {
            ram_prefix = argv[++i];
            ram_from = atoi(argv[++i]);
            ram_to = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "-i")) {
            script = fopen(argv[++i], "r");
        } else if (!strcmp(argv[i], "-g")) {
            soft_open(argv[++i]);
            has_rom = 1;
            pic_to = ~0u;
        } else if (!strcmp(argv[i], "-c")) {
            cmp_file = fopen(argv[++i], "wb");
        } else if (!strcmp(argv[i], "-f")) {
            force_fight = atoi(argv[++i]);
            force_ending = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "-t")) {       /* ticks that the arcade had spent before: the random numbers start from the timer */
            extern u32 system_timer;
            system_timer = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "-l")) {
            late = argv[++i];
        } else if (!strcmp(argv[i], "-a")) {
            ahead = 1;
        } else if (!strcmp(argv[i], "-w")) {
            sbench_open(argv[++i]);
            sound = 1;
        } else if (!strcmp(argv[i], "-q")) {
            quads = 1;
        } else if (!strcmp(argv[i], "-Q")) {     /* the same without comparing, faster */
            quads = 2;
        } else if (!strcmp(argv[i], "-s")) {
            stats = 1;
        } else if (!strcmp(argv[i], "-p")) {
            pic_dir = argv[++i];
            pic_step = atoi(argv[++i]);
            pic_from = atoi(argv[++i]);
            pic_to = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "-d")) {
            dump_dir = argv[++i];
            dump_from = atoi(argv[++i]);
            dump_to = atoi(argv[++i]);
        }
    }
    trace_on = getenv("PGLOG") != 0;
    strips_off = getenv("WHOLE") != 0;
    if (getenv("PACKED")) {             /* pages of packed tiles a match may keep; "all": every fighter's, plan or no plan */
        packed_budget = atoi(getenv("PACKED"));
        if (!strcmp(getenv("PACKED"), "all")) {
            packed_budget = 100000;
            packed_on = 0x1FFFFF;
            packed_changed();
        }
    }
    if (getenv("STAGEB")) {
        extern u32 stage_budget;
        stage_budget = atoi(getenv("STAGEB"));
    }
    plat_controls_late = getenv("LATEPAD") != 0;
    spares = getenv("SPARES") ? atoi(getenv("SPARES")) : GFX_SPARE;        /* 64: as with 480 lines */
    if (getenv("TOUR")) {                /* and FROM=n: from that match on */
        tour_begin(atoi(getenv("TOUR")));
        if (tour_mode == 4) {
            train_begin(1);
        }
        tour_match = getenv("FROM") ? atoi(getenv("FROM")) : 0;
        tour_arts = getenv("ARTS") ? atoi(getenv("ARTS")) : 0;
    }
    if (getenv("TRAIN")) {              /* with EVENT, the special event */
                    /* the training mode; "5:3 6:1" sets options, as numbered in train.c */
        const char* s = getenv("TRAIN");
        int o, v, used;
        train_begin(getenv("SURVIVAL") ? TRAIN_SURVIVAL : getenv("EVENT") ? TRAIN_EVENT : 1);
        while (sscanf(s, "%d:%d%n", &o, &v, &used) == 2) {
            train_option(o, v);
            s += used;
        }
    }
    if (getenv("STAGE")) {
        force_stage = atoi(getenv("STAGE"));
    }
    if (getenv("PAIR")) {
        sscanf(getenv("PAIR"), "%d,%d", &force_pair[0], &force_pair[1]);
    }
    if (getenv("SUPER")) {
        force_super = atoi(getenv("SUPER"));
    }
    if (getenv("KO")) {
        force_ko = atoi(getenv("KO"));
    }
    if (getenv("SOUNDCUT")) {           /* KB less of sound RAM */
        sound_ram_end -= atoi(getenv("SOUNDCUT")) * 1024;
    }
    signal(SIGSEGV, on_signal);
    signal(SIGFPE, on_signal);
    signal(SIGALRM, on_signal);
    alarm(30);
    video_init();
    if (sound) {
        sound_start();
    }
    hw_init();
    reset_entry();
    return 0;
}

s32 plat_keep(const s8* options, u32 best) {
    fprintf(stderr, "KEEP %s best %u at %u\n", options ? "options" : "-", best, hw_frame);
    return 1;
}

void plat_home(void) {
    fprintf(stderr, "HOME %u\n", hw_frame);
    exit(0);
}
