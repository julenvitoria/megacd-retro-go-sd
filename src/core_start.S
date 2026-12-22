/*
 * First thing of the core to run (GNW_CORE_ENTRY_TARGET): the RAM image goes
 * from where the firmware loaded it to the end of the RAM, where it is linked
 * (ld/megacd_core.ld), and on to app_main_megacd (src/xip_boot.c) there. The
 * firmware's r0-r2 are its arguments, and lr the way back to the firmware.
 */
    .syntax unified
    .thumb
    .section .core_start, "ax"
    .global core_start
    .type core_start, %function
    .thumb_func
core_start:
    ldr  r3, =__CORE_HI_START__
    ldr  r12, =__CORE_HI_LOAD__
    push {r0-r2, r4}
    ldr  r2, =__CORE_HI_END__
1:  cmp  r3, r2
    bhs  2f
    ldr  r0, [r12], #4
    str  r0, [r3], #4
    b    1b
2:  ldr  r2, =__CORE_HI_BSS_END__
    movs r0, #0
3:  cmp  r3, r2
    bhs  4f
    str  r0, [r3], #4
    b    3b
4:  /* it is code: out of the data cache, and nothing old in the other one */
    dsb
    ldr  r3, =__CORE_HI_START__
    bic  r3, r3, #31
    ldr  r2, =__CORE_HI_END__
    ldr  r4, =0xE000EF68        /* DCCMVAC */
5:  str  r3, [r4]
    adds r3, r3, #32
    cmp  r3, r2
    blo  5b
    dsb
    ldr  r4, =0xE000EF50        /* ICIALLU */
    str  r0, [r4]
    dsb
    isb
    pop  {r0-r2, r4}
    ldr  pc, =app_main_megacd
    .ltorg
