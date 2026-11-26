# Jev prompt changelog

One entry per prompt change tried with `tools/jev_suite.py` or a game batch: what changed, the scores before and
after, kept or reverted. Newest first. The suite's margin varies by about ±0.03 between runs of the same prompt.

## 2026-11-19: bundles 50 to 62b (mock-only night, Expert opponent, forge)

No paid games (the user's rule: no Jev credits without asking; a paid milestone check of bundles 60 and 61 would cost
about $0.24 per 18 games). All numbers are mock games on forge (9 world:seed pairs x2 repeats, 200 turns), Expert
(opponent 3) unless said; Expert and God arms and normal and rich raw arms are never pooled. Full tables, seat tests and
findings in DEFENSE-LOOP-PLAN.md (local). Kept commits on `ai_controller`, not pushed:

- 10fd866 bundles 50 to 55: faster expansions, far mine escort, spend the pile, launchers where the danger is (details in
  DEFENSE-LOOP-PLAN.md); also native Linux/macOS slots in `tools/jev_match.py` and `src/resource_manager.cpp`.
- bea821b bundle 56: commander spin fix. A scripted answer set no `m_question`, a stale `command` turned it into a
  commander order and the commander spun (230,000 log lines in one game). Now `m_question` is `construction` or
  `military` before `Apply`. Bundle 57: air cover counts a Missile Launcher as 3 against planes
  (`JevAi_GetAirProtectionWeight`). God, rich raw: worth at turn 140 0.82 (56), 0.84 (57).
- 2c31c2a bundle 59: `GetMineLinkLength` 14 cells for 6-9 raw sites (was 10).
- ca57210 bundle 60: 28 cells for 12+ raw sites, mine search radius 24 -> 32. Normal raw, Expert: powered raw at
  turn 120 24.8 -> 28.4, mines 2.8 -> 3.2; first/second/eliminated 7/0/11 (59, 18 games) -> 11/3/22 (60, 36 games).
- d8a9048 bundle 61: the income fix from turn 30 instead of after the first Eco-sphere, two mines on the way with two
  Constructors. Normal raw: powered raw at 120 -> 34.1 (+37% on 59), mines 3.9, ranks 4/6/8 (18 games). Rich raw: level
  (45.1 against 46.3).

- bundle 64 (2026-11-20): no extra factory the power cannot run, a Power Station scripted when factories lack power and
  40+ raw is stored. 36 games normal raw, Expert: first/second/eliminated 9/10/17 (61, 18 games: 4/6/8), powered raw at
  turn 120 36.0 against 34.1, worth at 140 0.59 against 0.53, alive 19 of 36 against 10 of 18. Dropped on the way:
  bundle 63 (early rush response: 5/2/11, world 3 still eliminated).
  Paid milestone check (paid64-200, real Jev, Mac native, rich raw, Expert, 18 games, about $0.35): first/second/
  eliminated 4/2/12. Mock was kinder (4.5/5/8.5 per 18 at normal raw); real Jev does not beat Expert yet.

- bundle 71 (2026-11-20): the first Missile Launcher may start before a Heavy Vehicle Plant stands once an armed enemy
  land unit was sighted near the base on the last 6 turns; an idle Constructor or Engineer in reach (range + 3) of a
  visible armed enemy land unit steps to the neighbouring cell farthest from it ("the builder leaves the reach of an
  armed enemy"). Also the loss log: each lost unit logs the turn and the enemies in reach (6ca4886, log only). 36 games
  normal raw, Expert: first/second/eliminated 15/5/16 (per 18: 7.5/2.5/8; same-settings baseline c67norm-200, bundle 64,
  18 games: 5/5/8); Constructor/Engineer/Surveyor lost by turn 100 per 18: 13/20/27.5 against 19/33/41; powered raw at
  turn 60 15.3 and 15.4 against 18.2 (open: the retreat may cost building time), at 120 34.5 against 35.6. Dropped on the
  way: bundle 70 (build sites skipped near visible armed enemy land units: no fewer early builder losses, ranks 5/2/11).
- bundle 72 (2026-11-20): the early Launcher (before a Heavy Vehicle Plant stands) also needs spare base power and 30 raw
  stored. Bundle 71's turn-60 raw dip was one map: w3 s203, a Launcher and an Anti Aircraft on turns 9-20 starved a
  base with one Power Generator (mine Power Off, raw 0 from turn 30, eliminated turn 108). 36 games normal raw, Expert:
  first/second/eliminated 12/7/17 (per 18: 6/3.5/8.5; bundle 64: 4.5/5/8.5, c67norm-200 5/5/8), powered raw 17.7/24.8/
  31.6/34.2 at 60/80/100/120 (c67: 18.2/25.8/34.5/35.6), worth at 140 0.58 (0.61). Level with bundle 64 on ranks within
  the noise; builder losses are back at the bundle 64 level (71's drop was partly w3 s203 dying early).

Dropped (not committed): 58 (Power Station when power is short: no effect), the third Surveyor, 62 (builders flee:
about -18% raw at turn 100), 62b (builders guarded until turn 45: world 3 games survive 50 to 90 turns longer but still
end eliminated; 36 games 12/5/19 against 61's 4/6/8, raw -8%, inconclusive). The early rush on world 3 (classic Tanks
on turns 15 to 20) is unsolved. Seat tests: classic as green is eliminated too on w3 s103 and w9 s109 (bad green
starts); Jev as red is eliminated in 5 of 18, classic as red in 0.

## 2026-11-18: bundle 49, the air ring

Paid: je49 $0.235. Kept as the working baseline: bundle 49 (the classic AI's planes strike from the cell of least
projected damage and only when it is below their hits; Jev now maps the cells planes strike its buildings and in-base
builders from, wants one turret in reach of each, two once planes outgrow one turret's 24 damage, places turrets where
the most weak cells are, measures reach as the game does (squared distance), drops turrets for finished field
connectors, and prefers turret-covered sites for core buildings). Mock filter against jm44b: worth 0.58 -> 0.63, alive
7 -> 10, raw at turn 80 92%. Paid against je44b (18 games): end turn 191.2 -> 190.2, alive 9 -> 11, worth at 140 0.70 ->
0.67, raw at 120 35.2 -> 33.1; plane strikes 112.7 -> 84.1 a game, builder kills by planes in the base 126 -> 110, but
Scouts and Missile Crawlers took more, builder losses in the base 15.6 -> 16.6. INCONCLUSIVE at margin 8. Turret stats
from PATCHES.RES: Anti Aircraft attack 16, 2 shots, range 8; Ground Attack Plane 18 hits, armor 4, upgraded by the
classic AI to 27-35 hits and armor 5-7 after turn 100. Jev has 0-8 credits a game: no upgrades without gold. From now on
paid batches are stacked over 2-3 mock-passed bundles (the user).

## 2026-11-17/18: bundles 44 to 48 (advice review: armor, planes, builders; gold prototype)

Paid: je44b $0.236. Kept: 8921ed3 bundle 44b (armor matchup rule, Anti Aircraft cap under heavy strikes, late
builder protections): 18 games against bundle 40's 36, end turn 188.0 -> 191.2, alive 47% -> 50% (INCONCLUSIVE at margin
8). Not kept (free mock filter): 44 (early Connector wait cost mining), 46/47 (gold: refineries built in every game but
5 gold a turn displaces 5 raw at the mines, powered raw 20-30% lower), 48 (large builds wait for air cover: Constructor
losses not lower). The mock filter's limits were loosened (worth at most 0.05 lower, powered raw at most 10% lower, end
turn at most 8 lower: the worth ratio moves about +/-0.06 between 18-game mock arms).

## 2026-11-16/17 night: bundles 38 to 43b, Fable's advice (200 turns, 9 world:seed games x2)

Method: a free mock filter of 18 games against the baseline's mock arm (tools/jev_compare.py: powered raw, factories,
Missile Launchers, worth ratio at turn 140, end turn), then 18 paid games against bundles 33-36 pooled (45 games) with
tools/jev_survival.py --margin 8. jev_measures counts powered mines only.

Paid (cost from the bridge log): je38 $0.265, je40 $0.242, je40r $0.242: $0.749 of the user's $2.00.

Kept and committed: 8d909fd bundle 38 (bundles 33 + 34 without 35-36; no new mine while a mine is off or unjoined or
power is short, the mine Constructor leaves power, fuel and factory scripts alone, a fuel floor of 6, no Storage Unit
while a plant is due, plants per 8 raw up to 6, a third Constructor, bought upgrades applied to standing Radars and
turrets) and 50f1bae bundle 40 (Anti Aircraft where planes struck, one Missile Launcher more per 50 raw stored). Bundle
40 over 36 games against the pooled 45: end turn 183.0 -> 188.0, alive 33% -> 47%, worth at 140 0.53 -> 0.70,
factories at 120 3.2 -> 4.6. Not kept (mock filter): 39 alone (worth lower), 42 (builders kept out of enemy reach: the
economy fell, losses did not), 43 (more Mobile AA, the second on posted with the group: worth lower), 43b (the
count only: plane hits -8%, mining lower).

## 2026-11-16 day: bundles 26 to 37, mine-first economy (200 turns, worlds 0/3/9, 3 seeds each)

Test changes: a reply cache in the bridge (`--cache`), three seeds per world instead of reruns, the paired
survival gate `tools/jev_survival.py`, and from 13:00 normal resource levels (raw, fuel, gold 1; the slots had raw
medium, fuel poor, gold rich). Same-seed games differ from turn 1: Jev's near-tied answers and the classic AI's
wall-clock thinking budget.

Paid batches (cost from the bridge log): jd-det $0.023, jd21 $0.091, jd26 $0.157, jd27 $0.130, jd28 $0.126,
je21 $0.151, je30 $0.099, je31 $0.086, je32 $0.126, je33 $0.124, je34 $0.121, je35 $0.099, je36 $0.103,
je33r $0.117, je37 $0.096: $1.649 of the user's $2.00.

Kept and committed: be57e01 (bundle 33: mine Constructor, mine tiers 15+/8+/5-7, survey fixes, remote mine
Anti Aircraft; KEEP 179.7 -> 185.2 against bundle 21) and c1962c1 (bundles 34-36: plant top-up to 60 at the fast
order, fuel by demand, first Radar, insurance Gun Turret, builders' guard, Fable's survey order fixes, Engineer raw
discipline, one gold mine, range-first upgrades). Raw a turn at turns 60/80: 19/26 (bundle 33, two runs) -> 24/33
(bundle 35); survival level (the bundle 33 rerun moved 3.3 turns by itself). Not kept: 26 (ship Launchers with a
ready army), 29-32 (a bought Constructor: world 3 eliminated by early Tanks), 37 (8+ sites to 32 cells: no gain).
Jev against mock answers on bundle 33: 185.2 against 171.2.

Correction, 19:00 (Fable's review, checked): the raw figures above count switched-off mines. Powered raw at turns
80/100: bundle 33 23.3/28.4 (rerun 21.9/33.3), bundle 34 29.2/35.4, bundle 35 26.6/26.4, bundle 36 22.6/26.7. The
gain is bundle 34's; bundles 35-36 gave it back, and world 9 seed 209 regressed under 35-37 (148/151/132 against
182/158/177): power starved while the mine Constructor's block cleared every other builder script.

## 2026-11-16: bundles 22 to 25, tried overnight, not kept (200 turns, worlds 0/3/9)

Each against bundle 21 (committed 1b263c6), whose 200-turn runs were 181/alive/186, 196/alive/198 and 200/153/181:
mean end turn 188, 3 of 9 games alive at 200, 1 ranked first. Source diffs in `runs/exes/bundleNN-source/`.

- **22**, a Heavy Vehicle Plant per 8 raw mined up to 6, surplus places per 3 raw (jb22/jb22r, $0.105): 190/140/176,
  196/165/200, mean 178. More plants ordered, not more standing; world 3 lost both times. Rejected.
- **23**, a Mobile Anti Aircraft escort for each Constructor outside turret cover, at least one per Constructor up to
  3 (jb23/jb23r, $0.110): 186/182/185, 189/174/167, mean 181; Constructors lost 21 and 13 (bundle 21: 14, 15).
  Rejected.
- **24**, 4 more Missile Launchers, up to 12, while ships hit the base on the last 30 turns (jb24/jb24r, $0.108):
  alive/147/151, alive/174/alive, mean 179, 3 alive, 2 ranked first (world 0 286 points, world 9 715). On world 3
  the Launchers stood east facing the land attacks while Missile Cruisers shelled the west: no hit on a cruiser.
- **25**, 24 and Missile Launcher sites scored by the ship attack positions of the last 40 turns they reach
  (jb25/jb25r/jb25s, $0.156): alive/153/alive (201 and 286 points, ranked first), 200/190/172, 197/143/178; mean 181,
  2 alive, 2 ranked first; world 3 lost all three times, to enemy Assault Guns (2030 damage on turns 100 to 153 in the
  first). Survives the cruiser maps 0 and 9 that bundle 21 never held, loses world 3 that bundle 21 holds; not kept.

Noise: the same exe gives world 3 alive at 200 or wiped out on 143 to 153 (bundles 20, 21); three 200-turn runs per
candidate are the least that separates them. The night's paid batches cost $0.894 in all.

## 2026-11-16: bundle21 (the cover fires after the target falls; a 4th Eco-sphere waits for the army)

Why (jb18-long200 world 3, collapsed from 19 units against 20 at turn 100 to 3 against 37 at 120): charges rated "a
fight it wins" lost 3 of 4 chargers against a Missile Launcher and 1 of 2 against a Tank "with 6 enemies covering it":
EstimateFight stopped when the target fell, so the cover never fired back. World 0 stood with 6 Eco-spheres at turn
140 and 14 units against 55; classic scores 0 to 34 points, the objective asks for 3 Eco-spheres.

- EstimateFight: after the target falls, the cover still standing fires one more volley.
- From the 3rd Eco-sphere (standing or ordered), a new one waits until the Defend group has no open place and the base
  stores 60 raw materials.

200 turns: jb21-long200 ($0.060) world 3 alive at turn 200, ranked first, 303 points; worlds 0 and 9 wiped out on
181/186. Rerun jb21r-long200 ($0.064): world 3 alive at 200 (ranked second, its Eco-spheres lost late), 0 and 9 on
196/198. Mean end turn 194 over the two runs against 179 for bundle 20's two (198/200/179, 161/143/190). Kept.

## 2026-11-16: bundle20 (19b, and no build sites under known enemy fire or where builders were just lost)

Why (jb19b-120 world 3): an enemy Missile Launcher of range 11 killed 4 Engineers on the same cell [59,58], 11 cells
from it, on turns 104 to 118; the site kept being offered.

- Build sites are skipped within the reach of an enemy building known to fire (its range + 1) and within 2 cells of
  a builder lost on the last 20 turns.
- With bundle 19b: a Scanner when a group has no Scout that sees as far as its members fire, builders take air cover
  from a plane within 10 cells, Anti Aircraft site scoring counts field connectors.
- `tools/jev_gate.py` takes several comma separated labels per side and averages them per world.

Noise (jb18r-120, the bundle 18 exe rerun, $0.029): kills per unit lost after 90 1.35 against 1.14, worth 0.71 against
0.74, points 235 against 281 (world 3: 155 against 324). Pooled, jb19+jb19b against jb18+jb18r: units 0.73 (0.57),
worth 0.87 (0.73), unanswered damage 55% (61%), kills per unit lost 0.90 (1.25): INCONCLUSIVE.

200-turn confirmations (the objective): jb18-long200 ($0.039) wiped out on turns 178/125/188; **jb20-long200 ($0.064):
world 3 alive at turn 200, ranked first with 187 points, the first 200-turn survival; worlds 0 and 9 wiped out on 198
and 179** (mean 192 against 164 for bundle 18 and 160 for bundle 17). Kept on the objective and committed.

## 2026-11-16: bundle19 (air cover over the spotters, connector cover scoring, Scanner when no Scout, builders take air cover)

Why (jb18-120): world 0's Defend group had no Scout left and its Assault Guns (fire 6, see 5) were held out of every
charge with no Scanner made (only wanted for range above 9); Ground Attack Planes killed 7 of the 14 builders lost
after turn 90 on worlds 0 and 3; Anti Aircraft site scoring added the protection weight of what a site covers, 0 for
field connectors, so it was never drawn to the lines to far mines.

- A group gets a Scanner when a member fires farther than the group's Scouts see and farther than it sees itself.
- Builders between jobs move under the air defense when an armed enemy plane they see is within 10 cells.
- Anti Aircraft site scoring counts at least weight 1 for each building that needs cover.
- Once planes are seen, one air defense over each Missile Launcher and Radar (19 only, dropped in 19b).

Loop b19, paid jb19-120 ($0.020): **INCONCLUSIVE** against jb18-120: units ratio 0.66 (0.57), worth ratio 0.94
(0.74), kills per unit lost after 90 0.90 (1.14), unanswered damage 56% (60%); points 115/159/281 (214/324/306). World
0 ordered 11 Anti Aircraft by script (8) and built 2 Eco-spheres (6) with 3 plane strikes in the game; world 3 was
raw starved after an early attack (first hit turn 57). Bundle 19b drops the cover over Missile Launchers and Radars.

Loop b19b, paid jb19b-120 ($0.030): **INCONCLUSIVE** against jb18-120: units ratio 0.79 (0.57), worth ratio 0.80
(0.74), unanswered damage 53% (60%), kills per unit lost after 90 0.90 (1.14); points 148/125/258 (214/324/306).
Both 19 runs: the army up, kills per loss and points down. jb18's points are the best of any batch (world 3: 324,
before at most 181), so the baseline is rerun unchanged (jb18r) to measure the noise.

## 2026-11-15: bundle18 (spotters for the long range: Radars over the defenses, Scanners for the groups; walled-in builders)

Why (jb17-long200, 200 turns, wiped out on 195/134/150): Ground Attack Planes were the first source of damage after
turn 90 on all 3 worlds (about 1900/930/920), Missile Cruisers the second on worlds 0 and 9. The game's unit table
(SC_ATTRI) shows why the defenses did not answer: every turret sees 4 cells and fires 6 to 11 (Anti Aircraft 8,
Missile Launcher 11), and fires only at what the team sees. World 3 had no Radar all game: 54 plane strikes inside
Anti Aircraft range, 2 shots back; world 0, Radars over every turret from turn 100: 33 shots. A Scout sees 9, a Missile
Crawler fires 10: only a Scanner (14), an AWAC (12) or a Radar (18) spots for it. The user, 2026-11-15: "this is a
must, otherwise the long range is just wasted. even expeditionary task groups must bring a spotter with scan range
equal or greater than the long range attacker". Also: a Constructor on world 9 stood walled in by five buildings
from turn 44 to 131 and gave up 14 sites, each after a full walk allowance.

- **Spotter Radar**: once a defense that fires farther than it sees (Anti Aircraft, Missile Launcher, Artillery, Gun
  Turret) stands or is ordered with no Radar within 18 less its range, an Engineer or Constructor builds a Radar by
  script, before more air defense, inside the base where it sees around the most such defenses; it skips the edge
  Radar's gates (two free Engineers, the threatened edge), up to 4 Radars beyond the edge Radars' 4. An Engineer
  carrying too little loads first.
- **Scanners for the groups**: a Heavy Vehicle Plant makes a Scanner by script, before more long range units, for
  each group (Defend, Raid) with a unit that fires farther than a Scout sees. It stands among those units; in a
  charge, between them and the target, out of the target's reach; with the Raid group, 2 cells ahead of it.
- **The rule as a gate**: a charge member that fires farther than the group's spotters and members see holds back
  (the Scanner goes along when there is one); the Raid group does not set out until its spotters see as far as its
  longest range; a full Raid group without a spotter gets a Scout by script.
- **Walled-in builders**: a site may not take the last way out of an own unit standing within 2 cells of it. A walk
  that does not come closer for 2 turns ends ("walled in" when no cell around is free); one that comes closer goes on
  up to twice the estimate.
- Measures (`tools/jev_measures.py`): plane strikes, those inside Anti Aircraft range and the shots back; a spotting
  line every 20 turns (defenses no Radar sees around, group members no spotter covers); spotter script counts; why
  sites were given up.

Mock m-b18 (worlds 0/3/9/6, 120 turns): no falsified game; spotter Radars ordered 3/6/2/2, at turn 101 no defense
without a Radar around it and no Defend group member firing farther than its spotters see (Scanner, 14); sites
given up for no progress in 2 turns 9/4/1/2.

Loop b18 (`runs/b18-loop.md`), paid jb18-120 ($0.019): **KEEP** against jb17c-120. Means at turn 120: units ratio
0.57 (0.51), worth ratio 0.74 (0.54), kills per unit lost after 90 1.14 (0.97), unanswered damage 60% (65%); points
214/324/306 (112/72/218), no world eliminated. Committed; jb18-120 is the baseline.

## 2026-11-15: bundle17 (group charge, no stay under fire, far-mine air cover, Eco-sphere pacing, the loop tools)

Why (j16-j18, DEFENSE-LOOP-PLAN.md slices 3, 4 and 7): after turn 90 Jev killed 0.3-0.7 units per unit lost and
took 70-82% of its damage from enemies it could not answer; units asked alone dithered and chose "stay" under fire;
far mines' lines were cut by planes; Eco-spheres were built while the army had open places.

- **Group charge** (slice 3, agreed with the user 2026-11-15): once a turn the controller picks, among the 4 armed
  enemies nearest the base (within its edge + 15), one the Defend group is estimated to destroy for more than it
  loses (EstimateFight with the nearest front line unit as lead), else as a last resort one that outranges the whole
  group, stands within its reach of the base and hit the team in the last 3 turns. The members (the Defend group's
  armed units and the interceptors; Mobile Anti Aircraft and support stay back) act by script: fire first, focused
  (what dies this turn, then what outranges the group, then the target); long range units move to their own firing
  range, out of the target's when they outrange it; the front line waits on the jump-off line outside the target's
  reach until every front line unit is within a move of firing, then goes in. The charge ends when the target is
  destroyed, out of sight 2 turns, half the chargers are lost or after 12 turns. Deviation from the plan: the group
  decision is scripted, not a question to Jev; revisit with the logs.
- No "stay" for a military unit with nothing to shoot at, under fire from an enemy that outranges it, while it has
  two or more moves.
- Far mines (the user's design, 2026-11-15): connectors with no base building but mines and defenses within 4 cells
  need an Anti Aircraft turret over them once planes are seen, up to 4 more turrets than the base's 10 (one per 7 such
  connectors); turret sites within a Missile Launcher's reach score as covered from ground units (slice 4).
- Connector cells another builder walks to are not offered (j18 world 0: 7 sites given up on the far mine's line).
- Eco-sphere pacing (slice 7): after the first, once an enemy was seen, a new Eco-sphere waits while the Defend group
  has open places and the base stores under 20 raw materials.
- Tools: `tools/jev_gate.py` (candidate against baseline, rules fixed before use: reject on a new elimination or
  points under 80%; keep when 2 of 4 leading indicators improve beyond their margins and none worsens), `tools/jev_loop.py`
  (mock check with expected log texts, paid batch, measures, gate, failure review, one report), new measures in
  `tools/jev_measures.py` (charges, "stay" answers in danger, turns a mine waits for connectors, Eco-spheres held).

Mock m-b17a (worlds 0/3/9, 120 turns, random answers): charges 7/10/12, all winnable, 6/8/8 ended with the target
destroyed, 1 called off for half the chargers lost; focused shots 11/33/15; no "stay" in danger; Eco-spheres held
7/14/7 times; no falsified game.

Loop b17 (`runs/b17-loop.md`), paid jb17-120 ($0.016): **REJECT** against j18-b16-120: world 3 wiped out by turn 120
(j18: 181 points), points 73/0/172 (j18 171/181/339). Units ratio 0.27 (0.32), worth ratio 0.36 (0.54), kills per
unit lost 0.48 (0.46), unanswered damage 63% (75%). Causes in the logs:
- world 3, turn 69: a charge on an enemy Scout followed it 15 cells north under two known enemy Missile Launchers
  (EstimateFight sees only visible enemies); 4 units lost on turns 69-73;
- two last resort charges on a Missile Launcher the estimate did not see falling: 5 units lost;
- Eco-sphere pacing held new Eco-spheres from turn 28 on world 3 (an enemy seen on turn 9): Eco-spheres at turn 100
  1/2/4 against j18's 3/5/6.
Fixed (b17b): no charge target faster than the front line or under a known enemy building's guns; no charger moves
into such reach; the charge ends when the target leaves the base area (edge + 15); last resort only when the
estimate says the target falls; pacing only while the enemy units seen near the base in the last 10 turns outnumber
the Defend group's.

Loop b17b (`runs/b17b-loop.md`, 2 games at a time, $0.022): **REJECT**: world 3 wiped out on turn 118 again. Against
j18 the other indicators improved: units ratio 0.51 (0.32), worth ratio 0.61 (0.54), kills per unit lost 0.50
(0.46), unanswered damage 63% (75%); world 9 worth 0.97 of classic's at turn 120, 287 points. World 3's cause: the
new "no target faster than the front line" rule excluded enemy Assault Guns (speed 12 against Tanks' 6), the raiders
that killed a Constructor, 3 Engineers and the Radar inside the base on turns 60-67; income stayed at 12 a turn.
Fixed (b17c): only targets more than twice as fast as the front line are left out (Scouts), and the group's own
speed counts when it has no front line units.

Loop b17c (`runs/b17c-loop.md`, $0.020): **REJECT on points** (mean 134 against j18's 230; the rule rejects under
80%), no elimination. The fighting indicators improved most so far: kills per unit lost after turn 90 0.97 (j18
0.46; world 9 1.43), units ratio 0.51 (0.32), unanswered damage 65% (75%), worth ratio 0.54 (0.54). Points
112/72/218 (171/181/339): Eco-spheres on at turn 120 2/1/6 (3/6/8); pacing held none. Constructors gave up sites
again and again (world 0: 7 mine sites, world 9: 3 Heavy Vehicle Plant sites), and their time went to mines and
factories, at faster rows, instead of Eco-spheres. After it: the give-up log line says why (site taken, by what, or
walk too long). The user relaxed the gate's points floor to 50% ("we must teach Jev to defend, that's more important"):
re-gated, **KEEP** (better: units ratio, kills per unit lost, unanswered damage). Committed as bundle 17; jb17c-120 is
the new baseline.

200-turn confirmation jb17-long200 (exe bundle17, 2 games at a time, $0.042): **fails the pass rule**, wiped out on
turns 195/134/150 (j16-b15: 157/175/165). World 0 held longest yet (at turn 140 units 20/28 against classic, worth
0.81; 321 points lost with the base); worlds 3 and 9 fell earlier than j16. Kills per unit lost after turn 90
0.55/0.56/1.17. Sites given up, with the new reasons: mostly "the walk took more than 3-6 turns" (Connectors 11,
Mining Stations 7, Heavy Vehicle Plants 4, AA 4, Eco-spheres 2), a few taken by own Engineers.

## 2026-11-15: bundle16 (Surveyor laps, mine saving holds the factories, Missile Launchers and Crawlers by script)

Why (j16-b15-long200, DEFENSE-LOOP-PLAN.md slices 1, 2, part of 5, 6): rich deposits (raw 13 to 16) 2 to 19 cells from
Jev's buildings were never surveyed: the Surveyor never left the 14-cell square while unsafe cells stayed in it, one
Surveyor and none after 3 lost (worlds 0 and 3 without one from turns 114 and 152). World 0 mined 8 raw a turn until
turn 130 while the factories spent what the saving Constructor needed. The Missile Launcher (world 3: 20 shots, 15
kills) was chosen 6 times in three games, the Missile Crawler offered 100 to 160 times a game and never chosen.

- Surveyor script v2: square laps 1, 5, 9 ... 33 cells around the middle of the base (on even x and y, the lines on
  odd rows and columns, so every raw cell is surveyed), the first six laps first; each Surveyor claims one side, walks
  it without turning back, as far along the line as its movement goes; the side toward the enemy last; waypoints in
  danger or where a Surveyor was lost in the last 30 turns kept for later, a waypoint tried 4 times given up. A fuel
  cell of 4 to 9 (not next to an own mine) sends it 2 cells to the side to see the fuel peak.
- Surveyors: at least 2, up to 4 while the base stores 30 raw or more, none once the laps are done; production pauses
  only after 3 losses in 30 turns (was: none after 3 lost).
- While a Constructor saves up for a mine, factories start nothing but a missing Surveyor and Engineers take no raw
  materials for their own builds; once it carries half the mine, Eco-spheres and Habitats wait too.
- Missile Launchers by script for Engineers once an enemy was seen: 2, one more per 6 raw mined beyond 12, up to 8,
  after air defense and mine connectors; sites where a Radar sees score higher; the Engineer loads first when a site
  is there.
- Missile Crawlers fill the Defend group's long range places without a question once enemy long range units were
  seen, before the front line Tank.
- No turret site within reach of enemy long range units seen or firing in the last 2 turns.
- Logs every 20 turns: "survey: center, innermost open lap, land surveyed within 14 and 24, rich raw cells known".
- `tools/jev_measures.py`: the defense plan's measures per game (units and worth against classic at 100/120/140,
  hits and kills per unit lost after turn 90, damage from enemies the target could not answer, planes destroyed, AA
  lost, builders lost in the base, points lost, rich sites surveyed).

Baseline c2-classic-long200 (classic against classic, 200 turns, free): the red seat survives on all three maps.

Mock (random answers; they show the rules fire, not how Jev plays), 100 turns, against m-b15c at turn 100:
- m-b16a: world 9 both rich sites surveyed by turn 41, 7 mines and 54 raw a turn (6 and 40); world 0 one mine: a
  Surveyor sent back and forth for 20 turns and the savings spent on an Eco-sphere (both fixed).
- m-b16b (worlds 0/3/9/6): mines 2/4/8/5, raw 13/29/57/33 a turn; Missile Launchers and Crawlers built and firing.
- m-b16c (after moving along the line and skipping the own mine's fuel): world 0 raw 16 site surveyed by turn 61,
  6 mines and 38 raw a turn (4 and 21); world 9 7 mines, 54 raw.

j17-b16-120 (exe bundle16, worlds 0/3/9, 120 turns, about $0.018): rank 1 on points in all three at turn 120
(62/129/341; j16: 74/189/356). Raw a turn at turn 100: 21/27/46 (j16: 8/27/34), mines at 120: 5/3/5 (2/3/4). Units
against classic at 120: 8/34, 16/27, 19/48 (j16: 21/31, 14/27, 21/28). Found, fixed in the working tree, not tested:
- Missile Launchers: 13-16 loads a game, 0/1/5 built: partial loads (base stock 7-14) went to Gun Turrets on Jev's
  answers. Now Gun Turret and Artillery options are dropped for Engineers while a Launcher is wanted and sited.
- Surveyors lost 5/7/6: one enemy Missile Launcher killed 3 on world 3; Scouts and Tanks seen a turn before. Now they
  keep out of known firing buildings' reach and of armed units seen in the last 2 turns (with a move's margin).
- World 0: one enemy Missile Launcher (range 12) killed 10 units on the same Defend posts, turns 96-118: kept posts
  were not checked against known firing buildings. Now they are.
Added after j17 (mock m-b16d to m-b16g, then the rerun j18):
- Factories follow income: one Heavy Vehicle Plant per 12 raw mined a turn, up to 4, with stock 20 or more
  (j17: one plant until turn 120 at 27-46 a turn, 70-125 stored); the Defend group's extra places while raw
  materials pile up go up to income / 4 (was 4).
- The first two Surveyors come before more Engineers once there are two Engineers.
- A Surveyor whose waypoint is beyond this turn's movement hops one turn toward it to the nearest safe cell (m-b16d
  world 3: sent 20 cells off, it crossed a known enemy Missile Launcher's reach). Surveyors lost per game in mock:
  5-8 before, 1-7 after.
- Missile Launcher sites: toward the threat axes (the 1-2 directions ground hits on the base came from in the last
  40 turns, else the enemy direction), in the outer 3 cells of the base, at least 4 cells from other Missile
  Launchers standing or planned (m-b16d: five in a clump facing west with the hits from the north and east, four in
  a 2 by 2 block at a base center). m-b16f: spread 4+ apart, mostly toward the hit directions.
- Scripted Missile Crawlers only once enemy units of range 8 or more were seen (Rocket Launchers, Missile Crawlers,
  Cruisers; not Assault Guns) and the base mines 16 raw a turn (m-b16f world 3: an Assault Gun seen on turn 45 put
  the only plant on a 12-turn Crawler on 8 raw a turn; the plant was destroyed on turn 54).
- Known weakness, not fixed: losing the only Heavy Vehicle Plant and the Constructors is final (mock world 3, three
  runs, the mock's random answers; ai-controller-plan.md Later).

j18-b16-120 (exe bundle16 with the changes above, $0.022): first on points in all three at turn 120, 171/181/339
(j17 62/129/341, j16 74/189/356). Raw a turn at turn 100 29/26/32 (j17 21/27/46). Units against classic at 120:
10/38, 8/34, 17/36 (j17 8/34, 16/27, 19/48). Missile Launchers standing at 120: 1/4/5 (j17 0/0/1), placed toward
the threat axis of when they were ordered (world 3: north-west on turn 85, the attacks moved east by turn 97).
Mines only 3 a game: world 0's raw 16 site 20 cells out was surveyed by turn 81, ordered on turn 74, 14 connectors,
the line cut by planes on turns 94 and 97, running from about turn 105. Surveyors lost 6/5/5, mostly to enemy
Scouts, Tanks and Assault Guns arriving on the enemy's turn. The income factory rule fired only on world 9.

Design review after j18 (2026-11-15), not tested in a paid batch yet:
- A Constructor without a question while the team has fewer than two, first among the Heavy Vehicle Plant's
  scripts (j16 world 3: Jev took a Tank both times it had none; 9 of 9 times it chose one with one left).
- The income factory rule no longer needs 20 raw in stock (j18 worlds 0 and 3: it never fired).
- The enemy approach and the mine sites measure from the base center, as defense sites, posts and the survey laps
  do (GetBasePosition is one building and jumps when it dies).
- Scripted mines, fuel fixes, factories, Missile Launchers and Anti Aircraft turrets go up at the fastest row the
  builder's cargo pays for (the user, 2026-11-15: x4 for the very important ones). A builder pays the whole build from
  its cargo, Engineer 40, Constructor 60: a mine at 5 turns for 56 instead of 12 for 24, a Missile Launcher at 8 for
  40 instead of 12 for 24; a full x4 Launcher (3 turns, 72) does not fit an Engineer. Mock m-b16i: 15 of 17 scripted
  key builds at a faster row (j18: 0 of 54 for mines, fuel fixes and factories).

Committed as bundle 16 (2026-11-15).

## 2026-11-15: bundle15 (Engineers, early and deeper AA, Mobile AA among the Eco-spheres, safer Radars)

Why (j15-b14-long200): on world 0 Jev had 3 Engineers when the first plane was seen: one walked into an unseen enemy
Gun Turret, one was sent to a Radar 9 turns away, one stood by a far turret; the first AA turret came 11 turns after
the sighting. 31 of 32 builder losses were inside the base after turn 88, mostly to Ground Attack Planes. AA fired 31
shots against 464 plane hits; 48 of 58 hits on Jev's AA came from ground units; Mobile AA was posted at the Defend
group's front and moved out by Jev's answers (13 lost). In 3 of 6 long games (j14, j15) the first plane seen struck
that turn or the next.

- Engineers: 4 kept, 6 while air defense or 4+ connectors wait, losses replaced up to 12 (was 2/3, up to 6). The
  Light Vehicle Plant produces them before Mobile Anti Aircraft, at x2/x4 once air defense is due when the stock pays.
- Light Vehicle Plant due once the first Eco-sphere is started, never while power or fuel limits the next Eco-sphere
  (bundle 14 bypassed that check).
- Radars offered to an Engineer only while 2 other Engineers are free; Radar sites avoid danger, attacker reach and
  cells within 4 of a builder lost in the last 30 turns (mock m-b15b-w9: 7 Engineers lost on Radar sites).
- Air defense: 2 covers per Eco-sphere, 1 per other protected building, up to 10 turrets; sites scored deeper in the
  base (buildings within 3 cells, Gun Turret cover); turrets being built count for spacing (mock m-b15: turrets side
  by side). An Engineer carrying less than a turret loads first.
- Early air defense (the user, 2026-11-15, "ok go" to the proposal): from turn 70 (`JevAi_EarlyAntiAirTurn`, 0 turns
  it off), 2 Anti Aircraft turrets over the Eco-spheres before any plane is seen.
- Mobile Anti Aircraft hold a post at the middle of the Eco-spheres, no questions.
- The "saves raw materials for a mine" rule no longer drops Eco-sphere and Habitat options.
- A log line every 20 turns: air cover distance (4: AA range 8, plane range 4), turrets, free Engineers.

Mock m-b15c (3 x 200 turns, mock answers) against m-b14b: early turrets standing on turns 73 to 76 in all 3 games,
before the first strike (96 to 118); Mobile AA posts 1 to 5 cells from the Eco-spheres, no Mobile AA questions;
Eco-spheres at turn 80 1/3/1 (1/1/1); plane hits on Jev 100/46/190 (113/75/117); Engineer losses 11/10/15 (8/7/7).
Mock answers are random: these show the rules fire, not how Jev plays.

j16-b15-long200 (exe bundle15, $0.060): wiped out on turns 157, 175 and 165 (j15: 161, 133, 149).
- Points at turns 100/120/140: world 0 54/74/94 (j15 71/175/112), world 3 106/189/293 (64/129/-), world 9 176/356/400
  (225/289/74). Classic worth at 140 still 2 to 4 times Jev's.
- Early AA stood on turns 81/77/76, the first strike came on 110/110/83, the first plane was seen on 86/85/84. Planes
  hit Jev 38/104/209 times (176/129/159); Jev's AA fired 84 shots (31) and shot down 27 planes (14). Ground units
  still landed 55 hits on Jev's AA (48). Mobile AA lost 9 (13), posted 1 to 6 cells from the Eco-spheres.
- Builders lost 9/21/16 (10/12/10), Engineers 7/15/12: still inside the base after turn 100, to Ground Attack Planes
  (19) and Missile Crawlers, Launchers and Cruisers (19), mostly while building AA and Gun Turrets.
- World 0 stalled: one mine on 8 raw a turn until turn 120, one Eco-sphere from turn 50. The "save up for a mine" rule
  held both Constructors (215 times) while the Heavy Vehicle Plant (Tanks, Assault Guns on Jev's answers), the Light
  Vehicle Plant (from turn 39: Engineers, Scouts) and Engineers (2 Radars, 2 Gun Turrets, 3 AA) spent the income;
  the base stock stayed at 2 and the mine waited for 24 raw materials until turn 106. Next: while a Constructor saves
  for a mine, factories and unscripted Engineer builds leave the base stock to it.

Committed together with bundle 14 (2026-11-15).

## 2026-11-14: bundle14 (Surveyor replaced and directed, income mines, far rich mines, spread AA and Radars)

Why (j14-long200, bundle13b, 3 games of 200 turns): Jev wiped out on turns 159, 114 and 147. One mine on 8 raw for
85 to 100 turns: the Surveyor was lost on turns 34 to 49 and never replaced, the engine's own survey wandered off, Jev
took Eco-spheres over mines 8 times, and the richest deposits stood 15 to 20 cells out (world 0). Ground Attack
Planes killed the most (41, 25, 31); the 3 Anti Aircraft turrets on world 0 stood in one block, 5 shots in 50 turns.

- Surveyor: a new one without a question when none is left (before other scripted products), the Light Vehicle Plant
  due for it or once aircraft are seen; it surveys the nearest unsurveyed land within 14, then 24 cells of the base,
  out of danger, and only then surveys by itself.
- Mines: sites up to 24 cells out when rich (raw 10 or more), joined by up to 18 connectors (10 for raw 6 or more);
  the option says "it raises your raw materials income from 8 to 13 per turn"; once the first Eco-sphere is started
  and the base mines less than max(20, 12 per factory + 8), the richest mine is built without a question, and a
  Constructor carrying too little saves up for it. Other buildings avoid surveyed deposits.
- Air defense: Anti Aircraft sites score only buildings no other turret covers (within its range less the plane's),
  at least 6 cells apart, built and ordered ones counted; as many as it takes, up to 8; a third Engineer is produced
  when air defense or 4 or more connectors wait.
- Radars: on a ring at least 6 cells around the base center, each where it sees most ground no other one sees, at
  least half a scan apart, up to 4, without a question once the first Eco-sphere is started.
- Diagnostic: every 20 turns "mine ground" logs the richest deposits by the real map and whether they are surveyed.

j15-b14-long200 (exe bundle14, $0.047): wiped out again, on turns 161, 133 and 149 (j14: 159, 114, 147). At turn 100
the base mined 21, 38 and 34 raw per turn (j14: 13, 8, 16), worth 706/893/989 (j14: 748/486/753), points 71/64/225
(j14: 140/115/160). No Anti Aircraft turret stood at turn 100 in any game. First plane seen, first turret ordered, first strike: world
0 turns 88/99/96 (the only Engineer died on turn 88, the Light Vehicle Plant made Mobile Anti Aircraft first and an
Engineer only on turn 95), world 3 100/102/106, world 9 91/92/91. Turrets were built at x4 when paid for. The first
planes were seen 17 to 26 cells from the nearest Radar: the Radars gave no earlier warning. Ground Attack Planes
killed 38, 46 and 53. Engineers lost 6/4/5 (j14: 2/2/1), Constructors 4/8/5 (j14: 2/3/6), Mobile Anti Aircraft
5/3/5, moved out of the base by Jev's answers. First points on turns 51/51/43 (j14: 44/45/44): the Light Vehicle
Plant came on turn 34 on world 0 without the power check and Eco-spheres were off on turns 58 to 61; on world 3 the
saving rule held back builds 18 times and 26 connectors were laid before turn 80, one Eco-sphere from turn 50 to 80
(j14: 4 by turn 80). Committed with bundle 15.

## 2026-11-14: bundle13 (air defense offered again, air cover, firing buildings remembered, second connectors)

j13-bundle13 (exe bundle13): rank 1 in 8 of 8, points 1252 (j12: 1261), worth 6067 (j12: 5743), Jev lost 77 and
destroyed 68 (j12: 110 and 63), $0.055 (j12: $0.075), 838 questions (j12: 1237). Per game: w0 171/170 (j12 169/120),
w3 142/137 (157/159), w6 151/134 (171/170), w9 149/198 (153/162). World 9: first points on turn 44 (j12: 58);
2 Anti Aircraft turrets a game (j12: none), one shot down a Ground Attack Plane; units took cover 13 and 5 times;
Assault Guns lost 3 and 2 (j12: 7 and 5); planes killed 6 and 4 units and buildings; no raid into the Missile
Launchers. Second connectors: 1 to 7 a game. Connector sites given up: 32 in 8 games, 14 of them in world 6 game 2.
Worlds 3 and 6 scored less. On world 6 game 2 the first Eco-sphere came on turn 37 (j12: 31) and the Eco-spheres
were off for 36 turns (j12: 13). On world 3 game 2 the second Eco-sphere came on turn 55 (j12: 39). There, two
Constructors were each sent to build a Light Vehicle Plant on turn 46, and the team got two. Fixed after the batch (exe
not batch tested): building types ordered this turn count as being built, so no second builder takes the same one.

Why (j12-bundle12 world 9): Ground Attack Planes killed 8 Assault Guns at their posts. Asked, the guns chose to stay
at danger 18 although moves at danger 0 were offered; nothing said the danger came from aircraft they cannot shoot
at. No Engineer was offered an Anti Aircraft turret in either game. 4 more Assault Guns died in one turn on a raid
toward a target in range of a Missile Launcher that had killed a Scout on turn 60 unseen; attacks were kept 5 turns
only. The planes also destroyed four lane connectors and split the base.

- Anti Aircraft turrets: `FindDefenseSites` picks its 2 best sites after dropping those next to a factory exit, not
  before. With 3 and 4 factories both best sites had been next to an exit, and `AddBuildOptions` dropped them. The
  air defense rule now comes before the connector rule for Engineers.
- Air cover: a Defend group unit, or a Raid group unit before it sets out, that cannot shoot at the aircraft that hit
  units within 8 cells on the last 2 turns (or a visible one that can reach it) moves next to a Mobile Anti Aircraft or
  an Anti Aircraft turret, within its range less 4, and waits there. A Mobile Anti Aircraft on its way covers its post
  too. Hits by aircraft are recorded (`m_air_attacks`, 3 turns).
- Options: "stay" adds "enemy aircraft hit your units near here on the last 2 turns and you cannot shoot at them";
  a move under air cover adds "under your air defense".
- An enemy building that fires at the team is remembered for good with its range, seen or not, so raid targets and
  posts keep out of its reach.
- Air defense size: one Mobile Anti Aircraft per 8 places of the Defend group, counting the surplus places.
- Second connectors: a networked building joined to the base along one side only gets a connector on a free cell
  that also touches another building of the base, one at a time.
- A link with a connector cell a builder gave up is dropped and found again around that cell (given up cells are
  skipped for 10 turns).
- Factories switch to a faster speed only once the free builders' needs for their dearest building are counted
  out of the stock.

Mocks (m-b13, m-b13b): first in all 6, no assertion. World 9: units took cover 4 times, factories at x2 12 times
without switching back the next turn; 3 to 6 second connectors a game; 2 and 3 Anti Aircraft turrets on world 0.

## 2026-11-14: bundle12 (fuel fix, refills, faster factories and a second factory on a surplus, base lanes)

j12-bundle12 (exe bundle12): rank 1 in 8 of 8 (j11: 8), points 1261 (j11: 1120, j10: 1225), worth 5743 (j11: 5575),
Jev lost 110 and destroyed 63 (j11: 84 and 67), $0.075 (j11: $0.059), 1237 questions (j11: 873). Per game:
w0 169/120 (j11 153/156), w3 157/159 (j11 102/69), w6 171/170 (j11 129/149), w9 153/162 (j11 186/176). World 3: the
fuel fix came without a question 2 to 3 times a game, first points on turns 49 and 51. World 9: factories at x2 7
and 4 times, the second Heavy Vehicle Plant scripted 3 times, 4 and 3 factories built; raw at most 105 (j11 mock: 700).
Lanes: 3 to 11 buildings a game across a lane, joined by 6 to 12 scripted connectors; 22 connector sites given up in
8 games (a unit on the cell or the walk too long); the building got its connector on a later turn. No assertion,
no turn by timer.
Costs and open points:
- World 9 lost 21 and 26 (j11: 14 and 9). Ground Attack Planes killed most Assault Guns: 18 and 40 plane hits, 1 anti
  air unit. On turns 89 to 97 of game 2 they also destroyed four lane connectors. That split the base, and a Heavy
  Vehicle Plant and three Eco-spheres were off at turn 100. Engineers rebuilt the connectors within a turn or two,
  but the planes kept cutting. A block joined by a single connector is a single point of failure.
- Military questions on world 0 rose from 106 to 377: Scouts and Assault Guns asked 100 times each in game 2.
- World 9 points fell to 153 and 162 (j11: 186 and 176), first points on turn 58 (j11: 46). On turn 31 the fuel
  mine was scripted to get ready for the Eco-sphere after next, and it took the Constructor that built the first
  Eco-sphere on turn 32 in j11. Fixed after the batch (exe bundle12b, mock m-b12c-w9: the first Eco-sphere on turn 31,
  the fuel mine on 41): the fuel fix is scripted for later only once an Eco-sphere stands or is being built.
- Faster factories switch back after about a turn: a Constructor often takes 56 to 60 raw materials right after the
  switch. The halts after it were the Eco-sphere power rule, not raw materials. In world 0 game 2, Scouts and Assault
  Guns were asked about 100 times each, at most 8 questions a turn from turn 44 on: sustained contact, no loop.

Why (j11-bundle11 world 3, both games): fuel held back the second Eco-sphere from turn 46 to 79. One mine mined 8
raw materials and 8 fuel; the factories took 6 of the 8 raw. From turn 36 to 53 an Engineer took the base's last 2
raw materials a turn, up to 38 of 40, and stood full until turn 74, while the Constructor scraped 2 a turn together
for a mine. On turn 52 a mine on 10 fuel was offered as the fix for the fuel limit; Jev took one on 4 raw materials
and no fuel, and the fuel mine came on turn 75 and 86. In all 8 games, faster production (x2, x4) was offered 10 to
20 times a game and never chosen; the raw surplus rule added Defend group places but never a factory (mock m-b11: 704
stored). The user, 2026-11-14: the build more signal queues in the factories, also at higher speed at least for a
while, and finds builders for more factories; one solid block of buildings makes it hard to move defenders between
threat axes.

- Refills: while the base stores less than 20 raw materials, a builder that carries enough for the dearest building
  it builds takes no more.
- Fuel: when fuel limits the next Eco-sphere, or the one after in about 10 turns, the mine with the most fuel that
  lifts it is built without a question; else, when fuel limits now, a Power Station.
- Faster factories: while raw materials pile up, a factory that produces switches to x2 once the stock pays the extra
  9 a turn for 5 turns beyond a reserve of 20; to x4 from 200 stored. One factory a turn; back to x1 one a turn below
  20 plus 12 per fast factory, or below 40 once raw stops piling up. The switch is what a human does in the build
  menu: a halted factory keeps its progress and resumes at the new speed. The game's own check keeps the next turn's
  balance from going negative.
- A second Heavy Vehicle Plant, without a question, when raw materials keep piling up (the 4 extra places filled for
  3 turns, or 100 stored) while every Heavy Vehicle Plant produces, unless fuel limits; its power is planned, so a
  Power Generator comes with it. One factory at a time.
- Base lanes: a lane one cell wide every 5 cells, measured from the oldest mine. That makes blocks of 4 by 4 cells, two
  by two buildings. Buildings keep off the lanes, except mines and defenses. A site across a lane is joined by 1 or 2
  connectors, which Engineers lay without a question ("a building waits for this connector"). Connectors are offered
  only for buildings that take or give power or workers, or mine or store raw materials. A lane site comes after sites
  that touch the base or join it across a lane, and before sites that stay apart from it.

Mocks (m-b12, m-b12b; worlds 9, 3, 0, 6): first in all, no assertion, no "no free cell". Points 43/106/86/74 and
43/93/112/111, against 45/105/51/43 in the bundle 11 mocks. On world 3 the fuel mine came on turn 48 without a
question. On worlds 9 and 6 the second Heavy Vehicle Plant came on turns 78 and 87; on world 9 the factories
switched to x2 25 times.

## 2026-11-14: bundle11 (raid response, unseen attackers, factory pockets, raw surplus builds more)

j11-bundle11 (exe bundle11): rank 1 in 8 of 8 (j10: 8), points 1120 (j10: 1225; world 3 69 and 102 against 146 and
119, fuel limited the second Eco-sphere from turn 46 to 79), worth 5575 (j10: 4943), 119 units at turn 99 (j10:
86), Jev lost 84 and destroyed 67 (j10: 74 and 49), $0.059 (j10: $0.048), 873 questions. World 9: lost 14 and 9
(j10: 21 and 20), destroyed 15 and 10 (j10: 5 and 5), worth 610 and 785 (j10: 470 and 309), Light Vehicle Plant on
turn 22 (j10: none in one game). No walled in factory, no 30 second turn, no assertion in 8 games.

Why (j10-bundle10, both world 9 games): enemy Scouts shot at Constructors, a Mining Station (19 hits) and an
Eco-sphere for 10 turns, and a Missile Crawler 9 cells out destroyed a Tank, an Assault Gun and an Eco-sphere, while
Jev's units stayed at their posts; only Scouts chased raiders and with one mine there was no Light Vehicle Plant. A
Habitat two cells off the Heavy Vehicle Plant closed its way out to the shore side, two Assault Guns sat on its last
exits from turn 77 and its Tank waited from 81 to 100; raw materials rose to 125. Classic ends 100 turns with 17 to 39
units to Jev's 4 to 14, worth twice Jev's: Jev ranks first on Eco-sphere points only.

- Hits reach the controller (`AiController::UnitAttacked`, called from `UnitInfo::AttackUnit`): Jev records where
  enemy ground units fired from, seen or not (aircraft excluded), for 5 turns.
- Raids: the Defend group's nearest units answer an enemy seen or firing near the base, the builders or the group's
  posts, Scouts or not: one more than the armed enemies known there, up to 3, none when the group has fewer units
  than those enemies; long range units and air defense hold. Interceptors also chase unseen attackers.
  The group answers raids inside the base (its edge plus 8 cells) and shelling by enemies that outrange the unit
  from up to 15 cells out; fast raiders further out are the Scout interceptors' (mock m-b11b-w9: Tanks chased enemy
  Scouts 10 cells beyond the base for 4 turns).
- Posts keep out of reach of enemies that hit the team on the last 2 turns and outrange the unit; with the way in
  under fire, a post back in the base.
- Scouts searching for the enemy base skip targets whose straight way crosses a death zone or the reach of an enemy
  that fired on the last 5 turns; three Scouts lost in one area within 15 turns make a death zone whatever killed
  them (mock m-b11-w0: a Missile Crawler off the search route killed a Scout on turns 57, 60 and 63; 15 Scouts lost,
  7 after the fix).
- Factory exits must lead out into open ground (8 cells), and a site up to 3 cells off a factory is checked too; only
  a site that takes an exit away is refused.
- Raw surplus (the user, 2026-11-14: raw materials piling up is the signal to build more, however many mines): 40 or
  more stored and more than 3 turns ago, raw not what the next Eco-sphere waits for, no factory walled in. Then the
  Light Vehicle Plant is due whatever the mines, the Defend group takes up to 4 more units (offered with "N places
  more while raw materials pile up", not scripted; released one a turn below 20 stored), the commander is asked, and
  "produce nothing" says how the stock grew.

## 2026-11-14: bundle10 (economy outlook, Power Stations, factory exits, Eco-spheres before factories)

j10-bundle10 (exe bundle10): rank 1 in 8 of 8 games (j8: 7, j9b: 7), points 1225 (j8: 388, j9b: 384), $0.048 (j8:
$0.087), 742 questions (j8: 1353), Jev lost 74 units and buildings (j8: 50, j9b: 128). A Power Station in every
game; the second Eco-sphere on turns 33 to 46 (j8: 47 to 91), 3 to 6 Eco-spheres powered at turn 99 (j8: 0 to 3).
Still: world 9 game 1 had its Heavy Vehicle Plant walled in from turn 69 (the new log: Radars and Gun Turrets on 9
of its 12 cells, placed while it was being built, two cells blocked ground, a Tank and an Assault Gun on the last two
that could not be moved aside); 30 second turns 0 to 5 per game. Fix after j10 (untested in a batch): a factory being
built has exits too, for defense sites and for the two-exit rule.

- Economy outlook (the user: a diagnostic of the limiting factor now and in 10 turns, to get ready, with proposals to
  Jev). One count of the economy (`CountEconomy`) for the build gates and the outlook; the chain for the next
  Eco-sphere: factory, workers, power, fuel, raw, Constructor; now with the planned buildings, in 10 turns with what is
  being built standing and the next Eco-sphere built. A log line per turn, `state.economy` in construction and
  production questions, and option facts "it lifts what limits the next Eco-sphere now: fuel" on Heavy Vehicle Plant,
  Habitat, Power Generator, Power Station, Mining Station (fuel from 4 a turn, raw), Surveyor and Constructor; while
  raw limits, production says it uses the raw the next Eco-sphere needs and "produce nothing" that it keeps it. A
  Habitat, a Power Generator and a Power Station are offered (not scripted) when they lift the 10 turn limit.
  Reviewed against the engine source by a separate review (2026-11-14): fixed a race in the factory halt, fuel of
  switched off mines counted twice, mines being built surveyed at the builder's cell, power and fuel confused when a
  Power Station idles, networks other than the base counted, builders walking to sites and Constructors in production
  not counted, idle factories counted as using power, stored raw beyond capacity. Known gap: with no surveyed fuel near
  the base and the Light Vehicle Plant not yet built, only the starting Surveyor finds fuel.
- Power Station (6 power for 6 fuel, twice a Power Generator's per fuel) offered when fuel or power limits; power
  counts only what the fuel runs, stations first, as the engine does; BalanceEconomy keeps the stations' fuel.
- The Light Vehicle Plant only after a second mine and when power or fuel do not limit the next Eco-sphere.
- Eco-spheres before factories: when an Eco-sphere has no power and no enemy is near, a Mining Station without fuel
  gives its power (with 50 raw materials stored), else a factory halts; the engine shuts Eco-spheres down first.
- Factory exits: two kept free, posts and refill spots off them, the cells around a walled in factory logged once a
  turn (j9b world 9: a Heavy Vehicle Plant held its unit for 37 turns, 10 slow turns).
- A factory the engine halted resumes its own production instead of a new order (j9 world 3: 7 orders in 13 turns).
- A building site a builder gave up is not offered again for 10 turns (mock m-b10-w9: the only Engineer walked to an
  unreachable Connector site from turn 69 to 100, so no Power Generator was built).
- Long range units: no charge they would win, only the last resort (j9b: 25 Assault Guns lost, j8: 14).
- Scouts offered until 24 are lost (the user), and they avoid areas where 3 were lost without a known cause.

## 2026-11-13: bundle9 (Light Vehicle Plant, Scouts in the task groups, fewer questions, split attack approach)

j9-bundle9 (exe bundle9, the Light Vehicle Plant scripted first): rank 1 in 4 of 8 games (j8: 7 of 8), points 86 (j8:
388), $0.077. The Light Vehicle Plant took the only Constructor's first turns: the Heavy Vehicle Plant came on turns 21
to 48 (j8: 17 to 22), the first Eco-sphere on 41 to 93 or never, 4 games without points. 60 Scouts lost (j8: 6), and
6 Constructors and 5 Engineers (j8: 1), late in games already lost. Fix (bundle9b): the Heavy Vehicle Plant first
without a question, the Light Vehicle Plant without a question once the Heavy one stands or is being built and the
first Eco-sphere is started or a second Constructor exists, and not offered before; the power plan in that order;
Scouts are no longer offered after 6 are lost (batch j9b-bundle9b).

j9b-bundle9b (exe bundle9b): rank 1 in 7 of 8 games (j8: 7 of 8), points 384 (j8: 388), $0.061 (j8: $0.087), 942
questions (j8: 1353). First points on turns 40 to 48 (j8: 48 to 91, one game never); the second Eco-sphere only on
turns 50 to 100 (j8: 47 to 53): the scripted Habitat, Eco-sphere and Light Vehicle Plant come before the second mine
(turns 47 to 77, j8: 30 to 65), raw per turn is lower, and the Light Vehicle Plant's power leaves none for a second
Eco-sphere. Jev lost 128 units and buildings (j8: 50), 49 of them Scouts; Jev chose Scouts for the interceptor and
raid spotter places 6 to 8 times a game. After j9b, for the next batch (the user: they may
still be useful): the limit is 24 Scouts lost, and Scouts avoid areas where 3 Scouts were lost within 6 cells without a
known cause (no visible enemy and no known defense in reach): searches for the enemy base, picket posts, the screen's
and spotters' posts, and interceptor chases skip such cells.

j8-bundle8 result: rank 1 in 7 of 8 games (j7: 6 of 8), points 388 (j7: 401), Jev lost 50 units and buildings (j7:
92), $0.087 for 8 games. The new raid, support and gold features barely ran: the Light Vehicle Plant was offered 174
times and never chosen, so there were no Scouts, Surveyors, Engineers, Mobile Anti Aircraft, Repair Units or Supply
Trucks beyond the starting units (two Engineers made every Connector, generator, turret and Storage Unit).

- Light Vehicle Plant without a question once offered, one per team, then the Heavy Vehicle Plant without a question
  while the team has none; the power plan counts the next factory missing (the user: Jev should definitely build a
  Light Vehicle Plant, Scouts give task groups vision, screen, scout and are light defense). The scripted Habitat and
  first Eco-sphere wait for the Heavy Vehicle Plant (mock m-b9-w3: they took the only Constructor first, it was lost,
  and the team never had a Heavy Vehicle Plant). Scout production stops being scripted after 3 Scouts are lost (m-b9-w3:
  the screen was lost and replaced 13 times), the Repair Unit after 2 are lost, and Surveyors are no longer offered
  after 3 are lost (m-b9b-w3: 10 produced, 10 lost; they survey by themselves and wander into the enemy).
- Scout roles, filled in order from Scouts beyond the Scout group: the Defend group's screen (5 cells ahead of the
  group's posts toward the enemy), interceptors once enemies are seen, the Raid group's spotter (3 cells ahead of the
  group's waypoint, with the group while it gathers). Production: Scouts for the Scout group (until the enemy base is
  found) and the screen without a question; the interceptors and the raid spotter are offered.
- Defenders, raiders and spotters on sentry move when their post is more than 5 cells from where the group now holds
  (the enemy's side became known); before, a sentry stayed at a post chosen toward the map center.
- Raid targets: only weapons that hit ground units count as cover (classic's 7 to 11 Anti Aircraft turrets made every
  target look covered, the Raid group never set out on worlds 3 and 9). Posts no longer avoid Anti Aircraft either.
- Eco-sphere chain: a Habitat without a question when workers are short and power can run another Eco-sphere; the
  first Eco-sphere without a question, both once a Heavy Vehicle Plant stands or is being built (j8 w0 r2: Habitat offered 16 times, never chosen, 0 points).
- Fewer questions, picks Jev made anyway in j8: Power Generator (62 of 69), Storage Unit (30 of 31), Tank for an open
  front line place (66 of 76); a Repair Unit once the Defend group has 3 combat units.
- A unit below half its hits in contact without a Repair Unit gets "pull back into your base, behind its defenses".
- Attacks out of range: a plain move to the firing cell, then the shot. The engine's approach path for a computer
  team's attack could leave the unit waiting for the 30 second unit timeout, and Jev chose the same attack up to 6
  times a turn (m-b4-w0, j7 world 0: 4 such turns a game).
- In the batch for the first time: the base as the network of the oldest standing mine, and the refill loop fix.

## 2026-11-13: j8-bundle8 (exe bundle8: economy repair, gold and upgrades, repair and resupply, raid group)

On top of the committed 184b5fd bundle (air defense, interceptors, fight estimate, counter-battery, cheaper questions):

- Economy stall (j7-groups4 w0 r2: raw 0 for 43 turns from turn 58): three new mines were joined by connectors to a
  detached group of Gun Turrets, not to the powered base, and never had power. The base is now the network with the
  most Power Generators (after j8 started: the network of the oldest standing mine, the user's rule, so that the base
  moves on when the original mine is destroyed), only its buildings count as joining the base, mines outside it get connectors to it, and
  connectors a mine waits for are built without a question. Mining capacity facts come from the powered base.
- Gold: a Gold Refinery (5 gold a turn into credits) is offered once a factory stands and the base's mines can give
  its gold with spare power; mines give a working refinery its gold right after the generators' fuel; credits buy
  upgrades without a question (attack, armor, hits, range of the types the team fights with, most units per credit).
- Repair and resupply: one Repair Unit and one Supply Truck as the Defend group's support once it has 3 combat units;
  both are scripted (service the neediest unit out of danger, refill at the base when empty, wait in the base). A
  unit below half its hits in contact gets a "pull back to your Repair Unit" option.
- Raid group (default 2, commander option 0, 2, 4): combat units beyond the Defend group's size, fastest first; sets
  out when full and an enemy unarmed building outside known defense ranges is known (Eco-sphere, then mine, then
  other); moves as a group one waypoint a turn (the slowest raider's speed); Jev decides on contact (attack, charge by
  the fight estimate); comes home after losing half. Commander instructions describe it.
- Fix: a refill that brings nothing ends the unit's turn (mock m-b4-w0: a Constructor refilled 30 times at 36).
- Mock checks m-b4 (worlds 0, 3, 6, 9): all to turn 100, no assertions; 12801 logged options render.
- Found during j8 (fixed after bundle8, not in the batch): a Constructor walking on to its site right after another
  unit's refill took the refill's ending for its own and looped (289784 log lines in one turn) until the turn timed
  out, so the team's remaining units did not act. Also in j7-groups4: 5 of 8 games (up to 2.3 million lines). The
  last action is now reset between units and set by the walk to a site.

## 2026-11-13: bundle committed as 184b5fd (air defense, interceptors, defend on first contact)

From the j7-groups4 logs: classic's first aircraft came on turns 85-95 (an AWAC, then one Ground Attack Plane, which hit
Jev 12 times in w0 r2 and w9 r1); Jev saw them at turns 85-98, was offered an Anti Aircraft among other builds and
built 1 in 8 games, and had a Mobile Anti Aircraft in one game. 95 of green's 226 hits on Jev landed on unarmed units.

- Air defense without a question once enemy aircraft or an enemy Air Units Plant are seen (also aircraft spotted
  during the enemy's turn): builders build up to 2 Anti Aircraft spread among the base's buildings, factories that
  can produce a Mobile Anti Aircraft do (1 per Defend group, 2 from size 8). Prompt: the air place says "has N of M".
- The Defend group keeps at least 4 from the first enemy units seen, not from the enemy base found.
- Interceptors: once enemy units are seen, 2 Scouts beyond the Scout group join the Defend group, wait in the base
  and chase enemy units seen near the base or within 6 cells of a builder; Jev decides on contact (attack, charge,
  hold). Prompt: a new production place "interceptor place in the Defend group".
- Charge rebuilt (the user: a desperation move without vision; with vision good whenever the task group can win, a
  Tank against an uncovered Scout above all): a charge closes in on an enemy out of reach, by next turn, into ground at
  least 80% in sight within max(4, the target's range). A fight estimate (`EstimateFight`) simulates up to 3 turns:
  the unit and the team's armed units and defenses that reach the target this turn or next, against the target and
  the known enemies that can fire on the charge's end cell (cover); each fires its rounds, attack minus armor per shot,
  ours at the target first, theirs at the charging unit; the cover fires first while the unit closes in; unseen ground
  scales the enemy's damage up. Offered when the target is destroyed, the unit survives and the materials destroyed
  exceed those lost, or as a last resort (an outranging enemy near the base that nothing else of the team can
  answer), with the estimate in the text. j7-groups4 offered 179 charges in 8 games.
- Counter-battery: a long range unit with an enemy that outranges the front line in range fires at it without a
  question, the one nearest destruction first; attack options against such enemies say so.
- Cheaper construction questions: a builder that can only refill or stay refills without a question (Jev chose the
  refill 357 of 358 times in j7-groups4, 32% of construction questions); a builder that chose to stay is not asked
  again until its kinds of choices or its load change, as idle factories are.
- Fix: counting units in production asserted on a builder that just finished a building (empty build list).
- Mock checks: m-aa1 (world 0) aircraft seen turn 90, Mobile Anti Aircraft ordered turn 92, Anti Aircraft started
  turn 93, the Engineer was killed on the way; m-aa2 (world 9) AWAC seen turn 92, Anti Aircraft started turn 93. Both
  ran to turn 100 without assertions. Harness: `jev_match.py --visible` shows the window; `v1-visible10` (10 turns, Jev
  vs classic, world 0) finished in 2.7 minutes, 16 questions, no errors.

## 2026-11-13: all-up bundle j3-allup (fast hidden games, one batch for fixes and improvements)

Baseline `j1-base` (dev set, 12 maps, 100 turns, jev-1.14.0, exe 68b14d7-hidden): Jev rank 1 on 8 of 12, worth below
green on 11; eliminated on worlds 10 and 14, collapsed on 3, 9, 20. Seat baseline `c1-seat` (classic as red, 2 repeats):
rank 1 on 4.5 of 12, classic almost never scores points.

Bundle `j3-allup` (exe `runs/exes/allup1.exe`), tested together per the all-up procedure:
- Controller: moves offered only when reachable this turn along the pathfinder's own costs (40-65% of chosen moves
  failed before, 1-3% in test games); survey and refill destinations need a path; picket sentry in the executing
  state (an init-state sentry made every end of turn wait for good, world 18 from turn 91); attacks offered only when
  a firing cell is reachable this turn with a shot left, and ordered as an approach when out of range (the
  attack-approach patch, rejected on one batch on 2026-11-02, back as part of the bundle); a guard option for ground
  combat units: a post toward the enemy side of the base, held on sentry. Logs: the classic purchase, and every team's
  assets by type at game over.
- Prompts: `choose()` decides construction and production questions in two steps: all build (or produce) options
  together against each other option, then the most likely of them. On the 12 baseline logs it changes 897 of 3947
  construction decisions from stay to build and 190 of 468 production decisions from nothing to produce; Jev put
  most of its probability on building, split over up to 24 near-identical options. Military questions unchanged.
- Replay, guard option: a wandering Tank (j1-base-w18 question 263) picks guard 2 of 3 times, a tie the third.
- Dropped before the batch: a base threat fact with a defense-first rule. Production under threat already picked
  combat units (Tank 37 of 46), and no question offers Eco-spheres and turrets together, so no evidence of need.
- Result: lost to the harness. The Jev account ran out of credits at world 6 turn 77 (HTTP 402 on every later
  question); worlds 1, 9, 10, 12, 14, 16, 18, 20, 22 had no answers at all. Valid: world 0 (rank 1, 110 points against
  38 in the baseline, 3 lost against 7), world 3 (eliminated on turn 85; the baseline game ended at worth 12), world 6
  to turn 76 (72 points against 0). Bridge, match and batch now stop on a billing error.
- Found in world 0: 23 Gun Turrets walled in the factory exit; the controller's exit clearing chose unreachable cells
  (112 of 117 failed moves) and the base built 18 units against 48. Exit clearing now uses the reach map; defenses
  are not offered next to a factory exit or where three defenses reach already. Next exe: `runs/exes/allup2.exe`.

## 2026-11-13: j7-groups4, first bundle ahead of classic as red (exe groups4)

Quick set, 2 games per map, all valid, 2.30M input tokens, $0.096 ($0.012 per game; j1-base $0.103 per game).
- First rank in 6 of 8 (classic as red 5 of 8 in c1-seat; j6-groups3 2, j5-groups 4). No elimination. Points in 6
  games: w0 80 and 108, w3 52 and 0, w6 81 and 62, w9 18 and 0. Eco-spheres 0-2 per game. Promotion criteria met.
- Hit log: the engine's attacks_landed counts hits on alien units; classic's Scouts shoot alien derelicts (w6:
  110-129 hits per game). Between the teams: green on red 0-49 per game, red on green 1-44 (w3 game 1: 49 against 44).
  Of green's hits on Jev: outranged 96, unarmed targets 95 (Constructors, Surveyors, mines), could fire back 35. Ground
  Attack Planes hit Jev 12 times in w0 game 2 and in w9 game 1; Jev had a Mobile Anti Aircraft in one game only.
- Tokens: construction 1.52M (66%), military 0.44M, production 0.30M, command 0.03M.

## 2026-11-13: j6-groups3 (exe groups3: event commander, auto survey, long range half, edge posts, charge, gated Eco-spheres)

Quick set (worlds 0, 3, 6, 9), 2 games each, 5.41M input tokens, $0.227 ($0.028 per game: cost target met). All valid.
- First rank in 2 of 8 (j5-groups 4, classic as red 5). World 3 not eliminated for the first time (rank 1 with 26
  points, rank 2); world 9 game 2 eliminated on turn 100 after the commander shrank the Defend group to 2 on turn 50
  while green grew from 12 to 38 units (no charges in that game). Losses fell on most maps (w0 5/2, w6 3/1).
- Points collapsed: Eco-spheres built 0-1 per game against 1-6 in j5-groups (w6: 150 and 30 points -> 0 and 0).
  Cause: the new rule "Eco-sphere only when it can run" removed the option from turn 29 to 85 on world 6 (no spare
  power), and Jev never built the power that would bring it back. In j5-groups Eco-spheres were built on turns 28-36
  and scored once power followed. Reverted for the next batch.
- Charge chosen 14 times (Tanks against Assault Guns and Rocket Launchers at range 7). Commander questions: 2-5 per
  game (was ~12). Construction tokens 1.36M (was 3.66M) with Surveyors on auto survey.

## 2026-11-13: j5-groups, task groups with Jev as commander (exe groups1)

Worlds 0, 3, 6, 9, 2 games each (cut from 24 by the user), jev-1.14.0, 7.9M input tokens ($0.33, $0.041 per game;
j4-allup2 $0.060, j1-base $0.103). All 8 valid: no abandoned waits, assertions or API errors; failed moves 0-8%.
- Ranks: Jev first in 4 of 8 games (w0 2/1, w3 eliminated twice on turns 95/96, w6 1/1, w9 1/2); classic as red
  first in 5 of 8 on the same maps. Points: w6 150 and 30, w9 118 (first points on w9 in any batch), w0 0 and 8
  (j1-base 38). Worth minus green per map, mean of the 2 games: w0 -521, w3 -994, w6 -350, w9 -890.
- Not promoted: fewer first ranks than classic as red; Eco-sphere turns without power 1-44 per game (w0 1 and 21
  against 40 in j4-allup2, w3 41 and 20 against 0); cost $0.041 per game against the $0.029 target.
- Commander: flips the Defend group between 2 and 4 at almost every trigger and rarely keeps the plan; it is asked
  without its previous choices. w3 lost 39 and 46 units with a Defend group of 2-4.
- Tokens: construction 3.66M (46%), military 3.05M, production 1.08M, command 0.09M. Surveyors alone 2.27M (1233
  questions, 1845 tokens each): surveying is the largest cost now.

## 2026-11-13: j4-allup2, the bundle rerun (exe allup2: plus exit clearing and turret limits)

Dev set, one game at a time, jev-1.14.0, 17.1M input tokens ($0.72; baseline 29.5M, $1.24). Per map against
`j1-base`: rank 1 on 7 of 12 in both; mean worth minus green -601 -> -510; points 268 -> 308 (w12 30 -> 106,
w16 54 -> 108, w22 14 -> 37; w0 38 -> 0, w1 69 -> 16); w10 eliminated -> rank 1; w3 eliminated on turn 10 (baseline
ended rank 2 at worth 12); w18 hit the 5M token cap per game on turn 95 (4145 questions) in both batches.
Not promoted by the rule in the plan: a new elimination (w3) and no clear gain.

- w3: the real loss rule (default script SC_L0002 in PATCHES.RES) keeps a team while it has any unit or building
  with ammunition, or a supplied factory, or a Constructor and an Engineer with materials. Jev's instructions say "no
  Constructor and no factory". An Assault Gun killed the Missile Crawler and both Engineers before the first factory
  stood: eliminated with its Constructor alive.
- w0: Eco-spheres off for 33 turns from turn 58, no fuel and no spare power, Mining Station and a generator off,
  29 Tanks produced. Grouped production turned 190 baseline "produce nothing" decisions into production; nothing
  was how Jev left power and materials to the Eco-spheres. Grouping stays a candidate for construction only.

## 2026-11-03: speed-specific forecasts, mine recovery, construction guards

- Recovered completed `b18-scout-wall` (100 turns, worlds/seeds 0:42, 3:7, 6:13,
  jev-1.14.0): ranks 1/2/2, points 82/0/0, worth 559/232/424. The role/scouting
  candidate has not established a strength gain. Missile Launcher: 2,067 offered
  option entries, zero picks; picket: four offered, zero picks.
- `b19-economy` adds forecasts for the actual factory speed, recovery of an empty
  stopped fuel-mine/generator network, and rejection of occupied construction
  footprints. Faster factory rows now state their actual turns/cost/use directly.
  Turn-41 world-6 replay: normal Tank 3/3 with the new facts (0.38–0.53), versus
  normal twice and x4 once with the original facts. Derived forecast requests
  are labelled as derived, not live game observations.
- Frozen b18/current suite: 14/21 → 15/21 acceptable, three forbidden in both
  (the known Scanner case); held-out 3/3 in both. No military instructions changed.
- `b19`, 60-turn economy check: ranks 2/2/1, points 0/0/2, worth 536/364/624,
  mines 4/3/2, zero abandoned mine sites and zero API errors. World 6's second
  mine stood on turn 39 and both mines stayed on past the former turn-42 blackout.
  The shorter horizon changes Jev's turns-left facts; this is not a controlled
  strength comparison with the 100-turn batches or the defense promotion gate.
- That batch exposed construction starting with insufficient cargo (world 3:
  6 carried, 24 cost, finished at -18), implicit doubling of normal-speed builds,
  and construction facts reading an isolated turret's empty complex. Follow-up
  source filters unaffordable builds, validates cargo again before execution,
  executes the advertised normal speed, and selects the economic network by
  live mine count then raw storage. Factories still describe their own network.
  These follow-ups pass 34 economy engine checks but have no paid game batch yet.
- Forecasts: 24 engine checks; mine links/sites: 19; exits: 23; Python tooling: 9.
  Frozen executables: b19-economy.exe SHA-256 7826e0d751ebce43…, b20-budget-base.exe c27bc99370b8df81….
  Six completed games and provenance: `tools/jev_experiments/2026-11-03-results.json`.

## 2026-11-02 late: expansion, surveying, power for mines, raw materials

Development maps 0:42, 3:7, 6:13, 100 turns, jev-1.14.0.

| Batch | Build | Ranks | Points | Worth (classic) | Mines (2nd) | Raw per turn | Raw lost |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `b11-macro` | `e9f0891` mine sites, connectors | 1 / 0 / crash | 95 / 0 / - | 585 / 20 / - | 2 (47) / 2 (62) / - | - | - |
| `b13-survey` | `83570ab` survey near base, unique ids | 1 / 2 / 1 | 64 / 0 / 43 | 785 (976) / 328 / 844 (819) | 4 / 5 / 4 | 13 / - / 16 | 241 / 308 / 392 |
| `b14-mine-power` | `d801f90` mines get power first | 1 / 2 / 1 | 88 / 0 / 70 | 591 / 204 / 821 | 3 / 3 / 2 | 15 / 16 / 12 | 363 / 396 / 324 |
| `b15-raw` | `9b00f11` raw-first sites, build speeds, storage | 1 / 1 / 1 | 74 / 36 / 79 | 500 / 846 / 804 | 5 / 5 / 3 | 20 / - / 16 | 50 / 74 / 0 |

- `b11`: mine sites offered had 4-5 resources and no far site: the ground near the base was never surveyed (on world 3
  only the starting mine's cells). Replayed Surveyor questions with base distances did not change a choice; a
  "survey around your base" option did (`b13`: best site 18-19). `b11` world 6 crashed on turn 9 (exit 3) after
  the GetSpriteFrame assertion; a logging build in `b12` (stopped, invalid) showed an Assault Gun with an Engineer's
  build order: saved sites were keyed by `UnitInfo::unit_id`, the per type number. Fixed with `GetId()`.
- `b13`: new mines stood switched off (no spare power, so no fuel for more generators). Fixed in `d801f90`.
- Raw materials: before `b15`, 15-40% of all raw mined was lost to full storage (192-396 per game). `b15` cut it to
  0-74 and won all three maps for the first time since `b4`; world 3 scored points for the first time since `b4`.
- Gun Turrets are built by Engineers and Eco-spheres by Constructors, so they never compete in one question; the
  Engineers turn the base's stock into turrets. Turret wording replays did not move choices.
- Kept as fact corrections in the prompts: an Eco-sphere holds its points, raw materials mined while storage is full
  are lost. `b16-spend` (`eb1df34`) adds factory speed rows, up to four plants of a type and a spending rule (suite
  13/18, was 12). Next candidate `9585dd4`: turret sites only for what no defense covers, halted factories asked
  again only when they can run.

## 2026-11-02 night: defense batch, macro gap, Eco-spheres hold their points

Development maps 0:42, 3:7, 6:13, 100 turns, jev-1.14.0. Defense scores from `tools/jev_defense.py`.

| Batch | Build | Ranks | Points | Worth | Defense score | Points lost |
| --- | --- | --- | --- | --- | --- | --- |
| `b9-exits` | `ffb37bb` exits | 1 / 0 (turn 91) / 1 | 66 / 0 / 139 | 595 / 29 / 712 | 86 / 0 / 40 | 54 / 56 / 0 |
| `b10-defense` | `122ec8c` turrets before contact | 1 / 0 (turn 92) / 1 | 139 / 0 / 139 | 730 / 9 / 704 | 94 / 0 / 100 | 0 / 69 / 0 |

- `b10` built its first turret on turn 5 on worlds 0 and 6; world 0 then chose a turret for 37 of 49 builds and
  stood 40 turrets with 6 Eco-spheres: too many, a choice to tune with the turret facts (turrets already there,
  coverage already reached). `b10` world 6 had a Tank stuck in a factory from turn 60 (the repeated move-aside bug,
  fixed in `0f0660b`); it did not change the rank.
- World 3/seed 7 is lost in 4 of 6 batches. In `b10` 13 turrets stood before contact and the base still fell: the
  classic AI took it apart over turns 70-89, about twice Jev's army.
- The engine takes away the points an Eco-sphere stored when it is destroyed (`units_manager.cpp`,
  `team_points -= storage`); `b10` world 3 went 69, 45, 26, 0. Kept as a correction of fact (`06de301`): the
  Eco-sphere role and the construction and military instructions say so. Suite 12/18, 3 forbidden (the known
  Scanner case), +0.18, unchanged; held out 2/3 (was 1/3).
- Macro: Jev built no second Mining Station in 12 of 14 games (classic 2-5). Mine sites were only offered within the
  Constructor's reach; offered sites had a median of 3-4 resources. Surveyor moves also counted unsurveyed cells
  (hidden information), now fixed. `0f0660b` offers the three richest surveyed sites within 14 cells of the base and
  `e9f0891` adds sites joined by up to six connectors that Engineers lay; engine checks `--suite jev-links`.
  `b11-macro` runs `e9f0891` with the prompts before the Eco-sphere correction.

## 2026-11-02 evening: exits, then the first defense candidate

- Found in the b3-b7 logs: 1,544 finished units could not leave the Heavy Vehicle Plant and 408 Engineers could
  not leave a Gun Turret ("no free cell around"). Packed sites and parked units took every exit, so factories
  stalled with a unit inside. This weakens the army and worth numbers of all earlier batches; their points wins
  stand. Fixed in `ffb37bb` (sites keep two exits, moves avoid factory exits, parked units are moved aside),
  engine checks `--suite jev-exits`.
- `b8-exits` was stopped after about 15 minutes, lost to a harness issue: the test games played sound. Games and
  engine checks now run with `SDL_AUDIO_DRIVER=dummy`. `b9-exits` reruns it with the saved exe
  `runs/exes/ffb37bb-exits.exe`.
- Defense candidate `122ec8c` (exe `runs/exes/122ec8c-defense.exe`): Gun Turrets before contact at up to three
  distinct sites, scored by base buildings covered and the way enemies come (from remembered enemy buildings or
  recent sightings to the base); one real exit is enough (the user's rule: never take the last exit of a factory or
  building site). Replays of logged Engineer questions: turn 1 picks the Power Generator (0.57), turn 9 with power
  in place picks a turret (0.35); "stay" is high (0.24-0.36). No defense instruction added yet, to keep the first
  defense batch a facts-only change. Run at most 3 games at a time: the classic AI thinks for a fixed time, so a
  busier machine weakens it.

## 2026-11-02: recovered loop, reliable baseline, supply facts and Scanner probe

- Fixed parallel game-directory allocation with lifetime OS locks. New runs preserve prompt snapshots and hashes;
  filtered suite runs now have separate comparison pointers. Added paid-request and input-token thresholds to new
  bridges. Failed/incomplete/error-containing game batches now exit unsuccessfully.
- Valid baseline `b3-baseline` (100 turns, worlds/seeds 0:42, 3:7, 6:13): three wins, points 88/132/120,
  worth 316/582/716, losses 18/20/1. The old `b1` shared-directory runs are not valid controls. `b2-baseline` did
  not start games because sandboxed local sockets were denied; its old runner incorrectly exited successfully.
- Added read-only factory supply forecasts and selected the factory's own resource network. All 20 real-engine
  checks passed, including no state changes. `b4-power-facts`: three wins, points 6/143/136, worth 136/558/652,
  losses 23/12/2. Kept as factual controller corrections; these results do not establish a strength improvement.
- Replayed the original Light Vehicle Plant question with production rebalancing, supply, role and shorter
  instruction variants. None produced a reliable acceptable top pick. No speculative production wording was kept.
  Exact requests/replies are in `runs/prototypes/power/` (synthetic supply probes are hypothetical, not historical
  measurements of that saved factory).
- Mined `scanner-avoids-visible-fire` from a real Scanner loss. Explicit unarmed-spotter instructions improved the
  six-scenario suite from 12/18 acceptable, 3 forbidden to 15/18 acceptable, 0 forbidden, margin +0.17 to +0.27.
  `b5-scanner-safety` then lost world 3/seed 7 on turn 10; reverted the wording because it did not meet the game gate.
  Full batch: two wins, points 167/0/132, losses 18/2/0. This single stochastic batch does not establish that the
  sentence caused the loss. Prompt snapshots preserve the tested candidate.
- Added held-out `constructor-leaves-visible-fire`; tested once after the Scanner candidate was frozen: 1/3
  acceptable, zero forbidden (the other two picks were refills, outside either label). Do not tune on this case.
- Investigation of repeated attack choices found that executing computer attacks are cancelled outside firing
  range. A real-engine regression reproduced it. Next candidate starts the approach path before entering the
  firing scheduler. The candidate passed nine real-engine checks but `b6-attack-path` won only two of three:
  points 100/0/141, losses 9/34/2. Held-out `b7-attack-heldout` won world 2/seed 29 (153 points) and lost
  world 5/seed 101 (zero points). Did not promote: default attack behavior was restored; the candidate is saved
  in `tools/jev_experiments/attack-approach.patch` and can be tested in a generated source copy with
  `python3 test/run-production-preview-checks.py --suite jev-attack --attack-candidate`.
- All 14 game logs were complete without logged API/template errors. Structured result/provenance summaries are
  retained in `tools/jev_experiments/2026-11-02-results.json`; raw logs remain local under `runs/`. The tool's
  input-token price estimate for those games is about $0.93, excluding small replay/suite probes.
- No tactical strength gain is claimed. Next iteration should address defending the scoring base and the safety
  of approaches before re-testing attack pursuit; rotate to fresh held-out cases rather than tuning on b7.

## 2026-11-01: production wording, first loop iteration

Suite before: 12/15 acceptable, 0 forbidden, margin +0.28. The Light Vehicle Plant chooses to produce nothing at turn
11 (`light-plant-early-production`, 0.47 for nothing).

- Kept, as corrections of fact, not tuning: "produce nothing" says when storage is full that mined raw materials are
  lost; the Personnel Carrier has a role text; "an Engineer". Suite: 12/15, margin +0.28, no change.
- Reverted: a production rule for factories that make no combat units and no Constructors (produce Engineers,
  Surveyors, a Scout). Suite unchanged, nothing still chosen.
- Found: without the base part of the state Jev picks an Engineer (0.33); with power_left 1, nothing drops to 0.35.
  An idle factory may indeed have no power to start, so the honest fix is a fact on the production question saying
  whether the factory can run and what producing switches off. Controller work, next.

## 2026-11-24: bundle 75 (controller only, no prompt change)

- The factory's scripted third Constructor ("the mine Constructor leaves one builder for the rest") waits while enemy
  combat units were seen in the last 15 turns and the team has fewer than 4 combat units. Mock, normal raw, Expert, 32
  games without w3 s103: 17 first / 3 second / 12 eliminated against bundle 72's 12 / 7 / 13. Bundles 73 (charge
  counts the squad around its target) and 74 (mine sites nearer the enemy than the base lose points) did nothing and
  were dropped.
- Bundles 76 (the income fix takes 5-7 raw mine sites from turn 40) and 77 (the army-first threshold raised from 4 to 6
  combat units) were tried on 2026-11-24 and dropped: pooled 32 games 14/6/12 and 14/8/10 against bundle 75's 17/3/12
  (first / second / eliminated), inside the noise.

## 2026-11-27: bundle 81 (controller only, no prompt change)

- One Storage Unit is built when the bare base's raw stock sits at its cap of 25 (turn 10 on), even while a factory is due.
  Before, the rule waited for the factory and the mine stood idle on full storage: w8 s71 and w0 s101 had raw 25 on 9 of 30
  turn starts. The classic Expert AI builds 2-4 Storage Units from turn 3. Mock, normal raw, Expert: heldout 7 first / 8
  second / 3 eliminated (bundle 75: 8/5/5); dev set without w3 s103 8 / 2 / 6 (75: 8.5/1.5/6). Not better in firsts,
  fewer eliminations on the heldout set; kept as non-inferior with a clear mechanism. Bundles 78c, 79 (opening
  purchase, early income gate) and 80 (Anti Aircraft from turn 45) were tried and dropped.
