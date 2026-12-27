/*
 * Mega-CD core: three images from one link (see sdk/ld/core_ram_emu.ld for
 * the firmware's contract, and scummvm-retro-go-sd's ld/scummvm_core.ld,
 * where the XIP scheme comes from).
 *
 *  RAM image  (.core_entry + .data + .bss in RAM_EMU) -- what the firmware
 *             loads like any core: the entry, the XIP boot (src/xip_boot.c),
 *             the firmware bridge and the C side of the 68000 core, plus
 *             all writable data. Loaded at the start of RAM_EMU, it moves
 *             itself to the end (src/core_start.S): the LCD's 150 KB of
 *             bonus end where RAM_EMU starts, and with nothing in between
 *             the Word RAM is 256 KB in one piece and the PRG-RAM 512 KB in
 *             another. They have to be: the 68000 core's program counter is
 *             a host address (Sol-Feace has code across $220000, the middle
 *             of the Word RAM).
 *  ITCM image (.core_itcm) -- the 68000 core's entry, exits and hottest
 *             handlers (section .cpu68k_itcm, chosen by tools/gen68k.py).
 *  XIP image  (.xip, linked at XIP_VMA) -- all the rest of the code and the
 *             read-only data (the 68000 jump table is 256 KB of it).
 *             tools/xip_pack.py appends it to the .bin; at boot the firmware
 *             caches the .bin in external flash and src/xip_boot.c relocates
 *             the words that point into it.
 *
 * Calls between the images are out of BL range: the linker puts long-branch
 * veneers in, whose target words xip_pack.py relocates too.
 */
INCLUDE gnw_ram_emu.ld
INCLUDE gnw_itcm_core.ld

XIP_VMA = 0x98000000;

/* room for .data + .bss, at the end of the RAM (HUD builds need more) */
__CORE_HI_START__ = __RAM_EMU_END__ - (DEFINED(CORE_HI_SIZE) ? CORE_HI_SIZE : 72K);

MEMORY
{
  RAM_EMU (xrw) : ORIGIN = __RAM_EMU_START__, LENGTH = __RAM_EMU_LENGTH__
  ITCM    (xrw) : ORIGIN = __ITCM_CORE_START__, LENGTH = __ITCM_CORE_LENGTH__
  XIP     (rx)  : ORIGIN = 0x98000000, LENGTH = 32M
}

PHDRS
{
  text PT_LOAD FLAGS(5);
  data PT_LOAD FLAGS(7);
  itcm PT_LOAD FLAGS(5);
  xip  PT_LOAD FLAGS(5);
}

SECTIONS
{
  /* what the firmware jumps to: src/core_start.S copies the rest to its place.
     Nothing of this is used after that. */
  .core_entry __RAM_EMU_START__ :
  {
    KEEP(*(.core_entry))
    KEEP(*(.core_start))
    KEEP(*(.gw_core_bridge_probe))
    . = ALIGN(8);
    /* plain C: no constructors */
    __CORE_INIT_ARRAY_START__ = .;
    __CORE_INIT_ARRAY_END__ = .;
  } >RAM_EMU :text

  /* The RAM image proper, code and data (the SDK's Makefile takes .core_entry
     and .data to the .bin). Loaded after .core_entry, runs at the end of the
     RAM: see the top of this file. */
  .data __CORE_HI_START__ : AT(LOADADDR(.core_entry) + SIZEOF(.core_entry))
  {
    /* first: the RAM goes on for 64 KB before and after it (cpu68k.c) */
    *(.bss.hcbuf)
    /* resident: runs while the flash is being programmed, or is called
       from the 68000 core's assembly on every slow access */
    *xip_boot.o(.text* .rodata*)
    *gw_core_bridge.o(.text* .rodata*)
    *gw_core_entry.o(.text* .rodata*)
    /* big, and run on every slice or register write: no room in ITCM, but
       a cache miss here costs much less than one in external flash */
    *cpu68k.o(.text.cpu68k_run .text.m68ki_check_interrupts .text.cpu68k_init .text.cpu68k_map_update .text.cpu68k_set_page)
    *(.text.scd_write_word_)
    *(.glue_7) *(.glue_7t)
    . = ALIGN(4);
    *(.data*)
    . = ALIGN(8);
    __CORE_HI_END__ = .;
  } >RAM_EMU :data

  .bss (NOLOAD) :
  {
    . = ALIGN(8);
    *(.bss*)
    *(COMMON)
    . = ALIGN(8);
    __CORE_HI_BSS_END__ = .;
  } >RAM_EMU :data

  /* as the firmware sees it: what it loads, with no .bss (core_start.S) */
  __CORE_HI_LOAD__ = LOADADDR(.data);
  __CORE_CODE_END__ = LOADADDR(.data) + SIZEOF(.data);
  __CORE_BSS_END__ = __CORE_CODE_END__;

  ASSERT(__CORE_HI_START__ + 66K <= __RAM_EMU_END__, "Error: .bss.hcbuf is too near the end of the RAM")
  /* 4 KB of the PCM chip's RAM go after it (mcd_alloc in main_megacd.c). Anywhere
     else they push a sound buffer into the firmware's heap, whose menu of saved
     games then faults. */
  ASSERT(__CORE_HI_BSS_END__ + 4K <= __RAM_EMU_END__, "Error: the RAM image leaves less than 4 KB after it")

  /* ITCM: VMA in ITCM, LMA after the RAM image's payload; pack_core.py finds
     the __CORE_ITCM_* symbols and makes it a segment the firmware loads. */
  .core_itcm __ITCM_CORE_START__ : AT(__CORE_CODE_END__)
  {
    __CORE_ITCM_CODE_START__ = .;
    /* the 68000's jump table: its pages are at address 0 (gen68k.py) */
    KEEP(*(.cpu68k_itcm0))
    ASSERT(cpu68k_pages == 0, "Error: the 68000's jump table is not at address 0");
    *(.cpu68k_itcm*)
    /* what runs most besides the 68000 handlers (samples of the program
       counter on the console, Batman Returns and Sonic CD), for the room
       the handlers leave */
    *cpu68k.o(.text*)
    INCLUDE ld/itcm_hot.ld
    . = ALIGN(4);
    __CORE_ITCM_CODE_END__ = .;
  } >ITCM :itcm

  __CORE_ITCM_BSS_END__ = __CORE_ITCM_CODE_END__;
  ASSERT(__CORE_ITCM_CODE_END__ <= __ITCM_CORE_START__ + __ITCM_CORE_LENGTH__,
         "Error: .cpu68k_itcm overflows the 64K ITCM segment")

  .xip XIP_VMA :
  {
    __xip_start = .;
    *(.text*) *(.xtext*)
    *(.rodata*)
    . = ALIGN(16);
    __xip_end = .;
  } >XIP :xip

  __exidx_start = .;
  __exidx_end = .;

  /DISCARD/ :
  {
    *(.init_array*) *(.ARM.exidx*) *(.ARM.extab*) *(.eh_frame*) *(.fini_array*) *(.fini) *(.init)
    *(.preinit_array*) *(.comment) *(.ARM.attributes)
  }
}
