# Mega-CD para la Game & Watch (Retro-Go SD) — en obras

[English](README.md)

Trabajo previo para un core de Sega Mega-CD en Retro-Go SD. Todavía no
ejecuta juegos de Mega-CD.

## Qué hay

- **Un 68000 en ensamblador Thumb-2** (`tools/gen68k.py`, `src/cpu68k/`): el
  Mega-CD lleva dos. Un generador en Python escribe el núcleo; las
  instrucciones que no hace él las hace Musashi, así que está completo desde
  el principio. En la consola, un bucle de prueba fue a 110 MHz emulados
  frente a 30 con Musashi. Los manejadores que van a la ITCM se eligen con lo
  que ejecutan los juegos (`tools/hot68k.py` -> `tools/hot68k.txt`), y la
  tabla de saltos tiene dos niveles y también está ahí; lo demás se ejecuta
  desde la flash externa.
- **Un banco de pruebas** (`test68k/`) que pasa el millón de tests de
  [SingleStepTests/680x0](https://github.com/SingleStepTests/680x0) en el
  Cortex-M7 de QEMU (el que trae gwemu) en unos 15 segundos.
- **Un estudio de viabilidad** (`docs/viabilidad.md`): memoria y velocidad
  medidas en la consola con una homebrew de prueba (`src/main.c`, `make`).
- **Herramientas para gwemu** (`tools/`): imagen FAT32, `/CONFIG` de
  Retro-Go para arrancar un archivo al encender y una ROM mínima de Mega
  Drive montada a mano (`tools/mdsmoke.py`).

El 68000 se está probando primero en el core de Mega Drive:
[julenvitoria/gwenesis-retro-go-sd](https://github.com/julenvitoria/gwenesis-retro-go-sd),
rama `cpu68k` (copia `src/cpu68k` con `src/cpu68k/sync_from_megacd.sh`).

## Créditos

- Musashi (`src/m68k`), de Karl Stenerud, en la versión adaptada para
  Gwenesis por bzhxx y Sylverb; su licencia está en `src/m68k/readme.txt`.
- SingleStepTests/680x0 de Thomas Harte y colaboradores (los datos de los
  tests no se incluyen; `make -C test68k data SST=...` los convierte).
- El SDK (`sdk/`) viene de retro-go-sd-templates de sylverb.
