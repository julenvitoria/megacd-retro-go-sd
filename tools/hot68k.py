#!/usr/bin/env python3
"""
hot68k.py -- chooses the 68000 handlers that go to ITCM, from what games run.

    make -C host -f Makefile.mcd mcd_ophist
    MCD_OPHIST=batman.txt host/mcd_ophist DISC.cue OUT 7000 "300 start ..."
    tools/hot68k.py --elf build/core/megacd_core.elf --bytes 26000 *.txt > tools/hot68k.txt

A handler's worth is its share of the instructions (the mean over the games
plus the most it has in one) per byte; the best ones are taken until they
fill --bytes. gen68k.py reads the list (and says how big the jump table is);
the handlers left out run from external flash, as any other code. Sizes come
from the built core.

The jump table has a page number per group of 16 opcodes. Groups that differ
can share a page: where they disagree the entry goes to the whole table in
flash, which is right for all. They are paired up by what that costs (the
share of the instructions at those entries) down to --pages.
"""
import argparse
import collections
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)


def sizes(elf, nm):
    syms = set()
    for line in subprocess.run([nm, elf], capture_output=True, text=True, check=True).stdout.splitlines():
        p = line.split()
        if len(p) == 3 and p[1] in 'tT' and not p[2].startswith('$'):
            syms.add((int(p[0], 16) & ~1, p[2]))
    addrs = sorted({a for a, _ in syms})
    end = dict(zip(addrs, addrs[1:] + [addrs[-1]]))
    return {n: end[a] - a for a, n in syms}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--elf', required=True)
    ap.add_argument('--bytes', type=int, default=26000)
    ap.add_argument('--pages', type=int, default=160)
    ap.add_argument('--nm', default=os.path.join(os.environ.get('GCC_PATH', ''), 'arm-none-eabi-nm'))
    ap.add_argument('counts', nargs='+')
    a = ap.parse_args()
    import gen68k
    g = gen68k.Gen()
    for fam in gen68k.FAMILIES:
        fam(g)
    with tempfile.TemporaryDirectory(dir=HERE) as d:
        gen68k.gen_fallbacks(g, os.path.join(HERE, '..', 'src', 'm68k'), d)
    by_idx = {h.idx: h for h in g.handlers}
    size = sizes(a.elf, a.nm)
    games = []
    for path in a.counts:
        ops = {int(o, 16): int(n) for o, n in (line.split() for line in open(path))}
        total = sum(ops.values())
        games.append({o: n / total for o, n in ops.items()})
    heat = [collections.Counter() for _ in games]
    for k, ops in enumerate(games):
        for o, x in ops.items():
            h = by_idx[g.table[o]]
            heat[k][h.name] += x
    worth = {n: sum(c[n] for c in heat) / len(heat) + max(c[n] for c in heat) for c in heat for n in c}
    chosen, used = set(), 0
    for n in sorted(worth, key=lambda n: -worth[n] / size[n]):
        if used + size[n] > a.bytes:
            break
        chosen.add(n)
        used += size[n]
    # the pages: [entries, share of the instructions at each, groups]
    share = [0.0] * 65536
    for ops in games:
        for o, x in ops.items():
            share[o] += x / len(games)
    name = [by_idx[t].name if by_idx[t].name in chosen else None for t in g.table[:65536]]
    pages = {}
    unseen = []
    for k in range(1, 4096):
        ent, w = tuple(name[k * 16:k * 16 + 16]), share[k * 16:k * 16 + 16]
        if not any(x for x, n in zip(w, ent) if n):
            unseen.append((k, ent))
            continue
        p = pages.setdefault(ent, [ent, [0.0] * 16, []])
        p[1] = [x + y for x, y in zip(p[1], w)]
        p[2].append(k)
    cold = (None,) * 16
    pages.setdefault(cold, [cold, [0.0] * 16, []])
    for k, ent in unseen:
        pages.get(ent, pages[cold])[2].append(k)
    pages = [p for p in pages.values() if p[2]]
    natural, lost = len(pages) + 1, 0.0

    def cost(p, q):
        return sum((x if a_ else 0) + (y if b_ else 0)
                   for a_, b_, x, y in zip(p[0], q[0], p[1], q[1]) if a_ != b_)

    while len(pages) + 1 > a.pages:
        c, i, j = min((cost(pages[i], pages[j]), i, j) for i in range(len(pages)) for j in range(i))
        p, q = pages[i], pages[j]
        ent = tuple(x if x == y else None for x, y in zip(p[0], q[0]))
        w = [x + y if e else 0.0 for e, x, y in zip(ent, p[1], q[1])]
        pages = [r for r in pages if r is not p and r is not q] + [[ent, w, p[2] + q[2]]]
        lost += c
    level1 = bytearray(4096)                    # page 0: opcodes 0000-000F, alone
    for n, p in enumerate(pages):
        for k in p[2]:
            level1[k] = n + 1
    out = ['# The 68000 handlers that go to ITCM: made by tools/hot68k.py, do not edit.',
           '# From %s.' % ', '.join(os.path.splitext(os.path.basename(p))[0] for p in a.counts),
           '# %d handlers, %d bytes; instructions left out: %s' % (
               len(chosen), used, ', '.join('%.2f%%' % (100 * (1 - sum(c[n] for n in chosen))) for c in heat))]
    out += ['# Jump table: %d pages (%d without sharing: %.2f%% of the instructions go to flash for it)' % (
        len(pages) + 1, natural, 100 * lost)]
    out += ['pages ' + level1[i:i + 64].hex() for i in range(0, 4096, 64)]
    names = {h.musashi or h.name for h in g.handlers if h.name in chosen}
    print('\n'.join(out + sorted(names)))


if __name__ == '__main__':
    main()
