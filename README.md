# M.A.X. Port

![Build Workflow](https://github.com/klei1984/max/workflows/Build%20Workflow/badge.svg)
[![Discord](https://img.shields.io/discord/1085572457466974248?label=discord&logo=discord&logoColor=ffffff)](https://discord.gg/TCn8DpeBaY)
![Downloads](https://img.shields.io/github/downloads/klei1984/max/total)

![max](https://user-images.githubusercontent.com/53688147/218547807-5738f04f-e64f-4d59-9790-b3e248faed9b.jpg)

M.A.X. Port is an [SDL library](https://wiki.libsdl.org/) based runtime executable for the 1996 DOS game M.A.X.: Mechanized Assault & Exploration developed and published by Interplay Productions. Portions of this software are copyright © 2023 The FreeType Project (www.freetype.org). All rights reserved.

Official home page: [https://klei1984.github.io/max/](https://klei1984.github.io/max/)

The goal of the project is to fix the game breaking [defects](https://klei1984.github.io/max/defects/) present in the original game executable and to create a runtime that natively runs on modern operating systems.

M.A.X. Port requires the original game data. The port only provides a modernized executable.

M.A.X. COPYRIGHT (C) 1996 INTERPLAY PRODUCTIONS.  ALL RIGHTS RESERVED.
INTERPLAY PRODUCTIONS IS THE EXCLUSIVE LICENSEE AND DISTRIBUTOR.

### How to play M.A.X. Port

Visit the [Installation Guideline](https://klei1984.github.io/max/install/) article found on the home page.

### What this fork adds

The `prod` branch of this fork is upstream M.A.X. Port plus the changes below. Each one is on a branch of its own.

**Factory destination** (`factory_destination`). Finished units leave their factory on their own and go where you want them.

- Select a factory and press **E** or **4**, or choose **Exit to** in its menu. This also works while the factory is building or a finished unit waits inside.
- Click the destination on the map, or right-click it on the minimap. Click the factory itself to remove its destination. Press **E** again, or right-click on the map, to leave things as they are.
- If the square is taken or cannot be reached, a unit goes to the nearest free square it can reach. If it cannot leave the factory, it waits inside and leaves later.
- A unit that runs out of speed keeps its path. It goes on by itself when you end the next turn. Press **Done** in its menu to send it on earlier.
- The destination is saved with the game. It is not available in network games.

**Production overview** (`production_overview`). One screen with all your factories: what each one builds, the turns left, its queue and its destination.

- Press **Tab** to open and close it. Factories that need you come first: a finished unit waits inside, idle, stopped or paused.
- Choose a factory with a click or the arrow keys. Click it again or press **Enter** to go there.
- Press **B** or **Build** for its build menu. After an order the list goes on to the next factory. If you cancel, a factory that was building carries on.
- Press **E** or **Exit to** to choose its destination on the map. The list comes back when you have chosen, or press **Esc** to leave things as they are.

**Build menu hotkeys** (`build_hotkeys`). Press **B** to open the build menu, then the initials of the item, then **Enter**: **C** for Connector, **P G** for Power Generator. **1**, **2** and **3** choose the build speed.

**Group sentry key** (`sentry_hotkey`). **S** puts the idle units of a selected group on sentry.

**Capture by power connection** (`power_capture`). Connecting your powered network to an enemy complex that has no working power source, radar or turret captures it.

**Fixes**

- `missile_load_fix`: a game saved while a missile was in flight no longer hangs after loading.
- `stale_map_cells`: squares blocked by units that are not there are freed when a save is loaded.
- `save_v71_compat`: saves of earlier V71 and V72 builds load, except scenario saves from before the V72 builds. New saves are V73.
- `macos_native`: runs natively on macOS.
