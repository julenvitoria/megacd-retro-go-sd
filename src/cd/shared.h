/*
 * What Genesis Plus GX's Mega-CD code (scd.c, cdc.c, cdd.c, gfx.c, pcm.c,
 * cd_cart.c, from GPGX core/cd_hw) needs from the rest of GPGX, on top of
 * Gwenesis. Changes to those files are marked GW_MCD.
 *
 * Clocks: Gwenesis and cpu68k count 68000 cycles x7 (the Mega Drive master
 * clock). GPGX counts the sub 68000 in SCD clocks (50 MHz, 4 per cycle).
 * Both CPUs run on the same code here, so the sub CPU counts x7 as well:
 * every SCD clock constant is scaled by SCD_MUL / 4 (SCD_CLK()).
 */
#ifndef _SHARED_H_
#define _SHARED_H_

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* ---- CD image access (GPGX macros.h): stdio on the PC, FatFs on the console ---- */
#if defined(MCD_FATFS) && !defined(cdStream)
/* the console: tracks opened on demand (mcd.c) */
typedef struct mcd_vfile
{
  long pos, size;
  struct mcd_vfile *next;
  unsigned used : 1, chd : 1;      /* chd: a disc in a .chd, seen as raw */
  unsigned same : 15, room : 15;   /* letters of its name that are the first file's; room for the others */
  char name[];
} mcd_vfile;
#define cdStream            mcd_vfile
mcd_vfile *mcd_stream_open(const char *fname);
size_t mcd_stream_read(void *buf, size_t size, size_t n, mcd_vfile *v);
int mcd_stream_seek(mcd_vfile *v, long off, int whence);
long mcd_stream_tell(mcd_vfile *v);
char *mcd_stream_gets(char *s, int n, mcd_vfile *v);
int mcd_stream_close(mcd_vfile *v);
#define cdStreamOpen(fname) mcd_stream_open(fname)
#define cdStreamClose       mcd_stream_close
#define cdStreamRead        mcd_stream_read
#define cdStreamSeek        mcd_stream_seek
#define cdStreamTell        mcd_stream_tell
#define cdStreamGets        mcd_stream_gets
#endif

#ifndef cdStream   /* (before m68k.h's macros.h, which has the stdio default) */
#define cdStream            FILE
/* (a .cue names its files as on the disc's FAT: on the PC, matched ignoring case) */
FILE *mcd_stream_open(const char *fname);
#define cdStreamOpen(fname) mcd_stream_open(fname)
#define cdStreamClose       fclose
#define cdStreamRead        fread
#define cdStreamSeek        fseek
#define cdStreamTell        ftell
#define cdStreamGets        fgets
#endif

#include "m68k.h"

/* SUB-CPU /DTACK wait: Word-RAM that the MAIN-CPU owns (s68k_hold.c) */
int s68k_pulse_wait(unsigned int address, unsigned int write_access);   /* returns 1 when the access can be made */
void s68k_clear_wait(void);
void s68k_hold_drop(void);
void s68k_hold_settle(void);

int mcd_held(void);   /* the BIOS' intro goes on until a button (mcd.c) */

#include "macros.h"

#define int8  signed char
#define int16 signed short
#define int32 signed int

typedef union
{
  uint16 w;
  struct
  {
#ifdef LSB_FIRST
    uint8 l;
    uint8 h;
#else
    uint8 h;
    uint8 l;
#endif
  } byte;
} reg16_t;

/* ---- clocks ---- */
#define SCD_MUL 7                            /* units per sub 68000 cycle */
#define SCD_CLK(x) ((x) * SCD_MUL / 4)       /* GPGX SCD clocks -> ours */
#define MCYCLES_PER_LINE 3420

/* one CPU's cycles of this frame in the other's clock: whole lines, then the
 * rest of the line. Our SCD clock is finer than Genesis Plus GX's, so its
 * cycles * SCYCLES_PER_LINE / MCYCLES_PER_LINE overflows 32 bits from line
 * 226 on: the CPU that was woken up there went back almost a whole frame and
 * ran it in one go (Snatcher lost its boot handshake, now and then). */
static inline unsigned int mcd_clk(unsigned int c, unsigned int from, unsigned int to)
{
  unsigned int lines = c / from;
  return lines * to + (c - lines * from) * to / from;
}
#define MCD_M2S(c) mcd_clk((c), MCYCLES_PER_LINE, SCYCLES_PER_LINE)
#define MCD_S2M(c) mcd_clk((c), SCYCLES_PER_LINE, MCYCLES_PER_LINE)
#define MCLOCK_NTSC 53693175
#define MCLOCK_PAL  53203424
extern unsigned int mcd_master_clock;        /* GPGX's system_clock (Hz) */
extern unsigned int scan_line;               /* GPGX's v_counter */
#define v_counter scan_line

/* ---- CPUs ---- */
extern m68ki_cpu_core s68k;
void m68k_run(unsigned int cycles);           /* main CPU (Gwenesis' m68k_run) */
void s68k_run(unsigned int cycles);
void s68k_init(void);
void s68k_pulse_reset(void);
void s68k_pulse_halt(void);
void s68k_clear_halt(void);
void s68k_update_irq(unsigned int mask);
int mcd_bios_race(void);                       /* mcd.c */
unsigned int s68k_get_reg(m68k_register_t reg);
void s68k_set_reg(m68k_register_t reg, unsigned int value);
void m68k_update_irq(unsigned int mask);
void m68k_pulse_halt(void);
void m68k_clear_halt(void);

/* main CPU bus helpers (GPGX mem68k.c) */
unsigned int m68k_read_bus_8(unsigned int address);
unsigned int m68k_read_bus_16(unsigned int address);
void m68k_unused_8_w(unsigned int address, unsigned int data);
void m68k_unused_16_w(unsigned int address, unsigned int data);

/* Z80 banked access to the 68000 bus: Gwenesis reads it straight from the
 * ROM, so this table is only kept for the code that fills it. */
typedef struct
{
  unsigned int (*read)(unsigned int address);
  void (*write)(unsigned int address, unsigned int data);
} t_zbank_memory_map;
#ifdef GW_MCD_ALLOC
extern t_zbank_memory_map *zbank_memory_map;
#else
extern t_zbank_memory_map zbank_memory_map[256];
#endif
unsigned int zbank_unused_r(unsigned int address);
void zbank_unused_w(unsigned int address, unsigned int data);

/* ---- settings GPGX takes from its config ---- */
typedef struct
{
  int cd_latency;
  int cdda_volume;
  int pcm_volume;
} mcd_config_t;
extern mcd_config_t config;

/* ---- sound: PCM and CD-DA output (GPGX uses blip_buf; see mcd_sound.c) ---- */
#include "mcd_blip.h"

/* ---- savestates (GPGX state.h): to a file, no buffer (mcd_state.c) ---- */
void mcd_state_write(const void *p, unsigned int n);
void mcd_state_read(void *p, unsigned int n);
void mcd_state_cpu(m68ki_cpu_core *cpu, int load);
#define load_param(param, size) \
  mcd_state_read(param, size); \
  bufferptr+= size;
#define save_param(param, size) \
  mcd_state_write(param, size); \
  bufferptr+= size;

/* ---- logging ---- */
#ifdef LOG_SCD
void error(char *fmt, ...);
#else
#define error(...) ((void)0)
#endif



/* cdd.loaded values (GPGX loadrom.h) */
#define HW_ADDON_MEGACD 1
#define HW_ADDON_MEGASD 2

#include "scd.h"

void mcd_bram_format(unsigned char *at, int size);   /* mcd.c: the last 64 bytes of a backup RAM */
void mcd_maps_changed(void);   /* mcd.c: the Thumb-2 core's page maps */
unsigned int s68k_wait_found(unsigned int reg_mask);   /* s68k_wait.c */
extern int s68k_waits;
void mcd_maps_switched(void);  /* (only the pages that the memory mode changes) */

#endif /* _SHARED_H_ */
