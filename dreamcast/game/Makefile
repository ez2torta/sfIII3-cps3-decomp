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
# HOST=san: the little-endian bench, reporting each index past the end of its array once
ifeq ($(HOST),san)
GAME_FLAGS += -fsanitize=bounds
endif
PLAT = $(OBJ)/plat/kernel.o $(OBJ)/plat/$(if $(filter dc,$(HOST)),dc,host).o $(OBJ)/plat/cg_data.o $(if $(filter dc,$(HOST)),,$(OBJ)/plat/soft.o $(OBJ)/plat/vbench.o $(OBJ)/plat/sbench.o) $(OBJ)/plat/video.o $(OBJ)/plat/sound.o $(OBJ)/plat/load.o $(OBJ)/plat/force.o
STACK = $(if $(filter dc,$(HOST)),0x4000,0x20000)
SND = $(OUT)/snd-$(if $(filter be,$(HOST)),be,le).bin
CG = $(OUT)/cg-$(if $(filter be,$(HOST)),be,le).bin

# vectors.c is the SH-2 vector table
ORDER := $(filter-out data/vectors.c,$(shell cat $(GEN)/order.txt 2>/dev/null))
OBJS = $(ORDER:%.c=$(OBJ)/%.o)

all: $(ELF)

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

cdi: $(ELF) $(OUT)/gfx.bin
	mkdir -p $(OUT)/disc && cp $(OUT)/cgchar-le.bin $(OUT)/disc/CGCHAR.BIN
	cp -u $(OUT)/gfx.bin $(OUT)/disc/GFX.BIN
	$(KOS_OBJCOPY) -R .stack -O binary $< $(ELF).bin        # mkdcdisc fails on this program's ELF
	$(KOS_MKDCDISC) -b $(ELF).bin -f $(OUT)/disc/CGCHAR.BIN -f $(OUT)/disc/GFX.BIN -o $(ELF).cdi -n SF3GAME -N

# CHECK=n: the check line of host.c every n frames on the serial port. LOG=1: times and disc readings. SCRIPT=file: play an
# input script. FORCE=fight,ending: force.c, with a script
$(OBJ)/plat/dc.o: dc.c hw.h video.h sound.h load.h $(SCRIPT)
	$(KOS_CC) $(KOS_CFLAGS) -std=gnu11 -Wno-format -fno-strict-aliasing $(if $(CHECK),-DCHECK=$(CHECK)) $(if $(LOG),-DLOG) $(if $(DIAG),-DDIAG -DDIAG_SUMS='"$(abspath $(OUT))/gfxsums.bin"') $(if $(VIDEO),-DVIDEO=$(VIDEO)) $(if $(SCRIPT),-DSCRIPT='"$(SCRIPT)"') $(if $(FORCE),-DFORCE=$(FORCE)) -I. -idirafter $(GEN)/include -c -o $@ $<
else
$(ELF): $(OBJS) $(PLAT)
	$(CC) -static -no-pie $(LINK_FLAGS) -o $@ $(OBJS) $(PLAT) -lm
endif

# no dependency lists: a header change rebuilds everything
$(OBJ)/%.o: $(GEN)/%.c $(wildcard $(GEN)/include/*.h)
	$(CC) $(GAME_FLAGS) -I$(GEN)/include -c -o $@ $<

$(OBJ)/plat/kernel.o: kernel.c hw.h load.h
	$(CC) $(GAME_FLAGS) $(if $(filter dc,$(HOST)),,-DLATE_TICKS) -DTASK_STACK=$(STACK) -I$(GEN)/include -c -o $@ $<

$(OBJ)/plat/soft.o $(OBJ)/plat/vbench.o $(OBJ)/plat/sbench.o: $(OBJ)/plat/%.o: %.c soft.h hw.h video.h sound.h
	$(CC) -std=gnu11 -w -O2 -fsigned-char -fno-strict-aliasing -I$(GEN)/include -I. -c -o $@ $<

$(OBJ)/plat/host.o: host.c hw.h soft.h load.h video.h sound.h
	$(CC) -std=gnu11 -w -O1 -DCGCHAR='"cgchar-$(if $(filter be,$(HOST)),be,le).bin"' -fsigned-char -fno-strict-aliasing -DTASK_STACK=$(STACK) -I$(GEN)/include -I. -c -o $@ $<

$(OBJ)/plat/video.o $(OBJ)/plat/sound.o $(OBJ)/plat/load.o $(OBJ)/plat/force.o: $(OBJ)/plat/%.o: %.c video.h sound.h load.h hw.h scenes.h fighters.h
	$(CC) $(GAME_FLAGS) $(if $(filter dc,$(HOST)),,-DTRACE) -std=gnu99 -I. -I$(GEN)/include -c -o $@ $<

$(OBJ)/plat/cg_data.o: cg_data.S $(CG) $(SND)
	$(CC) -Wa,-I$(OUT) -DCG_FILE='"$(notdir $(CG))"' -DSND_FILE='"$(notdir $(SND))"' -c -o $@ $<

$(OUT)/cg-%.bin $(OUT)/cgchar-%.bin &: ../tools/mkcg.py
	$(PY) $< $(REPO)/rom/sfiii3.zip $(OUT)/cg-$*.bin $(OUT)/cgchar-$*.bin $*

$(OUT)/snd-%.bin: ../tools/mksnd.py ../tools/sndset.py
	$(PY) $< $(REPO)/rom/sfiii3nr1.zip $@ $*

$(OUT)/gfx.bin: ../tools/mkgfx.py
	$(PY) $< $(REPO)/rom/sfiii3.zip $@

.PHONY: all prep cdi
