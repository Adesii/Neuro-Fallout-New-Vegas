# 22 - Audit of the remaining menus (Pip-Boy tabs, options, map, credits, loading)

Status: archived (2026-12-30; Pip-Boy Stats/Data split into todo 62, title-screen StartMenu tracked in todo 58)

Menus not covered by a handler or stub and not listed in tasks 09-21: Pip-Boy Stats and Data tabs (map, radio, notes, quest list), the Pause/options menus (audio, video, gameplay), the world map, Credits, Loading, `TraitSelect`/`Trait` variants and anything else that blocks gameplay (`MenuHandler` falls back to "paused, no actions").

## Disposition (2026-12-30)
- **Pip-Boy Stats and Data tabs (status, notes, radio, map):** Split into its own open task, `todo/62-pipboy-stats-and-data-tabs.md`. State-first tab opening notices, `AwaitsDecision()`, and `close_pipboy` are already in place (todo 40).
- **StartMenu / Pause & options menus (`Pause`, `AudioMenu`, `VideoMenu`, `GamePlayMenu`):** Both this audit and `todo/58-cpp-main-menu-flow.md` touch `StartMenu` (id `1013`). Title-screen main-menu automation is owned by todo 58, which explicitly must **not** act on the in-game Pause menu; Pause/settings menus stay human-only and are described by `MenuHandler::DescribeStatus()`.
- **Credits & Loading:** Passive screens already reported by `MenuHandler::DescribeStatus()`; no Neuro actions needed.
- **Traits (`Interface::Traits`):** Already implemented in `src/Menus/TraitsHandler.cpp`.
- **Unknown menu logging:** `MenuHandler.cpp` already logs top-menu transitions (`MenuHandler top menu changed: %u -> %u`).

## Goal
List which of these Neuro can realistically meet, and for each decide: handled elsewhere, needs a stub with a close action, or needs
a real handler. Prioritise the Pip-Boy Stats/Data tabs (status, notes, map) and the Pause menu so she can never get stuck.

## Notes
- `PipBoyHandler` is designed for adding tab handlers beside `InventoryHandler` (see `.claude/rules/pipboy-inventory.md`).
- Check `MenuHandler.cpp`'s final fallback; log the top menu id when it triggers to find ones nobody has seen yet.

## Before starting
- Read `CLAUDE.md`; invoke the `neuro-fnv-actions` skill; read `docs/reference-research.md` (menu XML lives in the private
  extracts, see `.references`). Never invent control names, offsets or menu behaviour.
- The menu currently has a stub in `src/Menus/StubMenuHandler.cpp` (only a `close_*` action and a "not implemented"
  message) unless stated otherwise. Replace it: give the menu its own handler under `src/Menus/` and **delete its table row**
  in `StubMenuHandler.cpp`, then register the handler in `src/MenuHandler.cpp`.
- Follow the menu-scoped `ActionWindow` pattern (see `SpecialAllocationHandler`, `ContainerHandler`), keep `close_*`
  available, and report what was verified versus assumed with a manual in-game checklist.
