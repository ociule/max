#!/usr/bin/env python3
"""The defense loop's gate: a candidate batch against a baseline batch, by the rules of DEFENSE-LOOP-PLAN.md.

    python3 tools/jev_gate.py --baseline j18-b16-120 --candidate j19-b17-120

Both are batch labels (runs/LABEL-wWORLD-sSEED folders), or several comma separated whose runs are averaged per world, played on the same world:seed games and the same number of
turns. The measures come from tools/jev_measures.py. Prints a table per world and a verdict, and writes it to
runs/CANDIDATE-gate.md.

Leading indicators (DEFENSE-LOOP-PLAN.md, Gate), at the last common turn of 100/120/140, mean over the worlds:
- units: Jev's units over classic's;
- worth: Jev's worth over classic's;
- kills per unit lost after turn 90;
- unanswered damage: the share of the damage Jev took from enemies the target could not fire back at.

Rules, fixed before the first comparison (2026-11-15):
1. REJECT when a world eliminated in the candidate was not eliminated in the baseline, or the candidate's mean points
   fall below 50% of the baseline's (80% until 2026-11-15; the user: "we must teach Jev to defend, that's more
   important" than points at turn 120).
2. KEEP when at least 2 of the 4 leading indicators improve beyond their noise margin (units and worth +0.05, kills
   per unit lost +0.10, unanswered damage -5 points) and none gets worse beyond its margin.
3. Otherwise INCONCLUSIVE: more games, or a longer confirmation run.
These are 120-turn leading indicators; the objective (alive at turn 200 with 3 Eco-spheres, ranked first) is checked
with the 200-turn confirmation.
"""

import argparse
import collections
import pathlib
import re
import statistics
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import jev_measures  # noqa: E402

RUNS = jev_measures.RUNS
POINTS_FLOOR = 0.5
MARGINS = {'units': 0.05, 'worth': 0.05, 'kills_per_loss': 0.10, 'unanswered': -5.0}
NAMES = {'units': 'units ratio', 'worth': 'worth ratio', 'kills_per_loss': 'kills per unit lost after 90',
         'unanswered': 'unanswered damage %'}


def world_key(name):
    m = re.search(r'-(w\d+-s\d+(?:-r\d+)?)$', name)
    return m.group(1) if m else name


def indicators(result):
    turns = sorted(result['teams_at'])
    turn = turns[-1] if turns else None
    teams = result['teams_at'].get(turn, {}) if turn else {}
    red, green = teams.get('red', {}), teams.get('green', {})

    def ratio(a, b):
        return a / b if a is not None and b else None

    return {
        'turn': turn,
        'units': ratio(red.get('units'), green.get('units')),
        'worth': ratio(red.get('worth'), green.get('worth')),
        'kills_per_loss': ratio(result['kills_after_90'], result['units_lost_after_90']) if result['units_lost_after_90']
        else None,
        'unanswered': 100.0 * result['unanswered_damage'] / result['damage_taken'] if result['damage_taken'] else None,
        'points': result['points'] or 0,
        'eliminated': result['wiped_out'],
    }


def load(labels):
    # one or more batch labels, comma separated: repeated runs of the same exe are averaged per world (2026-11-16:
    # the same bundle 18 exe gave kills per unit lost 1.14 and 1.35, points 281 and 235, world 3 324 and 155)
    runs = collections.defaultdict(list)
    for label in labels.split(','):
        for folder in sorted(p for p in RUNS.glob(label + '-w*') if p.is_dir()):
            runs[world_key(folder.name)].append(indicators(jev_measures.measure(folder)))
    result = {}
    for world, items in runs.items():
        merged = {}
        for key in items[0]:
            values = [item[key] for item in items if item[key] is not None]
            if key == 'eliminated':
                merged[key] = any(values)
            elif key == 'turn':
                merged[key] = min(values) if values else None
            else:
                merged[key] = statistics.mean(values) if values else None
        merged['runs'] = len(items)
        result[world] = merged
    return result


def mean(values):
    values = [v for v in values if v is not None]
    return statistics.mean(values) if values else None


def fmt(value, digits=2):
    return '-' if value is None else f'{value:.{digits}f}'


def gate(baseline, candidate):
    worlds = sorted(set(baseline) & set(candidate))
    lines = [f'# Gate: {args.candidate} against {args.baseline}', '',
             f'Worlds compared: {", ".join(worlds) or "none"}', '',
             '| world | indicator | baseline | candidate |', '|---|---|---|---|']
    for world in worlds:
        b, c = baseline[world], candidate[world]
        for key in ('units', 'worth', 'kills_per_loss', 'unanswered'):
            lines.append(f'| {world} | {NAMES[key]} (turn {c["turn"]}) | {fmt(b[key])} | {fmt(c[key])} |')
        lines.append(f'| {world} | points | {b["points"]:.0f} | {c["points"]:.0f} |')
        lines.append(f'| {world} | runs | {b["runs"]} | {c["runs"]} |')
        lines.append(f'| {world} | eliminated | {b["eliminated"]} | {c["eliminated"]} |')

    verdict = 'INCONCLUSIVE'
    reasons = []
    if not worlds:
        verdict = 'INCONCLUSIVE'
        reasons.append('no common worlds')
    else:
        new_losses = [w for w in worlds if candidate[w]['eliminated'] and not baseline[w]['eliminated']]
        points_b = mean([baseline[w]['points'] for w in worlds]) or 0
        points_c = mean([candidate[w]['points'] for w in worlds]) or 0
        better, worse = [], []
        lines += ['', '| indicator | baseline mean | candidate mean | change | margin |', '|---|---|---|---|---|']
        for key, margin in MARGINS.items():
            b = mean([baseline[w][key] for w in worlds])
            c = mean([candidate[w][key] for w in worlds])
            change = None if b is None or c is None else c - b
            lines.append(f'| {NAMES[key]} | {fmt(b)} | {fmt(c)} | {fmt(change)} | {margin:+} |')
            if change is None:
                continue
            if (margin > 0 and change >= margin) or (margin < 0 and change <= margin):
                better.append(NAMES[key])
            if (margin > 0 and change <= -margin) or (margin < 0 and change >= -margin):
                worse.append(NAMES[key])
        if new_losses:
            verdict = 'REJECT'
            reasons.append('new elimination on ' + ', '.join(new_losses))
        elif points_b and points_c < POINTS_FLOOR * points_b:
            verdict = 'REJECT'
            reasons.append(f'mean points {points_c:.0f} below {POINTS_FLOOR:.0%} of the baseline {points_b:.0f}')
        elif len(better) >= 2 and not worse:
            verdict = 'KEEP'
            reasons.append('better: ' + ', '.join(better))
        else:
            reasons.append('better: ' + (', '.join(better) or 'none') + '; worse: ' + (', '.join(worse) or 'none'))
    lines += ['', f'**Verdict: {verdict}** ({"; ".join(reasons)})', '']
    return verdict, '\n'.join(lines)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--baseline', required=True)
    parser.add_argument('--candidate', required=True)
    args = parser.parse_args()
    verdict, report = gate(load(args.baseline), load(args.candidate))
    print(report)
    (RUNS / f'{args.candidate.replace(",", "+")}-gate.md').write_text(report)
