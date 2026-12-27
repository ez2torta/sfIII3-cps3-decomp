/* pvrbench.c: how long the PowerVR takes to draw what the port draws, in each of the ways it could draw it. Meant for
 * the console: an emulator's times mean nothing. It runs the cases one after the other and leaves a table on the screen.
 * No game data: the tiles are made up here. */
#include <kos.h>
#include <dc/biosfont.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int32_t s32;

#define ATLASES 8
#define VQ_SIZE (2048 + 65536)
#define DIRECT_SIZE (256 * 256 * 2)
#define COLS 24                         /* 384 x 224 in tiles of 16 */
#define ROWS 14
#define LAYERS 3                        /* about the 1000 quads of a fight */
#define FRAMES 120
#define SKIP 20

enum { EMPTY, ONE_QUAD, TILES };
typedef struct {
    s32 what, direct, split, wide;      /* 16 bit texture; solid tiles in the opaque list; 1280 across */
    float ms, max, fps;
} CASE;

static CASE cases[] = {
    { EMPTY, 0, 0, 1 },    { EMPTY, 0, 0, 0 },    { ONE_QUAD, 0, 0, 1 }, { ONE_QUAD, 0, 0, 0 },
    { TILES, 0, 0, 1 },    { TILES, 1, 0, 1 },    { TILES, 0, 1, 1 },    { TILES, 1, 1, 1 },
    { TILES, 0, 0, 0 },    { TILES, 1, 0, 0 },    { TILES, 0, 1, 0 },    { TILES, 1, 1, 0 },
};
#define CASES ((s32)(sizeof(cases) / sizeof(cases[0])))

static pvr_ptr_t vq_mem, direct_mem;
static pvr_dr_state_t dr;

static u32 twiddled(u32 x, u32 y) {
    u32 b, n = 0;
    for (b = 0; b < 8; b++) {
        n |= (y >> b & 1) << (2 * b) | (x >> b & 1) << (2 * b + 1);
    }
    return n;
}

/* 256 tiles of 16 x 16 in each atlas: the first half solid, the rest with a round shape and holes around it. The VQ one is
 * as the game's: 512 x 512 where each 2x2 block is one pixel, the code book a table of 256 colours. */
static void textures(void) {
    static u16 book[1024] __attribute__((aligned(32))), direct[256 * 256] __attribute__((aligned(32)));
    static u8 index[65536] __attribute__((aligned(32)));
    s32 a, i, x, y;
    for (a = 0; a < ATLASES; a++) {
        for (i = 0; i < 256; i++) {
            u16 c = i ? 0x8000 | ((i * 3 + a * 40) & 31) << 10 | ((i / 4 + a * 7) & 31) << 5 | ((i / 2) & 31) : 0;
            for (x = 0; x < 4; x++) {
                book[i * 4 + x] = c;
            }
        }
        for (y = 0; y < 256; y++) {
            for (x = 0; x < 256; x++) {
                s32 tile = y / 16 * 16 + x / 16, dx = 2 * (x & 15) - 15, dy = 2 * (y & 15) - 15;
                u32 at = twiddled(x, y), c = 1 + ((x * x + y * 3 + tile * 11) / 3) % 63 + 64 * (a & 3);
                if (tile >= 128 && dx * dx + dy * dy > 13 * 13) {
                    c = 0;
                }
                index[at] = c;
                direct[at] = book[c * 4];
            }
        }
        pvr_txr_load(book, (pvr_ptr_t)((u32)vq_mem + a * VQ_SIZE), 2048);
        pvr_txr_load(index, (pvr_ptr_t)((u32)vq_mem + a * VQ_SIZE + 2048), 65536);
        pvr_txr_load(direct, (pvr_ptr_t)((u32)direct_mem + a * DIRECT_SIZE), DIRECT_SIZE);
    }
}

static void start_pvr(s32 wide) {
    pvr_init_params_t params = { { PVR_BINSIZE_16, PVR_BINSIZE_0, PVR_BINSIZE_8, PVR_BINSIZE_0, PVR_BINSIZE_16 }, 384 * 1024, 0, wide, 0, 2, 0 };
    pvr_init(&params);
    vq_mem = pvr_mem_malloc(ATLASES * VQ_SIZE);
    direct_mem = pvr_mem_malloc(ATLASES * DIRECT_SIZE);
    if (!vq_mem || !direct_mem) {
        printf("no video memory\n");
        arch_exit();
    }
    textures();
}

static void header(pvr_list_t list, s32 a, s32 direct) {
    pvr_sprite_cxt_t cx;
    pvr_sprite_hdr_t hdr, *out;
    if (direct) {
        pvr_sprite_cxt_txr(&cx, list, PVR_TXRFMT_ARGB1555 | PVR_TXRFMT_TWIDDLED, 256, 256,
                           (pvr_ptr_t)((u32)direct_mem + a * DIRECT_SIZE), PVR_FILTER_NONE);
    } else {
        pvr_sprite_cxt_txr(&cx, list, PVR_TXRFMT_ARGB1555 | PVR_TXRFMT_VQ_ENABLE | PVR_TXRFMT_TWIDDLED, 512, 512,
                           (pvr_ptr_t)((u32)vq_mem + a * VQ_SIZE), PVR_FILTER_NONE);
    }
    cx.gen.culling = PVR_CULLING_NONE;
    pvr_sprite_compile(&hdr, &cx);
    out = (pvr_sprite_hdr_t*)pvr_dr_target(dr);
    *out = hdr;
    pvr_dr_commit(out);
}

static void quad(float l, float t, float r, float b, float z, float u0, float v0, float u1, float v1) {
    pvr_sprite_txr_t* v = (pvr_sprite_txr_t*)pvr_dr_target(dr);
    float* o;
    v->flags = PVR_CMD_VERTEX_EOL;
    v->ax = l; v->ay = b; v->az = z;
    v->bx = l; v->by = t; v->bz = z;
    v->cx = r;
    pvr_dr_commit(v);
    o = (float*)pvr_dr_target(dr);
    o[0] = t; o[1] = z; o[2] = r; o[3] = b;
    ((u32*)o)[4] = 0;
    ((u32*)o)[5] = PVR_PACK_16BIT_UV(u0, v1);
    ((u32*)o)[6] = PVR_PACK_16BIT_UV(u0, v0);
    ((u32*)o)[7] = PVR_PACK_16BIT_UV(u1, v0);
    pvr_dr_commit(o);
}

/* the tiles that go in one list. Layer 0 is solid, the two above it have holes, and are moved by part of a tile */
static void tiles(const CASE* c, pvr_list_t list) {
    const float tw = c->wide ? 50 : 25, th = 32, left = c->wide ? 40 : 20, top = 16;
    s32 layer, row, col, last = -1;
    for (layer = 0; layer < LAYERS; layer++) {
        s32 solid = layer == 0;
        if (c->split && solid != (list == PVR_LIST_OP_POLY)) {
            continue;
        }
        for (row = 0; row < ROWS; row++) {
            for (col = 0; col < COLS; col++) {
                s32 a = (col / 6 + row / 4 + layer * 3) % ATLASES;
                s32 tile = (col * 7 + row * 13 + layer) % 128 + (solid ? 0 : 128);
                float u = (tile % 16) / 16.0f, v = (tile / 16) / 16.0f;
                float x = left + col * tw + layer * tw / 3, y = top + row * th + layer * th / 3;
                if (a != last) {
                    header(list, a, c->direct);
                    last = a;
                }
                quad(x, y, x + tw, y + th, 1.0f + layer + col / 64.0f, u, v, u + 1 / 16.0f, v + 1 / 16.0f);
            }
        }
    }
}

static void run(CASE* c) {
    pvr_stats_t st;
    float sum = 0;
    uint64_t from = 0;
    s32 f;
    for (f = 0; f < FRAMES; f++) {
        pvr_wait_ready();
        if (f == SKIP) {
            from = timer_us_gettime64();
        } else if (f > SKIP) {
            float ms;
            pvr_get_stats(&st);
            ms = st.rnd_last_time / 1000000.0f;
            sum += ms;
            if (ms > c->max) {
                c->max = ms;
            }
        }
        pvr_scene_begin();
        if (c->what == TILES && c->split) {
            pvr_list_begin(PVR_LIST_OP_POLY);
            pvr_dr_init(&dr);
            tiles(c, PVR_LIST_OP_POLY);
            pvr_dr_finish();
            pvr_list_finish();
        }
        if (c->what != EMPTY) {
            pvr_list_begin(PVR_LIST_PT_POLY);
            pvr_dr_init(&dr);
            if (c->what == TILES) {
                tiles(c, PVR_LIST_PT_POLY);
            } else {
                header(PVR_LIST_PT_POLY, 0, 0);
                quad(100, 100, 150, 132, 2.0f, 0, 0, 1 / 16.0f, 1 / 16.0f);
            }
            pvr_dr_finish();
            pvr_list_finish();
        }
        pvr_scene_finish();
    }
    c->fps = (FRAMES - SKIP) * 1000000.0f / (timer_us_gettime64() - from);
    c->ms = sum / (FRAMES - SKIP - 1);
}

static void say(s32 row, const char* s) {
    bfont_draw_str(vram_s + 640 * (16 + 24 * row) + 20, 640, 1, s);
    printf("%s\n", s);
}

int main(void) {
    s32 i, wide = -1;
    char s[80];
    vid_set_mode(DM_640x480, PM_RGB565);
    for (i = 0; i < CASES; i++) {
        if (cases[i].wide != wide) {
            if (wide >= 0) {
                pvr_shutdown();
            }
            wide = cases[i].wide;
            vid_set_mode(DM_640x480, PM_RGB565);
            start_pvr(wide);
        }
        run(&cases[i]);
    }
    pvr_shutdown();
    vid_set_mode(DM_640x480, PM_RGB565);
    vid_clear(0, 0, 0);
    say(0, "PVRBENCH 1   ms de dibujo (max 16.6)");
    say(1, "caso       textura  listas ancho   ms   max fps");
    for (i = 0; i < CASES; i++) {
        CASE* c = &cases[i];
        snprintf(s, sizeof(s), "%2d %-8s %-7s %-6s %4d %5.1f %5.1f %3.0f", (int)i + 1,
                 c->what == EMPTY ? "nada" : c->what == ONE_QUAD ? "1 quad" : "tiles", c->what != TILES ? "-" : c->direct ? "16bit" : "VQ",
                 c->what == EMPTY ? "-" : c->split ? "OP+PT" : "PT", c->wide ? 1280 : 640, c->ms, c->max, c->fps);
        say(2 + i, s);
    }
    say(3 + CASES, "Listo: saca una foto de esta tabla.");
    for (;;) {
        thd_sleep(1000);
    }
}
