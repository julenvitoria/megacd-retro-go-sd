# Mega-CD — Sega Mega-CD / Sega CD core for Retro-Go SD.
#
#   make            — build + pack → megacd.bin  (SD: /cores/)
#   make host       — host/mcd_host, the same emulator on a PC (host/Makefile.mcd)
#
# Discs: /roms/megacd/*.cue (+ their .bin) or .iso. BIOS: /bios/megacd/
# bios_CD_U.bin, bios_CD_E.bin, bios_CD_J.bin.
#
# Mega Drive: Gwenesis (src/gwenesis, submodule, branch megacd). CD hardware:
# Genesis Plus GX's (src/cd, see its README). Both 68000s: Musashi (src/m68k)
# shared by the two CPUs, and the Thumb-2 core (src/cpu68k + tools/gen68k.py).
# The code runs from external flash (XIP): ld/megacd_core.ld, src/xip_boot.c,
# tools/xip_pack.py. The old feasibility probe: make -f Makefile.probe.

PROJECT_KIND ?= core

CORE_NAME  := megacd
# src/core_start.S, which goes on to app_main_megacd (src/xip_boot.c)
CORE_ENTRY := core_start
ROM_DIRNAME := megacd
BUILD_ID   := 0x4D434431                 # "MCD1": tells this core's .bin apart in /cores

G := src/gwenesis/src
comma := ,

#######################################
# 68000: Musashi + the Thumb-2 core, one jump table in flash
#######################################
M68K_DIR := src/m68k
GEN_DIR  := build/gen
CPU68K_CC := $(if $(GCC_PATH),$(GCC_PATH)/)arm-none-eabi-gcc
CPU68K_DEFS := -DLSB_FIRST -DTARGET_GNW -DCPU68K -DCPU68K_MULTI -DCPU68K_CONST_JT -DCPU68K_ITCM_JT -DGWENESIS_MCD -DCPU68K_IDLE_SKIP -DCPU68K_PROF_H='"mcd_prof.h"'
CPU68K_GEN := $(shell mkdir -p $(GEN_DIR)/new && \
  python3 tools/gen68k.py $(GEN_DIR)/new $(M68K_DIR) >/dev/null && \
  src/cpu68k/gen_offsets.sh $(CPU68K_CC) -mcpu=cortex-m7 -mthumb -mfloat-abi=hard -mfpu=fpv5-d16 \
    -O2 $(CPU68K_DEFS) -I$(M68K_DIR) > $(GEN_DIR)/new/cpu68k_offsets.h && \
  for f in $(GEN_DIR)/new/*; do cmp -s $$f $(GEN_DIR)/$$(basename $$f) || cp $$f $(GEN_DIR)/; done && echo ok)
ifneq ($(CPU68K_GEN),ok)
$(error cpu68k: generating the core failed)
endif
CORE_ASM_SOURCES := $(GEN_DIR)/cpu68k_gen.S src/core_start.S
CORE_ASFLAGS := -I$(GEN_DIR)

CORE_C_SOURCES := \
$(M68K_DIR)/m68kcpu.c \
src/cpu68k/cpu68k.c \
$(G)/cpus/Z80/Z80.c \
$(G)/sound/z80inst.c \
$(G)/sound/ym2612.c \
$(G)/sound/gwenesis_sn76489.c \
$(G)/bus/gwenesis_bus.c \
$(G)/bus/gwenesis_sram.c \
$(G)/bus/gwenesis_eeprom.c \
$(G)/io/gwenesis_io.c \
$(G)/vdp/gwenesis_vdp_mem.c \
$(G)/vdp/gwenesis_vdp_gfx.c \
$(G)/savestate/gwenesis_savestate.c \
src/cd/blip_buf.c \
src/cd/cd_cart.c \
src/cd/cdc.c \
src/cd/cdd.c \
src/cd/chd/chd_file.c \
src/cd/chd/chd_flac.c \
src/cd/chd/chd_inflate.c \
src/cd/chd/chd_lzma.c \
src/cd/gfx.c \
src/cd/mcd.c \
src/cd/mcd_main.c \
src/cd/mcd_state.c \
src/cd/pcm.c \
src/cd/s68k_hold.c \
src/cd/s68k_wait.c \
src/cd/scd.c \
src/main_megacd.c \
src/xip_boot.c \
src/md_i18n.c

CORE_C_INCLUDES := \
-I$(M68K_DIR) \
-Isrc/cpu68k -I$(GEN_DIR) \
-I$(G)/cpus/Z80 \
-I$(G)/sound \
-I$(G)/bus \
-I$(G)/vdp \
-I$(G)/io \
-I$(G)/savestate \
-Isrc/cd \
-Isrc

GNW_CORE_SDK ?= sdk
BUILD_DIR ?= build/$(PROJECT_KIND)
OPT := -O2

CORE_C_DEFS := \
-DTABLES_FULL \
-DPROJECT_KIND_CORE=1 \
-DCOVERFLOW=1 \
-DCHEAT_CODES=1 \
-DMAX_CHEAT_CODES=13 \
-DGWENESIS_LUT8 \
-DMCD_FATFS \
-DGW_MCD_ALLOC \
-DBLIP_MONO \
-DYM2612_CONST_TABLES \
-D'YM2612_FAST_TABLE=__attribute__((section(".cpu68k_itcm.ym2612")))' \
-D'GFX_FAST_CODE=__attribute__((noinline,section(".cpu68k_itcm.gfx")))' \
-D'MCD_FAST_CODE=__attribute__((noinline,section(".cpu68k_itcm.mcd")))' \
-DBUS_DISABLE_LOGGING=1 \
-DMCD_BUILD_ID=$(BUILD_ID) -DYM2612_SILENT_FAST -DZ80_IDLE_SKIP -DZ80_LOOP_SKIP \
$(CPU68K_DEFS)

# make HUD=1: frame counter (16 bits) in the top-left corner, for gwemu runs
ifeq ($(HUD),1)
CORE_C_DEFS += -DMCD_HUD $(HUD_DEFS)
CORE_HI_SIZE := 80K
endif

# make PROF=1: "Profiler" in the pause menu, where the time of a frame goes
# (make clean when changing it)
ifeq ($(PROF),1)
CORE_C_DEFS += -DMCD_PROF
CORE_HI_SIZE := 80K
endif

CORE_LDSCRIPT := ld/megacd_core.ld
# ym2612.c builds its tables with sin()/log(); xip_pack.py reads the relocations
# (.data has code: ld/megacd_core.ld)
CORE_LDLIBS := -lm -Wl,--emit-relocs -Wl,--no-warn-rwx-segments $(if $(CORE_HI_SIZE),-Wl$(comma)--defsym=CORE_HI_SIZE=$(CORE_HI_SIZE))

PACKED_BIN  := $(CORE_NAME).bin
PAD_LOGO    := src/assets/pad.png
HEADER_LOGO := src/assets/header.png

include $(GNW_CORE_SDK)/Makefile

PACK_CORE := $(GNW_CORE_SDK)/tools/pack_core.py
CORE_VERSION ?= $(shell git describe --tags --dirty 2>/dev/null || echo NOTAG)

.PHONY: pack host
pack: $(TARGET_BIN) $(PAD_LOGO) $(HEADER_LOGO) tools/xip_pack.py
	$(V)$(ECHO) [ PACK CORE ] $(PACKED_BIN) version=$(CORE_VERSION)
	$(V)python3 $(PACK_CORE) \
		--elf $(TARGET_ELF) --bin $(TARGET_BIN) \
		--system name="Sega Mega-CD",dirname=$(ROM_DIRNAME),ext="cue iso chd",parse=cdrom,pad_logo=$(PAD_LOGO),header_logo=$(HEADER_LOGO) \
		--core-name "Mega-CD" \
		--version "$(CORE_VERSION)" \
		--logo-invert \
		--nm $(if $(GCC_PATH),$(GCC_PATH)/)arm-none-eabi-nm \
		--objcopy $(if $(GCC_PATH),$(GCC_PATH)/)arm-none-eabi-objcopy \
		--out $(BUILD_DIR)/packed.bin
	$(V)python3 tools/xip_pack.py --elf $(TARGET_ELF) --core $(BUILD_DIR)/packed.bin \
		--build-id $(BUILD_ID) --out $(PACKED_BIN)

all: pack

host:
	$(MAKE) -C host -f Makefile.mcd

clean::
	$(V)rm -f $(PACKED_BIN)
