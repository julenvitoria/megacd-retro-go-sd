# Mega-CD en la Game & Watch: estudio de viabilidad

Antes de escribir un emulador, dos preguntas: ¿cabe en la memoria? ¿da la
velocidad? `McdProbe.bin` (una homebrew de Retro-Go SD) mide las dos.

## Lo que necesita el Mega-CD

| Memoria | Tamaño | Notas |
|---|---:|---|
| RAM de programa (PRG-RAM) | 512 KB | la del 68000 secundario |
| Word RAM | 256 KB | de una pieza: hay código que cruza de una mitad a la otra (Sol-Feace) |
| RAM de ondas del PCM (RF5C164) | 64 KB | se ve por ventanas de 4 KB: puede ir troceada |
| RAM del 68000 principal (Mega Drive) | 64 KB | |
| VRAM | 64 KB | |
| RAM del Z80, CRAM, VSRAM, búfer del CDC… | ~25 KB | |
| **Total** | **~985 KB** | tiene que ser RAM: se escribe sin parar |
| BIOS del Mega-CD | 128 KB | solo lectura: puede ir en la flash externa |

Velocidad: el 68000 principal a 7,67 MHz y el secundario a 12,5 MHz, a la vez,
más el VDP, el YM2612, el PSG, el PCM, el chip de gráficos (giro y escalado)
y el lector.

## Memoria (medida en gwemu con el firmware de sylverb, `external_cores` ed03218)

| Zona | KB | Para qué |
|---|---:|---|
| RAM_EMU | 724 | PRG-RAM (512) y, al final, el propio core (72) |
| Extra del modo de paleta (LUT8) | 150 | seguido de RAM_EMU: Word RAM (256) a caballo de las dos zonas |
| DTCM | 104 | VRAM (64) + RAM del Z80 y pequeñas |
| AHB | 79 | RAM del 68000 principal (64) |
| **Datos en total** | **1.057** | |
| ITCM | 64 | código caliente (el bucle del 68000) |

Quedan **~97 KB** (más ~70 en trozos para el PCM) para el estado del emulador,
los búferes de sonido y de línea. **Cabe, pero sin margen**, y solo si:

- todo el código del emulador va en la flash externa (XIP), como hace el core
  de ScummVM con 1,6–3 MB de código, salvo el bucle más caliente en ITCM;
- las tablas del 68000 también van en la flash: el Musashi de Gwenesis lleva
  **256 KB de tabla de saltos + 64 KB de ciclos**, que no caben en RAM;
- se usa el modo de paleta de 8 bits (la Mega Drive tiene 64 colores + sombra
  y brillo: cabe en 256).

## Velocidad

gwemu no emula los tiempos: sus «MHz» no valen. La medida buena es la de la
consola. La sonda mide cuántos MHz de 68000 da Musashi (el 68000 en C de
Gwenesis) con un bucle típico, con las tablas en RAM y en la flash.

Hace falta ~20 MHz de 68000 entre los dos procesadores, y además el resto de
chips. Si Musashi da, por ejemplo, 30 MHz, no llega: haría falta un 68000 en
ensamblador (como el Cyclone de PicoDrive, que movía el Mega-CD en la GP2X a
200 MHz), y detectar los bucles de espera del 68000 secundario.

## Resultado en la consola (Zelda, 2026-12-14)

| | |
|---|---|
| Memoria para datos | 1.047 KB (AHB 69 en vez de 79): quedan **87 KB** |
| Musashi, tablas en RAM | **31,55 MHz** de 68000 |
| Musashi, tablas en la flash | **31,64 MHz**: la caché hace que no cueste nada |

- Las tablas pueden ir en la flash sin perder velocidad: 320 KB de RAM
  ahorrados.
- Con Musashi, los dos 68000 (20,2 MHz) se comerían el **64 %** del
  procesador en un bucle sencillo, y el código real de un juego es más lento
  (accesos a puertos, el chip de gráficos, el PCM). Con el VDP, el YM2612 y el
  Z80 encima, **no llega**.
- Haría falta un 68000 en ensamblador Thumb-2, 2 o 3 veces más rápido (como
  Cyclone, que es ARM), y saltarse los bucles de espera del 68000 secundario.
  Con eso los dos procesadores bajarían a un 20–30 %: posible, pero es el
  trabajo de meses.

## Un 68000 en ensamblador (sonda 3, consola, 2026-12-14)

Solo las instrucciones del bucle, pero hechas como en un core completo
(tabla de 64K saltos en la flash, decodificación de registros, mapa de
bancos con comprobación, banderas completas, ciclos en cada instrucción).
Deja los mismos registros que Musashi tras un millón de ciclos.

| | MHz de 68000 |
|---|---:|
| Musashi (C) | 30,1 |
| Ensamblador, código en RAM | **110,0** |
| Ensamblador, código en ITCM | **110,0** |

- **3,7 veces más rápido.** Los dos 68000 del Mega-CD (20,2 MHz) se
  llevarían un **18 %** del procesador en este bucle; con código real, más
  lento, quizá un 25–35 %. Deja sitio para el VDP, el sonido y el resto.
- RAM e ITCM dan lo mismo porque un bucle tan pequeño cabe en la caché de
  instrucciones; con un core completo (cientos de KB de handlers) la ITCM
  sí contará para los más usados.
- Conclusión: **merece la pena seguir.** El siguiente paso es el 68000
  completo, generado por un programa (como Cyclone) y comprobado
  instrucción a instrucción contra pruebas públicas del 68000.

## Cómo repetirlo

    make                                   # McdProbe.bin
    make host && host/bench_host           # el 68000 en el PC
    FW=<firmware>/build GWEMU=<gwemu> tools/run_gwemu.sh

En la consola: copiar `McdProbe.bin` a `/homebrews/`, abrirlo (tarda unos
segundos, copia las tablas a la flash la primera vez) y mirar la pantalla o
`/data/mcdprobe.txt`.
