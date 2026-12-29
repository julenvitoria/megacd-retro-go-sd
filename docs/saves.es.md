# Guardar la partida

[English](saves.md) · [Volver al README](../README.es.md)

Las partidas del propio juego, el cartucho de memoria y los estados de Retro-Go.

## Las partidas guardadas

Lo que el juego guarda en la memoria del Mega-CD se conserva en
`/data/megacd/`, en un archivo `.sram` de 8 KB por juego (el mismo para todos sus
discos). Se escribe un segundo después de que el juego guarde: espera ese segundo
antes de apagar.

## El cartucho de memoria

Algunos juegos necesitan el cartucho de memoria del Mega-CD para guardar (Nobunaga
no Yabou: Haouden). Abre el menú, entra en Opciones, elige **Cartucho RAM** y luego
**Reset**. Cada juego tiene el suyo: un archivo de 128 KB que acaba en `.cart`, junto
a su `.sram`, ya formateado. La pantalla de memoria de la BIOS también puede copiar
las partidas a él y al revés.

Elegir otra vez la opción lo quita sin borrarlo (el archivo pasa a acabar en
`.cart.off`), y otra más lo vuelve a poner. También vale un cartucho de 8 a 512 KB de
otro emulador si le das ese nombre.

## Los estados de Retro-Go

«Guardar y Continuar», «Guardar y Salir» y «Volver a Cargar Guardado» guardan y
recuperan la partida en el punto exacto. Cada estado ocupa 1 MB y tarda unos 4
segundos en escribirse; cargarlo, menos de uno.

- Un estado solo vale con la BIOS con la que se guardó.
- Si se guardó con otro disco puesto, el core pone ese disco.
- Cargar un estado no toca las partidas guardadas del Mega-CD (el `.sram`).
