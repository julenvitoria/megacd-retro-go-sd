/* The Thumb-2 core (src/cpu68k) behind the harness. */
#include <stdio.h>
#include <string.h>
#include "cpu.h"
#include "m68k.h"
#include "cpu68k.h"
#ifdef CPU68K_MULTI
#define CPU (*m68k_cur)
#else
#define CPU m68k
#endif


const char *cpu_name = "cpu68k";

const unsigned char *ROM_DATA;
unsigned int ROM_DATA_LENGTH;
unsigned char *M68K_RAM;
int vdp_68k_irq_ack(int int_level) { (void)int_level; return 0; }

#ifdef CPU68K_MULTI
/* Two CPUs on the same code (Mega-CD): the tests alternate between them, and
 * each step checks that the CPU which did not run was left alone. */
static uintptr_t maps_b[3][256];
static m68ki_cpu_core *ctx[2];
static int which;
static unsigned other_clobbered, steps[2];
#define FOR_EACH_CPU for (int c_ = 0; c_ < 2 && (m68k_cur = ctx[c_]); c_++)
/* the API wrappers pick the CPU by name (m68kcpu.c, CPU68K_MULTI) */
#define API(f) (which ? s68k_##f : m68k_##f)
#define INIT() (c_ ? s68k_init() : m68k_init())
#else
#define FOR_EACH_CPU
#define API(f) m68k_##f
#define INIT() m68k_init()
#endif

void cpu_init(void) {
#ifdef CPU68K_MULTI
    ctx[0] = m68k_cur;
    ctx[1] = &s68k;
    m68k_cur = &s68k;
    cpu68k_set_maps(maps_b);
#endif
    FOR_EACH_CPU {
        INIT();
        for (int i = 0; i < 256; i++) {
            CPU.memory_map[i].read8 = 0;
            CPU.memory_map[i].read16 = 0;
            CPU.memory_map[i].write8 = 0;
            CPU.memory_map[i].write16 = 0;
        }
    }
}

void cpu_map(int bank, uint8_t *page) {
    FOR_EACH_CPU {
        CPU.memory_map[bank].base = page;
        cpu68k_set_page(bank, page, 1, 1);
    }
}

void cpu_load(const cpu_state_t *s) {
#ifdef CPU68K_MULTI
    which ^= 1;
    m68k_cur = ctx[which];
    /* a canary in the other CPU */
    for (int i = 0; i < 16; i++) ctx[which ^ 1]->dar[i] = 0xC0DE0000u + i;
    ctx[which ^ 1]->pc = 0xC0DEC0DE;
#endif
    API(set_reg)(M68K_REG_SR, s->r[R_SR]);
    for (int i = 0; i < 8; i++) API(set_reg)(M68K_REG_D0 + i, s->r[R_D0 + i]);
    for (int i = 0; i < 7; i++) API(set_reg)(M68K_REG_A0 + i, s->r[R_A0 + i]);
    API(set_reg)(M68K_REG_USP, s->r[R_USP]);
    API(set_reg)(M68K_REG_ISP, s->r[R_SSP]);
    API(set_reg)(M68K_REG_PC, s->r[R_PC]);
    CPU.int_level = 0;
    CPU.stopped = 0;
}

int cpu_step(void) {
    CPU.cycles = 0;
    cpu68k_run(1);
#ifdef CPU68K_MULTI
    steps[which]++;
    for (int i = 0; i < 16; i++)
        if (ctx[which ^ 1]->dar[i] != 0xC0DE0000u + i) { other_clobbered++; break; }
    if (ctx[which ^ 1]->pc != 0xC0DEC0DE) other_clobbered++;
#endif
    return (int)CPU.cycles / 7;
}

void cpu_store(cpu_state_t *s) {
    for (int i = 0; i < 8; i++) s->r[R_D0 + i] = API(get_reg)(M68K_REG_D0 + i);
    for (int i = 0; i < 7; i++) s->r[R_A0 + i] = API(get_reg)(M68K_REG_A0 + i);
    s->r[R_USP] = API(get_reg)(M68K_REG_USP);
    s->r[R_SSP] = API(get_reg)(M68K_REG_ISP);
    s->r[R_SR] = API(get_reg)(M68K_REG_SR);
    s->r[R_PC] = API(get_reg)(M68K_REG_PC);
}

void cpu_report(void) {
    printf("fallbacks to Musashi: %u\n", cpu68k_fallbacks);
#ifdef CPU68K_MULTI
    printf("two CPUs: %u + %u steps, other CPU clobbered %u times\n", steps[0], steps[1], other_clobbered);
#endif
}
