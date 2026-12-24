# Graphics prototype. ROMSET is your own sfiii3.zip; nothing from it is kept in the repository.
ROMSET ?= ../../rom/sfiii3.zip
OUT ?= ../../build/dreamcast
STAGE ?= 4
FIGHTERS ?= hugo q

all: $(OUT)/proto.elf

$(OUT)/proto.bin: ../tools/mkproto.py ../tools/cps3gfx.py ../tools/cps3dec.c
	mkdir -p $(OUT)
	python3 -B ../tools/mkproto.py $(ROMSET) $@ $(STAGE) $(FIGHTERS)

$(OUT)/proto.elf: proto.c data.S $(OUT)/proto.bin
	$(KOS_CC) $(KOS_CFLAGS) $(KOS_LDFLAGS) -Wa,-I$(OUT) -o $@ proto.c data.S $(KOS_LIBS)
	$(KOS_SIZE) $@

cdi: $(OUT)/proto.elf
	$(KOS_MKDCDISC) -e $< -o $(OUT)/proto.cdi -n SF3PROTO -N

clean:
	rm -f $(OUT)/proto.*

.PHONY: all cdi clean
