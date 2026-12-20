# Mega-CD para la Game & Watch (Retro-Go SD) — en obras

[English](README.md)

Core de Sega Mega-CD / Sega CD para Retro-Go SD. Ya ejecuta juegos, pero
sigue en obras: mira lo que falta más abajo.

## Cómo se usa

- **El core:** `megacd.bin` en `/cores/`.
- **La BIOS:** en `/bios/megacd/`, con estos nombres:
  `bios_CD_U.bin` (EE. UU.), `bios_CD_E.bin` (Europa) y `bios_CD_J.bin`
  (Japón). El core elige la de la región del disco; si no está, usa otra.
  Al arrancar comprueba el archivo: si no es una BIOS de Mega-CD, lo dice y
  vuelve al menú; si es una versión desconocida o modificada, avisa y sigue.
- **Los juegos:** en `/roms/megacd/`, en `.cue` con sus `.bin` o `.iso` y la
  música en `.wav` o `.bin`, sin comprimir, o en `.chd` (más abajo). Ni MP3 ni
  OGG. Cada juego puede ir en su carpeta.
- **Los botones:** B es la A del mando, A es la B y GAME es START. La C es
  START en la consola de Zelda y PAUSE/SET en la de Mario, donde el menú se
  abre con TIME. «Teclas: A-B-C», en las opciones del menú, los cambia para
  todos los juegos.
- **Los juegos japoneses:** la BIOS japonesa 1.00 no los arranca sola. Pulsa
  START en el título y luego un botón con la flecha sobre «CD-ROM».

### CHD

Un `.chd` es el disco entero en un solo archivo, más o menos la mitad de grande.
La consola no tiene memoria para los normales: hay que hacerlos con bloques
pequeños. La página
[G&W Game Prep](https://julenvitoria.github.io/game-prep-retro-go-sd/) los hace
en el navegador, sin instalar nada, a partir del `.cue` con todos sus archivos o
de un `.zip` o `.7z` con ellos (ahí la música puede ir en MP3). O con `chdman`,

    chdman createcd -hs 4896 -c cdzl,cdfl -i "Juego.cue" -o "Juego.chd"

y los que estén hechos de otra forma se rehacen: `chdman extractcd` devuelve el
`.cue` y el `.bin`, y después la línea de arriba. `chdman` viene con MAME
(`mame-tools` en Debian y Ubuntu). Con bloques pequeños el archivo crece muy
poco. `-c cdzl,cdfl` deja fuera LZMA: también funciona, pero es lento (Silpheed
pierde entonces hasta 6 imágenes de cada 100 en algunos sitios), y sin él el
archivo crece un 3 %. `cdzs` (Zstandard) no se lee. Las partidas se guardan con
el nombre del archivo y su extensión: las de `Juego.cue` (`Juego.cue.sram`) hay
que renombrarlas a `Juego.chd.sram`.

### Las partidas guardadas

Lo que el juego guarda en la memoria del Mega-CD se conserva en
`/data/megacd/`, en un archivo `.sram` de 8 KB por juego (el mismo para todos sus
discos). Se escribe un segundo después de que el juego guarde: espera ese segundo
antes de apagar.

### El filtro de siseo

El chip de sonido del Mega-CD para voces y música grabada (el chip PCM) lleva un
siseo débil que el altavoz de esta consola hace notar: un «shhh» constante en
juegos como Mighty Morphin Power Rangers. **Filtro siseo**, en las Opciones del
menú, lo quita; está puesto si no lo quitas, y lo que elijas vale para todos los
juegos.

### El cartucho de memoria

Algunos juegos necesitan el cartucho de memoria del Mega-CD para guardar (Nobunaga
no Yabou: Haouden). Abre el menú, entra en Opciones, elige **Cartucho RAM** y luego
**Reset**. Cada juego tiene el suyo: un archivo de 128 KB que acaba en `.cart`, junto
a su `.sram`, ya formateado. La pantalla de memoria de la BIOS también puede copiar
las partidas a él y al revés.

Elegir otra vez la opción lo quita sin borrarlo (el archivo pasa a acabar en
`.cart.off`), y otra más lo vuelve a poner. También vale un cartucho de 8 a 512 KB de
otro emulador si le das ese nombre.

### Los estados de Retro-Go

«Guardar y Continuar», «Guardar y Salir» y «Volver a Cargar Guardado» guardan y
recuperan la partida en el punto exacto. Cada estado ocupa 1 MB y tarda unos 4
segundos en escribirse; cargarlo, menos de uno.

- Un estado solo vale con la BIOS con la que se guardó.
- Si se guardó con otro disco puesto, el core pone ese disco.
- Cargar un estado no toca las partidas guardadas del Mega-CD (el `.sram`).

### Juegos de varios discos

Cuando el juego pida otro disco, abre el menú con PAUSE/SET, entra en
Opciones y elige **Cambiar disco**: el número de la derecha es el disco que va a
entrar. Cierra el menú, espera un par de segundos (la bandeja se abre y se
cierra) y pulsa lo que pida el juego.

La opción solo sale si el core encuentra el otro disco. Para eso los nombres
tienen que ser **iguales salvo el número**, que va detrás de `Disc`, `Disk` o
`CD`:

```
/roms/megacd/Night Trap Disc 1/Night Trap Disc 1.cue
/roms/megacd/Night Trap Disc 2/Night Trap Disc 2.cue
```

También valen los dos en la misma carpeta. El número es de una cifra (1 a 9).

## Qué falta

- El mando de 6 botones, el segundo mando y los CD+G.

## Velocidad

Medida en la consola mientras se juega, con el sonido puesto: Sonic CD, Final
Fight CD, SoulStar, Silpheed, AH-3 Thunderstrike y Battlecorps van a toda
velocidad y se dibujan todas las imágenes. En las fases del coche de Batman
Returns, lo más pesado que se ha probado, a veces 1 de cada 100 se queda sin
dibujar; la velocidad no cambia. De cada juego solo se ha probado una parte.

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

## Licencia

Este núcleo junta código con licencias distintas, una por una en
[LICENSE](LICENSE). Algunas piezas imprescindibles (el hardware del Mega-CD de
Genesis Plus GX, los emuladores del Z80 y del YM2612, Musashi 3.x) solo permiten
usos no comerciales: el conjunto se puede compartir libremente pero no vender ni
usar comercialmente, y una versión modificada tiene que ir con todo su código
fuente. El código propio de este proyecto es MIT. No se incluye ninguna BIOS ni
ningún juego: usa los tuyos.
