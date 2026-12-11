#pragma once

// Engine side of the navmesh-map chain planner (todo 54): reads the game's NavMeshInfoMap directly through
// NavChain::Graph without copying it, resolves points to navmesh form IDs, and picks concrete crossing points
// from loaded navmeshes' border triangles. Main thread only.
// Evidence and verified addresses: docs/design/long-range-navmesh-map.md.

#include "Gamebryo/NiPoint3.hpp"
#include "Movement/NavChain.hpp"
#include <cstdint>
#include <vector>

class TESObjectCELL;
class TESWorldSpace;

namespace NavMeshMap {

// Resolves `point` to a navmesh form ID using a stack PathingLocation (0x6DCEE0 / 0x6DD6F0), reading
// `.navMeshInfo->navMeshId`. Works for both loaded and unloaded exterior cells when `worldSpace` is given.
// Returns 0 when no navmesh info covers the location.
uint32_t NavmeshAt(const NiPoint3 &point, TESObjectCELL *cell, TESWorldSpace *worldSpace);

// Reads the engine's NavMeshInfoMap (TES::GetNavMeshInfoMap 0x45AF00, GetNavMeshInfo 0x693D70) directly.
// Keeps no pointers between frames; every query resolves form IDs on demand.
class EngineGraph : public NavChain::Graph {
public:
  void Neighbours(uint32_t id, std::vector<NavChain::Link> &out) const override;
  bool Position(uint32_t id, NavChain::Point &out) const override;
};

// Picks a walkable point to cross from navmesh `from` to neighbouring navmesh `to`, nearest `near`.
// When `from` is loaded, inspects border triangles whose edge connects to `to` (excluding type 1, ledge up) and
// returns the centroid of the triangle on the `to` side when `to` is loaded, or on the `from` side otherwise;
// returns false if `from` is loaded and has no usable border triangle to `to`.
// When `from` is not loaded, returns `to`'s approximate location.
bool CrossingPoint(uint32_t from, uint32_t to, const NiPoint3 &nearPoint, NiPoint3 &out);

// Approximate location of the navmesh info nearest `point` in `worldSpace` among the target cell and the eight
// exterior cells around it (via 0x6D6F60), or in `interiorCell` (via 0x6D6F40). Used by Stage 5 when the target's
// surroundings are not loaded.
bool NearestInfoLocation(const NiPoint3 &point, TESObjectCELL *interiorCell, TESWorldSpace *worldSpace, NiPoint3 &out,
                         uint32_t *outNavmeshId = nullptr);

// Diagnostic summary of one neighbour of a navmesh (for NWalkerMap).
struct NeighbourSummary {
  uint32_t id = 0;
  bool preferred = false;
  bool loaded = false;
  int borderTriangles = -1; // -1 when `from` is not loaded
  int ledgeUpTriangles = 0;
  NiPoint3 approxLocation = {0.0f, 0.0f, 0.0f};
};

// Lists `from`'s neighbours with loaded state and border-triangle counts (for NWalkerMap).
std::vector<NeighbourSummary> DescribeNeighbours(uint32_t from);

} // namespace NavMeshMap
