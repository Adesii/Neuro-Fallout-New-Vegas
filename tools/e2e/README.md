# Deterministic E2E Test Suite (`tools/e2e`)

Runs repeatable, LLM-free end-to-end tests against a live Fallout: New Vegas instance with `neuro-fnv.dll`.

- **Neuro-SDK channel (`NEURO_SDK_WS_URL`)**: The Python runner hosts an in-process Neuro-SDK WebSocket server so `neuro-fnv.dll` runs its real action registry, menu automation, DirectInput/tile clicks, and context messages unchanged.
- **Test control bridge (`NEURO_FNV_E2E_PORT`)**: A separate, strictly opt-in localhost TCP bridge in `src/Debug/TestBridge.cpp` resets the base save (`LoadGame`), runs Tier 3 console setup commands (`removeallitems`, `additem`, ...), and reports `ping` state (`ready`, `held_keys`, etc.). When `NEURO_FNV_E2E_PORT` is unset, the bridge is completely inactive.

## 1. Prepare a clean base save (Tier 3 fixture)

Either:
- **GECK box room (cleanest):** Create a tiny navmeshed interior cell with a single named container reference (e.g. Editor ID `NeuroTestChestRef`), enter it in-game, face the chest, and run `save e2e_loot_base` in the console.
- **Vanilla quiet interior (zero GECK work):** Enter a quiet interior cell with a container in front of the player, open the console, click the container to note its hex FormID and exact display name, and run `save e2e_loot_base`.

Also verify the exact hex FormIDs and display names of two stackable items (e.g., via GECK or in-game console `help "<item>"`).

## 2. Create your local fixture config

Copy the example config (ignored by git if kept as `looting.local.json` or stored outside git):

```bash
cp tools/e2e/fixtures/looting.example.json tools/e2e/fixtures/looting.local.json
```

Fill in `base_save`, `container_name`, either `container_editor_id` or `container_form_id`, `primary_item`, `secondary_item`, and optionally `log_path` (pointing to your `neuro-fnv.log` for automatic failure excerpts).

## 3. Launch FNV once in opt-in E2E mode (attach mode)

Start Mod Organizer / FNV with both environment variables set:

```bash
NEURO_SDK_WS_URL=ws://127.0.0.1:8766 NEURO_FNV_E2E_PORT=8765 ./launch_mo
```

Notes:
- While `NEURO_FNV_E2E_PORT` is set, `StartMenuHandler` auto-Continue is paused on boot so the runner controls which save loads.
- If `LoadGame` from the title screen has issues on your setup, load any save once manually and leave FNV running—the runner will load `base_save` cleanly before each test.

## 4. Run the E2E suite

From the repository root:

```bash
python3 -m tools.e2e.run --config tools/e2e/fixtures/looting.local.json
```

Run a single test by substring:

```bash
python3 -m tools.e2e.run --config tools/e2e/fixtures/looting.local.json --filter basic_loot
```

Run the offline Python harness unit tests (no FNV required):

```bash
python3 -m unittest tools/e2e/test_runner_unit.py -v
```
