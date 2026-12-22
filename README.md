# Mega-CD for the Game & Watch (Retro-Go SD) — work in progress

[Español](README.es.md)

A Sega Mega-CD / Sega CD core for Retro-Go SD. It plays games, but it is still
work in progress: see what is missing below.

## How to use it

- **The core:** `megacd.bin` in `/cores/`.
- **The BIOS:** in `/bios/megacd/`, with these names: `bios_CD_U.bin` (USA),
  `bios_CD_E.bin` (Europe) and `bios_CD_J.bin` (Japan). The core takes the one
  for the disc's region, or another one if that is missing. It checks the file at
  start: if it is not a Mega-CD BIOS it says so and goes back to the menu; if it
  is an unknown or modified version, it warns and goes on.
- **The games:** in `/roms/megacd/`, as `.cue` with their `.bin` or `.iso` and
  the music as `.wav` or `.bin`, uncompressed, or as a `.chd` (below). No MP3 or
  OGG. Each game may have its own folder.
- **The buttons:** B is the pad's A, A is its B and GAME is START. C is START on
  the Zelda console and PAUSE/SET on the Mario one, where the menu opens with
  TIME. "keys: A-B-C", in the menu's options, changes them for every game.
- **Japanese games:** no Japanese BIOS starts them by itself. Press START at the
  title; with the ones of model 1, then a button with the arrow on "CD-ROM".

### Which BIOS

All the official ones below work, and only the start changes. Each of 13 games was run on
a PC with every BIOS of its region, for its first 100 seconds: the pictures are the same
(whole games and the sound were not compared). The Sega CDX one and the Japanese one of
model 2 were also tried on the console. The CRC32 tells one file from another: the name it
came with may be wrong.

**USA: `bios_CD_U.bin`**

| BIOS | CRC32 | From the start to the game |
|---|---|---|
| **Sega CDX 2.21** (recommended) | `d48c44b5` | about 10 s, by itself |
| Model 1 1.10 | `c6d10268` | about 19 s, by itself |
| Model 2 2.00 | `9f6f6276` | about 19 s, by itself |
| Model 2 2.11 | `2e49d72c` | about 19 s, by itself |

**Europe: `bios_CD_E.bin`**

| BIOS | CRC32 | From the start to the game |
|---|---|---|
| **Model 1 1.00** (recommended) | `529ac15a` | about 23 s, by itself |
| Model 2 2.00 | `0507b590` | the same |

**Japan: `bios_CD_J.bin`** (none starts the game by itself)

| BIOS | CRC32 | From the start to the game |
|---|---|---|
| **Model 2 2.00** (recommended) | `dd6cc972` | about 14 s: START at the title goes straight to the game |
| Model 1 1.00 | `9d2da8f2` | about 18 s: START, then a button with the arrow on "CD-ROM" |
| Model 1 1.11 | `4be18ff6` | the same |

The recommended ones are just the quickest: the CDX one saves about 9 seconds at every
start and the Japanese one about 4, and a step. In Europe either will do.

**Avoid** the bad dumps, with "[b]" in the name (`340b4be4`, `b0519ed3`, `4a940d4a`,
`9b1ffc6f`, `d344f125`), the modified one, with "[h]" (`7f7677cc`), and the Datel CDX
Pro ones (`170ca9da`, `d640553e`, `e7f3a492`), which are not the console's.

**If you change the BIOS**, the states saved with the other one cannot be loaded until
you put it back: keep a copy. The games' own saves (`.sram`) are not affected.

### CHD

A `.chd` is the whole disc in one file of about half the size. The console has
no memory for the usual ones: they have to be made with small blocks. The page
[G&W Game Prep](https://julenvitoria.github.io/game-prep-retro-go-sd/) makes them
in the browser, with nothing to install, from the `.cue` with all its files or a
`.zip` or `.7z` with them (there the music may be in MP3). Or with `chdman`,

    chdman createcd -hs 4896 -c cdzl,cdfl -i "Game.cue" -o "Game.chd"

and one that was made otherwise is made again: `chdman extractcd` gives the
`.cue` and the `.bin` back, then the line above. `chdman` comes with MAME
(`mame-tools` on Debian and Ubuntu). With small blocks the file grows very
little. `-c cdzl,cdfl` leaves LZMA out: it works too, but it is slow (Silpheed
then loses up to 6 pictures in 100 in some places), and without it the file
grows 3%. `cdzs` (Zstandard) is not read. The saved games are kept by the name
of the file, with its extension: those of `Game.cue` (`Game.cue.sram`) have to
be renamed to `Game.chd.sram`.

### Saved games

What a game saves in the Mega-CD's memory is kept in `/data/megacd/`, an 8 KB
`.sram` file for each game (the same for all its discs). It is written one second
after the game saves: give it that second before switching off.

### The hiss filter

The Mega-CD's sound chip for voices and sampled music (the PCM chip) carries a
faint hiss, which this console's speaker brings out: a steady "shhh" in games such
as Mighty Morphin Power Rangers. **Hiss filter**, in the menu's Options, takes it
away; it is on unless you take it off, and the choice is kept for every game.

### The RAM cartridge

Some games need the Mega-CD's RAM cartridge to save (Nobunaga no Yabou: Haouden).
Open the menu, go to Options, choose **RAM cartridge** and then **Reset**. Each
game has its own: a 128 KB file that ends in `.cart`, next to its `.sram`, already
formatted. The BIOS's memory screen can also copy the saves to it and back.

Choosing the option again takes it out without deleting it (the file then ends in
`.cart.off`), and once more puts it back. A cartridge of 8 to 512 KB from another
emulator also works if you give it that name.

### Retro-Go's save states

"Save & Continue", "Save & Quit" and "Reload" keep the game at the exact point
and bring it back. Each state takes 1 MB and about 4 seconds to write; loading
one takes less than a second.

- A state is only good with the BIOS it was saved with.
- If another disc was in when it was saved, the core puts that disc in.
- Loading a state does not touch the Mega-CD's own saved games (the `.sram`).

### Games on more than one disc

When the game asks for another disc, open the menu with PAUSE/SET, go to Options
and choose **Change disc**: the number on the right is the disc that goes in.
Close the menu, wait a couple of seconds (the tray opens and closes) and press
what the game asks for.

The option is only there if the core finds the other disc. The names must be **the
same except for the number**, which goes after `Disc`, `Disk` or `CD`:

```
/roms/megacd/Night Trap Disc 1/Night Trap Disc 1.cue
/roms/megacd/Night Trap Disc 2/Night Trap Disc 2.cue
```

Both in the same folder works too. The number has one digit (1 to 9).

## What is missing

- The 6-button pad, the second pad and CD+G.

## Speed

Measured on the console while playing, with the sound on: Sonic CD, Final Fight
CD, SoulStar, Silpheed, AH-3 Thunderstrike and Battlecorps run at full speed and
every picture is drawn. In the car stages of Batman Returns, the heaviest one
tried, 1 in 100 is not drawn at times; the speed does not change. Only a part of
each game has been tried.

## What is here

- **A 68000 in Thumb-2 assembly** (`tools/gen68k.py`, `src/cpu68k/`), the
  Mega-CD needs two of them. A Python generator writes the core; the
  opcodes it does not run natively go to Musashi, so it is complete from
  the start. On the console, a test loop ran at 110 emulated MHz against
  30 for Musashi. The handlers that go to ITCM are chosen from what the
  games run (`tools/hot68k.py` -> `tools/hot68k.txt`), and the jump table has
  two levels and is there too; the rest runs from external flash.
- **A test harness** (`test68k/`) that runs the million
  [SingleStepTests/680x0](https://github.com/SingleStepTests/680x0) tests
  on QEMU's Cortex-M7 (the one in gwemu) in about 15 seconds.
- **A feasibility study** (`docs/viabilidad.md`, in Spanish): memory and
  speed measured on the console with a probe homebrew (`src/main.c`,
  `make`).
- **gwemu helpers** (`tools/`): a FAT32 image builder, a Retro-Go `/CONFIG`
  writer to start a file at boot, and a hand-assembled Mega Drive smoke-test
  ROM (`tools/mdsmoke.py`).

The 68000 is being tried first in the Mega Drive core:
[julenvitoria/gwenesis-retro-go-sd](https://github.com/julenvitoria/gwenesis-retro-go-sd),
branch `cpu68k` (it copies `src/cpu68k` with `src/cpu68k/sync_from_megacd.sh`).

## Credits

- Musashi (`src/m68k`), by Karl Stenerud, in the version adapted for
  Gwenesis by bzhxx and Sylverb; see `src/m68k/readme.txt` for its licence.
- SingleStepTests/680x0 by Thomas Harte and contributors (the test data is
  not included; `make -C test68k data SST=...` converts it).
- The SDK (`sdk/`) comes from sylverb's retro-go-sd-templates.

## License

This core puts together code under different licences, listed one by one in
[LICENSE](LICENSE). Some pieces it cannot do without (Genesis Plus GX's
Mega-CD hardware, the Z80 and YM2612 emulators, Musashi 3.x) allow
non-commercial use only, so the whole may be shared freely but not sold or used
commercially, and a modified version must come with all its source code. This
project's own code is MIT. No BIOS and no game is included: use your own.
