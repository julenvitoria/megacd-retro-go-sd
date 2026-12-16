/***************************************************************************************
 *  Genesis Plus
 *  CD compatible ROM/RAM cartridge support
 *
 *  Copyright (C) 2012-2021 Eke-Eke (Genesis Plus GX)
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

/* GW_MCD: GPGX emulates a ROM cartridge (Mode 1, dropped: no room) or a backup
 * RAM cartridge in the cartridge port. Here the second is a file, as GPGX's
 * frontends save it (8 to 512 KB; the Mega-CD's own has 128): it stays on the
 * card, 512 bytes of it at a time in memory. With no file the port is empty
 * (open bus) and the internal 8 KB backup RAM holds the saves. */
#include <stdio.h>
#define PAGE 512

static const char *cart_path;
static uint8 page[PAGE];
static int page_n = -1;                       /* the one in memory */
static uint8 page_written;                    /* frames left until it goes to the file */

static FILE *page_file(const char *mode)
{
  FILE *f = fopen(cart_path, mode);
  if (f && !fseek(f, (long)page_n * PAGE, SEEK_SET)) return f;
  if (f) fclose(f);
  return NULL;
}

int cd_cart_flush(void)
{
  FILE *f;
  int ok;
  if (!page_written) return 1;
  f = page_file("r+b");
  ok = f && fwrite(page, 1, PAGE, f) == PAGE;
  if (f && fclose(f)) ok = 0;
  page_written = ok ? 0 : 255;                /* again in four seconds */
  if (!ok) printf("MEGACD: cartridge: NOT WRITTEN\n");
  return ok;
}

void cd_cart_frame(void)
{
  if (page_written == 1) cd_cart_flush();
  else if (page_written) page_written--;
}

static uint8 *cart_byte(unsigned int address)
{
  unsigned int at = (address >> 1) & scd.cartridge.mask;
  if ((int)(at / PAGE) != page_n)
  {
    FILE *f;
    cd_cart_flush();
    page_written = 0;
    page_n = at / PAGE;
    f = page_file("rb");
    if (!f || fread(page, 1, PAGE, f) != PAGE) memset(page, 0xff, PAGE);
    if (f) fclose(f);
  }
  return &page[at % PAGE];
}

/* $400001: the size, 8 KB << id */
static unsigned int cart_id_read8(unsigned int address)
{
  return (address & 1) ? scd.cartridge.id : m68k_read_bus_8(address);
}

static unsigned int cart_id_read16(unsigned int address)
{
  return scd.cartridge.id;
}

/* $600001-$6FFFFF: the RAM, in the odd bytes */
static unsigned int cart_ram_read8(unsigned int address)
{
  return (address & 1) ? *cart_byte(address) : m68k_read_bus_8(address);
}

static unsigned int cart_ram_read16(unsigned int address)
{
  return *cart_byte(address);
}

static void cart_ram_write16(unsigned int address, unsigned int data)
{
  uint8 *at;
  if (!scd.cartridge.prot) return;
  at = cart_byte(address);
  if (*at == (uint8)data) return;
  *at = data;
  page_written = 60;
}

static void cart_ram_write8(unsigned int address, unsigned int data)
{
  if (address & 1) cart_ram_write16(address, data);
}

/* $7FFFFF: bit 0 = it can be written */
static unsigned int cart_prot_read8(unsigned int address)
{
  return (address & 1) ? scd.cartridge.prot : m68k_read_bus_8(address);
}

static unsigned int cart_prot_read16(unsigned int address)
{
  return scd.cartridge.prot;
}

static void cart_prot_write16(unsigned int address, unsigned int data)
{
  scd.cartridge.prot = data & 1;
}

static void cart_prot_write8(unsigned int address, unsigned int data)
{
  if (address & 1) scd.cartridge.prot = data & 1;
}

/* the file of the cartridge, or NULL. Before mcd_init(), or at any time and
 * then a reset. The name is kept: not a copy. */
int cd_cart_plug(const char *path)
{
  FILE *f;
  long size = 0;
  int id = 0;
  cd_cart_flush();
  page_n = -1;
  page_written = 0;
  cart_path = path;
  scd.cartridge.mask = 0;
  scd.cartridge.id = 0;
  if (path && (f = fopen(path, "rb")))
  {
    if (!fseek(f, 0, SEEK_END)) size = ftell(f);
    fclose(f);
    while (id < 6 && (0x2000L << id) < size) id++;
    if ((0x2000L << id) == size)
    {
      scd.cartridge.id = id;
      scd.cartridge.mask = size - 1;
    }
  }
  return scd.cartridge.mask != 0;
}

/* a new one, formatted: 128 KB */
int cd_cart_make(const char *path)
{
  uint8 part[PAGE];
  int n, ok;
  FILE *f;
  f = fopen(path, "wb");
  if (!f) return 0;
  memset(part, 0, PAGE);
  for (n = 0, ok = 1; n < 0x20000 / PAGE && ok; n++)
  {
    if (n == 0x20000 / PAGE - 1) mcd_bram_format(part + PAGE - 0x40, 0x20000);
    ok = fwrite(part, 1, PAGE, f) == PAGE;
  }
  if (fclose(f)) ok = 0;
  if (!ok) remove(path);
  return ok;
}

static void cart_map(int from, int to, unsigned int (*read8)(unsigned int), unsigned int (*read16)(unsigned int),
                     void (*write8)(unsigned int, unsigned int), void (*write16)(unsigned int, unsigned int))
{
  for (; from < to; from++)
  {
    m68k.memory_map[from].base    = NULL;
    m68k.memory_map[from].read8   = read8;
    m68k.memory_map[from].read16  = read16;
    m68k.memory_map[from].write8  = write8;
    m68k.memory_map[from].write16 = write16;
    zbank_memory_map[from].read   = zbank_unused_r;
    zbank_memory_map[from].write  = zbank_unused_w;
  }
}

void cd_cart_init(void)
{
  scd.cartridge.boot = 0x00;
  scd.cartridge.prot = 0;

  /* $400000-$7FFFFF: cartridge port */
  cart_map(0x40, 0x80, m68k_read_bus_8, m68k_read_bus_16, m68k_unused_8_w, m68k_unused_16_w);
  if (!scd.cartridge.mask) return;
  cart_map(0x40, 0x50, cart_id_read8, cart_id_read16, m68k_unused_8_w, m68k_unused_16_w);
  cart_map(0x60, 0x70, cart_ram_read8, cart_ram_read16, cart_ram_write8, cart_ram_write16);
  cart_map(0x70, 0x80, cart_prot_read8, cart_prot_read16, cart_prot_write8, cart_prot_write16);
}
