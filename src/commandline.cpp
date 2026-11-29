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

#include "commandline.hpp"

#include <algorithm>
#include <map>

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>

#include "aicontroller.hpp"
#include "cargo.hpp"
#include "complex.hpp"
#include "game_manager.hpp"
#include "gamestats.hpp"
#include "menu.hpp"
#include "missionmanager.hpp"
#include "resource_manager.hpp"
#include "settings.hpp"
#include "task.hpp"
#include "teamunits.hpp"
#include "units_manager.hpp"
#include "winloss.hpp"

struct CommandLine_Options {
    bool is_game{false};
    bool hidden{false};
    bool has_seed{false};
    uint32_t seed{0};
    int32_t world{0};
    int32_t opponent{OPPONENT_TYPE_AVERAGE};
    int32_t play_mode{PLAY_MODE_TURN_BASED};
    int32_t turns{100};
    int32_t team_types[PLAYER_TEAM_MAX - 1]{TEAM_TYPE_COMPUTER, TEAM_TYPE_COMPUTER, TEAM_TYPE_NONE, TEAM_TYPE_NONE};
    AiControllerType controllers[PLAYER_TEAM_MAX - 1]{AI_CONTROLLER_CLASSIC, AI_CONTROLLER_CLASSIC,
                                                      AI_CONTROLLER_CLASSIC, AI_CONTROLLER_CLASSIC};
};

static CommandLine_Options CommandLine_Values;

static const char* const CommandLine_TeamNames[PLAYER_TEAM_MAX - 1] = {"red", "green", "blue", "gray"};

static const char* const CommandLine_ControllerNames[] = {"classic", "none", "jev"};

static const char* const CommandLine_Usage =
    "Usage: max-port [options]\n"
    "Without options the game starts with the menus. With options it starts a custom game right away.\n"
    "\n"
    "  --teams LIST       player type of red, green, blue and gray: computer, player or none.\n"
    "                     Missing teams are none. Default: computer,computer\n"
    "  --controllers LIST computer player of red, green, blue and gray: classic, none (does nothing)\n"
    "                     or jev (moves its land units with the Jev decision model, see\n"
    "                     tools/jev_bridge.py). Missing teams are classic. Default: classic\n"
    "  --world N          planet, 0 to 23, in the order of the planet menu. Default: 0\n"
    "  --opponent N       computer skill, 0 (clueless) to 5 (god). Default: 2 (average)\n"
    "  --play-mode MODE   turn-based or simultaneous. Default: turn-based\n"
    "  --turns N          the game ends after N turns. Default: 100\n"
    "  --seed N           random seed for the map and the computer players. Default: the time. It does\n"
    "                     not make the game repeatable, as computer players think for a fixed time.\n"
    "  --hidden           no window and no sound.\n"
    "  --help             show this text.\n"
    "\n"
    "A command line game logs one line per turn and the final ranking to the game log. It does not\n"
    "change settings.json and does not autosave.\n";

static bool CommandLine_ParseNumber(const std::string& text, int32_t min, int32_t max, int32_t& value) {
    char* end;
    const long number = std::strtol(text.c_str(), &end, 10);

    if (text.empty() || *end != '\0' || number < min || number > max) {
        return false;
    }

    value = static_cast<int32_t>(number);

    return true;
}

static bool CommandLine_ParseTeams(const std::string& text, int32_t* team_types) {
    size_t start = 0;
    int32_t team = 0;
    int32_t active_teams = 0;

    for (; team < PLAYER_TEAM_MAX - 1 && start <= text.size(); ++team) {
        size_t end = text.find(',', start);

        if (end == std::string::npos) {
            end = text.size();
        }

        const std::string type = text.substr(start, end - start);

        if (type == "computer") {
            team_types[team] = TEAM_TYPE_COMPUTER;

        } else if (type == "player") {
            team_types[team] = TEAM_TYPE_PLAYER;

        } else if (type == "none") {
            team_types[team] = TEAM_TYPE_NONE;

        } else {
            return false;
        }

        if (team_types[team] != TEAM_TYPE_NONE) {
            ++active_teams;
        }

        start = end + 1;
    }

    if (start <= text.size()) {
        return false;
    }

    for (; team < PLAYER_TEAM_MAX - 1; ++team) {
        team_types[team] = TEAM_TYPE_NONE;
    }

    return active_teams >= 2;
}

static bool CommandLine_ParseControllers(const std::string& text, AiControllerType* controllers) {
    size_t start = 0;

    for (int32_t team = 0; team < PLAYER_TEAM_MAX - 1 && start <= text.size(); ++team) {
        size_t end = text.find(',', start);

        if (end == std::string::npos) {
            end = text.size();
        }

        const std::string name = text.substr(start, end - start);
        bool found = false;

        for (uint8_t type = AI_CONTROLLER_CLASSIC; type <= AI_CONTROLLER_JEV; ++type) {
            if (name == CommandLine_ControllerNames[type]) {
                controllers[team] = static_cast<AiControllerType>(type);
                found = true;
            }
        }

        if (!found) {
            return false;
        }

        start = end + 1;
    }

    return start > text.size();
}

int32_t CommandLine_Parse(int argc, char* argv[]) {
    auto& options = CommandLine_Values;

    for (int i = 1; i < argc; ++i) {
        const std::string option = argv[i];
        const std::string value = (i + 1 < argc) ? argv[i + 1] : "";
        bool valid = true;
        int32_t number{0};

        if (option == "--help") {
            std::fputs(CommandLine_Usage, stdout);

            return EXIT_SUCCESS;

        } else if (option == "--hidden") {
            options.hidden = true;

        } else if (option == "--teams") {
            valid = CommandLine_ParseTeams(value, options.team_types);
            ++i;

        } else if (option == "--controllers") {
            valid = CommandLine_ParseControllers(value, options.controllers);
            ++i;

        } else if (option == "--world") {
            valid = CommandLine_ParseNumber(value, 0, 23, options.world);
            ++i;

        } else if (option == "--opponent") {
            valid = CommandLine_ParseNumber(value, OPPONENT_TYPE_CLUELESS, OPPONENT_TYPE_GOD, options.opponent);
            ++i;

        } else if (option == "--play-mode") {
            if (value == "turn-based") {
                options.play_mode = PLAY_MODE_TURN_BASED;

            } else if (value == "simultaneous") {
                options.play_mode = PLAY_MODE_SIMULTANEOUS_MOVES;

            } else {
                valid = false;
            }

            ++i;

        } else if (option == "--turns") {
            valid = CommandLine_ParseNumber(value, 1, 9999, options.turns);
            ++i;

        } else if (option == "--seed") {
            valid = CommandLine_ParseNumber(value, 0, INT32_MAX, number);
            options.seed = number;
            options.has_seed = true;
            ++i;

        } else {
            std::fprintf(stderr, "Unknown option %s.\n\n%s", option.c_str(), CommandLine_Usage);

            return EXIT_FAILURE;
        }

        if (!valid) {
            std::fprintf(stderr, "Invalid value \"%s\" for %s.\n\n%s", value.c_str(), option.c_str(),
                         CommandLine_Usage);

            return EXIT_FAILURE;
        }

        options.is_game = true;
    }

    return -1;
}

bool CommandLine_IsGame() { return CommandLine_Values.is_game; }

bool CommandLine_IsHidden() { return CommandLine_Values.hidden; }

static SDL_AssertState SDLCALL CommandLine_AssertionHandler(const SDL_AssertData* data, void* userdata) {
    // nobody can answer a dialog in a hidden game, log the first failure of each assertion and count them all
    if (data->trigger_count <= 1) {
        SDL_Log("Command line: assertion failed at %s (%s:%d): %s", data->function, data->filename, data->linenum,
                data->condition);
    }

    GameStats_Assertion();

    return SDL_ASSERTION_IGNORE;
}

void CommandLine_RunGame() {
    auto& options = CommandLine_Values;
    const auto settings = ResourceManager_GetSettings();

    settings->DisableSaving();

    if (options.hidden) {
        int count;
        SDL_Window** windows = SDL_GetWindows(&count);

        if (windows) {
            for (int i = 0; i < count; ++i) {
                SDL_HideWindow(windows[i]);
            }

            SDL_free(windows);
        }

        SDL_SetAssertionHandler(CommandLine_AssertionHandler, nullptr);

        settings->SetNumericValue("disable_music", 1);
        settings->SetNumericValue("disable_fx", 1);
        settings->SetNumericValue("disable_voice", 1);
    }

    if (!options.has_seed) {
        options.seed = time(nullptr);
        options.has_seed = true;
    }

    if (!ResourceManager_GetMissionManager()->LoadMission(MISSION_CATEGORY_CUSTOM, "MISSION_CATEGORY_CUSTOM")) {
        SDL_Log("Command line: cannot load the custom game mission.");

        return;
    }

    // The same settings the custom game menus set.
    settings->SetNumericValue("world", options.world);
    settings->SetNumericValue("opponent", options.opponent);
    settings->SetNumericValue("play_mode", options.play_mode);
    settings->SetNumericValue("victory_type", VICTORY_TYPE_DURATION);
    settings->SetNumericValue("victory_limit", options.turns);
    settings->SetNumericValue("auto_save", 0);
    menu_update_resource_levels();

    ini_setting_victory_type = VICTORY_TYPE_DURATION;
    ini_setting_victory_limit = options.turns;

    for (int32_t team = PLAYER_TEAM_RED; team < PLAYER_TEAM_MAX - 1; ++team) {
        settings->SetNumericValue(menu_team_player_setting[team], options.team_types[team]);
        settings->SetNumericValue(menu_team_clan_setting[team], settings->GetNumericValue("player_clan"));
        settings->SetStringValue(menu_team_name_setting[team], (options.team_types[team] == TEAM_TYPE_PLAYER)
                                                                   ? settings->GetStringValue("player_name")
                                                                   : CommandLine_TeamNames[team]);
    }

    std::string controllers;

    for (int32_t team = PLAYER_TEAM_RED; team < PLAYER_TEAM_MAX - 1; ++team) {
        AiController_SetType(team, options.controllers[team]);

        if (options.team_types[team] == TEAM_TYPE_COMPUTER) {
            controllers += std::string(" ") + CommandLine_TeamNames[team] + " " +
                           CommandLine_ControllerNames[options.controllers[team]] + ";";
        }
    }

    SDL_Log("Command line: computer players:%s", controllers.c_str());
    SDL_Log("Command line: world %d, opponent %d, %s, %d turns, seed %u.", options.world, options.opponent,
            (options.play_mode == PLAY_MODE_TURN_BASED) ? "turn-based" : "simultaneous", options.turns, options.seed);

    GameStats_Init();

    GameManager_GameLoop(GAME_STATE_6_GAME_SETUP);

    GameStats_EndGame();
}

uint32_t CommandLine_GetSeed(uint32_t default_seed) {
    return CommandLine_Values.has_seed ? CommandLine_Values.seed : default_seed;
}

void CommandLine_LogTurn(int32_t turn) {
    if (!CommandLine_Values.is_game) {
        return;
    }

    int32_t units[PLAYER_TEAM_MAX]{};
    int32_t buildings[PLAYER_TEAM_MAX]{};
    int32_t tasked[PLAYER_TEAM_MAX]{};

    for (auto* list : {&UnitsManager_MobileLandSeaUnits, &UnitsManager_MobileAirUnits}) {
        for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
            ++units[(*it).team];

            if ((*it).GetTask()) {
                ++tasked[(*it).team];
            }
        }
    }

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        ++buildings[(*it).team];
    }

    std::string line = "Turn " + std::to_string(turn) + ":";

    for (int32_t team = PLAYER_TEAM_RED; team < PLAYER_TEAM_MAX - 1; ++team) {
        if (UnitsManager_TeamInfo[team].team_type != TEAM_TYPE_NONE) {
            line += std::string(" ") + CommandLine_TeamNames[team] + " units " + std::to_string(units[team]) + " (" +
                    std::to_string(tasked[team]) + " with classic tasks) buildings " + std::to_string(buildings[team]) +
                    " points " + std::to_string(UnitsManager_TeamInfo[team].team_points) + " worth " +
                    std::to_string(WinLoss_GetTotalWorthOfAssets(team));

            AiController* controller = AiController_Get(team);

            if (controller && controller->GetExploredCells() >= 0) {
                line += " explored " + std::to_string(controller->GetExploredCells());
            }

            line += ";";
        }
    }

    SDL_Log("Command line: %s", line.c_str());

    // census of unit types per team for the first 90 turns (opening study)
    if (turn <= 90) {
        for (int32_t team = PLAYER_TEAM_RED; team < PLAYER_TEAM_MAX - 1; ++team) {
            if (UnitsManager_TeamInfo[team].team_type == TEAM_TYPE_NONE) {
                continue;
            }

            std::map<std::string, int32_t> census;

            for (auto* list : {&UnitsManager_MobileLandSeaUnits, &UnitsManager_MobileAirUnits,
                               &UnitsManager_StationaryUnits}) {
                for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
                    if ((*it).team == team && (*it).hits > 0) {
                        ++census[std::string(ResourceManager_GetUnit((*it).GetUnitType()).GetSingularName())];
                    }
                }
            }

            std::string text;

            for (const auto& entry : census) {
                text += " " + entry.first + "=" + std::to_string(entry.second);
            }

            SDL_Log("Census: Turn %d %s:%s", turn, CommandLine_TeamNames[team], text.c_str());
        }
    }

    // build order study: units and buildings that appeared or went since the last turn, per team
    struct Seen {
        uint16_t team;
        std::string text;
    };

    static std::map<uint32_t, Seen> seen;
    std::map<uint32_t, Seen> now;
    std::string built[PLAYER_TEAM_MAX];
    std::string gone[PLAYER_TEAM_MAX];

    for (auto* list : {&UnitsManager_MobileLandSeaUnits, &UnitsManager_MobileAirUnits, &UnitsManager_StationaryUnits}) {
        for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
            if ((*it).team < PLAYER_TEAM_MAX - 1 && (*it).hits > 0) {
                std::string text = std::string(ResourceManager_GetUnit((*it).GetUnitType()).GetSingularName()) + " [" +
                                   std::to_string((*it).grid_x + 1) + "," + std::to_string((*it).grid_y + 1) + "]";

                if (!seen.contains((*it).GetId())) {
                    built[(*it).team] += " " + text + ";";
                }

                now[(*it).GetId()] = {(*it).team, std::move(text)};
            }
        }
    }

    for (const auto& [id, entry] : seen) {
        if (!now.contains(id)) {
            gone[entry.team] += " " + entry.text + ";";
        }
    }

    seen = std::move(now);

    for (int32_t team = PLAYER_TEAM_RED; team < PLAYER_TEAM_MAX - 1; ++team) {
        if (UnitsManager_TeamInfo[team].team_type == TEAM_TYPE_NONE) {
            continue;
        }

        if (!built[team].empty()) {
            SDL_Log("Built: Turn %d %s:%s", turn, CommandLine_TeamNames[team], built[team].c_str());
        }

        if (!gone[team].empty()) {
            SDL_Log("Gone: Turn %d %s:%s", turn, CommandLine_TeamNames[team], gone[team].c_str());
        }

        // raw outside the bases' stock: carried by units, and spent so far on builds not finished yet
        int32_t carried = 0;
        int32_t carriers = 0;
        int32_t in_progress = 0;
        int32_t builds = 0;
        int32_t premium = 0;
        std::string fast;

        for (auto* list :
             {&UnitsManager_MobileLandSeaUnits, &UnitsManager_MobileAirUnits, &UnitsManager_StationaryUnits}) {
            for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
                UnitInfo& unit = *it;

                if (unit.team != team || unit.hits == 0) {
                    continue;
                }

                if (!(unit.flags & STATIONARY)) {
                    const int32_t raw = Cargo_GetInventory(&unit).raw;

                    if (raw > 0) {
                        carried += raw;
                        ++carriers;
                    }
                }

                if (unit.GetOrder() == ORDER_BUILD && unit.GetBuildList().GetCount() > 0 && unit.build_time > 0) {
                    // build_time counts down by the rate each turn, which draws the rate's raw per turn
                    const int32_t rate = std::max<int32_t>(1, unit.GetBuildRate());
                    const int32_t total_turns =
                        UnitsManager_GetCurrentUnitValues(&UnitsManager_TeamInfo[team], unit.GetConstructedUnitType())
                            ->GetAttribute(ATTRIB_TURNS);
                    const int32_t per_turn = Cargo_GetRawConsumptionRate(unit.GetUnitType(), rate);

                    if (total_turns > unit.build_time) {
                        in_progress += (total_turns - unit.build_time) * per_turn / rate;
                    }

                    // what this turn's work costs above the normal rate
                    const int32_t extra = per_turn - rate * Cargo_GetRawConsumptionRate(unit.GetUnitType(), 1);

                    if (extra > 0) {
                        premium += extra;
                        fast += " " + std::string(ResourceManager_GetUnit(unit.GetUnitType()).GetSingularName()) + ">" +
                                std::string(ResourceManager_GetUnit(unit.GetConstructedUnitType()).GetSingularName()) +
                                " x" + std::to_string(rate) + " " + std::to_string(extra) + ";";
                    }

                    ++builds;
                }
            }
        }

        SDL_Log("Carry: Turn %d %s: raw carried %d by %d units, raw in %d unfinished builds %d, fast premium %d", turn,
                CommandLine_TeamNames[team], carried, carriers, builds, in_progress, premium);

        if (!fast.empty()) {
            SDL_Log("Fast: Turn %d %s:%s", turn, CommandLine_TeamNames[team], fast.c_str());
        }

        // economy of each base: stocks/capacity, mining per turn, power, workers, mines switched off
        if (UnitsManager_TeamInfo[team].team_units) {
            auto& complexes = UnitsManager_TeamInfo[team].team_units->GetComplexes();

            for (auto complex_it = complexes.Begin(), complex_end = complexes.End(); complex_it != complex_end;
                 ++complex_it) {
                Complex& complex = *complex_it;

                if (complex.GetBuildings() < 2) {
                    continue;
                }

                Cargo stock;
                Cargo capacity;
                Cargo mining;
                Cargo minable;
                int32_t mines_off = 0;

                complex.GetCargoInfo(stock, capacity);
                complex.GetCargoMining(mining, minable);

                for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End();
                     it != it_end; ++it) {
                    if ((*it).GetComplex() == &complex && (*it).GetUnitType() == MININGST &&
                        (*it).GetOrder() == ORDER_POWER_OFF) {
                        ++mines_off;
                    }
                }

                SDL_Log(
                    "Econ: Turn %d %s: base %d buildings %d raw %d/%d fuel %d/%d gold %d/%d mining %d/%d/%d power %d "
                    "workers %d mines off %d",
                    turn, CommandLine_TeamNames[team], complex.GetId(), complex.GetBuildings(), stock.raw, capacity.raw,
                    stock.fuel, capacity.fuel, stock.gold, capacity.gold, mining.raw, mining.fuel, mining.gold,
                    complex.power, complex.workers, mines_off);
            }
        }
    }
}

void CommandLine_LogRequest(Task& request) {
    if (!CommandLine_Values.is_game) {
        return;
    }

    Task* parent = request.GetParent();

    SDL_Log("Request: Turn %d %s: %s (priority %d) for %s: %s", GameManager_TurnCounter,
            CommandLine_TeamNames[request.GetTeam()], request.WriteStatusLog().c_str(), request.GetPriority(),
            parent ? std::string(Task_GetName(parent)).c_str() : "none",
            parent ? parent->WriteStatusLog().c_str() : "");
}

bool CommandLine_LogResult(const WinLoss_Status& status, int32_t turn) {
    if (!CommandLine_Values.is_game) {
        return false;
    }

    std::string line = "Game over on turn " + std::to_string(turn) + ":";

    for (int32_t team = PLAYER_TEAM_RED; team < PLAYER_TEAM_MAX - 1; ++team) {
        if (UnitsManager_TeamInfo[team].team_type != TEAM_TYPE_NONE) {
            const CTInfo& info = UnitsManager_TeamInfo[team];
            uint32_t losses = 0;

            for (const uint32_t casualty : info.casualties) {
                losses += casualty;
            }

            line += std::string(" ") + CommandLine_TeamNames[team] + " rank " + std::to_string(status.team_rank[team]) +
                    ", points " + std::to_string(info.team_points) + ", worth " +
                    std::to_string(WinLoss_GetTotalWorthOfAssets(team)) + ", units built " +
                    std::to_string(info.stats_units_built) + ", buildings built " +
                    std::to_string(info.stats_buildings_built) + ", factories built " +
                    std::to_string(info.stats_factories_built) + ", mines built " +
                    std::to_string(info.stats_mines_built) + ", units and buildings lost " + std::to_string(losses) +
                    ";";
        }
    }

    SDL_Log("Command line: %s", line.c_str());

    // what each team owns, by type and with its worth, to tell where a lead in worth comes from
    for (int32_t team = PLAYER_TEAM_RED; team < PLAYER_TEAM_MAX - 1; ++team) {
        if (UnitsManager_TeamInfo[team].team_type != TEAM_TYPE_NONE) {
            std::map<std::string, std::pair<int32_t, int32_t>> assets;

            for (SmartList<UnitInfo>* list :
                 {&UnitsManager_MobileLandSeaUnits, &UnitsManager_MobileAirUnits, &UnitsManager_StationaryUnits}) {
                for (auto it = list->Begin(), it_end = list->End(); it != it_end; ++it) {
                    if ((*it).team == team) {
                        auto& entry = assets[std::string(ResourceManager_GetUnit((*it).GetUnitType()).GetSingularName())];

                        ++entry.first;
                        entry.second += (*it).GetNormalRateBuildCost();
                    }
                }
            }

            std::string owned = std::string("Assets of ") + CommandLine_TeamNames[team] + ":";

            for (const auto& [name, entry] : assets) {
                owned += " " + std::to_string(entry.first) + " " + name + " (" + std::to_string(entry.second) + "),";
            }

            SDL_Log("Command line: %s", owned.c_str());
        }
    }

    GameStats_EndGame();

    return true;
}
