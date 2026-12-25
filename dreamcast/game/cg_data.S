/* the part of the pattern data that stays in memory (tools/mkcg.py) */
#define CAT(a, b) a##b
#define CAT2(a, b) CAT(a, b)
#define NAME(n) CAT2(__USER_LABEL_PREFIX__, n)
    .data
    .globl NAME(cg_data)
    .balign 32
NAME(cg_data):
    .incbin CG_FILE

/* which samples each sound needs (tools/mksnd.py) */
    .globl NAME(sound_sets)
    .balign 32
NAME(sound_sets):
    .incbin SND_FILE
