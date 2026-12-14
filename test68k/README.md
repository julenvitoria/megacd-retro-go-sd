# 68000 test harness

Runs [SingleStepTests/680x0](https://github.com/SingleStepTests/680x0)
(68000/v1, about one million single-instruction tests) against a 68000 core,
on the PC or bare-metal on QEMU's `mps2-an500` (a Cortex-M7, like the
Game & Watch) through semihosting. The whole suite takes about 15 s.

    make data SST=/path/to/680x0/68000/v1   # json.gz -> data/*.bin (once)
    make test            # the Thumb-2 core (src/cpu68k, tools/gen68k.py)
    make test-musashi    # Musashi, the baseline
    ./run_qemu.sh build/harness_asm.elf -c -v 5 data/MULS.bin   # one file,
                         # cycle mismatches count as failures, 5 shown

Address-error tests are skipped (`-a` runs them): neither core emulates them
on its fast paths. QEMU comes from gwemu's binary (`GWEMU=` to change it).

Known differences with the test data, shared by Musashi:
- ASR/ASL: the data has flags no 68000 produces for counts past the size.
- DIVU/DIVS: flags on overflow; TAS: Gwenesis does not write back (as the
  Mega Drive bus).
- A long that straddles two 64 KB banks is read from one host page (one
  MOVE.l and one MOVEM.l test).
