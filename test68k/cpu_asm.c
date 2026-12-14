/* The Thumb-2 core (src/cpu68k) behind the harness. */
#include <stdio.h>
#include <string.h>
#include "cpu.h"
#include "m68k.h"
#include "cpu68k.h"

extern unsigned char *cpu68k_maps[3][256];

const char *cpu_name = "cpu68k";

const unsigned char *ROM_DATA;
unsigned int ROM_DATA_LENGTH;
unsigned char *M68K_RAM;
int vdp_68k_irq_ack(int int_level) { (void)int_level; return 0; }

void cpu_init(void) {
    m68k_init();
    for (int i = 0; i < 256; i++) {
        m68k.memory_map[i].read8 = 0;
        m68k.memory_map[i].read16 = 0;
        m68k.memory_map[i].write8 = 0;
        m68k.memory_map[i].write16 = 0;
    }
    cpu68k_init();
}

void cpu_map(int bank, uint8_t *page) {
    m68k.memory_map[bank].base = page;
    cpu68k_maps[0][bank] = cpu68k_maps[1][bank] = cpu68k_maps[2][bank] = page;
}

void cpu_load(const cpu_state_t *s) {
    m68k_set_reg(M68K_REG_SR, s->r[R_SR]);
    for (int i = 0; i < 8; i++) m68k_set_reg(M68K_REG_D0 + i, s->r[R_D0 + i]);
    for (int i = 0; i < 7; i++) m68k_set_reg(M68K_REG_A0 + i, s->r[R_A0 + i]);
    m68k_set_reg(M68K_REG_USP, s->r[R_USP]);
    m68k_set_reg(M68K_REG_ISP, s->r[R_SSP]);
    m68k_set_reg(M68K_REG_PC, s->r[R_PC]);
    m68k.int_level = 0;
    m68k.stopped = 0;
}

int cpu_step(void) {
    m68k.cycles = 0;
    cpu68k_run(1);
    return (int)m68k.cycles / 7;
}

void cpu_store(cpu_state_t *s) {
    for (int i = 0; i < 8; i++) s->r[R_D0 + i] = m68k_get_reg(M68K_REG_D0 + i);
    for (int i = 0; i < 7; i++) s->r[R_A0 + i] = m68k_get_reg(M68K_REG_A0 + i);
    s->r[R_USP] = m68k_get_reg(M68K_REG_USP);
    s->r[R_SSP] = m68k_get_reg(M68K_REG_ISP);
    s->r[R_SR] = m68k_get_reg(M68K_REG_SR);
    s->r[R_PC] = m68k_get_reg(M68K_REG_PC);
}

void cpu_report(void) { printf("fallbacks to Musashi: %u\n", cpu68k_fallbacks); }
