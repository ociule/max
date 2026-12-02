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

#include "jevai.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <numeric>
#include <set>
#include <tuple>
#include <climits>
#include <cmath>

#include "access.hpp"
#include "ai.hpp"
#include "aiplayer.hpp"
#include "accessmap.hpp"
#include "builder.hpp"
#include "buildmenu.hpp"
#include "cargo.hpp"
#include "game_manager.hpp"
#include "gamestats.hpp"
#include "menu.hpp"
#include "researchmenu.hpp"
#include "settings.hpp"
#include "path.hpp"
#include "production_manager.hpp"
#include "remote.hpp"
#include "resource_manager.hpp"
#include "survey.hpp"
#include "task.hpp"
#include "teamunits.hpp"
#include "ticktimer.hpp"
#include "units_manager.hpp"

using json = nlohmann::ordered_json;

/// Jev questions asked for one unit in one turn at most.
static constexpr int32_t JevAi_MaxPicksPerUnit = 4;

/// The stock from which open places of the Defend group are filled without a question, and from which an idle Heavy Vehicle
/// Plant opens one (bundle 133).
static constexpr int32_t JevAi_PlaceScriptStock = 80;
static constexpr int32_t JevAi_IdlePlantStock = 60;

/// Jev questions asked in one turn at most, for the whole team.
static constexpr int32_t JevAi_MaxQuestionsPerTurn = 80;

/// Milliseconds to wait for an answer before the unit stays where it is.
static constexpr uint64_t JevAi_AnswerTimeout = 15000;

/// Milliseconds to wait for a move, a build start or a release to finish.
static constexpr uint64_t JevAi_UnitTimeout = 30000;
/// Scouts lost before Scout production stops being scripted (mock m-b9-w3: the screen was lost and replaced 13 times).
static constexpr int32_t JevAi_ScriptedScoutLosses = 3;
/// Scanners lost before the long range spotter is no longer replaced without end.
static constexpr int32_t JevAi_ScannerLosses = 4;
/// Scouts lost before Scouts are no longer offered at all (the user: they may still be useful, 24).
static constexpr int32_t JevAi_OfferedScoutLosses = 24;
/// Unexplained Scout losses within this many cells that make an area Scouts avoid (the user: 3).
static constexpr int32_t JevAi_ScoutDeathZoneLosses = 3;
static constexpr int32_t JevAi_ScoutDeathZoneRadius = 6;

/// Turns a builder keeps walking to a chosen building site.
static constexpr int32_t JevAi_SiteWalkTurns = 3;

/// Anti Aircraft turrets built without a question once enemy aircraft are seen (the user, 2026-11-13: an aircraft
/// sighting is the signal for air defense; j7-groups4: offered as one option among many, two were built in 8 games)
/// Up to 10: every Eco-sphere under two of them, every other building worth protecting under one (j15-b14-long200: 4
/// to 6 Ground Attack Planes struck in one turn, one turret shot down 14 planes in 3 games)
static constexpr int32_t JevAi_MaxAntiAirTurrets = 10;
static constexpr int32_t JevAi_MaxRadars = 4;
/// Radars over the base's defenses beyond JevAi_MaxRadars: turrets see 4 cells and fire 6 to 11.
static constexpr int32_t JevAi_SpotterRadars = 4;
/// Eco-spheres before the army comes first: the objective's 3 (DEFENSE-LOOP-PLAN.md, pass rule).
static constexpr int32_t JevAi_EcoSpheresBeforeArmy = 3;

/// Air defense before any plane is seen: two Anti Aircraft turrets over the Eco-spheres from this turn on; 0 turns it
/// off (the user, 2026-11-15, "ok go" to the proposal; j14/j15-long200: planes in all 6 games on turns 80 to 100, in
/// 3 the first plane seen struck that turn or the next)
static constexpr int32_t JevAi_EarlyAntiAirTurn = 70;
static constexpr int32_t JevAi_EarlyAntiAirTurrets = 3;

/// Engineers kept: they build the air defense and lay the connectors (the user, 2026-11-15: Light Vehicle Plants are
/// cheap, Jev could have several Engineers; j15-b14-long200: 2 or 3, one walking to a Radar 9 turns away when the
/// first plane was seen)
static constexpr int32_t JevAi_Engineers = 4;
static constexpr int32_t JevAi_EngineersWorkWaits = 6;
static constexpr int32_t JevAi_EngineerLosses = 12;

/// Scouts of the Defend group that chase raiders once enemy units are seen (the user, 2026-11-13: the first enemy
/// units are mostly Scouts, own Scouts answer them; j7-groups4: 95 of 226 enemy hits landed on unarmed units)
static constexpr int32_t JevAi_Interceptors = 2;

/// Cells around a builder searched for building sites.
static constexpr int32_t JevAi_SiteSearchRadius = 6;

/// Base lanes: blocks of 4 by 4 cells, two by two buildings, with a lane one cell wide between them (the user,
/// 2026-11-14: one solid block makes it hard to move defenders between threat axes).
static constexpr int32_t JevAi_LanePitch = 5;

static const char* const JevAi_DirectionNames[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};

static const char* const JevAi_ConstructionInstructions =
    "You manage construction for your team in M.A.X., a turn-based strategy game on a map of square cells. Military "
    "units are commanded separately; your job is the economy and production that feed them. The game ends at a turn "
    "limit: the team with the most points wins, a tie goes to the team with the most valuable units and buildings, "
    "and a team with no Constructor and no factory is eliminated. Each working Eco-sphere scores 1 point every turn, "
    "so Eco-spheres built early score the most. Choose what this unit does now. Rules, most important first: 1. If "
    "your team has no factory, building one comes first; the Heavy "
    "Vehicle Plant is the only factory that makes tanks and other strong combat units, and new Constructors. 2. A "
    "building that needs power does not work while the base has no spare power; Engineers build Power Generators "
    "quickly, so start the factory and let an Engineer add power. 3. Keep builders out of danger. If your team has "
    "only one Constructor and no factory, losing it loses the game. 4. Put mining stations on surveyed resources to "
    "raise income; surveyors find those resources near the base. 5. Builders use the raw materials they carry; refill "
    "at the base when they carry too little. 6. Once a factory is started, build a Habitat for workers and then "
    "Eco-spheres, with Power Generators for them. Buildings that touch your base join it and share its materials, "
    "power and workers.";

static const char* const JevAi_FactoryInstructions =
    "You manage production for your team in M.A.X., a turn-based strategy game. Military units are commanded "
    "separately; you choose what this factory produces next, or nothing. A unit takes the given number of turns and "
    "uses raw materials from your base every turn while it is being built. Rules, most important first: 1. If your "
    "team has only one Constructor, produce another one first when this factory can, so that losing a builder does "
    "not lose the game. 2. Then produce combat units that fight ground units, a mix of strong and long range ones. 3. "
    "Produce nothing only when the base cannot afford anything useful.";

static const char* const JevAi_CommandInstructions =
    "You command the military of your team in M.A.X., a turn-based strategy game. You set the size of your task "
    "groups; the game moves their units, and factories produce combat units only to fill open places in a group. The "
    "Defend group holds posts on the way enemies come to your base, on sentry; the Scout group searches for the enemy "
    "base and watches the way in. Every combat unit costs raw materials that Eco-spheres, mines and power also need, "
    "and Eco-spheres score the points that win. You are asked only when something changed; the plan stands unless "
    "that calls for a different one. Choose one change, or keep the plan.";

static const char* const JevAi_MilitaryInstructions =
    "You command one military or support unit of your team in M.A.X., a turn-based strategy game on a map of square "
    "cells. Construction is managed separately; your job is to find and destroy the enemy while keeping your base "
    "and your builders safe. Choose this unit's action now. Rules, most important first: 1. Attack enemies you can "
    "damage, above all ones that can be destroyed this turn or cannot shoot back. 2. If enemies are near your base, "
    "your Eco-spheres or your builders, move between them or attack them; the enemy goes for the team with the most "
    "points. 3. Do not move where the danger is higher than this unit's "
    "hits unless it can destroy the enemy there. 4. Otherwise explore to find the enemy: fast units go far, slow "
    "units stay within a few cells of the base until enemies are found.";

static bool JevAi_IsInsideMap(Point point) {
    return point.x >= 0 && point.y >= 0 && point.x < ResourceManager_MapSize.x && point.y < ResourceManager_MapSize.y;
}

static std::string JevAi_GetTypeName(ResourceID unit_type) {
    return std::string(ResourceManager_GetUnit(unit_type).GetSingularName());
}

static std::string JevAi_GetUnitName(UnitInfo* unit) { return JevAi_GetTypeName(unit->GetUnitType()); }

static std::string JevAi_FormatPoint(Point point) {
    return "[" + std::to_string(point.x + 1) + "," + std::to_string(point.y + 1) + "]";
}

/// A map cell as the player sees it, counted from 1.
static nlohmann::ordered_json JevAi_PointData(Point point) { return {point.x + 1, point.y + 1}; }

static int32_t JevAi_GetDistance(Point a, Point b) {
    return static_cast<int32_t>(SDL_sqrt(Access_GetSquaredDistance(a, b)));
}

/// What the builder pays, and the turns it takes, to build `unit_type` at the fastest rate `storage` pays for, as
/// UnitInfo::GetTurnsToBuild counts it for the cargo it carries (bundle 50: a Constructor with 56 raw materials builds
/// a 12-turn mine in 5 turns, x4 then x2; at x1 it takes 12 turns for 24).
static int32_t JevAi_GetFastestBuildCost(UnitInfo* builder, ResourceID unit_type, int32_t storage, int32_t* turns_out) {
    int32_t turns = UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[builder->team], unit_type)->GetAttribute(ATTRIB_TURNS);
    int32_t cost = 0;

    *turns_out = 0;

    while (turns > 0) {
        const int32_t rate = std::min(4, BuildMenu_GetMaxPossibleBuildRate(builder->GetUnitType(), turns, storage));
        const int32_t step = Cargo_GetRawConsumptionRate(builder->GetUnitType(), rate);

        cost += step;
        storage -= step;
        turns -= rate;
        ++*turns_out;
    }

    return cost;
}

/// Within `range` as the game measures it: the squared distance, not rounded down (bundle 49: a turret 3 across and 3
/// down from a building, 4.24 away, counted as 4 and covering it; a plane on the far side was 8.2 from the turret).
static bool JevAi_InReach(Point a, Point b, int32_t range) {
    return Access_GetSquaredDistance(a, b) <= range * range;
}

/// The cell `cells` steps from `from` toward `toward`, no farther than `toward`.
static Point JevAi_Ahead(Point from, Point toward, int32_t cells);

/// Surveyor laps: 1, 5, 9, ... 33 cells from the survey center; the first six (out to 21) before the outer ones.
static constexpr int32_t JevAi_SurveyLaps = 9;
static constexpr int32_t JevAi_SurveyCoreLaps = 6;

/// Every cell of a building site must be free, not only the top left one.
static bool JevAi_IsSiteFree(uint16_t team, ResourceID unit_type, Point site, UnitInfo* builder = nullptr) {
    const int32_t size = (ResourceManager_GetUnit(unit_type).GetFlags() & BUILDING) ? 2 : 1;

    for (int32_t x = site.x; x < site.x + size; ++x) {
        for (int32_t y = site.y; y < site.y + size; ++y) {
            if (!Access_IsAccessible(unit_type, team, x, y, AccessModifier_EnemySameClassBlocks)) {
                return false;
            }
            // A stationary builder can otherwise be sent to a site occupied by an idle friendly unit forever.
            // Roads and connectors remain passable; the builder itself may stand inside its building footprint.
            if (builder && unit_type != CNCT_4W && unit_type != ROAD) {
                UnitInfo* occupant = Access_GetTeamUnit(x, y, team, MOBILE_LAND_UNIT);
                if (occupant && occupant != builder) {
                    return false;
                }
            }
        }
    }

    return true;
}

/// Turns until the game ends, or -1 if it has no turn limit.
static int32_t JevAi_GetTurnsLeft() {
    if (ini_setting_victory_type != VICTORY_TYPE_DURATION) {
        return -1;
    }

    return std::max(0, ini_setting_victory_limit - static_cast<int32_t>(GameManager_TurnCounter));
}

static bool JevAi_IsFactory(ResourceID unit_type) {
    return unit_type == LIGHTPLT || unit_type == LANDPLT || unit_type == SHIPYARD || unit_type == AIRPLT ||
           unit_type == TRAINHAL;
}

static bool JevAi_IsBuilder(ResourceID unit_type) { return unit_type == CONSTRCT || unit_type == ENGINEER; }

/// Builders and surveyors answer construction questions, all other mobile units military ones.
static bool JevAi_IsConstructionUnit(ResourceID unit_type) {
    return JevAi_IsBuilder(unit_type) || unit_type == SURVEYOR;
}

/// Units that fight ground units. Scouts are left out, they are for seeing.
static bool JevAi_IsGroundCombatUnit(uint16_t team, ResourceID unit_type) {
    return unit_type != SCOUT &&
           UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[team], unit_type)->GetAttribute(ATTRIB_ATTACK) >
               0 &&
           Access_IsValidAttackTargetType(unit_type, TANK);
}

/// A ground combat unit that outranges a Tank: Assault Gun, Rocket Launcher, Missile Crawler.
static bool JevAi_IsLongRange(uint16_t team, ResourceID unit_type) {
    return JevAi_IsGroundCombatUnit(team, unit_type) &&
           UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[team], unit_type)->GetAttribute(ATTRIB_RANGE) >
               UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[team], TANK)->GetAttribute(ATTRIB_RANGE);
}

static int32_t JevAi_GetSize(ResourceID unit_type) {
    return (ResourceManager_GetUnit(unit_type).GetFlags() & BUILDING) ? 2 : 1;
}

/// What a unit type is for, in a few words.
static std::string JevAi_DescribePurpose(uint16_t team, ResourceID unit_type) {
    if (JevAi_IsFactory(unit_type)) {
        std::string combat;
        std::string other;
        bool makes_constructors = false;

        for (const ResourceID product : Builder_GetBuildableUnits(team, unit_type)) {
            std::string& names = JevAi_IsGroundCombatUnit(team, product) ? combat : other;

            names += (names.empty() ? "" : ", ") + JevAi_GetTypeName(product);
            makes_constructors |= product == CONSTRCT;
        }

        std::string result = "factory; ";

        result += combat.empty() ? "it makes no combat units that fight ground units"
                                 : "combat units against ground: " + combat;

        if (!other.empty()) {
            result += "; other units: " + other;
        }

        if (makes_constructors) {
            result += "; the only factory that makes new Constructors";
        }

        return result + ";";
    }

    switch (unit_type) {
        case MININGST:
            return "mines raw materials, fuel and gold from the resources under it, the base's only income;";
        case POWGEN:
            return "small power plant, most buildings need power to work;";
        case POWERSTN:
            return "large power plant for a big base;";
        case CNCT_4W:
            return "connector, joins separate buildings into one base;";
        case ADUMP:
            return "extra storage for raw materials, only useful when storage is full;";
        case FDUMP:
            return "extra storage for fuel, only useful when storage is full;";
        case GOLDSM:
            return "extra storage for gold;";
        case HABITAT:
            return "dwelling, gives workers to training halls, research centres and eco-spheres;";
        case RESEARCH:
            return "research centre, slowly upgrades units, needs workers;";
        case COMMTWR:
            return "Gold Refinery, turns 5 mined gold per turn into credits that buy upgrades for your units;";
        case GREENHSE:
            return "Eco-sphere, scores 1 point every turn while it works, points decide the game;";
        case DEPOT:
            return "repairs and reloads land units next to it;";
        case HANGAR:
            return "repairs and reloads aircraft;";
        case DOCK:
            return "repairs and reloads ships;";
        case BARRACKS:
            return "repairs and reloads infantry;";
        case RADAR:
            return "radar, sees enemies far away;";
        case GUNTURRT:
        case ARTYTRRT:
        case ANTIAIR:
        case ANTIMSSL:
            return "fixed defense turret;";
        case ROAD:
            return "road, units move faster on it;";
        case BRIDGE:
            return "bridge, lets land units cross water;";
        case WTRPLTFM:
            return "platform for building on water;";
        case LANDPAD:
            return "landing pad for aircraft;";
        case BLOCK:
            return "concrete wall that blocks movement;";
        case CONSTRCT:
            return "builds large buildings: factories, mining stations, power plants;";
        case ENGINEER:
            return "builds small buildings: power generators, connectors, turrets, roads;";
        case SURVEYOR:
            return "finds resources for mining stations;";
        case SCOUT:
            return "fast scout that sees far;";
        case TANK:
            return "main battle tank;";
        case ARTILLRY:
            return "artillery, long range against ground;";
        case ROCKTLCH:
            return "rocket launcher, long range against ground;";
        case MISSLLCH:
            return "missile launcher, very long range;";
        case SP_FLAK:
            return "mobile anti-aircraft, only shoots aircraft;";
        case MINELAYR:
            return "lays mines;";
        case SCANNER:
            return "mobile radar;";
        case SPLYTRCK:
            return "supply truck, reloads units;";
        case REPAIR:
            return "repair unit;";
        case FUELTRCK:
            return "fuel truck;";
        case GOLDTRCK:
            return "gold truck;";
        case BULLDOZR:
            return "clears rubble;";
        case INFANTRY:
            return "infantry;";
        case COMMANDO:
            return "infiltrator, steals or disables enemy units;";
        default:
            return "";
    }
}

/// A short description of what a unit type is for.
static std::string JevAi_DescribeType(uint16_t team, ResourceID unit_type) {
    UnitValues* values = UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[team], unit_type);
    std::string result;

    if (values->GetAttribute(ATTRIB_ATTACK) > 0) {
        result += "attack " + std::to_string(values->GetAttribute(ATTRIB_ATTACK)) + ", range " +
                  std::to_string(values->GetAttribute(ATTRIB_RANGE)) + ", ";
    }

    result += "hits " + std::to_string(values->GetAttribute(ATTRIB_HITS)) + ", armor " +
              std::to_string(values->GetAttribute(ATTRIB_ARMOR));

    if (values->GetAttribute(ATTRIB_SPEED) > 0) {
        result += ", speed " + std::to_string(values->GetAttribute(ATTRIB_SPEED));
    }

    return result;
}

/// The engine name of a unit type, a stable key for the prompt templates.
static const char* JevAi_GetTypeKey(ResourceID unit_type) {
    switch (unit_type) {
        case MININGST:
            return "MININGST";
        case POWGEN:
            return "POWGEN";
        case POWERSTN:
            return "POWERSTN";
        case CNCT_4W:
            return "CNCT_4W";
        case ADUMP:
            return "ADUMP";
        case FDUMP:
            return "FDUMP";
        case GOLDSM:
            return "GOLDSM";
        case HABITAT:
            return "HABITAT";
        case RESEARCH:
            return "RESEARCH";
        case COMMTWR:
            return "COMMTWR";
        case GREENHSE:
            return "GREENHSE";
        case DEPOT:
            return "DEPOT";
        case HANGAR:
            return "HANGAR";
        case DOCK:
            return "DOCK";
        case BARRACKS:
            return "BARRACKS";
        case RADAR:
            return "RADAR";
        case GUNTURRT:
            return "GUNTURRT";
        case ARTYTRRT:
            return "ARTYTRRT";
        case ANTIAIR:
            return "ANTIAIR";
        case ANTIMSSL:
            return "ANTIMSSL";
        case ROAD:
            return "ROAD";
        case BRIDGE:
            return "BRIDGE";
        case WTRPLTFM:
            return "WTRPLTFM";
        case LANDPAD:
            return "LANDPAD";
        case BLOCK:
            return "BLOCK";
        case CONSTRCT:
            return "CONSTRCT";
        case ENGINEER:
            return "ENGINEER";
        case SURVEYOR:
            return "SURVEYOR";
        case SCOUT:
            return "SCOUT";
        case TANK:
            return "TANK";
        case ARTILLRY:
            return "ARTILLRY";
        case ROCKTLCH:
            return "ROCKTLCH";
        case MISSLLCH:
            return "MISSLLCH";
        case SP_FLAK:
            return "SP_FLAK";
        case MINELAYR:
            return "MINELAYR";
        case SCANNER:
            return "SCANNER";
        case SPLYTRCK:
            return "SPLYTRCK";
        case REPAIR:
            return "REPAIR";
        case FUELTRCK:
            return "FUELTRCK";
        case GOLDTRCK:
            return "GOLDTRCK";
        case BULLDOZR:
            return "BULLDOZR";
        case INFANTRY:
            return "INFANTRY";
        case COMMANDO:
            return "COMMANDO";
        case LIGHTPLT:
            return "LIGHTPLT";
        case LANDPLT:
            return "LANDPLT";
        case SHIPYARD:
            return "SHIPYARD";
        case AIRPLT:
            return "AIRPLT";
        case TRAINHAL:
            return "TRAINHAL";
        default:
            return "";
    }
}

/// What a unit type is for, as data: its name, and for a factory what it makes.
static nlohmann::ordered_json JevAi_PurposeData(uint16_t team, ResourceID unit_type) {
    nlohmann::ordered_json result = {{"type", JevAi_GetTypeName(unit_type)}, {"key", JevAi_GetTypeKey(unit_type)}};

    if (JevAi_IsFactory(unit_type)) {
        nlohmann::ordered_json combat = nlohmann::ordered_json::array();
        nlohmann::ordered_json other = nlohmann::ordered_json::array();

        for (const ResourceID product : Builder_GetBuildableUnits(team, unit_type)) {
            (JevAi_IsGroundCombatUnit(team, product) ? combat : other).push_back(JevAi_GetTypeName(product));
        }

        result["factory"] = {{"combat", combat}, {"other", other}};
    }

    return result;
}

/// A unit type's attack, range, hits, armor and speed.
static nlohmann::ordered_json JevAi_StatsData(uint16_t team, ResourceID unit_type) {
    UnitValues* values = UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[team], unit_type);
    nlohmann::ordered_json result = nlohmann::ordered_json::object();

    if (values->GetAttribute(ATTRIB_ATTACK) > 0) {
        result["attack"] = values->GetAttribute(ATTRIB_ATTACK);
        result["range"] = values->GetAttribute(ATTRIB_RANGE);
    }

    result["hits"] = values->GetAttribute(ATTRIB_HITS);
    result["armor"] = values->GetAttribute(ATTRIB_ARMOR);

    if (values->GetAttribute(ATTRIB_SPEED) > 0) {
        result["speed"] = values->GetAttribute(ATTRIB_SPEED);
    }

    return result;
}

const char* JevAi::GetTeamName() const {
    static const char* const team_names[PLAYER_TEAM_MAX - 1] = {"red", "green", "blue", "gray"};

    return team_names[m_team];
}

bool JevAi::IsExplored(Point point) const {
    return !m_explored.empty() && m_explored[point.x * ResourceManager_MapSize.y + point.y];
}

int32_t JevAi::CountUnexplored(Point center, int32_t scan) const {
    int32_t result = 0;
    Point point;

    for (point.x = center.x - scan; point.x <= center.x + scan; ++point.x) {
        for (point.y = center.y - scan; point.y <= center.y + scan; ++point.y) {
            if (JevAi_IsInsideMap(point) && Access_GetSquaredDistance(point, center) <= scan * scan &&
                !IsExplored(point)) {
                ++result;
            }
        }
    }

    return result;
}

int32_t JevAi::GetDistanceToUnexplored(Point point) const {
    int32_t nearest = INT32_MAX;
    Point cell;

    for (cell.x = 0; cell.x < ResourceManager_MapSize.x; ++cell.x) {
        for (cell.y = 0; cell.y < ResourceManager_MapSize.y; ++cell.y) {
            if (!IsExplored(cell)) {
                nearest = std::min(nearest, Access_GetSquaredDistance(point, cell));
            }
        }
    }

    return (nearest == INT32_MAX) ? -1 : static_cast<int32_t>(SDL_sqrt(nearest));
}

int32_t JevAi::GetDanger(UnitInfo* unit, Point point, int32_t* nearest_enemy) const {
    int32_t danger = 0;
    int32_t nearest = INT32_MAX;

    for (auto* list : {&UnitsManager_MobileLandSeaUnits, &UnitsManager_MobileAirUnits, &UnitsManager_StationaryUnits}) {
        for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
            UnitInfo& enemy = *it;

            if (enemy.team != m_team && enemy.hits > 0 && enemy.IsVisibleToTeam(m_team) &&
                enemy.GetBaseValues()->GetAttribute(ATTRIB_ATTACK) > 0) {
                const int32_t distance = Access_GetSquaredDistance(point, Point(enemy.grid_x, enemy.grid_y));

                nearest = std::min(nearest, distance);

                if (Access_IsValidAttackTargetType(enemy.GetUnitType(), unit->GetUnitType())) {
                    const int32_t range = enemy.GetBaseValues()->GetAttribute(ATTRIB_RANGE);

                    if (distance <= range * range) {
                        danger += enemy.GetBaseValues()->GetAttribute(ATTRIB_ATTACK);
                    }
                }
            }
        }
    }

    if (nearest_enemy) {
        *nearest_enemy = (nearest == INT32_MAX) ? -1 : static_cast<int32_t>(SDL_sqrt(nearest));
    }

    return danger;
}

bool JevAi::InMobileThreatReach(UnitInfo* unit, Point point) const {
    // a visible enemy ground or sea unit that reaches the cell this turn, moving first: its speed and its range
    // (2026-11-16, jd28-200: 26 Surveyors killed by Scouts, 12 by Assault Guns; GetDanger counts the range only)
    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End(); it != it_end;
         ++it) {
        UnitInfo& enemy = *it;

        if (enemy.team == m_team || enemy.hits == 0 || !enemy.IsVisibleToTeam(m_team) ||
            enemy.GetBaseValues()->GetAttribute(ATTRIB_ATTACK) == 0 ||
            !Access_IsValidAttackTargetType(enemy.GetUnitType(), unit->GetUnitType())) {
            continue;
        }

        // range and half the speed (Fable's second review: range and the whole speed, about 15 cells for a Scout,
        // left Surveyors standing for 21 to 322 turns a game after turn 40, unable to walk out of it)
        const int32_t reach = enemy.GetBaseValues()->GetAttribute(ATTRIB_RANGE) +
                              enemy.GetBaseValues()->GetAttribute(ATTRIB_SPEED) / 2;

        if (Access_GetSquaredDistance(point, Point(enemy.grid_x, enemy.grid_y)) <= reach * reach) {
            return true;
        }
    }

    return false;
}

int32_t JevAi::CountOwnUnits(ResourceID unit_type) const {
    int32_t result = 0;

    for (auto* list : {&UnitsManager_MobileLandSeaUnits, &UnitsManager_MobileAirUnits, &UnitsManager_StationaryUnits}) {
        for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
            if ((*it).team == m_team && (*it).GetUnitType() == unit_type && (*it).hits > 0) {
                ++result;
            }
        }
    }

    return result;
}

bool JevAi::HasOrBuilds(ResourceID unit_type) const {
    if (CountOwnUnits(unit_type) > 0) {
        return true;
    }

    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        // a builder leaving a finished building still has the build order, with an empty build list
        if ((*it).team == m_team && (*it).hits > 0 && JevAi_IsBuilder((*it).GetUnitType()) &&
            (*it).GetOrder() == ORDER_BUILD && (*it).GetBuildList().GetCount() > 0 &&
            (*it).GetConstructedUnitType() == unit_type) {
            return true;
        }
    }

    // ordered this turn: a builder's order can take a moment to show (j13-bundle13 world 3: two Constructors were sent
    // to build a Light Vehicle Plant on turn 46, and the team got two)
    if (std::find(m_turn_ordered.begin(), m_turn_ordered.end(), unit_type) != m_turn_ordered.end()) {
        return true;
    }

    return std::any_of(m_sites.begin(), m_sites.end(),
                       [unit_type](const Site& site) { return site.unit_type == unit_type; });
}

bool JevAi::GetBasePosition(Point& position) const {
    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        if ((*it).team == m_team && (*it).hits > 0 && (*it).GetComplex() && ((*it).flags & BUILDING)) {
            position = Point((*it).grid_x, (*it).grid_y);

            return true;
        }
    }

    return false;
}

Complex* JevAi::GetEconomyComplex() const {
    // the base is the network of the oldest standing mine, which grew from the start (the user, 2026-11-13: the
    // oldest mine, so that the base moves on when the original mine is destroyed); unit ids only count up. Not the
    // network with the most mines (j7-groups4 w0 r2: three mines joined to a detached group of Gun Turrets
    // outnumbered the base's mines and had no power for 43 turns). Without a mine, the most generators.
    Complex* oldest = nullptr;
    uint32_t oldest_id = UINT32_MAX;
    Complex* powered = nullptr;
    int32_t most_generators = -1;
    std::vector<Complex*> seen;

    for (auto it = UnitsManager_StationaryUnits.Begin(), end = UnitsManager_StationaryUnits.End(); it != end; ++it) {
        Complex* complex = (*it).GetComplex();

        if ((*it).team != m_team || (*it).hits == 0 || !complex) {
            continue;
        }

        if ((*it).GetUnitType() == MININGST && (*it).GetOrder() != ORDER_BUILD && (*it).GetOrder() != ORDER_IDLE &&
            (*it).GetId() < oldest_id) {
            oldest_id = (*it).GetId();
            oldest = complex;
        }

        if (std::find(seen.begin(), seen.end(), complex) != seen.end()) {
            continue;
        }

        seen.push_back(complex);

        int32_t generators = 0;

        for (auto other = UnitsManager_StationaryUnits.Begin(); other != end; ++other) {
            generators += (*other).team == m_team && (*other).hits > 0 && (*other).GetComplex() == complex &&
                          ((*other).GetUnitType() == POWGEN || (*other).GetUnitType() == POWERSTN);
        }

        if (generators > most_generators) {
            most_generators = generators;
            powered = complex;
        }
    }

    return oldest ? oldest : powered;
}

int32_t JevAi::GetDistanceToOwnBuilder(Point point) const {
    int32_t nearest = -1;

    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        if ((*it).team == m_team && (*it).hits > 0 && JevAi_IsBuilder((*it).GetUnitType())) {
            const int32_t distance = JevAi_GetDistance(point, Point((*it).grid_x, (*it).grid_y));

            if (nearest < 0 || distance < nearest) {
                nearest = distance;
            }
        }
    }

    return nearest;
}

bool JevAi::TouchesBase(ResourceID unit_type, Point site) const {
    // the base is the powered network, not a detached group of turrets or mines
    const int32_t size = JevAi_GetSize(unit_type);
    Complex* base = GetEconomyComplex();

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        if ((*it).team == m_team && (*it).GetComplex() && (*it).hits > 0 && (!base || (*it).GetComplex() == base)) {
            Rect bounds;

            (*it).GetBounds(&bounds);

            // buildings connect along an edge, touching corners do not connect
            const bool overlaps_x = site.x < bounds.lrx && site.x + size > bounds.ulx;
            const bool overlaps_y = site.y < bounds.lry && site.y + size > bounds.uly;
            const bool touches_x = site.x + size == bounds.ulx || site.x == bounds.lrx;
            const bool touches_y = site.y + size == bounds.uly || site.y == bounds.lry;

            if ((touches_x && overlaps_y) || (touches_y && overlaps_x)) {
                return true;
            }
        }
    }

    return false;
}

/// The cells around a building or site, where units leave it.
static std::vector<Point> JevAi_GetOutline(Point corner, int32_t size) {
    std::vector<Point> cells;

    for (int32_t x = corner.x - 1; x <= corner.x + size; ++x) {
        for (int32_t y = corner.y - 1; y <= corner.y + size; ++y) {
            const bool inside = x >= corner.x && x < corner.x + size && y >= corner.y && y < corner.y + size;

            if (!inside && JevAi_IsInsideMap(Point(x, y))) {
                cells.push_back(Point(x, y));
            }
        }
    }

    return cells;
}

/// Free for a land unit to stand on, counting own units as able to move away.
static bool JevAi_IsOpenCell(uint16_t team, Point cell) {
    return Access_IsAccessible(TANK, team, cell.x, cell.y, AccessModifier_EnemySameClassBlocks);
}

bool JevAi::IsFactoryExit(Point cell) const {
    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        if ((*it).team == m_team && (*it).hits > 0 && JevAi_IsFactory((*it).GetUnitType())) {
            const Point corner((*it).grid_x, (*it).grid_y);

            if (cell.x >= corner.x - 1 && cell.x <= corner.x + 2 && cell.y >= corner.y - 1 && cell.y <= corner.y + 2) {
                return true;
            }
        }
    }

    // a factory being built has its exits too (j10-bundle10 world 9: Radars and Gun Turrets placed around a Heavy
    // Vehicle Plant under construction walled it in from turn 69 to 100)
    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        if ((*it).team == m_team && (*it).hits > 0 && (*it).GetOrder() == ORDER_BUILD &&
            (*it).GetBuildList().GetCount() > 0 && JevAi_IsFactory((*it).GetConstructedUnitType())) {
            const Point corner((*it).move_to_grid_x, (*it).move_to_grid_y);

            if (cell.x >= corner.x - 1 && cell.x <= corner.x + 2 && cell.y >= corner.y - 1 && cell.y <= corner.y + 2) {
                return true;
            }
        }
    }

    return false;
}

bool JevAi::LeavesExits(ResourceID unit_type, Point site) const {
    // a finished unit leaves to a free cell next to its factory or building site; never take the last one
    const int32_t size = JevAi_GetSize(unit_type);

    // land units drive over connectors and roads
    if (unit_type == CNCT_4W || unit_type == ROAD) {
        return true;
    }
    const auto in_site = [site, size](Point cell) {
        return cell.x >= site.x && cell.x < site.x + size && cell.y >= site.y && cell.y < site.y + size;
    };
    // an exit counts when it is free and leads out into open ground, at least 8 cells, not into a closed pocket
    // (j10-bundle10 world 9: a Habitat two cells off a Heavy Vehicle Plant closed the way out between the plant and
    // the shore, two Assault Guns sat on its last exits and its Tank waited from turn 81 to 100)
    const auto count_exits = [this, &in_site](Point corner, int32_t width, bool with_site = true) {
        constexpr size_t open_ground = 8;
        int32_t exits = 0;
        const auto in_parent = [corner, width](Point cell) {
            return cell.x >= corner.x && cell.x < corner.x + width && cell.y >= corner.y && cell.y < corner.y + width;
        };

        for (const Point cell : JevAi_GetOutline(corner, width)) {
            if (!JevAi_IsInsideMap(cell) || (with_site && in_site(cell)) || !JevAi_IsOpenCell(m_team, cell)) {
                continue;
            }

            std::vector<Point> reached{cell};

            for (size_t i = 0; i < reached.size() && reached.size() < open_ground; ++i) {
                for (const Point next : JevAi_GetOutline(reached[i], 1)) {
                    if (JevAi_IsInsideMap(next) && !(with_site && in_site(next)) && !in_parent(next) &&
                        std::find(reached.begin(), reached.end(), next) == reached.end() &&
                        JevAi_IsOpenCell(m_team, next)) {
                        reached.push_back(next);
                    }
                }
            }

            exits += reached.size() >= open_ground;
        }

        return exits;
    };

    // the builder steps out of the finished building
    if (count_exits(site, size) == 0) {
        return false;
    }

    // an own unit standing near the site keeps its way out into open ground (jb17-long200 world 9: a Constructor at
    // [76,42] walled in by a Power Station, a Missile Launcher, an Eco-sphere and two Mining Stations from turn 44,
    // 14 sites given up). Builders at work stand on their own site and step out of it, checked below.
    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        const Point at((*it).grid_x, (*it).grid_y);

        if ((*it).team != m_team || (*it).hits == 0 || !((*it).flags & MOBILE_LAND_UNIT) ||
            (*it).GetOrder() == ORDER_IDLE || (*it).GetOrder() == ORDER_BUILD || in_site(at) ||
            at.x < site.x - 2 || at.x > site.x + size + 1 || at.y < site.y - 2 || at.y > site.y + size + 1) {
            continue;
        }

        if (count_exits(at, 1) == 0 && count_exits(at, 1, false) > 0) {
            return false;
        }
    }

    // factories, and buildings being built, whose exits this site would take
    for (auto* list : {&UnitsManager_StationaryUnits, &UnitsManager_MobileLandSeaUnits}) {
        for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
            const bool is_building = (*it).GetOrder() == ORDER_BUILD && !((*it).flags & STATIONARY);
            // a factory being built keeps its two exits as well (j10-bundle10 world 9)
            const bool is_factory =
                JevAi_IsFactory((*it).GetUnitType()) ||
                (is_building && (*it).GetBuildList().GetCount() > 0 && JevAi_IsFactory((*it).GetConstructedUnitType()));

            if ((*it).team != m_team || (*it).hits == 0 || (!is_factory && !is_building)) {
                continue;
            }

            Rect bounds;

            (*it).GetBounds(&bounds);

            // a building being built: its site, from its top left cell (StartBuilding sets move_to)
            const bool site_known = is_building && (*it).GetBuildList().GetCount() > 0;
            const Point corner = site_known ? Point((*it).move_to_grid_x, (*it).move_to_grid_y)
                                            : Point(bounds.ulx, bounds.uly);
            const int32_t width = site_known ? JevAi_GetSize((*it).GetConstructedUnitType())
                                             : std::max(1, bounds.lrx - bounds.ulx);
            const auto outline = JevAi_GetOutline(corner, width);

            // a factory keeps two exits: a unit parked on one, a refilling builder or a post, does not wall it in
            // (j9b-bundle9b world 9: a Heavy Vehicle Plant held its Assault Gun for 37 turns). A site up to 3 cells
            // off a factory can close the ground its exits lead to.
            const int32_t reach = is_factory ? 4 : 1;
            const bool near = site.x + size - 1 >= corner.x - reach && site.x <= corner.x + width - 1 + reach &&
                              site.y + size - 1 >= corner.y - reach && site.y <= corner.y + width - 1 + reach;

            if (near && (is_factory || std::any_of(outline.begin(), outline.end(), in_site))) {
                const int32_t exits = count_exits(corner, width);

                // only a site that takes an exit away: a factory short of exits already does not stop all building
                // around it
                if (exits < (is_factory ? 2 : 1) && exits < count_exits(corner, width, false)) {
                    return false;
                }
            }
        }
    }

    return true;
}

bool JevAi::ClearExit(UnitInfo* parent) {
    // the exits are only taken by own units: move one of them out of the way, as a human player would
    constexpr int32_t maximum_clears_per_turn = 6;
    const int32_t size = (parent->flags & BUILDING) ? 2 : 1;

    if (m_turn_exit_clears >= maximum_clears_per_turn) {
        return false;
    }

    for (const Point cell : JevAi_GetOutline(Point(parent->grid_x, parent->grid_y), size)) {
        UnitInfo* blocker = Access_GetTeamUnit(cell.x, cell.y, m_team, MOBILE_LAND_UNIT);

        // each unit is moved aside once per turn: a move that failed would only fail again
        if (!blocker || blocker == parent || !Task_IsReadyToTakeOrders(blocker) || blocker->speed == 0 ||
            std::find(m_turn_cleared_units.begin(), m_turn_cleared_units.end(), blocker->GetId()) !=
                m_turn_cleared_units.end()) {
            continue;
        }

        // the cheapest free cell that is no factory exit and that the blocker reaches this turn
        Point best;
        int32_t best_distance = INT32_MAX;

        ComputeReach(blocker);

        for (int32_t x = cell.x - 4; x <= cell.x + 4; ++x) {
            for (int32_t y = cell.y - 4; y <= cell.y + 4; ++y) {
                const Point target(x, y);
                const int32_t distance = GetReachCost(target);

                if (JevAi_IsInsideMap(target) && distance > 0 && distance <= blocker->speed &&
                    distance < best_distance && !IsFactoryExit(target) &&
                    Access_IsAccessible(blocker->GetUnitType(), m_team, x, y, AccessModifier_SameClassBlocks)) {
                    best = target;
                    best_distance = distance;
                }
            }
        }

        if (best_distance == INT32_MAX) {
            continue;
        }

        SDL_Log("Jev %s: %s moves out of the %s's exit to %s.", GetTeamName(), JevAi_GetUnitName(blocker).c_str(),
                JevAi_GetUnitName(parent).c_str(), JevAi_FormatPoint(best).c_str());

        m_unit = blocker;
        m_last_action = Action::MOVE;
        m_move_start = Point(blocker->grid_x, blocker->grid_y);
        blocker->move_to_grid_x = best.x;
        blocker->move_to_grid_y = best.y;

        UnitsManager_SetNewOrder(blocker, ORDER_MOVE, ORDER_STATE_INIT);

        ++m_turn_exit_clears;
        m_turn_cleared_units.push_back(blocker->GetId());
        StartWait();
        m_state = State::WAIT_FOR_UNIT;

        return true;
    }

    return false;
}

/// How much a defense is worth near an own building: what the team would lose with it.
static int32_t JevAi_GetProtectionWeight(ResourceID unit_type) {
    switch (unit_type) {
        case GREENHSE:
            return 4;
        case HABITAT:
        case LANDPLT:
        case LIGHTPLT:
            return 3;
        case MININGST:
            return 2;
        case POWGEN:
        case POWERSTN:
            return 1;
        default:
            return 0;
    }
}

/// What the air defense protects: the buildings above, and the Missile Launchers (bundle 57: a launcher cannot shoot
/// planes and Ground Attack Planes hit it 15 times in one game, fm55-200 w0 s101; none of them was a cover target
/// before, only the Eco-sphere and base buildings were).
static int32_t JevAi_GetAirProtectionWeight(ResourceID unit_type) {
    return unit_type == ANTIMSSL ? 3 : JevAi_GetProtectionWeight(unit_type);
}

static bool JevAi_IsDefense(ResourceID unit_type) {
    return unit_type == GUNTURRT || unit_type == ARTYTRRT || unit_type == ANTIMSSL || unit_type == ANTIAIR;
}

/// A building that works only joined to the base: it takes or gives power or workers, mines or stores raw materials.
static bool JevAi_IsNetworked(ResourceID unit_type) {
    return unit_type == MININGST || unit_type == ADUMP || Cargo_GetPowerConsumptionRate(unit_type) != 0 ||
           Cargo_GetLifeConsumptionRate(unit_type) != 0;
}

nlohmann::ordered_json JevAi::GetDefenseCoverage(ResourceID unit_type, Point site) const {
    const int32_t range =
        UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], unit_type)->GetAttribute(ATTRIB_RANGE);
    nlohmann::ordered_json covers = nlohmann::ordered_json::object();
    int32_t defenses = 0;
    int32_t nearest_enemy = -1;

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        if ((*it).team != m_team || (*it).hits == 0) {
            continue;
        }

        const int32_t distance = JevAi_GetDistance(site, Point((*it).grid_x, (*it).grid_y));

        if (JevAi_GetProtectionWeight((*it).GetUnitType()) > 0 && distance <= range) {
            const std::string name = JevAi_GetUnitName(it->Get());

            covers[name] = covers.value(name, 0) + 1;
        }

        if (JevAi_IsDefense((*it).GetUnitType()) && ((*it).GetUnitType() == ANTIAIR) == (unit_type == ANTIAIR) &&
            distance <= (*it).GetBaseValues()->GetAttribute(ATTRIB_RANGE)) {
            ++defenses;
        }
    }

    for (auto* list : {&UnitsManager_MobileLandSeaUnits, &UnitsManager_StationaryUnits}) {
        for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
            if ((*it).team != m_team && (*it).team != PLAYER_TEAM_ALIEN && (*it).hits > 0 &&
                (*it).IsVisibleToTeam(m_team)) {
                const int32_t distance = JevAi_GetDistance(site, Point((*it).grid_x, (*it).grid_y));

                if (nearest_enemy < 0 || distance < nearest_enemy) {
                    nearest_enemy = distance;
                }
            }
        }
    }

    nlohmann::ordered_json result = {{"range", range}, {"covers", covers}, {"defenses_covering_site", defenses}};
    std::vector<Point> approach;
    Point origin;

    if (GetApproach(approach, origin)) {
        int32_t covered = 0;

        for (const Point cell : approach) {
            covered += JevAi_GetDistance(site, cell) <= range;
        }

        result["approach"] = {
            {"from", JevAi_PointData(origin)}, {"cells", static_cast<int32_t>(approach.size())}, {"covered", covered}};
    }

    if (nearest_enemy >= 0) {
        result["nearest_known_enemy"] = nearest_enemy;
    }

    return result;
}

void JevAi::RememberEnemies() {
    // only what the team sees; units are forgotten after a while, buildings are kept
    constexpr int32_t unit_memory_turns = 15;
    const int32_t turn = GameManager_TurnCounter;

    m_sightings.erase(
        std::remove_if(m_sightings.begin(), m_sightings.end(),
                       [turn](const Sighting& item) { return !item.building && turn - item.turn > unit_memory_turns; }),
        m_sightings.end());
    m_attacks.erase(std::remove_if(m_attacks.begin(), m_attacks.end(),
                                   [turn](const Attack& item) { return turn - item.turn > 5; }),
                    m_attacks.end());
    m_air_attacks.erase(std::remove_if(m_air_attacks.begin(), m_air_attacks.end(),
                                       [turn](const AirAttack& item) { return turn - item.turn > 3; }),
                        m_air_attacks.end());

    // enemy combat units in reach of the base this turn, and how many outrange a Tank
    Point center;
    int32_t extent = 0;
    const bool has_center = GetBaseCenter(center, extent);
    const int32_t tank_range = UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], TANK)->GetAttribute(ATTRIB_RANGE);
    int32_t near_base = 0;
    int32_t outranging = 0;

    // aircraft fly anywhere: they say nothing about the way in, only that air defense is needed
    for (auto it = UnitsManager_MobileAirUnits.Begin(), it_end = UnitsManager_MobileAirUnits.End(); it != it_end; ++it) {
        if ((*it).team != m_team && (*it).team != PLAYER_TEAM_ALIEN && (*it).hits > 0 && (*it).IsVisibleToTeam(m_team)) {
            UnitSpotted(it->Get());

            if ((*it).GetUnitType() == BOMBER) {
                m_enemy_plane_hits = std::max(m_enemy_plane_hits, (*it).GetBaseValues()->GetAttribute(ATTRIB_HITS));
                m_enemy_plane_armor = std::max(m_enemy_plane_armor, (*it).GetBaseValues()->GetAttribute(ATTRIB_ARMOR));
            }
        }
    }

    for (auto* list : {&UnitsManager_MobileLandSeaUnits, &UnitsManager_StationaryUnits}) {
        for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
            if ((*it).team == m_team || (*it).team == PLAYER_TEAM_ALIEN || (*it).hits == 0 ||
                !(*it).IsVisibleToTeam(m_team) || (*it).GetUnitType() == CNCT_4W || (*it).GetUnitType() == ROAD) {
                continue;
            }

            m_enemy_seen = true;
            m_enemy_base_seen = m_enemy_base_seen || ((*it).flags & STATIONARY);

            // an Air Units Plant announces aircraft: air defense takes 6 turns to build (m-aa1: the first Ground
            // Attack Plane came on turn 90 and killed the Engineer on its way to the Anti Aircraft site)
            if ((*it).GetUnitType() == AIRPLT && !m_enemy_air_seen) {
                m_enemy_air_seen = true;

                SDL_Log("Jev %s: enemy Air Units Plant seen at %s: air defense comes first now.", GetTeamName(),
                        JevAi_FormatPoint(Point((*it).grid_x, (*it).grid_y)).c_str());
            }
            // the Defend group answers the first enemy units, not only the enemy base (the user, 2026-11-13)
            m_defend_size = std::max(m_defend_size, 4);

            const Point at((*it).grid_x, (*it).grid_y);
            const bool building = ((*it).flags & STATIONARY) != 0;
            // only weapons that hit ground units count: Jev fights on the ground (j8-bundle8: classic's 7 to 11 Anti
            // Aircraft turrets made every raid target look covered, the Raid group never set out)
            const int32_t range = (*it).GetBaseValues()->GetAttribute(ATTRIB_ATTACK) > 0 &&
                                          Access_IsValidAttackTargetType((*it).GetUnitType(), TANK)
                                      ? (*it).GetBaseValues()->GetAttribute(ATTRIB_RANGE)
                                      : 0;

            if (!building && range > 0) {
                m_enemy_army[(*it).GetId()] = {turn, range > tank_range};
            }

            // the armor of the enemy's Tanks, upgraded as the game goes (bundle 44)
            if ((*it).GetUnitType() == TANK) {
                m_enemy_tank_armor = std::max(m_enemy_tank_armor, (*it).GetBaseValues()->GetAttribute(ATTRIB_ARMOR));
            }

            // range 8 and more: Rocket Launchers, Missile Crawlers, Missile Cruisers; an Assault Gun (6-7) is answered by
            // Jev's own (mock m-b16f-w3: an Assault Gun seen on turn 45 switched the only plant to a 12-turn Missile
            // Crawler on 8 raw a turn; nothing else came out and an Assault Gun destroyed the plant on turn 54)
            if (!building && range >= 8 && !m_enemy_long_range_seen) {
                m_enemy_long_range_seen = true;

                SDL_Log("Jev %s: enemy long range units seen: %s at %s, range %d.", GetTeamName(),
                        JevAi_GetTypeName((*it).GetUnitType()).c_str(), JevAi_FormatPoint(at).c_str(), range);
            }

            if (!building && range > 0 && has_center && JevAi_GetDistance(center, at) <= extent + 15) {
                ++near_base;
                outranging += range > tank_range;
            }
            auto known = std::find_if(m_sightings.begin(), m_sightings.end(),
                                      [at](const Sighting& item) { return item.at == at; });

            if (known != m_sightings.end()) {
                known->turn = turn;
                known->building = known->building || building;
                known->range = std::max(known->range, range);
                known->unit_type = (*it).GetUnitType();

            } else {
                m_sightings.push_back({at, turn, building, range, (*it).GetUnitType()});
            }
        }
    }
    m_threats.push_back({turn, near_base, outranging});

    for (auto item = m_enemy_army.begin(); item != m_enemy_army.end();) {
        item = (turn - item->second.first > 15) ? m_enemy_army.erase(item) : std::next(item);
    }

    if (m_threats.size() > 10) {
        m_threats.erase(m_threats.begin());
    }
}

bool JevAi::GetApproach(std::vector<Point>& cells, Point& origin) const {
    // the way enemies come: from their known base, or else from recent sightings, to this base
    constexpr int32_t approach_length = 10;
    Point base;
    int64_t sum_x = 0;
    int64_t sum_y = 0;
    int32_t count = 0;
    int32_t extent;

    // from the middle of the base, as the defense sites measure (design review 2026-11-15: GetBasePosition is one
    // building and jumps when it dies)
    if (!GetBaseCenter(base, extent) && !GetBasePosition(base)) {
        return false;
    }

    for (const bool buildings : {true, false}) {
        for (const auto& sighting : m_sightings) {
            if (sighting.building == buildings) {
                sum_x += sighting.at.x;
                sum_y += sighting.at.y;
                ++count;
            }
        }

        if (count) {
            break;
        }
    }

    if (count == 0) {
        return false;
    }

    origin = Point(static_cast<int32_t>(sum_x / count), static_cast<int32_t>(sum_y / count));

    const int32_t length = std::max(1, JevAi_GetDistance(base, origin));

    cells.clear();

    for (int32_t step = 1; step <= std::min(length, approach_length); ++step) {
        cells.push_back(
            Point(base.x + (origin.x - base.x) * step / length, base.y + (origin.y - base.y) * step / length));
    }

    return !cells.empty();
}

bool JevAi::FindConnectorPath(Point site, int32_t size, std::vector<Point>& path, int32_t maximum_length) const {
    // the shortest line of connectors, cell to cell along edges, from a site to a building of the base
    constexpr Point steps[4] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    const auto in_site = [site, size](Point cell) {
        return cell.x >= site.x && cell.x < site.x + size && cell.y >= site.y && cell.y < site.y + size;
    };
    // cell, parent, length; a map-sized seen flag: long chains to rich mines search a wide area (bundle 14)
    struct Step {
        Point cell;
        int32_t parent;
        int32_t length;
    };
    std::vector<Step> queue;
    std::vector<bool> seen(ResourceManager_MapSize.x * ResourceManager_MapSize.y, false);
    const auto mark = [&seen](Point cell) {
        const size_t at = ResourceManager_MapSize.x * cell.y + cell.x;
        const bool fresh = !seen[at];

        seen[at] = true;

        return fresh;
    };

    path.clear();

    for (int32_t x = site.x; x < site.x + size; ++x) {
        for (int32_t y = site.y; y < site.y + size; ++y) {
            for (const Point step : steps) {
                const Point cell(x + step.x, y + step.y);

                if (!in_site(cell) && JevAi_IsInsideMap(cell) && mark(cell)) {
                    queue.push_back({cell, -1, 0});
                }
            }
        }
    }

    for (size_t index = 0; index < queue.size(); ++index) {
        const Point cell = queue[index].cell;
        const int32_t length = queue[index].length;

        // a cell a builder gave up is not tried again for a while (j12-bundle12: 22 connector sites given up in 8 games,
        // the building waited for its link)
        if (length >= maximum_length || IsGivenUpSite(cell) ||
            !Access_IsAccessible(CNCT_4W, m_team, cell.x, cell.y, AccessModifier_EnemySameClassBlocks)) {
            continue;
        }

        if (TouchesBase(CNCT_4W, cell)) {
            for (int32_t at = static_cast<int32_t>(index); at >= 0; at = queue[at].parent) {
                path.push_back(queue[at].cell);
            }

            return true;
        }

        for (const Point step : steps) {
            const Point next(cell.x + step.x, cell.y + step.y);

            if (!in_site(next) && JevAi_IsInsideMap(next) && mark(next)) {
                queue.push_back({next, static_cast<int32_t>(index), length + 1});
            }
        }
    }

    return false;
}

bool JevAi::IsGivenUpSite(Point site) const {
    return std::any_of(m_given_up_sites.begin(), m_given_up_sites.end(), [site](const auto& item) {
        return item.first == site && GameManager_TurnCounter - item.second < 10;
    });
}

std::vector<Point> JevAi::GetLinkCells(UnitInfo* builder) const {
    // for each mine waiting for its connectors, the next one to lay, nearest to this builder
    std::vector<Point> cells;

    for (const auto& link : m_links) {
        const Point* next = nullptr;
        int32_t nearest = INT32_MAX;

        for (const Point& cell : link.connectors) {
            const int32_t distance = JevAi_GetDistance(cell, Point(builder->grid_x, builder->grid_y));

            // not a cell another builder walks to: two Engineers sent to one connector, the second gives it up
            // (j18-b16 world 0: 7 connector sites given up on turns 81-87 on the line to the raw 16 mine)
            const bool taken = std::any_of(m_sites.begin(), m_sites.end(), [&cell, builder](const Site& site) {
                return site.site == cell && site.unit_id != builder->GetId();
            });

            if (JevAi_IsSiteFree(m_team, CNCT_4W, cell) && !IsGivenUpSite(cell) && !taken && distance < nearest) {
                next = &cell;
                nearest = distance;
            }
        }

        if (next) {
            cells.push_back(*next);
        }
    }

    return cells;
}

int32_t JevAi::GetMineLinkLength(Point site) const {
    // how many connectors a mine site may need: a rich deposit is worth a long line (j14-long200 world 0: the sites
    // near the base had 0 to 5 raw, the richest with 16 and 13 stood 15 to 20 cells from the base; the classic AI laid
    // 46 connectors). Connectors cost 2 raw materials and 1 Engineer turn each
    int16_t raw;
    int16_t gold;
    int16_t fuel;

    Survey_GetTotalResourcesInArea(site.x, site.y, 1, &raw, &gold, &fuel, false, m_team);

    // bundle 59: 14 connectors (28 raw materials) for 6 to 9 raw, was 10: fm58-200 w0 s42 had a surveyed raw 8 site
    // [44,19] on turn 60 and started the mine on turn 94, when the buildings reached out far enough; one mine of 8 raw
    // a turn doubled the income of the base, and the connectors repay in 4 turns
    return raw >= 12 ? 28 : raw >= 10 ? 18 : raw >= 6 ? 14 : 6;
}

bool JevAi::IsFirstStorageDue(int32_t raw_capacity) const {
    // up to 50: a second mine joined to the base early adds its 25 (bundle 141; 15 of 26 firing seeds had no Storage Unit
    // before the mine was joined)
    return raw_capacity <= 50 && GameManager_TurnCounter <= 20 &&
           CountOwnUnits(ADUMP) + CountPendingSites(ADUMP) == 0;
}

bool JevAi::IsRichestConstructor(const UnitInfo* builder) const {
    // no other Constructor of the team carries more raw materials (ties: each one counts as the richest)
    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End(); it != it_end;
         ++it) {
        if ((*it).team == m_team && (*it).hits > 0 && (*it).GetUnitType() == CONSTRCT && it->Get() != builder &&
            (*it).storage > builder->storage) {
            return false;
        }
    }

    return true;
}

std::vector<Point> JevAi::FindMineSites(UnitInfo* builder, bool fuel_first) const {
    // the richest surveyed sites around the base that join it: a mine away from the base has no power
    // bundle 60: 32, was 24. At normal raw the deposits lie about 23 cells apart and one or none was within 24 of the
    // base middle (fm64x3norm-200 against fm60x3-200: mines at turn 120 2.8 against 4.9, powered raw 25 against 46, 11 of 18
    // games eliminated against 5; w3 s103 listed one site within 24, never surveyed); connectors repay a far raw 12+ site in under 10 turns
    constexpr int32_t search_radius = 32;
    constexpr int32_t maximum_sites = 3;
    constexpr int32_t minimum_spacing = 3;
    Point base;
    std::vector<std::pair<int32_t, Point>> candidates;
    int32_t extent;

    // around the middle of the base, as the Surveyor's laps are (design review 2026-11-15)
    if (!GetBaseCenter(base, extent) && !GetBasePosition(base)) {
        return {};
    }

    // away from the enemy (the user, 2026-11-16: "keep building mines, preferrably away from the enemy")
    Point enemy;

    GetEnemyDirection(enemy);

    const double toward_x = enemy.x - base.x;
    const double toward_y = enemy.y - base.y;
    const double toward_length = std::max(1.0, std::sqrt(toward_x * toward_x + toward_y * toward_y));

    for (int32_t x = base.x - search_radius; x <= base.x + search_radius; ++x) {
        for (int32_t y = base.y - search_radius; y <= base.y + search_radius; ++y) {
            const Point site(x, y);
            int16_t raw;
            int16_t gold;
            int16_t fuel;

            if (!JevAi_IsInsideMap(site) || !JevAi_IsInsideMap(Point(x + 1, y + 1))) {
                continue;
            }

            Survey_GetTotalResourcesInArea(x, y, 1, &raw, &gold, &fuel, false, m_team);

            if (raw + fuel + gold == 0 || !JevAi_IsSiteFree(m_team, MININGST, site, builder) ||
                !LeavesExits(MININGST, site)) {
                continue;
            }

            // a site away from the base needs connectors; each one costs a little
            std::vector<Point> path;

            // a far site only when rich: the line of connectors costs and the search costs time
            if (JevAi_GetDistance(base, site) > 14 && raw < 10) {
                continue;
            }

            // raw mines on 8 or more (the user, 2026-11-16: "4 raw is very low! should be 8 or more, ideally 15, as
            // on rich raw games there's plenty of 15+ raw sites"), 5 to 7 only while no 8+ site is known (the user's
            // pick when jd28-200 stalled at 2 mines: at medium raw 1 to 5 sites of 8+ lie within 24 cells); a fuel
            // mine for the power is the exception
            if (!fuel_first && raw < 5) {
                continue;
            }

            // a fuel-first mine needs 6 fuel or a raw site: a mine draws 1 power and 3 fuel runs one generator (Fable's
            // advice: 12 of about 100 je35/je36 mine orders were on raw 0 and fuel 2 to 3; four Constructors died
            // walking to such sites in je36 world 0 seed 202)
            if (fuel_first && fuel < 6 && raw < 5) {
                continue;
            }

            if (!TouchesBase(MININGST, site) && !FindConnectorPath(site, 2, path, GetMineLinkLength(site))) {
                continue;
            }

            // raw materials pay for everything, fuel only runs generators, gold buys upgrades; fuel first when power
            // waits for it
            // cells toward the enemy beyond the base's middle cost a point each
            const double toward = ((site.x - base.x) * toward_x + (site.y - base.y) * toward_y) / toward_length;

            // tiers first: 15+, then 8+, then 5 to 7, whatever the distance; within a tier the richest and nearest
            const int32_t tier = fuel_first ? 0 : raw >= 15 ? 200 : raw >= 8 ? 100 : 0;

            candidates.push_back({tier + (fuel_first ? raw + fuel * 3 : raw * 2 + fuel) + gold / 2 -
                                      static_cast<int32_t>(path.size()) / 2 - std::max(0, static_cast<int32_t>(toward)),
                                  site});
        }
    }

    std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) { return a.first > b.first; });

    std::vector<Point> sites;

    for (const auto& candidate : candidates) {
        if (std::all_of(sites.begin(), sites.end(), [&candidate](Point chosen) {
                return JevAi_GetDistance(chosen, candidate.second) >= minimum_spacing;
            })) {
            sites.push_back(candidate.second);
        }

        if (static_cast<int32_t>(sites.size()) == maximum_sites) {
            break;
        }
    }

    return sites;
}

bool JevAi::GetBaseCenter(Point& center, int32_t& extent) const {
    // the middle of the buildings worth protecting, and how far they reach from it
    int64_t sum_x = 0;
    int64_t sum_y = 0;
    int32_t count = 0;

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        if ((*it).team == m_team && (*it).hits > 0 && JevAi_GetProtectionWeight((*it).GetUnitType()) > 0) {
            sum_x += (*it).grid_x;
            sum_y += (*it).grid_y;
            ++count;
        }
    }

    if (count == 0) {
        return false;
    }

    center = Point(static_cast<int32_t>(sum_x / count), static_cast<int32_t>(sum_y / count));
    extent = 1;

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        if ((*it).team == m_team && (*it).hits > 0 && JevAi_GetProtectionWeight((*it).GetUnitType()) > 0) {
            extent = std::max(extent, JevAi_GetDistance(center, Point((*it).grid_x, (*it).grid_y)) + 1);
        }
    }

    return true;
}

bool JevAi::GetEnemyDirection(Point& origin) const {
    // where the enemy comes from: its buildings the team has seen, else recent sightings, else the map center,
    // since the enemy usually starts elsewhere on the map; true when it is known
    std::vector<Point> approach;

    if (GetApproach(approach, origin)) {
        return true;
    }

    origin = Point(ResourceManager_MapSize.x / 2, ResourceManager_MapSize.y / 2);

    return false;
}

int32_t JevAi::GetAirCoverDistance() const {
    // an air defense protects a building when it reaches every cell a plane strikes the building from: its range less
    // the plane's (j14-long200 world 0: Ground Attack Planes struck 6 to 11 cells from the three Anti Aircraft
    // turrets, which stood together, and only 2 of their shots were fired in 50 turns)
    const int32_t range =
        UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], ANTIAIR)->GetAttribute(ATTRIB_RANGE);
    const int32_t plane_range =
        UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], BOMBER)->GetAttribute(ATTRIB_RANGE);

    return std::max(2, range - plane_range);
}

std::vector<Point> JevAi::GetAntiAirTurretSites() const {
    return GetOwnBuildingSites(ANTIAIR);
}

std::vector<Point> JevAi::GetOwnBuildingSites(ResourceID unit_type) const {
    // standing, being built and walked to
    std::vector<Point> sites;

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        if ((*it).team == m_team && (*it).hits > 0 && (*it).GetUnitType() == unit_type) {
            sites.push_back(Point((*it).grid_x, (*it).grid_y));
        }
    }

    for (const Site& site : m_sites) {
        if (site.unit_type == unit_type) {
            sites.push_back(site.site);
        }
    }

    // being built: the builder stands on its site (mock m-b15: turrets built side by side, the second one ordered while
    // the first was being built)
    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        if ((*it).team == m_team && (*it).hits > 0 && JevAi_IsBuilder((*it).GetUnitType()) &&
            (*it).GetOrder() == ORDER_BUILD && (*it).GetBuildList().GetCount() > 0 &&
            (*it).GetConstructedUnitType() == unit_type) {
            sites.push_back(Point((*it).grid_x, (*it).grid_y));
        }
    }

    return sites;
}

std::vector<Point> JevAi::GetExposedLinks() const {
    // connectors out in the field, the lines to far mines: no building of the base but mines, defenses and other
    // connectors within 4 cells. Once planes are seen each needs an air defense over it (j18-b16 world 0: the line of
    // 14 connectors to a raw 16 mine was cut by Ground Attack Planes on turns 94 and 97, the mine ran from turn 105)
    std::vector<Point> buildings;
    std::vector<Point> links;

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        if ((*it).team != m_team || (*it).hits == 0) {
            continue;
        }

        const ResourceID type = (*it).GetUnitType();
        const Point at((*it).grid_x, (*it).grid_y);

        if (type == CNCT_4W) {
            links.push_back(at);

        } else if (type != MININGST && type != ROAD && !JevAi_IsDefense(type) && type != RADAR) {
            buildings.push_back(at);
        }
    }

    links.erase(std::remove_if(links.begin(), links.end(),
                               [&buildings](Point link) {
                                   return std::any_of(buildings.begin(), buildings.end(), [link](Point building) {
                                       return JevAi_GetDistance(building, link) <= 4;
                                   });
                               }),
                links.end());

    return links;
}

int32_t JevAi::GetAirCoversNeeded(ResourceID unit_type) const {
    // once aircraft are seen: two air defenses over an Eco-sphere, the planes' first target with the power plants
    // (j15-b14-long200: Eco-spheres first or second of what Ground Attack Planes hit in all 3 games), one over every
    // other building worth protecting; before, two over the Eco-spheres when the early air defense is due (mock
    // m-b15b: one turret covered the only Eco-sphere, the second early one was never built)
    if (JevAi_GetAirProtectionWeight(unit_type) == 0) {
        return 0;
    }

    if (m_enemy_air_seen) {
        return unit_type == GREENHSE ? 2 : 1;
    }

    return unit_type == GREENHSE && IsEarlyAirDefense() ? 2 : 0;
}

int32_t JevAi::GetTurretAirDamage() const {
    // what one Anti Aircraft turret does to a plane in a turn, as the classic AI's damage map counts it: attack less
    // the plane's armor, times shots (AiPlayer::UpdateThreatMaps)
    const int32_t attack =
        UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], ANTIAIR)->GetAttribute(ATTRIB_ATTACK);
    const int32_t shots =
        UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], ANTIAIR)->GetAttribute(ATTRIB_ROUNDS);
    const int32_t armor =
        m_enemy_plane_armor > 0
            ? m_enemy_plane_armor
            : UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], BOMBER)->GetAttribute(ATTRIB_ARMOR);

    return std::max(1, shots) * std::max(1, attack - armor);
}

int32_t JevAi::GetAirLayersNeeded() const {
    // a plane strikes from the cell where the damage it expects is least, and only when that is below its hit points
    // (AiAttack_ChooseSiteForAttacker, TaskAttack::MoveCombatUnit): every cell it could strike from needs enough
    // turrets in reach to destroy it. One turret does 24 to an 18-hit plane; upgraded planes of 27 to 35 hits need two
    // (the user, 2026-11-18: grouping turrets is a late game concern, like upgrading)
    const int32_t hits =
        m_enemy_plane_hits > 0
            ? m_enemy_plane_hits
            : UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], BOMBER)->GetAttribute(ATTRIB_HITS);
    const int32_t damage = GetTurretAirDamage();

    return std::clamp((hits + damage - 1) / damage, 1, 3);
}

std::vector<JevAi::StrikeCell> JevAi::GetWeakStrikeCells(int32_t* targets_short, int32_t* targets,
                                                         bool eco_spheres_only) const {
    // the cells planes strike the base's buildings and working builders from with fewer turrets in reach than the
    // target needs: the gaps the classic AI's planes probe for (the user, 2026-11-18: "they probe around the base
    // defenses, looking for spots uncovered by AA"). Finished connectors are left out: cheap, rebuilt by Engineers
    const int32_t turret_range =
        UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], ANTIAIR)->GetAttribute(ATTRIB_RANGE);
    const int32_t plane_range =
        UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], BOMBER)->GetAttribute(ATTRIB_RANGE);
    const int32_t layers = m_enemy_air_seen ? GetAirLayersNeeded() : 0;
    const std::vector<Point> turrets = GetAntiAirTurretSites();
    std::vector<std::tuple<Point, int32_t, int32_t>> wanted;
    std::map<std::pair<int32_t, int32_t>, StrikeCell> weak;

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        if ((*it).team != m_team || (*it).hits == 0 || (eco_spheres_only && (*it).GetUnitType() != GREENHSE)) {
            continue;
        }

        const int32_t needed = GetAirCoversNeeded((*it).GetUnitType());

        if (needed > 0) {
            wanted.push_back({Point((*it).grid_x, (*it).grid_y), std::max(needed, layers),
                              JevAi_GetAirProtectionWeight((*it).GetUnitType())});
        }
    }

    // builders working inside the base once planes are seen: 44% of the builders lost there fell to Ground Attack
    // Planes (bundles 40 and 44b, 54 games)
    Point center;
    int32_t extent;

    if (m_enemy_air_seen && !eco_spheres_only && GetBaseCenter(center, extent)) {
        for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
             it != it_end; ++it) {
            if ((*it).team == m_team && (*it).hits > 0 && JevAi_IsBuilder((*it).GetUnitType()) &&
                (*it).GetOrder() == ORDER_BUILD && (*it).GetBuildList().GetCount() > 0 &&
                (*it).GetConstructedUnitType() != CNCT_4W && (*it).GetConstructedUnitType() != ROAD &&
                JevAi_InReach(Point((*it).grid_x, (*it).grid_y), center, extent + 1)) {
                wanted.push_back({Point((*it).grid_x, (*it).grid_y), layers, 2});
            }
        }
    }

    int32_t short_count = 0;

    for (const auto& [at, needed, weight] : wanted) {
        bool short_of_cover = false;

        for (int32_t dx = -plane_range; dx <= plane_range; ++dx) {
            for (int32_t dy = -plane_range; dy <= plane_range; ++dy) {
                const Point cell(at.x + dx, at.y + dy);

                if (dx * dx + dy * dy > plane_range * plane_range || !JevAi_IsInsideMap(cell)) {
                    continue;
                }

                const int32_t covers = static_cast<int32_t>(
                    std::count_if(turrets.begin(), turrets.end(),
                                  [cell, turret_range](Point turret) { return JevAi_InReach(turret, cell, turret_range); }));

                if (covers >= needed) {
                    continue;
                }

                short_of_cover = true;

                StrikeCell& entry = weak[{cell.x, cell.y}];

                entry.cell = cell;
                entry.deficit = std::max(entry.deficit, needed - covers);
                entry.weight = std::max(entry.weight, std::max(weight, 1));
            }
        }

        short_count += short_of_cover;
    }

    if (targets_short) {
        *targets_short = short_count;
    }

    if (targets) {
        *targets = static_cast<int32_t>(wanted.size());
    }

    std::vector<StrikeCell> result;

    for (const auto& [key, entry] : weak) {
        result.push_back(entry);
    }

    return result;
}

int32_t JevAi::CountUncoveredAirTargets(bool eco_spheres_only) const {
    // buildings worth protecting, and builders at work in the base, that a plane can strike from a cell with fewer
    // turrets in reach than they need (bundle 49: the cells, not the building; before, one turret within 4 cells)
    const int32_t cover = GetAirCoverDistance();
    const std::vector<Point> turrets = GetAntiAirTurretSites();
    int32_t count = 0;

    GetWeakStrikeCells(&count, nullptr, eco_spheres_only);

    // a cell planes struck on the last 30 turns with no turret over it (bundle 39, Fable's advice)
    if (!eco_spheres_only) {
        for (const auto& [struck, turn] : m_air_strikes) {
            if (GameManager_TurnCounter - turn <= 30 &&
                std::none_of(turrets.begin(), turrets.end(),
                             [&struck, cover](Point turret) { return JevAi_InReach(turret, struck, cover); })) {
                ++count;

                break;
            }
        }
    }

    return count;
}

bool JevAi::IsEarlyRush() const {
    // an armed enemy ground unit, not a Scout, seen within 30 cells of the base on the last 15 turns, before turn 50: the
    // early mine is not for a base that is being rushed (w3 s7: an Assault Gun killed an Engineer on turn 20 and the mine
    // Constructor on turn 26, 3 of 3 eliminated; the classic AI rushes on world 3)
    if (GameManager_TurnCounter > 50) {
        return false;
    }

    Point center;
    int32_t extent;

    if (!GetBaseCenter(center, extent)) {
        return false;
    }

    return std::any_of(m_sightings.begin(), m_sightings.end(), [&](const Sighting& sighting) {
        return !sighting.building && sighting.range > 0 && sighting.unit_type != SCOUT &&
               GameManager_TurnCounter - sighting.turn <= 15 &&
               JevAi_GetDistance(sighting.at, center) <= extent + 30;
    });
}

bool JevAi::IsEarlyAirDefense() const {
    // before any plane is seen, from JevAi_EarlyAntiAirTurn on, once an Eco-sphere stands
    if (JevAi_EarlyAntiAirTurn <= 0 || m_enemy_air_seen || GameManager_TurnCounter < JevAi_EarlyAntiAirTurn) {
        return false;
    }

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        if ((*it).team == m_team && (*it).hits > 0 && (*it).GetUnitType() == GREENHSE) {
            return true;
        }
    }

    return false;
}

std::vector<Point> JevAi::GetUncoveredRemoteMines() const {
    // mines standing or ordered more than 6 cells from the base's other buildings with no Anti Aircraft turret,
    // standing, being built or walked to, within cover (the user, 2026-11-16: "I build static AA at remote mines ASAP,
    // even while building the mine. engineer (one of two building connectors) builds AA"; jd28-200: planes killed 59
    // builders in 9 games, Jev's turrets came only after the first plane and over standing buildings)
    std::vector<Point> mines;
    std::vector<Point> buildings;

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        if ((*it).team != m_team || (*it).hits == 0) {
            continue;
        }

        const ResourceID type = (*it).GetUnitType();
        const Point at((*it).grid_x, (*it).grid_y);

        if (type == MININGST) {
            mines.push_back(at);

        } else if (type != CNCT_4W && type != ROAD && !JevAi_IsDefense(type) && type != RADAR) {
            buildings.push_back(at);
        }
    }

    for (const Site& pending : m_sites) {
        if (pending.unit_type == MININGST) {
            mines.push_back(pending.site);
        }
    }

    const std::vector<Point> turrets = GetAntiAirTurretSites();
    const int32_t cover = GetAirCoverDistance();
    std::vector<Point> result;

    for (const Point mine : mines) {
        int32_t gap = INT32_MAX;

        for (const Point building : buildings) {
            gap = std::min(gap, JevAi_GetDistance(building, mine));
        }

        if (gap > 6 && std::none_of(turrets.begin(), turrets.end(), [mine, cover](Point turret) {
                return JevAi_InReach(turret, mine, cover);
            })) {
            result.push_back(mine);
        }
    }

    return result;
}

std::vector<Point> JevAi::FindRemoteMineAirSites(UnitInfo* builder) const {
    // a turret cell 2 to cover cells from each uncovered remote mine, nearest the mine first, the builder's nearest
    // mine first
    const Point position(builder->grid_x, builder->grid_y);
    std::vector<Point> mines = GetUncoveredRemoteMines();
    const int32_t cover = GetAirCoverDistance();
    std::vector<Point> sites;

    std::sort(mines.begin(), mines.end(), [position](Point a, Point b) {
        return JevAi_GetDistance(position, a) < JevAi_GetDistance(position, b);
    });

    for (const Point mine : mines) {
        Point best;
        int32_t best_distance = INT32_MAX;

        for (int32_t x = mine.x - cover; x <= mine.x + cover; ++x) {
            for (int32_t y = mine.y - cover; y <= mine.y + cover; ++y) {
                const Point cell(x, y);
                const int32_t distance = JevAi_GetDistance(cell, mine);

                if (distance < 2 || !JevAi_InReach(cell, mine, cover) || !JevAi_IsInsideMap(cell) ||
                    !JevAi_IsSiteFree(m_team, ANTIAIR, cell, builder) || !LeavesExits(ANTIAIR, cell) ||
                    InKnownBuildingReach(cell, Point(-1, -1))) {
                    continue;
                }

                if (distance < best_distance) {
                    best = cell;
                    best_distance = distance;
                }
            }
        }

        if (best_distance != INT32_MAX) {
            sites.push_back(best);
        }

        if (sites.size() == 2) {
            break;
        }
    }

    return sites;
}

bool JevAi::IsOutclassedByArmor(ResourceID unit_type) const {
    // the unit's attack less the enemy Tanks' armor is 4 or less: it barely scratches them (Fable's review,
    // 2026-11-17: after turn 120 Jev's Tanks did about 4 a hit to enemy Tanks and Gun Turrets about 3, Missile
    // Launchers 15, Missile Crawlers 10, Assault Guns 9; the classic AI upgrades armor with 4 Gold Refineries a game;
    // Jev's Tanks killed 221 for 448 lost after turn 120)
    return m_enemy_tank_armor > 0 &&
           UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], unit_type)->GetAttribute(ATTRIB_ATTACK) -
                   m_enemy_tank_armor <=
               4;
}

bool JevAi::IsAirDefenseWanted() const {
    // an Anti Aircraft turret to build now
    // a remote mine's turret from the first mine on, planes seen or not
    if (CountAntiAirTurrets() < JevAi_MaxAntiAirTurrets + 4 && !GetUncoveredRemoteMines().empty()) {
        return true;
    }
    if (m_enemy_air_seen) {
        // finished lines to far mines get no turrets of their own (the user, 2026-11-18: we can't afford a compact
        // base; Engineers rebuild a cut line); 4 more once upgraded planes need two turrets over every strike cell
        const int32_t layered = GetAirLayersNeeded() >= 2 ? 4 : 0;

        // 4 more once planes struck 15 times on the last 30 turns (bundle 44, Fable's review: 63% of plane damage from
        // cells no Anti Aircraft reaches, lost bases had about 4 at turn 140, the classic AI ends with about 19)
        const int32_t strikes = static_cast<int32_t>(std::count_if(
            m_air_strikes.begin(), m_air_strikes.end(),
            [](const auto& strike) { return GameManager_TurnCounter - strike.second <= 30; }));

        return CountAntiAirTurrets() < JevAi_MaxAntiAirTurrets + layered + (strikes >= 15 ? 4 : 0) &&
               CountUncoveredAirTargets() > 0;
    }

    return IsEarlyAirDefense() && CountAntiAirTurrets() < JevAi_EarlyAntiAirTurrets && CountUncoveredAirTargets() > 0;
}

bool JevAi::GetEcoSphereCenter(Point& center) const {
    int64_t sum_x = 0;
    int64_t sum_y = 0;
    int32_t count = 0;

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        if ((*it).team == m_team && (*it).hits > 0 && (*it).GetUnitType() == GREENHSE) {
            sum_x += (*it).grid_x;
            sum_y += (*it).grid_y;
            ++count;
        }
    }

    if (count == 0) {
        return false;
    }

    center = Point(static_cast<int32_t>(sum_x / count), static_cast<int32_t>(sum_y / count));

    return true;
}

int32_t JevAi::CountFreeEngineers(const UnitInfo* except) const {
    // Engineers not building and not walking to a site
    int32_t count = 0;

    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        if ((*it).team != m_team || (*it).hits == 0 || (*it).GetUnitType() != ENGINEER || it->Get() == except ||
            ((*it).GetOrder() == ORDER_BUILD && (*it).GetBuildList().GetCount() > 0)) {
            continue;
        }

        const uint32_t id = (*it).GetId();

        count += std::none_of(m_sites.begin(), m_sites.end(), [id](const Site& site) { return site.unit_id == id; });
    }

    return count;
}

std::vector<std::pair<double, double>> JevAi::GetThreatAxes(Point center, int32_t extent) const {
    // the directions ground attacks on the base came from in the last 40 turns: the strongest of 8, and the second
    // when it has at least half its hits; before any, toward the enemy (mock m-b16d-w3: Missile Launchers faced the
    // enemy base to the west, the hits came from the north and east)
    constexpr double pi = 3.14159265358979323846;
    double sum_x[8] = {};
    double sum_y[8] = {};
    int32_t hits[8] = {};

    for (const auto& [at, turn] : m_threat_hits) {
        const double dx = at.x - center.x;
        const double dy = at.y - center.y;
        const double length = std::sqrt(dx * dx + dy * dy);

        if (GameManager_TurnCounter - turn > 40 || length < 1.0 || length > extent + 16) {
            continue;
        }

        const int32_t sector = static_cast<int32_t>(std::floor((std::atan2(dy, dx) + pi) / (pi / 4))) % 8;

        sum_x[sector] += dx / length;
        sum_y[sector] += dy / length;
        ++hits[sector];
    }

    std::vector<int32_t> order = {0, 1, 2, 3, 4, 5, 6, 7};

    std::sort(order.begin(), order.end(), [&hits](int32_t a, int32_t b) { return hits[a] > hits[b]; });

    std::vector<std::pair<double, double>> axes;

    for (size_t i = 0; i < 2; ++i) {
        const int32_t sector = order[i];

        if (hits[sector] == 0 || (i > 0 && hits[sector] * 2 < hits[order[0]])) {
            break;
        }

        const double length = std::max(1e-6, std::sqrt(sum_x[sector] * sum_x[sector] + sum_y[sector] * sum_y[sector]));

        axes.push_back({sum_x[sector] / length, sum_y[sector] / length});
    }

    if (axes.empty()) {
        Point origin;

        GetEnemyDirection(origin);

        const double dx = origin.x - center.x;
        const double dy = origin.y - center.y;
        const double length = std::max(1.0, std::sqrt(dx * dx + dy * dy));

        axes.push_back({dx / length, dy / length});
    }

    return axes;
}

bool JevAi::InLongRangeReach(Point cell) const {
    // an enemy that outranges a Tank was seen or fired from within reach of the cell in the last 2 turns: builders keep
    // out (j16-b15-long200: Engineers lost 7/15/12 inside the base, to Missile Crawlers, Launchers and Cruisers among
    // others, while they built turrets)
    const int32_t tank_range =
        UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], TANK)->GetAttribute(ATTRIB_RANGE);
    const int32_t turn = GameManager_TurnCounter;

    return std::any_of(m_sightings.begin(), m_sightings.end(),
                       [&](const Sighting& sighting) {
                           return !sighting.building && turn - sighting.turn <= 2 && sighting.range > tank_range &&
                                  JevAi_GetDistance(sighting.at, cell) <= sighting.range + 2;
                       }) ||
           std::any_of(m_attacks.begin(), m_attacks.end(), [&](const Attack& attack) {
               return !attack.building && turn - attack.turn <= 2 && attack.range > tank_range &&
                      JevAi_GetDistance(attack.attacker, cell) <= attack.range + 1;
           });
}

int32_t JevAi::GetLongRangeDefenseTarget() const {
    // Missile Launchers once an enemy was seen: 2, one more for each 6 raw materials mined a turn beyond 12, up to 8
    Cargo mining;
    Cargo mining_capacity;

    // the first Launcher may start before the Heavy Vehicle Plant stands when an armed enemy land unit was in sight
    // near the base on the last 6 turns (kill67 w3 s203: Launcher ordered turn 20, standing turn 28, a Tank killed
    // the Constructor at turn 25, 3 cells from where the Launcher's range 12 would have reached)
    bool raider_seen = false;
    Point base_center;
    int32_t base_extent;

    // and only while the base runs: spare power and 30 raw materials stored (b71norm-200 w3 s203: a Launcher and an Anti
    // Aircraft on turns 9 to 20 took the raw of a base with one Power Generator, the mine stayed Power Off at power -1,
    // raw 0 from turn 30 to the end, eliminated on turn 108)
    Complex* early_base = GetEconomyComplex();
    Cargo early_stock;
    Cargo early_capacity;

    if (early_base) {
        early_base->GetCargoInfo(early_stock, early_capacity);
    }

    if (CountOwnUnits(LANDPLT) == 0 && early_base && early_base->power >= 1 && early_stock.raw >= 30 &&
        GetBaseCenter(base_center, base_extent)) {
        raider_seen = std::any_of(m_sightings.begin(), m_sightings.end(), [&](const Sighting& sighting) {
            return !sighting.building && sighting.range > 0 && GameManager_TurnCounter - sighting.turn <= 6 &&
                   JevAi_GetDistance(sighting.at, base_center) <= base_extent + 20;
        });
    }

    if (!m_enemy_seen || (CountOwnUnits(LANDPLT) == 0 && !raider_seen)) {
        return 0;
    }

    Cargo stock;
    Cargo stock_capacity;

    if (Complex* base = GetEconomyComplex()) {
        base->GetCargoMining(mining, mining_capacity);
        base->GetCargoInfo(stock, stock_capacity);
    }

    // and one more for each 50 raw materials stored, up to 12: the income used (Fable's advice, 2026-11-16: Missile
    // Launchers made 16.4 kills a game after turn 90, Tanks 5.4 for 11.8 lost; their count at turn 120 follows the end
    // turn, r 0.60; je38-200 stored 60-140 on average; world 3: enemy Missile Launchers of range 11-13 killed 46
    // builders in 4 games)
    return std::min(12, std::clamp(mining.raw / 6, 2, 8) + stock.raw / 50);
}

std::vector<Point> JevAi::GetLauncherGaps() const {
    // the dangerous gaps: cells near the base enemy ground units fired from at the team on the last 30 turns that no
    // Missile Launcher, standing or ordered, reaches (bundle 55; the user, 2026-11-18: "up to 14 is useless. if there
    // are gaps, that are dangerous, more launchers are needed"; fm51noreach-200: 102 of 124 builder kills by Tanks,
    // Scouts, Missile Crawlers and Assault Guns in the base came from out of every launcher's and turret's reach)
    std::vector<Point> gaps;
    Point center;
    int32_t extent;

    if (!GetBaseCenter(center, extent)) {
        return gaps;
    }

    const std::vector<Point> launchers = GetOwnBuildingSites(ANTIMSSL);
    const int32_t range =
        UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], ANTIMSSL)->GetAttribute(ATTRIB_RANGE);

    for (const auto& [at, turn] : m_ground_strikes) {
        if (GameManager_TurnCounter - turn > 30 || !JevAi_InReach(at, center, extent + 12) ||
            std::any_of(launchers.begin(), launchers.end(),
                        [at, range](Point launcher) { return JevAi_InReach(launcher, at, range); }) ||
            std::any_of(gaps.begin(), gaps.end(), [at](Point gap) { return JevAi_InReach(gap, at, 2); })) {
            continue;
        }

        gaps.push_back(at);
    }

    return gaps;
}

bool JevAi::IsLongRangeDefenseWanted() const {
    const int32_t launchers = CountOwnUnits(ANTIMSSL) + CountPendingSites(ANTIMSSL);

    // the count, and more for as long as a dangerous gap stays open (40 only as a stop against a runaway)
    return launchers < GetLongRangeDefenseTarget() ||
           (GetLongRangeDefenseTarget() > 0 && launchers < 40 && !GetLauncherGaps().empty());
}

std::vector<Point> JevAi::FindDefenseSites(UnitInfo* builder, ResourceID unit_type) const {
    // a few distinct legal sites by role, best first. Gun Turrets form a wall on the outside of the base, on the side
    // the enemy comes from; long range defenses stand behind it, inside the base's edge, covering the way in
    constexpr int32_t maximum_sites = 2;
    const bool is_wall = unit_type == GUNTURRT;
    // aircraft come from any side: air defense covers the base's buildings, spread out
    const bool is_air = unit_type == ANTIAIR;
    const bool is_launcher = unit_type == ANTIMSSL;
    const std::vector<Point> launchers = is_launcher ? GetOwnBuildingSites(ANTIMSSL) : std::vector<Point>();
    // the dangerous gaps a new launcher should reach (bundle 55)
    const std::vector<Point> launcher_gaps = is_launcher ? GetLauncherGaps() : std::vector<Point>();
    // air defense spread out: each one covers buildings no other one covers (j14-long200 world 0: three Anti Aircraft
    // turrets in one 2 by 2 block, the planes struck around them)
    // once upgraded planes need two turrets over every strike cell, the second layer stands closer (bundle 49)
    const bool layered = is_air && m_enemy_air_seen && GetAirLayersNeeded() >= 2;
    const int32_t minimum_spacing = is_wall ? 2 : (is_air ? (layered ? 3 : 6) : 3);
    const int32_t air_cover = is_air ? GetAirCoverDistance() : 0;
    const std::vector<Point> air_turrets = is_air ? GetAntiAirTurretSites() : std::vector<Point>();
    // the cells planes strike from that lack turrets: the ring closes where the most of them are (bundle 49)
    const std::vector<StrikeCell> weak_cells = is_air ? GetWeakStrikeCells() : std::vector<StrikeCell>();
    const int32_t range =
        UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], unit_type)->GetAttribute(ATTRIB_RANGE);
    const Point position(builder->grid_x, builder->grid_y);
    std::vector<std::pair<int64_t, Point>> candidates;
    std::vector<Point> approach;
    Point origin;
    Point center;
    int32_t extent;

    if (!GetBaseCenter(center, extent)) {
        return {};
    }

    GetApproach(approach, origin);
    GetEnemyDirection(origin);

    const std::vector<std::pair<double, double>> threat_axes =
        is_launcher ? GetThreatAxes(center, extent) : std::vector<std::pair<double, double>>();

    const double toward_x = origin.x - center.x;
    const double toward_y = origin.y - center.y;
    const double toward_length = std::max(1.0, std::sqrt(toward_x * toward_x + toward_y * toward_y));

    for (int32_t x = center.x - extent - 4; x <= center.x + extent + 4; ++x) {
        for (int32_t y = center.y - extent - 4; y <= center.y + extent + 4; ++y) {
            const Point site(x, y);
            const int32_t from_center = JevAi_GetDistance(site, center);

            // the wall stands one to three cells outside the base, long range defenses inside its edge; Missile
            // Launchers behind the wall, in the outer 3 cells of the base, not in its middle (mock m-b16d-w6: four in
            // a 2 by 2 block at the base center)
            // the dangerous gaps it reaches: such a site may stand anywhere among the buildings, on any side
            int32_t gaps_reached = 0;

            for (const Point gap : launcher_gaps) {
                gaps_reached += JevAi_InReach(site, gap, range);
            }

            if ((is_wall && (from_center < extent + 1 || from_center > extent + 3)) ||
                (!is_wall && from_center > extent + 1) ||
                (is_launcher && gaps_reached == 0 && from_center < std::max(1, extent - 3))) {
                continue;
            }

            // apart from the other Missile Launchers, standing or planned: a line across the way in, not a clump
            // (mock m-b16d-w3: five within 3 cells of each other)
            if (is_launcher && std::any_of(launchers.begin(), launchers.end(), [site](Point other) {
                    return JevAi_GetDistance(other, site) < 4;
                })) {
                continue;
            }

            if (!JevAi_IsInsideMap(site) || !JevAi_IsSiteFree(m_team, unit_type, site, builder) ||
                !LeavesExits(unit_type, site)) {
                continue;
            }

            // a defense next to a factory exit walls in the units it releases (j3-allup world 0); dropped here, before
            // the best sites are picked (j12-bundle12 world 9: with 3 and 4 factories both best Anti Aircraft sites
            // were next to an exit, AddBuildOptions dropped them and no Engineer was offered air defense against the
            // Ground Attack Planes)
            bool walls_exit = false;

            for (int32_t dx = -1; dx <= 1 && !walls_exit; ++dx) {
                for (int32_t dy = -1; dy <= 1 && !walls_exit; ++dy) {
                    walls_exit = IsFactoryExit(Point(x + dx, y + dy));
                }
            }

            if (walls_exit) {
                continue;
            }

            // not where the enemy's long range units reach now: the builder would die on the site
            if (InLongRangeReach(site)) {
                continue;
            }

            // on the side toward the enemy; Missile Launchers toward the axes the attacks came from
            double facing =
                ((x - center.x) * toward_x + (y - center.y) * toward_y) / (std::max(1, from_center) * toward_length);

            if (is_launcher) {
                facing = -1.0;

                for (const auto& [axis_x, axis_y] : threat_axes) {
                    facing = std::max(facing, ((x - center.x) * axis_x + (y - center.y) * axis_y) /
                                                  std::max(1, from_center));
                }
            }

            if (facing < 0.3 && !is_air && !(is_launcher && gaps_reached > 0)) {
                continue;
            }

            int64_t score = is_air ? 0 : static_cast<int64_t>(facing * 20);

            score += gaps_reached * 25;
            // air defense: what it covers that needs it, and how deep in the base it stands
            int64_t air_need_score = 0;
            int32_t neighbors = 0;
            bool gun_covered = false;

            if (is_air && std::any_of(air_turrets.begin(), air_turrets.end(), [site, minimum_spacing](Point turret) {
                    return JevAi_GetDistance(turret, site) < minimum_spacing;
                })) {
                continue;
            }

            for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End();
                 it != it_end; ++it) {
                if ((*it).team != m_team || (*it).hits == 0) {
                    continue;
                }

                const Point at((*it).grid_x, (*it).grid_y);
                const int32_t distance = JevAi_GetDistance(site, at);
                const int32_t weight = is_air ? JevAi_GetAirProtectionWeight((*it).GetUnitType())
                                                : JevAi_GetProtectionWeight((*it).GetUnitType());

                if (is_air) {
                    // inside the base, among the buildings and where the Gun Turrets reach: Jev's air defense
                    // cannot shoot at ground units (j15-b14-long200: 48 of 58 hits on it came from Rocket
                    // Launchers, Missile Crawlers, Tanks and Scouts)
                    neighbors += distance <= 3 && !JevAi_IsDefense((*it).GetUnitType());
                    // a Missile Launcher's reach keeps ground units off it too (DEFENSE-LOOP-PLAN slice 4)
                    gun_covered = gun_covered ||
                                  ((*it).GetUnitType() == ANTIMSSL &&
                                   distance <= UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], ANTIMSSL)
                                                       ->GetAttribute(ATTRIB_RANGE) - 2) ||
                                  ((*it).GetUnitType() == GUNTURRT &&
                                   distance <= UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], GUNTURRT)
                                                   ->GetAttribute(ATTRIB_RANGE));

                    continue;
                }

                // what it shields, and the defenses it fights next to
                if (weight > 0 && distance <= range) {
                    score += weight * 5;
                }

                // a Missile Launcher sees no further than its neighbours: where a Radar spots for it
                if (unit_type == ANTIMSSL && (*it).GetUnitType() == RADAR &&
                    distance <= (*it).GetBaseValues()->GetAttribute(ATTRIB_SCAN) - 2) {
                    score += 20;
                }

                if (JevAi_IsDefense((*it).GetUnitType()) && distance <= 3) {
                    score += 8;
                }
            }

            if (is_air) {
                // the weak strike cells it reaches, weighted by what a plane strikes from them: an Eco-sphere's 49
                // cells count about as much as the 5 per building of before did against the builder's walk
                const int32_t turret_range =
                    UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], ANTIAIR)->GetAttribute(ATTRIB_RANGE);
                int64_t cell_score = 0;

                for (const StrikeCell& weak : weak_cells) {
                    if (JevAi_InReach(site, weak.cell, turret_range)) {
                        cell_score += weak.weight;
                    }
                }

                air_need_score += cell_score / 3;

                // the cells planes struck on the last 30 turns that no turret covers yet
                for (const auto& [struck, turn] : m_air_strikes) {
                    if (GameManager_TurnCounter - turn <= 30 && JevAi_InReach(site, struck, air_cover) &&
                        std::none_of(air_turrets.begin(), air_turrets.end(), [&struck, air_cover](Point turret) {
                            return JevAi_InReach(turret, struck, air_cover);
                        })) {
                        air_need_score += 15;
                    }
                }

                if (air_need_score == 0) {
                    continue;
                }

                score += air_need_score + std::min(neighbors, 5) * 3 + (gun_covered ? 10 : 0);
            }

            for (const Point cell : approach) {
                score += (!is_air && JevAi_GetDistance(site, cell) <= range) ? 15 : 0;
            }

            score -= JevAi_GetDistance(site, position);
            candidates.push_back({score, site});
        }
    }

    std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) { return a.first > b.first; });

    std::vector<Point> sites;

    for (const auto& candidate : candidates) {
        if (std::all_of(sites.begin(), sites.end(), [&candidate, minimum_spacing](Point chosen) {
                return JevAi_GetDistance(chosen, candidate.second) >= minimum_spacing;
            })) {
            sites.push_back(candidate.second);
        }

        if (static_cast<int32_t>(sites.size()) == maximum_sites) {
            break;
        }
    }

    return sites;
}

bool JevAi::IsLaneCell(Point cell) const {
    if (m_lane_origin.x < 0) {
        return false;
    }

    const auto on_lane = [](int32_t offset) {
        return ((offset % JevAi_LanePitch) + JevAi_LanePitch) % JevAi_LanePitch == JevAi_LanePitch - 1;
    };

    return on_lane(cell.x - m_lane_origin.x) || on_lane(cell.y - m_lane_origin.y);
}

bool JevAi::CrossesLane(ResourceID unit_type, Point site) const {
    // mines stand where the resources are, defenses on the outside, connectors and roads are driven over
    if (unit_type == MININGST || unit_type == CNCT_4W || unit_type == ROAD || JevAi_IsDefense(unit_type)) {
        return false;
    }

    const int32_t size = JevAi_GetSize(unit_type);

    for (int32_t x = site.x; x < site.x + size; ++x) {
        for (int32_t y = site.y; y < site.y + size; ++y) {
            if (IsLaneCell(Point(x, y))) {
                return true;
            }
        }
    }

    return false;
}

int32_t JevAi::CountConnectorsToBase(ResourceID unit_type, Point site, std::vector<Point>* path) const {
    // a building that does not touch the base joins it through 1 or 2 connectors, which only Engineers lay
    std::vector<Point> connectors;

    if (!JevAi_IsNetworked(unit_type) || CountOwnUnits(ENGINEER) == 0 ||
        TouchesBase(unit_type, site) || !FindConnectorPath(site, JevAi_GetSize(unit_type), connectors, 2)) {
        return 0;
    }

    if (path) {
        *path = connectors;
    }

    return static_cast<int32_t>(connectors.size());
}

int32_t JevAi::CountPendingSites(ResourceID unit_type) const {
    // walked to or being built
    int32_t count = static_cast<int32_t>(std::count(m_turn_ordered.begin(), m_turn_ordered.end(), unit_type));

    for (const Site& site : m_sites) {
        count += site.unit_type == unit_type;
    }

    // being built: the building counts once it stands (mock m-b14-w0: 5 Radars with at most 4 wanted)
    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        count += (*it).team == m_team && (*it).hits > 0 && JevAi_IsBuilder((*it).GetUnitType()) &&
                 (*it).GetOrder() == ORDER_BUILD && (*it).GetBuildList().GetCount() > 0 &&
                 (*it).GetConstructedUnitType() == unit_type &&
                 std::none_of(m_sites.begin(), m_sites.end(),
                              [&it](const Site& site) { return site.unit_id == (*it).GetId(); });
    }

    return count;
}

bool JevAi::FindFirstRadarSite(UnitInfo* builder, Point& site) const {
    // 2 to 6 cells from the base's middle, as far toward the enemy as a free site goes (the map center when the enemy
    // is not known yet), nearest the middle among equals
    Point base;
    int32_t extent = 0;
    Point enemy;

    if (!GetBaseCenter(base, extent) && !GetBasePosition(base)) {
        return false;
    }

    GetEnemyDirection(enemy);

    const double toward_x = enemy.x - base.x;
    const double toward_y = enemy.y - base.y;
    const double toward_length = std::max(1.0, std::sqrt(toward_x * toward_x + toward_y * toward_y));
    double best = -1e9;

    for (int32_t x = base.x - 6; x <= base.x + 6; ++x) {
        for (int32_t y = base.y - 6; y <= base.y + 6; ++y) {
            const Point cell(x, y);
            const int32_t distance = JevAi_GetDistance(base, cell);

            if (distance < 2 || distance > 6 || !JevAi_IsInsideMap(cell) ||
                !JevAi_IsSiteFree(m_team, RADAR, cell, builder) || !LeavesExits(RADAR, cell) ||
                InKnownBuildingReach(cell, Point(-1, -1))) {
                continue;
            }

            const double score = ((x - base.x) * toward_x + (y - base.y) * toward_y) / toward_length - distance * 0.1;

            if (score > best) {
                best = score;
                site = cell;
            }
        }
    }

    return best > -1e9;
}

bool JevAi::FindRadarSite(UnitInfo* builder, Point& site, int32_t& gain) const {
    // a site on the base's edge that sees most of the ground around the base no other Radar sees; false when the
    // best adds too little
    const int32_t scan =
        UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], RADAR)->GetAttribute(ATTRIB_SCAN);
    const Point position(builder->grid_x, builder->grid_y);
    std::vector<Point> radars;
    std::vector<Point> ring;
    Point center;
    int32_t extent;

    if (scan <= 0 || !GetBaseCenter(center, extent)) {
        return false;
    }

    // the base grows: a ring at least 6 cells out, so the first Radars do not end up in the middle of it (mock
    // m-b14-w0: Radars placed 3 cells from the center of a young base)
    extent = std::max(extent, 6);

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        if ((*it).team == m_team && (*it).hits > 0 && (*it).GetUnitType() == RADAR) {
            radars.push_back(Point((*it).grid_x, (*it).grid_y));
        }
    }

    for (const Site& pending : m_sites) {
        if (pending.unit_type == RADAR) {
            radars.push_back(pending.site);
        }
    }

    // being built: the builder stands on its site (mock m-b14c-w0: two Radars 4 cells apart, each one being built when
    // the other was picked)
    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        if ((*it).team == m_team && (*it).hits > 0 && JevAi_IsBuilder((*it).GetUnitType()) &&
            (*it).GetOrder() == ORDER_BUILD && (*it).GetBuildList().GetCount() > 0 &&
            (*it).GetConstructedUnitType() == RADAR) {
            radars.push_back(Point((*it).grid_x, (*it).grid_y));
        }
    }

    // the ground around the base, every other cell
    for (int32_t x = center.x - extent - scan; x <= center.x + extent + scan; x += 2) {
        for (int32_t y = center.y - extent - scan; y <= center.y + extent + scan; y += 2) {
            const Point cell(x, y);
            const int32_t distance = JevAi_GetDistance(center, cell);

            if (JevAi_IsInsideMap(cell) && distance > extent && distance <= extent + scan &&
                std::none_of(radars.begin(), radars.end(),
                             [cell, scan](Point radar) { return JevAi_GetDistance(radar, cell) <= scan; })) {
                ring.push_back(cell);
            }
        }
    }

    int64_t best_score = INT64_MIN;

    gain = 0;

    for (int32_t x = center.x - extent - 1; x <= center.x + extent + 1; ++x) {
        for (int32_t y = center.y - extent - 1; y <= center.y + extent + 1; ++y) {
            const Point candidate(x, y);
            const int32_t from_center = JevAi_GetDistance(center, candidate);

            if (from_center < extent - 2 || from_center > extent + 1 || !JevAi_IsInsideMap(candidate) ||
                !JevAi_IsSiteFree(m_team, RADAR, candidate, builder) || !LeavesExits(RADAR, candidate) ||
                IsFactoryExit(candidate) || CrossesLane(RADAR, candidate) ||
                (JevAi_IsNetworked(RADAR) && !TouchesBase(RADAR, candidate)) ||
                // not where enemies reach now or builders were lost on the last 30 turns: the edge toward the enemy
                // (mock m-b15b-w9: Radars on the west edge destroyed and rebuilt, 6 Engineers lost on their sites)
                GetDanger(builder, candidate, nullptr) > 0 || InAttackerReach(builder, candidate) ||
                std::any_of(m_builder_losses.begin(), m_builder_losses.end(),
                            [candidate](const auto& loss) {
                                return GameManager_TurnCounter - loss.second <= 30 &&
                                       JevAi_GetDistance(loss.first, candidate) <= 4;
                            }) ||
                std::any_of(radars.begin(), radars.end(),
                            [candidate, scan](Point radar) { return JevAi_GetDistance(radar, candidate) < scan / 2; })) {
                continue;
            }

            const int32_t sees = static_cast<int32_t>(std::count_if(
                ring.begin(), ring.end(), [candidate, scan](Point cell) { return JevAi_GetDistance(candidate, cell) <= scan; }));
            const int64_t score = static_cast<int64_t>(sees) * 10 - JevAi_GetDistance(position, candidate);

            if (score > best_score) {
                best_score = score;
                site = candidate;
                gain = sees;
            }
        }
    }

    // a first Radar anywhere on the edge; another one only where it sees a fair share of new ground (ring cells are
    // sampled one in four)
    return best_score != INT64_MIN && gain > 0 && (radars.empty() || gain * 4 >= scan * scan / 2);
}

static int32_t JevAi_GetTypeScan(uint16_t team, ResourceID unit_type) {
    return UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[team], unit_type)->GetAttribute(ATTRIB_SCAN);
}

static int32_t JevAi_GetTypeRange(uint16_t team, ResourceID unit_type) {
    return UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[team], unit_type)->GetAttribute(ATTRIB_RANGE);
}

std::vector<std::pair<Point, int32_t>> JevAi::GetUnspottedDefenses() const {
    // a defense fires only at what the team sees, and every turret sees 4 cells while it fires 6 to 11: the base's
    // spotter is the Radar, which sees 18, around a defense when within its scan less the defense's range (jb17-long200
    // world 3: no Radar all game, 54 plane strikes inside Anti Aircraft range answered with 2 shots; world 0, Radars
    // over every turret from turn 100: 33 shots). Each with the distance a Radar must stand within.
    const int32_t radar_scan = JevAi_GetTypeScan(m_team, RADAR);
    const std::vector<Point> radars = GetOwnBuildingSites(RADAR);
    std::vector<std::pair<Point, int32_t>> result;

    for (const ResourceID unit_type : {ANTIAIR, ANTIMSSL, ARTYTRRT, GUNTURRT}) {
        const int32_t range = JevAi_GetTypeRange(m_team, unit_type);

        if (range <= JevAi_GetTypeScan(m_team, unit_type)) {
            continue;
        }

        const int32_t within = std::max(0, radar_scan - range);

        for (const Point at : GetOwnBuildingSites(unit_type)) {
            if (std::none_of(radars.begin(), radars.end(),
                             [at, within](Point radar) { return JevAi_GetDistance(radar, at) <= within; })) {
                result.push_back({at, within});
            }
        }
    }

    return result;
}

bool JevAi::FindSpotterRadarSite(UnitInfo* builder, Point& site, int32_t& covers) const {
    // a Radar inside the base where it sees around the most unspotted defenses: from the middle 18 cells reach the
    // edge, and the edge toward the enemy is where Radars were lost (jb17-long200 world 0: 4 Radars, 2 left at 180)
    const std::vector<std::pair<Point, int32_t>> unspotted = GetUnspottedDefenses();
    const Point position(builder->grid_x, builder->grid_y);
    Point center;
    int32_t extent;

    covers = 0;

    if (unspotted.empty() || !GetBaseCenter(center, extent)) {
        return false;
    }

    int64_t best_score = INT64_MIN;

    for (int32_t x = center.x - extent - 2; x <= center.x + extent + 2; ++x) {
        for (int32_t y = center.y - extent - 2; y <= center.y + extent + 2; ++y) {
            const Point candidate(x, y);
            const int32_t from_center = JevAi_GetDistance(center, candidate);

            if (!JevAi_IsInsideMap(candidate) || from_center > extent + 2) {
                continue;
            }

            const int32_t sees = static_cast<int32_t>(
                std::count_if(unspotted.begin(), unspotted.end(), [candidate](const auto& defense) {
                    return JevAi_GetDistance(candidate, defense.first) <= defense.second;
                }));

            if (sees == 0) {
                continue;
            }

            const int64_t score =
                static_cast<int64_t>(sees) * 1000 - from_center * 10 - JevAi_GetDistance(position, candidate);

            // the costly checks only for a site that would win
            if (score <= best_score || !JevAi_IsSiteFree(m_team, RADAR, candidate, builder) ||
                IsFactoryExit(candidate) || CrossesLane(RADAR, candidate) ||
                (JevAi_IsNetworked(RADAR) && !TouchesBase(RADAR, candidate)) ||
                GetDanger(builder, candidate, nullptr) > 0 || InAttackerReach(builder, candidate) ||
                !LeavesExits(RADAR, candidate)) {
                continue;
            }

            best_score = score;
            site = candidate;
            covers = sees;
        }
    }

    return best_score != INT64_MIN;
}

int32_t JevAi::GetScan(uint32_t unit_id) const {
    UnitInfo* unit = unit_id != 0 ? FindTeamUnit(unit_id, true) : nullptr;

    return unit ? unit->GetBaseValues()->GetAttribute(ATTRIB_SCAN) : 0;
}

int32_t JevAi::GetGroupSpotterScan(bool raid) const {
    // what the group's spotters see: the Raid group's Scout and Scanner; the Defend group's screen, Scanner and
    // interceptors
    if (raid) {
        return std::max(GetScan(m_raid_spotter), GetScan(m_raid_scanner));
    }

    int32_t scan = std::max(GetScan(m_defend_spotter), GetScan(m_defend_scanner));

    for (const uint32_t id : m_interceptors) {
        scan = std::max(scan, GetScan(id));
    }

    return scan;
}

bool JevAi::NeedsScanner(bool raid) const {
    // a member that fires farther than the group's Scouts see, and farther than it sees itself: a Missile Crawler (10
    // against 9), or an Assault Gun (6, sees 5) in a group without Scouts (jb18-120 world 0: the Defend group's 3 such
    // units had no spotter, the Scouts were lost)
    int32_t scout_scan = GetScan(raid ? m_raid_spotter : m_defend_spotter);

    if (!raid) {
        for (const uint32_t id : m_interceptors) {
            scout_scan = std::max(scout_scan, GetScan(id));
        }
    }

    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        UnitInfo* unit = it->Get();

        if (unit->team == m_team && unit->hits > 0 && (raid ? IsRaider(unit) : IsDefender(unit)) &&
            unit->GetBaseValues()->GetAttribute(ATTRIB_RANGE) >
                std::max(scout_scan, unit->GetBaseValues()->GetAttribute(ATTRIB_SCAN))) {
            return true;
        }
    }

    return false;
}

void JevAi::AssignScanners() {
    // the Scanners' roles: the Defend group's long range spotter first, then the Raid group's, the rest watch the base
    std::vector<UnitInfo*> scanners;

    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        if ((*it).team == m_team && (*it).hits > 0 && (*it).GetUnitType() == SCANNER) {
            scanners.push_back(it->Get());
        }
    }

    const auto leave = [this, &scanners](uint32_t& id, bool needed) {
        const bool alive = std::any_of(scanners.begin(), scanners.end(),
                                       [id](UnitInfo* scanner) { return scanner->GetId() == id; });

        if (id != 0 && (!alive || !needed)) {
            const uint32_t left = id;

            m_posts.erase(std::remove_if(m_posts.begin(), m_posts.end(),
                                         [left](const auto& item) { return item.first == left; }),
                          m_posts.end());
            id = 0;
        }
    };

    const bool defend_needs = NeedsScanner(false);
    const bool raid_needs = m_raid_size > 0 && NeedsScanner(true);

    leave(m_defend_scanner, defend_needs);
    leave(m_raid_scanner, raid_needs);

    for (uint32_t* role : {&m_defend_scanner, &m_raid_scanner}) {
        if (*role != 0 || !(role == &m_defend_scanner ? defend_needs : raid_needs)) {
            continue;
        }

        for (UnitInfo* scanner : scanners) {
            const uint32_t id = scanner->GetId();

            if (id == m_defend_scanner || id == m_raid_scanner) {
                continue;
            }

            m_posts.erase(std::remove_if(m_posts.begin(), m_posts.end(),
                                         [id](const auto& item) { return item.first == id; }),
                          m_posts.end());
            *role = id;

            SDL_Log("Jev %s: %s joins the %s group as its long range spotter: its units fire farther than a Scout sees.",
                    GetTeamName(), JevAi_GetUnitName(scanner).c_str(), role == &m_defend_scanner ? "Defend" : "Raid");

            break;
        }
    }
}

void JevAi::LogSpotting() const {
    // the loop's measure of the spotter rule: defenses no Radar sees around, group members no spotter covers
    int32_t defenses = 0;

    for (const ResourceID unit_type : {ANTIAIR, ANTIMSSL, ARTYTRRT, GUNTURRT}) {
        if (JevAi_GetTypeRange(m_team, unit_type) > JevAi_GetTypeScan(m_team, unit_type)) {
            defenses += static_cast<int32_t>(GetOwnBuildingSites(unit_type).size());
        }
    }

    int32_t blind[2] = {0, 0};
    int32_t ranged[2] = {0, 0};

    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        UnitInfo* unit = it->Get();

        for (const bool raid : {false, true}) {
            const int32_t range = unit->GetBaseValues()->GetAttribute(ATTRIB_RANGE);

            if (unit->team == m_team && unit->hits > 0 && (raid ? IsRaider(unit) : IsDefender(unit)) &&
                range > unit->GetBaseValues()->GetAttribute(ATTRIB_SCAN)) {
                ++ranged[raid];
                blind[raid] += range > GetGroupSpotterScan(raid);
            }
        }
    }

    SDL_Log("Jev %s: spotting: %d of %d defenses that fire farther than they see have no Radar around them; Defend "
            "group: %d of %d such units fire farther than its spotters see (%d); Raid group: %d of %d (%d).",
            GetTeamName(), static_cast<int32_t>(GetUnspottedDefenses().size()), defenses, blind[0], ranged[0],
            GetGroupSpotterScan(false), blind[1], ranged[1], GetGroupSpotterScan(true));
}

bool JevAi::FindBuildSite(UnitInfo* builder, ResourceID unit_type, Point& site) const {
    const int32_t size = JevAi_GetSize(unit_type);
    const Point position(builder->grid_x, builder->grid_y);
    int64_t best_score = INT64_MIN;
    Point candidate;
    // a building planes go for stands where the turrets already reach once planes are seen; mines stand where the
    // raw is (bundle 49; the user, 2026-11-18: we can't afford a compact base, it would mean no mine expansions)
    const bool air_covered_site = m_enemy_air_seen && unit_type != MININGST && JevAi_GetAirProtectionWeight(unit_type) > 0;
    const std::vector<Point> air_turrets = air_covered_site ? GetAntiAirTurretSites() : std::vector<Point>();
    const int32_t air_cover = air_covered_site ? GetAirCoverDistance() : 0;
    const int32_t air_layers = air_covered_site ? GetAirLayersNeeded() : 0;

    for (candidate.x = position.x - JevAi_SiteSearchRadius; candidate.x <= position.x + JevAi_SiteSearchRadius;
         ++candidate.x) {
        for (candidate.y = position.y - JevAi_SiteSearchRadius; candidate.y <= position.y + JevAi_SiteSearchRadius;
             ++candidate.y) {
            if (!JevAi_IsInsideMap(candidate) ||
                !JevAi_IsInsideMap(Point(candidate.x + size - 1, candidate.y + size - 1))) {
                continue;
            }

            if (!JevAi_IsSiteFree(m_team, unit_type, candidate, builder) || !LeavesExits(unit_type, candidate)) {
                continue;
            }

            // the builder can start on any cell of the site, otherwise it walks to the top left cell
            const bool covers_builder = position.x >= candidate.x && position.x < candidate.x + size &&
                                        position.y >= candidate.y && position.y < candidate.y + size;
            const int32_t distance =
                covers_builder ? 0 : static_cast<int32_t>(SDL_sqrt(Access_GetSquaredDistance(position, candidate)));
            int64_t score = -distance;

            if (distance > builder->speed + 1) {
                continue;
            }

            if (unit_type == MININGST) {
                int16_t raw;
                int16_t gold;
                int16_t fuel;

                Survey_GetTotalResourcesInArea(candidate.x, candidate.y, 1, &raw, &gold, &fuel, false, m_team);

                score += (raw + fuel + gold * 2) * 10;

            } else if (TouchesBase(unit_type, candidate)) {
                score += 100;

            } else if (const int32_t connectors = CountConnectorsToBase(unit_type, candidate)) {
                // across a lane: an Engineer joins it with a connector, or two
                score += 90 - 10 * connectors;
            }

            // a building on a lane closes the way through the base: after sites that touch the base or join it across a
            // lane, before sites that stay apart from it
            if (CrossesLane(unit_type, candidate)) {
                score -= 60;
            }

            if (air_covered_site) {
                const int32_t covers = static_cast<int32_t>(
                    std::count_if(air_turrets.begin(), air_turrets.end(), [candidate, air_cover](Point turret) {
                        return JevAi_InReach(turret, candidate, air_cover);
                    }));

                score += 12 * std::min(covers, air_layers);
            }

            // not on a surveyed deposit a mine should have (bundle 14: mines are the base's only income)
            if (unit_type != MININGST) {
                int16_t raw;
                int16_t gold;
                int16_t fuel;

                Survey_GetTotalResourcesInArea(candidate.x, candidate.y, size - 1, &raw, &gold, &fuel, false, m_team);

                if (raw >= 3 * size * size) {
                    score -= 80;
                }
            }

            if (score > best_score) {
                best_score = score;
                site = candidate;
            }
        }
    }

    return best_score != INT64_MIN;
}

const JevAi::Link* JevAi::GetCrewLink(UnitInfo* engineer) {
    // an Engineer lays about one connector in 2 turns, walks included, and a mine stands 11 turns after its order: one
    // Engineer per 4 connectors, up to 4 (bundle 119; b117: 8 connectors in the median, half of them ordered when the mine
    // stood, none for 55 of 164 mines, which then waited 5 turns in the median and 25 at the longest fifth)
    m_mine_crew.erase(std::remove_if(m_mine_crew.begin(), m_mine_crew.end(),
                                     [this](const auto& member) {
                                         return std::none_of(m_links.begin(), m_links.end(),
                                                             [&member](const Link& link) {
                                                                 return link.unit_type == MININGST &&
                                                                        link.mine == member.second;
                                                             }) ||
                                                [&member, this]() {
                                                    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(),
                                                              it_end = UnitsManager_MobileLandSeaUnits.End();
                                                         it != it_end; ++it) {
                                                        if ((*it).team == m_team && (*it).hits > 0 &&
                                                            (*it).GetId() == member.first) {
                                                            return false;
                                                        }
                                                    }

                                                    return true;
                                                }();
                                     }),
                      m_mine_crew.end());

    const auto member = std::find_if(m_mine_crew.begin(), m_mine_crew.end(),
                                     [engineer](const auto& item) { return item.first == engineer->GetId(); });
    const Link* result = nullptr;

    if (member != m_mine_crew.end()) {
        for (const Link& link : m_links) {
            if (link.unit_type == MININGST && link.mine == member->second) {
                result = &link;
            }
        }

        return result;
    }

    // the line first; one Engineer stays for the air defense once planes were seen, or when there are three or more
    const int32_t engineers = CountOwnUnits(ENGINEER);
    const int32_t reserve = engineers >= 3 || (engineers == 2 && m_enemy_air_seen) ? 1 : 0;

    if (static_cast<int32_t>(m_mine_crew.size()) >= engineers - reserve) {
        return nullptr;
    }

    int32_t nearest = INT32_MAX;

    for (const Link& link : m_links) {
        if (link.unit_type != MININGST) {
            continue;
        }

        int32_t left = 0;
        int32_t distance = INT32_MAX;

        for (const Point cell : link.connectors) {
            if (JevAi_IsSiteFree(m_team, CNCT_4W, cell)) {
                ++left;
                distance = std::min(distance, JevAi_GetDistance(cell, Point(engineer->grid_x, engineer->grid_y)));
            }
        }

        const auto crew = std::count_if(m_mine_crew.begin(), m_mine_crew.end(),
                                        [&link](const auto& item) { return item.second == link.mine; });

        if (left > 0 && crew < std::min(4, (left + 3) / 4) && distance < nearest) {
            nearest = distance;
            result = &link;
        }
    }

    if (result) {
        m_mine_crew.push_back({engineer->GetId(), result->mine});

        SDL_Log("Jev %s: Engineer at %s joins the crew of the Mining Station at %s.", GetTeamName(),
                JevAi_FormatPoint(Point(engineer->grid_x, engineer->grid_y)).c_str(),
                JevAi_FormatPoint(result->mine).c_str());
    }

    return result;
}

bool JevAi::IsLauncherEngineer(UnitInfo* engineer) {
    // two Engineers of three or more build the Missile Launchers (bundle 55; the user, 2026-11-18: launchers at turn 120
    // "should be much higher"; fm54-200: 193 launcher orders in 18 games against 1044 connectors and 1829 trips for raw
    // materials, each launcher 11 turns at x1)
    m_launcher_engineers.erase(std::remove_if(m_launcher_engineers.begin(), m_launcher_engineers.end(),
                                              [this](uint32_t id) {
                                                  for (auto it = UnitsManager_MobileLandSeaUnits.Begin(),
                                                            it_end = UnitsManager_MobileLandSeaUnits.End();
                                                       it != it_end; ++it) {
                                                      if ((*it).team == m_team && (*it).hits > 0 && (*it).GetId() == id) {
                                                          return false;
                                                      }
                                                  }

                                                  return true;
                                              }),
                               m_launcher_engineers.end());

    if (std::find(m_launcher_engineers.begin(), m_launcher_engineers.end(), engineer->GetId()) !=
        m_launcher_engineers.end()) {
        return true;
    }

    if (m_launcher_engineers.size() < 2 && CountOwnUnits(ENGINEER) >= 3) {
        m_launcher_engineers.push_back(engineer->GetId());

        SDL_Log("Jev %s: Engineer at %s becomes a launcher Engineer.", GetTeamName(),
                JevAi_FormatPoint(Point(engineer->grid_x, engineer->grid_y)).c_str());

        return true;
    }

    return false;
}

bool JevAi::FireDefenses() {
    // Missile Launchers with a shot left fire on Jev's turn at the visible enemy in range that hurts most: Missile
    // Crawlers first, then Rocket and Missile Launchers and Artillery, then Tanks and Scouts, the most damaged first.
    // Left to reaction fire they shoot at whatever comes first (the user, 2026-11-18: "Missile Launchers targeting
    // Crawlers first. yes good idea"; fm51noreach-200: Missile Crawlers killed 31 builders in the base from outside every
    // launcher's reach; a launcher's 11, 12 with the 7 Knights, outranges a Crawler's 10)
    const auto priority = [](ResourceID type) {
        switch (type) {
            case MISSLLCH:
                return 4;
            case ROCKTLCH:
            case ANTIMSSL:
            case ARTILLRY:
            case ARTYTRRT:
                return 3;
            case TANK:
            case SCOUT:
                return 2;
            default:
                return 1;
        }
    };

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        UnitInfo& launcher = *it;

        if (launcher.team != m_team || launcher.hits == 0 || launcher.GetUnitType() != ANTIMSSL || launcher.shots == 0 ||
            launcher.ammo == 0 || (launcher.GetOrder() != ORDER_SENTRY && launcher.GetOrder() != ORDER_AWAIT) ||
            std::find(m_defenses_fired.begin(), m_defenses_fired.end(), launcher.GetId()) != m_defenses_fired.end()) {
            continue;
        }

        const int32_t range = launcher.GetBaseValues()->GetAttribute(ATTRIB_RANGE);
        UnitInfo* best = nullptr;
        int32_t best_priority = 0;

        for (auto* list : {&UnitsManager_MobileLandSeaUnits, &UnitsManager_StationaryUnits}) {
            for (auto target = list->Begin(), target_end = list->End(); target != target_end; ++target) {
                if ((*target).team == m_team || (*target).team == PLAYER_TEAM_ALIEN || (*target).hits == 0 ||
                    !(*target).IsVisibleToTeam(m_team) || !Access_IsValidAttackTarget(&launcher, target->Get()) ||
                    !Access_IsWithinAttackRange(&launcher, (*target).grid_x, (*target).grid_y, range)) {
                    continue;
                }

                const int32_t value = priority((*target).GetUnitType());

                if (value > best_priority || (value == best_priority && best && (*target).hits < best->hits)) {
                    best = target->Get();
                    best_priority = value;
                }
            }
        }

        m_defenses_fired.push_back(launcher.GetId());

        if (!best) {
            continue;
        }

        SDL_Log("Jev %s: Missile Launcher at %s fires at the enemy %s at %s, no question.", GetTeamName(),
                JevAi_FormatPoint(Point(launcher.grid_x, launcher.grid_y)).c_str(), JevAi_GetUnitName(best).c_str(),
                JevAi_FormatPoint(Point(best->grid_x, best->grid_y)).c_str());

        m_unit = &launcher;
        m_last_action = Action::ATTACK;
        m_move_start = Point(launcher.grid_x, launcher.grid_y);
        launcher.SetEnemy(best);
        launcher.path = nullptr;
        launcher.move_to_grid_x = best->grid_x;
        launcher.move_to_grid_y = best->grid_y;

        UnitsManager_SetNewOrder(&launcher, ORDER_MOVE_TO_ATTACK, ORDER_STATE_EXECUTING_ORDER);

        ++m_turn_attacks;
        StartWait();
        m_state = State::WAIT_FOR_UNIT;

        return true;
    }

    return false;
}

void JevAi::DetermineResearch() {
    // Research Centres on attack, armor or hits: the one nearest its next level, as the classic AI picks among all
    // topics (AiPlayer::DetermineResearchProjects); upgrades without gold (bundle 54: the classic AI upgraded its planes
    // to 27-35 hits, Jev had no research and 0-8 credits a game)
    int32_t best_topic = RESEARCH_TOPIC_ATTACK;

    for (const int32_t topic : {RESEARCH_TOPIC_ARMOR, RESEARCH_TOPIC_HITS}) {
        if (UnitsManager_TeamInfo[m_team].research_topics[topic].turns_to_complete <
            UnitsManager_TeamInfo[m_team].research_topics[best_topic].turns_to_complete) {
            best_topic = topic;
        }
    }

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        if ((*it).team == m_team && (*it).GetUnitType() == RESEARCH && (*it).GetOrder() == ORDER_POWER_ON &&
            (*it).GetOrderState() != ORDER_STATE_INIT && (*it).research_topic != best_topic) {
            ResearchMenu_UpdateResearchProgress(m_team, (*it).research_topic, -1);
            (*it).research_topic = best_topic;
            ResearchMenu_UpdateResearchProgress(m_team, (*it).research_topic, 1);
        }
    }
}

bool JevAi::ReleaseFinishedUnit() {
    for (auto* list : {&UnitsManager_StationaryUnits, &UnitsManager_MobileLandSeaUnits}) {
        for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
            UnitInfo& unit = *it;

            if (unit.team != m_team || unit.hits == 0 || unit.GetOrder() != ORDER_BUILD ||
                unit.GetOrderState() != ORDER_STATE_UNIT_READY || !unit.GetParent()) {
                continue;
            }

            // same exit search as the classic TaskActivate: walk around the parent's outline
            const bool is_factory = (unit.flags & STATIONARY) != 0;
            UnitInfo* parent = is_factory ? &unit : unit.GetParent();
            UnitInfo* leaving = is_factory ? unit.GetParent() : &unit;
            const int32_t size = (parent->flags & BUILDING) ? 2 : 1;
            Point position(parent->grid_x - 1, parent->grid_y + size);

            for (int32_t direction = 0; direction < 8; direction += 2) {
                for (int32_t range = 0; range < size + 1; ++range) {
                    position += DIRECTION_OFFSETS[direction];

                    if (Access_IsAccessible(leaving->GetUnitType(), m_team, position.x, position.y,
                                            AccessModifier_SameClassBlocks)) {
                        SDL_Log("Jev %s: %s leaves %s to %s.", GetTeamName(), JevAi_GetUnitName(leaving).c_str(),
                                JevAi_GetUnitName(parent).c_str(), JevAi_FormatPoint(position).c_str());

                        if (is_factory) {
                            unit.move_to_grid_x = position.x;
                            unit.move_to_grid_y = position.y;
                            unit.SetParent(leaving);

                            UnitsManager_SetNewOrder(&unit, ORDER_ACTIVATE, ORDER_STATE_EXECUTING_ORDER);

                            if (leaving->flags & MOBILE_LAND_UNIT) {
                                m_units.push_back(SmartPointer<UnitInfo>(leaving));
                            }

                        } else {
                            unit.move_to_grid_x = position.x;
                            unit.move_to_grid_y = position.y;

                            UnitsManager_SetNewOrder(&unit, ORDER_ACTIVATE, ORDER_STATE_IN_TRANSITION);
                        }

                        m_unit = &unit;
                        m_last_action = Action::STAY;
                        m_move_start = Point(unit.grid_x, unit.grid_y);
                        StartWait();
                        m_state = State::WAIT_FOR_UNIT;

                        return true;
                    }
                }
            }

            if (ClearExit(parent)) {
                return true;
            }

            SDL_Log("Jev %s: no free cell around %s for %s.", GetTeamName(), JevAi_GetUnitName(parent).c_str(),
                    JevAi_GetUnitName(leaving).c_str());

            // why, once a turn: what stands on each cell around it, and why its own units there were not moved
            if (m_exit_logged_turn != GameManager_TurnCounter) {
                std::string cells;

                m_exit_logged_turn = GameManager_TurnCounter;

                for (const Point cell : JevAi_GetOutline(Point(parent->grid_x, parent->grid_y), size)) {
                    std::string what;

                    if (!JevAi_IsInsideMap(cell)) {
                        what = "off the map";

                    } else if (UnitInfo* own = Access_GetTeamUnit(cell.x, cell.y, m_team, MOBILE_LAND_UNIT)) {
                        what = JevAi_GetUnitName(own) + " (order " + UnitsManager_Orders[own->GetOrder()] +
                               ", moves left " + std::to_string(own->speed) +
                               (Task_IsReadyToTakeOrders(own) ? "" : ", not ready") +
                               (std::find(m_turn_cleared_units.begin(), m_turn_cleared_units.end(), own->GetId()) !=
                                        m_turn_cleared_units.end()
                                    ? ", moved aside already"
                                    : "") +
                               ")";

                    } else if (UnitInfo* building = Access_GetTeamBuilding(m_team, cell.x, cell.y)) {
                        what = JevAi_GetUnitName(building);

                    } else if (Access_IsAccessible(leaving->GetUnitType(), m_team, cell.x, cell.y,
                                                   AccessModifier_SameClassBlocks)) {
                        what = "free";

                    } else {
                        what = "blocked ground or another team's unit";
                    }

                    cells += (cells.empty() ? "" : "; ") + JevAi_FormatPoint(cell) + " " + what;
                }

                SDL_Log("Jev %s: around %s: %s.", GetTeamName(), JevAi_GetUnitName(parent).c_str(), cells.c_str());
            }
        }
    }

    return false;
}

void JevAi::BalanceEconomy() {
    // what a human does in the allocation menu: mine enough fuel for every power generator, then raw materials,
    // then gold, and switch on the generators the fuel can run
    std::vector<Complex*> complexes;

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        if ((*it).team == m_team && (*it).hits > 0 && (*it).GetComplex() &&
            std::find(complexes.begin(), complexes.end(), (*it).GetComplex()) == complexes.end()) {
            complexes.push_back((*it).GetComplex());
        }
    }

    const int32_t generator_fuel = Cargo_GetFuelConsumptionRate(POWGEN);

    for (Complex* complex : complexes) {
        int32_t generators = 0;
        // Power Stations burn 6 fuel for 6 power; their fuel is kept like the generators' (review 2026-11-14)
        int32_t stations = 0;
        int32_t stations_on = 0;
        // the power the complex's buildings want, those switched off for want of power included
        int32_t demand = 0;

        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
             ++it) {
            if ((*it).GetComplex() == complex && (*it).hits > 0 && (*it).GetOrder() != ORDER_IDLE) {
                generators += (*it).GetUnitType() == POWGEN;
                stations += (*it).GetUnitType() == POWERSTN;
                stations_on += (*it).GetUnitType() == POWERSTN && (*it).GetOrder() == ORDER_POWER_ON;
                demand += std::max(0, Cargo_GetPowerConsumptionRate((*it).GetUnitType()));
            }
        }

        // fuel only for the generators the demand needs, and one spare (Fable's build order review, 2026-11-16:
        // every generator that stood took 2 fuel, 3 to 4 generators for a demand of 1 to 2, the landing mine fell
        // from 12 raw a turn to 8 in every je33-200 game)
        // and not for a Power Station that is off and that the demand does not take; a running one keeps its fuel (bundle
        // 121; b119: 0.3 to 0.9 of them off from turn 81, 6 fuel each, 2 to 6 fuel a turn mined and lost)
        const int32_t station_power = -Cargo_GetPowerConsumptionRate(POWERSTN);
        const int32_t stations_needed =
            std::max(stations_on, std::min(stations, (demand + 1 + station_power - 1) / station_power));
        const int32_t generators_needed = std::clamp(demand + 1 - station_power * stations_needed, 0, generators);
        int32_t fuel_needed =
            generators_needed * generator_fuel + stations_needed * Cargo_GetFuelConsumptionRate(POWERSTN);
        int32_t fuel_mined = 0;
        // a Gold Refinery turns gold into credits: its gold comes right after the generators' fuel
        int32_t gold_needed = 0;

        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
             ++it) {
            if ((*it).GetComplex() == complex && (*it).GetUnitType() == COMMTWR && (*it).hits > 0 &&
                (*it).GetOrder() != ORDER_IDLE) {
                gold_needed += Cargo_GetGoldConsumptionRate(COMMTWR);
            }
        }

        std::vector<UnitInfo*> mines;

        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
             ++it) {
            if ((*it).GetComplex() == complex && (*it).GetUnitType() == MININGST && (*it).hits > 0 &&
                ((*it).GetOrder() == ORDER_POWER_ON || (*it).GetOrder() == ORDER_POWER_OFF ||
                 (*it).GetOrder() == ORDER_AWAIT)) {
                (*it).fuel_mining = 0;
                mines.push_back(it->Get());
            }
        }

        // fuel first where it costs no raw materials, then at their cost, from the running mines; then from the others
        // (bundle 121; b119: 1 to 4 raw materials a turn given up for fuel that was lost, 208 a game)
        for (const bool running : {true, false}) {
            for (const bool room_only : {true, false}) {
                for (UnitInfo* mine : mines) {
                    if ((mine->GetOrder() == ORDER_POWER_ON) == running && fuel_needed > 0) {
                        const int32_t room =
                            room_only ? std::max(0, 16 - static_cast<int32_t>(mine->raw_mining_max)) : 16;
                        const int32_t fuel = std::clamp(std::min<int32_t>(mine->fuel_mining_max, room) -
                                                            static_cast<int32_t>(mine->fuel_mining),
                                                        0, fuel_needed);

                        mine->fuel_mining += fuel;
                        fuel_needed -= fuel;
                    }
                }
            }
        }

        for (UnitInfo* mine : mines) {
            UnitInfo& station = *mine;
            int32_t capacity = 16 - station.fuel_mining;

            const int32_t refinery_gold =
                std::min<int32_t>({station.gold_mining_max, std::max(0, gold_needed), capacity});
            capacity -= refinery_gold;
            gold_needed -= refinery_gold;
            station.raw_mining = std::min<int32_t>(station.raw_mining_max, capacity);
            capacity -= station.raw_mining;
            station.gold_mining = std::min<int32_t>(station.gold_mining_max, refinery_gold + capacity);
            capacity -= station.gold_mining - refinery_gold;

            // spare capacity goes to more fuel
            const int32_t extra_fuel = std::min<int32_t>(station.fuel_mining_max - station.fuel_mining, capacity);

            station.fuel_mining += extra_fuel;
            station.total_mining = station.raw_mining + station.fuel_mining + station.gold_mining;
            if (station.GetOrder() == ORDER_POWER_ON) {
                fuel_mined += station.fuel_mining;
            }
        }

        // Recover the mine and its generators together. Waiting for mined fuel before powering a stopped fuel
        // mine deadlocks an empty network. The normal allocation manager checks the combined next-turn balance
        // and shuts down anything it cannot supply; it does not grant free fuel or power.
        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
             ++it) {
            if ((*it).GetComplex() == complex && (*it).GetUnitType() == MININGST && (*it).hits > 0 &&
                (*it).fuel_mining > 0 &&
                ((*it).GetOrder() == ORDER_POWER_OFF || (*it).GetOrder() == ORDER_AWAIT)) {
                UnitsManager_SetNewOrder(it->Get(), ORDER_POWER_ON, ORDER_STATE_INIT);
                ProductionManager_OptimizeProduction(m_team, complex, nullptr, false);
            }
        }

        Access_UpdateResourcesTotal(complex);

        // Recovery may have changed which mines can run.
        fuel_mined = 0;
        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
             ++it) {
            if ((*it).GetComplex() == complex && (*it).GetUnitType() == MININGST && (*it).hits > 0 &&
                (*it).GetOrder() == ORDER_POWER_ON) {
                fuel_mined += (*it).fuel_mining;
            }
        }

        int32_t generators_on = 0;
        int32_t station_fuel_on = 0;

        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
             ++it) {
            if ((*it).GetComplex() == complex && (*it).hits > 0 && (*it).GetOrder() == ORDER_POWER_ON) {
                generators_on += (*it).GetUnitType() == POWGEN;
                station_fuel_on += (*it).GetUnitType() == POWERSTN ? Cargo_GetFuelConsumptionRate(POWERSTN) : 0;
            }
        }

        // generators beyond the demand go off: their fuel is mined as raw materials instead
        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End();
             it != it_end && generators_on > generators_needed; ++it) {
            if ((*it).GetComplex() == complex && (*it).GetUnitType() == POWGEN && (*it).hits > 0 &&
                (*it).GetOrder() == ORDER_POWER_ON) {
                UnitsManager_SetNewOrder(it->Get(), ORDER_POWER_OFF, ORDER_STATE_INIT);

                --generators_on;
            }
        }

        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
             ++it) {
            if ((*it).GetComplex() == complex && (*it).GetUnitType() == POWGEN && (*it).hits > 0 &&
                (*it).GetOrder() == ORDER_POWER_OFF && generators_on < generators_needed &&
                fuel_mined >= station_fuel_on + (generators_on + 1) * generator_fuel) {
                UnitsManager_SetNewOrder(it->Get(), ORDER_POWER_ON, ORDER_STATE_INIT);

                ++generators_on;
            }
        }

        // a Mining Station is the base's income and its only fuel: it gets power before the rest, as a human player
        // would switch it on; a fuel mine may take the power of an Eco-sphere, since its fuel runs more generators
        int32_t power_left = complex->power;
        int32_t workers_left = complex->workers;
        Cargo stock;
        Cargo stock_capacity;

        complex->GetCargoInfo(stock, stock_capacity);

        // with raw materials in store, an Eco-sphere's point outranks a mine that gives no fuel
        constexpr int32_t raw_reserve = 50;
        bool eco_waits = false;

        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
             ++it) {
            eco_waits = eco_waits || ((*it).GetComplex() == complex && (*it).GetUnitType() == GREENHSE &&
                                      (*it).hits > 0 &&
                                      ((*it).GetOrder() == ORDER_POWER_OFF || (*it).GetOrder() == ORDER_AWAIT));
        }

        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
             ++it) {
            UnitInfo& mine = *it;

            if (mine.GetComplex() != complex || mine.GetUnitType() != MININGST || mine.hits == 0 ||
                (mine.GetOrder() != ORDER_POWER_OFF && mine.GetOrder() != ORDER_AWAIT) ||
                (eco_waits && mine.fuel_mining_max == 0 && stock.raw >= raw_reserve)) {
                continue;
            }

            if (power_left < Cargo_GetPowerConsumptionRate(MININGST) && mine.fuel_mining_max > 0) {
                for (auto it2 = UnitsManager_StationaryUnits.Begin(), it2_end = UnitsManager_StationaryUnits.End();
                     it2 != it2_end; ++it2) {
                    if ((*it2).GetComplex() == complex && (*it2).GetUnitType() == GREENHSE &&
                        (*it2).GetOrder() == ORDER_POWER_ON) {
                        SDL_Log("Jev %s: the Eco-sphere at %s gives its power to the Mining Station at %s.",
                                GetTeamName(), JevAi_FormatPoint(Point((*it2).grid_x, (*it2).grid_y)).c_str(),
                                JevAi_FormatPoint(Point(mine.grid_x, mine.grid_y)).c_str());

                        UnitsManager_SetNewOrder(it2->Get(), ORDER_POWER_OFF, ORDER_STATE_INIT);

                        power_left += Cargo_GetPowerConsumptionRate(GREENHSE);
                        workers_left += Cargo_GetLifeConsumptionRate(GREENHSE);
                        break;
                    }
                }
            }

            if (power_left >= Cargo_GetPowerConsumptionRate(MININGST)) {
                UnitsManager_SetNewOrder(it->Get(), ORDER_POWER_ON, ORDER_STATE_INIT);

                power_left -= Cargo_GetPowerConsumptionRate(MININGST);
            }
        }

        // an Eco-sphere only scores while it works

        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
             ++it) {
            if ((*it).GetComplex() == complex && (*it).GetUnitType() == GREENHSE && (*it).hits > 0 &&
                ((*it).GetOrder() == ORDER_POWER_OFF || (*it).GetOrder() == ORDER_AWAIT) &&
                power_left >= Cargo_GetPowerConsumptionRate(GREENHSE) &&
                workers_left >= Cargo_GetLifeConsumptionRate(GREENHSE)) {
                UnitsManager_SetNewOrder(it->Get(), ORDER_POWER_ON, ORDER_STATE_INIT);

                power_left -= Cargo_GetPowerConsumptionRate(GREENHSE);
                workers_left -= Cargo_GetLifeConsumptionRate(GREENHSE);
            }
        }

        // an Eco-sphere still without power takes a factory's: the engine shuts Eco-spheres down before factories
        // (ProductionManager: research, Eco-spheres, Gold Refinery, then industry), but points win the game; not while
        // enemies are near the base, when the factories' units come first (j9b-bundle9b: Eco-spheres off 1 to 26
        // turns a game)
        const bool threatened = std::any_of(m_threats.begin(), m_threats.end(), [](const Threat& threat) {
            return threat.near_base > 0 && GameManager_TurnCounter - threat.turn <= 1;
        });

        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End();
             it != it_end && !threatened; ++it) {
            UnitInfo& eco = *it;
            bool halted = false;

            if (eco.GetComplex() != complex || eco.GetUnitType() != GREENHSE || eco.hits == 0 ||
                (eco.GetOrder() != ORDER_POWER_OFF && eco.GetOrder() != ORDER_AWAIT) ||
                workers_left < Cargo_GetLifeConsumptionRate(GREENHSE)) {
                continue;
            }

            // first a mine that gives no fuel while the base has raw materials in store
            for (auto it2 = UnitsManager_StationaryUnits.Begin(), it2_end = UnitsManager_StationaryUnits.End();
                 it2 != it2_end && power_left < Cargo_GetPowerConsumptionRate(GREENHSE) && stock.raw >= raw_reserve;
                 ++it2) {
                if ((*it2).GetComplex() == complex && (*it2).GetUnitType() == MININGST && (*it2).hits > 0 &&
                    (*it2).GetOrder() == ORDER_POWER_ON && (*it2).fuel_mining_max == 0) {
                    SDL_Log("Jev %s: the Mining Station at %s gives its power to the Eco-sphere at %s: the base stores %d "
                            "raw materials.",
                            GetTeamName(), JevAi_FormatPoint(Point((*it2).grid_x, (*it2).grid_y)).c_str(),
                            JevAi_FormatPoint(Point(eco.grid_x, eco.grid_y)).c_str(), stock.raw);

                    UnitsManager_SetNewOrder(it2->Get(), ORDER_POWER_OFF, ORDER_STATE_INIT);

                    power_left += Cargo_GetPowerConsumptionRate(MININGST);
                }
            }

            for (auto it2 = UnitsManager_StationaryUnits.Begin(), it2_end = UnitsManager_StationaryUnits.End();
                 it2 != it2_end && power_left < Cargo_GetPowerConsumptionRate(GREENHSE); ++it2) {
                UnitInfo& factory = *it2;

                if (factory.GetComplex() == complex && JevAi_IsFactory(factory.GetUnitType()) && factory.hits > 0 &&
                    factory.GetOrder() == ORDER_BUILD && factory.GetOrderState() != ORDER_STATE_BUILD_CANCEL &&
                    factory.GetOrderState() != ORDER_STATE_BUILD_ABORT &&
                    factory.GetOrderState() != ORDER_STATE_UNIT_READY) {
                    SDL_Log("Jev %s: %s halts so that the Eco-sphere at %s has power.", GetTeamName(),
                            JevAi_GetUnitName(&factory).c_str(), JevAi_FormatPoint(Point(eco.grid_x, eco.grid_y)).c_str());

                    // as the engine halts a factory it cannot supply (ProductionManager::ValidateIndustry); the halt
                    // takes effect later (CancelBuilding), so the Eco-sphere is switched on in a later pass, once the
                    // factory reads halted: switched on now, the engine would see a deficit and switch it off again
                    // (review 2026-11-14)
                    UnitsManager_SetNewOrder(&factory, ORDER_BUILD, ORDER_STATE_BUILD_ABORT);

                    halted = true;
                    break;
                }
            }

            if (halted) {
                break;
            }

            if (power_left >= Cargo_GetPowerConsumptionRate(GREENHSE)) {
                UnitsManager_SetNewOrder(&eco, ORDER_POWER_ON, ORDER_STATE_INIT);

                power_left -= Cargo_GetPowerConsumptionRate(GREENHSE);
                workers_left -= Cargo_GetLifeConsumptionRate(GREENHSE);
            }
        }

        // research upgrades attack, armor and hits: a Research Center starts off and nothing else switches it on (bundle 131;
        // b129: 1.5 stood, none was ever on, turns 161-200: a Jev Tank did 3.5 damage to a Tank, classic's 8.1)
        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End();
             it != it_end; ++it) {
            if ((*it).GetComplex() == complex && (*it).GetUnitType() == RESEARCH && (*it).hits > 0 &&
                ((*it).GetOrder() == ORDER_POWER_OFF || (*it).GetOrder() == ORDER_AWAIT) &&
                power_left >= Cargo_GetPowerConsumptionRate(RESEARCH) &&
                workers_left >= Cargo_GetLifeConsumptionRate(RESEARCH)) {
                UnitsManager_SetNewOrder(it->Get(), ORDER_POWER_ON, ORDER_STATE_INIT);

                power_left -= Cargo_GetPowerConsumptionRate(RESEARCH);
                workers_left -= Cargo_GetLifeConsumptionRate(RESEARCH);
            }
        }

        // the mines that waited for the Eco-spheres take the power left
        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End();
             it != it_end && eco_waits; ++it) {
            if ((*it).GetComplex() == complex && (*it).GetUnitType() == MININGST && (*it).hits > 0 &&
                ((*it).GetOrder() == ORDER_POWER_OFF || (*it).GetOrder() == ORDER_AWAIT) &&
                power_left >= Cargo_GetPowerConsumptionRate(MININGST)) {
                UnitsManager_SetNewOrder(it->Get(), ORDER_POWER_ON, ORDER_STATE_INIT);

                power_left -= Cargo_GetPowerConsumptionRate(MININGST);
            }
        }
    }
}

bool JevAi::FactoriesBusy() const {
    // every Heavy Vehicle Plant produces: none idle, waiting to release a unit or halted. The Light Vehicle Plant makes
    // no combat units and often has nothing to make (mock m-b12-w9: it chose nothing while 700 raw materials piled up).
    // From 4 plants on, one may rest between jobs (bundle 147; lh142: with 200+ raw stored after turn 120 the plants
    // produced 84% of the time, yet one of about 7 was between jobs on 625 of 651 turns, so no plant was added)
    int32_t factories = 0;
    int32_t resting = 0;

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        if ((*it).team != m_team || (*it).hits == 0 || (*it).GetUnitType() != LANDPLT) {
            continue;
        }

        ++factories;

        if ((*it).GetOrder() != ORDER_BUILD || (*it).GetBuildList().GetCount() == 0 ||
            (*it).GetOrderState() == ORDER_STATE_UNIT_READY || (*it).GetOrderState() == ORDER_STATE_BUILD_CANCEL ||
            (*it).GetOrderState() == ORDER_STATE_BUILD_ABORT) {
            ++resting;
        }
    }

    return factories > 0 && resting <= (factories >= 4 ? 1 : 0);
}

int32_t JevAi::CountIdleHeavyPlants() const {
    int32_t idle = 0;

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        idle += (*it).team == m_team && (*it).hits > 0 && (*it).GetUnitType() == LANDPLT &&
                (*it).GetOrder() == ORDER_AWAIT;
    }

    return idle;
}

int32_t JevAi::GetOpenDefendPlaces() const {
    int32_t anti_air = 0;
    const int32_t combat = CountDefenders(&anti_air) - anti_air;

    return m_defend_size + m_surplus_places - combat - CountInProduction(true, false, false);
}

bool JevAi::IsStoreFull(int32_t raw_stock, int32_t raw_capacity) {
    // 90% of a store of at least 200: a full store cannot rise, so HasRawSurplus never sees it
    return raw_stock >= 200 && raw_stock * 10 >= raw_capacity * 9;
}

void JevAi::AdjustFactorySpeed(int32_t raw_stock) {
    // raw materials piling up are the signal to build more (the user, 2026-11-14: queue in the factories, also at
    // higher speed, at least for a while). x2 takes 4 times the raw materials a turn for twice the speed, x4 12 times
    // (Cargo_GetRawConsumptionRate): a Heavy Vehicle Plant 3, 12 and 36 a turn. A human player does it in the build
    // menu: a halted factory keeps its progress and resumes at the new speed (UnitInfo::BuildOrder).
    // j11-bundle11: x2 and x4 were offered 10 to 20 times a game and never chosen.
    constexpr int32_t reserve = 20;
    Complex* base = GetEconomyComplex();

    if (!base) {
        return;
    }

    Cargo materials;
    Cargo capacity;

    base->GetCargoInfo(materials, capacity);

    const auto set_rate = [this, base](UnitInfo& factory, int32_t rate) {
        const int32_t old_rate = factory.GetBuildRate();

        factory.SetBuildRate(rate);
        Access_UpdateResourcesTotal(base);

        // the engine halts a factory the base cannot supply next turn
        if (base->material < 0) {
            factory.SetBuildRate(old_rate);
            Access_UpdateResourcesTotal(base);

            return false;
        }

        return true;
    };

    // back to normal speed, one factory a turn, as the stock runs low or stops piling up
    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        UnitInfo& factory = *it;

        if (factory.team != m_team || factory.hits == 0 || !JevAi_IsFactory(factory.GetUnitType()) ||
            factory.GetBuildRate() <= 1) {
            continue;
        }

        const int32_t fast = static_cast<int32_t>(m_fast_factories.size());

        const bool overflow_over =
            !m_raw_surplus && materials.raw * 10 < capacity.raw * 8 &&
            std::find(m_overflow_factories.begin(), m_overflow_factories.end(), factory.GetId()) !=
                m_overflow_factories.end();

        if (raw_stock < reserve + 12 * fast || (!m_raw_surplus && raw_stock < 40) || overflow_over ||
            factory.GetComplex() != base) {
            set_rate(factory, 1);
            m_overflow_factories.erase(
                std::remove(m_overflow_factories.begin(), m_overflow_factories.end(), factory.GetId()),
                m_overflow_factories.end());

            SDL_Log("Jev %s: %s produces at normal speed again, %d raw materials stored.", GetTeamName(),
                    JevAi_GetUnitName(&factory).c_str(), raw_stock);

            m_fast_factories.erase(std::remove(m_fast_factories.begin(), m_fast_factories.end(), factory.GetId()),
                                   m_fast_factories.end());

            return;
        }
    }

    // forget factories that finished or stopped
    m_fast_factories.erase(std::remove_if(m_fast_factories.begin(), m_fast_factories.end(),
                                          [this](uint32_t id) {
                                              for (auto it = UnitsManager_StationaryUnits.Begin(),
                                                        it_end = UnitsManager_StationaryUnits.End();
                                                   it != it_end; ++it) {
                                                  if ((*it).GetId() == id) {
                                                      return (*it).hits == 0 || (*it).GetBuildRate() <= 1;
                                                  }
                                              }

                                              return true;
                                          }),
                           m_fast_factories.end());

    // a full store cannot rise, so it is no surplus (HasRawSurplus), and what is mined into it is lost: x2 then costs nothing
    // (bundle 125; b121: a store at 90% or more on 30% of the turns 101-180, in 37 of 40 games, 0.9 of 3.8 working plants at
    // x2)
    if (!m_raw_surplus && !IsStoreFull(materials.raw, capacity.raw)) {
        return;
    }

    // what the free builders will take this turn for their dearest building comes first (j12-bundle12 world 9: a
    // Constructor took 56 to 60 raw materials right after a factory switched to x2, which switched back the next turn)
    int32_t builders_need = 0;

    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        if ((*it).team == m_team && (*it).hits > 0 && JevAi_IsBuilder((*it).GetUnitType()) &&
            !((*it).GetOrder() == ORDER_BUILD && (*it).GetBuildList().GetCount() > 0)) {
            builders_need += std::max(0, GetDearestBuildCost((*it).GetUnitType()) - (*it).storage);
        }
    }

    const int32_t spare_stock = raw_stock - builders_need;

    // faster, one factory a turn: x2 while the stock pays the extra 9 a turn for 5 turns besides the reserve (bundle
    // 108: never x4, which triples the cost)
    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        UnitInfo& factory = *it;

        if (factory.team != m_team || factory.hits == 0 || !JevAi_IsFactory(factory.GetUnitType()) ||
            factory.GetComplex() != base || factory.GetOrder() != ORDER_BUILD ||
            factory.GetBuildList().GetCount() == 0 || factory.GetOrderState() == ORDER_STATE_UNIT_READY ||
            factory.build_time <= 1 || factory.GetBuildRate() >= 2) {
            continue;
        }

        const int32_t fast = static_cast<int32_t>(m_fast_factories.size());
        const int32_t rate = 2;
        const int32_t extra = Cargo_GetRawConsumptionRate(factory.GetUnitType(), rate) -
                              Cargo_GetRawConsumptionRate(factory.GetUnitType(), factory.GetBuildRate());

        if (spare_stock < reserve + 5 * extra + 12 * fast) {
            continue;
        }

        if (set_rate(factory, rate)) {
            SDL_Log("Jev %s: raw materials pile up (%d stored): %s produces its %s at x%d speed, %d raw materials a "
                    "turn.",
                    GetTeamName(), raw_stock, JevAi_GetUnitName(&factory).c_str(),
                    JevAi_GetTypeName(factory.GetConstructedUnitType()).c_str(), rate,
                    Cargo_GetRawConsumptionRate(factory.GetUnitType(), rate));

            if (std::find(m_fast_factories.begin(), m_fast_factories.end(), factory.GetId()) ==
                m_fast_factories.end()) {
                m_fast_factories.push_back(factory.GetId());
            }

            if (!m_raw_surplus) {
                m_overflow_factories.push_back(factory.GetId());
            }

            return;
        }
    }
}

UnitInfo* JevAi::FindIdleFactory() const {
    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        UnitInfo& unit = *it;

        // a factory that is still expanding after construction is not connected to the base yet
        const auto order = unit.GetOrder();
        const bool is_settled = (order == ORDER_AWAIT || order == ORDER_POWER_ON || order == ORDER_POWER_OFF ||
                                 order == ORDER_HALT_BUILDING || order == ORDER_HALT_BUILDING_2) &&
                                unit.GetOrderState() == ORDER_STATE_EXECUTING_ORDER;

        if (unit.team == m_team && unit.hits > 0 && JevAi_IsFactory(unit.GetUnitType()) && is_settled &&
            std::find(m_handled.begin(), m_handled.end(), SmartPointer<UnitInfo>(&unit)) == m_handled.end()) {
            // a factory halted for lack of power or materials is asked again only when it could run: asking it every
            // turn only repeats the same choice (b13 world 3: "produce a Tank" 64 times)
            if ((order == ORDER_HALT_BUILDING || order == ORDER_HALT_BUILDING_2) && unit.GetComplex()) {
                const Cargo balance = ProductionManager_PreviewProduction(m_team, unit.GetComplex(), &unit);

                if (balance.raw < 0 || balance.fuel < 0 || balance.gold < 0 || balance.power < 0 || balance.life < 0) {
                    continue;
                }
            }

            return &unit;
        }
    }

    return nullptr;
}

void JevAi::ComputeReach(UnitInfo* unit) {
    // the costs a move order's path request uses (Paths_RequestPath, PathsManager): cell costs in quarter movement
    // points, diagonal steps 1.5 times, each step rounded up to whole points as Paths_CalculateStep charges them
    const Point size = ResourceManager_MapSize;
    AccessMap map(ResourceManager_GetActiveWorld());
    std::vector<std::pair<int32_t, int32_t>> queue;
    const auto later = [](const std::pair<int32_t, int32_t>& a, const std::pair<int32_t, int32_t>& b) {
        return a.first > b.first;
    };

    map.Init(unit, AccessModifier_SameClassBlocks, CAUTION_LEVEL_NONE);
    m_reach.assign(size.x * size.y, -1);

    if (!JevAi_IsInsideMap(Point(unit->grid_x, unit->grid_y))) {
        return;
    }

    m_reach[unit->grid_x * size.y + unit->grid_y] = 0;
    queue.push_back({0, unit->grid_x * size.y + unit->grid_y});

    while (!queue.empty()) {
        std::pop_heap(queue.begin(), queue.end(), later);
        const auto [cost, index] = queue.back();
        queue.pop_back();

        if (cost > m_reach[index]) {
            continue;
        }

        const Point cell(index / size.y, index % size.y);

        for (int32_t direction = 0; direction < 8; ++direction) {
            const Point next = cell + DIRECTION_OFFSETS[direction];

            if (!JevAi_IsInsideMap(next)) {
                continue;
            }

            int32_t step = map(next.x, next.y) & 0x1F;

            if (step == 0) {
                continue;
            }

            if (DIRECTION_OFFSETS[direction].x != 0 && DIRECTION_OFFSETS[direction].y != 0) {
                step = (step * 3) / 2;
            }

            const int32_t next_cost = cost + (step + 3) / 4;
            const int32_t next_index = next.x * size.y + next.y;

            if (m_reach[next_index] < 0 || next_cost < m_reach[next_index]) {
                m_reach[next_index] = next_cost;
                queue.push_back({next_cost, next_index});
                std::push_heap(queue.begin(), queue.end(), later);
            }
        }
    }
}

int32_t JevAi::GetReachCost(Point cell) const {
    if (!JevAi_IsInsideMap(cell) || m_reach.size() != static_cast<size_t>(ResourceManager_MapSize.x) *
                                                          static_cast<size_t>(ResourceManager_MapSize.y)) {
        return -1;
    }

    return m_reach[cell.x * ResourceManager_MapSize.y + cell.y];
}

void JevAi::AddMoveOptions(UnitInfo* unit) {
    const Point position(unit->grid_x, unit->grid_y);
    const int32_t scan = unit->GetBaseValues()->GetAttribute(ATTRIB_SCAN);
    const int32_t speed = unit->speed;
    const bool is_builder = JevAi_IsBuilder(unit->GetUnitType());
    const bool is_military = !JevAi_IsConstructionUnit(unit->GetUnitType());
    const int32_t danger_here = GetDanger(unit, position, nullptr);
    const bool air_threat_here = IsAirThreatened(unit, position);
    Point base;
    const bool has_base = GetBasePosition(base);
    int32_t nearest_enemy;

    if (speed == 0) {
        return;
    }

    for (int32_t direction = 0; direction < 8; ++direction) {
        const bool is_diagonal = DIRECTION_OFFSETS[direction].x != 0 && DIRECTION_OFFSETS[direction].y != 0;
        const int32_t full = is_diagonal ? std::max(1, speed * 2 / 3) : speed;
        const int32_t distances[2] = {std::max(1, full / 2), full};

        for (int32_t i = 0; i < 2; ++i) {
            if (i == 1 && distances[1] == distances[0]) {
                continue;
            }

            Point destination = position;

            destination.x += DIRECTION_OFFSETS[direction].x * distances[i];
            destination.y += DIRECTION_OFFSETS[direction].y * distances[i];

            if (!JevAi_IsInsideMap(destination) ||
                !Access_IsAccessible(unit->GetUnitType(), m_team, destination.x, destination.y,
                                     AccessModifier_SameClassBlocks)) {
                continue;
            }

            // factory exits stay free for the units they release
            if (IsFactoryExit(destination)) {
                continue;
            }

            // a straight line can cross buildings, water or rough ground: offer only what the unit reaches this turn
            const int32_t reach = GetReachCost(destination);

            if (reach < 0 || reach > speed) {
                continue;
            }

            const int32_t revealed = CountUnexplored(destination, scan);
            const int32_t danger = GetDanger(unit, destination, &nearest_enemy);

            // builders only move to build, to refill or to get out of danger; surveyors only move where it is safe
            if ((is_builder && danger >= danger_here) || (!is_military && danger > 0 && danger >= danger_here)) {
                continue;
            }

            std::string facts = std::string(is_builder ? "move away from danger " : "move ") +
                                JevAi_DirectionNames[direction] + " " + std::to_string(distances[i]) + " cells to " +
                                JevAi_FormatPoint(destination) + ": reveals " + std::to_string(revealed) +
                                " unexplored cells, danger " + std::to_string(danger);
            json data = {{"action", "move"},         {"direction", JevAi_DirectionNames[direction]},
                         {"distance", distances[i]}, {"to", JevAi_PointData(destination)},
                         {"revealed", revealed},     {"danger", danger}};

            if (is_builder) {
                data["away_from_danger"] = true;
            }

            if (is_military && has_base) {
                facts += ", " + std::to_string(JevAi_GetDistance(destination, base)) + " cells from your base";
                data["from_base"] = JevAi_GetDistance(destination, base);

                const int32_t builder_distance = GetDistanceToOwnBuilder(destination);

                if (builder_distance >= 0) {
                    facts += ", " + std::to_string(builder_distance) + " cells from your nearest builder";
                    data["from_builder"] = builder_distance;
                }
            }

            if (revealed == 0) {
                facts +=
                    ", nearest unexplored cell " + std::to_string(GetDistanceToUnexplored(destination)) + " cells away";
                data["nearest_unexplored"] = GetDistanceToUnexplored(destination);
            }

            if (nearest_enemy >= 0) {
                facts += ", nearest known enemy " + std::to_string(nearest_enemy) + " cells away";
                data["nearest_enemy"] = nearest_enemy;
            }

            if (air_threat_here && IsUnderAirCover(destination)) {
                facts += ", under your air defense";
                data["air_cover"] = true;
            }

            if (unit->GetUnitType() == SURVEYOR) {
                int16_t raw;
                int16_t gold;
                int16_t fuel;

                // only what the team has surveyed, and how much there is still unsurveyed
                Survey_GetTotalResourcesInArea(destination.x - 1, destination.y - 1, 2, &raw, &gold, &fuel, false,
                                               m_team);

                int32_t unsurveyed = 0;

                for (int32_t x = destination.x - 1; x <= destination.x + 1; ++x) {
                    for (int32_t y = destination.y - 1; y <= destination.y + 1; ++y) {
                        unsurveyed += JevAi_IsInsideMap(Point(x, y)) &&
                                      !(ResourceManager_CargoMap[ResourceManager_MapSize.x * y + x] &
                                        UnitsManager_TeamInfo[m_team].team_units->hash_team_id);
                    }
                }

                facts += ", surveyed resources there raw " + std::to_string(raw) + " fuel " + std::to_string(fuel) +
                         " gold " + std::to_string(gold) + ", " + std::to_string(unsurveyed) +
                         " of 9 cells not surveyed";
                data["resources"] = {{"raw", raw}, {"fuel", fuel}, {"gold", gold}};
                data["unsurveyed_cells"] = unsurveyed;
            }

            m_options.push_back({"m" + std::to_string(m_options.size()), Action::MOVE, destination, INVALID_ID, nullptr,
                                 facts, revealed - danger * 10, data});
        }
    }
}

static int32_t JevAi_RunnablePower(int32_t fuel, int32_t generators, int32_t stations, int32_t nominal) {
    // the power that this much fuel per turn runs: Power Stations first (6 power for 6 fuel), then Power Generators
    // (1 power for 2 fuel), as the engine's ProductionManager::OptimizePowerProduction prefers stations; never more
    // than the plants' nominal power
    const int32_t station_fuel = Cargo_GetFuelConsumptionRate(POWERSTN);
    const int32_t generator_fuel = Cargo_GetFuelConsumptionRate(POWGEN);
    const int32_t running_stations = std::min(stations, fuel / std::max(1, station_fuel));
    const int32_t running_generators =
        std::min(generators, (fuel - running_stations * station_fuel) / std::max(1, generator_fuel));

    return std::min(nominal, running_stations * -Cargo_GetPowerConsumptionRate(POWERSTN) +
                                 running_generators * -Cargo_GetPowerConsumptionRate(POWGEN));
}

bool JevAi::HasEnoughEcoSpheres(int32_t turns_left, int32_t& own_points, int32_t& target_points) const {
    int32_t working[PLAYER_TEAM_MAX] = {};

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        working[(*it).team] += (*it).hits > 0 && (*it).GetUnitType() == GREENHSE && (*it).GetOrder() == ORDER_POWER_ON;
    }

    const int32_t build_turns = BuildMenu_GetTurnsToBuild(GREENHSE, m_team);

    own_points = static_cast<int32_t>(UnitsManager_TeamInfo[m_team].team_points) + working[m_team] * turns_left +
                 CountPendingSites(GREENHSE) * std::max(0, turns_left - build_turns);
    target_points = 0;

    // an Eco-sphere is lost with its points: from turn 100 on one counts as lost, and one more for each that was, up to three
    // (bundle 137; 70 fresh games lost on points: "enough" on 71% of the turns 120-185 at a margin of 98, then 2.3 Eco-spheres
    // lost a game from turn 140 on, 0.3 in the won games)
    if (GameManager_TurnCounter >= 100 && working[m_team] > 0) {
        const auto lost = m_lost_by_type.find(GREENHSE);
        const int32_t at_risk =
            std::min({1 + (lost != m_lost_by_type.end() ? lost->second : 0), 3, working[m_team]});

        own_points -=
            at_risk * (static_cast<int32_t>(UnitsManager_TeamInfo[m_team].team_points) / working[m_team] + turns_left);
    }

    for (int32_t team = PLAYER_TEAM_RED; team < PLAYER_TEAM_MAX - 1; ++team) {
        if (team != m_team && UnitsManager_TeamInfo[team].team_type != TEAM_TYPE_NONE &&
            UnitsManager_TeamInfo[team].team_type != TEAM_TYPE_ELIMINATED) {
            // the classic AI goes on building them: one more per 20 turns is the median, and 1.5 a turn the 90th
            // percentile above it (fitted on b108, checked on b115)
            target_points = std::max(target_points,
                                     static_cast<int32_t>(UnitsManager_TeamInfo[team].team_points) +
                                         working[team] * turns_left + turns_left * 3 / 2 + turns_left * turns_left / 40);
        }
    }

    return own_points >= target_points;
}

JevAi::EconomyCounts JevAi::CountEconomy() const {
    EconomyCounts counts;
    Complex* base = GetEconomyComplex();

    if (base) {
        counts.spare_power = base->power;
        base->GetCargoInfo(counts.base_stock, counts.base_capacity);
        base->GetCargoMining(counts.mining, counts.mining_capacity);
    }

    counts.raw_stock = counts.base_stock.raw;
    counts.raw_capacity = counts.base_capacity.raw;
    counts.raw_income = counts.mining.raw;

    for (auto* list : {&UnitsManager_MobileLandSeaUnits, &UnitsManager_StationaryUnits}) {
        for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
            if ((*it).team != m_team && (*it).team != PLAYER_TEAM_ALIEN && (*it).hits > 0 &&
                (*it).IsVisibleToTeam(m_team)) {
                counts.enemies_seen = true;
            }

            if ((*it).team != m_team || (*it).hits == 0) {
                continue;
            }

            ResourceID power_unit = INVALID_ID;
            // a builder leaving a finished building still has the build order, with an empty build list
            const bool builds = !((*it).flags & STATIONARY) && (*it).GetOrder() == ORDER_BUILD &&
                                (*it).GetBuildList().GetCount() > 0;

            if ((*it).flags & STATIONARY) {
                // the engine runs plants, power and workers per network: a Habitat or a generator in another
                // network does nothing for the base (review 2026-11-14)
                // a building that has just been finished joins the base's network a moment later (mock m-b10c-w0:
                // a finished Habitat read as no worker, and a second Habitat was ordered)
                if (!base || ((*it).GetComplex() != base &&
                              !TouchesBase((*it).GetUnitType(), Point((*it).grid_x, (*it).grid_y)))) {
                    continue;
                }

                power_unit = (*it).GetUnitType();

                // a switched off mine mines fuel again once it has power; GetCargoMining counts all mines but those
                // switched off, disabled or idle (complex.cpp)
                if (power_unit == MININGST) {
                    ++counts.mines_standing;

                    if ((*it).GetOrder() == ORDER_POWER_OFF || (*it).GetOrder() == ORDER_IDLE) {
                        counts.idle_mine_fuel += (*it).fuel_mining_max;
                    }
                }

                // what the base's factories use while they produce (Cargo_GetNetProduction: 3, 12 or 36 a turn);
                // a factory needs power only while it produces (cargo.cpp), and Eco-spheres come before it
                if (JevAi_IsFactory(power_unit)) {
                    const bool producing = (*it).GetOrder() == ORDER_BUILD && (*it).GetBuildList().GetCount() > 0 &&
                                           (*it).GetOrderState() != ORDER_STATE_UNIT_READY;

                    counts.raw_drain -= std::min<int32_t>(0, Cargo_GetNetProduction(it->Get(), true).raw);
                    counts.constructors_in_production += producing && (*it).GetConstructedUnitType() == CONSTRCT;

                    if (!producing) {
                        ++counts.factories;
                        continue;
                    }
                }

            } else if (builds) {
                power_unit = (*it).GetConstructedUnitType();

                // a mine being built adds what is surveyed under it, at most 16 a turn, fuel first as BalanceEconomy
                // allocates it
                if (power_unit == MININGST) {
                    int16_t raw;
                    int16_t gold;
                    int16_t fuel;

                    // the site's top left cell; the Constructor stands on any of its 4 cells (review 2026-11-14)
                    Survey_GetTotalResourcesInArea((*it).move_to_grid_x, (*it).move_to_grid_y, 1, &raw, &gold, &fuel,
                                                   false, m_team);

                    const int32_t new_fuel = std::min<int32_t>(fuel, 16);

                    counts.fuel_capacity_later += new_fuel;
                    counts.raw_income_later += std::min<int32_t>(raw, 16 - new_fuel);
                }
            }

            if ((*it).GetUnitType() == CONSTRCT) {
                ++counts.constructors;

                const bool walks_to_site =
                    std::any_of(m_sites.begin(), m_sites.end(),
                                [&it](const Site& site) { return site.unit_id == (*it).GetId(); });

                if (!builds && !walks_to_site) {
                    ++counts.constructors_free;
                    counts.raw_carried_free += (*it).storage;
                    ++counts.constructors_free_in_10;
                    counts.constructor_free_turns = 0;

                } else {
                    // build_time counts down by the build rate each turn (GameManager); a walk counts as a full build
                    const int32_t rate = std::max<int32_t>(1, (*it).GetBuildRate());
                    const int32_t turns =
                        builds ? ((*it).build_time + rate - 1) / rate
                               : BuildMenu_GetTurnsToBuild(MININGST, m_team) + 1;

                    counts.constructors_free_in_10 += turns <= 10;

                    if (counts.constructor_free_turns < 0 || turns < counts.constructor_free_turns) {
                        counts.constructor_free_turns = turns;
                    }
                }
            }

            if (power_unit == INVALID_ID) {
                continue;
            }

            const int32_t power = Cargo_GetPowerConsumptionRate(power_unit);
            const int32_t workers = Cargo_GetLifeConsumptionRate(power_unit);

            if (power > 0) {
                counts.power_needed += power;

            } else {
                counts.power_nominal -= power;
                counts.generators += power_unit == POWGEN;
                counts.stations += power_unit == POWERSTN;
            }

            if (workers > 0) {
                counts.workers_needed += workers;

            } else {
                counts.workers_given -= workers;
            }

            counts.factories += JevAi_IsFactory(power_unit);
            counts.eco_spheres += power_unit == GREENHSE;
        }
    }

    // builders walking to their sites: planned as well (review 2026-11-14: two Constructors could be sent to an
    // Eco-sphere for one free worker)
    for (const Site& site : m_sites) {
        const int32_t power = Cargo_GetPowerConsumptionRate(site.unit_type);
        const int32_t workers = Cargo_GetLifeConsumptionRate(site.unit_type);

        if (power > 0) {
            counts.power_needed += power;

        } else {
            counts.power_nominal -= power;
            counts.generators += site.unit_type == POWGEN;
            counts.stations += site.unit_type == POWERSTN;
        }

        if (workers > 0) {
            counts.workers_needed += workers;

        } else {
            counts.workers_given -= workers;
        }

        counts.factories += JevAi_IsFactory(site.unit_type);
        counts.eco_spheres += site.unit_type == GREENHSE;

        if (site.unit_type == MININGST) {
            int16_t raw;
            int16_t gold;
            int16_t fuel;

            Survey_GetTotalResourcesInArea(site.site.x, site.site.y, 1, &raw, &gold, &fuel, false, m_team);

            const int32_t new_fuel = std::min<int32_t>(fuel, 16);

            counts.fuel_capacity_later += new_fuel;
            counts.raw_income_later += std::min<int32_t>(raw, 16 - new_fuel);
        }
    }

    counts.constructors_free_in_10 += counts.constructors_in_production;
    counts.fuel_capacity = counts.mining_capacity.fuel + counts.idle_mine_fuel;
    counts.fuel_capacity_later += counts.fuel_capacity;
    counts.raw_income_later += counts.raw_income;

    return counts;
}

JevAi::EconomyOutlook JevAi::GetEconomyOutlook(const EconomyCounts& counts) const {
    // the chain an Eco-sphere needs, from the engine (cargo.cpp): a worker (a Habitat gives 3, an Eco-sphere takes 1),
    // 1 power, power plants need fuel (Power Generator 2 fuel for 1 power, Power Station 6 for 6), a Mining Station
    // needs 1 power too and mines at most 16 a turn; a Constructor builds it from the raw materials it carries. A
    // factory first is this controller's rule: the base's defense comes before points.
    const int32_t eco_power = Cargo_GetPowerConsumptionRate(GREENHSE);
    const int32_t eco_workers = Cargo_GetLifeConsumptionRate(GREENHSE);
    const int32_t eco_cost = BuildMenu_GetTurnsToBuild(GREENHSE, m_team) * Cargo_GetRawConsumptionRate(CONSTRCT, 1);
    const int32_t generator_fuel = Cargo_GetFuelConsumptionRate(POWGEN);

    const auto evaluate = [&](bool factory, int32_t workers_spare, int32_t fuel, int32_t generators, int32_t stations,
                              int32_t nominal, int32_t power_needed, int32_t raw_available, int32_t raw_net,
                              int32_t constructors_free, int32_t constructors, int32_t free_turns) {
        EconomyLimit result;
        const int32_t power = JevAi_RunnablePower(fuel, generators, stations, nominal);
        const int32_t power_spare = power - power_needed;
        // the fuel all plants burn when all run, as far as the fuel goes
        const int32_t station_fuel = Cargo_GetFuelConsumptionRate(POWERSTN);
        const int32_t running_stations = std::min(stations, fuel / std::max(1, station_fuel));
        const int32_t running_generators =
            std::min(generators, (fuel - running_stations * station_fuel) / std::max(1, generator_fuel));
        const int32_t fuel_burnt = running_stations * station_fuel + running_generators * generator_fuel;
        const auto add = [&result](const std::string& limit, const std::string& why) {
            if (result.all.empty()) {
                result.limit = limit;
                result.why = why;
            }

            result.all.push_back(limit);
        };

        if (!factory) {
            add("factory", "no Heavy Vehicle Plant yet: this controller builds the first factory before Eco-spheres");
        }

        if (workers_spare < eco_workers) {
            add("workers", "no free worker: each Eco-sphere needs " + std::to_string(eco_workers) +
                               ", a Habitat gives " + std::to_string(-Cargo_GetLifeConsumptionRate(HABITAT)));
        }

        if (power_spare < eco_power) {
            // a plant is missing when one more Power Generator would give power, the same test as its build gate;
            // else the fuel limits (review 2026-11-14: an idle Power Station with fuel to spare read as fuel)
            if (JevAi_RunnablePower(fuel, generators + 1, stations,
                                    nominal - Cargo_GetPowerConsumptionRate(POWGEN)) > power) {
                add("power", "no spare power: an Eco-sphere needs " + std::to_string(eco_power) + ", the plants give " +
                                 std::to_string(power) + " and the buildings need " + std::to_string(power_needed) +
                                 "; the fuel mined runs another Power Generator");

            } else {
                add("fuel", "no spare power and no fuel for more: the mines give " + std::to_string(fuel) +
                                " fuel a turn and the plants burn " + std::to_string(fuel_burnt) +
                                "; a Power Generator burns 2 for 1 power, a Power Station 6 for 6");
            }
        }

        if (raw_available < eco_cost && raw_net * 3 < eco_cost - raw_available) {
            add("raw", "raw materials: an Eco-sphere costs " + std::to_string(eco_cost) + ", the base and the free "
                           "Constructors have " + std::to_string(raw_available) + ", the base gains " +
                           std::to_string(raw_net) + " a turn after its factories");
        }

        if (constructors_free == 0) {
            add("constructor", constructors == 0
                                   ? std::string("no Constructor: only the Heavy Vehicle Plant makes them")
                                   : "no free Constructor: " + std::to_string(constructors) +
                                         " busy, the first is free in " + std::to_string(std::max(0, free_turns)) +
                                         " turns");
        }

        if (result.all.empty()) {
            result.why = "an Eco-sphere can be started now";
        }

        return result;
    };

    EconomyOutlook outlook;
    const int32_t workers_spare = counts.workers_given - counts.workers_needed;
    const int32_t raw_net = counts.raw_income - counts.raw_drain;

    outlook.now = evaluate(HasOrBuilds(LANDPLT), workers_spare, counts.fuel_capacity, counts.generators,
                           counts.stations, counts.power_nominal, counts.power_needed,
                           counts.raw_stock + counts.raw_carried_free, raw_net, counts.constructors_free,
                           counts.constructors, counts.constructor_free_turns);

    // in about 10 turns: what is being built stands, the next Eco-sphere is built, the base has 10 turns of income;
    // what limits the one after it is what to get ready now
    // raw materials beyond the storage are lost (review 2026-11-14)
    const int32_t raw_later =
        std::min(counts.raw_capacity > 0 ? counts.raw_capacity : INT32_MAX / 2,
                 counts.raw_stock + 10 * (counts.raw_income_later - counts.raw_drain));

    outlook.later = evaluate(HasOrBuilds(LANDPLT), workers_spare - eco_workers, counts.fuel_capacity_later,
                             counts.generators, counts.stations, counts.power_nominal, counts.power_needed + eco_power,
                             std::max(0, raw_later + counts.raw_carried_free - eco_cost),
                             counts.raw_income_later - counts.raw_drain, counts.constructors_free_in_10,
                             counts.constructors, counts.constructor_free_turns);

    return outlook;
}

bool JevAi::HasRawSurplus(const EconomyCounts& counts, const EconomyOutlook& outlook) const {
    // raw materials pile up: at least 40 and more than 3 turns ago, while nothing the next Eco-sphere waits for needs
    // them. A walled in factory piles them up too, which is a stall to clear, not a reason to build more (j10-bundle10
    // world 9: 125 stored behind a Heavy Vehicle Plant that could not release its Tank from turn 81 to 100).
    return counts.raw_stock >= 40 && m_raw_history.size() >= 3 && counts.raw_stock > m_raw_history.front() &&
           outlook.now.limit != "raw" && GameManager_TurnCounter - m_exit_logged_turn > 2;
}

void JevAi::TagEconomyFix(Option& option, const EconomyOutlook& outlook) const {
    // which limits this option lifts: the next Eco-sphere's now, else the one after's in about 10 turns
    const ResourceID type = option.unit_type;
    const std::string action = option.data.value("action", "");
    std::vector<std::string> fixes;

    if (action == "build") {
        if (type == LANDPLT) {
            fixes = {"factory"};

        } else if (type == HABITAT) {
            fixes = {"workers"};

        } else if (type == POWGEN) {
            fixes = {"power"};

        } else if (type == POWERSTN) {
            fixes = {"power", "fuel"};

        } else if (type == MININGST && option.data.contains("resources")) {
            // a mine takes 1 power itself: its fuel gives net power for an Eco-sphere from 4 a turn (review 2026-11-14)
            if (option.data["resources"].value("fuel", 0) >=
                Cargo_GetFuelConsumptionRate(POWGEN) *
                    (Cargo_GetPowerConsumptionRate(MININGST) + Cargo_GetPowerConsumptionRate(GREENHSE))) {
                fixes.push_back("fuel");
            }

            if (option.data["resources"].value("raw", 0) > 0) {
                fixes.push_back("raw");
            }
        }

    } else if (action == "produce") {
        if (type == CONSTRCT) {
            fixes = {"constructor"};

        } else if (type == SURVEYOR) {
            // Surveyors find the fuel and raw materials new mines stand on
            fixes = {"fuel", "raw"};
        }
    }

    for (const auto& [when, limit] : {std::pair<const char*, const EconomyLimit*>{"now", &outlook.now},
                                      std::pair<const char*, const EconomyLimit*>{"in_10_turns", &outlook.later}}) {
        const auto fixed = std::find_first_of(limit->all.begin(), limit->all.end(), fixes.begin(), fixes.end());

        if (fixed != limit->all.end()) {
            option.facts += std::string(when == std::string("now") ? ", it lifts what limits the next Eco-sphere now: "
                                                                   : ", it lifts what will limit the Eco-sphere after "
                                                                     "next in about 10 turns: ") +
                            *fixed;
            option.data["eco_limit_fix"] = {{"limit", *fixed}, {"when", when}};

            return;
        }
    }

    // an Eco-sphere that nothing holds back
    if (action == "build" && type == GREENHSE && outlook.now.limit == "none") {
        option.facts += ", nothing limits the next Eco-sphere: this one can start now";
        option.data["eco_limit_fix"] = {{"limit", "none"}, {"when", "now"}};
    }
}

void JevAi::AddBuildOptions(UnitInfo* builder) {
    if (!Task_IsReadyToTakeOrders(builder)) {
        return;
    }

    const int32_t rate = Cargo_GetRawConsumptionRate(builder->GetUnitType(), 1);
    int32_t spare_power = 0;
    Cargo base_stock;
    Cargo base_capacity;
    int32_t radar_gain = 0;
    int32_t spotter_radar_covers = 0;

    if (Complex* complex = GetEconomyComplex()) {
        spare_power = complex->power;
        complex->GetCargoInfo(base_stock, base_capacity);
    }

    // one count for the build gates and the economy outlook, so that both see the same economy
    const EconomyCounts counts = CountEconomy();
    const int32_t power_needed = counts.power_needed;
    // power the planned plants can give with the base's fuel (Power Stations first, as the engine runs them)
    const int32_t power_generated =
        JevAi_RunnablePower(counts.fuel_capacity, counts.generators, counts.stations, counts.power_nominal);
    const int32_t generators = counts.generators;
    const int32_t workers_needed = counts.workers_needed;
    const int32_t workers_given = counts.workers_given;
    const int32_t factories = counts.factories;
    const int32_t idle_mine_fuel = counts.idle_mine_fuel;
    Cargo fuel_mining_capacity = counts.mining_capacity;
    const EconomyOutlook outlook = GetEconomyOutlook(counts);

    fuel_mining_capacity.fuel = counts.fuel_capacity - idle_mine_fuel;
    // one more Power Generator gives power only when the base's fuel runs it beside the plants it has
    const bool fuel_runs_another_generator =
        JevAi_RunnablePower(counts.fuel_capacity, generators + 1, counts.stations,
                            counts.power_nominal - Cargo_GetPowerConsumptionRate(POWGEN)) > power_generated;

    // an Eco-sphere is wanted when a factory stands and a worker is free; without power it scores nothing, so the
    // power chain comes first: a Power Generator when the fuel runs one more, else a mine on fuel (the user: Jev
    // builds the power and the Eco-spheres)
    const int32_t eco_power = Cargo_GetPowerConsumptionRate(GREENHSE);
    const bool eco_needs_power =
        factories > 0 && workers_given - workers_needed >= 1 && power_generated - power_needed < eco_power;
    // power planned: the buildings and those being built, the first factory, a wanted Eco-sphere; when the fuel mined
    // cannot run the generators that takes, a mine on fuel comes first (the user: a fuel mine when fuel and power are
    // needed or planned to be needed)
    // the factories planned: the first one, then the Light Vehicle Plant, which alone makes Scouts, Surveyors,
    // Engineers, Mobile Anti Aircraft and support units (the user, 2026-11-13: Jev should definitely build one)
    const bool light_plant_wanted = !HasOrBuilds(LIGHTPLT);
    // the Heavy Vehicle Plant first: it alone makes Constructors and combat units, and the Eco-sphere chain waits for it;
    // the Light Vehicle Plant once the first Eco-sphere is started or a second Constructor can build it (j9-bundle9: the
    // Light Vehicle Plant first took the only Constructor's first turns, the Heavy one came on turns 21 to 48 instead of
    // 17 to 22, first points later or never, rank 1 in 4 of 8 games against 7 of 8)
    const bool heavy_plant_wanted = !HasOrBuilds(LANDPLT);
    // and only once the economy has grown: a second mine, an Eco-sphere or a second Constructor, and power or fuel not
    // what holds the next Eco-sphere back (j9b-bundle9b: the Light Vehicle Plant before the second mine took the power
    // of the second Eco-sphere, which came on turns 50 to 100 instead of 47 to 53)
    // or as soon as raw materials pile up, however many mines (the user, 2026-11-14; j10-bundle10 world 9: one mine,
    // no Light Vehicle Plant, so no Scouts for the screen and no interceptors)
    // or once the first Eco-sphere is started: only the Light Vehicle Plant makes Engineers, Surveyors and Mobile Anti
    // Aircraft (the user, 2026-11-15: Light Vehicle Plants are cheap; j14-long200 world 3: no Light Vehicle Plant in
    // 114 turns; j15-b14-long200 world 3: ordered on turn 62, the first Eco-sphere on turn 38)
    // never while power or fuel holds back the next Eco-sphere: its generators come first (j15-b14-long200 world 0:
    // ordered on turn 34 past that check, the Eco-spheres were switched off on turns 58 to 61)
    const bool light_plant_due = light_plant_wanted && !heavy_plant_wanted &&
                                 ((HasOrBuilds(GREENHSE) || (counts.mines_standing >= 2 && CountOwnUnits(CONSTRCT) >= 2)) ||
                                  m_raw_surplus) &&
                                 outlook.now.limit != "power" && outlook.now.limit != "fuel";
    // one more Heavy Vehicle Plant when raw materials keep piling up while every factory produces: the Defend group's
    // extra places did not use them up, or the stock is big (the user, 2026-11-14: the build more signal finds builders
    // for more factories; mock m-b11: 704 raw materials stored at turn 100). Not while fuel holds back the next
    // Eco-sphere: the factory would have no power; a power shortage a Power Generator lifts, which its power plans
    // (mock m-b12-w9: power limited the next Eco-sphere on most turns of a 700 raw stockpile). One factory at a time.
    const bool factory_being_built =
        std::any_of(m_sites.begin(), m_sites.end(),
                    [](const Site& pending) { return JevAi_IsFactory(pending.unit_type); }) ||
        [this]() {
            for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
                 it != it_end; ++it) {
                if ((*it).team == m_team && (*it).hits > 0 && (*it).GetOrder() == ORDER_BUILD &&
                    (*it).GetBuildList().GetCount() > 0 && JevAi_IsFactory((*it).GetConstructedUnitType())) {
                    return true;
                }
            }

            return false;
        }();
    // or, as income grows, one Heavy Vehicle Plant per 12 raw materials mined a turn: a plant at normal speed draws 3
    // a turn (DEFENSE-LOOP-PLAN slice 5; j17-b16: one Heavy Vehicle Plant until turn 120 at 27 to 46 mined a turn, the
    // classic AI had built 7 factories by then)
    const int32_t heavy_plants = CountOwnUnits(LANDPLT);
    // not gated on the stock: it rarely stays above 20 since Engineers and Constructors spend it (j18-b16 worlds 0
    // and 3: 26 to 29 mined a turn, one Heavy Vehicle Plant, the rule never fired)
    // one per 8 raw a turn, up to 6 (Fable's advice, 2026-11-16: 2 factories at turn 100 in most je33-je36 games at
    // 31-35 raw, the classic AI builds 6 to 16; worth ratio at turn 140 follows end turn, r 0.69); a third Constructor
    // that does not mine builds them
    const bool income_factory_due = heavy_plants > 0 && heavy_plants < std::min(6, counts.raw_income / 8);
    const bool extra_factory_due =
        !heavy_plant_wanted && !light_plant_due && !factory_being_built &&
        ((m_raw_surplus && ((m_surplus_places >= 4 && m_surplus_turns >= 3) || counts.raw_stock >= 100) &&
          FactoriesBusy()) ||
         (IsStoreFull(counts.raw_stock, counts.raw_capacity) && heavy_plants > 0 && heavy_plants < 10 &&
          FactoriesBusy()) ||
         // 300 raw materials stored while the plants work (bundle 149b; lg142: after turn 120, 200+ was stored on 651 of 2505
         // turns and a plant was due on 124 of them, the surplus flag and a full store missing on about 200); from 300, as the
         // Eco-spheres take what is stored from 200 first (149, at 200: Eco-spheres -1.0, points -24 a game)
         (counts.raw_stock >= 300 && heavy_plants > 0 && heavy_plants < 10 && FactoriesBusy()) ||
         income_factory_due) &&
        outlook.now.limit != "fuel" &&
        // bundle 64: not a factory the power cannot run (fm74x3norm-200 w3 s7: 4 Heavy Vehicle Plants and a Light
        // Vehicle Plant halted for power from turn 70 to 120 with 250 raw materials stored)
        power_generated - power_needed >= Cargo_GetPowerConsumptionRate(LANDPLT);
    // power for the next factory due
    const int32_t factory_power_planned = heavy_plant_wanted  ? Cargo_GetPowerConsumptionRate(LANDPLT)
                                          : light_plant_due   ? Cargo_GetPowerConsumptionRate(LIGHTPLT)
                                          : extra_factory_due ? Cargo_GetPowerConsumptionRate(LANDPLT)
                                                              : 0;
    const int32_t power_planned = power_needed + factory_power_planned + (eco_needs_power ? eco_power : 0);
    const int32_t generators_planned =
        generators + std::max(0, (power_planned - power_generated + -Cargo_GetPowerConsumptionRate(POWGEN) - 1) /
                                     std::max(1, -Cargo_GetPowerConsumptionRate(POWGEN)));
    // power for one more Eco-sphere: spare now, or fuel mined for one more generator
    const bool eco_possible = power_generated - power_needed >= eco_power || fuel_runs_another_generator;
    // the fuel cannot run the plants the planned power takes
    const bool eco_needs_fuel =
        power_planned > power_generated &&
        JevAi_RunnablePower(counts.fuel_capacity, generators_planned, counts.stations, INT32_MAX) < power_planned;

    for (const ResourceID unit_type : Builder_GetBuildableUnits(m_team, builder->GetUnitType())) {
        Point found_site;

        // the game only offers buildings that make sense now
        if (unit_type == POWGEN) {
            // a factory needs power too, plan for the first one and the Light Vehicle Plant
            // also to get ready: when power will limit the Eco-sphere after next (review 2026-11-14)
            const bool power_later =
                std::find(outlook.later.all.begin(), outlook.later.all.end(), "power") != outlook.later.all.end();

            if ((power_needed + factory_power_planned + (eco_needs_power ? eco_power : 0) <= power_generated &&
                 !power_later) ||
                !fuel_runs_another_generator) {
                continue;
            }

        } else if (unit_type == POWERSTN) {
            // a full store short of power: one Station more of the fuel mined (bundle 129; h1: no power left on 70% of
            // the full-store turns, 10 Generators and 1.5 Stations on 32 fuel, which would run 5 Stations)
            const bool full_store_short =
                IsStoreFull(counts.raw_stock, counts.raw_capacity) && power_generated <= power_needed &&
                (counts.stations + 1) * Cargo_GetFuelConsumptionRate(POWERSTN) <= counts.fuel_capacity;

            // 6 power for 6 fuel, twice a Power Generator's power per fuel: when fuel or power holds back the next
            // Eco-sphere and the base mines the fuel to run it; one at a time (engine: cargo.cpp, OptimizePowerProduction
            // runs stations first)
            if ((!full_store_short && outlook.now.limit != "fuel" && outlook.now.limit != "power" &&
                 outlook.later.limit != "fuel" && outlook.later.limit != "power") ||
                counts.fuel_capacity < Cargo_GetFuelConsumptionRate(POWERSTN) ||
                std::any_of(m_sites.begin(), m_sites.end(),
                            [](const Site& pending) { return pending.unit_type == POWERSTN; }) ||
                [this]() {
                    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(),
                              it_end = UnitsManager_MobileLandSeaUnits.End();
                         it != it_end; ++it) {
                        if ((*it).team == m_team && (*it).hits > 0 && (*it).GetOrder() == ORDER_BUILD &&
                            (*it).GetBuildList().GetCount() > 0 && (*it).GetConstructedUnitType() == POWERSTN) {
                            return true;
                        }
                    }

                    return false;
                }()) {
                continue;
            }

        } else if (JevAi_IsFactory(unit_type)) {
            // 4 of each; up to 10 Heavy Vehicle Plants while the store is full (bundle 129; h1: exactly 4 on 89% of the
            // full-store turns 101-180, with raw materials for 7)
            // also while 300 are stored (bundle 149b: with 200+ stored and the store not full, a fifth was never offered)
            const int32_t most =
                unit_type == LANDPLT && (IsStoreFull(counts.raw_stock, counts.raw_capacity) || counts.raw_stock >= 300) ? 10
                                                                                                                         : 4;

            if ((unit_type != LIGHTPLT && unit_type != LANDPLT) || CountOwnUnits(unit_type) >= most) {
                continue;
            }

            // a Light Vehicle Plant only after the Heavy one, while none stands or is being built
            if (unit_type == LIGHTPLT && (!light_plant_wanted || heavy_plant_wanted)) {
                continue;
            }

        } else if (unit_type == HABITAT || unit_type == GREENHSE) {
            // points come after the first factory; an Eco-sphere needs a free worker, a Habitat gives three
            // a Habitat also to get ready, when workers will limit the Eco-sphere after next (review 2026-11-14)
            const bool workers_later =
                std::find(outlook.later.all.begin(), outlook.later.all.end(), "workers") != outlook.later.all.end();

            if (factories == 0 || (unit_type == HABITAT && workers_given - workers_needed >= 1 && !workers_later) ||
                (unit_type == GREENHSE && workers_given - workers_needed < 1)) {
                continue;
            }

            // an Eco-sphere without power scores nothing: only while the generators have power to spare or the fuel
            // mined runs one more generator (j5-groups world 6: 8 fuel ran 4 generators, the fifth Eco-sphere idled)
            if (unit_type == GREENHSE &&
                power_generated - power_needed < Cargo_GetPowerConsumptionRate(GREENHSE) &&
                !fuel_runs_another_generator) {
                continue;
            }

            // pacing (DEFENSE-LOOP-PLAN slice 7, the user 2026-11-15): once an enemy was seen, a new Eco-sphere waits
            // while the Defend group has open places and the base cannot pay for a unit: its points are lost with the
            // base (j16-b15-long200 world 9: 400 points at turn 140, 52 at 160; Eco-spheres, Habitats and Power
            // Stations took as much raw as the army)
            // only while the enemy units seen near the base in the last 10 turns outnumber the Defend group's (jb17-120
            // world 3: held from turn 28 because an enemy was seen on turn 9; 2 Eco-spheres at turn 100 against 5)
            const int32_t enemies_near = std::accumulate(
                m_threats.begin(), m_threats.end(), 0,
                [](int32_t most, const Threat& threat) { return std::max(most, threat.near_base); });

            if (unit_type == GREENHSE && HasOrBuilds(GREENHSE) && base_stock.raw < 20) {
                int32_t anti_air = 0;
                const int32_t combat = CountDefenders(&anti_air) - anti_air;
                const int32_t open_places = m_defend_size + m_surplus_places - combat - CountInProduction(true, false, false);

                if (open_places > 0 && enemies_near > combat) {
                    if (GameManager_TurnCounter != m_eco_pacing_logged) {
                        m_eco_pacing_logged = GameManager_TurnCounter;

                        SDL_Log("Jev %s: a new Eco-sphere waits: the Defend group has %d open places and the base stores %d "
                                "raw materials.",
                                GetTeamName(), open_places, base_stock.raw);
                    }

                    continue;
                }
            }

            // the objective is alive at turn 200 and ranked first; classic scores few points early (jb18: 0 to 34 at turn
            // 120), so from the fourth on only as many as end ahead of it (bundle 117), and 60 raw materials stored: the
            // army they cost is what loses the base (jb18-long200 world 0: 6 Eco-spheres at turn 140, 14 units to 55)
            if (unit_type == GREENHSE) {
                const int32_t eco_spheres = CountOwnUnits(GREENHSE) + CountPendingSites(GREENHSE);

                int32_t anti_air = 0;
                const int32_t combat = CountDefenders(&anti_air) - anti_air;
                const int32_t open_places =
                    m_defend_size + m_surplus_places - combat - CountInProduction(true, false, false);

                // just enough to end ahead of the enemy, the rest goes into the army (the user, 2026-11-30); without a
                // turn limit a full Defend group decides
                int32_t own_points = 0;
                int32_t target_points = 0;
                const int32_t turns_left = JevAi_GetTurnsLeft();
                const bool holds = turns_left >= 0 ? HasEnoughEcoSpheres(turns_left, own_points, target_points)
                                                   : open_places > 0;

                if (eco_spheres >= JevAi_EcoSpheresBeforeArmy && GameManager_TurnCounter != m_eco_pacing_logged) {
                    m_eco_pacing_logged = GameManager_TurnCounter;

                    SDL_Log("Jev %s: Eco-sphere target: %d stand or are ordered, %d points expected, target %d, %d open "
                            "places, %d raw materials: %s.",
                            GetTeamName(), eco_spheres, own_points, target_points, open_places, base_stock.raw,
                            holds && base_stock.raw < 200 ? "enough"
                            : holds                       ? "enough, but 200 stored: one more"
                            : base_stock.raw < 60         ? "short, low stock"
                                                          : "one more");
                }

                // enough holds one back only while the raw materials are needed elsewhere: 200 stored buy nothing (bundle
                // 148; 480 games, turns 101-180: "enough" with 200+ stored on 18.7 turns a game; bundle 147b turned such raw
                // into army: worth up, points not)
                if (eco_spheres >= JevAi_EcoSpheresBeforeArmy &&
                    ((holds && base_stock.raw < 200) || base_stock.raw < 60)) {
                    continue;
                }
            }

        } else if (unit_type == COMMTWR) {
            // gold buys upgrades only through a Gold Refinery: one, once a factory stands, when the base's mines can
            // give it its gold and power is spare (j7-groups4: Jev mined gold and never spent it)
            if (factories == 0 || CountOwnUnits(COMMTWR) > 0 ||
                fuel_mining_capacity.gold < Cargo_GetGoldConsumptionRate(COMMTWR) ||
                power_generated - power_needed < Cargo_GetPowerConsumptionRate(COMMTWR)) {
                continue;
            }

        } else if (unit_type == RADAR) {
            // vision around the base once a factory stands: Radars spread along the base's edge, each one seeing ground
            // the others do not (j14-long200: 1 to 3 Radars, side by side where the builder stood; the first Ground
            // Attack Plane was seen when it struck, 8 to 30 cells from them)
            // and only while two other Engineers are free for the air defense (j15-b14-long200 world 0: one of three
            // Engineers walked to a Radar 9 turns away the turn before the first plane was seen)
            // first the spotter: a Radar inside the base where defenses fire farther than anything sees, whatever the
            // Engineers do (jb17-long200 world 3: 0 to 2 free Engineers, no Radar all game, the Anti Aircraft blind)
            if (CountOwnUnits(RADAR) + CountPendingSites(RADAR) == 0 && GameManager_TurnCounter >= 3 &&
                FindFirstRadarSite(builder, found_site)) {
                // the base's first Radar in every game, a little toward the enemy (the user, 2026-11-16: "a radar
                // should be built anyway, even if not threatened, preferrably a bit towards the enemy, if one has
                // an idea"; je33-200: the first Radar came on turns 9 to 51)
                radar_gain = 0;

            } else if (factories > 0 && CountOwnUnits(RADAR) + CountPendingSites(RADAR) < JevAi_MaxRadars + JevAi_SpotterRadars &&
                FindSpotterRadarSite(builder, found_site, spotter_radar_covers)) {
                radar_gain = 0;

            } else if (factories == 0 || CountOwnUnits(RADAR) + CountPendingSites(RADAR) >= JevAi_MaxRadars ||
                       (builder->GetUnitType() == ENGINEER && CountFreeEngineers(builder) < 2) ||
                       !FindRadarSite(builder, found_site, radar_gain)) {
                continue;
            }

        } else if (unit_type == CNCT_4W) {
            if (m_links.empty()) {
                continue;
            }

        } else if (unit_type == ADUMP) {
            // raw materials mined while the base storage is full are lost
            // two until the first factory stands (the user, 2026-11-16: "that's a lot of storage units, aren't 2
            // enough?"; je33-200: 3 to 4 by turn 18, world 0 seed 42 held 40 raw of 175 at turn 15)
            // the first one whatever the stock (bundle 140): the store holds 25 raw and fills between the Engineers'
            // loads; 120 games: 88 to 100 raw lost on turns 3-18, a Storage Unit by turn 19 in half of them, and the
            // Constructor left for the second mine with 25 raw, 13 turns from its order to the mine instead of 5
            if (base_capacity.raw == 0 || (!(builder->GetUnitType() == ENGINEER && IsFirstStorageDue(base_capacity.raw)) &&
                 (base_stock.raw * 5 < base_capacity.raw * 4 ||
                (factories == 0 && CountOwnUnits(ADUMP) + CountPendingSites(ADUMP) >= 2) ||
                // no Storage Unit while a plant is due: the stock pays for the plant (Fable's advice: 7 Storage Units
                // on turns 55 to 105 in je35 world 9 seed 209 while one plant stood and 450-550 raw were stored)
                // bundle 81: except one Storage Unit when the stock sits at the bare base's cap (w8 s71, w0 s101: raw 25 on 9 of
                // 30 turn starts, the mine idle; the classic AI builds 2 Storage Units on turn 3-4)
                ((heavy_plant_wanted || light_plant_due || extra_factory_due) &&
                 !(base_capacity.raw <= 50 && base_stock.raw >= base_capacity.raw && GameManager_TurnCounter >= 10 &&
                   CountOwnUnits(ADUMP) + CountPendingSites(ADUMP) == 0)))) ||
                !FindBuildSite(builder, unit_type, found_site)) {
                continue;
            }

        } else if (unit_type == ANTIAIR) {
            // once aircraft are seen, or before as the early air defense over the Eco-spheres
            if (!m_enemy_air_seen && !IsAirDefenseWanted()) {
                continue;
            }

        } else if (unit_type == RESEARCH) {
            // research from the raw materials that pile up (bundle 54: fm51noreach-200 stored 109 on average at turn 120,
            // 260 at turn 160), up to 2, with a spare power and a spare worker
            if (factories == 0 || counts.raw_stock < 100 || CountOwnUnits(RESEARCH) + CountPendingSites(RESEARCH) >= 2 ||
                power_generated - power_needed < Cargo_GetPowerConsumptionRate(RESEARCH) ||
                workers_given - workers_needed < 1) {
                continue;
            }

        } else if (unit_type != MININGST && unit_type != GUNTURRT && unit_type != ANTIMSSL && unit_type != ARTYTRRT) {
            continue;
        }

        // no Gun Turret the enemy's armor outclasses: the raw materials go to Missile Launchers (bundle 44); the
        // insurance turret comes before any armor is seen
        if (unit_type == GUNTURRT && IsOutclassedByArmor(GUNTURRT)) {
            continue;
        }

        std::vector<Point> sites;

        if (unit_type == ANTIAIR) {
            // the remote mines' turrets first: the Engineer's scripted turret is the first Anti Aircraft option
            sites = FindRemoteMineAirSites(builder);

            for (const Point site : FindDefenseSites(builder, unit_type)) {
                sites.push_back(site);
            }

        } else if (unit_type == GUNTURRT || unit_type == ANTIMSSL || unit_type == ARTYTRRT) {
            sites = FindDefenseSites(builder, unit_type);

        } else if (unit_type == MININGST) {
            sites = FindMineSites(builder, eco_needs_fuel);

        } else if (unit_type == CNCT_4W) {
            sites = GetLinkCells(builder);

        } else if (unit_type == ADUMP) {
            sites.push_back(found_site);

        } else if (unit_type == RADAR) {
            sites.push_back(found_site);

        } else if (FindBuildSite(builder, unit_type, found_site)) {
            sites.push_back(found_site);
        }

        for (const Point site : sites) {
            const int32_t turns = BuildMenu_GetTurnsToBuild(unit_type, m_team);
            const int32_t cost = turns * rate;
            // not where an enemy building known to fire reaches, nor where a builder was lost on the last 20 turns
            // (jb19b-120 world 3: an enemy Missile Launcher of range 11 killed 4 Engineers on the same cell [59,58],
            // 11 cells from it, on turns 104 to 118)
            if (InKnownBuildingReach(site, Point(-1, -1)) ||
                std::any_of(m_builder_losses.begin(), m_builder_losses.end(), [site](const auto& loss) {
                    return GameManager_TurnCounter - loss.second <= 20 && JevAi_GetDistance(loss.first, site) <= 2;
                })) {
                continue;
            }

            // a Connector or Radar waits while planes struck within 4 cells on the last 3 turns or a builder was lost
            // there on the last 10 (bundle 44, Fable's review: 833 builders lost after turn 90, 39% to planes, half
            // within 2 cells of a building; w0 s42: a Connector chain rebuilt over and over, 6 Engineers lost)
            // (after turn 120 only: from the start it held the early connectors to new mines, mock jm44: powered raw at
            // turn 80 26.0 -> 21.7)
            if ((unit_type == CNCT_4W || unit_type == RADAR) && GameManager_TurnCounter > 120 &&
                (std::any_of(m_air_strikes.begin(), m_air_strikes.end(),
                             [site](const auto& strike) {
                                 return GameManager_TurnCounter - strike.second <= 3 &&
                                        JevAi_GetDistance(strike.first, site) <= 4;
                             }) ||
                 std::any_of(m_builder_losses.begin(), m_builder_losses.end(), [site](const auto& loss) {
                     return GameManager_TurnCounter - loss.second <= 10 && JevAi_GetDistance(loss.first, site) <= 4;
                 }))) {
                continue;
            }

            if (cost > builder->storage || IsGivenUpSite(site)) {
                continue;
            }

            if (JevAi_IsDefense(unit_type)) {
                // a defense next to a factory exit walls in the units it releases (j3-allup world 0: 23 Gun Turrets,
                // a Tank stuck on the exit); a spot that three defenses reach already gains little from a fourth
                bool walls_exit = false;

                for (int32_t dx = -1; dx <= 1 && !walls_exit; ++dx) {
                    for (int32_t dy = -1; dy <= 1 && !walls_exit; ++dy) {
                        walls_exit = IsFactoryExit(Point(site.x + dx, site.y + dy));
                    }
                }

                // outclassed Gun Turrets do not count as cover that makes a Missile Launcher site redundant (bundle 44)
                if (walls_exit || (unit_type != ANTIAIR && !(unit_type == ANTIMSSL && IsOutclassedByArmor(GUNTURRT)) &&
                                   GetDefenseCoverage(unit_type, site)["defenses_covering_site"].get<int32_t>() >= 3)) {
                    continue;
                }
            }
            const bool covers_builder = (site.x == builder->grid_x || site.x + 1 == builder->grid_x) &&
                                        (site.y == builder->grid_y || site.y + 1 == builder->grid_y);
            std::string facts = "build a " + JevAi_GetTypeName(unit_type) + " at " + JevAi_FormatPoint(site) + ": " +
                                JevAi_DescribePurpose(m_team, unit_type) + " " + std::to_string(turns) + " turns, " +
                                std::to_string(cost) + " raw materials, you carry " + std::to_string(builder->storage) +
                                ", you have " + std::to_string(CountOwnUnits(unit_type)) + " already";
            json data = {{"action", "build"},
                         {"type", JevAi_GetTypeName(unit_type)},
                         {"at", JevAi_PointData(site)},
                         {"purpose", JevAi_PurposeData(m_team, unit_type)},
                         {"turns", turns},
                         {"cost", cost},
                         {"carried", builder->storage},
                         {"have", CountOwnUnits(unit_type)}};
            int32_t score = 0;

            if (!covers_builder) {
                facts += ", the builder walks there first";
                data["walks_there"] = true;
            }

            if (unit_type == MININGST) {
                int16_t raw;
                int16_t gold;
                int16_t fuel;

                Survey_GetTotalResourcesInArea(site.x, site.y, 1, &raw, &gold, &fuel, false, m_team);

                if (raw + fuel + gold == 0) {
                    continue;
                }

                facts += ", surveyed resources under it raw " + std::to_string(raw) + " fuel " + std::to_string(fuel) +
                         " gold " + std::to_string(gold);

                if (eco_needs_fuel && fuel > 0) {
                    facts += ", its fuel runs more Power Generators: the base needs more power than its fuel can make";
                    data["fuel_for_eco_spheres"] = true;
                }
                data["resources"] = {{"raw", raw}, {"fuel", fuel}, {"gold", gold}};

                // what the base mines now, to compare with
                Cargo mining;
                Cargo mining_capacity;
                int32_t mines = 0;

                for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End();
                     it != it_end; ++it) {
                    if ((*it).team == m_team && (*it).hits > 0 && (*it).GetUnitType() == MININGST) {
                        ++mines;

                        if ((*it).GetComplex()) {
                            (*it).GetComplex()->GetCargoMining(mining, mining_capacity);
                        }
                    }
                }

                std::vector<Point> connectors;

                if (TouchesBase(MININGST, site)) {
                    facts += ", joins your base";
                    data["joins_base"] = true;

                } else if (FindConnectorPath(site, 2, connectors, GetMineLinkLength(site))) {
                    facts += ", not joined to your base: it works once " + std::to_string(connectors.size()) +
                             " connectors join it, which Engineers lay";
                    data["joins_base"] = false;
                    data["connectors_needed"] = static_cast<int32_t>(connectors.size());
                }

                facts += ", a station mines up to 16 per turn in all; your base mines raw " +
                         std::to_string(mining.raw) + " fuel " + std::to_string(mining.fuel) + " gold " +
                         std::to_string(mining.gold) + " per turn from " + std::to_string(mines) + " stations";
                data["base_mining"] = {
                    {"raw", mining.raw}, {"fuel", mining.fuel}, {"gold", mining.gold}, {"stations", mines}};

                // the effect in plain terms (j14-long200: Jev took an Eco-sphere over a mine on 5 raw that would have
                // raised the income from 8 to 13, 8 times in 2 games)
                if (raw > 0) {
                    const int32_t with_it = mining.raw + std::min<int32_t>(raw, 16);

                    facts += ", it raises your raw materials income from " + std::to_string(mining.raw) + " to " +
                             std::to_string(with_it) + " per turn";
                    data["raw_income"] = {{"now", mining.raw}, {"with_it", with_it}};
                }
                score = (raw + fuel + gold) > 0 ? 40 + raw * 2 + fuel + gold / 2 : -10;

            } else {
                const int32_t connectors_needed = CountConnectorsToBase(unit_type, site);

                if (connectors_needed > 0) {
                    // across a lane of the base (the user, 2026-11-14)
                    facts += ", not joined to your base: it works once " + std::to_string(connectors_needed) +
                             " connectors join it, which Engineers lay";
                    data["joins_base"] = false;
                    data["connectors_needed"] = connectors_needed;

                } else {
                    facts += TouchesBase(unit_type, site) ? ", joins your base" : ", not connected to your base";
                    data["joins_base"] = TouchesBase(unit_type, site);
                }

                if (JevAi_IsFactory(unit_type)) {
                    score = (CountOwnUnits(unit_type) == 0) ? 60 : 5;

                } else if (unit_type == POWGEN || unit_type == POWERSTN) {
                    score = 20;

                } else if (unit_type == GREENHSE) {
                    score = 30;
                    facts += ", " + std::to_string(workers_given - workers_needed) + " workers spare";
                    data["workers_spare"] = workers_given - workers_needed;

                    if (JevAi_GetTurnsLeft() > 0) {
                        facts += ", " + std::to_string(JevAi_GetTurnsLeft()) + " turns left in the game";
                        data["turns_left"] = JevAi_GetTurnsLeft();
                    }

                } else if (unit_type == HABITAT) {
                    score = 25;
                    facts += ", gives " + std::to_string(-Cargo_GetLifeConsumptionRate(HABITAT)) +
                             " workers, each Eco-sphere needs 1, you have " +
                             std::to_string(std::max(0, workers_given - workers_needed)) + " spare";
                    data["gives_workers"] = -Cargo_GetLifeConsumptionRate(HABITAT);
                    data["workers_spare"] = std::max(0, workers_given - workers_needed);
                }

                if (unit_type == POWGEN || unit_type == POWERSTN) {
                    facts += ", burns " + std::to_string(Cargo_GetFuelConsumptionRate(unit_type)) + " fuel per turn for " +
                             std::to_string(-Cargo_GetPowerConsumptionRate(unit_type)) +
                             " power; your buildings, with those being built, need " + std::to_string(power_needed) +
                             " power and your generators give " + std::to_string(power_generated) +
                             ", the base mines " + std::to_string(fuel_mining_capacity.fuel) + " fuel per turn at most";
                    if (eco_needs_power) {
                        facts += ", its power runs an Eco-sphere, which the base has no power for yet";
                        data["for_eco_sphere"] = true;
                    }

                    data["generator"] = {{"burns_fuel", Cargo_GetFuelConsumptionRate(unit_type)},
                                         {"gives_power", -Cargo_GetPowerConsumptionRate(unit_type)},
                                         {"power_needed", power_needed},
                                         {"power_generated", power_generated},
                                         {"fuel_mined_max", fuel_mining_capacity.fuel}};

                } else if (Cargo_GetPowerConsumptionRate(unit_type) > 0) {
                    facts += ", needs " + std::to_string(Cargo_GetPowerConsumptionRate(unit_type)) + " power";
                    data["needs_power"] = Cargo_GetPowerConsumptionRate(unit_type);
                    data["power_spare"] = spare_power;

                    if (spare_power < Cargo_GetPowerConsumptionRate(unit_type)) {
                        facts += " and the base has none spare yet";
                    }
                }
            }

            if (cost > builder->storage) {
                facts += ", not enough materials carried";
                data["not_enough_materials"] = true;
                score = -50;
            }

            if (JevAi_GetSize(unit_type) == 1 && unit_type != MININGST) {
                if (UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], unit_type)
                        ->GetAttribute(ATTRIB_ATTACK) > 0) {
                    facts += ", a defense: " + JevAi_DescribeType(m_team, unit_type);
                    data["defense"] = JevAi_StatsData(m_team, unit_type);
                }
            }

            if (unit_type == CNCT_4W) {
                for (const auto& link : m_links) {
                    if (std::find(link.connectors.begin(), link.connectors.end(), site) != link.connectors.end()) {
                        const auto left =
                            std::count_if(link.connectors.begin(), link.connectors.end(),
                                          [this](Point cell) { return JevAi_IsSiteFree(m_team, CNCT_4W, cell); });

                        facts += ", one of " + std::to_string(left) + " connectors still needed to join the " +
                                 JevAi_GetTypeName(link.unit_type) + " at " + JevAi_FormatPoint(link.mine) +
                                 " to your base; it works once joined";
                        data["link"] = {{"mine_at", JevAi_PointData(link.mine)}, {"left", left}};

                        if (link.unit_type != MININGST) {
                            data["link"]["type"] = JevAi_GetTypeName(link.unit_type);
                        }
                        score = 35;
                        break;
                    }
                }
            }

            if (JevAi_IsDefense(unit_type)) {
                const json coverage = GetDefenseCoverage(unit_type, site);
                std::string covered;

                for (const auto& [name, count] : coverage["covers"].items()) {
                    covered += (covered.empty() ? "" : ", ") + std::to_string(count.get<int32_t>()) + " " + name;
                }

                facts += covered.empty() ? ", covers none of your buildings" : ", covers " + covered;
                facts += ", " + std::to_string(coverage["defenses_covering_site"].get<int32_t>()) +
                         " of your defenses reach this spot";

                if (coverage.contains("approach")) {
                    const auto& approach = coverage["approach"];

                    facts += ", covers " + std::to_string(approach["covered"].get<int32_t>()) + " of " +
                             std::to_string(approach["cells"].get<int32_t>()) +
                             " cells of the way from the enemy seen near [" +
                             std::to_string(approach["from"][0].get<int32_t>()) + "," +
                             std::to_string(approach["from"][1].get<int32_t>()) + "] to your base";
                }

                if (coverage.contains("nearest_known_enemy")) {
                    facts += ", nearest known enemy " + std::to_string(coverage["nearest_known_enemy"].get<int32_t>()) +
                             " cells away";
                }

                // the site's role, and whether the enemy's side is known or only guessed
                Point origin;
                const bool direction_known = GetEnemyDirection(origin);
                const std::string role = unit_type == GUNTURRT ? "wall" : "behind the wall";

                facts += unit_type == GUNTURRT ? ", part of a wall on the outside of your base"
                                               : ", long range defense behind the wall";
                facts += direction_known ? ", on the side the enemy comes from"
                                         : ", on the side toward the map center: the enemy base is not found yet";
                data["coverage"] = coverage;
                data["coverage"]["role"] = role;
                data["coverage"]["enemy_side_known"] = direction_known;
                score += 10;
            }

            if (unit_type == RADAR && spotter_radar_covers > 0) {
                facts += ", inside your base where it sees around " + std::to_string(spotter_radar_covers) +
                         " of your defenses that fire farther than they see: a defense fires only at what your "
                         "units and Radars see";
                data["radar_spots_defenses"] = spotter_radar_covers;

            } else if (unit_type == RADAR) {
                facts += ", on the edge of your base where no other Radar sees, it watches " +
                         std::to_string(radar_gain) + " more cells around the base";
                data["radar_watches_more_cells"] = radar_gain;
            }

            if (unit_type == ADUMP) {
                const int32_t adds = UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], ADUMP)
                                         ->GetAttribute(ATTRIB_STORAGE);

                facts += ", stores raw materials: your base holds " + std::to_string(base_stock.raw) + " of " +
                         std::to_string(base_capacity.raw) + " and loses what it mines while full; this adds " +
                         std::to_string(adds);
                data["storage"] = {{"base_raw", base_stock.raw}, {"capacity", base_capacity.raw}, {"adds", adds}};
                score = 40;
            }

            m_options.push_back(
                {"b" + std::to_string(m_options.size()), Action::BUILD, site, unit_type, nullptr, facts, score, data});
            m_options.back().build_rate = 1;

            // picks that need no question: the Light Vehicle Plant, and the Eco-sphere chain once a factory stands
            // (j8-bundle8 world 0: a Habitat offered 16 times, never chosen, no Eco-sphere, 0 points)
            if (unit_type == LIGHTPLT && light_plant_due) {
                m_options.back().script = "the base needs a Light Vehicle Plant";

            } else if (unit_type == LANDPLT && heavy_plant_wanted && IsRichestConstructor(builder)) {
                // the Constructor that carries the most: the plant at the fast order goes 20 turns -> 15 with 60 raw
                // materials (16 -> 9 for some clans), with 40 it gains nothing; the other one builds the first mine
                // meanwhile (the user, 2026-11-16: "4x 15 turns needs 60 raw for a heavy plant")
                // the only maker of Constructors and combat units (mock m-b9-w3: the Constructor built the Habitat and
                // the Eco-sphere first, was lost, and the team never had a Heavy Vehicle Plant)
                m_options.back().script = "the base needs a Heavy Vehicle Plant";

            } else if (unit_type == LANDPLT && extra_factory_due) {
                m_options.back().script = income_factory_due ? "the income runs more factories"
                                                             : "raw materials pile up and every factory is busy";

            } else if (unit_type == POWGEN &&
                       power_needed + factory_power_planned + (eco_needs_power ? eco_power : 0) > power_generated) {
                // when power is short now and the fuel runs it (j8-bundle8: chosen 62 times of 69); to get ready for
                // later Jev decides
                m_options.back().script = "the base needs power";

            } else if (unit_type == ADUMP) {
                // offered only when the base storage is nearly full (j8-bundle8: chosen 30 times of 31)
                m_options.back().script = "the base storage is nearly full";

            } else if (unit_type == RESEARCH) {
                m_options.back().script = "raw materials pile up: a Research Centre";

            } else if (unit_type == COMMTWR && counts.raw_stock >= 150) {
                m_options.back().script = "raw materials pile up: a Gold Refinery";

            } else if (unit_type == HABITAT && eco_possible && HasOrBuilds(LANDPLT) &&
                       workers_given - workers_needed < 1 &&
                       std::none_of(m_sites.begin(), m_sites.end(),
                                    [](const Site& pending) { return pending.unit_type == HABITAT; })) {
                m_options.back().script = "Eco-spheres need workers";

            } else if (unit_type == GREENHSE && !HasOrBuilds(GREENHSE) && HasOrBuilds(LANDPLT)) {
                m_options.back().script = "the first Eco-sphere";

            } else if (unit_type == RADAR && CountOwnUnits(RADAR) + CountPendingSites(RADAR) == 0 &&
                       GameManager_TurnCounter >= 3) {
                m_options.back().script = "the base's first Radar";

            } else if (unit_type == RADAR && spotter_radar_covers > 0) {
                m_options.back().script = "the defenses cannot see what they can hit";

            } else if (unit_type == RADAR && HasOrBuilds(GREENHSE)) {
                m_options.back().script = "part of the base's edge has no radar cover";
            }

            TagEconomyFix(m_options.back(), outlook);

            // the faster rows of the build menu, when the cargo pays for them: the engine's own turns and cost
            int32_t normal_turns;

            builder->GetTurnsToBuild(unit_type, 1, &normal_turns);

            int32_t fastest_turns = normal_turns;
            const Option normal = m_options.back();

            // one faster row, the fastest the cargo pays for: fewer near copies, fewer tokens
            for (const int32_t rate : {4, 2}) {
                // bundle 108: x4 triples the cost, x2 doubles it; only a mine pays for x4 (the classic AI never
                // builds at x4: j107 premium 652 raw by turn 100, 2/3 of it at x4)
                if (rate == 4 && unit_type != MININGST) {
                    continue;
                }

                int32_t speed_turns;
                const int32_t speed_cost = builder->GetTurnsToBuild(unit_type, rate, &speed_turns);

                if (speed_turns >= fastest_turns || speed_cost > builder->storage) {
                    continue;
                }

                Option fast = normal;

                fast.key = "b" + std::to_string(m_options.size());
                fast.build_rate = rate;
                fast.facts += ", built at x" + std::to_string(rate) + " speed: " + std::to_string(speed_turns) +
                              (speed_turns == 1 ? " turn" : " turns") + " and " + std::to_string(speed_cost) +
                              " raw materials instead";
                fast.data["speed"] = {{"rate", rate}, {"turns", speed_turns}, {"cost", speed_cost}};
                fastest_turns = speed_turns;

                // a mine only at the fastest rate the cargo pays for: each turn sooner mines more than the extra
                // costs (bundle 50; the user, 2026-11-18: "no way to build a mine using 56 raw, in 5 turns?"; jd50a
                // world 9: 17 mine orders at x1 by Constructors carrying 24 to 60)
                if (unit_type == MININGST) {
                    fast.key = normal.key;
                    m_options.back() = fast;

                } else {
                    m_options.push_back(fast);
                }

                break;
            }
        }
    }

    // fuel holds back the Eco-spheres: the mine with the most fuel that lifts it, without a question, else a Power
    // Station, which makes twice a Power Generator's power from the same fuel (j11-bundle11 world 3: fuel limited the
    // second Eco-sphere from turn 46 to 79; a mine on 10 fuel was offered as the fix on turn 52 and Jev took one on
    // 4 raw materials and no fuel instead)
    // To get ready for the Eco-sphere after next only once the first one stands or is being built: the first comes first
    // (j12-bundle12 world 9: a fuel mine scripted for later on turn 31 took the Constructor that built the first
    // Eco-sphere on turn 32 in j11; first points on turn 58 instead of 46)
    Option* fuel_fix = nullptr;
    const bool first_eco_started = HasOrBuilds(GREENHSE);

    for (Option& option : m_options) {
        if (option.action != Action::BUILD || (option.build_rate != 1 && option.unit_type != MININGST) ||
            !option.data.contains("eco_limit_fix") ||
            option.data["eco_limit_fix"].value("limit", "") != "fuel" ||
            (option.data["eco_limit_fix"].value("when", "") != "now" && !first_eco_started)) {
            continue;
        }

        if (option.unit_type == MININGST) {
            const int32_t fuel = option.data["resources"].value("fuel", 0);

            if (!fuel_fix || fuel_fix->unit_type != MININGST ||
                fuel > fuel_fix->data["resources"].value("fuel", 0)) {
                fuel_fix = &option;
            }

        } else if (option.unit_type == POWERSTN && !fuel_fix && outlook.now.limit == "fuel") {
            fuel_fix = &option;
        }
    }

    if (fuel_fix && fuel_fix->script.empty()) {
        fuel_fix->script = "the base needs fuel";
    }

    // bundle 64: factories halted for want of power while raw materials are stored: the fuel mined runs a Power Station
    // (6 power for 6 fuel, twice a generator's power per fuel); fm74x3norm-200 w3 s7: power 6 for a need of 10 to 12
    // from turn 70 to 120, a Power Station only by a mock's random pick, 250 raw materials unused
    if (!fuel_fix && factories > 0 && counts.raw_stock >= 40 &&
        (power_needed > power_generated ||
         (IsStoreFull(counts.raw_stock, counts.raw_capacity) && power_needed >= power_generated))) {
        for (Option& option : m_options) {
            if (option.action == Action::BUILD && option.unit_type == POWERSTN && option.script.empty()) {
                option.script = "the factories lack power";

                break;
            }
        }
    }

    // a low raw materials income: the richest mine, without a question, once the first Eco-sphere is started (the first
    // points come first, j12-bundle12) and while no other mine is on its way (j14-long200: one mine on 8 raw for 85 to
    // 100 turns while the classic AI had 4 to 6; its economy outgrew Jev's from turn 50 and wiped Jev out)
    // the fastest row the cargo pays for of the same building on the same site (bundle 50: mines were all built at x1,
    // 12 turns, by Constructors that carried enough for 6 or 5)
    const auto fastest_row = [this](Option* option) {
        for (Option& other : m_options) {
            if (other.action == option->action && other.unit_type == option->unit_type &&
                other.destination == option->destination && other.build_rate > option->build_rate) {
                option = &other;
            }
        }

        return option;
    };

    // bundle 61: the income fix (more mines while the income is under the target) waited for the first Eco-sphere, which
    // comes on turn 126-146 at normal raw (40 at rich raw): fm65x3norm-200 had 2.8 to 3.3 mines at turn 120. From turn 30
    // on it runs without it.
    // bundle 93: the income fix from turn 14 once the Heavy and the Light Vehicle Plant stand or are being built (without
    // the Light plant w9 s21 lost 3 of 3: it came on turn 42), unless the base is being rushed. On w8 s71 the second mine
    // was ordered on turn 52, the base held 2 to 10 raw from turn 30 to 62 and the classic AI has 4 mines at turn 57.
    if (!fuel_fix && (first_eco_started || GameManager_TurnCounter >= 30 ||
                      (GameManager_TurnCounter >= 14 && CountOwnUnits(LANDPLT) >= 1 && HasOrBuilds(LIGHTPLT) &&
                       !IsEarlyRush()))) {
        Cargo mining;
        Cargo mining_capacity;

        if (Complex* base = GetEconomyComplex()) {
            base->GetCargoMining(mining, mining_capacity);
        }

        const int32_t income_target = std::max(20, 12 * factories + 8);
        // bundle 61: two mines at once when two Constructors stand (one Constructor lays one mine and its connectors
        // for 12 to 40 turns; the 2.8 to 3.3 mines of fm65x3norm-200 came one after the other)
        int32_t mines_on_the_way = static_cast<int32_t>(
            std::count_if(m_sites.begin(), m_sites.end(), [](const Site& pending) { return pending.unit_type == MININGST; }));

        mines_on_the_way += static_cast<int32_t>(
            std::count_if(m_links.begin(), m_links.end(), [](const Link& link) { return link.unit_type == MININGST; }));
        mines_on_the_way += static_cast<int32_t>(std::count(m_turn_ordered.begin(), m_turn_ordered.end(), MININGST));

        for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
             it != it_end; ++it) {
            if ((*it).team == m_team && (*it).hits > 0 && (*it).GetOrder() == ORDER_BUILD &&
                (*it).GetBuildList().GetCount() > 0 && (*it).GetConstructedUnitType() == MININGST) {
                ++mines_on_the_way;
            }
        }

        const bool mine_on_its_way = mines_on_the_way >= (CountOwnUnits(CONSTRCT) >= 2 ? 2 : 1);
        Option* income_fix = nullptr;

        if (mining.raw < income_target && !mine_on_its_way) {
            for (Option& option : m_options) {
                if (option.action != Action::BUILD || option.unit_type != MININGST ||
                    !option.data.contains("resources")) {
                    continue;
                }

                const int32_t raw = option.data["resources"].value("raw", 0);

                if (raw >= 8 && (!income_fix || raw > income_fix->data["resources"].value("raw", 0))) {
                    income_fix = &option;
                }
            }
        }

        if (income_fix) {
            income_fix = fastest_row(income_fix);
        }

        if (income_fix && income_fix->script.empty()) {
            income_fix->script = "the base needs more raw materials";

        } else if (!income_fix && mining.raw < income_target && !mine_on_its_way &&
                   builder->GetUnitType() == CONSTRCT &&
                   builder->storage < BuildMenu_GetTurnsToBuild(MININGST, m_team) * Cargo_GetRawConsumptionRate(CONSTRCT, 1)) {
            // the Constructor carries too little for the mine: it saves up for it rather than start what else it
            // could pay for (mock m-b14-w3: a 15 raw deposit surveyed on turn 41, the Constructors spent each 20 raw
            // materials on Eco-spheres and Habitats and carried 24 only on turn 93)
            const std::vector<Point> sites = FindMineSites(builder, false);
            const bool rich_site = std::any_of(sites.begin(), sites.end(), [this](Point site) {
                int16_t raw;
                int16_t gold;
                int16_t fuel;

                Survey_GetTotalResourcesInArea(site.x, site.y, 1, &raw, &gold, &fuel, false, m_team);

                return raw >= 8;
            });

            // Eco-spheres and the Habitats they need are not held back: they score the points (j15-b14-long200
            // world 3: saved up 18 times, one Eco-sphere from turn 50 to 80 against 4 in j14)
            // once it carries half the mine, they wait too (mock m-b16a-w0: 21 of 24 saved, spent on an Eco-sphere,
            // one mine until turn 100)
            const bool half_saved = builder->storage * 2 >= BuildMenu_GetTurnsToBuild(MININGST, m_team) *
                                                                Cargo_GetRawConsumptionRate(CONSTRCT, 1);

            if (rich_site) {
                m_options.erase(std::remove_if(m_options.begin(), m_options.end(),
                                               [half_saved](const Option& option) {
                                                   return option.action == Action::BUILD && option.script.empty() &&
                                                          ((option.unit_type != GREENHSE &&
                                                            option.unit_type != HABITAT) ||
                                                           half_saved);
                                               }),
                                m_options.end());

                m_mine_saving_turn = GameManager_TurnCounter;

                SDL_Log("Jev %s: Constructor at %s saves raw materials for a mine: the base mines %d raw materials per "
                        "turn.",
                        GetTeamName(), JevAi_FormatPoint(Point(builder->grid_x, builder->grid_y)).c_str(), mining.raw);
            }
        }
    }

    if (builder->GetUnitType() == ENGINEER && IsFirstStorageDue(base_capacity.raw)) {
        const auto storage = std::find_if(m_options.begin(), m_options.end(), [](const Option& option) {
            return option.action == Action::BUILD && option.unit_type == ADUMP && !option.script.empty();
        });

        if (storage != m_options.end()) {
            std::rotate(m_options.begin(), storage, storage + 1);
        }
    }

    // one armed building as insurance: a team with no armed unit or building, no working factory and not both a
    // Constructor and an Engineer is out (src/scripter.cpp HasAttackPower, HasProductionInfrastructure,
    // HasConstructionInfrastructure); je31/je32-200 world 3 was eliminated on turn 11 when its one Tank died
    if (builder->GetUnitType() == ENGINEER && GameManager_TurnCounter >= 3 &&
        CountOwnUnits(GUNTURRT) + CountPendingSites(GUNTURRT) + CountOwnUnits(ARTYTRRT) + CountPendingSites(ARTYTRRT) +
                CountOwnUnits(ANTIMSSL) + CountPendingSites(ANTIMSSL) ==
            0) {
        auto turret = std::find_if(m_options.begin(), m_options.end(), [](const Option& option) {
            return option.action == Action::BUILD && option.unit_type == GUNTURRT;
        });

        if (turret != m_options.end()) {
            for (Option& option : m_options) {
                option.script.clear();
            }

            turret->script = "one armed building keeps the team in the game";
            std::rotate(m_options.begin(), turret, turret + 1);
        }
    }

    // the mine Constructor (the user, 2026-11-16: "it definitely should be mine-first, and keep building mines,
    // preferrably away from the enemy, continuously after the first. a constructor should always be tasked to build a
    // mine"): once the Heavy Vehicle Plant stands or is on its way, one Constructor builds nothing but mines while a
    // site of 8 or more raw materials is known, the richest first, saving up for the next when it carries too little;
    // the other Constructors build the rest (jd21-200, jd27-200: one mine at turn 40 in 17 of 18 games)
    // with two Constructors from the start (SetupStrategy buys one) the one that does not build the Heavy Vehicle Plant
    // is the mine Constructor from turn 1
    if (builder->GetUnitType() == CONSTRCT &&
        (HasOrBuilds(LANDPLT) || (CountOwnUnits(CONSTRCT) >= 2 && !IsRichestConstructor(builder)))) {
        bool assigned = false;

        for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
             it != it_end && !assigned; ++it) {
            assigned = (*it).team == m_team && (*it).hits > 0 && (*it).GetUnitType() == CONSTRCT &&
                       (*it).GetId() == m_mine_constructor;
        }

        if (!assigned) {
            m_mine_constructor = builder->GetId();

            SDL_Log("Jev %s: Constructor at %s becomes the mine Constructor.", GetTeamName(),
                    JevAi_FormatPoint(Point(builder->grid_x, builder->grid_y)).c_str());
        }

        if (m_mine_constructor != builder->GetId() && GameManager_TurnCounter - m_miner_saving_turn <= 1) {
            // the mine Constructor saves up for a known site: no other building takes the base's raw materials first
            // (mock m-b28-w0: it gathered 2 a turn for 10 turns while another Constructor paid 24 for a Power Station)
            // power, fuel and factories still go (Fable's advice, 2026-11-16)
            m_options.erase(std::remove_if(m_options.begin(), m_options.end(),
                                           [](const Option& option) {
                                               return option.action == Action::BUILD && option.unit_type != MININGST &&
                                                      option.unit_type != POWGEN && option.unit_type != POWERSTN &&
                                                      option.unit_type != LANDPLT && option.unit_type != LIGHTPLT;
                                           }),
                            m_options.end());
        }

        // power, fuel and the factories come first: the mine Constructor builds them too when they are due, and no
        // new mine starts while a mine stands switched off or unjoined or the base has no power left (Fable's advice,
        // 2026-11-16: je35-je37 world 9 seed 209 starved for power, 4-6 of 9 mines off, 450-550 raw stored at turn 80,
        // one plant; this block cleared every other builder script while a site was known)
        bool mines_wait = false;

        // bundle 99: not while the base has fewer than 3 mines: a base with no spare power starts no mine, and a base that
        // lacks fuel mines never has spare power (40 seeds at normal raw: the mine Constructor sat out most turns of the
        // eliminated games, w17 s22 ordered no mine; with the rule 15 eliminations instead of 18, score 9 instead of -2)
        if (Complex* base = GetEconomyComplex()) {
            mines_wait = base->power <= 0 && CountOwnUnits(MININGST) + CountPendingSites(MININGST) >= 3;
        }

        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End();
             it != it_end && !mines_wait; ++it) {
            mines_wait = (*it).team == m_team && (*it).hits > 0 && (*it).GetUnitType() == MININGST &&
                         (*it).GetOrder() == ORDER_POWER_OFF;
        }

        mines_wait |= std::any_of(m_links.begin(), m_links.end(), [](const Link& link) { return link.unit_type == MININGST; });

        // the second mine comes before the Light Vehicle Plant when a usable site is offered: at 60 raw stored the surplus
        // scripts the plant, and the mine Constructor built it and a Habitat first (bundle 141; 7 turns from the Heavy
        // Vehicle Plant to the mine's order instead of 1)
        const bool second_mine_open =
            CountOwnUnits(MININGST) + CountPendingSites(MININGST) <= 1 && HasOrBuilds(LANDPLT) &&
            std::any_of(m_options.begin(), m_options.end(), [](const Option& option) {
                return option.action == Action::BUILD && option.unit_type == MININGST &&
                       option.data.contains("resources") && option.data["resources"].value("raw", 0) >= 8;
            });
        const bool essential_script = std::any_of(m_options.begin(), m_options.end(), [second_mine_open](const Option& option) {
            if (second_mine_open && option.script == "the base needs a Light Vehicle Plant") {
                return false;
            }

            return option.script == "the base needs power" || option.script == "the base needs fuel" ||
                   option.script == "the factories lack power" ||
                   option.script == "the base needs a Heavy Vehicle Plant" ||
                   option.script == "the base needs a Light Vehicle Plant" ||
                   option.script == "the income runs more factories" ||
                   option.script == "raw materials pile up and every factory is busy";
        });

        if (m_mine_constructor == builder->GetId() && (mines_wait || essential_script)) {
            // nothing of the mine Constructor's own: the base's rules decide this turn
        } else if (m_mine_constructor == builder->GetId()) {
            Option* mine = nullptr;
            // before the first factory stands a lost Constructor can end the game (the game's rule: no Constructor
            // and no factory is out; je31-200 world 3: both lost to early Tanks on turn 11): only near the base and
            // out of the reach of the enemy units in sight
            const bool no_factory = CountOwnUnits(LANDPLT) == 0 && CountOwnUnits(LIGHTPLT) == 0;
            Point base_center;
            int32_t base_extent = 0;
            const bool have_base = GetBaseCenter(base_center, base_extent) || GetBasePosition(base_center);

            for (Option& option : m_options) {
                if (option.action == Action::BUILD && option.unit_type == MININGST &&
                    option.data.contains("resources")) {
                    // not the site another Constructor walks to (je44b w0 s42: both sent 18 cells to one site on turns
                    // 63 and 66, the second gave it up there and walked 15 cells back)
                    const Point destination = option.destination;

                    if (std::any_of(m_sites.begin(), m_sites.end(), [destination, builder](const Site& pending) {
                            return pending.unit_type == MININGST && pending.site == destination &&
                                   pending.unit_id != builder->GetId();
                        })) {
                        continue;
                    }

                    if (no_factory && (InMobileThreatReach(builder, option.destination) ||
                                       (have_base && JevAi_GetDistance(base_center, option.destination) >
                                                         base_extent + 8))) {
                        continue;
                    }

                    // the first is FindMineSites' best: richest, nearest, away from the enemy; a fuel-first list
                    // when the Eco-spheres wait for fuel
                    mine = &option;

                    break;
                }
            }

            // the fastest row its cargo pays for; a top-up first when the base stores what a full-speed mine costs
            // (the user, 2026-11-18: "no way to build a mine using 56 raw, in 5 turns?")
            Option* top_up = nullptr;

            if (mine) {
                mine = fastest_row(mine);

                int32_t full_turns;
                const int32_t full_cost = JevAi_GetFastestBuildCost(
                    builder, MININGST, builder->GetBaseValues()->GetAttribute(ATTRIB_STORAGE), &full_turns);

                if (builder->storage < full_cost) {
                    for (Option& option : m_options) {
                        if (option.action == Action::REFILL && option.data.value("action", "") == "refill" &&
                            option.data.value("base_raw", 0) >= full_cost - builder->storage &&
                            option.data.value("amount", 0) >= full_cost - builder->storage) {
                            top_up = &option;

                            break;
                        }
                    }
                }
            }

            if (top_up) {
                for (Option& option : m_options) {
                    if (&option != top_up) {
                        option.script.clear();
                    }
                }

                top_up->script = "the mine Constructor tops up for a fast mine";

            } else if (mine) {
                for (Option& option : m_options) {
                    if (&option != mine) {
                        option.script.clear();
                    }
                }

                // a new saving run may start after this mine
                m_miner_saving_since = -100;

                if (mine->script.empty()) {
                    mine->script = "the mine Constructor builds mines";
                }

            } else if (builder->storage < BuildMenu_GetTurnsToBuild(MININGST, m_team) *
                                              Cargo_GetRawConsumptionRate(CONSTRCT, 1) &&
                       GameManager_TurnCounter - m_miner_saving_since < 8 && !FindMineSites(builder, false).empty()) {
                // a known site it cannot pay yet: it saves up, it builds nothing else; only while it carries less
                // than a mine at x1 costs and for 8 turns at most (je31-200 world 9: it "saved" turns 25 to 58
                // carrying 25 to 35, the fuel-first mine options had no 5+ raw site it would take, and the other
                // Constructors waited all that time)
                if (GameManager_TurnCounter - m_miner_saving_turn > 1) {
                    m_miner_saving_since = GameManager_TurnCounter;
                }

                m_options.erase(std::remove_if(m_options.begin(), m_options.end(),
                                               [](const Option& option) { return option.action == Action::BUILD; }),
                                m_options.end());

                // the other Constructors leave the stock to it; the Engineers keep their share (no m_mine_saving_turn
                // here: the air defense and the connectors must not wait for every mine)
                m_miner_saving_turn = GameManager_TurnCounter;

                SDL_Log("Jev %s: the mine Constructor at %s saves raw materials for the next mine, it carries %d.",
                        GetTeamName(), JevAi_FormatPoint(Point(builder->grid_x, builder->grid_y)).c_str(),
                        builder->storage);
            }
        }
    }
}

void JevAi::AddProduceOptions(UnitInfo* factory) {
    Cargo materials;
    Cargo capacity;

    if (factory->GetComplex()) {
        factory->GetComplex()->GetCargoInfo(materials, capacity);
    }

    const int32_t rate = Cargo_GetRawConsumptionRate(factory->GetUnitType(), 1);
    Cargo mining;
    Cargo mining_capacity;

    if (factory->GetComplex()) {
        factory->GetComplex()->GetCargoMining(mining, mining_capacity);
    }

    const auto add_supply = [this, factory](Option& option, int32_t speed) {
        if (!factory->GetComplex()) {
            return;
        }
        const Cargo balance = ProductionManager_PreviewProduction(m_team, factory->GetComplex(), factory, speed);
        option.data["supply"] = {{"raw_balance", balance.raw}, {"fuel_balance", balance.fuel},
                                 {"power_balance", balance.power}, {"workers_balance", balance.life},
                                 {"gold_balance", balance.gold}};
        option.facts += "; next turn at this speed: raw " + std::to_string(balance.raw) + ", fuel " +
                        std::to_string(balance.fuel) + ", power " + std::to_string(balance.power) + ", workers " +
                        std::to_string(balance.life);
    };

    int32_t anti_air = 0;
    const int32_t combat = CountDefenders(&anti_air) - anti_air;
    // half of the Defend group outranges a Tank, so that it can answer artillery; the other half holds the front line
    int32_t long_range = 0;

    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        long_range += IsDefender(it->Get()) && JevAi_IsLongRange(m_team, (*it).GetUnitType());
    }

    // the commander's size, and up to 4 more while raw materials pile up; only the commander's places are filled
    // without a question
    const int32_t defend_size = m_defend_size + m_surplus_places;
    // three quarters long range once the enemy's armor outclasses Tanks: Assault Guns and Missile Crawlers take the
    // places (bundle 44)
    const bool tanks_outclassed = IsOutclassedByArmor(TANK);
    const int32_t long_range_size = tanks_outclassed ? (defend_size * 3 + 3) / 4 : (defend_size + 1) / 2;
    const int32_t long_range_open = long_range_size - long_range - CountInProduction(false, false, false, false, true);
    const int32_t front_in_production =
        CountInProduction(true, false, false) - CountInProduction(false, false, false, false, true);
    const int32_t front_open = (defend_size - long_range_size) - (combat - long_range) - front_in_production;
    const int32_t front_open_commanded =
        (m_defend_size - (tanks_outclassed ? (m_defend_size * 3 + 3) / 4 : (m_defend_size + 1) / 2)) -
        (combat - long_range) - front_in_production;
    // one Mobile Anti Aircraft per Defend group of up to 7, two for a larger one
    // with the places the surplus adds (j12-bundle12 world 9: one Mobile Anti Aircraft for up to 10 units)
    const int32_t anti_air_size = m_enemy_air_seen ? 1 + (m_defend_size + m_surplus_places) / 8 : 0;
    const int32_t anti_air_open = anti_air_size - anti_air - CountInProduction(false, true, false);
    // the Raid group fills after the Defend group: combat units beyond its size
    const int32_t raiders = static_cast<int32_t>(m_raiders.size());
    const int32_t raid_open =
        m_raid_size - raiders -
        std::max(0, CountInProduction(true, false, false) - std::max(0, defend_size - combat));
    const int32_t scouts = CountOwnUnits(SCOUT);
    const int32_t interceptor_size = m_enemy_seen ? JevAi_Interceptors : 0;
    const int32_t interceptors = static_cast<int32_t>(m_interceptors.size());
    // a spotter for each task group: the Defend group's screen ahead of its posts, and one that goes with the Raid
    // group (the user, 2026-11-13: Scouts give the task groups vision, screen, scout and are light defense)
    const int32_t spotter_size = 1 + (m_raid_size > 0 ? 1 : 0);
    const int32_t scout_group = scouts - interceptors - (m_defend_spotter != 0) - (m_raid_spotter != 0);
    const int32_t scouts_in_production = CountInProduction(false, false, true);
    const int32_t scouts_open = m_scout_size + spotter_size + interceptor_size - scouts - scouts_in_production;
    const EconomyOutlook outlook = GetEconomyOutlook();


    for (const ResourceID unit_type : Builder_GetBuildableUnits(m_team, factory->GetUnitType())) {
        // units serve a group or the economy; a combat unit only fills an open place in the Defend group
        std::string place;
        std::string script;
        json place_data;

        if (JevAi_IsGroundCombatUnit(m_team, unit_type)) {
            const bool is_long_range = JevAi_IsLongRange(m_team, unit_type);

            if ((is_long_range ? long_range_open : front_open) <= 0) {
                if (long_range_open <= 0 && front_open <= 0 && raid_open > 0) {
                    place = ", fills a place in the Raid group, which has " + std::to_string(raiders) + " of " +
                            std::to_string(m_raid_size);
                    place_data = {{"group", "raid"}, {"has", raiders}, {"size", m_raid_size}};

                } else {
                    continue;
                }

            } else {
            place = ", fills a " + std::string(is_long_range ? "long range" : "front line") +
                    " place in the Defend group, which has " +
                    std::to_string(is_long_range ? long_range : combat - long_range) + " of " +
                    std::to_string(is_long_range ? long_range_size : defend_size - long_range_size);
            place_data = {{"group", is_long_range ? "defend_long_range" : "defend_front"},
                          {"has", is_long_range ? long_range : combat - long_range},
                          {"size", is_long_range ? long_range_size : defend_size - long_range_size}};

            if (m_surplus_places > 0) {
                place += ", " + std::to_string(m_surplus_places) +
                         (m_surplus_places == 1 ? " place" : " places") + " more while raw materials pile up";
                place_data["surplus_places"] = m_surplus_places;
            }

            // a Missile Crawler for an open long range place once the enemy's long range units were seen: range 10
            // against their Rocket Launchers and Missile Crawlers (j16-b15-long200: offered 100 to 160 times a game,
            // never chosen; Tanks were Jev's largest loss); it comes before the front line Tank
            const bool crawler_wanted = m_enemy_long_range_seen && long_range_open > 0 && mining.raw >= 16 &&
                                        [this, factory]() {
                                            const auto types = Builder_GetBuildableUnits(m_team, factory->GetUnitType());

                                            return std::find(types.begin(), types.end(), MISSLLCH) != types.end();
                                        }();

            if (unit_type == MISSLLCH && crawler_wanted) {
                script = "enemy long range units were seen: a Missile Crawler outranges them";
            }

            // an Assault Gun for an open long range place once the enemy's armor outclasses Tanks (bundle 44)
            if (unit_type == ARTILLRY && is_long_range && tanks_outclassed && !crawler_wanted && long_range_open > 0) {
                script = "the enemy's armor outclasses Tanks: an Assault Gun";
            }

            // a Tank for an open front line place (j8-bundle8: chosen 66 times of 76)
            if (unit_type == TANK && !is_long_range && front_open_commanded > 0 && !crawler_wanted) {
                script = "the Defend group has an open front line place";
            }

            // a high stock fills the open places, the surplus ones included (bundle 114)
            // from 80 since bundle 133
            if (script.empty() && materials.raw >= JevAi_PlaceScriptStock && outlook.now.limit != "raw" &&
                unit_type == (is_long_range ? MISSLLCH : TANK)) {
                script = "raw materials pile up: the Defend group has an open place";
            }
            }

        } else if (unit_type == SP_FLAK) {
            if (anti_air_open <= 0) {
                continue;
            }

            place = ", the Defend group's air defense: enemy aircraft were seen, it has " + std::to_string(anti_air) +
                    " of " + std::to_string(anti_air_size);
            place_data = {{"group", "defend_air"}, {"has", anti_air}, {"size", anti_air_size}};

        } else if (unit_type == SCOUT) {
            // Scouts that keep dying are not replaced for ever (j9-bundle9: 60 Scouts lost in 8 games)
            if (scouts_open <= 0 || m_lost_by_type[SCOUT] >= JevAi_OfferedScoutLosses) {
                continue;
            }

            // the places in order: the Scout group finds the enemy base, the Defend group's screen, the
            // interceptors, the Raid group's spotter; the first two without a question
            if (scout_group + scouts_in_production < m_scout_size) {
                place = ", fills a place in the Scout group, which has " + std::to_string(std::max(0, scout_group)) +
                        " of " + std::to_string(m_scout_size);
                place_data = {{"group", "scouts"}, {"has", std::max(0, scout_group)}, {"size", m_scout_size}};

                // without a question only while the enemy base is not found: afterwards the Scout group's pickets
                // near it are lost often (mock m-b9-w0: 9 Scouts), and Jev weighs the replacement
                if (!m_enemy_base_seen && m_lost_by_type[SCOUT] < JevAi_ScriptedScoutLosses) {
                    script = "the Scout group has an open place";
                }

            } else if (m_defend_spotter == 0 && scout_group + scouts_in_production == m_scout_size) {
                place = ", the Defend group's screen: it watches from a few cells ahead of the group's posts, so the "
                        "group sees the enemy coming, the group has none";
                place_data = {{"group", "defend_screen"}, {"has", 0}, {"size", 1}};

                if (m_lost_by_type[SCOUT] < JevAi_ScriptedScoutLosses) {
                    script = "the Defend group has no screen";
                }

            } else if (interceptors < interceptor_size) {
                place = ", fills an interceptor place in the Defend group: it chases enemy raiders such as Scouts "
                        "near the base and the builders, the group has " + std::to_string(interceptors) + " of " +
                        std::to_string(interceptor_size);
                place_data = {{"group", "defend_interceptors"}, {"has", interceptors}, {"size", interceptor_size}};

            } else {
                place = ", the Raid group's spotter: it goes with the group and sees ahead of it, the group has none";
                place_data = {{"group", "raid_spotter"}, {"has", 0}, {"size", 1}};

                // the Raid group does not set out without it (the user, 2026-11-15)
                if (m_raid_size > 0 && raiders >= m_raid_size && m_raid_spotter == 0 &&
                    m_lost_by_type[SCOUT] < JevAi_ScriptedScoutLosses) {
                    script = "the Raid group waits for its spotter";
                }
            }

        } else if (unit_type == REPAIR || unit_type == SPLYTRCK) {
            // the Defend group's support once it has 3 combat units: a Repair Unit and a Supply Truck
            int32_t have = CountOwnUnits(unit_type);

            for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End();
                 it != it_end; ++it) {
                have += (*it).team == m_team && (*it).hits > 0 && JevAi_IsFactory((*it).GetUnitType()) &&
                        (*it).GetOrder() == ORDER_BUILD && (*it).GetOrderState() != ORDER_STATE_UNIT_READY &&
                        (*it).GetBuildList().GetCount() > 0 && (*it).GetConstructedUnitType() == unit_type;
            }

            // two Repair Units for a Defend group of 8 while raw materials pile up (bundle 54)
            if (combat < 3 || have >= ((unit_type == REPAIR && combat >= 8 && materials.raw >= 100) ? 2 : 1)) {
                continue;
            }

            place = unit_type == REPAIR ? ", the Defend group's support: it repairs damaged units, the group has none"
                                        : ", the Defend group's support: it reloads units low on ammunition, the "
                                          "group has none";
            place_data = {{"group", unit_type == REPAIR ? "defend_repair" : "defend_supply"}, {"has", 0}, {"size", 1}};

            // a repaired unit is a unit not lost (j8-bundle8: Jev lost 50 units and buildings, never had a Repair Unit)
            if (unit_type == REPAIR && (m_lost_by_type[REPAIR] < 2 || materials.raw >= 100)) {
                script = have == 0 ? "the Defend group has no Repair Unit" : "raw materials pile up: a second Repair Unit";
            }

        } else if (unit_type == SURVEYOR) {
            // at least 2, a lost one replaced at once, up to 4 while raw materials pile up (the user, 2026-11-15: more
            // when materials and plants are available); none once the laps have nothing open. The old "after 3 lost,
            // no more" left worlds 0 and 3 without a Surveyor from turns 114 and 152 (j16-b15-long200): production
            // pauses only after 3 losses in 30 turns, and the lap where one died waits 30 turns
            const int32_t surveyors = CountOwnUnits(SURVEYOR) + CountInProduction(false, false, false, true);
            const int32_t recent_losses = static_cast<int32_t>(
                std::count_if(m_survey_losses.begin(), m_survey_losses.end(), [](const auto& loss) {
                    return GameManager_TurnCounter - loss.second < 30;
                }));

            // after turn 130 one Surveyor at most (bundle 44, Fable's review: about 190 Surveyors produced after turn 140
            // in 36 games against 33 mine orders, 246 lost after turn 90)
            // two until the ground near the base is surveyed, then one after turn 130 (bundle 51: je44b-200 world 3,
            // 64-80% of the land within 14 cells surveyed by turn 80 and rich sites 4-12 cells out never found)
            const bool ground_known = GetSurveyedShare(14) >= 90 && GetSurveyedShare(24) >= 80;

            if (surveyors >= 4 || recent_losses >= 3 || !HasOpenSurveyWork() ||
                (GameManager_TurnCounter > 130 && surveyors >= 1 && ground_known)) {
                continue;
            }

            if (surveyors == 0) {
                script = "the base has no Surveyor";

            } else if (surveyors == 1) {
                script = "the base keeps 2 Surveyors";

            } else if (materials.raw >= 30) {
                script = "raw materials pile up: another Surveyor";
            }

        } else if (unit_type == ENGINEER) {
            // Engineers lay the connectors to far mines and build the air defense: 4, 6 when either waits, losses
            // replaced (mock m-b14-w9: one Engineer built three Anti Aircraft turrets one after another on turns 92 to
            // 111 while Ground Attack Planes struck; the user, 2026-11-15: Light Vehicle Plants are cheap, Jev could
            // have several Engineers)
            int32_t have = CountOwnUnits(ENGINEER);

            for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End();
                 it != it_end; ++it) {
                have += (*it).team == m_team && (*it).hits > 0 && JevAi_IsFactory((*it).GetUnitType()) &&
                        (*it).GetOrder() == ORDER_BUILD && (*it).GetOrderState() != ORDER_STATE_UNIT_READY &&
                        (*it).GetBuildList().GetCount() > 0 && (*it).GetConstructedUnitType() == ENGINEER;
            }

            int32_t connectors_waiting = 0;

            for (const Link& link : m_links) {
                connectors_waiting += static_cast<int32_t>(link.connectors.size());
            }

            const bool work_waits = IsAirDefenseWanted() || connectors_waiting >= 4;

            // more while raw materials pile up: the builders' time, not the rules, held back what gets built (bundle 54;
            // fm53-200: 239 loads for Missile Launchers, 140 built)
            const int32_t engineers_wanted = std::max(work_waits ? JevAi_EngineersWorkWaits : JevAi_Engineers,
                                                      materials.raw >= 200 ? 8 : materials.raw >= 100 ? 6 : 0);

            if (have < engineers_wanted &&
                m_lost_by_type[ENGINEER] < JevAi_EngineerLosses) {
                script = "the base needs Engineers";
            }

        } else if (unit_type == CONSTRCT) {
            // a team without Constructors cannot rebuild a factory or a mine: a second one without a question (Jev
            // took a Tank both times it had none, j16-b15-long200 world 3 turns 160 and 172; it chose the Constructor
            // 9 of 9 times with one left; mock m-b16e-w3: plant and Constructors lost, never rebuilt)
            int32_t constructors = CountOwnUnits(CONSTRCT);

            for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End();
                 it != it_end; ++it) {
                constructors += (*it).team == m_team && (*it).hits > 0 && (*it).GetOrder() == ORDER_BUILD &&
                                (*it).GetBuildList().GetCount() > 0 && (*it).GetConstructedUnitType() == CONSTRCT;
            }

            if (constructors == 0) {
                script = "the team has no Constructor";

            } else if (constructors == 1) {
                script = "the team has only one Constructor";

            } else if (constructors == 2 && m_mine_constructor != 0 && materials.raw >= 30 &&
                       !(!m_enemy_army.empty() && combat < 4)) {
                // bundle 75: not while enemy combat units were seen in the last 15 turns and the army is under 4
                // (b72norm-200 world 3 seed 203: three Constructors on turns 40-60 against 3 combat units, 6 units
                // to the enemy's 25 at turn 80)
                // the mine Constructor builds only mines: two more for the plants, the Eco-spheres and the power
                // (Fable's advice, 2026-11-16: bundle 22's plants were ordered, not standing, for want of builders)
                script = "the mine Constructor leaves one builder for the rest";

            } else if (constructors < (IsStoreFull(materials.raw, capacity.raw) ? 6 : 4) && materials.raw >= 150) {
                // bundle 54: the stock pays for more large buildings at a time
                script = "raw materials pile up: another Constructor";
            }

        } else if (unit_type == SCANNER) {
            // a spotter for each group with units that fire farther than a Scout sees, Missile Crawlers (the user,
            // 2026-11-15: every long range group brings a spotter whose scan is at least its longest range)
            int32_t scanners = CountOwnUnits(SCANNER);

            for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End();
                 it != it_end; ++it) {
                scanners += (*it).team == m_team && (*it).hits > 0 && JevAi_IsFactory((*it).GetUnitType()) &&
                            (*it).GetOrder() == ORDER_BUILD && (*it).GetOrderState() != ORDER_STATE_UNIT_READY &&
                            (*it).GetBuildList().GetCount() > 0 && (*it).GetConstructedUnitType() == SCANNER;
            }

            const int32_t wanted = (NeedsScanner(false) ? 1 : 0) + (m_raid_size > 0 && NeedsScanner(true) ? 1 : 0);

            if (scanners >= wanted || m_lost_by_type[SCANNER] >= JevAi_ScannerLosses) {
                continue;
            }

            place = ", the long range spotter: your Missile Crawlers fire " +
                    std::to_string(JevAi_GetTypeRange(m_team, MISSLLCH)) + " cells, a Scout sees " +
                    std::to_string(JevAi_GetTypeScan(m_team, SCOUT)) + ", a Scanner " +
                    std::to_string(JevAi_GetTypeScan(m_team, SCANNER)) + "; you have " + std::to_string(scanners) +
                    " of " + std::to_string(wanted);
            place_data = {{"group", "long_range_spotter"}, {"has", scanners}, {"size", wanted}};
            script = "the long range units need a spotter that sees as far as they fire";

        } else {
            continue;
        }

        const int32_t turns = BuildMenu_GetTurnsToBuild(unit_type, m_team);
        std::string facts = "produce a " + JevAi_GetTypeName(unit_type) + ": " +
                            JevAi_DescribePurpose(m_team, unit_type) + " " + std::to_string(turns) + " turns, " +
                            std::to_string(turns * rate) + " raw materials, " + JevAi_DescribeType(m_team, unit_type) +
                            ", you have " + std::to_string(CountOwnUnits(unit_type));
        UnitValues* values = UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], unit_type);
        int32_t score = values->GetAttribute(ATTRIB_ATTACK) - CountOwnUnits(unit_type) * 5;

        if (unit_type == CONSTRCT || unit_type == ENGINEER || unit_type == SURVEYOR) {
            score = (CountOwnUnits(unit_type) < 2) ? 30 : -5;
        }

        m_options.push_back({"p" + std::to_string(m_options.size()),
                             Action::PRODUCE,
                             Point(),
                             unit_type,
                             nullptr,
                             facts,
                             score,
                             {{"action", "produce"},
                              {"type", JevAi_GetTypeName(unit_type)},
                              {"purpose", JevAi_PurposeData(m_team, unit_type)},
                              {"turns", turns},
                              {"cost", turns * rate},
                              {"stats", JevAi_StatsData(m_team, unit_type)},
                              {"have", CountOwnUnits(unit_type)},
                              {"per_turn", rate},
                              {"base_mines", mining.raw}}});

        // the stock can be empty while the income pays for production: say both
        m_options.back().facts += ", uses " + std::to_string(rate) +
                                  " raw materials per turn from the base, which mines " + std::to_string(mining.raw) +
                                  " per turn" + place;

        if (!place_data.is_null()) {
            m_options.back().data["group_place"] = place_data;
        }

        m_options.back().script = script;

        // the economy outlook: a Constructor or a Surveyor can lift what limits the next Eco-sphere; while raw
        // materials limit it, every unit produced takes from it
        TagEconomyFix(m_options.back(), outlook);

        if (outlook.now.limit == "raw" && !m_options.back().data.contains("eco_limit_fix")) {
            m_options.back().facts += ", it uses raw materials the next Eco-sphere needs";
            m_options.back().data["eco_limit_uses_raw"] = true;
        }

        // the faster rows: a factory draws more raw materials from the base each turn, which spends a surplus
        const Option normal = m_options.back();
        m_options.back().build_rate = 1;
        add_supply(m_options.back(), 1);
        int32_t fastest_turns;

        factory->GetTurnsToBuild(unit_type, 1, &fastest_turns);

        // bundle 108: x2 at most (x4 triples the cost)
        for (const int32_t speed : {2}) {
            int32_t speed_turns;
            const int32_t speed_cost = factory->GetTurnsToBuild(unit_type, speed, &speed_turns);
            const int32_t per_turn = Cargo_GetRawConsumptionRate(factory->GetUnitType(), speed);

            if (speed_turns >= fastest_turns) {
                continue;
            }

            Option fast = normal;

            fast.key = "p" + std::to_string(m_options.size());
            fast.build_rate = speed;
            fast.facts += ", produced at x" + std::to_string(speed) + " speed: " + std::to_string(speed_turns) +
                          (speed_turns == 1 ? " turn" : " turns") + " and " + std::to_string(speed_cost) +
                          " raw materials instead, " + std::to_string(per_turn) +
                          " per turn from the base, which mines " + std::to_string(mining.raw) + " per turn";
            fast.data["speed"] = {{"rate", speed},
                                  {"turns", speed_turns},
                                  {"cost", speed_cost},
                                  {"per_turn", per_turn},
                                  {"base_mines", mining.raw}};
            add_supply(fast, speed);
            fastest_turns = speed_turns;
            m_options.push_back(fast);
            break;
        }
    }

    m_options.push_back({"nothing",
                         Action::STAY,
                         Point(),
                         INVALID_ID,
                         nullptr,
                         "produce nothing this turn; the base has " + std::to_string(materials.raw) + " of " +
                             std::to_string(capacity.raw) + " raw materials stored and mines " +
                             std::to_string(mining.raw) + " per turn",
                         0,
                         {{"action", "produce_nothing"},
                          {"base_raw", materials.raw},
                          {"base_raw_capacity", capacity.raw},
                          {"base_mines", mining.raw}}});

    if (outlook.now.limit == "raw") {
        m_options.back().facts += ", it keeps the raw materials the next Eco-sphere needs";
        m_options.back().data["eco_limit_keeps_raw"] = true;
    }

    if (m_raw_surplus) {
        m_options.back().facts += ", raw materials pile up: " + std::to_string(materials.raw) + " stored, " +
                                  std::to_string(m_raw_history.empty() ? 0 : m_raw_history.front()) +
                                  " three turns ago";
        m_options.back().data["raw_piles_up_from"] = m_raw_history.empty() ? 0 : m_raw_history.front();
    }
}

bool JevAi::IsScoutDeathZone(Point cell) const {
    const int32_t turn = GameManager_TurnCounter;

    return std::count_if(m_unexplained_scout_losses.begin(), m_unexplained_scout_losses.end(),
                         [cell](Point loss) { return JevAi_GetDistance(loss, cell) <= JevAi_ScoutDeathZoneRadius; }) >=
               JevAi_ScoutDeathZoneLosses ||
           std::count_if(m_scout_losses.begin(), m_scout_losses.end(), [cell, turn](const auto& loss) {
               return turn - loss.second <= 15 && JevAi_GetDistance(loss.first, cell) <= JevAi_ScoutDeathZoneRadius;
           }) >= JevAi_ScoutDeathZoneLosses;
}

bool JevAi::IsScoutRouteUnsafe(Point from, Point to) const {
    const int32_t length = std::max(1, JevAi_GetDistance(from, to));
    const int32_t turn = GameManager_TurnCounter;

    for (int32_t step = 0; step <= length; step += 2) {
        const Point cell(from.x + (to.x - from.x) * step / length, from.y + (to.y - from.y) * step / length);

        if (IsScoutDeathZone(cell) || std::any_of(m_attacks.begin(), m_attacks.end(), [&](const Attack& attack) {
                return turn - attack.turn <= 5 && JevAi_GetDistance(attack.attacker, cell) <= attack.range + 1;
            })) {
            return true;
        }
    }

    return false;
}

void JevAi::AddScoutOptions(UnitInfo* scout) {
    // Scouts find the enemy base, then watch the way in from a post on it
    const Point position(scout->grid_x, scout->grid_y);
    Point base;

    if (scout->speed == 0 || !GetBasePosition(base)) {
        return;
    }

    const bool base_found =
        std::any_of(m_sightings.begin(), m_sightings.end(), [](const Sighting& sighting) { return sighting.building; });

    if (!base_found) {
        // the most promising unexplored land: far from the own base, not too far from the scout
        Point best;
        int32_t best_score = INT32_MIN;

        for (int32_t x = 0; x < ResourceManager_MapSize.x; x += 3) {
            for (int32_t y = 0; y < ResourceManager_MapSize.y; y += 3) {
                const Point cell(x, y);

                if (IsExplored(cell) || Access_GetSurfaceType(x, y) != SURFACE_TYPE_LAND || IsScoutDeathZone(cell)) {
                    continue;
                }

                const int32_t score = JevAi_GetDistance(base, cell) - JevAi_GetDistance(position, cell) / 2;

                // the route checked only for the better candidates: it costs a walk along the line
                if (score > best_score && !IsScoutRouteUnsafe(position, cell)) {
                    best = cell;
                    best_score = score;
                }
            }
        }

        if (best_score == INT32_MIN) {
            return;
        }

        const int32_t distance = JevAi_GetDistance(position, best);

        m_options.push_back({"e" + std::to_string(m_options.size()),
                             Action::MOVE,
                             best,
                             INVALID_ID,
                             nullptr,
                             "search for the enemy base: head for unexplored land at " + JevAi_FormatPoint(best) +
                                 ", " + std::to_string(distance) + " cells away and " +
                                 std::to_string(JevAi_GetDistance(base, best)) +
                                 " cells from your base; the enemy base is not found yet, it is likely far from yours",
                             25,
                             {{"action", "search_enemy"},
                              {"to", JevAi_PointData(best)},
                              {"distance", distance},
                              {"from_base", JevAi_GetDistance(base, best)}}});
        return;
    }

    // a post on the way in, about twelve cells out, that no other picket holds
    constexpr int32_t post_distance = 12;
    Point origin;

    GetEnemyDirection(origin);

    const int32_t length = std::max(1, JevAi_GetDistance(base, origin));
    const int32_t step = std::min(post_distance, length - 1);
    const Point target(base.x + (origin.x - base.x) * step / length, base.y + (origin.y - base.y) * step / length);
    Point post;
    int32_t nearest = INT32_MAX;

    for (int32_t x = target.x - 2; x <= target.x + 2; ++x) {
        for (int32_t y = target.y - 2; y <= target.y + 2; ++y) {
            if (JevAi_IsInsideMap(Point(x, y)) && !IsScoutDeathZone(Point(x, y)) &&
                Access_IsAccessible(scout->GetUnitType(), m_team, x, y, AccessModifier_SameClassBlocks) &&
                JevAi_GetDistance(target, Point(x, y)) < nearest) {
                post = Point(x, y);
                nearest = JevAi_GetDistance(target, post);
            }
        }
    }

    if (nearest == INT32_MAX) {
        return;
    }

    for (const auto& picket : m_pickets) {
        if (picket.first != scout->GetId() && JevAi_GetDistance(picket.second, post) < 4) {
            return;
        }
    }

    const int32_t distance = JevAi_GetDistance(position, post);

    m_options.push_back({"w" + std::to_string(m_options.size()),
                         Action::MOVE,
                         post,
                         INVALID_ID,
                         nullptr,
                         "watch the way in: go to " + JevAi_FormatPoint(post) + ", " + std::to_string(distance) +
                             " cells away, on the way from the enemy base near " + JevAi_FormatPoint(origin) +
                             " to yours, and stay there on sentry as early warning and as a spotter for your long "
                             "range defenses",
                         20,
                         {{"action", "picket"},
                          {"to", JevAi_PointData(post)},
                          {"distance", distance},
                          {"enemy_at", JevAi_PointData(origin)}}});
}

bool JevAi::IsDefender(UnitInfo* unit) const {
    // every ground combat unit and every Mobile Anti Aircraft belongs to the Defend group; Scouts and Scanners scout
    return unit->team == m_team && (unit->flags & MOBILE_LAND_UNIT) && unit->hits > 0 &&
           (JevAi_IsGroundCombatUnit(m_team, unit->GetUnitType()) || unit->GetUnitType() == SP_FLAK) &&
           !IsRaider(unit);
}

int32_t JevAi::CountDefenders(int32_t* anti_air) const {
    int32_t count = 0;

    if (anti_air) {
        *anti_air = 0;
    }

    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        if (IsDefender(it->Get())) {
            ++count;

            if (anti_air && (*it).GetUnitType() == SP_FLAK) {
                ++*anti_air;
            }
        }
    }

    return count;
}

int32_t JevAi::CountInProduction(bool combat, bool anti_air, bool scout, bool surveyor, bool long_range) const {
    int32_t count = 0;

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        if ((*it).team != m_team || (*it).hits == 0 || !JevAi_IsFactory((*it).GetUnitType()) ||
            (*it).GetOrder() != ORDER_BUILD || (*it).GetOrderState() == ORDER_STATE_UNIT_READY ||
            (*it).GetBuildList().GetCount() == 0) {
            continue;
        }

        const ResourceID product = (*it).GetConstructedUnitType();

        if (product == INVALID_ID) {
            continue;
        }

        count += (combat && JevAi_IsGroundCombatUnit(m_team, product)) || (anti_air && product == SP_FLAK) ||
                 (scout && product == SCOUT) || (surveyor && product == SURVEYOR) ||
                 (long_range && JevAi_IsLongRange(m_team, product));
    }

    return count;
}

bool JevAi::GetThreatAnchor(Point& anchor, Point& origin, bool& enemy_known) const {
    // the middle of the Defend group's posts: a few cells out from the base toward where the enemy comes from, the
    // map center before the enemy is known
    Point center;
    int32_t extent;

    if (!GetBaseCenter(center, extent)) {
        return false;
    }

    enemy_known = GetEnemyDirection(origin);

    const int32_t length = std::max(1, JevAi_GetDistance(center, origin));
    // at the edge of the base, between the buildings and the way in: defenders stay where the base's own turrets help
    // (j5-groups world 3: posts 3 cells beyond the edge stood within reach of the enemy base 15 cells away)
    const int32_t out = std::min(length - 1, std::max(2, extent + 1));

    anchor = Point(center.x + (origin.x - center.x) * out / length, center.y + (origin.y - center.y) * out / length);

    return true;
}

bool JevAi::FindPost(UnitInfo* unit, Point anchor, Point& post, bool chase) const {
    // the free cell nearest the anchor that the unit can reach, apart from the other posts; needs ComputeReach(unit)
    int64_t best = INT64_MAX;

    for (int32_t radius_x = -5; radius_x <= 5; ++radius_x) {
        for (int32_t radius_y = -5; radius_y <= 5; ++radius_y) {
            const Point cell(anchor.x + radius_x, anchor.y + radius_y);

            if (!JevAi_IsInsideMap(cell) || GetReachCost(cell) < 0 || IsFactoryExit(cell) ||
                !(cell == Point(unit->grid_x, unit->grid_y) ||
                  Access_IsAccessible(unit->GetUnitType(), m_team, cell.x, cell.y, AccessModifier_SameClassBlocks))) {
                continue;
            }

            if (unit->GetUnitType() == SCOUT && IsScoutDeathZone(cell)) {
                continue;
            }

            // a post out of reach of enemies that hit the team on the last turns and outrange the unit (j10-bundle10
            // world 9: a Tank and an Assault Gun went back to posts a Missile Crawler 9 cells away covered)
            if (!chase && InAttackerReach(unit, cell)) {
                continue;
            }

            // never within reach of a known enemy defense, with a margin of two cells
            if (std::any_of(m_sightings.begin(), m_sightings.end(), [&](const Sighting& sighting) {
                    return sighting.building && sighting.range > 0 &&
                           JevAi_GetDistance(sighting.at, cell) <= sighting.range + 2;
                })) {
                continue;
            }

            if (std::any_of(m_posts.begin(), m_posts.end(),
                            [&](const auto& item) {
                                return item.first != unit->GetId() && JevAi_GetDistance(item.second, cell) < 2;
                            }) ||
                std::any_of(m_pickets.begin(), m_pickets.end(),
                            [&](const auto& item) { return JevAi_GetDistance(item.second, cell) < 2; })) {
                continue;
            }

            const int64_t score = static_cast<int64_t>(JevAi_GetDistance(anchor, cell)) * 1000 + GetReachCost(cell);

            if (score < best) {
                best = score;
                post = cell;
            }
        }
    }

    return best != INT64_MAX;
}

int32_t JevAi::ScriptDefender(UnitInfo* unit) {
    // -1: an enemy is near, Jev decides; 0: nothing to do now; 1: the controller moved the unit toward its post
    const Point position(unit->grid_x, unit->grid_y);

    // Mobile Anti Aircraft hold a post among the Eco-spheres, the planes' first target, with no question: they cannot
    // shoot at ground units (j15-b14-long200: 13 lost, posted at the Defend group's front 8 cells out of the base and
    // moved further by Jev's answers, killed by Rocket Launchers, Missile Crawlers and Tanks)
    if (unit->GetUnitType() == SP_FLAK) {
        Point anchor;
        Point center;
        int32_t extent;

        if (GetEcoSphereCenter(anchor)) {
            return ScriptToPost(unit, anchor, "the Defend group's air defense");
        }

        return GetBaseCenter(center, extent) ? ScriptToPost(unit, center, "the Defend group's air defense") : 0;
    }

    int32_t nearest_enemy = -1;
    const int32_t danger = GetDanger(unit, position, &nearest_enemy);

    if (danger > 0 ||
        (nearest_enemy >= 0 && nearest_enemy <= unit->GetBaseValues()->GetAttribute(ATTRIB_SCAN))) {
        return -1;
    }

    Point anchor;
    Point origin;
    bool enemy_known;

    // a raid on the base, the builders or the group's posts: the nearest units answer it, Scouts or not (j10-bundle10
    // world 9: only Scouts chased raiders, the base had none, enemy Scouts and a Missile Crawler went unanswered)
    // the group answers raids inside the base, and shelling from up to 15 cells out by enemies that outrange it; fast
    // raiders further out and builders far away are the interceptors' (mock m-b11b-w9: Tanks chased enemy Scouts,
    // twice as fast, 10 cells beyond the base for 4 turns)
    Point raider;
    Point center;
    int32_t extent;

    if (FindRaider(unit, raider) && GetBaseCenter(center, extent)) {
        const int32_t own_range = unit->GetBaseValues()->GetAttribute(ATTRIB_RANGE);
        const bool outranges =
            std::any_of(m_sightings.begin(), m_sightings.end(),
                        [&](const Sighting& item) { return item.at == raider && item.range > own_range; }) ||
            std::any_of(m_attacks.begin(), m_attacks.end(),
                        [&](const Attack& item) { return item.attacker == raider && item.range > own_range; });

        if (JevAi_GetDistance(center, raider) <= extent + (outranges ? 15 : 8) && IsRaidResponder(unit, raider) &&
            ChaseRaider(unit, raider, "the Defend group") > 0) {
            return 1;
        }
    }

    // until the first factory stands the combat units guard the Constructors' sites: a team with no Constructor and
    // no factory is out (je31/je32-200 world 3: early Tanks killed both Constructors at the base on turn 11)
    if (CountOwnUnits(LANDPLT) == 0 && CountOwnUnits(LIGHTPLT) == 0) {
        Point guard;
        int32_t guard_distance = INT32_MAX;

        for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
             it != it_end; ++it) {
            if ((*it).team != m_team || (*it).hits == 0 || (*it).GetUnitType() != CONSTRCT) {
                continue;
            }

            Point at((*it).grid_x, (*it).grid_y);
            const uint32_t id = (*it).GetId();
            const auto site = std::find_if(m_sites.begin(), m_sites.end(),
                                           [id](const Site& pending) { return pending.unit_id == id; });

            if (site != m_sites.end()) {
                at = site->site;
            }

            if (JevAi_GetDistance(position, at) < guard_distance) {
                guard = at;
                guard_distance = JevAi_GetDistance(position, at);
            }
        }

        if (guard_distance != INT32_MAX) {
            return ScriptToPost(unit, guard, "the builders' guard");
        }
    }

    // the far mine's escort: the two front line units of the Defend group nearest to the mine Constructor's site far
    // out post there while it walks and builds (bundle 51; the user's list, 2026-11-18: escorts for far mines)
    Point far_mine;

    if (unit->GetUnitType() != SP_FLAK && GetFarMineSite(far_mine)) {
        const int32_t own_distance = JevAi_GetDistance(position, far_mine);
        int32_t closer = 0;

        for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
             it != it_end && closer < 2; ++it) {
            if (it->Get() == unit || !IsDefender(it->Get()) || (*it).GetUnitType() == SP_FLAK) {
                continue;
            }

            const int32_t distance = JevAi_GetDistance(Point((*it).grid_x, (*it).grid_y), far_mine);

            closer += distance < own_distance || (distance == own_distance && (*it).GetId() < unit->GetId());
        }

        if (closer < 2) {
            return ScriptToPost(unit, far_mine, "the far mine's escort");
        }
    }

    if (!GetThreatAnchor(anchor, origin, enemy_known)) {
        return 0;
    }

    return ScriptToPost(unit, anchor, "the Defend group");
}

int32_t JevAi::ScriptToPost(UnitInfo* unit, Point anchor, const char* role) {
    // 0: at its post or no post; 1: the controller moved the unit toward its post
    const Point position(unit->grid_x, unit->grid_y);

    ComputeReach(unit);

    auto item = std::find_if(m_posts.begin(), m_posts.end(),
                             [unit](const auto& entry) { return entry.first == unit->GetId(); });
    Point post;

    // a post stays while the axis stays, the unit can still get there and no factory stood up next to it since
    // (j9b-bundle9b world 9: a Scanner's post became a Heavy Vehicle Plant's exit)
    Point center;
    int32_t extent;

    if (item != m_posts.end() && JevAi_GetDistance(item->second, anchor) <= 5 &&
        (item->second == position || GetReachCost(item->second) >= 0) && !IsFactoryExit(item->second) &&
        !InAttackerReach(unit, item->second) &&
        // a kept post out of the reach of enemy buildings known to fire, as FindPost checks for new ones (j17-b16
        // world 0: one Missile Launcher of range 12 killed 10 units on the same posts on turns 96 to 118)
        std::none_of(m_sightings.begin(), m_sightings.end(), [&item](const Sighting& sighting) {
            return sighting.building && sighting.range > 0 &&
                   JevAi_GetDistance(sighting.at, item->second) <= sighting.range + 2;
        })) {
        post = item->second;

    } else if (FindPost(unit, anchor, post) ||
               // with the way in under fire, a post back in the base
               (GetBaseCenter(center, extent) && FindPost(unit, center, post))) {
        if (item != m_posts.end()) {
            item->second = post;

        } else {
            m_posts.push_back({unit->GetId(), post});
        }

    } else {
        return 0;
    }

    if (JevAi_GetDistance(position, post) <= 1) {
        if (unit->GetOrder() == ORDER_AWAIT) {
            UnitsManager_SetNewOrder(unit, ORDER_SENTRY, ORDER_STATE_EXECUTING_ORDER);
        }

        return 0;
    }

    if (unit->speed == 0) {
        return 0;
    }

    SDL_Log("Jev %s: %s of %s goes to its post at %s.", GetTeamName(), JevAi_GetUnitName(unit).c_str(), role,
            JevAi_FormatPoint(post).c_str());

    m_unit = unit;
    m_scripted = true;
    m_last_action = Action::MOVE;
    m_move_start = position;
    unit->move_to_grid_x = post.x;
    unit->move_to_grid_y = post.y;

    UnitsManager_SetNewOrder(unit, ORDER_MOVE, ORDER_STATE_INIT);

    ++m_turn_moves;
    StartWait();
    m_state = State::WAIT_FOR_UNIT;

    return 1;
}

int32_t JevAi::ScriptScanner(UnitInfo* unit) {
    // Scanners watch the base from its edge on sentry: the first toward the way enemies come, more on the other sides
    // (the user: more than one is only useful spread around the base; Radar does this once it can be spared)
    const Point position(unit->grid_x, unit->grid_y);
    int32_t nearest_enemy = -1;

    if (GetDanger(unit, position, &nearest_enemy) > 0) {
        return -1;
    }

    Point center;
    int32_t extent;
    Point origin;

    if (!GetBaseCenter(center, extent)) {
        return 0;
    }

    // a group's long range spotter stands among the units it spots for (the user, 2026-11-15): a Scanner sees 14, a
    // Missile Crawler fires 10, so from among them it sees all they reach; in a charge, between them and the target,
    // out of the target's reach
    const bool raid_role = unit->GetId() == m_raid_scanner;

    if (unit->GetId() != 0 && (raid_role || unit->GetId() == m_defend_scanner)) {
        // the units that fire farther than they see
        int64_t sum_x = 0;
        int64_t sum_y = 0;
        int32_t count = 0;

        for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
             it != it_end; ++it) {
            UnitInfo* member = it->Get();

            if (member->team == m_team && member->hits > 0 && (raid_role ? IsRaider(member) : IsDefender(member)) &&
                member->GetBaseValues()->GetAttribute(ATTRIB_RANGE) > member->GetBaseValues()->GetAttribute(ATTRIB_SCAN)) {
                sum_x += member->grid_x;
                sum_y += member->grid_y;
                ++count;
            }
        }

        if (count == 0) {
            return 0;
        }

        Point anchor(static_cast<int32_t>(sum_x / count), static_cast<int32_t>(sum_y / count));
        const char* role = raid_role ? "the Raid group's long range spotter" : "the Defend group's long range spotter";

        if (!raid_role && m_charge.active &&
            std::find(m_charge.spotters.begin(), m_charge.spotters.end(), unit->GetId()) != m_charge.spotters.end()) {
            const int32_t length = JevAi_GetDistance(anchor, m_charge.at);
            const int32_t keep_off = m_charge.target_range + 2;

            if (length > keep_off) {
                anchor = JevAi_Ahead(anchor, m_charge.at, std::min(length - keep_off, 4));
            }

            role = "the Defend group's charge spotter";

        } else if (raid_role && m_raid_launched) {
            anchor = JevAi_Ahead(anchor, m_raid_target, 2);
        }

        return ScriptToPost(unit, anchor, role);
    }

    GetEnemyDirection(origin);

    int32_t index = 0;

    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        index += (*it).team == m_team && (*it).hits > 0 && (*it).GetUnitType() == SCANNER &&
                 (*it).GetId() < unit->GetId();
    }

    // the direction to the enemy, turned by a quarter for each further Scanner
    Point toward(origin.x - center.x, origin.y - center.y);

    for (int32_t turn = 0; turn < index % 4; ++turn) {
        toward = Point(-toward.y, toward.x);
    }

    const int32_t length = std::max(1, std::max(std::abs(toward.x), std::abs(toward.y)));
    const int32_t out = extent + 1;
    const Point anchor(center.x + toward.x * out / length, center.y + toward.y * out / length);

    return ScriptToPost(unit, anchor, "the base watch");
}

bool JevAi::GetSurveyCenter(Point& center) {
    // the middle of the base's buildings on even x and y, kept until it moves more than 5 cells: GetBasePosition is one
    // building and jumps when that one dies (j16-b15-long200 world 9, turn 121: unsurveyed land within 14 cells went
    // from 18 to 201)
    Point middle;
    int32_t extent;

    if (!GetBaseCenter(middle, extent) && !GetBasePosition(middle)) {
        if (m_survey_center.x < 0) {
            return false;
        }

        center = m_survey_center;

        return true;
    }

    middle = Point(middle.x & ~1, middle.y & ~1);

    if (m_survey_center.x < 0 ||
        std::max(std::abs(middle.x - m_survey_center.x), std::abs(middle.y - m_survey_center.y)) > 5) {
        if (m_survey_center.x >= 0) {
            SDL_Log("Jev %s: the survey center moves from %s to %s.", GetTeamName(),
                    JevAi_FormatPoint(m_survey_center).c_str(), JevAi_FormatPoint(middle).c_str());
        }

        m_survey_center = middle;
        m_survey_claims.clear();
        m_survey_attempts.clear();
        m_survey_attempt_turns.clear();
    }

    center = m_survey_center;

    return true;
}

std::vector<Point> JevAi::GetSurveyWaypoints(Point center, int32_t lap, int32_t side) const {
    // one side of a square lap, corner to corner, a waypoint every 4 cells: a Surveyor surveys the 3x3 around each
    // cell it steps on, so a lap surveys a band 3 cells wide and the laps 4 apart leave one row between them, a fuel
    // row (raw lies on even x and y only, the lines on odd ones)
    const int32_t distance = 1 + 4 * lap;
    const Point corners[4] = {Point(center.x - distance, center.y - distance),
                              Point(center.x + distance, center.y - distance),
                              Point(center.x + distance, center.y + distance),
                              Point(center.x - distance, center.y + distance)};
    const Point from = corners[side];
    const Point to = corners[(side + 1) % 4];
    const Point step((to.x - from.x) / (2 * distance), (to.y - from.y) / (2 * distance));
    std::vector<Point> waypoints;

    for (int32_t offset = 0;; offset += 4) {
        offset = std::min(offset, 2 * distance);

        const Point cell(std::clamp(from.x + step.x * offset, 0, ResourceManager_MapSize.x - 1),
                         std::clamp(from.y + step.y * offset, 0, ResourceManager_MapSize.y - 1));

        if (waypoints.empty() || !(waypoints.back() == cell)) {
            waypoints.push_back(cell);
        }

        if (offset == 2 * distance) {
            break;
        }
    }

    return waypoints;
}

bool JevAi::IsSurveyWaypointOpen(Point waypoint) const {
    // land in the 3x3 around the waypoint the team has not surveyed yet
    const uint16_t surveyed_bit = UnitsManager_TeamInfo[m_team].team_units->hash_team_id;

    for (int32_t x = waypoint.x - 1; x <= waypoint.x + 1; ++x) {
        for (int32_t y = waypoint.y - 1; y <= waypoint.y + 1; ++y) {
            if (JevAi_IsInsideMap(Point(x, y)) && Access_GetSurfaceType(x, y) == SURFACE_TYPE_LAND &&
                (ResourceManager_CargoMap[ResourceManager_MapSize.x * y + x] & surveyed_bit) == 0) {
                return true;
            }
        }
    }

    return false;
}

void JevAi::CountSurveyTry(Point waypoint) {
    // one try a waypoint a turn, whichever Surveyor counts it
    const int32_t key = waypoint.y * ResourceManager_MapSize.x + waypoint.x;
    const auto last = m_survey_attempt_turns.find(key);

    if (last != m_survey_attempt_turns.end() && last->second == GameManager_TurnCounter) {
        return;
    }

    ++m_survey_attempts[key];
    m_survey_attempt_turns[key] = GameManager_TurnCounter;
}

bool JevAi::IsSurveyWaypointPending(Point waypoint) const {
    // open and not given up after 4 tries
    const auto tries = m_survey_attempts.find(waypoint.y * ResourceManager_MapSize.x + waypoint.x);

    return IsSurveyWaypointOpen(waypoint) && (tries == m_survey_attempts.end() || tries->second < 4);
}

bool JevAi::IsSurveyLossZone(Point cell) const {
    // a Surveyor was lost within 5 cells in the last 30 turns; the reach of an enemy building known to fire (j17-b16
    // world 3: one Missile Launcher of range 11 killed Surveyors on turns 50, 74 and 93, each at another cell); an
    // armed enemy unit seen in the last 2 turns, with a move's margin (j17-b16: 7 Surveyors lost to Scouts and Tanks)
    const int32_t turn = GameManager_TurnCounter;

    return std::any_of(m_survey_losses.begin(), m_survey_losses.end(),
                       [cell, turn](const auto& loss) {
                           return turn - loss.second < 30 && JevAi_GetDistance(loss.first, cell) <= 5;
                       }) ||
           std::any_of(m_sightings.begin(), m_sightings.end(), [cell, turn](const Sighting& sighting) {
               return sighting.range > 0 &&
                      ((sighting.building && JevAi_GetDistance(sighting.at, cell) <= sighting.range + 1) ||
                       (!sighting.building && turn - sighting.turn <= 2 &&
                        JevAi_GetDistance(sighting.at, cell) <= sighting.range + 4));
           });
}

int32_t JevAi::FindSurveyTarget(UnitInfo* unit, Point waypoint, Point& target) const {
    // the cell to send the Surveyor to for a waypoint: the waypoint, or the cheapest cell next to it when the waypoint
    // itself is blocked; 1: found, 0: unreachable, -1: in danger now (kept for later). Needs ComputeReach(unit).
    int32_t best_cost = INT32_MAX;
    bool unsafe = false;

    for (int32_t x = waypoint.x - 1; x <= waypoint.x + 1; ++x) {
        for (int32_t y = waypoint.y - 1; y <= waypoint.y + 1; ++y) {
            const Point cell(x, y);
            const bool is_waypoint = x == waypoint.x && y == waypoint.y;

            if (!JevAi_IsInsideMap(cell) || GetReachCost(cell) < 0 ||
                !Access_IsAccessible(SURVEYOR, m_team, x, y, AccessModifier_SameClassBlocks)) {
                continue;
            }

            if (GetDanger(unit, cell, nullptr) > 0 || IsScoutDeathZone(cell) || InAttackerReach(unit, cell) ||
                IsSurveyLossZone(cell) || (unit->GetUnitType() == SURVEYOR && InMobileThreatReach(unit, cell))) {
                unsafe = true;

                continue;
            }

            // the waypoint itself first: a cell next to it surveys less of the lap's band
            const int32_t cost = GetReachCost(cell) + (is_waypoint ? 0 : 2);

            if (cost < best_cost) {
                best_cost = cost;
                target = cell;
            }
        }
    }

    if (best_cost != INT32_MAX) {
        return 1;
    }

    return unsafe ? -1 : 0;
}

bool JevAi::HasOpenSurveyWork() {
    // land within the laps the team has not surveyed, away from where Surveyors were lost lately
    Point center;

    if (!GetSurveyCenter(center)) {
        return true;
    }

    for (int32_t lap = 0; lap < JevAi_SurveyLaps; ++lap) {
        for (int32_t side = 0; side < 4; ++side) {
            for (const Point waypoint : GetSurveyWaypoints(center, lap, side)) {
                if (IsSurveyWaypointPending(waypoint) && !IsSurveyLossZone(waypoint)) {
                    return true;
                }
            }
        }
    }

    return false;
}

int32_t JevAi::GetSurveyedShare(int32_t radius) const {
    // the share of land within `radius` cells of the survey center (a square, as LogSurvey counts) the team surveyed
    const uint16_t surveyed_bit = UnitsManager_TeamInfo[m_team].team_units->hash_team_id;
    const Point center = m_survey_center;
    int32_t land = 0;
    int32_t surveyed = 0;

    if (center.x < 0) {
        return 0;
    }

    for (int32_t x = center.x - radius; x <= center.x + radius; ++x) {
        for (int32_t y = center.y - radius; y <= center.y + radius; ++y) {
            if (!JevAi_IsInsideMap(Point(x, y)) || Access_GetSurfaceType(x, y) != SURFACE_TYPE_LAND) {
                continue;
            }

            ++land;
            surveyed += (ResourceManager_CargoMap[ResourceManager_MapSize.x * y + x] & surveyed_bit) != 0;
        }
    }

    return land ? 100 * surveyed / land : 100;
}

bool JevAi::GetFarMineSite(Point& site) const {
    // the mine Constructor's site, walked to or being built, more than 6 cells beyond the base's buildings (bundle 51:
    // je44b-200 world 0 seed 101, the mine Constructor went alone to a raw 15 site 20 cells out and died there)
    Point center;
    int32_t extent;

    if (m_mine_constructor == 0 || !GetBaseCenter(center, extent)) {
        return false;
    }

    for (const Site& pending : m_sites) {
        if (pending.unit_id == m_mine_constructor && pending.unit_type == MININGST &&
            JevAi_GetDistance(center, pending.site) > extent + 6) {
            site = pending.site;

            return true;
        }
    }

    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End(); it != it_end;
         ++it) {
        if ((*it).team == m_team && (*it).hits > 0 && (*it).GetId() == m_mine_constructor &&
            (*it).GetOrder() == ORDER_BUILD && (*it).GetBuildList().GetCount() > 0 &&
            (*it).GetConstructedUnitType() == MININGST &&
            JevAi_GetDistance(center, Point((*it).grid_x, (*it).grid_y)) > extent + 6) {
            site = Point((*it).grid_x, (*it).grid_y);

            return true;
        }
    }

    return false;
}

void JevAi::LogSurvey() const {
    // every 20 turns: how far the laps got, how much land near the survey center is surveyed, the rich raw sites known
    const uint16_t surveyed_bit = UnitsManager_TeamInfo[m_team].team_units->hash_team_id;
    const Point center = m_survey_center;

    if (center.x < 0) {
        return;
    }

    int32_t innermost_open = -1;

    for (int32_t lap = 0; lap < JevAi_SurveyLaps && innermost_open < 0; ++lap) {
        for (int32_t side = 0; side < 4 && innermost_open < 0; ++side) {
            for (const Point waypoint : GetSurveyWaypoints(center, lap, side)) {
                if (IsSurveyWaypointPending(waypoint)) {
                    innermost_open = lap;

                    break;
                }
            }
        }
    }

    int32_t land[2] = {0, 0};
    int32_t surveyed[2] = {0, 0};
    std::string rich;
    int32_t rich_count = 0;

    for (int32_t x = center.x - 24; x <= center.x + 24; ++x) {
        for (int32_t y = center.y - 24; y <= center.y + 24; ++y) {
            if (!JevAi_IsInsideMap(Point(x, y)) || Access_GetSurfaceType(x, y) != SURFACE_TYPE_LAND) {
                continue;
            }

            const uint16_t value = ResourceManager_CargoMap[ResourceManager_MapSize.x * y + x];
            const bool known = (value & surveyed_bit) != 0;
            const int32_t distance = std::max(std::abs(x - center.x), std::abs(y - center.y));

            for (int32_t ring = 0; ring < 2; ++ring) {
                if (distance <= (ring == 0 ? 14 : 24)) {
                    ++land[ring];
                    surveyed[ring] += known;
                }
            }

            if (known && !(value & (CARGO_FUEL | CARGO_GOLD)) && (value & CARGO_MASK) >= 10) {
                ++rich_count;

                if (rich_count <= 6) {
                    rich += " " + JevAi_FormatPoint(Point(x, y)) + " raw " + std::to_string(value & CARGO_MASK) + ";";
                }
            }
        }
    }

    SDL_Log("Jev %s: survey: center %s, innermost open lap %d, %d Surveyors with a lap, land surveyed %d%% within 14 "
            "and %d%% within 24, %d rich raw cells known:%s",
            GetTeamName(), JevAi_FormatPoint(center).c_str(), innermost_open + 1,
            static_cast<int32_t>(m_survey_claims.size()), land[0] ? 100 * surveyed[0] / land[0] : 0,
            land[1] ? 100 * surveyed[1] / land[1] : 0, rich_count, rich.c_str());
}

int32_t JevAi::ScriptSurveyor(UnitInfo* unit) {
    // 1: the controller sent the Surveyor on, 0: nothing safe to survey now. Square laps around the survey center,
    // innermost first, each Surveyor walking one side it claimed, the side toward the enemy last; a fuel cell of 4 to 9
    // means a fuel peak 2 cells to one side, which the Surveyor steps over to see (the user, 2026-11-15: a spiral with
    // gaps, and a look around what it finds). Only the team's own survey is read.
    const uint16_t surveyed_bit = UnitsManager_TeamInfo[m_team].team_units->hash_team_id;
    const Point position(unit->grid_x, unit->grid_y);
    static const char* const side_names[4] = {"north", "east", "south", "west"};
    Point center;

    m_survey_near_done = false;

    if (unit->speed == 0 || !GetSurveyCenter(center)) {
        return 0;
    }

    ComputeReach(unit);

    std::vector<Point>& trail = m_survey_trail[unit->GetId()];

    if (trail.empty() || !(trail.back() == position)) {
        trail.push_back(position);

        if (trail.size() > 8) {
            trail.erase(trail.begin());
        }
    }

    // the claims of Surveyors that are gone
    for (auto it = m_survey_claims.begin(); it != m_survey_claims.end();) {
        bool alive = false;

        for (auto unit_it = UnitsManager_MobileLandSeaUnits.Begin(), unit_end = UnitsManager_MobileLandSeaUnits.End();
             unit_it != unit_end; ++unit_it) {
            if ((*unit_it).team == m_team && (*unit_it).hits > 0 && (*unit_it).GetId() == it->first) {
                alive = true;

                break;
            }
        }

        it = alive ? std::next(it) : m_survey_claims.erase(it);
    }

    const auto go = [this, unit, position](Point target) {
        m_unit = unit;
        m_scripted = true;
        m_last_action = Action::MOVE;
        m_move_start = position;
        unit->move_to_grid_x = target.x;
        unit->move_to_grid_y = target.y;

        UnitsManager_SetNewOrder(unit, ORDER_MOVE, ORDER_STATE_INIT);

        ++m_turn_moves;
        StartWait();
        m_state = State::WAIT_FOR_UNIT;

        return 1;
    };

    // hit last turn: back toward the survey center, its lap side given up for the others (bundle 51)
    if (const auto hit = m_surveyor_hits.find(unit->GetId());
        hit != m_surveyor_hits.end() && GameManager_TurnCounter - hit->second <= 1) {
        m_survey_claims.erase(unit->GetId());

        if (JevAi_GetDistance(position, center) > 3) {
            const Point back = JevAi_Ahead(position, center, std::max(1, static_cast<int32_t>(unit->speed)));

            SDL_Log("Jev %s: Surveyor at %s was hit: it pulls back toward %s.", GetTeamName(),
                    JevAi_FormatPoint(position).c_str(), JevAi_FormatPoint(back).c_str());

            return go(back);
        }
    }

    // a fuel or raw find within a short walk: a deposit's halo raises every second cell for about 4 cells around it
    // (ResourceAllocator::Optimize), so a raw cell of 4 to 11 points to a richer one 2 cells on, as the classic AI's
    // survey follows non-zero cells to their unsurveyed neighbours (Fable's review, 2026-11-16; jb17..jd21: rich raw
    // sites within 24 cells surveyed by turn 50, 0 of 2 on world 0 and 1 of 5 on world 3)
    {
        Point best;
        int32_t best_cost = INT32_MAX;
        int32_t find_value = 0;
        bool find_raw = false;
        Point find_at;

        for (int32_t x = position.x - 6; x <= position.x + 6; ++x) {
            for (int32_t y = position.y - 6; y <= position.y + 6; ++y) {
                if (!JevAi_IsInsideMap(Point(x, y))) {
                    continue;
                }

                const uint16_t value = ResourceManager_CargoMap[ResourceManager_MapSize.x * y + x];
                const int32_t amount = value & CARGO_MASK;

                const bool fuel_find = (value & CARGO_FUEL) && amount >= 4 && amount <= 9;
                const bool raw_find = (value & CARGO_MATERIALS) && amount >= 4 && amount <= 11;

                if ((value & surveyed_bit) == 0 || (value & CARGO_GOLD) || !(fuel_find || raw_find)) {
                    continue;
                }

                // the fuel around the team's own mines is known: a mine's own patch is no find (mock m-b16b-w0: the
                // first 4 turns spent on fuel next to the starting mine)
                bool own_mine_near = false;

                for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End();
                     it != it_end && !own_mine_near; ++it) {
                    own_mine_near = (*it).team == m_team && (*it).GetUnitType() == MININGST &&
                                    JevAi_GetDistance(Point((*it).grid_x, (*it).grid_y), Point(x, y)) <= 4;
                }

                if (own_mine_near) {
                    continue;
                }

                const Point sides[4] = {Point(x - 2, y), Point(x + 2, y), Point(x, y - 2), Point(x, y + 2)};

                for (const Point cell : sides) {
                    Point target;

                    if (!JevAi_IsInsideMap(cell) || Access_GetSurfaceType(cell.x, cell.y) != SURFACE_TYPE_LAND ||
                        (ResourceManager_CargoMap[ResourceManager_MapSize.x * cell.y + cell.x] & surveyed_bit) != 0 ||
                        std::max(std::abs(cell.x - center.x), std::abs(cell.y - center.y)) > 24 ||
                        FindSurveyTarget(unit, cell, target) != 1) {
                        continue;
                    }

                    const int32_t cost = GetReachCost(target);

                    const auto tries = m_survey_attempts.find(cell.y * ResourceManager_MapSize.x + cell.x);

                    if (cost > 0 && cost <= unit->speed * 2 && cost < best_cost &&
                        (tries == m_survey_attempts.end() || tries->second < 4)) {
                        best = target;
                        best_cost = cost;
                        find_value = amount;
                        find_raw = raw_find;
                        find_at = cell;
                    }
                }
            }
        }

        if (best_cost != INT32_MAX) {
            SDL_Log("Jev %s: Surveyor at %s examines a %s find of %d next to %s.", GetTeamName(),
                    JevAi_FormatPoint(position).c_str(), find_raw ? "raw" : "fuel", find_value,
                    JevAi_FormatPoint(find_at).c_str());

            ++m_survey_attempts[find_at.y * ResourceManager_MapSize.x + find_at.x];

            return go(best);
        }
    }

    bool waits = false;
    // the side just found blocked is not claimed again in the same call (Fable's second review: two tries a call)
    SurveyClaim blocked_claim{};
    bool has_blocked_claim = false;

    // tries fade: a waypoint blocked 15 turns ago is tried again
    for (auto it = m_survey_attempt_turns.begin(); it != m_survey_attempt_turns.end();) {
        if (GameManager_TurnCounter - it->second > 15) {
            m_survey_attempts.erase(it->first);
            it = m_survey_attempt_turns.erase(it);

        } else {
            ++it;
        }
    }

    for (int32_t attempt = 0; attempt < 2; ++attempt) {
        // walk its own side: as far along as this turn's movement goes, stopping before a waypoint in danger
        auto claim = m_survey_claims.find(unit->GetId());

        if (claim != m_survey_claims.end()) {
            std::vector<Point> waypoints = GetSurveyWaypoints(center, claim->second.lap, claim->second.side);

            if (claim->second.reversed) {
                std::reverse(waypoints.begin(), waypoints.end());
            }

            Point first;
            Point furthest;
            int32_t furthest_index = -1;
            int32_t beyond_index = -1;
            bool have_first = false;

            for (int32_t index = claim->second.next; index < static_cast<int32_t>(waypoints.size()); ++index) {
                const Point waypoint = waypoints[index];

                if (!IsSurveyWaypointPending(waypoint)) {
                    continue;
                }

                Point target;
                const int32_t found = FindSurveyTarget(unit, waypoint, target);

                // the Surveyor stood on the waypoint's cell lately, or next to a blocked one, and the 3x3 still has a
                // cell it cannot survey from there: done, not walked back to (mock m-b21-w0: [32,33] and [36,32] in turn
                // for 6 turns; m-b27-w0: 3 cells in turn for 7 turns)
                if (found == 1 && std::find(trail.begin(), trail.end(), target) != trail.end()) {
                    m_survey_attempts[waypoint.y * ResourceManager_MapSize.x + waypoint.x] = 4;

                    continue;
                }

                if (found != 1 || GetReachCost(target) == 0) {
                    waits |= found < 0;

                    if (have_first) {
                        break;
                    }

                    continue;
                }

                if (!have_first) {
                    first = target;
                    furthest = target;
                    furthest_index = index;
                    have_first = true;

                    if (GetReachCost(target) > unit->speed) {
                        break;
                    }

                } else if (GetReachCost(target) <= unit->speed) {
                    furthest = target;
                    furthest_index = index;

                } else {
                    beyond_index = index;

                    break;
                }
            }

            // the next waypoint is out of this turn's reach: go on along the lap's line as far as the movement goes,
            // not stop at the waypoint (mock m-b16b-w0: about 4 cells a turn of the Surveyor's 7)
            if (have_first && beyond_index >= 0 && GetReachCost(furthest) <= unit->speed) {
                const Point from = waypoints[furthest_index];
                const Point to = waypoints[beyond_index];
                const int32_t length = std::max(std::abs(to.x - from.x), std::abs(to.y - from.y));
                const Point step(length ? (to.x - from.x) / length : 0, length ? (to.y - from.y) / length : 0);

                for (int32_t offset = length - 1; offset > 0; --offset) {
                    const Point cell(from.x + step.x * offset, from.y + step.y * offset);
                    const int32_t cost = GetReachCost(cell);

                    if (cost > GetReachCost(furthest) && cost <= unit->speed &&
                        Access_IsAccessible(SURVEYOR, m_team, cell.x, cell.y, AccessModifier_SameClassBlocks) &&
                        GetDanger(unit, cell, nullptr) == 0 && !IsScoutDeathZone(cell) &&
                        !InAttackerReach(unit, cell) && !IsSurveyLossZone(cell) &&
                        !InMobileThreatReach(unit, cell)) {
                        furthest = cell;

                        break;
                    }
                }
            }

            // a waypoint beyond this turn's movement: one turn's hop toward it, to the safe cell nearest it, so the
            // way is checked again every turn (mock m-b16d-w3: sent to a waypoint 20 cells off, the Surveyor crossed
            // the reach of a known enemy Missile Launcher and was lost on the way)
            bool hopping = false;

            if (have_first && GetReachCost(furthest) > unit->speed) {
                Point hop;
                bool found_hop = false;
                const auto is_safe_hop = [&](Point cell) {
                    return GetReachCost(cell) > 0 && GetReachCost(cell) <= unit->speed &&
                           Access_IsAccessible(SURVEYOR, m_team, cell.x, cell.y, AccessModifier_SameClassBlocks) &&
                           GetDanger(unit, cell, nullptr) == 0 && !IsScoutDeathZone(cell) &&
                           !InAttackerReach(unit, cell) && !IsSurveyLossZone(cell) &&
                           !InMobileThreatReach(unit, cell) &&
                           std::find(trail.begin(), trail.end(), cell) == trail.end();
                };

                // the cell this turn reaches on the cheapest path to the waypoint, walking back from it downhill over
                // the reach costs: every hop is progress on the path (Fable's review, 2026-11-16; mock m-b21-w0 and
                // m-b27-w0: the straight-line hop swung between cells next to each other for 6 to 7 turns)
                if (GetReachCost(furthest) > 0) {
                    Point cell = furthest;

                    while (GetReachCost(cell) > unit->speed) {
                        Point lower = cell;

                        for (int32_t direction = 0; direction < 8; ++direction) {
                            const Point next(cell.x + DIRECTION_OFFSETS[direction].x,
                                             cell.y + DIRECTION_OFFSETS[direction].y);
                            const int32_t cost = GetReachCost(next);

                            if (cost >= 0 && cost < GetReachCost(lower)) {
                                lower = next;
                            }
                        }

                        if (lower == cell) {
                            break;
                        }

                        cell = lower;
                    }

                    if (is_safe_hop(cell)) {
                        hop = cell;
                        found_hop = true;
                    }
                }

                // else, around danger on that path, the safe cell nearest the waypoint in a straight line, one the
                // Surveyor did not stand on lately
                if (!found_hop) {
                    int32_t hop_distance = JevAi_GetDistance(position, furthest);

                    for (int32_t x = position.x - unit->speed; x <= position.x + unit->speed; ++x) {
                        for (int32_t y = position.y - unit->speed; y <= position.y + unit->speed; ++y) {
                            const Point cell(x, y);

                            if (!is_safe_hop(cell)) {
                                continue;
                            }

                            const int32_t distance = JevAi_GetDistance(cell, furthest);

                            if (distance < hop_distance) {
                                hop = cell;
                                hop_distance = distance;
                                found_hop = true;
                            }
                        }
                    }
                }

                if (!found_hop) {
                    // a waypoint with no safe hop toward it counts a try, so that after 4 the side goes on past it;
                    // before, the claim was dropped and the same side claimed again every turn (Fable's review,
                    // 2026-11-16: jb17..jb25 world 0 seed 42, a Surveyor stood 4 to 26 of the first 80 turns). One
                    // try a turn, none when the Surveyor only ran out of movement, and tries fade after 15 turns
                    // (Fable's second review: 8 to 25 waypoints a game closed for good, two thirds never approached)
                    const Point waypoint = waypoints[furthest_index];

                    if (unit->speed >= unit->GetBaseValues()->GetAttribute(ATTRIB_SPEED)) {
                        CountSurveyTry(waypoint);
                    }

                    blocked_claim = claim->second;
                    has_blocked_claim = true;

                    SDL_Log("Jev %s: Surveyor at %s finds no safe way toward %s on lap %d, %s side (try %d).",
                            GetTeamName(), JevAi_FormatPoint(position).c_str(), JevAi_FormatPoint(waypoint).c_str(),
                            claim->second.lap + 1, side_names[claim->second.side],
                            m_survey_attempts[waypoint.y * ResourceManager_MapSize.x + waypoint.x]);

                    have_first = false;
                    waits = true;

                } else {
                    furthest = hop;
                    hopping = true;
                }
            }

            if (have_first) {
                claim->second.next = furthest_index;

                // a waypoint reached this turn that stays open after 4 tries is given up
                if (!hopping && GetReachCost(furthest) <= unit->speed) {
                    CountSurveyTry(waypoints[furthest_index]);
                }

                SDL_Log("Jev %s: Surveyor at %s follows lap %d, %s side, toward %s.", GetTeamName(),
                        JevAi_FormatPoint(position).c_str(), claim->second.lap + 1, side_names[claim->second.side],
                        JevAi_FormatPoint(furthest).c_str());

                return go(furthest);
            }

            m_survey_claims.erase(claim);
        }

        if (attempt > 0) {
            break;
        }

        // claim a side: the innermost laps first (a lap further costs about two turns of walking), the side toward the
        // enemy last; the outer laps only once the first six have nothing open for this Surveyor; the side toward the
        // enemy counts as about twice as far out plus 4 laps (Fable's review, 2026-11-16: jd21-200 world 3 seed 103,
        // the first two Surveyors lost walked the north sides of laps 4 and 5 toward the enemy base 25 cells north)
        Point enemy;

        GetEnemyDirection(enemy);

        const Point normals[4] = {Point(0, -1), Point(1, 0), Point(0, 1), Point(-1, 0)};
        int32_t facing = 0;
        int64_t facing_dot = INT64_MIN;

        for (int32_t side = 0; side < 4; ++side) {
            const int64_t dot = static_cast<int64_t>(normals[side].x) * (enemy.x - center.x) +
                                static_cast<int64_t>(normals[side].y) * (enemy.y - center.y);

            if (dot > facing_dot) {
                facing_dot = dot;
                facing = side;
            }
        }

        int64_t best_score = INT64_MAX;
        SurveyClaim best_claim{};

        for (const bool outer : {false, true}) {
            for (int32_t lap = outer ? JevAi_SurveyCoreLaps : 0; lap < (outer ? JevAi_SurveyLaps : JevAi_SurveyCoreLaps);
                 ++lap) {
                for (int32_t side = 0; side < 4; ++side) {
                    if (has_blocked_claim && blocked_claim.lap == lap && blocked_claim.side == side) {
                        continue;
                    }

                    if (std::any_of(m_survey_claims.begin(), m_survey_claims.end(), [unit, lap, side](const auto& other) {
                            return other.first != unit->GetId() && other.second.lap == lap && other.second.side == side;
                        })) {
                        continue;
                    }

                    const std::vector<Point> waypoints = GetSurveyWaypoints(center, lap, side);
                    int32_t first_cost[2] = {-1, -1};

                    for (int32_t direction = 0; direction < 2; ++direction) {
                        for (size_t i = 0; i < waypoints.size(); ++i) {
                            const Point waypoint = waypoints[direction == 0 ? i : waypoints.size() - 1 - i];
                            Point target;

                            if (!IsSurveyWaypointPending(waypoint)) {
                                continue;
                            }

                            const int32_t found = FindSurveyTarget(unit, waypoint, target);

                            waits |= found < 0;

                            if (found == 1 && GetReachCost(target) > 0) {
                                first_cost[direction] = GetReachCost(target);

                                break;
                            }
                        }
                    }

                    if (first_cost[0] < 0 && first_cost[1] < 0) {
                        continue;
                    }

                    const bool reversed = first_cost[0] < 0 || (first_cost[1] >= 0 && first_cost[1] < first_cost[0]);
                    const int64_t score =
                        static_cast<int64_t>(reversed ? first_cost[1] : first_cost[0]) + lap * 6 +
                        (side == facing && lap >= 3 ? 30 + (lap - 3) * 15 : 0);

                    if (score < best_score) {
                        best_score = score;
                        best_claim = {lap, side, reversed};
                    }
                }
            }

            if (best_score != INT64_MAX) {
                break;
            }
        }

        if (best_score == INT64_MAX) {
            break;
        }

        m_survey_claims[unit->GetId()] = best_claim;

        SDL_Log("Jev %s: Surveyor at %s claims lap %d, %s side, around %s.", GetTeamName(),
                JevAi_FormatPoint(position).c_str(), best_claim.lap + 1, side_names[best_claim.side],
                JevAi_FormatPoint(center).c_str());
    }

    // open land in danger now: wait near the base; all laps done or out of reach: the engine's own survey takes over
    if (!waits) {
        m_survey_near_done = true;
    }

    return 0;
}

int32_t JevAi::ScriptScout(UnitInfo* unit) {
    // Scouts search for the enemy base, then watch the way in, as Jev chose them before; Jev is asked on contact
    const Point position(unit->grid_x, unit->grid_y);
    int32_t nearest_enemy = -1;

    if (GetDanger(unit, position, &nearest_enemy) > 0 ||
        (nearest_enemy >= 0 && nearest_enemy <= unit->GetBaseValues()->GetAttribute(ATTRIB_SCAN))) {
        return -1;
    }

    ComputeReach(unit);
    m_options.clear();
    AddScoutOptions(unit);

    if (m_options.empty()) {
        return 0;
    }

    const Option option = m_options.front();
    const bool picket = option.data.value("action", "") == "picket";

    m_options.clear();

    if (JevAi_GetDistance(position, option.destination) <= 1 || GetReachCost(option.destination) < 0 ||
        unit->speed == 0) {
        return 0;
    }

    if (picket) {
        const uint32_t id = unit->GetId();

        m_pickets.erase(std::remove_if(m_pickets.begin(), m_pickets.end(),
                                       [id](const auto& item) { return item.first == id; }),
                        m_pickets.end());
        m_pickets.push_back({id, option.destination});
    }

    SDL_Log("Jev %s: Scout at %s %s %s.", GetTeamName(), JevAi_FormatPoint(position).c_str(),
            picket ? "goes to its picket post at" : "searches for the enemy base toward",
            JevAi_FormatPoint(option.destination).c_str());

    m_unit = unit;
    m_scripted = true;
    m_last_action = Action::MOVE;
    m_move_start = position;
    unit->move_to_grid_x = option.destination.x;
    unit->move_to_grid_y = option.destination.y;

    UnitsManager_SetNewOrder(unit, ORDER_MOVE, ORDER_STATE_INIT);

    ++m_turn_moves;
    StartWait();
    m_state = State::WAIT_FOR_UNIT;

    return 1;
}

void JevAi::UpgradeStandingUnits() {
    // a bought upgrade reaches standing buildings only through a Storage Unit's upgrade order, paid in raw materials,
    // as AiPlayer_UpgradeStationaryUnit does for the classic AI (Fable's advice, 2026-11-16: Jev bought 77 upgrades in
    // je36 world 0 seed 202 and never applied one; jevai.cpp had no ORDER_UPGRADE). Range first, one a turn per
    // complex, while the complex stores half its room
    std::vector<Complex*> done;

    for (const bool range_pass : {true, false}) {
        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
             ++it) {
            UnitInfo& unit = *it;
            const ResourceID type = unit.GetUnitType();

            if (unit.team != m_team || unit.hits == 0 || !unit.GetComplex() ||
                (type != RADAR && type != GUNTURRT && type != ARTYTRRT && type != ANTIMSSL && type != ANTIAIR) ||
                std::find(done.begin(), done.end(), unit.GetComplex()) != done.end()) {
                continue;
            }

            UnitValues* base_values = unit.GetBaseValues();
            UnitValues* current_values = UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], type);

            if (base_values == current_values ||
                (range_pass && base_values->GetAttribute(ATTRIB_RANGE) >= current_values->GetAttribute(ATTRIB_RANGE))) {
                continue;
            }

            Cargo materials;
            Cargo capacity;

            unit.GetComplex()->GetCargoInfo(materials, capacity);

            if (materials.raw * 2 < capacity.raw) {
                continue;
            }

            for (auto dump = UnitsManager_StationaryUnits.Begin(), dump_end = UnitsManager_StationaryUnits.End();
                 dump != dump_end; ++dump) {
                if ((*dump).GetComplex() == unit.GetComplex() && (*dump).GetUnitType() == ADUMP &&
                    Task_IsReadyToTakeOrders(dump->Get())) {
                    (*dump).SetParent(&unit);
                    UnitsManager_SetNewOrder(dump->Get(), ORDER_UPGRADE, ORDER_STATE_INIT);
                    done.push_back(unit.GetComplex());

                    SDL_Log("Jev %s: upgrades the standing %s at %s to the bought values.", GetTeamName(),
                            JevAi_GetTypeName(type).c_str(), JevAi_FormatPoint(Point(unit.grid_x, unit.grid_y)).c_str());

                    break;
                }
            }
        }
    }
}

void JevAi::SpendGold() {
    // credits from the Gold Refinery buy upgrades without a question, as the classic AI spends them: the attack,
    // armor, hits or range of the unit types the team fights with, most units for the credits first
    TeamUnits* team_units = UnitsManager_TeamInfo[m_team].team_units;
    int32_t gold = team_units->GetGold();
    const int32_t tank_range =
        UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], TANK)->GetAttribute(ATTRIB_RANGE);

    while (gold > 0) {
        std::map<ResourceID, int32_t> counts;

        for (auto* list : {&UnitsManager_MobileLandSeaUnits, &UnitsManager_StationaryUnits}) {
            for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
                if ((*it).team == m_team && (*it).hits > 0 && (*it).GetBaseValues()->GetAttribute(ATTRIB_ATTACK) > 0 &&
                    (((*it).flags & MOBILE_LAND_UNIT) || JevAi_IsDefense((*it).GetUnitType()))) {
                    ++counts[(*it).GetUnitType()];
                }
            }
        }

        ResourceID best_type = INVALID_ID;
        int32_t best_attribute = 0;
        int32_t best_cost = 0;
        double best_value = 0.0;

        for (const auto& [unit_type, count] : counts) {
            SmartPointer<UnitValues> values(UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], unit_type));
            const bool ranged = values->GetAttribute(ATTRIB_RANGE) > tank_range || JevAi_IsDefense(unit_type);

            for (const int32_t attribute : {ATTRIB_ATTACK, ATTRIB_ARMOR, ATTRIB_HITS, ATTRIB_RANGE}) {
                if ((attribute == ATTRIB_RANGE && !ranged) ||
                    (attribute == ATTRIB_HITS && values->GetAttribute(attribute) >= UINT8_MAX)) {
                    continue;
                }

                const int32_t cost = TeamUnits_GetUpgradeCost(m_team, unit_type, attribute);

                if (cost <= 0 || cost > gold) {
                    continue;
                }

                const double value = static_cast<double>(count) / cost;

                if (value > best_value) {
                    best_value = value;
                    best_type = unit_type;
                    best_attribute = attribute;
                    best_cost = cost;
                }
            }
        }

        if (best_type == INVALID_ID) {
            break;
        }

        // as AiPlayer::UpgradeUnitType
        SmartPointer<UnitValues> unit_values(UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], best_type));
        int32_t level = TeamUnits_UpgradeOffsetFactor(m_team, best_type, best_attribute);

        if (best_attribute == ATTRIB_HITS || best_attribute == ATTRIB_SPEED) {
            level = std::min<int32_t>(level, UINT16_MAX - unit_values->GetAttribute(best_attribute));
        }

        unit_values = new (std::nothrow) UnitValues(*unit_values);
        unit_values->UpdateVersion();
        unit_values->MarkAsNotInUse();
        unit_values->AddAttribute(best_attribute, level);
        team_units->SetCurrentUnitValues(best_type, *unit_values);

        gold -= best_cost;
        team_units->SetGold(gold);
        UnitsManager_TeamInfo[m_team].stats_gold_spent_on_upgrades += best_cost;

        if (Remote_IsNetworkGame) {
            Remote_SendNetPacket_10(m_team, best_type);
            Remote_SendNetPacket_09(m_team);
        }

        const char* name = best_attribute == ATTRIB_ATTACK  ? "attack"
                           : best_attribute == ATTRIB_ARMOR ? "armor"
                           : best_attribute == ATTRIB_HITS  ? "hits"
                                                            : "range";

        SDL_Log("Jev %s: upgrade, no question: %s %s +%d for %d credits, %d left.", GetTeamName(),
                JevAi_GetTypeName(best_type).c_str(), name, level, best_cost, gold);
    }
}

bool JevAi::IsRaider(UnitInfo* unit) const {
    return std::find(m_raiders.begin(), m_raiders.end(), unit->GetId()) != m_raiders.end();
}

bool JevAi::FindRaidTarget(Point& target) const {
    // a known enemy Eco-sphere first, then a mine, then another unarmed building, out of reach of known enemy defenses
    // with a margin of two cells, nearest to the base among equals
    Point center;
    int32_t extent;

    if (!GetBaseCenter(center, extent)) {
        return false;
    }

    int64_t best = INT64_MIN;

    for (const Sighting& sighting : m_sightings) {
        if (!sighting.building || sighting.range > 0) {
            continue;
        }

        if (std::any_of(m_sightings.begin(), m_sightings.end(), [&sighting](const Sighting& other) {
                return other.building && other.range > 0 &&
                       JevAi_GetDistance(other.at, sighting.at) <= other.range + 2;
            })) {
            continue;
        }

        const int32_t priority = sighting.unit_type == GREENHSE ? 3 : sighting.unit_type == MININGST ? 2 : 1;
        const int64_t score = priority * 1000 - JevAi_GetDistance(center, sighting.at);

        if (score > best) {
            best = score;
            target = sighting.at;
        }
    }

    return best != INT64_MIN;
}

void JevAi::AssignRaiders() {
    // lost raiders leave; combat units beyond the Defend group's size join, the fastest first; the group sets out when
    // full and a target is known, and comes home when it lost half of its units
    m_raiders.erase(std::remove_if(m_raiders.begin(), m_raiders.end(),
                                   [](uint32_t id) {
                                       for (auto it = UnitsManager_MobileLandSeaUnits.Begin(),
                                                 it_end = UnitsManager_MobileLandSeaUnits.End();
                                            it != it_end; ++it) {
                                           if ((*it).GetId() == id && (*it).hits > 0) {
                                               return false;
                                           }
                                       }

                                       return true;
                                   }),
                    m_raiders.end());

    if (m_raid_launched && static_cast<int32_t>(m_raiders.size()) * 2 <= m_raiders_at_launch) {
        SDL_Log("Jev %s: the Raid group lost %d of %d units and comes home.", GetTeamName(),
                m_raiders_at_launch - static_cast<int32_t>(m_raiders.size()), m_raiders_at_launch);

        m_raiders.clear();
        m_raid_launched = false;
        m_command_trigger = "the Raid group lost half of its units";
    }

    if (m_raid_size == 0) {
        m_raiders.clear();
        m_raid_launched = false;

        return;
    }

    if (!m_raid_launched) {
        std::vector<UnitInfo*> extra;
        int32_t defenders = 0;

        for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
             it != it_end; ++it) {
            if (IsDefender(it->Get()) && (*it).GetUnitType() != SP_FLAK) {
                ++defenders;
                extra.push_back(it->Get());
            }
        }

        std::sort(extra.begin(), extra.end(), [](UnitInfo* a, UnitInfo* b) {
            return a->GetBaseValues()->GetAttribute(ATTRIB_SPEED) > b->GetBaseValues()->GetAttribute(ATTRIB_SPEED);
        });

        for (UnitInfo* unit : extra) {
            if (defenders <= m_defend_size || static_cast<int32_t>(m_raiders.size()) >= m_raid_size) {
                break;
            }

            m_raiders.push_back(unit->GetId());
            m_posts.erase(std::remove_if(m_posts.begin(), m_posts.end(),
                                         [unit](const auto& item) { return item.first == unit->GetId(); }),
                          m_posts.end());
            --defenders;

            SDL_Log("Jev %s: %s joins the Raid group.", GetTeamName(), JevAi_GetUnitName(unit).c_str());
        }
    }

    Point target;
    const bool has_target = FindRaidTarget(target);

    // the Raid group sets out with a spotter that sees as far as its longest range (the user, 2026-11-15: even
    // expeditionary task groups must bring one)
    int32_t raid_range = 0;

    for (const uint32_t id : m_raiders) {
        if (UnitInfo* raider = FindTeamUnit(id, true)) {
            raid_range = std::max(raid_range, raider->GetBaseValues()->GetAttribute(ATTRIB_RANGE));
        }
    }

    const int32_t raid_scan = GetGroupSpotterScan(true);

    if (!m_raid_launched && has_target && static_cast<int32_t>(m_raiders.size()) >= m_raid_size &&
        raid_scan < raid_range) {
        if (m_spotter_wait_logged != GameManager_TurnCounter && GameManager_TurnCounter % 5 == 0) {
            m_spotter_wait_logged = GameManager_TurnCounter;

            SDL_Log("Jev %s: the Raid group waits for a spotter: its units fire up to %d cells, its spotters see %d.",
                    GetTeamName(), raid_range, raid_scan);
        }

    } else if (!m_raid_launched && has_target && static_cast<int32_t>(m_raiders.size()) >= m_raid_size) {
        m_raid_launched = true;
        m_raiders_at_launch = static_cast<int32_t>(m_raiders.size());

        SDL_Log("Jev %s: the Raid group of %d sets out for the enemy at %s.", GetTeamName(), m_raiders_at_launch,
                JevAi_FormatPoint(target).c_str());

    } else if (m_raid_launched && !has_target) {
        SDL_Log("Jev %s: the Raid group has no target left and comes home.", GetTeamName());

        m_raid_launched = false;
    }

    if (!m_raid_launched || m_raiders.empty()) {
        return;
    }

    // the next waypoint: from the group's middle toward the target, as far as the slowest raider goes in a turn
    int32_t sum_x = 0;
    int32_t sum_y = 0;
    int32_t count = 0;
    int32_t step = INT32_MAX;

    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        if (IsRaider(it->Get())) {
            sum_x += (*it).grid_x;
            sum_y += (*it).grid_y;
            ++count;
            step = std::min(step, (*it).GetBaseValues()->GetAttribute(ATTRIB_SPEED));
        }
    }

    const Point middle(sum_x / std::max(1, count), sum_y / std::max(1, count));
    const int32_t distance = JevAi_GetDistance(middle, target);

    m_raid_target = target;
    m_raid_waypoint = distance <= step ? target
                                       : Point(middle.x + (target.x - middle.x) * step / std::max(1, distance),
                                               middle.y + (target.y - middle.y) * step / std::max(1, distance));
}

int32_t JevAi::ScriptRaider(UnitInfo* unit) {
    // -1: an enemy is in sight, Jev decides (attack, charge by the fight estimate); otherwise the controller moves the
    // raider to the group's waypoint, or to the Defend group's posts while the group gathers
    const Point position(unit->grid_x, unit->grid_y);
    int32_t nearest_enemy = -1;

    if (GetDanger(unit, position, &nearest_enemy) > 0 ||
        (nearest_enemy >= 0 && nearest_enemy <= unit->GetBaseValues()->GetAttribute(ATTRIB_SCAN))) {
        return -1;
    }

    if (m_raid_launched) {
        return ScriptToPost(unit, m_raid_waypoint, "the Raid group");
    }

    Point anchor;
    Point origin;
    bool enemy_known;

    if (!GetThreatAnchor(anchor, origin, enemy_known)) {
        return 0;
    }

    return ScriptToPost(unit, anchor, "the Raid group");
}

int32_t JevAi::ScriptSupport(UnitInfo* unit) {
    // a Repair Unit repairs and a Supply Truck reloads the Defend group's units out of danger, the neediest first;
    // empty, it refills at the base; otherwise it waits in the base. 0: nothing to do, 1: the controller acted
    const bool repairs = unit->GetUnitType() == REPAIR;
    const Point position(unit->grid_x, unit->grid_y);
    Point center;
    int32_t extent;

    if (!GetBaseCenter(center, extent)) {
        return 0;
    }

    if (unit->storage == 0) {
        m_options.clear();
        ComputeReach(unit);
        AddRefillOptions(unit);

        if (!m_options.empty()) {
            m_unit = unit;
            m_question = "support";
            m_scripted = true;

            const Option chosen = m_options.front();

            ApplyScripted(chosen, repairs ? "the Repair Unit is empty" : "the Supply Truck is empty");

            return 1;
        }

        return ScriptToPost(unit, center, "the Defend group's support");
    }

    UnitInfo* target = nullptr;
    double need = 1.0;

    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        UnitInfo& other = *it;
        UnitValues* values = other.GetBaseValues();

        if (other.team != m_team || &other == unit || other.hits == 0 || !(other.flags & MOBILE_LAND_UNIT) ||
            GetDanger(&other, Point(other.grid_x, other.grid_y), nullptr) > 0) {
            continue;
        }

        const double ratio = repairs ? static_cast<double>(other.hits) / std::max(1, values->GetAttribute(ATTRIB_HITS))
                             : values->GetAttribute(ATTRIB_AMMO) > 0
                                 ? static_cast<double>(other.ammo) / values->GetAttribute(ATTRIB_AMMO)
                                 : 1.0;

        if (ratio < need && ratio < (repairs ? 0.9 : 0.6)) {
            need = ratio;
            target = &other;
        }
    }

    if (!target) {
        return ScriptToPost(unit, center, "the Defend group's support");
    }

    const Point at(target->grid_x, target->grid_y);

    if (JevAi_GetDistance(position, at) <= 1) {
        SDL_Log("Jev %s: %s %s %s at %s.", GetTeamName(), JevAi_GetUnitName(unit).c_str(),
                repairs ? "repairs" : "reloads", JevAi_GetUnitName(target).c_str(), JevAi_FormatPoint(at).c_str());

        unit->SetParent(target);
        UnitsManager_SetNewOrder(unit, repairs ? ORDER_REPAIR : ORDER_RELOAD, ORDER_STATE_INIT);

        m_unit = unit;
        m_scripted = true;
        m_last_action = Action::STAY;
        StartWait();
        m_state = State::WAIT_FOR_UNIT;

        return 1;
    }

    // the free cell next to the unit that is cheapest to reach
    ComputeReach(unit);

    Point best;
    int32_t best_cost = INT32_MAX;

    for (int32_t dx = -1; dx <= 1; ++dx) {
        for (int32_t dy = -1; dy <= 1; ++dy) {
            const Point cell(at.x + dx, at.y + dy);
            const int32_t cost = JevAi_IsInsideMap(cell) ? GetReachCost(cell) : -1;

            if ((dx || dy) && cost >= 0 && cost < best_cost &&
                Access_IsAccessible(unit->GetUnitType(), m_team, cell.x, cell.y, AccessModifier_SameClassBlocks)) {
                best = cell;
                best_cost = cost;
            }
        }
    }

    if (best_cost == INT32_MAX || unit->speed == 0) {
        return 0;
    }

    SDL_Log("Jev %s: %s goes to %s %s at %s.", GetTeamName(), JevAi_GetUnitName(unit).c_str(),
            repairs ? "repair" : "reload", JevAi_GetUnitName(target).c_str(), JevAi_FormatPoint(at).c_str());

    m_unit = unit;
    m_scripted = true;
    m_last_action = Action::MOVE;
    m_move_start = position;
    unit->move_to_grid_x = best.x;
    unit->move_to_grid_y = best.y;

    UnitsManager_SetNewOrder(unit, ORDER_MOVE, ORDER_STATE_INIT);

    ++m_turn_moves;
    StartWait();
    m_state = State::WAIT_FOR_UNIT;

    return 1;
}

void JevAi::AddRepairOption(UnitInfo* unit) {
    // a badly damaged unit can pull back to the team's Repair Unit
    if (unit->hits * 2 >= unit->GetBaseValues()->GetAttribute(ATTRIB_HITS) || unit->speed == 0) {
        return;
    }

    const Point position(unit->grid_x, unit->grid_y);
    Point best;
    int32_t best_cost = INT32_MAX;
    std::string repairer;

    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        if ((*it).team != m_team || (*it).hits == 0 || (*it).GetUnitType() != REPAIR || (*it).storage == 0) {
            continue;
        }

        for (int32_t dx = -1; dx <= 1; ++dx) {
            for (int32_t dy = -1; dy <= 1; ++dy) {
                const Point cell((*it).grid_x + dx, (*it).grid_y + dy);
                const int32_t cost = JevAi_IsInsideMap(cell) ? GetReachCost(cell) : -1;

                if ((dx || dy) && cost > 0 && cost < best_cost &&
                    Access_IsAccessible(unit->GetUnitType(), m_team, cell.x, cell.y, AccessModifier_SameClassBlocks)) {
                    best = cell;
                    best_cost = cost;
                    repairer = JevAi_FormatPoint(Point((*it).grid_x, (*it).grid_y));
                }
            }
        }
    }

    if (best_cost == INT32_MAX) {
        // no Repair Unit yet: back into the base, behind its defenses, where the enemy has to come to it
        Point center;
        int32_t extent;
        Point post;

        if (!GetBaseCenter(center, extent) || JevAi_GetDistance(position, center) <= extent ||
            !FindPost(unit, center, post) || GetReachCost(post) < 0) {
            return;
        }

        const int32_t distance = JevAi_GetDistance(position, post);

        m_options.push_back({"r" + std::to_string(m_options.size()),
                             Action::MOVE,
                             post,
                             INVALID_ID,
                             nullptr,
                             "pull back into your base at " + JevAi_FormatPoint(post) + ", " + std::to_string(distance) +
                                 " cells away, behind its defenses: you have " + std::to_string(unit->hits) + " of " +
                                 std::to_string(unit->GetBaseValues()->GetAttribute(ATTRIB_HITS)) +
                                 " hits and no Repair Unit, danger there " + std::to_string(GetDanger(unit, post, nullptr)),
                             unit->hits * 4 < unit->GetBaseValues()->GetAttribute(ATTRIB_HITS) ? 30 : 5,
                             {{"action", "pull_back_base"},
                              {"to", JevAi_PointData(post)},
                              {"distance", distance},
                              {"hits", unit->hits},
                              {"max_hits", unit->GetBaseValues()->GetAttribute(ATTRIB_HITS)},
                              {"danger", GetDanger(unit, post, nullptr)}}});

        return;
    }

    const int32_t distance = JevAi_GetDistance(position, best);

    m_options.push_back({"r" + std::to_string(m_options.size()),
                         Action::MOVE,
                         best,
                         INVALID_ID,
                         nullptr,
                         "pull back to your Repair Unit at " + repairer + ", " + std::to_string(distance) +
                             " cells away, to be repaired: you have " + std::to_string(unit->hits) + " of " +
                             std::to_string(unit->GetBaseValues()->GetAttribute(ATTRIB_HITS)) + " hits, danger there " +
                             std::to_string(GetDanger(unit, best, nullptr)),
                         unit->hits * 4 < unit->GetBaseValues()->GetAttribute(ATTRIB_HITS) ? 40 : 5,
                         {{"action", "pull_back"},
                          {"to", JevAi_PointData(best)},
                          {"repairer", repairer},
                          {"distance", distance},
                          {"hits", unit->hits},
                          {"max_hits", unit->GetBaseValues()->GetAttribute(ATTRIB_HITS)},
                          {"danger", GetDanger(unit, best, nullptr)}}});
}

bool JevAi::IsInterceptor(UnitInfo* unit) const {
    return std::find(m_interceptors.begin(), m_interceptors.end(), unit->GetId()) != m_interceptors.end();
}

bool JevAi::HasScoutRole(UnitInfo* unit) const {
    return IsInterceptor(unit) || (unit->GetId() != 0 && (unit->GetId() == m_defend_spotter || unit->GetId() == m_raid_spotter));
}

void JevAi::AssignInterceptors() {
    // the Scouts' roles: lost Scouts leave; Scouts beyond the Scout group take, the nearest to the base first, the
    // Defend group's screen, then the interceptors once enemy units are seen, then the Raid group's spotter
    std::vector<UnitInfo*> scouts;

    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        if ((*it).team == m_team && (*it).hits > 0 && (*it).GetUnitType() == SCOUT) {
            scouts.push_back(it->Get());
        }
    }

    const auto alive = [&scouts](uint32_t id) {
        return std::any_of(scouts.begin(), scouts.end(), [id](UnitInfo* scout) { return scout->GetId() == id; });
    };
    const auto leave = [this](uint32_t& id) {
        const uint32_t left = id;

        m_posts.erase(std::remove_if(m_posts.begin(), m_posts.end(),
                                     [left](const auto& item) { return item.first == left; }),
                      m_posts.end());
        id = 0;
    };

    m_interceptors.erase(std::remove_if(m_interceptors.begin(), m_interceptors.end(),
                                        [&alive](uint32_t id) { return !alive(id); }),
                         m_interceptors.end());

    if (m_defend_spotter != 0 && !alive(m_defend_spotter)) {
        leave(m_defend_spotter);
    }

    if (m_raid_spotter != 0 && (!alive(m_raid_spotter) || m_raid_size == 0)) {
        leave(m_raid_spotter);
    }

    Point center;
    int32_t extent;

    if (!GetBaseCenter(center, extent)) {
        return;
    }

    std::sort(scouts.begin(), scouts.end(), [center](UnitInfo* a, UnitInfo* b) {
        return JevAi_GetDistance(center, Point(a->grid_x, a->grid_y)) <
               JevAi_GetDistance(center, Point(b->grid_x, b->grid_y));
    });

    int32_t free = 0;

    for (UnitInfo* scout : scouts) {
        free += !HasScoutRole(scout);
    }

    const auto take = [&]() -> UnitInfo* {
        if (free <= m_scout_size) {
            return nullptr;
        }

        for (UnitInfo* scout : scouts) {
            if (!HasScoutRole(scout)) {
                const uint32_t id = scout->GetId();

                m_pickets.erase(std::remove_if(m_pickets.begin(), m_pickets.end(),
                                               [id](const auto& item) { return item.first == id; }),
                                m_pickets.end());
                --free;

                return scout;
            }
        }

        return nullptr;
    };

    if (m_defend_spotter == 0) {
        if (UnitInfo* scout = take()) {
            m_defend_spotter = scout->GetId();

            SDL_Log("Jev %s: %s joins the Defend group as its screen.", GetTeamName(),
                    JevAi_GetUnitName(scout).c_str());
        }
    }

    while (m_enemy_seen && static_cast<int32_t>(m_interceptors.size()) < JevAi_Interceptors) {
        UnitInfo* scout = take();

        if (!scout) {
            break;
        }

        m_interceptors.push_back(scout->GetId());

        SDL_Log("Jev %s: %s joins the Defend group as an interceptor.", GetTeamName(), JevAi_GetUnitName(scout).c_str());
    }

    if (m_raid_spotter == 0 && m_raid_size > 0) {
        if (UnitInfo* scout = take()) {
            m_raid_spotter = scout->GetId();

            SDL_Log("Jev %s: %s joins the Raid group as its spotter.", GetTeamName(), JevAi_GetUnitName(scout).c_str());
        }
    }
}

int32_t JevAi::ScriptSpotter(UnitInfo* unit) {
    // -1: an enemy is in sight, Jev decides; 0: at its post; 1: the controller moved it. The Defend group's screen
    // stands a few cells ahead of the group's posts toward the enemy; the Raid group's spotter goes a few cells ahead
    // of the group's waypoint toward the target, and waits with the group while it gathers
    const Point position(unit->grid_x, unit->grid_y);
    int32_t nearest_enemy = -1;

    if (GetDanger(unit, position, &nearest_enemy) > 0 ||
        (nearest_enemy >= 0 && nearest_enemy <= unit->GetBaseValues()->GetAttribute(ATTRIB_SCAN))) {
        return -1;
    }

    Point anchor;

    if (!GetPostAnchor(unit, anchor)) {
        return 0;
    }

    return ScriptToPost(unit, anchor,
                        unit->GetId() == m_raid_spotter ? "the Raid group's spotter" : "the Defend group's screen");
}

static Point JevAi_Ahead(Point from, Point toward, int32_t cells) {
    const int32_t length = std::max(1, JevAi_GetDistance(from, toward));
    const int32_t step = std::min(length, cells);

    return Point(from.x + (toward.x - from.x) * step / length, from.y + (toward.y - from.y) * step / length);
}

bool JevAi::GetPostAnchor(UnitInfo* unit, Point& anchor) const {
    // where a task group member's post is: the Defend group and a gathering Raid group at the threat anchor, the
    // screen 5 cells ahead of it toward the enemy, the Raid group's spotter 3 cells ahead of the group's waypoint
    Point origin;
    bool enemy_known;

    if (m_raid_launched && (IsRaider(unit) || unit->GetId() == m_raid_spotter)) {
        anchor = unit->GetId() == m_raid_spotter ? JevAi_Ahead(m_raid_waypoint, m_raid_target, 3) : m_raid_waypoint;

        return true;
    }

    if (!GetThreatAnchor(anchor, origin, enemy_known)) {
        return false;
    }

    if (unit->GetId() != 0 && unit->GetId() == m_defend_spotter) {
        anchor = JevAi_Ahead(anchor, origin, 5);
    }

    return true;
}

bool JevAi::IsPostStale(UnitInfo* unit) const {
    // a post more than 5 cells from where the unit's group now holds: the enemy's side became known or changed
    auto item = std::find_if(m_posts.begin(), m_posts.end(),
                             [unit](const auto& entry) { return entry.first == unit->GetId(); });
    Point anchor;

    return item != m_posts.end() && (IsDefender(unit) || IsRaider(unit) || HasScoutRole(unit)) &&
           !IsInterceptor(unit) && GetPostAnchor(unit, anchor) &&
           (JevAi_GetDistance(item->second, anchor) > 5 || (IsDefender(unit) && InAttackerReach(unit, item->second)));
}

bool JevAi::FindRaider(UnitInfo* unit, Point& at) const {
    // the nearest enemy unit seen this turn or the last one near the base or near a builder
    Point center;
    int32_t extent;

    if (!GetBaseCenter(center, extent)) {
        return false;
    }

    const Point position(unit->grid_x, unit->grid_y);
    int32_t best = -1;

    for (const Sighting& sighting : m_sightings) {
        if (sighting.building || GameManager_TurnCounter - sighting.turn > 1 ||
            (unit->GetUnitType() == SCOUT && IsScoutDeathZone(sighting.at))) {
            continue;
        }

        const int32_t to_builder = GetDistanceToOwnBuilder(sighting.at);

        if (JevAi_GetDistance(center, sighting.at) > extent + 12 && (to_builder < 0 || to_builder > 6)) {
            continue;
        }

        const int32_t distance = JevAi_GetDistance(position, sighting.at);

        if (best < 0 || distance < best) {
            best = distance;
            at = sighting.at;
        }
    }

    // where unseen enemies fired from at the base, the builders or the Defend group
    for (const Attack& attack : m_attacks) {
        if (attack.building || GameManager_TurnCounter - attack.turn > 1 ||
            (unit->GetUnitType() == SCOUT && IsScoutDeathZone(attack.attacker))) {
            continue;
        }

        const int32_t to_builder = GetDistanceToOwnBuilder(attack.target);

        if (JevAi_GetDistance(center, attack.target) > extent + 12 && (to_builder < 0 || to_builder > 6)) {
            continue;
        }

        const int32_t distance = JevAi_GetDistance(position, attack.attacker);

        if (best < 0 || distance < best) {
            best = distance;
            at = attack.attacker;
        }
    }

    return best >= 0;
}

int32_t JevAi::ScriptInterceptor(UnitInfo* unit) {
    // -1: an enemy is in sight, Jev decides (attack, charge, hold); 0: at its post; 1: the controller moved it
    const Point position(unit->grid_x, unit->grid_y);
    int32_t nearest_enemy = -1;

    if (GetDanger(unit, position, &nearest_enemy) > 0 ||
        (nearest_enemy >= 0 && nearest_enemy <= unit->GetBaseValues()->GetAttribute(ATTRIB_SCAN))) {
        return -1;
    }

    Point raider;

    if (FindRaider(unit, raider) && ChaseRaider(unit, raider, "the Defend group") > 0) {
        return 1;
    }

    Point center;
    int32_t extent;

    if (!GetBaseCenter(center, extent)) {
        return 0;
    }

    // between raids the interceptors wait in the base, where they reach every side
    return ScriptToPost(unit, center, "the Defend group's interceptors");
}

int32_t JevAi::CountAntiAirTurrets() const {
    // standing, being built and walked to
    int32_t count = 0;

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        count += (*it).team == m_team && (*it).hits > 0 && (*it).GetUnitType() == ANTIAIR;
    }

    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        // a builder leaving a finished building still has the build order, with an empty build list (m-aa2 crash)
        count += (*it).team == m_team && (*it).hits > 0 && JevAi_IsBuilder((*it).GetUnitType()) &&
                 (*it).GetOrder() == ORDER_BUILD && (*it).GetBuildList().GetCount() > 0 &&
                 (*it).GetConstructedUnitType() == ANTIAIR;
    }

    for (const Site& site : m_sites) {
        count += site.unit_type == ANTIAIR;
    }

    return count;
}

void JevAi::ApplyScripted(const Option& option, const char* reason) {
    // the controller's own choice among the options, applied as an answer would be; no question is sent
    SDL_Log("Jev %s: %s, no question: %s.", GetTeamName(), reason, option.facts.c_str());

    Apply(json{{"id", m_request_id}, {"choice", option.key}, {"model", "script"}, {"confidence", 1.0}}.dump());
}

void JevAi::UnitAttacked(UnitInfo* target, UnitInfo* attacker) {
    // only recorded: hits come on the enemy's turn. Where the attacker fired from answers raids and shelling the team
    // does not see (j10-bundle10 world 9: a Missile Crawler 9 cells out destroyed a Tank, an Assault Gun and an
    // Eco-sphere unseen; enemy Scouts shot at Constructors and an Eco-sphere for 10 turns, nobody answered). Aircraft
    // are air defense's business: ground units do not chase them.
    if (!target || !attacker || attacker->team == m_team || attacker->team == PLAYER_TEAM_ALIEN) {
        return;
    }

    if (target->team == m_team && target->GetUnitType() == SURVEYOR) {
        m_surveyor_hits[target->GetId()] = GameManager_TurnCounter;
    }

    if (attacker->flags & MOBILE_AIR_UNIT) {
        if (attacker->GetUnitType() == BOMBER) {
            m_enemy_plane_hits = std::max(m_enemy_plane_hits, attacker->GetBaseValues()->GetAttribute(ATTRIB_HITS));
            m_enemy_plane_armor = std::max(m_enemy_plane_armor, attacker->GetBaseValues()->GetAttribute(ATTRIB_ARMOR));
        }

        if (target->team == m_team) {
            m_air_attacks.push_back(
                {Point(target->grid_x, target->grid_y), GameManager_TurnCounter, attacker->GetUnitType()});
            m_air_strikes.push_back({Point(target->grid_x, target->grid_y), GameManager_TurnCounter});

            if (m_air_strikes.size() > 120) {
                m_air_strikes.erase(m_air_strikes.begin());
            }

            if (m_air_attacks.size() > 64) {
                m_air_attacks.erase(m_air_attacks.begin());
            }
        }

        return;
    }

    // where an enemy ground unit or building fired from at the team (bundle 55)
    if (target->team == m_team) {
        m_ground_strikes.push_back({Point(attacker->grid_x, attacker->grid_y), GameManager_TurnCounter});

        if (m_ground_strikes.size() > 200) {
            m_ground_strikes.erase(m_ground_strikes.begin());
        }
    }

    // an enemy building that fired is remembered for good, like one seen: raids and posts keep out of its reach
    // (j12-bundle12 world 9: a Missile Launcher killed a Scout on turn 60 unseen; on turn 86 the Raid group set out for
    // a target in its range and lost 3 of 4 Assault Guns)
    if ((attacker->flags & STATIONARY) && Access_IsValidAttackTargetType(attacker->GetUnitType(), TANK)) {
        const Point at(attacker->grid_x, attacker->grid_y);
        const int32_t range = attacker->GetBaseValues()->GetAttribute(ATTRIB_RANGE);
        auto known = std::find_if(m_sightings.begin(), m_sightings.end(),
                                  [at](const Sighting& item) { return item.at == at; });

        if (known != m_sightings.end()) {
            known->building = true;
            known->range = std::max(known->range, range);

        } else {
            m_sightings.push_back({at, GameManager_TurnCounter, true, range, attacker->GetUnitType()});
        }
    }

    m_attacks.push_back({Point(attacker->grid_x, attacker->grid_y), Point(target->grid_x, target->grid_y),
                         GameManager_TurnCounter, attacker->GetBaseValues()->GetAttribute(ATTRIB_RANGE),
                         attacker->GetUnitType(), (attacker->flags & STATIONARY) != 0});

    // where ground attacks on the team come from, for 40 turns: the threat axes long range defenses face
    if (!(attacker->flags & MOBILE_AIR_UNIT)) {
        m_threat_hits.push_back({Point(attacker->grid_x, attacker->grid_y), GameManager_TurnCounter});

        if (m_threat_hits.size() > 400) {
            m_threat_hits.erase(m_threat_hits.begin());
        }
    }

    if (m_attacks.size() > 64) {
        m_attacks.erase(m_attacks.begin());
    }
}

bool JevAi::IsAirThreatened(UnitInfo* unit, Point cell) const {
    constexpr int32_t strike_radius = 8;

    for (const AirAttack& attack : m_air_attacks) {
        if (GameManager_TurnCounter - attack.turn <= 2 && JevAi_GetDistance(attack.target, cell) <= strike_radius &&
            Access_IsValidAttackTargetType(attack.unit_type, unit->GetUnitType()) &&
            !Access_IsValidAttackTargetType(unit->GetUnitType(), attack.unit_type)) {
            return true;
        }
    }

    for (auto it = UnitsManager_MobileAirUnits.Begin(), it_end = UnitsManager_MobileAirUnits.End(); it != it_end; ++it) {
        if ((*it).team != m_team && (*it).team != PLAYER_TEAM_ALIEN && (*it).hits > 0 &&
            (*it).IsVisibleToTeam(m_team) && (*it).GetBaseValues()->GetAttribute(ATTRIB_ATTACK) > 0 &&
            Access_IsValidAttackTargetType((*it).GetUnitType(), unit->GetUnitType()) &&
            !Access_IsValidAttackTargetType(unit->GetUnitType(), (*it).GetUnitType()) &&
            JevAi_GetDistance(Point((*it).grid_x, (*it).grid_y), cell) <=
                (*it).GetBaseValues()->GetAttribute(ATTRIB_RANGE) + (*it).GetBaseValues()->GetAttribute(ATTRIB_SPEED)) {
            return true;
        }
    }

    return false;
}

bool JevAi::IsUnderAirCover(Point cell) const {
    // aircraft attack from up to their range: the air defense reaches them when the unit stands within its range less
    // the aircraft's, at least 2 cells
    constexpr int32_t aircraft_range = 4;

    for (auto* list : {&UnitsManager_MobileLandSeaUnits, &UnitsManager_StationaryUnits}) {
        for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
            if ((*it).team != m_team || (*it).hits == 0 ||
                ((*it).GetUnitType() != SP_FLAK && (*it).GetUnitType() != ANTIAIR) || (*it).GetOrder() == ORDER_IDLE) {
                continue;
            }

            const int32_t reach =
                std::max(2, (*it).GetBaseValues()->GetAttribute(ATTRIB_RANGE) - aircraft_range);

            if (JevAi_GetDistance(Point((*it).grid_x, (*it).grid_y), cell) <= reach) {
                return true;
            }

            // a Mobile Anti Aircraft on its way covers its post as well, so that the cover does not move with it
            // (mock m-b13b-w9: a Missile Crawler took cover on turn 97, the Mobile Anti Aircraft drove on to its post,
            // the Crawler went back to its own and was killed there)
            const uint32_t id = (*it).GetId();
            const auto post = std::find_if(m_posts.begin(), m_posts.end(),
                                           [id](const auto& item) { return item.first == id; });

            if (post != m_posts.end() && JevAi_GetDistance(post->second, cell) <= reach) {
                return true;
            }
        }
    }

    return false;
}

int32_t JevAi::TakeAirCover(UnitInfo* unit) {
    // Assault Guns at their posts were killed one a turn by Ground Attack Planes they cannot shoot at (j12-bundle12
    // world 9): a unit under air attack goes next to the team's air defense, which shoots the aircraft that come for
    // it (the user, 2026-11-13: static air defense for the base, mobile for the task groups)
    const Point position(unit->grid_x, unit->grid_y);

    if (unit->speed == 0 || !IsAirThreatened(unit, position)) {
        return -1;
    }

    if (IsUnderAirCover(position)) {
        // an enemy on the ground is Jev's to answer
        int32_t nearest_enemy = -1;

        return GetDanger(unit, position, &nearest_enemy) > 0 ? -1 : 0;
    }

    ComputeReach(unit);

    const int32_t radius = unit->speed;
    int64_t best = INT64_MAX;
    Point cover;

    for (int32_t dx = -radius; dx <= radius; ++dx) {
        for (int32_t dy = -radius; dy <= radius; ++dy) {
            const Point cell(position.x + dx, position.y + dy);

            if (!JevAi_IsInsideMap(cell) || GetReachCost(cell) < 0 || IsFactoryExit(cell) ||
                !Access_IsAccessible(unit->GetUnitType(), m_team, cell.x, cell.y, AccessModifier_SameClassBlocks) ||
                !IsUnderAirCover(cell) || InAttackerReach(unit, cell) || GetDanger(unit, cell, nullptr) > 0) {
                continue;
            }

            const int64_t score = GetReachCost(cell);

            if (score < best) {
                best = score;
                cover = cell;
            }
        }
    }

    if (best == INT64_MAX) {
        return -1;
    }

    SDL_Log("Jev %s: %s takes cover from enemy aircraft under the air defense at %s.", GetTeamName(),
            JevAi_GetUnitName(unit).c_str(), JevAi_FormatPoint(cover).c_str());

    m_unit = unit;
    m_scripted = true;
    m_last_action = Action::MOVE;
    m_move_start = position;
    unit->move_to_grid_x = cover.x;
    unit->move_to_grid_y = cover.y;

    UnitsManager_SetNewOrder(unit, ORDER_MOVE, ORDER_STATE_INIT);

    ++m_turn_moves;
    StartWait();
    m_state = State::WAIT_FOR_UNIT;

    return 1;
}

bool JevAi::InAttackerReach(UnitInfo* unit, Point cell) const {
    const int32_t own_range = unit->GetBaseValues()->GetAttribute(ATTRIB_RANGE);

    return std::any_of(m_attacks.begin(), m_attacks.end(), [&](const Attack& attack) {
        return GameManager_TurnCounter - attack.turn <= 2 && attack.range > own_range &&
               JevAi_GetDistance(attack.attacker, cell) <= attack.range + 1;
    });
}

bool JevAi::IsRaidResponder(UnitInfo* unit, Point raider) const {
    // the Defend group's units nearest the raid answer it: one more than the armed enemies known there, up to 3, and
    // none when the group has fewer such units than there are enemies (a charge is for a fight the group can win: the
    // user, 2026-11-13). Long range units and air defense hold their posts.
    if (JevAi_IsLongRange(m_team, unit->GetUnitType()) || unit->GetUnitType() == SP_FLAK) {
        return false;
    }

    const int32_t turn = GameManager_TurnCounter;
    std::vector<Point> enemies;

    for (const Sighting& sighting : m_sightings) {
        if (!sighting.building && sighting.range > 0 && turn - sighting.turn <= 1 &&
            JevAi_GetDistance(sighting.at, raider) <= 6 &&
            std::find(enemies.begin(), enemies.end(), sighting.at) == enemies.end()) {
            enemies.push_back(sighting.at);
        }
    }

    for (const Attack& attack : m_attacks) {
        if (!attack.building && turn - attack.turn <= 1 && JevAi_GetDistance(attack.attacker, raider) <= 6 &&
            std::find(enemies.begin(), enemies.end(), attack.attacker) == enemies.end()) {
            enemies.push_back(attack.attacker);
        }
    }

    const int32_t known = std::max<int32_t>(1, enemies.size());
    const int32_t responders = std::min(3, known + 1);
    std::vector<std::pair<int32_t, uint32_t>> candidates;

    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        if (IsDefender(it->Get()) && !JevAi_IsLongRange(m_team, (*it).GetUnitType()) &&
            (*it).GetUnitType() != SP_FLAK) {
            candidates.push_back({JevAi_GetDistance(Point((*it).grid_x, (*it).grid_y), raider), (*it).GetId()});
        }
    }

    if (static_cast<int32_t>(candidates.size()) < known) {
        return false;
    }

    std::sort(candidates.begin(), candidates.end());

    for (int32_t i = 0; i < responders && i < static_cast<int32_t>(candidates.size()); ++i) {
        if (candidates[i].second == unit->GetId()) {
            return true;
        }
    }

    return false;
}

int32_t JevAi::ChaseRaider(UnitInfo* unit, Point raider, const char* role) {
    const Point position(unit->grid_x, unit->grid_y);
    Point cell;

    if (unit->speed == 0) {
        return 0;
    }

    ComputeReach(unit);

    if (!FindPost(unit, raider, cell, true) || JevAi_GetDistance(position, cell) <= 1) {
        return 0;
    }

    SDL_Log("Jev %s: %s of %s chases the enemy at %s.", GetTeamName(), JevAi_GetUnitName(unit).c_str(), role,
            JevAi_FormatPoint(raider).c_str());

    m_unit = unit;
    m_scripted = true;
    m_last_action = Action::MOVE;
    m_move_start = position;
    unit->move_to_grid_x = cell.x;
    unit->move_to_grid_y = cell.y;

    UnitsManager_SetNewOrder(unit, ORDER_MOVE, ORDER_STATE_INIT);

    ++m_turn_moves;
    StartWait();
    m_state = State::WAIT_FOR_UNIT;

    return 1;
}

void JevAi::UnitSpotted(UnitInfo* unit) {
    // aircraft strike during the enemy's turn and are often gone by Jev's own: any sighting counts
    if (unit->team != m_team && unit->team != PLAYER_TEAM_ALIEN && (unit->flags & MOBILE_AIR_UNIT) &&
        !m_enemy_air_seen) {
        m_enemy_air_seen = true;

        SDL_Log("Jev %s: enemy aircraft seen, %s at %s: air defense comes first now.", GetTeamName(),
                JevAi_GetUnitName(unit).c_str(), JevAi_FormatPoint(Point(unit->grid_x, unit->grid_y)).c_str());
    }
}

JevAi::Fight JevAi::EstimateFight(UnitInfo* unit, UnitInfo* target, Point end, int32_t turns_to_range,
                                  double unseen) const {
    // a short simulation of the local fight after a charge to `end`: the unit, the team's armed units and defenses
    // that can fire at the target this turn or next, against the target and the known enemies that can fire at
    // `end` (its cover). Every unit fires its rounds each turn, one shot at a time, attack minus armor per shot (at
    // least 1), at the side's focus (the target, or the charging unit) while it stands, else at the weakest enemy it
    // can hit. While the unit closes in, the cover fires first. Ground not in sight makes the enemy's fire count more.
    struct Fighter {
        UnitInfo* unit;
        Point at;
        int32_t hits;
        int32_t attack;
        int32_t armor;
        int32_t rounds;
        int32_t value;
    };

    auto make = [](UnitInfo* item, Point at) {
        UnitValues* values = item->GetBaseValues();

        return Fighter{item,
                       at,
                       static_cast<int32_t>(item->hits),
                       values->GetAttribute(ATTRIB_ATTACK),
                       values->GetAttribute(ATTRIB_ARMOR),
                       std::max(1, values->GetAttribute(ATTRIB_ROUNDS)),
                       static_cast<int32_t>(item->GetNormalRateBuildCost())};
    };

    std::vector<Fighter> ours{make(unit, end)};
    std::vector<Fighter> theirs{make(target, Point(target->grid_x, target->grid_y))};
    const Point target_at(target->grid_x, target->grid_y);

    for (auto* list : {&UnitsManager_MobileLandSeaUnits, &UnitsManager_StationaryUnits}) {
        for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
            UnitInfo& other = *it;
            UnitValues* values = other.GetBaseValues();
            const Point at(other.grid_x, other.grid_y);
            const int32_t speed = (other.flags & STATIONARY) ? 0 : values->GetAttribute(ATTRIB_SPEED);

            if (&other == unit || &other == target || other.hits == 0 || values->GetAttribute(ATTRIB_ATTACK) == 0 ||
                other.ammo == 0) {
                continue;
            }

            if (other.team == m_team) {
                if (Access_IsValidAttackTargetType(other.GetUnitType(), target->GetUnitType()) &&
                    JevAi_GetDistance(at, target_at) <= values->GetAttribute(ATTRIB_RANGE) + speed) {
                    ours.push_back(make(&other, at));
                }

            } else if (other.team != PLAYER_TEAM_ALIEN && other.IsVisibleToTeam(m_team) &&
                       Access_IsValidAttackTargetType(other.GetUnitType(), unit->GetUnitType()) &&
                       JevAi_GetDistance(at, end) <= values->GetAttribute(ATTRIB_RANGE) + speed) {
                theirs.push_back(make(&other, at));
            }
        }
    }

    // one side's volley: each fighter fires its rounds at the focus, else at the weakest it can hit
    auto volley = [](std::vector<Fighter>& shooters, std::vector<Fighter>& targets, double scale) {
        for (const Fighter& shooter : shooters) {
            if (shooter.hits <= 0) {
                continue;
            }

            for (int32_t shot = 0; shot < shooter.rounds; ++shot) {
                Fighter* aim = nullptr;

                for (Fighter& candidate : targets) {
                    if (candidate.hits <= 0 ||
                        !Access_IsValidAttackTargetType(shooter.unit->GetUnitType(), candidate.unit->GetUnitType())) {
                        continue;
                    }

                    if (&candidate == &targets.front()) {
                        aim = &candidate;
                        break;
                    }

                    if (!aim || candidate.hits < aim->hits) {
                        aim = &candidate;
                    }
                }

                if (!aim) {
                    break;
                }

                aim->hits -= static_cast<int32_t>(std::max(1, shooter.attack - aim->armor) * scale + 0.5);
            }
        }
    };

    auto standing = [](const std::vector<Fighter>& side) {
        return std::any_of(side.begin(), side.end(), [](const Fighter& item) { return item.hits > 0; });
    };

    const double enemy_scale = 1.0 + unseen;
    int32_t turn = 0;

    for (int32_t step = 0; step < turns_to_range && standing(ours); ++step) {
        // the cover fires at the unit closing in
        volley(theirs, ours, enemy_scale);
    }

    for (turn = 0; turn < 3 && standing(ours) && theirs.front().hits > 0; ++turn) {
        volley(ours, theirs, 1.0);

        if (standing(theirs)) {
            volley(theirs, ours, enemy_scale);
        }
    }

    // the cover does not stop when the target falls: the chargers stand in its reach for its next volley (jb18-long200
    // world 3: "a fight it wins" against a Tank with 6 enemies covering it, 1 of 2 chargers left; against a Missile
    // Launcher, 1 of 4)
    if (theirs.front().hits <= 0 && standing(ours) && standing(theirs)) {
        volley(theirs, ours, enemy_scale);
    }

    Fight fight{};

    fight.turns = turn + turns_to_range;
    fight.allies = static_cast<int32_t>(ours.size()) - 1;
    fight.enemies = static_cast<int32_t>(theirs.size()) - 1;
    fight.target_destroyed = theirs.front().hits <= 0;
    fight.unit_destroyed = ours.front().hits <= 0;

    for (const Fighter& item : theirs) {
        fight.gain += item.hits <= 0 ? item.value : 0;
    }

    for (const Fighter& item : ours) {
        fight.loss += item.hits <= 0 ? item.value : 0;
    }

    return fight;
}

UnitInfo* JevAi::FindTeamUnit(uint32_t id, bool own) const {
    // a living unit or building by id, the team's own or an enemy's
    for (auto* list : {&UnitsManager_MobileLandSeaUnits, &UnitsManager_StationaryUnits}) {
        for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
            if ((*it).GetId() == id && (*it).hits > 0 && (((*it).team == m_team) == own)) {
                return it->Get();
            }
        }
    }

    return nullptr;
}

bool JevAi::EstimateCharge(UnitInfo* lead, UnitInfo* target, Fight& fight, int32_t& turns) {
    // the fight after the lead unit closes in this turn: the cell nearest the target it reaches, the turns it still
    // needs to fire, how much of the ground there the team sees; false when it cannot get closer
    UnitValues* values = lead->GetBaseValues();
    const Point position(lead->grid_x, lead->grid_y);
    const Point at(target->grid_x, target->grid_y);
    const int32_t range = values->GetAttribute(ATTRIB_RANGE);
    const int32_t speed = std::max(1, values->GetAttribute(ATTRIB_SPEED));
    Point best = position;
    int32_t best_distance = Access_GetSquaredDistance(position, at);

    ComputeReach(lead);

    for (int32_t x = position.x - speed; x <= position.x + speed; ++x) {
        for (int32_t y = position.y - speed; y <= position.y + speed; ++y) {
            const Point cell(x, y);
            const int32_t cost = GetReachCost(cell);

            if (cost <= 0 || cost > speed || IsFactoryExit(cell) ||
                !Access_IsAccessible(lead->GetUnitType(), m_team, x, y, AccessModifier_SameClassBlocks)) {
                continue;
            }

            const int32_t distance = Access_GetSquaredDistance(cell, at);

            if (distance < best_distance) {
                best = cell;
                best_distance = distance;
            }
        }
    }

    const int32_t left = std::max(0, JevAi_GetDistance(best, at) - range);

    turns = left == 0 ? 0 : (left + speed - 1) / speed;

    const int32_t radius = std::max(4, target->GetBaseValues()->GetAttribute(ATTRIB_RANGE));
    const HeatMap* vision = UnitsManager_TeamInfo[m_team].heat_map.get();
    int32_t cells = 0;
    int32_t seen = 0;

    for (int32_t x = best.x - radius; x <= best.x + radius && vision; ++x) {
        for (int32_t y = best.y - radius; y <= best.y + radius; ++y) {
            if (JevAi_IsInsideMap(Point(x, y)) && JevAi_GetDistance(best, Point(x, y)) <= radius) {
                ++cells;
                seen += vision->GetComplete(x, y) > 0;
            }
        }
    }

    const double unseen = cells > 0 ? 1.0 - static_cast<double>(seen) / cells : 1.0;

    fight = EstimateFight(lead, target, best, turns, unseen);

    return true;
}

bool JevAi::InKnownBuildingReach(Point cell, Point except) const {
    // within the reach of an enemy building known to fire, other than the one at `except`
    return std::any_of(m_sightings.begin(), m_sightings.end(), [cell, except](const Sighting& sighting) {
        return sighting.building && sighting.range > 0 && !(sighting.at == except) &&
               JevAi_GetDistance(sighting.at, cell) <= sighting.range + 1;
    });
}

bool JevAi::IsChargeMember(UnitInfo* unit) const {
    return m_charge.active && unit &&
           std::find(m_charge.members.begin(), m_charge.members.end(), unit->GetId()) != m_charge.members.end();
}

void JevAi::UpdateGroupCharge() {
    // once a turn: keep, end or start the Defend group's charge. One decision for the group, not one per unit: units
    // asked alone dithered between charging and moving away (j16-b15-long200 world 0, turns 124-130) and fired 52 to
    // 169 shots a game to classic's 286 to 374. The group charges a target near the base it is estimated to destroy
    // for more than it loses, or, as a last resort, an enemy that outranges all of it and shells the base.
    Point center;
    int32_t extent;
    const int32_t turn = GameManager_TurnCounter;

    if (!GetBaseCenter(center, extent)) {
        m_charge = GroupCharge{};

        return;
    }

    if (m_charge.active) {
        UnitInfo* target = FindTeamUnit(m_charge.target_id, false);
        std::string end;

        m_charge.members.erase(std::remove_if(m_charge.members.begin(), m_charge.members.end(),
                                              [this](uint32_t id) { return FindTeamUnit(id, true) == nullptr; }),
                               m_charge.members.end());

        if (!target) {
            end = "the target is destroyed";

        } else {
            if (target->IsVisibleToTeam(m_team)) {
                m_charge.at = Point(target->grid_x, target->grid_y);
                m_charge.last_seen = turn;
            }

            if (turn - m_charge.last_seen > 2) {
                end = "the target is out of sight";

            } else if (m_charge.members.size() * 2 < m_charge.members_at_start) {
                end = "half the chargers are lost";

            } else if (turn - m_charge.start_turn > 12) {
                end = "the charge has taken 12 turns";

            } else if (JevAi_GetDistance(center, m_charge.at) > extent + 15) {
                // no chase across the map (jb17-120 world 3: a Scout drew the group 15 cells north into known enemy
                // Missile Launchers, 4 units lost on turns 69-73)
                end = "the target left the base area";
            }
        }

        if (end.empty()) {
            return;
        }

        SDL_Log("Jev %s: the Defend group's charge on the enemy at %s ends: %s, %d of %d chargers left.", GetTeamName(),
                JevAi_FormatPoint(m_charge.at).c_str(), end.c_str(), static_cast<int32_t>(m_charge.members.size()),
                static_cast<int32_t>(m_charge.members_at_start));

        m_charge = GroupCharge{};

        return;
    }

    // the group: the Defend group's armed units and the interceptors; air defense and support stay back
    std::vector<UnitInfo*> group;
    int32_t group_range = 0;

    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        UnitInfo* unit = it->Get();

        if (unit->team != m_team || unit->hits == 0 || unit->GetBaseValues()->GetAttribute(ATTRIB_ATTACK) == 0 ||
            unit->GetUnitType() == SP_FLAK || !(IsDefender(unit) || IsInterceptor(unit))) {
            continue;
        }

        group.push_back(unit);
    }

    // the spotter rule (the user, 2026-11-15: every long range group, expeditions too, brings a spotter whose scan is
    // at least its longest range): a member that fires farther than the group's spotters and members see holds back
    int32_t group_scan = GetGroupSpotterScan(false);

    for (UnitInfo* unit : group) {
        group_scan = std::max(group_scan, unit->GetBaseValues()->GetAttribute(ATTRIB_SCAN));
    }

    const size_t before_spotting = group.size();

    group.erase(std::remove_if(group.begin(), group.end(),
                               [group_scan](UnitInfo* unit) {
                                   return unit->GetBaseValues()->GetAttribute(ATTRIB_RANGE) > group_scan;
                               }),
                group.end());

    const int32_t held_back = static_cast<int32_t>(before_spotting - group.size());

    for (UnitInfo* unit : group) {
        group_range = std::max(group_range, unit->GetBaseValues()->GetAttribute(ATTRIB_RANGE));
    }

    if (group.size() < 2) {
        return;
    }

    int32_t front_speed = 0;
    int32_t group_speed = 0;

    for (UnitInfo* unit : group) {
        group_speed = std::max(group_speed, unit->GetBaseValues()->GetAttribute(ATTRIB_SPEED));

        if (!JevAi_IsLongRange(m_team, unit->GetUnitType()) && !IsInterceptor(unit)) {
            front_speed = std::max(front_speed, unit->GetBaseValues()->GetAttribute(ATTRIB_SPEED));
        }
    }

    if (front_speed == 0) {
        front_speed = group_speed;
    }

    // enemies near the base, nearest first: units and armed buildings on the ground the team sees
    std::vector<std::pair<int32_t, UnitInfo*>> candidates;

    for (auto* list : {&UnitsManager_MobileLandSeaUnits, &UnitsManager_StationaryUnits}) {
        for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
            UnitInfo* enemy = it->Get();
            const Point at(enemy->grid_x, enemy->grid_y);

            if (enemy->team == m_team || enemy->team == PLAYER_TEAM_ALIEN || enemy->hits == 0 ||
                !enemy->IsVisibleToTeam(m_team) || enemy->GetBaseValues()->GetAttribute(ATTRIB_ATTACK) == 0 ||
                !Access_IsValidAttackTargetType(enemy->GetUnitType(), TANK) ||
                JevAi_GetDistance(center, at) > extent + 15) {
                continue;
            }

            // not one more than twice as fast as the front line, a Scout: the interceptors' (jb17-120 world 3; an
            // Assault Gun at 12 against Tanks at 6 stays a target: jb17b world 3, raiders that killed the builders were
            // left alone), and not one under the guns of an enemy building the team knows fires, which the fight
            // estimate does not see
            if (enemy->GetBaseValues()->GetAttribute(ATTRIB_SPEED) > 2 * front_speed ||
                InKnownBuildingReach(at, at)) {
                continue;
            }

            candidates.push_back({JevAi_GetDistance(center, at), enemy});
        }
    }

    std::sort(candidates.begin(), candidates.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });

    if (candidates.size() > 4) {
        candidates.resize(4);
    }

    UnitInfo* chosen = nullptr;
    Fight chosen_fight{};
    bool chosen_last_resort = false;
    int64_t chosen_score = INT64_MIN;

    for (const auto& [distance, enemy] : candidates) {
        const Point at(enemy->grid_x, enemy->grid_y);
        const int32_t enemy_range = enemy->GetBaseValues()->GetAttribute(ATTRIB_RANGE);
        UnitInfo* lead = nullptr;
        int32_t lead_distance = INT32_MAX;

        // the lead: the nearest front line unit that can hit it, else the nearest that can
        for (const bool front_only : {true, false}) {
            for (UnitInfo* unit : group) {
                if ((front_only && JevAi_IsLongRange(m_team, unit->GetUnitType())) || unit->ammo == 0 ||
                    !Access_IsValidAttackTargetType(unit->GetUnitType(), enemy->GetUnitType())) {
                    continue;
                }

                const int32_t to_enemy = JevAi_GetDistance(Point(unit->grid_x, unit->grid_y), at);

                if (to_enemy < lead_distance) {
                    lead = unit;
                    lead_distance = to_enemy;
                }
            }

            if (lead) {
                break;
            }
        }

        if (!lead) {
            continue;
        }

        Fight fight{};
        int32_t turns = 0;

        if (!EstimateCharge(lead, enemy, fight, turns) || turns > 2) {
            continue;
        }

        const bool wins = fight.target_destroyed && !fight.unit_destroyed && fight.gain >= fight.loss;
        // a last resort: it outranges every unit of the group, stands within its reach of the base and hit the team
        // in the last 3 turns (j17-b16 world 0: a Missile Launcher of range 12 killed 10 units one by one)
        // and only when the estimate says the target falls (jb17-120 world 3: two last resort charges on a Missile
        // Launcher it could not destroy, 5 units lost)
        const bool last_resort = fight.target_destroyed && enemy_range > group_range &&
                                 distance <= extent + enemy_range + 2 &&
                                 std::any_of(m_attacks.begin(), m_attacks.end(), [&](const Attack& attack) {
                                     return turn - attack.turn <= 3 && JevAi_GetDistance(attack.attacker, at) <= 1;
                                 });

        if (!wins && !last_resort) {
            continue;
        }

        const int64_t score = wins ? 1000 + fight.gain - fight.loss : -distance;

        if (score > chosen_score) {
            chosen = enemy;
            chosen_fight = fight;
            chosen_last_resort = last_resort && !wins;
            chosen_score = score;
        }
    }

    if (!chosen) {
        return;
    }

    m_charge.active = true;
    m_charge.target_id = chosen->GetId();
    m_charge.at = Point(chosen->grid_x, chosen->grid_y);
    m_charge.target_range = chosen->GetBaseValues()->GetAttribute(ATTRIB_RANGE);
    m_charge.start_turn = turn;
    m_charge.last_seen = turn;
    m_charge.launched = false;
    m_charge.last_resort = chosen_last_resort;
    m_charge.members.clear();

    for (UnitInfo* unit : group) {
        m_charge.members.push_back(unit->GetId());
    }

    m_charge.members_at_start = m_charge.members.size();
    m_charge.spotters.clear();

    // the Scanner goes along when a member fires farther than the group's Scouts see
    if (m_defend_scanner != 0 && NeedsScanner(false)) {
        m_charge.spotters.push_back(m_defend_scanner);
    }

    SDL_Log("Jev %s: the Defend group charges the enemy %s at %s with %d units, %s: estimate over %d turns with %d of "
            "its units in reach, %d enemies covering it, target %s, gain %d, loss %d.",
            GetTeamName(), JevAi_GetUnitName(chosen).c_str(), JevAi_FormatPoint(m_charge.at).c_str(),
            static_cast<int32_t>(m_charge.members.size()), chosen_last_resort ? "a last resort" : "a fight it wins",
            chosen_fight.turns, chosen_fight.allies + 1, chosen_fight.enemies,
            chosen_fight.target_destroyed ? "destroyed" : "survives", chosen_fight.gain, chosen_fight.loss);

    if (held_back > 0 || !m_charge.spotters.empty()) {
        SDL_Log("Jev %s: the charge's spotters see %d cells: %d long range units hold back, %s.", GetTeamName(),
                group_scan, held_back, m_charge.spotters.empty() ? "no Scanner goes along" : "the Scanner goes along");
    }
}

bool JevAi::ScriptCharger() {
    // a member of the Defend group's charge, with its options built: fire first, focused (what dies this turn, then
    // what outranges the group, then the target), else move. Long range units go to their own firing range and no
    // closer; the front line waits outside the target's reach until every front line unit is within a move of firing,
    // then goes in together.
    if (!IsChargeMember(&*m_unit)) {
        return false;
    }

    UnitInfo* unit = &*m_unit;
    UnitValues* values = unit->GetBaseValues();
    const Point position(unit->grid_x, unit->grid_y);
    const int32_t own_range = values->GetAttribute(ATTRIB_RANGE);
    UnitInfo* target = FindTeamUnit(m_charge.target_id, false);
    const Option* fire = nullptr;
    int64_t fire_score = INT64_MIN;

    for (const Option& option : m_options) {
        if (option.action != Action::ATTACK || !option.target) {
            continue;
        }

        UnitInfo* aim = &*option.target;
        UnitValues* aim_values = aim->GetBaseValues();
        const int32_t damage = std::max(1, values->GetAttribute(ATTRIB_ATTACK) - aim_values->GetAttribute(ATTRIB_ARMOR)) *
                               std::max(1, values->GetAttribute(ATTRIB_ROUNDS));
        const int64_t score = (aim->hits <= damage ? 1000 : 0) +
                              (aim_values->GetAttribute(ATTRIB_RANGE) > own_range ? 500 : 0) + (aim == target ? 200 : 0) -
                              JevAi_GetDistance(position, Point(aim->grid_x, aim->grid_y));

        if (score > fire_score) {
            fire = &option;
            fire_score = score;
        }
    }

    if (fire) {
        const Option chosen = *fire;

        ApplyScripted(chosen, "the Defend group charges, focused fire");

        return true;
    }

    if (!target || unit->speed == 0) {
        FinishUnit();

        return true;
    }

    const Point at = m_charge.at;
    const int32_t target_range = m_charge.target_range;
    const bool long_range = JevAi_IsLongRange(m_team, unit->GetUnitType());

    if (!m_charge.launched) {
        bool ready = true;

        for (uint32_t id : m_charge.members) {
            UnitInfo* member = FindTeamUnit(id, true);

            if (member && !JevAi_IsLongRange(m_team, member->GetUnitType())) {
                UnitValues* member_values = member->GetBaseValues();

                ready = ready && JevAi_GetDistance(Point(member->grid_x, member->grid_y), at) <=
                                     member_values->GetAttribute(ATTRIB_SPEED) + member_values->GetAttribute(ATTRIB_RANGE);
            }
        }

        if (ready) {
            m_charge.launched = true;

            SDL_Log("Jev %s: the Defend group's charge on the enemy at %s goes in: every front line unit is within a "
                    "move of firing.",
                    GetTeamName(), JevAi_FormatPoint(at).c_str());
        }
    }

    // the cell to move to this turn
    const auto value = [&](Point cell) {
        const int32_t distance = JevAi_GetDistance(cell, at);

        if (long_range) {
            // at its own range, out of the target's when it outranges it
            const bool outside = own_range <= target_range || distance > target_range;

            return (outside ? 0 : 100) + std::abs(distance - own_range);
        }

        if (!m_charge.launched) {
            // the jump-off line: just outside the target's reach
            return distance > target_range ? distance - target_range : 100 + (target_range - distance);
        }

        return distance;
    };

    Point best = position;
    int32_t best_value = value(position);

    for (int32_t x = position.x - unit->speed; x <= position.x + unit->speed; ++x) {
        for (int32_t y = position.y - unit->speed; y <= position.y + unit->speed; ++y) {
            const Point cell(x, y);
            const int32_t cost = GetReachCost(cell);

            if (cost <= 0 || cost > unit->speed || IsFactoryExit(cell) ||
                !Access_IsAccessible(unit->GetUnitType(), m_team, x, y, AccessModifier_SameClassBlocks) ||
                InKnownBuildingReach(cell, at)) {
                continue;
            }

            const int32_t cell_value = value(cell);

            if (cell_value < best_value) {
                best = cell;
                best_value = cell_value;
            }
        }
    }

    if (best == position) {
        FinishUnit();

        return true;
    }

    m_options.push_back({"g" + std::to_string(m_options.size()),
                         Action::MOVE,
                         best,
                         INVALID_ID,
                         nullptr,
                         "move to " + JevAi_FormatPoint(best) + " for the Defend group's charge on the enemy at " +
                             JevAi_FormatPoint(at) +
                             (long_range ? ", to fire from its own range"
                                         : (m_charge.launched ? ", going in" : ", the jump-off line out of its reach")),
                         0,
                         {{"action", "move"}, {"to", JevAi_PointData(best)}}});

    const Option chosen = m_options.back();

    ApplyScripted(chosen, "the Defend group charges");

    return true;
}

void JevAi::AddChargeOptions(UnitInfo* unit) {
    // close in on an enemy the unit cannot fire at this turn. A charge is a desperation move (the user, 2026-11-13:
    // only when out of choices, with a long range enemy near the base; without vision the unit can be wiped out) or
    // one the task group wins (the user: a Tank against an uncovered Scout, absolutely; against cover only if it
    // looks like a win). Both into ground the team sees; a fight estimate (EstimateFight) says who wins.
    UnitValues* values = unit->GetBaseValues();
    const Point position(unit->grid_x, unit->grid_y);
    const int32_t range = values->GetAttribute(ATTRIB_RANGE);
    // distance, target, last resort
    std::vector<std::tuple<int32_t, UnitInfo*, bool>> targets;
    Point center;
    int32_t extent;

    if (values->GetAttribute(ATTRIB_ATTACK) == 0 || unit->ammo == 0 || unit->speed == 0 ||
        !GetBaseCenter(center, extent)) {
        return;
    }

    for (auto* list : {&UnitsManager_MobileLandSeaUnits, &UnitsManager_StationaryUnits}) {
        for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
            UnitInfo& target = *it;
            UnitValues* target_values = target.GetBaseValues();

            if (target.team == m_team || target.team == PLAYER_TEAM_ALIEN || target.hits == 0 ||
                !target.IsVisibleToTeam(m_team) || target.GetUnitType() == CNCT_4W ||
                target.GetUnitType() == ROAD || ((target.flags & STATIONARY) && target_values->GetAttribute(ATTRIB_ATTACK) == 0) ||
                !Access_IsValidAttackTarget(unit, &target)) {
                continue;
            }

            // already attackable this turn: the attack option covers it
            if (std::any_of(m_options.begin(), m_options.end(),
                            [&target](const Option& option) { return option.target == &target; })) {
                continue;
            }

            const Point at(target.grid_x, target.grid_y);
            const int32_t target_range = target_values->GetAttribute(ATTRIB_RANGE);
            const int32_t distance = JevAi_GetDistance(position, at);

            if (distance > range + unit->speed * 3) {
                continue;
            }

            // a last resort: it outranges the unit and shells the base or is about to, and no other unit or defense
            // of the team outranges or matches it within a turn's reach
            bool last_resort = target_values->GetAttribute(ATTRIB_ATTACK) > 0 && target_range > range &&
                               Access_IsValidAttackTargetType(target.GetUnitType(), unit->GetUnitType()) &&
                               JevAi_GetDistance(center, at) <= extent + target_range + 2;

            for (auto* own_list : {&UnitsManager_MobileLandSeaUnits, &UnitsManager_StationaryUnits}) {
                for (auto own = own_list->Begin(), own_end = own_list->End(); own != own_end && last_resort; ++own) {
                    UnitValues* own_values = (*own).GetBaseValues();

                    last_resort =
                        !((*own).team == m_team && own->Get() != unit && (*own).hits > 0 && (*own).ammo > 0 &&
                          own_values->GetAttribute(ATTRIB_ATTACK) > 0 &&
                          own_values->GetAttribute(ATTRIB_RANGE) >= target_range &&
                          Access_IsValidAttackTargetType((*own).GetUnitType(), target.GetUnitType()) &&
                          JevAi_GetDistance(Point((*own).grid_x, (*own).grid_y), at) <=
                              own_values->GetAttribute(ATTRIB_RANGE) + own_values->GetAttribute(ATTRIB_SPEED));
                }
            }

            targets.push_back({distance, &target, last_resort});
        }
    }

    std::sort(targets.begin(), targets.end(),
              [](const auto& a, const auto& b) { return std::get<0>(a) < std::get<0>(b); });

    int32_t offered = 0;

    for (size_t i = 0; i < targets.size() && offered < 2; ++i) {
        UnitInfo* target = std::get<1>(targets[i]);
        const bool last_resort = std::get<2>(targets[i]);
        const Point at(target->grid_x, target->grid_y);
        Point best;
        int32_t best_distance = INT32_MAX;

        for (int32_t x = position.x - unit->speed; x <= position.x + unit->speed; ++x) {
            for (int32_t y = position.y - unit->speed; y <= position.y + unit->speed; ++y) {
                const Point cell(x, y);
                const int32_t cost = GetReachCost(cell);

                if (cost <= 0 || cost > unit->speed || IsFactoryExit(cell) ||
                    !Access_IsAccessible(unit->GetUnitType(), m_team, x, y, AccessModifier_SameClassBlocks)) {
                    continue;
                }

                const int32_t distance = Access_GetSquaredDistance(cell, at);

                if (distance < best_distance) {
                    best = cell;
                    best_distance = distance;
                }
            }
        }

        if (best_distance == INT32_MAX || JevAi_GetDistance(best, at) >= JevAi_GetDistance(position, at)) {
            continue;
        }

        const int32_t left = std::max(0, JevAi_GetDistance(best, at) - range);
        const int32_t turns =
            left == 0 ? 0 : (left + values->GetAttribute(ATTRIB_SPEED) - 1) / std::max(1, values->GetAttribute(ATTRIB_SPEED));

        if (turns > (last_resort ? 2 : 1)) {
            continue;
        }

        // the ground around the end of the charge, as far as the target fires and at least 4 cells, must be mostly
        // in sight: enemies unseen there could wipe the unit out
        const int32_t radius = std::max(4, target->GetBaseValues()->GetAttribute(ATTRIB_RANGE));
        const HeatMap* vision = UnitsManager_TeamInfo[m_team].heat_map.get();
        int32_t cells = 0;
        int32_t seen = 0;

        for (int32_t x = best.x - radius; x <= best.x + radius && vision; ++x) {
            for (int32_t y = best.y - radius; y <= best.y + radius; ++y) {
                if (JevAi_IsInsideMap(Point(x, y)) && JevAi_GetDistance(best, Point(x, y)) <= radius) {
                    ++cells;
                    seen += vision->GetComplete(x, y) > 0;
                }
            }
        }

        if (!vision || cells == 0 || seen * 5 < cells * 4) {
            continue;
        }

        const double unseen = 1.0 - static_cast<double>(seen) / cells;
        const Fight fight = EstimateFight(unit, target, best, turns, unseen);
        // long range units fire from behind the front line: no charge they would win, only the last resort
        // (j9b-bundle9b: 25 Assault Guns lost, armor 4, j8: 14)
        const bool wins = fight.target_destroyed && !fight.unit_destroyed && fight.gain > fight.loss &&
                          !JevAi_IsLongRange(m_team, unit->GetUnitType());

        if (!wins && !last_resort) {
            continue;
        }

        const int32_t closer = JevAi_GetDistance(position, at) - JevAi_GetDistance(best, at);
        const std::string target_name = JevAi_GetUnitName(target);
        // the mock's score: a win without losses and without cover first
        const int32_t score = wins ? 40 + std::min(40, (fight.gain - fight.loss) / 2) - fight.enemies * 5 : 0;
        std::string facts = "charge the enemy " + target_name + " at " + JevAi_FormatPoint(at) + ", it has " +
                            std::to_string(target->hits) + " hits: move " + std::to_string(closer) +
                            " cells toward it to " + JevAi_FormatPoint(best) + ", " +
                            (turns == 0 ? std::string("in range to fire")
                                        : "in range in " + std::to_string(turns) + (turns == 1 ? " more turn" : " more turns")) +
                            "; fight estimate over " + std::to_string(fight.turns) + (fight.turns == 1 ? " turn with " : " turns with ") +
                            std::to_string(fight.allies) + " more of your units against it and " +
                            std::to_string(fight.enemies) + " enemies covering it: " +
                            (fight.target_destroyed ? "it is destroyed" : "it survives") + ", you destroy " +
                            std::to_string(fight.gain) + " and lose " + std::to_string(fight.loss) +
                            " in materials" + (fight.unit_destroyed ? ", this unit is destroyed" : "");

        if (last_resort && !wins) {
            facts += "; a last resort: it outranges you near your base and nothing else of yours can answer it";
        }

        m_options.push_back({"c" + std::to_string(m_options.size()),
                             Action::MOVE,
                             best,
                             INVALID_ID,
                             nullptr,
                             facts,
                             score,
                             {{"action", "charge"},
                              {"target", target_name},
                              {"at", JevAi_PointData(at)},
                              {"hits", target->hits},
                              {"closer", closer},
                              {"to", JevAi_PointData(best)},
                              {"turns_to_range", turns},
                              {"fight", {{"turns", fight.turns},
                                         {"allies", fight.allies},
                                         {"cover", fight.enemies},
                                         {"target_destroyed", fight.target_destroyed},
                                         {"gain", fight.gain},
                                         {"loss", fight.loss},
                                         {"unit_destroyed", fight.unit_destroyed}}},
                              {"reason", wins ? "winnable" : "last_resort"}}});
        ++offered;
    }
}

void JevAi::AddHoldOption(UnitInfo* unit) {
    // a Defend group member in contact can go back to its post instead of chasing
    auto item = std::find_if(m_posts.begin(), m_posts.end(),
                             [unit](const auto& entry) { return entry.first == unit->GetId(); });

    if (item == m_posts.end() || JevAi_GetDistance(Point(unit->grid_x, unit->grid_y), item->second) <= 1 ||
        GetReachCost(item->second) < 0) {
        return;
    }

    const int32_t distance = JevAi_GetDistance(Point(unit->grid_x, unit->grid_y), item->second);

    m_options.push_back({"h" + std::to_string(m_options.size()),
                         Action::MOVE,
                         item->second,
                         INVALID_ID,
                         nullptr,
                         "hold: go back to your post in the Defend group at " + JevAi_FormatPoint(item->second) + ", " +
                             std::to_string(distance) + " cells away, and wait there on sentry; it fires at enemies "
                             "that come in range",
                         5,
                         {{"action", "hold"}, {"to", JevAi_PointData(item->second)}, {"distance", distance}}});
}

void JevAi::CheckCommandTriggers() {
    // the commander is asked when the situation changes, not every turn
    const int32_t turn = GameManager_TurnCounter;
    const int32_t defenders = CountDefenders();
    Cargo stock;
    Cargo capacity;

    if (Complex* complex = GetEconomyComplex()) {
        complex->GetCargoInfo(stock, capacity);
    }

    std::string trigger;

    if (m_last_command_turn < 0) {
        trigger = turn >= 2 ? "start of the game" : "";

    } else if (m_enemy_seen && !m_command_enemy_seen) {
        trigger = "first enemy units seen";

    } else if (m_enemy_base_seen && !m_command_enemy_base_seen) {
        trigger = "enemy base found";

    } else if (m_enemy_air_seen && !m_command_enemy_air_seen) {
        trigger = "enemy aircraft seen";

    } else if (m_defenders_at_command >= 2 && defenders * 2 <= m_defenders_at_command) {
        trigger = "the Defend group lost half of its units";

    } else if (defenders >= m_defend_size &&
               ((capacity.raw > 0 && stock.raw * 5 >= capacity.raw * 4) || m_raw_surplus) &&
               turn - m_last_command_turn >= 3) {
        trigger = "the Defend group is full and raw materials pile up in the base";
    }

    if (!trigger.empty()) {
        m_command_trigger = trigger;
    }
}

nlohmann::ordered_json JevAi::GetCommandState() const {
    json state;
    Cargo stock;
    Cargo capacity;
    Cargo mining;
    Cargo mining_capacity;
    int32_t anti_air = 0;
    const int32_t defenders = CountDefenders(&anti_air);
    Point anchor;
    Point origin;
    bool enemy_known = false;
    uint32_t best_enemy_points = 0;

    if (Complex* complex = GetEconomyComplex()) {
        complex->GetCargoInfo(stock, capacity);
        complex->GetCargoMining(mining, mining_capacity);
    }

    for (int32_t team = PLAYER_TEAM_RED; team < PLAYER_TEAM_MAX - 1; ++team) {
        if (team != m_team && UnitsManager_TeamInfo[team].team_type != TEAM_TYPE_NONE) {
            best_enemy_points = std::max(best_enemy_points, UnitsManager_TeamInfo[team].team_points);
        }
    }

    GetThreatAnchor(anchor, origin, enemy_known);

    int32_t enemy_buildings = 0;
    int32_t recent_near_base = 0;
    Point center;
    int32_t extent = 0;
    const bool has_center = GetBaseCenter(center, extent);

    for (const auto& sighting : m_sightings) {
        enemy_buildings += sighting.building;
        recent_near_base += !sighting.building && GameManager_TurnCounter - sighting.turn <= 5 && has_center &&
                            JevAi_GetDistance(center, sighting.at) <= extent + 15;
    }

    state["game"] = "M.A.X., turn-based strategy";
    state["turn"] = GameManager_TurnCounter;
    state["why_asked"] = m_command_trigger;

    if (m_last_command_turn >= 0) {
        state["current_plan"] = {{"defend_group_size", m_defend_size},
                                 {"scout_group_size", m_scout_size},
                                 {"raid_group_size", m_raid_size},
                                 {"set_on_turn", m_last_command_turn},
                                 {"set_because", m_last_command_reason}};
    }
    state["score"] = {{"your_points", UnitsManager_TeamInfo[m_team].team_points},
                      {"best_enemy_points", best_enemy_points}};

    if (JevAi_GetTurnsLeft() >= 0) {
        state["score"]["turns_left"] = JevAi_GetTurnsLeft();
    }

    state["economy"] = {{"raw", stock.raw},
                        {"raw_capacity", capacity.raw},
                        {"raw_mined_per_turn", mining.raw},
                        {"eco_spheres", CountOwnUnits(GREENHSE)},
                        {"factories", CountOwnUnits(LANDPLT) + CountOwnUnits(LIGHTPLT)}};
    state["groups"] = {
        {"defend",
         {{"size", m_defend_size},
          {"combat_units", defenders - anti_air},
          {"anti_air_units", anti_air},
          {"combat_units_in_production", CountInProduction(true, false, false)},
          {"posts_toward", JevAi_PointData(origin)},
          {"enemy_direction_known", enemy_known}}},
        {"scouts", {{"size", m_scout_size}, {"units", CountOwnUnits(SCOUT)}}},
        {"raid",
         {{"size", m_raid_size},
          {"units", static_cast<int32_t>(m_raiders.size())},
          {"on_its_way", m_raid_launched}}}};
    int32_t threat = 0;
    int32_t threat_outranging = 0;

    for (const auto& item : m_threats) {
        if (GameManager_TurnCounter - item.turn <= 5) {
            threat = std::max(threat, item.near_base);
            threat_outranging = std::max(threat_outranging, item.outranging);
        }
    }

    int32_t enemy_base_distance = -1;

    for (const auto& sighting : m_sightings) {
        if (sighting.building && has_center) {
            const int32_t distance = JevAi_GetDistance(center, sighting.at);

            enemy_base_distance = enemy_base_distance < 0 ? distance : std::min(enemy_base_distance, distance);
        }
    }

    int32_t army_outranging = 0;

    for (const auto& item : m_enemy_army) {
        army_outranging += item.second.second;
    }

    state["enemy"] = {{"units_seen", m_enemy_seen},
                      {"combat_units_seen_last_15_turns", static_cast<int32_t>(m_enemy_army.size())},
                      {"of_them_outranging_your_tanks_all", army_outranging},
                      {"combat_units_near_base_last_5_turns", threat},
                      {"of_them_outranging_your_tanks", threat_outranging},
                      {"base_found", m_enemy_base_seen},
                      {"buildings_known", enemy_buildings},
                      {"aircraft_seen", m_enemy_air_seen},
                      {"unit_sightings_near_base_last_5_turns", recent_near_base}};

    if (enemy_base_distance >= 0) {
        state["enemy"]["nearest_enemy_building_distance"] = enemy_base_distance;
    }
    state["units_lost"] = m_units_lost;

    return state;
}

bool JevAi::AskCommand() {
    const int32_t defenders = CountDefenders();

    m_options.clear();

    // once enemy units are seen the Defend group keeps at least 4 (j6 world 9: shrunk to 2 on turn 50 while the enemy
    // grew from 12 to 38 units; the user, 2026-11-13: defend as soon as enemy units are spotted, not once their base is)
    const int32_t minimum = m_enemy_seen ? 4 : 2;

    if (m_defend_size < minimum) {
        m_defend_size = minimum;
    }

    for (const int32_t size : {2, 4, 6, 8, 10, 12}) {
        if (size == m_defend_size || size < minimum || std::abs(size - m_defend_size) > 4) {
            continue;
        }

        m_options.push_back({"d" + std::to_string(m_options.size()),
                             Action::COMMAND,
                             Point(),
                             INVALID_ID,
                             nullptr,
                             "Defend group of " + std::to_string(size) + " combat units instead of " +
                                 std::to_string(m_defend_size) + " (it has " + std::to_string(defenders) +
                                 "): factories produce combat units until it is full",
                             size == 6 ? 20 : 0,
                             {{"action", "set_defend"}, {"size", size}, {"was", m_defend_size}, {"has", defenders}}});
    }

    for (const int32_t size : {0, 2, 4}) {
        if (size == m_raid_size) {
            continue;
        }

        m_options.push_back({"r" + std::to_string(m_options.size()),
                             Action::COMMAND,
                             Point(),
                             INVALID_ID,
                             nullptr,
                             "Raid group of " + std::to_string(size) + " instead of " + std::to_string(m_raid_size) +
                                 ": combat units beyond the Defend group go together for the enemy's Eco-spheres, "
                                 "mines and builders where no defenses cover them",
                             0,
                             {{"action", "set_raid"}, {"size", size}, {"was", m_raid_size}}});
    }

    for (const int32_t size : {0, 1, 2}) {
        if (size == m_scout_size) {
            continue;
        }

        m_options.push_back({"s" + std::to_string(m_options.size()),
                             Action::COMMAND,
                             Point(),
                             INVALID_ID,
                             nullptr,
                             "Scout group of " + std::to_string(size) + " instead of " + std::to_string(m_scout_size) +
                                 ": Scouts search for the enemy base and watch the way in",
                             0,
                             {{"action", "set_scouts"}, {"size", size}, {"was", m_scout_size}}});
    }

    m_options.push_back({"keep",
                         Action::COMMAND,
                         Point(),
                         INVALID_ID,
                         nullptr,
                         "keep the plan: Defend group of " + std::to_string(m_defend_size) + ", Scout group of " +
                             std::to_string(m_scout_size) + ", Raid group of " + std::to_string(m_raid_size),
                         10,
                         {{"action", "keep_plan"},
                          {"defend", m_defend_size},
                          {"scouts", m_scout_size},
                          {"raid", m_raid_size}}});

    json criteria;
    json scores;
    json options = json::object();

    for (const auto& option : m_options) {
        criteria[option.key] = option.facts;
        scores[option.key] = option.score;
        options[option.key] = option.data;
    }

    json request;

    request["id"] = ++m_request_id;
    request["team"] = GetTeamName();
    request["state"] = GetCommandState();
    request["questions"] = {
        {"command", {{"type", "choice"}, {"instructions", JevAi_CommandInstructions}, {"criteria", criteria}}}};
    request["mock_scores"] = scores;
    request["options"] = options;

    m_question = "command";
    m_last_command_turn = GameManager_TurnCounter;
    m_last_command_reason = m_command_trigger;
    m_command_enemy_seen = m_enemy_seen;
    m_command_enemy_base_seen = m_enemy_base_seen;
    m_command_enemy_air_seen = m_enemy_air_seen;
    m_defenders_at_command = defenders;
    m_command_trigger.clear();
    ++m_turn_questions;

    return m_bridge.Send(request.dump());
}

void JevAi::ApplyCommand(const Option& option) {
    const std::string action = option.data.value("action", "");

    if (action == "set_defend") {
        m_defend_size = option.data.value("size", m_defend_size);

    } else if (action == "set_scouts") {
        m_scout_size = option.data.value("size", m_scout_size);

    } else if (action == "set_raid") {
        m_raid_size = option.data.value("size", m_raid_size);
    }

    SDL_Log("Jev %s: commander plan: Defend group %d, Scout group %d, Raid group %d.", GetTeamName(), m_defend_size,
            m_scout_size, m_raid_size);
}

void JevAi::AddSurveyOptions(UnitInfo* surveyor) {
    // new mines can only be joined to the base close to it: survey that ground, nearest first, as a human player
    // sends a Surveyor to survey an area
    constexpr int32_t mining_range = 14;
    const uint16_t surveyed_bit = UnitsManager_TeamInfo[m_team].team_units->hash_team_id;
    const auto is_surveyed = [surveyed_bit](int32_t x, int32_t y) {
        return (ResourceManager_CargoMap[ResourceManager_MapSize.x * y + x] & surveyed_bit) != 0;
    };
    const Point position(surveyor->grid_x, surveyor->grid_y);
    Point base;
    Point best;
    int32_t best_distance = INT32_MAX;
    int32_t remaining = 0;

    if (surveyor->speed == 0 || !GetBasePosition(base)) {
        return;
    }

    for (int32_t x = base.x - mining_range; x <= base.x + mining_range; ++x) {
        for (int32_t y = base.y - mining_range; y <= base.y + mining_range; ++y) {
            if (!JevAi_IsInsideMap(Point(x, y)) || is_surveyed(x, y) ||
                Access_GetSurfaceType(x, y) != SURFACE_TYPE_LAND) {
                continue;
            }

            ++remaining;

            const int32_t distance = JevAi_GetDistance(position, Point(x, y));

            if (distance < best_distance &&
                Access_IsAccessible(SURVEYOR, m_team, x, y, AccessModifier_SameClassBlocks) &&
                GetReachCost(Point(x, y)) >= 0) {
                best = Point(x, y);
                best_distance = distance;
            }
        }
    }

    if (best_distance == INT32_MAX) {
        return;
    }

    const int32_t danger = GetDanger(surveyor, best, nullptr);

    if (danger > 0) {
        return;
    }

    std::string facts = "survey the ground around your base: go to " + JevAi_FormatPoint(best) + ", " +
                        std::to_string(best_distance) + " cells away, " + std::to_string(remaining) +
                        " land cells within " + std::to_string(mining_range) +
                        " cells of your base are not surveyed yet; only deposits that close can be mined and joined "
                        "to the base";

    m_options.push_back({"s" + std::to_string(m_options.size()),
                         Action::MOVE,
                         best,
                         INVALID_ID,
                         nullptr,
                         facts,
                         remaining > 0 ? 30 : 0,
                         {{"action", "survey_base"},
                          {"to", JevAi_PointData(best)},
                          {"distance", best_distance},
                          {"unsurveyed_near_base", remaining},
                          {"mining_range", mining_range}}});
}

int32_t JevAi::GetDearestBuildCost(ResourceID builder_type) const {
    // the raw materials of the dearest building this controller has the builder build, at normal speed
    int32_t dearest = 0;

    for (const ResourceID unit_type : Builder_GetBuildableUnits(m_team, builder_type)) {
        if (unit_type == POWGEN || unit_type == POWERSTN || JevAi_IsFactory(unit_type) || unit_type == HABITAT ||
            unit_type == GREENHSE || unit_type == COMMTWR || unit_type == RADAR || unit_type == ADUMP ||
            unit_type == MININGST || JevAi_IsDefense(unit_type)) {
            dearest = std::max(dearest, BuildMenu_GetTurnsToBuild(unit_type, m_team) *
                                            Cargo_GetRawConsumptionRate(builder_type, 1));
        }
    }

    return dearest;
}

void JevAi::AddRefillOptions(UnitInfo* builder) {
    const int32_t capacity = builder->GetBaseValues()->GetAttribute(ATTRIB_STORAGE);

    if (builder->storage >= capacity || !Task_IsReadyToTakeOrders(builder)) {
        return;
    }

    // while the base stores little, a builder that carries enough for the dearest building it builds leaves the rest
    // to the others (j11-bundle11 world 3: an Engineer took the base's last 2 raw materials a turn from turn 36 to 53,
    // up to 38 of 40, and stood full until turn 74, while the Constructor scraped 2 a turn together for a fuel mine)
    if (Complex* base = GetEconomyComplex()) {
        Cargo stock;
        Cargo stock_capacity;

        base->GetCargoInfo(stock, stock_capacity);

        if (stock.raw < 20) {
            const int32_t dearest = GetDearestBuildCost(builder->GetUnitType());

            if (dearest > 0 && builder->storage >= dearest) {
                return;
            }
        }
    }

    UnitInfo* nearest = nullptr;
    Point nearest_cell;
    int32_t nearest_distance = INT32_MAX;
    Cargo nearest_materials;

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        UnitInfo& building = *it;

        if (building.team != m_team || building.hits == 0 || !building.GetComplex() || !(building.flags & BUILDING) ||
            building.GetOrder() == ORDER_TRANSFER) {
            continue;
        }

        Cargo materials;
        Cargo storage_capacity;

        building.GetComplex()->GetCargoInfo(materials, storage_capacity);

        if (materials.raw <= 0) {
            continue;
        }

        Rect bounds;

        building.GetBounds(&bounds);

        const int32_t dx = std::max({bounds.ulx - builder->grid_x, 0, builder->grid_x - (bounds.lrx - 1)});
        const int32_t dy = std::max({bounds.uly - builder->grid_y, 0, builder->grid_y - (bounds.lry - 1)});

        if (std::max(dx, dy) <= 1) {
            const int32_t amount = std::min<int32_t>(capacity - builder->storage, materials.raw);
            UnitInfo* source = nullptr;

            // the base shares its materials, but they leave from a building that stores raw materials
            for (auto it2 = UnitsManager_StationaryUnits.Begin(), it2_end = UnitsManager_StationaryUnits.End();
                 it2 != it2_end; ++it2) {
                if ((*it2).GetComplex() == building.GetComplex() && (*it2).hits > 0 &&
                    (*it2).GetOrder() != ORDER_TRANSFER &&
                    ResourceManager_GetUnit((*it2).GetUnitType()).GetCargoType() == Unit::CargoType::CARGO_TYPE_RAW &&
                    (!source || (*it2).storage > source->storage)) {
                    source = it2->Get();
                }
            }

            if (!source) {
                continue;
            }

            m_options.push_back({"r" + std::to_string(m_options.size()),
                                 Action::REFILL,
                                 Point(),
                                 INVALID_ID,
                                 SmartPointer<UnitInfo>(source),
                                 "take " + std::to_string(amount) + " raw materials from the " +
                                     JevAi_GetUnitName(&building) + " next to you, you carry " +
                                     std::to_string(builder->storage) + " of " + std::to_string(capacity) +
                                     ", the base stores " + std::to_string(materials.raw),
                                 builder->storage < capacity / 2 ? 45 : 5,
                                 {{"action", "refill"},
                                  {"amount", amount},
                                  {"from", JevAi_GetUnitName(&building)},
                                  {"carried", builder->storage},
                                  {"capacity", capacity},
                                  {"base_raw", materials.raw}}});

            return;
        }

        // the closest free cell around the building
        for (int32_t x = bounds.ulx - 1; x <= bounds.lrx; ++x) {
            for (int32_t y = bounds.uly - 1; y <= bounds.lry; ++y) {
                const Point cell(x, y);

                if (JevAi_IsInsideMap(cell) &&
                    Access_IsAccessible(builder->GetUnitType(), m_team, x, y, AccessModifier_SameClassBlocks) &&
                    GetReachCost(cell) >= 0) {
                    // a builder that refills on a factory's exit walls in the units it releases (j9b-bundle9b world 9:
                    // a Heavy Vehicle Plant held its Assault Gun for 37 turns): another side of the building first
                    const int32_t distance = GetReachCost(cell) + (IsFactoryExit(cell) ? 50 : 0);

                    if (distance < nearest_distance) {
                        nearest = &building;
                        nearest_cell = cell;
                        nearest_distance = distance;
                        nearest_materials = materials;
                    }
                }
            }
        }
    }

    if (nearest && builder->speed > 0) {
        m_options.push_back({"g" + std::to_string(m_options.size()),
                             Action::MOVE,
                             nearest_cell,
                             INVALID_ID,
                             nullptr,
                             "go next to the " + JevAi_GetUnitName(nearest) + " at " + JevAi_FormatPoint(nearest_cell) +
                                 ", " + std::to_string(static_cast<int32_t>(SDL_sqrt(Access_GetSquaredDistance(nearest_cell, Point(builder->grid_x, builder->grid_y))))) +
                                 " cells away, to take raw materials there; you carry " +
                                 std::to_string(builder->storage) + " of " + std::to_string(capacity) +
                                 ", the base stores " + std::to_string(nearest_materials.raw),
                             builder->storage < capacity / 2 ? 35 : 0,
                             {{"action", "go_refill"},
                              {"to_building", JevAi_GetUnitName(nearest)},
                              {"to", JevAi_PointData(nearest_cell)},
                              {"distance", static_cast<int32_t>(SDL_sqrt(Access_GetSquaredDistance(nearest_cell, Point(builder->grid_x, builder->grid_y))))},
                              {"carried", builder->storage},
                              {"capacity", capacity},
                              {"base_raw", nearest_materials.raw}}});
    }
}

void JevAi::AddAttackOptions(UnitInfo* unit) {
    UnitValues* values = unit->GetBaseValues();

    if (values->GetAttribute(ATTRIB_ATTACK) == 0 || unit->ammo == 0 || unit->shots == 0) {
        return;
    }

    const int32_t reach = values->GetAttribute(ATTRIB_RANGE) + unit->speed;

    for (auto* list : {&UnitsManager_MobileLandSeaUnits, &UnitsManager_MobileAirUnits, &UnitsManager_StationaryUnits}) {
        for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
            UnitInfo& target = *it;

            if (target.team == m_team || target.team == PLAYER_TEAM_ALIEN || target.hits == 0 ||
                !target.IsVisibleToTeam(m_team) || target.GetUnitType() == CNCT_4W || target.GetUnitType() == ROAD ||
                !Access_IsValidAttackTarget(unit, &target)) {
                continue;
            }

            const int32_t distance = Access_GetSquaredDistance(unit, &target);

            if (distance > reach * reach) {
                continue;
            }

            // out of range: only when a firing cell is reachable this turn with a shot left, the cheapest one; moving
            // costs shots to units that cannot move and fire (Paths_CalculateStep)
            const int32_t range = values->GetAttribute(ATTRIB_RANGE);
            int32_t moves_to_fire = 0;
            Point fire_cell;

            if (distance > range * range) {
                moves_to_fire = -1;

                for (int32_t x = target.grid_x - range; x <= target.grid_x + range; ++x) {
                    for (int32_t y = target.grid_y - range; y <= target.grid_y + range; ++y) {
                        const int32_t cost = GetReachCost(Point(x, y));
                        const int32_t dx = x - target.grid_x;
                        const int32_t dy = y - target.grid_y;

                        if (cost < 0 || cost > unit->speed || dx * dx + dy * dy > range * range ||
                            (moves_to_fire >= 0 && cost >= moves_to_fire)) {
                            continue;
                        }

                        if (!values->GetAttribute(ATTRIB_MOVE_AND_FIRE) &&
                            std::min<int32_t>(unit->shots, values->GetAttribute(ATTRIB_ROUNDS) * (unit->speed - cost) /
                                                               std::max(1, values->GetAttribute(ATTRIB_SPEED))) < 1) {
                            continue;
                        }

                        moves_to_fire = cost;
                        fire_cell = Point(x, y);
                    }
                }

                if (moves_to_fire < 0) {
                    continue;
                }
            }

            UnitValues* target_values = target.GetBaseValues();
            const int32_t damage =
                std::max(1, values->GetAttribute(ATTRIB_ATTACK) - target_values->GetAttribute(ATTRIB_ARMOR));
            const bool shoots_back = target_values->GetAttribute(ATTRIB_ATTACK) > 0 &&
                                     Access_IsValidAttackTargetType(target.GetUnitType(), unit->GetUnitType());
            const bool in_range = distance <= values->GetAttribute(ATTRIB_RANGE) * values->GetAttribute(ATTRIB_RANGE);
            std::string facts =
                "attack the enemy " + JevAi_GetUnitName(&target) + " at " +
                JevAi_FormatPoint(Point(target.grid_x, target.grid_y)) + ": it has " + std::to_string(target.hits) +
                " of " + std::to_string(target_values->GetAttribute(ATTRIB_HITS)) + " hits, each shot does about " +
                std::to_string(damage) + " damage, you have " + std::to_string(unit->shots) + " shots this turn";

            facts += in_range ? ", in range now" : ", you move " + std::to_string(moves_to_fire) + " cells closer first";
            facts += shoots_back ? ", it can shoot back with attack " +
                                       std::to_string(target_values->GetAttribute(ATTRIB_ATTACK))
                                 : ", it cannot shoot back";

            if (target.hits <= damage * unit->shots) {
                facts += ", it can be destroyed this turn";
            }

            // counter-battery: long range units fire at the enemy's long range units first, which outrange the front
            // line and shell it from where it cannot answer (j7-groups4: 96 of 226 enemy hits came from such units)
            const bool counter_battery = JevAi_IsLongRange(m_team, unit->GetUnitType()) && shoots_back &&
                                         target_values->GetAttribute(ATTRIB_RANGE) >
                                             UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[m_team], TANK)
                                                 ->GetAttribute(ATTRIB_RANGE);

            if (counter_battery) {
                facts += ", counter-battery: it outranges your front line, your long range units silence it first";
            }

            json data = {{"action", "attack"},
                         {"target", JevAi_GetUnitName(&target)},
                         {"at", JevAi_PointData(Point(target.grid_x, target.grid_y))},
                         {"hits", target.hits},
                         {"max_hits", target_values->GetAttribute(ATTRIB_HITS)},
                         {"damage_per_shot", damage},
                         {"shots", unit->shots},
                         {"in_range", in_range},
                         {"destroyable", target.hits <= damage * unit->shots}};

            if (counter_battery) {
                data["counter_battery"] = true;
            }

            if (!in_range) {
                data["moves_to_fire"] = moves_to_fire;
            }

            if (shoots_back) {
                data["shoots_back_attack"] = target_values->GetAttribute(ATTRIB_ATTACK);
            }

            m_options.push_back({"a" + std::to_string(m_options.size()), Action::ATTACK,
                                 Point(target.grid_x, target.grid_y), INVALID_ID, SmartPointer<UnitInfo>(&target),
                                 facts, 50 + damage * 5 - (shoots_back ? 10 : 0), data});

            if (!in_range) {
                m_options.back().approach = true;
                m_options.back().fire_cell = fire_cell;
            }
        }
    }
}

json JevAi::GetState(UnitInfo* unit) const {
    json state;
    json buildings = json::object();
    json units = json::object();
    json enemies = json::array();
    int32_t nearest_enemy;
    int32_t enemies_seen = 0;
    int32_t factories = 0;
    int32_t combat_units = 0;
    std::vector<std::pair<int32_t, UnitInfo*>> visible_enemies;
    const Point position(unit->grid_x, unit->grid_y);
    const bool is_military = !(unit->flags & STATIONARY) && !JevAi_IsConstructionUnit(unit->GetUnitType());

    for (auto* list : {&UnitsManager_MobileLandSeaUnits, &UnitsManager_MobileAirUnits, &UnitsManager_StationaryUnits}) {
        for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
            if ((*it).hits == 0) {
                continue;
            }

            if ((*it).team == m_team) {
                const std::string name = JevAi_GetUnitName(it->Get());
                json& counts = ((*it).flags & STATIONARY) ? buildings : units;

                if ((*it).GetUnitType() != CNCT_4W && (*it).GetUnitType() != ROAD) {
                    counts[name] = counts.value(name, 0) + 1;
                }

                factories += JevAi_IsFactory((*it).GetUnitType());
                combat_units += !((*it).flags & STATIONARY) && JevAi_IsGroundCombatUnit(m_team, (*it).GetUnitType());

            } else if ((*it).team != PLAYER_TEAM_ALIEN && (*it).IsVisibleToTeam(m_team)) {
                ++enemies_seen;

                if ((*it).GetUnitType() != CNCT_4W && (*it).GetUnitType() != ROAD) {
                    visible_enemies.push_back(
                        {JevAi_GetDistance(position, Point((*it).grid_x, (*it).grid_y)), it->Get()});
                }
            }
        }
    }

    state["game"] = "M.A.X., turn-based strategy";
    state["turn"] = GameManager_TurnCounter;
    state["you"] = {{"type", JevAi_GetUnitName(unit)},
                    {"position", {unit->grid_x + 1, unit->grid_y + 1}},
                    {"hits", unit->hits},
                    {"max_hits", unit->GetBaseValues()->GetAttribute(ATTRIB_HITS)}};

    if (!(unit->flags & STATIONARY)) {
        state["you"]["moves_left"] = unit->speed;

        if (unit->GetBaseValues()->GetAttribute(ATTRIB_ATTACK) > 0) {
            state["you"]["ammo"] = unit->ammo;
            state["you"]["max_ammo"] = unit->GetBaseValues()->GetAttribute(ATTRIB_AMMO);
        }
        state["you"]["danger_here"] = GetDanger(unit, position, &nearest_enemy);

        if (JevAi_IsBuilder(unit->GetUnitType())) {
            state["you"]["materials_carried"] = unit->storage;
            state["you"]["materials_capacity"] = unit->GetBaseValues()->GetAttribute(ATTRIB_STORAGE);
        }
    }

    if (is_military) {
        Point base;

        std::sort(visible_enemies.begin(), visible_enemies.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });

        for (size_t i = 0; i < visible_enemies.size() && i < 5; ++i) {
            UnitInfo* enemy = visible_enemies[i].second;

            enemies.push_back({{"type", JevAi_GetUnitName(enemy)},
                               {"position", {enemy->grid_x + 1, enemy->grid_y + 1}},
                               {"hits", enemy->hits},
                               {"distance", visible_enemies[i].first}});
        }

        if (GetBasePosition(base)) {
            state["you"]["distance_to_base"] = JevAi_GetDistance(position, base);
            state["base_position"] = {base.x + 1, base.y + 1};
        }

        const int32_t builder_distance = GetDistanceToOwnBuilder(position);

        if (builder_distance >= 0) {
            state["you"]["distance_to_nearest_builder"] = builder_distance;
        }

        state["army"] = {{"combat_units", combat_units},
                         {"builders", CountOwnUnits(CONSTRCT) + CountOwnUnits(ENGINEER)}};
        state["nearest_enemies"] = enemies;
        state["enemies_seen"] = enemies_seen;
        state["explored_cells"] = m_explored_cells;
        state["map_cells"] = ResourceManager_MapSize.x * ResourceManager_MapSize.y;
        state["units_lost"] = m_units_lost;

        return state;
    }

    uint32_t best_enemy_points = 0;

    for (int32_t team = PLAYER_TEAM_RED; team < PLAYER_TEAM_MAX - 1; ++team) {
        if (team != m_team && UnitsManager_TeamInfo[team].team_type != TEAM_TYPE_NONE) {
            best_enemy_points = std::max(best_enemy_points, UnitsManager_TeamInfo[team].team_points);
        }
    }

    state["score"] = {{"your_points", UnitsManager_TeamInfo[m_team].team_points},
                      {"best_enemy_points", best_enemy_points}};

    if (JevAi_GetTurnsLeft() >= 0) {
        state["score"]["turns_left"] = JevAi_GetTurnsLeft();
    }

    state["team"] = {{"factories", factories},
                     {"constructors", CountOwnUnits(CONSTRCT)},
                     {"engineers", CountOwnUnits(ENGINEER)},
                     {"combat_units", combat_units}};

    // Production questions describe this factory's network, not an arbitrary base.
    const bool is_factory = JevAi_IsFactory(unit->GetUnitType());
    Complex* local_complex = is_factory ? unit->GetComplex() : GetEconomyComplex();

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        if ((*it).team == m_team && (*it).hits > 0 && local_complex && (*it).GetComplex() == local_complex) {
            Cargo materials;
            Cargo capacity;

            (*it).GetComplex()->GetCargoInfo(materials, capacity);

            Cargo mining;
            Cargo mining_capacity;

            (*it).GetComplex()->GetCargoMining(mining, mining_capacity);

            state["mining_per_turn"] = {{"raw", mining.raw}, {"fuel", mining.fuel}, {"gold", mining.gold}};
            state["base"] = {{"raw", materials.raw},
                             {"raw_capacity", capacity.raw},
                             {"fuel", materials.fuel},
                             {"fuel_capacity", capacity.fuel},
                             {"gold", materials.gold},
                             {"power_left", (*it).GetComplex()->power},
                             {"workers_left", (*it).GetComplex()->workers},
                             {"storage_full_turns", m_raw_full_turns},
                             {"raw_lost_so_far", m_raw_lost}};
            break;
        }
    }

    if (is_factory && local_complex) {
        const Cargo balance = ProductionManager_PreviewProduction(m_team, local_complex, unit);
        state["production"] = {
            {"build_rate", 1},
            {"scope", "normal speed only; each production option has its own supply forecast"},
            {"raw_per_turn", Cargo_GetRawConsumptionRate(unit->GetUnitType(), 1)},
            {"power_needed", Cargo_GetPowerConsumptionRate(unit->GetUnitType())},
            {"workers_needed", Cargo_GetLifeConsumptionRate(unit->GetUnitType())},
            {"can_run_next_turn_without_reallocating",
             balance.raw >= 0 && balance.fuel >= 0 && balance.gold >= 0 && balance.power >= 0 && balance.life >= 0},
            {"balance_after_generator_switching",
             {{"raw", balance.raw},
              {"fuel", balance.fuel},
              {"gold", balance.gold},
              {"power", balance.power},
              {"workers", balance.life}}}};
    }

    state["buildings"] = buildings;
    state["units"] = units;

    state["explored_cells"] = m_explored_cells;
    state["map_cells"] = ResourceManager_MapSize.x * ResourceManager_MapSize.y;
    state["enemies_seen"] = enemies_seen;
    state["units_lost"] = m_units_lost;

    // construction and production: what limits the next Eco-sphere now, and the one after in about 10 turns
    if (!is_military) {
        const EconomyOutlook outlook = GetEconomyOutlook();

        state["economy"] = {{"next_eco_sphere_limited_by", outlook.now.limit},
                            {"why", outlook.now.why},
                            {"in_about_10_turns_the_one_after_limited_by", outlook.later.limit},
                            {"why_then", outlook.later.why}};
    }

    return state;
}

bool JevAi::Ask(UnitInfo* unit, const char* instructions) {
    json criteria;
    json scores;

    json options = json::object();

    for (const auto& option : m_options) {
        criteria[option.key] = option.facts;
        scores[option.key] = option.score;
        options[option.key] = option.data;
    }

    json request;

    request["id"] = ++m_request_id;
    request["team"] = GetTeamName();
    request["state"] = GetState(unit);
    request["questions"] = {{m_question, {{"type", "choice"}, {"instructions", instructions}, {"criteria", criteria}}}};
    request["mock_scores"] = scores;
    // for the bridge's prompt templates: the same options as data
    request["options"] = options;

    ++m_turn_questions;

    return m_bridge.Send(request.dump());
}

void JevAi::StartBuilding(UnitInfo* builder, ResourceID unit_type, Point site, int32_t build_rate) {
    build_rate = build_rate > 0 ? build_rate : 1;
    if (!(builder->flags & STATIONARY)) {
        int32_t turns;
        const int32_t cost = builder->GetTurnsToBuild(unit_type, build_rate, &turns);
        if (cost > builder->storage) {
            SDL_Log("Jev %s: %s cannot start %s: needs %d materials, carries %d.", GetTeamName(),
                    JevAi_GetUnitName(builder).c_str(), JevAi_GetTypeName(unit_type).c_str(), cost, builder->storage);
            return;
        }
    }
    // same sequence as the classic TaskCreateBuilding and TaskCreateUnit
    SmartObjectArray<ResourceID> build_list = builder->GetBuildList();

    build_list.Clear();
    build_list.PushBack(&unit_type);

    // Execute the advertised row, including normal speed when the builder happens to carry a full cargo.
    builder->SetBuildRate(build_rate);

    builder->move_to_grid_x = site.x;
    builder->move_to_grid_y = site.y;
    builder->path = nullptr;

    if (Remote_IsNetworkGame) {
        Remote_SendNetPacket_38(builder);
    }

    builder->BuildOrder();

    ++m_turn_builds;
}

void JevAi::WalkToSite(ResourceID unit_type, Point site, int32_t build_rate) {
    m_last_action = Action::BUILD;
    m_pending_build = {"", Action::BUILD, site, unit_type, nullptr, "", 0};
    m_pending_build.build_rate = build_rate;
    m_has_pending_build = true;
    m_move_start = Point(m_unit->grid_x, m_unit->grid_y);
    m_unit->move_to_grid_x = site.x;
    m_unit->move_to_grid_y = site.y;

    UnitsManager_SetNewOrder(&*m_unit, ORDER_MOVE, ORDER_STATE_INIT);

    StartWait();
    m_state = State::WAIT_FOR_UNIT;
}

bool JevAi::ContinueToSite() {
    // sites belong to builders; ids are the engine's unique ids, not the per type numbers in unit names
    if (!JevAi_IsBuilder(m_unit->GetUnitType())) {
        return false;
    }

    auto entry = std::find_if(m_sites.begin(), m_sites.end(),
                              [this](const Site& item) { return item.unit_id == m_unit->GetId(); });

    if (entry == m_sites.end()) {
        return false;
    }

    Site site = *entry;
    const int32_t size = JevAi_GetSize(site.unit_type);
    const bool on_site = m_unit->grid_x >= site.site.x && m_unit->grid_x < site.site.x + size &&
                         m_unit->grid_y >= site.site.y && m_unit->grid_y < site.site.y + size;

    m_sites.erase(entry);

    const bool site_free = JevAi_IsSiteFree(m_team, site.unit_type, site.site, &*m_unit);
    // a walk that makes progress goes on up to twice the estimate; one that does not come closer for 2 turns ends:
    // the builder is walled in or has no way there (jb17-long200: 13 walks given up on world 0 by Engineers 6 cells
    // from their sites, 14 on world 9 by a Constructor that could not move)
    const int32_t distance = JevAi_GetDistance(Point(m_unit->grid_x, m_unit->grid_y), site.site);

    if (!on_site && site.last_distance >= 0 && distance >= site.last_distance) {
        ++site.stalled_turns;

    } else {
        site.stalled_turns = 0;
    }

    site.last_distance = distance;

    const bool stalled = !on_site && site.stalled_turns >= 2;
    const bool too_long = !on_site && GameManager_TurnCounter - site.turn > 2 * site.walk_turns;

    if (!site_free || stalled || too_long) {
        // why, for the loop's failure review (jb17c-120: 7 mine sites given up on world 0, 3 Heavy Vehicle Plant
        // sites on world 9, the Constructors' turns lost to Eco-spheres)
        std::string blocker;

        for (int32_t dx = 0; dx < JevAi_GetSize(site.unit_type) && blocker.empty(); ++dx) {
            for (int32_t dy = 0; dy < JevAi_GetSize(site.unit_type) && blocker.empty(); ++dy) {
                for (auto* list : {&UnitsManager_MobileLandSeaUnits, &UnitsManager_StationaryUnits}) {
                    for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
                        if ((*it).hits > 0 && it->Get() != &*m_unit && (*it).grid_x == site.site.x + dx &&
                            (*it).grid_y == site.site.y + dy) {
                            blocker = std::string((*it).team == m_team ? "own " : "enemy ") + JevAi_GetUnitName(it->Get());
                            break;
                        }
                    }
                }
            }
        }

        // walled in: no cell around the builder is free (buildings, not units)
        bool walled_in = true;

        for (const Point cell : JevAi_GetOutline(Point(m_unit->grid_x, m_unit->grid_y), 1)) {
            walled_in = walled_in && !(JevAi_IsInsideMap(cell) && JevAi_IsOpenCell(m_team, cell));
        }

        std::string reason;

        if (!site_free) {
            reason = "the site is taken" + (blocker.empty() ? std::string() : " by " + blocker);

        } else if (stalled) {
            reason = std::string("it has not come closer for 2 turns, ") + std::to_string(distance) + " cells away" +
                     (walled_in ? ", it is walled in" : "");

        } else {
            reason = "the walk took more than " + std::to_string(2 * site.walk_turns) + " turns";
        }

        SDL_Log("Jev %s: %s gives up the %s site at %s: %s.", GetTeamName(), JevAi_GetUnitName(&*m_unit).c_str(),
                JevAi_GetTypeName(site.unit_type).c_str(), JevAi_FormatPoint(site.site).c_str(), reason.c_str());

        m_given_up_sites.push_back({site.site, GameManager_TurnCounter});

        return false;
    }

    if (on_site) {
        StartBuilding(&*m_unit, site.unit_type, site.site, site.build_rate);
        FinishUnit();

    } else {
        m_sites.push_back(site);

        WalkToSite(site.unit_type, site.site, site.build_rate);
    }

    return true;
}

void JevAi::Apply(const std::string& answer) {
    std::string choice;
    std::string model = "?";
    double confidence = 0.0;

    try {
        const json reply = json::parse(answer);

        if (reply.value("id", 0) != m_request_id) {
            SDL_Log("Jev %s: ignoring an answer to an old question.", GetTeamName());

            return;
        }

        if (reply.contains("error")) {
            SDL_Log("Jev %s: bridge error: %s", GetTeamName(), reply["error"].dump().c_str());

        } else {
            choice = reply.value("choice", "");
            model = reply.value("model", "?");
            confidence = reply.value("confidence", 0.0);
        }

    } catch (const json::exception& exception) {
        SDL_Log("Jev %s: unreadable answer: %s", GetTeamName(), exception.what());
    }

    auto option =
        std::find_if(m_options.begin(), m_options.end(), [&choice](const Option& item) { return item.key == choice; });

    if (option == m_options.end()) {
        // the last option is always stay or nothing
        option = m_options.end() - 1;
    }

    if (m_question == "command") {
        SDL_Log("Jev %s: commander chose %s (%s), model %s, confidence %.2f.", GetTeamName(), option->key.c_str(),
                option->facts.c_str(), model.c_str(), confidence);

        ApplyCommand(*option);
        m_state = State::SELECT;

        return;
    }

    SDL_Log("Jev %s: %s at %s chose %s (%s), model %s, confidence %.2f.", GetTeamName(),
            JevAi_GetUnitName(&*m_unit).c_str(), JevAi_FormatPoint(Point(m_unit->grid_x, m_unit->grid_y)).c_str(),
            option->key.c_str(), option->facts.c_str(), model.c_str(), confidence);

    m_last_action = option->action;

    if (m_question == "production") {
        if (option->action == Action::STAY) {
            m_idle_factories[m_unit->GetId()] = m_factory_signature;

        } else {
            m_idle_factories.erase(m_unit->GetId());
        }
    }

    if (m_question == "construction") {
        if (option->action == Action::STAY) {
            m_idle_builders[m_unit->GetId()] = m_builder_signature;

        } else {
            m_idle_builders.erase(m_unit->GetId());
        }
    }

    switch (option->action) {
        case Action::COMMAND:
        case Action::STAY: {
            FinishUnit();
        } break;

        case Action::PRODUCE: {
            BalanceEconomy();
            StartBuilding(&*m_unit, option->unit_type, Point(0, 0), option->build_rate);

            StartWait();
            m_state = State::WAIT_FOR_UNIT;
        } break;

        case Action::BUILD: {
            const int32_t size = JevAi_GetSize(option->unit_type);

            m_turn_ordered.push_back(option->unit_type);

            // a mine away from the base, or a building across a lane: remember the connectors it needs
            if (option->unit_type == MININGST && !TouchesBase(MININGST, option->destination)) {
                Link link{option->destination, {}, MININGST};

                if (FindConnectorPath(option->destination, 2, link.connectors, GetMineLinkLength(option->destination))) {
                    m_links.push_back(link);

                    SDL_Log("Jev %s: the Mining Station at %s needs %d connectors.", GetTeamName(),
                            JevAi_FormatPoint(option->destination).c_str(),
                            static_cast<int32_t>(link.connectors.size()));
                }

            } else if (option->unit_type != MININGST) {
                Link link{option->destination, {}, option->unit_type};

                if (CountConnectorsToBase(option->unit_type, option->destination, &link.connectors) > 0) {
                    m_links.push_back(link);

                    SDL_Log("Jev %s: the %s at %s is across a lane, it needs %d connectors.", GetTeamName(),
                            JevAi_GetTypeName(option->unit_type).c_str(), JevAi_FormatPoint(option->destination).c_str(),
                            static_cast<int32_t>(link.connectors.size()));
                }
            }

            if (m_unit->grid_x >= option->destination.x && m_unit->grid_x < option->destination.x + size &&
                m_unit->grid_y >= option->destination.y && m_unit->grid_y < option->destination.y + size) {
                StartBuilding(&*m_unit, option->unit_type, option->destination, option->build_rate);
                FinishUnit();

            } else {
                const int32_t walk_turns =
                    JevAi_GetDistance(Point(m_unit->grid_x, m_unit->grid_y), option->destination) /
                        std::max<int32_t>(1, m_unit->GetBaseValues()->GetAttribute(ATTRIB_SPEED)) +
                    JevAi_SiteWalkTurns;

                m_sites.push_back({m_unit->GetId(), option->unit_type, option->destination, GameManager_TurnCounter,
                                   walk_turns, option->build_rate,
                                   JevAi_GetDistance(Point(m_unit->grid_x, m_unit->grid_y), option->destination), 0});

                WalkToSite(option->unit_type, option->destination, option->build_rate);
            }
        } break;

        case Action::REFILL: {
            // the classic TaskGetMaterials sequence
            UnitInfo* source = &*option->target;
            Cargo materials;
            Cargo capacity;

            source->GetComplex()->GetCargoInfo(materials, capacity);

            source->transfer_cargo = std::min<int32_t>(
                m_unit->GetBaseValues()->GetAttribute(ATTRIB_STORAGE) - m_unit->storage, materials.raw);
            m_refill_before = m_unit->storage;
            source->SetParent(&*m_unit);

            UnitsManager_SetNewOrder(source, ORDER_TRANSFER, ORDER_STATE_INIT);

            m_refill_source = source;

            StartWait();
            m_state = State::WAIT_FOR_UNIT;
        } break;

        case Action::ATTACK: {
            m_move_start = Point(m_unit->grid_x, m_unit->grid_y);

            // a computer team's attack in the firing state is cancelled when the target is out of range: out of range,
            // request the approach path first; it stops within weapon range and then fires as a classic attack does
            m_unit->SetEnemy(&*option->target);
            m_unit->path = nullptr;
            m_unit->move_to_grid_x = option->target->grid_x;
            m_unit->move_to_grid_y = option->target->grid_y;

            const bool in_range = Access_IsWithinAttackRange(&*m_unit, option->target->grid_x, option->target->grid_y,
                                                             m_unit->GetBaseValues()->GetAttribute(ATTRIB_RANGE));

            // out of range, a plain move to the firing cell first, then the shot from there: the engine's approach
            // path for a computer team's attack could leave the unit waiting until the 30 second unit timeout, and
            // Jev chose the same attack again, up to 6 times a turn (m-b4-w0, j7: 4 such turns a game on world 0)
            if (!in_range && option->approach && option->fire_cell != Point(m_unit->grid_x, m_unit->grid_y)) {
                m_pending_attack = option->target;
                m_last_action = Action::MOVE;
                m_unit->SetEnemy(nullptr);
                m_unit->move_to_grid_x = option->fire_cell.x;
                m_unit->move_to_grid_y = option->fire_cell.y;

                UnitsManager_SetNewOrder(&*m_unit, ORDER_MOVE, ORDER_STATE_INIT);

                ++m_turn_moves;
                StartWait();
                m_state = State::WAIT_FOR_UNIT;
                break;
            }

            UnitsManager_SetNewOrder(&*m_unit, ORDER_MOVE_TO_ATTACK,
                                     in_range ? ORDER_STATE_EXECUTING_ORDER : ORDER_STATE_MOVE_INIT);

            ++m_turn_attacks;
            StartWait();
            m_state = State::WAIT_FOR_UNIT;
        } break;

        case Action::MOVE: {
            m_scripted = option->data.value("action", "") == "hold";

            if (option->data.value("action", "") == "picket") {
                const uint32_t id = m_unit->GetId();

                m_pickets.erase(std::remove_if(m_pickets.begin(), m_pickets.end(),
                                               [id](const auto& picket) { return picket.first == id; }),
                                m_pickets.end());
                m_pickets.push_back({id, option->destination});
            }

            m_move_start = Point(m_unit->grid_x, m_unit->grid_y);
            m_unit->move_to_grid_x = option->destination.x;
            m_unit->move_to_grid_y = option->destination.y;

            UnitsManager_SetNewOrder(&*m_unit, ORDER_MOVE, ORDER_STATE_INIT);

            ++m_turn_moves;
            StartWait();
            m_state = State::WAIT_FOR_UNIT;
        } break;
    }
}

void JevAi::FinishUnit() {
    if (m_unit) {
        m_units.erase(std::remove(m_units.begin(), m_units.end(), m_unit), m_units.end());
        m_handled.push_back(m_unit);
        m_unit = nullptr;
    }

    m_unit_picks = 0;
    m_has_pending_build = false;
    m_pending_attack = nullptr;
    // the next unit starts without the last one's action (j7-groups4, j8: a Constructor walking to its site after an
    // Engineer's refill took the refill's ending for its own and looped until the turn timed out, 5 games of 8)
    m_last_action = Action::STAY;
    m_state = State::SELECT;
}

void JevAi::BeginTurn() {
    // a new game; the controllers outlive games
    if (GameManager_TurnCounter <= m_last_turn) {
        m_explored.clear();
        m_explored_cells = 0;
        m_units_lost = 0;
        m_lost_by_type.clear();
        m_given_up_sites.clear();
        m_unexplained_scout_losses.clear();
        m_scout_losses.clear();
        m_builder_losses.clear();
        m_survey_losses.clear();
        m_surveyor_hits.clear();
        m_threat_hits.clear();
        m_charge = GroupCharge{};
        m_survey_claims.clear();
        m_survey_attempts.clear();
        m_survey_attempt_turns.clear();
        m_survey_trail.clear();
        m_survey_center = Point(-1, -1);
        m_mine_first = false;
        m_mine_saving_turn = -100;
        m_enemy_long_range_seen = false;
        m_lost.clear();
        m_sites.clear();
        m_sightings.clear();
        m_attacks.clear();
        m_air_attacks.clear();
        m_air_strikes.clear();
        m_ground_strikes.clear();
        m_enemy_tank_armor = 0;
        m_enemy_plane_hits = 0;
        m_enemy_plane_armor = 0;
        m_raw_history.clear();
        m_surplus_places = 0;
        m_raw_surplus = false;
        m_surplus_turns = 0;
        m_lane_origin = Point(-1, -1);
        m_fast_factories.clear();
        m_overflow_factories.clear();
        m_threats.clear();
        m_idle_factories.clear();
        m_idle_builders.clear();
        m_enemy_army.clear();
        m_links.clear();
        m_pickets.clear();
        m_raw_full_turns = 0;
        m_raw_lost = 0;
        m_defend_size = 4;
        m_scout_size = 1;
        m_posts.clear();
        m_interceptors.clear();
        m_defend_spotter = 0;
        m_raid_spotter = 0;
        m_mine_constructor = 0;
        m_launcher_engineers.clear();
        m_mine_crew.clear();
        m_miner_saving_turn = -100;
        m_miner_saving_since = -100;
        m_defend_scanner = 0;
        m_raid_scanner = 0;
        m_raiders.clear();
        m_raid_size = 2;
        m_raid_launched = false;
        m_raiders_at_launch = 0;
        m_command_trigger.clear();
        m_last_command_turn = -100;
        m_last_command_reason.clear();
        m_enemy_seen = false;
        m_enemy_base_seen = false;
        m_enemy_air_seen = false;
        m_survey_near_done = false;
        m_command_enemy_seen = false;
        m_command_enemy_base_seen = false;
        m_command_enemy_air_seen = false;
        m_defenders_at_command = 0;
    }

    m_last_turn = GameManager_TurnCounter;
    m_turn_done_logged = false;
    m_units.clear();
    m_handled.clear();
    m_unit = nullptr;
    m_unit_picks = 0;
    m_has_pending_build = false;
    m_turn_questions = 0;
    m_turn_moves = 0;
    m_turn_failed_moves = 0;
    m_turn_builds = 0;
    m_turn_attacks = 0;
    m_defenses_fired.clear();
    DetermineResearch();
    m_turn_exit_clears = 0;
    m_turn_cleared_units.clear();
    m_turn_ordered.clear();
    m_state = State::SELECT;

    for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
         it != it_end; ++it) {
        if ((*it).team == m_team && (*it).hits > 0 && ((*it).flags & MOBILE_LAND_UNIT)) {
            m_units.push_back(SmartPointer<UnitInfo>(it->Get()));
        }
    }

    // construction first, so that military units see this turn's new sites and builders
    std::stable_partition(m_units.begin(), m_units.end(),
                          [](const auto& unit) { return JevAi_IsConstructionUnit(unit->GetUnitType()); });

    BalanceEconomy();

    // the lanes run from the main base's oldest mine, the group of buildings it grew from (the user, 2026-11-13)
    if (m_lane_origin.x < 0) {
        uint32_t oldest_id = UINT32_MAX;

        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
             ++it) {
            if ((*it).team == m_team && (*it).hits > 0 && (*it).GetUnitType() == MININGST &&
                (*it).GetOrder() != ORDER_BUILD && (*it).GetId() < oldest_id) {
                oldest_id = (*it).GetId();
                m_lane_origin = Point((*it).grid_x, (*it).grid_y);
            }
        }

        if (m_lane_origin.x >= 0) {
            SDL_Log("Jev %s: the base lanes run every %d cells from the Mining Station at %s.", GetTeamName(),
                    JevAi_LanePitch, JevAi_FormatPoint(m_lane_origin).c_str());
        }
    }

    // what limits the next Eco-sphere, and what will limit the one after in about 10 turns (the user: a diagnostic of
    // the limiting factor now and 10 turns ahead, to get ready)
    {
        const EconomyOutlook outlook = GetEconomyOutlook();
        std::string also;

        for (size_t i = 1; i < outlook.now.all.size(); ++i) {
            also += (i == 1 ? ", also " : ", ") + outlook.now.all[i];
        }

        SDL_Log("Jev %s: economy outlook: the next Eco-sphere is limited by %s (%s)%s; in about 10 turns the one after "
                "by %s (%s).",
                GetTeamName(), outlook.now.limit.c_str(), outlook.now.why.c_str(), also.c_str(),
                outlook.later.limit.c_str(), outlook.later.why.c_str());

        // raw materials piling up are the signal to build more (the user, 2026-11-14): the Defend group takes up to 4
        // more units while they do, and gives the places up again once the stock runs low
        const EconomyCounts counts = CountEconomy();

        m_raw_surplus = HasRawSurplus(counts, outlook);
        m_surplus_turns = m_raw_surplus ? m_surplus_turns + 1 : 0;

        // the cap grows with income, about one unit per 4 raw materials mined a turn (DEFENSE-LOOP-PLAN slice 5; j17-b16:
        // 27 to 46 mined a turn, 70 to 125 stored, the army at a third to a half of classic's by turn 120)
        // a high stock counts too, rising or not: at the storage cap it cannot rise (bundle 114; b108: factories idle
        // 2.2 of 5.4 on turns 141-180 while the base held 444 raw materials)
        const bool high_stock = counts.raw_stock >= 200 && outlook.now.limit != "raw";
        // and one more place per 50 stored (bundle 115; b114: the cap of about 12 cheap units sank ~150 raw materials,
        // the stock stayed at 449 on turns 141-180)
        // no cap while the store is full: what is mined into it is lost (bundle 128; h1: 56 raw materials a turn arrive beyond
        // the cap on the full-store turns 101-180, the places were at their cap on 86% of them)
        const int32_t surplus_cap = IsStoreFull(counts.raw_stock, counts.raw_capacity)
                                        ? INT32_MAX
                                        : std::max(4, counts.raw_income / 4) + (high_stock ? counts.raw_stock / 50 : 0);

        if ((m_raw_surplus || high_stock) && m_surplus_places < surplus_cap) {
            ++m_surplus_places;

            SDL_Log("Jev %s: raw materials pile up (%d stored, %d three turns ago): the Defend group takes %d more "
                    "unit%s.",
                    GetTeamName(), counts.raw_stock, m_raw_history.empty() ? 0 : m_raw_history.front(),
                    m_surplus_places, m_surplus_places == 1 ? "" : "s");

        } else if (int32_t idle_plants = CountIdleHeavyPlants();
                   idle_plants > 0 && counts.raw_stock >= JevAi_IdlePlantStock && outlook.now.limit != "raw" &&
                   GetOpenDefendPlaces() <= 0) {
            // a Heavy Vehicle Plant without work while raw materials lie in store: a place for what it can build, whatever
            // the income says (bundle 133; b129: 1.1 of 4.4 plants idle a turn, no open place for half of them)
            m_surplus_places += std::min(idle_plants, 2);

            SDL_Log("Jev %s: %d Heavy Vehicle Plants stand idle (%d stored): the Defend group takes %d more units.",
                    GetTeamName(), idle_plants, counts.raw_stock, m_surplus_places);

        } else if (!m_raw_surplus && counts.raw_stock < 20 && m_surplus_places > 0) {
            --m_surplus_places;

            SDL_Log("Jev %s: raw materials run low (%d stored): the Defend group takes %d more unit%s.",
                    GetTeamName(), counts.raw_stock, m_surplus_places, m_surplus_places == 1 ? "" : "s");
        }

        AdjustFactorySpeed(counts.raw_stock);

        m_raw_history.push_back(counts.raw_stock);

        if (m_raw_history.size() > 3) {
            m_raw_history.erase(m_raw_history.begin());
        }
    }

    RememberEnemies();
    AssignInterceptors();
    AssignRaiders();
    AssignScanners();
    SpendGold();
    UpgradeStandingUnits();
    CheckCommandTriggers();

    // posts of lost units are free again
    m_posts.erase(std::remove_if(m_posts.begin(), m_posts.end(),
                                 [this](const auto& post) {
                                     for (auto it = UnitsManager_MobileLandSeaUnits.Begin(),
                                               it_end = UnitsManager_MobileLandSeaUnits.End();
                                          it != it_end; ++it) {
                                         if ((*it).GetId() == post.first && IsDefender(it->Get())) {
                                             return false;
                                         }
                                     }

                                     return true;
                                 }),
                  m_posts.end());

    // raw materials mined while the base storage is full are lost
    if (Complex* complex = GetEconomyComplex()) {
        Cargo materials;
        Cargo capacity;
        Cargo mining;
        Cargo mining_capacity;

        complex->GetCargoInfo(materials, capacity);
        complex->GetCargoMining(mining, mining_capacity);

        if (capacity.raw > 0 && materials.raw >= capacity.raw) {
            ++m_raw_full_turns;
            m_raw_lost += mining.raw;
        }
    }

    // pickets that reached their post watch it on sentry; lost pickets are forgotten
    m_pickets.erase(
        std::remove_if(m_pickets.begin(), m_pickets.end(),
                       [this](const auto& picket) {
                           for (auto it = UnitsManager_MobileLandSeaUnits.Begin(),
                                     it_end = UnitsManager_MobileLandSeaUnits.End();
                                it != it_end; ++it) {
                               if ((*it).GetId() == picket.first && (*it).team == m_team && (*it).hits > 0) {
                                   if (JevAi_GetDistance(Point((*it).grid_x, (*it).grid_y), picket.second) <= 1 &&
                                       (*it).GetOrder() == ORDER_AWAIT) {
                                       // as the game's own sentry (units_manager.cpp): a sentry left in the init state
                                       // counts as a pending order, and the end of turn waits for it for good
                                       UnitsManager_SetNewOrder(it->Get(), ORDER_SENTRY, ORDER_STATE_EXECUTING_ORDER);
                                   }

                                   return false;
                               }
                           }

                           return true;
                       }),
        m_pickets.end());

    // a link is done when all its connectors stand; one with a connector cell a builder gave up is dropped, and found
    // again around that cell while its building stands apart from the base
    m_links.erase(std::remove_if(m_links.begin(), m_links.end(),
                                 [this](const Link& link) {
                                     return std::none_of(
                                                link.connectors.begin(), link.connectors.end(),
                                                [this](Point cell) { return JevAi_IsSiteFree(m_team, CNCT_4W, cell); }) ||
                                            std::any_of(link.connectors.begin(), link.connectors.end(),
                                                        [this](Point cell) {
                                                            return JevAi_IsSiteFree(m_team, CNCT_4W, cell) &&
                                                                   IsGivenUpSite(cell);
                                                        });
                                 }),
                  m_links.end());

    // no line to a mine that does not come: it stands, a builder walks to its site or builds it, else its link and its
    // crew are dropped (bundle 119; b117: the Constructor was lost for 47% of the sites chosen on turns 141-180)
    m_links.erase(
        std::remove_if(m_links.begin(), m_links.end(),
                       [this](const Link& link) {
                           if (link.unit_type != MININGST ||
                               std::any_of(m_sites.begin(), m_sites.end(), [&link](const Site& site) {
                                   return site.unit_type == MININGST && site.site == link.mine;
                               })) {
                               return false;
                           }

                           for (auto* list : {&UnitsManager_MobileLandSeaUnits, &UnitsManager_StationaryUnits}) {
                               for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
                                   const bool stands = (*it).GetUnitType() == MININGST &&
                                                       Point((*it).grid_x, (*it).grid_y) == link.mine;
                                   const bool builds = JevAi_IsBuilder((*it).GetUnitType()) &&
                                                       (*it).GetOrder() == ORDER_BUILD &&
                                                       (*it).GetBuildList().GetCount() > 0 &&
                                                       (*it).GetConstructedUnitType() == MININGST &&
                                                       JevAi_GetDistance(Point((*it).grid_x, (*it).grid_y), link.mine) <= 1;

                                   if ((*it).team == m_team && (*it).hits > 0 && (stands || builds)) {
                                       return false;
                                   }
                               }
                           }

                           return true;
                       }),
        m_links.end());

    // a mine standing outside the powered base has no power: lay connectors to the base; so does a building across a
    // lane, which takes or gives power, workers or storage
    if (Complex* base = GetEconomyComplex()) {
        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
             ++it) {
            const Point mine((*it).grid_x, (*it).grid_y);
            const ResourceID type = (*it).GetUnitType();

            if ((*it).team != m_team || (*it).hits == 0 || !JevAi_IsNetworked(type) ||
                (*it).GetOrder() == ORDER_BUILD || (*it).GetOrder() == ORDER_IDLE || !(*it).GetComplex() ||
                (*it).GetComplex() == base || TouchesBase(type, mine) ||
                std::any_of(m_links.begin(), m_links.end(), [mine](const Link& link) { return link.mine == mine; })) {
                continue;
            }

            Link link{mine, {}, type};

            if (type == MININGST ? FindConnectorPath(mine, 2, link.connectors, GetMineLinkLength(mine))
                                 : FindConnectorPath(mine, JevAi_GetSize(type), link.connectors, 2)) {
                SDL_Log("Jev %s: the %s at %s is not joined to the powered base, it needs %d connectors.",
                        GetTeamName(), JevAi_GetTypeName(type).c_str(), JevAi_FormatPoint(mine).c_str(),
                        static_cast<int32_t>(link.connectors.size()));

                m_links.push_back(link);
            }
        }

        // a building joined to the base along one side only is cut off when that one link falls: a second connector,
        // on a free cell that also touches another building of the base, one at a time (j12-bundle12 world 9: Ground
        // Attack Planes destroyed four lane connectors on turns 89 to 97, a Heavy Vehicle Plant and three Eco-spheres
        // lost their power)
        const auto base_unit_at = [this, base](Point cell) -> UnitInfo* {
            for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End();
                 it != it_end; ++it) {
                if ((*it).team != m_team || (*it).hits == 0 || (*it).GetComplex() != base) {
                    continue;
                }

                Rect bounds;

                (*it).GetBounds(&bounds);

                if (cell.x >= bounds.ulx && cell.x < bounds.lrx && cell.y >= bounds.uly && cell.y < bounds.lry) {
                    return it->Get();
                }
            }

            return nullptr;
        };
        const auto edge_cells = [](Point corner, int32_t size) {
            std::vector<Point> cells;

            for (int32_t i = 0; i < size; ++i) {
                cells.push_back(Point(corner.x + i, corner.y - 1));
                cells.push_back(Point(corner.x + i, corner.y + size));
                cells.push_back(Point(corner.x - 1, corner.y + i));
                cells.push_back(Point(corner.x + size, corner.y + i));
            }

            return cells;
        };

        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End();
             it != it_end && m_links.empty() && CountOwnUnits(ENGINEER) > 0; ++it) {
            const ResourceID type = (*it).GetUnitType();

            if ((*it).team != m_team || (*it).hits == 0 || (*it).GetComplex() != base || !JevAi_IsNetworked(type) ||
                type == MININGST) {
                continue;
            }

            const Point corner((*it).grid_x, (*it).grid_y);
            const int32_t size = JevAi_GetSize(type);
            std::vector<UnitInfo*> neighbors;

            for (const Point cell : edge_cells(corner, size)) {
                UnitInfo* neighbor = JevAi_IsInsideMap(cell) ? base_unit_at(cell) : nullptr;

                if (neighbor && std::find(neighbors.begin(), neighbors.end(), neighbor) == neighbors.end()) {
                    neighbors.push_back(neighbor);
                }
            }

            if (neighbors.size() != 1) {
                continue;
            }

            for (const Point cell : edge_cells(corner, size)) {
                if (!JevAi_IsInsideMap(cell) || !JevAi_IsSiteFree(m_team, CNCT_4W, cell) || IsGivenUpSite(cell) ||
                    IsFactoryExit(cell)) {
                    continue;
                }

                bool joins_other = false;

                for (const Point next : edge_cells(cell, 1)) {
                    UnitInfo* other = JevAi_IsInsideMap(next) ? base_unit_at(next) : nullptr;
                    const bool in_building =
                        next.x >= corner.x && next.x < corner.x + size && next.y >= corner.y && next.y < corner.y + size;

                    joins_other = joins_other || (other && other != neighbors.front() && !in_building);
                }

                if (joins_other) {
                    SDL_Log("Jev %s: the %s at %s is joined to the base on one side only, a second connector at %s.",
                            GetTeamName(), JevAi_GetTypeName(type).c_str(), JevAi_FormatPoint(corner).c_str(),
                            JevAi_FormatPoint(cell).c_str());

                    m_links.push_back({corner, {cell}, type});
                    break;
                }
            }
        }
    }

    std::string buildings;
    Complex* complex = GetEconomyComplex();

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        if ((*it).team == m_team && (*it).GetUnitType() != CNCT_4W && (*it).GetUnitType() != ROAD) {
            buildings += " " + JevAi_GetUnitName(it->Get()) + " (" + UnitsManager_Orders[(*it).GetOrder()] + " " +
                         std::to_string((*it).GetOrderState()) + " at " +
                         JevAi_FormatPoint(Point((*it).grid_x, (*it).grid_y)) + " complex " +
                         std::to_string((*it).GetComplex() ? (*it).GetComplex()->GetId() : -1) + ")";

            if ((*it).GetUnitType() == MININGST) {
                buildings += "[mining raw " + std::to_string((*it).raw_mining) + "/" +
                             std::to_string((*it).raw_mining_max) + " fuel " + std::to_string((*it).fuel_mining) + "/" +
                             std::to_string((*it).fuel_mining_max) + " gold " + std::to_string((*it).gold_mining) +
                             "/" + std::to_string((*it).gold_mining_max) + "]";
            }

            if (!complex) {
                complex = (*it).GetComplex();
            }
        }
    }

    if (complex) {
        Cargo materials;
        Cargo capacity;

        complex->GetCargoInfo(materials, capacity);

        buildings += "; base raw " + std::to_string(materials.raw) + " fuel " + std::to_string(materials.fuel) +
                     " gold " + std::to_string(materials.gold) + " power left " + std::to_string(complex->power);
    }

    SDL_Log("Jev %s: turn %d, %d units, buildings:%s", GetTeamName(), GameManager_TurnCounter,
            static_cast<int32_t>(m_units.size()), buildings.c_str());

    UpdateGroupCharge();

    if (GameManager_TurnCounter % 20 == 1) {
        LogMineGround();
        LogSurvey();
        SDL_Log("Jev %s: air defense: cover distance %d, %d turrets, %d free Engineers, %d buildings short of cover%s.",
                GetTeamName(), GetAirCoverDistance(), CountAntiAirTurrets(), CountFreeEngineers(nullptr),
                CountUncoveredAirTargets(), IsEarlyAirDefense() ? ", early air defense due" : "");
        LogSpotting();
    }

    if (m_enemy_air_seen && GameManager_TurnCounter % 10 == 0) {
        // the air ring (bundle 49): how far the weakest strike cells are from what an enemy plane can take
        int32_t short_targets = 0;
        int32_t targets = 0;
        const std::vector<StrikeCell> weak = GetWeakStrikeCells(&short_targets, &targets);

        SDL_Log("Jev %s: air ring: plane hits %d armor %d, a turret does %d a turn, %d turrets over each strike cell "
                "wanted; %d of %d targets short, %d weak strike cells.",
                GetTeamName(), m_enemy_plane_hits, m_enemy_plane_armor, GetTurretAirDamage(), GetAirLayersNeeded(),
                short_targets, targets, static_cast<int32_t>(weak.size()));
    }

    if (m_enemy_seen && GameManager_TurnCounter % 10 == 0) {
        SDL_Log("Jev %s: launchers: %d standing or ordered, count %d, %d dangerous gaps, %d launcher Engineers.",
                GetTeamName(), CountOwnUnits(ANTIMSSL) + CountPendingSites(ANTIMSSL), GetLongRangeDefenseTarget(),
                static_cast<int32_t>(GetLauncherGaps().size()), static_cast<int32_t>(m_launcher_engineers.size()));
    }
}

void JevAi::LogMineGround() const {
    // diagnostic: the richest mine sites near the base by the map's real resources, how far they are from the base's
    // buildings and whether the team has surveyed them, and how much land near the base is not surveyed yet
    // (j14-long200: one mine for 85 to 100 turns, the sites offered had 0 to 5 raw)
    constexpr int32_t radius = 24;
    const uint16_t surveyed_bit = UnitsManager_TeamInfo[m_team].team_units->hash_team_id;
    Point base;

    if (!GetBasePosition(base)) {
        return;
    }

    std::vector<Point> buildings;

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        if ((*it).team == m_team && (*it).hits > 0 && (*it).GetUnitType() != CNCT_4W) {
            buildings.push_back(Point((*it).grid_x, (*it).grid_y));
        }
    }

    struct Ground {
        int32_t raw;
        int32_t fuel;
        int32_t gap;
        bool surveyed;
        Point at;
    };
    std::vector<Ground> sites;
    int32_t land = 0;
    int32_t unsurveyed = 0;

    for (int32_t x = base.x - radius; x <= base.x + radius; ++x) {
        for (int32_t y = base.y - radius; y <= base.y + radius; ++y) {
            if (!JevAi_IsInsideMap(Point(x, y)) || Access_GetSurfaceType(x, y) != SURFACE_TYPE_LAND) {
                continue;
            }

            if (JevAi_GetDistance(base, Point(x, y)) <= 14) {
                ++land;
                unsurveyed += (ResourceManager_CargoMap[ResourceManager_MapSize.x * y + x] & surveyed_bit) == 0;
            }

            if (!JevAi_IsInsideMap(Point(x + 1, y + 1)) || !JevAi_IsSiteFree(m_team, MININGST, Point(x, y))) {
                continue;
            }

            int16_t raw;
            int16_t gold;
            int16_t fuel;
            int16_t known_raw;

            Survey_GetTotalResourcesInArea(x, y, 1, &raw, &gold, &fuel, true, m_team);

            if (raw < 6) {
                continue;
            }

            Survey_GetTotalResourcesInArea(x, y, 1, &known_raw, &gold, &fuel, false, m_team);

            int32_t gap = INT32_MAX;

            for (const Point building : buildings) {
                gap = std::min(gap, JevAi_GetDistance(building, Point(x, y)));
            }

            sites.push_back({raw, fuel, gap, known_raw == raw, Point(x, y)});
        }
    }

    std::sort(sites.begin(), sites.end(), [](const Ground& a, const Ground& b) {
        return a.raw != b.raw ? a.raw > b.raw : a.gap < b.gap;
    });

    std::string text;
    std::vector<Point> listed;

    for (const Ground& site : sites) {
        if (std::any_of(listed.begin(), listed.end(),
                        [&site](Point other) { return JevAi_GetDistance(other, site.at) < 3; })) {
            continue;
        }

        listed.push_back(site.at);
        text += " " + JevAi_FormatPoint(site.at) + " raw " + std::to_string(site.raw) + " fuel " +
                std::to_string(site.fuel) + " " + std::to_string(site.gap) + " cells from a building" +
                (site.surveyed ? " surveyed;" : " not surveyed;");

        if (listed.size() == 6) {
            break;
        }
    }

    SDL_Log("Jev %s: mine ground: %d of %d land cells within 14 of the base not surveyed; richest raw sites within %d:%s",
            GetTeamName(), unsurveyed, land, radius, text.c_str());
}

bool JevAi::SetupStrategy() {
    // The classic AI picks the strategy, landing site and clan and spends the starting credits; log what it bought.
    const bool result = NoneAi::SetupStrategy();

    if (result) {
        TeamMissionSupplies& supplies = UnitsManager_TeamMissionSupplies[m_team];

        // a Surveyor in place of the Scanner the classic AI bought: the next one otherwise comes out of the Light Vehicle
        // Plant around turn 45 (bundle 139; 96 seeds: the first usable raw patch found on turn 14.4 instead of 19.9, by
        // turn 25 1.32 instead of 0.93 of them; wins 77 -> 78 of 120, not shown). Priced before the clan changes
        for (uint32_t i = supplies.unit_count; i < supplies.units.GetCount(); ++i) {
            if (*supplies.units[i] == SCANNER) {
                const int32_t refund =
                    Ai_GetNormalRateBuildCost(SCANNER, m_team) - Ai_GetNormalRateBuildCost(SURVEYOR, m_team);

                if (refund >= 0 && Builder_IsBuildable(m_team, SURVEYOR)) {
                    *supplies.units[i] = SURVEYOR;
                    supplies.team_gold += refund;
                }

                break;
            }
        }

        // the 7 Knights, better defense, whatever the strategy (bundle 54): Missile Launchers +1 range and +2 attack,
        // Anti Aircraft +1 range and +2 attack (14 a hit on a 4-armor plane, two shots kill an 18-hit one), Gun Turrets
        // +4 attack +2 armor +4 hits, Radars +2 scan. Jev plays a defense ring; the classic AI's pick follows its own
        // strategy (fm51noreach-200: Clans D, E, F and H). A clan is every player's setup choice.
        ResourceManager_GetSettings()->SetNumericValue(menu_team_clan_setting[m_team], TEAM_CLAN_7_KNIGHTS);
        ResourceManager_InitClanUnitValues(m_team);

        // no Constructor bought (je30/je31/je32-200: a Constructor with raw materials costs 32 of the 50 credits,
        // the classic AI's combat unit no longer fits, and world 3's early Tanks killed both Constructors before
        // the first factory on turns 11 to 63; with the classic AI's Assault Gun or Missile Crawler they held)

        static const char* const strategy_names[AI_STRATEGY_MAX] = {
            "random", "defensive", "missiles", "air", "sea", "scout horde", "tank horde", "fast attack",
            "combined arms", "espionage"};
        const int32_t strategy = AiPlayer_Teams[m_team].GetStrategy();
        std::string loadout;
        std::string bought;

        for (uint32_t i = 0; i < supplies.units.GetCount(); ++i) {
            std::string& list = (i < supplies.unit_count) ? loadout : bought;

            list += (list.empty() ? " " : ", ") + JevAi_GetTypeName(*supplies.units[i]);

            if (*supplies.cargos[i]) {
                list += " (" + std::to_string(*supplies.cargos[i]) + " raw materials)";
            }
        }

        SDL_Log("Jev %s: setup by the classic AI: strategy %s, clan %s, credits %d, %d left; mission units:%s; bought:%s",
                GetTeamName(),
                (strategy >= 0 && strategy < AI_STRATEGY_MAX) ? strategy_names[strategy] : "unknown",
                ResourceManager_GetClanID(static_cast<TeamClanType>(UnitsManager_TeamInfo[m_team].team_clan)).c_str(),
                supplies.start_gold, supplies.team_gold, loadout.empty() ? " none" : loadout.c_str(),
                bought.empty() ? " nothing" : bought.c_str());
    }

    return result;
}

void JevAi::StartWait() {
    m_wait_start = SDL_GetTicks();
    m_wait_tick = GameStats_TickCount;
}

bool JevAi::StepBack(UnitInfo* unit) {
    // the cell with the least danger in reach, the nearest of them; only when it lowers the danger
    const Point here(unit->grid_x, unit->grid_y);
    const int32_t danger = GetDanger(unit, here, nullptr);

    if (unit->speed == 0 || (unit->flags & STATIONARY) || danger == 0 || unit->GetUnitType() == SCANNER) {
        return false;
    }

    ComputeReach(unit);

    Point best = here;
    int32_t best_danger = danger;
    int32_t best_cost = INT32_MAX;

    for (int32_t x = here.x - unit->speed; x <= here.x + unit->speed; ++x) {
        for (int32_t y = here.y - unit->speed; y <= here.y + unit->speed; ++y) {
            const Point cell(x, y);
            const int32_t cost = JevAi_IsInsideMap(cell) ? GetReachCost(cell) : -1;

            if (cost <= 0 || cost > unit->speed || IsFactoryExit(cell) ||
                !Access_IsAccessible(unit->GetUnitType(), m_team, x, y, AccessModifier_SameClassBlocks)) {
                continue;
            }

            const int32_t cell_danger = GetDanger(unit, cell, nullptr);

            if (cell_danger < best_danger || (cell_danger == best_danger && cell != here && cost < best_cost && best != here)) {
                best = cell;
                best_danger = cell_danger;
                best_cost = cost;
            }
        }
    }

    if (best == here) {
        return false;
    }

    SDL_Log("Jev %s: %s at %s steps back to %s after firing, danger %d to %d.", GetTeamName(), JevAi_GetUnitName(unit).c_str(),
            JevAi_FormatPoint(here).c_str(), JevAi_FormatPoint(best).c_str(), danger, best_danger);

    unit->SetEnemy(nullptr);
    unit->path = nullptr;
    unit->move_to_grid_x = best.x;
    unit->move_to_grid_y = best.y;

    UnitsManager_SetNewOrder(unit, ORDER_MOVE, ORDER_STATE_INIT);

    m_scripted = true;
    m_last_action = Action::MOVE;
    m_move_start = here;
    ++m_turn_moves;
    StartWait();

    return true;
}

bool JevAi::HasUnitTimedOut() const {
    // counted time (test games): ticks, so a game does not depend on the machine's load
    return TickTimer_IsCounted() ? GameStats_TickCount - m_wait_tick >= 4800
                                 : SDL_GetTicks() - m_wait_start >= JevAi_UnitTimeout;
}

bool JevAi::CheckEndTurn() {
    if (UnitsManager_TeamInfo[m_team].finished_turn || !GameManager_IsActiveTurn(m_team)) {
        return false;
    }

    switch (m_state) {
        case State::WAIT_FOR_ANSWER: {
            std::string answer;

            bool answered = m_bridge.Poll(answer);

            // counted time (test games): the answer is awaited in this tick, so the number of ticks a question takes does not
            // depend on how fast the answer server is
            while (!answered && TickTimer_IsCounted() && SDL_GetTicks() - m_wait_start <= JevAi_AnswerTimeout) {
                SDL_Delay(1);

                answered = m_bridge.Poll(answer);
            }

            if (answered) {
                Apply(answer);

                return true;
            }

            if (SDL_GetTicks() - m_wait_start > JevAi_AnswerTimeout) {
                SDL_Log("Jev %s: no answer within %u ms, the unit stays.", GetTeamName(),
                        static_cast<uint32_t>(JevAi_AnswerTimeout));

                m_bridge.Close();
                FinishUnit();
            }

            return false;
        }

        case State::WAIT_FOR_UNIT: {
            if (!m_unit || m_unit->hits == 0) {
                FinishUnit();

                return false;
            }

            if (m_last_action == Action::REFILL) {
                if (m_refill_source && m_refill_source->GetOrder() == ORDER_TRANSFER &&
                    !HasUnitTimedOut()) {
                    return false;
                }

                SDL_Log("Jev %s: %s now carries %d raw materials.", GetTeamName(), JevAi_GetUnitName(&*m_unit).c_str(),
                        m_unit->storage);

                m_refill_source = nullptr;

                // a support unit's refill was the controller's own: no question after it; a refill that brought
                // nothing ends the unit's turn (m-b4-w0: a Constructor refilled 30 times at 36 raw materials)
                if (m_scripted || m_unit->storage <= m_refill_before) {
                    m_scripted = false;
                    FinishUnit();

                } else {
                    m_state = State::SELECT;
                }

                return false;
            }

            if (m_last_action == Action::PRODUCE) {
                if (m_unit->GetOrder() == ORDER_BUILD && m_unit->GetOrderState() == ORDER_STATE_INIT &&
                    !HasUnitTimedOut()) {
                    return false;
                }

                // as for a human player: rebalance mining and power so that the new production keeps running
                if (m_unit->GetComplex()) {
                    ProductionManager_OptimizeProduction(m_team, m_unit->GetComplex(), &*m_unit, false);
                }

                SDL_Log("Jev %s: %s is %s, base balance raw %d fuel %d power %d.", GetTeamName(),
                        JevAi_GetUnitName(&*m_unit).c_str(), UnitsManager_Orders[m_unit->GetOrder()],
                        m_unit->GetComplex() ? m_unit->GetComplex()->material : 0,
                        m_unit->GetComplex() ? m_unit->GetComplex()->fuel : 0,
                        m_unit->GetComplex() ? m_unit->GetComplex()->power : 0);

                FinishUnit();

                return false;
            }

            const bool is_idle = (Task_IsReadyToTakeOrders(&*m_unit) || (m_unit->flags & STATIONARY)) &&
                                 m_unit->GetOrder() != ORDER_ACTIVATE && !UnitsManager_CombatEffectsActive;

            // a unit that fired its last shot keeps its attack order while the target lives, for the next turn: nothing
            // ends the order this turn, so the attack is over (435 of 7490 of b121's turns took 29 seconds or more)
            const bool is_attack_over = m_unit->GetOrder() == ORDER_MOVE_TO_ATTACK &&
                                        m_unit->GetOrderState() == ORDER_STATE_EXECUTING_ORDER &&
                                        (m_unit->shots == 0 || m_unit->ammo == 0) && !m_unit->delayed_reaction &&
                                        !UnitsManager_CombatEffectsActive;

            if (!is_idle && !is_attack_over && !HasUnitTimedOut()) {
                return false;
            }

            // its movement left over takes it out of the reach of what it fired at (bundle 127; h1: 46% of the attacks that
            // end like this have some left, 17% a cell with less danger)
            if (is_attack_over && StepBack(&*m_unit)) {
                return false;
            }

            if (m_has_pending_build) {
                const int32_t size = JevAi_GetSize(m_pending_build.unit_type);
                const Point site = m_pending_build.destination;

                if (is_idle && m_unit->grid_x >= site.x && m_unit->grid_x < site.x + size && m_unit->grid_y >= site.y &&
                    m_unit->grid_y < site.y + size &&
                    JevAi_IsSiteFree(m_team, m_pending_build.unit_type, site, &*m_unit)) {
                    const uint32_t unit_id = m_unit->GetId();

                    m_sites.erase(std::remove_if(m_sites.begin(), m_sites.end(),
                                                 [unit_id](const Site& item) { return item.unit_id == unit_id; }),
                                  m_sites.end());

                    StartBuilding(&*m_unit, m_pending_build.unit_type, site, m_pending_build.build_rate);

                } else {
                    // moves can wait for a path or for a unit in the way; keep going next turn
                    SDL_Log("Jev %s: %s is on its way to the %s site, %d cells left.", GetTeamName(),
                            JevAi_GetUnitName(&*m_unit).c_str(), JevAi_GetTypeName(m_pending_build.unit_type).c_str(),
                            JevAi_GetDistance(Point(m_unit->grid_x, m_unit->grid_y), m_pending_build.destination));
                }

                FinishUnit();

                return false;
            }

            if (m_unit->flags & STATIONARY || m_unit->GetOrder() == ORDER_BUILD ||
                !(m_unit->flags & MOBILE_LAND_UNIT)) {
                // a release finished
                m_unit = nullptr;
                m_state = State::SELECT;

                return false;
            }

            if (m_last_action == Action::MOVE && Point(m_unit->grid_x, m_unit->grid_y) == m_move_start) {
                ++m_turn_failed_moves;

                SDL_Log("Jev %s: %s did not move.", GetTeamName(), JevAi_GetUnitName(&*m_unit).c_str());
            }

            // the move to a firing cell ended: fire when in range, else the attack is over for this turn
            if (m_pending_attack) {
                SmartPointer<UnitInfo> target = m_pending_attack;

                m_pending_attack = nullptr;

                if (is_idle && target->hits > 0 && m_unit->shots > 0 && target->IsVisibleToTeam(m_team) &&
                    Access_IsWithinAttackRange(&*m_unit, target->grid_x, target->grid_y,
                                               m_unit->GetBaseValues()->GetAttribute(ATTRIB_RANGE))) {
                    m_unit->SetEnemy(&*target);
                    m_unit->path = nullptr;
                    m_unit->move_to_grid_x = target->grid_x;
                    m_unit->move_to_grid_y = target->grid_y;
                    m_last_action = Action::ATTACK;

                    UnitsManager_SetNewOrder(&*m_unit, ORDER_MOVE_TO_ATTACK, ORDER_STATE_EXECUTING_ORDER);

                    ++m_turn_attacks;
                    StartWait();

                    return false;
                }

                SDL_Log("Jev %s: %s reached no firing position on the enemy %s.", GetTeamName(),
                        JevAi_GetUnitName(&*m_unit).c_str(), JevAi_GetUnitName(&*target).c_str());

                FinishUnit();

                return false;
            }

            if (m_scripted) {
                m_scripted = false;

                // a Surveyor that ended a side's walk with movement left goes on this turn, up to the picks limit
                // (Fable's review, 2026-11-16: about 4.3 cells a turn of its 7, the rest lost at every corner)
                if (is_idle && m_unit->GetUnitType() == SURVEYOR && m_unit->speed > 0 &&
                    m_last_action == Action::MOVE && Point(m_unit->grid_x, m_unit->grid_y) != m_move_start &&
                    ++m_unit_picks < JevAi_MaxPicksPerUnit && !m_units.empty() && m_units.front() == m_unit) {
                    m_unit = nullptr;
                    m_last_action = Action::STAY;
                    m_state = State::SELECT;

                    return false;
                }

                FinishUnit();

                return false;
            }

            if (!is_idle || m_unit->speed == 0 || m_unit_picks >= JevAi_MaxPicksPerUnit) {
                FinishUnit();

            } else {
                m_state = State::SELECT;
            }

            return false;
        }

        case State::SELECT: {
            if (UnitsManager_CombatEffectsActive) {
                return false;
            }

            if (m_turn_questions < JevAi_MaxQuestionsPerTurn) {
                if (!m_unit && !m_command_trigger.empty()) {
                    if (AskCommand()) {
                        StartWait();
                        m_state = State::WAIT_FOR_ANSWER;
                    }

                    return true;
                }

                if (!m_unit && ReleaseFinishedUnit()) {
                    return true;
                }

                if (!m_unit && FireDefenses()) {
                    return true;
                }

                if (!m_unit) {
                    UnitInfo* factory = FindIdleFactory();

                    // a factory the engine halted for lack of power or materials resumes what it was producing, as
                    // the engine itself resumes it; a new order would restart it (j9-bundle9 world 3: a Mobile Anti
                    // Aircraft ordered 7 times in 13 turns)
                    if (factory && factory->GetOrder() == ORDER_HALT_BUILDING_2 &&
                        factory->GetBuildList().GetCount() > 0) {
                        SDL_Log("Jev %s: %s resumes its %s.", GetTeamName(), JevAi_GetUnitName(factory).c_str(),
                                JevAi_GetTypeName(factory->GetConstructedUnitType()).c_str());

                        m_unit = factory;
                        factory->BuildOrder();
                        FinishUnit();

                        return true;
                    }

                    if (factory) {
                        m_unit = factory;
                        m_options.clear();
                        AddProduceOptions(factory);
                        m_question = "production";

                        // a Constructor saves up for a mine: the factory starts nothing but a Surveyor the base lacks,
                        // so the mine's raw materials are not drawn away (j16-b15-long200 world 0: the Constructors
                        // saved 215 times while both factories spent the 8 raw materials a turn; the mine waited
                        // until turn 106)
                        if (GameManager_TurnCounter - m_mine_saving_turn <= 1) {
                            const size_t before = m_options.size();

                            m_options.erase(std::remove_if(m_options.begin(), m_options.end(),
                                                           [](const Option& option) {
                                                               return option.action == Action::PRODUCE &&
                                                                      option.script != "the base has no Surveyor" &&
                                                                      option.script != "the base keeps 2 Surveyors" &&
                                                                      option.script != "the team has no Constructor";
                                                           }),
                                            m_options.end());

                            if (m_options.size() != before) {
                                SDL_Log("Jev %s: %s leaves the base's raw materials to the Constructor saving for a "
                                        "mine.",
                                        GetTeamName(), JevAi_GetTypeName(factory->GetUnitType()).c_str());
                            }

                            if (std::none_of(m_options.begin(), m_options.end(), [](const Option& option) {
                                    return option.action == Action::PRODUCE;
                                })) {
                                FinishUnit();

                                return true;
                            }
                        }

                        // once air defense is due, the fastest row the base stock pays for whole: a row it cannot
                        // pay halts the factory (j9-bundle9)
                        const auto fastest = [this, factory](const Option& chosen) {
                            Option best = chosen;
                            Cargo stock;
                            Cargo capacity;

                            if (!(m_enemy_air_seen || IsEarlyAirDefense()) || !factory->GetComplex()) {
                                return best;
                            }

                            factory->GetComplex()->GetCargoInfo(stock, capacity);

                            for (const Option& option : m_options) {
                                if (option.action == Action::PRODUCE && option.unit_type == chosen.unit_type &&
                                    option.build_rate > best.build_rate && option.data.contains("speed") &&
                                    option.data["speed"].value("cost", INT32_MAX) <= stock.raw) {
                                    best = option;
                                }
                            }

                            best.script = chosen.script;

                            return best;
                        };

                        // Engineers before Mobile Anti Aircraft: they build the turrets that cover the base
                        // (j15-b14-long200 world 0: Mobile Anti Aircraft first on turn 89, an Engineer only on
                        // turn 95, the first turret ordered on turn 99)
                        // the first two Surveyors before more Engineers once the base has two: they find the mines
                        // everything is paid from (j17-b16: the second Surveyor came on turns 44 to 60)
                        auto surveyor = std::find_if(m_options.begin(), m_options.end(), [](const Option& option) {
                            return option.script == "the base has no Surveyor" ||
                                   option.script == "the base keeps 2 Surveyors";
                        });

                        // (2026-11-16, all 54 200-turn games: one Surveyor with a lap to turn 40 on worlds 0 and 3; the
                        // second waited for a second Engineer and came on turns 58 to 62): one Engineer is enough
                        if (surveyor != m_options.end() &&
                            (surveyor->script == "the base has no Surveyor" || CountOwnUnits(ENGINEER) >= 1)) {
                            const Option chosen = *surveyor;

                            ApplyScripted(chosen, chosen.script.c_str());

                            return true;
                        }

                        auto engineers = std::find_if(m_options.begin(), m_options.end(), [](const Option& option) {
                            return option.script == "the base needs Engineers";
                        });

                        if (engineers != m_options.end()) {
                            const Option chosen = fastest(*engineers);

                            ApplyScripted(chosen, chosen.script.c_str());

                            return true;
                        }

                        // air defense once enemy aircraft are seen, without a question
                        auto flak = std::find_if(m_options.begin(), m_options.end(), [](const Option& option) {
                            return option.action == Action::PRODUCE && option.unit_type == SP_FLAK;
                        });

                        if (flak != m_options.end()) {
                            const Option chosen = fastest(*flak);

                            ApplyScripted(chosen, "enemy aircraft were seen");

                            return true;
                        }

                        // a new Surveyor before the other scripted products: it finds the mines everything else
                        // is paid from (j14-long200)
                        auto scripted = std::find_if(m_options.begin(), m_options.end(), [](const Option& option) {
                            return option.script == "the team has no Constructor" ||
                                   option.script == "the team has only one Constructor" ||
                                   option.script == "the mine Constructor leaves one builder for the rest";
                        });

                        if (scripted == m_options.end()) {
                            scripted = std::find_if(m_options.begin(), m_options.end(), [](const Option& option) {
                                return option.script == "the base has no Surveyor" ||
                                       option.script == "the base keeps 2 Surveyors";
                            });
                        }

                        // the long range spotter before more long range units: without it they fire only at what
                        // the team happens to see (the user, 2026-11-15)
                        if (scripted == m_options.end()) {
                            scripted = std::find_if(m_options.begin(), m_options.end(), [](const Option& option) {
                                return option.script == "the long range units need a spotter that sees as far as "
                                                        "they fire";
                            });
                        }

                        // a third or fourth Surveyor only when nothing else is scripted
                        if (scripted == m_options.end()) {
                            scripted = std::find_if(m_options.begin(), m_options.end(), [](const Option& option) {
                                return !option.script.empty() &&
                                       option.script != "raw materials pile up: another Surveyor";
                            });
                        }

                        if (scripted == m_options.end()) {
                            scripted = std::find_if(m_options.begin(), m_options.end(),
                                                    [](const Option& option) { return !option.script.empty(); });
                        }

                        if (scripted != m_options.end()) {
                            const Option chosen = *scripted;

                            ApplyScripted(chosen, chosen.script.c_str());

                            return true;
                        }

                        // after "produce nothing" a factory is asked again only when its choices change: other unit
                        // types offered, or the base storage filling up (j5/j6: 85% of factory questions were
                        // nothing, 78% the same answer as before)
                        Cargo stock;
                        Cargo capacity;
                        std::string signature;

                        if (factory->GetComplex()) {
                            factory->GetComplex()->GetCargoInfo(stock, capacity);
                        }

                        for (const auto& option : m_options) {
                            const std::string type = option.data.value("type", "");

                            if (!type.empty() && signature.find("|" + type + "|") == std::string::npos) {
                                signature += "|" + type + "|";
                            }
                        }

                        signature += (capacity.raw > 0 && stock.raw * 5 >= capacity.raw * 4) ? "full" : "";
                        signature += CountOwnUnits(CONSTRCT) < 2 ? "|few constructors" : "";
                        signature += CountOwnUnits(ENGINEER) < 2 ? "|few engineers" : "";
                        m_factory_signature = signature;

                        auto idle = m_idle_factories.find(factory->GetId());

                        if (idle != m_idle_factories.end() && idle->second == signature) {
                            FinishUnit();

                            return true;
                        }

                        if (m_options.size() > 1 && Ask(factory, JevAi_FactoryInstructions)) {
                            StartWait();
                            m_state = State::WAIT_FOR_ANSWER;

                        } else {
                            FinishUnit();
                        }

                        return true;
                    }
                }

                if (!m_unit) {
                    // the next unit that can still act
                    while (!m_units.empty()) {
                        auto& unit = m_units.front();

                        // a picket on sentry is asked again only when an enemy comes in sight
                        int32_t nearest_enemy = -1;
                        Point raider;
                        const bool quiet_sentry =
                            unit->GetOrder() == ORDER_SENTRY &&
                            GetDanger(&*unit, Point(unit->grid_x, unit->grid_y), &nearest_enemy) == 0 &&
                            (nearest_enemy < 0 || nearest_enemy > unit->GetBaseValues()->GetAttribute(ATTRIB_SCAN)) &&
                            !((IsInterceptor(&*unit) || IsDefender(&*unit)) && FindRaider(&*unit, raider)) &&
                            !((IsRaider(&*unit) || unit->GetId() == m_raid_spotter) && m_raid_launched) &&
                            !IsPostStale(&*unit);

                        if (unit->hits > 0 && unit->GetUnitType() == SURVEYOR) {
                            // the ground near the base first, nearest first: the engine's own survey wandered off
                            // and left half of it unsurveyed by turn 61 (mock m-b14-ground-w3: a 15 raw deposit 4
                            // cells from the base never surveyed)
                            if (!unit->auto_survey && Task_IsReadyToTakeOrders(&*unit)) {
                                const int32_t scripted = ScriptSurveyor(&*unit);

                                if (scripted > 0) {
                                    return true;
                                }
                            }

                            if (!unit->auto_survey && Task_IsReadyToTakeOrders(&*unit) && !m_survey_near_done) {
                                m_units.erase(m_units.begin());
                                continue;
                            }

                            if (!unit->auto_survey && Task_IsReadyToTakeOrders(&*unit)) {
                                SDL_Log("Jev %s: Surveyor at %s surveys by itself.", GetTeamName(),
                                        JevAi_FormatPoint(Point(unit->grid_x, unit->grid_y)).c_str());

                                if (unit->GetOrder() == ORDER_SENTRY) {
                                    UnitsManager_SetNewOrder(&*unit, ORDER_AWAIT, ORDER_STATE_EXECUTING_ORDER);
                                }

                                unit->auto_survey = true;
                                Ai_EnableAutoSurvey(&*unit);
                            }

                            m_units.erase(m_units.begin());
                            continue;
                        }

                        if (unit->hits > 0 && Task_IsReadyToTakeOrders(&*unit) && !quiet_sentry &&
                            (unit->GetUnitType() == SCOUT || unit->GetUnitType() == SCANNER)) {
                            const int32_t scripted = unit->GetUnitType() == SCANNER ? ScriptScanner(&*unit)
                                                     : IsInterceptor(&*unit)        ? ScriptInterceptor(&*unit)
                                                     : HasScoutRole(&*unit)         ? ScriptSpotter(&*unit)
                                                                                    : ScriptScout(&*unit);

                            if (scripted > 0) {
                                return true;
                            }

                            if (scripted == 0) {
                                m_units.erase(m_units.begin());
                                continue;
                            }
                        }

                        if (unit->hits > 0 && Task_IsReadyToTakeOrders(&*unit) &&
                            (unit->GetUnitType() == REPAIR || unit->GetUnitType() == SPLYTRCK)) {
                            if (ScriptSupport(&*unit) > 0) {
                                return true;
                            }

                            m_units.erase(m_units.begin());
                            continue;
                        }

                        // air cover first, for units on sentry too: aircraft strike on the enemy's turn
                        if (unit->hits > 0 && Task_IsReadyToTakeOrders(&*unit) &&
                            (IsDefender(&*unit) || (IsRaider(&*unit) && !m_raid_launched))) {
                            const int32_t covered = TakeAirCover(&*unit);

                            if (covered > 0) {
                                return true;
                            }

                            if (covered == 0) {
                                m_units.erase(m_units.begin());
                                continue;
                            }
                        }

                        // builders between jobs take cover too, from a plane close by (jb18-120 worlds 0 and 3:
                        // Ground Attack Planes killed 7 of the 14 builders lost after turn 90); not from every plane
                        // within its range and speed, 22 cells, or they would never work
                        if (unit->hits > 0 && Task_IsReadyToTakeOrders(&*unit) &&
                            JevAi_IsBuilder(unit->GetUnitType()) && unit->GetOrder() != ORDER_BUILD &&
                            [this, &unit]() {
                                for (auto air = UnitsManager_MobileAirUnits.Begin(),
                                          air_end = UnitsManager_MobileAirUnits.End();
                                     air != air_end; ++air) {
                                    if ((*air).team != m_team && (*air).team != PLAYER_TEAM_ALIEN && (*air).hits > 0 &&
                                        (*air).IsVisibleToTeam(m_team) &&
                                        (*air).GetBaseValues()->GetAttribute(ATTRIB_ATTACK) > 0 &&
                                        JevAi_GetDistance(Point((*air).grid_x, (*air).grid_y),
                                                          Point(unit->grid_x, unit->grid_y)) <= 10) {
                                        return true;
                                    }
                                }

                                return false;
                            }() &&
                            TakeAirCover(&*unit) > 0) {
                            return true;
                        }

                        // a member of the Defend group's charge: its options are built and the charge script
                        // picks among them
                        if (unit->hits > 0 && Task_IsReadyToTakeOrders(&*unit) && IsChargeMember(&*unit) &&
                            std::find(m_handled.begin(), m_handled.end(), unit) == m_handled.end()) {
                            m_unit = unit;
                            break;
                        }

                        if (unit->hits > 0 && Task_IsReadyToTakeOrders(&*unit) && !quiet_sentry &&
                            (IsDefender(&*unit) || IsRaider(&*unit))) {
                            const int32_t scripted = IsRaider(&*unit) ? ScriptRaider(&*unit) : ScriptDefender(&*unit);

                            if (scripted > 0) {
                                return true;
                            }

                            if (scripted == 0) {
                                m_units.erase(m_units.begin());
                                continue;
                            }
                        }

                        if (unit->hits > 0 && Task_IsReadyToTakeOrders(&*unit) && !quiet_sentry &&
                            (unit->speed > 0 || JevAi_IsBuilder(unit->GetUnitType()))) {
                            m_unit = unit;
                            break;
                        }

                        m_units.erase(m_units.begin());
                    }
                }
            }

            if (!m_unit) {
                if (!m_turn_done_logged) {
                    m_turn_done_logged = true;

                    int32_t surveyed = 0;

                    for (int32_t cell = 0; cell < ResourceManager_MapSize.x * ResourceManager_MapSize.y; ++cell) {
                        surveyed += (ResourceManager_CargoMap[cell] & UnitsManager_TeamInfo[m_team].team_units->hash_team_id) != 0;
                    }

                    SDL_Log(
                        "Jev %s: turn %d done: %d questions, %d moves, %d did not move, %d builds started, %d "
                        "attacks, %d cells explored, %d cells surveyed, %d units lost.",
                        GetTeamName(), GameManager_TurnCounter, m_turn_questions, m_turn_moves, m_turn_failed_moves,
                        m_turn_builds, m_turn_attacks, m_explored_cells, surveyed, m_units_lost);
                }

                return AiController_EndTurn(m_team);
            }

            const int32_t danger_here = GetDanger(&*m_unit, Point(m_unit->grid_x, m_unit->grid_y), nullptr);

            if (ContinueToSite()) {
                return true;
            }

            const bool is_construction = JevAi_IsConstructionUnit(m_unit->GetUnitType());

            ComputeReach(&*m_unit);
            m_options.clear();

            // scripted answers below (the charger's focused fire) reach Apply() before the question line at the end:
            // with the commander's "command" still set, Apply took the answer for a commander order, no shot was
            // fired and the unit was picked again, 63,000 times in one turn (fm55-200 w3 s203 turn 80, 110,000 to
            // 230,000 log lines in 4 of 36 games; bundle 54 had 9)
            m_question = is_construction ? "construction" : "military";

            const bool defender = IsDefender(&*m_unit);

            if (!is_construction) {
                AddAttackOptions(&*m_unit);
                AddChargeOptions(&*m_unit);
                AddRepairOption(&*m_unit);
            }

            if (!defender || danger_here > 0) {
                AddMoveOptions(&*m_unit);
            }

            if (!is_construction && ScriptCharger()) {
                return true;
            }

            bool plant_topup_waits = false;

            if (JevAi_IsBuilder(m_unit->GetUnitType())) {
                AddBuildOptions(&*m_unit);
                AddRefillOptions(&*m_unit);

                // the first Heavy Vehicle Plant at the fast order: the Constructor loads to its full 60 from the base
                // first, which mines 8 a turn from turn 1 with room for 25 (20 turns -> 15, 16 -> 9 for some clans;
                // the user, 2026-11-16: "4x 15 turns needs 60 raw for a heavy plant"; je33-200: 44 to 72 raw lost by
                // turn 15 while the Constructor built at x1 from its 40); 5 turns at most
                if (m_unit->GetUnitType() == CONSTRCT && !HasOrBuilds(LANDPLT) &&
                    (GameManager_TurnCounter <= 5 || (m_mine_first && GameManager_TurnCounter <= 25)) &&
                    IsRichestConstructor(&*m_unit) &&
                    m_unit->storage < m_unit->GetBaseValues()->GetAttribute(ATTRIB_STORAGE)) {
                    m_options.erase(std::remove_if(m_options.begin(), m_options.end(),
                                                   [](const Option& option) { return option.action == Action::BUILD; }),
                                    m_options.end());

                    auto load = std::find_if(m_options.begin(), m_options.end(), [](const Option& option) {
                        return option.data.value("action", "") == "refill";
                    });

                    if (load == m_options.end()) {
                        load = std::find_if(m_options.begin(), m_options.end(), [](const Option& option) {
                            return option.data.value("action", "") == "go_refill";
                        });
                    }

                    if (load != m_options.end()) {
                        load->script = "tops up for the Heavy Vehicle Plant at the fast order";

                    } else {
                        plant_topup_waits = true;
                    }
                }

                // the second mine before the Heavy Vehicle Plant when a rich patch is already known near the base and
                // the full load pays its fast order (the user, 2026-11-03: "a second mine by turn 10"; bundle 140):
                // 5 turns and 56 raw materials; the plant is loaded for again after it
                if (m_unit->GetUnitType() == CONSTRCT && !HasOrBuilds(LANDPLT) && !m_mine_first &&
                    GameManager_TurnCounter <= 6 && IsRichestConstructor(&*m_unit) && CountOwnUnits(MININGST) <= 1 &&
                    !IsEarlyRush() && std::none_of(m_sites.begin(), m_sites.end(), [](const Site& pending) {
                        return pending.unit_type == MININGST;
                    })) {
                    Point base_center;
                    int32_t base_extent = 0;
                    const bool have_base = GetBaseCenter(base_center, base_extent) || GetBasePosition(base_center);

                    const auto mine = std::find_if(m_options.begin(), m_options.end(), [&](const Option& option) {
                        return option.action == Action::BUILD && option.unit_type == MININGST &&
                               option.build_rate == 4 && option.data.contains("resources") &&
                               option.data["resources"].value("raw", 0) >= 8 && have_base &&
                               JevAi_GetDistance(base_center, option.destination) <= base_extent + 12 &&
                               !InMobileThreatReach(&*m_unit, option.destination);
                    });

                    if (mine != m_options.end()) {
                        for (Option& option : m_options) {
                            option.script.clear();
                        }

                        mine->script = "a rich patch is known: the second mine comes before the Heavy Vehicle Plant";
                        std::rotate(m_options.begin(), mine, mine + 1);
                        m_mine_first = true;
                    }
                }

                // a Constructor saves up for a mine: Engineers take no raw materials from the base for builds of
                // their own choosing (j16-b15-long200 world 0); loads for air defense that is due still go
                if (m_unit->GetUnitType() == ENGINEER && GameManager_TurnCounter - m_mine_saving_turn <= 1 &&
                    !IsAirDefenseWanted()) {
                    m_options.erase(std::remove_if(m_options.begin(), m_options.end(),
                                                   [](const Option& option) {
                                                       const std::string action = option.data.value("action", "");

                                                       return option.script.empty() &&
                                                              (action == "refill" || action == "go_refill");
                                                   }),
                                    m_options.end());
                }
            }

            if (m_unit->GetUnitType() == SURVEYOR) {
                AddSurveyOptions(&*m_unit);
            }

            if ((m_unit->GetUnitType() == SCOUT && !HasScoutRole(&*m_unit)) || m_unit->GetUnitType() == SCANNER) {
                AddScoutOptions(&*m_unit);

            } else if ((defender || HasScoutRole(&*m_unit)) && !IsRaider(&*m_unit)) {
                AddHoldOption(&*m_unit);
            }

            m_options.push_back({"stay",
                                 Action::STAY,
                                 Point(m_unit->grid_x, m_unit->grid_y),
                                 INVALID_ID,
                                 nullptr,
                                 "stay where it is for the rest of this turn, danger " + std::to_string(danger_here),
                                 -danger_here * 10,
                                 {{"action", "stay"}, {"danger", danger_here}}});

            if (plant_topup_waits) {
                m_options.back().script = "waits for raw materials for the Heavy Vehicle Plant at the fast order";
            }

            // aircraft strike on the enemy's turn: the danger now does not show them (j12-bundle12 world 9: Assault
            // Guns chose to stay at danger 18 and were killed by Ground Attack Planes)
            if (!is_construction && IsAirThreatened(&*m_unit, Point(m_unit->grid_x, m_unit->grid_y))) {
                m_options.back().facts +=
                    ", enemy aircraft hit your units near here on the last 2 turns and you cannot shoot at them";
                m_options.back().data["air_threat"] = true;
            }
            // no "stay" under fire the unit cannot answer: nothing of its own to shoot at and an enemy that outranges
            // it fired here on the last turns, while it has somewhere to move (DEFENSE-LOOP-PLAN slice 3; j16-b15:
            // Tanks, Assault Guns and Missile Crawlers chose "stay" 204 times, many at danger 24-56)
            if (!is_construction && danger_here > 0 && InAttackerReach(&*m_unit, Point(m_unit->grid_x, m_unit->grid_y)) &&
                std::none_of(m_options.begin(), m_options.end(),
                             [](const Option& option) { return option.action == Action::ATTACK; }) &&
                std::count_if(m_options.begin(), m_options.end(),
                              [](const Option& option) { return option.action == Action::MOVE; }) > 1) {
                m_options.erase(std::remove_if(m_options.begin(), m_options.end(),
                                               [](const Option& option) { return option.action == Action::STAY; }),
                                m_options.end());
            }

            m_question = is_construction ? "construction" : "military";
            ++m_unit_picks;

            // an idle builder in reach of an armed enemy land unit in sight steps out of reach, without a question
            // (kill67 w3 s203: the Constructor that finished a Habitat stood at [71,51] and a Tank that came into
            // range killed it, 5 cells from the Gun Turret that could not reach)
            if (is_construction) {
                const Point here(m_unit->grid_x, m_unit->grid_y);
                bool in_reach = false;

                for (auto it = UnitsManager_MobileLandSeaUnits.Begin(), it_end = UnitsManager_MobileLandSeaUnits.End();
                     it != it_end && !in_reach; ++it) {
                    const int32_t reach = (*it).GetBaseValues()->GetAttribute(ATTRIB_RANGE) + 3;

                    in_reach = (*it).team != m_team && (*it).team != PLAYER_TEAM_ALIEN && (*it).hits > 0 &&
                               (*it).IsVisibleToTeam(m_team) &&
                               (*it).GetBaseValues()->GetAttribute(ATTRIB_ATTACK) > 0 &&
                               Access_IsValidAttackTargetType((*it).GetUnitType(), m_unit->GetUnitType()) &&
                               Access_GetSquaredDistance(it->Get(), here) <= reach * reach;
                }

                if (in_reach && m_unit->speed > 0) {
                    int32_t nearest_here = -1;
                    Point center;
                    int32_t extent;
                    const bool has_center = GetBaseCenter(center, extent);

                    GetDanger(&*m_unit, here, &nearest_here);

                    ComputeReach(&*m_unit);

                    Point best_cell = here;
                    int64_t best_score = INT64_MIN;
                    const int32_t speed = m_unit->speed;

                    for (int32_t direction = 0; direction < 8; ++direction) {
                        const bool diagonal = DIRECTION_OFFSETS[direction].x != 0 && DIRECTION_OFFSETS[direction].y != 0;
                        const int32_t full = diagonal ? std::max(1, speed * 2 / 3) : speed;

                        for (const int32_t steps : {std::max(1, full / 2), full}) {
                            const Point cell(here.x + DIRECTION_OFFSETS[direction].x * steps,
                                             here.y + DIRECTION_OFFSETS[direction].y * steps);
                            int32_t nearest_there = -1;

                            if (!JevAi_IsInsideMap(cell) ||
                                !Access_IsAccessible(m_unit->GetUnitType(), m_team, cell.x, cell.y,
                                                     AccessModifier_SameClassBlocks) ||
                                IsFactoryExit(cell) || GetReachCost(cell) < 0 || GetReachCost(cell) > speed ||
                                GetDanger(&*m_unit, cell, &nearest_there) > 0 || nearest_there <= nearest_here) {
                                continue;
                            }

                            const int64_t score = static_cast<int64_t>(nearest_there) * 10 -
                                                  (has_center ? JevAi_GetDistance(cell, center) : 0);

                            if (score > best_score) {
                                best_score = score;
                                best_cell = cell;
                            }
                        }
                    }

                    if (best_cell != here) {
                        m_options.push_back({"retreat", Action::MOVE, best_cell, INVALID_ID, nullptr,
                                             "step out of the reach of an armed enemy", 0,
                                             {{"action", "move"}, {"danger", 0}}});

                        const Option chosen = m_options.back();

                        ApplyScripted(chosen, "the builder leaves the reach of an armed enemy");

                        return true;
                    }
                }
            }

            // counter-battery without a question: a long range unit with an outranging enemy in range fires at it, the
            // one nearest to destruction first
            {
                const Option* battery = nullptr;

                for (const Option& option : m_options) {
                    if (option.action == Action::ATTACK && option.data.value("counter_battery", false) &&
                        option.data.value("in_range", false) &&
                        (!battery || option.data.value("hits", 0) < battery->data.value("hits", 0))) {
                        battery = &option;
                    }
                }

                if (battery) {
                    const Option chosen = *battery;

                    ApplyScripted(chosen, "counter-battery");

                    return true;
                }
            }

            // a builder that can only refill or stay refills: Jev chose the refill 357 times of 358 (j7-groups4)
            if (is_construction && std::all_of(m_options.begin(), m_options.end(), [](const Option& option) {
                    return option.action == Action::STAY || option.data.value("action", "") == "refill";
                }) && m_options.size() == 2) {
                const Option refill = m_options.front();

                ApplyScripted(refill, "only a refill");

                return true;
            }

            // a builder that chose to stay is asked again only when its choices change, as factories are (j7-groups4:
            // 200 of 1124 construction questions answered stay)
            if (is_construction) {
                std::set<std::string> kinds;

                for (const Option& option : m_options) {
                    kinds.insert(option.data.value("action", "") + ":" + option.data.value("type", "") + ":" +
                                 option.data.value("from", ""));
                }

                std::string signature = std::to_string(m_unit->storage / 10);

                for (const std::string& kind : kinds) {
                    signature += "|" + kind;
                }

                m_builder_signature = signature;

                auto idle = m_idle_builders.find(m_unit->GetId());

                if (idle != m_idle_builders.end() && idle->second == signature) {
                    FinishUnit();

                    return true;
                }
            }

            // the first armed building and the first Storage Unit before the mine's line and the power: the crew otherwise
            // lays connectors on turns 3-14 (bundle 141; 91 connector choices against 11, the first Gun Turret 4.7 turns
            // later), and the Power Generators of turn 1 take the Engineers for 4 turns while the store is full (bundle 142;
            // the Storage Unit ordered on turn 5 or 9, most raw lost on turns 4-11; the Heavy Vehicle Plant needs power
            // only when it stands, turn 19)
            if (m_unit->GetUnitType() == ENGINEER) {
                Cargo stock;
                Cargo capacity;

                if (Complex* base = GetEconomyComplex()) {
                    base->GetCargoInfo(stock, capacity);
                }

                const bool storage_due = capacity.raw > 0 && IsFirstStorageDue(capacity.raw);
                const auto first = std::find_if(m_options.begin(), m_options.end(), [storage_due](const Option& option) {
                    return option.action == Action::BUILD &&
                           (option.script == "one armed building keeps the team in the game" ||
                            (storage_due && option.unit_type == ADUMP));
                });

                if (first != m_options.end()) {
                    const Option chosen = *first;

                    ApplyScripted(chosen, chosen.script.c_str());

                    return true;
                }
            }

            // power before the Engineer's other work: short of power the Light Vehicle Plant that makes Engineers halts (bundle
            // 120; b119: 18 turns a game on turns 30-100 with the fuel for one more Power Generator, ordered on 3% of them)
            // one at a time, so that a crew is not sent away together
            if (m_unit->GetUnitType() == ENGINEER && CountPendingSites(POWGEN) == 0) {
                const auto generator = std::find_if(m_options.begin(), m_options.end(), [](const Option& option) {
                    return option.action == Action::BUILD && option.unit_type == POWGEN &&
                           option.script == "the base needs power";
                });

                if (generator != m_options.end()) {
                    const Option chosen = *generator;

                    ApplyScripted(chosen, chosen.script.c_str());

                    return true;
                }
            }

            // the crew of a new mine lays its line before any other work: it loads first when it stands next to a store
            if (const Link* line = m_unit->GetUnitType() == ENGINEER ? GetCrewLink(&*m_unit) : nullptr) {
                const auto left = static_cast<int32_t>(
                    std::count_if(line->connectors.begin(), line->connectors.end(),
                                  [this](Point cell) { return JevAi_IsSiteFree(m_team, CNCT_4W, cell); }));
                const auto find_load = [this](const char* action) {
                    return std::find_if(m_options.begin(), m_options.end(), [action](const Option& option) {
                        return option.data.value("action", "") == action;
                    });
                };
                auto chosen_option = m_options.end();

                // once planes were seen the first of a crew of two or more builds the mine's Anti Aircraft before it lays
                // connectors (the user, 2026-11-16: "engineer (one of two building connectors) builds AA"); before
                // that the line comes first (the user, 2026-12-01: "line first"; bundle 126)
                const Point mine = line->mine;
                const auto first = std::find_if(m_mine_crew.begin(), m_mine_crew.end(),
                                                [mine](const auto& item) { return item.second == mine; });
                const auto crew = std::count_if(m_mine_crew.begin(), m_mine_crew.end(),
                                                [mine](const auto& item) { return item.second == mine; });
                const std::vector<Point> uncovered = GetUncoveredRemoteMines();

                if (m_enemy_air_seen && crew >= 2 && first->first == m_unit->GetId() &&
                    std::find(uncovered.begin(), uncovered.end(), mine) != uncovered.end()) {
                    for (auto option = m_options.begin(); option != m_options.end(); ++option) {
                        if (option->action == Action::BUILD && option->unit_type == ANTIAIR &&
                            JevAi_InReach(option->destination, mine, GetAirCoverDistance()) &&
                            (chosen_option == m_options.end() ||
                             (option->destination == chosen_option->destination &&
                              option->build_rate > chosen_option->build_rate))) {
                            chosen_option = option;
                        }
                    }

                    const int32_t turret_cost =
                        BuildMenu_GetTurnsToBuild(ANTIAIR, m_team) * Cargo_GetRawConsumptionRate(ENGINEER, 1);

                    if (chosen_option == m_options.end() && m_unit->storage < turret_cost) {
                        chosen_option = find_load("refill");

                        if (chosen_option == m_options.end()) {
                            chosen_option = find_load("go_refill");
                        }
                    }

                    if (chosen_option != m_options.end()) {
                        const Option chosen = *chosen_option;

                        ApplyScripted(chosen, "the crew of a new mine builds its Anti Aircraft");

                        return true;
                    }
                }

                // only a refill that fills what the next connectors take
                const int32_t load = 2 * std::min(4, left);

                if (m_unit->storage < load) {
                    chosen_option = find_load("refill");

                    if (chosen_option != m_options.end() && m_unit->storage >= 2 &&
                        chosen_option->data.value("base_raw", 0) < load - m_unit->storage) {
                        chosen_option = m_options.end();
                    }
                }

                if (chosen_option == m_options.end()) {
                    chosen_option = std::find_if(m_options.begin(), m_options.end(), [line](const Option& option) {
                        return option.action == Action::BUILD && option.unit_type == CNCT_4W &&
                               std::find(line->connectors.begin(), line->connectors.end(), option.destination) !=
                                   line->connectors.end();
                    });
                }

                if (chosen_option == m_options.end() && m_unit->storage < 2) {
                    chosen_option = find_load("go_refill");
                }

                if (chosen_option != m_options.end()) {
                    const Option chosen = *chosen_option;

                    ApplyScripted(chosen, "the crew of a new mine lays its line");

                    return true;
                }
            }

            // the launcher Engineers: a full load first when the base stores it, then the next Missile Launcher at the
            // fastest row the load pays for: 7 turns with 40 raw materials instead of 11 with 22 (bundle 55; the user,
            // 2026-11-18: "can we use 2x and 4x")
            if (m_unit->GetUnitType() == ENGINEER && IsLongRangeDefenseWanted() && IsLauncherEngineer(&*m_unit)) {
                const int32_t capacity = m_unit->GetBaseValues()->GetAttribute(ATTRIB_STORAGE);
                auto refill = std::find_if(m_options.begin(), m_options.end(), [this, capacity](const Option& option) {
                    return option.action == Action::REFILL && option.data.value("action", "") == "refill" &&
                           option.data.value("base_raw", 0) >= capacity - m_unit->storage;
                });

                if (m_unit->storage < capacity && refill != m_options.end()) {
                    const Option chosen = *refill;

                    ApplyScripted(chosen, "a launcher Engineer fills up for a fast Missile Launcher");

                    return true;
                }

                auto launcher = m_options.end();

                for (auto option = m_options.begin(); option != m_options.end(); ++option) {
                    if (option->action == Action::BUILD && option->unit_type == ANTIMSSL &&
                        (launcher == m_options.end() ||
                         (option->destination == launcher->destination && option->build_rate > launcher->build_rate))) {
                        launcher = option;
                    }
                }

                if (launcher != m_options.end()) {
                    const Option chosen = *launcher;

                    ApplyScripted(chosen, "a launcher Engineer builds the next Missile Launcher");

                    return true;
                }
            }

            // the connectors of a cut off factory come before Radar and air defense work, for every builder (bundle 118;
            // b117 w9 s33: a Light Vehicle Plant one connector short from turn 42 to 96, the only Engineer built Radars
            // and turrets)
            if (is_construction) {
                const auto find_connector = [this](const auto& wanted) {
                    return std::find_if(m_options.begin(), m_options.end(), [this, &wanted](const Option& option) {
                        return option.action == Action::BUILD && option.unit_type == CNCT_4W &&
                               std::any_of(m_links.begin(), m_links.end(), [&option, &wanted](const Link& link) {
                                   return wanted(link) && std::find(link.connectors.begin(), link.connectors.end(),
                                                                    option.destination) != link.connectors.end();
                               });
                    });
                };
                const auto stands = [this](const Link& link) {
                    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End();
                         it != it_end; ++it) {
                        if ((*it).team == m_team && (*it).hits > 0 && (*it).GetUnitType() == link.unit_type &&
                            Point((*it).grid_x, (*it).grid_y) == link.mine) {
                            return true;
                        }
                    }

                    return false;
                };

                const auto joining = find_connector(
                    [&stands](const Link& link) { return JevAi_IsFactory(link.unit_type) && stands(link); });

                if (joining != m_options.end()) {
                    const Option chosen = *joining;

                    ApplyScripted(chosen, "a standing building waits for this connector");

                    return true;
                }
            }

            // air defense before connectors: planes destroy what the connectors join (j12-bundle12 world 9: the only
            // Engineer walked to a connector on turns 89 to 94 while Ground Attack Planes hit the base)
            // as many turrets as it takes to cover every building worth protecting, at the fastest speed the builder
            // pays for: the first plane seen is often the one that strikes (j14-long200 worlds 3 and 9)
            // before any plane is seen, two over the Eco-spheres from JevAi_EarlyAntiAirTurn on (j14/j15-long200: in 3
            // of 6 games the first plane seen struck that turn or the next)
            // the defenses' spotter before more of them: a turret sees 4 cells and fires at what the team sees (the user,
            // 2026-11-15: a spotter whose scan is at least the long range; jb17-long200 world 3: 5 Anti Aircraft, no
            // Radar, 54 plane strikes inside their range answered with 2 shots), and only once one stands to spot for
            if (JevAi_IsBuilder(m_unit->GetUnitType()) && !GetUnspottedDefenses().empty()) {
                auto radar = m_options.end();

                for (auto option = m_options.begin(); option != m_options.end(); ++option) {
                    if (option->action == Action::BUILD && option->unit_type == RADAR &&
                        option->data.contains("radar_spots_defenses") &&
                        (radar == m_options.end() ||
                         (option->destination == radar->destination && option->build_rate > radar->build_rate))) {
                        radar = option;
                    }
                }

                if (radar != m_options.end()) {
                    const Option chosen = *radar;

                    ApplyScripted(chosen, "the defenses cannot see what they can hit");

                    return true;
                }

                // an Engineer carrying too little loads up first, as for an Anti Aircraft turret
                const int32_t radar_cost =
                    BuildMenu_GetTurnsToBuild(RADAR, m_team) * Cargo_GetRawConsumptionRate(m_unit->GetUnitType(), 1);

                if (m_unit->GetUnitType() == ENGINEER && m_unit->storage < radar_cost) {
                    auto load = std::find_if(m_options.begin(), m_options.end(), [](const Option& option) {
                        return option.data.value("action", "") == "refill";
                    });

                    if (load == m_options.end()) {
                        load = std::find_if(m_options.begin(), m_options.end(), [](const Option& option) {
                            return option.data.value("action", "") == "go_refill";
                        });
                    }

                    if (load != m_options.end()) {
                        const Option chosen = *load;

                        ApplyScripted(chosen, "loads raw materials for a Radar over the defenses");

                        return true;
                    }
                }
            }

            if (JevAi_IsBuilder(m_unit->GetUnitType()) && IsAirDefenseWanted()) {
                auto turret = m_options.end();

                for (auto option = m_options.begin(); option != m_options.end(); ++option) {
                    if (option->action == Action::BUILD && option->unit_type == ANTIAIR &&
                        (turret == m_options.end() || (option->destination == turret->destination &&
                                                       option->build_rate > turret->build_rate))) {
                        turret = option;
                    }
                }

                if (turret != m_options.end()) {
                    const std::vector<Point> remote = GetUncoveredRemoteMines();
                    const Point at = turret->destination;
                    const bool for_mine = std::any_of(remote.begin(), remote.end(), [at, this](Point mine) {
                        return JevAi_InReach(at, mine, GetAirCoverDistance());
                    });

                    ApplyScripted(*turret, for_mine            ? "a remote mine needs its Anti Aircraft"
                                           : m_enemy_air_seen ? "enemy aircraft were seen"
                                                              : "air defense over the Eco-spheres before planes come");

                    return true;
                }

                // an Engineer carrying too little for a turret loads up first, at a building next to it or the
                // nearest one (j15-b14-long200: 5 to 7 turns from a turret order to a standing turret at x4 speed)
                const int32_t turret_cost =
                    BuildMenu_GetTurnsToBuild(ANTIAIR, m_team) * Cargo_GetRawConsumptionRate(m_unit->GetUnitType(), 1);

                if (m_unit->GetUnitType() == ENGINEER && m_unit->storage < turret_cost) {
                    auto load = std::find_if(m_options.begin(), m_options.end(), [](const Option& option) {
                        return option.data.value("action", "") == "refill";
                    });

                    if (load == m_options.end()) {
                        load = std::find_if(m_options.begin(), m_options.end(), [](const Option& option) {
                            return option.data.value("action", "") == "go_refill";
                        });
                    }

                    if (load != m_options.end()) {
                        const Option chosen = *load;

                        ApplyScripted(chosen, "loads raw materials for an Anti Aircraft turret");

                        return true;
                    }
                }
            }

            // the connectors a mine waits for, without a question: a mine without power mines nothing
            if (is_construction) {
                auto connector = std::find_if(m_options.begin(), m_options.end(), [](const Option& option) {
                    return option.action == Action::BUILD && option.unit_type == CNCT_4W;
                });

                if (connector != m_options.end()) {
                    const Option chosen = *connector;

                    ApplyScripted(chosen, "a building waits for this connector");

                    return true;
                }
            }

            // Missile Launchers by script, before Gun Turrets: range 11 against the enemy's Rocket Launchers and Missile
            // Crawlers (j16-b15-long200 world 3: 20 shots, 15 kills; chosen 6 times in three games, Gun Turrets and
            // Tanks were outranged)
            if (m_unit->GetUnitType() == ENGINEER && IsLongRangeDefenseWanted() &&
                !FindDefenseSites(&*m_unit, ANTIMSSL).empty()) {
                // they take the place of Gun Turrets and Artillery while wanted: the raw materials loaded for one went
                // to Gun Turrets on Jev's answers (j17-b16 world 0: 13 loads, no Missile Launcher, 2 Gun Turrets)
                m_options.erase(std::remove_if(m_options.begin(), m_options.end(),
                                               [](const Option& option) {
                                                   return option.action == Action::BUILD && option.script.empty() &&
                                                          (option.unit_type == GUNTURRT ||
                                                           option.unit_type == ARTYTRRT);
                                               }),
                                m_options.end());

                auto launcher = m_options.end();

                for (auto option = m_options.begin(); option != m_options.end(); ++option) {
                    if (option->action == Action::BUILD && option->unit_type == ANTIMSSL &&
                        (launcher == m_options.end() ||
                         (option->destination == launcher->destination && option->build_rate > launcher->build_rate))) {
                        launcher = option;
                    }
                }

                if (launcher != m_options.end()) {
                    const Option chosen = *launcher;

                    ApplyScripted(chosen, "the base needs long range defense");

                    return true;
                }

                const int32_t launcher_cost =
                    BuildMenu_GetTurnsToBuild(ANTIMSSL, m_team) * Cargo_GetRawConsumptionRate(ENGINEER, 1);

                if (m_unit->storage < launcher_cost && GameManager_TurnCounter - m_mine_saving_turn > 1) {
                    auto load = std::find_if(m_options.begin(), m_options.end(), [](const Option& option) {
                        return option.data.value("action", "") == "refill";
                    });

                    if (load == m_options.end()) {
                        load = std::find_if(m_options.begin(), m_options.end(), [](const Option& option) {
                            return option.data.value("action", "") == "go_refill";
                        });
                    }

                    if (load != m_options.end()) {
                        const Option chosen = *load;

                        ApplyScripted(chosen, "loads raw materials for a Missile Launcher");

                        return true;
                    }
                }
            }

            if (is_construction) {
                auto scripted = std::find_if(m_options.begin(), m_options.end(),
                                             [](const Option& option) { return !option.script.empty(); });

                if (scripted != m_options.end()) {
                    Option chosen = *scripted;

                    // the buildings everything waits for go up at the fastest row the builder's cargo pays for (the
                    // user, 2026-11-15: x4 for the very important ones; j18-b16 and m-b16h: 17 scripted mines, 27 fuel
                    // fixes and 10 factories, all at x1, while a Constructor's 60 raw materials build a mine in 5
                    // turns instead of 12)
                    const ResourceID type = chosen.unit_type;

                    if (chosen.action == Action::BUILD &&
                        (type == MININGST || type == POWERSTN || type == LANDPLT || type == LIGHTPLT ||
                         type == ANTIMSSL || type == ANTIAIR)) {
                        for (const Option& option : m_options) {
                            if (option.action == Action::BUILD && option.unit_type == type &&
                                option.destination == chosen.destination && option.build_rate > chosen.build_rate) {
                                const std::string script = chosen.script;

                                chosen = option;
                                chosen.script = script;
                            }
                        }
                    }

                    ApplyScripted(chosen, chosen.script.c_str());

                    return true;
                }
            }

            if (m_options.size() > 1 &&
                Ask(&*m_unit, is_construction ? JevAi_ConstructionInstructions : JevAi_MilitaryInstructions)) {
                StartWait();
                m_state = State::WAIT_FOR_ANSWER;

            } else {
                // without the bridge or without options the unit stays where it is
                FinishUnit();
            }

            return true;
        }
    }

    return false;
}

void JevAi::SetInfoMapPoint(Point point) {
    if (m_explored.size() != static_cast<size_t>(ResourceManager_MapSize.x * ResourceManager_MapSize.y)) {
        m_explored.assign(ResourceManager_MapSize.x * ResourceManager_MapSize.y, 0);
        m_explored_cells = 0;
    }

    if (JevAi_IsInsideMap(point)) {
        uint8_t& cell = m_explored[point.x * ResourceManager_MapSize.y + point.y];

        if (!cell) {
            cell = 1;
            ++m_explored_cells;
        }
    }
}

void JevAi::RemoveUnit(UnitInfo* unit) {
    // the removal notice can come more than once for the same unit
    if (unit->team == m_team && unit->hits == 0 && (unit->flags & MOBILE_LAND_UNIT) &&
        std::find(m_lost.begin(), m_lost.end(), unit->GetId()) == m_lost.end()) {
        m_lost.push_back(unit->GetId());
        ++m_units_lost;
        ++m_lost_by_type[unit->GetUnitType()];

        if (JevAi_IsBuilder(unit->GetUnitType())) {
            m_builder_losses.push_back({Point(unit->grid_x, unit->grid_y), GameManager_TurnCounter});
        }

        if (unit->GetUnitType() == SURVEYOR) {
            m_survey_losses.push_back({Point(unit->grid_x, unit->grid_y), GameManager_TurnCounter});
            m_survey_claims.erase(unit->GetId());
        }

        // a Scout lost where no visible enemy and no known defense reaches: something unseen kills there
        if (unit->GetUnitType() == SCOUT) {
            const Point at(unit->grid_x, unit->grid_y);

            m_scout_losses.push_back({at, GameManager_TurnCounter});

            bool known = std::any_of(m_sightings.begin(), m_sightings.end(), [at](const Sighting& sighting) {
                return sighting.building && sighting.range > 0 && JevAi_GetDistance(sighting.at, at) <= sighting.range + 1;
            });

            for (auto* list : {&UnitsManager_MobileLandSeaUnits, &UnitsManager_MobileAirUnits,
                               &UnitsManager_StationaryUnits}) {
                for (auto it = list->Begin(), it_end = list->End(); it != it_end && !known; ++it) {
                    const int32_t range = (*it).GetBaseValues()->GetAttribute(ATTRIB_RANGE) + 1;

                    known = (*it).team != m_team && (*it).team != PLAYER_TEAM_ALIEN && (*it).hits > 0 &&
                            (*it).IsVisibleToTeam(m_team) && (*it).GetBaseValues()->GetAttribute(ATTRIB_ATTACK) > 0 &&
                            Access_IsValidAttackTargetType((*it).GetUnitType(), SCOUT) &&
                            Access_GetSquaredDistance(it->Get(), at) <= range * range;
                }
            }

            if (!known) {
                m_unexplained_scout_losses.push_back(at);

                SDL_Log("Jev %s: the Scout was lost at %s without a known cause%s.", GetTeamName(),
                        JevAi_FormatPoint(at).c_str(),
                        IsScoutDeathZone(at) ? ": Scouts avoid the area from now on" : "");
            }
        }

        // who could have shot it: visible enemy armed units that reach this unit type from where they stand now
        std::string suspects;
        {
            const Point at(unit->grid_x, unit->grid_y);

            for (auto* list : {&UnitsManager_MobileLandSeaUnits, &UnitsManager_MobileAirUnits,
                               &UnitsManager_StationaryUnits}) {
                for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
                    const int32_t range = (*it).GetBaseValues()->GetAttribute(ATTRIB_RANGE) + 2;

                    if ((*it).team != m_team && (*it).team != PLAYER_TEAM_ALIEN && (*it).hits > 0 &&
                        (*it).IsVisibleToTeam(m_team) && (*it).GetBaseValues()->GetAttribute(ATTRIB_ATTACK) > 0 &&
                        Access_IsValidAttackTargetType((*it).GetUnitType(), unit->GetUnitType()) &&
                        Access_GetSquaredDistance(it->Get(), at) <= range * range) {
                        suspects += (suspects.empty() ? "" : ", ") + JevAi_GetUnitName(it->Get()) + " at " +
                                    JevAi_FormatPoint(Point((*it).grid_x, (*it).grid_y));
                    }
                }
            }
        }

        SDL_Log("Jev %s: lost %s at %s on turn %d; enemies in reach: %s.", GetTeamName(),
                JevAi_GetUnitName(unit).c_str(), JevAi_FormatPoint(Point(unit->grid_x, unit->grid_y)).c_str(),
                static_cast<int>(GameManager_TurnCounter), suspects.empty() ? "none seen" : suspects.c_str());
    }

    if (m_unit == unit) {
        FinishUnit();

    } else {
        m_units.erase(std::remove(m_units.begin(), m_units.end(), unit), m_units.end());
    }
}
