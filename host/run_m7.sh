#!/bin/sh
# host/run_m7.sh DISC.cue OUTDIR FRAMES ["frame button ..."]  (Makefile.m7)
# QEMU mps2-an500 from gwemu's binary; semihosting has no environment, so
# MCD_BIOS / PPM_EVERY go as arguments. The disc is linked into OUTDIR/disc
# (semihosting splits the command line on spaces).
GWEMU=${GWEMU:-/home/claude/gwemu-bin/squashfs-root/AppRun}
BIOS=${MCD_BIOS:-/home/claude/roms_local/mcd/bios_CD_U.bin}
cue=$(realpath "$1"); out=$(realpath -m "$2"); frames=$3; shift 3
mkdir -p "$out/disc"
d=$(dirname "$cue")
for f in "$d"/*; do ln -sf "$f" "$out/disc/"; done
# semihosting has few file handles: keep only the data track (MCD_DATA_ONLY=0: all)
if [ "${MCD_DATA_ONLY:-1}" = 1 ]; then
  awk '/^ *FILE/{n++} n<2' "$cue" > "$out/disc/disc.cue"
else ln -sf "$cue" "$out/disc/disc.cue"; fi
ln -sf "$BIOS" "$out/disc/bios.bin"
# names in a .cue written on Windows ("GAME.BIN" for game.bin): semihosting is case-sensitive
grep -o 'FILE "[^"]*"' "$out/disc/disc.cue" | sed 's/^FILE "//; s/"$//' | while read -r f; do
  [ -e "$out/disc/$f" ] || { m=$(ls "$d" | grep -ix -- "$f" | head -1); [ -n "$m" ] && ln -sf "$d/$m" "$out/disc/$f"; }
done
cd "$(dirname "$0")"
SDL_VIDEODRIVER=dummy exec "$GWEMU" -M mps2-an500 -display none -serial none -monitor none \
    -semihosting-config enable=on,target=native -kernel ${ELF:-mcd_m7.elf} \
    -append "$EXTRA MCD_BIOS=$out/disc/bios.bin PPM_EVERY=${PPM_EVERY:-30} $out/disc/disc.cue $out $frames $*" 2>&1 | grep -v '^gwemu'
