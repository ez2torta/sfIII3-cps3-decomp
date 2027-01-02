/*
 * train.c  Training: a match between two that nobody loses, with what the game knows drawn over it
 *
 * The rules are the game's own. This presses buttons for player 2, fills gauges between moves, keeps the last blow from
 * killing, and reads: the boxes are those that the hit detection has in its queue in that very frame (HITCHECK.c), and the
 * frames are counted there too, one by one. Only the dummy's guard and parry are put into its command work right before
 * the detection looks at it, and taken out after it, as if it had pressed in time.
 */
#include <string.h>
#include "structs.h"
#include "work.h"
#include "romdata.h"
#include "fighter.h"
#include "cmd_data.h"
#include "hw.h"
#include "train.h"
#include "video.h"
#include "sound.h"
#include "load.h"
#include "textsound_2.h"
#ifdef TRACE
#include <stdio.h>
#endif

s32 train_on;
u32 pads_gone;
u16 train_tune[2];                              /* the code of the tune played from the menu, if any, and 0 */
static s32 music_now;                           /* that of the game's */
s32 train_best;

/* ---- the options */

enum { O_GO, O_BOXES, O_METER, O_HISTORY, O_DATA, O_DUMMY, O_GUARD, O_PARRY, O_TECH, O_RISE, O_LIFE, O_ART, O_STUN, O_STAGE,
       O_RECORD, O_CENTER, O_CORNER, O_STEP, O_SELECT, O_MUSIC, O_FOE, O_ROUNDS, O_AFTER, O_SECOND, O_HOME, O_PAUSE, O_SAVE, O_LOAD, O_DRILL, O_COUNTER, O_WHEN, O_SLOT, O_HELP, O_CHARGE, O_DIST, O_KEEP,
       OPTIONS };          /* a memory card may have them in this order: new ones go last */
enum { A_ASK, A_AGAIN, A_SELECT };
enum { D_STAND, D_CROUCH, D_JUMP, D_CPU, D_PAD, D_PLAY };
enum { G_NO, G_ALL, G_AFTER, G_CHANCE };
enum { P_NO, P_ALL, P_CHANCE, P_RED };
enum { X_NONE, X_RED, X_M37, X_CONFIRM, X_AIRBORNE, X_PUNISH, X_THROW };           /* the drills */

static const char* const no_yes[] = { "NO", "SI", 0 };
/* what the dummy does as soon as it is free again: the specials are its own, told apart by their command */
#define SPECIALS 8
enum { C_NO, C_JUMP, C_THROW, C_LOW, C_SPECIAL, C_SUPER = C_SPECIAL + SPECIALS, C_PLAY };
static const char* const counter_of[] = { "NO", "SALTO", "AGARRE", "DEBIL ABAJO", "ESPECIAL 1", "ESPECIAL 2", "ESPECIAL 3", "ESPECIAL 4",
                                          "ESPECIAL 5", "ESPECIAL 6", "ESPECIAL 7", "ESPECIAL 8", "SUPER", "GRABACION", 0 };
enum { W_RISE, W_GUARD, W_HIT, W_ANY };
static const char* const when_of[] = { "AL LEVANTARSE", "TRAS BLOQUEAR", "TRAS UN GOLPE", "SIEMPRE", 0 };
#define SLOTS 5
static const char* const slot_of[] = { "1", "2", "3", "4", "5", "AL AZAR", 0 };
static const char* const boxes_of[] = { "NO", "GOLPES", "TODAS", 0 };
static const char* const history_of[] = { "NO", "1P", "1P Y 2P", 0 };
static const char* const dummy_of[] = { "PARADO", "AGACHADO", "SALTANDO", "CPU", "CONTROL 2", "GRABACION", 0 };
static const char* const guard_of[] = { "NO", "SIEMPRE", "TRAS EL PRIMER GOLPE", "AL AZAR", 0 };
static const char* const parry_of[] = { "NO", "SIEMPRE", "AL AZAR", "ROJO: BLOQUEA Y PARRY", 0 };
static const char* const drill_of[] = { "NO", "PARRY ROJO", "MOMENTO 37", "HIT CONFIRM", "ANTIAEREO", "CASTIGO", "ESCAPAR AGARRES", 0 };
static const char* const rise_of[] = { "NORMAL", "RAPIDA", 0 };
static const char* const life_of[] = { "100%", "50%", "10%", 0 };
static const char* const art_of[] = { "NORMAL", "SIEMPRE LLENA", 0 };
static const char* const stun_of[] = { "NORMAL", "NUNCA", "SE SACUDE", 0 };
static const char* const foe_of[] = { "CONTROL 2", "CPU", 0 };
static const char* const pause_of[] = { "NO (START 2 SEG)", "SI", 0 };
static const char* const rounds_of[] = { "1", "3", "5", "7", 0 };
static const char* const after_of[] = { "PREGUNTAR", "REVANCHA", "ELEGIR PERSONAJES", 0 };
static struct { const char* name; const char* const* names; s8 value; } option[OPTIONS] = {
    { "SEGUIR" },
    { "CAJAS DE GOLPE", boxes_of, 1 },
    { "MEDIDOR DE CUADROS", no_yes, 1 },
    { "HISTORIAL DE BOTONES", history_of, 1 },
    { "DANIO Y COMBO", no_yes, 1 },
    { "RIVAL", dummy_of },
    { "GUARDIA", guard_of },
    { "PARRY", parry_of },
    { "ESCAPA DE AGARRES", no_yes },
    { "LEVANTADA", rise_of },
    { "VIDA", life_of },
    { "BARRA DE SUPER", art_of, 1 },
    { "MAREO", stun_of },
    { "ESCENARIO AL ELEGIR" },
    { "GRABAR AL RIVAL" },
    { "VOLVER AL CENTRO" },
    { "IR A LA ESQUINA" },
    { "AVANZAR UN CUADRO" },
    { "ELEGIR PERSONAJES" },
    { "MUSICA AL ELEGIR" },
    { "RIVAL", foe_of },
    { "ROUNDS AL ELEGIR", rounds_of, 1 },
    { "AL TERMINAR LA PELEA", after_of },
    { "ESCENARIOS EXTRA", no_yes, 1 },
    { "VOLVER AL MENU INICIAL" },
    { "PAUSA EN PELEA", pause_of, 1 },
    { "GUARDAR SITUACION" },
    { "CARGAR SITUACION" },
    { "EJERCICIO", drill_of },
    { "CONTRAATAQUE", counter_of },
    { "CUANDO CONTRAATACA", when_of },
    { "ESPACIO DE GRABACION", slot_of },
    { "AYUDA DE PARRY", no_yes },
    { "MEDIDOR DE CARGA", no_yes },
    { "DISTANCIA", no_yes },
    { "GUARDAR OPCIONES" },
};
/* what each mode shows, in order; the training in pages */
static const u8 rows_main[] = { O_GO, O_DRILL, O_STAGE, O_MUSIC, O_SECOND, O_SELECT, O_KEEP, O_HOME };
static const u8 rows_screen[] = { O_BOXES, O_METER, O_HISTORY, O_DATA, O_HELP, O_CHARGE, O_DIST };
static const u8 rows_foe[] = { O_DUMMY, O_GUARD, O_PARRY, O_TECH, O_RISE, O_COUNTER, O_WHEN, O_SLOT, O_RECORD };
static const u8 rows_place[] = { O_LIFE, O_ART, O_STUN, O_CENTER, O_CORNER, O_SAVE, O_LOAD, O_STEP };
static const u8 rows_event[] = { O_GO, O_STAGE, O_MUSIC, O_FOE, O_ROUNDS, O_AFTER, O_PAUSE, O_SECOND, O_SELECT, O_KEEP, O_HOME };
static const u8 rows_survival[] = { O_GO, O_STAGE, O_MUSIC, O_PAUSE, O_SECOND, O_SELECT, O_HOME };
#define PAGE(rows) { rows, sizeof(rows) }
static const struct { const u8* rows; s32 count; } pages[] = { PAGE(rows_main), PAGE(rows_screen), PAGE(rows_foe), PAGE(rows_place), PAGE(rows_event), PAGE(rows_survival) };
#define PAGES 4                 /* of the training */
static const char* const page_of[PAGES] = { "PRINCIPAL", "PANTALLA", "RIVAL", "SITUACION" };
static s32 page;
#define EVENT (train_on == TRAIN_EVENT)

/* survival: the event against the CPU, one round each; who wins stays, with the life that was left and some more */
#define SURVIVAL_GAIN 48        /* of 160 */
#define SURVIVAL_OVER 360       /* pictures that the end is shown */
static struct {
    s32 on, wins, life, left, given, over, foe, foe_art, who, art;
} surv;
static void survival_new(void);
static s32 best_new;            /* not on the card yet */

#define SHOWN (!EVENT ? page : surv.on ? PAGES + 1 : PAGES)
#define ROWS (pages[SHOWN].count)
#define ROW(n) (pages[SHOWN].rows[n])
#define IS(o) (option[o].value)
#define SECOND (IS(O_SECOND) ? EXTRA_STAGES : 0)
#define SECOND_TUNED (IS(O_SECOND) ? EXTRA_TUNED : 0)
#define MORE_TUNES (IS(O_SECOND) ? EXTRA_TUNES : 0)     /* and of its tunes whose stages are not here */
#define STAGES 21               /* 0: the game's choice; then stage + 1; then those of 2nd Impact */
#define AT_RANDOM (-1)          /* the event only: one of them, drawn at each player select */

/* ---- the stages of 2nd Impact and New Generation: background 18 of the game's tables (prep.py), two or three layers without
   anything that moves by itself */

typedef struct {
    const char* name;
    s16 host;                   /* the stage it is for the rest of the game */
    BG_GFX gfx;
    s32 speed[3][2];
    s16 limit[3][6];
    XFER colours[2];
    u16 page;                   /* of gfx.bin: the colours; in the next, the music; in the third, the map */
    u8 layers;
} EXTRA;
#define EXTRA_DATA
#include "extra.h"

s32 train_stage;                /* + 1 */
s32 extra_layers;
BG_GFX extra_gfx;
XFER extra_colours[2];
s32 extra_speed[3][2];
s16 extra_limit[3][6];

/* ---- and their music, for the third game's own driver, as extratune.py leaves it in the second page of each stage */
#define FIRST_BANK 9            /* the game has nothing from there on */
#define CODE 4000
static const void* banks[16];
extern const s16 BGM_Stage_Data[23];
void bgm_stop(void);
#if EXTRA_STAGES
static u8 tune[0x4000] __attribute__((aligned(4)));
#endif

void* extra_banks(const void* game) {
    memcpy(banks, game, sizeof(banks));
    return banks;
}

/* The music of the fights: each has one tune for the odd rounds and another, the next code, for the even ones. Those of the bonus
 * stages have one. After these, those of 2nd Impact */
static const struct { const char* name; u8 code, count; } tunes[] = {
    { "ALEX Y KEN", 10, 2 }, { "RYU", 18, 2 }, { "YUN Y YANG", 32, 2 }, { "DUDLEY", 30, 2 }, { "NECRO Y TWELVE", 12, 2 }, { "HUGO", 14, 2 },
    { "IBUKI", 20, 2 }, { "ELENA", 26, 2 }, { "ORO Y SEAN", 28, 2 }, { "URIEN", 36, 2 }, { "AKUMA", 24, 2 }, { "CHUN-LI", 16, 2 },
    { "MAKOTO", 22, 2 }, { "Q", 40, 2 }, { "REMY", 34, 2 }, { "GILL", 38, 2 }, { "BONUS DEL AUTO", 42, 1 }, { "BONUS DE SEAN", 43, 1 },
};
#define TUNES ((s32)(sizeof(tunes) / sizeof(*tunes)))
/* the last in the list, by number: which fighter's each one is has not been told */
static const char* const more_tunes[] = { "2I TEMA 1", "2I TEMA 2", "2I TEMA 3", "2I TEMA 4", "2I TEMA 5", "2I TEMA 6",
                                          "2I TEMA 7", "2I TEMA 8", "2I TEMA 9", "2I TEMA 10", "2I TEMA 11", "2I TEMA 12" };

#if EXTRA_STAGES
/* the page of a tune of 2nd Impact: those of the stages are beside them, the others one after another */
static u16 tune_page(u32 n) {
    return n < EXTRA_TUNED ? extras[n].page + 1 : EXTRA_TUNE_PAGE + n - EXTRA_TUNED;
}
#endif

/* the music chosen for the match, if any: its codes, and the page of the disc that it needs besides the samples. 0: the stage's */
s32 train_music(u16* codes, u16* page) {
    s32 n = train_on ? IS(O_MUSIC) : 0;
    page[0] = codes[0] = codes[1] = codes[2] = 0;
    if (n > TUNES) {
        codes[0] = CODE + n - TUNES - 1;
#if EXTRA_STAGES
        page[0] = tune_page(n - TUNES - 1);
#endif
    } else if (n) {
        codes[0] = tunes[n - 1].code;
        codes[1] = tunes[n - 1].count > 1 ? codes[0] + 1 : 0;
    }
    return n;
}

/* the code of a sound that the game starts, or the one to start in its place */
u32 extra_music(u32 code) {
    if (code < 64 && !sound_alone) {
        music_now = code;
    }
    if (train_on && code < 64) {
        s32 even = code - BGM_Stage_Data[bg_w.stage];
        u16 codes[3], page;
        bgm_master_vol = bgm_master_vol_init;
        if (even == 0 || even == 1) {
            if (train_music(codes, &page)) {
                code = codes[1] ? codes[even] : codes[0];
            } else if (train_stage && train_stage <= EXTRA_TUNED) {
                code = CODE + train_stage - 1;
            }
            if (code >= CODE) {
                bgm_master_vol = 0;             /* as there */
            }
        }
    }
    return code;
}

const u8* extra_sequence(u32 code) {
#if EXTRA_STAGES
    const u16* at = (const u16*)tune;
    u32 i;
    bgm_stop();                 /* it may be the one that sounds */
    for (i = 0; i < 16; i++) {          /* a track may not choose its bank: its first (see extratune.py) */
        bgm_voice[i].instrument_bank = FIRST_BANK;
    }
    memcpy(tune, video_page(tune_page(code - CODE)), sizeof(tune));
    for (i = 0; i < 4; i++) {
        banks[FIRST_BANK + i] = tune + at[i];
    }
    return tune + at[4];
#else
    return 0;
#endif
}

/* bg_initialize is about to use them */
void extra_begin(void) {
#if EXTRA_STAGES
    const EXTRA* e = &extras[train_stage - 1];
    extra_gfx = e->gfx;
    memcpy(extra_colours, e->colours, sizeof(extra_colours));
    memcpy(extra_speed, e->speed, sizeof(e->speed));
    memcpy(extra_limit, e->limit, sizeof(e->limit));
    extra_layers = e->layers;
#endif
}

/* bg_cell_write, from the page. A tile: its code and its attribute */
void extra_cell(s32 layer, s32 ofs, s32 cell, s32 attr) {
#if EXTRA_STAGES
    const u8* map = video_page(extras[train_stage - 1].page + 2) + (cell - 1) * 1024;
    u16* to = (u16*)((u8*)bg_w.bgw[layer].bg_address + ofs);
    s32 x, y;
    for (y = 0; y < 16; y++, to += 0x80) {
        for (x = 0; x < 16; x++, map += 4) {
            to[x * 2] = (map[0] << 8 | map[1]) + (bg_w.scroll_cg_adr >> 7);
            to[x * 2 + 1] = (map[2] << 8 | map[3]) + attr;
        }
    }
#endif
}

void bg_base_move_common(void);
void bg_move_common(void);
void zoom_ud_check(void);
void bg_pos_hosei2(void);
void Bg_Family_Set(void);

static void extra_layer(s32 n, void (*move)(void)) {
    bgw_ptr = &bg_w.bgw[n];
    if (bgw_ptr->r_no_0) {
        move();
        return;
    }
    bgw_ptr->r_no_0++;
    bgw_ptr->old_pos_x = bgw_ptr->xy[0].disp.pos = bgw_ptr->pos_x_work = 0x200;
    bgw_ptr->hos_xy[0].cal = bgw_ptr->wxy[0].cal = bgw_ptr->xy[0].cal;
    bgw_ptr->zuubun = 0;
}

void BG_extra(void) {
    extra_layer(1, bg_base_move_common);
    extra_layer(0, bg_move_common);
    if (extra_layers > 2) {
        extra_layer(2, bg_move_common);
    }
    zoom_ud_check();
    bg_pos_hosei2();
    Bg_Family_Set();
}

static void fill(s32 l, s32 t, s32 r, s32 b, u32 rgb);
static s32 text(const char* s, s32 x, s32 y, u32 rgb);
static s32 number(s32 n, s32 x, s32 y, u32 rgb, s32 sign);
#define WHITE 0xFFFFFF
#define YELLOW 0xFFE040
#define GREY 0xB0B0B8
static s32 kept_said;                           /* 1: the options were kept, -1: they could not be */
static s32 menu_open, cursor, stepping, aside;  /* the menu; its row, -1 the pages; one frame at a time; out of the way for that */
static u32 ticks;               /* frames of the picture, also with the game stopped */

/* ---- the switches */

#define PAD_SHOTS 0x770
#define PAD_START 0x1000
#define PAD_LP 0x10
#define PAD_HP 0x40
#define PAD_LK 0x100
#define PAD_HK 0x400

/* up 1, down 2, left 4, right 8; LP MP HP 10 20 40, LK MK HK 100 200 400; start 1000 */
static void pads_take(const u16* io, u32* p) {
    u32 sys = (u16)~io[0], both = (u16)~io[1], kicks = (u16)~io[2];
    p[0] = (both & 0x7F) | (kicks & 8 ? 0x100 : 0) | (kicks & 4 ? 0x200 : 0) | (kicks & 2 ? 0x400 : 0) | (sys & 0x1000);
    p[1] = (both >> 8 & 0x7F) | (kicks & 0x10 ? 0x100 : 0) | (kicks & 0x20 ? 0x200 : 0) | (sys & 0x400) | (sys & 0x2000) >> 1;
}

static void pads_give(u16* io, const u32* p) {
    u32 sys = (p[0] & 0x1000) | (p[1] & 0x1000) << 1 | (p[1] & 0x400), kicks;
    kicks = (p[0] & 0x100 ? 8 : 0) | (p[0] & 0x200 ? 4 : 0) | (p[0] & 0x400 ? 2 : 0) | (p[1] & 0x100 ? 0x10 : 0) | (p[1] & 0x200 ? 0x20 : 0);
    io[0] = ~sys;
    io[1] = ~((p[1] & 0x7F) << 8 | (p[0] & 0x7F));
    io[2] = ~kicks;
}

static s32 fighting(void) {
    return G_No0 == G0_GAME && G_No1 == G1_FIGHT && G_No2 == G2_FIGHT && Allow_a_battle_f && !Break_Into;
}

/* ---- the history: what each player holds, and for how long */

#define LINES 14
typedef struct { u16 held; u8 frames; } HELD;
static HELD history[2][LINES];

static void history_add(s32 p, u32 held) {
    HELD* h = history[p];
    s32 i;
    held &= 0xF | PAD_SHOTS;
    if (h[0].frames && h[0].held == held) {
        h[0].frames += h[0].frames < 99;
        return;
    }
    for (i = LINES - 1; i > 0; i--) {
        h[i] = h[i - 1];
    }
    h[0].held = held;
    h[0].frames = 1;
}

/* ---- the frames: what each fighter is doing in each */

enum { M_NONE, M_FREE, M_AIR, M_START, M_ACTIVE, M_END, M_OTHER, M_HIT, M_GUARD, M_HELD, M_PARRY };
static const u32 cell_colour[] = { 0x101010, 0x404048, 0x5060A0, 0x20B050, 0xF03030, 0x3878F0, 0x8090A0, 0xF0C020, 0xB07820, 0xC040C0, 0x40E0E0 };
#define CELLS 60
static u8 cells[2][CELLS];
static s32 cells_used, quiet;

typedef struct {
    s32 moving, count, first, last;             /* of the move so far: frames, the first and the last that could hit */
    s16 kind, number, frame;
    s32 startup, active, recovery;              /* of the last one that ended */
    s32 free, since;                            /* free to act, and from which step */
    s32 stopped;                                /* by a hit: this frame does not count */
} TRACK;
static TRACK track[2];
s32 train_seen[8];             /* for the tests: of player 1's last move its frames to hit, to end and after; the advantage, and how
                                 * many times player 2 was hit, guarded, parried and escaped a throw */
static s32 steps, owed, owed_to, advantage, advantage_known;    /* a player was hit or guarded: who is free first */

/* ---- the damage */

static struct { s32 last, combo, hits, stun, best, quiet; } hurt[2];

void train_hurt(PLW* wk) {
    s32 p = wk->wu.id & 1;
    s32 dm = wk->wu.dm_vital;
    if (!fighting() && !stepping) {
        return;
    }
    if (dm > 0) {
        if (hurt[p].quiet) {
            hurt[p].combo = hurt[p].hits = hurt[p].stun = 0;
        }
        hurt[p].quiet = 0;
        hurt[p].last = dm;
        hurt[p].combo += dm;
        hurt[p].hits++;
        hurt[p].stun += wk->wu.dm_piyo;
        if (hurt[p].combo > hurt[p].best) {
            hurt[p].best = hurt[p].combo;
        }
    }
    if (dm >= wk->wu.vital_new) {       /* nobody dies here */
        wk->wu.vital_new = dm + 1;
    }
    if (IS(O_STUN) == 1) {
        wk->wu.dm_piyo = 0;
    }
}

/* ---- the boxes */

enum { B_BODY, B_LIMB, B_PUSH, B_CAUGHT, B_CATCH, B_SPENT, B_ATTACK, BOX_KINDS };
static const u32 box_colour[BOX_KINDS] = { 0x30A0FF, 0x40D0D0, 0x909090, 0xB060F0, 0xFFD020, 0x803030, 0xFF2020 };
typedef struct { s16 l, r, b, t; u8 kind, family; } BOX;
#define BOXES 96
static BOX box[BOXES], shown[BOXES];   /* of this frame, and of the one before: the picture that goes out is a frame behind */
static s32 boxes, shown_n;

static void box_add(WORK* w, const s16* d, s32 kind) {
    BOX* b = &box[boxes];
    s32 x = d[0];
    if (d[1] == 0 || boxes == BOXES) {
        return;
    }
    if (w->rl_flag) {
        x = -x - d[1];
    }
    b->l = w->xyz[0].disp.pos + x;
    b->r = b->l + d[1];
    b->b = w->xyz[1].disp.pos + base_y_pos + d[2];
    b->t = b->b + d[3];
    b->kind = kind;
    b->family = w->my_family & 7;
    boxes++;
}

static void boxes_show(void) {
    s32 i;
    for (i = 0; i < boxes; i++) {
        shown[i] = box[i];
    }
    shown_n = boxes;
}

static s32 can_hit(WORK* w) {
    s32 i;
    if (w->cg_ja.atix) {
        for (i = 0; i < 4; i++) {
            if (w->h_att->att_box[i][1]) {
                return 1;
            }
        }
    }
    return 0;
}

static void boxes_take(void) {
    s32 n, i;
    boxes = 0;
    for (n = 0; n < hpq_in; n++) {
        WORK* w = q_hit_push[n];
        for (i = 0; i < 4; i++) {
            box_add(w, w->h_bod->body_dm[i], B_BODY);
        }
        for (i = 0; i < 4; i++) {
            box_add(w, w->h_han->hand_dm[i], B_LIMB);
        }
        if (w->work_id == 1) {
            box_add(w, w->h_hos->hos_box, B_PUSH);
            box_add(w, w->h_cau->cau_box, B_CAUGHT);
            if (w->att_hit_ok) {
                box_add(w, w->h_cat->cat_box, B_CATCH);
            }
        }
        if (w->cg_ja.atix) {
            for (i = 0; i < 4; i++) {
                box_add(w, w->h_att->att_box[i], w->att_hit_ok ? B_ATTACK : B_SPENT);
            }
        }
    }
}

/* what comes from player p this frame and can hit, itself or something it threw */
static WORK* attack_of(s32 p, s32 thrown) {
    s32 n;
    for (n = 0; n < hpq_in; n++) {
        WORK* w = q_hit_push[n];
        if (w->att_hit_ok && can_hit(w)) {
            if (w->work_id == 1 ? !thrown && w->id == p : thrown && ((WORK_Other*)w)->master_id == p) {
                return w;
            }
        }
    }
    return 0;
}

/* ---- each frame of the match */

static s32 doing(s32 p) {
    PLW* w = &plw[p];
    TRACK* t = &track[p];
    s32 rno = w->wu.routine_no[1], n = w->wu.routine_no[2], hits;
    if (rno == PLAYER_DAMAGE) {
        t->moving = 0;
        if (n >= 4 && n <= 7) {         /* it may guard again all the while; what ends a hit's stun ends this too */
            return w->wu.cg_type == 0xFF || w->wu.cg_type == 64 ? M_FREE : M_GUARD;
        }
        return w->guard_flag ? M_HIT : M_FREE;
    }
    if (rno == PLAYER_CAUGHT) {
        t->moving = 0;
        return M_HELD;
    }
    if (rno == PLAYER_NORMAL) {
        t->moving = 0;
        return n >= 31 && n <= 35 ? M_PARRY : w->guard_flag == 3 ? M_OTHER : w->wu.xyz[1].disp.pos > 0 ? M_AIR : M_FREE;
    }
    /* an attack or a throw: another one if its number changes, or if it goes back to its beginning after hitting */
    if (!t->moving || t->kind != rno || t->number != n || (t->last && w->wu.cg_ix < t->frame && w->wu.routine_no[3] <= 1)) {
        t->moving = 1;
        t->kind = rno;
        t->number = n;
        t->count = t->first = t->last = 0;
    }
    t->frame = w->wu.cg_ix;
    if (w->guard_flag == 0) {           /* its end can be cancelled into anything: it is over */
        return M_FREE;
    }
    if (!t->stopped) {
        t->count++;
    }
    hits = can_hit(&w->wu) || (w->wu.att_hit_ok && w->wu.h_cat->cat_box[1]) || (!t->first && attack_of(p, 1));
    if (hits) {
        t->first = t->first ? t->first : t->count;
        t->last = t->count;
        return M_ACTIVE;
    }
    return t->first ? M_END : M_START;
}

static void frames_count(void) {
    static s32 before;
    s32 p, d[2], was[2], i;
    for (p = 0; p < 2; p++) {
        TRACK* t = &track[p];
        was[p] = t->moving;
        d[p] = doing(p);
        i = d[p] == M_FREE || d[p] == M_AIR;
        if (was[p] && t->count && (i || !t->moving) && t->free == 0 && t->first) {
            t->startup = t->first;
            t->active = t->last - t->first + 1;
            t->recovery = t->count - t->last;
            if (p == 0) {
                train_seen[0] = t->startup;
                train_seen[1] = t->active;
                train_seen[2] = t->recovery;
            }
            t->first = t->last = t->count = 0;
        }
        if (i && !t->free) {
            t->since = steps;
        }
        t->free = i;
        if (p == 1 && d[1] != before) {
            train_seen[4] += d[1] == M_HIT;
            train_seen[5] += d[1] == M_GUARD;
            train_seen[6] += d[1] == M_PARRY;
            train_seen[7] += before == M_HELD && plw[1].wu.routine_no[1] == PLAYER_NORMAL;
        }
        before = p ? d[1] : before;
        if (d[p] == M_HIT || d[p] == M_GUARD) {
            owed = 1;
            owed_to = p ^ 1;
        }
    }
    if (track[0].stopped && track[1].stopped) {
        return;
    }
    steps++;
    if (owed && track[0].free && track[1].free) {
        owed = 0;
        advantage = track[owed_to ^ 1].since - track[owed_to].since;
        advantage_known = 1;
        train_seen[3] = owed_to ? -advantage : advantage;
    }
    quiet = d[0] <= M_AIR && d[1] <= M_AIR ? quiet + 1 : 0;
    if (quiet > 20) {           /* the meter stays as it is until something happens */
        return;
    }
    if (quiet == 0 && cells_used < 0) {
        cells_used = 0;
    }
    if (cells_used < CELLS) {
        for (p = 0; p < 2; p++) {
            cells[p][cells_used] = d[p];
        }
        cells_used++;
    } else {
        for (p = 0; p < 2; p++) {
            for (i = 0; i < CELLS - 1; i++) {
                cells[p][i] = cells[p][i + 1];
            }
            cells[p][CELLS - 1] = d[p];
        }
    }
    if (quiet == 20) {
        cells_used = -cells_used;       /* begins again with the next move, and until then is drawn */
    }
}

static u32 dice = 1;
static u32 chance(u32 n) {
    dice = dice * 1103515245 + 12345;
    return (dice >> 16) % n;
}

static s16 kept[7];
static s32 put, luck, was_hit;
static u16 luck_of;
static u16 kept_lever;
static s32 hc_block;                    /* the hit confirm drill: it guards this try */

/* The attack that is about to be looked at, if any, against the dummy: it guards or parries it, whatever it is. The game
 * decides the rest: nothing helps one that is hit, in the air or in a move */
static void dummy_defend(void) {
    static const u8 flag[5] = { 3, 4, 5, 6, 12 };
    PLW* d = &plw[1];
    WORK* a = attack_of(0, 0);
    s32 guard = IS(O_GUARD), parry = IS(O_PARRY), i;
    if (!a) {
        a = attack_of(0, 1);
    }
    if (d->wu.routine_no[1] == PLAYER_DAMAGE && !(d->wu.routine_no[2] >= 4 && d->wu.routine_no[2] <= 7)) {
        was_hit = 60;
    } else if (was_hit) {
        was_hit--;
    }
    if (!a || IS(O_DRILL) == X_M37 || IS(O_DRILL) >= X_AIRBORNE || (IS(O_DRILL) != X_CONFIRM && (IS(O_DUMMY) == D_CPU || IS(O_DUMMY) == D_PAD))) {
        return;
    }
    if (a->attack_num != luck_of) {
        luck_of = a->attack_num;
        luck = chance(2);
    }
    if (IS(O_DRILL) == X_CONFIRM) {     /* a super art that comes late meets the guard */
        guard = hc_block ? G_ALL : G_AFTER;
        parry = P_NO;
    }
    if (parry == P_RED ? d->guard_chuu != 0 : parry == P_ALL || (parry == P_CHANCE && luck)) {
        for (i = 0; i < 5; i++) {
            kept[i] = d->cp->waza_flag[flag[i]];
            d->cp->waza_flag[flag[i]] = 10;
        }
        put |= 1;
    }
    if (parry == P_RED || guard == G_ALL || (guard == G_AFTER && was_hit) || (guard == G_CHANCE && luck)) {
        s32 left = plw[0].wu.xyz[0].disp.pos > d->wu.xyz[0].disp.pos;
        kept_lever = d->cp->sw_lvbt;
        d->cp->sw_lvbt &= ~(LEVER_ALL);
        d->cp->sw_lvbt |= left ? LEVER_LEFT : LEVER_RIGHT;
        if ((a->att.guard & 0x18) == 8 || ((a->att.guard & 0x18) == 0x18 && IS(O_DUMMY) == D_CROUCH)) {
            d->cp->sw_lvbt |= LEVER_DOWN;
        }
        put |= 2;
    }
}

static void dummy_restore(void) {
    static const u8 flag[5] = { 3, 4, 5, 6, 12 };
    s32 i;
    if (put & 1) {
        for (i = 0; i < 5; i++) {
            if (plw[1].cp->waza_flag[flag[i]] == 10) {
                plw[1].cp->waza_flag[flag[i]] = kept[i];
            }
        }
    }
    if (put & 2) {
        plw[1].cp->sw_lvbt = kept_lever;
    }
    put = 0;
}

static s32 recording;

/* ---- the red parry drill: pad 1 guards, lets go of the lever and taps forward (down, for a low blow) as the next blow of the
 * string arrives. What happened is read from the game, and how early or late from the taps in its command work */
enum { R_NONE, R_RED, R_EARLY, R_LATE, R_GUARD, R_PLAIN, R_HIT, R_BACK };
#define KEN 11                  /* the rival that attacks by itself */
#define LATE_TIME 12
static struct {
    s32 top[2];                 /* what the game gave the window that was opened last */
    s32 blow;                   /* pictures since the last one that arrived */
    s32 first;                  /* one has just been guarded that was not to be parried */
    s32 flag[2], ago[2];        /* the windows of forward and down, and the pictures since each was opened */
    s32 guarding, stop, waited; /* before the blow is looked at; pictures since a guarded one without a tap */
    s32 result, by, row, best, since;   /* since it was said */
} red;

static void red_said(s32 result, s32 by) {
    red.result = result;
    red.since = 0;
    red.by = by;
    if (result == R_RED) {
        red.row++;
        red.best = red.row > red.best ? red.row : red.best;
    } else if (result != R_PLAIN) {
        red.row = 0;
    }
#ifdef TRACE
    fprintf(stderr, "RED %d by %d row %d picture %d\n", (int)result, (int)by, (int)red.row, (int)hw_frame);
#endif
}

static void red_watch(s32 after) {
    PLW* w = &plw[0];
    s32 i;
    if (!after) {
        red.since++;
        red.blow++;
        for (i = 0; i < 2; i++) {
            s32 now = w->cp->waza_flag[3 + i];
            if (now > red.flag[i]) {
                red.ago[i] = 0;
                red.top[i] = now;
                if (red.waited) {
                    red_said(R_LATE, red.waited);
                    red.blow = 0;       /* the tap was for the one that has gone: not for the next */
                    red.waited = 0;
                }
            } else if (red.ago[i] < 99) {
                red.ago[i]++;
            }
            red.flag[i] = now;
        }
        red.guarding = w->guard_chuu != 0 && w->guard_chuu < 5;
        red.stop = w->wu.dm_stop;
        if (red.waited && ++red.waited > LATE_TIME) {
            red.waited = 0;
        }
        return;
    }
    if (w->wu.dm_stop == 0 || w->wu.dm_stop == red.stop) {
        return;                 /* nothing arrived in this picture */
    }
    {
        s32 n = w->wu.routine_no[2], rno = w->wu.routine_no[1];
        s32 parried = rno != PLAYER_DAMAGE && n >= 31 && n <= 33;
        s32 low = parried ? n == 33 : red.ago[1] < red.ago[0];
        s32 window = red.top[low] - blocking_term_tbl[sel_sp_ch_tbl[plw[1].wu.kind_of_waza >> 3] == 0][low] + 1;
        s32 tapped = red.ago[low] < red.blow;   /* for this blow and not the one before */
        red.blow = 0;
        red.waited = 0;
        if (parried) {
            if (red.guarding || red.result != R_RED || red.since > 60) {       /* what follows a red one is left to stand */
                red_said(red.guarding ? R_RED : R_PLAIN, red.ago[low]);
            }
            return;
        }
        if (rno != PLAYER_DAMAGE || !red.guarding) {
            red.first = rno == PLAYER_DAMAGE && n >= 4 && n <= 7;
            return;             /* the first blow is to be guarded */
        }
        if (!tapped) {                  /* what was said of a try stands through the rest of the string */
            if ((red.result == R_EARLY || red.result == R_LATE || red.result == R_BACK) && red.since < 30) {
                return;
            }
            red_said(n >= 4 && n <= 7 ? R_GUARD : R_HIT, 0);
            red.waited = 1;
            return;
        }
        if (red.ago[low] >= window) {
            red_said(R_EARLY, red.ago[low] - window + 1);
            return;
        }
        /* in time and still guarded: the lever went back, which takes the parry away */
        red_said(n >= 4 && n <= 7 ? R_BACK : R_HIT, 0);
        red.waited = 1;
    }
}

/* Ken comes close and does his strong rising punch, which hits more than once, again and again */
static u32 red_hands(void) {
    static s32 t;
    s32 far = plw[1].wu.xyz[0].disp.pos - plw[0].wu.xyz[0].disp.pos;
    u32 toward = far > 0 ? 4 : 8;
    far = far > 0 ? far : -far;
    if (t == 0) {
        if (plw[1].wu.routine_no[1] != PLAYER_NORMAL || !track[0].free || !track[1].free) {
            return 0;
        }
        if (far > 76) {
            return toward;
        }
        t = 1;
    }
    t++;
    if (t < 32) {
        return 0;               /* a breath, to get the lever back */
    }
    if (t < 35) {
        return toward;
    }
    if (t < 38) {
        return 2;
    }
    if (t < 41) {
        return 2 | toward | PAD_HP;
    }
    t = t > 110 ? 0 : t;
    return 0;
}

static void red_draw(void) {
    static const struct { const char* word; u32 rgb; } said[] = {
        { "BLOQUEA EL PRIMER GOLPE Y HAZ PARRY", 0xFFFFFF }, { "PARRY ROJO!", 0x60FF60 }, { "TEMPRANO POR ", 0xFFD040 },
        { "TARDE POR ", 0xFF7060 }, { "SOLO BLOQUEASTE", 0xB0B0B0 }, { "PARRY NORMAL: PRIMERO BLOQUEA", 0x80C0FF },
        { "TE PEGO", 0xFF7060 }, { "NO VUELVAS ATRAS: SUELTA AL CENTRO", 0xFFD040 },
    };
    s32 x = text(said[red.result].word, red.result == R_NONE ? 87 : red.result == R_BACK || red.result == R_PLAIN ? 90 : 140, 38, said[red.result].rgb);
    if (red.result == R_EARLY || red.result == R_LATE) {
        number(red.by, x, 38, said[red.result].rgb, 0);
    }
    if (My_char[1] != KEN && IS(O_DUMMY) == D_STAND) {
        text("CON ESTE RIVAL GRABA SU ATAQUE (O ELIGE A KEN)", 54, 46, 0xB0B0B0);
    } else {
        x = number(red.row, text("SEGUIDOS ", 130, 46, 0xB0B0B0), 46, 0xFFFFFF, 0);
        number(red.best, text("  MEJOR ", x, 46, 0xB0B0B0), 46, 0xFFFFFF, 0);
    }
}

/* ---- Moment 37: CHUN-LI's second super art against KEN. She walks into reach, waits a while that cannot be guessed, and does it;
 * one is to parry every blow of it */
#define CHUN 16
#define M37_REACH 112
#define M37_WHOLE 15            /* her blows from the edge of that reach; 17 from close */
enum { K_WAIT, K_DOES, K_AFTER };
static struct {
    s32 state, t, pause;
    s32 stop, parries, failed;  /* of this try; failed: the blow that got through */
    s32 done, best;             /* how many in a row, and the most parries */
} m37;

static s32 m37_pair(void) {
    return My_char[0] == KEN && My_char[1] == CHUN && Super_Arts[0] == 2 && Super_Arts[1] == 1;
}

/* at the select: the cursors on the two, as the portraits follow them, and their super arts */
static void give(s32 p, s32 who, s32 art) {
    s32 x, y;
    for (y = 0; y < 3; y++) {
        for (x = 0; x < 7; x++) {
            if (ID_of_Face[y][x] == who && !Sel_PL_Complete[p]) {
                Cursor_X[p] = x;
                Cursor_Y[p] = y;
            }
        }
    }
    My_char[p] = who;
    Super_Arts[p] = Arts_Y[p] = art;
}

static void m37_give(void) {
    give(0, KEN, 2);
    give(1, CHUN, 1);
}

static void m37_watch(s32 after) {
    PLW* w = &plw[0];
    s32 n = w->wu.routine_no[2], rno = w->wu.routine_no[1];
    if (!after) {
        m37.stop = w->wu.dm_stop;
        return;
    }
    if (m37.state != K_DOES || m37.failed) {
        return;
    }
    if (rno == PLAYER_DAMAGE) {         /* hit or guarded */
        m37.failed = m37.parries + 1;
        m37.done = 0;
    } else if (w->wu.dm_stop != 0 && w->wu.dm_stop != m37.stop && n >= 31 && n <= 35) {
        m37.parries++;
        m37.best = m37.parries > m37.best ? m37.parries : m37.best;
    } else {
        return;
    }
#ifdef TRACE
    fprintf(stderr, "M37 parries %d failed %d state %d height %d picture %d\n", (int)m37.parries, (int)m37.failed, (int)n, (int)w->wu.xyz[1].disp.pos, (int)hw_frame);
#endif
}

static void m37_begin(s32 state) {
    m37.state = state;
    m37.t = 0;
}

static u32 m37_hands(void) {
    s32 far = plw[1].wu.xyz[0].disp.pos - plw[0].wu.xyz[0].disp.pos;
    u32 toward = far > 0 ? 4 : 8;
    s32 free = plw[1].wu.routine_no[1] == PLAYER_NORMAL && track[0].free && track[1].free;
    far = far > 0 ? far : -far;
    m37.t++;
    if (m37.state == K_WAIT) {
        if (!free) {
            m37.t = 0;
            return 0;
        }
        if (far > M37_REACH) {
            m37.t = 0;
            return toward;
        }
        if (m37.t == 1) {
            m37.pause = 80 + chance(120);       /* to get the lever back, and then some */
        }
        if (m37.t >= m37.pause) {
            m37.parries = m37.failed = 0;
            m37_begin(K_DOES);
        }
        return 0;
    }
    if (m37.state == K_DOES) {
        s32 n = m37.t / 3;
        if (n < 7) {                    /* two quarter turns and a kick */
            return n == 6 ? toward | PAD_LK : n % 3 == 0 ? 2 : n % 3 == 1 ? 2 | toward : toward;
        }
        if ((m37.t > 60 && plw[1].wu.routine_no[1] == PLAYER_NORMAL && track[1].free) || m37.t > 600) {
            if (!m37.failed && m37.parries >= M37_WHOLE) {
                m37.done++;
            } else if (!m37.failed) {
                m37.done = 0;           /* walked or jumped out of it */
            }
#ifdef TRACE
            fprintf(stderr, "M37 over: parries %d failed %d done %d\n", (int)m37.parries, (int)m37.failed, (int)m37.done);
#endif
            m37_begin(K_AFTER);
        }
        return 0;
    }
    if (m37.t > 150 && free) {          /* time to strike back */
        m37_begin(K_WAIT);
    }
    return 0;
}

static void m37_draw(void) {
    s32 x;
    if (!m37_pair()) {
        text("SIGUE PARA ELEGIR: KEN CONTRA CHUN-LI", 82, 38, 0xFFFFFF);
        return;
    }
    if (m37.failed) {
        number(m37.failed, text("FALLASTE EN EL GOLPE ", 124, 38, 0xFF7060), 38, 0xFF7060, 0);
    } else if (m37.state == K_WAIT) {
        text("MOMENTO 37: ESPERA LA SUPER", 111, 38, 0xFFFFFF);
    } else if (m37.state == K_AFTER && m37.parries >= M37_WHOLE) {
        text("COMPLETO! AHORA CASTIGA", 122, 38, 0x60FF60);
    } else if (m37.state == K_AFTER && !m37.parries) {
        text("NO TE ALCANZO", 153, 38, 0xB0B0B0);
    } else {
        number(m37.parries, text("PARRIES ", 164, 38, 0x60FF60), 38, 0x60FF60, 0);
    }
    x = number(m37.done, text("SEGUIDOS ", 130, 46, 0xB0B0B0), 46, 0xFFFFFF, 0);
    number(m37.best, text("  MAX PARRIES ", x, 46, 0xB0B0B0), 46, 0xFFFFFF, 0);
}

/* ---- the hit confirm drill: a normal blow, and a super art only if it went in. The dummy draws for each try whether it guards */
enum { C_NONE, C_DONE, C_HELD, C_LATE, C_MISSED, C_NOT, C_WASTED, C_NO_BLOW };
static struct {
    s32 open, hit, super;       /* a try is under way; its blow went in; the super art has been done */
    s32 t, quiet, stop, ok;
    s32 wait, since;            /* the try before is not over yet; pictures since what was said of it */
    s32 result, row, best, good, tries;
} hc;

static void hc_say(s32 result) {
    hc.result = result;
    hc.open = 0;
    hc.wait = 1;                /* what else arrives belongs to it */
    hc.since = 0;
    if (result != C_NO_BLOW) {
        hc.tries++;
        if (result == C_DONE || result == C_HELD) {
            hc.good++;
            hc.row++;
            hc.best = hc.row > hc.best ? hc.row : hc.best;
        } else {
            hc.row = 0;
        }
        hc_block = chance(2);
        was_hit = 0;            /* the next try is not guarded for this one's blow */
    }
#ifdef TRACE
    fprintf(stderr, "CONFIRM %d blocks next %d good %d of %d picture %d\n", (int)result, (int)hc_block, (int)hc.good, (int)hc.tries, (int)hw_frame);
#endif
}

static void hc_watch(s32 after) {
    PLW* d = &plw[1];
    s32 n = d->wu.routine_no[2], arrived, guarded, started, ok;
    if (!after) {
        hc.stop = d->wu.dm_stop;
        return;
    }
    ok = plw[0].sa->ok;
    started = ok == -1 && hc.ok != -1;
    hc.ok = ok;
    arrived = (d->wu.dm_stop != 0 && d->wu.dm_stop != hc.stop && d->wu.routine_no[1] == PLAYER_DAMAGE) || (hc.super && d->wu.routine_no[1] == PLAYER_CAUGHT);
    guarded = d->wu.routine_no[1] == PLAYER_DAMAGE && n >= 4 && n <= 7;
    if (!hc.open) {
        hc.since++;
        if (hc.wait && ok != -1 && track[0].free && track[1].free) {
            hc.wait = 0;
        }
        if (started) {
            if (hc.since < 90 && (hc.result == C_NOT || hc.result == C_HELD)) {   /* too late for the blow just judged */
                if (hc.result == C_HELD) {
                    hc.good--;
                    hc.row = 0;
                }
                hc.result = hc.result == C_HELD ? C_WASTED : C_LATE;
                hc.wait = 1;
#ifdef TRACE
                fprintf(stderr, "CONFIRM turned %d good %d of %d picture %d\n", (int)hc.result, (int)hc.good, (int)hc.tries, (int)hw_frame);
#endif
            } else if (!hc.wait) {
                hc_say(C_NO_BLOW);
            }
        } else if (arrived && ok != -1 && !hc.wait) {
            hc.open = 1;
            hc.hit = !guarded;
            hc.super = hc.t = hc.quiet = 0;
        }
        return;
    }
    hc.t++;
    if (started) {
        hc.super = 1;
        hc.t = hc.quiet = 0;
        return;                 /* what arrived in this picture was the blow before it */
    }
    if (hc.super && arrived) {
        hc_say(!hc.hit ? C_WASTED : guarded ? C_LATE : C_DONE);
        return;
    }
    hc.quiet = track[0].free && track[1].free ? hc.quiet + 1 : 0;
    if (hc.quiet > 12 || hc.t > 300) {
        hc_say(hc.super ? (hc.hit ? C_MISSED : C_WASTED) : hc.hit ? C_NOT : C_HELD);
    }
}

static void hc_draw(void) {
    static const struct { const char* word; u32 rgb; } said[] = {
        { "GOLPE NORMAL, Y SUPER SOLO SI ENTRA", 0xFFFFFF }, { "CONFIRMADO!", 0x60FF60 }, { "BIEN: BLOQUEO Y TE LA GUARDASTE", 0x60FF60 },
        { "TARDE: ALCANZO A BLOQUEAR", 0xFFD040 }, { "LA SUPER NO LLEGO", 0xFFD040 }, { "ENTRO Y NO CONFIRMASTE", 0xFF7060 },
        { "LA BLOQUEO: REGALASTE LA SUPER", 0xFF7060 }, { "PRIMERO UN GOLPE NORMAL", 0x80C0FF },
    };
    const char* word = said[hc.result].word;
    s32 x;
    text(word, 192 - (s32)strlen(word) * 3, 38, said[hc.result].rgb);
    x = number(hc.row, text("SEGUIDOS ", 84, 46, 0xB0B0B0), 46, 0xFFFFFF, 0);
    x = number(hc.best, text("  MEJOR ", x, 46, 0xB0B0B0), 46, 0xFFFFFF, 0);
    x = number(hc.good, text("  BIEN ", x, 46, 0xB0B0B0), 46, 0xFFFFFF, 0);
    number(hc.tries, text(" DE ", x, 46, 0xB0B0B0), 46, 0xFFFFFF, 0);
}

/* ---- three drills in which the dummy acts by itself and pad 1 answers: against a jump in, against a move that leaves it open,
 * and against throws */
enum { Q_WAIT, Q_WIN, Q_LOST, Q_GUARDED, Q_MISSED, Q_EARLY };
static struct {
    s32 open, t, pause, after;          /* a try is under way; pictures of it; the dummy's wait; pictures since its end */
    s32 life, other, stop[2], swung, was_open, caught;
    s32 result, row, best, good, tries;
} drill;

static void drill_say(s32 result) {
    drill.result = result;
    drill.open = drill.after = 0;
    drill.tries++;
    if (result == Q_WIN) {
        drill.good++;
        drill.row++;
        drill.best = drill.row > drill.best ? drill.row : drill.best;
    } else {
        drill.row = 0;
    }
#ifdef TRACE
    fprintf(stderr, "DRILL %d result %d good %d of %d picture %d\n", (int)IS(O_DRILL), (int)result, (int)drill.good, (int)drill.tries, (int)hw_frame);
#endif
}

/* whether a blow has just reached fighter p, and if it met the guard */
static s32 reached(s32 p, s32* guarded) {
    PLW* w = &plw[p];
    s32 n = w->wu.routine_no[2];
    *guarded = n >= 4 && n <= 7;
    return w->wu.routine_no[1] == PLAYER_DAMAGE && w->wu.dm_stop != 0 && w->wu.dm_stop != drill.stop[p];
}

static void drill_watch(s32 after) {
    s32 mine, theirs, mine_guarded, theirs_guarded, p;
    if (!after) {
        for (p = 0; p < 2; p++) {
            drill.stop[p] = plw[p].wu.dm_stop;
        }
        /* the dummy's move has had its chance to hit and it is not yet itself again */
        drill.swung |= drill.open && can_hit(&plw[1].wu);
        drill.was_open = drill.swung && !can_hit(&plw[1].wu);
        return;
    }
    if (!drill.open) {
        return;
    }
    mine = reached(0, &mine_guarded);
    theirs = reached(1, &theirs_guarded);
    drill.t++;
    switch (IS(O_DRILL)) {
    case X_AIRBORNE:
        if (mine) {
            drill_say(mine_guarded ? Q_GUARDED : Q_LOST);
        } else if (theirs && !theirs_guarded) {
            drill_say(Q_WIN);           /* in the air, or as it lands */
        } else if (drill.t > 20 && plw[1].wu.xyz[1].disp.pos <= 0 && ++drill.other > 6) {
            drill_say(Q_MISSED);
        }
        break;
    case X_PUNISH:
        if (mine && !mine_guarded) {
            drill_say(Q_LOST);
        } else if (theirs && !theirs_guarded) {
            drill_say(drill.was_open ? Q_WIN : Q_EARLY);
        } else if (drill.t > 20 && plw[1].wu.routine_no[1] == PLAYER_NORMAL && plw[1].wu.xyz[1].disp.pos <= 0) {
            drill_say(Q_MISSED);        /* it may act again */
        }
        break;
    case X_THROW:
        if (plw[0].wu.routine_no[1] == PLAYER_CAUGHT) {
            drill.caught = 1;
        }
        if (drill.caught) {
            if (plw[0].wu.vital_new < drill.life) {
                drill_say(Q_LOST);
            } else if (plw[0].wu.routine_no[1] != PLAYER_CAUGHT && ++drill.other > 20) {
                drill_say(Q_WIN);
            }
        } else if (theirs && !theirs_guarded) {
            drill_say(Q_WIN);           /* stopped before it took hold */
        } else if (drill.t > 45) {
            drill.open = 0;             /* out of reach: not a try */
        }
        break;
    }
}

static void drill_begin(void) {
    drill.open = 1;
    drill.t = drill.other = drill.caught = drill.swung = 0;
    drill.life = plw[0].wu.vital_new;
}

/* the move that the dummy of the punishing drill does by itself */
static s32 drill_has_move(void) {
    return My_char[1] == KEN || My_char[1] == 2 || My_char[1] == 14;   /* Ken, Ryu, Akuma */
}

static u32 drill_hands(void) {
    s32 far = plw[1].wu.xyz[0].disp.pos - plw[0].wu.xyz[0].disp.pos, kind = IS(O_DRILL), reach, t;
    u32 toward = far > 0 ? 4 : 8;
    s32 free = plw[1].wu.routine_no[1] == PLAYER_NORMAL && track[0].free && track[1].free && plw[1].wu.xyz[1].disp.pos <= 0;
    far = far > 0 ? far : -far;
    reach = kind == X_AIRBORNE ? 150 : kind == X_PUNISH ? 64 : 56;
    if (!drill.open) {
        drill.after++;
        if (!free || drill.after < 40) {
            drill.pause = 0;
            return 0;
        }
        if (far > reach && (kind != X_THROW || far > reach + 8)) {
            return toward;
        }
        if (kind == X_AIRBORNE && far < reach - 24 && drill.after < 130) {     /* too close: it would jump over */
            return toward ^ 0xC;
        }
        if (drill.pause == 0) {
            drill.pause = drill.after + 10 + chance(90);
        }
        if (drill.after < drill.pause) {
            return 0;
        }
        drill_begin();
    }
    t = drill.t;
    switch (kind) {
    case X_AIRBORNE:                    /* jumps forward and kicks on the way down */
        return t < 5 ? 1 | toward : t >= 30 && t < 34 ? 0x400 : 0;
    case X_PUNISH:                      /* a rising punch */
        return t < 3 ? toward : t < 6 ? 2 : t < 9 ? 2 | toward | PAD_HP : 0;
    default:                            /* walks in and throws */
        return t < 3 ? toward : t < 6 ? PAD_LP | PAD_LK : 0;
    }
}

static void drill_draw(void) {
    static const struct { const char* ask; const char* win; const char* lost; const char* guarded; const char* missed; const char* early; } said[3] = {
        { "PEGALE MIENTRAS ESTA EN EL AIRE", "ANTIAEREO!", "TE PEGO EN EL SALTO", "SOLO BLOQUEASTE", "CAYO SIN CASTIGO", "" },
        { "BLOQUEA Y CASTIGA ANTES DE QUE SE RECUPERE", "CASTIGADO!", "TE PEGO", "", "TARDE: YA SE RECUPERO", "LE GANASTE DE MANO, NO FUE CASTIGO" },
        { "GOLPE BAJO Y DEBIL JUNTOS PARA ESCAPAR", "ESCAPASTE!", "TE AGARRO", "", "", "" },
    };
    s32 kind = IS(O_DRILL) - X_AIRBORNE, x;
    const char* word = drill.result == Q_WIN ? said[kind].win : drill.result == Q_LOST ? said[kind].lost : drill.result == Q_GUARDED ? said[kind].guarded :
                       drill.result == Q_MISSED ? said[kind].missed : drill.result == Q_EARLY ? said[kind].early : said[kind].ask;
    u32 rgb = drill.result == Q_WIN ? 0x60FF60 : drill.result == Q_WAIT ? 0xFFFFFF : drill.result == Q_LOST ? 0xFF7060 : 0xFFD040;
    if (kind == X_PUNISH - X_AIRBORNE && !drill_has_move() && IS(O_DUMMY) == D_STAND) {
        word = "GRABA UN ATAQUE DEL RIVAL (O ELIGE A KEN)";
    }
    text(word, 192 - (s32)strlen(word) * 3, 38, rgb);
    x = number(drill.row, text("SEGUIDOS ", 84, 46, 0xB0B0B0), 46, 0xFFFFFF, 0);
    x = number(drill.best, text("  MEJOR ", x, 46, 0xB0B0B0), 46, 0xFFFFFF, 0);
    x = number(drill.good, text("  BIEN ", x, 46, 0xB0B0B0), 46, 0xFFFFFF, 0);
    number(drill.tries, text(" DE ", x, 46, 0xB0B0B0), 46, 0xFFFFFF, 0);
}

/* ---- the parry help: the four windows of pad 1 as they run, and for each blow that arrives, how its tap fell */

enum { H_NONE, H_PARRY, H_EARLY, H_LATE, H_NO_TAP, H_WASTED };
#define KINDS 4
#define HELP_OLD 30             /* a tap older than this was not meant for the blow */
static const s8 parry_slot[KINDS][2] = { { 3, 3 }, { 4, 4 }, { 5, 6 }, { 12, 12 } };  /* forward, down, in the air, against a jump */
static struct {
    s32 now[KINDS], top[KINDS], ago[KINDS];
    s32 blow, stop, waited;     /* pictures since the last blow; before this one is looked at; since one without a tap */
    s32 result, by, since;
} help;

static void help_say(s32 result, s32 by) {
    help.result = result;
    help.by = by;
    help.since = 0;
}

static void help_watch(s32 after) {
    PLW* w = &plw[0];
    s32 k, n = w->wu.routine_no[2], rno = w->wu.routine_no[1], tap = -1;
    if (!after) {
        help.since++;
        help.blow++;
        for (k = 0; k < KINDS; k++) {
            s32 now = w->cp->waza_flag[parry_slot[k][0]], other = w->cp->waza_flag[parry_slot[k][1]];
            now = now > other ? now : other;
            if (now > help.now[k]) {
                help.ago[k] = 0;
                help.top[k] = now;
                if (help.waited) {
                    help_say(H_LATE, help.waited);
                    help.blow = help.waited = 0;
                }
            } else if (help.ago[k] < 99) {
                help.ago[k]++;
            }
            help.now[k] = now > 0 ? now : 0;
        }
        help.stop = w->wu.dm_stop;
        if (help.waited && ++help.waited > LATE_TIME) {
            help.waited = 0;
        }
        return;
    }
    if (w->wu.dm_stop == 0 || w->wu.dm_stop == help.stop) {
        return;                 /* nothing arrived in this picture */
    }
    for (k = 0; k < KINDS; k++) {
        if (help.top[k] && help.ago[k] < help.blow && help.ago[k] < HELP_OLD && (tap < 0 || help.ago[k] < help.ago[tap])) {
            tap = k;
        }
    }
    help.blow = help.waited = 0;
    if (rno != PLAYER_DAMAGE && n >= 31 && n <= 35) {
        help_say(H_PARRY, tap < 0 ? 0 : help.ago[tap]);
    } else if (tap < 0) {
        help_say(H_NO_TAP, 0);
        help.waited = 1;
    } else {
        s32 low = tap == 1;
        s32 window = help.top[tap] - blocking_term_tbl[sel_sp_ch_tbl[plw[1].wu.kind_of_waza >> 3] == 0][low] + 1;
        help_say(help.ago[tap] >= window ? H_EARLY : H_WASTED, help.ago[tap] - window + 1);
    }
#ifdef TRACE
    fprintf(stderr, "HELP %d by %d picture %d\n", (int)help.result, (int)help.by, (int)hw_frame);
#endif
}

#define GROUND 0x101828         /* as the menu's */

static void help_draw(void) {
    static const char* const name[KINDS] = { "ADELANTE", "ABAJO", "AIRE", "ANTIAEREO" };
    static const struct { const char* word; u32 rgb; } said[] = {
        { "", 0 }, { "PARRY! ANTES: ", 0x60FF60 }, { "TEMPRANO POR ", 0xFFD040 }, { "TARDE POR ", 0xFF7060 },
        { "SIN TOQUE", 0xB0B0B0 }, { "NO CONTO", 0xFFD040 },
    };
    s32 k, x, y = 56;
    fill(126, y - 2, 248, y + KINDS * 8 + (help.result && help.since < 90 ? 9 : 0), GROUND);
    for (k = 0; k < KINDS; k++, y += 8) {
        text(name[k], 128, y, help.now[k] ? WHITE : GREY);
        fill(188, y + 1, 188 + 20 * 3, y + 6, 0x202028);
        if (help.now[k]) {
            fill(188, y + 1, 188 + (help.now[k] < 20 ? help.now[k] : 20) * 3, y + 6, 0x40E0E0);
        }
    }
    if (help.result && help.since < 90) {
        x = text(said[help.result].word, 128, y, said[help.result].rgb);
        if (help.result >= H_PARRY && help.result <= H_LATE) {
            number(help.by, x, y, said[help.result].rgb, 0);
        }
    }
}

/* ---- the charges of pad 1, read from the game's own counters */

static void charge_draw(void) {
    static const char* const name[2] = { "CARGA ABAJO", "CARGA ATRAS" };
    static const s8 way[2] = { CMD_LV_DOWN, CMD_LV_BACK };
    s32 k, i, y = IS(O_HELP) ? 98 : IS(O_DRILL) && IS(O_DIST) ? 65 : 56;     /* under the distance, in a drill */
    for (k = 0; k < 2; k++) {
        s32 has = 0, best = 0, charged = 0, loose = 0;
        for (i = CMD_SA_GROUND; i < CMD_SLOTS; i++) {
            const s16* r;
            const WAZA_WORK* w = &waza_work[0][i];
            if (plw[0].cp->waza_flag[i] == -1) {
                continue;
            }
            r = (const s16*)((intptr_t*)pl_CMD[plw[0].player_number])[i] + CMD_HEAD_WORDS;
            if (r[0] != 2 || !(r[3] & way[k]) || r[2] <= 0) {
                continue;
            }
            has = 1;
            if (w->w_type == 2) {
                s32 left = w->w_lvr & CMD_LV_EXACT ? w->free2 : w->free1, part = (r[2] - left) * 60 / (r[2] + 1);
                best = part > best ? part : best;
                charged |= w->uni0.tame.flag;
            } else if (w->w_type) {
                loose = 1;          /* let go: the rest of the command is awaited */
            }
        }
        if (has) {
            fill(126, y - 1, 302, y + 8, GROUND);
            text(name[k], 128, y, GREY);
            fill(200, y + 1, 260, y + 6, 0x202028);
            if (charged || loose) {
                fill(200, y + 1, 260, y + 6, charged ? 0x40FF60 : 0xF0C020);
                text(charged ? "LISTA" : "SUELTA", 264, y, charged ? 0x60FF60 : 0xF0C020);
            } else if (best > 0) {
                fill(200, y + 1, 200 + best, y + 6, 0x3878F0);
            }
            y += 8;
        }
    }
}

static void distance_draw(void) {
    s32 d = plw[0].wu.xyz[0].disp.pos - plw[1].wu.xyz[0].disp.pos;
    s32 y = IS(O_DRILL) ? 55 : 46;      /* a drill counts on the line at 46 */
    fill(154, y - 1, 238, y + 8, GROUND);
    number(d < 0 ? -d : d, text("DISTANCIA ", 156, y, GREY), y, WHITE, 0);
}

static void counter_watch(void);

void train_hits(s32 after) {
    s32 p;
    if (EVENT) {
        return;
    }
    if (!after) {
        boxes_show();
    }
    if (!fighting() || EXE_flag || Game_pause) {
        return;
    }
    if (IS(O_DRILL) == X_RED && !recording) {
        red_watch(after);
    }
    if (IS(O_DRILL) == X_M37 && !recording) {
        m37_watch(after);
    }
    if (IS(O_DRILL) == X_CONFIRM && !recording) {
        hc_watch(after);
    }
    if (IS(O_DRILL) >= X_AIRBORNE && !recording) {
        drill_watch(after);
    }
    if (after) {
        counter_watch();
        if (IS(O_HELP) && !IS(O_DRILL)) {
            help_watch(1);
        }
        dummy_restore();
        for (p = 0; p < 2; p++) {
            track[p].stopped = plw[p].wu.hit_stop != 0;
        }
        return;
    }
    if (IS(O_HELP) && !IS(O_DRILL)) {
        help_watch(0);
    }
    boxes_take();
    frames_count();
    dummy_defend();
    if (IS(O_TECH) && plw[1].wu.routine_no[1] == PLAYER_CAUGHT) {
        plw[1].cat_break_reserve = 1;
    }
}

/* ---- between the frames: the gauges, the clock, and player 2's hands */

#define TAPE 900                /* 15 seconds */
static u16 tape[SLOTS][TAPE];
static s32 taped[SLOTS], slot, playing, recording;


static u32 turned(u32 held) {
    return (held & ~0xC) | (held & 4) << 1 | (held & 8) >> 1;
}

static s32 dummy_right(void) {  /* it looks to the right */
    return plw[0].wu.xyz[0].disp.pos >= plw[1].wu.xyz[0].disp.pos;
}

static s32 kept_life[2];        /* of the situation loaded last: the life that is refilled */

static void keep_filled(void) {
    static const s16 life[3] = { 160, 80, 16 };
    s32 p;
    Counter_low = 40;                   /* the clock */
    for (p = 0; p < 2; p++) {
        SA_WORK* sa = &super_arts[p];
        if (track[p].free) {
            if (++hurt[p].quiet > 40) {
                plw[p].wu.vital_new = kept_life[p] ? kept_life[p] : life[IS(O_LIFE)];
            }
        } else {
            hurt[p].quiet = 0;
        }
        if ((IS(O_ART) || IS(O_COUNTER) == C_SUPER || IS(O_DRILL) == X_M37 || IS(O_DRILL) == X_CONFIRM) && track[p].free && sa->ok != -1 && sa->ex == 0 && sa->store < sa->store_max) {
            sa->store = sa->store_max;
            if (sa->gauge_type == SA_GAUGE_TIMER) {
                sa->gauge.s.h = sa->gauge_len;
            } else {
                sa->gauge.i = 0;
            }
            sa_gauge_flash[p] |= 1;
        }
    }
}

/* the slot that a new recording goes to: the chosen one; with "AL AZAR", the first that is empty */
static s32 slot_to_record(void) {
    s32 i;
    if (IS(O_SLOT) < SLOTS) {
        return IS(O_SLOT);
    }
    for (i = 0; i < SLOTS - 1 && taped[i]; i++) {
    }
    return i;
}

/* the one that plays next: the chosen one, or one of those that have something */
static s32 slot_to_play(void) {
    s32 i, n = 0, full[SLOTS];
    if (IS(O_SLOT) < SLOTS) {
        return IS(O_SLOT);
    }
    for (i = 0; i < SLOTS; i++) {
        if (taped[i]) {
            full[n++] = i;
        }
    }
    return n ? full[chance(n)] : 0;
}

/* a pad frame of the recording; 0 between two rounds of it */
static u32 tape_hands(void) {
    u32 h;
    if (playing < 0 || ++playing >= taped[slot] + 30) {         /* half a second between rounds */
        playing = 0;
        slot = slot_to_play();
#ifdef TRACE
        fprintf(stderr, "SLOT %d of %d frames picture %d\n", (int)slot + 1, (int)taped[slot], (int)hw_frame);
#endif
        if (IS(O_DRILL) == X_PUNISH) {
            drill_begin();
        }
    }
    h = playing < taped[slot] ? tape[slot][playing] : 0;
    return dummy_right() ? h : turned(h);
}

/* ---- the counter: the dummy does a thing as soon as a stun is over */

#define COUNTER_AFTER 4         /* pictures that it goes on asking once free: the move starts in one of them */
static struct {
    s32 stun;                   /* what it is in: a W_, -1 none */
    s32 left;                   /* pictures to go on once free */
    s32 tape;                   /* the recording is being played for it */
} counter;

/* the command slot of the nth special that the dummy has, -1 none */
static s32 special_slot(s32 n) {
    s32 i;
    for (i = CMD_SP_GROUND; i < CMD_SA_AIR; i++) {
        if (plw[1].cp->waza_flag[i] != -1 && (plw[1].cp->btix[i] & CMD_BT_INDEX) != CMD_BT_NONE && !n--) {
            return i;
        }
    }
    return -1;
}

static s32 counter_slot(void) {
    s32 c = IS(O_COUNTER), i;
    if (c == C_SUPER) {
        i = plw[1].sa->nmsa_g_ix ? plw[1].sa->nmsa_g_ix : plw[1].sa->exsa_g_ix;     /* one blow, or a state */
        return i && i <= CMD_SP_GROUND ? i : -1;
    }
    return c >= C_SPECIAL && c < C_SUPER ? special_slot(c - C_SPECIAL) : -1;
}

/* the command of a slot in the numbers of a keypad, looking to the right, and its button: "236 P" */
static void command_name(s32 i, char* out) {
    const s16* r = (const s16*)((intptr_t*)pl_CMD[plw[1].player_number])[i] + CMD_HEAD_WORDS;
    s32 n = 0, k, ex = plw[1].cp->exdt[i][2] & CMD_EX_BUTTON;
    for (k = 0; k < 8 && n < 10 && r[0] != CMD_END; k++, r += 4) {
        s32 lv = r[3] & CMD_LV_MASK;
        char d = '5' + (lv & CMD_LV_FORWARD ? 1 : lv & CMD_LV_BACK ? -1 : 0) + (lv & CMD_LV_UP ? 3 : lv & CMD_LV_DOWN ? -3 : 0);
        if (r[0] == 2) {                        /* a charge */
            out[n++] = '[';
            out[n++] = d;
            out[n++] = ']';
        } else if (r[0] == 7) {                 /* all the way round */
            memcpy(out + n, "360", 3);
            n += 3;
        } else if (r[0] == 5) {                 /* a button again and again */
            memcpy(out + n, "XXXXX", 5);
            n += 5;
        } else if (lv) {
            out[n++] = d;
        }
    }
    out[n++] = ' ';
    out[n++] = ex >= CMD_EX_LK ? 'K' : 'P';
    out[n] = 0;
}

/* after the hits of a frame: what the dummy is in, and the special that it wants is kept as entered */
static void counter_watch(void) {
    PLW* d = &plw[1];
    s32 rno = d->wu.routine_no[1], n = d->wu.routine_no[2], now = -1, i;
    if (!IS(O_COUNTER) || IS(O_DRILL) || recording || IS(O_DUMMY) == D_CPU || IS(O_DUMMY) == D_PAD) {
        counter.stun = -1;
        counter.left = counter.tape = 0;
        return;
    }
    if (rno == PLAYER_CAUGHT) {
        now = W_RISE;
    } else if (rno == PLAYER_DAMAGE && !track[1].free) {
        now = n >= 4 && n <= 7 ? W_GUARD : n >= DAMAGE_AIR ? W_RISE : W_HIT;
    }
    if (now >= 0) {
        counter.stun = counter.stun == W_RISE ? W_RISE : now;
        counter.left = counter.tape = 0;
    } else if (counter.stun >= 0) {
        if (IS(O_WHEN) == W_ANY || IS(O_WHEN) == counter.stun) {
            if (IS(O_COUNTER) == C_PLAY) {
                counter.tape = taped[slot = slot_to_play()] > 0;
                playing = -1;
            } else {
                counter.left = COUNTER_AFTER;
            }
#ifdef TRACE
            fprintf(stderr, "COUNTER %d after %d picture %d\n", (int)IS(O_COUNTER), (int)counter.stun, (int)hw_frame);
#endif
        }
        counter.stun = -1;
    } else if (counter.left) {
        counter.left--;
    }
#ifdef TRACE
    {
        static s32 watch, was;
        watch = counter.left == COUNTER_AFTER ? 12 : watch ? watch - 1 : 0;
        if ((watch || playing >= 0) && was != (rno << 8 | n)) {
            fprintf(stderr, "DUMMY does %d/%d slot %d playing %d/%d picture %d\n", (int)rno, (int)n, (int)counter_slot(), (int)playing, (int)slot, (int)hw_frame);
        }
        was = rno << 8 | n;
    }
#endif
    i = counter_slot();
    if (i >= 0 && (counter.left || (counter.stun >= 0 && (IS(O_WHEN) == W_ANY || IS(O_WHEN) == counter.stun)))) {
        d->cp->waza_flag[i] = d->cp->reset[i] > 1 ? d->cp->reset[i] : CMD_RESET;
    }
}

/* the buttons of the counter, or -1: the dummy does what it was doing */
static s32 counter_hands(void) {
    s32 c = IS(O_COUNTER), armed = counter.left || (counter.stun >= 0 && (IS(O_WHEN) == W_ANY || IS(O_WHEN) == counter.stun)), i;
    if (counter.tape) {
        u32 h;
        if (playing + 1 >= taped[slot]) {
            counter.tape = 0;
            return -1;
        }
        playing++;
        h = tape[slot][playing];
        return dummy_right() ? h : turned(h);
    }
    if (!armed || c == C_PLAY) {
        return -1;
    }
    if (c == C_JUMP) {
        return 1;
    }
    if (c == C_THROW) {
        return ticks & 1 ? PAD_LP | PAD_LK : 0;
    }
    if (c == C_LOW) {
        return ticks & 1 ? 2 | PAD_LK : 2;
    }
    i = counter_slot();
    if (i < 0) {
        return -1;
    }
    /* a button that goes down or up every picture: whichever the move takes, there is one on its first free picture */
    return ticks & 1 ? cmdshot_conv_tbl[plw[1].cp->exdt[i][2] & CMD_EX_BUTTON] & PAD_SHOTS : 0;
}

static u32 dummy_hands(u32 pad2) {
    PLW* d = &plw[1];
    u32 h = 0;
    if (IS(O_DRILL) == X_M37 && m37_pair()) {
        return m37_hands();
    }
    if (IS(O_DRILL) == X_RED && IS(O_DUMMY) == D_STAND && My_char[1] == KEN) {
        return red_hands();
    }
    if (IS(O_DRILL) == X_CONFIRM && IS(O_DUMMY) >= D_CPU) {
        return 0;               /* the drill's dummy stands, crouches or jumps */
    }
    if (IS(O_DRILL) >= X_AIRBORNE) {
        if (IS(O_DRILL) != X_PUNISH || (drill_has_move() && IS(O_DUMMY) != D_PLAY)) {
            return drill_hands();
        }
        if (IS(O_DUMMY) != D_PLAY) {
            return 0;
        }
    }
    if (IS(O_STUN) == 2 && IS(O_DUMMY) != D_PAD && d->wu.routine_no[1] == PLAYER_DAMAGE && d->wu.routine_no[2] == DAMAGE_STUN) {
#ifdef TRACE
        fprintf(stderr, "STUNNED picture %d\n", (int)hw_frame);
#endif
        return ticks & 1 ? 1 | 4 | 0x70 : 2 | 8 | 0x700;       /* a new corner and three new buttons every picture */
    }
#ifdef TRACE
    if (d->wu.routine_no[1] == PLAYER_DAMAGE && d->wu.routine_no[2] == DAMAGE_STUN) {
        fprintf(stderr, "STUNNED picture %d\n", (int)hw_frame);
    }
#endif
    if (!IS(O_DRILL) && IS(O_DUMMY) != D_PAD) {
        s32 c = counter_hands();
        if (c >= 0) {
            return c;
        }
    }
    switch (IS(O_DUMMY)) {
    case D_CROUCH:
        h = 2;
        break;
    case D_JUMP:
        h = d->wu.xyz[1].disp.pos > 0 ? 0 : 1;
        break;
    case D_PAD:
        return pad2;
    case D_PLAY:
        if (taped[slot_to_record()] || IS(O_SLOT) == SLOTS) {
            h = tape_hands();
        }
        break;
    }
    if (IS(O_RISE) && d->wu.routine_no[1] == PLAYER_DAMAGE && d->wu.routine_no[2] >= DAMAGE_AIR) {
        h = ticks & 1 ? 2 : 0;
    }
    return h;
}

static void places(s32 a, s32 b) {
    if (plw[0].wu.routine_no[1] != PLAYER_NORMAL || plw[1].wu.routine_no[1] != PLAYER_NORMAL) {
        return;
    }
    plw[0].wu.xyz[0].disp.pos = a;
    plw[1].wu.xyz[0].disp.pos = b;
}

/* A situation: where the two and the camera are, life, super art and stun; not what they are doing. Loaded, the fighters are held
 * in their places and the camera in its own for a moment, and the pads wait. The other layers follow from the camera by themselves */
#define RESTORE_TIME 16
static struct {
    s32 held, camera, x[2], life[2], store[2], gauge[2], stun[2];
} spot;
static s32 restoring;

static void situation_save(void) {
    s32 p;
    spot.held = 1;
    spot.camera = bg_w.bgw[1].wxy[0].disp.pos;
    for (p = 0; p < 2; p++) {
        spot.x[p] = plw[p].wu.xyz[0].disp.pos;
        spot.life[p] = plw[p].wu.vital_new;
        spot.store[p] = super_arts[p].store;
        spot.gauge[p] = super_arts[p].gauge.i;
        spot.stun[p] = piyori_type[p].now.timer;
    }
}

static void situation_load(void) {
    if (spot.held) {
        restoring = RESTORE_TIME;
        kept_life[0] = spot.life[0];
        kept_life[1] = spot.life[1];
        playing = -1;                   /* the recording begins again */
        menu_open = 0;
    }
}

static void situation_restore(void) {
    s32 p;
    if (plw[0].wu.routine_no[1] != PLAYER_NORMAL || plw[1].wu.routine_no[1] != PLAYER_NORMAL) {
        restoring--;                    /* once both stand */
        return;
    }
    places(spot.x[0], spot.x[1]);
    bg_w.bgw[1].wxy[0].disp.pos = bg_w.bgw[1].xy[0].disp.pos = spot.camera;
    for (p = 0; p < 2; p++) {
        plw[p].wu.vital_new = spot.life[p];
        super_arts[p].store = spot.store[p];
        super_arts[p].gauge.i = spot.gauge[p];
        piyori_type[p].now.timer = spot.stun[p];
        sa_gauge_flash[p] |= 1;
    }
    restoring--;
#ifdef TRACE
    if (!restoring) {
        fprintf(stderr, "SITUATION loaded: stun %d %d picture %d camera %d/%d x %d/%d %d/%d\n", (int)piyori_type[0].now.timer, (int)piyori_type[1].now.timer, (int)hw_frame, bg_w.bgw[1].wxy[0].disp.pos, spot.camera,
                plw[0].wu.xyz[0].disp.pos, spot.x[0], plw[1].wu.xyz[0].disp.pos, spot.x[1]);
    }
#endif
}

/* as when a new challenger comes in: the game itself wipes the screen and goes to the player select */
static void to_select(void) {
    Break_Into = 1;
    Stop_Combo = 1;
    E_No0 = E0_FIGHT;
    E_No1 = 1;
    E_No2 = 0;
    E_No3 = 0;
    E_Timer = 1;
    Sel_PL_Complete[0] = Sel_PL_Complete[1] = 0;
    Sel_Arts_Complete[0] = Sel_Arts_Complete[1] = 0;
    plw[1].wu.operator = 1;
}

/* the menu of the event also opens over the player select */
static s32 choosing(void) {
    return EVENT && G_No0 == G0_GAME && G_No1 == G1_SELECT && G_No2 == G2_SEL_MAIN && !Break_Into;
}

/* the tune of the menu, over the player select: there the fighters of the next match are not in the sound memory yet */
static void listen(void) {
    u16 codes[3], needs;
    if (train_music(codes, &needs)) {
        sound_alone = 1;
        train_tune[0] = codes[0];
        bgm_master_vol = codes[0] >= CODE ? 0 : bgm_master_vol_init;
        sound_request(codes[0]);
        sound_alone = 0;
    }
}

static void listen_end(void) {
    if (train_tune[0]) {
        train_tune[0] = 0;
        if (choosing()) {
            sound_request(music_now);
        }
    }
}

/* the menu, with either pad; what went down in this frame */
static void menu_frame(u32 down) {
    s32 step = down & 8 ? 1 : down & 4 ? -1 : 0, o, n;
    if (down) {
        kept_said = 0;
    }
    if (down & PAD_START) {
        menu_open = 0;
        return;
    }
    if (down & 3) {
        n = ROWS + !EVENT;              /* the training has the row of the pages above */
        o = cursor + !EVENT;
        cursor = (o + (down & 1 ? n - 1 : 1)) % n - !EVENT;
        aside = 0;
        return;
    }
    if (!EVENT && !aside && (cursor < 0 ? step : down & (PAD_HP | PAD_HK))) {
        step = step ? step : down & PAD_HK ? 1 : -1;
        page = (page + PAGES + step) % PAGES;
        cursor = cursor < 0 ? -1 : 0;
        return;
    }
    if (cursor < 0) {
        return;
    }
    o = ROW(cursor);
    if (down & (PAD_LP | PAD_LK)) {
        step = step ? step : 1;
        switch (o) {
        case O_GO:
            menu_open = 0;
            return;
        case O_RECORD:
            recording = 1;
            slot = slot_to_record();
            taped[slot] = 0;
            menu_open = 0;
            return;
        case O_CENTER:
            places(bg_w.bgw[1].pos_x_work - 0x58, bg_w.bgw[1].pos_x_work + 0x58);
            menu_open = 0;
            return;
        case O_CORNER:
            places(bg_w.bgw[1].pos_x_work + 0x2000, bg_w.bgw[1].pos_x_work + 0x2000);
            menu_open = 0;
            return;
        case O_STEP:
            stepping = aside = 1;
            return;
        case O_SAVE:
            situation_save();
#ifdef TRACE
            fprintf(stderr, "SITUATION saved: camera %d life %d %d x %d %d stun %d %d\n", spot.camera, spot.life[0], spot.life[1], spot.x[0], spot.x[1], (int)spot.stun[0], (int)spot.stun[1]);
#endif
            return;
        case O_LOAD:
            situation_load();
            return;
        case O_SELECT:
            if (surv.on) {
                survival_new();
            }
            if (G_No1 == G1_FIGHT) {
                to_select();
            }
            menu_open = 0;
            return;
        case O_KEEP: {
            s8 all[TRAIN_KEPT];
            memset(all, 0, sizeof(all));
            for (n = 0; n < OPTIONS; n++) {
                all[n] = IS(n);
            }
            kept_said = plat_keep(all, train_best) ? 1 : -1;
            return;
        }
        case O_MUSIC:
            if (choosing() && !(down & 15)) {
                listen();
                return;
            }
            break;
        case O_HOME:
            plat_home();
            return;
        }
    }
    if (step == 0) {
        return;
    }
    if (o == O_STAGE) {
        s32 low = EVENT ? AT_RANDOM : 0;
        n = STAGES + SECOND + 1 - low;
        IS(o) = (IS(o) - low + n + step) % n + low;
    } else if (o == O_MUSIC) {
        n = TUNES + SECOND_TUNED + MORE_TUNES + 1;
        IS(o) = (IS(o) + n + step) % n;
    } else if (option[o].names) {
        for (n = 0; option[o].names[n]; n++) {
        }
        IS(o) = (IS(o) + n + step) % n;
        if (o == O_DUMMY) {
            playing = -1;
        }
        if (o == O_LIFE) {
            kept_life[0] = kept_life[1] = 0;
        }
        if (o == O_SECOND && !IS(o)) {      /* off: nor what was chosen */
            IS(O_STAGE) = IS(O_STAGE) > STAGES ? 0 : IS(O_STAGE);
            IS(O_MUSIC) = IS(O_MUSIC) > TUNES ? 0 : IS(O_MUSIC);
        }
    }
}

/* What comes after a match of the event. Asked, if so chosen, over the last picture of the winner scene, which goes on; without an
 * answer the same two fight again */
#define ASK_TIME 600
static s32 asking, ask_row, ask_left;
void Game01_Sub(void);
void BGM_Stop(void);
void sc_vram_to_ram(void);

static void again(void) {
    s32 p;
    Game01_Sub();
    sc_vram_to_ram();
    BGM_Stop();
    Cover_Timer = 24;
    appear_type = APPEAR_ENTRY;
    Bonus_Game_Flag = 0;
    G_No1 = G1_FIGHT;
    G_No2 = G2_FIGHT_INIT;
    G_No3 = 0;
    E_No0 = E0_FIGHT;
    E_No1 = E_No2 = E_No3 = 0;
    for (p = 0; p < 2; p++) {
        plw[p].wu.operator = 1;
        Operator_Status[p] = 1;
        E_Number[p][0] = E_Number[p][1] = E_Number[p][2] = E_Number[p][3] = 0;
    }
    Play_Type = PLAY_VS_PLAYER;
}

/* any of the fighters that can be chosen but the one just beaten; not Gill */
static void survival_foe(void) {
    s32 f;
    do {
        f = 1 + chance(20);
    } while (f == surv.foe || f == 15);
    surv.foe = f;
    surv.foe_art = chance(3);
}

static void survival_new(void) {
    surv.wins = surv.over = 0;
    surv.life = 160;
    survival_foe();
}

/* from the winner scene to the player select */
static void back_to_select(void) {
    s32 p;
    G_No1 = G1_SELECT;
    G_No2 = G2_SEL_INIT;
    G_No3 = 0;
    E_No0 = E0_SELECT;
    E_No1 = E_No2 = E_No3 = 0;
    Cover_Timer = 23;
    for (p = 0; p < 2; p++) {
        plw[p].wu.operator = 1;
        Operator_Status[p] = 1;
        Sel_PL_Complete[p] = Sel_Arts_Complete[p] = 0;
        E_Number[p][0] = E_Number[p][1] = E_Number[p][2] = E_Number[p][3] = 0;
    }
}

/* the winner scene is over; 1: do not go on to the arcade's next match */
s32 event_over(void) {
    s32 to = IS(O_AFTER);
    if (!EVENT) {
        return 0;
    }
    if (surv.on) {
        if (surv.over) {
            if (--surv.over == 0) {
                survival_new();
                back_to_select();
            }
        } else if (WINNER == 0) {
            surv.wins++;
            surv.life = surv.left + SURVIVAL_GAIN;
            surv.life = surv.life > 160 ? 160 : surv.life;
            survival_foe();
            back_to_select();
        } else {
            surv.over = SURVIVAL_OVER;
        }
        if (WINNER == 0 && surv.wins > train_best) {
            train_best = surv.wins;
            best_new = 1;
        }
#ifdef TRACE
        if (surv.over == 0 || surv.over == SURVIVAL_OVER) {
            fprintf(stderr, "SURVIVAL winner %d wins %d life %d foe %d over %d picture %d\n", (int)WINNER, (int)surv.wins, (int)surv.life, (int)surv.foe, (int)surv.over, (int)hw_frame);
        }
#endif
        return 1;
    }
    if (to == A_ASK) {
        if (!asking) {
            asking = 1;
            ask_row = 0;
            ask_left = ASK_TIME;
        }
        if (asking == 1) {
            return 1;
        }
        to = ask_row ? A_SELECT : A_AGAIN;
        asking = 0;
    }
    if (to == A_AGAIN) {
        again();
        return 1;
    }
    back_to_select();
    return 1;
}

static void ask_draw(void) {
    s32 n;
    fill(110, 84, 274, 142, 0xE0B040);
    fill(111, 85, 273, 141, 0x101828);
    text("OTRA PELEA?", 159, 90, YELLOW);
    for (n = 0; n < 2; n++) {
        if (n == ask_row) {
            fill(116, 103 + n * 12, 268, 113 + n * 12, 0x304870);
        }
        text(n ? "ELEGIR PERSONAJES" : "REVANCHA", 124, 105 + n * 12, n == ask_row ? WHITE : GREY);
    }
    text("REVANCHA EN ", 124, 130, GREY);
    number((ask_left + 59) / 60, 124 + 72, 130, WHITE, 0);
}

s32 train_paused(void) {
    if (stepping == 1) {                /* one frame, and back */
        stepping = 2;
        return 0;
    }
    stepping = 0;
    return menu_open;
}

/* the stage to set up, as in the option. At random: the same until the select is left, and not the one before */
static s32 drawn, before;
static s32 stage_choice(void) {
    s32 n = STAGES + SECOND, not_it;
    u32 lot;
    if (IS(O_STAGE) != AT_RANDOM) {
        drawn = 0;
        return IS(O_STAGE);
    }
    if (drawn == 0 || drawn > n) {
        lot = ticks * 2654435761u >> 16;
        not_it = before >= 1 && before <= n;
        drawn = lot % (n - not_it) + 1;
        drawn += not_it && drawn >= before;
        before = drawn;
#ifdef TRACE
        fprintf(stderr, "DRAWN %d of %d\n", drawn, n);
#endif
    }
    return drawn;
}

void train_controls(u16* io) {
    static u32 was, wait, repeat, since, phase_was, held, gone_was;
    u32 gone;
    u32 raw[2], p[2] = { 0, 0 }, any, down, phase = G_No0 << 8 | G_No1;
    if (!train_on) {
        return;
    }
    ticks++;
    if (G_No1 != G1_FIGHT) {
        surv.given = 0;
    }
    /* a pad that goes in a fight opens the menu, if somebody plays with it */
    gone = pads_gone & ~gone_was & (IS(EVENT ? O_FOE : O_DUMMY) == (EVENT ? 0 : D_PAD) ? 3 : 1);
    gone_was = fighting() ? pads_gone : 0;
    if (best_new && surv.over && surv.over < SURVIVAL_OVER - 10) {      /* the end is on the screen: the card takes a moment */
        best_new = 0;
        plat_keep(0, train_best);
    }
    if (EVENT) {        /* the arcade's own event mode, in the fights: nobody is asked for a coin nor to continue */
        Game_setting.Event = G_No0 == G0_GAME && (G_No1 == G1_FIGHT || G_No1 == G1_WINNER || G_No1 == G1_LOSER);
    }
    since = phase == phase_was ? since + 1 : 0;
    phase_was = phase;
    pads_take(io, raw);
    any = raw[0] | raw[1];
    down = any & ~was;
    repeat = any == was && any & 15 ? repeat + 1 : 0;
    if (repeat > 20 && repeat % 4 == 0) {
        down |= any & 15;
    }
    was = any;
    held = any & PAD_START ? held + 1 : 0;
    if (G_No0 != G0_GAME || G_No1 != G1_SELECT) {
        drawn = 0;
    }
    if (!any) {
        wait = 0;
    }
    if (asking == 1) {
        if (down & 3) {
            ask_row ^= 1;
            ask_left = ASK_TIME;
        }
        if (ask_left < ASK_TIME - 20 && down & (PAD_SHOTS | PAD_START)) {
            asking = 2;
            wait = 1;
        } else if (--ask_left <= 0) {
            ask_row = 0;
            asking = 2;
        }
    } else if (menu_open) {
        if (!fighting() && !choosing()) {
            menu_open = 0;
        } else {
            menu_frame(down);
            wait = 1;                   /* what closes the menu does not reach the game */
        }
        if (!menu_open) {
            listen_end();
        }
        if (stepping) {
            p[0] = raw[0] & ~(PAD_LP | PAD_LK | PAD_START);
            p[1] = dummy_hands(raw[1]);
        }
    } else if (fighting()) {
        /* the pause of the event can be locked: then only Start held down opens the menu */
        if (gone || (EVENT && !IS(O_PAUSE) ? held == 120 : down & PAD_START && !wait)) {
            menu_open = 1;
            if (recording) {
                recording = 0;
                IS(O_DUMMY) = D_PLAY;
                playing = -1;
            }
        } else {
            u32 mine = wait ? 0 : raw[0] & ~PAD_START;
            if (surv.on) {
                if (!surv.given) {              /* the life that was carried over */
                    surv.given = 1;
                    plw[0].wu.vital_new = surv.life;
                    surv.who = My_char[0];
                    surv.art = Super_Arts[0];
                }
                surv.left = plw[0].wu.vital_new > 0 ? plw[0].wu.vital_new : 0;
            }
            if (EVENT) {
                plw[1].wu.operator = IS(O_FOE) == 0;
                p[0] = mine;
                p[1] = wait || IS(O_FOE) ? 0 : raw[1] & ~PAD_START;
                pads_give(io, p);
                return;
            }
            if (IS(O_DRILL) == X_M37 && !m37_pair()) {
                to_select();
                return;
            }
            plw[1].wu.operator = IS(O_DUMMY) != D_CPU || recording || IS(O_DRILL) >= X_M37;
            keep_filled();
            if (restoring) {
                situation_restore();
                mine = 0;
            }
            if (recording) {            /* the first pad has player 2 */
                if (mine || taped[slot]) {
                    tape[slot][taped[slot]++] = dummy_right() ? mine : turned(mine);
                }
                p[1] = mine;
                if (taped[slot] == TAPE) {
                    recording = 0;
                    IS(O_DUMMY) = D_PLAY;
                    playing = -1;
                    wait = 1;
                }
            } else {
                p[0] = mine;
                p[1] = restoring ? 0 : dummy_hands(raw[1] & ~PAD_START);
            }
            history_add(0, p[0]);
            history_add(1, p[1]);
        }
    } else if (G_No0 == G0_GAME && G_No1 == G1_SELECT) {
        /* the first pad chooses for player 1, then for player 2; the second can choose for itself at any time */
        static s32 whose;
        s32 now = SP_No[0][0] == 2 || SP_No[0][0] == 4 || (SP_No[0][0] < 5 && SP_No[1][0] != 2 && SP_No[1][0] != 4) ? 0 : 1;
        now = EVENT && IS(O_FOE) == 0 ? 0 : now;             /* each with its own */
        if (now != whose) {
            whose = now;
            wait = 1;
        }
        if (surv.on) {
            Battle_Round[0] = Battle_Round[1] = 0;
        } else if (EVENT) {
            static u32 told;
            if (told == 0 && since == 90 || down & PAD_START && !wait) {        /* the first time by itself, so that it is known */
                told = 1;
                if (choosing()) {
                    menu_open = 1;
                    cursor = 1;
                }
            }
            Battle_Round[0] = Battle_Round[1] = IS(O_ROUNDS);
        }
        if (!EVENT && IS(O_DRILL) == X_M37) {
            m37_give();
        }
        p[whose] = wait ? 0 : raw[0] & ~PAD_START;
        p[1] |= wait && EVENT ? 0 : raw[1] & ~PAD_START;
        if (surv.on) {          /* pad 1 chooses its own the first time; the rest chooses itself */
            u32 punch = since % 40 < 4 ? PAD_LP : 0;
            p[0] = wait ? 0 : raw[0] & ~PAD_START;
            p[1] = 0;
            if (surv.wins) {
                give(0, surv.who, surv.art);
                p[0] = punch;
            }
            if (surv.wins || Sel_Arts_Complete[0]) {
                give(1, surv.foe, surv.foe_art);
                p[1] = punch;
            }
        }
        Select_Timer = 48;
        Unit_Of_Timer = 50;
        s32 choice = stage_choice();
        if (choice) {
            bg_w.stage = Battle_Country = choice - 1;
        }
        train_stage = 0;
#if EXTRA_STAGES
        if (choice > STAGES) {
            train_stage = choice - STAGES;
            bg_w.stage = Battle_Country = extras[train_stage - 1].host;
        }
#endif
        recording = aside = 0;
        spot.held = restoring = kept_life[0] = kept_life[1] = 0;
        memset(&red, 0, sizeof(red));
        memset(&help, 0, sizeof(help));
        memset(&counter, 0, sizeof(counter));
        counter.stun = -1;
        memset(&m37, 0, sizeof(m37));
        memset(&hc, 0, sizeof(hc));
        memset(&drill, 0, sizeof(drill));
        hc_block = 0;
        menu_open &= EVENT;
        track[0].free = track[1].free = 0;
        cells_used = boxes = shown_n = steps = owed = advantage_known = 0;
        hurt[0].best = hurt[1].best = hurt[0].combo = hurt[1].combo = 0;
        track[0].startup = track[1].startup = 0;
    } else if (G_No0 == G0_DEMO || G_No1 == G1_TITLE) {
        /* both starts, in turn */
        u32 t = since % 40;
        p[0] = t >= 4 && t < 8 ? PAD_START : 0;
        p[1] = t >= 14 && t < 18 ? PAD_START : 0;
    } else {
        p[0] = raw[0] & ~PAD_START;
        p[1] = raw[1] & ~PAD_START;
    }
    if (G_No0 == G0_GAME && G_No1 == G1_SELECT && !(plw[0].wu.operator && plw[1].wu.operator)) {
        u32 t = since % 40;
        p[0] |= !plw[0].wu.operator && t >= 4 && t < 8 ? PAD_START : 0;
        p[1] |= !plw[1].wu.operator && t >= 14 && t < 18 ? PAD_START : 0;
    }
    pads_give(io, p);
}

void train_option(s32 n, s32 value) {
    if (n >= 0 && n < OPTIONS) {
        IS(n) = value;
    }
}

/* only what may be: the file may be of another disc, with other stages or tunes */
void train_kept(const s8* from) {
    s32 o, n;
    for (o = 0; o < OPTIONS; o++) {
        n = 0;
        if (o == O_STAGE) {
            n = STAGES + EXTRA_STAGES + 1;
        } else if (o == O_MUSIC) {
            n = TUNES + EXTRA_TUNED + EXTRA_TUNES + 1;
        } else if (option[o].names && o != O_DRILL) {       /* a drill may take one to the select: it is chosen each time */
            while (option[o].names[n]) {
                n++;
            }
        }
        if (from[o] < n && (from[o] >= 0 || (o == O_STAGE && from[o] == AT_RANDOM))) {
            IS(o) = from[o];
        }
    }
    if (IS(O_DUMMY) == D_PLAY) {        /* the recordings are not kept */
        IS(O_DUMMY) = D_STAND;
    }
    if (!IS(O_SECOND)) {
        IS(O_STAGE) = IS(O_STAGE) > STAGES ? 0 : IS(O_STAGE);
        IS(O_MUSIC) = IS(O_MUSIC) > TUNES ? 0 : IS(O_MUSIC);
    }
}

void train_begin(s32 on) {
    surv.on = on == TRAIN_SURVIVAL;
    if (surv.on) {
        on = TRAIN_EVENT;
        IS(O_FOE) = 1;          /* the CPU */
        IS(O_ROUNDS) = 0;
        IS(O_STAGE) = AT_RANDOM;
        survival_new();
    }
    train_on = on;
    if (on) {
        hw_setting[HW_FREE_PLAY] = 0;
        if (!EVENT) {
            IS(O_STAGE) = IS(O_STAGE) == AT_RANDOM ? 0 : IS(O_STAGE);       /* the event's only */
            hw_setting[HW_ROUNDS_2P] = 0;       /* one */
        } else if (hw_setting[HW_ROUNDS_2P] >= 0 && !surv.on) {
            IS(O_ROUNDS) = hw_setting[HW_ROUNDS_2P];
        }
    }
}

/* ---- the letters, 5x7, a byte a column with the top in bit 0 */

static const u8 letters[64][5] = {
    { 0, 0, 0, 0, 0 }, { 0, 0, 0x5F, 0, 0 }, { 0, 7, 0, 7, 0 }, { 0x14, 0x7F, 0x14, 0x7F, 0x14 }, { 0x24, 0x2A, 0x7F, 0x2A, 0x12 }, { 0x23, 0x13, 8, 0x64, 0x62 },
    { 0x36, 0x49, 0x56, 0x20, 0x50 }, { 0, 8, 7, 3, 0 }, { 0, 0x1C, 0x22, 0x41, 0 }, { 0, 0x41, 0x22, 0x1C, 0 }, { 0x2A, 0x1C, 0x7F, 0x1C, 0x2A },
    { 8, 8, 0x3E, 8, 8 }, { 0, 0x80, 0x70, 0x30, 0 }, { 8, 8, 8, 8, 8 }, { 0, 0, 0x60, 0x60, 0 }, { 0x20, 0x10, 8, 4, 2 },
    { 0x3E, 0x51, 0x49, 0x45, 0x3E }, { 0, 0x42, 0x7F, 0x40, 0 }, { 0x72, 0x49, 0x49, 0x49, 0x46 }, { 0x21, 0x41, 0x49, 0x4D, 0x33 }, { 0x18, 0x14, 0x12, 0x7F, 0x10 },
    { 0x27, 0x45, 0x45, 0x45, 0x39 }, { 0x3C, 0x4A, 0x49, 0x49, 0x31 }, { 0x41, 0x21, 0x11, 9, 7 }, { 0x36, 0x49, 0x49, 0x49, 0x36 }, { 0x46, 0x49, 0x49, 0x29, 0x1E },
    { 0, 0, 0x14, 0, 0 }, { 0, 0x40, 0x34, 0, 0 }, { 0, 8, 0x14, 0x22, 0x41 }, { 0x14, 0x14, 0x14, 0x14, 0x14 }, { 0, 0x41, 0x22, 0x14, 8 }, { 2, 1, 0x59, 9, 6 },
    { 0x3E, 0x41, 0x5D, 0x59, 0x4E }, { 0x7C, 0x12, 0x11, 0x12, 0x7C }, { 0x7F, 0x49, 0x49, 0x49, 0x36 }, { 0x3E, 0x41, 0x41, 0x41, 0x22 }, { 0x7F, 0x41, 0x41, 0x41, 0x3E },
    { 0x7F, 0x49, 0x49, 0x49, 0x41 }, { 0x7F, 9, 9, 9, 1 }, { 0x3E, 0x41, 0x41, 0x51, 0x73 }, { 0x7F, 8, 8, 8, 0x7F }, { 0, 0x41, 0x7F, 0x41, 0 },
    { 0x20, 0x40, 0x41, 0x3F, 1 }, { 0x7F, 8, 0x14, 0x22, 0x41 }, { 0x7F, 0x40, 0x40, 0x40, 0x40 }, { 0x7F, 2, 0x1C, 2, 0x7F }, { 0x7F, 4, 8, 0x10, 0x7F },
    { 0x3E, 0x41, 0x41, 0x41, 0x3E }, { 0x7F, 9, 9, 9, 6 }, { 0x3E, 0x41, 0x51, 0x21, 0x5E }, { 0x7F, 9, 0x19, 0x29, 0x46 }, { 0x26, 0x49, 0x49, 0x49, 0x32 },
    { 3, 1, 0x7F, 1, 3 }, { 0x3F, 0x40, 0x40, 0x40, 0x3F }, { 0x1F, 0x20, 0x40, 0x20, 0x1F }, { 0x3F, 0x40, 0x38, 0x40, 0x3F }, { 0x63, 0x14, 8, 0x14, 0x63 },
    { 3, 4, 0x78, 4, 3 }, { 0x61, 0x59, 0x49, 0x4D, 0x43 }, { 0, 0x7F, 0x41, 0x41, 0 }, { 2, 4, 8, 0x10, 0x20 }, { 0, 0x41, 0x41, 0x7F, 0 }, { 4, 2, 1, 2, 4 }, { 0x40, 0x40, 0x40, 0x40, 0x40 }
};

void train_glyph(u32 c, u8* dots) {
    static const s8 way[10][2] = { { 0, 0 }, { -1, 1 }, { 0, 1 }, { 1, 1 }, { -1, 0 }, { 0, 0 }, { 1, 0 }, { -1, -1 }, { 0, -1 }, { 1, -1 } };
    s32 x, y;
    for (x = 0; x < 64; x++) {
        dots[x] = 0;
    }
    for (y = 0; y < 7; y++) {
        for (x = 0; x < 7; x++) {
            s32 on;
            if (c == 5) {
                on = x >= 2 && x <= 4 && y >= 2 && y <= 4;
            } else if (c >= 1 && c <= 9) {
                /* a triangle whose point is where it goes */
                s32 dx = way[c][0], dy = way[c][1], u = x - 3, v = y - 3, along = u * dx + v * dy, side = u * dy - v * dx;
                side = side < 0 ? -side : side;
                on = along >= -1 && side <= 2 - along;
                on = dx && dy ? u * dx + v * dy >= 1 && u * dx >= -2 && v * dy >= -2 && u * dx <= 2 && v * dy <= 2 : on;
            } else {
                on = c >= 32 && c < 96 && x < 5 && letters[c - 32][x] >> y & 1;
            }
            if (on) {
                dots[y * 8 + x] = 1;
            }
        }
    }
    for (y = 7; y > 0; y--) {           /* a shadow */
        for (x = 7; x > 0; x--) {
            if (!dots[y * 8 + x] && dots[(y - 1) * 8 + x - 1] == 1) {
                dots[y * 8 + x] = 2;
            }
        }
    }
}

/* ---- the drawing */

static s32 text(const char* s, s32 x, s32 y, u32 rgb) {
    for (; *s; s++, x += 6) {
        u32 c = (u8)*s;
        c = c >= 'a' && c <= 'z' ? c - 32 : c;
        if (c != ' ') {
            vb_glyph(c, x, y, rgb);
        }
    }
    return x;
}

static s32 number(s32 n, s32 x, s32 y, u32 rgb, s32 sign) {
    char s[12];
    s32 i = 11;
    u32 v = n < 0 ? -n : n;
    s[i] = 0;
    do {
        s[--i] = '0' + v % 10;
        v /= 10;
    } while (v && i > 1);
    if (n < 0 || sign) {
        s[--i] = n < 0 ? '-' : '+';
    }
    return text(s + i, x, y, rgb);
}

static s32 wrap(s32 v) {
    v &= 0x3FF;
    return v & 0x200 ? v - 0x400 : v;
}

static void fill(s32 l, s32 t, s32 r, s32 b, u32 rgb) {
    l = l < 0 ? 0 : l;
    t = t < 0 ? 0 : t;
    r = r > 384 ? 384 : r;
    b = b > 224 ? 224 : b;
    if (l < r && t < b) {
        vb_fill(l, t, r, b, rgb);
    }
}

static void boxes_draw(s32 zx, s32 zy) {
    s32 k, i;
    for (k = 0; k < BOX_KINDS; k++) {
        if (IS(O_BOXES) == 1 && (k == B_PUSH || k == B_CAUGHT)) {
            continue;
        }
        for (i = 0; i < shown_n; i++) {
            const BOX* b = &shown[i];
            const u16* g = (const u16*)(hw_video_reg + b->family * 4);
            s32 l, r, t, m;
            if (b->kind != k) {
                continue;
            }
            /* as video.c places a sprite, then its zoom */
            l = wrap(b->l + (g[0] & 0x3FF) + 1);
            r = l + b->r - b->l;
            m = wrap(0x3FF - b->b - (g[1] & 0x3FF) - 17);
            t = m - (b->t - b->b);
            l = l * 64 / zx;
            r = r * 64 / zx;
            t = t * 64 / zy;
            m = m * 64 / zy;
            fill(l, t, r, t + 1, box_colour[k]);
            fill(l, m - 1, r, m, box_colour[k]);
            fill(l, t + 1, l + 1, m - 1, box_colour[k]);
            fill(r - 1, t + 1, r, m - 1, box_colour[k]);
        }
    }
}

static void history_draw(s32 p, s32 left) {
    static const char* const names[6] = { "LP", "MP", "HP", "LK", "MK", "HK" };
    static const u8 way[16] = { 5, 8, 2, 5, 4, 7, 1, 4, 6, 9, 3, 6, 5, 8, 2, 5 };
    s32 i, k, x, y = 56;
    for (i = 0; i < LINES && history[p][i].frames; i++, y += 8) {
        u32 h = history[p][i].held;
        x = left;
        number(history[p][i].frames, x + (history[p][i].frames < 10 ? 6 : 0), y, GREY, 0);
        x += 14;
        vb_glyph(way[h & 15], x, y, WHITE);
        x += 9;
        for (k = 0; k < 6; k++) {
            if (h & (k < 3 ? 0x10 << k : 0x100 << (k - 3))) {
                x = text(names[k], x, y, k < 3 ? 0x80C0FF : 0xFF9080) + 1;
            }
        }
    }
}

#define METER_Y 180
/* ---- the test of what is new, "lo nuevo" in the menu's "Peleas solas": pad presses, as a person would give them, through the
 * training mode, again and again. Each stage of 2nd Impact with its music, walked from end to end with super arts; the red parry
 * drill with taps at several distances; a situation saved and loaded; and a clock run out with equal life, for the judges. */
#define SHOW_DRILL EXTRA_STAGES
#define SHOW_SAVE (EXTRA_STAGES + 1)
#define SHOW_JUDGES (EXTRA_STAGES + 2)
#define SHOW_PARTS (EXTRA_STAGES + 3)
extern s32 tour_mode, tour_match;
static struct { s32 part, t, fighting, fresh, tap, tries, gone; } show;

const char* show_name(void) {
    if (show.part == SHOW_DRILL) {
        return "PARRY ROJO";
    }
    if (show.part == SHOW_SAVE) {
        return "GUARDAR Y CARGAR";
    }
    if (show.part == SHOW_JUDGES) {
        return "JUEZAS";
    }
#if EXTRA_STAGES
    return extras[show.part].name;
#else
    return "";
#endif
}

static void show_part(s32 part) {
    show.part = part % SHOW_PARTS;
    show.t = show.tries = show.tap = 0;
    tour_match = show.part;             /* the meter carries it */
#ifdef TRACE
    fprintf(stderr, "SHOW %d %s picture %d\n", (int)show.part, show_name(), (int)hw_frame);
#endif
}

/* two quarter turns towards the other one and a punch */
static u32 show_super(s32 t, u32 toward) {
    static const u8 frames = 3;
    s32 n = t / frames;
    if (n >= 7) {
        return 0;
    }
    return n == 6 ? toward | PAD_LP : n % 3 == 0 ? 2 : n % 3 == 1 ? 2 | toward : toward;
}

void show_frame(u16* io) {
    u32 p[2] = { 0, 0 };
    s32 i, t;
    if (tour_mode != 4) {
        return;
    }
    IS(O_STAGE) = show.part < SHOW_DRILL ? STAGES + 1 + show.part : 0;
    IS(O_SECOND) = 1;
    IS(O_MUSIC) = 0;
    IS(O_DRILL) = show.part == SHOW_DRILL ? X_RED : X_NONE;
    IS(O_DUMMY) = D_STAND;
    if (G_No0 == G0_GAME && G_No1 == G1_SELECT) {
        My_char[0] = show.part < SHOW_DRILL ? 1 + (1 + show.part * 2) % 14 : 2;      /* 1 to 14, in turn */
        My_char[1] = show.part < SHOW_DRILL ? 1 + (2 + show.part * 2) % 14 : KEN;
        p[0] = hw_frame % 40 < 4 ? PAD_LP : 0;
        show.fighting = 0;
        show.fresh = 1;
    } else if (G_No0 == G0_GAME && G_No1 == G1_FIGHT && Allow_a_battle_f && !menu_open) {
        if (!show.fighting) {
            show.fighting = 1;
            show.t = 0;
            if (show.part == SHOW_JUDGES && show.gone) {        /* the rematch after them: from the beginning */
                train_on = 1;
                Game_setting.Event = 0;
                show.gone = 0;
                show_part(0);
                to_select();
            }
        }
        t = ++show.t;
        if (show.part < SHOW_DRILL) {
            u32 way = t > 60 && t < 420 ? 4 : t > 520 && t < 960 ? 8 : 0;
            p[0] = p[1] = way;
            if (t >= 420 && t < 520) {
                p[0] = show_super(t - 420, 8);
            }
            if (t >= 960 && t < 1100) {
                p[1] = show_super(t - 960, 4);
            }
            if (t > 1200) {
                show_part(show.part + 1);
                to_select();
            }
        } else if (show.part == SHOW_DRILL) {
            /* pictures from the first blow to the forward tap: a red one, early, too late, and one that goes back */
            static const s8 at[8] = { 9, 9, 8, 6, 10, 12, 9, 9 };
            if (red.first) {
                red.first = 0;
                show.tap = 1;
            }
            p[0] = 4;                   /* guard */
            if (show.tap) {
                s32 when = at[show.tries % 8];
                s32 n = show.tap++;
                if (n >= when - 1 && n < when + 16) {
                    p[0] = n >= when && n < when + 2 ? 8 : show.tries % 8 == 7 && n >= when + 2 ? 4 : 0;
                }
                if (n > 60) {
                    show.tap = 0;
                    show.tries++;
                }
            }
            if (show.tries >= 8 || t > 1800) {
                show_part(SHOW_SAVE);
            }
        } else if (show.part == SHOW_SAVE) {
            if (t == 30) {
                places(bg_w.bgw[1].pos_x_work - 0x28, bg_w.bgw[1].pos_x_work + 0x28);
            }
            if (t == 60 || t == 110) {
                p[0] = PAD_HP;
            }
            if (t == 220) {
                situation_save();
            }
            if ((t > 260 && t < 500) || (t > 660 && t < 860)) {
                p[0] = t > 660 ? 4 : 8;
            }
            if (t == 520 || t == 880) {
                situation_load();
            }
            if (t > 1100) {
                show_part(SHOW_JUDGES);
                show.t = 0;
            }
        } else if (t == 60) {           /* nobody hits any more and the clock runs out */
            train_on = TRAIN_EVENT;
            IS(O_AFTER) = A_AGAIN;
            IS(O_FOE) = 0;
            IS(O_PAUSE) = 1;
            Counter_hi = 3;
            plw[0].wu.vital_new = plw[1].wu.vital_new = 160;
        }
    } else {
        if (show.fighting && show.part == SHOW_JUDGES && train_on == TRAIN_EVENT && G_No1 != G1_FIGHT) {
            show.gone = 1;
        }
        if (G_No1 != G1_FIGHT) {
            show.fighting = 0;
        }
    }
    for (i = 0; i < 2; i++) {
        p[i] &= 0x77F;
    }
    io[0] = ~0u;
    pads_give(io, p);
}

static void meter_draw(void) {
    s32 p, i, n = cells_used < 0 ? -cells_used : cells_used, x = (384 - CELLS * 5) / 2;
    if (n) {
        fill(x - 1, METER_Y - 1, x + n * 5, METER_Y + 14, 0);
    }
    for (p = 0; p < 2; p++) {
        s32 y = METER_Y + p * 7;
        for (i = 0; i < n;) {           /* one strip for what is the same, and a line between the frames of a move */
            s32 from = i, k = cells[p][i], j;
            for (; i < n && cells[p][i] == k; i++) {
            }
            fill(x + from * 5, y, x + i * 5 - 1, y + 6, cell_colour[k]);
            if (k >= M_START) {
                for (j = from + 1; j < i; j++) {
                    fill(x + j * 5 - 1, y, x + j * 5, y + 6, 0);
                }
            }
        }
    }
    if (track[0].startup) {
        s32 y = METER_Y - 10;
        x = text("SALE ", x, y, GREY);
        x = number(track[0].startup, x, y, WHITE, 0);
        x = text("  ACTIVO ", x, y, GREY);
        x = number(track[0].active, x, y, WHITE, 0);
        x = text("  RECUPERA ", x, y, GREY);
        x = number(track[0].recovery, x, y, WHITE, 0);
        if (advantage_known) {
            s32 v = owed_to ? -advantage : advantage;
            x = text("  VENTAJA ", x, y, GREY);
            number(v, x, y, v > 0 ? 0x60FF60 : v < 0 ? 0xFF7060 : WHITE, 1);
        }
    }
}

static void data_draw(void) {
    s32 x = 250, y = 56;
    if (IS(O_HISTORY) == 2) {
        y = 46;
        x = 130;
    }
    if (hurt[1].hits) {
        s32 e = number(hurt[1].last, text("DANIO ", x, y, GREY), y, WHITE, 0);
        if (IS(O_HISTORY) == 2) {
            x = e + 10;
        } else {
            y += 8;
        }
        e = number(hurt[1].combo, text("COMBO ", x, y, GREY), y, YELLOW, 0);
        text(")", number(hurt[1].hits, text(" (", e, y, GREY), y, GREY, 0), y, GREY);
        if (IS(O_HISTORY) != 2) {
            y += 8;
            number(hurt[1].best, text("MAXIMO ", x, y, GREY), y, GREY, 0);
            y += 8;
            e = number(plw[1].py ? plw[1].py->now.quantity.h : 0, text("MAREO ", x, y, GREY), y, WHITE, 0);
            number(plw[1].py ? plw[1].py->genkai : 0, text("/", e, y, GREY), y, GREY, 0);
        }
    }
}

static void menu_draw(void) {
    /* the stages by whose they are, in the game's order */
    static const char* const whose[STAGES] = {
        "GILL", "ALEX", "RYU", "YUN", "DUDLEY", "NECRO", "HUGO", "IBUKI", "ELENA", "ORO", "YANG", "KEN", "SEAN", "URIEN", "AKUMA", "SHIN AKUMA",
        "CHUN-LI", "MAKOTO", "Q", "TWELVE", "REMY",
    };
    s32 n, x, y = EVENT ? 24 : 38, pitch = 11, foot = y + ROWS * pitch + 4;
    if (aside) {                        /* out of the way, to see */
        fill(60, 208, 324, 222, 0x101828);
        text("A: OTRO CUADRO   ARRIBA/ABAJO: MENU", 86, 211, WHITE);
        return;
    }
    fill(38, 8, 346, foot + 12, 0xE0B040);
    fill(39, 9, 345, foot + 11, 0x101828);
    if (pads_gone) {
        text(pads_gone & 1 ? "CONTROL 1 DESCONECTADO" : "CONTROL 2 DESCONECTADO", 126, 12, 0xFF6060);
    } else {
        text(surv.on ? "SURVIVAL" : EVENT ? "EVENTO ESPECIAL" : "ENTRENAMIENTO", surv.on ? 168 : 150, 12, YELLOW);
    }
    for (n = 0, x = 60; !EVENT && n < PAGES; n++) {
        s32 end = x;
        const char* s;
        for (s = page_of[n]; *s; s++) {
            end += 6;
        }
        if (n == page) {
            fill(x - 4, 23, end + 3, 33, cursor < 0 ? 0x5070B0 : 0x304870);
        }
        text(page_of[n], x, 24, n == page ? WHITE : GREY);
        x = end + 20;
    }
    for (n = 0; n < ROWS; n++, y += pitch) {
        s32 i = ROW(n);
        u32 rgb = n == cursor ? WHITE : GREY;
        if (n == cursor) {
            fill(42, y - 1, 342, y + 8, 0x304870);
        }
        text(option[i].name, 48, y, rgb);
        if (i == O_LOAD) {
            text(spot.held ? "LISTA" : "NADA GUARDADO", 200, y, rgb);
        } else if (i == O_KEEP) {
            text(kept_said > 0 ? "GUARDADAS" : kept_said ? "NO SE PUDO" : "", 200, y, kept_said > 0 ? 0x60FF60 : 0xFF6060);
        } else if (i == O_STAGE) {
#if EXTRA_STAGES
            if (IS(i) > STAGES) {
                text(extras[IS(i) - STAGES - 1].name, 200, y, rgb);
            } else
#endif
            if (IS(i) == AT_RANDOM) {
                text("AL AZAR", 200, y, rgb);
            } else if (IS(i)) {
                text(whose[IS(i) - 1], 200, y, rgb);
            } else {
                text("EL DEL JUEGO", 200, y, rgb);
            }
        } else if (i == O_MUSIC) {
#if EXTRA_STAGES
            if (IS(i) > TUNES && IS(i) <= TUNES + EXTRA_TUNED) {
                text(extras[IS(i) - TUNES - 1].name, 200, y, rgb);
            } else
#endif
            text(IS(i) > TUNES + EXTRA_TUNED ? more_tunes[IS(i) - TUNES - EXTRA_TUNED - 1] :
                 IS(i) ? tunes[IS(i) - 1].name : "LA DEL ESCENARIO", 200, y, rgb);
        } else if (i == O_SLOT) {
            s32 x = text(option[i].names[IS(i)], 200, y, rgb);
            if (IS(i) < SLOTS) {
                if (taped[IS(i)]) {
                    text("S)", number((taped[IS(i)] + 59) / 60, text(" (", x, y, rgb), y, rgb, 0), y, rgb);
                } else {
                    text(" (VACIO)", x, y, rgb);
                }
            }
        } else if (i == O_COUNTER && IS(i) >= C_SPECIAL && IS(i) <= C_SUPER) {
            s32 x = text(option[i].names[IS(i)], 200, y, rgb), k = counter_slot();
            char name[16];
            if (k >= 0) {
                command_name(k, name);
                text(name, x + 8, y, YELLOW);
            } else {
                text("NO TIENE", x + 8, y, GREY);
            }
        } else if (option[i].names) {
            text(option[i].names[IS(i)], 200, y, rgb);
        }
    }
    if (EVENT) {
        text(cursor >= 0 && ROW(cursor) == O_MUSIC && choosing() ? "IZQ/DER CAMBIA   A ESCUCHA   START SIGUE" : "IZQ/DER CAMBIA   A ELIGE   START SIGUE", 78, foot, GREY);
    } else {
        text("L/R PAGINA  IZQ/DER CAMBIA  A ELIGE  START SIGUE", 48, foot, GREY);
    }
}

void train_draw(u32 zoom_x, u32 zoom_y) {
    if (EVENT) {
        if (surv.over) {
            fill(110, 84, 274, 142, 0xE0B040);
            fill(111, 85, 273, 141, 0x101828);
            text("FIN DEL SURVIVAL", 144, 92, YELLOW);
            number(surv.wins, text("VICTORIAS ", 156, 110, WHITE), 110, WHITE, 0);
            number(train_best, text("MEJOR ", 168, 126, GREY), 126, GREY, 0);
        } else if (asking == 1) {
            ask_draw();
        } else if (menu_open && (fighting() || choosing())) {
            menu_draw();
        } else if (surv.on && (fighting() || choosing())) {
            s32 y = choosing() ? 4 : 40;
            number(surv.wins, text("SURVIVAL  VICTORIAS ", 129, y, YELLOW), y, WHITE, 0);
        } else if (choosing()) {
            text("START: ESCENARIO, MUSICA Y RIVAL", 96, 4, WHITE);
        }
        return;
    }
    if (!train_on || !fighting()) {
        return;
    }
    if (tour_mode == 4) {
        text(show_name(), 192 - (s32)strlen(show_name()) * 3, 60, YELLOW);
    }
    if (IS(O_BOXES)) {
        boxes_draw(zoom_x, zoom_y);
    }
    if (IS(O_DRILL) >= X_AIRBORNE && !menu_open) {
        drill_draw();
    }
    if (IS(O_DRILL) == X_CONFIRM && !menu_open) {
        hc_draw();
    }
    if (IS(O_DRILL) == X_M37 && !menu_open) {
        m37_draw();
    }
    if (IS(O_DRILL) == X_RED && !menu_open) {
        red_draw();
    }
    if (IS(O_HISTORY)) {
        history_draw(0, 4);
        if (IS(O_HISTORY) == 2) {
            history_draw(1, 300);
        }
    }
    if (IS(O_METER)) {
        meter_draw();
    }
    if (IS(O_DATA)) {
        data_draw();
    }
    if (IS(O_HELP) && !IS(O_DRILL)) {
        help_draw();
    }
    if (IS(O_CHARGE) && !IS(O_DRILL)) {
        charge_draw();
    }
    if (IS(O_DIST)) {
        distance_draw();
    }
    if (recording) {
        s32 x = text("GRABANDO AL RIVAL ", 122, 46, 0xFF5040);
        number((TAPE - taped[slot]) / 60, x, 46, WHITE, 0);
        number(slot + 1, text("EN ", x + 24, 46, 0xFF5040), 46, WHITE, 0);
    }
    if (menu_open) {
        menu_draw();
    }
}
