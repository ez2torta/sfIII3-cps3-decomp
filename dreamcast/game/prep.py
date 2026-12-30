#!/usr/bin/env python3
"""Make the port's copy of the game sources.

    prep.py <repo> <out dir> le|be

src/, data/ and include/ stay as they are (they rebuild the arcade ROM byte for byte); this writes changed copies to
<out dir>/{include,src,data} and <out dir>/order.txt, the C modules in the arcade link order. Every edit states how
many times it must apply, so a change upstream stops the build instead of being missed.

be: only what GCC and a machine without the CPS3 hardware need. Runs on a big-endian PC target: the reference.
le: the same plus the byte order edits. The Dreamcast build, and a PC build to compare with the reference.
"""
import re, sys
from pathlib import Path

repo, out, order = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3]
LE = {"le": True, "be": False}[order]
files = {}
for d in ("include", "src", "data"):
    for p in sorted((repo / d).iterdir()):
        if p.suffix in (".c", ".h"):
            files[f"{d}/{p.name}"] = p.read_bytes().decode("latin-1").replace("\r\n", "\n")


def sub(name, pat, rep, count=1, flags=0):
    """Replace a regular expression that must match exactly count times."""
    files[name], n = re.subn(pat, rep, files[name], flags=flags)
    if n != count:
        sys.exit(f"prep.py: {name}: /{pat}/ matched {n} times, expected {count}")


def text(name, old, new, count=1):
    sub(name, re.escape(old), lambda m: new, count)


# ---- declarations that GCC refuses: K&R "()" against a definition with short parameters
for name, decl in (
    ("CMD_MAIN", "s32 debug_hex4_to_bcd(s16 x)"),
    ("Com_Sub", "void Check_Rapid(PLW* wk, u16 Tech_Number)"),
    ("Com_Sub", "s32 Check_Start_Normal_Attack(PLW* wk, s16 Reaction, u16 Lever_Data)"),
    ("Com_Sub", "s32 Check_Term_Sub(PLW* wk, s16 Distance, s16 Range)"),
    ("Com_Sub", "void Next_Another_Menu(PLW* wk, s16 Next_Action, s16 Next_Menu)"),
    ("Com_Sub", "s32 Setup_Guard_Lever(PLW* wk, u16 Lever)"),
    ("EM_Cand", "s32 Check_EM_Buff(s16 grade, s16 flag)"),
    ("EM_Cand", "void Setup_Candidate_Buff(s16 PL_id)"),
    ("sc_sub", "void win_mark_pos_set(s16 pl)"),
    ("sel_pl", "s32 Disposal_Of_Diagonal(u16 sw)"),
    ("sel_pl", "void Sel_PL_Sub_CD(s16 PL_id)"),
    ("sel_pl", "void Sel_PL_Sub_CL(s16 PL_id)"),
    ("sel_pl", "void Sel_PL_Sub_CR(s16 PL_id)"),
    ("sel_pl", "void Sel_PL_Sub_CU(s16 PL_id)"),
    ("sound_voice", "void voice_process_null(SNDVOICE* voice, u8 voice_index)"),
    ("textsound_2", "s32 sound_seq_start(u16 code, s16 ramp)"),
):
    text(f"include/{name}.h", decl[:decl.index("(")] + "();", decl + ";")

# ---- the training mode (train.c) looks at the hits, before and after, and at the health they take
text("include/extern.h", "void task_sleep(s32 frames);", "void task_sleep(s32 frames);\nextern s32 train_on;\nvoid train_hits(s32 after);\nvoid train_hurt(PLW* wk);")
text("src/HITCHECK.c", "    aiuchi_flag = 0;\n    if (hpq_in > 1) {", "    aiuchi_flag = 0;\n    if (train_on) {\n        train_hits(0);\n    }\n    if (hpq_in > 1) {")
text("src/HITCHECK.c", "            check_result_extra();\n        }\n    }\n", "            check_result_extra();\n        }\n    }\n    if (train_on) {\n        train_hits(1);\n    }\n")
for name, count in (("PLPDM", 2), ("PLPCA", 1)):
    text(f"src/{name}.c", "wk->wu.vital_new -= wk->wu.dm_vital;", "if (train_on) {\n            train_hurt(wk);\n        }\n        wk->wu.vital_new -= wk->wu.dm_vital;", count)


# ---- the stages of 2nd Impact for the training mode, as background 18, which no stage of the game uses (bg_index_tbl). What is
# each one's own is in extra.h (made by mktiles.py), and train.c gives it
def row(name, table, n, new):
    """Replace the nth entry of a table: one of its top level braces, or one value"""
    s = files[name]
    start = s.index("{", s.index("=", s.index(table))) + 1
    depth, begin, k = 0, start, 0
    for i in range(start, len(s)):
        depth += (s[i] == "{") - (s[i] == "}")
        if s[i] == "," and depth == 0 or depth < 0:
            if k == n:
                files[name] = s[:begin] + " " + new + s[i:]
                return
            assert depth == 0, (table, n)
            k, begin = k + 1, i + 1


text("src/Game_Main.c", "        if (Check_Short_Ending()) {", "        if (event_over()) {\n            break;\n        }\n        if (Check_Short_Ending()) {")
text("src/Game_Main.c", "        if (Loser_Scene()) {\n", "        if (Loser_Scene()) {\n            if (event_over()) {\n                break;\n            }\n")
row("data/bg_data2.c", "const u16 bg_palette_no_tbl[23]", 18, "46")
row("data/bg_data2.c", "const u16 bg_color2_tbl[23]", 18, "47")
row("src/bg000.c", "bg_map_tbl[23][3]", 18, "{ bg_scr_record_data, bg_scr_record_00_1, bg_scr_record_00_2 }")
row("data/bg000_tbl.c", "bg_prio_tbl[23][3]", 18, "{ 24, 24, 24 }")
row("src/tate00.c", "(*ta_move_tbl[23])()", 18, "BG_extra")
text("include/extern.h", "extern s32 train_on;", "extern s32 train_on, train_stage, extra_layers;\ns32 event_over(void);\nvoid BG_extra(void);\nvoid extra_begin(void);\nu32 extra_music(u32 code);\nconst u8* extra_sequence(u32 code);\nvoid* extra_banks(const void* banks);\nvoid extra_cell(s32 layer, s32 ofs, s32 cell, s32 attr);\nextern XFER extra_colours[2];\nextern BG_GFX extra_gfx;\nextern s32 extra_speed[3][2];\nextern s16 extra_limit[3][6];")
text("src/bg000.c", "    bg_w.bg_index = bg_index_tbl[bg_w.stage][bg_w.area];", "    bg_w.bg_index = bg_index_tbl[bg_w.stage][bg_w.area];\n    if (train_stage) {\n        bg_w.bg_index = 18;\n        extra_begin();\n    }")
text("src/bg000.c", "bg_w.scno = use_scr[bg_w.bg_index];", "bg_w.scno = train_stage ? extra_layers : use_scr[bg_w.bg_index];")
text("src/bg000.c", "n = bg_gfx_tbl[bg_w.bg_index].size << 4;", "n = (train_stage ? &extra_gfx : &bg_gfx_tbl[bg_w.bg_index])->size << 4;")
text("src/bg000.c", "gfx = &bg_gfx_tbl[bg_w.bg_index];", "gfx = train_stage ? &extra_gfx : &bg_gfx_tbl[bg_w.bg_index];")
text("src/bg000.c", "msp[bg_w.bg_index][i][0]", "(train_stage ? extra_speed : msp[bg_w.bg_index])[i][0]")
text("src/bg000.c", "msp[bg_w.bg_index][i][1]", "(train_stage ? extra_speed : msp[bg_w.bg_index])[i][1]")
text("src/bg000.c", "limit_tbl3[bg_w.bg_index][i]", "(train_stage ? extra_limit : limit_tbl3[bg_w.bg_index])[i]")
text("src/bg000.c", "set = bg_cell_set_tbl[bg_w.stage];", "set = bg_cell_set_tbl[train_stage ? 11 : bg_w.stage];")
text("src/bg000.c", "bg_cell_write(i, c->ofs, c->cell, bg_cg_src_tbl[bg_w.bg_index], 0, attr);", "if (train_stage) {\n                extra_cell(i, c->ofs, c->cell, attr);\n            } else {\n                bg_cell_write(i, c->ofs, c->cell, bg_cg_src_tbl[bg_w.bg_index], 0, attr);\n            }")
text("src/bg000.c", "    if (bg_w.stage != 4) {\n        base_y_pos = 40;", "    if (bg_w.stage != 4 || train_stage) {\n        base_y_pos = 40;")
text("src/color3rd.c", "&bg_color_tbl[ix]", "(ix >= 46 ? &extra_colours[ix - 46] : &bg_color_tbl[ix])")
text("src/color3rd.c", "&bg_color_tbl[(u8)col_no]", "((u8)col_no >= 46 ? &extra_colours[(u8)col_no - 46] : &bg_color_tbl[(u8)col_no])")

# ---- hardware: the memory map becomes arrays, the interrupt mask a call (hw.h, kernel.c)
files["include/cps3.h"] = '#include "hw.h"\n'
sub("include/extern.h", r"char \* _builtin_strcpy\(.*\n", "")
text("src/meta_col_strcpy.c", "_builtin_strcpy(dst, src)", "hw_strcpy(dst, src)")
for name in ("eeprom_read", "eeprom_write"):    # serial EEPROM protocol: kernel.c keeps the 64 words
    sub("src/eeprom.c", rf"^s8 {name}\(", f"static s8 {name}_cps3(", flags=re.M)
sub("src/reset.c", r"    INITSCT\(\);\n.*?\*\(u8\*\)SH2_TIER = 9;\n", "", flags=re.S)
sub("src/reset.c", r"^extern int \*B_BGN.*\n", "", flags=re.M)
sub("src/reset.c", r"#pragma inline\(INITSCT\).*?\n}\n", "", flags=re.S)
text("src/reset.c", "    u16 w;\n", "")

# ---- memory layout: GCC aligns byte arrays to words, SHC does not, and the game indexes across neighbouring tables
BYTE_ARRAY = re.compile(r"^((?:static )?(?:const )?(?:volatile )?(?:u8|s8|char) \w+(?:\[[^\]\n]*\])+)(\s*(?:=|;))", re.M)
for name in files:
    if name.startswith(("src/", "data/")):
        files[name] = BYTE_ARRAY.sub(r"\1 __attribute__((aligned(1)))\2", files[name])

# The SH-4, like the SH-2, stops at a 2 or 4 byte access to an address that is not a multiple of the size, which Flycast and
# a PC let through. GCC aligns a structure of 16 bit fields to 2, and the byte arrays above to 1, but the game clears and
# copies them 4 bytes at a time: give each variable the alignment that its address on the board has (in the comment).
PLACED = re.compile(r"^((?!extern\b)[A-Za-z_][^\n;=(){}]*?)(?: __attribute__\(\(aligned\(1\)\)\))?([ \t]*(?:=[^\n;]*)?;[ \t]*/\* (0[26][0-9A-F]{6})\b)", re.M)
def placed(m):
    at = int(m[3], 16)
    return f"{m[1]} __attribute__((aligned({4 if at % 4 == 0 else 2 if at % 2 == 0 else 1}))){m[2]}"
for name in files:
    if name.startswith(("src/", "data/")):
        files[name] = PLACED.sub(placed, files[name])

# ---- results and arguments the program forgot: SHC left something in the register and the game uses it. The values are
# the ones the arcade code has in R0 (results) or R4-R7 (arguments) at that point, read from its disassembly.
text("src/Eff79.c", "Check_Depth_to_Before()", "Check_Depth_to_Before(ewk)")                     # R4 still holds it
sub("src/EFFE8.c", r"( )effE8_trans\(ewk\);", r"\1effE8_trans(ewk, mwk);", 3)                      # R5
sub("src/Ck_Pass.c", r"^    (Passive_[A-D]S?_tbl\[.*\]\(wk\);)", r"    return \1", 8, re.M)
sub("src/Com_Pl.c", r"        return;\n(    \}\n(?:    if \(xx ==|    return Check_Hamari))", r"        return wk->wu.id * 2;\n\1", 4)
text("src/entry_2.c", "Request_Break[PL_id ^ 1]) {\n        return;", "Request_Break[PL_id ^ 1]) {\n        return PL_id ^ 1;")

# The factory setting of the sound is JAMMA, mono through the cabinet's connector; the Dreamcast has two outputs, so
# start with EXTERNAL, which the test menu can change as in the arcade
n = files["data/Com_Pl_tbl.c"].count("\nconst u8 sys_cfg_default_")
sub("data/Com_Pl_tbl.c", r"(\nconst u8 sys_cfg_default_[^=]*= \{\s*(?:\w+,\s*){4})\w+", r"\g<1>0", n)

# the console's menu may override the settings as the game takes them from the EEPROM
text("src/sys_config.c", "    Coin_Mode = *(s8*)(rec + EEP_COIN_MODE);",
     "    hw_settings((u8*)rec, (u8*)rec + EEP_GAME);\n    Coin_Mode = *(s8*)(rec + EEP_COIN_MODE);")

# a key that goes off and on in one tick starts the sample again, and the port sees the registers after the tick
sub("src/sound_voice_2.c", r"&= key_clear_mask;", "&= key_clear_mask, hw_key_off |= 1u << voice_index;", 4)
sub("src/textsound_2.c", r"\*\(u16\*\)SOUND_KEY_ON = 0;", "*(u16*)SOUND_KEY_ON = 0, hw_key_off = 0xFFFF;", 2)
# music of 2nd Impact, in its stages: train.c changes the code of the stage's music for one past the game's, and has the sequence
text("src/textsound_2.c", "    ofs = snd_seq_data[code + 1];", "    code = extra_music(code);\n    hw_sound_code(code);\n    ofs = code >= 4000 ? 1 : snd_seq_data[code + 1];")
text("src/textsound_2.c", "    seq = (u8*)((u32)snd_seq_data + ofs);", "    seq = code >= 4000 ? (u8*)extra_sequence(code) : (u8*)((u32)snd_seq_data + ofs);")
text("src/textsound_2.c", "    snd_bank_tbl = bank_b;", "    snd_bank_tbl = (u8**)extra_banks((void*)bank_b);")
text("include/romdata.h", "snd_sample_rom_tbl[768]", "snd_sample_rom_tbl[816]")
text("data/snd_seq.c", "snd_sample_rom_tbl[768]", "snd_sample_rom_tbl[816]")
sub("data/snd_seq.c", r"\n\};\n(?=\nconst u32 snd_seq_rom_data)", lambda m: '\n#include "../../extra_samples.h"\n};\n')

def edit_function(name, func, edits):
    """Edit inside one function; each old text must be there exactly once."""
    t = files[name]
    m = re.search(rf"^\w[\w \*]*\b{func}\([^;()]*\)(?: \{{\n|\n(?:[^\n{{}}]+;\n)*\{{\n)", t, re.M)
    end = t.index("\n}\n", m.end()) + 3
    body = t[m.start():end]
    for old, new in edits:
        if body.count(old) != 1:
            sys.exit(f"prep.py: {name}: {func}: {body.count(old)} times: {old}")
        body = body.replace(old, new)
    files[name] = t[:m.start()] + body + t[end:]


# A null target in the attract mode's fights: on the board it reads the BIOS vector table, where this field is not 1
edit_function("src/se_3.c", "Se_Shock", [("if (em->wu.work_id == 1 &&", "if (em && em->wu.work_id == 1 &&")])

edit_function("src/EffK6.c", "Get_PosK6", (("    }\n}\n", "    }\n    return ewk->wu.direction;\n}\n"),))
edit_function("src/Com_Sub.c", "Check_Makoto", (("        return 0;\n    }\n}\n", "        return 0;\n    }\n    return 2;\n}\n"),))
# the player number * sizeof(PLW) is what ETC_Term_0009 leaves: 0 for player 1, not 0 for player 2
for func, r0 in (("ETC_Term_0001", "plw[wk->wu.id].sa->kind_of_arts"), ("ETC_Term_0006", "CP_Index[wk->wu.id][1]"),
                 ("ETC_Term_0007", "2"), ("ETC_Term_0008", "1"), ("ETC_Term_0009", "wk->wu.id * 0x498")):
    edit_function("src/Com_Sub.c", func, (("    }\n}\n", "    }\n    return " + r0 + ";\n}\n"),))
# the loops of Check_Dash_Hit and Check_Shell run out with the last test's value
edit_function("src/Com_Sub.c", "Check_Dash_Hit", (
    ("    s16 side;\n", "    s16 side;\n    s32 r0 = 0;\n"),
    ("SHELL_VANISH) {\n", "SHELL_VANISH) {\n            r0 = SHELL_VANISH;\n"),
    ("        if (Tech_Number == 0) {\n", "        r0 = (Tech_Number == 0 && side == 1) ? 1 : 0;\n        if (Tech_Number == 0) {\n"),
    ("            }\n        }\n    }\n}\n", "            }\n        }\n    }\n    return r0;\n}\n"),
))
edit_function("src/Com_Sub.c", "Check_Shell", (
    ("    s16 xx;\n", "    s16 xx;\n    s32 r0 = 0;\n"),
    ("if (tmw->wu.routine_no[1] == SHELL_VANISH)", "if ((r0 = tmw->wu.routine_no[1]) == SHELL_VANISH)"),
    ("if (wk->wu.rl_waza == tmw->wu.rl_flag)", "if (wk->wu.rl_waza == (r0 = tmw->wu.rl_flag))"),
    ("if (tmw->wu.routine_no[0] != 1)", "if ((r0 = tmw->wu.routine_no[0]) != 1)"),
    ("if (Check_Behind(wk, tmw))", "if ((r0 = Check_Behind(wk, tmw)))"),
    ("if (tmw->wu.charset_id == 2)", "if ((r0 = tmw->wu.charset_id) == 2)"),
    ("if (Check_Ignore_Shell(tmw))", "if ((r0 = Check_Ignore_Shell(tmw)))"),
    ("\n    }\n}\n", "\n    }\n    return r0;\n}\n"),
))
# Not settled: these depend on what an earlier call left behind. 0 and 1 are the likely values, not checked ones.
sub("src/Ck_Pass.c", r"Check_VS_Jump\(wk, em, (\d+)\)", r"Check_VS_Jump(wk, em, \1, 0)", 10)
text("src/EFFJ9.c", "player_hosei_data(ewk, c2wk->dir_timer)", "player_hosei_data(ewk, c2wk->dir_timer, 1)")
text("src/effL7.c", "set_char_move_init2(&ewk->wu, 0, 0, 3)", "set_char_move_init2(&ewk->wu, 0, 0, 3, 0)")
sub("src/FOLLOW02.c", r"Command_Attack\(wk, 8, 0x1C, 8\)", "Command_Attack(wk, 8, 0x1C, 8, 0)", 2)
text("src/Com_Sub.c", "Command_Type_00(wk, 8, -1)", "Command_Type_00(wk, 8, -1, 0)")
text("src/Com_Sub.c", "Command_Type_00(wk, -1)", "Command_Type_00(wk, -1, 0, 0)")

# ---- reads through a null pointer: on the board address 0 is the BIOS, which holds what the code needs there
sub("src/spr_pool.c", r"while \(rec->flag != 0\)", "while (rec != 0 && rec->flag != 0)", 2)     # the byte at 12h is 0

# the gauges run before the players have their super art
sub("src/spgauge.c", r"(plw\[\w+\])\.sa->", r"HW_SA(\1.sa)->", 30)
files["src/spgauge.c"] = '#include "hw.h"\n' + files["src/spgauge.c"]

# the pattern table is not all in memory: kernel.c finds the entry, and reads the fighter's patterns if need be
for name, count in (("aboutspr", 20), ("CMD_MAIN", 1)):
    sub(f"src/{name}.c", r"cg_data_list\[((?:[^\[\]]|\[[^\]]*\])+)\]\.", r"cg_at(\1)->", count)
text("src/aboutspr.c", "(CharGfxEntry*)cg_data_tbl;", "0;")
text("include/work.h", "extern CharGfxEntry * cg_data_list;", "extern CharGfxEntry * cg_data_list;\nCharGfxEntry* cg_at(u32 id);")
# the staff roll has letters without a pattern: their set is the BIOS, with 0 cells
sub("src/aboutspr.c", r"set = cg_at\(chr\)->set;", "set = HW_NULL(cg_at(chr)->set, 0);", 2)
text("src/aboutspr.c", "cg_at(ewk->conn[i].chr)->set->cells", "HW_NULL(cg_at(ewk->conn[i].chr)->set, 0)->cells")
files["src/aboutspr.c"] = '#include "hw.h"\n' + files["src/aboutspr.c"]
# and they may have moved since the work last changed pattern
text("src/aboutspr.c", "    cached:\n", "    cached:\n    wk->spr.cells = (CHAR_CELL*)&set->chunk[set->count];\n")

# collision before a player or an effect has its boxes
for name, count in (("PLS02", 4), ("PLS01", 1)):
    sub(f"src/{name}.c", r"(\w+(?:->wu\.|->)h_hos)->", r"HW_NULL(\1, 0)->", count)
    files[f"src/{name}.c"] = '#include "hw.h"\n' + files[f"src/{name}.c"]

# effects without boxes: a blow may look at their hands (attack_hit_check)
sub("src/CHARMOVE.c", r"(wk->h_\w+) = (wk->\w+_adrs) \+ (wk->cg_ja\.\w+|\(wk->cg_ja\.bhix \+ wk->cg_ja\.haix\));", r"\1 = HW_NULL_AT(\2, \3);", 6)
files["src/CHARMOVE.c"] = '#include "hw.h"\n' + files["src/CHARMOVE.c"]
text("src/EFFC3.c", "&wk->hand_adrs[wk->cg_ja.bhix + wk->cg_ja.haix]", "HW_NULL_AT(wk->hand_adrs, wk->cg_ja.bhix + wk->cg_ja.haix)")
files["src/EFFC3.c"] = '#include "hw.h"\n' + files["src/EFFC3.c"]

# the bonus car touches the player before it has its boxes
text("src/PLS02.c", "&efw->hosei_adrs[ix].hos_box[0]", "HW_NULL(efw->hosei_adrs, ix)->hos_box")
# Sean throws the bonus stage's balls without an attack entry
sub("src/PLPAT12.c", r"(void Att_PL12_BONUS_STAGE\(PLW\* wk\) \{\n(?:.*\n){5}.*)wk->as->data_ix;", r"\1HW_NULL(wk->as, 0)->data_ix;")
files["src/PLPAT12.c"] = '#include "hw.h"\n' + files["src/PLPAT12.c"]
# The caller's object is never passed on: the arcade takes the position from its stack. Seen in MAME, only the bonus stages
# come here. The count of the balls (A7h) is at one side; the parts of the car (3E4h) at the other, but for those that land
# through char_move_cmja, one call deeper.
sub("src/se_3.c", r"(void Call_Se\(WORK_Other\* ewk, u16 Code\) \{\n    s16 pos;\n    PLW\* wk);(\n.*\n        pos = )Get_Position\(wk\);",
    r"\1 = (PLW*)ewk;\2Code == 0xA7 || hw_call_se_deep ? 126 : Code == 0x3E4 ? 1 : Get_Position(wk);")
sub("src/EFFK2.c", r"char_move_cmja\(&ewk->wu\);", "{\n            hw_call_se_deep = 1;\n            char_move_cmja(&ewk->wu);\n            hw_call_se_deep = 0;\n        }", 3)
for name in ("se_3", "EFFK2"):
    files[f"src/{name}.c"] = '#include "hw.h"\n' + files[f"src/{name}.c"]

# ---- the fighters' tables come from the disc, by the one place that looks for them (kernel.c, tools/mkchar.py)
if LE:
    sub("src/CHARID.c", r"const CHAR_INIT_ROM\* cdat = &char_init_data\[wk->charset_id\];",
        "const CHAR_INIT_ROM* hw_char_rom();\n    const CHAR_INIT_ROM* cdat = hw_char_rom(wk->charset_id);", 2)
    sub("src/CMD_MAIN.c", r"= (dbg_pl_char_tbl\[dbg_pl->player_number\]\[\d\]);", r"= (const u32*)hw_char_ptr((u32)\1);", 10)


# divisions whose divisor is 0 in normal play (the PC build traps on any that is missing here)
def divide(name, old, a, b):
    text(name, old, f"HW_DIV({a}, {b})")
    if '#include "hw.h"' not in files[name]:
        files[name] = '#include "hw.h"\n' + files[name]


divide("src/textsound_2.c", "(se_ramp_req.target - se_ramp_req.current) / time", "se_ramp_req.target - se_ramp_req.current", "time")
divide("src/Grade.c", "(judge_item[ix][Play_Type].clean_hits * 100) / num2", "judge_item[ix][Play_Type].clean_hits * 100", "num2")
divide("src/Grade.c", "(num2 * 100) / judge_item[ix][Play_Type].att_renew", "num2 * 100", "judge_item[ix][Play_Type].att_renew")
divide("src/Grade.c", "(judge_item[ix2][Play_Type].grd_miss * 100) / judge_item[ix2][Play_Type].grd_mcnt",
       "judge_item[ix2][Play_Type].grd_miss * 100", "judge_item[ix2][Play_Type].grd_mcnt")
divide("src/Grade.c", "(point2 * 100) / judge_item[ix][Play_Type].att_renew", "point2 * 100", "judge_item[ix][Play_Type].att_renew")
sub("src/Grade.c", r"\(\((judge_item\[ix2\]\[Play_Type\]\.att_renew) - (judge_item\[ix2\]\[Play_Type\]\.clean_hits)\) \* 100\) /\s*judge_item\[ix2\]\[Play_Type\]\.att_renew",
    r"HW_DIV((\1 - \2) * 100, \1)")
for item in ("offence_total", "defence_total", "tech_pts_total", "ex_point_total"):
    divide("src/Grade.c", f"judge_item[ix][Play_Type].{item} / judge_com[ix].round", f"judge_item[ix][Play_Type].{item}",
           "judge_com[ix].round")

# two increments of each pointer in one expression: the inner one, the character code, goes first
sub("src/eff91.c", r"\*cell\+\+ = \*ewk->wu\.move_xy_table\+\+ \| \(\(\(.*\n",
    "cell[0] = ewk->wu.move_xy_table[0];\n            cell[1] = ewk->wu.move_xy_table[1] | ((cell[0] & 0x100) >> 8);\n"
    "            cell += 2;\n            ewk->wu.move_xy_table += 2;\n")

# effects without a table leave its pointer 0 and the script loader still reads entry cg_xxx_ix of it
for name in ("CHARMOVE", "EFFC3", "EFFK5", "EFFK7", "PLPATUNI", "PLPDM"):
    name = f"src/{name}.c"
    pat = r"([\w>.-]+(?:olc_ix_table|hit_ix_table|att_ix_table))\[([^\]]+)\]"
    sub(name, pat, r"(*HW_NULL(\1, \2))", len(re.findall(pat, files[name])))
    files[name] = '#include "hw.h"\n' + files[name]

if LE:
    S = "include/structs.h"
    # halves of a 32-bit value: the high one comes second
    sub(S, r"    s16 h;\n    s16 l;\n\} LoHi16;", "    s16 l;\n    s16 h;\n} LoHi16;")
    sub(S, r"s16 pos;\n( +)s16 low;", r"s16 low;\n\1s16 pos;")
    sub(S, r"s16 pos;\n( +)u16 low;", r"u16 low;\n\1s16 pos;")
    sub(S, r"s16 h;\n( +)s16 l;\n( +)\} half;", r"s16 l;\n\1s16 h;\n\2} half;")
    sub(S, r"u16 h;\n( +)u16 l;\n( +)\} sws;", r"u16 l;\n\1u16 h;\n\2} sws;", 2)
    sub(S, r"u8 hh;\n( +)u8 h;\n( +)u8 l;\n( +)u8 ll;", r"u8 ll;\n\1u8 l;\n\2u8 h;\n\3u8 hh;")
    sub(S, r"u16 hi;\n( +)u16 lo;\n( +)\} w;", r"u16 lo;\n\1u16 hi;\n\2} w;")
    sub(S, r"u32 volume : 8;\n( +)u32 mode : 7;\n( +)u32 stereo : 1;\n( +)u32 lo : 16;",
        r"u32 lo : 16;\n\1u32 stereo : 1;\n\2u32 mode : 7;\n\3u32 volume : 8;")
    # (XY16 and XY16K stay: their .l only carries the pair from one function to another)
    sub(S, r"        s32 l;\n        s16 w;\n    \} fade_cja;",
        "        s32 l;\n        struct {\n            s16 w_lo;\n            s16 w;\n        };\n    } fade_cja;")
    # bytes of a 16-bit value
    sub(S, r"u8 bx;\n( +)u8 mv;", r"u8 mv;\n\1u8 bx;")
    sub(S, r"u8 player;\n( +)u8 effect;", r"u8 effect;\n\1u8 player;")
    sub(S, r"s8 att_result;\n( +)s8 cat_result;", r"s8 cat_result;\n\1s8 att_result;")
    sub(S, r"        u16 code;\n        u8 frames;\n", "        u16 code;\n        struct {\n            u8 kind;\n            u8 frames;\n        };\n")
    # animation script fields: the loader copies them from u16 tables, two bytes to a word
    for a, b in (("pat_status", "kind_of_waza"), ("hit_range", "total_paring"), ("total_att_set", "sp_tech_id"),
                 ("cg_ctr", "cg_type"), ("cg_extdat", "cg_cancel"), ("cg_effect", "cg_eftype"),
                 ("cg_next_ix", "cg_status"), ("cg_prio", "cg_flip")):
        sub(S, rf"    u8 {a};\n    u8 {b};\n", f"    u8 {b};\n    u8 {a};\n")
    sub("src/CHARMOVE.c", r"\(u32\*\)&wk->(wu\.)?cg_ctr\b", r"(u32*)&wk->\1cg_type", 10)
    # high half of a 32-bit value through a pointer
    for name in ("src/CHARMOVE.c", "src/EFF27.c", "src/EFF40.c", "src/EFF42.c", "src/Eff51.c", "src/eff64.c", "src/EFF70.c",
                 "src/EFFK2.c", "src/EffM3.c", "src/PLNORMAL.c", "src/PLPDM.c", "src/PLS01.c", "src/PLS02.c"):
        n = len(re.findall(r"\*\(s16\*\)&", files[name]))
        sub(name, r"\*\(s16\*\)&([\w>.-]+mvxy\.[ad]\[\d\])", r"\1.real.h", n)
    sub("src/count.c", r"\*\(s16\*\)&round_timer", "round_timer.size.half.h", 6)
    sub("src/manage_2.c", r"\*\(s16\*\)&round_timer", "round_timer.size.half.h")
    sub("src/bg000.c", r"\*\(u16\*\)line;", "(u16)(*line >> 16);", 16)
    text("src/textsound_2.c", "*(u16*)&snd_ctrl =", "snd_ctrl.w.hi =")
    # bytes picked out of a wider value
    sub("src/aboutspr.c", r"\*\(u8\*\)&(cells?\[\w\]\.y) >> 4", r"(u16)\1 >> 12", 6)
    sub("src/meta_col_bcd.c", r"bcd\[(\d)\]", lambda m: f"bcd[{3 - int(m[1])}]", 8)
    text("src/bg000.c", "    dst = suzi_line_buf.half;\n    for (i = 0; i < 0x400; i++) {\n        *dst++ = 0x200;\n        *dst++ = 0;\n    }",
         "    for (i = 0; i < 0x400; i++) {\n        suzi_line_buf.fix[i] = 0x200 << 16;\n    }")
    sub("src/bg000.c", r"suzi_line_buf\.half\[0\]", "suzi_line_buf.half[1]", 3)
    # indexes past the end of a table into one of another element size (HOST=san reports them)
    for name, count in (("Com_Pl", 2), ("Ck_Pass", 1)):           # 27 bytes, then Hit_Range_Data's halfwords
        sub(f"src/{name}.c", r"PL_Blow_Off_Data\[([\w>.-]+\[2\])\]", r"PL_Blow_Off_Data[\1 < 28 ? \1 : \1 ^ 1]", count)
    text("src/Eff76.c", "= Width_Data_76[dir_old - 43];",         # 26 halfwords, then PL_Color_Data's bytes
         "= dir_old - 43 < 26 ? Width_Data_76[dir_old - 43]\n"
         "        : (s16)(((u8*)&Width_Data_76[dir_old - 43])[0] << 8 | ((u8*)&Width_Data_76[dir_old - 43])[1]);")
    sub("src/sc_trans.c", r"= 0x200000;", "= 0x20;", 2)          # a blank cell: the character, then the attribute
    sub("src/eff14.c", r"\*\(s16\*\)(eff14_work\[ewk->wu\.rl_flag\]\.script);", r"(s16)((u8)\1[0] << 8 | (u8)\1[1]);", 2)
    sub("src/EFFK5.c", r"mvsw\.swc\[(\d)\]", lambda m: f"mvsw.swc[{3 - int(m[1])}]", 19)
    sub("src/EFFK5.c", r"gotcp\.cpc\[(\d)\]", lambda m: f"gotcp.cpc[{1 - int(m[1])}]", 3)
    text("src/EFFK5.c", "st.l = gotcp.cpl[2];", "st.l = gotcp.cps[4] << 16 | gotcp.cps[5];")

    def swap_table(name, table, bits):
        """Swap the literals of a table that the game reads as bytes."""
        def body(m):
            t = re.sub(r"/\*.*?\*/", "", m[2], flags=re.S)
            v = [int(x, 0) & (1 << bits) - 1 for x in t.replace("\n", " ").split(",") if x.strip()]
            v = [int.from_bytes(x.to_bytes(bits // 8, "big"), "little") for x in v]
            return m[1] + ",\n".join(", ".join(f"0x{x:X}" for x in v[i:i + 12]) for i in range(0, len(v), 12)) + "\n};"
        sub(name, rf"(^const u{bits} {table}\[\w*\](?: __attribute__\(\(aligned\(1\)\)\))? = \{{\n)(.*?)\}};", body, flags=re.M | re.S)

    text("data/snd_seq.c", "    0x0CB31200,", "    0x0012B30C,")      # four bytes; the offsets after it are read as u32
    swap_table("data/sys_test_tbl.c", "sys_font_cg", 16)
    swap_table("data/chr_data.c", "sc_chr_data", 16)
    swap_table("data/chr_data.c", "gill_sa_number_chr", 16)

for name, t in files.items():
    p = out / name
    p.parent.mkdir(parents=True, exist_ok=True)
    b = t.encode("latin-1")
    if not p.exists() or p.read_bytes() != b:
        p.write_bytes(b)
mods = [re.sub(r"\.obj$", "", m) for m in re.findall(r"^INPUT obj\\(\S+)", (repo / "sf3.sub").read_text(), re.M)]
have = {Path(n).stem: n for n in files if n.endswith(".c")}
missing = sorted(set(have) - set(mods))
if missing:
    sys.exit(f"prep.py: not in sf3.sub: {missing}")
(out / "order.txt").write_text("\n".join(have[m] for m in mods if m in have) + "\n")
