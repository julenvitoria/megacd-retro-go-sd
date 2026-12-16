/***************************************************************************************
 *  Genesis Plus
 *  CD graphics processor
 *
 *  Copyright (C) 2012-2024  Eke-Eke (Genesis Plus GX)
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
#include "shared.h"

/* GW_MCD: Word-RAM writes priority mode (was gfx.lut_prio[4][256][256], 256K) */
static inline uint8 gfx_prio(unsigned int mode, unsigned int prev, unsigned int data)
{
  switch (mode)
  {
    case 1: /* underwrite: non-zero pixels already there stay */
      return ((prev & 0x0f) ? (prev & 0x0f) : (data & 0x0f)) | ((prev & 0xf0) ? (prev & 0xf0) : (data & 0xf0));
    case 2: /* overwrite: zero pixels are not written */
      return ((data & 0x0f) ? (data & 0x0f) : (prev & 0x0f)) | ((data & 0xf0) ? (data & 0xf0) : (prev & 0xf0));
    case 3: /* invalid */
      return prev;
    default: /* normal */
      return data;
  }
}
#define PRIO_MODE ((scd.regs[0x02>>1].w >> 3) & 0x03)

/* GW_MCD: Cell Image -> Word-RAM offset (was gfx.lut_offset[0x8000], 64K) */
static inline uint16 gfx_cell_offset(unsigned int i)
{
  uint16 offset = (i & 0x07) << 8;                                         /* cell vline (0-7) */
  if (i < 0x4000)      /* $220000-$22FFFF corresponds to $200000-$20FFFF */
    return offset | (((i >> 8) & 0x3f) << 2) | (((i >> 3) & 0x1f) << 11);
  else if (i < 0x6000) /* $230000-$237FFF corresponds to $210000-$217FFF */
    return offset | (((i >> 7) & 0x3f) << 2) | (((i >> 3) & 0x0f) << 11);
  else if (i < 0x7000) /* $238000-$23BFFF corresponds to $218000-$21BFFF */
    return offset | (((i >> 6) & 0x3f) << 2) | (((i >> 3) & 0x07) << 11) | 0x8000;
  else if (i < 0x7800) /* $23C000-$23DFFF corresponds to $21C000-$21DFFF */
    return offset | (((i >> 5) & 0x3f) << 2) | (((i >> 3) & 0x03) << 11) | 0xc000;
  else                 /* $23E000-$23FFFF corresponds to $21E000-$21FFFF */
    return offset | (((i >> 5) & 0x3f) << 2) | (((i >> 3) & 0x03) << 11) | 0xe000;
}

/***************************************************************/
/*          WORD-RAM DMA interfaces (1M & 2M modes)            */
/***************************************************************/

void word_ram_0_dma_w(unsigned int length)
{
  uint16 data;

  /* 16-bit DMA only */
  unsigned int words = length >> 1;

  /* CDC buffer source address */
  uint16 src_index = cdc.dac.w & 0x3ffe;

  /* WORD-RAM destination address*/
  uint32 dst_index = (scd.regs[0x0a>>1].w << 3) & 0x1fffe;

  /* update DMA destination address */
  scd.regs[0x0a>>1].w += (words >> 2);

  /* update DMA source address */
  cdc.dac.w += (words << 1);

  /* DMA transfer */
  while (words--)
  {
    /* read 16-bit word from CDC RAM buffer (big-endian format) */
    data = READ_WORD(cdc.ram, src_index);

    /* write 16-bit word to WORD-RAM */
    WRAM_WW(WRAM_1M(0, dst_index), data);

    /* increment CDC buffer source address */
    src_index = (src_index + 2) & 0x3ffe;

    /* increment WORD-RAM destination address */
    dst_index = (dst_index + 2) & 0x1fffe;
  }
}

void word_ram_1_dma_w(unsigned int length)
{
  uint16 data;

  /* 16-bit DMA only */
  unsigned int words = length >> 1;

  /* CDC buffer source address */
  uint16 src_index = cdc.dac.w & 0x3ffe;

  /* WORD-RAM destination address*/
  uint32 dst_index = ((scd.regs[0x0a>>1].w << 3) & 0x1fffe);

  /* update DMA destination address */
  scd.regs[0x0a>>1].w += (words >> 2);

  /* update DMA source address */
  cdc.dac.w += (words << 1);

  /* DMA transfer */
  while (words--)
  {
    /* read 16-bit word from CDC RAM buffer (big-endian format) */
    data = READ_WORD(cdc.ram, src_index);

    /* write 16-bit word to WORD-RAM */
    WRAM_WW(WRAM_1M(1, dst_index), data);

    /* increment CDC buffer source address */
    src_index = (src_index + 2) & 0x3ffe;

    /* increment WORD-RAM destination address */
    dst_index = (dst_index + 2) & 0x1fffe;
  }
}

void word_ram_2M_dma_w(unsigned int length)
{
  uint16 data;

  /* 16-bit DMA only */
  unsigned int words = length >> 1;

  /* CDC buffer source address */
  uint16 src_index = cdc.dac.w & 0x3ffe;

  /* WORD-RAM destination address*/
  uint32 dst_index = (scd.regs[0x0a>>1].w << 3) & 0x3fffe;

  /* update DMA destination address */
  scd.regs[0x0a>>1].w += (words >> 2);

  /* update DMA source address */
  cdc.dac.w += (words << 1);

  /* DMA transfer */
  while (words--)
  {
    /* read 16-bit word from CDC RAM buffer (big-endian format) */
    data = READ_WORD(cdc.ram, src_index);

    /* write 16-bit word to WORD-RAM */
    WRAM_WW(dst_index, data);

    /* increment CDC buffer source address */
    src_index = (src_index + 2) & 0x3ffe;

    /* increment WORD-RAM destination address */
    dst_index = (dst_index + 2) & 0x3fffe;
  }
}


/***************************************************************/
/*   WORD-RAM 0 & 1 DOT image SUB-CPU interface (1M Mode)      */
/***************************************************************/

unsigned int dot_ram_0_read16(unsigned int address)
{
  uint8 data = WRAM_RB(WRAM_1M(0, (address >> 1) & 0x1ffff));
  return ((data & 0x0f) | ((data << 4) & 0xf00));
}

unsigned int dot_ram_1_read16(unsigned int address)
{
  uint8 data = WRAM_RB(WRAM_1M(1, (address >> 1) & 0x1ffff));
  return ((data & 0x0f) | ((data << 4) & 0xf00));
}

void dot_ram_0_write16(unsigned int address, unsigned int data)
{
  uint8 prev;
  address = (address >> 1) & 0x1ffff;
  prev = WRAM_RB(WRAM_1M(0, address));
  data = (data & 0x0f) | ((data >> 4) & 0xf0);
  data = gfx_prio(PRIO_MODE, prev, data);
  WRAM_WB(WRAM_1M(0, address), data);
}

void dot_ram_1_write16(unsigned int address, unsigned int data)
{
  uint8 prev;
  address = (address >> 1) & 0x1ffff;
  prev = WRAM_RB(WRAM_1M(1, address));
  data = (data & 0x0f) | ((data >> 4) & 0xf0);
  data = gfx_prio(PRIO_MODE, prev, data);
  WRAM_WB(WRAM_1M(1, address), data);
}

unsigned int dot_ram_0_read8(unsigned int address)
{
  uint8 data = WRAM_RB(WRAM_1M(0, (address >> 1) & 0x1ffff));

  if (address & 1)
  {
    return (data & 0x0f);
  }

  return (data >> 4);
}

unsigned int dot_ram_1_read8(unsigned int address)
{
  uint8 data = WRAM_RB(WRAM_1M(1, (address >> 1) & 0x1ffff));

  if (address & 1)
  {
    return (data & 0x0f);
  }

  return (data >> 4);
}

void dot_ram_0_write8(unsigned int address, unsigned int data)
{
  uint8 prev = WRAM_RB(WRAM_1M(0, (address >> 1) & 0x1ffff));

  if (address & 1)
  {
    data = (prev & 0xf0) | (data & 0x0f);
  }
  else
  {
    data = (prev & 0x0f) | (data << 4);
  }

  data = gfx_prio(PRIO_MODE, prev, data);
  WRAM_WB(WRAM_1M(0, (address >> 1) & 0x1ffff), data);
}

void dot_ram_1_write8(unsigned int address, unsigned int data)
{
  uint8 prev = WRAM_RB(WRAM_1M(1, (address >> 1) & 0x1ffff));

  if (address & 1)
  {
    data = (prev & 0xf0) | (data & 0x0f);
  }
  else
  {
    data = (prev & 0x0f) | (data << 4);
  }

  data = gfx_prio(PRIO_MODE, prev, data);
  WRAM_WB(WRAM_1M(1, (address >> 1) & 0x1ffff), data);
}


/***************************************************************/
/*  WORD-RAM 0 & 1 seen directly by a CPU (1M Mode)  GW_MCD     */
/*  ($200000-$21FFFF on the MAIN-CPU, $0C0000-$0DFFFF on the    */
/*  SUB-CPU): every other word of the 2M layout, so handlers.   */
/***************************************************************/

unsigned int bank_ram_0_read8(unsigned int address)  { return WRAM_RB(WRAM_1M(0, address & 0x1ffff)); }
unsigned int bank_ram_1_read8(unsigned int address)  { return WRAM_RB(WRAM_1M(1, address & 0x1ffff)); }
unsigned int bank_ram_0_read16(unsigned int address) { return WRAM_RW(WRAM_1M(0, address & 0x1fffe)); }
unsigned int bank_ram_1_read16(unsigned int address) { return WRAM_RW(WRAM_1M(1, address & 0x1fffe)); }
void bank_ram_0_write8(unsigned int address, unsigned int data)  { WRAM_WB(WRAM_1M(0, address & 0x1ffff), data); }
void bank_ram_1_write8(unsigned int address, unsigned int data)  { WRAM_WB(WRAM_1M(1, address & 0x1ffff), data); }
void bank_ram_0_write16(unsigned int address, unsigned int data) { WRAM_WW(WRAM_1M(0, address & 0x1fffe), data); }
void bank_ram_1_write16(unsigned int address, unsigned int data) { WRAM_WW(WRAM_1M(1, address & 0x1fffe), data); }


/***************************************************************/
/*  WORD-RAM 0 & 1 CELL image MAIN-CPU interface (1M Mode)     */
/***************************************************************/

unsigned int cell_ram_0_read16(unsigned int address)
{
  address = gfx_cell_offset((address >> 2) & 0x7fff) | (address & 0x10002);
  return *(uint16 *)WRAM_P(WRAM_1M(0, address));
}

unsigned int cell_ram_1_read16(unsigned int address)
{
  address = gfx_cell_offset((address >> 2) & 0x7fff) | (address & 0x10002);
  return *(uint16 *)WRAM_P(WRAM_1M(1, address));
}

void cell_ram_0_write16(unsigned int address, unsigned int data)
{
  address = gfx_cell_offset((address >> 2) & 0x7fff) | (address & 0x10002);
  *(uint16 *)WRAM_P(WRAM_1M(0, address)) = data;
}

void cell_ram_1_write16(unsigned int address, unsigned int data)
{
  address = gfx_cell_offset((address >> 2) & 0x7fff) | (address & 0x10002);
  *(uint16 *)WRAM_P(WRAM_1M(1, address)) = data;
}

unsigned int cell_ram_0_read8(unsigned int address)
{
  address = gfx_cell_offset((address >> 2) & 0x7fff) | (address & 0x10003);
  return WRAM_RB(WRAM_1M(0, address));
}

unsigned int cell_ram_1_read8(unsigned int address)
{
  address = gfx_cell_offset((address >> 2) & 0x7fff) | (address & 0x10003);
  return WRAM_RB(WRAM_1M(1, address));
}

void cell_ram_0_write8(unsigned int address, unsigned int data)
{
  address = gfx_cell_offset((address >> 2) & 0x7fff) | (address & 0x10003);
  WRAM_WB(WRAM_1M(0, address), data);
}

void cell_ram_1_write8(unsigned int address, unsigned int data)
{
  address = gfx_cell_offset((address >> 2) & 0x7fff) | (address & 0x10003);
  WRAM_WB(WRAM_1M(1, address), data);
}


/***************************************************************/
/*      Rotation / Scaling operation (2M Mode)                 */
/***************************************************************/

void gfx_init(void)
{
  memset(&gfx, 0, sizeof(gfx_t));

  /* GW_MCD: the cell image offsets, the priority modes (gfx_cell_offset,
   * gfx_prio: their tables took 320K) and the pixels of the turned stamps
   * (gfx_render) are computed */
}

void gfx_reset(void)
{ 
  /* Reset cycle counter */
  gfx.cycles = 0;
}

int gfx_context_save(uint8 *state)
{
  uint32 tmp32;
  int bufferptr = 0;

  save_param(&gfx.cycles, sizeof(gfx.cycles));
  save_param(&gfx.cyclesPerLine, sizeof(gfx.cyclesPerLine));
  save_param(&gfx.dotMask, sizeof(gfx.dotMask));
  save_param(&gfx.stampShift, sizeof(gfx.stampShift));
  save_param(&gfx.mapShift, sizeof(gfx.mapShift));
  save_param(&gfx.bufferOffset, sizeof(gfx.bufferOffset));
  save_param(&gfx.bufferStart, sizeof(gfx.bufferStart));

  tmp32 = gfx.traceOff;
  save_param(&tmp32, 4);

  tmp32 = gfx.mapOff;
  save_param(&tmp32, 4);

  return bufferptr;
}

int gfx_context_load(uint8 *state)
{
  uint32 tmp32;
  int bufferptr = 0;

  load_param(&gfx.cycles, sizeof(gfx.cycles));
  load_param(&gfx.cyclesPerLine, sizeof(gfx.cyclesPerLine));
  load_param(&gfx.dotMask, sizeof(gfx.dotMask));
  load_param(&gfx.stampShift, sizeof(gfx.stampShift));
  load_param(&gfx.mapShift, sizeof(gfx.mapShift));
  load_param(&gfx.bufferOffset, sizeof(gfx.bufferOffset));
  load_param(&gfx.bufferStart, sizeof(gfx.bufferStart));

  load_param(&tmp32, 4);
  tmp32 &= 0x3fff8;
  gfx.traceOff = tmp32;

  load_param(&tmp32, 4);
  tmp32 &= ~((1 << ((2*gfx.mapShift) + 1)) - 1) & 0x3ffff;
  gfx.mapOff = tmp32;

  return bufferptr;
}

/* GW_MCD: a line of dots, written again to go by runs: the dots of a cell of
 * the image buffer (8, one 32-bit word) that come from the same stamp. The
 * stamp is looked up and turned once per run: turning it is turning the
 * position in it and the step. In fast RAM. */
#ifndef GFX_FAST_CODE
#define GFX_FAST_CODE
#endif
#ifdef LSB_FIRST
#define GFX_DOTS(w) (((w) >> 16) | ((w) << 16))   /* 8 dots, the first one on top <-> 2 words in memory */
#else
#define GFX_DOTS(w) (w)
#endif
/* $F for each non-zero dot */
static inline uint32 gfx_dots_set(uint32 w)
{
  w |= w >> 2;
  w |= w >> 1;
  return (w & 0x11111111) * 15;
}

static GFX_FAST_CODE void gfx_render(uint32 bufferIndex, uint32 width)
{
  const unsigned int mode = scd.regs[0x58>>1].byte.l;
  const unsigned int prio = PRIO_MODE;

  /* bits [1:0] of 32x32 pixels stamp index are masked (see Chuck Rock II - Son of Chuck) */
  const uint32 stamp_mask = (mode & 0x02) ? 0x7fc : 0x7ff;

  /* pixel map start position for current line (13.3 format converted to 13.11) */
  /* (GW_MCD: the trace vector is 8-aligned, so its 4 words are in the same 128K block) */
  const uint16 *trace = (uint16 *)WRAM_P(gfx.traceOff);
  uint32 xpos = trace[0] << 8;
  uint32 ypos = trace[1] << 8;

  /* pixel map offset values for current line (5.11 format) */
  const int32 xoffset = (int16) trace[2];
  const int32 yoffset = (int16) trace[3];

  /* stamp map table (GW_MCD: aligned on its size, at most 128K: in one block) */
  const uint16 *map = (uint16 *)WRAM_P(gfx.mapOff);

  uint8 *const wram[2] = { scd.wram[0], scd.wram[1] };
  const uint32 dotMask = gfx.dotMask;
  /* stamp map repeated, or 24-bit range */
  const uint32 range = (mode & 0x01) ? dotMask : 0xffffff;
  const unsigned int stampShift = gfx.stampShift;
  const unsigned int mapShift = gfx.mapShift;
  const uint32 stampMax = (1 << stampShift) - 1;
  unsigned int run = 8;

  /* next trace vector, with address overflow */
  gfx.traceOff = (gfx.traceOff + 8) & 0x3fff8;

  while (width)
  {
    const unsigned int first = bufferIndex & 7;
    const unsigned int count = (width < 8 - first) ? width : 8 - first;
    unsigned int left = count;
    uint32 dots = 0;

    do
    {
      unsigned int n;
      uint32 stamp_data = 0, stamp_index = 0;

      xpos &= range;
      ypos &= range;

      /* dots in the same stamp: as many as the run before, or twice */
      n = (run < left) ? run : left;
      while ((n > 1) && (((xpos ^ (xpos + (n - 1) * xoffset)) | (ypos ^ (ypos + (n - 1) * yoffset))) >> stampShift))
        n >>= 1;
      run = n * 2;
      left -= n;

      /* 0 outside the stamp map and for stamp 0 */
      if (!((xpos | ypos) & ~dotMask))
      {
        /* read stamp map table data */
        stamp_data = map[(xpos >> stampShift) | ((ypos >> stampShift) << mapShift)];

        /* stamp generator base index                                     */
        /* sss ssssssss ccyyyxxx (16x16) or sss sssssscc ccyyyxxx (32x32) */
        /* with:  s = stamp number (1 stamp = 16x16 or 32x32 pixels)      */
        /*        c = cell offset  (0-3 for 16x16, 0-15 for 32x32)        */
        /*      yyy = line offset  (0-7)                                  */
        /*      xxx = pixel offset (0-7)                                  */
        stamp_index = (stamp_data & stamp_mask) << 8;
      }

      if (!stamp_index)
      {
        dots = (n == 8) ? 0 : dots << (n * 4);
        xpos += n * xoffset;
        ypos += n * yoffset;
      }
      else
      {
        const uint8 *const stamp = wram[stamp_index >> 18] + ((stamp_index >> 1) & 0x1ffff);
        uint32 x = xpos & stampMax, y = ypos & stampMax;
        int32 dx = xoffset, dy = yoffset;

        xpos += n * xoffset;
        ypos += n * yoffset;

        if (stamp_data & 0x8000) { x = stampMax - x; dx = -dx; }       /* HFLIP (always first) */
        if (stamp_data & 0x4000) { x = stampMax - x; dx = -dx; y = stampMax - y; dy = -dy; }  /* ROLL1 */
        if (stamp_data & 0x2000)                                       /* ROLL0 */
        {
          const uint32 x0 = x;
          const int32 dx0 = dx;
          x = stampMax - y; dx = -dy;
          y = x0; dy = dx0;
        }

        do
        {
          /* cells go down, then right */
          const uint32 col = x >> 11;
          const uint32 index = ((y >> 11) << 3) + (col & 7) + ((col >> 3) << (stampShift - 8));
          const uint32 pair = READ_BYTE(stamp, index >> 1);

          /* read pixel pair (2 pixels/byte), extract left or right pixel */
          dots = (dots << 4) | ((index & 1) ? (pair & 0x0f) : (pair >> 4));
          x += dx;
          y += dy;
        }
        while (--n);
      }
    }
    while (left);

    /* the dots to the image buffer */
    {
      const uint32 o = (bufferIndex >> 1) & 0x3fffc;
      uint32 *const out = (uint32 *)(wram[o >> 17] + (o & 0x1ffff));
      uint32 mask = ~(uint32)0;

      if (count != 8)
      {
        const unsigned int shift = (8 - first - count) * 4;
        dots <<= shift;
        mask = (((uint32)1 << (count * 4)) - 1) << shift;
      }

      /* priority mode */
      if (prio)
      {
        if (prio == 1) mask &= ~gfx_dots_set(GFX_DOTS(*out));   /* underwrite: non-zero pixels already there stay */
        else if (prio == 2) mask &= gfx_dots_set(dots);         /* overwrite: zero pixels are not written */
        else mask = 0;                                          /* invalid */
      }

      if (mask == ~(uint32)0)
        *out = GFX_DOTS(dots);
      else
      {
        dots = (dots ^ GFX_DOTS(*out)) & mask;
        *out ^= GFX_DOTS(dots);
      }
    }

    /* next cell: image buffer offset by one column */
    bufferIndex += count;
    if (first + count == 8) bufferIndex += gfx.bufferOffset - 1;
    width -= count;
  }
}

void gfx_start(unsigned int base, int cycles)
{
  uint32 mask;

  /* trace vector pointer */
  gfx.traceOff = (base << 2) & 0x3fff8;

  /* stamps & stamp map size */
  switch ((scd.regs[0x58>>1].byte.l >> 1) & 0x03)
  {
    case 0:
      gfx.dotMask = 0x07ffff;   /* 256x256 dots/map  */
      gfx.stampShift = 11 + 4;  /* 16x16 dots/stamps */
      gfx.mapShift = 4;         /* 16x16 stamps/map  */
      mask = 0x3fe00;           /* 512 bytes/table   */
      break;

    case 1:
      gfx.dotMask = 0x07ffff;   /* 256x256 dots/map  */
      gfx.stampShift = 11 + 5;  /* 32x32 dots/stamps */
      gfx.mapShift = 3;         /* 8x8 stamps/map    */
      mask = 0x3ff80;           /* 128 bytes/table   */
      break;

    case 2:
      gfx.dotMask = 0x7fffff;   /* 4096*4096 dots/map */
      gfx.stampShift = 11 + 4;  /* 16x16 dots/stamps  */
      gfx.mapShift = 8;         /* 256x256 stamps/map */
      mask = 0x20000;           /* 131072 bytes/table */
      break;

    case 3:
      gfx.dotMask = 0x7fffff;   /* 4096*4096 dots/map */
      gfx.stampShift = 11 + 5;  /* 32x32 dots/stamps  */
      gfx.mapShift = 7;         /* 128x128 stamps/map */
      mask = 0x38000;           /* 32768 bytes/table  */
      break;
  }

  /* stamp map table base address */
  gfx.mapOff = (scd.regs[0x5a>>1].w << 2) & mask;

  /* image buffer column offset (64 pixels/cell, minus 7 pixels to restart at cell beginning) */
  gfx.bufferOffset = (((scd.regs[0x5c>>1].byte.l & 0x1f) + 1) << 6) - 7;

  /* image buffer start index in dot units (2 pixels/byte) */
  gfx.bufferStart = (scd.regs[0x5e>>1].w << 3) & 0x7ffc0;

  /* add image buffer horizontal dot offset */
  gfx.bufferStart += (scd.regs[0x60>>1].byte.l & 0x3f);

  /* reset GFX chip cycle counter */
  gfx.cycles = cycles;

  /* update GFX chip timings (see AC3:Thunderhawk / Thunderstrike, Night Striker) */
  /* number of Word-RAM accesses per image buffer rendered line:                  */
  /*  . 4 initial read accesses (Xposition, Yposition, Xoffset and Yoffset)       */
  /*  . 2 read accesses per rendered pixels (stamp map + stamp pixel data)        */
  /*  . 1 read-modify-write access per group of 4 rendered pixels                 */
  /* each access (read or read-modify-write) takes 3 SUB-CPU cycles by default    */
  /* each access can be delayed by 1 to 3 CPU cycles in case of refresh or SUB-CPU access occuring on the same Word-RAM bank (not emulated) */
  /* reference: https://github.com/MiSTer-devel/MegaCD_MiSTer/blob/master/docs/mcd%20logs/graphics_operations_and_68k_wordram_access.jpg */
  /* TODO: figure what happen exactly when pixel offset is different from 0 */
  /*       for the moment, one additional read-modify-write access is assumed at the start if pixel offset is not aligned to 4 pixels */
  gfx.cyclesPerLine = SCD_MUL * 3 * /* GW_MCD */ (4 + 2 * (scd.regs[0x62>>1].w & 0x1ff) + (((scd.regs[0x62>>1].w & 0x1ff) + (scd.regs[0x60>>1].byte.l & 0x03) + 3) >> 2));

  /* start graphics operation */
  scd.regs[0x58>>1].byte.h = 0x80;
}

void gfx_update(int cycles)
{
  /* make sure Word-RAM is assigned to SUB-CPU in 2M mode */
  if ((scd.regs[0x02>>1].byte.l & 0x05) != 0x01)
  {
    /* synchronize GFX processing with SUB-CPU */
    cycles -= gfx.cycles;

    /* make sure SUB-CPU is ahead */
    if (cycles > 0)
    {
      /* number of lines to process */
      unsigned int lines = (cycles + gfx.cyclesPerLine - 1) / gfx.cyclesPerLine;

      /* check against remaining lines */
      if (lines < scd.regs[0x64>>1].byte.l)
      {
        /* update Vdot remaining size */
        scd.regs[0x64>>1].byte.l -= lines;

        /* update cycle counter */
        gfx.cycles += lines * gfx.cyclesPerLine;
      }
      else
      {
        /* process remaining lines */
        lines = scd.regs[0x64>>1].byte.l;

        /* clear Vdot remaining size */
        scd.regs[0x64>>1].byte.l = 0;

        /* update cycle counter */
        gfx.cycles += lines * gfx.cyclesPerLine;

        /* end of graphics operation */
        scd.regs[0x58>>1].byte.h = 0;
   
        /* (the reads counted until now are of another value) GW_MCD */
        s68k.poll.detected &= ~(1<<0x08);

        /* SUB-CPU idle on register $58 polling ? */
        if (s68k.stopped & (1<<0x08))
        {
          /* sync SUB-CPU with GFX chip (only if not already ahead) */
          if (s68k.cycles < gfx.cycles)
          {
            s68k.cycles = gfx.cycles;
          }

          /* restart SUB-CPU */
          s68k.stopped = 0;
#ifdef LOG_SCD
          error("s68k started from %d cycles\n", s68k.cycles);
#endif
        }

        /* level 1 interrupt enabled ? */
        if (scd.regs[0x32>>1].byte.l & 0x02)
        {
          /* trigger level 1 interrupt */
          scd.pending |= (1 << 1);

          /* update IRQ level */
          s68k_update_irq((scd.pending & scd.regs[0x32>>1].byte.l) >> 1);
        }
      }

      /* render lines */
      while (lines--)
      {
        /* process dots to image buffer */
        gfx_render(gfx.bufferStart, scd.regs[0x62>>1].w & 0x1ff);

        /* increment image buffer start index for next line (8 pixels/line) */
        gfx.bufferStart += 8;
      }
    }
  }
  else
  {
    /* GFX processing is halted */
    gfx.cycles = cycles;
  }
}
