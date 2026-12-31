/*
 * LOAD.C  reading the disc ahead of time
 *
 * The arcade has its whole ROM at hand and asks for things when it shows them. Here what comes next is guessed from the
 * phase of the game, and read in the background meanwhile, piece by piece: the fighters while the screen presents them,
 * the backgrounds, menus, bonus stages, endings and their sounds during the scene before. What has not arrived when it
 * is needed is read there and then, so this changes only how long the game waits. Only sound effects do not wait: one
 * that is missing goes to the front of the queue, and is heard when it arrives (sound.c).
 */

#include "structs.h"
#include "work.h"
#include "romdata.h"
#include "fighter.h"
#include "hw.h"
#include "load.h"
#include "train.h"
#include "sound.h"
#include "video.h"

enum { SCENE_OPENING, SCENE_TITLE, SCENE_MENUS, SCENE_FIGHT, SCENE_CAR, SCENE_SEAN, SCENE_STAGE, SCENE_ENDING = SCENE_STAGE + 21,
       SCENES = SCENE_ENDING + 21, SCENE_Q_ART, SCENE_GILL, SCENE_EXTRA, SCENE_TUNE = 0x60 };
typedef struct {
    const u16* pages;
    const u16* codes;
} SCENE;
#include "scenes.h"
#include "extra.h"
#ifdef TRACE
#include <stdio.h>
#endif
static const SCENE q_art = { (const u16[]){ 490, 21, 0 }, (const u16[]){ 0 } };
static const SCENE extra[EXTRA_STAGES + 1] = { EXTRA_PAGES };       /* the stages of 2nd Impact, with their music, and of New Generation */
static const SCENE gill = { (const u16[]){ 652, 30, 764, 4, 0 }, (const u16[]){ 0 } };
_Static_assert((int)SCENE_EXTRA + EXTRA_STAGES <= (int)SCENE_TUNE, "too many stages");
static u16 tune_pages[3], tune_codes[3];                     /* the music chosen in train.c, + which one it is */
static const SCENE tune = { tune_pages, tune_codes };
#define SCENE_OF(what) ((what) >= SCENE_TUNE ? &tune : (what) == SCENE_Q_ART ? &q_art : (what) == SCENE_GILL ? &gill : (what) >= SCENE_EXTRA ? &extra[(what) - SCENE_EXTRA] : &scenes[what])

/* what to have, most urgent first: a scene, or FIGHTER + the group of a fighter */
#define FIGHTER 0x80
/* those that have graphics made ready: the stages, and as if they were six more, the title, the menus, Q's third super art, the bonus stages and what is only Gill's */
#define IS_STAGE(what) ((what) >= SCENE_STAGE && (what) <= SCENE_STAGE + 20 || (what) == SCENE_TITLE || (what) == SCENE_MENUS || (what) == SCENE_Q_ART \
    || (what) == SCENE_CAR || (what) == SCENE_SEAN || (what) == SCENE_GILL || ((what) >= SCENE_EXTRA && (what) < SCENE_TUNE))
#define STAGE_NUMBER(what) ((what) == SCENE_TITLE ? 21 : (what) == SCENE_MENUS ? 22 : (what) == SCENE_Q_ART ? 23 : (what) == SCENE_CAR ? 24 : (what) == SCENE_SEAN ? 25 : (what) == SCENE_GILL ? 26 : (what) >= SCENE_EXTRA ? 27 + (what) - SCENE_EXTRA : (what) - SCENE_STAGE)
#define PLAN 8
static u8 plan[PLAN], plan_new[PLAN];
static u32 planned;
static JOB job;
static s32 busy;
static s32 budget;      /* readings left: a plan too large for the memory would go round for ever */
static u32 rest;        /* everything was there: do not look again until this frame */
static u32 hold;        /* nothing ahead until this frame */

static void add(u32 what) {
    if (planned < PLAN) {
        plan_new[planned++] = what + 1;
    }
}

/* My_char counts Shin Gouki apart; his patterns are Gouki's. 0 is Gill, and also nobody yet */
static u32 group_of(u32 fighter) {
    return fighter > 14 ? fighter - 1 : fighter;
}

static void add_fighter(u32 fighter) {
    if (fighter != 0 && fighter <= 20) {
        add(FIGHTER + group_of(fighter));
    }
}

static void add_stage(s32 stage) {
    if (train_stage && G_No0 == G0_GAME) {
        add(SCENE_EXTRA + train_stage - 1);
    } else if (stage >= 0 && stage <= 20) {
        add(SCENE_STAGE + stage);
    }
    if (G_No0 == G0_GAME) {
        s32 n = train_music(tune_codes, tune_pages);
        tune_pages[1] = 1;
        if (n) {
            add(SCENE_TUNE + n);
        }
    }
}

static void add_bonus(u32 type) {
    if (type == BONUS_CAR) {
        add(SCENE_CAR);
    } else if (type == BONUS_PARRY) {
        add(SCENE_SEAN);
        add_fighter(PL_SEAN);
    }
}

/* Check_Bonus_Type, before its time */
static u32 bonus_next(void) {
    s32 won = VS_Index[WINNER], n = won >= 6;
    return Play_Type == PLAY_VS_CPU && won >= 3 && !(Completion_Bonus[WINNER][n] & 0x80) ? (n ? BONUS_PARRY : BONUS_CAR) : 0;
}

static void plan_demo(void) {
    switch (G_No1) {
    case G1_DEMO_INIT:
    case G1_DEMO_LOGO:
        add(SCENE_OPENING);
        add(SCENE_TITLE);
        break;
    case G1_DEMO_TITLE:
        add(SCENE_TITLE);
        add(SCENE_MENUS);
        break;
    case G1_DEMO_RANKING:
        add_fighter(Demo_PL_Play_Data[Demo_PL_Index & 3][0]);
        add_fighter(Demo_PL_Play_Data[Demo_PL_Index & 3][1]);
        add(SCENE_FIGHT);
        add_stage(Demo_Stage_Play_Data[Demo_Stage_Index & 3][0]);
        add_stage(Demo_Stage_Play_Data[Demo_Stage_Index & 3][1]);
        add(SCENE_MENUS);
        break;
    case G1_DEMO_PLAY:
    case G1_DEMO_PLAY2:
        if (D_No0 == 1 && D_No1 <= 1) {     /* Demo01 begins with the select screen */
            add(SCENE_MENUS);
        }
        add_fighter(My_char[0]);
        add_fighter(My_char[1]);
        add(SCENE_FIGHT);
        add_stage(bg_w.stage);
        break;
    case G1_DEMO_RANKING2:
        add(SCENE_MENUS);
        add(SCENE_OPENING);
        break;
    default:
        break;
    }
}

static u32 over;         /* the match has been decided */
static u32 judging;      /* the judges' pages have been read: they are kept until the round is left */
/* The judges of a tied round: their word is on screen during the fight, the rest comes behind a black screen. */
static const u16 verdict[] = { 1390, 3, 1420, 1, 0 };
static const u16* judges(void) {
    static u16 pages[] = { 952, 1, 954, 3, 886, 1, 945, 1, 1393, 1, 0, 4, 0 };
    u32 first = video_packed_first(20);     /* the effects of every match; their number changes with what mktiles.py packs */
    pages[10] = first ? first + 8 : 0;
    return pages;
}

/* the two of the match, and what the art of one brings */
static void add_pair(void) {
    s32 p;
    for (p = 0; p < 2; p++) {
        if (My_char[p] == PL_GILL && (G_No1 == G1_FIGHT || G_No1 == G1_NEXT_CPU)) {
            add(FIGHTER + PL_GILL);         /* there both have been chosen: 0 is not nobody */
            add(SCENE_GILL);
        } else {
            add_fighter(My_char[p]);
        }
    }
    for (p = 0; p < 2; p++) {
        if (My_char[p] == 18 && Super_Arts[p] == 2) {
            add(SCENE_Q_ART);
            break;
        }
    }
}

static void plan_game(void) {
    switch (G_No1) {
    case G1_FIGHT:
        add(SCENE_FIGHT);
        add_stage(bg_w.stage);
        add_pair();
        if (PL_Wins[0] <= Battle_Round[Play_Type & 1] && PL_Wins[1] <= Battle_Round[Play_Type & 1]) {
            break;
        }
        over = 1;       /* they are still there: what comes next has only the room that is left */
        if (Play_Type == PLAY_VS_CPU && VS_Index[WINNER] > 9) {     /* the match is over; Check_Ending_Sub */
            if (My_char[WINNER] <= 20) {
                add(SCENE_ENDING + My_char[WINNER]);
            }
            break;
        }
        /* fall through */
    case G1_WINNER:
        add(SCENE_MENUS);
        add_bonus(bonus_next());
        break;
    case G1_SELECT:
    case G1_NEXT_CPU:
    case G1_AFTER_BONUS:
    case G1_NEXT_Q:
        add(SCENE_MENUS);
        if (G_No1 == G1_NEXT_CPU && Bonus_Type) {
            add_bonus(Bonus_Type);
            break;
        }
        add(SCENE_FIGHT);
        add_pair();
        add_stage(bg_w.stage);
        break;
    case G1_ENDING:
        if (End_PL <= 20) {
            add(SCENE_ENDING + End_PL);
        }
        break;
    case G1_BONUS:                  /* without the one who lost, who is still in My_char when it begins */
        add_fighter(My_char[WINNER]);
        if (My_char[WINNER] == 18 && Super_Arts[WINNER] == 2) {
            add(SCENE_Q_ART);
        }
        add_bonus(Bonus_Type);
        break;
    case G1_TITLE:
        add(SCENE_TITLE);
        add(SCENE_MENUS);
        break;
    case G1_GAME_OVER:              /* the title comes back after it */
        add(SCENE_MENUS);
        add(SCENE_TITLE);
        break;
    default:
        add(SCENE_MENUS);
        break;
    }
}

/* Pages that the program shows by itself, in no animation of their fighter's, late in a round: with two large fighters they
 * had been pushed out by then. They are kept with the fight. Counted from the fighter's first one: the numbers themselves change
 * with each stage that mktiles.py adds, and a list of them had come to name other fighters'. */
static const u16* late_pages(u32 p) {
    static const u8 necro[] = { 63, 1, 77, 1, 81, 1, 86, 4, 0 }, hugo[] = { 83, 2, 89, 3, 96, 1, 0 }, makoto[] = { 75, 3, 0 }, chun_li[] = { 78, 1, 0 }, none[] = { 0 };
    static u16 pages[2][10];
    const u8* from = My_char[p] == PL_NECRO ? necro : My_char[p] == PL_HUGO ? hugo : My_char[p] == PL_KARATE ? makoto : My_char[p] == PL_CHUN ? chun_li : none;
    u32 first = from[0] ? video_packed_first(group_of(My_char[p])) : 0, i;
    for (i = 0; first && from[i]; i += 2) {
        pages[p][i] = first + from[i];
        pages[p][i + 1] = from[i + 1];
    }
    pages[p][i] = 0;
    return pages[p];
}

/* the people who run past while the fighters are presented in stage 9: wanted until the first round begins */
static const u16 passers[] = { 1457, 2, 0 };
#define PASSERS (bg_w.stage == 9 && !Allow_a_battle_f && !PL_Wins[0] && !PL_Wins[1])

static void plan_video(void) {
    u32 i;
    video_plan();
    for (i = 0; i < PLAN && plan[i]; i++) {
        u32 what = plan[i] - 1;
        if (what >= FIGHTER) {
            video_plan_fighter(what - FIGHTER);
        } else if (!IS_STAGE(what)) {
            video_plan_pages(SCENE_OF(what)->pages, WORTHS - 1);
        }
    }
    if (G_No0 == G0_GAME && G_No1 == G1_FIGHT) {
        video_plan_pages(verdict, WORTHS - 1);
        video_plan_pages(late_pages(0), WORTHS - 1);
        video_plan_pages(late_pages(1), WORTHS - 1);
        if (bg_w.stage == 9) {
            video_plan_pages(passers, 1);
        }
        if (judging) {                  /* or what is planned once the match is decided would push them out */
            video_plan_pages(judges(), WORTHS - 1);
        }
    }
    for (i = 0; i < PLAN && plan[i]; i++) {
        if (IS_STAGE(plan[i] - 1u)) {
            video_plan_stage(STAGE_NUMBER(plan[i] - 1u), SCENE_OF(plan[i] - 1)->pages);
        }
    }
}

/* the sounds of a scene; a stage has none if another music was chosen */
static const u16* codes_of(u32 what) {
    static const u16 none[1];
    return tune_codes[0] && ((what >= SCENE_STAGE && what <= SCENE_STAGE + 20) || (what >= SCENE_EXTRA && what < SCENE_TUNE)) ? none : SCENE_OF(what)->codes;
}

/* the fighters and the music of the match that is coming, if there is one */
static void plan_sound(void) {
    u8 groups[PLAN];
    u16 codes[16];
    u32 i, k, n = 0, c = 0;
    for (i = 0; i < PLAN && plan[i]; i++) {
        u32 what = plan[i] - 1;
        if (what >= FIGHTER) {
            groups[n++] = what - FIGHTER;
        } else if ((what >= SCENE_STAGE && what <= SCENE_STAGE + 20) || what >= SCENE_EXTRA) {
            const u16* music = codes_of(what);
            for (k = 0; music[k] && c < 15; k++) {
                codes[c++] = music[k];
            }
        }
    }
    codes[c] = 0;
    if (n && c) {
        sound_match(groups, n, codes, scenes[SCENE_FIGHT].codes);
    }
}

static void plan_make(void) {
    u32 i, changed = 0;
    planned = over = 0;
    if (G_No0 == G0_GAME) {
        plan_game();
    } else {
        plan_demo();
    }
    while (planned < PLAN) {
        plan_new[planned++] = 0;
    }
    for (i = 0; i < PLAN; i++) {
        changed |= plan[i] != plan_new[i];
        plan[i] = plan_new[i];
    }
    if (changed) {
        budget = 250;
        rest = 0;
        if (!over) {
            plan_sound();
        }
        plan_video();
    }
}

/* what is used most of everything first, and last what the fighters hardly ever show: two large ones do not fit whole */
static s32 gating;
static s32 plan_job(u32 least) {
    u32 i, n, w;
    video_pass();
    sound_keep(train_tune);
    for (i = 0; i < PLAN && plan[i]; i++) {
        n = plan[i] - 1;
        if (n >= FIGHTER) {
            n -= FIGHTER;
            if (char_ahead(n, gating, &job) || cg_ahead(n, &job) || video_ahead(n, WORTHS - 1, &job) || sound_ahead(n, &job)) {
                return 1;
            }
        } else if ((IS_STAGE(n) ? video_stage_ahead(STAGE_NUMBER(n), SCENE_OF(n)->pages, &job) : video_pages_ahead(SCENE_OF(n)->pages, &job)) || sound_codes_ahead(codes_of(n), &job)) {
            return 1;
        }
    }
    if (G_No0 == G0_GAME && G_No1 == G1_FIGHT
        && (video_pages_ahead(verdict, &job) || video_pages_ahead(late_pages(0), &job) || video_pages_ahead(late_pages(1), &job)
            || judging && video_pages_ahead(judges(), &job) || PASSERS && video_pages_ahead(passers, &job))) {
        return 1;
    }
    for (w = WORTHS - 2; w >= least; w--) {
        for (i = 0; i < PLAN && plan[i]; i++) {
            if (plan[i] > FIGHTER && video_ahead(plan[i] - 1 - FIGHTER, w, &job)) {
                return 1;
            }
        }
    }
    return 0;
}

void load_wait(void) {
    if (busy) {
        lb_wait();
        busy = 0;
        job.arrived();
    }
}

/* A scene does not begin until what it shows and plays is there: better a short wait before it than hitches and late
 * sounds in it. How many of the plan's first things that is: the rest are for the scene after. */
static u32 gate_needs(void) {
    if (G_No0 == G0_GAME) {
        switch (G_No1) {
        case G1_FIGHT:
        case G1_BONUS:
        case G1_ENDING:
            return PLAN;
        case G1_SELECT:
            return 1;
        case G1_NEXT_CPU:
            return Bonus_Type ? 2 : 1;
        case G1_AFTER_BONUS:
        case G1_NEXT_Q:
            return 1;
        default:
            return 0;
        }
    }
    switch (G_No1) {
    case G1_DEMO_LOGO:
    case G1_DEMO_RANKING2:
        return 1;
    case G1_DEMO_RANKING:
        return PLAN;
    case G1_DEMO_PLAY:
    case G1_DEMO_PLAY2:
        return D_No0 == 1 && D_No1 <= 1 ? 1 : PLAN;
    default:
        return 0;
    }
}

/* Game_Manage_5_5 keeps the screen black for five pictures before the judges come on: they are read there, and it
 * stays black until they are in. */
static s32 judges_gate(void) {
    static u32 done;
    u32 i, black = G_No0 == G0_GAME && G_No1 == G1_FIGHT && C_No0 == C0_JUDGE && C_No1 == 5 && Cover_Timer <= 3;
    if (!black || done) {
        done = black;
        return 0;
    }
    done = 1;
    judging = 1;
    load_wait();
    video_plan_pages(judges(), WORTHS - 1);
    for (i = 0; i < 60 && video_pages_ahead(judges(), &job); i++) {
        busy = 1;
        lb_start(&job);
        plat_loading(i);
        load_wait();
    }
    budget = 0;         /* nothing more is read ahead, which would push them out again */
#ifdef TRACE
    fprintf(stderr, "JUDGES read %u\n", (unsigned)i);
#endif
    return i != 0;
}

s32 load_gate(void) {
    static u32 was;
    u32 now = G_No0 << 16 | G_No1 << 8 | (G_No0 != G0_GAME && D_No0 == 1 && D_No1 <= 1), needs, i, waited = 0;
    video_fight = G_No0 == G0_GAME && G_No1 == G1_FIGHT ? 1u << 31 | 1 << group_of(My_char[0]) | 1 << group_of(My_char[1]) : 0;
    if (now == was) {
        return judges_gate();
    }
    if (G_No0 == G0_GAME && (G_No1 == G1_NEXT_CPU || G_No1 == G1_AFTER_BONUS || G_No1 == G1_NEXT_Q)) {
        hold = hw_frame + 45;           /* the last scene's tune still sounds: the next one would take its samples */
    }
    was = now;
    judging = 0;
    needs = gate_needs();
    if (needs == 0) {
        return 0;
    }
    load_wait();
    plan_make();
    for (i = needs; i < PLAN; i++) {
        plan[i] = 0;                    /* the next plan_make puts them back */
    }
    sound_yield(needs == PLAN);         /* a whole scene; into a menu, what sounds goes on */
    if (G_No0 == G0_GAME && G_No1 == G1_AFTER_BONUS) {
        sound_keep(scenes[Bonus_Type == BONUS_PARRY ? SCENE_SEAN : SCENE_CAR].codes);
    }
    /* before a fight also what no match has shown yet, as far as it fits */
    gating = 1;
    for (i = 0; i < 250 && (sound_missing(&job) || plan_job(needs == PLAN ? 1 : 2)); i++) {
        if (i == 0) {
            sound_hush();
        }
        busy = 1;
        lb_start(&job);
        plat_loading(i);
        load_wait();
        waited = 1;
    }
    gating = 0;
    sound_yield(0);
    if (needs == PLAN) {
        budget = 30;    /* not without end: what does not fit would throw out what the scene is using */
        rest = hw_frame + 240;      /* and not while the scene is being set up */
    }
    return waited;
}

void load_poll(void) {
    static u32 frame = ~0u;
    if (busy) {
        if (!lb_done()) {
            return;
        }
        load_wait();
    }
    if (frame != hw_frame) {
        frame = hw_frame;
        plan_make();
    }
    if (video_missing(&job) || sound_missing(&job)) {
        busy = 1;
    } else if (budget > 0 && hw_frame >= rest && hw_frame >= hold) {
        busy = plan_job(1);
        if (busy) {
            budget--;
        } else {
            rest = hw_frame + 30;
        }
    }
    if (busy) {
        lb_start(&job);
    }
}
