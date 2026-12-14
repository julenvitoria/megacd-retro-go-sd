/*
 * Mega-CD probe: a 68000 (Musashi, as in Gwenesis) running a small loop
 * from RAM, to measure how many emulated 68000 MHz the console gives.
 *
 * The program is the kind of code a game runs most: moves to memory,
 * register arithmetic, shifts and a counted loop.
 *
 *   0x100  lea    $1000.w,a0        41F8 1000
 *   0x104  move.w #$3FF,d4          383C 03FF
 *   0x108  move.l d0,(a0)+          20C0
 *          add.w  d1,d2             D441
 *          move.w (a1),d3           3611
 *          lsl.w  #1,d3             E34B
 *          addq.l #1,d0             5280
 *   0x112  dbra   d4,$108           51CC FFF4
 *   0x116  bra.s  $100              60E8
 */
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "m68k.h"
#include "bench68k.h"

/* What Musashi's TARGET_GNW build expects from Gwenesis. */
const unsigned char *ROM_DATA;
unsigned int ROM_DATA_LENGTH;
unsigned char *M68K_RAM;
int vdp_68k_irq_ack(int int_level) { (void)int_level; return 0; }

static uint8_t *s_ram;

/* TARGET_GNW: memory holds 16-bit words in the CPU's byte order. */
static void put16(uint32_t a, uint16_t w) { *(uint16_t *)(s_ram + a) = w; }
static void put32(uint32_t a, uint32_t l) { put16(a, l >> 16); put16(a + 2, l & 0xffff); }

void bench68k_setup(uint8_t *ram64k) {
    static const uint16_t prog[] = {
        0x41F8, 0x1000, 0x383C, 0x03FF,
        0x20C0, 0xD441, 0x3611, 0xE34B, 0x5280,
        0x51CC, 0xFFF4, 0x60E8,
    };
    s_ram = ram64k;
    memset(s_ram, 0, 0x10000);
    put32(0, 0x0000F000);      /* SSP */
    put32(4, 0x00000100);      /* PC */
    for (unsigned i = 0; i < sizeof(prog) / 2; i++)
        put16(0x100 + 2 * i, prog[i]);
    ROM_DATA = s_ram;
    ROM_DATA_LENGTH = 0x10000;
    M68K_RAM = s_ram;
    m68k_init();
    for (int i = 0; i < 256; i++) {
        m68k.memory_map[i].base = s_ram;
        m68k.memory_map[i].read8 = 0;
        m68k.memory_map[i].read16 = 0;
        m68k.memory_map[i].write8 = 0;
        m68k.memory_map[i].write16 = 0;
    }
    m68k_pulse_reset();
    for (int r = 0; r < 8; r++) m68k_set_reg(M68K_REG_D0 + r, 0);   /* a reset keeps them */
    for (int r = 0; r < 7; r++) m68k_set_reg(M68K_REG_A0 + r, 0);
}

/* Runs `cycles` 68000 cycles; returns how many ran. */
uint32_t bench68k_run(uint32_t cycles) {
    m68k.cycles = 0;
    m68k_run(cycles * 7);           /* Musashi counts master cycles (x7) */
    return (uint32_t)m68k.cycles / 7;
}

uint32_t bench68k_check(void) {    /* d0: loop iterations done */
    return m68k_get_reg(M68K_REG_D0);
}

/* Musashi's D0..D7 (0..7) and A0..A7 (8..15), to check the assembly one. */
uint32_t bench68k_reg(int r) {
    return m68k_get_reg(r < 8 ? M68K_REG_D0 + r : M68K_REG_A0 + (r - 8));
}
