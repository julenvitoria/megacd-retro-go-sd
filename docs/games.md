# The games: files, CHD and several discs

[Español](games.es.md) · [Back to the README](../README.md)

How to put the games on the card.

## Files and folders

The games go in `/roms/megacd/`, as `.cue` with their `.bin` or `.iso` and
the music as `.wav` or `.bin`, uncompressed, or as a `.chd` (below). No MP3 or
OGG. Each game may have its own folder: with a `.cue` in it, the list shows
the game and not the folder (it needs Retro-Go v2.0.0). Put one `.cue` in
each: of several, v2.0.0 shows only one. **Deleting such a game from Retro-Go
deletes its folder**, with all that is in it.

## CHD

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

## Games on more than one disc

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
