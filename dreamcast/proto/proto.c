/*
 * proto.c  Dreamcast graphics prototype
 *
 * Measures the port's biggest risk: two fighters whose patterns stay in main RAM in the arcade ROM's own
 * compressed form and are unpacked into video RAM as they are shown, over a full stage. It checks every
 * pattern against the asset tool's checksum, then times the worst case (a new pattern for both fighters on
 * every frame) and goes on at a normal animation rate.
 */
#include <kos.h>
#include <dc/pvr.h>
#include <dc/sq.h>
#include <dc/biosfont.h>
#include <stdio.h>
#include <malloc.h>
#include <stdint.h>

KOS_INIT_FLAGS(INIT_DEFAULT);

#define SCR_W 384
#define SCR_H 224
#define SLOTS 3                 /* patterns kept per fighter: shown, being drawn, being loaded */
#define SLOT_TILES 128

typedef struct { uint32_t src; uint16_t tiles, first; } CHUNK;
typedef struct { uint16_t tile, col; int16_t x, y; uint8_t w, h; uint16_t pad; } CELL;
typedef struct {
    uint16_t cg; int16_t x, y; uint16_t tiles;
    uint32_t dict, crc;
    uint16_t chunks, cells;
    CHUNK chunk[];
} POSE;
typedef struct { uint32_t count, table; uint16_t color[64]; } FIGHTER;
typedef struct { char magic[4]; uint32_t size, streams, stream_size; FIGHTER f[2]; uint32_t cell[16]; } FILE_HEAD;

extern const uint8_t proto_data[];
static const FILE_HEAD *hd;
static const uint8_t *streams;
static pvr_ptr_t slot_mem[2][SLOTS];
static pvr_ptr_t cell_mem[16];
static uint8_t twid[256];
static uint32_t crc_tbl[256];
static uint8_t tile_buf[256 * SLOT_TILES] __attribute__((aligned(32)));

static const POSE *pose(int f, int n) {
    const uint32_t *t = (const uint32_t *)(proto_data + hd->f[f].table);
    return (const POSE *)(proto_data + t[n]);
}
static const CELL *pose_cells(const POSE *p) { return (const CELL *)&p->chunk[p->chunks]; }
static const uint16_t *pose_map(const POSE *p) { return (const uint16_t *)(pose_cells(p) + p->cells); }

/* the character DMA's 6 bit format: codes 80-FF are pairs from the dictionary, 40-7F repeat the last pixel */
static void unpack6(const uint8_t *s, const uint8_t *dict, uint8_t *d, uint32_t n) {
    uint8_t *end = d + n;
    uint32_t last = 0;
    while (d < end) {
        uint32_t c = *s++, second = 0x100;
        if (c & 0x80) {
            const uint8_t *e = dict + (c & 0x7F) * 2;
            c = e[0];
            second = e[1];
        }
        for (;;) {
            if (c & 0x40) {
                uint32_t run = (c & 0x3F) + 1;
                if (run > (uint32_t)(end - d)) run = end - d;
                do *d++ = last; while (--run);
            } else {
                *d++ = last = c & 0x3F;
            }
            if (second == 0x100 || d >= end) break;
            c = second;
            second = 0x100;
        }
    }
}

/* one linear 16x16 tile to video RAM in PowerVR order, through the store queues */
static void put_tile(const uint8_t *s, uint32_t vram, uint32_t bank) {
    const uint8_t *t = twid;
    uint32_t *q = sq_lock((void *)(0x11000000 | (vram & 0x7FFFFF)));
    for (int line = 0; line < 8; line++) {
        for (int i = 0; i < 8; i++, t += 4)
            q[i] = (s[t[0]] | s[t[1]] << 8 | s[t[2]] << 16 | s[t[3]] << 24) | bank;
        sq_flush(q);
        q += 8;
    }
    sq_unlock();
}

static void load_pose(int f, const POSE *p, pvr_ptr_t dst) {
    const uint16_t *map = pose_map(p);
    for (int i = 0; i < p->chunks; i++) {
        const CHUNK *c = &p->chunk[i];
        unpack6(streams + c->src, streams + p->dict, tile_buf, c->tiles * 256);
        for (int t = 0; t < c->tiles; t++) {
            uint32_t to = map[c->first + t];
            if (to != 0xFFFF) put_tile(tile_buf + t * 256, (uint32_t)dst + to * 256, f * 0x40404040u);
        }
    }
}

static int verify(int f) {
    int bad = 0;
    for (uint32_t n = 0; n < hd->f[f].count; n++) {
        const POSE *p = pose(f, n);
        uint32_t crc = ~0u;
        for (int i = 0; i < p->chunks; i++) {
            uint32_t len = p->chunk[i].tiles * 256;
            unpack6(streams + p->chunk[i].src, streams + p->dict, tile_buf, len);
            for (uint32_t k = 0; k < len; k++) crc = crc_tbl[(crc ^ tile_buf[k]) & 255] ^ crc >> 8;
        }
        if (~crc != p->crc) bad++;
    }
    return bad;
}


static void quad(pvr_dr_state_t *dr, float x, float y, float w, float h, float z, int flip) {
    const float sx = 640.0f / SCR_W, sy = 480.0f / SCR_H;
    pvr_sprite_txr_t *v = (pvr_sprite_txr_t *)pvr_dr_target(*dr);
    float l = x * sx, t = y * sy, r = (x + w) * sx, b = (y + h) * sy;
    float u0 = flip ? 1.0f : 0.0f, u1 = 1.0f - u0;
    v->flags = PVR_CMD_VERTEX_EOL;
    v->ax = l; v->ay = b; v->az = z;
    v->bx = l; v->by = t; v->bz = z;
    v->cx = r;
    pvr_dr_commit(v);
    v = (pvr_sprite_txr_t *)pvr_dr_target(*dr);
    float *o = (float *)v;
    uint32_t *uo = (uint32_t *)v;
    o[0] = t; o[1] = z; o[2] = r; o[3] = b;
    uo[4] = 0;
    uo[5] = PVR_PACK_16BIT_UV(u0, 1.0f);
    uo[6] = PVR_PACK_16BIT_UV(u0, 0.0f);
    uo[7] = PVR_PACK_16BIT_UV(u1, 0.0f);
    pvr_dr_commit(v);
}

static void sprite_head(pvr_dr_state_t *dr, int list, int fmt, int w, int h, pvr_ptr_t tex) {
    pvr_sprite_cxt_t cx;
    pvr_sprite_hdr_t hdr, *out;
    pvr_sprite_cxt_txr(&cx, list, fmt, w, h, tex, PVR_FILTER_NONE);
    cx.gen.culling = PVR_CULLING_NONE;
    pvr_sprite_compile(&hdr, &cx);
    out = (pvr_sprite_hdr_t *)pvr_dr_target(*dr);
    *out = hdr;
    pvr_dr_commit(out);
}

static void draw_layer(pvr_dr_state_t *dr, int layer, int cam_x, float z) {
    for (int c = 0; c < 8; c++) {
        int x = (c & 3) * 256 - cam_x, y = (c >> 2) * 256 - (512 - SCR_H);
        if (!cell_mem[layer * 8 + c] || x <= -256 || x >= SCR_W || y <= -256 || y >= SCR_H) continue;
        sprite_head(dr, PVR_LIST_PT_POLY, PVR_TXRFMT_ARGB1555 | PVR_TXRFMT_TWIDDLED, 256, 256, cell_mem[layer * 8 + c]);
        quad(dr, x, y, 256, 256, z, 0);
    }
}

static int draw_pose(pvr_dr_state_t *dr, const POSE *p, pvr_ptr_t tex, int x, int y, int flip, float z) {
    const CELL *c = pose_cells(p);
    for (int i = 0; i < p->cells; i++, c++) {
        int w = c->w * 16, h = c->h * 16, cx = c->x + p->x;
        sprite_head(dr, PVR_LIST_PT_POLY, PVR_TXRFMT_PAL8BPP | PVR_TXRFMT_8BPP_PAL(0) | PVR_TXRFMT_TWIDDLED, w, h,
                    (pvr_ptr_t)((uint32_t)tex + c->tile * 256));
        /* a cell is placed by its centre */
        quad(dr, x + (flip ? -cx : cx) - w / 2, y + c->y + p->y - h / 2, w, h, z - i * 0.001f, flip ^ !!(c->col & 0x1000));
    }
    return p->cells;
}

/* the last results on screen, for a console without a serial cable */
static pvr_ptr_t text_mem;
static uint16_t text_buf[512 * 64] __attribute__((aligned(32)));

static void set_text(const char *a, const char *b) {
    memset(text_buf, 0, sizeof text_buf);
    bfont_draw_str(text_buf, 512, 0, a);
    bfont_draw_str(text_buf + 512 * 28, 512, 0, b);
    pvr_txr_load(text_buf, text_mem, sizeof text_buf);
}

static uint32_t us(uint64_t a, uint64_t b) { return (uint32_t)((b - a) / 1000); }

int main(void) {
    static pvr_init_params_t params = {
        { PVR_BINSIZE_0, PVR_BINSIZE_0, PVR_BINSIZE_0, PVR_BINSIZE_0, PVR_BINSIZE_16 }, 256 * 1024, 0, 0, 0, 2, 0
    };
    uint32_t at[2] = { 0, 0 }, cur[2] = { 0, 0 }, slot[2] = { 0, 0 };
    uint32_t frame = 0, load_max = 0, draw_max = 0, bytes_max = 0, late = 0, n = 0, over2 = 0;
    uint64_t load_sum = 0, draw_sum = 0, bytes_sum = 0, t_last;
    int stress = 1;

    hd = (const FILE_HEAD *)proto_data;
    streams = proto_data + hd->streams;
    dbglog(DBG_INFO, "PROTO start magic %.4s size %lu ram free %lu\n", hd->magic, hd->size, (uint32_t)mallinfo().fordblks);
    for (int i = 0; i < 256; i++) {
        int x = 0, y = 0;
        uint32_t c = i;
        for (int b = 0; b < 4; b++) { y |= (i >> (2 * b) & 1) << b; x |= (i >> (2 * b + 1) & 1) << b; }
        twid[i] = y * 16 + x;
        for (int b = 0; b < 8; b++) c = c & 1 ? c >> 1 ^ 0xEDB88320u : c >> 1;
        crc_tbl[i] = c;
    }
    for (int f = 0; f < 2; f++)
        dbglog(DBG_INFO, "PROTO fighter %d: %lu patterns, %d wrong\n", f, hd->f[f].count, verify(f));

    vid_set_mode(DM_640x480, PM_RGB565);
    pvr_init(&params);
    dbglog(DBG_INFO, "PROTO vram free after init %lu\n", (uint32_t)pvr_mem_available());
    pvr_set_pal_format(PVR_PAL_ARGB1555);
    for (int f = 0; f < 2; f++) {
        for (int i = 0; i < 64; i++) pvr_set_pal_entry(f * 64 + i, hd->f[f].color[i]);
        for (int s = 0; s < SLOTS; s++) slot_mem[f][s] = pvr_mem_malloc(SLOT_TILES * 256);
    }
    for (int i = 0; i < 16; i++) {
        if (!hd->cell[i]) continue;
        cell_mem[i] = pvr_mem_malloc(0x20000);
        pvr_txr_load(proto_data + hd->cell[i], cell_mem[i], 0x20000);
    }
    dbglog(DBG_INFO, "PROTO vram free with stage and fighters %lu\n", (uint32_t)pvr_mem_available());

    text_mem = pvr_mem_malloc(sizeof text_buf);
    set_text("stress test running", "");
    t_last = timer_ns_gettime64();
    for (;; frame++) {
        uint64_t t0, t1, t2;
        uint32_t bytes = 0;
        pvr_dr_state_t dr;
        int cam = 320 + (int)(((frame >> 1) % 256 < 128 ? (frame >> 1) % 256 : 255 - (frame >> 1) % 256)) - 64;

        pvr_wait_ready();
        t0 = timer_ns_gettime64();
        if (frame > 2 && us(t_last, t0) > 25000) late++;
        t_last = t0;
        for (int f = 0; f < 2; f++) {
            if (!stress && frame % 4) continue;
            cur[f] = at[f];
            at[f] = (at[f] + 1) % hd->f[f].count;
            slot[f] = (slot[f] + 1) % SLOTS;
            load_pose(f, pose(f, cur[f]), slot_mem[f][slot[f]]);
            bytes += pose(f, cur[f])->tiles * 256;
        }
        t1 = timer_ns_gettime64();
        pvr_scene_begin();
        pvr_list_begin(PVR_LIST_PT_POLY);
        pvr_dr_init(&dr);
        draw_layer(&dr, 0, cam, 1.0f);
        draw_layer(&dr, 1, cam, 2.0f);
        draw_pose(&dr, pose(0, cur[0]), slot_mem[0][slot[0]], 120, 208, 0, 10.0f);
        draw_pose(&dr, pose(1, cur[1]), slot_mem[1][slot[1]], 264, 208, 1, 11.0f);
        sprite_head(&dr, PVR_LIST_PT_POLY, PVR_TXRFMT_ARGB1555 | PVR_TXRFMT_NONTWIDDLED, 512, 64, text_mem);
        quad(&dr, 12, 8, 512 * 0.6f, 64 * SCR_H / 480.0f, 20.0f, 0);
        pvr_dr_finish();
        pvr_list_finish();
        pvr_scene_finish();
        t2 = timer_ns_gettime64();

        load_sum += t1 - t0; draw_sum += t2 - t1; bytes_sum += bytes; n++;
        if (us(t0, t1) > load_max) { load_max = us(t0, t1); bytes_max = bytes; }
        if (us(t1, t2) > draw_max) draw_max = us(t1, t2);
        if (us(t0, t2) > 8000) over2++;
        if (n == (stress ? 1200 : 600)) {
            pvr_stats_t st;
            pvr_get_stats(&st);
            dbglog(DBG_INFO, "PROTO %s: %lu frames, unpack avg %lu us max %lu us (%lu bytes), avg %lu bytes; "
                   "draw avg %lu max %lu us; frames over half %lu; late %lu; %.1f fps; gpu %lu us\n",
                   stress ? "stress" : "normal", n, (uint32_t)(load_sum / n / 1000), load_max, bytes_max,
                   (uint32_t)(bytes_sum / n), (uint32_t)(draw_sum / n / 1000), draw_max, over2, late,
                   (double)st.frame_rate, (uint32_t)(st.rnd_last_time / 1000));
            if (stress) {
                char a[48], b[48];
                snprintf(a, sizeof a, "unpack avg %lu max %lu us", (uint32_t)(load_sum / n / 1000), load_max);
                snprintf(b, sizeof b, "draw max %lu gpu %lu us late %lu", draw_max, (uint32_t)(st.rnd_last_time / 1000), late);
                set_text(a, b);
            }
            stress = 0;
            n = load_max = draw_max = late = over2 = 0;
            load_sum = draw_sum = bytes_sum = 0;
        }
    }
}
