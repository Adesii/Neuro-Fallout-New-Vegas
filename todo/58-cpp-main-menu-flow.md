# 58 - Replace the main menu flow with a C++ handler

Status: open
Area: Menus (new `src/Menus/StartMenuHandler.*`, `src/MenuHandler.cpp`, `src/Menus/MessagePopupHandler.cpp`, `scripts/Neuro_FNV.esm/NeuroMainMenuScript.gek`)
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

## Open questions (for the designer)
1. Should the C++ main-menu handler stay fully automatic (Continue if available, otherwise New Game, confirming
   automatically), or should Neuro be given actions on the main menu (e.g., choose Continue vs New Game)?
2. Should main-menu auto-entry run immediately on reaching the title screen even if NeuroSDK is not connected yet, or
   only after Neuro connects?
3. Should the `GameMode` block in `NeuroMainMenuScript.gek` (`NeuroStartMessage`) stay in the ESM or be dropped when
   removing the `MenuMode 4` script?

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
