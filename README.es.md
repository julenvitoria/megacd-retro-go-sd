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
  OGG. Cada juego puede ir en su carpeta: si dentro hay un `.cue`, la lista
  enseña el juego y no la carpeta (hace falta Retro-Go v2.0.0). Pon un solo
  `.cue` en cada una: de varios, la v2.0.0 solo enseña uno. **Borrar un juego
  así desde Retro-Go borra su carpeta**, con todo lo que haya dentro.
- **Los botones:** B es la A del mando, A es la B y GAME es START. La C es
  START en la consola de Zelda y PAUSE/SET en la de Mario, donde el menú se
  abre con TIME. «Teclas: A-B-C», en las opciones del menú, los cambia para
  todos los juegos.
- **Los juegos japoneses:** ninguna BIOS japonesa los arranca sola. Pulsa START
  en el título; con las del modelo 1, luego un botón con la flecha sobre «CD-ROM».

### Qué BIOS poner

El núcleo usa la BIOS de la región de cada disco, así que hace falta una por región. El
CRC32 dice cuál es cada archivo: el nombre que traiga puede estar mal. La página
[Game Prep](https://julenvitoria.github.io/game-prep-retro-go-sd/#mcdbios) comprueba las
tuyas en el navegador, dice cuál es cada una y te las guarda con su nombre.

| Archivo | La que antes arranca | También funcionan |
|---|---|---|
| `bios_CD_U.bin` (EE. UU.) | **Sega CDX 2.21** `d48c44b5`: 10 s | 19 s: modelo 1 1.10 `c6d10268`, modelo 2 2.00 `9f6f6276` y 2.11 `2e49d72c`. 11 s, con START en el título: JVC X'Eye 2.00 `290f8e33` |
| `bios_CD_E.bin` (Europa) | **Multi-Mega 2.21** `aacb851e`: 12 s | 23 s: modelo 1 1.00 `529ac15a`, modelo 2 2.00 `0507b590` y `4d5cb8da` |
| `bios_CD_J.bin` (Japón) | **Modelo 2 2.00** `dd6cc972`: 8 s, si pulsas START en cuanto sale el título | Lo mismo: WonderMega M2 2.00 `2b19972f`, Aiwa CSD-GM1 2.11 `8052c7a0`. 9 s y un paso más: modelo 1 1.00 `9d2da8f2` (y `9bce40b2`, `f18dde5b`, `2ea250c0`, `550f30bb`) y 1.11 `4be18ff6`, WonderMega 1.00 `d21fe71d` |

**A los juegos les da igual cuál:** solo cambia lo que tardan en arrancar (los segundos
son los de la consola). En un PC, 22 discos han jugado solos 10 minutos o más con cada una
de las BIOS principales de su región (modelo 1, modelo 2, CDX y Multi-Mega), y «Final
Fight» entero con cinco, sin un cuelgue; con las demás, dos o tres juegos durante dos
minutos. Las tres en negrita están probadas además en la consola.

También funciona la [Sega CD E-BIOS](https://github.com/Electroanalog/SegaCD_E-BIOS) de
Electroanalog (v1.27 y v2.27), probada solo en emulador. El núcleo avisa de que no conoce
esa BIOS: pulsa A. Con ella los juegos europeos van a 60 Hz: para ellos es mejor una
BIOS europea.

**Si algo falla al cambiar de BIOS:**

| Qué pasa | Por qué | Qué hacer |
|---|---|---|
| Sale el reproductor de CD de la BIOS en vez del juego | La BIOS es de otra región: falta la del disco, o un archivo lleva el nombre de otra | Pon la de la región del disco: un aviso dice cuál |
| Un estado guardado no se carga | Se guardó con otra BIOS | Vuelve a poner aquella: un aviso dice cuál. Las partidas que guarda el propio juego (`.sram`) valen con todas |
| «No es una BIOS de Mega-CD» | No lo es, o tiene los bytes en otro orden, como las de MAME | Pásala por Game Prep |
| «BIOS desconocida o modificada» | No es ninguna de las de arriba | Si los juegos arrancan, vale; si no, cámbiala |

**No sirven:** `340b4be4`, mal copiada, que no arranca; las de la Pioneer LaserActive
(`50cd3d23`, `3b10cf41`, `00eedb3a`, `474aaa44`), que no pasan de su pantalla; las de los
cartuchos Datel CDX Pro (`170ca9da`, `d640553e`, `e7f3a492`), y la modificada `7f7677cc`.
Las demás copias marcadas «[b]» (`b0519ed3`, `4a940d4a`, `9b1ffc6f`, `d344f125`,
`34d3cce1`) tienen dos bytes distintos y funcionan igual que la buena.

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

### La intro de la BIOS

Lo que sale antes del juego es de la propia BIOS, y cada una tarda lo suyo: las de la
CDX y la Multi-Mega pasan al juego en cuanto reconocen el disco, un segundo o dos
después de que salga su imagen; las demás americanas y europeas, unos diez segundos
más tarde, y las japonesas esperan a que pulses START. **Intro BIOS**, en las Opciones
del menú, puede dejarla además **en bucle**, con su imagen y su música, como hace una
consola sin disco. Cualquier botón apaga y enciende entonces la consola con el disco
puesto, y el juego sale solo en unos diez segundos. Vale desde el siguiente arranque o
**Reset**, y lo que elijas se guarda para todos los juegos.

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

También valen los dos en la misma carpeta, pero Retro-Go v2.0.0 solo enseña uno en la lista. El número es de una cifra (1 a 9).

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

- [Genesis Plus GX](https://github.com/ekeeke/Genesis-Plus-GX), de Eke-Eke, a
  partir de Genesis Plus de Charles Mac Donald: todo el hardware del Mega-CD
  (`src/cd`).
- [Gwenesis](https://github.com/bzhxx/gwenesis), de bzhxx, con Sylver Bruneau
  (sylverb): la Mega Drive (`src/gwenesis`). Dentro lleva el Z80 de Marat
  Fayzullin, el YM2612 de Jarek Burczynski y Tatsuyuki Satoh (MAME) con el
  trabajo de Eke-Eke, y el SN76489 de Maxim.
- Musashi (`src/m68k`), de Karl Stenerud, con los cambios de Eke-Eke para
  Genesis Plus GX, en la versión adaptada para Gwenesis por bzhxx y Sylverb;
  su licencia está en `src/m68k/readme.txt`.
- blip_buf (`src/cd/blip_buf.c`), de Shay Green.
- SingleStepTests/680x0 de Thomas Harte y colaboradores (los datos de los
  tests no se incluyen; `make -C test68k data SST=...` los convierte).
- El SDK (`sdk/`) viene de retro-go-sd-templates de sylverb.

Gracias a pakiguy por probar el núcleo.

## Licencia

Este núcleo junta código con licencias distintas, una por una en
[LICENSE](LICENSE). Algunas piezas imprescindibles (el hardware del Mega-CD de
Genesis Plus GX, los emuladores del Z80 y del YM2612, Musashi 3.x) solo permiten
usos no comerciales: el conjunto se puede compartir libremente pero no vender ni
usar comercialmente, y una versión modificada tiene que ir con todo su código
fuente. El código propio de este proyecto es MIT. No se incluye ninguna BIOS ni
ningún juego: usa los tuyos. Cada versión publicada lleva las licencias en un
fichero y el código fuente completo.

Mega-CD, Sega CD y Mega Drive son marcas de Sega. Este proyecto no tiene nada
que ver con Sega.
