/* A core's profiler (optional): -DCPU68K_PROF_H='"its_header.h"' defining
 * PROF_ENTER(PROF_MAIN / PROF_SUB) and PROF_LEAVE() around each CPU's run. */
#ifdef CPU68K_PROF_H
#include CPU68K_PROF_H
#else
#define PROF_ENTER(x)
#define PROF_LEAVE()
#endif
/* ======================================================================== */
/*                            MAIN 68K CORE                                 */
/* ======================================================================== */

extern int vdp_68k_irq_ack(int int_level);

#ifdef GWENESIS_MCD
extern int mcd_refresh_on;
#endif
#ifdef CPU68K_MULTI
#define m68ki_cpu (*m68k_cur)
#else
#define m68ki_cpu m68k
#endif
#define MUL (7)

#ifdef CPU68K_MULTI
/* Two CPUs (Mega-CD): the code below works on m68ki_cpu, the CPU m68k_cur
 * points at, under cur_* names; the m68k_* and s68k_* API at the end of the
 * file runs them on the main or the sub CPU, whichever is running now. */
#define m68k_get_reg cur_m68k_get_reg
#define m68k_set_reg cur_m68k_set_reg
#define m68k_set_int_ack_callback cur_m68k_set_int_ack_callback
#define m68k_set_reset_instr_callback cur_m68k_set_reset_instr_callback
#define m68k_set_tas_instr_callback cur_m68k_set_tas_instr_callback
#define m68k_set_fc_callback cur_m68k_set_fc_callback
#define m68k_update_irq cur_m68k_update_irq
#define m68k_set_irq cur_m68k_set_irq
#define m68k_set_irq_delay cur_m68k_set_irq_delay
#define m68k_run cur_m68k_run
#define m68k_cycles cur_m68k_cycles
#define m68k_cycles_run cur_m68k_cycles_run
#define m68k_cycles_master cur_m68k_cycles_master
#define m68k_init cur_m68k_init
#define m68k_pulse_reset cur_m68k_pulse_reset
#define m68k_pulse_halt cur_m68k_pulse_halt
#define m68k_clear_halt cur_m68k_clear_halt
#define gwenesis_m68k_save_state cur_gwenesis_m68k_save_state
#define gwenesis_m68k_load_state cur_gwenesis_m68k_load_state
#endif

/* ======================================================================== */
/* ================================ INCLUDES ============================== */
/* ======================================================================== */

#if !defined(BUILD_TABLES) && !defined(CPU68K)   /* CPU68K: no 64K tables */
  #ifndef TABLES_FULL
#include "m68ki_cycles.h"
  #else
    #include "m68ki_cycles_full.h"
  #endif
#endif

#include "m68kconf.h"
#include "m68kcpu.h"
#include "m68kops.h"
//#include "gwenesis_savestate.h"

/* Mega-CD probe: the two big tables through pointers, so the probe can move
 * them to the external flash and measure the cost. */
#ifndef CPU68K
const unsigned char *m68k_cyc = m68ki_cycles;
void (*const *m68k_jt)(void) = m68ki_instruction_jump_table;
const unsigned int m68k_jt_size = sizeof(m68ki_instruction_jump_table);
const unsigned int m68k_cyc_size = sizeof(m68ki_cycles);
#endif

/* ======================================================================== */
/* ================================= DATA ================================= */
/* ======================================================================== */

#ifdef BUILD_TABLES
static unsigned char m68ki_cycles[0x10000];
#endif

#define irq_latency (m68ki_cpu.irq_latency)

m68ki_cpu_core m68k;
#ifdef CPU68K_MULTI
m68ki_cpu_core *m68k_cur = &m68k;
#endif


/* ======================================================================== */
/* =============================== CALLBACKS ============================== */
/* ======================================================================== */

/* Default callbacks used if the callback hasn't been set yet, or if the
 * callback is set to NULL
 */

#if M68K_EMULATE_INT_ACK == OPT_ON
/* Interrupt acknowledge */
static int default_int_ack_callback(int int_level)
{
  CPU_INT_LEVEL = 0;
  return M68K_INT_ACK_AUTOVECTOR;
}
#endif

#if M68K_EMULATE_RESET == OPT_ON
/* Called when a reset instruction is executed */
static void default_reset_instr_callback(void)
{
}
#endif

#if M68K_TAS_HAS_CALLBACK == OPT_ON
/* Called when a tas instruction is executed */
static int default_tas_instr_callback(void)
{
  return 1; // allow writeback
}
#endif

#if M68K_EMULATE_FC == OPT_ON
/* Called every time there's bus activity (read/write to/from memory */
static void default_set_fc_callback(unsigned int new_fc)
{
}
#endif


/* ======================================================================== */
/* ================================= API ================================== */
/* ======================================================================== */

/* Access the internals of the CPU */
unsigned int m68k_get_reg(m68k_register_t regnum)
{
  switch(regnum)
  {
    case M68K_REG_D0:  return m68ki_cpu.dar[0];
    case M68K_REG_D1:  return m68ki_cpu.dar[1];
    case M68K_REG_D2:  return m68ki_cpu.dar[2];
    case M68K_REG_D3:  return m68ki_cpu.dar[3];
    case M68K_REG_D4:  return m68ki_cpu.dar[4];
    case M68K_REG_D5:  return m68ki_cpu.dar[5];
    case M68K_REG_D6:  return m68ki_cpu.dar[6];
    case M68K_REG_D7:  return m68ki_cpu.dar[7];
    case M68K_REG_A0:  return m68ki_cpu.dar[8];
    case M68K_REG_A1:  return m68ki_cpu.dar[9];
    case M68K_REG_A2:  return m68ki_cpu.dar[10];
    case M68K_REG_A3:  return m68ki_cpu.dar[11];
    case M68K_REG_A4:  return m68ki_cpu.dar[12];
    case M68K_REG_A5:  return m68ki_cpu.dar[13];
    case M68K_REG_A6:  return m68ki_cpu.dar[14];
    case M68K_REG_A7:  return m68ki_cpu.dar[15];
    case M68K_REG_PC:  return MASK_OUT_ABOVE_32(m68ki_cpu.pc);
    case M68K_REG_SR:  return  m68ki_cpu.t1_flag        |
                  (m68ki_cpu.s_flag << 11)              |
                   m68ki_cpu.int_mask                   |
                  ((m68ki_cpu.x_flag & XFLAG_SET) >> 4) |
                  ((m68ki_cpu.n_flag & NFLAG_SET) >> 4) |
                  ((!m68ki_cpu.not_z_flag) << 2)        |
                  ((m68ki_cpu.v_flag & VFLAG_SET) >> 6) |
                  ((m68ki_cpu.c_flag & CFLAG_SET) >> 8);
    case M68K_REG_SP:  return m68ki_cpu.dar[15];
    case M68K_REG_USP:  return m68ki_cpu.s_flag ? m68ki_cpu.sp[0] : m68ki_cpu.dar[15];
    case M68K_REG_ISP:  return m68ki_cpu.s_flag ? m68ki_cpu.dar[15] : m68ki_cpu.sp[4];
#if M68K_EMULATE_PREFETCH
    case M68K_REG_PREF_ADDR:  return m68ki_cpu.pref_addr;
    case M68K_REG_PREF_DATA:  return m68ki_cpu.pref_data;
#endif
    case M68K_REG_IR:  return m68ki_cpu.ir;
    default:      return 0;
  }
}

void m68k_set_reg(m68k_register_t regnum, unsigned int value)
{
  switch(regnum)
  {
    case M68K_REG_D0:  REG_D[0] = MASK_OUT_ABOVE_32(value); return;
    case M68K_REG_D1:  REG_D[1] = MASK_OUT_ABOVE_32(value); return;
    case M68K_REG_D2:  REG_D[2] = MASK_OUT_ABOVE_32(value); return;
    case M68K_REG_D3:  REG_D[3] = MASK_OUT_ABOVE_32(value); return;
    case M68K_REG_D4:  REG_D[4] = MASK_OUT_ABOVE_32(value); return;
    case M68K_REG_D5:  REG_D[5] = MASK_OUT_ABOVE_32(value); return;
    case M68K_REG_D6:  REG_D[6] = MASK_OUT_ABOVE_32(value); return;
    case M68K_REG_D7:  REG_D[7] = MASK_OUT_ABOVE_32(value); return;
    case M68K_REG_A0:  REG_A[0] = MASK_OUT_ABOVE_32(value); return;
    case M68K_REG_A1:  REG_A[1] = MASK_OUT_ABOVE_32(value); return;
    case M68K_REG_A2:  REG_A[2] = MASK_OUT_ABOVE_32(value); return;
    case M68K_REG_A3:  REG_A[3] = MASK_OUT_ABOVE_32(value); return;
    case M68K_REG_A4:  REG_A[4] = MASK_OUT_ABOVE_32(value); return;
    case M68K_REG_A5:  REG_A[5] = MASK_OUT_ABOVE_32(value); return;
    case M68K_REG_A6:  REG_A[6] = MASK_OUT_ABOVE_32(value); return;
    case M68K_REG_A7:  REG_A[7] = MASK_OUT_ABOVE_32(value); return;
    case M68K_REG_PC:  m68ki_jump(MASK_OUT_ABOVE_32(value)); return;
    case M68K_REG_SR:  m68ki_set_sr(value); return;
    case M68K_REG_SP:  REG_SP = MASK_OUT_ABOVE_32(value); return;
    case M68K_REG_USP:  if(FLAG_S)
                REG_USP = MASK_OUT_ABOVE_32(value);
              else
                REG_SP = MASK_OUT_ABOVE_32(value);
              return;
    case M68K_REG_ISP:  if(FLAG_S)
                REG_SP = MASK_OUT_ABOVE_32(value);
              else
                REG_ISP = MASK_OUT_ABOVE_32(value);
              return;
    case M68K_REG_IR:  REG_IR = MASK_OUT_ABOVE_16(value); return;
#if M68K_EMULATE_PREFETCH
    case M68K_REG_PREF_ADDR:  CPU_PREF_ADDR = MASK_OUT_ABOVE_32(value); return;
#endif
    default:      return;
  }
}

/* Set the callbacks */
#if M68K_EMULATE_INT_ACK == OPT_ON
void m68k_set_int_ack_callback(int  (*callback)(int int_level))
{
  CALLBACK_INT_ACK = callback ? callback : default_int_ack_callback;
}
#endif

#if M68K_EMULATE_RESET == OPT_ON
void m68k_set_reset_instr_callback(void  (*callback)(void))
{
  CALLBACK_RESET_INSTR = callback ? callback : default_reset_instr_callback;
}
#endif

#if M68K_TAS_HAS_CALLBACK == OPT_ON
void m68k_set_tas_instr_callback(int  (*callback)(void))
{
  CALLBACK_TAS_INSTR = callback ? callback : default_tas_instr_callback;
}
#endif

#if M68K_EMULATE_FC == OPT_ON
void m68k_set_fc_callback(void  (*callback)(unsigned int new_fc))
{
  CALLBACK_SET_FC = callback ? callback : default_set_fc_callback;
}
#endif

#ifdef LOGERROR

extern void error(char *format, ...);
extern uint16 v_counter;
#endif

/* ASG: rewrote so that the int_level is a mask of the IPL0/IPL1/IPL2 bits */
/* KS: Modified so that IPL* bits match with mask positions in the SR
 *     and cleaned out remenants of the interrupt controller.
 */
void m68k_update_irq(unsigned int mask)
{
  /* Update IRQ level */
  CPU_INT_LEVEL |= (mask << 8);
  
#ifdef LOGERROR
  error("[%d(%d)][%d(%d)] m68k IRQ Level = %d(0x%02x) (%x)\n", v_counter, m68ki_cpu.cycles/3420, m68ki_cpu.cycles, m68ki_cpu.cycles%3420,CPU_INT_LEVEL>>8,FLAG_INT_MASK,m68k_get_reg(M68K_REG_PC));
#endif
}

void m68k_set_irq(unsigned int int_level)
{
  /* Set IRQ level */
  CPU_INT_LEVEL = int_level << 8;
  
#ifdef LOGERROR
  error("[%d(%d)][%d(%d)] m68k IRQ Level = %d(0x%02x) (%x)\n", v_counter, m68ki_cpu.cycles/3420, m68ki_cpu.cycles, m68ki_cpu.cycles%3420,CPU_INT_LEVEL>>8,FLAG_INT_MASK,m68k_get_reg(M68K_REG_PC));
#endif
}

#ifndef CPU68K
/* IRQ latency (Fatal Rewind, Sesame's Street Counting Cafe)*/
void m68k_set_irq_delay(unsigned int int_level)
{
  /* Prevent reentrance */
  if (!irq_latency)
  {
    /* This is always triggered from MOVE instructions (VDP CTRL port write) */
    /* We just make sure this is not a MOVE.L instruction as we could be in */
    /* the middle of its execution (first memory write).                   */
    if ((REG_IR & 0xF000) != 0x2000)
    {
      /* Finish executing current instruction */
      USE_CYCLES(CYC_INSTRUCTION[REG_IR]);

      /* One instruction delay before interrupt */
      irq_latency = 1;
      m68ki_trace_t1() /* auto-disable (see m68kcpu.h) */
      m68ki_use_data_space() /* auto-disable (see m68kcpu.h) */
      REG_IR = m68ki_read_imm_16();
      m68k_jt[REG_IR]();
      m68ki_exception_if_trace() /* auto-disable (see m68kcpu.h) */
      irq_latency = 0;
    }

    /* Set IRQ level */
    CPU_INT_LEVEL = int_level << 8;
  }
  
#ifdef LOGERROR
  error("[%d(%d)][%d(%d)] m68k IRQ Level = %d(0x%02x) (%x)\n", v_counter, m68ki_cpu.cycles/3420, m68ki_cpu.cycles, m68ki_cpu.cycles%3420,CPU_INT_LEVEL>>8,FLAG_INT_MASK,m68k_get_reg(M68K_REG_PC));
#endif

  /* Check interrupt mask to process IRQ  */
  m68ki_check_interrupts(); /* Level triggered (IRQ) */
}
#else
/* The Thumb-2 core cannot run an instruction from inside another one: it leaves
 * after the one that writes to the VDP, and cpu68k_run() does the rest. If it is
 * masked, or the CPU is not running, the level is enough. */
void m68k_set_irq_delay(unsigned int int_level)
{
  if (int_level << 8 <= FLAG_INT_MASK || !m68ki_cpu.cycle_end)
  {
    CPU_INT_LEVEL = int_level << 8;
    return;
  }
  irq_latency = int_level << 8;
  m68ki_cpu.cycle_end = m68ki_cpu.cycles;
}
#endif /* !CPU68K */

#ifdef CPU68K
/* The Thumb-2 core (src/cpu68k) runs the CPU; Musashi keeps the state and
 * the handlers of the opcodes the core does not implement natively. */
extern void cpu68k_run(unsigned int cycles);
extern void cpu68k_init(void);
void m68k_run(unsigned int cycles)
{
  cpu68k_run(cycles);
}
#else
void m68k_run(unsigned int cycles) 
{
    //  printf("m68K_run current_cycles=%d add=%d STOP=%x\n",m68ki_cpu.cycles,cycles,CPU_STOPPED);

  /* Make sure CPU is not already ahead */
  if (m68ki_cpu.cycles >= cycles)
  {
    return;
  }

  /* Check interrupt mask to process IRQ if needed */
  m68ki_check_interrupts();

  /* Make sure we're not stopped */
  if (CPU_STOPPED)
  {
    m68ki_cpu.cycles = cycles;
    return;
  }

  /* Save end cycles count for when CPU is stopped */
  m68ki_cpu.cycle_end = cycles;

  /* Return point for when we have an address error (TODO: use goto) */
  m68ki_set_address_error_trap() /* auto-disable (see m68kcpu.h) */

#ifdef LOGERROR
  error("[%d][%d] m68k run to %d cycles (%x), irq mask = %x (%x)\n", v_counter, m68ki_cpu.cycles, cycles, m68ki_cpu.pc,FLAG_INT_MASK, CPU_INT_LEVEL);
#endif

#ifdef CPU68K_MULTI
  extern int m68k_run_cut;                /* src/cd/s68k_hold.c */
  while (m68ki_cpu.cycles < cycles && !m68k_run_cut)
#else
  while (m68ki_cpu.cycles < cycles)
#endif
  {
    /* Set tracing accodring to T1. */
    m68ki_trace_t1() /* auto-disable (see m68kcpu.h) */

    /* Set the address space for reads */
    m68ki_use_data_space() /* auto-disable (see m68kcpu.h) */

#ifdef HOOK_CPU
    /* Trigger execution hook */
    if (cpu_hook)
      cpu_hook(HOOK_M68K_E, 0, REG_PC, 0);
#endif

    /* Decode next instruction */
#ifdef MCD_PCTRACE
    { extern unsigned mcd_pctrace[2][256], mcd_pctrace_n[2]; int c_ = m68k_cur != &m68k;
      mcd_pctrace[c_][mcd_pctrace_n[c_]++ & 255] = REG_PC; }
#endif
    REG_IR = m68ki_read_imm_16();
#ifdef MCD_OPHIST   /* (host: what the games run, for tools/hot68k.py) */
    { extern unsigned mcd_ophist[0x10000]; mcd_ophist[REG_IR]++; }
#endif

#ifdef GWENESIS_MCD
    /* 68K bus access refresh delay (Mega Drive / Genesis specific, main CPU only) */
    if (m68k_cur == &m68k && (int)(m68ki_cpu.cycles - m68ki_cpu.refresh_cycles) >= 0 && mcd_refresh_on)
    {
      m68ki_cpu.refresh_cycles = m68ki_cpu.cycles + (128*7);
      m68ki_cpu.cycles += (2*7);
    }
#endif
//    printf("PC=%x IR=%x CYCLES=%d \n",m68ki_cpu.pc,REG_IR,CYC_INSTRUCTION[REG_IR]);

    /* Execute instruction */
    m68k_jt[REG_IR]();
    USE_CYCLES(CYC_INSTRUCTION[REG_IR]);

    /* Trace m68k_exception, if necessary */
    m68ki_exception_if_trace(); /* auto-disable (see m68kcpu.h) */
  }
#ifdef CPU68K_MULTI
  /* end of this CPU's run (Genesis Plus GX's Mega-CD sync tests it) */
  m68ki_cpu.cycle_end = 0;
#endif
}

#endif /* !CPU68K */

#ifndef CPU68K
#endif

int m68k_cycles_run(void)
{
	return m68ki_cpu.cycle_end - m68ki_cpu.cycles;
}

int m68k_cycles_master(void)
{
	return m68ki_cpu.cycles;
}

void m68k_init(void)
{
#ifdef BUILD_TABLES
  static uint emulation_initialized = 0;

  /* The first call to this function initializes the opcode handler jump table */
  if(!emulation_initialized)
  {
    m68ki_build_opcode_table();
    emulation_initialized = 1;
  }
#endif

#ifdef M68K_OVERCLOCK_SHIFT
  m68ki_cpu.cycle_ratio = 1 << M68K_OVERCLOCK_SHIFT;
#endif

#if M68K_EMULATE_INT_ACK == OPT_ON
  m68k_set_int_ack_callback(NULL);
#endif
#if M68K_EMULATE_RESET == OPT_ON
  m68k_set_reset_instr_callback(NULL);
#endif
#if M68K_TAS_HAS_CALLBACK == OPT_ON
  m68k_set_tas_instr_callback(NULL);
#endif
#if M68K_EMULATE_FC == OPT_ON
  m68k_set_fc_callback(NULL);
#endif

#ifdef CPU68K
  cpu68k_init();
#endif
}

/* Pulse the RESET line on the CPU */
void m68k_pulse_reset(void)
{
  /* Clear all stop levels */
  CPU_STOPPED = 0;
#if M68K_EMULATE_ADDRESS_ERROR
  CPU_RUN_MODE = RUN_MODE_BERR_AERR_RESET;
#endif

  /* Turn off tracing */
  FLAG_T1 = 0;
  m68ki_clear_trace()

  /* Interrupt mask to level 7 */
  FLAG_INT_MASK = 0x0700;
  CPU_INT_LEVEL = 0;
  irq_latency = 0;

  /* Go to supervisor mode */
  m68ki_set_s_flag(SFLAG_SET);

  /* Invalidate the prefetch queue */
#if M68K_EMULATE_PREFETCH
  /* Set to arbitrary number since our first fetch is from 0 */
  CPU_PREF_ADDR = 0x1000;
#endif /* M68K_EMULATE_PREFETCH */

  /* Read the initial stack pointer and program counter */
  m68ki_jump(0);
  REG_SP = m68ki_read_imm_32();
  REG_PC = m68ki_read_imm_32();
  m68ki_jump(REG_PC);

#if M68K_EMULATE_ADDRESS_ERROR
  CPU_RUN_MODE = RUN_MODE_NORMAL;
#endif

  USE_CYCLES(CYC_EXCEPTION[EXCEPTION_RESET]);
}

void m68k_pulse_halt(void)
{
  /* Pulse the HALT line on the CPU */
  CPU_STOPPED |= STOP_LEVEL_HALT;
}

void m68k_clear_halt(void)
{
  /* Clear the HALT line on the CPU */
  CPU_STOPPED &= ~STOP_LEVEL_HALT;
}

void gwenesis_m68k_save_state(FILE *file) {
  fwrite((unsigned char *)REG_D, sizeof(REG_D), 1, file);
  {
    unsigned int sr = m68ki_get_sr();
    fwrite((unsigned char *)&sr, 4, 1, file);
  }

  fwrite((unsigned char *)&REG_PC, 4, 1, file);
  fwrite((unsigned char *)&REG_SP, 4, 1, file);
  fwrite((unsigned char *)&REG_USP, 4, 1, file);
  fwrite((unsigned char *)&REG_ISP, 4, 1, file);
  fwrite((unsigned char *)&REG_IR, 4, 1, file);

  fwrite((unsigned char *)&m68ki_cpu.cycle_end, 4, 1, file);
  fwrite((unsigned char *)&m68ki_cpu.cycles, 4, 1, file);
  fwrite((unsigned char *)&m68ki_cpu.int_level, 4, 1, file);
  fwrite((unsigned char *)&m68ki_cpu.stopped, 4, 1, file);
}

void gwenesis_m68k_load_state(FILE *file, int ss_version) {
  (void)ss_version;
  fread((unsigned char *)REG_D, sizeof(REG_D), 1, file);
  {
    unsigned int sr;
    fread((unsigned char *)&sr, 4, 1, file);
    m68ki_set_sr(sr);
  }

  fread((unsigned char *)&REG_PC, 4, 1, file);
  fread((unsigned char *)&REG_SP, 4, 1, file);
  fread((unsigned char *)&REG_USP, 4, 1, file);
  fread((unsigned char *)&REG_ISP, 4, 1, file);
  fread((unsigned char *)&REG_IR, 4, 1, file);

  fread((unsigned char *)&m68ki_cpu.cycle_end, 4, 1, file);
  fread((unsigned char *)&m68ki_cpu.cycles, 4, 1, file);
  fread((unsigned char *)&m68ki_cpu.int_level, 4, 1, file);
  fread((unsigned char *)&m68ki_cpu.stopped, 4, 1, file);
}

/* ======================================================================== */
/* ============================== END OF FILE ============================= */
/* ======================================================================== */

#ifdef CPU68K
/* ======================================================================== */
/* ================ Musashi handlers for the Thumb-2 core ================= */
/* ======================================================================== */

/* cpu68k_fallback.h (tools/gen68k.py): the Musashi handler and cycles of
 * every group of opcodes the core does not run natively. */
typedef struct { void (*fn)(void); unsigned short cyc; } cpu68k_fb_t;
#include "cpu68k_fallback.h"

unsigned int cpu68k_fallbacks;
unsigned int cpu68k_cur_cyc;

#ifndef MCD_FAST_CODE
#define MCD_FAST_CODE
#endif
MCD_FAST_CODE void cpu68k_fallback(unsigned int op, unsigned int idx)
{
  cpu68k_fallbacks++;
  REG_IR = op;
  cpu68k_cur_cyc = cpu68k_fb[idx].cyc;
  cpu68k_fb[idx].fn();
  USE_CYCLES(cpu68k_fb[idx].cyc);
  /* STOP, or an SR change that lets an interrupt in: leave the asm loop. */
  if (CPU_STOPPED || CPU_INT_LEVEL > FLAG_INT_MASK)
    m68ki_cpu.cycle_end = m68ki_cpu.cycles;
}
#endif

#ifdef CPU68K_MULTI
/* ======================================================================== */
/* ============ main (m68k_*) and sub (s68k_*) CPU API (Mega-CD) =========== */
/* ======================================================================== */
#undef m68k_get_reg
#undef m68k_set_reg
#undef m68k_set_int_ack_callback
#undef m68k_set_reset_instr_callback
#undef m68k_set_tas_instr_callback
#undef m68k_set_fc_callback
#undef m68k_update_irq
#undef m68k_set_irq
#undef m68k_set_irq_delay
#undef m68k_run
#undef m68k_cycles
#undef m68k_cycles_run
#undef m68k_cycles_master
#undef m68k_init
#undef m68k_pulse_reset
#undef m68k_pulse_halt
#undef m68k_clear_halt
#undef gwenesis_m68k_save_state
#undef gwenesis_m68k_load_state

m68ki_cpu_core s68k;
#ifdef GWENESIS_MCD
int mcd_refresh_on = 1;
/* cycles of the main CPU's current instruction (counted after it runs). The
 * Thumb-2 core keeps the opcode only for the writes that go through a handler
 * (SLOW_CALL in tools/gen68k.py), the ones that ask for this. */
#ifdef CPU68K
extern const unsigned char cpu68k_cyc_page[4096], cpu68k_cyc[][16];
int m68k_main_cycles(void) { return cpu68k_cyc[cpu68k_cyc_page[(m68k.ir >> 4) & 0xfff]][m68k.ir & 15]; }
#else
int m68k_main_cycles(void) { return CYC_INSTRUCTION[m68k.ir & 0xffff]; }
#endif
#endif

unsigned int m68k_get_reg(m68k_register_t reg)
{
  m68ki_cpu_core *prev = m68k_cur; unsigned int r;
  m68k_cur = &m68k; r = cur_m68k_get_reg(reg); m68k_cur = prev;
  return r;
}

void m68k_set_reg(m68k_register_t reg, unsigned int value)
{
  m68ki_cpu_core *prev = m68k_cur;
  m68k_cur = &m68k; cur_m68k_set_reg(reg, value); m68k_cur = prev;
}

void m68k_set_int_ack_callback(int (*callback)(int int_level))
{
  m68ki_cpu_core *prev = m68k_cur;
  m68k_cur = &m68k; cur_m68k_set_int_ack_callback(callback); m68k_cur = prev;
}

void m68k_update_irq(unsigned int mask)
{
  m68ki_cpu_core *prev = m68k_cur;
  m68k_cur = &m68k; cur_m68k_update_irq(mask); m68k_cur = prev;
}

void m68k_set_irq(unsigned int int_level)
{
  m68ki_cpu_core *prev = m68k_cur;
  m68k_cur = &m68k; cur_m68k_set_irq(int_level); m68k_cur = prev;
}

void m68k_set_irq_delay(unsigned int int_level)
{
  m68ki_cpu_core *prev = m68k_cur;
  m68k_cur = &m68k; cur_m68k_set_irq_delay(int_level); m68k_cur = prev;
}

void m68k_run(unsigned int cycles)
{
  PROF_ENTER(PROF_MAIN);
  m68ki_cpu_core *prev = m68k_cur;
  m68k_cur = &m68k; cur_m68k_run(cycles); m68k_cur = prev;
  PROF_LEAVE();
}


int m68k_cycles_run(void)
{
  m68ki_cpu_core *prev = m68k_cur; int r;
  m68k_cur = &m68k; r = cur_m68k_cycles_run(); m68k_cur = prev;
  return r;
}

int m68k_cycles_master(void)
{
  m68ki_cpu_core *prev = m68k_cur; int r;
  m68k_cur = &m68k; r = cur_m68k_cycles_master(); m68k_cur = prev;
  return r;
}

void m68k_init(void)
{
  m68ki_cpu_core *prev = m68k_cur;
  m68k_cur = &m68k; cur_m68k_init(); m68k_cur = prev;
}

void m68k_pulse_reset(void)
{
  m68ki_cpu_core *prev = m68k_cur;
  m68k_cur = &m68k; cur_m68k_pulse_reset(); m68k_cur = prev;
}

void m68k_pulse_halt(void)
{
  m68ki_cpu_core *prev = m68k_cur;
  m68k_cur = &m68k; cur_m68k_pulse_halt(); m68k_cur = prev;
}

void m68k_clear_halt(void)
{
  m68ki_cpu_core *prev = m68k_cur;
  m68k_cur = &m68k; cur_m68k_clear_halt(); m68k_cur = prev;
}

unsigned int s68k_get_reg(m68k_register_t reg)
{
  m68ki_cpu_core *prev = m68k_cur; unsigned int r;
  m68k_cur = &s68k; r = cur_m68k_get_reg(reg); m68k_cur = prev;
  return r;
}

void s68k_set_reg(m68k_register_t reg, unsigned int value)
{
  m68ki_cpu_core *prev = m68k_cur;
  m68k_cur = &s68k; cur_m68k_set_reg(reg, value); m68k_cur = prev;
}

void s68k_set_int_ack_callback(int (*callback)(int int_level))
{
  m68ki_cpu_core *prev = m68k_cur;
  m68k_cur = &s68k; cur_m68k_set_int_ack_callback(callback); m68k_cur = prev;
}

/* Genesis Plus GX's s68k_update_irq: mask is the Mega-CD's pending
 * interrupt lines (scd.pending & enabled) >> 1, the level is the highest. */
void s68k_update_irq(unsigned int mask)
{
  static const unsigned char irq_level[0x40] =
  {
    0, 1, 2, 2, 3, 3, 3, 3,
    4, 4, 4, 4, 4, 4, 4, 4,
    5, 5, 5, 5, 5, 5, 5, 5,
    5, 5, 5, 5, 5, 5, 5, 5,
    6, 6, 6, 6, 6, 6, 6, 6,
    6, 6, 6, 6, 6, 6, 6, 6,
    6, 6, 6, 6, 6, 6, 6, 6,
    6, 6, 6, 6, 6, 6, 6, 6
  };
  s68k.int_level = irq_level[mask & 0x3f] << 8;
}

void s68k_set_irq(unsigned int int_level)
{
  m68ki_cpu_core *prev = m68k_cur;
  m68k_cur = &s68k; cur_m68k_set_irq(int_level); m68k_cur = prev;
}


extern void s68k_hold_run(void (*run)(unsigned int), unsigned int cycles);   /* src/cd/s68k_hold.c */
extern void s68k_hold_drop(void);
void s68k_run(unsigned int cycles)
{
  PROF_ENTER(PROF_SUB);
  m68ki_cpu_core *prev = m68k_cur;
  m68k_cur = &s68k; s68k_hold_run(cur_m68k_run, cycles); m68k_cur = prev;
  PROF_LEAVE();
}


int s68k_cycles_run(void)
{
  m68ki_cpu_core *prev = m68k_cur; int r;
  m68k_cur = &s68k; r = cur_m68k_cycles_run(); m68k_cur = prev;
  return r;
}

int s68k_cycles_master(void)
{
  m68ki_cpu_core *prev = m68k_cur; int r;
  m68k_cur = &s68k; r = cur_m68k_cycles_master(); m68k_cur = prev;
  return r;
}

void s68k_init(void)
{
  m68ki_cpu_core *prev = m68k_cur;
  m68k_cur = &s68k; cur_m68k_init(); m68k_cur = prev;
}

void s68k_pulse_reset(void)
{
  m68ki_cpu_core *prev = m68k_cur;
  s68k_hold_drop();
  m68k_cur = &s68k; cur_m68k_pulse_reset(); m68k_cur = prev;
}

void s68k_pulse_halt(void)
{
  m68ki_cpu_core *prev = m68k_cur;
  m68k_cur = &s68k; cur_m68k_pulse_halt(); m68k_cur = prev;
}

void s68k_clear_halt(void)
{
  m68ki_cpu_core *prev = m68k_cur;
  m68k_cur = &s68k; cur_m68k_clear_halt(); m68k_cur = prev;
}

void gwenesis_m68k_save_state(FILE *file)
{
  m68ki_cpu_core *prev = m68k_cur;
  m68k_cur = &m68k; cur_gwenesis_m68k_save_state(file); m68k_cur = prev;
}

void gwenesis_m68k_load_state(FILE *file, int ss_version)
{
  m68ki_cpu_core *prev = m68k_cur;
  m68k_cur = &m68k; cur_gwenesis_m68k_load_state(file, ss_version); m68k_cur = prev;
}
#endif
