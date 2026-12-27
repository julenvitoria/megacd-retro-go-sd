/* Thumb-2 68000 core: same state (the global m68k), same memory_map, same
 * API shape as Musashi; opcodes it does not implement natively still run
 * through Musashi's handlers. */
#ifndef CPU68K_H
#define CPU68K_H

#include <stdint.h>

void cpu68k_init(void);            /* after m68k_init(); builds the jump table */
void cpu68k_map_page(int bank);           /* after a change to one entry of it */
void cpu68k_map_update(void);      /* after any change to m68k.memory_map */
/* One bank: base as in memory_map; rd/wr = plain memory for reads/writes
 * (handlers that only read or write base count as plain). */
void cpu68k_set_page(int bank, const unsigned char *base, int rd, int wr);
void cpu68k_set_maps(uintptr_t (*maps)[256]); /* a second CPU's, before m68k_init() */
void cpu68k_run(unsigned int cycles);  /* like m68k_run: master cycles */

extern unsigned int cpu68k_fallbacks;  /* opcodes that went to Musashi */

#endif
