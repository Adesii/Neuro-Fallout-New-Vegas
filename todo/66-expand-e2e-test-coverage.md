# 66 - Expand deterministic E2E test coverage across todos and codebase

Status: open
Area: Tooling / Testing (`tools/e2e/` + minimal `src/Debug/TestBridge*` primitives only where needed)
Source: designer, 2026-12-31
Related: `archive/65-deterministic-e2e-test-suite.md`, `63-in-game-automated-test-harness.md`, `to_verify/checklist.md`

## Problem
The deterministic Tier 3 E2E framework (`tools/e2e/` + `src/Debug/TestBridge.*`) is now proven in game and already caught real engine bugs on its first runs (`QuantityMenu` hover-only lookup + `currentQtt` mismatch, redundant FNV `(count)` row suffixes). However, only container looting is covered so far, while dozens of gameplay, menu, combat, navigation, quest, and protocol features in `todo/to_verify/`, `todo/archive/`, and `src/` still rely on manual playtesting.

## Goal
Systematically audit existing `todo/to_verify/` items, `todo/archive/` items, and core `src/` handlers to add fast, isolated Tier 3 E2E tests (reusing the single empty-box save `e2e_empty_box` wherever possible, and optional named saves only for real-world terrain/quest scenarios like Primm wrecks).

## Level / Arena Generation Strategy
1. **Part 1 — Runtime Scene Builder inside `e2e_empty_box` *(implemented, 2026-12-31)*:**
   - `TestBridge` `spawn` supports explicit 3D local offsets (`forward`, `right`, `up`), `yaw_deg` (`SetAngle Z`), and `scale` (`SetScale`) relative to `PlayerCharacter` position and yaw.
   - `tools/e2e/scene.py` provides `SceneObject`, `build_scene(...)`, and a `FalloutNV.esm`-verified `CATALOG` of cover statics (`sandbag_wall`, `static_crate`, `pillar`, ...), empty containers, items, weapons/ammo, and creatures.
   - Covers ~90% of scenarios (cover/LOS `#55`, Havok obstacles for `PathProbe` / `NavGrid` `#45`/`#48`, combat, multi-container rooms) with zero `.esp` rebuilds and zero FNV restarts.
2. **Part 2 — Offline Python `.esp` + `NAVM` Arena Generator *(planned — high value for navmesh testing)*:**
   - Because navmesh/pathfinding is the most fragile and critical system in `neuro-fnv`, build a Python generator (`tools/e2e/gen_arena.py`) that compiles declarative JSON/Python room definitions into `Neuro_FNV_TestArena.esp` (`TES4`, `CELL`, `REFR`, `XLOC` locks, `XTEL` load-door portals, and real `NAVM` / `NVNM` triangles + adjacency + spatial grid).
   - Enables deterministic automated tests for engine topology that runtime spawning cannot create:
     - Disconnected navmesh islands / gaps / ledges (`#25`, `#26`, `#55` unreachable failure)
     - Multi-room load doors & locked vs unlocked interior doors (`#25`)
     - Multi-level ramps/stairs and narrow doorways (`#25`, `#48`)
     - Multi-navmesh chains (`NavMeshInfoMap` / `NavChain`, `#54`)
   - **Validation rule:** Round-trip inspect and validate the generated `NVNM` binary layout directly against a real GECK-saved `Neuro_FNV_TestArena.esp` before loading in FNV.

## Candidate E2E suites to evaluate & build
1. **Container & Pip-Boy inventory (`ContainerHandler`, `InventoryHandler`, `PipBoyHandler`):**
   - Container partial-stack `loot_item` / `stow_away_item` (quantity clamping, `QuantityMenu`), >15-item pagination (`query_items` page 0/1), category filters (`Weapons`, `Consumerable`, `Misc`), invalid index rejection.
   - Pip-Boy `open_inventory` → `query_own_items` → `equip_item` / `unequip_item` → `use_item` → `drop_item` (single & stacked `QuantityMenu`) → `close_pipboy`.
2. **Idle pokes & periodic status reminders (`#06`, `#24`, `#40`):**
   - Container open idle >6–10 s triggers container-specific idle poke and zero `## Status` reminders.
   - Pip-Boy open idle triggers Pip-Boy idle poke and zero `## Status` reminders.
3. **Combat, aim, LOS & VATS (`#34`, `#42`, `#55`, `#56`, `#57`, `#29`):**
   - Spawn a creature/human target at ~10 m inside `NeuroTestBox`, give weapon + ammo via `console`, test `query_enemies`, `attack` (draw/reload gating, torso-node aim log check, hit feedback), unarmed `attack`, `stop_attack`, and `open_vats`.
   - Spawn a static obstacle between player and target to test cover refusal without `approach` and walk-around with `approach: true`.
4. **Navigation, doors & stuck recovery (`#25`, `#26`, `#48`, `#54`):**
   - Spawn interactable objects / obstacles inside `NeuroTestBox` to test `move_to_object`, `stop_move`, `crouch_toggle`, and raycast/NavGrid obstacle detours.
   - Optional Primm save test for `Walker map:` navmesh-chain completion without looping (`#54`).
5. **Protocol & transport resilience (`#32`, `#49`):**
   - Mid-walk WebSocket `disconnect()` → verify automatic reconnect, `FreshStatus`, and `ping.held_keys == 0`.
   - `send_raw()` with UTF-8 action payloads, `speech_finished`, and unknown commands (`actions/reregister_all`) → verify connection stays alive.
6. **Stubbed menus & closing (`#64`, `StubMenuHandler`):**
   - Trigger stubbed menus / tutorial popups where scriptable and verify state-first opening + `close_*` clean exit.
7. **Quests & course-change confirmation (`#04`, `#41`, `#50`, `#51`, `#52`):**
   - Against a standard multi-quest save (or scripted quest start), test `query_quests`, `do_current_quest`, `select_quest` confirmation decline/accept, and `move_to_object` interruption.

## Guidelines
- Prefer dynamically spawning fixtures inside the single `e2e_empty_box` save via `TestBridge` (`spawn` + `console`) rather than authoring new saves, reserving extra saves only for real-world terrain/quest scenarios that cannot be spawned.
- Verify any base FormIDs directly from `FalloutNV.esm` (never guess FormIDs or engine addresses).
- Keep every new `TestBridge` primitive strictly opt-in behind `NEURO_FNV_E2E_PORT` with host tests for engine-free protocol code.
- When an E2E test uncovers a real plugin bug, fix the plugin cleanly and keep the E2E assertion strict as a regression test.

## Done when
- The codebase and `todo/` backlog have been audited, high-value E2E suites from the list above are implemented and verified live in FNV, and remaining manual-only checks (visual overlays, alt-tab rendering, wording sign-offs) are clearly separated.
