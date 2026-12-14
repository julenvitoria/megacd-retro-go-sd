#!/bin/sh
# gen_offsets.sh CC CFLAGS... -> cpu68k_offsets.h on stdout
"$@" -S -o - "$(dirname "$0")/offsets.c" | sed -n 's/^.*@@OFF \([A-Z_0-9]*\) #\{0,1\}\(-\{0,1\}[0-9]*\).*$/#define OFF_\1 \2/p'
