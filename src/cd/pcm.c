/***************************************************************************************
 *  Genesis Plus
 *  PCM sound chip (315-5476A) (RF5C164 compatible)
 *
 *  Copyright (C) 2012-2023  Eke-Eke (Genesis Plus GX)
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

#define PCM_SCYCLES_RATIO (384 * SCD_MUL) /* GW_MCD */

#define pcm scd.pcm_hw

void pcm_init(double clock, int samplerate)
{
  /* PCM chip is running at original rate and is synchronized with SUB-CPU  */
  /* Chip output is resampled to desired rate using Blip Buffer. */
  blip_set_rates(snd.blips[1], clock / PCM_SCYCLES_RATIO, samplerate);
}

void pcm_reset(void)
{
  /* reset chip & clear external RAM (GW_MCD: the RAM is not in the struct) */
  uint8 *ram[16];
  memcpy(ram, pcm.ram, sizeof ram);
  memset(&pcm, 0, sizeof(pcm_t));
  memcpy(pcm.ram, ram, sizeof ram);
  for (int b = 0; b < 16; b++) memset(pcm.ram[b], 0, 0x1000);

  /* reset default bank */
  pcm.bank = pcm.ram[0];
  pcm.bank_n = 0;

  /* reset channels stereo panning */
  pcm.chan[0].pan = 0xff;
  pcm.chan[1].pan = 0xff;
  pcm.chan[2].pan = 0xff;
  pcm.chan[3].pan = 0xff;
  pcm.chan[4].pan = 0xff;
  pcm.chan[5].pan = 0xff;
  pcm.chan[6].pan = 0xff;
  pcm.chan[7].pan = 0xff;

  /* reset master clocks counter */
  pcm.cycles = 0;

  /* clear blip buffers */
  blip_clear(snd.blips[1]);
}

int pcm_context_save(uint8 *state)
{
  uint8 tmp8;
  int bufferptr = 0;

  tmp8 = pcm.bank_n;

  save_param(pcm.chan, sizeof(pcm.chan));
  save_param(pcm.out, sizeof(pcm.out));
  save_param(&tmp8, 1);
  save_param(&pcm.enabled, sizeof(pcm.enabled));
  save_param(&pcm.status, sizeof(pcm.status));
  save_param(&pcm.index, sizeof(pcm.index));
  for (int b = 0; b < 16; b++) { save_param(pcm.ram[b], 0x1000); }

  return bufferptr;
}

int pcm_context_load(uint8 *state)
{
  uint8 tmp8;
  int bufferptr = 0;

  load_param(pcm.chan, sizeof(pcm.chan));
  load_param(pcm.out, sizeof(pcm.out));

  load_param(&tmp8, 1);
  pcm.bank_n = tmp8 & 0x0f;
  pcm.bank = pcm.ram[pcm.bank_n];

  load_param(&pcm.enabled, sizeof(pcm.enabled));
  load_param(&pcm.status, sizeof(pcm.status));
  load_param(&pcm.index, sizeof(pcm.index));
  pcm.index &= 7;
  for (int b = 0; b < 16; b++) { load_param(pcm.ram[b], 0x1000); }

  return bufferptr;
}

void pcm_run(unsigned int length)
{
#ifdef LOG_PCM
  error("[%d][%d]run %d PCM samples (from %d)\n", v_counter, s68k.cycles, length, pcm.cycles);
#endif

  /* previous audio outputs */
  int prev_l = pcm.out[0];
  int prev_r = pcm.out[1];

  /* check if PCM chip is running */
  if (pcm.enabled)
  {
    /* GW_MCD: the same sums as GPGX, a channel at a time over a block of
       samples instead of eight channels at a time over a sample (half the
       time), and no step at all while no channel plays */
    enum { BLOCK = 64 };
    int mix[BLOCK][2], delta[BLOCK];

    for (unsigned int done = 0; done < length; )
    {
      int i, n = length - done < BLOCK ? (int)(length - done) : BLOCK;

      if (!pcm.status)
      {
        /* silence: one step, if anything */
        if (prev_l | prev_r) blip_add_delta_fast(snd.blips[1], done, -prev_l, -prev_r);
        prev_l = prev_r = 0;
        break;
      }

      memset(mix, 0, n * sizeof mix[0]);
      for (int j=0; j<8; j++)
      {
        /* check if channel is enabled */
        if (!(pcm.status & (1 << j))) continue;

        chan_t *c = &pcm.chan[j];
        uint32 addr = c->addr, fd = c->fd.w;
        int ml = c->env * (c->pan & 0x0F), mr = c->env * (c->pan >> 4);

        for (i=0; i<n; i++)
        {
          /* read from current WAVE RAM address */
          int data = PCM_RAM((addr >> 11) & 0xffff);

          /* loop data ? */
          if (data == 0xff)
          {
            /* reset WAVE RAM address and read again */
            addr = c->ls.w << 11;
            data = PCM_RAM(c->ls.w);

            /* infinite loop should not output any data */
            if (data == 0xff) break;    /* (nor the rest of the block) */
          }
          else
          {
            /* increment WAVE RAM address */
            addr += fd;
          }

          /* sign bit set: positive; ENV & stereo PAN (14.5 fixed point) */
          data = (data & 0x80) ? (data & 0x7f) : -data;
          mix[i][0] += (data * ml) >> 5;
          mix[i][1] += (data * mr) >> 5;
        }
        c->addr = addr;
      }

      for (i=0; i<n; i++)
      {
        int l = mix[i][0], r = mix[i][1];

        /* limiter */
        if (l < -32768) l = -32768;
        else if (l > 32767) l = 32767;
        if (r < -32768) r = -32768;
        else if (r > 32767) r = 32767;

        /* PCM output mixing level (0-100%) */
        if (config.pcm_volume != 100)
        {
          l = (l * config.pcm_volume) / 100;
          r = (r * config.pcm_volume) / 100;
        }

#ifdef BLIP_MONO
        int d = l - prev_l + r - prev_r + mcd_blip_rem[1];
        mcd_blip_rem[1] = d & 1;
        delta[i] = d >> 1;
#else
        blip_add_delta_fast(snd.blips[1], done + i, l-prev_l, r-prev_r);
#endif
        prev_l = l;
        prev_r = r;
      }
#ifdef BLIP_MONO
      blip_add_deltas_fast(snd.blips[1], done, delta, n);
#endif
      done += n;
    }

    /* save last audio outputs */
    pcm.out[0] = prev_l;
    pcm.out[1] = prev_r;
  }
  else
  {
    /* check if PCM output was not muted */
    if (prev_l | prev_r)
    {
      blip_add_delta_fast(snd.blips[1], 0, -prev_l, -prev_r);
      pcm.out[0] = 0;
      pcm.out[1] = 0;
    }
  }

  /* end of blip buffer frame */
  blip_end_frame(snd.blips[1], length);

  /* update PCM master clock counter */
  pcm.cycles += length * PCM_SCYCLES_RATIO;
}

void pcm_update(unsigned int samples)
{
  /* get number of internal clocks (samples) needed */
  unsigned int clocks = blip_clocks_needed(snd.blips[1], samples);

  /* run PCM chip */
  if (clocks > 0)
  {
    pcm_run(clocks);
  }

  /* reset PCM master clocks counter. GW_MCD: what a write at the end of the
     frame ran in excess counts in the next one; forgotten, it piled up in the
     buffer until it went past its end */
  pcm.cycles = blip_clocks_ahead(snd.blips[1], samples) * PCM_SCYCLES_RATIO;
}

void pcm_write(unsigned int address, unsigned char data, unsigned int cycles)
{
  /* synchronize PCM chip with CPU */
  int clocks = cycles - pcm.cycles;
  if (clocks > 0)
  {
    /* number of internal clocks (samples) to run */
    clocks = (clocks + PCM_SCYCLES_RATIO - 1) / PCM_SCYCLES_RATIO;
    pcm_run(clocks);
  }

#ifdef LOG_PCM
  error("[%d][%d]PCM write %x -> 0x%02x (%X)\n", v_counter, s68k.cycles, address, data, s68k.pc);
#endif

  /* external RAM is mapped to $1000-$1FFF */
  if (address >= 0x1000)
  {
    /* 4K bank access */
    pcm.bank[address & 0xfff] = data;
    return;
  }

  /* internal area si mapped to $0000-$0FFF */
  switch (address)
  {
    case 0x00: /* ENV register */
    {
      /* update channel ENV multiplier */
      pcm.chan[pcm.index].env = data;
      return;
    }

    case 0x01: /* PAN register */
    {
      /* update channel stereo panning value */
      pcm.chan[pcm.index].pan = data;
      return;
    }

    case 0x02: /* FD register (LSB) */
    {
      /* update channel WAVE RAM address increment LSB */
      pcm.chan[pcm.index].fd.byte.l = data;
      return;
    }

    case 0x03: /* FD register (MSB) */
    {
      /* update channel WAVE RAM address increment MSB */
      pcm.chan[pcm.index].fd.byte.h = data;
      return;
    }

    case 0x04: /* LS register (LSB) */
    {
      /* update channel WAVE RAM loop address LSB */
      pcm.chan[pcm.index].ls.byte.l = data;
      return;
    }

    case 0x05: /* LS register (MSB) */
    {
      /* update channel WAVE RAM loop address MSB */
      pcm.chan[pcm.index].ls.byte.h = data;
      return;
    }

    case 0x06: /* ST register */
    {
      /* update channel WAVE RAM start address (16.11 fixed point) */
      pcm.chan[pcm.index].st = data << (8 + 11);

      /* reload WAVE RAM address if channel is OFF */
      if (!(pcm.status & (1 << pcm.index)))
      {
        pcm.chan[pcm.index].addr = pcm.chan[pcm.index].st;
      }
      return;
    }

    case 0x07: /* CTRL register */
    {
      if (data & 0x40)
      {
        /* channel selection (0-7) */
        pcm.index = data & 0x07;
      }
      else
      {
        /* external RAM bank selection (16 x 4K) */
        pcm.bank_n = data & 0x0f;
        pcm.bank = pcm.ram[pcm.bank_n];
      }

      /* update PCM chip status (bit 7) */
      pcm.enabled = data & 0x80;
      return;
    }

    case 0x08: /* ON/OFF register */
    {
      /* update PCM channels status */
      pcm.status = ~data;

      /* reload WAVE RAM address pointers when channels are OFF */
      if (data & 0x01) pcm.chan[0].addr = pcm.chan[0].st;
      if (data & 0x02) pcm.chan[1].addr = pcm.chan[1].st;
      if (data & 0x04) pcm.chan[2].addr = pcm.chan[2].st;
      if (data & 0x08) pcm.chan[3].addr = pcm.chan[3].st;
      if (data & 0x10) pcm.chan[4].addr = pcm.chan[4].st;
      if (data & 0x20) pcm.chan[5].addr = pcm.chan[5].st;
      if (data & 0x40) pcm.chan[6].addr = pcm.chan[6].st;
      if (data & 0x80) pcm.chan[7].addr = pcm.chan[7].st;
      return;
    }

    default:
    {
      /* illegal access */
      return;
    }
  }
}

unsigned char pcm_read(unsigned int address, unsigned int cycles)
{
  /* synchronize PCM chip with SUB-CPU */
  int clocks = cycles - pcm.cycles;
  if (clocks > 0)
  {
    /* number of internal clocks (samples) to run */
    clocks = (clocks + PCM_SCYCLES_RATIO - 1) / PCM_SCYCLES_RATIO;
    pcm_run(clocks);
  }

#ifdef LOG_PCM
  error("[%d][%d]PCM read (%X)\n", v_counter, s68k.cycles, address, s68k.pc);
#endif

  /* external RAM (TODO: verify if possible to read, some docs claim it's not !) */
  if (address >= 0x1000)
  {
    /* 4K bank access */
    return pcm.bank[address & 0xfff];
  }

  /* read WAVE RAM address pointers */
  if ((address >= 0x10) && (address < 0x20))
  {
    int index = (address >> 1) & 0x07;

    if (address & 1)
    {
      return (pcm.chan[index].addr >> (11 + 8)) & 0xff;
    }
    else
    {
      return (pcm.chan[index].addr >> 11) & 0xff;
    }
  }

  /* illegal access */
  return 0xff;
}

void pcm_ram_dma_w(unsigned int length)
{
  /* CDC buffer source address */
  uint16 src_index = cdc.dac.w & 0x3fff;
  
  /* PCM-RAM destination address*/
  uint16 dst_index = (scd.regs[0x0a>>1].w << 2) & 0xfff;
  
  /* update DMA destination address */
  scd.regs[0x0a>>1].w += (length >> 2);

  /* update DMA source address */
  cdc.dac.w += length;

  /* DMA transfer */
  while (length--)
  {
    /* copy byte from CDC buffer to PCM RAM bank */
    pcm.bank[dst_index] = cdc.ram[src_index];

    /* increment CDC buffer source address */
    src_index = (src_index + 1) & 0x3fff;

    /* increment PCM-RAM destination address */
    dst_index = (dst_index + 1) & 0xfff;
  }
}

