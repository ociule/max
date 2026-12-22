/* Copyright (c) 2026 M.A.X. Port Team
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

#include "factoryexit.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "access.hpp"
#include "cursor.hpp"
#include "enums.hpp"
#include "game_manager.hpp"
#include "path.hpp"
#include "remote.hpp"
#include "resource_manager.hpp"
#include "unit.hpp"
#include "unitpath.hpp"
#include "units_manager.hpp"

// how far from the destination a unit may end up when the cells nearer to it are taken
static constexpr int32_t FactoryExit_SearchRange = 8;

// a unit that cannot leave is tried again after this many milliseconds
static constexpr uint64_t FactoryExit_RetryDelay = 500;

/* The destination is kept in the fire_on_grid fields, which are in every save file and which a factory, having no
 * weapon, never uses. Saves of the original game leave map coordinates in them, so the destination is stored as numbers
 * below -1, which nothing else writes there.
 */
static int16_t FactoryExit_Encode(int32_t value) { return static_cast<int16_t>(-2 - value); }

static int32_t FactoryExit_Decode(int16_t value) { return -2 - static_cast<int32_t>(value); }

static bool FactoryExit_IsInsideMap(Point cell) {
    return cell.x >= 0 && cell.x < ResourceManager_MapSize.x && cell.y >= 0 && cell.y < ResourceManager_MapSize.y;
}

static bool FactoryExit_IsFactory(UnitInfo* unit) {
    switch (unit->GetUnitType()) {
        case SHIPYARD:
        case LIGHTPLT:
        case LANDPLT:
        case AIRPLT:
        case TRAINHAL: {
            return true;
        } break;

        default: {
            return false;
        } break;
    }
}

bool FactoryExit_IsSupported(UnitInfo* factory) { return !Remote_IsNetworkGame && FactoryExit_IsFactory(factory); }

Point FactoryExit_GetDestination(UnitInfo* factory) {
    return Point(FactoryExit_Decode(factory->fire_on_grid_x), FactoryExit_Decode(factory->fire_on_grid_y));
}

bool FactoryExit_HasDestination(UnitInfo* factory) {
    return FactoryExit_IsSupported(factory) && FactoryExit_IsInsideMap(FactoryExit_GetDestination(factory));
}

void FactoryExit_SetDestination(UnitInfo* factory, Point destination) {
    factory->fire_on_grid_x = FactoryExit_Encode(destination.x);
    factory->fire_on_grid_y = FactoryExit_Encode(destination.y);
}

void FactoryExit_ClearDestination(UnitInfo* factory) {
    if (FactoryExit_IsFactory(factory)) {
        factory->fire_on_grid_x = 0;
        factory->fire_on_grid_y = 0;
    }
}

bool FactoryExit_IsValidDestination(UnitInfo* factory, Point destination) {
    ResourceID unit_type;

    if (!FactoryExit_IsInsideMap(destination)) {
        return false;
    }

    switch (factory->GetUnitType()) {
        case SHIPYARD: {
            unit_type = CORVETTE;
        } break;

        case LIGHTPLT: {
            unit_type = SCOUT;
        } break;

        case LANDPLT: {
            unit_type = TANK;
        } break;

        case TRAINHAL: {
            unit_type = INFANTRY;
        } break;

        default: {
            return true;
        } break;
    }

    return ResourceManager_GetUnit(unit_type).GetLandType() &
           Access_GetModifiedSurfaceType(destination.x, destination.y);
}

bool FactoryExit_IsPicking(UnitInfo* factory) {
    return factory->cursor == CURSOR_PATH && FactoryExit_IsSupported(factory);
}

void FactoryExit_SetPicking(UnitInfo* factory, bool picking) {
    factory->cursor = picking ? CURSOR_PATH : CURSOR_HIDDEN;
    factory->targeting_mode = false;
    factory->enter_mode = false;
}

static bool FactoryExit_IsOpen(UnitInfo* unit, Point cell) {
    return Access_IsAccessible(unit->GetUnitType(), unit->team, cell.x, cell.y, AccessModifier_SameClassBlocks) != 0;
}

/* Another unit of the team is on its way to the cell. */
static bool FactoryExit_IsClaimed(UnitInfo* unit, Point cell) {
    auto& units =
        (unit->flags & MOBILE_AIR_UNIT) ? UnitsManager_MobileAirUnits : UnitsManager_MobileLandSeaUnits;

    for (auto it = units.Begin(), it_end = units.End(); it != it_end; ++it) {
        UnitInfo& other = *it;

        if (&other != unit && other.team == unit->team) {
            if (other.path != nullptr) {
                if (other.path->GetEndX() == cell.x && other.path->GetEndY() == cell.y) {
                    return true;
                }

            } else if (other.move_to_grid_x == cell.x && other.move_to_grid_y == cell.y) {
                const bool is_moving =
                    other.GetOrder() == ORDER_MOVE && other.GetOrderState() != ORDER_STATE_EXECUTING_ORDER;
                const bool is_leaving_factory =
                    other.GetOrder() == ORDER_AWAIT_SCALING && other.GetPriorOrder() == ORDER_MOVE;

                if (is_moving || is_leaving_factory) {
                    return true;
                }
            }
        }
    }

    if (unit->flags & MOBILE_AIR_UNIT) {
        // an aircraft about to take off is still in its factory
        for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
             ++it) {
            if ((*it).team == unit->team && (*it).GetUnitType() == AIRPLT && (*it).GetOrder() == ORDER_ACTIVATE &&
                (*it).move_to_grid_x == cell.x && (*it).move_to_grid_y == cell.y) {
                return true;
            }
        }
    }

    return false;
}

static int32_t FactoryExit_GetDistance(Point cell1, Point cell2) {
    const int32_t dx = cell1.x - cell2.x;
    const int32_t dy = cell1.y - cell2.y;

    return dx * dx + dy * dy;
}

static size_t FactoryExit_GetIndex(Point cell) {
    return static_cast<size_t>(cell.y) * ResourceManager_MapSize.x + cell.x;
}

/* Spreads from the cells over the map as far as the unit can go, nearest cells first. Own mobile units do not stop it,
 * they may still move out of the way. It ends early at the first cell that is_goal accepts.
 *
 * Returns the cells reached.
 */
template <typename Goal>
static std::vector<bool> FactoryExit_Spread(UnitInfo* unit, std::vector<Point> cells, Goal is_goal) {
    std::vector<bool> reached(static_cast<size_t>(ResourceManager_MapSize.x) * ResourceManager_MapSize.y);

    for (const Point& cell : cells) {
        reached[FactoryExit_GetIndex(cell)] = true;
    }

    for (size_t i = 0; i < cells.size(); ++i) {
        const Point cell = cells[i];

        if (is_goal(cell)) {
            break;
        }

        for (const Point& offset : DIRECTION_OFFSETS) {
            Point next = cell;

            next += offset;

            if (FactoryExit_IsInsideMap(next) && !reached[FactoryExit_GetIndex(next)] &&
                Access_IsAccessible(unit->GetUnitType(), unit->team, next.x, next.y,
                                    AccessModifier_EnemySameClassBlocks)) {
                reached[FactoryExit_GetIndex(next)] = true;
                cells.push_back(next);
            }
        }
    }

    return reached;
}

/* Finds the free cell nearest to the destination that the unit can get to from one of the starts. */
static bool FactoryExit_FindTarget(UnitInfo* unit, const std::vector<Point>& starts, Point destination,
                                   Point& result) {
    const bool is_aircraft = unit->flags & MOBILE_AIR_UNIT;
    std::vector<bool> reached;
    int32_t best_distance = INT32_MAX;

    if (!is_aircraft) {
        reached = FactoryExit_Spread(unit, starts, [](Point) { return false; });
    }

    for (int32_t dy = -FactoryExit_SearchRange; dy <= FactoryExit_SearchRange; ++dy) {
        for (int32_t dx = -FactoryExit_SearchRange; dx <= FactoryExit_SearchRange; ++dx) {
            const Point cell(destination.x + dx, destination.y + dy);
            const int32_t distance = dx * dx + dy * dy;

            if (distance < best_distance && FactoryExit_IsInsideMap(cell) &&
                (is_aircraft || reached[FactoryExit_GetIndex(cell)]) && FactoryExit_IsOpen(unit, cell) &&
                !FactoryExit_IsClaimed(unit, cell)) {
                best_distance = distance;
                result = cell;
            }
        }
    }

    return best_distance != INT32_MAX;
}

/* The open cells around the factory. */
static std::vector<Point> FactoryExit_GetExits(UnitInfo* factory, UnitInfo* unit) {
    const int32_t size = (factory->flags & BUILDING) ? 2 : 1;
    std::vector<Point> exits;

    for (int32_t y = -1; y <= size; ++y) {
        for (int32_t x = -1; x <= size; ++x) {
            const Point cell(factory->grid_x + x, factory->grid_y + y);
            const bool is_factory = x >= 0 && x < size && y >= 0 && y < size;

            if (!is_factory && FactoryExit_IsOpen(unit, cell)) {
                exits.push_back(cell);
            }
        }
    }

    return exits;
}

bool FactoryExit_ReleaseUnit(UnitInfo* factory) {
    static std::unordered_map<uint32_t, uint64_t> last_tries;
    UnitInfo* unit = factory->GetParent();

    if (!FactoryExit_HasDestination(factory) || unit == nullptr || unit->GetOrder() != ORDER_IDLE ||
        GameManager_GameState != GAME_STATE_8_IN_GAME || !GameManager_IsActiveTurn(factory->team) ||
        UnitsManager_TeamInfo[factory->team].team_type != TEAM_TYPE_PLAYER ||
        UnitsManager_TeamInfo[factory->team].finished_turn) {
        return false;
    }

    // this runs at every tick while the unit waits, the search does not have to
    const uint64_t time = SDL_GetTicks();
    const auto last_try = last_tries.find(factory->GetId());

    if (last_try != last_tries.end() && time - last_try->second < FactoryExit_RetryDelay) {
        return false;
    }

    last_tries[factory->GetId()] = time;

    const std::vector<Point> exits = FactoryExit_GetExits(factory, unit);
    const bool is_aircraft = unit->flags & MOBILE_AIR_UNIT;
    Point target;

    if ((!is_aircraft && exits.empty()) ||
        !FactoryExit_FindTarget(unit, exits, FactoryExit_GetDestination(factory), target)) {
        return false;
    }

    // an aircraft takes off right to its target, other units leave where the way to the target is shortest
    Point exit = target;

    if (!is_aircraft) {
        FactoryExit_Spread(unit, {target}, [&](Point cell) {
            const bool is_exit = std::find(exits.begin(), exits.end(), cell) != exits.end();

            if (is_exit) {
                exit = cell;
            }

            return is_exit;
        });
    }

    factory->move_to_grid_x = exit.x;
    factory->move_to_grid_y = exit.y;

    UnitsManager_SetNewOrder(factory, ORDER_ACTIVATE, ORDER_STATE_EXECUTING_ORDER);

    return true;
}

bool FactoryExit_GetMoveTarget(UnitInfo* factory, UnitInfo* unit, Point& target) {
    if (!FactoryExit_HasDestination(factory) || UnitsManager_TeamInfo[factory->team].team_type != TEAM_TYPE_PLAYER) {
        return false;
    }

    const Point destination = FactoryExit_GetDestination(factory);
    const Point position(unit->grid_x, unit->grid_y);

    return FactoryExit_FindTarget(unit, {position}, destination, target) &&
           FactoryExit_GetDistance(target, destination) < FactoryExit_GetDistance(position, destination);
}
