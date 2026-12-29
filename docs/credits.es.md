# Créditos

[English](credits.md) · [Volver al README](../README.es.md)

De quién es el trabajo que lleva este núcleo. Las licencias, una por una, están en [LICENSE](../LICENSE).

## El código

- [Genesis Plus GX](https://github.com/ekeeke/Genesis-Plus-GX), de Eke-Eke, a
  partir de Genesis Plus de Charles Mac Donald: todo el hardware del Mega-CD
  (`src/cd`).
- [Gwenesis](https://github.com/bzhxx/gwenesis), de bzhxx, con Sylver Bruneau
  (sylverb): la Mega Drive (`src/gwenesis`). Dentro lleva el Z80 de Marat
  Fayzullin, el YM2612 de Jarek Burczynski y Tatsuyuki Satoh (MAME) con el
  trabajo de Eke-Eke, y el SN76489 de Maxim.
- Musashi (`src/m68k`), de Karl Stenerud, con los cambios de Eke-Eke para
  Genesis Plus GX, en la versión adaptada para Gwenesis por bzhxx y Sylverb;
  su licencia está en [`src/m68k/readme.txt`](../src/m68k/readme.txt).
- blip_buf (`src/cd/blip_buf.c`), de Shay Green.
- SingleStepTests/680x0 de Thomas Harte y colaboradores (los datos de los
  tests no se incluyen; `make -C test68k data SST=...` los convierte).
- El SDK (`sdk/`) viene de retro-go-sd-templates de sylverb.

Gracias a pakiguy por probar el núcleo.
