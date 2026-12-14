/*
 * 68000 test harness: runs SingleStepTests/680x0 (converted by sst2bin.py)
 * against a core behind cpu.h. Same source on the PC and, bare-metal,
 * on QEMU's mps2-an500 (Cortex-M7) through semihosting.
 *
 *   harness [-a] [-c] [-v N] file.bin ...
 *     -a    also run the address-error tests (skipped by default)
 *     -c    count cycle mismatches as failures
 *     -v N  print the first N failures of each file (default 3)
 *     -f L  read the file names from list L, one per line (QEMU's command
 *           line is short)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "cpu.h"

#define POOL_PAGES 16
#define PAGE 0x10000
#define MAX_RAM 512

typedef struct {
    cpu_state_t st;
    uint16_t pref[2];
    uint16_t nram;
    uint32_t ram[MAX_RAM];
} tstate_t;

static uint8_t *pool[POOL_PAGES];
static int pool_bank[POOL_PAGES];
static uint8_t *junk;

static const char *regname[R_COUNT] = {
    "d0","d1","d2","d3","d4","d5","d6","d7",
    "a0","a1","a2","a3","a4","a5","a6","usp","ssp","sr","pc" };

void harness_fault(int ipsr) {
    printf("FAULT ipsr=%d\n", ipsr);
    exit(2);
}

static int rd(FILE *f, void *p, size_t n) { return fread(p, 1, n, f) == n; }

static int read_state(FILE *f, tstate_t *t) {
    uint16_t h[4];
    if (!rd(f, t->st.r, 4 * R_COUNT) || !rd(f, h, 8)) return 0;
    t->pref[0] = h[0]; t->pref[1] = h[1]; t->nram = h[2];
    if (t->nram > MAX_RAM) { printf("too much ram (%u)\n", t->nram); exit(3); }
    return rd(f, t->ram, 4u * t->nram);
}

/* Page of a 68000 address, mapping a pool page on first use. */
static uint8_t *page_of(uint32_t a) {
    int bank = (a >> 16) & 0xFF;
    for (int i = 0; i < POOL_PAGES; i++)
        if (pool_bank[i] == bank) return pool[i];
    for (int i = 0; i < POOL_PAGES; i++)
        if (pool_bank[i] < 0) {
            pool_bank[i] = bank;
            cpu_map(bank, pool[i]);
            return pool[i];
        }
    printf("pool exhausted\n");
    exit(3);
}

static void poke(uint32_t a, uint8_t v) { page_of(a)[(a & 0xFFFF) ^ 1] = v; }
static uint8_t peek(uint32_t a) { return page_of(a)[(a & 0xFFFF) ^ 1]; }

static int listed(const tstate_t *t, uint32_t a) {
    for (int i = 0; i < t->nram; i++)
        if ((t->ram[i] >> 8) == a) return 1;
    return 0;
}

static void release_pages(void) {
    for (int i = 0; i < POOL_PAGES; i++)
        if (pool_bank[i] >= 0) {
            cpu_map(pool_bank[i], junk);
            pool_bank[i] = -1;
        }
}

int main(int argc, char **argv) {
    int all = 0, strict_cyc = 0, verbose = 3;
    static tstate_t ini, fin;
    long g_run = 0, g_fail = 0, g_skip = 0, g_cyc = 0;

    cpu_init();
    junk = calloc(1, PAGE);
    for (int i = 0; i < POOL_PAGES; i++) { pool[i] = calloc(1, PAGE); pool_bank[i] = -1; }
    if (!junk || !pool[POOL_PAGES - 1]) { printf("no memory\n"); return 3; }
    for (int b = 0; b < 256; b++) cpu_map(b, junk);

    static char names[256][48];
    static char *args[300];
    int nargs = 0;
    for (int ai = 1; ai < argc && nargs < 290; ai++) {
        if (!strcmp(argv[ai], "-f") && ai + 1 < argc) {
            FILE *l = fopen(argv[++ai], "r");
            int k = 0;
            while (l && k < 256 && fgets(names[k], sizeof names[k], l)) {
                names[k][strcspn(names[k], "\r\n")] = 0;
                if (names[k][0]) args[nargs++] = names[k++];
            }
            if (l) fclose(l);
            continue;
        }
        args[nargs++] = argv[ai];
    }
    argc = nargs + 1;
    argv = args - 1;

    for (int ai = 1; ai < argc; ai++) {
        if (!strcmp(argv[ai], "-a")) { all = 1; continue; }
        if (!strcmp(argv[ai], "-c")) { strict_cyc = 1; continue; }
        if (!strcmp(argv[ai], "-v") && ai + 1 < argc) { verbose = atoi(argv[++ai]); continue; }
        FILE *f = fopen(argv[ai], "rb");
        char magic[4]; uint32_t count;
        if (!f || !rd(f, magic, 4) || memcmp(magic, "S68K", 4) || !rd(f, &count, 4)) {
            printf("%s: cannot read\n", argv[ai]);
            return 3;
        }
        long run = 0, fail = 0, skip = 0, cyc = 0;
        for (uint32_t n = 0; n < count; n++) {
            uint16_t hdr[2];
            if (!rd(f, hdr, 4) || !read_state(f, &ini) || !read_state(f, &fin)) {
                printf("%s: truncated at %u\n", argv[ai], n);
                return 3;
            }
            if ((hdr[0] & 1) && !all) { skip++; continue; }

            uint32_t pc = ini.st.r[R_PC];
            poke(pc, ini.pref[0] >> 8);     poke(pc + 1, ini.pref[0]);
            poke(pc + 2, ini.pref[1] >> 8); poke(pc + 3, ini.pref[1]);
            for (int i = 0; i < ini.nram; i++) poke(ini.ram[i] >> 8, ini.ram[i]);
            for (int i = 0; i < fin.nram; i++) page_of(fin.ram[i] >> 8);

            cpu_load(&ini.st);
            int c = cpu_step();
            cpu_state_t out;
            cpu_store(&out);

            int bad = 0;
            char why[512]; int wl = 0;
            why[0] = 0;
            for (int r = 0; r < R_COUNT; r++)
                if (out.r[r] != fin.st.r[r]) {
                    bad = 1;
                    if (wl < 400) wl += snprintf(why + wl, sizeof why - wl, " %s=%08X(%08X)",
                                                 regname[r], (unsigned)out.r[r], (unsigned)fin.st.r[r]);
                }
            for (int i = 0; i < fin.nram; i++) {
                uint32_t a = fin.ram[i] >> 8;
                uint8_t v = peek(a);
                if (v != (uint8_t)fin.ram[i]) {
                    bad = 1;
                    if (wl < 400) wl += snprintf(why + wl, sizeof why - wl, " [%06X]=%02X(%02X)",
                                                 (unsigned)a, v, fin.ram[i] & 0xFF);
                }
            }
            /* Stray writes next to the bytes the test lists. */
            for (int i = 0; i < fin.nram; i++) {
                uint32_t a0 = fin.ram[i] >> 8;
                for (uint32_t a = (a0 - 8) & 0xFFFFFF; a != ((a0 + 9) & 0xFFFFFF); a = (a + 1) & 0xFFFFFF) {
                    if (listed(&fin, a) || listed(&ini, a)) continue;
                    if (a >= pc && a < pc + 4) continue;
                    if (peek(a)) {
                        bad = 1;
                        if (wl < 400) wl += snprintf(why + wl, sizeof why - wl, " stray[%06X]=%02X",
                                                     (unsigned)a, peek(a));
                        poke(a, 0);
                    }
                }
            }
            if (c != hdr[1]) {
                cyc++;
                if (strict_cyc) {
                    bad = 1;
                    if (wl < 400) wl += snprintf(why + wl, sizeof why - wl, " cycles=%d(%d)", c, hdr[1]);
                }
            }
            run++;
            if (bad) {
                fail++;
                if (fail <= verbose)
                    printf("  #%u op %04X%s\n", n, ini.pref[0], why);
            }
            /* Clean up for the next test. */
            for (int i = 0; i < ini.nram; i++) poke(ini.ram[i] >> 8, 0);
            for (int i = 0; i < fin.nram; i++) poke(fin.ram[i] >> 8, 0);
            for (int k = 0; k < 4; k++) poke(pc + k, 0);
            release_pages();
        }
        fclose(f);
        const char *base = strrchr(argv[ai], '/');
        printf("%-14s %5ld run %5ld fail %5ld skip %5ld cyc-diff\n",
               base ? base + 1 : argv[ai], run, fail, skip, cyc);
        g_run += run; g_fail += fail; g_skip += skip; g_cyc += cyc;
    }
    cpu_report();
    printf("TOTAL [%s] %ld run, %ld fail (%.2f%%), %ld skipped, %ld cycle diffs\n",
           cpu_name, g_run, g_fail, g_run ? 100.0 * g_fail / g_run : 0.0, g_skip, g_cyc);
    return g_fail ? 1 : 0;
}
