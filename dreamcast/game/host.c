/*
 * HOST.C  the game on a Linux PC, without a screen: a test bench
 *
 *     game <frames> [-i script] [-d dir from to] [-c colours.bin] [-m prefix from to]
 *
 * Prints one line per frame: the state numbers and a checksum of each video RAM taken as 16-bit words, so that a
 * big-endian and a little-endian build give the same text. -d writes the RAMs of a range of frames (big-endian words).
 * -i: lines "frame p1 p2 system p34" (hex but the frame, pressed bits set: the four input words), each valid until the next. -c: the graphics SIMMs, for the
 * colour DMA.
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

static u32 frames_wanted;
static FILE* script;
static u32 script_at[5] = { 0xFFFFFFFF };
static const char* dump_dir;
static u32 dump_from, dump_to;
static FILE* colours;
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
        fprintf(stderr, "BOUNDS %s:%u:%u %s index %d frame %u\n", strrchr(at->file, '/') + 1, at->line, at->col, at->array->name, index,
                hw_frame);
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
    if (getenv("CGLOG")) {
        fprintf(stderr, "CG frame %u page %u\n", hw_frame, ofs / 0x8000);
    }
}

void plat_vblank_wait(void) {
}

void plat_chr_dma(u32 ctrl, u32 dst, u32 src) {
    dma_sum = mix(mix(mix(dma_sum, ctrl), dst), src);
    dma_count++;
}

/* fade: per channel, bit 6 on, bit 5 towards white, bits 0-4 the level; not worked out yet, so a plain copy */
void plat_color_dma(u32 src, u32 dst, u32 count, u32 fade) {
    u8 be[2];
    dma_sum = mix(mix(mix(mix(dma_sum, src), dst), count), fade);
    dma_count++;
    if (colours) {
        fseek(colours, src * 2 - 0x400000, SEEK_SET);
        for (; count; count--, dst++) {
            if (fread(be, 1, 2, colours) == 2 && dst < 0x20000) {
                ((u16*)hw_color_ram)[dst] = be[0] << 8 | be[1];
            }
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

void plat_frame(void) {
    static u32 p1, p2, sys, kicks;
    alarm(5);        /* a frame that never ends */
    printf("%u G%d.%d.%d.%d dma%u:%08x spr%08x col%08x ss%08x vid%08x\n", hw_frame, G_No0, G_No1, G_No2, G_No3, dma_count, dma_sum,
           sum16(hw_sprite_ram, sizeof(hw_sprite_ram)), sum16(hw_color_ram, sizeof(hw_color_ram)),
           sum16(hw_ss_ram, sizeof(hw_ss_ram)), sum16(hw_video_reg, sizeof(hw_video_reg)));
    if (dump_dir && hw_frame >= dump_from && hw_frame <= dump_to) {
        dump("spr", hw_sprite_ram, sizeof(hw_sprite_ram));
        dump("col", hw_color_ram, sizeof(hw_color_ram));
        dump("ss", hw_ss_ram, sizeof(hw_ss_ram));
        dump("vid", hw_video_reg, sizeof(hw_video_reg));
        dump("ssr", hw_ss_reg, sizeof(hw_ss_reg));
    }
    if (ram_prefix && hw_frame >= ram_from && hw_frame <= ram_to) {
        ram_dump();
    }
    if (hw_frame >= frames_wanted) {
        fflush(stdout);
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
    ((u16*)hw_io_reg)[0] = ~sys;
    ((u16*)hw_io_reg)[1] = ~(p2 << 8 | p1);
    ((u16*)hw_io_reg)[2] = ~kicks;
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
        } else if (!strcmp(argv[i], "-c")) {
            colours = fopen(argv[++i], "rb");
        } else if (!strcmp(argv[i], "-d")) {
            dump_dir = argv[++i];
            dump_from = atoi(argv[++i]);
            dump_to = atoi(argv[++i]);
        }
    }
    signal(SIGSEGV, on_signal);
    signal(SIGFPE, on_signal);
    signal(SIGALRM, on_signal);
    alarm(5);
    hw_init();
    reset_entry();
    return 0;
}
