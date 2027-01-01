# Mega-CD for the Game & Watch (Retro-Go SD) — work in progress

[Español](README.es.md)

A Sega Mega-CD / Sega CD core for Retro-Go SD. It plays games, but it is still
work in progress: see [what is missing](#what-is-missing).

**Contents:** [How to use it](#how-to-use-it) · [Which BIOS](#which-bios) ·
[Guides](#guides) · [Speed](#speed) · [What is missing](#what-is-missing) ·
[Credits](#credits) · [License](#license)

## How to use it

1. **The core:** put `megacd.bin`, from the
   [latest release](https://github.com/julenvitoria/megacd-retro-go-sd/releases/latest),
   in `/cores/`.
2. **The BIOS:** put one for each region in `/bios/megacd/`
   ([which one](#which-bios)).
3. **The games:** put them in `/roms/megacd/`, as `.cue` with their files or as a
   `.chd` made with small blocks ([how](docs/games.md)).

| Button | What it does |
|---|---|
| B / A | A / B on the pad |
| GAME | START |
| START (Zelda console) or PAUSE/SET (Mario console) | C |

Japanese games wait for START at the title. **Deleting a game that has its own
folder from Retro-Go deletes the whole folder.**

## Which BIOS

The core uses the BIOS of each disc's region. These are the ones that start sooner:

| File | BIOS | CRC32 |
|---|---|---|
| `bios_CD_U.bin` (USA) | Sega CDX 2.21 | `d48c44b5` |
| `bios_CD_E.bin` (Europe) | Multi-Mega 2.21 | `aacb851e` |
| `bios_CD_J.bin` (Japan) | Model 2 2.00 | `dd6cc972` |

The [Sega CD E-BIOS](docs/bios.md#sega-cd-e-bios) works too, with its own options in the
menu: one file, as `bios_CD_U.bin`, plays the discs of the three regions. If there is also a
`bios_CD_E.bin` or a `bios_CD_J.bin`, the discs of that region use that one.

Many others work too, and the games do not mind which one. The
[Game Prep](https://julenvitoria.github.io/game-prep-retro-go-sd/#mcdbios) page says which
ones yours are and saves them with their name. The whole list, the ones of no use and what
to do if something goes wrong: [The BIOS](docs/bios.md).

## Guides

| Page | What is in it |
|---|---|
| [The BIOS](docs/bios.md) | Which ones work, how long they take, the E-BIOS and problems |
| [The games](docs/games.md) | Folders, how to make a `.chd`, games on more than one disc |
| [Saving](docs/saves.md) | The game's own saves, the RAM cartridge, Retro-Go's save states |
| [Buttons and options](docs/options.md) | The buttons, the hiss filter, the BIOS' intro |
| [Technical details](docs/technical.md) | The 68000 in assembly, the tests, the tools |

## Speed

Measured on the console while playing, with the sound on: Sonic CD, Final Fight
CD, SoulStar, Silpheed, AH-3 Thunderstrike and Battlecorps run at full speed and
every picture is drawn. In the car stages of Batman Returns, the heaviest one
tried, 1 in 100 is not drawn at times; the speed does not change. Only a part of
each game has been tried.

## What is missing

- The 6-button pad, the second pad and CD+G.

## Credits

This core is built on [Genesis Plus GX](https://github.com/ekeeke/Genesis-Plus-GX), by
Eke-Eke, [Gwenesis](https://github.com/bzhxx/gwenesis), by bzhxx with Sylver Bruneau
(sylverb), and Musashi, by Karl Stenerud. Everyone else is in [Credits](docs/credits.md).

Thanks to pakiguy for testing the core.

## License

**It may be shared freely, but not sold or used commercially.** No BIOS and no game is
included: use your own.

This core puts together code under different licences, listed one by one in
[LICENSE](LICENSE). Some pieces it cannot do without (Genesis Plus GX's
Mega-CD hardware, the Z80 and YM2612 emulators, Musashi 3.x) allow
non-commercial use only, and a modified version must come with all its source code. This
project's own code is MIT. Each release carries the licences in one file and the complete
source code.

Mega-CD, Sega CD and Mega Drive are trademarks of Sega. This project has
nothing to do with Sega.
