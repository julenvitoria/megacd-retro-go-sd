#!/bin/sh
# Run a harness ELF on QEMU mps2-an500 (Cortex-M7) from gwemu's binary.
#   test68k/run_qemu.sh build/harness_asm.elf [-v N] data/*.bin
GWEMU=${GWEMU:-/home/claude/gwemu-bin/squashfs-root/AppRun}
elf=$1; shift
cd "$(dirname "$0")"
SDL_VIDEODRIVER=dummy exec "$GWEMU" -M mps2-an500 -display none -serial none -monitor none \
    -semihosting-config enable=on,target=native -kernel "$elf" -append "$*" 2>&1 | grep -v '^gwemu'
