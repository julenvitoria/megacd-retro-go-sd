/***************************************************************************************
 *  Genesis Plus
 *  Mega-CD / Sega CD hardware
 *
 *  Copyright (C) 2012-2026  Eke-Eke (Genesis Plus GX)
 *
 *  Redistribution and use of this code or any derivative works are permitted
 *  provided that the following conditions are met:
 *
 *   - Redistributions may not be sold, nor may they be used in a commercial
 *     product or activity.
 *
 *   - Redistributions that are modified from the original source must include the
 *     complete source code, including the source code for all components used by a
 *     binary built from the modified sources. However, as a special exception, the
 *     source code distributed need not include anything that is normally distributed
 *     (in either source or binary form) with the major components (compiler, kernel,
 *     and so on) of the operating system on which the executable runs, unless that
 *     component itself accompanies the executable.
 *
 *   - Redistributions must reproduce the above copyright notice, this list of
 *     conditions and the following disclaimer in the documentation and/or other
 *     materials provided with the distribution.
 *
 *  THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 *  AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 *  IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 *  ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE
 *  LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 *  CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 *  SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 *  INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 *  CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 *  ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 *  POSSIBILITY OF SUCH DAMAGE.
 *
 ****************************************************************************************/
#ifndef _HW_SCD_
#define _HW_SCD_

#include "cdd.h"
#include "cdc.h"
#include "gfx.h"
#include "pcm.h"
#include "cd_cart.h"

/* GW_MCD: one instance (mcd.c) instead of GPGX's cartridge union, reached
 * through a pointer so the platform can put its ~31 KB where it fits */
#define scd (*scd_hw)

/* CD hardware models */
#define CD_TYPE_DEFAULT       0x00
#define CD_TYPE_WONDERMEGA    0x01
#define CD_TYPE_WONDERMEGA_M2 0x02
#define CD_TYPE_CDX           0x03

/* CD hardware Master Clock (50 MHz) */
#define SCD_CLOCK SCD_CLK(50000000) /* GW_MCD: in our units (shared.h) */

/* ~3184 SCD clocks/line on NTSC system (53.693175 MHz Master Clock) */
/* ~3214 SCD clocks/line on PAL system (53.203424 MHz Master Clock) */
#define SCYCLES_PER_LINE scd.cycles_per_line

/* Timer & Stopwatch clocks divider */
#define TIMERS_SCYCLES_RATIO (384 * SCD_MUL) /* GW_MCD */

/* CD hardware */
typedef struct 
{
  cd_cart_t cartridge;        /* ROM/RAM Cartridge */
  /* GW_MCD: the big memories are pointers, so the platform can put each one
   * where it fits (mcd_init): */
  uint8 *bootrom;             /* 128K internal BOOT ROM (read-only: may be in flash) */
  uint8 *prg_ram;             /* 512K PRG-RAM */
  uint8 *wram[2];             /* 256K Word RAM, kept once in its 2M layout: [0] = $00000-$1FFFF,
                                 [1] = $20000-$3FFFF (two 128K blocks, anywhere). In 1M mode
                                 bank b is every other word of it (WRAM_1M): no copy on a mode
                                 switch, and no second 256K as Genesis Plus GX has. */
  uint8 bram[0x2000];         /* 8K Backup RAM */
  reg16_t regs[0x100];        /* 256 x 16-bit ASIC registers */
  uint32 cycles;              /* CD Master clock counter */
  uint32 cycles_per_line;     /* CD Master clock count per scanline */
  int32 stopwatch;            /* Stopwatch counter */
  int32 timer;                /* Timer counter */
  uint8 pending;              /* Pending interrupts */
  uint8 dmna;                 /* Pending DMNA write status */
  uint8 type;                 /* CD hardware model */
  gfx_t gfx_hw;               /* Graphics processor */
  cdc_t cdc_hw;               /* CD data controller */
  cdd_t cdd_hw;               /* CD drive processor */
  pcm_t pcm_hw;               /* PCM chip */
} cd_hw_t;

extern cd_hw_t *scd_hw;

/* GW_MCD: Word-RAM access by 2M offset (0-$3FFFF) */
#define WRAM_P(o)     (scd.wram[((o) >> 17) & 1] + ((o) & 0x1ffff))
#define WRAM_RB(o)    READ_BYTE(scd.wram[((o) >> 17) & 1], (o) & 0x1ffff)
#define WRAM_WB(o,v)  WRITE_BYTE(scd.wram[((o) >> 17) & 1], (o) & 0x1ffff, v)
#define WRAM_RW(o)    (*(uint16 *)WRAM_P(o))
#define WRAM_WW(o,v)  (*(uint16 *)WRAM_P(o) = (v))
/* 1M mode: byte offset o (0-$1FFFF) of bank b -> its 2M offset (word 2k+b of the 2M layout
 * is word k of bank b: Genesis Plus GX word_ram_switch()) */
#define WRAM_1M(b,o)  ((((o) & 0x1fffe) << 1) | ((b) << 1) | ((o) & 1))

/* GW_MCD: the H-INT vector ($70-$73) that the gate array substitutes for the BIOS's.
 * Genesis Plus GX writes it into the BIOS image; here the BIOS may sit in flash,
 * so the two words live apart and the BIOS bank reads them through a handler. */
extern uint16 mcd_hint_vector[2];
#define HINT_VEC(off) (mcd_hint_vector[((off) >> 1) & 1])

/* Function prototypes */
extern void scd_init(void);
extern void scd_reset(int hard);
extern void scd_update(unsigned int cycles);
extern void scd_end_frame(unsigned int cycles);
extern int scd_context_load(uint8 *state, char *version);
extern int scd_context_save(uint8 *state);
extern int scd_68k_irq_ack(int level);
extern void prg_ram_dma_w(unsigned int length);

#endif
