# Los juegos: archivos, CHD y varios discos

[English](games.md) · [Volver al README](../README.es.md)

Cómo poner los juegos en la tarjeta.

## Archivos y carpetas

Los juegos van en `/roms/megacd/`, en `.cue` con sus `.bin` o `.iso` y la
música en `.wav` o `.bin`, sin comprimir, o en `.chd` (más abajo). Ni MP3 ni
OGG. Cada juego puede ir en su carpeta: si dentro hay un `.cue`, la lista
enseña el juego y no la carpeta (hace falta Retro-Go v2.0.0). Pon un solo
`.cue` en cada una: de varios, la v2.0.0 solo enseña uno. **Borrar un juego
así desde Retro-Go borra su carpeta**, con todo lo que haya dentro.

## CHD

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

## Juegos de varios discos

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
