/*
 * Mega-CD core: three images from one link (see sdk/ld/core_ram_emu.ld for
 * the firmware's contract, and scummvm-retro-go-sd's ld/scummvm_core.ld,
 * where the XIP scheme comes from).
 *
 *  RAM image  (.core_entry + .data + .bss in RAM_EMU) -- what the firmware
 *             loads like any core: the entry, the XIP boot (src/xip_boot.c),
 *             the firmware bridge and the C side of the 68000 core, plus
 *             all writable data. Kept small: the Mega-CD's PRG-RAM (512 KB)
 *             and half its Word RAM come right after it.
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

MEMORY
{
  RAM_EMU (xrw) : ORIGIN = __RAM_EMU_START__, LENGTH = __RAM_EMU_LENGTH__
  ITCM    (xrw) : ORIGIN = __ITCM_CORE_START__, LENGTH = __ITCM_CORE_LENGTH__
  XIP     (rx)  : ORIGIN = 0x98000000, LENGTH = 32M
}

PHDRS
{
  text PT_LOAD FLAGS(5);
  data PT_LOAD FLAGS(6);
  itcm PT_LOAD FLAGS(5);
  xip  PT_LOAD FLAGS(5);
}

SECTIONS
{
  .core_entry __RAM_EMU_START__ :
  {
    KEEP(*(.core_entry))
    KEEP(*(.gw_core_bridge_probe))
    . = ALIGN(4);
    /* resident: runs while the flash is being programmed, or is called
       from the 68000 core's assembly on every slow access */
    *xip_boot.o(.text* .rodata*)
    *gw_core_bridge.o(.text* .rodata*)
    *gw_core_entry.o(.text* .rodata*)
    *libgcc.a:*(.text* .rodata*)
    /* big, and run on every slice or register write: no room in ITCM, but
       a cache miss here costs much less than one in external flash */
    *cpu68k.o(.text.cpu68k_run .text.cpu68k_init .text.cpu68k_map_update .text.cpu68k_set_page)
    *(.text.scd_write_word_)
    *(.glue_7) *(.glue_7t)
    . = ALIGN(4);
    /* plain C: no constructors */
    __CORE_INIT_ARRAY_START__ = .;
    KEEP(*(SORT(.init_array.*)))
    KEEP(*(.init_array*))
    __CORE_INIT_ARRAY_END__ = .;
  } >RAM_EMU :text

  .data :
  {
    . = ALIGN(4);
    *(.data*)
    . = ALIGN(4);
    __CORE_CODE_END__ = .;
  } >RAM_EMU :data

  .bss (NOLOAD) :
  {
    . = ALIGN(8);
    *(.bss*)
    *(COMMON)
    . = ALIGN(8);
  } >RAM_EMU :data

  __CORE_BSS_END__ = .;

  ASSERT(__CORE_BSS_END__ <= __RAM_EMU_END__, "Error: RAM image does not fit in RAM_EMU")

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
    *(.ARM.exidx*) *(.ARM.extab*) *(.eh_frame*) *(.fini_array*) *(.fini) *(.init)
    *(.preinit_array*) *(.comment) *(.ARM.attributes)
  }
}
