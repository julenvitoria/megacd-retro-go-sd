/*
 * Mega-CD probe: a 68000 in Thumb-2 assembly, ONLY the instructions of the
 * probe's loop, to measure how much faster than Musashi (C) a hand-written
 * core could be on the Cortex-M7. Built twice: in RAM_EMU (SUF empty) and in
 * ITCM (SUF=_itcm, placed by probe.ld).
 *
 * It is written the way a whole core would be, so the number means
 * something: a 64K-entry jump table indexed by the opcode, family handlers
 * that decode their register fields, every memory access through the
 * 64 KB-bank map (with a check for an unmapped bank), 68000 flags kept in
 * ARM's NZCV layout, X apart, and the cycle count checked after every
 * instruction.
 *
 * Registers while running:
 *   r4  context (Ctx below)       r5  PC, a host pointer to the next word
 *   r6  cycles left               r7  jump table
 *   r8  bank map (256 x base)     r9  flags, NZCV in bits 31..28
 *   r10 X (0 or 1)                r11 cycles asked for
 *
 * Ctx: d[8] at 0, a[8] at 32, pc (host) at 64, map at 68, x at 72,
 * flags at 76, stop reason at 80 (0 cycles, 1 illegal, 2 bus).
 *
 * Memory holds 68000 words in the CPU's byte order (as Gwenesis's
 * TARGET_GNW): a word is a plain halfword load, a long is a load and a
 * rotate by 16.
 */
#ifndef SUF
#define SUF
#endif
#define CAT2(a, b) a##b
#define CAT(a, b) CAT2(a, b)
#define N(x) CAT(x, SUF)

    .syntax unified
    .thumb
    .text
    .align 2

/* Next instruction: count the cycles, stop when they run out, dispatch. */
.macro NEXT cyc
    subs    r6, r6, #\cyc
    ble.w   N(.Lexit)
    ldrh    r0, [r5], #2
    ldr.w   pc, [r7, r0, lsl #2]
.endm

.macro NEXT_R                   /* cycles already taken off r6 */
    cmp     r6, #0
    ble.w   N(.Lexit)
    ldrh    r0, [r5], #2
    ldr.w   pc, [r7, r0, lsl #2]
.endm

/* host address of 68000 address \addr into \host (\addr is consumed) */
.macro MAP host, addr
    ubfx    \host, \addr, #16, #8
    ldr.w   \host, [r8, \host, lsl #2]
    cmp     \host, #0
    beq.w   N(.Lbus)
    uxth    \addr, \addr
    add     \host, \host, \addr
.endm

/* uint32_t mcd68k_run(Ctx *c, int32_t cycles, void *const *jt) */
    .global N(mcd68k_run)
    .thumb_func
N(mcd68k_run):
    push    {r4-r11, lr}
    mov     r4, r0
    mov     r6, r1
    mov     r11, r1
    mov     r7, r2
    ldr     r5, [r4, #64]
    ldr     r8, [r4, #68]
    ldr     r10, [r4, #72]
    ldr     r9, [r4, #76]
    movs    r0, #0
    str     r0, [r4, #80]
    ldrh    r0, [r5], #2
    ldr.w   pc, [r7, r0, lsl #2]

N(.Lbus):
    movs    r0, #2
    b       N(.Lstop)
    .thumb_func
N(op_illegal):
    movs    r0, #1
N(.Lstop):
    str     r0, [r4, #80]
    subs    r5, r5, #2
N(.Lexit):
    str     r5, [r4, #64]
    str     r10, [r4, #72]
    str     r9, [r4, #76]
    sub     r0, r11, r6
    pop     {r4-r11, pc}

/* lea (xxx).w,An                 0100 aaa1 1111 1000 */
    .thumb_func
N(op_lea_absw):
    ldrsh   r1, [r5], #2
    ubfx    r2, r0, #9, #3
    add     r2, r4, r2, lsl #2
    str     r1, [r2, #32]
    NEXT    8

/* move.w #imm,Dn                 0011 ddd0 0011 1100 */
    .thumb_func
N(op_movew_imm_dn):
    ldrh    r1, [r5], #2
    ubfx    r2, r0, #9, #3
    strh    r1, [r4, r2, lsl #2]
    lsls    r1, r1, #16             @ N, Z; C = 0
    mrs     r9, apsr
    bic     r9, r9, #0x10000000     @ V = 0
    NEXT    8

/* move.l Dm,(An)+                0010 aaa0 1100 0mmm */
    .thumb_func
N(op_movel_dn_anpi):
    and     r1, r0, #7
    ldr.w   r1, [r4, r1, lsl #2]
    ubfx    r2, r0, #9, #3
    add     r2, r4, r2, lsl #2
    ldr     r3, [r2, #32]
    adds    r12, r3, #4
    str     r12, [r2, #32]
    MAP     r12, r3
    ror     r0, r1, #16
    str     r0, [r12]
    tst     r1, r1                  @ N, Z
    mrs     r9, apsr
    bic     r9, r9, #0x30000000     @ C = V = 0
    NEXT    12

/* add.w Dm,Dn                    1101 nnn0 0100 0mmm */
    .thumb_func
N(op_addw_dn_dn):
    and     r1, r0, #7
    ldrh.w  r1, [r4, r1, lsl #2]
    ubfx    r2, r0, #9, #3
    ldrh.w  r3, [r4, r2, lsl #2]
    lsls    r1, r1, #16
    adds    r3, r1, r3, lsl #16
    mrs     r9, apsr
    lsrs    r3, r3, #16
    strh.w  r3, [r4, r2, lsl #2]
    ubfx    r10, r9, #29, #1        @ X = C
    NEXT    4

/* move.w (Am),Dn                 0011 nnn0 0001 0mmm */
    .thumb_func
N(op_movew_ind_dn):
    and     r1, r0, #7
    add     r1, r4, r1, lsl #2
    ldr     r3, [r1, #32]
    MAP     r12, r3
    ldrh    r1, [r12]
    ubfx    r2, r0, #9, #3
    strh.w  r1, [r4, r2, lsl #2]
    lsls    r1, r1, #16
    mrs     r9, apsr
    bic     r9, r9, #0x10000000
    NEXT    8

/* lsl.w #n,Dm                    1110 ccc1 0100 1mmm */
    .thumb_func
N(op_lslw_imm_dn):
    ubfx    r1, r0, #9, #3
    subs    r1, r1, #1
    and     r1, r1, #7
    adds    r1, r1, #1              @ 0 means 8
    and     r2, r0, #7
    ldrh.w  r3, [r4, r2, lsl #2]
    lsls    r3, r3, #16
    lsls    r3, r3, r1              @ C = last bit out
    mrs     r9, apsr
    bic     r9, r9, #0x10000000
    ubfx    r10, r9, #29, #1
    lsrs    r3, r3, #16
    strh.w  r3, [r4, r2, lsl #2]
    subs    r6, r6, #6
    sub     r6, r6, r1, lsl #1      @ 6 + 2n cycles
    NEXT_R

/* addq.l #n,Dm                   0101 nnn0 1000 0mmm */
    .thumb_func
N(op_addql_dn):
    ubfx    r1, r0, #9, #3
    subs    r1, r1, #1
    and     r1, r1, #7
    adds    r1, r1, #1
    and     r2, r0, #7
    ldr.w   r3, [r4, r2, lsl #2]
    adds    r3, r3, r1
    mrs     r9, apsr
    str.w   r3, [r4, r2, lsl #2]
    ubfx    r10, r9, #29, #1
    NEXT    8

/* dbf Dm,disp (dbra)             0101 0001 1100 1mmm */
    .thumb_func
N(op_dbf):
    and     r2, r0, #7
    ldrh.w  r3, [r4, r2, lsl #2]
    subs    r3, r3, #1
    strh.w  r3, [r4, r2, lsl #2]
    lsls    r1, r3, #16
    adds    r1, r1, #0x10000        @ zero when the word is now -1
    beq     1f
    ldrsh   r1, [r5]
    add     r5, r5, r1              @ from the displacement word
    NEXT    10
1:  adds    r5, r5, #2
    NEXT    14

/* bra.s disp                     0110 0000 dddd dddd */
    .thumb_func
N(op_bras):
    sxtb    r1, r0
    add     r5, r5, r1
    NEXT    10

/* The handlers, in the order mcd68k_build_table() expects. */
    .section .rodata
    .align 2
    .global N(mcd68k_handlers)
N(mcd68k_handlers):
    .word N(op_illegal), N(op_lea_absw), N(op_movew_imm_dn), N(op_movel_dn_anpi)
    .word N(op_addw_dn_dn), N(op_movew_ind_dn), N(op_lslw_imm_dn), N(op_addql_dn)
    .word N(op_dbf), N(op_bras)
