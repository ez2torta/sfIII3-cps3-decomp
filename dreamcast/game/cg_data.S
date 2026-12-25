/* the pattern data (tools/mkcg.py); kernel.c adds the address of the table to its set pointers */
#define CAT(a, b) a##b
#define CAT2(a, b) CAT(a, b)
#define NAME(n) CAT2(__USER_LABEL_PREFIX__, n)
    .data
    .globl NAME(cg_data_tbl)
    .balign 32
NAME(cg_data_tbl):
    .incbin CG_FILE
    .balign 4
    .globl NAME(cg_data_end)
NAME(cg_data_end):
