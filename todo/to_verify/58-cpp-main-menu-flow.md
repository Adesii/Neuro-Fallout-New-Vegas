# 58 - Replace the main menu flow with a C++ handler

Status: to verify
Area: Menus (`src/Menus/StartMenuHandler.*`, `src/Menus/StartMenuPolicy.*`, `src/MenuHandler.cpp`, `src/Menus/MessagePopupHandler.cpp`, `scripts/Neuro_FNV.esm/NeuroMainMenuScript.gek`)
Source: designer, 2026-12-30
Related: `archive/22-remaining-menus-audit.md`, `archive/31-menu-window-lifecycle-fixes.md`

## Problem
The main menu flow (continuing the latest save or starting a new game, clicking through its confirmation prompt, and
dismissing startup message popups) is currently driven by a GECK script (`scripts/Neuro_FNV.esm/NeuroMainMenuScript.gek`,
compiled into `esms/Neuro_FNV.esm`) running in `MenuMode 4`. Meanwhile, the C++ plugin deliberately steps aside while
`StartMenu::Get()` is non-null:
- `src/Menus/MessagePopupHandler.cpp` refuses to open whenever `StartMenu::Get()` is non-null (`GetOpenMenu()` checks
  `!StartMenu::Get()`), and `src/MenuHandler.cpp` mirrors that in `popupPresent`.
- `MenuHandler::DescribeStatus()` only reports `"The game is paused in the main menu."`.

The GECK script approach has several drawbacks:
- It relies on brittle hardcoded tile paths (`StartMenu\NOGLOW_BRANCH\main_container\lb_item_hotrect:6` for Continue,
  `:5` for New, `StartMenu\NOGLOW_BRANCH\confirm_container\Yes`), raw `MenuTapKey 200`/`208` presses, and an arbitrary
  5-second timer before clicking Continue.
- It still hooks `ShowOff:OnMenuCreate` for `NeuroPopupScriptHandlerScript` (which immediately `return`s and is dead
  code).
- `esms/Neuro_FNV.esm` is a binary file with no checked-in command to regenerate it from `scripts/`, so maintaining or
  fixing startup menu issues in GECK scripts is fragile and disconnected from the rest of the C++ menu architecture.

## Goal
Handle the entire main menu flow cleanly in C++ via a dedicated menu handler (`src/Menus/StartMenuHandler.*`) wired into
`MenuHandler::Process()`, and remove/retire the `MenuMode 4` main-menu driving logic from `NeuroMainMenuScript.gek` /
`esms/Neuro_FNV.esm`.

## Notes
- **Distinguish main menu vs in-game pause menu (critical — overlaps with `archive/22-remaining-menus-audit.md`):**
  Both todo 22 (in-game Pause/options audit) and this task touch `StartMenu` (`Interface::Start`, id `1013`, singleton
  at `0x11DAAC0` in `libs/nvse/JG/nvse/GameUI.h`), which FNV shares between the title-screen main menu and the in-game
  pause menu (`extracts/menus/options/start_menu.xml`, `StartMenu::flags` at `+0x1A8`). Verify the exact
  `StartMenu::flags` bit(s) (and/or `GameplayHandler::IsReady()` / top menu ID) against JIP-LN-NVSE, JohnnyGuitarNVSE,
  FalloutNVAccess, and `start_menu.xml` before coding. This handler owns the title-screen flow only and must **never**
  click Continue, New Game, or any option when the user or Neuro opens the in-game pause menu!
- **Read options structurally instead of hardcoded indices:** `StartMenu` exposes `ListBox<Option>` lists
  (`options084`, `options0B4`, `options0E4`, `options114`) and `confirm_container` / `main_container` tiles in
  `start_menu.xml`. Verify which list holds the main menu options and match entries by label/availability rather than
  hardcoded `:5`/`:6` indices that can shift when saves exist, DLC loads, or UI mods are installed.
- **Popups over `StartMenu`:** Missing-content warnings, corrupt/missing-save alerts, and confirmation prompts can open
  as `MessageMenu` (id `1001`) or inside `StartMenu`'s `confirm_container` while `StartMenu::Get()` is non-null. Make
  sure the new flow handles both (either inside `StartMenuHandler` or by coordinating cleanly with
  `MessagePopupHandler` / `PopupPolicy`) without leaving Neuro or the title screen deadlocked.
- **Pacing and retry safety:** Use `ScopedState::Delay` / `ScopedState::Backoff` (like `TextEditHandler` and
  `MessagePopupHandler`) instead of clicking every frame, and ensure a failed or stuck click slows down and logs clearly
  instead of looping forever.
- **Connection timing:** `NeuroSDK::MainLoop()` only runs `MenuHandler::Process()` once connected to the Neuro server
  (check `src/NeuroSDK.cpp`). Decide whether main-menu auto-entry should wait for NeuroSDK connection (as `MenuHandler`
  does today) or run independently once the game reaches the title screen.
- **ESM coordination:** Remember `CLAUDE.md` — editing `scripts/Neuro_FNV.esm/NeuroMainMenuScript.gek` does not update
  `esms/Neuro_FNV.esm`. Coordinate with the designer to disable or remove the `MenuMode 4` block in the ESM so the old
  GECK script and new C++ handler do not fight each other in game. Also check the `GameMode` block at the bottom of
  `NeuroMainMenuScript.gek` (`StopQuest NeuroMainQuest` + `ShowMessage NeuroStartMessage`) to see whether it is still
  wanted or should also be retired/replaced.
- **Engine-free logic:** Put any main-menu decision policy (e.g., Continue vs New Game selection, confirmation rules,
  retry/timeout limits) in a small engine-free helper with host tests in `tests/`.

## Decisions (designer, 2026-12-30)
1. **Fully automatic title-screen flow:** Continue if available, otherwise New Game, confirming automatically (no Neuro
   actions exposed on the main menu).
2. **Connection-gated:** Runs inside `MenuHandler::Process()` once NeuroSDK connects (not before connection).
3. **Drop the `GameMode` `NeuroStartMessage` block:** The C++ plugin already sends greeting/context on load and new
   game, so both `MenuMode 4` and `GameMode` startup message logic are retired from `NeuroMainMenuScript.gek`.

## Result
- Added engine-free `src/Menus/StartMenuPolicy.{hpp,cpp}` (`ChooseMainOption`, `ChooseConfirmButton`,
  `ChooseStartupPopupButton`, `Controller`) and host tests in `tests/StartMenuPolicyTests.cpp` (registered in
  `tests/CMakeLists.txt`):
  - Matches main-menu options structurally by trimmed, case-insensitive whole-word label (`Continue` preferred over
    `New` / `New Game`) regardless of list order or index shifts.
  - Confirms entry dialogs (`Yes`) while unconditionally refusing destructive prompts (`quit`, `exit`, `delete`,
    `overwrite`, `default`, `reset`).
  - Handles title-screen `MessageMenu` popups: always dismisses single-button popups, answers known continue-loading /
    missing-content / new-game multi-button prompts (`Yes` / `OK` / `Continue`), and leaves unknown multi-button
    popups alone rather than guessing.
  - Tracks retry pacing (`1.5 s` main menu, `1.0 s` confirm/popup, `3.0 s` post-confirm wait — all exceeding
    `StartMenu::HandleClick`'s ~500 ms debounce — slowing to `15 s` after 5 stuck attempts) and `Continue -> New Game`
    fallback (immediately on a single-button error popup after Continue, or after 2 Continue attempts).
- Added `src/Menus/StartMenuHandler.{hpp,cpp}` and wired it into `src/MenuHandler.cpp`:
  - Guards title-screen detection with three independent checks so the in-game Pause menu (`StartMenu`, id `1013` /
    `Interface::Pause` in vendored JG `GameUI.h`) is never touched: `!GameplayHandler::IsReady()`,
    `!(player && player->parentCell)`, and `main_title` (`tile034`) visible with `pause_background` (`tile05C`) hidden.
    Note: cross-checking `yUI-NVSE` (`CommonLib/Bethesda/StartMenu.hpp`) showed `StartMenu::flags` (`+0x1A8`) bit `0x2`
    is `kHasChangedSettings` rather than `kOptFlag_PauseMenu` (which lives on `StartMenu::Option::flags`), so
    `StartMenu::flags` is logged for diagnostics only and not used to distinguish main vs pause.
  - Reads live `StartMenu::options084` (`main_container`) and `StartMenu::options0E4` (`confirm_container`) rows
    filtered by `!item->byte08` and `UIUtils::IsControlAvailable(item->tile)` (requiring container `_enabled` and item
    visibility), pauses automatically when Settings/Options/SaveLoad/Downloads submenus are open, highlights the target
    row via `SetSelectedTile` + `ScrollToHighlight`, and activates via `HandleClick`.
  - Handles title-screen `MessageMenu` popups directly while keeping `MessagePopupHandler` suppressed whenever
    `StartMenu::Get()` is non-null (so Pause-menu popups remain human-only).
  - Updated `MenuHandler::DescribeStatus()` so title-screen status comes from `StartMenuHandler::DescribeStatus()` and
    in-game `StartMenu` accurately reports `"The game is paused in the pause menu."`. Also added `StartMenu::Get()` to
    `modalPresent` in `MenuHandler::Process()` so underlying menus pause cleanly behind the Pause menu.
- Retired `scripts/Neuro_FNV.esm/NeuroMainMenuScript.gek` (minimal `MenuMode 4` no-op and `GameMode` `StopQuest
  NeuroMainQuest` stub, with a note that `esms/Neuro_FNV.esm` must be updated in GECK to remove the compiled script
  blocks).

### Evidence
- Vendored `libs/nvse/JG/nvse/GameUI.h`: `StartMenu` (`0x11DAAC0`, `sizeof == 0x1D4`), `Interface::Pause = 1013`,
  `ListBox<Option>` layout (`options084`, `options0E4`, `ListBoxItem::byte08`), `ListBox::Insert` setting
  `kTileValue_id = -1`.
- Private menu XML: `extracts/menus/options/start_menu.xml` (`main_container` id 0, `settings_container` id 1,
  `options_container` id 2, `main_title` id 3, `saveload_container` id 6, `confirm_container` id 7,
  `confirm_question` id 8, `pause_background` id 13, `downloads_container` id 14, `confirm_warning` id 20) and
  `extracts/menus/prefabs/list_box_template.xml` (`target = parent._enabled && me._enabled`, `visible = listindex >= 0`).
- Reference plugins: `FalloutNVAccess` (`0694d7a8`, `src/menus/StartMenuHandler.cpp`, `docs/startmenu-class-layout.md`),
  `itr-nvse` (`cab7d9b0`, `itr-nvse/commands/StartNewGameCommand.cpp`: `StartMenu::HandleClick` ~500 ms debounce,
  `player->parentCell` title check, hover-select before click), `yUI-NVSE` (`77387bec`,
  `CommonLib/Bethesda/StartMenu.hpp`: `StartMenu::flags` vs `Option::EnumWhichMenus`), `JIP-LN-NVSE` (`5a30ac43`,
  `functions_jip/jip_fn_ui.h`: `ClickMenuButton` `HandleClick` invocation).

### Checks run
- `clang-format -i` on all changed C++ files.
- `bash tools/test.sh`: 487/487 host unit tests passed (including 10 new tests in `tests/StartMenuPolicyTests.cpp`).
- `just debug`: 32-bit Windows MSVC Debug build (`neuro-fnv.dll`) succeeded cleanly.

### Unverified (needs in-game check)
- Runtime behavior of `StartMenu::options084`/`options0E4` `SetSelectedTile` + `HandleClick` on FNV 1.4.0.525 (and
  compatibility with UI mods such as Vanilla UI Plus / Darnified UI).
- Whether `StartMenu` `main_title` (`tile034`) / `pause_background` (`tile05C`) visibility behaves identically across
  title screen, in-game Pause, and Exit-to-Main-Menu transitions.
- Real missing-content and corrupt-save `MessageMenu` popup handling over `StartMenu`.
- **ESM step required before testing:** Disable/recompile `NeuroMainMenuScript` in `esms/Neuro_FNV.esm` (via GECK) so
  the old `MenuMode 4` script does not race against `StartMenuHandler`.

## Before starting
- Read `CLAUDE.md`, `docs/reference-research.md`, and `.claude/skills/neuro-fnv-actions/SKILL.md` (if adding Neuro
  actions).
- Inspect `extracts/menus/options/start_menu.xml`, `libs/nvse/JG/nvse/GameUI.h` (`StartMenu`), and reference plugins
  (FalloutNVAccess, JIP-LN-NVSE, JohnnyGuitarNVSE) to verify `StartMenu::flags`, option lists, and confirmation
  controls. Never invent offsets, flags, or tile paths.

## Done when
- `StartMenuHandler` handles the title-screen main menu flow in C++ (Continue when a save exists, New Game when none
  exist, confirmation prompts, and startup popups) without touching the in-game pause menu.
- `NeuroMainMenuScript.gek` is updated to remove the obsolete `MenuMode 4` main-menu logic (with a clear note for the
  designer to update `esms/Neuro_FNV.esm` if needed).
- Any engine-free decision/pacing logic has host tests (`bash tools/test.sh`), code is formatted, and `just debug`
  passes.

## Manual in-game checks
1. Launch the game with existing saves (and the old ESM script disabled): C++ selects Continue, confirms if prompted,
   and loads into the save cleanly without stray held keys or repeated clicks.
2. Launch the game with no saves (or after moving saves aside): C++ falls back to New Game, confirms, and starts a new
   game cleanly.
3. Trigger a startup popup on the main menu (e.g., missing plugin/save warning): handled cleanly without deadlocking or
   conflicting with `MessagePopupHandler`.
4. Once in game, open the Pause menu (`Esc`): `StartMenuHandler` does **not** click Continue, New, or any option;
   closing the Pause menu returns normally to gameplay.
5. Exit to Main Menu from an active game: `ResetAutomation` cleans up cleanly and the main menu flow behaves as
   expected without stale state.
