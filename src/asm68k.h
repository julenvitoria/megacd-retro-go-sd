#pragma once
#include <stdint.h>

/* Matches the offsets in m68k_asm.S. */
typedef struct {
    uint32_t d[8], a[8];
    uint16_t *pc;           /* host pointer to the next word */
    uint8_t **map;          /* 256 x base of each 64 KB bank (NULL: unmapped) */
    uint32_t x, flags, stop;
} Ctx;

void asm68k_setup(Ctx *c, uint8_t *ram64k);
int asm68k_write_table(const char *path, int itcm);
uint32_t mcd68k_run(Ctx *c, int32_t cycles, void *const *jt);
uint32_t mcd68k_run_itcm(Ctx *c, int32_t cycles, void *const *jt);
