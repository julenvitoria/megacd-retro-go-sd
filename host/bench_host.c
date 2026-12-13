/* The 68000 benchmark on a PC: checks the program runs as it should. */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "bench68k.h"

int main(void) {
    static uint8_t ram[0x10000] __attribute__((aligned(4)));
    bench68k_setup(ram);
    clock_t t0 = clock();
    uint64_t total = 0;
    for (int i = 0; i < 2000; i++)
        total += bench68k_run(100000);
    double s = (double)(clock() - t0) / CLOCKS_PER_SEC;
    uint32_t d0 = bench68k_check();
    /* one loop pass: 12+4+8+8+8+10 = 50 cycles (dbra taken) */
    printf("cycles %llu, d0 %u (%.1f cycles a pass), %.1f emulated MHz\n",
           (unsigned long long)total, d0, (double)total / d0, total / s / 1e6);
    return 0;
}
