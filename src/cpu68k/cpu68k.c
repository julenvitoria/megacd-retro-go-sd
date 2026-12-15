/*
 * C side of the Thumb-2 68000 core (cpu68k_gen.S, made by tools/gen68k.py).
 *
 * The assembly keeps the 68000 PC as a host pointer and the flags in the
 * ARM APSR; everything else lives in the Musashi state (m68ki_cpu: m68k, or with
 * CPU68K_MULTI the CPU m68k_cur points at), so savestates,
 * Musashi's own handlers and the bus code keep working unchanged.
 */
#ifdef CPU68K_MULTI
#define m68ki_cpu (*m68k_cur)
#else
#define m68ki_cpu m68k
#endif
#define MUL (7)
#include "m68kconf.h"
#include "m68kcpu.h"
#include <stdint.h>
#include "cpu68k.h"


extern const void *const cpu68k_handlers[];     /* cpu68k_gen.S */
extern const unsigned short cpu68k_rle[];       /* cpu68k_table.c */
extern const unsigned int cpu68k_rle_count;
extern void cpu68k_exec(void);                  /* cpu68k_gen.S */

/* Per 64 KB bank: read, write and fetch maps for the assembly. An entry is
 * host base - (bank << 16), so that host = entry + (address & 0xFFFFFF);
 * 0 = go through the memory_map handlers. (A host base of 0 exists:
 * Gwenesis keeps the 68000 RAM in ITCM, at address 0.)
 * Entry 0 of the jump table is h_zero, which tells opcode 0000 (whose
 * handler is cpu68k_op0) from the end of the run. */
uintptr_t cpu68k_maps[3][256];       /* the first CPU's (see cpu68k_init) */
const void **cpu68k_jt;
const void *cpu68k_op0;

#ifndef CPU68K_CONST_JT
static const void *s_jt[0x10000];
#endif

void cpu68k_set_page(int bank, const unsigned char *base, int rd, int wr) {
    uintptr_t e = (uintptr_t)base - ((uintptr_t)bank << 16);
#if defined(CPU68K_ALL_SLOW) || defined(CPU68K_SLOW_RD)   /* debugging */
    rd = 0;
#endif
#if defined(CPU68K_ALL_SLOW) || defined(CPU68K_SLOW_WR)
    wr = 0;
#endif
    uintptr_t (*maps)[256] = m68ki_cpu.asm_maps;
    maps[0][bank] = rd ? e : 0;
    maps[1][bank] = wr ? e : 0;
    maps[2][bank] = e;
}

/* Generic rule: a bank without handlers is plain memory. A host whose
 * handlers are plain memory too (Gwenesis' ROM and RAM) sets its pages with
 * cpu68k_set_page() after calling this. */
void cpu68k_map_update(void) {
    for (int i = 0; i < 256; i++) {
        const cpu_memory_map *m = &m68ki_cpu.memory_map[i];
        cpu68k_set_page(i, m->base, !m->read8 && !m->read16, !m->write8 && !m->write16);
    }
}

/* For the current CPU (m68k). The jump table is shared and built once; the
 * maps are per CPU: the first CPU gets cpu68k_maps unless it has some, a
 * second one (CPU68K_MULTI) must be given its own with cpu68k_set_maps()
 * before m68k_init(). */
void cpu68k_set_maps(uintptr_t (*maps)[256]) {
    m68ki_cpu.asm_maps = maps;
}

void cpu68k_init(void) {
#ifdef CPU68K_CONST_JT
    /* the table is read-only data (gen68k.py), in flash with the rest */
    extern const void *const cpu68k_jt_const[0x10000];
    extern const char cpu68k_op0_const[];
    if (!cpu68k_jt) {
#ifdef CPU68K_ITCM_JT
        extern const unsigned char cpu68k_level1[4096];   /* (two levels, in ITCM: gen68k.py) */
        cpu68k_jt = (const void **)cpu68k_level1;
#else
        cpu68k_jt = (const void **)cpu68k_jt_const;
#endif
        cpu68k_op0 = cpu68k_op0_const;
    }
#else
    if (!cpu68k_jt) {
        unsigned op = 0;
        for (unsigned i = 0; i < cpu68k_rle_count; i++) {
            unsigned n = cpu68k_rle[2 * i], h = cpu68k_rle[2 * i + 1];
            while (n--) s_jt[op++] = cpu68k_handlers[h];
        }
        cpu68k_op0 = s_jt[0];
        s_jt[0] = cpu68k_handlers[1];            /* handler 1 = h_zero */
        cpu68k_jt = s_jt;
    }
#endif
    if (!m68ki_cpu.asm_maps)
        m68ki_cpu.asm_maps = cpu68k_maps;
    cpu68k_map_update();
}

/* ---- called from the assembly ---- */

/* Opcodes the generator does not cover run Musashi's handler:
 * cpu68k_fallback() is at the end of m68kcpu.c (built with -DCPU68K). */

unsigned cpu68k_read8(unsigned a) {
    const cpu_memory_map *m = &m68ki_cpu.memory_map[(a >> 16) & 0xff];
    if (m->read8) return m->read8(a & 0xffffff);
    return READ_BYTE(m->base, a & 0xffff);
}

unsigned cpu68k_read16(unsigned a) {
    const cpu_memory_map *m = &m68ki_cpu.memory_map[(a >> 16) & 0xff];
    if (m->read16) return m->read16(a & 0xffffff);
    return *(uint16 *)(m->base + (a & 0xffff));
}

unsigned cpu68k_read32(unsigned a) {
    unsigned hi = cpu68k_read16(a);
    return (hi << 16) | cpu68k_read16(a + 2);
}

void cpu68k_write8(unsigned a, unsigned v) {
    const cpu_memory_map *m = &m68ki_cpu.memory_map[(a >> 16) & 0xff];
    if (m->write8) m->write8(a & 0xffffff, v & 0xff);
    else WRITE_BYTE(m->base, a & 0xffff, v);
}

void cpu68k_write16(unsigned a, unsigned v) {
    const cpu_memory_map *m = &m68ki_cpu.memory_map[(a >> 16) & 0xff];
    if (m->write16) m->write16(a & 0xffffff, v & 0xffff);
    else *(uint16 *)(m->base + (a & 0xffff)) = v;
}

void cpu68k_write32(unsigned a, unsigned v) {
    cpu68k_write16(a, v >> 16);
    cpu68k_write16(a + 2, v & 0xffff);
}

/* ---- run loop: the shape of m68k_run ---- */

void cpu68k_run(unsigned int cycles) {
    if (m68ki_cpu.cycles >= cycles) return;
    m68ki_check_interrupts();
    if (CPU_STOPPED) {
        m68ki_cpu.cycles = cycles;
        return;
    }
    m68ki_set_address_error_trap()
    while (m68ki_cpu.cycles < cycles) {
        m68ki_cpu.cycle_end = cycles;
#ifdef GWENESIS_MCD
        unsigned int before = m68ki_cpu.cycles;
#endif
        cpu68k_exec();
#ifdef MCD_HUD
        {   /* debug: the first absurd cycle count after a run */
            extern unsigned mcd_dbg_bad[4], mcd_emu_frame;
            extern unsigned int scan_line;
            if (!mcd_dbg_bad[0] && (m68ki_cpu.cycles - before) > 0x100000u) {
                mcd_dbg_bad[0] = mcd_emu_frame + 1; mcd_dbg_bad[1] = REG_PC | ((m68k_cur != &m68k) << 31);
                mcd_dbg_bad[2] = before; mcd_dbg_bad[3] = m68ki_cpu.cycles;
            }
        }
#endif
#ifdef GWENESIS_MCD
        {   /* main 68000 bus refresh delay (Genesis Plus GX: 2 CPU cycles every
               128), charged per run. refresh_cycles is the count since the last
               refresh here, not a time: a time went stale while the CPU was
               stopped, wrapped below zero at the end of a frame, and then one
               run added millions of cycles (Sonic CD stopped in its level). */
            extern int mcd_refresh_on;
            if (m68k_cur == &m68k && mcd_refresh_on && (int)(m68ki_cpu.cycles - before) > 0) {
                unsigned int acc = (m68ki_cpu.refresh_cycles < 128 * 7 ? m68ki_cpu.refresh_cycles : 0)
                                   + (m68ki_cpu.cycles - before);
                if (acc >= 128 * 7) {
                    m68ki_cpu.cycles += (acc / (128 * 7)) * (2 * 7);
                    acc %= 128 * 7;
                }
                m68ki_cpu.refresh_cycles = acc;
            }
        }
#endif
        if (CPU_STOPPED) {
            m68ki_cpu.cycles = cycles;
            break;
        }
        m68ki_check_interrupts();
    }
#ifdef CPU68K_MULTI
    m68ki_cpu.cycle_end = 0;    /* not running (Genesis Plus GX's Mega-CD sync) */
#else
    m68ki_cpu.cycle_end = cycles;
#endif
}
