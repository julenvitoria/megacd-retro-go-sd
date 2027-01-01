# Mega-CD para la Game & Watch (Retro-Go SD) — en obras

[English](README.md)

Core de Sega Mega-CD / Sega CD para Retro-Go SD. Ya ejecuta juegos, pero
sigue en obras: mira [lo que falta](#qué-falta).

**Índice:** [Cómo se usa](#cómo-se-usa) · [Qué BIOS poner](#qué-bios-poner) ·
[Guías](#guías) · [Velocidad](#velocidad) · [Qué falta](#qué-falta) ·
[Créditos](#créditos) · [Licencia](#licencia)

## Cómo se usa

1. **El core:** pon `megacd.bin`, de la
   [última versión](https://github.com/julenvitoria/megacd-retro-go-sd/releases/latest),
   en `/cores/`.
2. **La BIOS:** pon una por región en `/bios/megacd/`
   ([cuál](#qué-bios-poner)).
3. **Los juegos:** ponlos en `/roms/megacd/`, en `.cue` con sus archivos o en un
   `.chd` hecho con bloques pequeños ([cómo](docs/games.es.md)).

| Botón | Qué hace |
|---|---|
| B / A | A / B del mando |
| GAME | START |
| START (consola de Zelda) o PAUSE/SET (consola de Mario) | C |

Los juegos japoneses esperan a que pulses START en el título. **Borrar desde Retro-Go un
juego que tiene su propia carpeta borra la carpeta entera.**

## Qué BIOS poner

El núcleo usa la BIOS de la región de cada disco. Estas son las que antes arrancan:

| Archivo | BIOS | CRC32 |
|---|---|---|
| `bios_CD_U.bin` (EE. UU.) | Sega CDX 2.21 | `d48c44b5` |
| `bios_CD_E.bin` (Europa) | Multi-Mega 2.21 | `aacb851e` |
| `bios_CD_J.bin` (Japón) | Modelo 2 2.00 | `dd6cc972` |

También funciona la [Sega CD E-BIOS](docs/bios.es.md#sega-cd-e-bios), con sus propias
opciones en el menú: un solo archivo, como `bios_CD_U.bin`, vale para los discos de las tres
regiones. Si además hay un `bios_CD_E.bin` o un `bios_CD_J.bin`, los discos de esa región
usan ese.

También funcionan muchas otras, y a los juegos les da igual cuál. La página
[Game Prep](https://julenvitoria.github.io/game-prep-retro-go-sd/#mcdbios) dice cuáles son
las tuyas y te las guarda con su nombre. La lista entera, las que no sirven y qué hacer si
algo falla: [La BIOS](docs/bios.es.md).

## Guías

| Página | Qué trae |
|---|---|
| [La BIOS](docs/bios.es.md) | Cuáles funcionan, cuánto tardan, la E-BIOS y problemas |
| [Los juegos](docs/games.es.md) | Carpetas, cómo hacer un `.chd`, juegos de varios discos |
| [Guardar la partida](docs/saves.es.md) | Las partidas del propio juego, el cartucho de memoria, los estados de Retro-Go |
| [Botones y opciones](docs/options.es.md) | Los botones, el filtro de siseo, la intro de la BIOS |
| [Detalles técnicos](docs/technical.es.md) | El 68000 en ensamblador, las pruebas, las herramientas |

## Velocidad

Medida en la consola mientras se juega, con el sonido puesto: Sonic CD, Final
Fight CD, SoulStar, Silpheed, AH-3 Thunderstrike y Battlecorps van a toda
velocidad y se dibujan todas las imágenes. En las fases del coche de Batman
Returns, lo más pesado que se ha probado, a veces 1 de cada 100 se queda sin
dibujar; la velocidad no cambia. De cada juego solo se ha probado una parte.

## Qué falta

- El mando de 6 botones, el segundo mando y los CD+G.

## Créditos

Este núcleo está hecho sobre [Genesis Plus GX](https://github.com/ekeeke/Genesis-Plus-GX),
de Eke-Eke, [Gwenesis](https://github.com/bzhxx/gwenesis), de bzhxx con Sylver Bruneau
(sylverb), y Musashi, de Karl Stenerud. Todos los demás están en
[Créditos](docs/credits.es.md).

Gracias a pakiguy por probar el núcleo.

## Licencia

**Se puede compartir libremente, pero no vender ni usar comercialmente.** No se incluye
ninguna BIOS ni ningún juego: usa los tuyos.

Este núcleo junta código con licencias distintas, una por una en
[LICENSE](LICENSE). Algunas piezas imprescindibles (el hardware del Mega-CD de
Genesis Plus GX, los emuladores del Z80 y del YM2612, Musashi 3.x) solo permiten
usos no comerciales, y una versión modificada tiene que ir con todo su código
fuente. El código propio de este proyecto es MIT. Cada versión publicada lleva las
licencias en un fichero y el código fuente completo.

Mega-CD, Sega CD y Mega Drive son marcas de Sega. Este proyecto no tiene nada
que ver con Sega.
