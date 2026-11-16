#!/usr/bin/env python3
"""The long-game gate: pooled survival of a candidate against a baseline over the same world:seed games.

    python3 tools/jev_survival.py --baseline jd21-200 --candidate jd26-200

Both are batch labels (runs/LABEL.json from tools/jev_batch.py), or several comma separated, pooled. Games are paired
by world and seed; only the pairs both sides played count. Reruns of one world:seed (older batches, played without the
reply cache) are averaged, so a game counts as alive in the share of its runs that stood. Per game: the end turn (the turn Jev was wiped out, or the
last turn when it stood), alive at the end, alive and ranked first.

Rules, fixed before the first comparison (2026-11-16, DEFENSE-LOOP-PLAN.md "Day loop"):
- KEEP: the mean end turn rises by at least 5 and the alive-and-first count does not fall, or the alive count rises
  by at least 2 with the mean end turn no more than 5 lower.
- REJECT: the mean end turn falls by at least 5 and the alive count does not rise, or the alive count falls by 2.
- otherwise INCONCLUSIVE.
Writes runs/CANDIDATE-survival.md.
"""

import argparse
import json
import pathlib
import re

RUNS = pathlib.Path(__file__).resolve().parent.parent / 'runs'


def games(labels):
    out = {}
    for label in labels.split(','):
        rows = json.loads((RUNS / f'{label}.json').read_text())
        for row in rows:
            match = re.search(r'-w(\d+)-s(\d+)', row['name'])
            out.setdefault((int(match.group(1)), int(match.group(2))), []).append(row)
    return out


def outcome(rows, turns):
    ends = [row.get('turns_played') or 0 for row in rows]
    alive = [end >= turns and (row.get('rank') or 0) > 0 for end, row in zip(ends, rows)]
    first = [a and row.get('rank') == 1 for a, row in zip(alive, rows)]
    return sum(ends) / len(rows), sum(alive) / len(rows), sum(first) / len(rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--baseline', required=True)
    parser.add_argument('--candidate', required=True)
    parser.add_argument('--turns', type=int, default=200)
    parser.add_argument('--margin', type=float, default=5,
                        help='end-turn margin (5 until 2026-11-16; 8 from the night of 2026-11-16 on, Fable: 18 '
                             'candidate games against the pooled baseline, within-seed SD 13.6)')
    args = parser.parse_args()

    base, cand = games(args.baseline), games(args.candidate)
    pairs = sorted(set(base) & set(cand))
    lines = [f'# Survival gate: {args.candidate} against {args.baseline}, {args.turns} turns', '',
             '| world:seed | baseline end | candidate end | baseline alive | candidate alive | difference |',
             '|---|---|---|---|---|---|']
    total = {'base': [0, 0, 0], 'cand': [0, 0, 0]}
    for key in pairs:
        b, c = outcome(base[key], args.turns), outcome(cand[key], args.turns)
        for side, value in (('base', b), ('cand', c)):
            total[side] = [t + v for t, v in zip(total[side], value)]

        def alive(value):
            return f'{value[1]:.2g} ({value[2]:.2g} first)'
        lines.append(f'| {key[0]}:{key[1]} | {b[0]:.0f} | {c[0]:.0f} | {alive(b)} | {alive(c)} | {c[0] - b[0]:+.0f} |')
    if not pairs:
        raise SystemExit('no world:seed game played by both')
    n = len(pairs)
    mean_b, mean_c = total['base'][0] / n, total['cand'][0] / n
    alive_b, alive_c = total['base'][1], total['cand'][1]
    first_b, first_c = total['base'][2], total['cand'][2]
    margin = args.margin
    if (mean_c - mean_b >= margin and first_c >= first_b) or (alive_c - alive_b >= 2 and mean_c - mean_b > -margin):
        verdict = 'KEEP'
    elif (mean_b - mean_c >= margin and alive_c <= alive_b) or alive_b - alive_c >= 2:
        verdict = 'REJECT'
    else:
        verdict = 'INCONCLUSIVE'
    lines += ['', f'{n} games: mean end turn {mean_b:.1f} -> {mean_c:.1f}, alive {alive_b:.2g} -> {alive_c:.2g}, '
              f'alive and first {first_b:.2g} -> {first_c:.2g}', '', f'**{verdict}**']
    text = '\n'.join(lines)
    (RUNS / f'{args.candidate.split(",")[0]}-survival.md').write_text(text + '\n')
    print(text)


if __name__ == '__main__':
    main()
