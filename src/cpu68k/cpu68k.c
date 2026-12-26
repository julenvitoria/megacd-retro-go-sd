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
#ifdef GWENESIS_MCD
#include "shared.h"          /* Word RAM, for run_handler_code() */
#endif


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
#ifdef GWENESIS_MCD
    maps[2][bank] = base ? e : 0;        /* 0: no memory to fetch from (run_handler_code) */
#else
    maps[2][bank] = e;
#endif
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

#ifdef GWENESIS_MCD
/* ---- code in a page of handlers ----
 * A 1M-mode Word-RAM bank has no host memory of its own layout (scd.h: the
 * RAM is kept once, as 2M), so the assembly, whose PC is a host pointer,
 * cannot run code there (Final Fight CD calls its loading screens from it).
 * A few whole instructions are copied to a buffer, which stands in for the
 * page while the assembly runs them: they end in a 0000 with the cycles
 * spent, so it comes back after the last one, or after a branch or a jump. */
#define HC_WORDS  16                     /* a block ends at the first instruction past these */
#define HC_MAX    (HC_WORDS + 5)         /* (with the 0000) */
#define HC_BLOCKS 16
#define HC_SUB    4                      /* the SUB-CPU's own: it can run inside a slow access of the main one */
typedef struct { uint32 pc; uint16 n, w[HC_MAX]; } hc_block_t;
/* After a jump the assembly reads the next opcode, and only then looks at the
 * cycles: from here that is up to 64 KB before or after. .bss.hcbuf is where
 * all of it is RAM (ld/megacd_core.ld). [HC_BLOCKS]: run_irq_delay()'s. */
static hc_block_t hc_blocks[HC_BLOCKS + 1 + HC_SUB] __attribute__((section(".bss.hcbuf")));
const uint16 cpu68k_nofetch[2];          /* where the assembly's PC waits for this */

/* words of an effective address' extension */
static inline __attribute__((always_inline)) unsigned ea_words(unsigned mode, unsigned reg, int is_long) {
    if (mode < 5) return 0;
    if (mode < 7) return 1;
    return reg == 1 ? 2 : reg == 4 ? (is_long ? 2 : 1) : reg < 4 ? 1 : 0;
}

/* words of a 68000 instruction */
static inline __attribute__((always_inline)) unsigned op_words(unsigned op) {
    unsigned mode = (op >> 3) & 7, reg = op & 7, size = (op >> 6) & 3;
    unsigned w = 1 + ea_words(mode, reg, 0);
    switch (op >> 12) {
    case 0x0:
        if (op & 0x100) return mode == 1 ? 2 : w;                    /* MOVEP, bit Dn */
        if ((op & 0xE00) == 0x800) return w + 1;                     /* bit # */
        if ((op & 0x3F) == 0x3C) return 2;                           /* to CCR / SR */
        return size == 3 ? 1 : w + (size == 2 ? 2 : 1);              /* ORI ... CMPI */
    case 0x1: case 0x2: case 0x3:
        return 1 + ea_words(mode, reg, (op >> 12) == 2) + ea_words((op >> 6) & 7, (op >> 9) & 7, 0);
    case 0x4:
        if ((op & 0xFFF8) == 0x4E50 || op == 0x4E72) return 2;       /* LINK, STOP */
        if ((op & 0xFFC0) == 0x4E40) return 1;
        if ((op & 0xFB80) == 0x4880 && mode) return w + 1;           /* MOVEM */
        return w;
    case 0x5: return size == 3 && mode == 1 ? 2 : w;                 /* DBcc */
    case 0x6: return op & 0xFF ? 1 : 2;
    case 0x7: case 0xA: case 0xF: return 1;
    case 0xE: return size == 3 ? w : 1;
    case 0x8: case 0xC: return 1 + ea_words(mode, reg, size == 2);   /* (DIV, MUL: word) */
    default:                                                         /* 9, B, D */
        return 1 + ea_words(mode, reg, size == 2 || (op & 0x1C0) == 0x1C0);
    }
}

/* Copies the block at pc, up to the first instruction past max words; returns
 * its words. src: the bank's words, every other one of the 2M layout, or NULL
 * to go through the handlers. */
static __attribute__((noinline,section(".xtext.hc"))) unsigned hc_copy(uint16 *d, unsigned pc, const uint16 *src, unsigned max) {
    unsigned n = 0;
    while (n < max) {
        unsigned op = src ? src[2 * n] : cpu68k_read16(pc + 2 * n), k = op_words(op);
        if (!op && n) break;                     /* (a 0000 ends the block: alone in the next) */
        d[n++] = op;
        while (--k) { d[n] = src ? src[2 * n] : cpu68k_read16(pc + 2 * n); n++; }
        if (!op) break;
    }
    d[n] = 0;
    return n;
}

static void run_handler_code(void) {
    unsigned pc = REG_PC & 0xffffff, bank = pc >> 16;
    uintptr_t (*maps)[256] = m68ki_cpu.asm_maps;
    unsigned int (*rd)(unsigned int) = m68ki_cpu.memory_map[bank].read16;
    unsigned k = (pc >> 1) ^ (pc >> 5);
    hc_block_t *h = &hc_blocks[m68k_cur == &m68k ? k % HC_BLOCKS : HC_BLOCKS + 1 + k % HC_SUB];
    const uint16 *src = NULL;
    unsigned i = 0;
    if ((rd == bank_ram_0_read16 || rd == bank_ram_1_read16) && (pc & 0xffff) < 0x10000 - 2 * HC_MAX) {
        src = (const uint16 *)WRAM_P(WRAM_1M(rd == bank_ram_1_read16, pc & 0x1fffe));
        /* copied before, and still the same words? */
        if (h->pc == pc) while (i < h->n && h->w[i] == src[2 * i]) i++;
    }
    if (!i || i != h->n) {
        h->pc = pc;
        h->n = hc_copy(h->w, pc, src, HC_WORDS);
    }
    uintptr_t e = (uintptr_t)h->w - pc;
    maps[2][bank] = e;
    m68ki_cpu.cycle_end = m68ki_cpu.cycles + 1;  /* spent by the first instruction */
    cpu68k_exec();
    if (maps[2][bank] == e) maps[2][bank] = 0;
}

/* An interrupt that the program itself has just let in (m68k_set_irq_delay())
 * comes after one more instruction, as in Genesis Plus GX (Fatal Rewind, Sesame
 * Street Counting Cafe). The assembly has left after the write to the VDP: the
 * next instruction runs here, alone, from a buffer as above. */
static __attribute__((noinline,section(".xtext.hc"))) void run_irq_delay(void) {
    unsigned pc = REG_PC & 0xffffff, bank = pc >> 16;
    uintptr_t (*maps)[256] = m68ki_cpu.asm_maps, map = maps[2][bank], e;
    uint16 *w = hc_blocks[HC_BLOCKS].w;
    hc_copy(w, pc, NULL, 1);
    maps[2][bank] = e = (uintptr_t)w - pc;
    m68ki_cpu.cycle_end = m68ki_cpu.cycles + 1;
    CPU_INT_LEVEL = 0;                       /* (not inside it, if it is a RTE or a MOVE to SR) */
    cpu68k_exec();
    if (maps[2][bank] == e) maps[2][bank] = map;
    CPU_INT_LEVEL = m68ki_cpu.irq_latency;
    m68ki_cpu.irq_latency = 0;
    m68ki_check_interrupts();
}
#endif

#ifdef GWENESIS_MCD
/* The assembly looks at the cycles after a taken branch, so an interrupt comes
 * in between two turns of a loop. One that reads a counter twice,
 *     MOVE x,Dn / CMP x,Dn / BEQ to the MOVE
 * and waits for the interrupt to change it, only ends if it comes in between the
 * MOVE and the CMP: Chuck Rock's intro stopped for good at its first drawing. If
 * the main 68000's time was over during the MOVE, back to the CMP: what came
 * after has changed nothing but the flags, which the CMP sets. */
extern unsigned int mcd_main_over;       /* master cycles past the end of its last run or line (src/cd/mcd.c) */

static __attribute__((noinline,section(".xtext.hc"))) void irq_in_wait(void) {
    unsigned pc = REG_PC, move = cpu68k_read16(pc), ea = move & 0x3F, size = move >> 12;
    if (size - 1 > 2 || (move & 0x1C0) || !((ea & 0x38) == 0x10 || (ea & 0x38) == 0x28 || (ea & 0x3E) == 0x38)) return;
    unsigned n = 2 * op_words(move);
    if (cpu68k_read16(pc + n) != (0xB000 | (move & 0xE00) | (size == 1 ? 0 : size == 3 ? 0x40 : 0x80) | ea)) return;
    for (unsigned i = 2; i < n; i += 2) if (cpu68k_read16(pc + i) != cpu68k_read16(pc + n + i)) return;
    if (cpu68k_read16(pc + 2 * n) != (0x6700 | (0xFE - 2 * n))) return;
    unsigned first = (size == 2 ? 8 : 4) + 2 * n, rest = first + (size == 2 ? 2 : 0) + 10;  /* the MOVE; the CMP and the BEQ */
    if (mcd_main_over < rest * 7 || mcd_main_over > (first + rest + 8) * 7) return;             /* (8: a line's refreshes, charged at its end) */
    /* x is in the work RAM, and is still what the MOVE read (it was a turn of this loop) */
    unsigned a = (ea & 0x38) == 0x38 ? 0 : REG_A[ea & 7];
    if (ea == 0x39) a = cpu68k_read32(pc + 2);
    else if (n > 2) a += (int16)cpu68k_read16(pc + 2);
    unsigned mask = size == 1 ? 0xFF : size == 3 ? 0xFFFF : 0xFFFFFFFF;
    if ((a & 0xFFFFFF) < 0xE00000) return;
    unsigned x = size == 1 ? cpu68k_read8(a) : size == 3 ? cpu68k_read16(a) : cpu68k_read32(a);
    if ((x ^ REG_D[(move >> 9) & 7]) & mask) return;
    REG_PC = pc + n;
    m68ki_cpu.cycles = m68ki_cpu.cycles > rest * 7 ? m68ki_cpu.cycles - rest * 7 : 0;    /* (a frame may have just begun) */
}
#endif

/* ---- run loop: the shape of m68k_run ---- */

void cpu68k_run(unsigned int cycles) {
#ifdef GWENESIS_MCD
    if (m68k_cur == &m68k && CPU_INT_LEVEL > FLAG_INT_MASK) irq_in_wait();
#endif
    if (m68ki_cpu.cycles >= cycles) {
#ifdef GWENESIS_MCD
        if (m68k_cur == &m68k) mcd_main_over = m68ki_cpu.cycles - cycles;
#endif
        return;
    }
    m68ki_check_interrupts();
    if (CPU_STOPPED) {
        m68ki_cpu.cycles = cycles;
#ifdef GWENESIS_MCD
        if (m68k_cur == &m68k) mcd_main_over = 0;
#endif
        return;
    }
    m68ki_set_address_error_trap()
#ifdef CPU68K_MULTI
    extern int m68k_run_cut;    /* src/cd/s68k_hold.c */
    while (m68ki_cpu.cycles < cycles && !m68k_run_cut) {
#else
    while (m68ki_cpu.cycles < cycles) {
#endif
        m68ki_cpu.cycle_end = cycles;
#ifdef GWENESIS_MCD
        unsigned int before = m68ki_cpu.cycles;
#endif
#ifdef GWENESIS_MCD
        if (!((uintptr_t (*)[256])m68ki_cpu.asm_maps)[2][(REG_PC >> 16) & 0xff]) run_handler_code();
        else
#endif
        cpu68k_exec();
#ifdef GWENESIS_MCD
        if (m68ki_cpu.irq_latency) run_irq_delay();
#endif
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
#ifdef GWENESIS_MCD
    if (m68k_cur == &m68k) mcd_main_over = m68ki_cpu.cycles - cycles;
#endif
#ifdef CPU68K_MULTI
    m68ki_cpu.cycle_end = 0;    /* not running (Genesis Plus GX's Mega-CD sync) */
#else
    m68ki_cpu.cycle_end = cycles;
#endif
}
