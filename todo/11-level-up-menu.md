# 11 - Level-up menu

Status: open

Menu id 1027 (`Interface::LevelUp`), XML `levelup_menu.xml` (buttons: `LUM_ContinueButton`, `LUM_BackButton`, `LUM_ResetButton`). **Deliberately not stubbed**: level-ups must be completed, not skipped, so there is no close action.

## Goal
Let Neuro spend skill points and pick perks (and see her new level) and finish the level-up.

## Notes
- Mirror the character-creation flow (`CharGenHandler`, tag skills via `select_skill`) where sensible.
- Provide queries for skills with current values and available perks with requirements.
- Decide whether to force an action when the menu opens (the game is blocked until she decides).

## Before starting
- Read `CLAUDE.md`; invoke the `neuro-fnv-actions` skill; read `docs/reference-research.md` (menu XML lives in the private
  extracts, see `.references`). Never invent control names, offsets or menu behaviour.
- This menu has **no stub** and **no close action** by design: level-ups must always be completed (`LUM_ContinueButton`,
  `LUM_BackButton`, `LUM_ResetButton`), never closed or skipped. Add a handler under `src/Menus/` and register it in
  `src/MenuHandler.cpp`.
- Follow the menu-scoped `ActionWindow` pattern (see `SpecialAllocationHandler`, `CharGenHandler`, `TraitsHandler`),
  force completion cleanly, and report what was verified versus assumed with a manual in-game checklist.
