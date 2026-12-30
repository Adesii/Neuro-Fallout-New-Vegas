# 62 - Pip-Boy Stats and Data tabs (status, notes, radio, map)

Status: open
Area: Menus (`src/Menus/PipBoyHandler.*`, new tab handlers beside `src/Menus/InventoryHandler.*`, `src/Actions/PipBoy/`)
Source: split out from `archive/22-remaining-menus-audit.md` (designer, 2026-12-30)
Related: `archive/22-remaining-menus-audit.md`, `to_verify/40-container-open-poke.md`, `docs/inventory-management.md`

## Problem
`PipBoyHandler` currently only implements real actions on the **Items** tab (`InventoryHandler`). On the **Stats** and
**Data** tabs, `PipBoyHandler` can announce that the tab opened (state-first non-silent notice from todo 40) and let
Neuro close the Pip-Boy (`close_pipboy`), so she cannot get stuck — but she cannot actually inspect her status/limbs/
effects/SPECIAL/skills/perks/reputation, read Pip-Boy notes/holotapes, tune the radio, or use the world/local map
(e.g., fast travel or checking discovered markers).

## Goal
Add dedicated Pip-Boy tab handlers alongside `InventoryHandler` so Neuro can open and use the **Stats** and **Data**
tabs cleanly without overloading the inventory executor.

## Notes
- **Architecture:** Follow `.claude/rules/pipboy-inventory.md`. `src/Menus/PipBoyHandler.*` already owns shared
  Stats/Items/Data identification, native opening/closing (`PrepareOpen(Tab::Stats)` / `PrepareOpen(Tab::Data)`),
  350 ms step pacing, `AwaitsDecision()`, and navigation lockout. Add new tab handlers beside `InventoryHandler` rather
  than folding Stats/Data operations into `InventoryHandler`.
- **Keep overlap with gameplay actions minimal:**
  - Quest listing/selection already has dedicated gameplay actions (`query_quests`, `select_quest`, `do_current_quest`),
    so the Data -> Quests sub-tab is low priority compared to **Notes**, **Radio**, and **World Map / Fast Travel**.
  - Basic player health/radiation status already exists in `CombatHandler::BuildPlayerStatus()`, so the Stats tab should
    focus on what gameplay context does not already expose (crippled limbs, active effects/addictions, SPECIAL, skills,
    perks, faction reputation, or using Doctor's Bags/Stimpaks on limbs if desired).
- **Research first:** Inspect the private Pip-Boy menu XML (`extracts/menus/main/` — stats, map/data menus) and
  reference plugins (especially `FalloutNVAccess`, which has `StatsMenuHandler` / `MapMenuHandler` — check license
  before adapting anything; never invent offsets or tile paths).
- **Shared Pip-Boy rules:** Keep `close_pipboy` available on every ready main tab, do not issue a force window for
  normal Pip-Boy browsing (match `InventoryHandler`), preserve popup/transition lockouts, and keep formatting/paging
  logic engine-free with host tests in `tests/`.

## Open questions (for the designer)
1. Which Stats/Data capabilities are highest priority first? (e.g., **Stats summary** for limbs/effects/skills/perks,
   **Data -> Notes** for quest notes/holotapes, **Data -> World Map** for fast travel, or **Data -> Radio**?)
2. Should Neuro get gameplay-level actions to open Stats/Data directly (like `open_inventory`, e.g., `open_stats` /
   `open_map` / `open_notes`), or switch tabs once the Pip-Boy is open?

## Before starting
- Read `CLAUDE.md`, `.claude/rules/pipboy-inventory.md`, `docs/inventory-management.md`, `docs/reference-research.md`,
  and invoke the `neuro-fnv-actions` skill.
- Verify Stats and Data tab XML controls and sub-tab switching against `extracts/menus/` and reference plugins.

## Done when
- Dedicated Stats and/or Data tab handler(s) are wired beside `InventoryHandler` through `PipBoyHandler`, reusing its
  pacing, lockout, `AwaitsDecision()`, and `close_pipboy` lifecycle.
- Engine-free formatting/paging/query helpers have host tests (`bash tools/test.sh`), changed files are formatted with
  `clang-format -i`, and `just debug` passes.

## Manual in-game checks
1. Open the Stats tab (via action and manually): Neuro receives readable status/limb/effects/skills context and can
   switch sub-tabs or close cleanly with `close_pipboy`.
2. Open the Data tab (Notes / Radio / Map): Neuro can inspect notes/stations/markers, perform supported actions without
   breaking tab transitions, and close cleanly.
3. Switch between Stats, Items, and Data while the Pip-Boy is open: `InventoryHandler` and the new tab handlers hand
   off actions cleanly with no stale bindings or stuck lockouts.
4. Trigger a covering popup (e.g., fast-travel confirmation or `MessageMenu`) while on Stats/Data: popup cleanly takes
   the force and restores the tab state afterward.
