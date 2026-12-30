# 59 - Properly implement the character creation screen (RaceSexMenu)

Status: open
Area: Menus (`src/Menus/CharacterEditorHandler.*`, `src/Actions/Menu/`, `src/MenuHandler.cpp`)
Source: designer, 2026-12-30
Related: `19-surgery-medical-menus.md`, `archive/31-menu-window-lifecycle-fixes.md`

## Problem
At the start of a new game in Doc Mitchell's house, the character appearance editor (`RaceSexMenu`, `Interface::RaceMenu`,
menu id `1036`) is currently only a blind auto-skip stub in `src/Menus/CharacterEditorHandler.cpp`: it clicks
`NOGLOW_BRANCH/RSM_Background/RSM_next_button` every 500 ms until the menu closes.

Neuro receives no context about the character creation screen and cannot make any choices for her character's
appearance (sex, race, presets, hair, facial features, etc.), even though the rest of the Goodsprings intro sequence
already has dedicated handlers (`TextEditHandler` for name, `SpecialAllocationHandler` for the Vigor Tester,
`CharGenHandler` for tag skills, and `TraitsHandler` for traits).

## Goal
Replace the auto-skip stub in `CharacterEditorHandler` with a proper Neuro-driven menu handler so Neuro can inspect and
customize her character on the startup character creation screen and explicitly finish when she is happy with it.

## Notes
- **Verify `RaceSexMenu` structure and controls first:** `libs/nvse/JG/nvse/GameUI.h` currently only exposes `TESNPC *npc`
  (`+0xD8`), `UpdatePlayerHead()`, and `RaceSexMenu::Get()` (`0x11DA634`), with opaque `unk028[44]` / `unk0DC[37]`.
  Inspect `extracts/menus/chargen/race_sex_menu.xml` and reference plugins (JIP-LN-NVSE, JohnnyGuitarNVSE,
  FalloutNVAccess, NVSE) for the real tile hierarchy, category/option lists, slider controls, randomize/preset/done
  buttons, and menu fields. Never invent offsets, tile paths, or slider mechanics.
- **Coordinate with `todo/19-surgery-medical-menus.md`:** `Interface::RaceMenu` (id `1036`) is shared between initial
  character creation and Barber/Surgery modes (alongside `Interface::Surgery`, id `1054`). Whichever task is
  implemented first must verify how FNV distinguishes initial Doc Mitchell character creation from Barber and Surgery
  invocations and guard/dispatch cleanly so the two handlers never collide.
- **Modal stacking during character creation:** In Doc Mitchell's house, `RaceSexMenu` can open alongside or transition
  into `TextEditMenu` ("Enter character name.") and `MessageMenu` confirmation popups (e.g., finishing character
  creation or switching presets/sex). Preserve `MenuHandler.cpp`'s obstructed/unobstructed pattern so any covering popup
  or text prompt cleanly takes the process-wide action force without stale windows or premature timeouts.
- **Keep the action surface Neuro-friendly:** Raw FaceGen has dozens of micro-sliders that would drown Neuro's context
  and waste turns. Prefer a clean, legible set of high-level choices — for example:
  - reading the current character summary (sex, race, current tab/category, selected hair/facial hair/preset/eyes, etc.);
  - choosing core attributes (sex, race, preset, hair style/color, beard/makeup/eyes, randomize) and optionally
    navigating categories;
  - an explicit finish action (`done_*` / confirm appearance) that clicks the Done/Next control and handles any
    confirmation transition cleanly.
- **Follow the menu-scoped `ActionWindow` pattern:** Match `SpecialAllocationHandler`, `CharGenHandler`, and
  `TraitsHandler`:
  - validate -> revalidate -> locally close/unregister window -> send `action/result` -> frame-driven visual execution
    with `ScopedState::StepTimer`, locking out window regeneration and Walker until completion;
  - expose concise, readable status in `DescribeStatus()`;
  - keep engine-free formatting, option validation, and action-state logic testable in host unit tests (`tests/`).

## Open questions (for the designer)
1. How deep should Neuro's customization options go on `RaceSexMenu`?
   - Core high-level choices only (sex, race, presets, hair, hair color, eyes, facial hair/extras, randomize, done)?
   - Or also expose fine-grained FaceGen sliders (shape/tone/age/etc.)?
2. Should `TextEditHandler` (character name prompt) stay automatic using Neuro's display name (`"Neuro"` fallback), or
   should Neuro also be able to choose a custom character name as part of startup character creation?
3. When Neuro clicks finish, should the follow-up confirmation popup ("Done? Are you sure?") still be handled by
   `MessagePopupHandler` (giving Neuro a final confirm/go-back choice) or auto-confirmed?

## Before starting
- Read `CLAUDE.md`, `docs/reference-research.md`, and `.claude/skills/neuro-fnv-actions/SKILL.md`.
- Research `extracts/menus/chargen/race_sex_menu.xml` and reference plugins (especially FalloutNVAccess, JIP-LN-NVSE,
  JohnnyGuitarNVSE) to confirm the exact `RaceSexMenu` controls, tabs, and state updates.

## Done when
- `CharacterEditorHandler` no longer auto-skips `RaceSexMenu` blindly.
- Opening `RaceSexMenu` at the start of a new game gives Neuro clear context of the current appearance options and a
  forced `ActionWindow` to customize and finish character creation.
- Covering `MessageMenu` / `TextEditMenu` prompts cleanly take priority and restore the editor if cancelled.
- Engine-free validation/formatting logic has host tests (`bash tools/test.sh`), changed files are formatted with
  `clang-format -i`, and `just debug` passes.

## Manual in-game checks
1. Start a new game and reach Doc Mitchell's appearance screen (`RaceSexMenu`): Neuro receives the screen context and
   actions instead of the menu being auto-skipped.
2. Change sex, race, preset, hair/color (or other exposed options): changes visibly update the character preview in
   game and refresh the `ActionWindow` state accurately.
3. Submit an invalid option/parameter: rejected with `success: false` and a helpful error, leaving the window active for
   retry.
4. Trigger a covering popup (e.g., finish confirmation) and choose Go Back vs Confirm: the popup cleanly claims the
   force, Go Back restores the editor window, and Confirm advances cleanly into the next intro step (name / Vigor
   Tester) with no stuck lockout or lingering window.
