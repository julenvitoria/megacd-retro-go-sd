/*
 * C side of the Thumb-2 68000 core (cpu68k_gen.S, made by tools/gen68k.py).
 *
 * The assembly keeps the 68000 PC as a host pointer and the flags in the
 * ARM APSR; everything else lives in the Musashi state (m68k), so savestates,
 * Musashi's own handlers and the bus code keep working unchanged.
 */
#define m68ki_cpu m68k
#define MUL (7)
#include "m68kconf.h"
#include "m68kcpu.h"
#include "cpu68k.h"

extern void (*const *m68k_jt)(void);       /* m68kcpu.c */

extern const void *const cpu68k_handlers[];     /* cpu68k_gen.S */
extern const unsigned short cpu68k_rle[];       /* cpu68k_table.c */
extern const unsigned int cpu68k_rle_count;
extern void cpu68k_exec(void);                  /* cpu68k_gen.S */

/* Read, write and fetch bases per 64 KB bank; NULL = go through the
 * memory_map handlers. Entry 0 of the jump table is h_zero, which tells
 * opcode 0000 (whose handler is cpu68k_op0) from the end of the run. */
unsigned char *cpu68k_maps[3][256];
#define cpu68k_rmap cpu68k_maps[0]
#define cpu68k_wmap cpu68k_maps[1]
#define cpu68k_fmap cpu68k_maps[2]
const void **cpu68k_jt;
const void *cpu68k_op0;
unsigned int cpu68k_fallbacks;

static const void *s_jt[0x10000];

void cpu68k_map_update(void) {
    for (int i = 0; i < 256; i++) {
        const cpu_memory_map *m = &m68k.memory_map[i];
        cpu68k_fmap[i] = m->base;
        cpu68k_rmap[i] = (m->read8 || m->read16) ? 0 : m->base;
        cpu68k_wmap[i] = (m->write8 || m->write16) ? 0 : m->base;
    }
}

void cpu68k_init(void) {
    unsigned op = 0;
    for (unsigned i = 0; i < cpu68k_rle_count; i++) {
        unsigned n = cpu68k_rle[2 * i], h = cpu68k_rle[2 * i + 1];
        while (n--) s_jt[op++] = cpu68k_handlers[h];
    }
    cpu68k_op0 = s_jt[0];
    s_jt[0] = cpu68k_handlers[1];                /* handler 1 = h_zero */
    cpu68k_jt = s_jt;
    cpu68k_map_update();
}

/* ---- called from the assembly ---- */

/* An opcode the generator does not cover: Musashi runs it. */
void cpu68k_fallback(unsigned op) {
    cpu68k_fallbacks++;
    REG_IR = op;
    m68k_jt[op]();
    USE_CYCLES(CYC_INSTRUCTION[op]);
    /* STOP, or an SR change that lets an interrupt in: leave the asm loop. */
    if (CPU_STOPPED || CPU_INT_LEVEL > FLAG_INT_MASK)
        m68k.cycle_end = m68k.cycles;
}

unsigned cpu68k_read8(unsigned a) {
    const cpu_memory_map *m = &m68k.memory_map[(a >> 16) & 0xff];
    if (m->read8) return m->read8(a & 0xffffff);
    return READ_BYTE(m->base, a & 0xffff);
}

unsigned cpu68k_read16(unsigned a) {
    const cpu_memory_map *m = &m68k.memory_map[(a >> 16) & 0xff];
    if (m->read16) return m->read16(a & 0xffffff);
    return *(uint16 *)(m->base + (a & 0xffff));
}

unsigned cpu68k_read32(unsigned a) {
    unsigned hi = cpu68k_read16(a);
    return (hi << 16) | cpu68k_read16(a + 2);
}

void cpu68k_write8(unsigned a, unsigned v) {
    const cpu_memory_map *m = &m68k.memory_map[(a >> 16) & 0xff];
    if (m->write8) m->write8(a & 0xffffff, v & 0xff);
    else WRITE_BYTE(m->base, a & 0xffff, v);
}

void cpu68k_write16(unsigned a, unsigned v) {
    const cpu_memory_map *m = &m68k.memory_map[(a >> 16) & 0xff];
    if (m->write16) m->write16(a & 0xffffff, v & 0xffff);
    else *(uint16 *)(m->base + (a & 0xffff)) = v;
}

void cpu68k_write32(unsigned a, unsigned v) {
    cpu68k_write16(a, v >> 16);
    cpu68k_write16(a + 2, v & 0xffff);
}

/* ---- run loop: the shape of m68k_run ---- */

void cpu68k_run(unsigned int cycles) {
    if (m68k.cycles >= cycles) return;
    m68ki_check_interrupts();
    if (CPU_STOPPED) {
        m68k.cycles = cycles;
        return;
    }
    m68ki_set_address_error_trap()
    while (m68k.cycles < cycles) {
        m68k.cycle_end = cycles;
        cpu68k_exec();
        if (CPU_STOPPED) {
            m68k.cycles = cycles;
            break;
        }
        m68ki_check_interrupts();
    }
    m68k.cycle_end = cycles;
}
