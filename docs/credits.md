# Credits

[Español](credits.es.md) · [Back to the README](../README.md)

Whose work this core is made of. The licences, one by one, are in [LICENSE](../LICENSE).

## The code

- [Genesis Plus GX](https://github.com/ekeeke/Genesis-Plus-GX), by Eke-Eke,
  from Charles Mac Donald's Genesis Plus: all the Mega-CD hardware (`src/cd`).
- [Gwenesis](https://github.com/bzhxx/gwenesis), by bzhxx, with Sylver Bruneau
  (sylverb): the Mega Drive (`src/gwenesis`). Inside it, the Z80 by Marat
  Fayzullin, the YM2612 by Jarek Burczynski and Tatsuyuki Satoh (MAME) with
  Eke-Eke's work, and the SN76489 by Maxim.
- Musashi (`src/m68k`), by Karl Stenerud, with Eke-Eke's changes for Genesis
  Plus GX, in the version adapted for Gwenesis by bzhxx and Sylverb; see
  [`src/m68k/readme.txt`](../src/m68k/readme.txt) for its licence.
- blip_buf (`src/cd/blip_buf.c`), by Shay Green.
- SingleStepTests/680x0 by Thomas Harte and contributors (the test data is
  not included; `make -C test68k data SST=...` converts it).
- The SDK (`sdk/`) comes from sylverb's retro-go-sd-templates.

Thanks to pakiguy for testing the core.
