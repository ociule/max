/* Copyright (c) 2022 M.A.X. Port Team
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#ifndef JEVAI_HPP
#define JEVAI_HPP

#include <nlohmann/json.hpp>
#include <string>
#include <map>
#include <vector>

#include "jevbridge.hpp"
#include "noneai.hpp"
#include "unitinfo.hpp"

/**
 * \brief Computer player that asks the Jev decision model what each factory and each mobile land unit does.
 *
 * Each turn the controller first releases finished units from factories and building sites. Construction and
 * military decisions are separate questions, each with its own instructions and state:
 * - production: one per idle factory, which unit to produce, or nothing;
 * - construction: builders choose what to build, to refill, to get out of danger or to stay, and surveyors search
 *   for resources where it is safe; these units act before the military ones;
 * - military: every other mobile land unit chooses a target to attack, where to move, or to stay.
 * The game lists only legal options and attaches facts to each one; Jev picks. Jev chooses what to build, the game
 * chooses where. Strategy, starting units and saves come from NoneAi.
 */
class JevAi final : public NoneAi {
    enum class State { SELECT, WAIT_FOR_ANSWER, WAIT_FOR_UNIT };

    enum class Action { STAY, MOVE, BUILD, PRODUCE, ATTACK, REFILL, COMMAND };

    struct Option {
        std::string key;
        Action action;
        Point destination;
        ResourceID unit_type;
        SmartPointer<UnitInfo> target;
        std::string facts;
        int32_t score;
        /// The facts as data, for the bridge's prompt templates.
        nlohmann::ordered_json data;
        /// Build speed: 1, 2 or 4; 0 lets the controller choose.
        int32_t build_rate{0};
        /// Why the controller takes this option without asking Jev; empty: Jev chooses.
        std::string script;
        /// An attack out of range: the cell to fire from, reached this turn.
        bool approach{false};
        Point fire_cell;
    };

    /// A building site a builder is still walking to.
    struct Site {
        /// UnitInfo::GetId(); UnitInfo::unit_id is only the per type number shown in unit names.
        uint32_t unit_id;
        ResourceID unit_type;
        Point site;
        int32_t turn;
        int32_t walk_turns;
        int32_t build_rate;
        /// The builder's distance to the site when last checked, and the turns it has not come closer: a builder that
        /// does not move is walled in or has no path (jb17-long200 world 9: a Constructor walled in by four buildings
        /// gave up 14 sites from turn 44 to 131).
        int32_t last_distance{-1};
        int32_t stalled_turns{0};
    };

    /// The outcome of a charge as EstimateFight sees it; gain and loss in materials (UnitInfo::GetNormalRateBuildCost).
    struct Fight {
        int32_t turns;
        int32_t allies;
        int32_t enemies;
        bool target_destroyed;
        bool unit_destroyed;
        int32_t gain;
        int32_t loss;
    };

    /// Where the team saw an enemy: buildings are kept, units for a few turns.
    struct Sighting {
        Point at;
        int32_t turn;
        bool building;
        /// Weapon range, 0 for unarmed units and buildings.
        int32_t range;
        ResourceID unit_type{INVALID_ID};
    };

    struct Threat {
        int32_t turn;
        int32_t near_base;
        int32_t outranging;
    };

    /// The economy as the build gates and the economy outlook see it. "Planned" counts standing buildings and those
    /// being built, as the classic AI does; power plants only give what the base's fuel can run.
    struct EconomyCounts {
        int32_t power_needed{0};
        /// Power of all planned plants, whether fuel runs them or not.
        int32_t power_nominal{0};
        int32_t generators{0};
        int32_t stations{0};
        int32_t workers_needed{0};
        int32_t workers_given{0};
        int32_t factories{0};
        int32_t mines_standing{0};
        int32_t eco_spheres{0};
        /// Fuel the base's mines can give per turn, switched off mines included; later adds mines being built.
        int32_t fuel_capacity{0};
        int32_t fuel_capacity_later{0};
        int32_t idle_mine_fuel{0};
        int32_t raw_stock{0};
        int32_t raw_capacity{0};
        int32_t raw_income{0};
        int32_t raw_income_later{0};
        /// Raw materials the base's factories use per turn while they produce.
        int32_t raw_drain{0};
        int32_t constructors{0};
        int32_t constructors_free{0};
        int32_t constructors_free_in_10{0};
        int32_t constructor_free_turns{-1};
        int32_t constructors_in_production{0};
        /// Raw materials the free Constructors carry.
        int32_t raw_carried_free{0};
        int32_t spare_power{0};
        bool enemies_seen{false};
        Cargo base_stock;
        Cargo base_capacity;
        Cargo mining;
        Cargo mining_capacity;
    };

    /// What limits the next Eco-sphere: the first requirement not met, in the order factory, workers, power, fuel,
    /// raw materials, Constructor; "none" when one can be started.
    struct EconomyLimit {
        std::string limit{"none"};
        std::string why;
        std::vector<std::string> all;
    };

    /// The limit now for the next Eco-sphere, and in about 10 turns for the one after it, once what is being built
    /// stands and the next one is built: what to get ready.
    struct EconomyOutlook {
        EconomyLimit now;
        EconomyLimit later;
    };

    /// A building site away from the base, a Mining Station or a building across a lane, and the connectors that join
    /// it to the base.
    struct Link {
        Point mine;
        std::vector<Point> connectors;
        ResourceID unit_type{MININGST};
    };

    State m_state{State::SELECT};
    std::vector<Link> m_links;
    /// Scouts watching the way in: unit (UnitInfo::GetId()) and its post.
    std::vector<std::pair<uint32_t, Point>> m_pickets;
    std::vector<Sighting> m_sightings;
    /// Enemy combat units seen in reach of the base on the last turns, and how many outrange a Tank.
    std::vector<Threat> m_threats;
    /// Factories that chose to produce nothing, with the choices they had: not asked again until these change.
    std::map<uint32_t, std::string> m_idle_factories;
    /// Enemy combat units seen in the last 15 turns: unit id, the turn last seen and whether it outranges a Tank.
    std::map<uint32_t, std::pair<int32_t, bool>> m_enemy_army;
    std::string m_factory_signature;
    /// Builders that chose to stay, with the kinds of choices they had: not asked again until these change.
    std::map<uint32_t, std::string> m_idle_builders;
    std::string m_builder_signature;
    /// Military task groups. The Defend group holds posts on the threat axis, toward where the enemy comes from; every
    /// ground combat unit that is no Scout belongs to it, the size is what production fills. Scouts are the Scout group.
    /// Jev sets the sizes as commander; the controller moves the members.
    int32_t m_defend_size{4};
    int32_t m_scout_size{1};
    /// Scouts of the Defend group (UnitInfo::GetId()) that chase enemy raiders near the base, once enemy units are seen.
    std::vector<uint32_t> m_interceptors;
    /// Scouts that give a task group vision (UnitInfo::GetId(), 0: none): the Defend group's screen a few cells ahead
    /// of its posts, and the Raid group's spotter, which goes with the group.
    uint32_t m_defend_spotter{0};
    uint32_t m_raid_spotter{0};
    /// The Constructor that builds nothing but mines while a site is known (the user, 2026-11-16: mine-first).
    uint32_t m_mine_constructor{0};
    /// The second mine was ordered before the Heavy Vehicle Plant (bundle 140).
    bool m_mine_first{false};
    /// Bundle 55: two Engineers that build only Missile Launchers while launchers are wanted.
    std::vector<uint32_t> m_launcher_engineers;
    /// The line crew of each new mine: Engineer (UnitInfo::GetId()) and the mine whose connectors it lays until they all
    /// stand (the user, 2026-11-30: enough Engineers to build them while the mine is built, a task group per new mine).
    std::vector<std::pair<uint32_t, Point>> m_mine_crew;
    const Link* GetCrewLink(UnitInfo* engineer);
    /// The last turn the mine Constructor saved up for a known site: the others start no other building.
    int32_t m_miner_saving_turn{-100};
    /// The first turn of the mine Constructor's current saving run: it saves 8 turns at most.
    int32_t m_miner_saving_since{-100};
    /// Scanners (scan 14) that spot for a group's units that fire farther than a Scout sees (scan 9), Missile Crawlers
    /// at 10 (the user, 2026-11-15: every long range group, expeditions too, brings a spotter whose scan is at least its
    /// longest range; otherwise the long range is wasted). 0: none.
    uint32_t m_defend_scanner{0};
    uint32_t m_raid_scanner{0};
    int32_t m_spotter_wait_logged{-1};
    /// The Raid group: combat units beyond the Defend group's size that go for the enemy's Eco-spheres, mines and
    /// builders where no defenses cover them, together, one waypoint a turn.
    int32_t m_raid_size{2};
    std::vector<uint32_t> m_raiders;
    bool m_raid_launched{false};
    int32_t m_raiders_at_launch{0};
    Point m_raid_target;
    Point m_raid_waypoint;
    /// Posts of the Defend group: unit (UnitInfo::GetId()) and its post.
    std::vector<std::pair<uint32_t, Point>> m_posts;
    /// Why the commander is asked next, empty when not; the turn it was last asked.
    std::string m_command_trigger;
    int32_t m_last_command_turn{-100};
    std::string m_last_command_reason;
    bool m_enemy_seen{false};
    bool m_enemy_base_seen{false};
    bool m_enemy_air_seen{false};
    bool m_survey_near_done{false};
    int32_t m_defenders_at_command{0};
    bool m_command_enemy_seen{false};
    bool m_command_enemy_base_seen{false};
    bool m_command_enemy_air_seen{false};
    /// The unit's move was the controller's own (a Defend group member going to its post): no question after it.
    bool m_scripted{false};
    std::vector<Site> m_sites;
    std::vector<SmartPointer<UnitInfo>> m_units;
    std::vector<SmartPointer<UnitInfo>> m_handled;
    std::vector<uint32_t> m_lost;
    SmartPointer<UnitInfo> m_unit;
    SmartPointer<UnitInfo> m_refill_source;
    /// The unit's load before its refill: a refill that brings nothing ends its turn.
    int32_t m_refill_before{0};
    std::vector<Option> m_options;
    // movement points from the asked unit to each map cell along the pathfinder's own costs, -1 where no path
    std::vector<int32_t> m_reach;
    std::string m_question;
    Option m_pending_build{};
    bool m_has_pending_build{false};
    /// An attack whose unit first moves to its firing cell; it fires once the move ends.
    SmartPointer<UnitInfo> m_pending_attack;
    Point m_move_start;
    uint64_t m_wait_start{0};
    uint64_t m_wait_tick{0};
    void StartWait();
    bool HasUnitTimedOut() const;
    /// After its last shot the unit moves to a cell with less danger, if its movement allows (bundle 127).
    bool StepBack(UnitInfo* unit);
    int32_t m_unit_picks{0};
    int32_t m_request_id{0};
    int32_t m_turn_questions{0};
    int32_t m_turn_moves{0};
    int32_t m_turn_failed_moves{0};
    int32_t m_turn_builds{0};
    int32_t m_turn_attacks{0};
    int32_t m_turn_exit_clears{0};
    std::vector<uint32_t> m_turn_cleared_units;
    /// Building types ordered this turn.
    std::vector<ResourceID> m_turn_ordered;
    Action m_last_action{Action::STAY};
    int32_t m_units_lost{0};
    /// A hit on an own unit or building by an enemy ground unit, seen or not: where the attacker fired from.
    struct Attack {
        Point attacker;
        Point target;
        int32_t turn;
        int32_t range;
        ResourceID unit_type;
        bool building;
    };
    /// Hits of the last turns: the attackers' positions answer raids and shelling the team does not see.
    std::vector<Attack> m_attacks;
    /// Hits by enemy aircraft of the last turns: where they struck and with what. Aircraft strike on the enemy's turn
    /// and are mostly gone on Jev's own (j12-bundle12 world 9: Ground Attack Planes killed 8 Assault Guns at their
    /// posts, the units under attack stayed where they were).
    struct AirAttack {
        Point target;
        int32_t turn;
        ResourceID unit_type;
    };
    std::vector<AirAttack> m_air_attacks;
    /// Where enemy aircraft struck on the last 30 turns: Anti Aircraft goes where they strike (Fable's advice,
    /// 2026-11-16: 26% of plane strikes landed inside Anti Aircraft range, planes did 31% of the last-30-turn damage).
    std::vector<std::pair<Point, int32_t>> m_air_strikes;
    /// Where enemy ground units fired from at the team on the last turns: Missile Launchers go where none reaches them
    /// (bundle 55; the user, 2026-11-18: "if there are gaps, that are dangerous, more launchers are needed").
    std::vector<std::pair<Point, int32_t>> m_ground_strikes;
    /// The highest armor seen on an enemy Tank: the classic AI upgrades it (bundle 44).
    int32_t m_enemy_tank_armor{0};
    /// The most hit points and armor seen on an enemy Ground Attack Plane: the classic AI upgrades both after turn 100
    /// (bundle 49: 18 hits before turn 100, up to 35 after turn 140; Jev's turret hits fell from 12 to 9-11).
    int32_t m_enemy_plane_hits{0};
    int32_t m_enemy_plane_armor{0};
    /// Enemy aircraft that the unit cannot shoot at hit units near the cell on the last 2 turns, or can hit it there
    /// now.
    bool IsAirThreatened(UnitInfo* unit, Point cell) const;
    /// The cell is close enough to an own Mobile Anti Aircraft or Anti Aircraft turret that aircraft attacking a unit
    /// there are in the air defense's range.
    bool IsUnderAirCover(Point cell) const;
    /// Moves a ground unit under air attack next to the team's air defense; 1 when it moves, 0 when it stays in cover,
    /// -1 when it has nothing to do with aircraft.
    int32_t TakeAirCover(UnitInfo* unit);
    /// Raw materials stored at the start of the last turns, oldest first.
    std::vector<int32_t> m_raw_history;
    /// Defend group places beyond the commander's size while raw materials pile up (the user, 2026-11-14: raw
    /// materials piling up is the signal to build more); they go again as the stock runs low.
    int32_t m_surplus_places{0};
    bool m_raw_surplus{false};
    /// Turns in a row that raw materials piled up: a second factory once the extra places did not use them up.
    int32_t m_surplus_turns{0};
    /// Lanes through the base, one cell wide every JevAi_LanePitch cells from the main base's oldest mine: buildings
    /// keep off them so that units cross the base between threat axes (the user, 2026-11-14), connectors join the
    /// blocks across them. Set once the first mine stands.
    Point m_lane_origin{-1, -1};
    bool IsLaneCell(Point cell) const;
    bool CrossesLane(ResourceID unit_type, Point site) const;
    /// The connectors, 1 or 2, an Engineer lays to join a building site to the base; 0 when it touches the base or
    /// cannot be joined so.
    int32_t CountConnectorsToBase(ResourceID unit_type, Point site, std::vector<Point>* path = nullptr) const;
    /// Factories switched to a faster speed while raw materials pile up (UnitInfo::GetId()).
    std::vector<uint32_t> m_fast_factories;
    /// Of these, the ones at x2 only because the store is full: normal speed again under 80% of it (bundle 125).
    std::vector<uint32_t> m_overflow_factories;
    /// Raw materials pile up: the factories produce faster, and back at normal speed as the stock runs low.
    void AdjustFactorySpeed(int32_t raw_stock);
    /// The base's raw materials fill at least 90% of a store of 200 or more (bundle 128).
    static bool IsStoreFull(int32_t raw_stock, int32_t raw_capacity);
    /// Heavy Vehicle Plants with nothing to build (bundle 133).
    int32_t CountIdleHeavyPlants() const;
    /// Places of the Defend group still to fill, production included.
    int32_t GetOpenDefendPlaces() const;
    /// Every Heavy Vehicle Plant produces, none idle or waiting.
    bool FactoriesBusy() const;
    /// Mobile units lost this game by type: replacements of units that keep dying stop being scripted or offered.
    std::map<ResourceID, int32_t> m_lost_by_type;
    /// The turn the cells around a walled in factory were last logged: once a turn is enough to see why.
    int32_t m_exit_logged_turn{-1};
    /// Building sites a builder gave up and the turn: not offered again for 10 turns (mock m-b10-w9: the only Engineer
    /// walked to the same unreachable Connector site from turn 69 to 100, giving up 9 times).
    std::vector<std::pair<Point, int32_t>> m_given_up_sites;
    bool IsGivenUpSite(Point site) const;
    /// Where Scouts were lost with no visible enemy and no known defense in reach: three within a few cells make an
    /// area Scouts avoid (the user, 2026-11-13).
    std::vector<Point> m_unexplained_scout_losses;
    /// Every Scout lost and the turn: three in one area within 15 turns make it a death zone for a while, whatever
    /// killed them (mock m-b11-w0: a Missile Crawler 8 cells off the search route killed a Scout there on turns 57, 60
    /// and 63).
    std::vector<std::pair<Point, int32_t>> m_scout_losses;
    /// Where builders were lost and when: Radar sites keep away (mock m-b15b-w9: 6 Engineers lost on Radar sites).
    std::vector<std::pair<Point, int32_t>> m_builder_losses;
    /// Surveyor script v2 (j16-b15-long200: rich deposits 2 to 19 cells from the base never surveyed): square laps
    /// 4 cells apart around a survey center on even x and y, so that the lines run on odd rows and columns and survey
    /// every raw cell; each Surveyor claims one side of a lap (lap index, side, walking from the end it started at).
    struct SurveyClaim {
        int32_t lap;
        int32_t side;
        bool reversed;
        /// The waypoint walked to last, in walking order: the Surveyor never turns back on its side; what it skipped
        /// waits for a later claim (mock m-b16a-w0: back and forth along a side for a blocked waypoint).
        int32_t next{0};
    };
    Point m_survey_center{-1, -1};
    std::map<uint32_t, SurveyClaim> m_survey_claims;
    /// How often a Surveyor was sent to a waypoint or find it reaches this turn; after 4 it is given up (mock
    /// m-b16a-w0: sent between two waypoints for 20 turns, one of them never finished).
    std::map<int32_t, int32_t> m_survey_attempts;
    /// The last turn a try was counted for each waypoint: one a turn, and they fade after 15 turns.
    std::map<int32_t, int32_t> m_survey_attempt_turns;
    /// Each Surveyor's last cells: a waypoint whose target it stood on lately is done, not walked back to.
    std::map<uint16_t, std::vector<Point>> m_survey_trail;
    void CountSurveyTry(Point waypoint);
    bool IsSurveyWaypointPending(Point waypoint) const;
    /// Where Surveyors were lost and when: their stretch of lap is kept for later for 30 turns.
    std::vector<std::pair<Point, int32_t>> m_survey_losses;
    /// The turn each Surveyor was last hit: it pulls back to the base for a turn and gives up its lap side (bundle 51:
    /// je44b-200 4 to 11 Surveyors lost a game, world 3 seed 103 lost 11 on the side toward the enemy).
    std::map<uint32_t, int32_t> m_surveyor_hits;
    /// The turn a Constructor last saved up for a mine: factories and Engineers leave the base stock to it.
    int32_t m_mine_saving_turn{-100};
    /// Enemy long range units (Rocket Launcher, Missile Crawler, Missile Cruiser, Assault Gun) were seen: the long
    /// range places get Missile Crawlers, builders keep out of their reach.
    bool m_enemy_long_range_seen{false};
    /// Where ground attacks on the team came from and when, for the threat axes (40 turns).
    std::vector<std::pair<Point, int32_t>> m_threat_hits;
    std::vector<std::pair<double, double>> GetThreatAxes(Point center, int32_t extent) const;
    std::vector<Point> GetOwnBuildingSites(ResourceID unit_type) const;
    /// The Defend group's charge (DEFENSE-LOOP-PLAN slice 3, agreed with the user 2026-11-15): one decision for the
    /// group, the members' moves and focused fire by script, committed until the target falls or the charge fails.
    struct GroupCharge {
        bool active{false};
        uint32_t target_id{0};
        Point at;
        int32_t target_range{0};
        int32_t start_turn{0};
        int32_t last_seen{0};
        bool launched{false};
        bool last_resort{false};
        std::vector<uint32_t> members;
        size_t members_at_start{0};
        /// unarmed spotters that go with the charge so that its long range members see what they can hit
        std::vector<uint32_t> spotters;
    };
    GroupCharge m_charge;
    void UpdateGroupCharge();
    bool IsChargeMember(UnitInfo* unit) const;
    bool InKnownBuildingReach(Point cell, Point except) const;
    bool ScriptCharger();
    UnitInfo* FindTeamUnit(uint32_t id, bool own) const;
    bool EstimateCharge(UnitInfo* lead, UnitInfo* target, Fight& fight, int32_t& turns);
    std::vector<Point> GetExposedLinks() const;
    int32_t m_eco_pacing_logged{-1};
    bool InLongRangeReach(Point cell) const;
    int32_t GetLongRangeDefenseTarget() const;
    bool IsLongRangeDefenseWanted() const;
    bool GetSurveyCenter(Point& center);
    std::vector<Point> GetSurveyWaypoints(Point center, int32_t lap, int32_t side) const;
    bool IsSurveyWaypointOpen(Point waypoint) const;
    bool IsSurveyLossZone(Point cell) const;
    int32_t FindSurveyTarget(UnitInfo* unit, Point waypoint, Point& target) const;
    bool HasOpenSurveyWork();
    void LogSurvey() const;
    int32_t GetSurveyedShare(int32_t radius) const;
    bool GetFarMineSite(Point& site) const;
    /// The straight way from one cell to another crosses a death zone or the reach of an enemy that fired on the last
    /// turns.
    bool IsScoutRouteUnsafe(Point from, Point to) const;
    int32_t m_explored_cells{0};
    /// Turns the base started with full raw material storage, and the raw materials mined on them, which are lost.
    int32_t m_raw_full_turns{0};
    int32_t m_raw_lost{0};
    int32_t m_last_turn{0};
    bool m_turn_done_logged{false};
    std::vector<uint8_t> m_explored;
    JevBridge m_bridge;

    bool IsExplored(Point point) const;
    int32_t CountUnexplored(Point center, int32_t scan) const;
    int32_t GetDistanceToUnexplored(Point point) const;
    bool InMobileThreatReach(UnitInfo* unit, Point point) const;
    int32_t GetDanger(UnitInfo* unit, Point point, int32_t* nearest_enemy) const;
    int32_t CountOwnUnits(ResourceID unit_type) const;
    /// A building of this type stands, is being built or a builder walks to its site.
    bool HasOrBuilds(ResourceID unit_type) const;
    bool GetBasePosition(Point& position) const;
    Complex* GetEconomyComplex() const;
    EconomyCounts CountEconomy() const;
    /// Whether the working and ordered Eco-spheres are enough to end ahead of every enemy team, from the numbers the
    /// Score report shows a human player: points, working Eco-spheres and the turns left.
    bool HasEnoughEcoSpheres(int32_t turns_left, int32_t& own_points, int32_t& target_points) const;
    EconomyOutlook GetEconomyOutlook(const EconomyCounts& counts) const;
    EconomyOutlook GetEconomyOutlook() const { return GetEconomyOutlook(CountEconomy()); }
    /// Adds what an option fixes in the economy outlook to its facts and data.
    void TagEconomyFix(Option& option, const EconomyOutlook& outlook) const;
    int32_t GetDistanceToOwnBuilder(Point point) const;
    bool TouchesBase(ResourceID unit_type, Point site) const;
    int32_t CountPendingSites(ResourceID unit_type) const;
    bool FindFirstRadarSite(UnitInfo* builder, Point& site) const;
    bool FindRadarSite(UnitInfo* builder, Point& site, int32_t& gain) const;
    /// Own defenses that fire farther than they see, standing or being built, that no Radar sees around (scan less
    /// their range); the base's spotter is the Radar (jb17-long200 world 3: no Radar, 54 plane strikes inside Anti
    /// Aircraft range, 2 shots back).
    std::vector<std::pair<Point, int32_t>> GetUnspottedDefenses() const;
    bool FindSpotterRadarSite(UnitInfo* builder, Point& site, int32_t& covers) const;
    /// The longest scan among a group's units and its spotters; a member firing farther waits for a spotter.
    int32_t GetScan(uint32_t unit_id) const;
    int32_t GetGroupSpotterScan(bool raid) const;
    bool NeedsScanner(bool raid) const;
    void AssignScanners();
    void LogSpotting() const;
    bool FindBuildSite(UnitInfo* builder, ResourceID unit_type, Point& site) const;
    bool LeavesExits(ResourceID unit_type, Point site) const;
    int32_t GetAirCoverDistance() const;
    std::vector<Point> GetAntiAirTurretSites() const;
    int32_t CountUncoveredAirTargets(bool eco_spheres_only = false) const;
    int32_t GetAirCoversNeeded(ResourceID unit_type) const;
    /// The air ring (bundle 49): the cells a plane strikes the base from and how many more turrets each needs.
    struct StrikeCell {
        Point cell;
        int32_t deficit;
        int32_t weight;
    };
    int32_t GetTurretAirDamage() const;
    int32_t GetAirLayersNeeded() const;
    std::vector<StrikeCell> GetWeakStrikeCells(int32_t* targets_short = nullptr, int32_t* targets = nullptr,
                                               bool eco_spheres_only = false) const;
    bool IsAirDefenseWanted() const;
    bool IsOutclassedByArmor(ResourceID unit_type) const;
    bool IsEarlyAirDefense() const;
    bool IsEarlyRush() const;
    bool GetEcoSphereCenter(Point& center) const;
    int32_t CountFreeEngineers(const UnitInfo* except) const;
    std::vector<Point> FindDefenseSites(UnitInfo* builder, ResourceID unit_type) const;
    int32_t GetMineLinkLength(Point site) const;
    /// The base's first Storage Unit, on the bare mine's 25 raw (bundle 140).
    bool IsFirstStorageDue(int32_t raw_capacity) const;
    bool IsRichestConstructor(const UnitInfo* builder) const;
    std::vector<Point> GetUncoveredRemoteMines() const;
    std::vector<Point> FindRemoteMineAirSites(UnitInfo* builder) const;
    std::vector<Point> FindMineSites(UnitInfo* builder = nullptr, bool fuel_first = false) const;
    bool FindConnectorPath(Point site, int32_t size, std::vector<Point>& path, int32_t maximum_length = 6) const;
    std::vector<Point> GetLinkCells(UnitInfo* builder) const;
    void RememberEnemies();
    bool GetBaseCenter(Point& center, int32_t& extent) const;
    bool GetEnemyDirection(Point& origin) const;
    void AddScoutOptions(UnitInfo* scout);
    void AddChargeOptions(UnitInfo* unit);
    Fight EstimateFight(UnitInfo* unit, UnitInfo* target, Point end, int32_t turns_to_range, double unseen) const;
    void AddHoldOption(UnitInfo* unit);
    bool GetApproach(std::vector<Point>& cells, Point& origin) const;
    nlohmann::ordered_json GetDefenseCoverage(ResourceID unit_type, Point site) const;
    bool IsFactoryExit(Point cell) const;
    bool ClearExit(UnitInfo* parent);
    bool ReleaseFinishedUnit();
    /// Bundle 54: Missile Launchers fire on Jev's turn at the most dangerous enemy in range, Missile Crawlers first.
    bool FireDefenses();
    bool IsLauncherEngineer(UnitInfo* engineer);
    std::vector<Point> GetLauncherGaps() const;
    /// Bundle 54: Research Centres research attack, armor or hits, the topic nearest to its next level.
    void DetermineResearch();
    std::vector<uint32_t> m_defenses_fired;
    void BalanceEconomy();
    UnitInfo* FindIdleFactory() const;
    void AddMoveOptions(UnitInfo* unit);
    void AddBuildOptions(UnitInfo* builder);
    void AddProduceOptions(UnitInfo* factory);
    void AddAttackOptions(UnitInfo* unit);
    void AddRefillOptions(UnitInfo* builder);
    /// The raw materials of the dearest building the controller has this builder type build.
    int32_t GetDearestBuildCost(ResourceID builder_type) const;
    void AddSurveyOptions(UnitInfo* surveyor);
    nlohmann::ordered_json GetState(UnitInfo* unit) const;
    bool Ask(UnitInfo* unit, const char* instructions);
    void Apply(const std::string& answer);
    void StartBuilding(UnitInfo* builder, ResourceID unit_type, Point site, int32_t build_rate = 0);
    void WalkToSite(ResourceID unit_type, Point site, int32_t build_rate);
    bool ContinueToSite();
    void FinishUnit();
    void ComputeReach(UnitInfo* unit);
    int32_t CountDefenders(int32_t* anti_air = nullptr) const;
    int32_t CountInProduction(bool combat, bool anti_air, bool scout, bool surveyor = false,
                              bool long_range = false) const;
    bool GetThreatAnchor(Point& anchor, Point& origin, bool& enemy_known) const;
    /// A free cell near the anchor for the unit's post; a chase goes for the enemy, a post keeps out of an attacker's
    /// reach.
    bool FindPost(UnitInfo* unit, Point anchor, Point& post, bool chase = false) const;
    bool IsDefender(UnitInfo* unit) const;
    int32_t ScriptDefender(UnitInfo* unit);
    int32_t ScriptToPost(UnitInfo* unit, Point anchor, const char* role);
    int32_t ScriptScanner(UnitInfo* unit);
    int32_t ScriptSurveyor(UnitInfo* unit);
    int32_t ScriptScout(UnitInfo* unit);
    void SpendGold();
    void UpgradeStandingUnits();
    bool IsRaider(UnitInfo* unit) const;
    void AssignRaiders();
    bool FindRaidTarget(Point& target) const;
    int32_t ScriptRaider(UnitInfo* unit);
    int32_t ScriptSupport(UnitInfo* unit);
    void AddRepairOption(UnitInfo* unit);
    bool IsInterceptor(UnitInfo* unit) const;
    void AssignInterceptors();
    bool FindRaider(UnitInfo* unit, Point& at) const;
    /// The Defend group's units nearest an enemy raid answer it, Scouts or not; how many depends on the enemies there.
    bool IsRaidResponder(UnitInfo* unit, Point raider) const;
    /// Moves the unit toward an enemy near the base; 1 when it moves.
    int32_t ChaseRaider(UnitInfo* unit, Point raider, const char* role);
    /// The cell is in reach of an enemy that hit the team on the last turns and outranges the unit.
    bool InAttackerReach(UnitInfo* unit, Point cell) const;
    /// Raw materials pile up: more stored than 3 turns ago, at least 40, nothing that holds the next Eco-sphere back
    /// needs them, no factory is walled in.
    bool HasRawSurplus(const EconomyCounts& counts, const EconomyOutlook& outlook) const;
    int32_t ScriptInterceptor(UnitInfo* unit);
    /// A Scout with a role in a task group: an interceptor or a spotter.
    bool HasScoutRole(UnitInfo* unit) const;
    int32_t ScriptSpotter(UnitInfo* unit);
    /// Where the unit's task group wants its post now.
    bool GetPostAnchor(UnitInfo* unit, Point& anchor) const;
    bool IsPostStale(UnitInfo* unit) const;
    /// A cell where Scouts keep dying without a known cause.
    bool IsScoutDeathZone(Point cell) const;
    int32_t CountAntiAirTurrets() const;
    void ApplyScripted(const Option& option, const char* reason);
    void CheckCommandTriggers();
    bool AskCommand();
    void ApplyCommand(const Option& option);
    nlohmann::ordered_json GetCommandState() const;
    int32_t GetReachCost(Point cell) const;
    const char* GetTeamName() const;

public:
    explicit JevAi(uint16_t team) : NoneAi(team) {}

    bool SetupStrategy() override;
    void BeginTurn() override;
    void LogMineGround() const;
    bool CheckEndTurn() override;
    void SetInfoMapPoint(Point point) override;
    void RemoveUnit(UnitInfo* unit) override;
    void UnitSpotted(UnitInfo* unit) override;
    void UnitAttacked(UnitInfo* target, UnitInfo* attacker) override;
    int32_t GetExploredCells() const override { return m_explored_cells; }
};

#endif /* JEVAI_HPP */
