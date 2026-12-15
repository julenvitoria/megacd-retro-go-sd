/* Compiled with -S only: tools/gen_offsets.sh turns the "@@OFF" lines into
 * cpu68k_offsets.h for the assembly. Offsets are from m68k.dar[0], which is
 * what r4 points at, so that the registers sit at small offsets. */
#include <stdio.h>
#include <stddef.h>
#include "m68k.h"

#define OFF(name, field) \
    __asm__ volatile("\n@@OFF " #name " %c0" :: "i"((int)offsetof(m68ki_cpu_core, field) - (int)offsetof(m68ki_cpu_core, dar)))

void cpu68k_offsets(void) {
    OFF(DAR, dar);
    OFF(PC, pc);
    OFF(SP, sp);
    OFF(IR, ir);
    OFF(T1, t1_flag);
    OFF(S, s_flag);
    OFF(XF, x_flag);
    OFF(NF, n_flag);
    OFF(NOTZ, not_z_flag);
    OFF(VF, v_flag);
    OFF(CF, c_flag);
    OFF(INTMASK, int_mask);
    OFF(INTLEVEL, int_level);
    OFF(STOPPED, stopped);
    OFF(CYCLES, cycles);
    OFF(CYCLE_END, cycle_end);
    OFF(PCBIAS, asm_pc_bias);
    OFF(MAPS, asm_maps);
    OFF(POLLDET, poll.detected);
    __asm__ volatile("\n@@OFF DAR_ABS %c0" :: "i"((int)offsetof(m68ki_cpu_core, dar)));
}
