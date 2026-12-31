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
1. **Container & Pip-Boy inventory (`ContainerHandler`, `InventoryHandler`, `PipBoyHandler`) — *(implemented, unverified live in FNV)*:**
   - `tools/e2e/test_container_looting.py` (`container_looting.*`, 9 cases): basic/empty/stacked/half-stack/clamped-quantity/loot-all (6 verified live) + new `stow_item_full_and_partial`, `pagination_and_category_filter`, `invalid_index_and_page_rejected`.
   - `tools/e2e/test_pipboy_inventory.py` (`pipboy_inventory.*`, 5 cases): `open_query_and_close`, `equip_and_unequip_weapon_and_armor`, `use_consumable_item`, `drop_single_and_stacked_item`, `pagination_over_15_items`.
2. **Idle pokes & periodic status reminders (`#06`, `#24`, `#40`) — *(implemented, unverified live in FNV)*:**
   - `tools/e2e/test_idle_and_reminders.py` (`idle_reminders.*`, 2 cases): container open & Pip-Boy open idle pokes with zero `## Status` reminders.
3. **Combat, aim, LOS & VATS (`#34`, `#42`, `#55`, `#56`, `#57`, `#29`) — *(implemented, unverified live in FNV)*:**
   - `tools/e2e/test_combat_and_vats.py` (`combat.*`, 6 cases): `query_enemies_and_ranged_kill`, `stop_attack_mid_engagement`, `unarmed_attack_closes_in_and_kills`, `cover_refuses_without_approach_and_walks_around`, `open_vats_queue_and_cancel`, `open_vats_queue_and_execute`.
4. **Navigation, doors & stuck recovery (`#25`, `#26`, `#48`, `#54`) — *(Part 1 implemented, unverified live in FNV; Part 2 arena/Primm remaining)*:**
   - `tools/e2e/test_navigation_and_stance.py` (`navigation.*`, 5 cases): `crouch_toggle_round_trip`, `query_and_search_nearby_objects`, `move_to_object_and_stop_move`, `move_to_object_reaches_target`, `obstacle_detour_around_cover`.
   - Optional Primm save test for `Walker map:` navmesh-chain completion without looping (`#54`) + Part 2 `.esp` arena topology tests still to add.
5. **Protocol & transport resilience (`#32`, `#49`) — *(implemented, unverified live in FNV)*:**
   - `tools/e2e/test_protocol_resilience.py` (`protocol.*`, 2 cases): `disconnect_mid_walk_reconnects_cleanly`, `utf8_payload_speech_finished_and_unknown_command`.
6. **Stubbed menus & closing (`#64`, `StubMenuHandler`) — *(implemented, unverified live in FNV)*:**
   - `tools/e2e/test_stub_menus.py` (`stub_menus.*`, 3 cases): `sleep_wait_open_and_close` (`ShowSleepWaitMenu 0`), `tutorial_open_and_close` (`ShowTutorialMenu 000ABC58`), `lockpick_open_and_close` (locked `metal_box` + stacked tutorial handling).
7. **Quests & course-change confirmation (`#04`, `#41`, `#50`, `#51`, `#52`) — *(not yet implemented)*:**
   - Against a standard multi-quest save (or scripted quest start), test `query_quests`, `do_current_quest`, `select_quest` confirmation decline/accept, and `move_to_object` interruption.

## Guidelines
- Prefer dynamically spawning fixtures inside the single `e2e_empty_box` save via `TestBridge` (`spawn` + `console`) rather than authoring new saves, reserving extra saves only for real-world terrain/quest scenarios that cannot be spawned.
- Verify any base FormIDs directly from `FalloutNV.esm` (never guess FormIDs or engine addresses).
- Keep every new `TestBridge` primitive strictly opt-in behind `NEURO_FNV_E2E_PORT` with host tests for engine-free protocol code.
- When an E2E test uncovers a real plugin bug, fix the plugin cleanly and keep the E2E assertion strict as a regression test.

## Done when
- The codebase and `todo/` backlog have been audited, high-value E2E suites from the list above are implemented and verified live in FNV, and remaining manual-only checks (visual overlays, alt-tab rendering, wording sign-offs) are clearly separated.
