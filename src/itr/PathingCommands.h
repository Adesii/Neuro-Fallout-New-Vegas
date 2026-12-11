#pragma once

#include "GameObjects.h"
#include "itr/PathingShared.h"
#include <cstdint>
#include <vector>
namespace Pathing {

struct ChainNode {
  uint32_t navmeshId = 0;
  uint32_t flags = 0;
  bool loaded = false;
};

struct PathResult {
  bool complete = false;
  bool solved = false;
  bool incomplete = false;
  float distance = -1.0f;
  std::vector<PathPoint3> nodes;
  std::vector<uint32_t> nodeNavmesh; // parallel to `nodes`: navmesh form ID of each route node, or 0
  std::vector<ChainNode> chain;      // the solution's virtual nodes (navmesh chain planned by the engine)
  int firstLoaded = -1;
  int lastLoaded = -1;
};
// A place the pathfinder should route around: navmesh triangles whose centre lies within `radius` of `centre` cost
// (1 + cost * (1 - (distance / radius)^2)) times their length in the search. Not part of itr-nvse; see BuildPath.
struct AvoidSphere {
  PathPoint3 centre;
  float radius;
  float cost;
};
bool GetPath(TESObjectREFR *actorRef, TESObjectREFR *target, PathResult &out);
bool BuildPath(Actor *actor, TESObjectREFR *target, PathResult &out, const std::vector<AvoidSphere> *avoid = nullptr);
bool PointOnNavmesh(const PathPoint3 &point, TESObjectCELL *cell, TESWorldSpace *worldSpace);
bool __fastcall GetPointNavMesh(const TESObjectCELL *apCell, const NiPoint3 &arPointToTest, bool checkDisabled,
                                float zLimit, NiPoint4 &arOut);
void __fastcall GetClosestNavMeshTriangle(const TESObjectCELL *apCell, const NiPoint3 &arPointToTest,
                                          bool checkDisabled, float zLimit, NiPoint4 &arOut);
} // namespace Pathing
