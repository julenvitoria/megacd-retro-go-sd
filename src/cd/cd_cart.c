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

/* GW_MCD: GPGX emulates a ROM cartridge (Mode 1) or a backup RAM
 * cartridge in the cartridge port. Neither fits in the Game & Watch's
 * memory: the port is left empty (open bus) and the internal 8 KB backup RAM
 * holds the saves. */
void cd_cart_init(void)
{
  int i;

  scd.cartridge.boot = 0x00;
  scd.cartridge.id = 0;
  scd.cartridge.prot = 0;
  scd.cartridge.mask = 0;

  /* $400000-$7FFFFF: cartridge port, empty */
  for (i=0x40; i<0x80; i++)
  {
    m68k.memory_map[i].base    = NULL;
    m68k.memory_map[i].read8   = m68k_read_bus_8;
    m68k.memory_map[i].read16  = m68k_read_bus_16;
    m68k.memory_map[i].write8  = m68k_unused_8_w;
    m68k.memory_map[i].write16 = m68k_unused_16_w;
    zbank_memory_map[i].read   = zbank_unused_r;
    zbank_memory_map[i].write  = zbank_unused_w;
  }
}
