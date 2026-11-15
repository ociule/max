#!/usr/bin/env python3
"""One turn of the defense loop (DEFENSE-LOOP-PLAN.md): mock check, paid batch, measures, gate, failure review.

    python3 tools/jev_loop.py --label b17 --exe runs/exes/bundle17.exe --expect "the Defend group charges"
    python3 tools/jev_loop.py --label b17 --exe runs/exes/bundle17.exe --paid --baseline j18-b16-120

Steps, each written to runs/LABEL-loop.md:
1. Mock: worlds 0, 3, 9 and 6 with mock answers (free), as m-LABEL. Stops when a game is falsified (assertion or
   abandoned end of turn wait) or an --expect pattern (a log text a new script prints) shows in none of the games.
2. With --paid only: worlds 0, 3 and 9 with Jev (about $0.02 for 120 turns), as jLABEL-TURNS. Paid games cost the
   user's Jev credits: run this step only when the user approved the batch.
3. Measures (tools/jev_measures.py) and the gate against --baseline (tools/jev_gate.py).
4. Failure review (tools/jev_review.py): the most frequent finding kinds of the paid games, the next fixes to look at.
Games run 1 to 3 at a time (the user, 2026-11-15: 2 or 3 when the machine's load is low): --parallel auto takes 3
when the 1-minute load average is under a quarter of the cores, 2 under half, else 1. The classic AI thinks for a
fixed time per tick, so check the batch table's "classic cutoffs" column against one-at-a-time batches.
"""

import argparse
import collections
import json
import os
import pathlib
import re
import subprocess
import sys

TOOLS = pathlib.Path(__file__).resolve().parent
ROOT = TOOLS.parent
RUNS = ROOT / 'runs'
MOCK_GAMES = '0:42,3:7,9:21,6:13'
PAID_GAMES = '0:42,3:7,9:21'


def run(command, log):
    log.append('$ ' + ' '.join(command))
    result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True)
    output = (result.stdout + result.stderr).strip()
    return result.returncode, output


def parallel_games(setting):
    # 3 when the 1-minute load is under a quarter of the cores, 2 under half, else 1
    if setting != 'auto':
        return int(setting)
    cores = os.cpu_count() or 1
    load = os.getloadavg()[0]
    return 3 if load < cores / 4 else 2 if load < cores / 2 else 1


def folders(label):
    return sorted(p for p in RUNS.glob(label + '-*') if p.is_dir())


def falsified(folder):
    reasons = []
    stats = folder / 'stats.jsonl'
    if stats.exists():
        for line in stats.open():
            try:
                row = json.loads(line)
            except ValueError:
                continue
            if row.get('assertions'):
                reasons.append('assertion')
            if row.get('end_turn', {}).get('wait_abandoned'):
                reasons.append('abandoned end of turn wait')
    return sorted(set(reasons))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--label', required=True, help='the candidate, e.g. b17')
    parser.add_argument('--exe', required=True)
    parser.add_argument('--turns', type=int, default=120)
    parser.add_argument('--expect', action='append', default=[], help='log text a new script prints')
    parser.add_argument('--paid', action='store_true', help='also run the paid batch (the user approved it)')
    parser.add_argument('--baseline', default='j18-b16-120', help='paid batch label to gate against')
    parser.add_argument('--skip-mock', action='store_true')
    parser.add_argument('--parallel', default='auto', help='games at the same time: 1, 2, 3 or auto (by load)')
    args = parser.parse_args()

    log = []
    report = [f'# Loop {args.label}', '', f'exe `{args.exe}`, {args.turns} turns', '']

    mock_label = f'm-{args.label}'
    if not args.skip_mock:
        parallel = parallel_games(args.parallel)
        code, output = run([sys.executable, str(TOOLS / 'jev_batch.py'), '--label', mock_label, '--games', MOCK_GAMES,
                            '--turns', str(args.turns), '--mock', '--exe', args.exe, '--parallel', str(parallel)], log)
        report += ['## 1. Mock', '', f'batch exit code {code}', '']
    games = folders(mock_label)
    problems = {f.name: falsified(f) for f in games if falsified(f)}
    found = collections.Counter()
    for folder in games:
        text = (folder / 'game.log').read_text(errors='replace') if (folder / 'game.log').exists() else ''
        for pattern in args.expect:
            found[pattern] += text.count(pattern)
    report += [f'- games: {len(games)}; falsified: {problems or "none"}']
    report += [f'- "{pattern}": {found[pattern]} times' for pattern in args.expect]
    missing = [p for p in args.expect if found[p] == 0]
    code, measures = run([sys.executable, str(TOOLS / 'jev_measures.py'), '--label', mock_label], log)
    report += ['', '```', measures, '```', '']
    if problems or missing:
        report += [f'**Stopped after the mock**: falsified {problems or "none"}, never seen: {missing or "none"}.']
        write(args, report, log)
        return 1

    if args.paid:
        paid_label = f'j{args.label}-{args.turns}'
        parallel = parallel_games(args.parallel)
        code, output = run([sys.executable, str(TOOLS / 'jev_batch.py'), '--label', paid_label, '--games', PAID_GAMES,
                            '--turns', str(args.turns), '--exe', args.exe, '--parallel', str(parallel)], log)
        report += ['## 2. Paid batch', '', f'`{paid_label}`, exit code {code}', '']
        table = RUNS / f'{paid_label}.md'
        if table.exists():
            report += [table.read_text(), '']
        code, measures = run([sys.executable, str(TOOLS / 'jev_measures.py'), '--label', paid_label], log)
        report += ['## 3. Measures and gate', '', '```', measures, '```', '']
        code, gate = run([sys.executable, str(TOOLS / 'jev_gate.py'), '--baseline', args.baseline, '--candidate',
                          paid_label], log)
        report += [gate, '']
        kinds = collections.Counter()
        for folder in folders(paid_label):
            code, review = run([sys.executable, str(TOOLS / 'jev_review.py'), str(folder)], log)
            for line in review.splitlines():
                m = re.match(r'(controller|choice|info) turn\s+\d+\s+([^:]+):', line)
                if m:
                    kinds[f'{m.group(1)}: {m.group(2).strip()}'] += 1
        report += ['## 4. Failure review: most frequent findings', '']
        report += [f'- {count} x {kind}' for kind, count in kinds.most_common(12)] or ['- none']
        report += ['']

    write(args, report, log)
    return 0


def write(args, report, log):
    report += ['## Commands', '', '```', *log, '```', '']
    path = RUNS / f'{args.label}-loop.md'
    path.write_text('\n'.join(report))
    print('\n'.join(report))
    print(f'written to {path}')


if __name__ == '__main__':
    sys.exit(main())
