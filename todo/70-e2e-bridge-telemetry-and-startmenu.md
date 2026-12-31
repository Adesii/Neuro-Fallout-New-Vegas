# 70 - Optional `TestBridge` engine telemetry & `StartMenuHandler` E2E tests

Status: open
Area: Tooling / Testing (`src/Debug/TestBridge*`, `tests/TestBridgeProtocolTests.cpp`, `tools/e2e/`)
Source: designer, 2026-12-31
Requirements: Small opt-in C++ additions to `src/Debug/TestBridge.*` (strictly behind `NEURO_FNV_E2E_PORT`) + host unit tests in `tests/TestBridgeProtocolTests.cpp`; for `#58` `StartMenuHandler` tests, also requires rebuilding `esms/Neuro_FNV.esm` in GECK so legacy `NeuroMainMenuScript.gek` (`MenuMode 4`) does not race C++ `StartMenuHandler`.
Related: `66-expand-e2e-test-coverage.md`, `67-e2e-empty-box-expansion.md`, `to_verify/58-cpp-main-menu-flow.md`, `63-in-game-automated-test-harness.md`

## Problem
1. Today `TestBridge` `ping` only reports `ready`, `neuro_connected`, `start_menu_auto`, `top_menu`, `cell`, `held_keys`, and `player_pos`. E2E tests for damage, radiation, VATS AP, crouch state, combat state, and stacked menus currently infer engine state indirectly from Neuro context messages instead of asserting ground-truth engine values alongside them.
2. `StartMenuHandler` (`#58`) cannot be exercised in the standard `e2e_empty_box` attach loop because `TestBridge::Initialize()` pauses auto-navigation on boot and tests assume an already-loaded save.

## Goal
Add minimal, strictly opt-in `TestBridge` telemetry fields and a dedicated `StartMenuHandler` E2E mode — while clearly separating what remains permanently manual / outside Tier 3 E2E.

## Candidate Additions

### 1. Opt-In `TestBridge` Read-Only Engine Telemetry (`src/Debug/TestBridge.*`)
Extend `PingState` (or add a read-only `inspect` op) with verified read-only engine fields:
- Player vitals: `hp`, `max_hp`, `rads`, `ap`, `max_ap`, `dead`
- Movement / stance / combat flags: `crouched` (`ActorMover` flag `0x400`), `in_combat` (`pcInCombat`), `walker_active` (`Walker::IsActive()`)
- UI state: `pipboy_mode`, active `pipboy_tab` (`Stats` / `Items` / `Data`), and visible menu stack (or top + covered menu IDs)
- **Rules**:
  - Strictly opt-in behind `NEURO_FNV_E2E_PORT` (zero effect when unset).
  - Add engine-free serialization/parsing tests in `tests/TestBridgeProtocolTests.cpp` and Python client tests in `tools/e2e/test_runner_unit.py`.
  - Never use synthetic telemetry to substitute for real Neuro context — assert **both** real Neuro messages and ground-truth engine state.

### 2. `StartMenuHandler` & Pause-Menu Safety E2E (`#58`)
*(Requires `esms/Neuro_FNV.esm` GECK rebuild retiring `NeuroMainMenuScript.gek` first.)*
- **In-game Pause-menu non-interference**:
  - While loaded in `e2e_empty_box`, open the Pause menu (with `set_start_menu_auto(true)`) → assert `StartMenuHandler` does **not** click any menu item, world actions unregister, Walker/combat pause, and after > 7 s `StatusReminder` reports `"The game is paused in the pause menu."`.
- **Exit-to-Main-Menu → auto-Continue round-trip** *(standalone runner mode/script)*:
  - From loaded game, call `set_start_menu_auto(true)` and trigger exit to main menu → verify `ResetAutomation` clears state, `StartMenuHandler` highlights & clicks `Continue`, confirms `Yes`, and `ping` returns `ready == true` without stale state or stuck keys.

### 3. Pip-Boy Stats / Data Tab Notices (`#40`, `#62`)
- If a clean deterministic way to open/switch directly to the Pip-Boy `Stats` and `Data` tabs is verified (console/input or future `#62` actions), verify non-silent tab-open context, idle poke suppression/firing, and `close_pipboy` from each tab.

## Explicitly Permanently Manual / Outside Tier 3 E2E
Do **not** try to shoehorn these into `tools/e2e/`; keep them as manual checks or Gary MCP (`todo/63`) checks:
- **D3D9 overlay rendering & camera stability** (`NWalkerDebug 1`, `#43`) and **visual chest-aim confirmation** (`#56`).
- **OS focus-loss / Alt-Tab / console (`~`)** rendering & unfocused DirectInput spoofing (`#23`, `#32`).
- **Third-party mod coexistence** (Stewie Tweaks `ClosePipboy` stack skew, DarnUI / Vanilla UI Plus tile trees).
- **Title-screen "no saves → New Game" and missing-plugin startup popup** (`#58`, requires filesystem/load-order manipulation prior to FNV process launch).
- **Subjective LLM prompt comprehension, action discoverability, and wording/tone sign-offs** (handled via Gary MCP in `63-in-game-automated-test-harness.md` and human review).

## Done when
- Any new `TestBridge` fields are formatted with `clang-format -i`, pass `bash tools/test.sh`, `just debug`, and `python3 -m unittest tools/e2e/test_runner_unit.py -v`.
- Existing E2E cases assert the new ground-truth engine fields where helpful, and `#58` Pause-menu / Exit-to-Main-Menu E2E cases pass live in FNV after the ESM rebuild.
