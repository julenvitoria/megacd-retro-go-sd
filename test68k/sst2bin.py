#!/usr/bin/env python3
"""Convert SingleStepTests/680x0 (68000/v1/*.json.gz) to a compact binary
that the C harness reads with plain fread, on the PC or under QEMU.

File:   "S68K" u32 count, then count records.
Record: u16 flags, u16 cycles, state initial, state final.
State:  u32 d0-d7 a0-a6 usp ssp sr pc (19 words), u16 prefetch[2],
        u16 nram, u16 0, u32 ram[nram] = addr << 8 | byte.
flags:  bit0 the test takes an address-error exception (vector 3),
        bit1 it takes any other exception (vector read below 0x400).

Usage: sst2bin.py OUTDIR file.json.gz [...]
"""
import gzip, json, os, struct, sys

REGS = ['d0', 'd1', 'd2', 'd3', 'd4', 'd5', 'd6', 'd7',
        'a0', 'a1', 'a2', 'a3', 'a4', 'a5', 'a6', 'usp', 'ssp', 'sr', 'pc']


def state(s):
    out = struct.pack('<19I', *[s[r] & 0xFFFFFFFF for r in REGS])
    out += struct.pack('<HHHH', s['prefetch'][0], s['prefetch'][1], len(s['ram']), 0)
    out += b''.join(struct.pack('<I', (a & 0xFFFFFF) << 8 | v) for a, v in s['ram'])
    return out


def flags(t):
    f = 0
    for tr in t['transactions']:
        if tr[0] == 'r' and tr[2] in (5, 6) and tr[3] < 0x400 and tr[3] in range(0, 0x400):
            # A supervisor read of the vector table after stacking = exception.
            if tr[3] in (12, 14):
                f |= 1
            else:
                f |= 2
    # Plain reads of low RAM by the instruction itself are not exceptions:
    # require a stack write before the vector read.
    seen_w = False
    real = 0
    for tr in t['transactions']:
        if tr[0] == 'w':
            seen_w = True
        if tr[0] == 'r' and seen_w and tr[3] < 0x400 and tr[2] in (5, 6):
            real |= 1 if tr[3] in (12, 14) else 2
    return f & real if real else 0


def main():
    outdir = sys.argv[1]
    for path in sys.argv[2:]:
        tests = json.load(gzip.open(path))
        name = os.path.basename(path).replace('.json.gz', '')
        with open(os.path.join(outdir, name + '.bin'), 'wb') as o:
            o.write(b'S68K' + struct.pack('<I', len(tests)))
            for t in tests:
                o.write(struct.pack('<HH', flags(t), t['length']))
                o.write(state(t['initial']))
                o.write(state(t['final']))


if __name__ == '__main__':
    main()
