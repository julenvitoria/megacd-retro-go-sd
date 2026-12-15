/* Where the time of a frame goes, on the console (MCD_PROF): every region
 * says what it is and the cycles since the last switch go to the one before.
 * Nesting works (the SUB-CPU run inside a MAIN-CPU write handler is counted
 * as SUB). The DWT cycle counter, read directly: a few cycles a switch. */
#ifndef MCD_PROF_H
#define MCD_PROF_H

enum { PROF_CD, PROF_MAIN, PROF_SUB, PROF_Z80, PROF_VDP, PROF_FM, PROF_PSG, PROF_OUT, PROF_WAIT, PROF_N };

#ifdef MCD_PROF
extern unsigned mcd_prof_cat, mcd_prof_t0, mcd_prof_acc[PROF_N];
static inline unsigned mcd_prof_enter(unsigned cat)
{
  unsigned prev = mcd_prof_cat;
  unsigned t = *(volatile unsigned *)0xE0001004;   /* DWT->CYCCNT */
  mcd_prof_acc[prev] += t - mcd_prof_t0;
  mcd_prof_t0 = t;
  mcd_prof_cat = cat;
  return prev;
}
#define PROF_ENTER(c) unsigned prof_prev_ = mcd_prof_enter(c)
#define PROF_LEAVE()  ((void)mcd_prof_enter(prof_prev_))
#else
#define PROF_ENTER(c) do {} while (0)
#define PROF_LEAVE()  do {} while (0)
#endif

#endif
