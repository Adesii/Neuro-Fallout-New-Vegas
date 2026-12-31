# 69 - Offline Python `.esp` + `NAVM` arena generator and navmesh topology E2E suite

Status: open
Area: Tooling / Testing (`tools/e2e/gen_arena.py`, `Neuro_FNV_TestArena.esp`, `tools/e2e/test_navmesh_arena.py`)
Source: designer, 2026-12-31
Requirements: Offline Python `.esp` binary compiler (`tools/e2e/gen_arena.py`) capable of generating valid FNV `TES4`, `CELL`, `REFR`, `XLOC`, `XTEL`, `NAVM`/`NVNM`, and `NAVI`/`NVMI`/`NVCI` records, **round-trip validated against a real GECK-saved `.esp`** before loading in FNV.
Related: `66-expand-e2e-test-coverage.md`, `67-e2e-empty-box-expansion.md`, `68-e2e-vanilla-world-and-named-saves.md`, `docs/design/long-range-navmesh-map.md`

## Problem
Runtime `PlaceAtMe` spawning inside `e2e_empty_box` can add Havok obstacles (`PathProbe`/`NavGrid`), containers, and actors, **but cannot create, split, or connect baked `NAVM`/`NVNM` navmesh triangles, `NAVI`/`NVMI`/`NVCI` map graphs, `XTEL` load-door portals, or `ExtraNavMeshPortal` links**. Because navmesh pathfinding and door/stuck recovery are the most fragile systems in `neuro-fnv`, those scenarios currently cannot be tested deterministically in isolation.

## Goal
1. Build `tools/e2e/gen_arena.py` to compile declarative JSON/Python arena definitions into `Neuro_FNV_TestArena.esp`.
2. Add deterministic Tier 3 E2E suites (`tools/e2e/test_navmesh_arena.py`) exercising every navmesh, verticality, door, portal, and multi-navmesh chain code path with zero reliance on vanilla Mojave/Primm saves.

## Part 1 — Offline `.esp` + `NAVM` Generator (`tools/e2e/gen_arena.py`)
- **Records & subrecords to emit**:
  - `TES4` plugin header (master `FalloutNV.esm`)
  - `CELL` interior cells (plus optional exterior/linked cell group if needed for multi-cell `NAVI` chains)
  - `REFR` placed architecture, doors, containers, markers, and obstacles
  - `XLOC` lock data on interior/load doors and containers
  - `XTEL` teleport portals linking load doors across rooms/cells
  - `NAVM` / `NVNM` real navmesh triangles, adjacency, border edges (including one-way `kEdgeTypeLedgeUp`), `ExtraNavMeshPortal` door links, and spatial lookup grid
  - `NAVI` / `NVMI` / `NVCI` navmesh info map entries for multi-navmesh `NavMeshInfoMap` / `NavChain` routing
- **Mandatory validation rule**:
  - Never guess binary layouts. Round-trip inspect and diff the generated `NVNM` / `NVMI` / `NVCI` bytes against a real GECK-saved reference `.esp` (with offline Python unit tests covering serialization & round-trip parsing) before loading `Neuro_FNV_TestArena.esp` in FNV.

## Part 2 — E2E Tests Unlocked by the Arena

### 1. Disconnected Navmesh Islands & Gaps (`#25`, `#26`, `#42`, `#55`)
- **Unbridgeable gap stuck recovery (`#25`)**: `move_to_object` to a target on a disconnected navmesh island → exercises full recovery ladder (attempts 1–6 default, 1–8 quest) → `Wander` → clean failure with `"got stuck"` or ~30 s `"never got meaningfully closer"` without looping back to attempt 1.
- **Unreachable combat target (`#55`, `#42`)**: `attack(approach=True)` against an enemy on a disconnected island or inaccessible ledge → combat ends cleanly within ~10 s with `"could not get to it"` + reason (no 20 s hang or repeating failure).

### 2. Multi-Level Floors, Ramps, Stairs, Solid Railings & One-Way Drop-Offs (`#25`, `#26`, `#48`, `#54`)
- **Wrong floor / solid railing (`#26`)**: `move_to_object` to a target on an upper balcony or behind a solid railing → fails in ~5 s with `WrongFloor` (`"not reachable from here"`).
- **Ramps & stairs false-positive check (`#25`, `#48`)**: normal walk up and down multi-level ramps/stairs → reaches target with **zero** false `"running into an obstacle"` spam or bogus detours.
- **One-way ledge exclusion (`#54`)**: room with a one-way drop-off (`kEdgeTypeLedgeUp` border edge) → verifies `NavChain` plans downward drop cleanly and never attempts to route upward across the one-way edge.

### 3. Interior Non-Teleport Doors (`XLOC` + `ExtraNavMeshPortal`, `#25`)
- **Closed unlocked door**: Walker walks toward a target behind a closed unlocked interior door → detects `GetOpenState == 3`, calls `Activate` automatically, passes through, and reaches target.
- **Closed locked door**: Walker walks toward a target behind a locked interior door (`XLOC`) → fails immediately with `DoorLocked` (`"the door \"X\" is locked"`).

### 4. Multi-Room Load Doors & Cross-Cell Transitions (`CELL` + `XTEL` + `ExtraNavMeshPortal`, `#25`, `#28`, `#50`, `#52`, `#60`, `#61`)
- **Cross-cell transition mechanics**: walk through an `XTEL` load door from Room A into Room B → verifies `PlaceTracker` immediate space-change announcement (`#28`), `SeePush` seen-set reset (`#28`), `Walker` `StuckDetector` 5 s cell-change grace window (`#25`), and `CombatHandler` `StopReason::AreaChanged`.
- **Multi-room quest routing**: once custom arena quests exist (below), deterministically test `FindEntryDoor`, `IsDoorStep` (`the door "X" that leads toward ...`), `ContinueCurrentQuest` auto-chaining across load doors, and upcoming `#60`/`#61` objective-change & target-interaction behavior.

### 5. Narrow Doorways & Tight Corners (`#25`, `#45`, `#48`)
- Narrow doorway partially obstructed by Havok clutter → exercises `PathProbe` capsule-radius sweep, `NavGrid` 32 u cell clearance, `SlideDetector` / `OscillationDetector`, and `Sidestep`/`BackOff` recovery without false deadlock.

### 6. Self-Contained Multi-Navmesh Chain Arena (`NAVI` / `NVMI` / `NVCI`, `#48`, `#54`)
- Deterministic "mini-Primm" loop: 3–4 connected navmeshes where the direct middle navmesh is choked by Havok walls/wrecks and a multi-navmesh side bypass is clear:
  - First walk discovers blockage → grid fails → reroute `no other way` → `Walker map:` plans alternate chain over N navmeshes → reaches target with zero infinite looping.
  - Second walk (no reload) hits `g_blockedLinks` cache immediately.
  - Reload clears `g_blockedLinks` and rediscovers blockage.
  - `NWalkerDetour 5` disables map and verifies `Walker hop:` fallback on a quest walk.

### 7. Optional Non-Navmesh Arena Records (Future Expansion)
If extended beyond geometry/navmesh, `gen_arena.py` can also emit controlled test records so future suites have zero dependence on vanilla quest/NPC state:
- `QUST` records for deterministic `#04`/`#41`/`#50`/`#51`/`#52`/`#60`/`#61` quest tests.
- `TERM`, `MESG`, `DIAL`/`INFO`, `CONT`, and trap records for deterministic E2E suites as unimplemented menus (`#09`–`#21`) are built.

## Done when
- `tools/e2e/gen_arena.py` passes offline round-trip binary validation unit tests against a real GECK-saved `.esp`.
- `Neuro_FNV_TestArena.esp` loads cleanly in FNV 1.4.0.525 without navmesh warnings/CTDs.
- `tools/e2e/test_navmesh_arena.py` verifies disconnected islands, verticality/`WrongFloor`, unlocked/locked interior doors, `XTEL` load doors, narrow doorways, and multi-navmesh `NavChain` routing live in FNV.
