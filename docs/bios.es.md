# La BIOS

[English](bios.md) · [Volver al README](../README.es.md)

Qué archivos poner, cuáles funcionan y qué hacer si algo falla.

## Los archivos

La BIOS va en `/bios/megacd/`, con estos nombres:
`bios_CD_U.bin` (EE. UU.), `bios_CD_E.bin` (Europa) y `bios_CD_J.bin`
(Japón). El core elige la de la región del disco; si no está, usa otra.
Al arrancar comprueba el archivo: si no es una BIOS de Mega-CD, lo dice y
vuelve al menú; si es una versión desconocida o modificada, avisa y sigue.

**Los juegos japoneses:** ninguna BIOS japonesa los arranca sola. Pulsa START
en el título; con las del modelo 1, luego un botón con la flecha sobre «CD-ROM».

## Cuál poner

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

## Sega CD E-BIOS

También funciona la [Sega CD E-BIOS](https://github.com/Electroanalog/SegaCD_E-BIOS) de
Electroanalog (v1.27 y v2.27), probada también en la consola. Su autor la hace sin bloqueo
de región: un solo archivo, como `bios_CD_U.bin`, arranca juegos americanos, europeos y
japoneses. Con ella los juegos europeos van a 60 Hz: para ellos es mejor una BIOS europea.

**Sus opciones en el menú.** Con ella, las Opciones del menú tienen cuatro más, para todos
los juegos:

| Opción | Qué hace |
|---|---|
| Arranque automático | Sí: el juego sale solo. No: la intro sigue hasta que pulses GAME |
| Nombre del disco | El nombre del disco, arriba en la intro |
| Música intro | No: la intro sin su música |
| Reproductor CD | Abre el reproductor de CD de la BIOS. Es un reinicio: guarda antes |

Para tener su intro el rato que quieras, quita **Arranque automático**; **Intro BIOS** en
bucle es para las demás BIOS y con esta no se usa. Las dos primeras son AUTORUN y DISC ID,
de la propia BIOS: si las cambias en la intro o en el reproductor, la intro vuelve a
empezar; si las cambias en un juego, esperan al siguiente arranque. La imagen y la música de
la intro se eligen en el reproductor, en OPTION, STARTUP SCREEN.

**Sus botones en la intro.** A, B y C son los del mando: en la consola, si no los has
cambiado, la A es B y la B es A ([los botones](options.es.md)).

| Botón | Una pulsación | Mantenido medio segundo |
|---|---|---|
| A | Reproductor de CD. Con el nombre del disco a la vista, solo lo quita | Enseña otra vez el nombre, con Nombre del disco en Sí |
| B | Reproductor de CD | Quita el sonido |
| C | Reproductor de CD | v1.27: expulsa el disco, y START lo vuelve a meter. v2.27: nada propio |
| START | El juego | |

Guarda sus opciones en `/data/megacd/ebios1.sram` (v1.27) y `ebios2.sram` (v2.27), aparte
de las partidas de los juegos, así que su pantalla DATA STORAGE no las cuenta.

## Si algo falla al cambiar de BIOS

| Qué pasa | Por qué | Qué hacer |
|---|---|---|
| Sale el reproductor de CD de la BIOS en vez del juego | La BIOS es de otra región: falta la del disco, o un archivo lleva el nombre de otra | Pon la de la región del disco: un aviso dice cuál |
| Un estado guardado no se carga | Se guardó con otra BIOS | Vuelve a poner aquella: un aviso dice cuál. Las partidas que guarda el propio juego (`.sram`) valen con todas |
| «No es una BIOS de Mega-CD» | No lo es, o tiene los bytes en otro orden, como las de MAME | Pásala por Game Prep |
| «BIOS desconocida o modificada» | No es ninguna de las de arriba | Si los juegos arrancan, vale; si no, cámbiala |

## No sirven

`340b4be4`, mal copiada, que no arranca; las de la Pioneer LaserActive
(`50cd3d23`, `3b10cf41`, `00eedb3a`, `474aaa44`), que no pasan de su pantalla; las de los
cartuchos Datel CDX Pro (`170ca9da`, `d640553e`, `e7f3a492`), y la modificada `7f7677cc`.
Las demás copias marcadas «[b]» (`b0519ed3`, `4a940d4a`, `9b1ffc6f`, `d344f125`,
`34d3cce1`) tienen dos bytes distintos y funcionan igual que la buena.
