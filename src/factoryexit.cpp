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

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "access.hpp"
#include "cursor.hpp"
#include "enums.hpp"
#include "game_manager.hpp"
#include "message_manager.hpp"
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

/* A unit that stands for all those the factory builds, INVALID_ID if the unit is not a factory. */
static ResourceID FactoryExit_GetTypicalUnit(UnitInfo* factory) {
    switch (factory->GetUnitType()) {
        case SHIPYARD: {
            return CORVETTE;
        } break;

        case LIGHTPLT: {
            return SCOUT;
        } break;

        case LANDPLT: {
            return TANK;
        } break;

        case AIRPLT: {
            return FIGHTER;
        } break;

        case TRAINHAL: {
            return INFANTRY;
        } break;

        default: {
            return INVALID_ID;
        } break;
    }
}

/* Every factory is two cells wide and high. */
static bool FactoryExit_IsFactoryCell(UnitInfo* factory, Point cell) {
    return cell.x >= factory->grid_x && cell.x <= factory->grid_x + 1 && cell.y >= factory->grid_y &&
           cell.y <= factory->grid_y + 1;
}

bool FactoryExit_IsSupported(UnitInfo* factory) {
    return !Remote_IsNetworkGame && FactoryExit_GetTypicalUnit(factory) != INVALID_ID;
}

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
    if (FactoryExit_GetTypicalUnit(factory) != INVALID_ID) {
        factory->fire_on_grid_x = 0;
        factory->fire_on_grid_y = 0;
    }
}

bool FactoryExit_IsPicking(UnitInfo* factory) {
    return factory->cursor == CURSOR_PATH && FactoryExit_IsSupported(factory);
}

static void FactoryExit_SetPicking(UnitInfo* factory, bool picking) {
    factory->cursor = picking ? CURSOR_PATH : CURSOR_HIDDEN;
    factory->targeting_mode = false;
    factory->enter_mode = false;
}

void FactoryExit_TogglePicking(UnitInfo* factory) {
    const bool picking = !FactoryExit_IsPicking(factory);

    GameManager_DeinitPopupButtons(true);
    FactoryExit_SetPicking(factory, picking);

    if (picking) {
        MessageManager_DrawMessage(
            "Click where finished units should go. Click on the factory itself to have them wait inside again.",
            MESSAGE_BOX_INFO, MESSAGE_BOX_MODELESS);

    } else {
        MessageManager_ClearMessageBox();
    }
}

bool FactoryExit_CanPick(UnitInfo* factory, Point cell) {
    return FactoryExit_IsFactoryCell(factory, cell) ||
           (FactoryExit_IsInsideMap(cell) &&
            (ResourceManager_GetUnit(FactoryExit_GetTypicalUnit(factory)).GetLandType() &
             Access_GetModifiedSurfaceType(cell.x, cell.y)));
}

void FactoryExit_Pick(UnitInfo* factory, Point cell) {
    char text[100];

    if (FactoryExit_IsFactoryCell(factory, cell)) {
        FactoryExit_ClearDestination(factory);
        snprintf(text, sizeof(text), "Finished units wait inside the factory.");

    } else {
        FactoryExit_SetDestination(factory, cell);
        snprintf(text, sizeof(text), "Finished units go to %i-%i.", cell.x + 1, cell.y + 1);
    }

    MessageManager_DrawMessage(text, MESSAGE_BOX_INFO, MESSAGE_BOX_MODELESS);
    FactoryExit_SetPicking(factory, false);
    GameManager_UpdateDrawBounds();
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

/* Spreads from the starts over the map as far as the unit can go. Own mobile units do not stop it, they may still move
 * out of the way.
 *
 * Returns for each cell the index of the start with the shortest way to it, or -1 if the unit cannot get there.
 */
static std::vector<int8_t> FactoryExit_Spread(UnitInfo* unit, const std::vector<Point>& starts) {
    std::vector<int8_t> origins(static_cast<size_t>(ResourceManager_MapSize.x) * ResourceManager_MapSize.y, -1);
    std::vector<Point> cells = starts;

    for (size_t i = 0; i < starts.size(); ++i) {
        origins[FactoryExit_GetIndex(starts[i])] = i;
    }

    for (size_t i = 0; i < cells.size(); ++i) {
        const Point cell = cells[i];

        for (const Point& offset : DIRECTION_OFFSETS) {
            const Point next(cell.x + offset.x, cell.y + offset.y);

            if (FactoryExit_IsInsideMap(next) && origins[FactoryExit_GetIndex(next)] < 0 &&
                Access_IsAccessible(unit->GetUnitType(), unit->team, next.x, next.y,
                                    AccessModifier_EnemySameClassBlocks)) {
                origins[FactoryExit_GetIndex(next)] = origins[FactoryExit_GetIndex(cell)];
                cells.push_back(next);
            }
        }
    }

    return origins;
}

/* Finds the free cell nearest to the destination that the unit can get to, and the start from which the way there is
 * shortest. An aircraft can go anywhere, it starts right at its target.
 */
static bool FactoryExit_FindTarget(UnitInfo* unit, const std::vector<Point>& starts, Point destination, Point& target,
                                   Point& start) {
    const bool is_aircraft = unit->flags & MOBILE_AIR_UNIT;
    std::vector<int8_t> origins;
    int32_t best_distance = INT32_MAX;

    if (!is_aircraft) {
        origins = FactoryExit_Spread(unit, starts);
    }

    for (int32_t dy = -FactoryExit_SearchRange; dy <= FactoryExit_SearchRange; ++dy) {
        for (int32_t dx = -FactoryExit_SearchRange; dx <= FactoryExit_SearchRange; ++dx) {
            const Point cell(destination.x + dx, destination.y + dy);
            const int32_t distance = dx * dx + dy * dy;

            if (distance < best_distance && FactoryExit_IsInsideMap(cell) &&
                (is_aircraft || origins[FactoryExit_GetIndex(cell)] >= 0) && FactoryExit_IsOpen(unit, cell) &&
                !FactoryExit_IsClaimed(unit, cell)) {
                best_distance = distance;
                target = cell;
            }
        }
    }

    if (best_distance == INT32_MAX) {
        return false;
    }

    start = is_aircraft ? target : starts[origins[FactoryExit_GetIndex(target)]];

    return true;
}

/* The open cells around the factory. */
static std::vector<Point> FactoryExit_GetExits(UnitInfo* factory, UnitInfo* unit) {
    std::vector<Point> exits;

    for (int32_t y = factory->grid_y - 1; y <= factory->grid_y + 2; ++y) {
        for (int32_t x = factory->grid_x - 1; x <= factory->grid_x + 2; ++x) {
            const Point cell(x, y);

            if (!FactoryExit_IsFactoryCell(factory, cell) && FactoryExit_IsInsideMap(cell) &&
                FactoryExit_IsOpen(unit, cell)) {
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

    Point target;
    Point exit;

    if (!FactoryExit_FindTarget(unit, FactoryExit_GetExits(factory, unit), FactoryExit_GetDestination(factory), target,
                                exit)) {
        return false;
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
    Point start;

    return FactoryExit_FindTarget(unit, {position}, destination, target, start) &&
           FactoryExit_GetDistance(target, destination) < FactoryExit_GetDistance(position, destination);
}
