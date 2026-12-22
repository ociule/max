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

#ifndef FACTORYEXIT_HPP
#define FACTORYEXIT_HPP

#include "point.hpp"
#include "unitinfo.hpp"

/* A factory may have a destination: the units it finishes leave it on their own and move there. */

/// The factory can have a destination. Not in network games, where every peer runs the activation.
bool FactoryExit_IsSupported(UnitInfo* factory);

bool FactoryExit_HasDestination(UnitInfo* factory);
Point FactoryExit_GetDestination(UnitInfo* factory);
void FactoryExit_SetDestination(UnitInfo* factory, Point destination);
void FactoryExit_ClearDestination(UnitInfo* factory);

/// The player is choosing the destination of the factory on the map.
bool FactoryExit_IsPicking(UnitInfo* factory);

/// Starts the choice, or ends it without a change.
void FactoryExit_TogglePicking(UnitInfo* factory);

/// The player may choose the cell: the factory itself, or terrain that suits the units it builds.
bool FactoryExit_CanPick(UnitInfo* factory, Point cell);

/// Ends the choice with the cell as the destination. The factory's own cells remove the destination.
void FactoryExit_Pick(UnitInfo* factory, Point cell);

/// Starts the way out of the unit that waits in the factory, returns false if it has to stay for now.
bool FactoryExit_ReleaseUnit(UnitInfo* factory);

/// Finds where a unit that just left the factory goes on to, returns false if it stays where it is.
bool FactoryExit_GetMoveTarget(UnitInfo* factory, UnitInfo* unit, Point& target);

#endif /* FACTORYEXIT_HPP */
