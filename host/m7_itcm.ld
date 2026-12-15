/* test68k/an500.ld with the 68000 core at address 0, as in the console's ITCM
   (its jump table needs it: CPU68K_ITCM_JT). QEMU starts from the vectors at
   0; m7_itcm.S then copies the ITCM image over them. */
MEMORY {
  ITCM (rwx) : ORIGIN = 0x00000000, LENGTH = 64K
  CODE (rx)  : ORIGIN = 0x00010000, LENGTH = 4M - 64K
  RAM  (rwx) : ORIGIN = 0x60000000, LENGTH = 16M
}
ENTRY(reset_handler)
PHDRS { boot PT_LOAD; text PT_LOAD; itcm PT_LOAD; data PT_LOAD; }
SECTIONS {
  .vectors 0x00010000 : AT(0) { KEEP(*(.vectors)) } > CODE :boot
  .text : AT(ADDR(.text)) { KEEP(*(.vectors2)) *(EXCLUDE_FILE(*cpu68k_gen*) .text*) *(.text*) *(.rodata*) KEEP(*(.init)) KEEP(*(.fini))
            . = ALIGN(4); __preinit_array_start = .; KEEP(*(.preinit_array)) __preinit_array_end = .;
            __init_array_start = .; KEEP(*(.init_array*)) __init_array_end = .;
            __fini_array_start = .; KEEP(*(.fini_array*)) __fini_array_end = .; } > CODE :text
  .ARM.exidx : { __exidx_start = .; *(.ARM.exidx*) __exidx_end = .; . = ALIGN(16); __itcm_load = .; } > CODE :text
  .core_itcm 0 : AT(__itcm_load) { KEEP(*(.cpu68k_itcm0)) *(.cpu68k_itcm*) . = ALIGN(4); __itcm_size = .; } > ITCM :itcm
  .data : { *(.data*) } > RAM :data
  .bss (NOLOAD) : { __bss_start__ = .; *(.bss*) *(COMMON) __bss_end__ = .; } > RAM :data
  end = .; __end__ = .;
  __stack = ORIGIN(RAM) + LENGTH(RAM);
}
