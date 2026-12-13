#!/usr/bin/env python3
"""Retro-Go's /CONFIG with a file to start at boot (for gwemu runs).

    python3 tools/rgconfig.py OUT /homebrews/McdProbe.bin

The layout is persistent_config_t (Core/Src/porting/odroid_settings.c,
version 9): the firmware checks a CRC-32 and falls back to its defaults if
it does not match. startup_file set means "open this at boot"; the idle
standby is off so a long run is not cut short.
"""
import struct
import sys
import zlib

MAGIC, VERSION = 0xCAFEF00D, 9


def build(startup_file):
    blob = struct.pack(
        "<I12B256s3H96sBxI32sI",
        MAGIC, VERSION, 6, 0, 4, 8, 2, 0, 0, 0, 0, 0, 0,   # backlight .. cpu_oc_level
        startup_file.encode(),
        0, 0, 0,                 # main_menu_timeout_s (0: never), tab, cursor
        b"",                     # browse subpath
        0,                       # debug_clock_always_on
        1,                       # welcome_prompt: already shown
        b"",                     # flash_cache_info_hidden, show_fps, console_type, reserved
        0)
    assert len(blob) == 416, len(blob)
    return blob[:-4] + struct.pack("<I", zlib.crc32(blob[:-4] + b"\0\0\0\0") & 0xFFFFFFFF)


if __name__ == "__main__":
    open(sys.argv[1], "wb").write(build(sys.argv[2]))
