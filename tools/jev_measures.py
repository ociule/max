#!/usr/bin/env python3
"""Defense measures of Jev games, per game, from runs/NAME/ (game.log, stats.jsonl, run.json).

    python3 tools/jev_measures.py runs/j16-b15-long200-w0-s42 runs/j16-b15-long200-w3-s7
    python3 tools/jev_measures.py --label j16-b15-long200        every runs/LABEL-* folder

The measures of DEFENSE-LOOP-PLAN.md ("Measures"), next to rank, points and worth:

- the turn of the first hit on a base building, and the turns from it to the wipe out or the end;
- units and worth of both teams at turns 100, 120 and 140 (stats.jsonl), Jev's factories, mines and raw income
  at those turns (Jev's turn lines);
- hits landed and kills per unit lost, by unit type, from turn 90 on;
- damage taken from enemies the target could not fire back at ("target outranged or wrong target type");
- planes destroyed by the team's air defense, Anti Aircraft turrets lost and to what;
- builders (Engineers, Constructors) lost within 6 cells of the team's buildings;
- Eco-spheres working at those turns and the points lost with destroyed ones;
- air: plane strikes, those inside Anti Aircraft range, Anti Aircraft shots at planes; the spotter rule's log
  (Radars over the defenses, Scanners for the long range units) and why builders gave up sites;
- surveying: rich raw cells known (survey lines) and the map's rich sites within 24 cells surveyed by turn 50
  (mine ground lines).

The team is red (Jev in the usual batches; the classic red seat in classic against classic baselines). Game logs
of classic against classic have no Jev lines: their per type losses, factories and mines stay empty.
"""

import argparse
import collections
import json
import pathlib
import re
import sys

RUNS = pathlib.Path(__file__).resolve().parent.parent / 'runs'
TURNS = (100, 120, 140)
AIRCRAFT = {'Ground Attack Plane', 'Fighter', 'Bomber', 'AWAC', 'Air Transport'}
BUILDINGS = {
    'Anti Aircraft', 'Artillery', 'Gun Turret', 'Missile Launcher', 'Radar', 'Storage Unit', 'Power Generator',
    'Power Station', 'Eco-sphere', 'Mining Station', 'Habitat', 'Heavy Vehicle Plant', 'Light Vehicle Plant',
    'Air Units Plant', 'Shipyard', 'Connector', 'Research Centre', 'Gold Refinery', 'Training Hall', 'Barracks',
    'Fuel Tank', 'Gold Vault', 'Dock', 'Depot', 'Hangar', 'Water Platform', 'Bridge', 'Road', 'Land Mine',
    'Sea Mine', 'Block'}
BUILDERS = {'Engineer', 'Constructor'}

HIT = re.compile(r'Hit: (\w+) (.+?) at \[(\d+),(\d+)\] range (\d+) -> (\w+) (.+?) at \[(\d+),(\d+)\], (\d+) damage, '
                 r'(\d+) hits left, distance (\d+), (target can fire back|target outranged or wrong target type)')
TURN = re.compile(r'Jev red: turn (\d+), (\d+) units, buildings: (.*?); base raw (-?\d+)')
LOST = re.compile(r'Jev red: lost (.+?) at \[(\d+),(\d+)\]')
PLANE_STRIKE = re.compile(r'Hit: green (?:Ground Attack Plane|Bomber|Fighter) at \[(\d+),(\d+)\]')
AA_SHOT = re.compile(r'Hit: red (?:Mobile )?Anti Aircraft at .*? -> green (?:Ground Attack Plane|Bomber|Fighter|AWAC|Air '
                     r'Transport) ')
AA_AT = re.compile(r'Anti Aircraft \([^)]*? at \[(\d+),(\d+)\]')
AA_RANGE = 8
SPOTTER_EVENTS = {
    'spotter Radars ordered': 'the defenses cannot see what they can hit',
    'Scanners ordered': 'the long range units need a spotter that sees as far as they fire',
    'Scanner joins a group': 'as its long range spotter',
    'charges with a spotter note': "the charge's spotters see",
    'Raid waits for a spotter': 'the Raid group waits for a spotter',
}
SITE = re.compile(r'\[(\d+),(\d+)\] raw (\d+) fuel \d+ \d+ cells from a building (surveyed|not surveyed)')


def measure(folder):
    folder = pathlib.Path(folder)
    result = {'name': folder.name}
    run = json.loads((folder / 'run.json').read_text()) if (folder / 'run.json').exists() else {}
    over = run.get('result', '') or ''
    m = re.search(r'Game over on turn (\d+): red rank (\d+), points (\d+), worth (\d+)', over)
    result['end_turn'] = int(m.group(1)) if m else None
    result['rank'] = int(m.group(2)) if m else None
    result['points'] = int(m.group(3)) if m else None
    result['wiped_out'] = bool(m) and m.group(2) == '0'  # rank 0: out of the game
    for side in ('red', 'green'):
        m = re.search(side + r' rank \d+.*?factories built (\d+), mines built (\d+)', over)
        result[side + '_factories_built'], result[side + '_mines_built'] = (int(m.group(1)), int(m.group(2))) if m \
            else (None, None)

    # units and worth of both teams, points lost
    teams_at = {}
    points_lost = 0
    last_points = None
    seen_turns = set()
    stats = folder / 'stats.jsonl'
    if stats.exists():
        for line in stats.open():
            try:
                row = json.loads(line)
            except ValueError:
                continue
            turn = row.get('turn')
            teams = row.get('teams')
            if not teams or turn in seen_turns or 'red' not in teams:
                continue
            seen_turns.add(turn)
            points = teams['red'].get('points', 0)
            if last_points is not None and points < last_points:
                points_lost += last_points - points
            last_points = points
            if turn in TURNS:
                teams_at[turn] = {side: {'units': value.get('units'), 'worth': value.get('worth')}
                                  for side, value in teams.items()}
    result['teams_at'] = teams_at
    result['points_lost'] = points_lost

    turn = 0
    buildings = []
    jev_at = {}
    first_base_hit = None
    hits = collections.Counter()
    kills = collections.Counter()
    lost = collections.Counter()
    killed_by_hits = collections.Counter()
    unanswered_damage = 0
    damage_taken = 0
    planes_destroyed = 0
    aa_lost = collections.Counter()
    builders_lost_in_base = 0
    rich_known = None
    rich_sites = {}
    charges = collections.Counter()
    mine_cut_turns = set()
    eco_waits = 0
    anti_air_at = []
    plane_strikes = 0
    plane_strikes_in_aa_range = 0
    aa_shots_at_planes = 0
    spotting = None
    spotter_events = collections.Counter()
    give_ups = collections.Counter()
    enemy_hits = []  # (turn, attacker, range, damage) of every enemy hit on Jev
    log = folder / 'game.log'
    lines = log.read_text(errors='replace').splitlines() if log.exists() else []
    for line in lines:
        m = TURN.match(line)
        if m:
            turn = int(m.group(1))
            text = m.group(3)
            buildings = [(int(x), int(y)) for x, y in re.findall(r'at \[(\d+),(\d+)\] complex', text)]
            anti_air_at = [(int(x), int(y)) for x, y in AA_AT.findall(text)]
            if turn in TURNS:
                # powered mines only: a switched-off Mining Station mines nothing (Fable's advice, 2026-11-16)
                mines = re.findall(r'Mining Station \(Power On[^)]*\)\[mining raw (\d+)/', text)
                jev_at[turn] = {
                    'factories': len(re.findall(r'(?:Heavy|Light) Vehicle Plant \(|Air Units Plant \(|Shipyard \(', text)),
                    'mines': len(mines), 'raw_mined': sum(int(x) for x in mines),
                    'eco_spheres_on': len(re.findall(r'Eco-sphere \(Power On', text)),
                    'missile_launchers': len(re.findall(r'Missile Launcher \(', text)),
                    'anti_air': len(re.findall(r'Anti Aircraft \(', text))}
            continue
        m = re.match(r'Command line: (?:Game over on turn|Turn) (\d+)', line)
        if m:
            turn = int(m.group(1))
        m = PLANE_STRIKE.match(line)
        if m:
            x, y = int(m.group(1)), int(m.group(2))
            plane_strikes += 1
            plane_strikes_in_aa_range += any((x - ax) ** 2 + (y - ay) ** 2 <= AA_RANGE ** 2 for ax, ay in anti_air_at)
        if AA_SHOT.match(line):
            aa_shots_at_planes += 1
        m = HIT.match(line)
        if m:
            attacker_team, attacker, target_team, target = m.group(1), m.group(2), m.group(6), m.group(7)
            if attacker_team == 'green' and target_team == 'red':
                damage_taken += int(m.group(10))
                enemy_hits.append((turn, attacker, int(m.group(5)), int(m.group(10))))
                if m.group(13).startswith('target outranged'):
                    unanswered_damage += int(m.group(10))
                if target in BUILDINGS and target not in ('Connector',) and first_base_hit is None:
                    first_base_hit = turn
                if target == 'Anti Aircraft' and m.group(11) == '0':
                    aa_lost[attacker] += 1
                if target not in BUILDINGS and m.group(11) == '0' and turn >= 90:
                    killed_by_hits[target] += 1
            if attacker_team == 'red' and target_team == 'green' and turn >= 90:
                hits[attacker] += 1
                kills[attacker] += m.group(11) == '0'
            if attacker_team == 'red' and target_team == 'green' and target in AIRCRAFT and m.group(11) == '0':
                planes_destroyed += 1
            continue
        m = LOST.match(line)
        if m:
            unit, x, y = m.group(1), int(m.group(2)), int(m.group(3))
            if turn >= 90:
                lost[unit] += 1
            if unit in BUILDERS and any(max(abs(x - bx), abs(y - by)) <= 6 for bx, by in buildings):
                builders_lost_in_base += 1
            continue
        if 'the Defend group charges the enemy' in line:
            charges['started'] += 1
            charges['last resort' if 'a last resort' in line else 'winnable'] += 1
        elif "the Defend group's charge on the enemy at" in line and ' ends: ' in line:
            charges['ended: ' + line.split(' ends: ')[1].split(',')[0]] += 1
        elif "the Defend group's charge on the enemy at" in line and 'goes in' in line:
            charges['went in'] += 1
        elif 'the Defend group charges, focused fire, no question' in line:
            charges['focused shots'] += 1
        if re.search(r'the Mining Station at \[\d+,\d+\] (is not joined to the powered base|needs \d+ connectors)', line):
            mine_cut_turns.add(turn)
        if 'a new Eco-sphere waits' in line:
            eco_waits += 1
        if 'spotting: ' in line:
            spotting = f'turn {turn}: ' + line.split('spotting: ', 1)[1]
        for name, text in SPOTTER_EVENTS.items():
            spotter_events[name] += text in line and 'chose' not in line
        m = re.search(r' gives up the .*? site at \[\d+,\d+\]: (.*)\.$', line)
        if m:
            reason = m.group(1)
            give_ups['walled in' if 'walled in' in reason else 'no progress for 2 turns' if 'come closer' in reason
                     else 'site taken' if reason.startswith('the site is taken') else 'walk too long'] += 1
        m = re.search(r'survey: center .*?, (\d+) rich raw cells known', line)
        if m:
            rich_known = int(m.group(1))
        if 'mine ground:' in line:
            for x, y, raw, state in SITE.findall(line):
                if int(raw) >= 12:
                    site = (int(x), int(y))
                    # one deposit's anchor moves by a cell or two between lines: the first known within 2 cells
                    site = next((known for known in rich_sites
                                 if abs(known[0] - site[0]) <= 2 and abs(known[1] - site[1]) <= 2), site)
                    # the first turn it shows surveyed (it may be listed unsurveyed first)
                    if state == 'surveyed' and rich_sites.get(site) is None:
                        rich_sites[site] = turn
                    else:
                        rich_sites.setdefault(site, None)

    # classic against classic: no Jev lines, the units lost are the kills the enemy's hits logged
    if not lost:
        lost = killed_by_hits
    result['first_base_hit'] = first_base_hit
    end = result['end_turn'] or turn
    result['base_hit_to_end'] = end - first_base_hit if first_base_hit is not None else None
    result['jev_at'] = jev_at
    per_type = {}
    for unit in sorted(set(hits) | set(lost)):
        per_type[unit] = {'hits': hits[unit], 'kills': kills[unit], 'lost': lost[unit]}
    result['after_90'] = per_type
    result['hits_after_90'] = sum(hits.values())
    result['kills_after_90'] = sum(kills.values())
    result['units_lost_after_90'] = sum(lost.values())
    result['damage_taken'] = damage_taken
    # what ended the base: the enemy damage of the last 30 turns by attacker type, with its longest range
    final = {}
    for hit_turn, attacker, hit_range, damage in enemy_hits:
        if hit_turn > turn - 30:
            entry = final.setdefault(attacker, [0, 0, 0])
            entry[0] += damage
            entry[1] += 1
            entry[2] = max(entry[2], hit_range)
    result['last_30_damage'] = dict(sorted(final.items(), key=lambda item: -item[1][0]))
    result['unanswered_damage'] = unanswered_damage
    result['planes_destroyed'] = planes_destroyed
    result['anti_air_lost'] = dict(aa_lost)
    result['builders_lost_in_base'] = builders_lost_in_base
    result['rich_raw_cells_known'] = rich_known
    result['charges'] = dict(charges)
    result['mine_cut_turns'] = len(mine_cut_turns)
    result['eco_waits'] = eco_waits
    result['plane_strikes'] = plane_strikes
    result['plane_strikes_in_aa_range'] = plane_strikes_in_aa_range
    result['aa_shots_at_planes'] = aa_shots_at_planes
    result['spotting'] = spotting
    result['spotter_events'] = {k: v for k, v in spotter_events.items() if v}
    result['give_ups'] = dict(give_ups)
    # "stay" answers by military units in danger, from Jev's answers
    stays_in_danger = 0
    questions = folder / 'questions.jsonl'
    if questions.exists():
        for line in questions.open():
            try:
                row = json.loads(line)
            except ValueError:
                continue
            request = row.get('request', {})
            if 'military' not in request.get('questions', {}):
                continue
            if row.get('reply', {}).get('choice') == 'stay' and \
                    request.get('state', {}).get('you', {}).get('danger_here', 0) > 0:
                stays_in_danger += 1
    result['stays_in_danger'] = stays_in_danger
    surveyed_by_50 = sum(1 for at in rich_sites.values() if at is not None and at <= 50)
    result['rich_sites_surveyed_by_50'] = f'{surveyed_by_50} of {len(rich_sites)}' if rich_sites else None
    return result


def show(results):
    def ratio(a, b):
        return f'{a / b:.2f}' if b else '-'

    for r in results:
        print(f"== {r['name']}: rank {r['rank']}, points {r['points']}, end turn {r['end_turn']}"
              f"{', wiped out' if r['wiped_out'] else ''}")
        print(f"   first hit on a base building: turn {r['first_base_hit']}, {r['base_hit_to_end']} turns to the end;"
              f" points lost with Eco-spheres {r['points_lost']}")
        for turn in TURNS:
            teams = r['teams_at'].get(turn)
            jev = r['jev_at'].get(turn, {})
            if not teams:
                continue
            red, green = teams.get('red', {}), teams.get('green', {})
            print(f"   turn {turn}: units {red.get('units')}/{green.get('units')} (ratio "
                  f"{ratio(red.get('units') or 0, green.get('units') or 0)}), worth {red.get('worth')}/"
                  f"{green.get('worth')} ({ratio(red.get('worth') or 0, green.get('worth') or 0)})"
                  + (f"; Jev factories {jev['factories']}, mines {jev['mines']}, raw {jev['raw_mined']}/turn, "
                     f"Eco-spheres on {jev['eco_spheres_on']}, Missile Launchers {jev['missile_launchers']}, "
                     f"AA {jev['anti_air']}" if jev else ''))
        print(f"   factories built {r['red_factories_built']}/{r['green_factories_built']}, mines built "
              f"{r['red_mines_built']}/{r['green_mines_built']}")
        print(f"   after turn 90: hits {r['hits_after_90']}, kills {r['kills_after_90']}, units lost "
              f"{r['units_lost_after_90']}, kills per unit lost {ratio(r['kills_after_90'], r['units_lost_after_90'])}")
        for unit, value in r['after_90'].items():
            print(f"      {unit}: hits {value['hits']}, kills {value['kills']}, lost {value['lost']}")
        print(f"   damage taken {r['damage_taken']}, of it from enemies the target could not answer "
              f"{r['unanswered_damage']} ({ratio(100 * r['unanswered_damage'], r['damage_taken'])}%)")
        if r.get('last_30_damage'):
            print('   last 30 turns, enemy damage by attacker: ' + ', '.join(
                f'{name} {damage} ({count} hits, range up to {rng})'
                for name, (damage, count, rng) in list(r['last_30_damage'].items())[:5]))
        print(f"   planes destroyed {r['planes_destroyed']}, Anti Aircraft turrets lost {r['anti_air_lost']}")
        print(f"   builders lost within 6 cells of the base: {r['builders_lost_in_base']}")
        print(f"   survey: rich raw cells known {r['rich_raw_cells_known']}, map rich sites (12+) surveyed by turn 50:"
              f" {r['rich_sites_surveyed_by_50']}")
        print(f"   group charges: {r['charges'] or 'none'}; 'stay' answers in danger {r['stays_in_danger']}; turns a mine "
              f"waited for its connectors {r['mine_cut_turns']}; Eco-spheres held for the army {r['eco_waits']}")
        print(f"   air: plane strikes {r['plane_strikes']}, of them inside Anti Aircraft range {r['plane_strikes_in_aa_range']}"
              f", Anti Aircraft shots at planes {r['aa_shots_at_planes']}")
        print(f"   spotting: {r['spotting'] or 'not logged'}; spotter scripts {r['spotter_events'] or 'none'}")
        print(f"   sites given up: {r['give_ups'] or 'none'}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('folders', nargs='*', help='run folders')
    parser.add_argument('--label', help='every runs/LABEL-* folder')
    parser.add_argument('--json', action='store_true', help='print the numbers as JSON')
    args = parser.parse_args()
    folders = list(args.folders)
    if args.label:
        folders += sorted(str(p) for p in RUNS.glob(args.label + '-*') if p.is_dir())
    if not folders:
        parser.error('no run folders')
    results = [measure(folder) for folder in folders]
    if args.json:
        json.dump(results, sys.stdout, indent=1, default=str)
        print()
    else:
        show(results)


if __name__ == '__main__':
    main()
