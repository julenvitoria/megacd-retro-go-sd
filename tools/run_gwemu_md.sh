#!/usr/bin/env bash
# Runs a Mega Drive ROM in a Gwenesis core build under gwemu, headless, and
# keeps screenshots.
#
#   FW=<firmware build dir> GWEMU=<gwemu> [TL=timeline.tl] tools/run_gwemu_md.sh CORE.bin ROM.md [OUTDIR]
#
# FW: after `make release gwemu_release` (qemu_bank1/2.bin, extflash.bin).
# /CONFIG starts the ROM at boot. gwemu does not model time.
set -e
cd "$(dirname "$0")/.."
CORE=$(realpath "$1"); ROM=$(realpath "$2"); OUT=${3:-build/gwemu_md}
: "${FW:?set FW}"; : "${GWEMU:?set GWEMU}"
rm -rf "$OUT" && mkdir -p "$OUT/sd/cores" "$OUT/sd/roms/md"
cp "$CORE" "$OUT/sd/cores/gwenesis.bin"
cp "$ROM" "$OUT/sd/roms/md/$(basename "$ROM")"
python3 tools/rgconfig.py "$OUT/sd/CONFIG" "/roms/md/$(basename "$ROM")"
python3 tools/fat32img.py "$OUT/sdcard.img" "$OUT/sd" --size-mb 64
cp "$FW/qemu_bank1.bin" "$FW/qemu_bank2.bin" "$FW/extflash.bin" "$OUT/"
if [ -n "$TL" ]; then cp "$TL" "$OUT/run.tl"; else
printf '8.0 screenshot s08.png\n12.0 screenshot s12.png\n16.0 screenshot s16.png\n20.0 screenshot s20.png\n21.0 quit\n' > "$OUT/run.tl"; fi
cd "$OUT"
GNW_TIMELINE="$PWD/run.tl" SDL_VIDEODRIVER=dummy timeout ${GWEMU_TIMEOUT:-300} "$GWEMU" -M gnw-h7b0 \
    -global gnw-h7b0-soc.bank1-image=qemu_bank1.bin \
    -global gnw-h7b0-soc.bank2-image=qemu_bank2.bin \
    -global gnw-h7b0-soc.extflash-image=extflash.bin \
    -drive if=sd,file=sdcard.img,format=raw -display none 2>&1 | grep -v '^gwemu' | tail -20
