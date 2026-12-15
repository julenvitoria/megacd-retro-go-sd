# Mega-CD probe for the Game & Watch (Retro-Go SD homebrew)
#
#   make            — build + pack McdProbe.bin  (-> /homebrews/ on the SD)
#   make host       — host/bench_host: the 68000 benchmark on a PC

PROJECT_KIND ?= homebrew

CORE_NAME  := mcdprobe
CORE_ENTRY := app_main

CORE_C_SOURCES := \
src/main.c \
src/bench68k.c \
src/m68k/m68kcpu.c \
src/asm68k.c

CORE_ASM_SOURCES := src/m68k_asm.S src/m68k_asm_itcm.S
CORE_LDSCRIPT := probe.ld

CORE_C_INCLUDES := -Isrc -Isrc/m68k
OPT := -O2

GNW_CORE_SDK ?= sdk
BUILD_DIR ?= build/$(PROJECT_KIND)

ifeq ($(PROJECT_KIND),homebrew)
CORE_C_DEFS := -DPROJECT_KIND_HOMEBREW=1 -DLSB_FIRST -DTABLES_FULL -DTARGET_GNW
PACKED_BIN := McdProbe.bin
HB_NAME    := Mega-CD probe
else
$(error the probe is a homebrew: PROJECT_KIND must be 'homebrew')
endif

include $(GNW_CORE_SDK)/Makefile

PACK_HOMEBREW := $(GNW_CORE_SDK)/tools/pack_homebrew.py
CORE_VERSION ?= v0.0.1

.PHONY: pack host
pack: $(TARGET_BIN)
	$(V)$(ECHO) [ PACK GWHB ] $(PACKED_BIN)
	$(V)python3 $(PACK_HOMEBREW) \
		--nm $(if $(GCC_PATH),$(GCC_PATH)/)arm-none-eabi-nm \
		--elf $(TARGET_ELF) --bin $(TARGET_BIN) \
		--name "$(HB_NAME)" --version "$(CORE_VERSION)" \
		--out $(PACKED_BIN)

all: pack

host:
	gcc -O2 -DLSB_FIRST -DTABLES_FULL -DTARGET_GNW -Isrc -Isrc/m68k -w \
		src/bench68k.c src/m68k/m68kcpu.c host/bench_host.c -o host/bench_host
