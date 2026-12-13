#pragma once
#include <stdint.h>

void bench68k_setup(uint8_t *ram64k);       /* 64 KB, 2-byte aligned */
uint32_t bench68k_run(uint32_t cycles);     /* 68000 cycles run */
uint32_t bench68k_check(void);              /* loop iterations (d0) */

extern const unsigned char *m68k_cyc;
extern void (*const *m68k_jt)(void);
extern const unsigned int m68k_jt_size, m68k_cyc_size;
