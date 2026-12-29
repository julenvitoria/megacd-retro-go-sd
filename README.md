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
  OGG. Each game may have its own folder: with a `.cue` in it, the list shows
  the game and not the folder (it needs Retro-Go v2.0.0). Put one `.cue` in
  each: of several, v2.0.0 shows only one. **Deleting such a game from Retro-Go
  deletes its folder**, with all that is in it.
- **The buttons:** B is the pad's A, A is its B and GAME is START. C is START on
  the Zelda console and PAUSE/SET on the Mario one, where the menu opens with
  TIME. "keys: A-B-C", in the menu's options, changes them for every game.
- **Japanese games:** no Japanese BIOS starts them by itself. Press START at the
  title; with the ones of model 1, then a button with the arrow on "CD-ROM".

### Which BIOS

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

Electroanalog's [Sega CD E-BIOS](https://github.com/Electroanalog/SegaCD_E-BIOS) (v1.27
and v2.27) also works, tested on an emulator only. The core says it is an unknown BIOS:
press A. European games run at 60 Hz with it: for them, a European BIOS is better.

**If something goes wrong after changing the BIOS:**

| What happens | Why | What to do |
|---|---|---|
| The BIOS' CD player comes up instead of the game | The BIOS is another region's: the disc's one is missing, or a file has another one's name | Put the one of the disc's region: a notice says which |
| A saved state does not load | It was saved with another BIOS | Put that one back: a notice says which. What the game itself saves (`.sram`) works with all of them |
| "Not a Mega-CD BIOS" | It is not one, or its bytes are in another order, as MAME's are | Pass it through Game Prep |
| "Unknown or modified BIOS" | It is none of the ones above | If the games start, it is fine; if not, change it |

**These are of no use:** `340b4be4`, a bad dump, which does not start; the Pioneer
LaserActive's (`50cd3d23`, `3b10cf41`, `00eedb3a`, `474aaa44`), which stay in their own
screen; the ones of the Datel CDX Pro cartridges (`170ca9da`, `d640553e`, `e7f3a492`), and
the modified `7f7677cc`. The other dumps marked "[b]" (`b0519ed3`, `4a940d4a`, `9b1ffc6f`,
`d344f125`, `34d3cce1`) have two other bytes and work as the good one does.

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

### The BIOS' intro

What comes before the game is the BIOS' own, and each one takes its time: the CDX's
and the Multi-Mega's leave for the game as soon as they know of the disc, a second or
two after their picture comes up; the other American and European ones, some ten
seconds later; and the Japanese ones wait for START. **BIOS intro**, in the menu's
Options, can also leave it **in a loop**, with its picture and its music, as a console
with no disc in does. Any button then turns the console off and on, with the disc in,
and the game comes by itself in some ten seconds. It goes from the next start or
**Reset**, and the choice is kept for every game.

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

Both in the same folder works too, but Retro-Go v2.0.0 then lists only one. The number has one digit (1 to 9).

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

- [Genesis Plus GX](https://github.com/ekeeke/Genesis-Plus-GX), by Eke-Eke,
  from Charles Mac Donald's Genesis Plus: all the Mega-CD hardware (`src/cd`).
- [Gwenesis](https://github.com/bzhxx/gwenesis), by bzhxx, with Sylver Bruneau
  (sylverb): the Mega Drive (`src/gwenesis`). Inside it, the Z80 by Marat
  Fayzullin, the YM2612 by Jarek Burczynski and Tatsuyuki Satoh (MAME) with
  Eke-Eke's work, and the SN76489 by Maxim.
- Musashi (`src/m68k`), by Karl Stenerud, with Eke-Eke's changes for Genesis
  Plus GX, in the version adapted for Gwenesis by bzhxx and Sylverb; see
  `src/m68k/readme.txt` for its licence.
- blip_buf (`src/cd/blip_buf.c`), by Shay Green.
- SingleStepTests/680x0 by Thomas Harte and contributors (the test data is
  not included; `make -C test68k data SST=...` converts it).
- The SDK (`sdk/`) comes from sylverb's retro-go-sd-templates.

Thanks to pakiguy for testing the core.

## License

This core puts together code under different licences, listed one by one in
[LICENSE](LICENSE). Some pieces it cannot do without (Genesis Plus GX's
Mega-CD hardware, the Z80 and YM2612 emulators, Musashi 3.x) allow
non-commercial use only, so the whole may be shared freely but not sold or used
commercially, and a modified version must come with all its source code. This
project's own code is MIT. No BIOS and no game is included: use your own.
Each release carries the licences in one file and the complete source code.

Mega-CD, Sega CD and Mega Drive are trademarks of Sega. This project has
nothing to do with Sega.
