# The game itself.  HOST=dc: the Dreamcast (dc.c). HOST=le | be | san: test bench on a PC (host.c)
HOST ?= dc
REPO := ../..
OUT ?= $(REPO)/build/dreamcast
PY = python3 -B

# the game is K&R C written for SHC: it overflows, aliases and indexes across neighbouring tables, so the compiler
# must keep the order of the variables and take the code at its word
GAME_FLAGS = -std=gnu89 -w -ffreestanding -fno-pic -fno-strict-aliasing -fwrapv -fsigned-char -fno-common \
	-fno-toplevel-reorder -fno-zero-initialized-in-bss -fno-merge-constants -fno-section-anchors \
	-fno-delete-null-pointer-checks -fno-aggressive-loop-optimizations -fno-builtin -O2 \
	$(foreach n,errno memcmp memset strcat strcpy strlen strstr,-D$(n)=game_$(n)) \
	-D_builtin_set_imask=hw_set_imask -D_builtin_get_imask=hw_get_imask

# names that sf3.sub and fixed_addr.src define
ALIAS = snd_key_on_reg=hw_sound_reg+0x200 \
	$(foreach a,5:2 6:3 7:4 8:2 9:3 10:4,$(foreach n,00 10,asstbl_lv_$(firstword $(subst :, ,$(a)))0$(n)=asstbl_lv_$(lastword $(subst :, ,$(a)))0$(n)))
# ALIGNCHECK=1, on the Dreamcast, after removing obj-dc: report every unaligned access of the game on the serial port
ifdef ALIGNCHECK
GAME_FLAGS += -fsanitize=alignment -DGFX_FRAMES=96        # the checks do not fit but with a smaller cache
endif
# SH symbols have an underscore in front
DC_ALIAS = $(foreach a,$(ALIAS),_$(subst =,=_,$(a)))
LINK_FLAGS = $(ALIAS:%=-Wl,--defsym,%)

ifeq ($(HOST),be)
GEN = $(OUT)/gen-be
OBJ = $(OUT)/obj-be
CC = powerpc-linux-gnu-gcc -mcpu=750 -msdata=none -g
else ifeq ($(HOST),dc)
GEN = $(OUT)/gen-dc
OBJ = $(OUT)/obj-dc
# not one section per variable, and nothing dropped for being unused: tables are read past their end
CC = $(KOS_CC) $(filter-out -O% -fomit% -std% -I% -ffunction-sections -fdata-sections,$(KOS_CFLAGS))
else
GEN = $(OUT)/gen-$(HOST)
OBJ = $(OUT)/obj-$(HOST)
CC = i686-linux-gnu-gcc -march=i686 -malign-data=abi -fno-stack-protector -fcf-protection=none -g
endif
ELF = $(OUT)/game-$(HOST)
# HOST=san: the little-endian bench, reporting once each index past the end of its array and each unaligned access,
# which the SH-4 does not forgive (Flycast does)
ifeq ($(HOST),san)
GAME_FLAGS += -fsanitize=bounds,alignment
endif
PLAT = $(OBJ)/plat/kernel.o $(if $(filter dc,$(HOST)),$(OBJ)/plat/dc.o $(OBJ)/plat/menu.o,$(OBJ)/plat/host.o) $(OBJ)/plat/cg_data.o $(if $(filter dc,$(HOST)),,$(OBJ)/plat/soft.o $(OBJ)/plat/vbench.o $(OBJ)/plat/sbench.o) $(OBJ)/plat/video.o $(OBJ)/plat/sound.o $(OBJ)/plat/load.o $(OBJ)/plat/force.o $(OBJ)/plat/tour.o $(OBJ)/plat/train.o
STACK = $(if $(filter dc,$(HOST)),0x4000,0x20000)
SND = $(OUT)/snd-$(if $(filter be,$(HOST)),be,le).bin
CG = $(OUT)/cg-$(if $(filter be,$(HOST)),be,le).bin

# vectors.c is the SH-2 vector table
ORDER := $(filter-out data/vectors.c,$(shell cat $(GEN)/order.txt 2>/dev/null))
# the tables of the 21 fighters are read from the disc (mkchar.py); the reference has them in the program
CHAR_KINDS = char yuca hitbox attbox attr
CHAR_NOT = effect_char ef13_hitbox ef13_attbox ef13_attr bonus_char stage_char scene_char
CHAR_OBJS = $(if $(filter be,$(HOST)),,$(filter $(foreach k,$(CHAR_KINDS),$(OBJ)/data/%_$(k).o),$(filter-out $(CHAR_NOT:%=$(OBJ)/data/%.o),$(ORDER:%.c=$(OBJ)/%.o))))
OBJS = $(filter-out $(CHAR_OBJS),$(ORDER:%.c=$(OBJ)/%.o)) $(if $(filter be,$(HOST)),,$(OBJ)/plat/chars.o)
CGALL = $(OUT)/cgall-$(HOST).bin

all: $(ELF) $(if $(filter be,$(HOST)),,$(CGALL))

# run this first, by itself: the object list comes from its output
prep:
	$(PY) prep.py $(REPO) $(GEN) $(if $(filter be,$(HOST)),be,le)
	mkdir -p $(OBJ)/src $(OBJ)/data $(OBJ)/plat
	cp -u hw.h $(GEN)/include/

ifeq ($(HOST),dc)
# one object first: the linker then keeps the game's sections whole and in order
$(OBJ)/game.o: $(OBJS) $(OBJ)/plat/kernel.o
	$(KOS_CC) -m4-single -ml -r -nostdlib -o $@ $^

$(ELF): $(OBJ)/game.o $(filter-out %/kernel.o,$(PLAT))
	$(KOS_CC) $(KOS_CFLAGS) $(KOS_LDFLAGS) $(DC_ALIAS:%=-Wl,--defsym,%) -o $@ $^ $(KOS_LIBS)
	$(KOS_SIZE) $@

cdi: $(ELF) $(CGALL) $(OUT)/gfx.bin
	mkdir -p $(OUT)/disc && cp $(CGALL) $(OUT)/disc/CGCHAR.BIN
	cp -u $(OUT)/gfx.bin $(OUT)/disc/GFX.BIN
	$(KOS_OBJCOPY) -R .stack -O binary $< $(ELF).bin        # mkdcdisc fails on this program's ELF
	$(KOS_MKDCDISC) -b $(ELF).bin -f $(OUT)/disc/CGCHAR.BIN -f $(OUT)/disc/GFX.BIN -o $(ELF).cdi -n SF3GAME -N

# CHECK=n: the check line of host.c every n frames on the serial port. LOG=1: times and disc readings. SCRIPT=file: play an
# input script. FORCE=fight,ending: force.c, with a script
$(OBJ)/plat/menu.o: menu.c menu.h hw.h train.h
	$(KOS_CC) $(KOS_CFLAGS) -std=gnu11 -Wno-format -I. -idirafter $(GEN)/include -c -o $@ $<

$(OBJ)/plat/dc.o: dc.c train.h menu.h hw.h video.h sound.h load.h $(OUT)/packed.h $(SCRIPT)
	$(KOS_CC) $(KOS_CFLAGS) -std=gnu11 -Wno-format -fno-strict-aliasing $(if $(CHECK),-DCHECK=$(CHECK)) $(if $(LOG),-DLOG) $(if $(PERF),-DPERF) $(if $(ALIGNCHECK),-DALIGNCHECK) $(if $(TOUR),-DTOUR=$(TOUR)) $(if $(TRAIN),-DTRAIN=$(TRAIN)) $(if $(DIAG),-DDIAG -DDIAG_SUMS='"$(abspath $(OUT))/gfxsums.bin"') $(if $(VIDEO),-DVIDEO=$(VIDEO)) $(if $(SCRIPT),-DSCRIPT='"$(SCRIPT)"') $(if $(FORCE),-DFORCE=$(FORCE)) -I. -I$(OUT) -idirafter $(GEN)/include -c -o $@ $<
else
$(ELF): $(OBJS) $(PLAT)
	$(CC) -static -no-pie $(LINK_FLAGS) -o $@ $(OBJS) $(PLAT) -lm
endif

# no dependency lists: a header change rebuilds everything
$(OBJ)/%.o: $(GEN)/%.c $(wildcard $(GEN)/include/*.h)
	$(CC) $(GAME_FLAGS) -I$(GEN)/include -c -o $@ $<

$(OBJ)/plat/kernel.o: kernel.c hw.h load.h train.h
	$(CC) $(GAME_FLAGS) $(if $(filter dc,$(HOST)),,-DLATE_TICKS) $(if $(filter be,$(HOST)),,-DCHARS) -DTASK_STACK=$(STACK) -I$(GEN)/include -c -o $@ $<

$(OBJ)/plat/soft.o $(OBJ)/plat/vbench.o $(OBJ)/plat/sbench.o: $(OBJ)/plat/%.o: %.c soft.h train.h hw.h video.h sound.h $(OUT)/packed.h
	$(CC) -std=gnu11 -w -O2 -fsigned-char -fno-strict-aliasing -I$(GEN)/include -I. -I$(OUT) -c -o $@ $<

$(OBJ)/plat/host.o: host.c train.h hw.h soft.h load.h video.h sound.h $(OUT)/packed.h
	$(CC) -std=gnu11 -w -O1 -DCGCHAR='"$(if $(filter be,$(HOST)),cgchar-be,cgall-$(HOST)).bin"' -fsigned-char -fno-strict-aliasing -DTASK_STACK=$(STACK) -I$(GEN)/include -I. -I$(OUT) -c -o $@ $<

$(OBJ)/plat/video.o $(OBJ)/plat/sound.o $(OBJ)/plat/load.o $(OBJ)/plat/force.o $(OBJ)/plat/tour.o $(OBJ)/plat/train.o: $(OBJ)/plat/%.o: %.c train.h video.h sound.h load.h hw.h scenes.h $(OUT)/packed.h $(OUT)/extra.h
	$(CC) $(GAME_FLAGS) $(if $(filter dc,$(HOST)),,-DTRACE) -std=gnu99 -I. -I$(OUT) -I$(GEN)/include -c -o $@ $<

$(OBJ)/plat/cg_data.o: cg_data.S $(CG) $(SND)
	$(CC) -Wa,-I$(OUT) -DCG_FILE='"$(notdir $(CG))"' -DSND_FILE='"$(notdir $(SND))"' -c -o $@ $<

$(OBJ)/plat/chars.S $(OBJ)/plat/chars.bin &: ../tools/mkchar.py $(CHAR_OBJS) $(OUT)/cgchar-le.bin
	$(PY) $< $(OBJ) $(GEN)/order.txt $$(($$(stat -c %s $(OUT)/cgchar-le.bin) / 32768)) $(OBJ)/plat/chars.bin $(OBJ)/plat/chars.S

$(OBJ)/plat/chars.o: $(OBJ)/plat/chars.S
	$(CC) -c -o $@ $<

$(CGALL): $(OUT)/cgchar-le.bin $(OBJ)/plat/chars.bin
	cat $^ > $@

$(OUT)/cg-%.bin $(OUT)/cgchar-%.bin &: ../tools/mkcg.py
	$(PY) $< $(REPO)/rom/sfiii3.zip $(OUT)/cg-$*.bin $(OUT)/cgchar-$*.bin $*

$(OUT)/snd-%.bin: ../tools/mksnd.py ../tools/sndset.py ../tools/extratune.py $(OUT)/extra_sets.txt
	$(PY) $< $(REPO)/rom/sfiii3nr1.zip $@ $* $(OUT)/extra_sets.txt

$(OBJ)/data/snd_seq.o: $(OUT)/extra_samples.h

# the graphics ROM and the fighters' tiles made ready in part; needs gcc (the decompressor)
# with rom/sfiii2.zip or rom/sfiii.zip there, stages of 2nd Impact or New Generation come too, for the training mode
$(OUT)/gfx.bin $(OUT)/packed.h $(OUT)/extra.h $(OUT)/extra_samples.h $(OUT)/extra_sets.txt $(OUT)/gfxsums.bin &: ../tools/mktiles.py ../tools/extratune.py ../tools/cps3gfx.py ../tools/usage.txt fighters.h scenes.h $(wildcard $(REPO)/rom/sfiii2.zip $(REPO)/rom/sfiii.zip) ../../tools/cps3rom.py
	$(PY) $< $(REPO)/rom/sfiii3.zip $(OUT) $(wildcard $(REPO)/rom/sfiii2.zip $(REPO)/rom/sfiii.zip)

.PHONY: all prep cdi
