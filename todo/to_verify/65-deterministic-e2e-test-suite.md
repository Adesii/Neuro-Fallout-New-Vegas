# 65 - Deterministic in-game E2E test suite (Tier 3 isolated fixtures + direct Neuro-SDK server)

Status: to verify
Area: Tooling / Testing (`src/Debug/TestBridge*` opt-in control bridge + `tools/e2e/` Python mock Neuro-SDK server & runner)
Source: designer, 2026-12-31
Related: `63-in-game-automated-test-harness.md`, `to_verify/checklist.md`, `to_verify/58-cpp-main-menu-flow.md`

## Problem
Host unit tests (`tools/test.sh`) only cover engine-free C++ logic, while Gary MCP playtesting (`63-in-game-automated-test-harness.md`) targets real LLM comprehension and Gary protocol diagnostics against live gameplay saves. Neither provides fast, deterministic, fully isolated end-to-end tests that verify real in-game behavior (menus, UI clicks, Walker navigation, container transfers, combat, protocol handling) from a guaranteed clean world state with zero LLM non-determinism and zero random world interference.

## Decisions (designer, 2026-12-31)
1. **Tier 3 dynamic spawning in ONE shared empty-box save:** Maintain only **one** clean empty-box save (e.g. `e2e_empty_box`, no pre-placed chests or per-scenario saves). Each test reloads that empty save (wiping all prior dynamic spawns), dynamically spawns its own containers/objects/actors via `TestBridge` (`spawn` → `PlaceAtMe`), populates exact items via `console`, and runs assertions against real Neuro-SDK traffic.
2. **Activation — environment variables only:** Activate the opt-in C++ control bridge strictly via `NEURO_FNV_E2E_PORT` (and point `libneurosdk` at the local test server via `NEURO_SDK_WS_URL`). No INI file; completely dormant with zero overhead in normal play.
3. **Runner lifecycle — attach mode:** Launch FNV once via MO2 with both environment variables set, then run the Python suite repeatedly against the live session without restarting FNV (`python3 -m tools.e2e.run --save e2e_empty_box`, no config file required).
4. **v1 chest looting scope:** Four isolated Tier 3 cases using `FalloutNV.esm`-verified defaults (`00096D5E` `MetalBox01Empty` / `"Metal Box"`, `00015169` `"Stimpak"`, `0001519E` `"Nuka-Cola"`):
   - `container_looting.basic_loot_single_item` (spawn chest with 1 item, open, verify contents, `loot_item`, verify `query_items` empty + `query_own_items` has item, `close_container`, zero stuck keys)
   - `container_looting.empty_container` (spawn empty chest, open, assert `"It is empty."`, `close_container`)
   - `container_looting.stacked_item_quantity_menu` (spawn stack >= 6 triggering `QuantityMenu`, verify full stack transfer)
   - `container_looting.loot_all` (spawn multiple distinct items, invoke `loot_all`, handle both auto-close and manual-close container behavior)

## Result (2026-12-31)

### What was built
- **Engine-free protocol module (`src/Debug/TestBridgeProtocol.{hpp,cpp}`):**
  - Port parsing (`ParsePort`), hex FormID parsing (`ParseFormIdHex`), Editor ID validation (`IsSafeEditorId`), safe save-name validation (`IsSafeSaveName`), NDJSON request parsing (`ping`, `load_save`, `spawn`, `console` with optional `ref` FormID, `set_start_menu_auto`), JSON escaping, and response serialization.
  - Host unit tests in `tests/TestBridgeProtocolTests.cpp` (registered in `tests/CMakeLists.txt`).
- **Opt-in C++ runtime bridge (`src/Debug/TestBridge.{hpp,cpp}`):**
  - Dormant unless `NEURO_FNV_E2E_PORT` is set to a valid TCP port (1..65535).
  - Non-blocking loopback (`127.0.0.1`) NDJSON TCP server ticked on `kMessage_MainGameLoop` (`src/plugin.cpp`):
    - `ping`: reports `ready`, `neuro_connected`, `start_menu_auto`, `top_menu`, `cell`, `player_pos`, and `DIHookControl` `held_keys`.
    - `load_save`: runs `RunScriptLine2("LoadGame \"...\"", nullptr, true)` on the main thread and completes on `kMessage_PostLoadGame` (30 s timeout).
    - `spawn`: resolves a base form by hex FormID (`TESForm::GetFormByNumericID`) or Editor ID (`TESForm::GetFormByEditorID`), spawns it relative to `PlayerCharacter` via engine `PlaceAtMe` (`0x5C4B30`, verified in JIP-LN-NVSE `internal/jip_core.h` and itr-nvse `commands/ImperativeCommands.cpp`), and returns `{ref, name, pos}`.
    - `console`: runs commands via `RunScriptLine2(..., callingRef, true)` (supporting per-command `ref` FormID targeting dynamically spawned `FFxxxxxx` references).
    - `set_start_menu_auto`: toggles `Menus::StartMenuHandler::SetAutoEnabled()` (paused on boot while `TestBridge` is active; unchanged in normal play).
  - Exposes read-only `NeuroSDK::IsConnected()` in `src/NeuroSDK.hpp`.
- **Python E2E harness & chest looting suite (`tools/e2e/`):**
  - `tools/e2e/neuro_server.py`: In-process async Neuro-SDK WebSocket server (`websockets`), full timestamped transcript, `wait_for_actions` / `wait_for_actions_absent` / `wait_for_context` / `call_action`, plus `parse_nearby_objects` and `parse_item_listing` matching `neuro-fnv` formatting.
  - `tools/e2e/bridge_client.py`: Async loopback NDJSON client for `TestBridge` (`ping`, `load_save`, `spawn`, `console`, `set_start_menu_auto`).
  - `tools/e2e/config.py`, `tools/e2e/harness.py`, `tools/e2e/test_container_looting.py`, `tools/e2e/run.py`, `tools/e2e/README.md`, `tools/e2e/fixtures/looting.example.json`: Zero-config CLI (`python3 -m tools.e2e.run --save e2e_empty_box`) with optional JSON overrides, `spawn_container(...)` helper, and failure dumps (SDK transcript + bridge ping + `neuro-fnv.log` excerpt).
  - `tools/e2e/test_runner_unit.py`: Offline unit tests exercising parsers, config defaults/overrides, and all 4 dynamically-spawned looting scenarios against a simulated TCP+WebSocket game.

### Checks run
- Verified default vanilla base FormIDs directly from `FalloutNV.esm` (`00096D5E` `MetalBox01Empty` / `"Metal Box"`, `00015169` `"Stimpak"`, `0001519E` `"Nuka-Cola"`).
- `clang-format -i` on all new/modified C++ files.
- `bash tools/test.sh` — **495 test(s) run, 0 failed** (including 8 `TestBridge.*` tests).
- `python3 -m unittest tools/e2e/test_runner_unit.py -v` — **5 tests passed** (including full simulated-game run of all 4 dynamically-spawned looting cases).
- `just debug` (real 32-bit MSVC over Wine) — **compiled, linked, and deployed `neuro-fnv.dll` cleanly**.

### Unverified in game
- Running `g_consoleInterface->RunScriptLine2("LoadGame \"...\"", nullptr, true)` from `kMessage_MainGameLoop` (both while already in-game and from the title screen) has not yet been tested live in FNV.
- Spawning a container via `PlaceAtMe` (`0x5C4B30`) on `PlayerCharacter` inside an empty cell and immediately mutating its inventory via `RunScriptLine2("additem ...", spawnedRef, true)` before `query_nearby` / `interact_with_object` has not yet been tested live in FNV (verify placement distance/height, Walker reachability, and immediate inventory refresh).
- None of the 4 chest looting E2E cases have been executed against real FNV yet.

## Manual in-game checks
1. **Normal play unaffected:** Launch FNV normally (without `NEURO_FNV_E2E_PORT` set). Confirm `neuro-fnv.log` has no `TestBridge:` startup lines, `StartMenuHandler` behaves normally, and normal gameplay/Gary work unchanged.
2. **Prepare ONE empty-box save:** Stand in an empty navmeshed room with ~3 m of open space ahead of the player and run `save e2e_empty_box` in the console.
3. **Run E2E suite twice back-to-back without restarting FNV:**
   ```bash
   NEURO_SDK_WS_URL=ws://127.0.0.1:8766 NEURO_FNV_E2E_PORT=8765 ./launch_mo
   python3 -m tools.e2e.run --save e2e_empty_box
   ```
   - Verify `load_save` resets cleanly between all 4 cases (wiping previous dynamically spawned containers).
   - Verify `spawn` places `"Metal Box"` cleanly in front of the player, `query_nearby` sees it, `interact_with_object` opens it, container contents match the injected items each time, `QuantityMenu` confirms the stacked transfer, and every test ends with `held_keys == 0` and gameplay actions restored.
4. **Failure diagnostics check:** Run with `--log /path/to/neuro-fnv.log` and a deliberate mismatch to confirm the runner prints the Neuro-SDK transcript, bridge `ping`, and `neuro-fnv.log` excerpt.
