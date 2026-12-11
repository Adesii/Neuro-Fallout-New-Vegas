# Long routes over the game's map of navmeshes (todo 54)

Research 2026-11-13; stages 1 to 5 implemented 2026-12-11 (not yet run in the game).

## Result in short

1. **The engine already plans over the map.** Every path request first searches the map of all navmeshes in the game
   (loaded or not) for a chain of navmeshes from start to target, and only then searches triangles. The chain is in
   the solution the Walker already receives (`virtualNodes`) and nobody reads it.
2. **The triangle search stays inside that chain.** On its first attempt it may only cross into navmeshes that are in
   the chain. The Walker's avoid spheres make triangles expensive, not impassable, so the first attempt always
   succeeds and the engine never looks at any other navmesh. The chain itself is chosen by straight-line distances
   and cannot be influenced by a request.
3. **That, not unloaded cells, is why the pathfinder had "no other way" at the Primm wrecks.** The highway navmesh
   north of the wrecks joins the one south of them through a single triangle, 3.5 m from where the grid's searches
   ended. The game file has another way to the Mojave Express inside the cells that were loaded (west of the
   highway, south, and back east); the engine's chain does not contain it. Hop 1 of the run of 2026-11-12 landed on that
   other way by luck, and the pathfinder then found a route of 145 m.
4. **Recommendation: build it, smaller than the todo sketched.** Search the same map ourselves with the blocked
   crossing left out, and walk our chain one navmesh at a time, each leg an ordinary path request. No copy of the
   map, no new engine calls beyond three lookups. Separately, fix the snap target for targets that are off the
   navmesh, which is what makes ordinary long walks go "cell after cell in a straight line". Work breakdown below.

## How findings are marked

- **exe**: read in the disassembly of `FalloutNV.exe` 1.4.0.525 (sha256 `b1f47995...71b3d5`, the file named in the
  memory note). Addresses are from that file.
- **refs**: declared in JohnnyGuitarNVSE 5361798 (`JG/internal/Game/Bethesda/`, LGPL-2.1, facts only), JIP-LN-NVSE
  5a30ac4 or yUI-NVSE 77387be. Where a line says exe and refs, they agree.
- **file**: counted from the `NAVI` and `NAVM` records of the installed `FalloutNV.esm` with a throw-away parser.
  Vanilla master only: DLC and mods are not counted. Nothing from the file is in this repository.
- **model**: a replay on the file's triangles with straight lines between triangle centres. It shows which
  navmeshes connect, not what the engine's search returns.
- **log**: `neuro-fnv.log` in the game folder, run of 2026-11-12 20:18 to 20:46.
- **assumption**: not established by any of the above. Everything about behaviour in a running game is an assumption
  until the designer has seen it, including what is marked exe.

Words: an **info** is the map's entry for one navmesh (`NavMeshInfo`); a **chain** is a list of infos from start to
target; a **crossing** is the border between two neighbouring navmeshes. One cell is 4096 units, 58.5 m.

## 1. Where is the map, and what is in it?

- The map is `TES + 0xBC`; the `TES` singleton is `*(TES**)0x11DEA10`. The getter `TES::GetNavMeshInfoMap` is
  0x45AF00 and creates the map (0x40 bytes, constructor 0x6B5C30) if it is missing. (exe, refs)
- `NavMeshInfoMap` layout: `bOld` 0x18, form ID to info map 0x1C (10009 buckets), worldspace to cell coordinates to
  info array 0x2C (103 buckets), `bInit` 0x3C. Interior cells are kept under worldspace key 0. Lookups:
  `FindNavMeshInfoForCellKey` 0x6B7850 (world, coordinates), `FindNavMeshInfoForInteriorCell` 0x6B78B0,
  `FindNavMeshInfoForCell` 0x6B77E0, `GetNavMeshInfo(formID)` 0x693D70 (all thiscall on the map). The cdecl wrappers
  0x6D6F40 (cell) and 0x6D6F60 (world, coordinates) fetch the map themselves; this project already calls the first.
  The coordinate key is `(x << 16) | (y & 0xFFFF)`, the same key `NavmeshCommands.cpp` builds. (exe, refs, file)
- The whole map is loaded from the `NAVI` record when the game data loads (`NavMeshInfoMap::Load`, 0x6B5D80), not
  with the cells. One `NVMI` subrecord makes one info (0x6B4B50): flags, navmesh form ID, parent space form ID, cell
  coordinates, approximate location, bounds when flag 0x20 is set, preferred percentage. One `NVCI` subrecord fills
  its neighbours (0x6B51A0): the standard neighbours are looked up and stored as info pointers at +0x24, the
  preferred ones at +0x34, the door form IDs at +0x44. An init pass (0x6B63C0) resolves the parent space, drops infos
  whose space is missing, files every info under its worldspace and cell, and turns door IDs into references. (exe)
- So yes: the infos of unloaded cells are there with their neighbours. Only `pNavMesh` (+0x54) is null until the
  cell loads. `NavMeshInfo` is 0x5C bytes: navmesh ID 0x00, parent space ID 0x04, flags 0x08, cell coordinates 0x0C,
  approximate location 0x10, parent space pointer 0x1C, preferred percentage 0x20, neighbours 0x24, preferred
  neighbours 0x34, doors 0x44, navmesh 0x54, bounds 0x58. (exe, refs)
- One info is one navmesh: 4771 `NVMI`, 4771 `NVCI` and 4771 `NAVM` records. 4037 are in the Mojave worldspace
  (000DA726), in 2590 cells: 1665 cells have one navmesh, 594 two, 207 three, 124 four to eight. The extra ones are
  mostly small pieces (a ledge, a roof, a ditch). (file)
- Neighbours in the Mojave worldspace: 139 infos have none, most have two to four, the most is twelve. 12,540
  directed links in the whole file, none to a missing info, ten not mirrored. 3669 of the 4037 form one connected
  piece; 368 sit in 180 small islands. (file)
- Flags in the file are only 0 or 0x20 (has bounds); no info is stored blocked or disabled. In the Mojave
  worldspace every cell with several navmeshes has exactly one info without bounds and bounds on all the others
  (925 cells, 1447 infos with bounds): the main navmesh and its pieces. Cells with one navmesh have none. (file)
- Not checked: that a running game with DLC and mods holds the same map (the loader merges `NAVI` records from
  several files; the merge at 0x6B5AB0 was not read). (assumption)

## 2. Does the engine already plan over the map?

Yes. `PathManager::Solve` (0x6D0900) dispatches on the request type; a standard request goes to a builder object
(0x6C8D30, run by 0x6C8E10). (exe)

**Step 1: the chain.** When the solution has no virtual nodes yet, the builder takes the info of the start and of the
destination and runs an A* over infos (0x6C94C0, search object 0x6B8340 / 0x6B8C50, expansion 0x6B8490, loop
0x6B9180). (exe)

- A step to a neighbour costs 3 x the straight distance between the two approximate locations (the real start and
  destination points at the two ends); a step to a preferred neighbour costs 1 x. The estimate to the goal is
  0.1 x the straight distance. A factor between 0.1 and 1 from the navmesh's preferred percentage scales the step;
  it is 1 for the 4725 infos whose percentage is 0.
- Doors are steps too when the request may open doors: each door of the info (+0x44), through its linked door, to
  the navmesh named by the linked door's `ExtraNavMeshPortal` (extra type 0x5A). Locked doors are skipped or cost
  409,600 more, depending on the request.
- There is no limit on nodes or distance and no test of any flag on a neighbour. When the goal is not reached the
  search hands back the chain to the info that got nearest and reports failure.
- The chain becomes the solution's `virtualNodes` (0x30 bytes each: flags, a `PathingLocation`, a door): the start
  with its real position (0x6C90D0), one node per navmesh in between with only the navmesh and its approximate
  location (0x6C9920), door nodes (0x6C9A70, 0x6C99C0), the destination with its real position.
- A solution that already has virtual nodes skips this step (0x6C8E4F) and goes straight to step 2 with the chain
  it was given.

**Step 2: the loaded stretch.** 0x6CA0E0 finds the run of virtual nodes, from the start, whose cell exists and has
state 6 at cell+0x26 (0x6C9FC0; that 6 means "loaded" is an assumption), stores it as
`firstLoadedVirtualNodeIndex` / `lastLoadedVirtualNodeIndex`, and builds real path nodes for that run only. When the
run ends before the destination, the goal is a triangle of the last loaded navmesh that borders the next navmesh of
the chain, the one nearest the destination (0x6CAC90, 0x6CE2D0, border triangles from 0x697590). (exe)

**The triangle search is confined to the chain.** 0x6CC5E0 collects the navmesh of every virtual node into a list
and hands it to the triangle search; the expansion (0x6A6FA0, at 0x6A6FFB to 0x6A706D) skips any edge that leads
into a navmesh whose info is not in the list. Only when that search does not reach its goal does a second attempt
add every loaded navmesh (0x6D91D0, attempt 1 of the request's retry count). The retry count is 3 by default and the
builder this project calls (0x9DBC90) leaves it there. (exe)

What `Solve` returns for a target in an unloaded cell:

- The destination first has to resolve to an info (0x6DD280, 0x6DD6F0). A cell with one navmesh: that one. A cell
  with several, not loaded: the one whose bounds contain the point (0x69BEA0); else the one with bounds nearest the
  point when that is within a threshold (16384 at 0x106CD60, probably 128 units squared); else the one without
  bounds. So any point in a cell that has a navmesh resolves. (exe)
- Then: true, with nodes for the loaded stretch, ending at the border toward the next navmesh of the chain.
  `incompletePath` is not set by this. (exe; what the node list looks like in a real game is an assumption)
- A cell with no navmesh at all gives no info and no chain. A fallback for different spaces (0x6C9B20, not read)
  runs; presumably the result is false. (assumption)
- When the start's cell is not loaded: true with no nodes (0x6CA149). (exe)
- A destination in a **loaded** cell that is not on a triangle is a different matter: the goal must then be found
  among nearby triangles within the request's radius (0x6CAC90 from 0x6CAE96; the Walker passes 0, which becomes
  the default of 25 units at 0x119E4BC), and when none qualifies the request fails. That, not distance, is the
  likely reason for "no path to the door itself" in the log. (exe for the code path, assumption for the cause)
- A destination given with a worldspace takes its cell coordinates from the point; the cell passed in is ignored
  (0x6DD2A7 to 0x6DD2F1). So the Walker's marker, which keeps the player's cell, already makes correct requests for
  far points. (exe)
- `incompletePath` (solution+0x40, set through 0x6C9FA0) means the triangle search did not reach the end of its
  stretch and the nodes lead to the nearest triangle it did reach, or that two navmeshes that follow each other in
  the chain do not border each other (0x6CA94D). Not every branch that sets it was traced. (exe)
- Can a request ask for a partial route? It already does: `bAllowIncompletePath` (request+0x9B) is 1 from the
  constructor (0x6E2530) and the builder does not change it. `Pathing::BuildPath` throws such solutions away. They
  are "as near as the search got", not "as far as is loaded"; the second is the loaded stretch above and is not
  marked incomplete.

So the engine does the long-range part, and the Walker mostly need not reject anything. What the engine cannot do
is change its chain: nothing in a request reaches the chain search, and avoid nodes only act on triangles.

## 3. How coarse is the map?

- A node is a navmesh, about a cell: the straight distance between neighbouring approximate locations is 3823 units
  (55 m) in the middle, 4423 (63 m) at the 90th percentile, 5592 (80 m) at most. (file)
- An info only lists its neighbours. Where two navmeshes meet is not in the map. It is in the navmesh itself, which
  exists only while its cell is loaded: each triangle edge that leaves the navmesh has an `EdgeExtraInfo` (0xC
  bytes: type, the neighbour's info, the triangle on the other side). `NavMesh::kEdgeInfos` at +0x48, edge flags in
  the low three bits of the triangle's flags, the edge's index in the neighbour slot of that edge (0x68F1D0,
  0x68F2C0, 0x693D30). The vendored `decoding.h` and `GameAPI.h` already declare these. (exe, refs)
- So: for unloaded navmeshes a crossing is a pair of navmeshes and nothing finer. For loaded ones it is a set of
  border triangles with positions. Around Primm the borders range from one triangle (the wrecks) to thirteen
  triangles over 31 m. (file)
- A blockage inside one navmesh cannot be said on the map at all. The reroute loop of todo 48 covers that part: it
  marks triangles until the pathfinder runs through marked ground. Only then does the question become "which
  crossing can she not get to", and that the map can say.
- Edge types 1 and 2 (ledge up, ledge down) are one-way; the engine's search does not go up a ledge (0x6A70C1).
  Six of 2468 links around Primm are ledges. The map lists both directions regardless. (exe, file)

## 4. What does a step cost?

- The only position in an info is the approximate location (all but 2 of 4037 lie inside their own cell). The bounds
  (a box and a coarse outline, on the small pieces only) add nothing useful for a cost. (file)
- The engine uses that same straight line, times 3. Using the engine's weights means that with nothing blocked our
  chain is the engine's, which is what we want.
- It is coarse but it ranks. With the wrecks' crossing blocked the two real ways round score 63,735 (west of the
  highway and back east, 303 m of straight lines) and 65,945 (the low ground and the underpass, 314 m); on the
  triangles they are about 306 m and 346 m. The order is right; a 13 % difference shows as 3 %. (model)
- That is enough: the cost only picks which chain to try. The length of what she walks comes from the pathfinder
  leg by leg, and a chain that turns out not to be walkable has its crossing blocked and is planned again.
- A search over the whole worldspace is small: corner to corner expands 4027 infos and takes 8 ms in Python.

## 5. Doors

- `kConnectedDoors` lists the load doors on a navmesh (687 infos, 1100 doors in the file), and the engine's chain
  search walks through them. (exe, file)
- The quest route's door comes from somewhere else: the quest target's `teleportLinks`, the engine's own door route
  for the compass, read in `GameplayHandler.cpp` (`FindEntryDoor`). It is already the engine's answer, it names the
  door Neuro is told about, and it works for targets the map cannot place.
- Keep them separate. The map plan works inside one worldspace or one interior, toward whatever the quest logic
  names (the target, or the door). Door steps in our own chain are not part of the first build.

## 6. How does the result reach the pathfinder?

Not as avoid nodes: they act on triangles inside the engine's chain and cannot move the search into another navmesh.

- **As a target point in the next navmesh of our chain (recommended).** A request from navmesh A to a point in its
  neighbour B gets the engine chain A > B, so the triangle search may use exactly those two, with the avoid spheres
  still in force. Only calls the project already makes. The hops proved the mechanics: the request to a point in
  another loaded cell worked twice in the run of 2026-11-12. (log)
- **As the chain itself (later, not in the first build).** Fill the solution's virtual nodes with our chain before
  calling `Solve`, which then skips its own chain search (0x6C8E4F) and builds the loaded stretch along ours: one
  request, several navmeshes, the engine's own choice of crossing. The appenders are thiscall on the solution:
  0x6C90D0 (a `PathingLocation` with a real position) and 0x6C9920 (an info). Read from their one caller only;
  never called from outside the engine as far as the references show.

## The Primm wrecks, replayed

Navmeshes by form ID; cell coordinates in brackets. (file, model, log)

- She stood on 00177B22 (-15,-12), the highway. The Mojave Express door is on 00177B2D (-14,-13). South of the wrecks
  the highway is 00177B31 (-15,-13).
- 00177B22 borders 00177B31 through one triangle, centre (-59201, -49075). The grid's searches ended at
  (-59440, -49136), 3.5 m away. That triangle is the gap the wrecks fill.
- The engine's chain is 00177B22 > 00177B31 > 00177B2D (cost 21,125; anything else is above 65,000). Confined to
  those three, the only way is the gap. With cost-1000 spheres on it the route still exists, so the search succeeds,
  never widens, and the reroute loop sees a route through marked ground: "no other way".
- With that one crossing blocked, the same search over the map gives 00177B22 > 00177B23 (-16,-12) > 00177B33
  (-16,-13) > 00177B32 (-15,-13) > 00177B3F (-15,-14) > 00177B3E (-14,-14) > 00177B2D. Every cell of it is within
  the five by five around (-15,-12). On the triangles that way is about 306 m.
- Hop 1 went to (-61622, -51453), which is on 00177B33, by a route of 104 m. From there the pathfinder found 145 m
  to the point beside the door: its chain from 00177B33 no longer contains the gap. The walk then ended in a fight
  and a reload 40 s later, so it is not known whether she would have arrived.
- The underpass is real as well: with the crossing to 00177B23 also blocked the chain is 00177B22 > 00177B2F >
  00177B40 > 00177B54 (-15,-15) > 00177B3F > 00177B3E > 00177B2D, crossing at y about -57,400 to -57,900, one row
  outside the loaded cells, about 346 m. It is the second way round, not the only one.
- This corrects the reading in `raycast-path-detours.md` ("why the pathfinder does not see the underpass"). Whether
  the stretch through 00177B32 is walkable in the game is not known; the pathfinder's 145 m route says its navmesh
  is.

## Recommendation

Build it, in the stages below, on by default, with the hops kept as the fallback.

- It replaces a guess with a route. The hop picks "the reachable navmesh point nearest the target in another loaded
  cell"; at the wrecks that happened to lie on the way round. The chain search finds that way on purpose, and says
  so when there is none.
- It is small. The search runs directly on the engine's infos through an engine-free interface, a few hundred
  nodes at most for a walk; nothing is copied or saved. Engine side: three lookups and field reads at offsets
  verified above.
- It does not need unloaded cells to pay off (the wrecks are solved inside the loaded area), and it handles them
  when they matter (the underpass chain), because the map covers the whole worldspace.
- Stage 5 is a separate, cheaper change that probably matters more for ordinary long walks than the chain does.

Not recommended: copying the map into our own graph "once per worldspace" (the infos are already a graph);
parsing the game files at run time; hooking the engine's chain search; raising the avoid cost to force the retry
(an infinite cost inside an A* is not a clean "impassable", and the retry then searches everything loaded with no
control over the result).

Decisions for the designer:

1. Build it?
2. For every walk, or only quest walks like the hops? A chain is a real route, not a guess, so every walk is
   defensible; a long way round on a plain "go to that crate" may still surprise.
3. Should Neuro be told when the Walker takes another way round (the hops say nothing)?

## Work breakdown

Each stage builds, passes `bash tools/test.sh`, and is committed on its own. Read `.claude/rules` for the Walker
files touched; follow `CLAUDE.md` (features on by default, real values over guesses, no invented offsets: every
offset below is from the evidence table, add nothing that is not).

### Stage 1: see the engine's chain (no change in behaviour)

Purpose: turn the assumptions of question 2 into log lines the designer can send.

1. `src/itr/PathingShared.h`: add `VirtualPathingNodeLayout` (`UINT32 flags; PathingLocationLayout location;
   TESObjectREFR *teleportDoor;`, `static_assert` size 0x30) and make `PathingSolutionLayout::virtualNodes` a
   `BSSimpleArrayLayout<VirtualPathingNodeLayout>`. Flags: 1 has a navmesh, 2 has a real position, 4 is a door.
2. Same file: `NavMeshInfoLayout` with the fields and offsets of question 1 and a `static_assert` on each offset
   and on the size 0x5C. Own names, a comment naming the exe addresses and the JG file. No JG code.
3. `Pathing::PathResult` (`PathingCommands.h`): add `chain` (per virtual node: navmesh form ID or 0, flags, whether
   its info's `pNavMesh` is non-null), `firstLoaded`, `lastLoaded`, `solved` (what `Solve` returned), `incomplete`,
   and `nodeNavmesh` (the navmesh form ID of each route node, from `pathingLocation.navMeshInfo`).
   `BuildPath` fills them before its early returns, so a failed search still reports why.
4. `WalkerHandler.cpp`: with route logging on (`NWalkerDebug 1 1`), one line whenever the chain differs from the
   last one logged: `Walker engine chain: N navmeshes, loaded I..J: 00177B22 > 00177B31 > ...`; and when a search
   fails, `Walker path search: Solve returned false` or `... an incomplete path`.
5. Tests: none possible on the host (engine reads). `tests/RouteDebugTests.cpp` gets a case only if the line is
   formatted in `RouteDebug`.

In-game checks: (a) quest walk to a target several cells away: chain longer than the loaded stretch, route ends
near the edge of the loaded cells; (b) at the wrecks: `00177B22 > 00177B31 > 00177B2D`; (c) a door as target from a
cell away: which failure line appears.

### Stage 2: engine-free core

`src/Movement/NavChain.hpp` / `.cpp`, `tests/NavChainTests.cpp` (add both to `tests/CMakeLists.txt`). Modelled on
`PathProbe` (a small interface the engine side implements, policy and numbers in a `Settings` struct).

- `struct Link { uint32_t to; bool preferred; };`
- `class Graph { virtual void Neighbours(uint32_t id, std::vector<Link> &out) const = 0; virtual bool
  Position(uint32_t id, Point &out) const = 0; };`
- `Result Search(const Graph &, uint32_t from, Point fromPoint, uint32_t to, Point toPoint, const BlockedLinks &,
  const Settings &)`: A* with the engine's weights (3 x distance, 1 x for a preferred link, estimate 0.1 x), the
  real points at the two ends, a blocked link skipped in both directions, at most `Settings::maxExpanded` (6000)
  nodes. Returns the chain of ids, or not found.
- `class BlockedLinks`: unordered pairs, at most 16 (oldest dropped), `Add`, `Contains`, `Clear`. Cleared where
  `PathProbe::BlockMemory` is cleared (leaving the interior or worldspace, a load).
- `std::optional<std::pair<uint32_t, uint32_t>> BlockedCrossing(const std::vector<uint32_t> &routeNavmesh, size_t
  blockedNode, const std::vector<uint32_t> &engineChain)`: the first two different navmesh ids that follow each
  other in the route at or after the blocked node; when the rest of the route stays on one navmesh, that navmesh
  and its successor in the engine's chain; nothing when neither exists.
- `class Follower`: holds a chain. `Update(uint32_t hereNavmesh)` returns `Leg{next id, following id or 0}`,
  `Arrived` (she is on the last navmesh) or `Lost` (she is on a navmesh that is not in the chain). Being further
  along the chain than expected is not lost. A budget of 4 plans a walk (`MayReplan`, `NoteReplan`).
- Tests on a hand-built graph: shortest chain; blocked link avoided; both ways round blocked; preferred link
  wins; start equals target; unknown id; the expansion cap; the three `BlockedCrossing` cases; `Follower` advancing,
  skipping ahead, lost, budget.

### Stage 3: the engine's map behind that interface

`src/utils/NavMeshMap.hpp` / `.cpp` (new; not adapted from itr-nvse, so not under `src/itr/`).

- `uint32_t NavmeshAt(const NiPoint3 &, TESObjectCELL *, TESWorldSpace *)`: a stack `PathingLocation` (0x6DCEE0),
  `ResolveTriangle` (0x6DD6F0), then the form ID of `.navMeshInfo`; 0 when there is none. This is
  `Pathing::PointOnNavmesh` reading one more field.
- `class EngineGraph : public NavChain::Graph`: id is the navmesh form ID. Info from id through
  `GetNavMeshInfo` (0x693D70) on the map from `TES::GetNavMeshInfoMap` (0x45AF00). Neighbours: the pointer arrays
  at +0x24 and +0x34 (`BSSimpleArrayLayout<NavMeshInfoLayout *>`), skipping null entries and infos with flag 0x10.
  Position: +0x10. Ids only are kept between frames, never pointers.
- `bool CrossingPoint(uint32_t from, uint32_t to, const NiPoint3 &near, NiPoint3 &out)`: when `from`'s navmesh is
  loaded (take the `NavMeshPtr` with 0x69AD00 as `GatherCellCover` does), go through its triangles with any of the
  low three flag bits set; for each such edge read `kEdgeInfos[neighbour slot]`; keep edges whose info is `to` and
  whose type is not 1; `out` is the centre of the triangle on the other side when `to` is loaded, else of this
  one; of several, the one nearest `near`. When `from` is not loaded, `out` is `to`'s approximate location.
- Main thread only. Console aid in `src/Debug/WalkerProbe.cpp`: `NWalkerMap` logs her navmesh, its neighbours with
  the number of border triangles each, and the chain to the current walk target (takes the next free opcode).

In-game check: `NWalkerMap` at the wrecks prints 00177B22 and five neighbours, 00177B31 with one border triangle.

### Stage 4: the Walker follows a chain

In `WalkerHandler.cpp`, at the two places that now call `StartHopSearch` after the reroute loop finds no other way:

1. Work out the blocked crossing (`NavChain::BlockedCrossing` on the last result's `nodeNavmesh`, the index of the
   blocked route node and its `chain`), add it to the walk's `BlockedLinks`, and search from her navmesh to the
   target's (`NavmeshAt` for both).
2. Found: start a chain walk and log `Walker map: the crossing from A to B is blocked; another way over N navmeshes:
   ...`. Not found, or no crossing, or the budget is spent: the hops as now, then the `Blocked` failure.
3. While a chain walk is on, `ResolveNavigationPoint` paths to the leg's point (`CrossingPoint(next, following,
   target)`, or the target itself on the last navmesh) the way it paths to a hop's point. Each route search calls
   `Follower::Update` with her navmesh; `Arrived` ends the chain walk and the target is pathed to directly; `Lost`
   plans again from where she is.
4. A leg whose request fails, or on which the reroute loop again finds no other way, blocks that leg's crossing and
   plans again. Stuck recovery, the grid and the path check run on a leg as on any route.
5. The progress stall measures the route's length during a chain walk, as it does during a hop.
6. `NWalkerDetour 0` switches it off with the rest of the path check; add form `5`, "everything but the map", for
   comparison. Update the command's help text and `raycast-path-detours.md`.
7. Which walks may do this follows the designer's answer to decision 2 (until then: the walks that may hop).

In-game checks: the quest walk from the wrecks. Expected: grid, `no other way`, `Walker map: the crossing from
00177B22 to 00177B31 is blocked; another way over 7 navmeshes`, she walks west and round, no `Walker hop` line.
Then: a second walk without loading starts on the chain at once; after a load it does not; a target that really is
cut off ends in `Blocked` after at most four plans; `NWalkerDetour 5` gives the old behaviour.

### Stage 5: a better target when there is no path to the target itself

Independent of stages 2 to 4; needs stage 1's answers first.

Today `ResolveNavigationPoint` snaps to the nearest navmesh triangle in the **player's** cell. For a door or
container that stands off the navmesh in another loaded cell, that is the edge of her own cell on the straight line
(the log of 2026-11-12 shows it: no path to the door itself from two cells away, a path at once to the navmesh point
2 m from it). Per question 2 a target in an unloaded cell should not have this problem; stage 1 shows whether that
holds.

1. When the request to the target fails and the target's cell is loaded (`WorldUtils::CellAt`): take
   `GetClosestNavMeshTriangle` in the target's cell and path to that.
2. When that fails too, or the target's cell has no navmesh: the same in the loaded cells around the target's, and
   for a target whose surroundings are not loaded, the approximate location of the info nearest the target among
   the infos of the target's cell and the eight around it (0x6D6F60 with the worldspace and the coordinates).
3. Only then the snap in her own cell, as now.

In-game checks: a quest walk to a door two cells away that used to log `heading for the closest navmesh point`: now
one route to the place beside the door from the start, no stop at the cell edge; a target on an island navmesh
(139 infos have no neighbours) still falls back to the old snap.

## Evidence

Engine addresses read for this note (all exe; names from the references where they have one).

| Address | What |
| --- | --- |
| 0x11DEA10, +0xBC, 0x45AF00 | `TES` singleton, its map pointer, `TES::GetNavMeshInfoMap` |
| 0x6B5C30, 0x6B5D80, 0x6B63C0 | `NavMeshInfoMap` constructor, `Load`, init pass |
| 0x6B4B50, 0x6B51A0, 0x6B5490 | `NVMI` reader, `NVCI` reader, door ID to reference |
| 0x6B7850, 0x6B78B0, 0x6B77E0, 0x693D70 | the three cell lookups, `GetNavMeshInfo(formID)` |
| 0x6D6F40, 0x6D6F60 | cdecl wrappers: infos for a cell, for world and coordinates |
| 0x6D0900, 0x6D0B10, 0x6C8D30, 0x6C8E10 | `Solve`, standard solver, builder constructor and run |
| 0x6C8F50, 0x6C94C0 | build the chain, the info search's driver |
| 0x6B8340, 0x6B8C50, 0x6B8490, 0x6B9180, 0x6B8FE0 | info search: constructor, start, expansion, loop, open list |
| 0x6C90D0, 0x6C9920, 0x6C9A70, 0x6C99C0 | append a virtual node: position, info, door, after a door |
| 0x6CA0E0, 0x6C9FC0, 0x6CA500, 0x6CA850 | loaded stretch: build, find the run, split it, path each part |
| 0x6CB950, 0x6CAC90, 0x6CE2D0, 0x697590 | path one part, its goal, the crossing point, border triangles |
| 0x6CC5E0, 0x6CD670, 0x6A6B70, 0x6A6FA0, 0x6D91D0 | triangle search: retries, run, setup, expansion, all loaded |
| 0x6DD280, 0x6DD6F0, 0x6DD4F0, 0x6DD540, 0x69BEA0 | `PathingLocation`: setup, resolve, cell, info; point in bounds |
| 0x6E2420, 0x9DBC90, 0x6C9FA0 | request constructor (defaults), request builder, set `incompletePath` |
| 0x68F1D0, 0x68F2C0, 0x693D30, 0x68EFB0 | edge has extra info, its index, the edge info, navmesh's info |

Constants: 3.0 (0x1021928), 0.1 (0x101FFA0), 100.0 (0x1017A40), 0.1 (0x101E2BC), 409600.0 (0x106C238).

References read: JohnnyGuitarNVSE 5361798 `NavMeshInfoMap.hpp/.cpp`, `NavMeshInfo.hpp/.cpp`, `NavMesh.hpp`,
`EdgeExtraInfo.hpp`, `PathingLocation.hpp/.cpp`, `PathingRequest.hpp`, `PathingSolution.hpp`,
`VirtualPathingNode.hpp/.cpp`, `TES.hpp/.cpp`; JIP-LN-NVSE 5a30ac4 `nvse/GameData.h` (`TES`); yUI-NVSE 77387be
`CommonLib/Bethesda/TES.hpp`. Declarations only; no code taken.

## Checks run

- Disassembly with `objdump -d -M intel` of the executable above; the functions in the table were read, the large
  ones (0x6CB950, 0x6CC5E0, 0x6CE2D0) only as far as the statements here need.
- A parser for `NAVI` and `NAVM` of `FalloutNV.esm` (counts in questions 1, 3, 4, 5) and a replay of the Primm
  routes on the 154 navmeshes of the cells around Primm. The parser's reading of the two subrecords matches the
  loader's code field by field.
- No build, no test run, nothing in the game: no source file was changed.

## Unverified

- Everything in a running game: that the map there holds what the file holds, that `Solve` returns the loaded
  stretch for a far target as read, the node list and flags it comes back with, and what makes the request to a
  door itself fail (stage 1 is there to answer these).
- That a request from one navmesh to a point in its neighbour gets the two-navmesh chain. A cheaper chain through a
  preferred link is possible in principle (31 infos in the Mojave have preferred neighbours).
- That the way round the wrecks through 00177B32 can be walked. The navmesh says so; the navmesh also says the
  highway can.
- That cell state 6 means loaded, and that the approximate location of an info resolves to that info when its cell
  has several navmeshes (in the file 987 of the 2372 such locations do not lie in their own box alone).
- The numbers proposed here: 6000 expanded nodes, 16 blocked crossings, 4 plans a walk.
- DLC worldspaces, interiors with several navmeshes, and mods that add or cut navmeshes.

## Implementation (2026-12-11, stages 1 to 5)

Designer decisions: build all five stages; enable navmesh-map chain planning for every walk (including combat
approaches); keep chain replanning silent to Neuro (log only, like hops).

- **Stage 1** (`src/itr/PathingShared.h`, `src/itr/PathingCommands.h`/`.cpp`, `src/Movement/RouteDebug.hpp`/`.cpp`,
  `src/WalkerHandler.cpp`, `tests/RouteDebugTests.cpp`): added `VirtualPathingNodeLayout` (size `0x30`) and
  `NavMeshInfoLayout` (size `0x5C`, `static_assert` on every field offset), populated `PathResult::chain`,
  `firstLoaded`, `lastLoaded`, `solved`, `incomplete` and `nodeNavmesh` before early returns in `BuildPath`, and logged
  `Walker engine chain: ...` and `Walker path search: ...` when route logging is on (`NWalkerDebug 1 1`).
- **Stage 2** (`src/Movement/NavChain.hpp`/`.cpp`, `tests/NavChainTests.cpp`, `tests/CMakeLists.txt`): engine-free
  `NavChain::Graph`, A* `Search` (3x normal / 1x preferred / 0.1x heuristic, 6000 expansion cap), `BlockedLinks`
  (16 unordered pairs, oldest dropped), `BlockedCrossing`, `FirstBlockedCrossing`, `BlockedRouteNode`, `Follower`
  (4 plans per walk), and `FormatChain`.
- **Stage 3** (`src/utils/NavMeshMap.hpp`/`.cpp`, `src/Debug/WalkerProbe.hpp`/`.cpp`): `NavMeshMap::NavmeshAt`
  (`0x6DCEE0` / `0x6DD6F0`), `EngineGraph` (`TES::GetNavMeshInfoMap` `0x45AF00`, `GetNavMeshInfo` `0x693D70`),
  `CrossingPoint` (border triangles via `NavMesh::kEdgeInfos`, excluding edge type 1 ledge-up), `NearestInfoLocation`
  (`0x6D6F40` / `0x6D6F60`), `DescribeNeighbours`, and the `NWalkerMap` console command (registered after
  `NWalkerGrid`).
- **Stage 4** (`src/WalkerHandler.cpp`, `src/Debug/WalkerProbe.hpp`/`.cpp`, `src/utils/WorldUtils.hpp`/`.cpp`):
  space-scoped `g_blockedLinks` (cleared on space change / load), chain planning after reroute exhaustion on every walk
  (falling back to hops for quest walks, then `Blocked`), leg-by-leg steering via `CrossingPoint(current, next, aim)`
  where `aim` looks ahead toward `following` (preserving the two-navmesh engine chain `current > next` from question 6),
  proactive chain start when a later walk's engine chain crosses a link already known blocked in the same space,
  replanning on failed/blocked legs or when off-chain, route-length progress tracking during chain walks, preservation
  across exterior cell crossings, and `NWalkerDetour 5` ("everything but the map").
- **Stage 5** (`src/WalkerHandler.cpp`, `src/utils/WorldUtils.hpp`/`.cpp`): added `WorldUtils::LoadedCellAt` and
  updated `ResolveNavigationPoint`'s off-navmesh snap fallback to try the destination's loaded cell first, then the
  loaded neighbour cells around it sorted by distance, then `NavMeshMap::NearestInfoLocation` over the 3x3 cells around
  the destination, and only then the player's own cell.

Checks run on the implementation:
- `bash tools/test.sh`: 414 tests run, 0 failed (includes `RouteDebugTests` chain formatting and 12 `NavChainTests`).
- `just debug` (32-bit Windows MSVC 19.52 over Wine): built and deployed `neuro-fnv.dll` cleanly at every stage,
  verifying all `static_assert` layout checks on x86.
- Not run in the game: everything in "Unverified" above remains unverified until playtested.
