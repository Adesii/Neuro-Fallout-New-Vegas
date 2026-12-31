# Deterministic E2E Test Suite (`tools/e2e`)

Runs repeatable, LLM-free end-to-end tests against a live Fallout: New Vegas instance with `neuro-fnv.dll` using **one shared empty-box save**. Each test dynamically spawns its own containers/items/targets via `TestBridge` (`PlaceAtMe`) and reloads the empty save between cases so nothing leaks across tests.

- **Neuro-SDK channel (`NEURO_SDK_WS_URL`)**: The Python runner hosts an in-process Neuro-SDK WebSocket server so `neuro-fnv.dll` runs its real action registry, menu automation, DirectInput/tile clicks, and context messages unchanged.
- **Test control bridge (`NEURO_FNV_E2E_PORT`)**: A separate, strictly opt-in localhost TCP bridge in `src/Debug/TestBridge.cpp` handles `load_save`, `spawn` (`PlaceAtMe` returning `{ref, name, pos}`), `console` (`additem`, `removeallitems`, …), and `ping` (`ready`, `held_keys`, …). When `NEURO_FNV_E2E_PORT` is unset, the bridge is completely inactive.

## 1. Prepare ONE empty-box save

You only need **one** clean save standing in an empty navmeshed room (a tiny flat GECK box cell, or any quiet empty vanilla interior spot):

1. Stand inside the empty room with ~3 m of open space in front of the player.
2. Open the console (`~`) and save once: `save e2e_empty_box`.

That single save is reused by every test—you do **not** need to place containers or author separate saves per scenario. Each test spawns its own `Metal Box` (`00096D5E`, `MetalBox01Empty` from `FalloutNV.esm`) right in front of the player, populates it with `Stimpak` (`00015169`) / `Nuka-Cola` (`0001519E`), and reloads `e2e_empty_box` before the next test.

## 2. Launch FNV once in opt-in E2E mode (attach mode)

Start Mod Organizer / FNV with both environment variables set:

```bash
NEURO_SDK_WS_URL=ws://127.0.0.1:8766 NEURO_FNV_E2E_PORT=8765 ./launch_mo
```

Notes:
- While `NEURO_FNV_E2E_PORT` is set, `StartMenuHandler` auto-Continue is paused on boot so the runner controls which save loads.
- If `LoadGame` from the title screen has issues on your setup, load any save once manually and leave FNV running—the runner will load `e2e_empty_box` before each test.

## 3. Run the E2E suite (no config file needed!)

From the repository root:

```bash
python3 -m tools.e2e.run --save e2e_empty_box
```

Optional flags:
- `--list` — print all available E2E test cases (with optional `--filter`) without connecting to FNV.
- `--filter <substring>` — run only matching suites or cases (e.g. `--filter container_looting`, `--filter pipboy`, `--filter combat`, `--filter navigation`, `--filter idle_reminders`, `--filter protocol`, `--filter stub_menus`).
- `--log /path/to/neuro-fnv.log` — attach `neuro-fnv.log` excerpts automatically on failures.
- `--config tools/e2e/fixtures/looting.local.json` — optional JSON overrides (copy from `tools/e2e/fixtures/looting.example.json`).

### Available suites (32 cases, all using `e2e_empty_box`)
- `container_looting.*` (9): single/empty/stacked/half-stack/clamped-quantity/loot-all, partial & full `stow_away_item`, >15-item pagination + category filters, invalid index/page rejection.
- `pipboy_inventory.*` (5): open/filter/close, weapon & armor equip/unequip, aid `use_item`, single & stacked `drop_item`, >15-item pagination.
- `idle_reminders.*` (2): container & Pip-Boy idle pokes with zero `## Status` reminders (`#06`, `#24`, `#40`).
- `navigation.*` (5): `crouch_toggle` round-trip, `query_nearby` + `search_nearby`, `move_to_object` + `stop_move`, reach target, Havok cover obstacle detour (`#45`, `#48`).
- `combat.*` (6): `query_enemies` + ranged kill, `stop_attack`, unarmed approach + kill (`#42`), cover refusal + `approach: true` (`#55`), VATS queue + cancel, VATS queue + execute.
- `protocol.*` (2): mid-walk WebSocket disconnect + zero stuck keys + auto-reconnect `FreshStatus` (`#32`, `#49`), S2C `speech_finished` + unknown command + UTF-8 action payload (`#49`).
- `stub_menus.*` (3): `ShowSleepWaitMenu 0` (`close_sleep_wait`), `ShowTutorialMenu` (`close_tutorial`, `#64`), locked container `LockPickMenu` + stacked tutorial handling (`close_lockpick`).

Run the offline Python harness unit tests (no FNV required):

```bash
python3 -m unittest tools/e2e/test_runner_unit.py -v
```
