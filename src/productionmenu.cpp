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

#include "productionmenu.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "buildmenu.hpp"
#include "button.hpp"
#include "factoryexit.hpp"
#include "game_manager.hpp"
#include "image.hpp"
#include "menu.hpp"
#include "mouseevent.hpp"
#include "remote.hpp"
#include "resource_manager.hpp"
#include "text.hpp"
#include "unit.hpp"
#include "unitinfo.hpp"
#include "units_manager.hpp"
#include "window.hpp"
#include "window_manager.hpp"

/* In the order of the list: what needs the player comes first. */
enum FactoryStatus {
    FACTORY_STATUS_UNIT_WAITING,
    FACTORY_STATUS_IDLE,
    FACTORY_STATUS_STOPPED,
    FACTORY_STATUS_PAUSED,
    FACTORY_STATUS_DISABLED,
    FACTORY_STATUS_BUILDING,
    FACTORY_STATUS_COUNT,
};

struct FactoryStatusInfo {
    const char* label;
    int32_t color;
};

struct FactoryRow {
    SmartPointer<UnitInfo> factory;
    FactoryStatus status;
};

static constexpr int32_t ProductionMenu_TextColor = 0xA2;
static constexpr int32_t ProductionMenu_RowHeight = 20;
static constexpr int32_t ProductionMenu_HeaderHeight = 24;

static const FactoryStatusInfo ProductionMenu_Statuses[FACTORY_STATUS_COUNT] = {
    {"Waiting", COLOR_YELLOW}, {"Idle", COLOR_RED_ORANGE}, {"Stopped", COLOR_RED},
    {"Paused", COLOR_RED_ORANGE},   {"Disabled", COLOR_RED},    {"Building", COLOR_GREEN},
};

/* What the player asked for, the screen stays open for none. */
enum ProductionMenuResult {
    PRODUCTION_MENU_NONE,
    PRODUCTION_MENU_CLOSE,
    PRODUCTION_MENU_GO_TO,
    PRODUCTION_MENU_BUILD,
    PRODUCTION_MENU_PICK,
};

/* Where the list was when it was last closed. */
static int32_t ProductionMenu_FirstRow;

/* The factory whose destination the player chooses on the map before the list opens again. The rest is what was selected
 * and in view before.
 */
static struct {
    SmartPointer<UnitInfo> factory;
    SmartPointer<UnitInfo> old_unit;
    Point old_view;
} ProductionMenu_Pick;

class ProductionMenu : public Window {
    std::vector<FactoryRow> rows;
    SmartPointer<UnitInfo> selected;
    int32_t rows_per_page;
    int32_t first_row;
    ProductionMenuResult result;
    const char* note;

    Image* list_background;
    Image* summary_background;
    Button* button_up;
    Button* button_down;
    Button* button_exit;
    Button* button_build;
    Button* button_done;

    void CollectRows();
    void DrawRow(WindowInfo* window, const FactoryRow& row, int32_t row_uly);
    void DrawSummary(WindowInfo* window);
    void Draw();
    void Scroll(int32_t first);
    void Click(Point point);
    void RequestBuild();
    void RequestPick();

public:
    explicit ProductionMenu(UnitInfo* selected);
    ~ProductionMenu();

    ProductionMenuResult Run();
    void Select(int32_t index);
    int32_t GetSelectedRow() const;
    UnitInfo* GetSelected() const { return selected.Get(); }
    void ScrollPages(int32_t pages) { Scroll(first_row + pages * rows_per_page); }
};

static bool ProductionMenu_IsFactory(ResourceID unit_type) {
    return unit_type == LIGHTPLT || unit_type == LANDPLT || unit_type == AIRPLT || unit_type == SHIPYARD ||
           unit_type == TRAINHAL;
}

static FactoryStatus ProductionMenu_GetStatus(UnitInfo* factory) {
    if (factory->GetOrder() == ORDER_DISABLE) {
        return FACTORY_STATUS_DISABLED;
    }

    if (factory->GetOrderState() == ORDER_STATE_UNIT_READY) {
        return FACTORY_STATUS_UNIT_WAITING;
    }

    switch (factory->GetOrder()) {
        case ORDER_HALT_BUILDING_2: {
            // the game stopped it, usually as its base ran short of materials, power or workers
            return FACTORY_STATUS_STOPPED;
        }

        case ORDER_HALT_BUILDING: {
            return FACTORY_STATUS_PAUSED;
        }

        case ORDER_BUILD: {
            return FACTORY_STATUS_BUILDING;
        }

        default: {
            return FACTORY_STATUS_IDLE;
        }
    }
}

static std::string ProductionMenu_GetUnitName(ResourceID unit_type) {
    return std::string(ResourceManager_GetUnit(unit_type).GetSingularName());
}

/* What the factory builds, or the finished unit that has not left it yet. */
static std::string ProductionMenu_GetWorkText(const FactoryRow& row) {
    UnitInfo* factory = row.factory.Get();
    const std::string label = ProductionMenu_Statuses[row.status].label;

    if (row.status == FACTORY_STATUS_UNIT_WAITING) {
        UnitInfo* unit = factory->GetParent();

        return unit ? ProductionMenu_GetUnitName(unit->GetUnitType()) + " waiting" : label;
    }

    SmartObjectArray<ResourceID> build_list = factory->GetBuildList();

    if (row.status == FACTORY_STATUS_IDLE || build_list.GetCount() == 0) {
        return label;
    }

    const std::string name = ProductionMenu_GetUnitName(*build_list[0]);

    return row.status == FACTORY_STATUS_BUILDING ? name : name + ", " + label;
}

/* The turns until the unit under construction is finished. */
static int32_t ProductionMenu_GetTurns(UnitInfo* factory) {
    const int32_t rate = std::max<int32_t>(factory->GetBuildRate(), 1);

    return (factory->build_time + rate - 1) / rate;
}

/* How many units follow the current one, and if the queue starts over at its end. */
static std::string ProductionMenu_GetQueueText(UnitInfo* factory) {
    const int32_t count = factory->GetBuildList().GetCount();
    std::string text;

    if (count > 1) {
        text = "+" + std::to_string(count - 1);
    }

    if (count > 0 && factory->GetRepeatBuildState()) {
        text += text.empty() ? "rep" : " rep";
    }

    return text;
}

static std::string ProductionMenu_GetPositionText(Point cell) {
    return std::to_string(cell.x + 1) + "," + std::to_string(cell.y + 1);
}

static void ProductionMenu_OnClick_Up(ButtonID bid, intptr_t value) {
    reinterpret_cast<ProductionMenu*>(value)->ScrollPages(-1);
}

static void ProductionMenu_OnClick_Down(ButtonID bid, intptr_t value) {
    reinterpret_cast<ProductionMenu*>(value)->ScrollPages(1);
}

ProductionMenu::ProductionMenu(UnitInfo* selected)
    : Window(REP_FRME, GameManager_GetDialogWindowCenterMode()),
      selected(selected),
      first_row(ProductionMenu_FirstRow),
      result(PRODUCTION_MENU_NONE),
      note("") {
    Rect bounds;
    WindowInfo window;

    rect_init(&bounds, 0, 0, 90, 23);

    mouse_hide();

    Add(false);
    FillWindowInfo(&window);

    list_background = new (std::nothrow) Image(20, 17, 459, 448);
    list_background->Copy(&window);

    summary_background = new (std::nothrow) Image(492, 60, 140, 270);
    summary_background->Copy(&window);

    rows_per_page = (list_background->GetHeight() - ProductionMenu_HeaderHeight) / ProductionMenu_RowHeight;

    Text_SetFont(GNW_TEXT_FONT_5);

    button_up = new (std::nothrow) Button(DPTUP_UP, DPTUP_DN, 487, 426);
    button_up->CopyUpDisabled(DPTUP_X);
    button_up->Copy(window.id);
    button_up->SetRFunc(&ProductionMenu_OnClick_Up, reinterpret_cast<intptr_t>(this));
    button_up->SetSfx(MBUTT0);
    button_up->RegisterButton(window.id);

    button_down = new (std::nothrow) Button(DPTDN_UP, DPTDN_DN, 516, 426);
    button_down->CopyUpDisabled(DPTDN_X);
    button_down->Copy(window.id);
    button_down->SetRFunc(&ProductionMenu_OnClick_Down, reinterpret_cast<intptr_t>(this));
    button_down->SetSfx(MBUTT0);
    button_down->RegisterButton(window.id);

    button_exit = new (std::nothrow) Button(DPTMNUUP, DPTMNUDN, 509, 340);
    button_exit->Copy(window.id);
    button_exit->SetCaption("Exit to", &bounds);
    button_exit->SetRValue(GNW_KB_KEY_E);
    button_exit->SetSfx(MBUTT0);
    button_exit->RegisterButton(window.id);

    button_build = new (std::nothrow) Button(DPTMNUUP, DPTMNUDN, 509, 369);
    button_build->Copy(window.id);
    button_build->SetCaption(_(7b6d), &bounds);
    button_build->SetRValue(GNW_KB_KEY_B);
    button_build->SetSfx(MBUTT0);
    button_build->RegisterButton(window.id);

    button_done = new (std::nothrow) Button(DPTMNUUP, DPTMNUDN, 509, 398);
    button_done->Copy(window.id);
    button_done->SetCaption(_(64cf), &bounds);
    button_done->SetRValue(GNW_KB_KEY_ESCAPE);
    button_done->SetSfx(MBUTT0);
    button_done->RegisterButton(window.id);

    CollectRows();
    Scroll(first_row);

    mouse_show();
}

ProductionMenu::~ProductionMenu() {
    ProductionMenu_FirstRow = first_row;

    delete list_background;
    delete summary_background;
    delete button_up;
    delete button_down;
    delete button_exit;
    delete button_build;
    delete button_done;
}

void ProductionMenu::CollectRows() {
    rows.clear();

    for (auto it = UnitsManager_StationaryUnits.Begin(), it_end = UnitsManager_StationaryUnits.End(); it != it_end;
         ++it) {
        // a factory with idle orders is itself still under construction
        if ((*it).team == GameManager_PlayerTeam && ProductionMenu_IsFactory((*it).GetUnitType()) &&
            (*it).GetOrder() != ORDER_IDLE && (*it).GetOrder() != ORDER_EXPLODE &&
            (*it).GetOrderState() != ORDER_STATE_DESTROY) {
            rows.push_back({SmartPointer<UnitInfo>(it->Get()), ProductionMenu_GetStatus(it->Get())});
        }
    }

    std::stable_sort(rows.begin(), rows.end(), [](const FactoryRow& a, const FactoryRow& b) {
        if (a.status != b.status) {
            return a.status < b.status;
        }

        if (a.factory->GetUnitType() != b.factory->GetUnitType()) {
            return a.factory->GetUnitType() < b.factory->GetUnitType();
        }

        if (a.factory->grid_y != b.factory->grid_y) {
            return a.factory->grid_y < b.factory->grid_y;
        }

        return a.factory->grid_x < b.factory->grid_x;
    });
}

void ProductionMenu::DrawRow(WindowInfo* window, const FactoryRow& row, int32_t row_uly) {
    UnitInfo* factory = row.factory.Get();
    const int32_t row_ulx = list_background->GetULX();
    char name[40];

    const auto draw = [&](const std::string& text, int32_t offset, int32_t text_width, int32_t color) {
        Text_TextBox(window->buffer, window->width, text.c_str(), row_ulx + offset, row_uly, text_width,
                     ProductionMenu_RowHeight, color);
    };

    factory->GetName(name, sizeof(name));

    draw(name, 4, 152, ProductionMenu_TextColor);
    draw(ProductionMenu_GetPositionText(Point(factory->grid_x, factory->grid_y)), 156, 47, ProductionMenu_TextColor);

    if (row.status == FACTORY_STATUS_BUILDING) {
        draw(ProductionMenu_GetWorkText(row), 203, 142, ProductionMenu_Statuses[row.status].color);
        draw(std::to_string(ProductionMenu_GetTurns(factory)), 346, 16, ProductionMenu_Statuses[row.status].color);

    } else {
        draw(ProductionMenu_GetWorkText(row), 203, 160, ProductionMenu_Statuses[row.status].color);
    }

    draw(ProductionMenu_GetQueueText(factory), 364, 48, ProductionMenu_TextColor);

    if (FactoryExit_HasDestination(factory)) {
        draw(ProductionMenu_GetPositionText(FactoryExit_GetDestination(factory)), 412, 46, ProductionMenu_TextColor);
    }

    if (selected == row.factory) {
        draw_box(window->buffer, window->width, row_ulx + 2, row_uly, row_ulx + list_background->GetWidth() - 3,
                 row_uly + ProductionMenu_RowHeight - 1, COLOR_YELLOW);
    }
}

void ProductionMenu::DrawSummary(WindowInfo* window) {
    const int32_t text_ulx = summary_background->GetULX() + 6;
    int32_t text_uly = summary_background->GetULY() + 10;

    summary_background->Write(window);

    Text_TextBox(window->buffer, window->width, ("Factories: " + std::to_string(rows.size())).c_str(), text_ulx,
                 text_uly, 128, 18, ProductionMenu_TextColor);

    for (int32_t status = 0; status < FACTORY_STATUS_COUNT; ++status) {
        const auto count =
            std::count_if(rows.begin(), rows.end(), [status](const FactoryRow& row) { return row.status == status; });

        if (count > 0) {
            text_uly += 20;

            Text_TextBox(window->buffer, window->width,
                         (std::to_string(count) + "  " + ProductionMenu_Statuses[status].label).c_str(), text_ulx,
                         text_uly, 128, 18, ProductionMenu_TextColor);
        }
    }

    Text_TextBox(window->buffer, window->width, note, text_ulx, summary_background->GetULY() + 200, 128, 60,
                 ProductionMenu_TextColor);
}

void ProductionMenu::Draw() {
    static const struct {
        const char* text;
        int32_t offset;
        int32_t width;
    } headers[] = {{"Factory", 4, 150}, {"At", 156, 46},    {"Doing", 203, 140},
                   {"In", 344, 18},     {"Queue", 364, 44}, {"Exit to", 411, 48}};

    WindowInfo window;
    int32_t row_uly = list_background->GetULY();

    FillWindowInfo(&window);

    list_background->Write(&window);

    Text_SetFont(GNW_TEXT_FONT_5);

    for (const auto& header : headers) {
        Text_TextLine(&window, header.text, list_background->GetULX() + header.offset, row_uly + 6, header.width);
    }

    row_uly += ProductionMenu_HeaderHeight;

    const int32_t end = std::min(first_row + rows_per_page, static_cast<int32_t>(rows.size()));

    for (int32_t i = first_row; i < end; ++i) {
        DrawRow(&window, rows[i], row_uly);
        row_uly += ProductionMenu_RowHeight;
    }

    DrawSummary(&window);

    button_up->Enable(first_row > 0);
    button_down->Enable(end < static_cast<int32_t>(rows.size()));

    win_draw(window.id);
}

void ProductionMenu::Scroll(int32_t first) {
    first_row = std::clamp(first, 0, std::max(0, static_cast<int32_t>(rows.size()) - rows_per_page));

    Draw();
}

int32_t ProductionMenu::GetSelectedRow() const {
    for (size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].factory == selected) {
            return static_cast<int32_t>(i);
        }
    }

    return -1;
}

void ProductionMenu::Select(int32_t index) {
    if (index >= 0 && index < static_cast<int32_t>(rows.size())) {
        selected = rows[index].factory;
        note = "";

        // scrolls only as far as needed to show the row
        Scroll(std::clamp(first_row, index - rows_per_page + 1, index));
    }
}

void ProductionMenu::Click(Point point) {
    const int32_t x = point.x - ulx - list_background->GetULX();
    const int32_t y = point.y - uly - list_background->GetULY() - ProductionMenu_HeaderHeight;

    if (x >= 0 && x < list_background->GetWidth() && y >= 0 && y < rows_per_page * ProductionMenu_RowHeight) {
        const int32_t index = first_row + y / ProductionMenu_RowHeight;

        if (index == GetSelectedRow()) {
            result = PRODUCTION_MENU_GO_TO;

        } else {
            Select(index);
        }
    }
}

void ProductionMenu::RequestBuild() {
    const int32_t index = GetSelectedRow();

    if (index < 0) {
        note = "Select a factory first.";

    } else if (rows[index].status == FACTORY_STATUS_UNIT_WAITING) {
        note = "The finished unit has to leave the factory first.";

    } else if (rows[index].status == FACTORY_STATUS_DISABLED) {
        note = "The factory is disabled.";

    } else {
        result = PRODUCTION_MENU_BUILD;
        return;
    }

    Draw();
}

void ProductionMenu::RequestPick() {
    const int32_t index = GetSelectedRow();

    if (index < 0) {
        note = "Select a factory first.";

    } else if (!FactoryExit_IsSupported(rows[index].factory.Get())) {
        note = "Not available in network games.";

    } else if (rows[index].status == FACTORY_STATUS_DISABLED) {
        note = "The factory is disabled.";

    } else {
        result = PRODUCTION_MENU_PICK;
        return;
    }

    Draw();
}

ProductionMenuResult ProductionMenu::Run() {
    if (Remote_IsNetworkGame) {
        GameManager_ProcessState(false);

    } else {
        GameManager_DrawTurnTimer(GameManager_TurnTimerValue, true);
    }

    while (result == PRODUCTION_MENU_NONE) {
        const int32_t key = get_input();
        MouseEvent mouse_event;

        if (MouseEvent::PopFront(mouse_event) && mouse_event.buttons == MOUSE_PRESS_LEFT) {
            Click(mouse_event.point);
        }

        switch (key) {
            case GNW_KB_KEY_UP: {
                Select(GetSelectedRow() - 1);
            } break;

            case GNW_KB_KEY_DOWN: {
                Select(GetSelectedRow() + 1);
            } break;

            case GNW_KB_KEY_PAGEUP: {
                ScrollPages(-1);
            } break;

            case GNW_KB_KEY_PAGEDOWN: {
                ScrollPages(1);
            } break;

            case GNW_KB_KEY_LALT_P: {
                PauseMenu_Menu();
            } break;

            case GNW_KB_KEY_KP_ENTER: {
                result = GetSelectedRow() >= 0 ? PRODUCTION_MENU_GO_TO : PRODUCTION_MENU_CLOSE;
            } break;

            case GNW_KB_KEY_B:
            case GNW_KB_KEY_SHIFT_B: {
                RequestBuild();
            } break;

            case GNW_KB_KEY_E:
            case GNW_KB_KEY_SHIFT_E: {
                RequestPick();
            } break;

            case GNW_KB_KEY_TAB:
            case GNW_KB_KEY_ESCAPE: {
                result = PRODUCTION_MENU_CLOSE;
            } break;
        }

        if (Remote_IsNetworkGame) {
            GameManager_ProcessState(false, false);

            // the other players go on meanwhile, a factory may be lost
            const size_t count = rows.size();

            CollectRows();

            if (rows.size() != count) {
                Scroll(first_row);
            }

            if (result != PRODUCTION_MENU_NONE && GetSelectedRow() < 0) {
                result = PRODUCTION_MENU_CLOSE;
            }
        }

        if (GameManager_RequestMenuExit) {
            result = PRODUCTION_MENU_CLOSE;
        }
    }

    if (Remote_IsNetworkGame) {
        GameManager_ProcessState(false);

    } else {
        Remote_PauseTimeStamp = timer_get();
    }

    return result;
}

/* Returns true if the player gave the factory a new build order. */
static bool ProductionMenu_Build(UnitInfo* factory) {
    const bool was_building = factory->GetOrder() == ORDER_BUILD;

    GameManager_MenuUnitSelect(factory);

    if (was_building) {
        // the build menu works on a paused factory
        GameManager_SelectBuildSite(factory);
        GameManager_ProcessTick(false);
    }

    const bool result = BuildMenu_Menu(factory);

    if (!result && was_building && factory->GetOrder() == ORDER_HALT_BUILDING &&
        factory->GetOrderState() == ORDER_STATE_EXECUTING_ORDER) {
        // the player only had a look, the factory goes on
        factory->BuildOrder();
    }

    // the order has to take effect first: to pause a factory that has not started yet would give supplies to its base
    while (factory->GetOrder() == ORDER_BUILD && factory->GetOrderState() == ORDER_STATE_INIT &&
           !GameManager_RequestMenuExit) {
        GameManager_ProcessTick(true);
    }

    GameManager_DisableMainMenu();

    return result;
}

void ProductionMenu_Menu() {
    SmartPointer<UnitInfo> old_unit(GameManager_SelectedUnit);
    SmartPointer<UnitInfo> selected(old_unit);
    int32_t next_row = -1;

    if (ProductionMenu_Pick.factory != nullptr) {
        // back from the map
        old_unit = ProductionMenu_Pick.old_unit;
        selected = ProductionMenu_Pick.factory;
        GameManager_UpdateMainMapView(MAP_VIEW_CENTER, ProductionMenu_Pick.old_view.x, ProductionMenu_Pick.old_view.y);

        ProductionMenu_Pick.factory = nullptr;
        ProductionMenu_Pick.old_unit = nullptr;
    }

    for (;;) {
        ProductionMenuResult result;
        int32_t row;

        {
            ProductionMenu menu(selected.Get());

            menu.Select(next_row);
            result = menu.Run();
            selected = menu.GetSelected();
            row = menu.GetSelectedRow();
        }

        if (result == PRODUCTION_MENU_BUILD) {
            // with its new order the factory moves down the list and the next one takes its row
            next_row = ProductionMenu_Build(selected.Get()) ? row : -1;

            if (!GameManager_RequestMenuExit) {
                continue;
            }

        } else if (result == PRODUCTION_MENU_GO_TO || result == PRODUCTION_MENU_PICK) {
            if (result == PRODUCTION_MENU_PICK) {
                ProductionMenu_Pick.factory = selected;
                ProductionMenu_Pick.old_unit = old_unit;
                ProductionMenu_Pick.old_view = GameManager_MapViewCenter;
            }

            GameManager_MenuUnitSelect(selected.Get());
            GameManager_UpdateMainMapView(MAP_VIEW_CENTER, selected->grid_x, selected->grid_y);

            return;
        }

        break;
    }

    if (old_unit != GameManager_SelectedUnit) {
        const bool is_lost = old_unit != nullptr && (old_unit->GetOrder() == ORDER_EXPLODE ||
                                                     old_unit->GetOrderState() == ORDER_STATE_DESTROY);

        GameManager_MenuUnitSelect(is_lost ? nullptr : old_unit.Get());
    }
}

void ProductionMenu_StartPicking() {
    if (ProductionMenu_Pick.factory != nullptr) {
        FactoryExit_TogglePicking(ProductionMenu_Pick.factory.Get());
    }
}

bool ProductionMenu_IsReturnDue() {
    if (ProductionMenu_Pick.factory == nullptr) {
        return false;
    }

    if (GameManager_SelectedUnit != ProductionMenu_Pick.factory || GameManager_GameState != GAME_STATE_8_IN_GAME ||
        GameManager_RequestMenuExit) {
        // the player went on with something else, or the turn is over
        ProductionMenu_Pick.factory = nullptr;
        ProductionMenu_Pick.old_unit = nullptr;

        return false;
    }

    return !FactoryExit_IsPicking(ProductionMenu_Pick.factory.Get());
}
