# 68000 test harness (SingleStepTests/680x0) — see README in this folder.
#
#   make data            convert the tests (needs SST=path to 680x0/68000/v1)
#   make host            build/harness_host: Musashi on the PC
#   make musashi asm     build/harness_{musashi,asm}.elf for QEMU (Cortex-M7)
#   make test            run the asm core on QEMU over every file
#   make test-musashi    same with Musashi (the baseline)

TC   ?= /home/claude/toolchain/xpack-arm-none-eabi-gcc-15.2.1-1.1/bin/arm-none-eabi-
SST  ?= /home/claude/sst680x0/68000/v1
CC    = $(TC)gcc
CPU   = -mcpu=cortex-m7 -mthumb -mfloat-abi=hard -mfpu=fpv5-d16
DEFS  = -DLSB_FIRST -DTABLES_FULL -DTARGET_GNW
INC   = -I../src/m68k -I../src/cpu68k -Ibuild
CFLAGS = $(CPU) -O2 -w $(DEFS) $(INC) --specs=rdimon.specs -T an500.ld
MUSASHI = ../src/m68k/m68kcpu.c
GEN    = ../tools/gen68k.py

.PHONY: all data host musashi asm multi test test-multi test-musashi clean
all: asm

data:
	mkdir -p data
	python3 sst2bin.py data $(SST)/*.json.gz
	ls data/*.bin > data/all.txt

host:
	mkdir -p build
	gcc -O2 -w $(DEFS) -I../src/m68k harness.c cpu_musashi.c $(MUSASHI) -o build/harness_host

build/cpu68k_offsets.h: ../src/cpu68k/offsets.c ../src/m68k/m68k.h
	mkdir -p build
	../src/cpu68k/gen_offsets.sh $(CC) $(CPU) -O2 $(DEFS) -I../src/m68k > $@

build/cpu68k_gen.S build/cpu68k_table.c build/cpu68k_fallback.h: $(GEN)
	mkdir -p build
	python3 $(GEN) build ../src/m68k

musashi: build/harness_musashi.elf
build/harness_musashi.elf: harness.c cpu_musashi.c start.S an500.ld $(MUSASHI)
	$(CC) $(CFLAGS) start.S harness.c cpu_musashi.c $(MUSASHI) -o $@

asm: build/harness_asm.elf
build/harness_asm.elf: harness.c cpu_asm.c start.S an500.ld $(MUSASHI) ../src/cpu68k/cpu68k.c \
		build/cpu68k_offsets.h build/cpu68k_gen.S build/cpu68k_table.c build/cpu68k_fallback.h
	$(CC) $(CFLAGS) -DCPU68K -DCPU68K_CHECK_ALL=1 start.S harness.c cpu_asm.c $(MUSASHI) \
		../src/cpu68k/cpu68k.c build/cpu68k_gen.S build/cpu68k_table.c -o $@

# Same core with two CPU contexts (Mega-CD); tests alternate between them.
multi: build/harness_multi.elf
build/harness_multi.elf: harness.c cpu_asm.c start.S an500.ld $(MUSASHI) ../src/cpu68k/cpu68k.c \
		build/cpu68k_offsets.h build/cpu68k_gen.S build/cpu68k_table.c build/cpu68k_fallback.h
	$(CC) $(CFLAGS) -DCPU68K -DCPU68K_MULTI -DCPU68K_CHECK_ALL=1 start.S harness.c cpu_asm.c $(MUSASHI) \
		../src/cpu68k/cpu68k.c build/cpu68k_gen.S build/cpu68k_table.c -o $@

test-multi: build/harness_multi.elf
	./run_qemu.sh build/harness_multi.elf -v 3 -f data/all.txt

test: build/harness_asm.elf
	./run_qemu.sh build/harness_asm.elf -v 3 -f data/all.txt

test-musashi: build/harness_musashi.elf
	./run_qemu.sh build/harness_musashi.elf -v 0 -f data/all.txt

clean:
	rm -rf build
