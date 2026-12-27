/* s68k_wait.c -- the SUB-CPU's long waits
 *
 * Genesis Plus GX's poll detection (scd.c) stops a CPU that reads the same
 * register from the same place. Many programs wait in a longer loop: Fatal
 * Fury Special's looks at 13 commands and 4 flags of its RAM, through two
 * subroutines (60 instructions, 160 turns a frame), and Earthworm Jim's gives
 * the Word-RAM back at every turn (1300 a frame). They were most of the
 * SUB-CPU's time, and a third or more of the console's.
 *
 * When the same read has come back a few times, one turn of the loop is
 * followed here, from the registers and the memory as they are, writing
 * nothing. If it only reads the PRG-RAM and what the main CPU writes in the
 * gate array, and it gets back to the read with the same registers and the
 * same stack, all the turns that follow are the same one: until the main CPU
 * writes one of those registers, or an interrupt, the SUB-CPU is idle.
 * Anything not known here is not a wait: nothing is ever guessed. */
#include "shared.h"

#define TURNS     3                      /* the same read, before looking */
#define APART     SCD_CLK(4000)          /* the longest turn, in cycles */
#define STEPS     160                    /* and in instructions */
#define STACK     6                      /* return addresses it may write */
#define NOT_AGAIN 60                     /* not a wait: reads before looking again */
#define XTEXT     __attribute__((noinline, section(".xtext.wait")))

int s68k_waits;                          /* idle in a wait found here, that may look at the PRG-RAM too */

static struct { uint32 pc, cycle; int turns; } seen;

/* one turn */
static struct {
  uint32 r[16], pc, mask;
  uint32 at[STACK], ret[STACK];
  int pushed;
  uint8 z, n, v, c, known;               /* known: 1 = Z, 2 = N, V and C */
} t;

#define PRG16(a) (*(uint16 *)(scd.prg_ram + (a)))

/* size: 1, 2 or 4 bytes. 0: not something that stays the same */
static XTEXT int rd(uint32 a, int size, uint32 *val)
{
  a &= 0xffffff;
  if (size > 1 && (a & 1)) return 0;
  if (a < 0x7fffc)
  {
    for (int i = t.pushed - 1; i >= 0; i--)
      if (a + size > t.at[i] && a < t.at[i] + 4)
      {
        if (a != t.at[i] || size != 4) return 0;
        *val = t.ret[i];
        return 1;
      }
    *val = size == 1 ? READ_BYTE(scd.prg_ram, a) : size == 2 ? PRG16(a) : ((uint32)PRG16(a) << 16) | PRG16(a + 2);
    return 1;
  }
  if ((a & 0xff8000) != 0xff8000) return 0;
  a &= 0x1ff;
  if (size == 4)
  {
    uint32 hi, lo;
    if (a < 0x10 || a > 0x2c || !rd(0xff8000 + a, 2, &hi) || !rd(0xff8002 + a, 2, &lo)) return 0;
    *val = (hi << 16) | lo;
    return 1;
  }
  if (a == 0x03 && size == 1) { t.mask |= 1 << 0x03; *val = scd.regs[0x02 >> 1].byte.l & 0x1f; return 1; }
  if (a == 0x0e && size == 1) { t.mask |= 1 << 0x0e; *val = scd.regs[0x0e >> 1].byte.h; return 1; }
  if (a == 0x0f && size == 1) { *val = scd.regs[0x0e >> 1].byte.l; return 1; }
  if (a < 0x10 || a >= 0x30) return 0;
  if (a < 0x20) t.mask |= (size == 2 ? 3u : 1u) << (a & 0x1f);
  *val = size == 2 ? scd.regs[a >> 1].w : (a & 1) ? scd.regs[a >> 1].byte.l : scd.regs[a >> 1].byte.h;
  return 1;
}

static int fetch(uint32 *w)
{
  if (t.pc >= 0x7fff0 || (t.pc & 1)) return 0;
  *w = PRG16(t.pc);
  t.pc += 2;
  return 1;
}

/* the address of a control operand, without index */
static XTEXT int address(unsigned mode, unsigned reg, uint32 *a)
{
  uint32 w, x;
  if (mode == 2) { *a = t.r[8 + reg]; return 1; }
  if (mode == 7 && reg == 2) { x = t.pc; if (!fetch(&w)) return 0; *a = x + (int16)w; return 1; }
  if (!fetch(&w)) return 0;
  if (mode == 5) { *a = t.r[8 + reg] + (int16)w; return 1; }
  if (mode == 7 && reg == 0) { *a = (int16)w; return 1; }
  if (mode == 7 && reg == 1) { if (!fetch(&x)) return 0; *a = (w << 16) | x; return 1; }
  return 0;
}

static int operand(unsigned mode, unsigned reg, int size, uint32 *val)
{
  uint32 a;
  if (mode < 2) { if (mode && size == 1) return 0; *val = t.r[mode * 8 + reg]; return 1; }
  if (mode == 7 && reg == 4)
  {
    if (!fetch(val)) return 0;
    if (size == 4) { if (!fetch(&a)) return 0; *val = (*val << 16) | a; }
    return 1;
  }
  return address(mode, reg, &a) && rd(a, size, val);
}

static uint32 sext(uint32 v, int size) { return size == 1 ? (uint32)(int8)v : size == 2 ? (uint32)(int16)v : v; }

static void flags(uint32 v)              /* TST, MOVE */
{
  t.z = !v; t.n = v >> 31; t.v = t.c = 0; t.known = 3;
}

static void compare(uint32 d, uint32 s)  /* d - s, both extended to 32 bits */
{
  uint32 x = d - s;
  t.z = !x; t.v = 0; t.known = 3;
  t.n = (int32)d < (int32)s;             /* N ^ V: with V = 0, what the conditions look at but for MI, PL, VC and VS */
  t.c = d < s;
}

static int push(uint32 val)
{
  uint32 a = (t.r[15] -= 4) & 0xffffff;
  int i;
  if (a >= 0x7fffc || (a & 1)) return 0;
  for (i = 0; i < t.pushed && t.at[i] != a; i++)
    if (a + 4 > t.at[i] && a < t.at[i] + 4) return 0;
  if (i == STACK) return 0;
  if (i == t.pushed) t.at[t.pushed++] = a;
  t.ret[i] = val;
  return 1;
}

static int compared;                     /* the flags are a compare's: MI, PL, VC and VS not known */

static XTEXT int step(void)
{
  uint32 op, val, a, imm;
  if (!fetch(&op)) return 0;
  unsigned mode = (op >> 3) & 7, reg = op & 7, dn = (op >> 9) & 7;
  int size = 1 << ((op >> 6) & 3);

  switch (op >> 12)
  {
    case 0x0:
      if ((op & 0xffc0) == 0x0800)                                  /* BTST # */
      {
        if (mode == 1 || (mode == 7 && reg == 4) || !fetch(&imm) || !operand(mode, reg, 1, &val)) return 0;
        t.z = !((val >> (imm & (mode ? 7 : 31))) & 1);
        t.known |= 1;
        return 1;
      }
      if ((op & 0xffc0) == 0x08c0 && mode >= 2)                     /* BSET #, of a Word-RAM bit that is set */
      {
        if (!fetch(&imm) || !address(mode, reg, &a) || (a & 0xff81ff) != 0xff8003 || !rd(a, 1, &val)) return 0;
        if (!((val >> (imm & 7)) & 1)) return 0;
        t.z = 0; t.known |= 1;
        return 1;
      }
      if ((op & 0xff00) == 0x0c00 && size < 8 && mode != 1)         /* CMPI */
      {
        if (!operand(7, 4, size, &imm) || !operand(mode, reg, size, &val)) return 0;
        compare(sext(val, size), sext(imm, size));
        compared = 1;
        return 1;
      }
      return 0;

    case 0x1: case 0x2: case 0x3:                                   /* MOVE to Dn */
      size = (op >> 12) == 1 ? 1 : (op >> 12) == 3 ? 2 : 4;
      if ((op >> 6) & 7) return 0;
      if (!operand(mode, reg, size, &val)) return 0;
      a = size == 1 ? 0xff : size == 2 ? 0xffff : 0xffffffff;
      t.r[dn] = (t.r[dn] & ~a) | (val & a);
      flags(sext(val, size));
      compared = 0;
      return 1;

    case 0x4:
      if (op == 0x4e71) return 1;                                   /* NOP */
      if (op == 0x4e75)                                             /* RTS */
      {
        if (!rd(t.r[15], 4, &val)) return 0;
        t.r[15] += 4; t.pc = val & 0xffffff;
        return 1;
      }
      if ((op & 0xff80) == 0x4e80)                                  /* JSR, JMP */
      {
        if (!address(mode, reg, &a)) return 0;
        if (!(op & 0x40) && !push(t.pc)) return 0;
        t.pc = a & 0xffffff;
        return 1;
      }
      if ((op & 0xf1c0) == 0x41c0) return mode != 0 && address(mode, reg, &t.r[8 + dn]);    /* LEA */
      if ((op & 0xff00) == 0x4a00 && size < 8 && mode != 1 && !(mode == 7 && reg > 1))      /* TST */
      {
        if (!operand(mode, reg, size, &val)) return 0;
        flags(sext(val, size));
        compared = 0;
        return 1;
      }
      return 0;

    case 0x6:                                                       /* Bcc, BRA, BSR */
    {
      unsigned cc = (op >> 8) & 15;
      int taken;
      uint32 from = t.pc;
      a = (uint32)(int8)op;
      if (!(op & 0xff)) { if (!fetch(&a)) return 0; a = (uint32)(int16)a; }
      a = (from + a) & 0xffffff;
      if (cc == 1) { if (!push(t.pc)) return 0; t.pc = a; return 1; }
      if (cc)
      {
        if (!(t.known & ((cc & 14) == 6 ? 1 : 2))) return 0;
        if (compared && cc >= 8 && cc < 12) return 0;
        switch (cc >> 1)
        {
          case 1: taken = !t.c && !t.z; break;                      /* HI, LS */
          case 2: taken = !t.c; break;                              /* CC, CS */
          case 3: taken = !t.z; break;                              /* NE, EQ */
          case 4: taken = !t.v; break;                              /* VC, VS */
          case 5: taken = !t.n; break;                              /* PL, MI */
          case 6: taken = t.n == t.v; break;                        /* GE, LT */
          default: taken = !t.z && t.n == t.v; break;               /* GT, LE */
        }
        if (cc & 1) taken = !taken;
        if (!taken) return 1;
      }
      t.pc = a;
      return 1;
    }

    case 0x7:                                                       /* MOVEQ */
      if (op & 0x100) return 0;
      flags(t.r[dn] = (uint32)(int8)op);
      compared = 0;
      return 1;

    case 0xb:                                                       /* CMP */
      if (op & 0x100 || size == 8) return 0;
      if (!operand(mode, reg, size, &val)) return 0;
      compare(sext(t.r[dn], size), sext(val, size));
      compared = 1;
      return 1;
  }
  return 0;
}

static XTEXT int follow(uint32 from, uint32 next, unsigned int reg_mask)
{
  memcpy(t.r, s68k.dar, sizeof(t.r));
  t.pc = from; t.mask = 0; t.pushed = 0; t.known = 0; compared = 0;
  /* the instruction that is reading: is it the one that ends at next? */
  if (!step() || !(t.mask & reg_mask)) return 0;
  if (t.pc != next) return 0;
  for (int n = 0; n < STEPS; n++)
  {
    if (!step()) return 0;
    if (t.pc != from || memcmp(t.r, s68k.dar, sizeof(t.r))) continue;
    /* the return addresses it leaves are the ones it found */
    int i = 0;
    while (i < t.pushed && (((uint32)PRG16(t.at[i]) << 16) | PRG16(t.at[i] + 2)) == t.ret[i]) i++;
    if (i == t.pushed) return 1;
  }
  return 0;
}

/* The SUB-CPU is reading a register that the main CPU writes (scd.c). Its PC
 * is past the operands. Returns the registers to be idle on, or 0. */
unsigned int s68k_wait_found(unsigned int reg_mask)
{
  if (s68k.pc != seen.pc)
  {
    /* another read: of the same turn, or the first one was not a loop's */
    if (s68k.cycles - seen.cycle > APART) { seen.pc = s68k.pc; seen.cycle = s68k.cycles; seen.turns = 0; }
    return 0;
  }
  if (s68k.cycles - seen.cycle > APART) seen.turns = 0;
  seen.cycle = s68k.cycles;
  if (++seen.turns < TURNS) return 0;
  if (cdc.dma_w == prg_ram_dma_w || cdc.halted_dma_w == prg_ram_dma_w) return 0;   /* (the PRG-RAM is changing) */
  for (int len = 4; len <= 8; len += 2)
    if (seen.pc > (uint32)len && follow(seen.pc - len, seen.pc, reg_mask))
    {
      seen.turns = 0;
      s68k_waits = 1;
      return t.mask;
    }
  seen.turns = -NOT_AGAIN;
  return 0;
}
