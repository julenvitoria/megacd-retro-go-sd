# Mega-CD hardware

From [Genesis Plus GX](https://github.com/ekeeke/Genesis-Plus-GX) `core/cd_hw`
(commit `2499cd3`, 2026-11-11), by Eke-Eke: `scd.c`, `cdc.c`, `cdd.c`,
`gfx.c`, `pcm.c` and their headers keep GPGX's license (non-commercial
redistribution, source included; see the header of each file).
`blip_buf.c/h` is Shay Green's Blip_Buffer (LGPL 2.1), also from GPGX.

Changes are marked `GW_MCD`:

- `shared.h` stands in for GPGX's: types, clocks, and the few GPGX
  functions the CD code calls, on top of Gwenesis.
- Clocks: the sub 68000 counts x7 per cycle like the main one (both run on
  the same code, `cpu68k` or Musashi), so every SCD clock constant is
  scaled by 7/4 (`SCD_CLK`, `SCD_MUL`).
- `cd_cart.c`: no ROM or RAM cartridge in the cartridge port (an 8 MB
  buffer in GPGX).
- `cdd.c`: no MegaSD.
- `scd.c`: no bootable MD cartridge in savestates.

Ours: `mcd.c/h` (setup, frame, audio), `mcd_main.c` (the main CPU's
`$A120xx` registers and polling detection, from GPGX `mem68k.c`).
