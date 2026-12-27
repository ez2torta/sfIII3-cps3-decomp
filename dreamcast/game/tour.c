/*
 * tour.c  The game plays by itself: one match after another, each pair of fighters on both sides, for the meter and a recorder
 *
 * It only presses buttons, as two players would (free play, one round, versus), except that it chooses fighters, super arts and
 * stage, fills the gauges now and then, keeps both alive for half a minute and leaves one with next to no health afterwards.
 * What it does in a match depends on the number of the match alone. The menu starts it (menu.c), and TOUR=n on the PC.
 */
#include "structs.h"
#include "work.h"
#include "hw.h"

s32 tour_mode;                  /* 0: no; 1: the largest pairs; 2: every fighter on both sides; 3: every pair */
s32 tour_match;                 /* from 0 on */

#define WHO 19
static const u8 who[WHO] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 18, 19, 20 };
static const char* const names[21] = { "GILL", "ALEX", "RYU", "YUN", "DUDLEY", "NECRO", "HUGO", "IBUKI", "ELENA", "ORO", "YANG", "KEN", "SEAN",
                                       "URIEN", "GOUKI", "S.GOUKI", "CHUN-LI", "MAKOTO", "Q", "TWELVE", "REMY" };
static const u8 large[6][2] = { { 13, 6 }, { 18, 6 }, { 16, 6 }, { 3, 18 }, { 13, 10 }, { 17, 7 } };

static void tour_pair(s32 n, s32* a, s32* b) {
    s32 pair = n / 2, i, t;
    if (tour_mode == 1) {
        pair %= 6;
        *a = large[pair][0];
        *b = large[pair][1];
    } else if (tour_mode == 2) {
        pair %= WHO;
        *a = who[pair];
        *b = who[(pair + 7) % WHO];
    } else {
        pair %= WHO * (WHO - 1) / 2;
        for (i = 1; pair >= WHO; i++) {     /* i apart: every fighter comes again and again, and not all its pairs in a row */
            pair -= WHO;
        }
        *a = who[pair];
        *b = who[(pair + i) % WHO];
    }
    if (n & 1) {
        t = *a;
        *a = *b;
        *b = t;
    }
}

static s32 tour_art(s32 n, s32 p) {
    s32 pair = n / 2;
    return p ? (pair + n / 38 + 1) % 3 : (pair + n / 12) % 3;
}

/* "003 URIEN 1 - HUGO 2": the numbers are the super arts */
void tour_name(char* s) {
    s32 a, b, n = tour_match + 1;
    const char* t;
    tour_pair(tour_match, &a, &b);
    *s++ = '0' + n / 100 % 10;
    *s++ = '0' + n / 10 % 10;
    *s++ = '0' + n % 10;
    *s++ = ' ';
    for (t = names[a]; *t;) *s++ = *t++;
    *s++ = ' ';
    *s++ = '1' + tour_art(tour_match, 0);
    *s++ = ' ';
    *s++ = '-';
    *s++ = ' ';
    for (t = names[b]; *t;) *s++ = *t++;
    *s++ = ' ';
    *s++ = '1' + tour_art(tour_match, 1);
    *s = 0;
}

/* ---- the hands: moves as pairs of (direction as on the number pad, facing right; button) and frames */

#define P1_ 1           /* a punch, a kick: which one goes by chance */
#define K1_ 2
#define PP_ 3
#define KK_ 4
#define LPLK 5
#define HPHK 6
#define LP_ 7
#define LK_ 8
#define HP_ 9
typedef struct { u8 dir, button, frames; } STEP;
#define END { 0, 0, 0 }
#define QCF { 2, 0, 3 }, { 3, 0, 3 }, { 6, 0, 3 }
#define QCB { 2, 0, 3 }, { 1, 0, 3 }, { 4, 0, 3 }
#define TURN { 6, 0, 2 }, { 3, 0, 2 }, { 2, 0, 2 }, { 1, 0, 2 }, { 4, 0, 2 }, { 7, 0, 2 }, { 8, 0, 2 }, { 9, 0, 2 }
static const STEP
    m_near[] = { { 6, 0, 24 }, END }, m_dash[] = { { 6, 0, 3 }, { 5, 0, 3 }, { 6, 0, 3 }, { 5, 0, 16 }, END },
    m_back[] = { { 4, 0, 3 }, { 5, 0, 3 }, { 4, 0, 3 }, { 5, 0, 16 }, END }, m_guard[] = { { 1, 0, 36 }, END },
    m_punch[] = { { 5, P1_, 4 }, { 5, 0, 18 }, END }, m_kick[] = { { 5, K1_, 4 }, { 5, 0, 18 }, END },
    m_low[] = { { 2, 0, 3 }, { 2, K1_, 4 }, { 2, 0, 18 }, END }, m_low2[] = { { 2, 0, 3 }, { 2, P1_, 4 }, { 2, 0, 18 }, END },
    m_jump[] = { { 9, 0, 5 }, { 5, 0, 20 }, { 5, K1_, 4 }, { 5, 0, 16 }, END }, m_jump2[] = { { 8, 0, 5 }, { 5, 0, 20 }, { 5, P1_, 4 }, { 5, 0, 16 }, END },
    m_chain[] = { { 2, LK_, 4 }, { 2, 0, 6 }, { 2, LK_, 4 }, { 2, 0, 3 }, QCF, { 5, P1_, 4 }, { 5, 0, 20 }, END },
    m_throw[] = { { 6, 0, 12 }, { 5, LPLK, 4 }, { 5, 0, 20 }, END }, m_taunt[] = { { 5, HPHK, 4 }, { 5, 0, 40 }, END },
    m_parry[] = { { 6, 0, 4 }, { 5, 0, 10 }, { 6, 0, 4 }, { 5, 0, 8 }, END },
    m_qcfp[] = { QCF, { 6, P1_, 4 }, { 5, 0, 24 }, END }, m_qcfk[] = { QCF, { 6, K1_, 4 }, { 5, 0, 24 }, END },
    m_qcbp[] = { QCB, { 4, P1_, 4 }, { 5, 0, 24 }, END }, m_qcbk[] = { QCB, { 4, K1_, 4 }, { 5, 0, 24 }, END },
    m_dpp[] = { { 6, 0, 3 }, { 2, 0, 3 }, { 3, P1_, 4 }, { 5, 0, 30 }, END }, m_dpk[] = { { 6, 0, 3 }, { 2, 0, 3 }, { 3, K1_, 4 }, { 5, 0, 30 }, END },
    m_exp[] = { QCF, { 6, PP_, 4 }, { 5, 0, 30 }, END }, m_exk[] = { QCB, { 4, KK_, 4 }, { 5, 0, 30 }, END },
    m_chargep[] = { { 1, 0, 52 }, { 6, P1_, 5 }, { 5, 0, 24 }, END }, m_chargek[] = { { 1, 0, 52 }, { 8, K1_, 5 }, { 5, 0, 24 }, END },
    m_turnp[] = { TURN, { 6, P1_, 4 }, { 5, 0, 30 }, END },
    m_superp[] = { QCF, QCF, { 6, P1_, 4 }, { 5, 0, 50 }, END }, m_superk[] = { QCF, QCF, { 6, K1_, 4 }, { 5, 0, 50 }, END },
    m_superb[] = { QCB, QCB, { 4, P1_, 4 }, { 5, 0, 50 }, END }, m_superbk[] = { QCB, QCB, { 4, K1_, 4 }, { 5, 0, 50 }, END },
    m_superpp[] = { QCF, QCF, { 6, PP_, 4 }, { 5, 0, 50 }, END },
    m_superturn[] = { TURN, TURN, { 6, HP_, 4 }, { 5, 0, 50 }, END },
    m_supershun[] = { { 5, LP_, 3 }, { 5, 0, 3 }, { 5, LP_, 3 }, { 5, 0, 3 }, { 6, 0, 3 }, { 5, LK_, 3 }, { 5, 0, 2 }, { 5, HP_, 4 }, { 5, 0, 60 }, END };
static const STEP* const moves[] = {
    m_near, m_near, m_near, m_dash, m_dash, m_back, m_guard, m_punch, m_punch, m_kick, m_kick, m_low, m_low2, m_jump, m_jump, m_jump2, m_chain,
    m_throw, m_throw, m_taunt, m_parry, m_qcfp, m_qcfp, m_qcfk, m_qcbp, m_qcbk, m_qcbk, m_dpp, m_dpk, m_exp, m_exk, m_chargep, m_chargek, m_turnp
};
static const STEP* const supers[] = { m_superp, m_superp, m_superk, m_superp, m_superk, m_superb, m_superbk, m_superpp, m_superturn, m_supershun };
#define COUNT(a) (sizeof(a) / sizeof(*(a)))

static u32 dice;
static u32 chance(u32 n) {
    dice = dice * 1103515245 + 12345;
    return (dice >> 16) % n;
}

static struct { const STEP* step; s32 left; u32 strength; } hand[2];

/* directions 1 up, 2 down, 4 left, 8 right; buttons LP MP HP 10 20 40, LK MK HK 100 200 400 */
static u32 hand_of(s32 p) {
    static const u8 across[10] = { 0, 1, 0, 2, 1, 0, 2, 1, 0, 2 }, along[10] = { 0, 2, 2, 2, 0, 0, 0, 1, 1, 1 };
    s32 right = plw[p ^ 1].wu.xyz[0].disp.pos >= plw[p].wu.xyz[0].disp.pos;
    const STEP* s;
    u32 out;
    if (hand[p].step == 0 || hand[p].step->frames == 0) {
        /* with a stock, a super art one time in three */
        hand[p].step = super_arts[p].store > 0 && chance(3) == 0 ? supers[chance(COUNT(supers))] : moves[chance(COUNT(moves))];
        hand[p].left = hand[p].step->frames;
        hand[p].strength = chance(3);
    }
    s = hand[p].step;
    out = along[s->dir] | (across[s->dir] == 0 ? 0 : (across[s->dir] == 2) == right ? 8 : 4);
    switch (s->button) {
    case P1_: out |= 0x10 << hand[p].strength; break;
    case K1_: out |= 0x100 << hand[p].strength; break;
    case PP_: out |= 0x60; break;
    case KK_: out |= 0x600; break;
    case LPLK: out |= 0x110; break;
    case HPHK: out |= 0x440; break;
    case LP_: out |= 0x10; break;
    case LK_: out |= 0x100; break;
    case HP_: out |= 0x40; break;
    }
    if (--hand[p].left <= 0) {
        hand[p].step++;
        hand[p].left = hand[p].step->frames;
    }
    return out;
}

/* nobody sees a picture less now: both are held by a blow, or cannot move yet. Nor does it matter in the demo, but nobody plays */
s32 game_still(void) {
    return G_No0 == G0_GAME && (G_No1 != G1_FIGHT || !Allow_a_battle_f || (plw[0].wu.hit_stop && plw[1].wu.hit_stop));
}

/* ---- the matches */

#define ALIVE 1800      /* frames in which nobody falls */
#define ENOUGH 2700     /* if nobody has fallen by then, the loser stops defending itself */

void tour_frame(u16* io) {
    static u32 fight, since, was;
    u32 h[2] = { 0, 0 }, sys = 0, kicks = 0, phase = G_No0 << 8 | G_No1, p;
    s32 a, b, loser;
    if (phase != was) {
        was = phase;
        since = 0;
        if (fight > ALIVE / 2 && !(G_No0 == G0_GAME && G_No1 == G1_FIGHT)) {
            tour_match++;
            fight = 0;
        }
    }
    since++;
    tour_pair(tour_match, &a, &b);
    if (G_No0 == G0_GAME && (G_No1 == G1_SELECT || G_No1 == G1_NEXT_CPU)) {
        My_char[0] = a;
        My_char[1] = b;
        Super_Arts[0] = tour_art(tour_match, 0);
        Super_Arts[1] = tour_art(tour_match, 1);
        bg_w.stage = Battle_Country = tour_match * 5 % 21;
    }
    if (G_No0 == G0_GAME && G_No1 == G1_FIGHT) {
        if (Allow_a_battle_f) {
            if (fight++ == 0) {
                dice = tour_match * 7919 + 17;
                hand[0].step = hand[1].step = 0;
            }
            loser = tour_match >> 1 & 1;
            for (p = 0; p < 2; p++) {
                if (fight < ALIVE || p != loser) {
                    if (plw[p].wu.vital_new < 90) {
                        plw[p].wu.vital_new = 160;
                    }
                } else if (plw[p].wu.vital_new > 1) {
                    plw[p].wu.vital_new = 1;
                }
                /* what the blows give, and a stock every eight seconds, each at its time */
                if (fight % 480 == 120 + p * 240 && super_arts[p].store == 0 && super_arts[p].gauge.s.h < super_arts[p].gauge_len - 1) {
                    super_arts[p].gauge.s.h = super_arts[p].gauge_len - 1;
                }
                h[p] = fight > ENOUGH && p == loser ? 0 : hand_of(p);
            }
        }
    } else {
        /* through the screens: both start buttons in turn, and a punch */
        u32 t = since % 40;
        if (t >= 4 && t < 8) sys |= 0x1000;
        if (t >= 14 && t < 18) sys |= 0x2000;
        if (G_No0 == G0_GAME && t >= 24 && t < 28) h[0] |= 0x10;
        if (G_No0 == G0_GAME && t >= 32 && t < 36) h[1] |= 0x10;
    }
    kicks = (h[0] & 0x100 ? 8 : 0) | (h[0] & 0x200 ? 4 : 0) | (h[0] & 0x400 ? 2 : 0) | (h[1] & 0x100 ? 0x10 : 0) | (h[1] & 0x200 ? 0x20 : 0);
    sys |= h[1] & 0x400;
    io[0] = ~sys;
    io[1] = ~((h[1] & 0x7F) << 8 | (h[0] & 0x7F));
    io[2] = ~kicks;
}

void tour_begin(s32 mode) {
    tour_mode = mode;
    if (mode) {
        hw_setting[HW_FREE_PLAY] = 0;
        hw_setting[HW_ROUNDS_2P] = 0;       /* one */
    }
}
