# 54 - Plan long routes over the game's map of navmeshes

Status: to verify (stages 1 to 5 implemented 2026-12-11; not yet run in the game)
Area: Walker / pathing (`src/itr/` pathing, `src/WalkerHandler.cpp`)
Source: designer, 2026-11-12, from the Primm wrecks (todo 48, third run)
Related: `to_verify/48-raycast-path-detours.md` (the reroute loop and the hops this would replace or back up),
`45-custom-navigation-grid.md`

## Problem
The engine's pathfinder only searches the navmesh of the cells that are loaded around the player (usually five by
five exterior cells). At the wrecks north of Primm the highway is blocked, and the way round is an underpass about
123 m further south, one row of cells outside what is loaded. So from the wrecks the pathfinder has no other route,
however many navmesh triangles are marked as avoided, and the Walker can only fail as "blocked" or guess where to go
(the hops of todo 48: head for the reachable navmesh point nearest the target in another loaded cell and look again
from there). From two cells further south the same pathfinder finds the underpass at once.

The Walker's ordinary long walks have the same root: when there is no path to the target itself it heads for the
navmesh point nearest the target in the player's own cell, cell after cell, in a straight-line sense. That works when
the straight line is roughly the way, and not when the way leads away first.

## Idea
The game keeps a map of every navmesh in the game, loaded or not, with which navmeshes border which and which doors
connect them. Plan the long route over that map: a chain of navmeshes from where she stands to the target's, skipping
a connection the Walker has found blocked. Then walk it one loaded stretch at a time with the pathfinder, the ray
check and the grid as now.

## Starting points (read, not verified in game)
- JohnnyGuitarNVSE `JG/internal/Game/Bethesda/NavMeshInfoMap.hpp` / `.cpp`: `NavMeshInfoMap` (a form) with
  `kNavMeshInfos` (form ID to info) and `kWorldNavMeshInfos` (worldspace, then cell coordinates, to the infos of that
  cell); `FindNavMeshInfoForCellKey` 0x6B7850, `FindNavMeshInfoForInteriorCell` 0x6B78B0, `FindNavMeshInfoForCell`
  0x6B77E0.
- `NavMeshInfo.hpp` (size 0x5C): `uiNavMeshID`, `uiCellCoords`, `kApproxLocation`, `kAdjacentNavMeshes`,
  `kPreferredAdjacentNavMeshes`, `kConnectedDoors`, flags (`BLOCKED`, `DISABLED`, `DOOR_PORTAL_ONLY`, `HAS_ROAD`),
  `pNavMesh` (null when not loaded).
- This project already calls `Pathing::GetPotentialNavMeshInfoForLocation` (0x6D6F40) in `src/itr/NavmeshCommands.cpp`
  and reads a path solution's `virtualNodes` field in `src/itr/PathingShared.h` without using it.
- The game executable is on this machine and can be disassembled to check any of this (see the memory note on
  verifying engine facts).

## Questions to answer
1. Where is the `NavMeshInfoMap` singleton, and are the infos of unloaded cells really there with their neighbours
   filled in? Is one info one navmesh, and how many are there per exterior cell?
2. Does the engine already plan over this map? A path solution has "virtual nodes" and a first and last "loaded
   virtual node" index. Find out what `PathManager::Solve` returns for a target in an unloaded cell, what
   `incompletePath` means, and whether a request can ask for a partial route. If the engine does the long-range part
   itself, the Walker may only have to stop rejecting such solutions and follow them.
3. How coarse is the map? A navmesh as big as a cell cannot say that the highway inside it is blocked while the
   ground beside it is not. Is a border between two navmeshes described well enough (which edge, where) to mark one
   crossing as blocked and keep another?
4. What does a step over the map cost in walking distance? `kApproxLocation` is one point per navmesh; is there
   anything better for a cost?
5. Doors: `kConnectedDoors` links interiors and exteriors. Could the same plan replace the "head for the door that
   leads toward the quest target" logic, or should it stay separate?
6. How does the result reach the pathfinder? As a target point inside the next navmesh of the chain (a better version
   of the hops), or as avoid nodes that push it the right way?

## Work (after the research)
1. Engine-free core in `src/Movement/` with host tests: a graph of navmesh nodes and connections, a shortest-route
   search that can skip blocked connections, and choosing the next point to walk to.
2. Engine side: reading the map into that graph (once per worldspace, it does not change), and marking a connection
   blocked when the reroute loop of todo 48 finds no way in the loaded area.
3. Walker: use the chain for the snap target instead of "nearest navmesh point in my cell", on by default, with the
   hops of todo 48 as the fallback when the map gives nothing.

## Done when
A design note `docs/design/long-range-navmesh-map.md` answers the questions with evidence, and the designer has
decided whether to build it. If built: from the wrecks north of Primm she walks to the underpass and into Primm
without hops.

## Research (2026-11-13)

`docs/design/long-range-navmesh-map.md` answers the six questions from the game executable, the reference
declarations and the navmesh records of `FalloutNV.esm`. Nothing was built or run in the game.

- The engine already plans over this map on every path request, and its triangle search then stays inside the chain
  of navmeshes it chose. Avoid nodes cannot change the chain.
- That is why the pathfinder had no other way at the wrecks: the highway navmesh joins the next one through a single
  triangle at the wrecks, and the way round (west of the highway, south, and back east) lies in loaded cells but
  outside the engine's chain. The underpass is a second way round, one row outside the loaded cells.
- Recommended: build it in five stages (the note's work breakdown): log the engine's chain, an engine-free chain
  search that can leave out a blocked crossing, the engine's map behind it, the Walker following our chain leg by
  leg where the hops start now (hops stay as the fallback), and a better snap target for targets off the navmesh.
- The work list above is superseded by the note's: no copy of the map is needed.

Decisions (designer, 2026-12-11): build all five stages; apply to every walk including combat approaches; keep
replanning silent to Neuro (log only, same as hops).

## Result (2026-12-11)

Implemented all five stages of `docs/design/long-range-navmesh-map.md`:

- **Stage 1**: `VirtualPathingNodeLayout` (size `0x30`) and `NavMeshInfoLayout` (size `0x5C`, field offsets
  `static_assert`ed) in `src/itr/PathingShared.h`; `Pathing::BuildPath` populates `chain`, `firstLoaded`, `lastLoaded`,
  `solved`, `incomplete` and `nodeNavmesh` before early returns; `RouteDebug::DescribeChain` formats the chain;
  `WalkerHandler` logs `Walker engine chain: ...` and `Walker path search: ...` when `NWalkerDebug 1 1` is on.
- **Stage 2**: Engine-free `src/Movement/NavChain.hpp`/`.cpp` (`Graph`, A* `Search` with engine weights 3x / 1x / 0.1x
  and 6000 expansion cap, `BlockedLinks` capped at 16 unordered pairs, `BlockedCrossing`, `FirstBlockedCrossing`,
  `BlockedRouteNode`, `Follower` with 4-plan budget, `FormatChain`) and host unit tests in `tests/NavChainTests.cpp`.
- **Stage 3**: Engine adapter `src/utils/NavMeshMap.hpp`/`.cpp` (`NavmeshAt`, `EngineGraph`, `CrossingPoint` over
  loaded border triangles skipping ledge-up edge type 1, `NearestInfoLocation`, `DescribeNeighbours`) and `NWalkerMap`
  console aid in `src/Debug/WalkerProbe.cpp`.
- **Stage 4**: `WalkerHandler.cpp` records blocked crossings per interior/worldspace (`g_blockedLinks`), plans and
  follows alternate chains leg by leg on every walk (including combat approaches) after rerouting finds no other way
  (keeping hops as fallback for quest walks), proactively starts on the alternate chain when a later walk's engine
  chain uses a crossing already known blocked in the same space, replans on failed/blocked legs or when off-chain,
  tracks progress by route length during chain walks, preserves chain state across exterior cell crossings, and adds
  `NWalkerDetour 5` ("everything but the map").
- **Stage 5**: `WorldUtils::LoadedCellAt` plus improved off-navmesh snap fallback in `ResolveNavigationPoint`: target's
  loaded cell first, then loaded neighbour cells around it sorted by distance, then `NavMeshMap::NearestInfoLocation`
  over the 3x3 cells around the target (`0x6D6F60`), and only then the player's own cell.

### Checks run
- `bash tools/test.sh`: 414 tests run, 0 failed (`RouteDebugTests` + 12 new `NavChainTests`).
- `just debug` (32-bit Windows MSVC 19.52 over Wine): clean build and deploy at every stage.

### Unverified in game
- Live `NavMeshInfoMap` layout and contents with DLC/mods loaded, `Solve` behaviour for unloaded destinations,
  `CrossingPoint` border-triangle traversal (including ledge-up filtering), whether the west-of-highway route around
  the Primm wrecks is walkable in game, tuning numbers (6000 expansions, 16 blocked links, 4 plans/walk), and
  interiors with multiple navmeshes.

### Manual in-game checklist
1. **Stage 1 (chain logging)**: Enable `NWalkerDebug 1 1`.
   - Start a quest walk several cells away; confirm `Walker engine chain:` logs a chain longer than `loaded I..J`.
   - At the Primm wrecks, confirm `Walker engine chain:` shows `00177B22 > 00177B31 > 00177B2D`.
   - Walk toward a door two cells away; note whether `Solve returned false` or `an incomplete path` logs.
2. **Stage 3 (`NWalkerMap`)**: Stand on the highway north of the Primm wrecks and run `NWalkerMap`.
   - Confirm it logs navmesh `00177B22`, five neighbours, and `00177B31` with `1 border triangle(s)`, plus the map chain
     if a walk is active.
3. **Stage 4 (chain following)**:
   - Run the quest walk from the Primm wrecks to Mojave Express. Expected: grid, reroute `no other way`, then
     `Walker map: the crossing from 00177B22 to 00177B31 is blocked; another way over 7 navmeshes: ...`, she walks west
     and round with no `Walker hop` line and reaches the door.
   - Start the same walk a second time without reloading: confirm she starts on the alternate chain at once.
   - Reload the save and start the walk again: confirm `g_blockedLinks` was cleared (she does not start on the chain
     until rediscovering the wrecks).
   - Test a truly cut-off target: confirm she fails as `Blocked` after at most 4 plans.
   - Run `NWalkerDetour 5` and repeat from a fresh load: confirm map planning is skipped and hops take over.
   - Test a non-quest move/interact or combat approach past a blocked crossing: confirm map planning triggers there too,
     silently (no extra Neuro context message).
4. **Stage 5 (off-navmesh snap)**:
   - Start a walk to a door or container two cells away that previously logged `heading for the closest navmesh point`
     and stopped at the player's cell edge; confirm it now builds one continuous route to the navmesh point beside the
     target.
   - Test a target on an unreachable island navmesh; confirm it still falls back to the player's cell without looping.
