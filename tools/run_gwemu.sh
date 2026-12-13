#!/usr/bin/env bash
# Runs McdProbe.bin under gwemu, headless, and prints what it found.
#
#   FW=/path/to/game-and-watch-retro-go-sd/build GWEMU=/path/to/gwemu tools/run_gwemu.sh [OUTDIR]
#
# FW is a firmware build directory after `make release gwemu_release`
# (qemu_bank1.bin, qemu_bank2.bin, extflash.bin). The SD image is made here
# with tools/fat32img.py: /homebrews/McdProbe.bin, and a /CONFIG that starts
# it at boot (tools/rgconfig.py). Screenshots and /data/mcdprobe.txt land in
# OUTDIR.
#
# gwemu does not model time: the MHz it reports are NOT the console's. The
# memory figures are.
set -e
cd "$(dirname "$0")/.."
OUT=${1:-build/gwemu}
: "${FW:?set FW to the firmware build directory}"
: "${GWEMU:?set GWEMU to the gwemu binary}"
rm -rf "$OUT" && mkdir -p "$OUT/sd/homebrews" "$OUT/sd/data"
cp McdProbe.bin "$OUT/sd/homebrews/McdProbe.bin"
python3 tools/rgconfig.py "$OUT/sd/CONFIG" /homebrews/McdProbe.bin
python3 tools/fat32img.py "$OUT/sdcard.img" "$OUT/sd" --size-mb 64
cp "$FW/qemu_bank1.bin" "$FW/qemu_bank2.bin" "$FW/extflash.bin" "$OUT/"
printf '10.0 screenshot shot10.png\n40.0 screenshot shot40.png\n41.0 quit\n' > "$OUT/run.tl"
cd "$OUT"
GNW_TIMELINE="$PWD/run.tl" timeout 600 "$GWEMU" -M gnw-h7b0 \
    -global gnw-h7b0-soc.bank1-image=qemu_bank1.bin \
    -global gnw-h7b0-soc.bank2-image=qemu_bank2.bin \
    -global gnw-h7b0-soc.extflash-image=extflash.bin \
    -drive if=sd,file=sdcard.img,format=raw -display none
python3 ../../tools/fat32img.py --read sdcard.img /data/mcdprobe.txt || true
