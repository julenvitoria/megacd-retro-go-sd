# Mega-CD for the Game & Watch (Retro-Go SD) — work in progress

[Español](README.es.md)

Groundwork for a Sega Mega-CD core for Retro-Go SD. Nothing here plays
Mega-CD games yet.

## What is here

- **A 68000 in Thumb-2 assembly** (`tools/gen68k.py`, `src/cpu68k/`), the
  Mega-CD needs two of them. A Python generator writes the core; the
  opcodes it does not run natively go to Musashi, so it is complete from
  the start. On the console, a test loop ran at 110 emulated MHz against
  30 for Musashi. The handlers that go to ITCM are chosen from what the
  games run (`tools/hot68k.py` -> `tools/hot68k.txt`), and the jump table has
  two levels and is there too; the rest runs from external flash.
- **A test harness** (`test68k/`) that runs the million
  [SingleStepTests/680x0](https://github.com/SingleStepTests/680x0) tests
  on QEMU's Cortex-M7 (the one in gwemu) in about 15 seconds.
- **A feasibility study** (`docs/viabilidad.md`, in Spanish): memory and
  speed measured on the console with a probe homebrew (`src/main.c`,
  `make`).
- **gwemu helpers** (`tools/`): a FAT32 image builder, a Retro-Go `/CONFIG`
  writer to start a file at boot, and a hand-assembled Mega Drive smoke-test
  ROM (`tools/mdsmoke.py`).

The 68000 is being tried first in the Mega Drive core:
[julenvitoria/gwenesis-retro-go-sd](https://github.com/julenvitoria/gwenesis-retro-go-sd),
branch `cpu68k` (it copies `src/cpu68k` with `src/cpu68k/sync_from_megacd.sh`).

## Credits

- Musashi (`src/m68k`), by Karl Stenerud, in the version adapted for
  Gwenesis by bzhxx and Sylverb; see `src/m68k/readme.txt` for its licence.
- SingleStepTests/680x0 by Thomas Harte and contributors (the test data is
  not included; `make -C test68k data SST=...` converts it).
- The SDK (`sdk/`) comes from sylverb's retro-go-sd-templates.
