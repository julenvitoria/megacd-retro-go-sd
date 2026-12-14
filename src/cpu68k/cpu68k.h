/* Thumb-2 68000 core: same state (the global m68k), same memory_map, same
 * API shape as Musashi; opcodes it does not implement natively still run
 * through Musashi's handlers. */
#ifndef CPU68K_H
#define CPU68K_H

void cpu68k_init(void);            /* after m68k_init(); builds the jump table */
void cpu68k_map_update(void);      /* after any change to m68k.memory_map */
void cpu68k_run(unsigned int cycles);  /* like m68k_run: master cycles */

extern unsigned int cpu68k_fallbacks;  /* opcodes that went to Musashi */

#endif
