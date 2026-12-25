#!/usr/bin/env python3
"""What goes with megacd.bin in a release:

  megacd-LICENSES.txt   every notice and licence of what is in the binary: LICENSE, the
                        heads of the files that carry their own terms, the full texts;
  megacd-source.zip     the complete source, with the src/gwenesis submodule (GitHub's own
                        "Source code" archives leave submodules out).

    release_files.py [OUT_DIR]      (build/release)      from the commit checked out
"""
import io
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SUB = "src/gwenesis"

# (title, file, first line that belongs, last one): the text between them, as it is
HEADS = [
    ("Genesis Plus GX: src/cd/scd.c (cdc, cdd, gfx, pcm and cd_cart carry the same terms)",
     "src/cd/scd.c", "/****", "****/"),
    ("Genesis Plus GX: src/cd/mcd_main.c", "src/cd/mcd_main.c", "/****", "****/"),
    ("blip_buf: src/cd/blip_buf.c", "src/cd/blip_buf.c", "Copyright (C) 2003", "*/"),
    ("Musashi: src/m68k/readme.txt", "src/m68k/readme.txt", "LICENSE AND COPYRIGHT", "AVAILABILITY"),
    ("Musashi: src/m68k/m68k.h", "src/m68k/m68k.h", " *  ", "*/"),
    ("Gwenesis: src/gwenesis/src/bus/gwenesis_bus.c", SUB + "/src/bus/gwenesis_bus.c", "Gwenesis", "*/"),
    ("Gwenesis' EEPROM: src/gwenesis/src/bus/gwenesis_eeprom.c",
     SUB + "/src/bus/gwenesis_eeprom.c", "Gwenesis", "*/"),
    ("Z80: src/gwenesis/src/cpus/Z80/Z80.c", SUB + "/src/cpus/Z80/Z80.c", "/** Z80", "*****/"),
    ("YM2612: src/gwenesis/src/sound/ym2612.c", SUB + "/src/sound/ym2612.c", "/*", "*/"),
    ("SN76489: src/gwenesis/src/sound/gwenesis_sn76489.c",
     SUB + "/src/sound/gwenesis_sn76489.c", "/*", "*/"),
    ("The SDK: sdk/LICENSE", "sdk/LICENSE", "MIT License", None),
    ("OpenMV: sdk/include/Core/Inc/bilinear.h", "sdk/include/Core/Inc/bilinear.h", "https://", "*/"),
    ("FatFs: sdk/include/Core/Src/porting/lib/FatFs/ff.h",
     "sdk/include/Core/Src/porting/lib/FatFs/ff.h", "/*--", "---*/"),
    ("newlib's sinf()", "licenses/newlib-sinf.txt", "Single", None),
]
TEXTS = ["licenses/GPL-2.0.txt", "licenses/GPL-3.0.txt", SUB + "/LICENSE", "licenses/LGPL-2.1.txt",
         "licenses/Apache-2.0.txt"]


def head(name, first, last):
    lines = (ROOT / name).read_text(encoding="utf-8", errors="replace").splitlines()
    a = next(i for i, l in enumerate(lines) if first in l)
    if last is None:
        return "\n".join(lines[a:])
    b = next(i for i, l in enumerate(lines) if i > a and last in l)
    return "\n".join(lines[a:b + 1])


def licenses():
    bar = "=" * 78
    out = ["megacd.bin -- Mega-CD core for Game & Watch Retro-Go SD: notices and licences",
           "Source code: https://github.com/julenvitoria/megacd-retro-go-sd", "",
           (ROOT / "LICENSE").read_text(encoding="utf-8")]
    for title, name, first, last in HEADS:
        out += ["", bar, title, bar, "", head(name, first, last)]
    for name in TEXTS:
        out += ["", bar, name, bar, "", (ROOT / name).read_text(encoding="utf-8")]
    return "\n".join(l.rstrip() for l in "\n".join(out).splitlines()) + "\n"


def source(path):
    top = "megacd-retro-go-sd/"
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        for repo, prefix in ((ROOT, top), (ROOT / SUB, top + SUB + "/")):
            data = subprocess.run(["git", "-C", str(repo), "archive", "--format=zip", "--prefix=" + prefix, "HEAD"],
                                  check=True, capture_output=True).stdout
            src = zipfile.ZipFile(io.BytesIO(data))
            for i in src.infolist():
                if not i.is_dir():
                    z.writestr(i, src.read(i))


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "build/release"
    out.mkdir(parents=True, exist_ok=True)
    (out / "megacd-LICENSES.txt").write_text(licenses(), encoding="utf-8")
    source(out / "megacd-source.zip")
    for f in sorted(out.iterdir()):
        print(f, f.stat().st_size)


if __name__ == "__main__":
    main()
