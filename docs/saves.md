# Saving

[Español](saves.es.md) · [Back to the README](../README.md)

The game's own saves, the RAM cartridge and Retro-Go's save states.

## Saved games

What a game saves in the Mega-CD's memory is kept in `/data/megacd/`, an 8 KB
`.sram` file for each game (the same for all its discs). It is written one second
after the game saves: give it that second before switching off.

## The RAM cartridge

Some games need the Mega-CD's RAM cartridge to save (Nobunaga no Yabou: Haouden).
Open the menu, go to Options, choose **RAM cartridge** and then **Reset**. Each
game has its own: a 128 KB file that ends in `.cart`, next to its `.sram`, already
formatted. The BIOS's memory screen can also copy the saves to it and back.

Choosing the option again takes it out without deleting it (the file then ends in
`.cart.off`), and once more puts it back. A cartridge of 8 to 512 KB from another
emulator also works if you give it that name.

## Retro-Go's save states

"Save & Continue", "Save & Quit" and "Reload" keep the game at the exact point
and bring it back. Each state takes 1 MB and about 4 seconds to write; loading
one takes less than a second.

- A state is only good with the BIOS it was saved with.
- If another disc was in when it was saved, the core puts that disc in.
- Loading a state does not touch the Mega-CD's own saved games (the `.sram`).
