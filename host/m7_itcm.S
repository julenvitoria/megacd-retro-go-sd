/* test68k/start.S for m7_itcm.ld: the 68000 core to address 0, then main */
    .syntax unified
    .thumb
    .macro VECTORS
    .word __stack
    .word reset_handler + 1
    .rept 14
    .word fault_handler + 1
    .endr
    .endm
    .section .vectors,"a"
    VECTORS
    .section .vectors2,"a"
    .align 7
vectors2:
    VECTORS

    .text
    .thumb_func
    .global reset_handler
reset_handler:
    ldr r0, =0xE000ED88      @ CPACR: full access to CP10/CP11 (FPU)
    ldr r1, [r0]
    orr r1, r1, #(0xF << 20)
    str r1, [r0]
    ldr r0, =0xE000ED08      @ VTOR: the copy of the vectors that stays
    ldr r1, =vectors2
    str r1, [r0]
    dsb
    movs r0, #0
    ldr r1, =__itcm_load
    ldr r2, =__itcm_size
1:  ldr r3, [r1], #4
    str r3, [r0], #4
    cmp r0, r2
    blo 1b
    dsb
    isb
    ldr sp, =__stack
    b _start

    .thumb_func
fault_handler:
    mrs r0, ipsr
    bl harness_fault
1:  b 1b
