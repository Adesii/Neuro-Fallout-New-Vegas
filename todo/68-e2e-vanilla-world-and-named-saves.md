# 68 - E2E tests requiring vanilla `coc` cells or 1-2 named saves

Status: open
Area: Tooling / Testing (`tools/e2e/`)
Source: designer, 2026-12-31
Requirements: Current `TestBridge` + `e2e_empty_box` with vanilla `FalloutNV.esm` cell Editor IDs (`coc`), plus an optional named-save CLI/config override (e.g., `--quests-save` / `--primm-save` or `--config` extra saves) for 1-2 reusable real-world saves. **No `.esp` arena generator and no C++ changes required.**
Related: `66-expand-e2e-test-coverage.md`, `67-e2e-empty-box-expansion.md`, `69-e2e-esp-navm-arena-generator.md`, `to_verify/checklist.md`

## Problem
Several important `neuro-fnv` behaviors rely on real worldspace cells, multi-cell quest teleport links, multi-navmesh highway graphs, or pre-placed interior doors that cannot be synthesized solely with `PlaceAtMe` inside `e2e_empty_box`, yet can still be tested deterministically **today** without waiting for the offline `.esp` + `NAVM` arena generator (`69`).

## Goal
Add opt-in / tagged E2E test suites in `tools/e2e/` that either `coc` into verified vanilla `FalloutNV.esm` interiors from `e2e_empty_box` (reloading `e2e_empty_box` on the next test) or run when optional real-world saves (Goodsprings multi-quest save, Primm wrecks save) are provided.

## Candidate Suites & Cases

### 1. Vanilla `coc` Tests (Run directly from `e2e_empty_box`, zero extra saves)
- **Location / cell transitions & `SeePush` reset (`PlaceTracker`, `#28`)**:
  - From `e2e_empty_box`, execute `coc <verified vanilla interior>` (e.g., Prospector Saloon / Doc Mitchell's House) → after 1.5 s stability, assert non-silent `"You are now ..."` arrives and `SeePush` resets for the new space.
  - Execute `coc` mid-combat engagement → assert `CombatHandler` ends engagement cleanly with `StopReason::AreaChanged` and `held_keys == 0`.
- **Interim interior door traversal: closed unlocked vs. locked (`#25`)**:
  - `coc` to a small quiet vanilla interior with a known non-teleport interior door FormID, position player before it, spawn a `metal_box` on the far side:
    - `unlock` + `SetOpenState 0` → `move_to_object` opens the door automatically via `Activate` and reaches the box.
    - `lock 50` + `SetOpenState 0` → `move_to_object` fails cleanly with `"the door \"X\" is locked"`.
  - *(Interim coverage until replaced by deterministic `XLOC` rooms in todo `69`.)*
- **Casino stubbed menus (`close_slot_machine`, `close_roulette`, `#64`)**:
  - Only needed here if spawning slot/roulette activators inside `e2e_empty_box` (todo `67`) does not open `SlotMachine` / `Roulette` cleanly; `coc` to a vanilla casino cell, open each menu, verify non-silent opening context and `close_slot_machine` / `close_roulette` exit cleanly.

### 2. Goodsprings Multi-Quest Named Save (`--quests-save`, Pass 1 of `to_verify/checklist.md`)
Verifies `#04`, `#41`, `#50`, `#51`, `#52` end-to-end with real multi-cell quest targets and `teleportLinks[0].door`:
- **`query_quests` full listing (`#04`, `#41`)**:
  - Main-story quest listed first (`"main story"`), side quests (`"side quest"`), DLC (`"DLC: ..."`), grouped under `### <quest>` with consecutive IDs `1..n`, top line showing selected quest + route state, `(selected)` tag, and `neuro-fnv.log` `editor=`/`plugin=` verification.
- **`do_current_quest` first-follow overview & cross-cell door step (`#52`)**:
  - Silent `## Quest overview: <Name>` arrives once before Walker starts; cross-cell target announces `the door "X" that leads toward ...` (`IsDoorStep`), traverses the load door, and `ContinueCurrentQuest` auto-chains to the next step.
- **Course-change confirmation (`confirm_quest_change`, `#51`, `#52`)**:
  - `select_quest` Quest B while Quest A walks → forced `confirm_quest_change` naming both quests & overviews while Quest A keeps walking; decline (`"no"`) keeps Quest A unchanged; accept (`"yes"`) switches to Quest B and dedupes Quest B's overview on follow (and on stop + re-follow).
  - Menu interruption during pending `confirm_quest_change` cancels cleanly as No without force collisions.
- **Route interruption (`#50`)**:
  - `move_to_object`, `interact_with_object`, `explore`, `attack`, `open_vats` during `do_current_quest` interrupts the quest route and stays at the new target (`query_quests` shows quest still selected but route not running); contrast with `query_nearby` / `open_inventory` (non-interrupting).

### 3. Primm Wrecks Named Save (`--primm-save`, Pass 4 of `to_verify/checklist.md`)
Verifies `#48` and `#54` against real Mojave multi-navmesh highway geometry before the `.esp` arena exists:
- **NavMesh Map chain planning (`#54`)**:
  - Start quest walk from north of Primm wrecks to Mojave Express → assert `neuro-fnv.log` records `Walker map: ... another way over N navmeshes` and completes without infinite looping.
- **Blocked-crossing cache & reload clear (`#54`)**:
  - Repeat walk without reloading → takes alternate chain immediately via `g_blockedLinks`; reload save → `g_blockedLinks` cleared and wrecks are rediscovered.
- **Fallback hop mode (`NWalkerDetour 5`, `#48`, `#54`)**:
  - From fresh load, run `NWalkerDetour 5` (disables navmesh map only) → start quest walk → assert `Walker hop:` triggers cleanly, then restore `NWalkerDetour 1`.

## Runner Design Note
- Keep `--save e2e_empty_box` self-contained: tests requiring optional named saves should be skipped cleanly (or explicitly selected via `--quests-save <name>` / `--primm-save <name>` or JSON config) so default `e2e_empty_box` runs never fail when extra saves are absent.
- Verify all vanilla cell Editor IDs and door FormIDs directly from `FalloutNV.esm`.

## Done when
- Vanilla `coc` cases run cleanly under `python3 -m tools.e2e.run --save e2e_empty_box`, optional named-save cases run cleanly when their saves are passed, offline harness unit tests pass, and live runs verify them in FNV.
