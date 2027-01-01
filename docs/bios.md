# The BIOS

[Español](bios.es.md) · [Back to the README](../README.md)

Which files to put, which ones work and what to do if something goes wrong.

## The files

The BIOS goes in `/bios/megacd/`, with these names: `bios_CD_U.bin` (USA),
`bios_CD_E.bin` (Europe) and `bios_CD_J.bin` (Japan). The core takes the one
for the disc's region, or another one if that is missing. It checks the file at
start: if it is not a Mega-CD BIOS it says so and goes back to the menu; if it
is an unknown or modified version, it warns and goes on.

**Japanese games:** no Japanese BIOS starts them by itself. Press START at the
title; with the ones of model 1, then a button with the arrow on "CD-ROM".

## Which one to put

The core uses the BIOS of each disc's region, so it takes one for each region. The CRC32
tells which one a file is: the name it comes with may be wrong. The
[Game Prep](https://julenvitoria.github.io/game-prep-retro-go-sd/#mcdbios) page checks
yours in the browser, says which one each is and saves them with their name.

| File | The one that starts sooner | They work too |
|---|---|---|
| `bios_CD_U.bin` (USA) | **Sega CDX 2.21** `d48c44b5`: 10 s | 19 s: model 1 1.10 `c6d10268`, model 2 2.00 `9f6f6276` and 2.11 `2e49d72c`. 11 s, with START at the title: JVC X'Eye 2.00 `290f8e33` |
| `bios_CD_E.bin` (Europe) | **Multi-Mega 2.21** `aacb851e`: 12 s | 23 s: model 1 1.00 `529ac15a`, model 2 2.00 `0507b590` and `4d5cb8da` |
| `bios_CD_J.bin` (Japan) | **Model 2 2.00** `dd6cc972`: 8 s, if you press START as soon as the title is up | The same: WonderMega M2 2.00 `2b19972f`, Aiwa CSD-GM1 2.11 `8052c7a0`. 9 s and one more step: model 1 1.00 `9d2da8f2` (and `9bce40b2`, `f18dde5b`, `2ea250c0`, `550f30bb`) and 1.11 `4be18ff6`, WonderMega 1.00 `d21fe71d` |

**The games do not mind which one:** only the time to start changes (the seconds are the
console's). On a PC, 22 discs have played by themselves for 10 minutes or more with each of
the main BIOS of their region (model 1, model 2, CDX and Multi-Mega), and "Final Fight"
whole with five, without a hang; with the others, two or three games for two minutes. The
three in bold have been tried on the console as well.

## Sega CD E-BIOS

Electroanalog's [Sega CD E-BIOS](https://github.com/Electroanalog/SegaCD_E-BIOS) (v1.27
and v2.27) also works, tried on the console as well. Its author makes it region free: one
file, as `bios_CD_U.bin`, starts American, European and Japanese games. European games run
at 60 Hz with it: for them, a European BIOS is better.

**Its options in the menu.** With it, the menu's Options have four more, for every game:

| Option | What it does |
|---|---|
| Auto start | Yes: the game comes by itself. No: the intro goes on until you press GAME |
| Disc title | The name of the disc, at the top of the intro |
| Intro music | No: the intro without its music |
| CD player | Opens the BIOS' CD player. It is a reset: save first |

**Auto start** off is the way to have its intro for as long as you like; **BIOS intro** in
a loop is for the other BIOS, and is not used with this one. The first two are the BIOS' own
AUTORUN and DISC ID: changed in the intro or in the CD player, the intro starts again;
changed in a game, they wait for the next start. The picture and the music of the intro are
chosen in the CD player, under OPTION, STARTUP SCREEN.

**Its buttons in the intro.** A, B and C are the pad's: on the console, if you have not
changed them, A is B and B is A ([the buttons](options.md)).

| Button | A press | Held for half a second |
|---|---|---|
| A | CD player. With the disc's title up, it only takes it away | Shows the title again, with Disc title on |
| B | CD player | Turns the sound off |
| C | CD player | v1.27: ejects the disc, and START puts it back. v2.27: nothing of its own |
| START | The game | |

It keeps its options in `/data/megacd/ebios1.sram` (v1.27) and `ebios2.sram` (v2.27),
apart from the games' saves, so its DATA STORAGE screen does not count those.

## If something goes wrong after changing the BIOS

| What happens | Why | What to do |
|---|---|---|
| The BIOS' CD player comes up instead of the game | The BIOS is another region's: the disc's one is missing, or a file has another one's name | Put the one of the disc's region: a notice says which |
| A saved state does not load | It was saved with another BIOS | Put that one back: a notice says which. What the game itself saves (`.sram`) works with all of them |
| "Not a Mega-CD BIOS" | It is not one, or its bytes are in another order, as MAME's are | Pass it through Game Prep |
| "Unknown or modified BIOS" | It is none of the ones above | If the games start, it is fine; if not, change it |

## Of no use

`340b4be4`, a bad dump, which does not start; the Pioneer
LaserActive's (`50cd3d23`, `3b10cf41`, `00eedb3a`, `474aaa44`), which stay in their own
screen; the ones of the Datel CDX Pro cartridges (`170ca9da`, `d640553e`, `e7f3a492`), and
the modified `7f7677cc`. The other dumps marked "[b]" (`b0519ed3`, `4a940d4a`, `9b1ffc6f`,
`d344f125`, `34d3cce1`) have two other bytes and work as the good one does.
