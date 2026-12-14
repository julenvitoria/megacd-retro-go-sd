#!/usr/bin/env python3
"""
mdsmoke.py — a tiny Mega Drive ROM to smoke-test the 68000 core inside
Gwenesis (gwemu first, then the console). Hand-assembled.

    tools/mdsmoke.py OUT.md

What it does:
- TMSS, VDP set-up (display on, V-int on), interrupts on.
- Main loop: fills 1 KB of RAM with a counter (MOVE.L (An)+, ADD.L, ADDQ,
  DBRA), calls a subroutine (BSR, MOVEM to and from the stack, MULU, LSL,
  EOR, RTS), and keeps a checksum.
- V-int (level 6): counts frames in RAM and writes counter * 2 to colour 0
  of CRAM (the background): the screen cycles through reds and greens, one
  step per frame. Ends with RTE (Musashi through the core's fallback).

A frozen colour means the CPU or the interrupts stopped.
"""
import struct
import sys


def w(*words):
    return b''.join(struct.pack('>H', x & 0xFFFF) for x in words)


def l32(v):
    return w(v >> 16, v)


def build():
    rom = bytearray(0x10000)
    code = bytearray()
    base = 0x200
    labels = {}

    def here():
        return base + len(code)

    # --- start ---
    code += w(0x1039) + l32(0xA10001)           # move.b $A10001,d0
    code += w(0x0200, 0x000F)                   # andi.b #$0F,d0
    code += w(0x670A)                           # beq.s +10 (skip the next 10 bytes)
    code += w(0x23FC) + l32(0x53454741) + l32(0xA14000)   # move.l #'SEGA',$A14000
    code += w(0x43F9) + l32(0xC00004)           # lea $C00004,a1
    for reg in (0x8004, 0x8164, 0x8F02, 0x8C81, 0x8700):
        code += w(0x32BC, reg)                  # move.w #reg,(a1)
    code += w(0x46FC, 0x2000)                   # move.w #$2000,sr
    labels['main'] = here()
    code += w(0x45F9) + l32(0xFF0000)           # lea $FF0000,a2
    code += w(0x343C, 0x00FF)                   # move.w #255,d2
    labels['loop'] = here()
    code += w(0x24C1)                           # move.l d1,(a2)+
    code += w(0xD681)                           # add.l d1,d3
    code += w(0x5281)                           # addq.l #1,d1
    code += w(0x51CA, (labels['loop'] - (here() + 2)) & 0xFFFF)   # dbra d2,loop
    bsr_at = here()
    code += w(0x6100, 0)                        # bsr.w sub (patched)
    code += w(0x23C3) + l32(0xFF8004)           # move.l d3,$FF8004 (checksum)
    code += w(0x6000, (labels['main'] - (here() + 2)) & 0xFFFF)   # bra.w main
    labels['sub'] = here()
    code += w(0x48E7, 0xFFFE)                   # movem.l d0-d7/a0-a6,-(sp)
    code += w(0x3801)                           # move.w d1,d4
    code += w(0xC8FC, 0x0003)                   # mulu.w #3,d4
    code += w(0xE58C)                           # lsl.l #2,d4
    code += w(0xB985)                           # eor.l d4,d5
    code += w(0x4CDF, 0x7FFF)                   # movem.l (sp)+,d0-d7/a0-a6
    code += w(0x4E75)                           # rts
    labels['vbl'] = here()
    code += w(0x48E7, 0x8080)                   # movem.l d0/a0,-(sp)
    code += w(0x5279) + l32(0xFF8000)           # addq.w #1,$FF8000
    code += w(0x23FC) + l32(0xC0000000) + l32(0xC00004)   # move.l #$C0000000,$C00004
    code += w(0x3039) + l32(0xFF8000)           # move.w $FF8000,d0
    code += w(0xD040)                           # add.w d0,d0
    code += w(0x33C0) + l32(0xC00000)           # move.w d0,$C00000
    code += w(0x4CDF, 0x0101)                   # movem.l (sp)+,d0/a0
    code += w(0x4E73)                           # rte
    labels['other'] = here()
    code += w(0x4E73)                           # rte (any other exception)

    off = bsr_at - base + 2
    code[off:off + 2] = w(labels['sub'] - (bsr_at + 2))

    struct.pack_into('>I', rom, 0, 0x00FFFE00)            # SSP
    struct.pack_into('>I', rom, 4, base)                  # PC
    for v in range(2, 64):
        struct.pack_into('>I', rom, v * 4, labels['other'])
    struct.pack_into('>I', rom, 30 * 4, labels['vbl'])    # level 6 autovector
    hdr = b'SEGA MEGA DRIVE (C)JV   2026.DEC'
    rom[0x100:0x100 + len(hdr)] = hdr
    name = b'CPU68K SMOKE TEST'.ljust(48)
    rom[0x120:0x150] = name
    rom[0x150:0x180] = name
    rom[0x1A0:0x1A8] = struct.pack('>II', 0, len(rom) - 1)
    rom[0x1A8:0x1B0] = struct.pack('>II', 0xFF0000, 0xFFFFFF)
    rom[0x1F0:0x1F3] = b'JUE'
    rom[base:base + len(code)] = code
    return bytes(rom)


if __name__ == '__main__':
    open(sys.argv[1], 'wb').write(build())
