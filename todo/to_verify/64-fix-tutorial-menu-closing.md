# 64 - Fix TutorialMenu closing (`close_tutorial` fails to find/use exit control)

Status: to verify
Area: Menus (`src/Menus/StubMenuHandler.cpp`, `src/Menus/NativeExit.*`, `src/utils/UIUtils.*`, or a dedicated `TutorialHandler`)
Source: in-game Gary QA session, 2026-12-30
Related: `21-tutorial-and-books.md`, `archive/05-close-container.md`, `to_verify/40-container-open-poke.md`

## Problem
During the 2026-12-30 in-game QA run (Goodsprings, Viva New Vegas mod list), `TutorialMenu` (`Interface::Tutorial`, menu
ID `1059`) opened twice — once for the **VATS tutorial** (on `open_vats`) and once for the **Ammunition tutorial** (when
filtering Pip-Boy `Weapons`). Neither tutorial popup closed on its own, and calling `close_tutorial` failed with:

```text
[WARNING] Closing the tutorial menu failed: Its exit control could not be found or used.
```

Both popups had to be dismissed manually with the keyboard. Right now, whenever any tutorial popup appears in game,
Neuro is stranded on it because `close_tutorial` is her only offered action and it always fails.

## Goal
Make `TutorialMenu` close reliably in game on both vanilla and modded UIs (such as Viva New Vegas / Vanilla UI Plus) so
tutorial popups never strand Neuro, and audit whether the same root cause affects other `StubMenuHandler` exit controls.

## Investigation notes
- `src/Menus/StubMenuHandler.cpp` currently looks up `TutorialMenu`'s close button by the vanilla XML path:
  `"NOGLOW_BRANCH/TM_Background/TM_depth_rect/TM_close_button"` and passes it to `Menus::AdvanceNativeClose()` ->
  `UIUtils::GetControl()` -> `UIUtils::ClickAvailable()`.
- `AdvanceNativeClose()` returns `CloseStep::ControlUnavailable` whenever **any** of the following fails:
  1. `UIUtils::GetControl(menu, exitControl)` returns `nullptr` (for example, if a UI mod such as Vanilla UI Plus
     reparents or renames tiles under `TutorialMenu`, or if `Tile::GetComponentTile` does not walk the path as
     expected).
  2. `UIUtils::IsControlAvailable(control)` returns `false` (`kTileValue_visible == 0` or `kTileValue_target == 0` — for
     example, if `TM_close_button` is hidden/non-targetable on page 1 of a multi-page tutorial or uses a child tile for
     its target trait).
  3. `UIUtils::ClickTile(menu, control)` returns `false` (tile lacks `kTileValue_id`).
- Add temporary diagnostic logging (or inspect `TutorialMenu` in `libs/nvse/` / `docs/reference-research.md` / reference
  plugins + private menu XML) to determine **which** step returned `nullptr`/`false` on VATS and Ammunition tutorials:
  - Check whether `TutorialMenu` exposes tile pointers / button IDs directly on its `Menu` struct, or whether
    `Menu::HandleClick(3, ...)` / finding `TM_close_button` by name/ID in the menu's tile tree works regardless of UI
    mod container paths.
  - Check whether multi-page tutorials require advancing pages or if `TM_close_button` (`_PCButton_E`) is always valid to
    dismiss the popup.
  - Check whether the same `GetControl` / `ClickAvailable` issue also affects other entries in `StubMenuHandler.cpp`
    (e.g., `Barter`, `SleepWait`, `BookMenu`) under Viva New Vegas.
- Consider whether to fix `StubMenuHandler` first as a quick unblocker or go straight to a dedicated `TutorialHandler`
  (reading the tutorial title/text + next/prev + close, splitting Tutorial out of `21-tutorial-and-books.md`).

## Before starting
- Read `CLAUDE.md`, `docs/reference-research.md`, `src/Menus/StubMenuHandler.cpp`, `src/Menus/NativeExit.cpp`, and
  `src/utils/UIUtils.cpp`.
- If changing or adding Neuro actions (e.g., turning Tutorial into a full handler), invoke the `neuro-fnv-actions` skill.
- Never invent engine offsets, menu fields, or tile paths; verify against `libs/nvse/`, reference plugins, and
  `extracts/menus/tutorial_menu.xml` (plus any modded UI overrides if relevant).

## Done when
- Root cause of `close_tutorial` failing (`GetControl` vs `IsControlAvailable` vs `ClickTile` vs modded XML) is
  identified and fixed (either via resilient exit-control resolution in `StubMenuHandler`/`UIUtils` or a dedicated
  `TutorialHandler`).
- Any engine-free helpers have host tests (`bash tools/test.sh`), changed files are formatted with `clang-format -i`,
  and `just debug` builds cleanly.
- Move this file to `todo/to_verify/` with exact verified vs unverified details and in-game checks.

## In-game checks (Gary QA + log)
1. Trigger the **VATS tutorial** (`open_vats` on a fresh save) and call `close_tutorial` -> menu closes cleanly without
   manual keyboard input, returns to VATS (or gameplay), and logs no `Closing the tutorial menu failed` / `Native close failed` warning.
2. Trigger the **Ammunition tutorial** (Pip-Boy Weapons/Ammo on a fresh save) and call `close_tutorial` -> closes
   cleanly and returns to Pip-Boy inventory without breaking Pip-Boy state.
3. Verify at least one other stubbed menu (e.g., Barter or Sleep/Wait) still opens and closes cleanly with its `close_*`
   action (proving `UIUtils::GetMenuByType` works across the other `StubMenuHandler` entries too).
4. Trigger a first-time tutorial popup on top of another stubbed menu (e.g., Lockpick, Barter, Recipe, Repair, or Item
   Mod) -> `StubMenuHandler` switches to `close_tutorial`, closes the tutorial cleanly, and returns to the underlying
   stubbed menu's `close_*` action.
5. Verify `close_container` still closes containers cleanly and logs no unexpected fallback warnings on vanilla UI.

## Result

### Root cause
- **Upstream vendored JohnnyGuitarNVSE bug (`libs/nvse/JG/nvse/GameUI.cpp:20-22`):** `InterfaceManager::GetMenuByType(uint32_t)`
  calls `0x00A09030` and casts the return value directly to `Menu*`.
- **Verified against `FalloutNV.exe` 1.4.0.525 (`0x00A09030`, `0x00A03C90`), `NVSE/nvse/nvse/GameUI.cpp:24-34`, and
  `JIP-LN-NVSE/nvse/GameUI.cpp:14-20`:** `0x00A09030` indexes `g_TileMenuArray` (`0x011F3508`) and returns a
  **`TileMenu*`**, not a `Menu*` (the `Menu*` lives at `TileMenu::menu`, offset `+0x3C`, confirmed at `0x00A03CF8`).
- In `src/Menus/StubMenuHandler.cpp`, `MenuOf()` called `InterfaceManager::GetMenuByType(entry.menuId)` and treated the
  returned `TileMenu*` as a `Menu*`:
  - `menu->tile` (`+0x04`) read `TileMenu::children.m_pkHead` (`NiTListItem<Tile*>*`, non-null), so `g_actionable`
    passed and `close_tutorial` registered.
  - `UIUtils::GetControl` then called `Tile::GetComponentTile` on that `NiTListItem*`; its `+0x04` (`m_pkPrev`) was
    `NULL`, so `GetChild` immediately returned `nullptr` and `AdvanceNativeClose` failed with
    `CloseStep::ControlUnavailable`.
  - **Every entry in `StubMenuHandler.cpp`** (all 12 stubbed menus, not only `Tutorial`) and
    `LoveTester::GetMenuByType()` (`src/defs/LoveTesterMenu.hpp:23`) had this exact bug.
- **Secondary bug found during audit (`src/Menus/StubMenuHandler.cpp`):** `FindOpenEntry()` previously iterated
  `kEntries` in array order. Whenever a first-time `Tutorial` popup (`index 10`) opened on top of an earlier stubbed
  menu (`Barter`, `LockPick`, `PipboyRepair`, `ItemModMenu`, `Recipe`, `CompanionWheel`), `FindOpenEntry()` stayed
  pinned to the covered menu, set `g_actionable = false`, and never offered `close_tutorial`.

### What was built
- `src/utils/UIUtils.{hpp,cpp}`:
  - Added `UIUtils::GetMenuByType(uint32_t menuId)` calling `0x00A09030` under `AutoTileLock`, verifying
    `tileMenu->GetType() == Tile::kTileID_menu`, and returning `tileMenu->menu` (with
    `static_assert(offsetof(TileMenu, menu) == 0x3C)`).
  - Added `UIUtils::FindControl(Menu*, const char *path, int fallbackId)` which tries the exact XML path first, then
    falls back to a breadth-first search of the menu's tile tree by leaf tile name (ASCII case-insensitive) and then by
    `kTileValue_id` so UI mods that reparent/rename container rects still resolve reliably.
- `src/utils/ControlPath.{hpp,cpp}` + `tests/ControlPathTests.cpp`:
  - Engine-free path/matching helpers (`LeafName`, `HasParentPath`, `EqualsAsciiIgnoreCase`, `MatchesTileId`,
    `TileIsAvailable`) with host unit tests.
- `src/Menus/NativeExit.{hpp,cpp}`:
  - Wired `AdvanceNativeClose` through `UIUtils::FindControl` with an optional `exitControlId` fallback and added
    granular `_WARNING` / `_DMESSAGE` diagnostics distinguishing missing tile vs hidden/untargetable (`visible`/`target`)
    vs missing `kTileValue_id` vs fallback resolution.
- `src/Menus/StubMenuHandler.cpp`:
  - Switched `MenuOf()` from `InterfaceManager::GetMenuByType` to `UIUtils::GetMenuByType`.
  - Prioritized `Interface::GetTopMenuID()` in `FindOpenEntry()` so stacked stubbed menus (such as `Tutorial` over
    `LockPick`/`Barter`/`Recipe`/`PipboyRepair`/`ItemModMenu`/`CompanionWheel`) offer the top menu's close action.
  - Added XML-verified `exitControlId` values for all 12 entries (`Tutorial` id `3` also verified against
    `FalloutNV.exe` `TutorialMenu::HandleClick` at `0x007E8DB0` -> `0x007E8D60`).
- `src/Menus/ContainerHandler.cpp`: passed `kExitControlId = 11` (`CM_ExitButton`, `container_menu.xml`) to
  `AdvanceNativeClose`.
- `src/defs/LoveTesterMenu.hpp`: switched `LoveTester::GetMenuByType()` to `UIUtils::GetMenuByType`.

### Verified vs unverified
- **Verified locally (2026-12-30):**
  - `0x00A09030`, `0x00A03C90`, `TutorialMenu::HandleClick` (`0x007E8DB0`), `TutorialMenu::Close` (`0x007E8D60`), and
    `ShowTutorialMenu` (`0x007E88B0`) checked directly against `FalloutNV.exe` 1.4.0.525.
  - Vanilla XML paths and exit `<id>` values for all 12 stubbed menus + `ContainerMenu` verified against
    `.reference-data/extracts/menus/*.xml` (and `tutorial_menu.xml` in `Data/Fallout - Misc.bsa`).
  - `clang-format -i` applied, host unit tests passed (`bash tools/test.sh`: 487 passed, 0 failed), and 32-bit Windows
    Debug DLL compiled and linked cleanly (`just debug`).
- **Unverified (needs in-game check):**
  - Live `TutorialMenu::HandleClick(3, TM_close_button)` closure on VATS and Ammunition tutorials in game, plus other
    stubbed menus (`Barter`, `SleepWait`, etc.), stacked `Tutorial`-over-stubbed-menu switching, and modded-UI fallback
    resolution under Vanilla UI Plus / other UI overhauls.
