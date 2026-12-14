    .syntax unified
    .thumb
    .section .vectors,"a"
    .word __stack
    .word reset_handler + 1
    .rept 14
    .word fault_handler + 1
    .endr

    .text
    .thumb_func
    .global reset_handler
reset_handler:
    ldr r0, =0xE000ED88      @ CPACR: full access to CP10/CP11 (FPU)
    ldr r1, [r0]
    orr r1, r1, #(0xF << 20)
    str r1, [r0]
    dsb
    isb
    ldr sp, =__stack
    b _start

    .thumb_func
fault_handler:
    mrs r0, ipsr
    bl harness_fault
1:  b 1b
