#!/usr/bin/env python3
"""
gen68k.py — generates the Thumb-2 68000 core (Cortex-M7).

    tools/gen68k.py OUTDIR MUSASHI_DIR
        -> OUTDIR/cpu68k_gen.S, cpu68k_table.c, cpu68k_fallback.h

One handler per (operation, size, addressing modes); register fields are
decoded at run time. Opcodes without a native handler go to Musashi
(cpu68k_fallback at the end of src/m68k/m68kcpu.c, built with -DCPU68K)
through a small thunk per Musashi handler, so the core is complete from the
start and gets faster as families are added. Every family is checked with
test68k/ (SingleStepTests on QEMU's Cortex-M7).

Register use inside the core
    r0  opcode (from the dispatch)       r6  cycles left - 1 (master cycles)
    r1  68000 address for memory access   r7  jump table (65536 entries)
    r2  value to write                    r8  maps per 64 KB bank: read,
    r3  value read / scratch              r9  write (r8+1024), fetch (r8+2048)
    A map entry is host base - (bank << 16), so host = entry + (address &
    0xFFFFFF); 0 = through the memory_map handlers. (A base of 0 is real:
    Gwenesis keeps the 68000 RAM in ITCM, at address 0.)
    r12 scratch                           r10 X flag in bit 29 (ARM C position)
    r4  &m68k.dar[0] (D0-D7, A0-A7...)    r11 0
    r5  host address of the next opcode word (the 68000 PC)
    APSR N Z C V = the 68000 flags, C NOT inverted (68000 sense).

Nothing between two instructions touches the APSR: handlers use the
non-flag-setting encodings for their own arithmetic (the assembler keeps
"add" and "adds" apart in unified syntax).
"""
import os
import re
import sys

MUL = 7          # master cycles per 68000 cycle (Gwenesis' unit)

# ---------------------------------------------------------------------------
# Addressing modes
# ---------------------------------------------------------------------------
# name: (mode bits, reg bits or None = any register)
EA = {
    'dn':   (0, None), 'an':  (1, None), 'ai':  (2, None), 'pi': (3, None),
    'pd':   (4, None), 'di':  (5, None), 'ix':  (6, None),
    'aw':   (7, 0), 'al': (7, 1), 'pcdi': (7, 2), 'pcix': (7, 3), 'imm': (7, 4),
}
MEM = ['ai', 'pi', 'pd', 'di', 'ix', 'aw', 'al', 'pcdi', 'pcix']
ALL = ['dn', 'an'] + MEM + ['imm']
DATA = ['dn'] + MEM + ['imm']                       # data addressing
ALTMEM = ['ai', 'pi', 'pd', 'di', 'ix', 'aw', 'al']  # memory alterable
DATALT = ['dn'] + ALTMEM                            # data alterable
CTRL = ['ai', 'di', 'ix', 'aw', 'al', 'pcdi', 'pcix']

# Effective-address calculation time (68000 UM table 8-1).
EA_BW = {'dn': 0, 'an': 0, 'ai': 4, 'pi': 4, 'pd': 6, 'di': 8, 'ix': 10,
         'aw': 8, 'al': 12, 'pcdi': 8, 'pcix': 10, 'imm': 4}
EA_L = {'dn': 0, 'an': 0, 'ai': 8, 'pi': 8, 'pd': 10, 'di': 12, 'ix': 14,
        'aw': 12, 'al': 16, 'pcdi': 12, 'pcix': 14, 'imm': 8}

SIZES = {'b': 1, 'w': 2, 'l': 4}


def ea_time(mode, size):
    return (EA_L if size == 'l' else EA_BW)[mode]


def ea_codes(mode):
    """(mode bits, list of reg values) for an addressing mode."""
    m, r = EA[mode]
    return m, ([r] if r is not None else list(range(8)))


# ---------------------------------------------------------------------------
# Handler builder
# ---------------------------------------------------------------------------
class Handler:
    def __init__(self, gen, name):
        self.gen = gen
        self.name = name
        self.lines = []
        self.cold = []
        self.musashi = None             # (a thunk: the Musashi handler)
        self.n = 0
        self.cyc = 0

    def e(self, *lines):
        self.lines.extend(lines)

    def lab(self):
        self.n += 1
        return '.L%s_%d' % (self.name, self.n)

    def cycles(self, c):
        """Charge c 68000 cycles (no flags touched)."""
        if c:
            self.e('subw r6, r6, #%d' % (c * MUL))
            self.cyc = max(self.cyc, c)

    def dispatch(self, check=False, poll=False):
        self.e('DISPATCH_CHECK' if check else 'DISPATCH_POLL' if poll else 'DISPATCH')

    # -- register fields --------------------------------------------------
    def reg_index(self, pos, dst):
        """dst = register number (0-7) from opcode bits pos..pos+2."""
        if pos == 0:
            self.e('and %s, r0, #7' % dst)
        else:
            self.e('ubfx %s, r0, #%d, #3' % (dst, pos))

    def reg_ptr(self, pos, dst):
        """dst = r4 + 4 * reg: [dst] is Dn, [dst, #32] is An."""
        self.reg_index(pos, dst)
        self.e('add %s, r4, %s, lsl #2' % (dst, dst))

    # -- effective address -> r1 ----------------------------------------
    def ea_addr(self, mode, pos, size, flags_live, a7=False):
        """Address of a memory operand into r1. Uses r3 and r12.
        flags_live: the APSR must survive (it holds this instruction's
        result, or the instruction does not change the flags)."""
        inc = SIZES[size]
        if size == 'b' and a7:
            inc = 2
        if mode == 'ai':
            self.reg_ptr(pos, 'r3')
            self.e('ldr r1, [r3, #32]')
        elif mode == 'pi':
            self.reg_ptr(pos, 'r3')
            self.e('ldr r1, [r3, #32]',
                   'add r12, r1, #%d' % inc,
                   'str r12, [r3, #32]')
        elif mode == 'pd':
            self.reg_ptr(pos, 'r3')
            self.e('ldr r1, [r3, #32]',
                   'sub r1, r1, #%d' % inc,
                   'str r1, [r3, #32]')
        elif mode == 'di':
            self.reg_ptr(pos, 'r3')
            self.e('ldr r1, [r3, #32]',
                   'ldrsh r12, [r5], #2',
                   'add r1, r1, r12')
        elif mode == 'aw':
            self.e('ldrsh r1, [r5], #2')
        elif mode == 'al':
            self.e('ldr r1, [r5], #4',
                   'ror r1, r1, #16')
        elif mode == 'pcdi':
            self.e('ldr r1, [r4, #OFF_PCBIAS]',
                   'sub r1, r5, r1',
                   'ldrsh r12, [r5], #2',
                   'add r1, r1, r12')
        elif mode in ('ix', 'pcix'):
            if mode == 'ix':
                self.reg_ptr(pos, 'r3')
                self.e('ldr r1, [r3, #32]')
            else:
                self.e('ldr r1, [r4, #OFF_PCBIAS]',
                       'sub r1, r5, r1')
            self.e('ldrh r12, [r5], #2',
                   'sxtb r3, r12',
                   'add r1, r1, r3',
                   'lsr r3, r12, #12',
                   'ldr r3, [r4, r3, lsl #2]')
            if flags_live:
                # Word index without touching the flags: shift by 16 or 0.
                self.e('ubfx r12, r12, #11, #1',
                       'eor r12, r12, #1',
                       'lsl r12, r12, #4',
                       'lsl r3, r3, r12',
                       'asr r3, r3, r12')
            else:
                self.e('tst r12, #0x800',
                       'it eq',
                       'sxtheq r3, r3')
            self.e('add r1, r1, r3')
        else:
            raise ValueError(mode)

    # -- memory ----------------------------------------------------------
    def read(self, size):
        """r3 = value at r1 (zero-extended for .b/.w). Uses r12."""
        slow = self.lab()
        back = self.lab()
        self.e('ubfx r12, r1, #16, #8',
               'ldr r3, [r8, r12, lsl #2]',
               'cbz r3, %s' % slow,
               'bic r12, r1, #0xFF000000')
        if size == 'b':
            self.e('eor r12, r12, #1',
                   'ldrb r3, [r3, r12]')
        elif size == 'w':
            self.e('ldrh r3, [r3, r12]')
        else:
            self.e('ldr r3, [r3, r12]',
                   'ror r3, r3, #16')
        self.e(back + ':')
        self.cold += [slow + ':',
                      'bl cpu68k_rd%d_slow' % (SIZES[size] * 8),
                      'b %s' % back]

    def write(self, size):
        """[r1] = r2. Uses r3, r12; r2 is lost for .l."""
        slow = self.lab()
        back = self.lab()
        self.e('ubfx r12, r1, #16, #8',
               'ldr r3, [r9, r12, lsl #2]',
               'cbz r3, %s' % slow,
               'bic r12, r1, #0xFF000000')
        if size == 'b':
            self.e('eor r12, r12, #1',
                   'strb r2, [r3, r12]')
        elif size == 'w':
            self.e('strh r2, [r3, r12]')
        else:
            self.e('ror r2, r2, #16',
                   'str r2, [r3, r12]')
        self.e(back + ':')
        self.cold += [slow + ':',
                      'bl cpu68k_wr%d_slow' % (SIZES[size] * 8),
                      'b %s' % back]

    # -- operands ---------------------------------------------------------
    def src_value(self, mode, size, pos=0, a7=False, flags_live=False):
        """r3 = source operand (register: whole 32 bits; memory/imm:
        zero-extended)."""
        if mode == 'dn':
            self.reg_index(pos, 'r3')
            self.e('ldr r3, [r4, r3, lsl #2]')
        elif mode == 'an':
            if pos == 0:
                self.e('and r3, r0, #15')            # mode 001: bit 3 set
                self.e('ldr r3, [r4, r3, lsl #2]')
            else:
                self.reg_ptr(pos, 'r3')
                self.e('ldr r3, [r3, #32]')
        elif mode == 'imm':
            if size == 'l':
                self.e('ldr r3, [r5], #4',
                       'ror r3, r3, #16')
            else:
                self.e('ldrh r3, [r5], #2')
        else:
            self.ea_addr(mode, pos, size, flags_live, a7)
            self.read(size)

    def set_nz(self, size, reg='r3'):
        """N, Z from reg's low size bits; V = C = 0."""
        sh = {'b': 24, 'w': 16, 'l': 0}[size]
        if sh:
            self.e('cmn r11, %s, lsl #%d' % (reg, sh))
        else:
            self.e('cmn r11, %s' % reg)

    def store_dn(self, size, pos, val='r3', idx='r12'):
        self.reg_index(pos, idx)
        op = {'b': 'strb', 'w': 'strh', 'l': 'str'}[size]
        self.e('%s %s, [r4, %s, lsl #2]' % (op, val, idx))

    # -- arithmetic -------------------------------------------------------
    def alu(self, op, size, a, b, out):
        """out = a OP b with the 68000 flags in the APSR (X in r10 for add
        and sub). Byte/word results of add/sub are left top-aligned in out
        (use unshift()); logical ones are not shifted. r12 is scratch, out
        may be a or b."""
        sh = {'b': 24, 'w': 16, 'l': 0}[size]
        lsl = (', lsl #%d' % sh) if sh else ''
        if op == 'add':
            if sh:
                self.e('lsl r12, %s, #%d' % (a, sh),
                       'adds %s, r12, %s%s' % (out, b, lsl))
            else:
                self.e('adds %s, %s, %s' % (out, a, b))
            self.e('mrs r10, apsr')
        elif op in ('sub', 'cmp'):
            if sh:
                self.e('lsl r12, %s, #%d' % (a, sh))
                a = 'r12'
            if op == 'sub':
                self.e('subs %s, %s, %s%s' % (out, a, b, lsl),
                       'mrs r10, apsr',
                       'eor r10, r10, #0x20000000',     # borrow, not carry
                       'msr APSR_nzcvq, r10')
            else:
                self.e('cmp %s, %s%s' % (a, b, lsl),
                       'mrs r12, apsr',
                       'eor r12, r12, #0x20000000',
                       'msr APSR_nzcvq, r12')
        elif op in ('and', 'or', 'eor'):
            arm = {'and': 'and', 'or': 'orr', 'eor': 'eor'}[op]
            self.e('%s %s, %s, %s' % (arm, out, a, b))
            self.set_nz(size, out)
        else:
            raise ValueError(op)

    def unshift(self, op, size, reg):
        """Bring a top-aligned add/sub result back to the low bits."""
        sh = {'b': 24, 'w': 16, 'l': 0}[size]
        if sh and op in ('add', 'sub'):
            self.e('lsr %s, %s, #%d' % (reg, reg, sh))

    # -- read-modify-write destination ---------------------------------
    def dst_load(self, mode, size, pos=0, a7=False, flags_live=False):
        """r3 = destination operand; Dn: r1 = register number, memory:
        r1 = address. Keeps r2."""
        if mode == 'dn':
            self.reg_index(pos, 'r1')
            self.e('ldr r3, [r4, r1, lsl #2]')
        else:
            self.ea_addr(mode, pos, size, flags_live, a7)
            self.read(size)

    def dst_store(self, mode, size, val='r2'):
        """Store val where dst_load found the operand."""
        if mode == 'dn':
            op = {'b': 'strb', 'w': 'strh', 'l': 'str'}[size]
            self.e('%s %s, [r4, r1, lsl #2]' % (op, val))
        else:
            if val != 'r2':
                self.e('mov r2, %s' % val)
            self.write(size)

    # -- control flow -------------------------------------------------------
    def jump(self, reg='r1'):
        """68000 PC = reg (any address): r5 and the PC bias. Uses r3, r12."""
        self.e('ubfx r12, %s, #16, #8' % reg,
               'add r3, r8, #2048',                # cpu68k_maps[2]: fetch
               'ldr r3, [r3, r12, lsl #2]')
        # GWENESIS_MCD: 0 = a page of handlers only (a 1M Word-RAM bank): r5
        # goes to a 0000 that h_zero knows, and cpu68k_run() goes on from there
        far, back = self.lab(), self.lab()
        self.e('#ifdef GWENESIS_MCD', 'cbz r3, %s' % far, '#endif',
               'bic r12, %s, #0xFF000000' % reg,
               'add r5, r3, r12',
               back + ':',
               'sub r12, r5, %s' % reg,
               'str r12, [r4, #OFF_PCBIAS]')
        self.cold += ['#ifdef GWENESIS_MCD', far + ':',
                      'ldr r5, =cpu68k_nofetch', 'b ' + back, '#endif']

    def pc_to(self, reg, plus=0):
        """reg = 68000 address of the next word (r5)."""
        self.e('ldr %s, [r4, #OFF_PCBIAS]' % reg,
               'sub %s, r5, %s' % (reg, reg))
        if plus:
            self.e('add %s, %s, #%d' % (reg, reg, plus))

    def push_long(self):
        """A7 -= 4; [A7] = r2 (long). Uses r1, r3, r12."""
        self.e('ldr r1, [r4, #60]',
               'sub r1, r1, #4',
               'str r1, [r4, #60]')
        self.write('l')

    def keep_opcode(self):
        """The slow writes want the opcode in r0 (SLOW_CALL). A handler that has
        reused r0 by then gives the first of its opcodes in r12 instead."""
        used = any(re.match(r'(?!str|cmp|cmn|tst|teq|push|msr|b\b|cb)\w+(\.w)? r0,', l)
                   for l in self.lines)
        ops = [i for i, idx in enumerate(self.gen.table) if idx == self.idx] if used else []
        if not ops:
            return
        cold = []
        for l in self.cold:
            m = re.match(r'bl (cpu68k_wr\d+_slow)$', l)
            if m:
                cold += ['movw r12, #0x%04X' % ops[0], 'bl %s_op' % m.group(1)]
            else:
                cold.append(l)
        self.cold = cold

    def check_end(self, hot):
        """Mega-CD: is the run over? after the instructions of more than 12
        cycles that use memory too, and after all those that are not in ITCM.
        With the check only at the branches a CPU went past the end by a whole
        MOVEM and what followed it, and could write a register ahead of the
        other CPU, which does it earlier: Lunar - Eternal Blue stopped for good at its title.
        (The short ones in ITCM have no room for it.)"""
        if not hot or self.cyc > (HOT_CHECK if self.cold else 24):
            self.lines = ['DISPATCH_POLL' if l == 'DISPATCH' else l for l in self.lines]

    def text(self):
        out = ['', '    .thumb_func', '%s:' % self.name]
        out += ['    ' + l if not l.endswith(':') else l for l in self.lines]
        out += ['    ' + l if not l.endswith(':') else l for l in self.cold]
        return out


class Gen:
    def __init__(self):
        self.handlers = []          # Handler objects, index = position
        self.table = [0] * 65536    # opcode -> handler index (0 = fallback)
        self.owner = {}             # opcode -> family name, to catch overlaps

    def new(self, name):
        h = Handler(self, 'h_' + name)
        h.idx = len(self.handlers) + 2        # 0 = fallback, 1 = h_zero
        self.handlers.append(h)
        return h

    def assign(self, h, opcodes, family):
        idx = h.idx
        for op in opcodes:
            if op in self.owner:
                raise ValueError('opcode %04X: %s and %s' % (op, self.owner[op], family))
            self.owner[op] = family
            self.table[op] = idx


# ---------------------------------------------------------------------------
# Families
# ---------------------------------------------------------------------------
def ea_variants(mode, size):
    """Split byte (An)+/-(An) into A0-A6 and A7 (which moves by 2)."""
    m, regs = ea_codes(mode)
    if size == 'b' and mode in ('pi', 'pd'):
        return [(False, m, list(range(7)), ''), (True, m, [7], '_a7')]
    return [(False, m, regs, '')]


def gen_move(g):
    """MOVE.b/.w/.l <ea>,<ea> and MOVEA.w/.l <ea>,An."""
    szcode = {'b': 1, 'l': 2, 'w': 3}
    dsts = ['dn', 'an'] + ALTMEM
    for size in 'bwl':
        for src in ALL:
            if size == 'b' and src == 'an':
                continue
            for s7, sm, sregs, ssuf in ea_variants(src, size):
                for dst in dsts:
                    if dst == 'an' and size == 'b':
                        continue
                    for d7, dm, dregs, dsuf in ea_variants(dst, size):
                        name = 'move%s_%s%s_%s%s' % (size, src, ssuf, dst, dsuf)
                        h = g.new(name)
                        h.src_value(src, size, 0, s7, flags_live=(dst == 'an'))
                        if dst == 'an':
                            # MOVEA: no flags, word is sign-extended.
                            if size == 'w':
                                h.e('sxth r3, r3')
                            h.reg_ptr(9, 'r12')
                            h.e('str r3, [r12, #32]')
                            cyc = 4 + ea_time(src, size)
                        else:
                            h.set_nz(size)
                            if dst == 'dn':
                                h.store_dn(size, 9)
                            else:
                                h.e('mov r2, r3')
                                h.ea_addr(dst, 9, size, True, d7)
                                h.write(size)
                            dt = ea_time(dst, size)
                            if dst == 'pd':
                                dt -= 2      # -(An) as a MOVE destination
                            cyc = 4 + ea_time(src, size) + dt
                        h.cycles(cyc)
                        h.dispatch()
                        ops = [(szcode[size] << 12) | (dr << 9) | (dm << 6) | (sm << 3) | sr
                               for sr in sregs for dr in dregs]
                        g.assign(h, ops, 'move')


def gen_moveq(g):
    h = g.new('moveq')
    h.e('sxtb r3, r0')
    h.set_nz('l')
    h.store_dn('l', 9)
    h.cycles(4)
    h.dispatch()
    g.assign(h, [0x7000 | (r << 9) | d for r in range(8) for d in range(256)], 'moveq')


def gen_nop(g):
    h = g.new('nop')
    h.cycles(4)
    h.dispatch()
    g.assign(h, [0x4E71], 'nop')


COND = ['t', 'f', 'hi', 'ls', 'cc', 'cs', 'ne', 'eq',
        'vc', 'vs', 'pl', 'mi', 'ge', 'lt', 'gt', 'le']


def branch_if(h, cond, target):
    """Branch to target when the 68000 condition holds (C in 68000 sense)."""
    if cond == 't':
        h.e('b %s' % target)
    elif cond == 'f':
        pass
    elif cond == 'hi':                  # !C && !Z
        skip = h.lab()
        h.e('bcs %s' % skip, 'bne %s' % target, skip + ':')
    elif cond == 'ls':                  # C || Z
        h.e('bcs %s' % target, 'beq %s' % target)
    else:
        h.e('b%s %s' % (cond, target))


def gen_bcc(g):
    """Bcc/BRA .s and .w (BSR is separate)."""
    for c in range(16):
        cond = COND[c]
        if cond == 'f':
            continue                    # 0x61xx = BSR
        # .s: displacement in the opcode (00 = .w, FF = odd target).
        h = g.new('b%s_s' % cond)
        taken = h.lab()
        if cond == 't':
            h.e('sxtb r3, r0', 'add r5, r5, r3')
            h.cycles(10)
            h.dispatch(check=True)
        else:
            branch_if(h, cond, taken)
            h.cycles(8)
            h.dispatch(poll=cond in POLL)
            h.e(taken + ':', 'sxtb r3, r0', 'add r5, r5, r3')
            h.cycles(10)
            h.dispatch(check=True)
        idle = cond in ('ne', 'eq')
        g.assign(h, [0x6000 | (c << 8) | d for d in range(1, 255) if not (idle and d in (0xFA, 0xF8, 0xF6)) and not (cond == 't' and d == 0xFE)
                     and not (cond in VC_WAIT and d == 0xFC)], 'bcc')
        if cond in VC_WAIT:
            gen_bcc_vcounter(g, c, cond)
        if cond == 't':
            gen_bra_self(g)
        if idle:
            gen_bcc_idle(g, c, cond)
            gen_bcc_vblank(g, c, cond, 0xF8)
            gen_bcc_vblank(g, c, cond, 0xF6)
        # .w
        h = g.new('b%s_w' % cond)
        taken = h.lab()
        if cond == 't':
            h.e('ldrsh r3, [r5]', 'add r5, r5, r3')
            h.cycles(10)
            h.dispatch(check=True)
        else:
            branch_if(h, cond, taken)
            h.e('add r5, r5, #2')
            h.cycles(12)
            h.dispatch(poll=cond in POLL)
            h.e(taken + ':', 'ldrsh r3, [r5]', 'add r5, r5, r3')
            h.cycles(10)
            h.dispatch(check=True)
        g.assign(h, [0x6000 | (c << 8)], 'bcc')


# Ways out of a wait for a flag (TST or BTST, then one of these, not taken).
# They look at the cycles too: two CPUs talk through flags that are up for
# some 50 cycles, and a CPU that ran past its time after its wait raised and
# lowered its flag before the other one could look (Anett Futatabi's Word RAM
# swap: the SUB-CPU ran 90 cycles more, and the game never started).
POLL = ('ne', 'eq', 'mi', 'pl')
VC_WAIT = ('hi', 'ls', 'cc', 'cs', 'ne', 'gt', 'le', 'lt', 'ge')
VC_WAIT_W = ('hi', 'ls', 'gt', 'le')         # a word: not the ones that turn on V == and H


def gen_bcc_vcounter(g, c, cond):
    """B<cc>.S *-2 after CMP.B (An),Dn with An = $C00008: the main CPU waiting
    for a line of the picture (Jaguar XJ220, to change the colour of the
    road's stripes: a fifth of the console's time). The V counter only changes
    with the line, and a run ends with the line or before: all the turns left
    in the run at once but the last, with the same cycles. CMP.W reads the H
    counter too, which does not matter when the low byte of Dn is 0
    (SoulStar: CMP.W (A5),D0 / BGT with D0 = line << 8)."""
    h = g.new('b%s_s_vc' % cond)
    taken = h.lab()
    no = h.lab()
    branch_if(h, cond, taken)
    h.cycles(8)
    h.dispatch()
    h.e(taken + ':', 'sub r5, r5, #4')      # back to the CMP
    h.cycles(10)
    h.e('#if defined(CPU68K_IDLE_SKIP) && defined(GWENESIS_MCD)',
        'mrs r12, apsr',
        'cmp r6, #0', 'ble ' + no,
        'ldrh r1, [r5]', 'movw r3, #0x%X' % (0xF1B8 if cond in VC_WAIT_W else 0xF1F8), 'and r3, r3, r1',
        'movw r2, #0xB010', 'cmp r3, r2', 'bne ' + no)
    if cond in VC_WAIT_W:
        byte = h.lab()
        h.e('tst r1, #0x40', 'beq ' + byte,
            'ubfx r2, r1, #9, #3', 'ldrb r2, [r4, r2, lsl #2]', 'cmp r2, #0', 'bne ' + no,
            byte + ':')
    h.e('and r2, r1, #7',
        'add r2, r4, r2, lsl #2', 'ldr r2, [r2, #32]', 'lsl r2, r2, #8',
        'ldr r3, =0xC0000800', 'cmp r2, r3', 'bne ' + no,
        'ldr r1, =m68k + OFF_DAR_ABS', 'cmp r4, r1', 'bne ' + no,
        'mov r1, #%d' % (18 * MUL),           # CMP + the branch
        'udiv r2, r6, r1', 'mls r6, r2, r1, r6',
        no + ':', 'msr APSR_nzcvq, r12',
        '#endif')
    h.dispatch(check=True)
    g.assign(h, [0x6000 | (c << 8) | 0xFC], 'bcc')


def gen_bra_self(g):
    """BRA.S *: waiting for an interrupt, which comes at a run boundary.
    All the turns left in the run at once, with the same cycles."""
    h = g.new('bra_self')
    h.e('#ifdef CPU68K_IDLE_SKIP',
        'bic r2, r6, r6, asr #31',            # (the last turn may start past the end)
        'mov r1, #%d' % (10 * MUL),
        'udiv r2, r2, r1', 'mls r6, r2, r1, r6',
        '#endif',
        'sub r5, r5, #2')
    h.cycles(10)
    h.dispatch(check=True)
    g.assign(h, [0x60FE], 'bcc')


def gen_bcc_idle(g, c, cond):
    """B<ne|eq>.S *-4 after TST.B/.W (xxx).W: the main CPU waiting for an
    interrupt handler to change a byte of its RAM (Sonic's wait for VBlank,
    and most games'). Taken, it ends the run: the CPU would only loop until
    the next interrupt, which comes at a run boundary anyway. Not for the
    SUB-CPU (its $FFFF8xxx are the gate array registers, which the main CPU
    writes)."""
    h = g.new('b%s_s_idle' % cond)
    taken = h.lab()
    no = h.lab()
    branch_if(h, cond, taken)
    h.cycles(8)
    h.dispatch(poll=True)
    h.e(taken + ':', 'sub r5, r5, #6')      # back to the TST
    h.cycles(10)
    h.e('#ifdef CPU68K_IDLE_SKIP',
        'mrs r12, apsr',
        'ldrh r1, [r5]', 'bic r1, r1, #0x40', 'movw r2, #0x4A38', 'cmp r1, r2', 'bne ' + no,
        'ldrsh r1, [r5, #2]', 'cmp r1, #0', 'bge ' + no,          # (xxx).W in $FFFF8000-$FFFFFFFF
        'ldr r1, =m68k + OFF_DAR_ABS', 'cmp r4, r1', 'bne ' + no,
        'mov r6, #-1',                        # the rest of the run
        no + ':', 'msr APSR_nzcvq, r12',
        '#endif')
    h.dispatch(check=True)
    g.assign(h, [0x6000 | (c << 8) | 0xFA], 'bcc')


def gen_bcc_vblank(g, c, cond, d):
    """B<ne|eq>.S back to a BTST #3 of the VDP status, d16(An) or (xxx).L: the
    main CPU waiting for the VBlank, or for its end (Fatal Fury Special: up to
    2000 turns a frame, a fifth of its instructions). The flag changes between
    two runs only: all the turns left in the run at once, with the same
    cycles."""
    h = g.new('b%s_s_vb%d' % (cond, 254 - d))
    taken = h.lab()
    no = h.lab()
    branch_if(h, cond, taken)
    h.cycles(8)
    h.dispatch(poll=True)
    h.e(taken + ':', 'sub r5, r5, #%d' % (256 - d))      # back to the BTST
    h.cycles(10)
    h.e('#if defined(CPU68K_IDLE_SKIP) && defined(GWENESIS_MCD)',
        'mrs r12, apsr',
        'cmp r6, #0', 'ble ' + no,
        'ldrh r2, [r5, #2]', 'cmp r2, #3', 'bne ' + no,
        'ldrh r1, [r5]')
    if d == 0xF8:                       # BTST #3,d16(An)
        h.e('bic r3, r1, #7', 'movw r2, #0x0828', 'cmp r3, r2', 'bne ' + no,
            'and r1, r1, #7', 'add r1, r4, r1, lsl #2', 'ldr r1, [r1, #32]',
            'ldrsh r3, [r5, #4]', 'add r1, r1, r3')
    else:                               # BTST #3,(xxx).L
        h.e('movw r2, #0x0839', 'cmp r1, r2', 'bne ' + no,
            'ldrh r1, [r5, #4]', 'ldrh r3, [r5, #6]', 'orr r1, r3, r1, lsl #16')
    h.e('lsl r1, r1, #8', 'ldr r3, =0xC0000500', 'cmp r1, r3', 'bne ' + no,
        'ldr r1, =m68k + OFF_DAR_ABS', 'cmp r4, r1', 'bne ' + no,
        'mov r1, #%d' % ((26 if d == 0xF8 else 30) * MUL),   # BTST + the branch
        'udiv r2, r6, r1', 'mls r6, r2, r1, r6',
        no + ':', 'msr APSR_nzcvq, r12',
        '#endif')
    h.dispatch(check=True)
    g.assign(h, [0x6000 | (c << 8) | d], 'bcc')


def gen_lea(g):
    for mode in CTRL:
        m, regs = ea_codes(mode)
        h = g.new('lea_' + mode)
        h.ea_addr(mode, 0, 'l', True)
        h.reg_ptr(9, 'r12')
        h.e('str r1, [r12, #32]')
        h.cycles({'ai': 4, 'di': 8, 'ix': 12, 'aw': 8, 'al': 12, 'pcdi': 8, 'pcix': 12}[mode])
        h.dispatch()
        g.assign(h, [0x41C0 | (an << 9) | (m << 3) | r for an in range(8) for r in regs], 'lea')


SZ = {'b': 0, 'w': 1, 'l': 2}


def ops_for(base, mode, size, regs_hi=range(8), a7split=True):
    """(variant suffix, a7 flag, opcodes) for base | hi << 9 | ea."""
    out = []
    for a7, m, regs, suf in ea_variants(mode, size):
        out.append((suf, a7, [base | (r9 << 9) | (m << 3) | r for r9 in regs_hi for r in regs]))
    return out


def gen_alu(g):
    """ADD/SUB/CMP/AND/OR <ea>,Dn; ADD/SUB/AND/OR/EOR Dn,<ea>."""
    base = {'add': 0xD000, 'sub': 0x9000, 'cmp': 0xB000, 'and': 0xC000, 'or': 0x8000, 'eor': 0xB000}
    for op in ('add', 'sub', 'cmp', 'and', 'or'):
        for size in 'bwl':
            srcs = ALL if op in ('add', 'sub', 'cmp') else DATA
            for src in srcs:
                if src == 'an' and size == 'b':
                    continue
                for suf, a7, ops in ops_for(base[op] | (SZ[size] << 6), src, size):
                    h = g.new('%s%s_%s%s_dn' % (op, size, src, suf))
                    h.src_value(src, size, 0, a7)
                    h.e('ubfx r2, r0, #9, #3',
                        'ldr r1, [r4, r2, lsl #2]')
                    h.alu(op, size, 'r1', 'r3', 'r12')
                    if op != 'cmp':
                        h.unshift(op, size, 'r12')
                        h.e('%s r12, [r4, r2, lsl #2]' % {'b': 'strb', 'w': 'strh', 'l': 'str'}[size])
                    if size == 'l':
                        cyc = (8 if src in ('dn', 'an', 'imm') or op == 'cmp' and False else 6) + ea_time(src, size)
                        if op == 'cmp':
                            cyc = 6 + ea_time(src, size)
                    else:
                        cyc = 4 + ea_time(src, size)
                    h.cycles(cyc)
                    h.dispatch()
                    g.assign(h, ops, op)
    for op in ('add', 'sub', 'and', 'or', 'eor'):
        for size in 'bwl':
            dsts = DATALT if op == 'eor' else ALTMEM
            for dst in dsts:
                for suf, a7, ops in ops_for(base[op] | ((4 + SZ[size]) << 6), dst, size):
                    h = g.new('%s%s_dn_%s%s' % (op, size, dst, suf))
                    h.dst_load(dst, size, 0, a7)
                    h.e('ubfx r2, r0, #9, #3',
                        'ldr r2, [r4, r2, lsl #2]')
                    h.alu(op, size, 'r3', 'r2', 'r2')
                    h.unshift(op, size, 'r2')
                    h.dst_store(dst, size)
                    if dst == 'dn':
                        cyc = 8 if size == 'l' else 4
                    else:
                        cyc = (12 if size == 'l' else 8) + ea_time(dst, size)
                    h.cycles(cyc)
                    h.dispatch()
                    g.assign(h, ops, op)


def gen_adda(g):
    """ADDA/SUBA/CMPA .w/.l <ea>,An."""
    base = {'adda': 0xD000, 'suba': 0x9000, 'cmpa': 0xB000}
    for op in ('adda', 'suba', 'cmpa'):
        for size in 'wl':
            om = 3 if size == 'w' else 7
            for src in ALL:
                for suf, a7, ops in ops_for(base[op] | (om << 6), src, size):
                    h = g.new('%s%s_%s' % (op, size, src))
                    h.src_value(src, size, 0, a7, flags_live=(op != 'cmpa'))
                    if size == 'w':
                        h.e('sxth r3, r3')
                    h.reg_ptr(9, 'r2')
                    h.e('ldr r1, [r2, #32]')
                    if op == 'adda':
                        h.e('add r1, r1, r3', 'str r1, [r2, #32]')
                    elif op == 'suba':
                        h.e('sub r1, r1, r3', 'str r1, [r2, #32]')
                    else:
                        h.alu('cmp', 'l', 'r1', 'r3', 'r12')
                    if op == 'cmpa':
                        cyc = 6 + ea_time(src, size)
                    elif size == 'w':
                        cyc = 8 + ea_time(src, size)
                    else:
                        cyc = (8 if src in ('dn', 'an', 'imm') else 6) + ea_time(src, size)
                    h.cycles(cyc)
                    h.dispatch()
                    g.assign(h, ops, op)


def gen_addq(g):
    """ADDQ/SUBQ #1-8,<ea>."""
    for op, base in (('add', 0x5000), ('sub', 0x5100)):
        for size in 'bwl':
            for dst in ['dn', 'an'] + ALTMEM:
                if dst == 'an' and size == 'b':
                    continue
                for suf, a7, ops in ops_for(base | (SZ[size] << 6), dst, size):
                    h = g.new('%sq%s_%s%s' % (op, size, dst, suf))
                    # data 1-8 from bits 9-11 (0 = 8)
                    if dst == 'an':
                        h.e('sub r2, r0, #0x200',
                            'ubfx r2, r2, #9, #3',
                            'add r2, r2, #1')
                        h.e('and r1, r0, #7',
                            'add r1, r4, r1, lsl #2',
                            'ldr r3, [r1, #32]',
                            '%s r3, r3, r2' % op,
                            'str r3, [r1, #32]')
                        h.cycles(6 if size == 'l' else 8)     # as measured by the tests
                    else:
                        h.dst_load(dst, size, 0, a7)
                        h.e('sub r2, r0, #0x200',
                            'ubfx r2, r2, #9, #3',
                            'add r2, r2, #1')
                        h.alu(op, size, 'r3', 'r2', 'r2')
                        h.unshift(op, size, 'r2')
                        h.dst_store(dst, size)
                        if dst == 'dn' and op == 'add':
                            # Mega-CD (Genesis Plus GX): a counting loop is not a poll loop
                            h.e('#ifdef GWENESIS_MCD', 'mov r1, #0', 'str r1, [r4, #OFF_POLLDET]', '#endif')
                        if dst == 'dn':
                            h.cycles(8 if size == 'l' else 4)
                        else:
                            h.cycles((12 if size == 'l' else 8) + ea_time(dst, size))
                    h.dispatch()
                    g.assign(h, ops, op + 'q')


def gen_imm(g):
    """ORI/ANDI/SUBI/ADDI/EORI/CMPI #imm,<ea>."""
    base = {'or': 0x0000, 'and': 0x0200, 'sub': 0x0400, 'add': 0x0600, 'eor': 0x0A00, 'cmp': 0x0C00}
    for op in base:
        for size in 'bwl':
            for dst in DATALT:
                for suf, a7, ops in ops_for(base[op] | (SZ[size] << 6), dst, size, regs_hi=[0]):
                    h = g.new('%si%s_%s%s' % (op, size, dst, suf))
                    h.src_value('imm', size)
                    h.e('mov r2, r3')
                    h.dst_load(dst, size, 0, a7)
                    if op == 'cmp':
                        h.alu('cmp', size, 'r3', 'r2', 'r12')
                    else:
                        h.alu(op, size, 'r3', 'r2', 'r2')
                        h.unshift(op, size, 'r2')
                        h.dst_store(dst, size)
                    if dst == 'dn':
                        cyc = {'cmp': 14}.get(op, 16) if size == 'l' else 8
                    elif op == 'cmp':
                        cyc = (12 if size == 'l' else 8) + ea_time(dst, size)
                    else:
                        cyc = (20 if size == 'l' else 12) + ea_time(dst, size)
                    h.cycles(cyc)
                    h.dispatch()
                    g.assign(h, ops, op + 'i')


def gen_unary(g):
    """CLR, NEG, NOT, TST <ea>."""
    base = {'clr': 0x4200, 'neg': 0x4400, 'not': 0x4600, 'tst': 0x4A00}
    for op in base:
        for size in 'bwl':
            for dst in DATALT:
                for suf, a7, ops in ops_for(base[op] | (SZ[size] << 6), dst, size, regs_hi=[0]):
                    h = g.new('%s%s_%s%s' % (op, size, dst, suf))
                    sh = {'b': 24, 'w': 16, 'l': 0}[size]
                    if op == 'tst':
                        h.src_value(dst, size, 0, a7)
                        h.set_nz(size)
                        h.cycles(4 + ea_time(dst, size))
                    else:
                        if op == 'clr' and dst == 'dn':
                            h.reg_index(0, 'r1')
                        else:
                            h.dst_load(dst, size, 0, a7)
                        if op == 'clr':
                            h.e('mov r2, #0', 'cmn r11, r11')
                        elif op == 'not':
                            h.e('mvn r2, r3')
                            h.set_nz(size, 'r2')
                        else:   # neg: 0 - d
                            if sh:
                                h.e('lsl r12, r3, #%d' % sh)
                                h.e('rsbs r2, r12, #0')
                            else:
                                h.e('rsbs r2, r3, #0')
                            h.e('mrs r10, apsr',
                                'eor r10, r10, #0x20000000',
                                'msr APSR_nzcvq, r10')
                            if sh:
                                h.e('lsr r2, r2, #%d' % sh)
                        h.dst_store(dst, size)
                        if dst == 'dn':
                            h.cycles(6 if size == 'l' else 4)
                        else:
                            h.cycles((12 if size == 'l' else 8) + ea_time(dst, size))
                    h.dispatch()
                    g.assign(h, ops, op)


def gen_misc(g):
    """EXT, SWAP, EXG."""
    h = g.new('extw')
    h.e('and r1, r0, #7', 'ldr r3, [r4, r1, lsl #2]', 'sxtb r3, r3')
    h.set_nz('w')
    h.e('strh r3, [r4, r1, lsl #2]')
    h.cycles(4)
    h.dispatch()
    g.assign(h, [0x4880 | r for r in range(8)], 'ext')
    h = g.new('extl')
    h.e('and r1, r0, #7', 'ldr r3, [r4, r1, lsl #2]', 'sxth r3, r3')
    h.set_nz('l')
    h.e('str r3, [r4, r1, lsl #2]')
    h.cycles(4)
    h.dispatch()
    g.assign(h, [0x48C0 | r for r in range(8)], 'ext')
    h = g.new('swap')
    h.e('and r1, r0, #7', 'ldr r3, [r4, r1, lsl #2]', 'ror r3, r3, #16')
    h.set_nz('l')
    h.e('str r3, [r4, r1, lsl #2]')
    h.cycles(4)
    h.dispatch()
    g.assign(h, [0x4840 | r for r in range(8)], 'swap')
    # EXG: Dx,Dy (01000), Ax,Ay (01001), Dx,Ay (10001)
    for name, mode, xoff, yoff in (('dd', 0x08, 0, 0), ('aa', 0x09, 32, 32), ('da', 0x11, 0, 32)):
        h = g.new('exg_' + name)
        h.reg_ptr(9, 'r1')
        h.reg_ptr(0, 'r2')
        h.e('ldr r3, [r1, #%d]' % xoff, 'ldr r12, [r2, #%d]' % yoff,
            'str r12, [r1, #%d]' % xoff, 'str r3, [r2, #%d]' % yoff)
        h.cycles(6)
        h.dispatch()
        g.assign(h, [0xC100 | (x << 9) | (mode << 3) | y for x in range(8) for y in range(8)], 'exg')


def cond_value(h, cond, reg):
    """reg = 0xFF if the condition holds, else 0 (flags untouched)."""
    yes, done = h.lab(), h.lab()
    if cond == 't':
        h.e('mov %s, #0xFF' % reg)
        return
    if cond == 'f':
        h.e('mov %s, #0' % reg)
        return
    branch_if(h, cond, yes)
    h.e('mov %s, #0' % reg, 'b %s' % done, yes + ':', 'mov %s, #0xFF' % reg, done + ':')


def gen_scc(g):
    for c in range(16):
        cond = COND[c]
        for dst in DATALT:
            for suf, a7, ops in ops_for(0x50C0 | (c << 8), dst, 'b', regs_hi=[0]):
                h = g.new('s%s_%s%s' % (cond, dst, suf))
                if dst == 'dn':
                    h.reg_index(0, 'r1')
                    cond_value(h, cond, 'r2')
                    h.e('strb r2, [r4, r1, lsl #2]')
                    # 4 cycles when false, 6 when true
                    h.e('ubfx r3, r2, #0, #1',
                        'subw r6, r6, #%d' % (4 * MUL),
                        'sub r6, r6, r3, lsl #4',          # + 2 * 7 = 16 - 2
                        'add r6, r6, r3, lsl #1')
                else:
                    h.ea_addr(dst, 0, 'b', True, a7)
                    cond_value(h, cond, 'r2')
                    h.write('b')
                    h.cycles(8 + ea_time(dst, 'b'))
                h.dispatch()
                g.assign(h, ops, 'scc')


def gen_dbcc(g):
    for c in range(16):
        cond = COND[c]
        h = g.new('db%s' % cond)
        true_, expired = h.lab(), h.lab()
        if cond == 't':
            h.e('add r5, r5, #2')
            h.cycles(12)
            h.dispatch()
        else:
            branch_if(h, cond, true_)
            h.e('and r1, r0, #7',
                'ldrh r3, [r4, r1, lsl #2]',
                'sub r3, r3, #1',
                'strh r3, [r4, r1, lsl #2]',
                'add r2, r3, #1',
                'cbz r2, %s' % expired,
                'ldrsh r3, [r5]',
                'add r5, r5, r3',
                # Mega-CD (Genesis Plus GX): a loop with a count is not an idle
                # poll. The SUB-CPU BIOS waits for DSR with BTST / DBNE and a
                # count of $800; stopped there, nothing woke it (Sonic MegaMix
                # hung at "Now Loading...").
                '#ifdef GWENESIS_MCD', 'mov r1, #0', 'str r1, [r4, #OFF_POLLDET]', '#endif')
            h.cycles(10)
            h.dispatch(check=True)
            h.e(expired + ':', 'add r5, r5, #2')
            h.cycles(14)
            h.dispatch()
            h.e(true_ + ':', 'add r5, r5, #2')
            h.cycles(12)
            h.dispatch()
        g.assign(h, [0x50C8 | (c << 8) | r for r in range(8)], 'dbcc')


def gen_flow(g):
    """BSR, JSR, JMP, RTS, PEA, LINK, UNLK."""
    h = g.new('bsr_s')
    h.pc_to('r2')
    h.e('sxtb r3, r0', 'add r5, r5, r3')
    h.push_long()
    h.cycles(18)
    h.dispatch(check=True)
    g.assign(h, [0x6100 | d for d in range(1, 255)], 'bsr')
    h = g.new('bsr_w')
    h.pc_to('r2', 2)
    h.e('ldrsh r3, [r5]', 'add r5, r5, r3')
    h.push_long()
    h.cycles(18)
    h.dispatch(check=True)
    g.assign(h, [0x6100], 'bsr')
    jsr_t = {'ai': 16, 'di': 18, 'ix': 22, 'aw': 18, 'al': 20, 'pcdi': 18, 'pcix': 22}
    jmp_t = {'ai': 8, 'di': 10, 'ix': 14, 'aw': 10, 'al': 12, 'pcdi': 10, 'pcix': 14}
    pea_t = {'ai': 12, 'di': 16, 'ix': 20, 'aw': 16, 'al': 20, 'pcdi': 16, 'pcix': 20}
    for mode in CTRL:
        m, regs = ea_codes(mode)
        h = g.new('jsr_' + mode)
        h.ea_addr(mode, 0, 'l', True)
        h.pc_to('r2')
        h.jump('r1')
        h.push_long()
        h.cycles(jsr_t[mode])
        h.dispatch(check=True)
        g.assign(h, [0x4E80 | (m << 3) | r for r in regs], 'jsr')
        h = g.new('jmp_' + mode)
        h.ea_addr(mode, 0, 'l', True)
        h.jump('r1')
        h.cycles(jmp_t[mode])
        h.dispatch(check=True)
        g.assign(h, [0x4EC0 | (m << 3) | r for r in regs], 'jmp')
        h = g.new('pea_' + mode)
        h.ea_addr(mode, 0, 'l', True)
        h.e('mov r2, r1')
        h.push_long()
        h.cycles(pea_t[mode])
        h.dispatch()
        g.assign(h, [0x4840 | (m << 3) | r for r in regs], 'pea')
    h = g.new('rts')
    h.e('ldr r1, [r4, #60]', 'add r2, r1, #4', 'str r2, [r4, #60]')
    h.read('l')
    h.e('mov r1, r3')
    h.jump('r1')
    h.cycles(16)
    h.dispatch(check=True)
    g.assign(h, [0x4E75], 'rts')
    # LINK An,#d16: push An; An = A7; A7 += d16
    h = g.new('link')
    h.reg_ptr(0, 'r2')
    h.e('ldr r1, [r4, #60]', 'sub r1, r1, #4', 'str r1, [r4, #60]',
        'ldr r3, [r2, #32]',          # An (A7 = already decremented, as the 68000)
        'str r1, [r2, #32]',          # An = A7
        'mov r2, r3')
    h.write('l')
    h.e('ldrsh r3, [r5], #2', 'ldr r1, [r4, #60]', 'add r1, r1, r3', 'str r1, [r4, #60]')
    h.cycles(16)
    h.dispatch()
    g.assign(h, [0x4E50 | r for r in range(8)], 'link')
    # UNLK An: A7 = An; An = pop
    h = g.new('unlk')
    h.reg_ptr(0, 'r2')
    h.e('ldr r1, [r2, #32]', 'add r3, r1, #4', 'str r3, [r4, #60]')
    h.read('l')
    h.e('str r3, [r2, #32]')
    h.cycles(12)
    h.dispatch()
    g.assign(h, [0x4E58 | r for r in range(8)], 'unlk')


def gen_movem(g):
    """MOVEM regs<->memory."""
    w_t = {'ai': 8, 'pd': 8, 'di': 12, 'ix': 14, 'aw': 12, 'al': 16}
    r_t = {'ai': 12, 'pi': 12, 'di': 16, 'ix': 18, 'aw': 16, 'al': 20, 'pcdi': 16, 'pcix': 18}
    for size in 'wl':
        n = SIZES[size]
        per = 4 if size == 'w' else 8
        for mode in w_t:
            m, regs = ea_codes(mode)
            h = g.new('movem%s_r_%s' % (size, mode))
            loop, done = h.lab(), h.lab()
            h.e('ldrh r2, [r5], #2')                 # register mask
            if mode == 'pd':
                h.reg_ptr(0, 'r3')
                h.e('ldr r1, [r3, #32]')
                h.e('and r3, r0, #7', 'orr r0, r2, r3, lsl #16')
            else:
                h.ea_addr(mode, 0, size, True)
                h.e('mov r0, r2')
            h.cycles(w_t[mode])
            h.e(loop + ':', 'uxth r3, r0', 'cbz r3, %s' % done,
                'rbit r3, r3', 'clz r3, r3',
                'sub r12, r0, #1', 'and r0, r0, r12')
            if mode == 'pd':
                h.e('rsb r3, r3, #15', 'sub r1, r1, #%d' % n)
            h.e('ldr r2, [r4, r3, lsl #2]')
            h.write(size)
            if mode != 'pd':
                h.e('add r1, r1, #%d' % n)
            h.e('subw r6, r6, #%d' % (per * MUL), 'b %s' % loop, done + ':')
            if mode == 'pd':
                h.e('lsr r3, r0, #16', 'add r3, r4, r3, lsl #2', 'str r1, [r3, #32]')
            h.dispatch()
            g.assign(h, [0x4880 | (SZ[size] - 1) << 6 | (m << 3) | r for r in regs], 'movem')
        for mode in r_t:
            m, regs = ea_codes(mode)
            h = g.new('movem%s_m_%s' % (size, mode))
            loop, done = h.lab(), h.lab()
            h.e('ldrh r2, [r5], #2')
            if mode == 'pi':
                h.reg_ptr(0, 'r3')
                h.e('ldr r1, [r3, #32]')
                h.e('and r3, r0, #7', 'orr r0, r2, r3, lsl #16')
            else:
                h.ea_addr(mode, 0, size, True)
                h.e('mov r0, r2')
            h.cycles(r_t[mode])
            h.e(loop + ':', 'uxth r3, r0', 'cbz r3, %s' % done,
                'rbit r2, r3', 'clz r2, r2',
                'sub r12, r0, #1', 'and r0, r0, r12')
            h.read(size)
            if size == 'w':
                h.e('sxth r3, r3')
            h.e('str r3, [r4, r2, lsl #2]',
                'add r1, r1, #%d' % n,
                'subw r6, r6, #%d' % (per * MUL), 'b %s' % loop, done + ':')
            if mode == 'pi':
                h.e('lsr r3, r0, #16', 'add r3, r4, r3, lsl #2', 'str r1, [r3, #32]')
            h.dispatch()
            g.assign(h, [0x4C80 | (SZ[size] - 1) << 6 | (m << 3) | r for r in regs], 'movem')


# -- shifts and rotates -------------------------------------------------------
def shift_core(h, kind, left, size, n):
    """Shift r3 (size bits) by n ('#k' or 'r2', n >= 1) -> r12 (low bits),
    68000 flags in the APSR, X in r10 when the 68000 sets it. Uses r0, r3."""
    sh = {'b': 24, 'w': 16, 'l': 0}[size]
    imm = n.startswith('#')
    if kind in ('ls', 'as') and left:
        if sh:
            h.e('lsl r12, r3, #%d' % sh)
        else:
            h.e('mov r12, r3')
        if kind == 'as':                       # V: the MSB changed on the way
            h.e('lsl r3, r12, %s' % n,
                'asr r0, r3, %s' % n,
                'eor r0, r0, r12')
        h.e('cmn r11, r11',                    # V = 0 (C = 0)
            'lsls r12, r12, %s' % n,
            'mrs r10, apsr')
        if kind == 'as':
            h.e('cmp r0, #0',
                'it ne',
                'orrne r10, r10, #0x10000000',
                'msr APSR_nzcvq, r10')
        if sh:
            h.e('lsr r12, r12, #%d' % sh)
    elif kind in ('ls', 'as'):
        ext = {('ls', 'b'): 'uxtb', ('ls', 'w'): 'uxth', ('as', 'b'): 'sxtb', ('as', 'w'): 'sxth'}
        if size == 'l':
            h.e('mov r12, r3')
        else:
            h.e('%s r12, r3' % ext[(kind, size)])
        h.e('cmn r11, r11',
            '%s r12, r12, %s' % ('lsrs' if kind == 'ls' else 'asrs', n),
            'mrs r10, apsr')
    elif kind == 'ro':
        if size == 'b':
            h.e('and r12, r3, #0xFF', 'orr r12, r12, r12, lsl #8', 'orr r12, r12, r12, lsl #16')
        elif size == 'w':
            h.e('uxth r12, r3', 'orr r12, r12, r12, lsl #16')
        else:
            h.e('mov r12, r3')
        if not left:
            h.e('cmn r11, r11', 'rors r12, r12, %s' % n)     # C = MSB of the result
        else:
            if imm:
                h.e('ror r12, r12, #%d' % (32 - int(n[1:])))
            else:
                h.e('rsb r0, r2, #0', 'ror r12, r12, r0')
            h.e('cmn r11, r12',                              # N, Z; C = LSB of the result
                'mrs r0, apsr',
                'bfi r0, r12, #29, #1',
                'msr APSR_nzcvq, r0')
    else:
        raise ValueError(kind)


def gen_shift(g):
    kinds = {'as': 0, 'ls': 1, 'ro': 3}
    stores = {'b': 'strb', 'w': 'strh', 'l': 'str'}
    for kind, tt in kinds.items():
        for left in (0, 1):
            for size in 'bwl':
                base = 6 if size != 'l' else 8
                nm = '%s%s%s' % (kind, 'l' if left else 'r', size)
                # count 1-8 in the opcode
                for k in range(1, 9):
                    h = g.new('%s_i%d' % (nm, k))
                    h.e('and r1, r0, #7', 'ldr r3, [r4, r1, lsl #2]')
                    shift_core(h, kind, left, size, '#%d' % k)
                    h.e('%s r12, [r4, r1, lsl #2]' % stores[size])
                    h.cycles(base + 2 * k)
                    h.dispatch()
                    g.assign(h, [0xE000 | ((k & 7) << 9) | (left << 8) | (SZ[size] << 6) | (tt << 3) | r
                                 for r in range(8)], 'shift')
                # count in a data register (mod 64)
                h = g.new('%s_r' % nm)
                zero = h.lab()
                h.e('ubfx r2, r0, #9, #3', 'ldr r2, [r4, r2, lsl #2]', 'and r2, r2, #63',
                    'and r1, r0, #7', 'ldr r3, [r4, r1, lsl #2]',
                    'cbz r2, %s' % zero)
                shift_core(h, kind, left, size, 'r2')
                h.e('%s r12, [r4, r1, lsl #2]' % stores[size],
                    'sub r6, r6, r2, lsl #4',      # 2 cycles per bit = 14
                    'add r6, r6, r2, lsl #1')
                h.cycles(base)
                h.dispatch()
                h.e(zero + ':')
                h.set_nz(size)
                h.cycles(base)
                h.dispatch()
                g.assign(h, [0xE020 | (c << 9) | (left << 8) | (SZ[size] << 6) | (tt << 3) | r
                             for c in range(8) for r in range(8)], 'shift')
            # memory, word, by one
            for dst in ALTMEM:
                for suf, a7, ops in ops_for(0xE0C0 | (tt << 9) | (left << 8), dst, 'w', regs_hi=[0]):
                    h = g.new('%s%s_m_%s' % (kind, 'l' if left else 'r', dst))
                    h.dst_load(dst, 'w', 0, a7)
                    shift_core(h, kind, left, 'w', '#1')
                    h.e('mov r2, r12')
                    h.write('w')
                    h.cycles(8 + ea_time(dst, 'w'))
                    h.dispatch()
                    g.assign(h, ops, 'shift')


# -- bit operations -------------------------------------------------------------
def gen_bitops(g):
    names = ['btst', 'bchg', 'bclr', 'bset']
    arm = {'bchg': 'eor', 'bclr': 'bic', 'bset': 'orr'}
    for tt, op in enumerate(names):
        for static in (0, 1):
            dsts = (DATA if op == 'btst' else DATALT)
            for dst in dsts:
                if dst == 'imm' and (static or op != 'btst'):
                    continue
                size = 'l' if dst == 'dn' else 'b'
                hi = [0] if static else range(8)
                base = (0x0800 | (tt << 6)) if static else (0x0100 | (tt << 6))
                for suf, a7, ops in ops_for(base, dst, size, regs_hi=hi):
                    h = g.new('%s_%s_%s%s' % (op, 'i' if static else 'd', dst, suf))
                    if static:
                        h.e('ldrh r2, [r5], #2')
                    else:
                        h.e('ubfx r2, r0, #9, #3', 'ldr r2, [r4, r2, lsl #2]')
                    h.e('and r2, r2, #%d' % (31 if dst == 'dn' else 7))
                    if dst == 'imm':
                        h.e('ldrh r3, [r5], #2')
                    else:
                        h.dst_load(dst, size, 0, a7, flags_live=True)
                    h.e('lsr r12, r3, r2', 'and r12, r12, #1', 'eor r12, r12, #1',
                        'mrs r0, apsr', 'bfi r0, r12, #30, #1', 'msr APSR_nzcvq, r0')
                    if op != 'btst':
                        h.e('mov r12, #1', 'lsl r12, r12, r2')
                        if dst == 'dn':
                            h.e('%s r3, r3, r12' % arm[op], 'str r3, [r4, r1, lsl #2]')
                        else:
                            h.e('%s r2, r3, r12' % arm[op])
                            h.write('b')
                    if dst == 'dn':
                        c = {'btst': 6, 'bchg': 6, 'bclr': 8, 'bset': 6}[op] + 4 * static
                        if op != 'btst':           # 2 more for bits 16-31
                            h.e('lsr r0, r2, #4',
                                'sub r6, r6, r0, lsl #4',
                                'add r6, r6, r0, lsl #1')
                    elif dst == 'imm':
                        c = 10
                    elif op == 'btst':
                        c = 4 + 4 * static + ea_time(dst, 'b')
                    else:
                        c = 8 + 4 * static + ea_time(dst, 'b')
                    h.cycles(c)
                    h.dispatch()
                    g.assign(h, ops, 'bitop')


# -- multiply -------------------------------------------------------------------------
def popcount16(h, src, dst):
    """dst = number of 1 bits in src (16-bit). Uses r12."""
    h.e('lsr %s, %s, #1' % (dst, src),
        'and %s, %s, #0x55555555' % (dst, dst),
        'sub %s, %s, %s' % (dst, src, dst),
        'and r12, %s, #0x33333333' % dst,
        'lsr %s, %s, #2' % (dst, dst),
        'and %s, %s, #0x33333333' % (dst, dst),
        'add %s, %s, r12' % (dst, dst),
        'add %s, %s, %s, lsr #4' % (dst, dst, dst),
        'and %s, %s, #0x0F0F0F0F' % (dst, dst),
        'add %s, %s, %s, lsr #8' % (dst, dst, dst),
        'and %s, %s, #0x1F' % (dst, dst))


def gen_mul(g):
    for op, om in (('mulu', 3), ('muls', 7)):
        for src in DATA:
            for suf, a7, ops in ops_for(0xC000 | (om << 6), src, 'w'):
                h = g.new('%s_%s' % (op, src))
                h.src_value(src, 'w')
                h.e('ubfx r2, r0, #9, #3')
                if op == 'mulu':
                    h.e('uxth r3, r3', 'ldrh r1, [r4, r2, lsl #2]')
                else:
                    h.e('sxth r3, r3', 'ldrsh r1, [r4, r2, lsl #2]')
                h.e('mul r12, r1, r3')
                h.set_nz('l', 'r12')
                h.e('str r12, [r4, r2, lsl #2]')
                # 2 cycles per 1 bit (MULU) or per 01/10 pair (MULS)
                if op == 'mulu':
                    h.e('uxth r1, r3')
                else:
                    h.e('eor r1, r3, r3, lsl #1', 'uxth r1, r1')
                popcount16(h, 'r1', 'r0')
                h.e('sub r6, r6, r0, lsl #4',
                    'add r6, r6, r0, lsl #1')
                h.cycles(38 + ea_time(src, 'w'))
                h.dispatch()
                g.assign(h, ops, op)


# -- ADDX, SUBX, NEGX, CMPM ---------------------------------------------------------
def xop(h, op, size, a, b, out):
    """out = a + b + X / a - b - X (a, out may be the same register; b is
    kept). Old flags must be in r0 (Z only goes from 1 to 0). Uses r12."""
    sh = {'b': 24, 'w': 16, 'l': 0}[size]
    if op == 'add':
        h.e('msr APSR_nzcvq, r10')                     # C = X
    else:
        h.e('eor r12, r10, #0x20000000',               # ARM C = !borrow
            'msr APSR_nzcvq, r12')
    arm = 'adcs' if op == 'add' else 'sbcs'
    if sh:
        if a != 'r11':
            h.e('lsl %s, %s, #%d' % (out, a, sh))
            a = out
        # ones below the operand carry X into bit sh
        h.e('sbfx r12, r10, #29, #1',
            'lsr r12, r12, #%d' % (32 - sh),
            'orr r12, r12, %s, lsl #%d' % (b, sh),
            '%s %s, %s, r12' % (arm, out, a))
    else:
        h.e('%s %s, %s, %s' % (arm, out, a, b))
    h.e('mrs r10, apsr')
    if op != 'add':
        h.e('eor r10, r10, #0x20000000')
    h.e('orn r0, r0, #0x40000000',                     # Z: cleared, never set
        'and r10, r10, r0',
        'msr APSR_nzcvq, r10')
    if sh:
        h.e('lsr %s, %s, #%d' % (out, out, sh))


def gen_xops(g):
    stores = {'b': 'strb', 'w': 'strh', 'l': 'str'}
    for op, base in (('add', 0xD100), ('sub', 0x9100)):
        for size in 'bwl':
            h = g.new('%sx%s_dd' % (op, size))
            h.e('and r2, r0, #7', 'ldr r3, [r4, r2, lsl #2]',
                'ubfx r1, r0, #9, #3', 'ldr r2, [r4, r1, lsl #2]',
                'mrs r0, apsr')
            xop(h, op, size, 'r2', 'r3', 'r2')
            h.e('%s r2, [r4, r1, lsl #2]' % stores[size])
            h.cycles(8 if size == 'l' else 4)
            h.dispatch()
            g.assign(h, [base | (x << 9) | (SZ[size] << 6) | y for x in range(8) for y in range(8)], op + 'x')
    for size in 'bwl':
        for dst in DATALT:
            for suf, a7, ops in ops_for(0x4000 | (SZ[size] << 6), dst, size, regs_hi=[0]):
                h = g.new('negx%s_%s%s' % (size, dst, suf))
                h.dst_load(dst, size, 0, a7, flags_live=True)
                h.e('mrs r0, apsr')
                xop(h, 'sub', size, 'r11', 'r3', 'r2')
                h.dst_store(dst, size)
                if dst == 'dn':
                    h.cycles(6 if size == 'l' else 4)
                else:
                    h.cycles((12 if size == 'l' else 8) + ea_time(dst, size))
                h.dispatch()
                g.assign(h, ops, 'negx')
    # CMPM (Ay)+,(Ax)+
    for size in 'bwl':
        for ya in (0, 1):
            for xa in (0, 1):
                if size != 'b' and (ya or xa):
                    continue
                h = g.new('cmpm%s%s%s' % (size, '_y7' if ya else '', '_x7' if xa else ''))
                h.ea_addr('pi', 0, size, False, a7=bool(ya))
                h.read(size)
                h.e('mov r2, r3')
                h.ea_addr('pi', 9, size, False, a7=bool(xa))
                h.read(size)
                h.alu('cmp', size, 'r3', 'r2', 'r12')
                h.cycles(20 if size == 'l' else 12)
                h.dispatch()
                ys = [7] if ya else (range(7) if size == 'b' else range(8))
                xs = [7] if xa else (range(7) if size == 'b' else range(8))
                g.assign(h, [0xB108 | (x << 9) | (SZ[size] << 6) | y for x in xs for y in ys], 'cmpm')



FAMILIES = [gen_move, gen_moveq, gen_nop, gen_bcc, gen_lea, gen_alu, gen_adda, gen_addq,
            gen_imm, gen_unary, gen_misc, gen_scc, gen_dbcc, gen_flow, gen_movem,
            gen_shift, gen_bitops, gen_mul, gen_xops]


# ---------------------------------------------------------------------------
# Output
# ---------------------------------------------------------------------------
PRELUDE = r'''
/* Generated by tools/gen68k.py — do not edit. */
    .syntax unified
    .thumb
#include "cpu68k_offsets.h"

#ifndef CPU68K_CHECK_ALL
#define CPU68K_CHECK_ALL 0
#endif

/* Next instruction, leaving when the cycles are spent: a negative count
 * turns the opcode into 0000, whose entry (h_zero) tells the two apart,
 * with no branch and no flag touched on the way. */
#ifdef CPU68K_ITCM_JT
/* Two levels in ITCM: r7 = a page number per 16 opcodes, the pages (halfwords:
 * ITCM addresses) at address 0. The 256 KB table stays in external flash,
 * where most lookups missed the cache (a frame touches more of its lines than
 * the D-cache holds), for the opcodes that are not in the hot list (h_cold). */
    .macro JUMP_R0
    lsr r1, r0, #4
    and r2, r0, #15
    ldrb r1, [r7, r1]
    add r1, r2, r1, lsl #4
    ldrh r1, [r1, r1]
    bx r1
    .endm
#else
    .macro JUMP_R0
    ldr.w pc, [r7, r0, lsl #2]
    .endm
#endif

    .macro DISPATCH_CHECK
    ldrh r0, [r5], #2
    bic r0, r0, r6, asr #31
    JUMP_R0
    .endm

    .macro DISPATCH
#if CPU68K_CHECK_ALL
    DISPATCH_CHECK
#else
    ldrh r0, [r5], #2
    JUMP_R0
#endif
    .endm

/* After a wait for a flag, or a long instruction (check_end()): the check too
 * when there is another CPU. */
    .macro DISPATCH_POLL
#ifdef GWENESIS_MCD
    DISPATCH_CHECK
#else
    DISPATCH
#endif
    .endm

/* m68k.pc, flags, X and cycles -> Musashi's state. Uses r1-r3. */
    .macro SYNC_OUT
    ldr r1, [r4, #OFF_PCBIAS]
    sub r1, r5, r1
    str r1, [r4, #OFF_PC]
    mrs r1, apsr
    lsr r2, r1, #24
    and r2, r2, #0x80
    str r2, [r4, #OFF_NF]
    and r2, r1, #0x40000000
    eor r2, r2, #0x40000000
    str r2, [r4, #OFF_NOTZ]
    lsr r2, r1, #21
    and r3, r2, #0x100
    str r3, [r4, #OFF_CF]
    and r3, r2, #0x80
    str r3, [r4, #OFF_VF]
    lsr r2, r10, #21
    and r2, r2, #0x100
    str r2, [r4, #OFF_XF]
    ldr r2, [r4, #OFF_CYCLE_END]
    sub r2, r2, r6
    sub r2, r2, #1
    str r2, [r4, #OFF_CYCLES]
    .endm

/* Musashi's state -> r5, flags, X, r6. Uses r0-r3. */
    .macro SYNC_IN
    ldr r0, [r4, #OFF_PC]
    ubfx r1, r0, #16, #8
    add r2, r8, #2048           @ cpu68k_maps[2]: fetch
    ldr r2, [r2, r1, lsl #2]
    bic r3, r0, #0xFF000000
    add r5, r2, r3
#ifdef GWENESIS_MCD
    cbnz r2, 1f
    ldr r5, =cpu68k_nofetch
1:
#endif
    sub r1, r5, r0
    str r1, [r4, #OFF_PCBIAS]
    ldr r0, [r4, #OFF_NF]
    and r0, r0, #0x80
    lsl r1, r0, #24
    ldr r0, [r4, #OFF_NOTZ]
    cmp r0, #0
    it eq
    orreq r1, r1, #0x40000000
    ldr r0, [r4, #OFF_CF]
    and r0, r0, #0x100
    orr r1, r1, r0, lsl #21
    ldr r0, [r4, #OFF_VF]
    and r0, r0, #0x80
    orr r1, r1, r0, lsl #21
    msr APSR_nzcvq, r1
    ldr r0, [r4, #OFF_XF]
    and r0, r0, #0x100
    lsl r10, r0, #21
    ldr r0, [r4, #OFF_CYCLE_END]
    ldr r1, [r4, #OFF_CYCLES]
    sub r6, r0, r1
    sub r6, r6, #1
    .endm

/* The entry, the exits and the hottest handlers go to .cpu68k_itcm (the
 * core's linker script puts it in ITCM); the rest to .text. */
    .section .cpu68k_itcm,"ax",%progbits
    .align 2

/* void cpu68k_exec(void): runs until m68k.cycles reaches m68k.cycle_end. */
    .global cpu68k_exec
    .thumb_func
cpu68k_exec:
    push {r4-r11, lr}
#ifdef CPU68K_MULTI
    ldr r4, =m68k_cur           @ the CPU that runs (Mega-CD: main or sub)
    ldr r4, [r4]
    ldr r1, =OFF_DAR_ABS
    add r4, r4, r1
#else
    ldr r4, =m68k + OFF_DAR_ABS
#endif
    ldr r7, =cpu68k_jt
    ldr r7, [r7]
    ldr r8, [r4, #OFF_MAPS]     @ this CPU's maps: [0] read, [1] write, [2] fetch
    add r9, r8, #1024
    mov r11, #0
    SYNC_IN
    DISPATCH_CHECK

/* Opcode 0000 (ORI.B #imm,D0) or the end of the run. */
    .thumb_func
h_zero:
    lsr r3, r6, #31
    cbnz r3, h_exit
#ifdef GWENESIS_MCD
    ldr r3, =cpu68k_nofetch + 2
    sub r3, r5, r3
    cbz r3, h_exit              @ code in a page of handlers: cpu68k_run()
#endif
    ldr r3, =cpu68k_op0
    ldr pc, [r3]

    .thumb_func
h_exit:
    sub r5, r5, #2              @ the opcode was fetched but not run
    SYNC_OUT
    pop {r4-r11, pc}

/* Opcodes without a native handler: Musashi runs them. Each group of
 * opcodes sharing a Musashi handler has a two-instruction thunk (f_N) that
 * puts its index in r1 and comes here. */
    .thumb_func
h_fallback:
    mov r12, r1
    SYNC_OUT
    mov r1, r12
    bl cpu68k_fallback          @ (opcode, group): m68kcpu.c
    SYNC_IN
    DISPATCH_CHECK

#ifdef CPU68K_ITCM_JT
/* An opcode outside the hot list: the whole table, in flash. */
    .thumb_func
h_cold:
    ldr r1, =cpu68k_jt_const
    ldr.w pc, [r1, r0, lsl #2]
#endif

/* Memory through the memory_map handlers. In: r1 = address, r2 = value to
 * write. Out: r3 = value read. Keep r0-r2, r12 and the flags. */
    .macro SLOW_CALL fn, read
    mrs r3, apsr
    push {r0-r3, r12, lr}
#ifdef GWENESIS_MCD
    /* ... and the instruction being run, for its cycles: a write of the main
     * CPU that wakes the SUB-CPU does it at the end of the instruction. With an
     * old opcode here the SUB-CPU woke some 45 cycles early. */
    .if \read == 0
    str r12, [r4, #OFF_IR]
    .endif
    /* the handlers read m68k.pc (poll detection, the VDP status open bus) */
    ldr r0, [r4, #OFF_PCBIAS]
    sub r0, r5, r0
    str r0, [r4, #OFF_PC]
#endif
    ldr r0, [r4, #OFF_CYCLE_END]
    sub r0, r0, r6
    sub r0, r0, #1
    str r0, [r4, #OFF_CYCLES]
    mov r0, r1
    mov r1, r2
    bl \fn
    ldr r1, [r4, #OFF_CYCLE_END]
    ldr r2, [r4, #OFF_CYCLES]
    sub r6, r1, r2
    sub r6, r6, #1
#ifdef GWENESIS_MCD
    .if \read == 0
    /* A DMA of the VDP may have spent the run: what comes after it belongs to
     * the next line (Mortal Kombat's film: that line's vertical scroll). The
     * next opcode is read from a 0000, that leaves (h_zero): no check there. */
    cmp r6, #0
    bge 1f
    ldr r1, [sp, #4]
    ubfx r1, r1, #16, #8
    cmp r1, #0xC0
    bne 1f
    ldr r1, [r4, #OFF_PCBIAS]
    sub r1, r5, r1              @ m68k.pc
    ldr r5, =cpu68k_nofetch
    sub r1, r5, r1
    str r1, [r4, #OFF_PCBIAS]
1:
    .endif
#endif
    ldr r3, [sp, #12]
    msr APSR_nzcvq, r3
    .if \read
    mov r3, r0
    .endif
    pop {r0, r1, r2}
    add sp, sp, #4
    pop {r12, pc}
    .endm

    .thumb_func
cpu68k_rd8_slow:
    SLOW_CALL cpu68k_read8, 1
    .thumb_func
cpu68k_rd16_slow:
    SLOW_CALL cpu68k_read16, 1
    .thumb_func
cpu68k_rd32_slow:
    SLOW_CALL cpu68k_read32, 1
    .thumb_func
cpu68k_wr8_slow:
    mov r12, r0
    .thumb_func
cpu68k_wr8_slow_op:
    SLOW_CALL cpu68k_write8, 0
    .thumb_func
cpu68k_wr16_slow:
    mov r12, r0
    .thumb_func
cpu68k_wr16_slow_op:
    SLOW_CALL cpu68k_write16, 0
    .thumb_func
cpu68k_wr32_slow:
    mov r12, r0
    .thumb_func
cpu68k_wr32_slow_op:
    SLOW_CALL cpu68k_write32, 0
    .ltorg
'''


def musashi_tables(mdir):
    """Musashi's opcode -> handler name and cycles (x7), from its tables."""
    def items(path):
        txt = open(path).read()
        body = txt[txt.index('{') + 1:txt.rindex('}')]
        body = re.sub(r'/\*.*?\*/', '', body, flags=re.S)
        return [t.strip() for t in body.split(',') if t.strip()]
    fns = items(os.path.join(mdir, 'm68ki_instruction_jump_table_full.h'))
    cyc = [eval(t) for t in items(os.path.join(mdir, 'm68ki_cycles_full.h'))]
    assert len(fns) == 65536 and len(cyc) == 65536, (len(fns), len(cyc))
    return fns, cyc


def gen_fallbacks(g, mdir, outdir):
    """A thunk per (Musashi handler, cycles) for the opcodes left over."""
    fns, cyc = musashi_tables(mdir)
    groups = {}
    for op in range(65536):
        if g.table[op]:
            continue
        key = (fns[op], cyc[op])
        if key not in groups:
            idx = len(groups)
            h = g.new('f%d' % idx)
            h.musashi = fns[op]
            h.e('movw r1, #%d' % idx, 'b.w h_fallback')
            groups[key] = h
        g.table[op] = groups[key].idx
    with open(os.path.join(outdir, 'cpu68k_fallback.h'), 'w') as f:
        f.write('/* Generated by tools/gen68k.py — do not edit. */\n')
        f.write('static const cpu68k_fb_t cpu68k_fb[] = {\n')
        for (fn, c), h in sorted(groups.items(), key=lambda kv: kv[1].idx):
            f.write('  {%s, %d},\n' % (fn, c))
        f.write('};\n')
        # Every opcode's cycles (m68k_main_cycles()), without its 64 KB.
        pages, pick = [], []
        for i in range(0, 65536, 16):
            page = tuple(cyc[i:i + 16])
            if page not in pages:
                pages.append(page)
            pick.append(pages.index(page))
        assert len(pages) <= 256, '%d pages of cycles' % len(pages)
        f.write('#ifdef GWENESIS_MCD\nconst unsigned char cpu68k_cyc_page[4096] = {%s};\n'
                % ','.join(map(str, pick)))
        f.write('const unsigned char cpu68k_cyc[][16] = {\n%s};\n#endif\n'
                % ''.join('  {%s},\n' % ','.join(map(str, p)) for p in pages))
    return len(groups)


# Handlers worth zero-wait ITCM: what game code runs most.
HOT = ('h_move', 'h_moveq', 'h_b', 'h_db', 'h_tst', 'h_cmp', 'h_add', 'h_sub',
       'h_lea', 'h_jsr', 'h_jmp', 'h_rts', 'h_bsr', 'h_and', 'h_or', 'h_clr',
       'h_lsl', 'h_lsr', 'h_asl', 'h_asr', 'h_ext', 'h_swap', 'h_exg')


# (Handler.check_end(): room in ITCM decides it.)
HOT_CHECK = 12
COLD_MODES = ('ix', 'pcix', 'pcdi', 'a7')


HOT_LIST = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'hot68k.txt')


def read_hot_list():
    """tools/hot68k.txt (made by tools/hot68k.py from what the games run):
    the handlers worth ITCM, and which groups of 16 opcodes share a page of
    the jump table."""
    if not os.path.exists(HOT_LIST):
        return None, None
    names, share = set(), ''
    for line in open(HOT_LIST):
        line = line.split('#')[0].split()
        if line and line[0] == 'pages':
            share += line[1]
        elif line:
            names.add(line[0])
    if not share:                   # (being made)
        return None, None
    assert len(share) == 8192
    return names, bytes.fromhex(share)


HOT_NAMES, HOT_PAGES = read_hot_list()


def is_hot(h):
    """In the hot list; without one: a hot family, and no addressing mode
    that game code rarely uses."""
    if HOT_NAMES is not None:
        return (h.musashi or h.name) in HOT_NAMES
    if not h.name.startswith(HOT) or h.name.startswith(('h_bchg', 'h_bclr', 'h_bset')):
        return False
    parts = h.name.split('_')[1:]
    if any(p in COLD_MODES for p in parts[1:]):
        return False
    # absolute long: only for MOVE (I/O ports, globals)
    return 'al' not in parts[1:] or parts[0].startswith('move')


def itcm_table(g):
    """The two-level jump table (CPU68K_ITCM_JT): see JUMP_R0."""
    hot = {h.idx: h.name for h in g.handlers if is_hot(h)}
    ops = [hot.get(t, 'h_cold') for t in g.table]
    ops[0] = 'h_zero'
    groups = [tuple(ops[i:i + 16]) for i in range(0, 65536, 16)]
    if HOT_PAGES is not None:
        # groups that share a page keep the handlers they agree on
        level1 = list(HOT_PAGES)
        assert level1.count(level1[0]) == 1     # (opcode 0000 is the end of the run)
        pages = []
        for n in range(max(level1) + 1):
            same = [g_ for g_, m in zip(groups, level1) if m == n]
            pages.append([s[0] if len(set(s)) == 1 else 'h_cold' for s in zip(*same)])
    else:
        pages = sorted(set(groups))
        assert len(pages) <= 256, '%d pages in the ITCM jump table' % len(pages)
        level1 = [pages.index(p) for p in groups]
    print('gen68k: ITCM jump table: %d pages, %d bytes' % (len(pages), 4096 + 32 * len(pages)))
    out = ['', '#ifdef CPU68K_ITCM_JT', '    .section .cpu68k_itcm0,"ax",%progbits   @ (at address 0)', '    .align 2',
           '    .global cpu68k_pages', 'cpu68k_pages:']
    for p in pages:                 # (in order of number)
        for i in range(0, 16, 4):
            out.append('    .hword ' + ', '.join('%s + 1' % n for n in p[i:i + 4]))
    out += ['    .global cpu68k_level1', 'cpu68k_level1:']
    out += ['    .byte ' + ','.join(map(str, level1[i:i + 32])) for i in range(0, 4096, 32)]
    return out + ['#endif']


def emit(g, outdir):
    lines = [PRELUDE]
    for part, sec in ((True, '.cpu68k_itcm,"ax",%progbits'), (False, '.text.cpu68k,"ax",%progbits')):
        lines += ['', '    .section ' + sec, '    .align 2']
        n = 0
        for h in g.handlers:
            if is_hot(h) != part:
                continue
            h.keep_opcode()
            h.check_end(part)
            lines += h.text()
            n += 1
            if n % 32 == 0:
                lines.append('    .ltorg')
        lines.append('    .ltorg')
    lines += ['', '    .section .rodata', '    .align 2',
              '    .global cpu68k_handlers', 'cpu68k_handlers:',
              '    .word h_fallback', '    .word h_zero']
    lines += ['    .word %s' % h.name for h in g.handlers]
    # The whole jump table, read-only (-DCPU68K_CONST_JT: cpu68k.c uses it instead
    # of building 256 KB of RAM from the run-length table): for a core whose
    # read-only data lives in external flash. Entry 0 is h_zero, like s_jt.
    names = ['h_fallback', 'h_zero'] + [h.name for h in g.handlers]
    lines += ['', '#ifdef CPU68K_CONST_JT', '    .section .rodata.cpu68k_jt,"a",%progbits', '    .align 2',
              '    .global cpu68k_jt_const', 'cpu68k_jt_const:', '    .word h_zero']
    cur, n = g.table[1], 0
    for op in range(1, 65537):
        t = g.table[op] if op < 65536 else None
        if t == cur:
            n += 1
            continue
        lines.append('    .rept %d\n    .word %s\n    .endr' % (n, names[cur]) if n > 1 else '    .word %s' % names[cur])
        cur, n = t, 1
    lines += ['    .global cpu68k_op0_const', '    .set cpu68k_op0_const, %s' % names[g.table[0]], '#endif']
    lines += itcm_table(g)
    with open(os.path.join(outdir, 'cpu68k_gen.S'), 'w') as f:
        f.write('\n'.join(lines) + '\n')

    rle = []
    cur, n = g.table[0], 0
    for op in range(65536):
        if g.table[op] == cur and n < 65535:
            n += 1
        else:
            rle.append((n, cur))
            cur, n = g.table[op], 1
    rle.append((n, cur))
    with open(os.path.join(outdir, 'cpu68k_table.c'), 'w') as f:
        f.write('/* Generated by tools/gen68k.py — do not edit. */\n')
        f.write('/* Opcode -> handler, run-length: {count, handler}. */\n')
        f.write('const unsigned short cpu68k_rle[] = {\n')
        for i in range(0, len(rle), 8):
            f.write('    ' + ' '.join('%d,%d,' % p for p in rle[i:i + 8]) + '\n')
        f.write('};\nconst unsigned int cpu68k_rle_count = %d;\n' % len(rle))
    native = sum(1 for t in g.table if t)
    print('gen68k: %d handlers, %d/65536 opcodes native, %d runs'
          % (len(g.handlers), native, len(rle)))


def main():
    args = sys.argv[1:]
    if len(args) != 2:
        sys.exit('usage: gen68k.py OUTDIR MUSASHI_DIR')
    outdir, mdir = args
    g = Gen()
    # Debugging aid: CPU68K_SKIP="gen_move gen_alu" leaves those families
    # to Musashi (bisects a misbehaving family on a real game).
    skip = os.environ.get('CPU68K_SKIP', '').split()
    for fam in FAMILIES:
        if fam.__name__ not in skip:
            fam(g)
    native = sum(1 for t in g.table if t)
    ngroups = gen_fallbacks(g, mdir, outdir)
    print('gen68k: %d/65536 opcodes native, %d Musashi groups' % (native, ngroups))
    emit(g, outdir)


if __name__ == '__main__':
    main()
