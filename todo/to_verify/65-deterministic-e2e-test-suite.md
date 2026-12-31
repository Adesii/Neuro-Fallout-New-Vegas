# 65 - Deterministic in-game E2E test suite (Tier 3 isolated fixtures + direct Neuro-SDK server)

Status: to verify
Area: Tooling / Testing (`src/Debug/TestBridge*` opt-in control bridge + `tools/e2e/` Python mock Neuro-SDK server & runner)
Source: designer, 2026-12-31
Related: `63-in-game-automated-test-harness.md`, `to_verify/checklist.md`, `to_verify/58-cpp-main-menu-flow.md`

## Problem
Host unit tests (`tools/test.sh`) only cover engine-free C++ logic, while Gary MCP playtesting (`63-in-game-automated-test-harness.md`) targets real LLM comprehension and Gary protocol diagnostics against live gameplay saves. Neither provides fast, deterministic, fully isolated end-to-end tests that verify real in-game behavior (menus, UI clicks, Walker navigation, container transfers, combat, protocol handling) from a guaranteed clean world state with zero LLM non-determinism and zero random world interference.

## Decisions (designer, 2026-12-31)
1. **Tier 3 config-driven fixtures:** Start directly with Tier 3 (clean base save + per-test console setup commands wiping player & chest and injecting exact items). Keep the chest target config-driven (`container_editor_id` OR `container_form_id`) so it works immediately with a quiet vanilla interior save and drops straight into a GECK `Neuro_FNV_TestArena.esp` box cell with zero code changes.
2. **Activation — environment variables only:** Activate the opt-in C++ control bridge strictly via `NEURO_FNV_E2E_PORT` (and point `libneurosdk` at the local test server via `NEURO_SDK_WS_URL`). No INI file; completely dormant with zero overhead in normal play.
3. **Runner lifecycle — attach mode:** Launch FNV once via MO2 with both environment variables set, then run the Python suite repeatedly against the live session without restarting FNV.
4. **v1 chest looting scope:** Four isolated Tier 3 cases from the same fixture config:
   - `container_looting.basic_loot_single_item` (open, verify contents, `loot_item`, verify `query_items` empty + `query_own_items` has item, `close_container`, zero stuck keys)
   - `container_looting.empty_container` (open empty chest, assert `"It is empty."`, `close_container`)
   - `container_looting.stacked_item_quantity_menu` (loot stack >= 6 triggering `QuantityMenu`, verify full stack transfer)
   - `container_looting.loot_all` (multiple distinct items, invoke `loot_all`, handle both auto-close and manual-close container behavior)

## Result (2026-12-31)

### What was built
- **Engine-free protocol module (`src/Debug/TestBridgeProtocol.{hpp,cpp}`):**
  - Port parsing (`ParsePort`), hex FormID parsing (`ParseFormIdHex`), safe save-name validation (`IsSafeSaveName`), NDJSON request parsing (`ping`, `load_save`, `console` with optional `ref` FormID, `set_start_menu_auto`), JSON escaping, and response serialization.
  - Host unit tests in `tests/TestBridgeProtocolTests.cpp` (registered in `tests/CMakeLists.txt`).
- **Opt-in C++ runtime bridge (`src/Debug/TestBridge.{hpp,cpp}`):**
  - Dormant unless `NEURO_FNV_E2E_PORT` is set to a valid TCP port (1..65535).
  - Non-blocking loopback (`127.0.0.1`) NDJSON TCP server ticked on `kMessage_MainGameLoop` (`src/plugin.cpp`), executing `RunScriptLine2(..., callingRef, true)` on the main thread, tracking `load_save` completion via `kMessage_PostLoadGame` (handling both synchronous and asynchronous callbacks with a 30 s timeout), and reporting `ready`, `neuro_connected`, `start_menu_auto`, `top_menu`, `cell`, `player_pos`, and `DIHookControl` `held_keys` on `ping`.
  - Pauses `Menus::StartMenuHandler` auto-Continue on boot while active (`SetAutoEnabled(false)` in `src/Menus/StartMenuHandler.{hpp,cpp}`, defaulting to `true` in normal play), and exposes read-only `NeuroSDK::IsConnected()` in `src/NeuroSDK.hpp`.
- **Python E2E harness & chest looting suite (`tools/e2e/`):**
  - `tools/e2e/neuro_server.py`: In-process async Neuro-SDK WebSocket server (`websockets`), full timestamped transcript, `wait_for_actions` / `wait_for_actions_absent` / `wait_for_context` / `call_action`, plus `parse_nearby_objects` and `parse_item_listing` matching `neuro-fnv` formatting.
  - `tools/e2e/bridge_client.py`: Async loopback NDJSON client for `TestBridge`.
  - `tools/e2e/config.py` + `tools/e2e/fixtures/looting.example.json`: Config-driven Tier 3 fixture model supporting `container_editor_id` or `container_form_id` (`.local.json` ignored via `.gitignore`).
  - `tools/e2e/harness.py`, `tools/e2e/test_container_looting.py`, `tools/e2e/run.py`, `tools/e2e/README.md`: Attach-mode CLI runner with failure dumps (SDK transcript + bridge ping + `neuro-fnv.log` excerpt).
  - `tools/e2e/test_runner_unit.py`: Offline unit tests exercising parsers, config generation, and all 4 looting scenarios against a simulated TCP+WebSocket game.

### Checks run
- `clang-format -i` on all new/modified C++ files.
- `bash tools/test.sh` — **494 test(s) run, 0 failed** (including 7 new `TestBridge.*` tests).
- `python3 -m unittest tools/e2e/test_runner_unit.py -v` — **5 tests passed** (including full simulated-game run of all 4 looting scenarios).
- `just debug` (real 32-bit MSVC over Wine) — **compiled, linked, and deployed `neuro-fnv.dll` cleanly**.

### Unverified in game
- Running `g_consoleInterface->RunScriptLine2("LoadGame \"...\"", nullptr, true)` from `kMessage_MainGameLoop` (both while already in-game and from the title screen) has not yet been tested live in FNV.
- Immediate container inventory mutation via `RunScriptLine2("removeallitems" / "additem ...", callingRef, true)` right before opening the container has not yet been verified live in FNV (specifically whether the UI refreshes without leaving/re-entering the cell).
- None of the 4 chest looting E2E cases have been executed against real FNV yet.

## Manual in-game checks
1. **Normal play unaffected:** Launch FNV normally (without `NEURO_FNV_E2E_PORT` set). Confirm `neuro-fnv.log` has no `TestBridge:` startup lines, `StartMenuHandler` behaves normally, and normal gameplay/Gary work unchanged.
2. **Prepare fixture config:** Copy `tools/e2e/fixtures/looting.example.json` to `tools/e2e/fixtures/looting.local.json`, set your clean base save (`e2e_loot_base`), chest display name + `container_editor_id` or `container_form_id`, two verified stackable item FormIDs/display names, and optionally `log_path`.
3. **Run E2E suite twice back-to-back:** Launch FNV once with `NEURO_SDK_WS_URL=ws://127.0.0.1:8766 NEURO_FNV_E2E_PORT=8765 ./launch_mo`, then run `python3 -m tools.e2e.run --config tools/e2e/fixtures/looting.local.json` twice without restarting FNV:
   - Verify `load_save` resets cleanly between all 4 cases (`basic_loot_single_item`, `empty_container`, `stacked_item_quantity_menu`, `loot_all`).
   - Verify container contents reflect the exact Tier 3 console setup items each time, `QuantityMenu` confirms the stacked transfer, and every test ends with `held_keys == 0` and gameplay actions restored.
4. **Failure diagnostics check:** Temporarily put a bogus `display_name` in `looting.local.json` and run `--filter basic_loot`: verify the runner fails cleanly and prints the Neuro-SDK transcript, bridge `ping`, and `neuro-fnv.log` excerpt.
