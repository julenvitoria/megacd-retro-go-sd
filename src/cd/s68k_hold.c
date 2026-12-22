/*
 * The SUB-CPU held in the middle of an instruction.
 *
 * In 2M mode, a SUB-CPU access to Word-RAM that the MAIN-CPU owns gets no
 * /DTACK: the CPU stops there, and makes the access when the MAIN-CPU gives
 * the RAM back. Games lean on it without knowing: Mortal Kombat asks for the
 * RAM with a command, does not check that it came, and reads a table in it.
 * An emulated access is a C call deep inside the instruction, and the Thumb-2
 * core cannot go back to where one began (Genesis Plus GX does), so the
 * emulation itself stops there: s68k_co_hold() puts away the piece of stack
 * between the access and s68k_run(), which returns; s68k_co_resume() puts it
 * back on top of whatever the stack is then, and the access goes on.
 *
 * The piece may come back at another address, so nothing in it can point to
 * itself: what is in it is the 68000 core's run loop, the memory handlers and
 * Musashi's opcode handlers, that have no arrays nor take the address of a
 * local. It costs nothing while no access waits.
 */
#include "shared.h"

#define USED __attribute__((used))

#if defined(__arm__)
#define HOLD_WORDS 96                      /* (the longest path is under 70) */
USED uint32 s68k_co_buf[HOLD_WORDS];
USED uint32 s68k_co_size;                  /* bytes put away; 0: the SUB-CPU is not held */
USED uint32 s68k_co_base;                  /* s68k_run()'s stack while the SUB-CPU runs */

__asm__(
"   .syntax unified\n"
"   .thumb\n"
"   .section .text.s68k_co_run,\"ax\",%%progbits\n"
"   .align 2\n"
"   .global s68k_co_run\n"
"   .thumb_func\n"
"s68k_co_run:\n"
"   push {r4-r11, lr}\n"
"   sub sp, sp, #4\n"
"   ldr r2, =s68k_co_base\n"
"   str sp, [r2]\n"
"   mov r3, r0\n"
"   mov r0, r1\n"
"   blx r3\n"
"   movs r0, #0\n"
"   ldr r2, =s68k_co_base\n"
"   str r0, [r2]\n"
"   add sp, sp, #4\n"
"   pop {r4-r11, pc}\n"
"   .ltorg\n"

"   .section .text.s68k_co_hold,\"ax\",%%progbits\n"
"   .align 2\n"
"   .global s68k_co_hold\n"
"   .thumb_func\n"
"s68k_co_hold:\n"
"   push {r4-r11, lr}\n"
"   sub sp, sp, #4\n"
"   ldr r2, =s68k_co_base\n"
"   ldr r3, [r2]\n"
"   movs r0, #0\n"
"   cbz r3, 9f\n"                         /* not from s68k_run() */
"   mov r1, sp\n"
"   subs r1, r3, r1\n"
"   cmp r1, %[max]\n"
"   bhi 9f\n"                             /* (does not happen: no room) */
"   str r0, [r2]\n"
"   ldr r2, =s68k_co_size\n"
"   str r1, [r2]\n"
"   ldr r2, =s68k_co_buf\n"
"1: ldr r0, [sp], #4\n"
"   str r0, [r2], #4\n"
"   cmp sp, r3\n"
"   bne 1b\n"
"   movs r0, #1\n"                        /* s68k_co_run() or _resume() returns 1 */
"9: add sp, sp, #4\n"
"   pop {r4-r11, pc}\n"
"   .ltorg\n"

"   .section .text.s68k_co_resume,\"ax\",%%progbits\n"
"   .align 2\n"
"   .global s68k_co_resume\n"
"   .thumb_func\n"
"s68k_co_resume:\n"
"   push {r4-r11, lr}\n"
"   sub sp, sp, #4\n"
"   ldr r2, =s68k_co_base\n"
"   str sp, [r2]\n"
"   ldr r2, =s68k_co_size\n"
"   ldr r1, [r2]\n"
"   movs r0, #0\n"
"   str r0, [r2]\n"
"   sub sp, sp, r1\n"
"   mov r3, sp\n"
"   ldr r2, =s68k_co_buf\n"
"1: ldr r0, [r2], #4\n"
"   str r0, [r3], #4\n"
"   subs r1, r1, #4\n"
"   bne 1b\n"
"   movs r0, #1\n"                        /* s68k_co_hold() returns 1 */
"   add sp, sp, #4\n"
"   pop {r4-r11, pc}\n"
"   .ltorg\n"
"   .text\n"
: : [max] "i" (sizeof s68k_co_buf));

#elif defined(__x86_64__)
/* on a PC the SUB-CPU has a stack of its own */
USED char s68k_co_stack[1 << 20] __attribute__((aligned(16)));
USED void *s68k_co_sp;
USED void *s68k_co_base;
USED uint32 s68k_co_size;

#define PUSH "push %rbp; push %rbx; push %r12; push %r13; push %r14; push %r15\n"
#define POP  "pop %r15; pop %r14; pop %r13; pop %r12; pop %rbx; pop %rbp; ret\n"
__asm__(
"   .text\n"
"   .global s68k_co_run\n"
"s68k_co_run:\n" PUSH
"   mov %rsp, s68k_co_base(%rip)\n"
"   lea s68k_co_stack+1048576(%rip), %rsp\n"
"   mov %rdi, %rax\n"
"   mov %esi, %edi\n"
"   call *%rax\n"
"   mov s68k_co_base(%rip), %rsp\n"
"   movq $0, s68k_co_base(%rip)\n"
"   xor %eax, %eax\n" POP
"   .global s68k_co_hold\n"
"s68k_co_hold:\n"
"   xor %eax, %eax\n"
"   cmpq $0, s68k_co_base(%rip)\n"
"   jne 1f\n"
"   ret\n"
"1:\n" PUSH
"   mov %rsp, s68k_co_sp(%rip)\n"
"   movl $1, s68k_co_size(%rip)\n"
"   mov s68k_co_base(%rip), %rsp\n"
"   movq $0, s68k_co_base(%rip)\n"
"   mov $1, %eax\n" POP
"   .global s68k_co_resume\n"
"s68k_co_resume:\n" PUSH
"   mov %rsp, s68k_co_base(%rip)\n"
"   movl $0, s68k_co_size(%rip)\n"
"   mov s68k_co_sp(%rip), %rsp\n"
"   mov $1, %eax\n" POP
);
#else
#error "s68k_hold.c: this CPU needs its s68k_co_run()"
#endif

int s68k_co_run(void (*run)(unsigned int), unsigned int cycles);   /* 0: run() ended; 1: held */
int s68k_co_hold(void);                                            /* 1: resumed; 0: it could not be held */
int s68k_co_resume(void);                                          /* as s68k_co_run() */

#define STOP_LEVEL_WAIT 4
int m68k_run_cut;                          /* a resumed run ends at cycle_end, not at the end it began with */
static int access_now;                     /* s68k_hold_settle() */

/* An access to locked Word-RAM. Returns 1 when it can be made. */
int s68k_pulse_wait(unsigned int address, unsigned int write_access)
{
  (void)address; (void)write_access;
  if (access_now) return 1;
  s68k.stopped |= STOP_LEVEL_WAIT;
  s68k.cycles = s68k.cycle_end;
  return s68k_co_hold();
}

void s68k_clear_wait(void)
{
  s68k.stopped &= ~STOP_LEVEL_WAIT;
}

/* Goes on with the held instruction, up to cycle `end`. Returns 1 if the SUB-CPU was held again. */
static int resume(unsigned int end)
{
  int held;
  s68k.cycle_end = end;
  m68k_run_cut = 1;
  held = s68k_co_resume();
  m68k_run_cut = 0;
  s68k.cycle_end = 0;                      /* (not running) */
  return held;
}

/* One slice of the SUB-CPU (s68k_run(), m68kcpu.c; m68k_cur is the SUB-CPU). */
void s68k_hold_run(void (*run)(unsigned int), unsigned int cycles)
{
  if (s68k.cycles >= cycles) return;
  if (s68k_co_size ? s68k.stopped : s68k.stopped & STOP_LEVEL_WAIT)
  {
    s68k.cycles = cycles;                  /* no /DTACK: no interrupts either */
    return;
  }
  if (s68k_co_size)
  {
    if (resume(cycles)) { s68k.cycles = cycles; return; }
    if (s68k.cycles >= cycles) return;
  }
  if (s68k_co_run(run, cycles)) { s68k.cycle_end = 0; s68k.cycles = cycles; }
}

/* The SUB-CPU's state was replaced (reset, state loaded). */
void s68k_hold_drop(void)
{
  s68k_co_size = 0;
}

/* Before saving a state, that has no place for half an instruction: the held
 * one makes its access now, a little early, and the SUB-CPU waits after it. */
void s68k_hold_settle(void)
{
  unsigned int cycles = s68k.cycles, stopped = s68k.stopped;
  m68ki_cpu_core *prev = m68k_cur;
  if (!s68k_co_size) return;
  m68k_cur = &s68k;
  s68k.stopped = 0;
  access_now = 1;
  resume(cycles);                          /* (ends after this instruction) */
  access_now = 0;
  s68k.cycles = cycles;
  s68k.stopped = stopped;
  m68k_cur = prev;
}
