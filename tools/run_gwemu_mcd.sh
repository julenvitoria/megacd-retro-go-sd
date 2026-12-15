#!/usr/bin/env bash
# Runs megacd.bin under gwemu, headless: BIOS + one disc, screenshots.
#
#   FW=<firmware build dir> GWEMU=<gwemu> BIOS=<bios_CD_U.bin> [TL=timeline.tl] \
#       tools/run_gwemu_mcd.sh DISC.cue [OUTDIR]
#
# FW: after `make release gwemu_release` (qemu_bank1/2.bin, extflash.bin).
# The .cue is copied with the files it names (MCD_DATA_ONLY=1: only the
# first, the data track, to keep the SD image small). /CONFIG starts the
# disc at boot. gwemu does not model time.
set -e
cd "$(dirname "$0")/.."
CUE=$(realpath "$1"); OUT=${2:-build/gwemu_mcd}
: "${FW:?set FW}"; : "${GWEMU:?set GWEMU}"; : "${BIOS:?set BIOS}"
rm -rf "$OUT" && mkdir -p "$OUT/sd/cores" "$OUT/sd/roms/megacd" "$OUT/sd/bios/megacd"
cp megacd.bin "$OUT/sd/cores/megacd.bin"
cp "$BIOS" "$OUT/sd/bios/megacd/bios_CD_U.bin"
NAME=$(basename "$CUE")
python3 - "$CUE" "$OUT/sd/roms/megacd" "${MCD_DATA_ONLY:-0}" <<'PY'
import os, re, shutil, sys
cue, out, data_only = sys.argv[1], sys.argv[2], sys.argv[3] == '1'
lines, files, keep = [], [], True
for l in open(cue, errors='replace'):
    m = re.match(r'\s*FILE\s+"(.*)"', l)
    if m:
        if data_only and files: keep = False
        if keep: files.append(m.group(1))
    if keep: lines.append(l)
open(os.path.join(out, os.path.basename(cue)), 'w').write(''.join(lines))
d = os.path.dirname(cue)
for f in files:
    src = os.path.join(d, f)
    if not os.path.exists(src):   # names in a .cue written on Windows
        src = next(os.path.join(d, x) for x in os.listdir(d) if x.lower() == f.lower())
    shutil.copy(src, os.path.join(out, f))
PY
SIZE=$(( ($(du -sm "$OUT/sd" | cut -f1) + 40) ))
python3 tools/rgconfig.py "$OUT/sd/CONFIG" "/roms/megacd/$NAME"
# MCD_LOG=1: a 64 KB /mcdlog.bin the HUD build writes state hashes into
[ "${MCD_LOG:-0}" = 1 ] && python3 -c "import sys; open(sys.argv[1],'wb').write(b'MCDLOG00' + bytes(65528))" "$OUT/sd/mcdlog.bin"
P2=64; while [ $P2 -lt $SIZE ]; do P2=$((P2 * 2)); done   # gwemu: a power of 2
python3 tools/fat32img.py "$OUT/sdcard.img" "$OUT/sd" --size-mb $P2
cp "$FW/qemu_bank1.bin" "$FW/qemu_bank2.bin" "$FW/extflash.bin" "$OUT/"
if [ -n "$TL" ]; then cp "$TL" "$OUT/run.tl"; else
printf '10.0 screenshot s10.png\n20.0 screenshot s20.png\n30.0 screenshot s30.png\n40.0 screenshot s40.png\n41.0 quit\n' > "$OUT/run.tl"; fi
cd "$OUT"
GNW_TIMELINE="$PWD/run.tl" SDL_VIDEODRIVER=dummy timeout ${GWEMU_TIMEOUT:-600} "$GWEMU" -M gnw-h7b0 \
    -global gnw-h7b0-soc.bank1-image=qemu_bank1.bin \
    -global gnw-h7b0-soc.bank2-image=qemu_bank2.bin \
    -global gnw-h7b0-soc.extflash-image=extflash.bin \
    -drive if=sd,file=sdcard.img,format=raw -display none 2>&1 | grep -v '^gwemu' | tail -${GWEMU_TAIL:-40}
