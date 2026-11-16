#!/usr/bin/env python3
"""Mid-game measures of batches side by side: the mock filter of the defense loop (Fable's advice, 2026-11-16).

    python3 tools/jev_compare.py jm34-200,jm34r-200 jm38-200,jm38r-200

Each argument is one arm: batch labels, comma separated, pooled (runs/LABEL-w*-s* folders). Per arm, the mean over its
games of: raw mined a turn by powered Mining Stations at turns 60/80/100/120, mines on, factories and Missile Launchers
at turn 120, worth ratio against classic at turn 140 (a wiped-out game counts 0), end turn, games alive at the end.
Reads game.log only; free.
"""

import glob
import re
import statistics
import sys
from pathlib import Path

RUNS = Path(__file__).resolve().parent.parent / 'runs'
TURN = re.compile(r'Command line: Turn (\d+): red units \d+ .*?worth (\d+) .*?green units \d+ .*?worth (\d+)')


def game(folder):
    out = {'raw': {}, 'mines': {}, 'end': 0, 'alive': False}
    turn = 0
    text = (folder / 'game.log').read_text(errors='replace') if (folder / 'game.log').exists() else ''
    for line in text.splitlines():
        m = TURN.search(line)
        if m:
            turn = int(m.group(1))
            out['end'] = turn
            if turn == 140:
                out['worth140'] = int(m.group(2)) / max(1, int(m.group(3)))
        if 'Jev red: turn' in line and 'buildings:' in line and turn not in out['raw']:
            on = re.findall(r'Mining Station \(Power On[^)]*\)\[mining raw (\d+)/', line)
            out['raw'][turn] = sum(int(x) for x in on)
            out['mines'][turn] = len(on)
            if turn == 120:
                out['factories120'] = len(re.findall(r'(?:Heavy|Light) Vehicle Plant \(', line))
                out['launchers120'] = len(re.findall(r'Missile Launcher \(', line))
        m = re.search(r'Game over on turn (\d+): red rank (\d+)', line)
        if m:
            out['end'] = int(m.group(1))
            out['alive'] = int(m.group(2)) > 0 and out['end'] >= 200
    return out


def arm(labels):
    folders = [Path(p) for label in labels.split(',') for p in sorted(glob.glob(str(RUNS / f'{label}-w*-s*')))]
    return [game(f) for f in folders if f.is_dir()]


def mean(values):
    values = list(values)
    return f'{statistics.mean(values):6.1f}' if values else '     -'


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    print('arm | games | powered raw t60 t80 t100 t120 | mines t120 | factories t120 | launchers t120 | worth t140 | '
          'end turn | alive')
    for labels in sys.argv[1:]:
        games = arm(labels)
        raws = ' '.join(mean(g['raw'].get(t, 0) for g in games) for t in (60, 80, 100, 120))
        print(f"{labels} | {len(games)} | {raws} | {mean(g['mines'].get(120, 0) for g in games)} | "
              f"{mean(g.get('factories120', 0) for g in games)} | {mean(g.get('launchers120', 0) for g in games)} | "
              f"{statistics.mean(g.get('worth140', 0) for g in games):.2f} | {mean(g['end'] for g in games)} | "
              f"{sum(g['alive'] for g in games)}")


if __name__ == '__main__':
    main()
