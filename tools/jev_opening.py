#!/usr/bin/env python3
"""Opening scorecard: red (Jev) against green (classic) at fixed turns, from runs/LABEL-w*/game.log.

usage: jev_opening.py LABEL [LABEL2 ...]   (several labels: one column block each, same games side by side)
Prints per game: buildings (red/green) and worth (red/green) at turns 17, 25, 33, 40, and the mines Jev had at the end.
Early game is deterministic per seed, so one repeat is enough."""
import re, sys
from pathlib import Path

RUNS = Path(__file__).resolve().parent.parent / 'runs'
TURNS = (17, 25, 33, 40, 50, 60)
LINE = re.compile(r'Command line: Turn (\d+): red units (\d+).*?buildings (\d+) points \d+ worth (\d+).*?;\s*green units (\d+).*?buildings (\d+) points \d+ worth (\d+)')


def read(label):
    out = {}
    for d in sorted(RUNS.glob(label + '-w*')):
        if not d.is_dir():
            continue
        name = d.name[len(label) + 1:]
        rows = {}
        log = d / 'game.log'
        if not log.exists():
            continue
        for line in log.read_text(errors='replace').splitlines():
            m = LINE.match(line)
            if m:
                t, ru, rb, rw, gu, gb, gw = map(int, m.groups())
                rows[t] = (ru, rb, rw, gu, gb, gw)
        out[name] = rows
    return out


def main():
    labels = sys.argv[1:]
    if not labels:
        sys.exit(__doc__)
    data = [read(l) for l in labels]
    names = sorted(set().union(*[d.keys() for d in data]), key=lambda n: [int(x) for x in re.findall(r'\d+', n)])
    head = 'game'.ljust(10) + ''.join(f'| T{t} bld r/g worth r/g '.ljust(26) for t in TURNS)
    for l, d in zip(labels, data):
        print(f'## {l}')
        print(head)
        sums = [0] * len(TURNS)
        for n in names:
            rows = d.get(n, {})
            cells = []
            for i, t in enumerate(TURNS):
                r = rows.get(t)
                if not r:
                    cells.append('-'.ljust(24))
                    continue
                ru, rb, rw, gu, gb, gw = r
                cells.append(f'{rb:>3}/{gb:<3} {rw:>5}/{gw:<5}'.ljust(24))
                sums[i] += rw / max(gw, 1)
            print(n.ljust(10) + '|' + '|'.join(cells))
        print('mean worth ratio red/green: ' + ', '.join(f'T{t} {s / max(len(names), 1):.2f}' for t, s in zip(TURNS, sums)))
        print()


main()
