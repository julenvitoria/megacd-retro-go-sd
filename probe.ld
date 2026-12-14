/*
 * Mega-CD probe: sdk/ld/core_ram_emu.ld plus a second segment in ITCM for
 * the assembly 68000's second copy (m68k_asm_itcm.o), to measure it from
 * the M7's zero-wait instruction memory. Taken from ESPectrum's script.
 */

INCLUDE gnw_ram_emu.ld
INCLUDE gnw_itcm_core.ld

MEMORY
{
  /* (xrw) matches reality: the image executes from writable AXI SRAM. */
  RAM_EMU (xrw) : ORIGIN = __RAM_EMU_START__, LENGTH = __RAM_EMU_LENGTH__
  ITCM    (xrw) : ORIGIN = __ITCM_CORE_START__, LENGTH = __ITCM_CORE_LENGTH__
}

PHDRS
{
  text PT_LOAD FLAGS(5); /* PF_R | PF_X */
  data PT_LOAD FLAGS(6); /* PF_R | PF_W */
  itcm PT_LOAD FLAGS(5); /* PF_R | PF_X */
}

SECTIONS
{
  /* ------------------------------------------------------------------ */
  /* Segment 0 payload (file-backed): entry + text/rodata + init_array  */
  /* ------------------------------------------------------------------ */
  .core_entry __RAM_EMU_START__ :
  {
    /* Offset 0: Thumb trampoline — firmware jumps here blindly. */
    KEEP(*(.core_entry))

    /* ABI bake-ins for pack_core.py (KEEP: otherwise --gc-sections drops). */
    KEEP(*(.gw_core_bridge_probe))

    . = ALIGN(4);
    *(EXCLUDE_FILE(*m68k_asm_itcm.o) .text*)
    *(.rodata*)
    *(.glue_7)
    *(.glue_7t)

    /* Nested in .core_entry so packaging needs no third --only-section. */
    . = ALIGN(4);
    __CORE_INIT_ARRAY_START__ = .;
    KEEP(*(SORT(.init_array.*)))
    KEEP(*(.init_array*))
    __CORE_INIT_ARRAY_END__ = .;
  } >RAM_EMU :text

  /* ------------------------------------------------------------------ */
  /* Initialized data (file-backed). May be empty — do not ALIGN before. */
  /* ------------------------------------------------------------------ */
  .data :
  {
    *(.data*)
  } >RAM_EMU :data

  /* End of bytes stored in the CORE .bin for segment 0. */
  __CORE_CODE_END__ = .;

  /* ------------------------------------------------------------------ */
  /* BSS (NOT in the .bin). Firmware zeroes [__CORE_CODE_END__, here).  */
  /* ------------------------------------------------------------------ */
  .bss (NOLOAD) :
  {
    . = ALIGN(8);
    *(.bss*)
    *(COMMON)
    . = ALIGN(8);
  } >RAM_EMU :data

  __CORE_BSS_END__ = .;

  ASSERT(__CORE_BSS_END__ <= __RAM_EMU_END__,
         "Error: core code+data+bss overflows RAM_EMU")

  /* Segment 1: the hot code, executing from ITCM. VMA in ITCM, LMA after
     segment 0's payload; pack_core.py finds the __CORE_ITCM_* symbols. */
  .core_itcm __ITCM_CORE_START__ : AT(__CORE_CODE_END__)
  {
    __CORE_ITCM_CODE_START__ = .;
    *m68k_asm_itcm.o(.text*)
    . = ALIGN(4);
    __CORE_ITCM_CODE_END__ = .;
  } >ITCM :itcm

  /* Code only: the state stays in RAM_EMU. */
  __CORE_ITCM_BSS_END__ = __CORE_ITCM_CODE_END__;
  ASSERT(__CORE_ITCM_CODE_END__ <= __ITCM_CORE_START__ + __ITCM_CORE_LENGTH__,
         "Error: the hot code overflows the 64K ITCM segment")

  /* Empty unwind table bounds (Stella / -lstdc++ may still reference). */
  __exidx_start = .;
  __exidx_end = .;

  /DISCARD/ :
  {
    *(.fini_array*)
    *(.preinit_array*)
    *(.ARM.exidx*)
    *(.ARM.extab*)
    *(.comment)
    *(.ARM.attributes)
  }
}
