#include "utils/NavMeshMap.hpp"

#include "GameObjects.h"
#include "decoding.h"
#include "itr/PathingShared.h"
#include "nvse/GameAPI.h"
#include <cfloat>
#include <cmath>
#include <cstddef>

namespace NavMeshMap {
namespace {

static_assert(sizeof(EdgeExtraInfo) == 0x0C, "EdgeExtraInfo must match engine layout");
static_assert(offsetof(NavMesh, kTriangles) == 0x38, "NavMesh::kTriangles offset mismatch");
static_assert(offsetof(NavMesh, kEdgeInfos) == 0x48, "NavMesh::kEdgeInfos offset mismatch");

constexpr int32_t kEdgeTypeLedgeUp = 1; // engine 0x6A70C1: one-way, cannot climb up

void *GetInfoMap() {
  auto *tes = TES::GetSingleton();
  if (!tes)
    return nullptr;
  return ThisCall<void *>(0x45AF00, tes); // TES::GetNavMeshInfoMap
}

NavMeshInfoLayout *GetInfo(uint32_t formId) {
  if (!formId)
    return nullptr;
  void *map = GetInfoMap();
  if (!map)
    return nullptr;
  return ThisCall<NavMeshInfoLayout *>(0x693D70, map, formId); // NavMeshInfoMap::GetNavMeshInfo
}

bool IsUsableInfo(const NavMeshInfoLayout *info) {
  return info && info->navMeshId != 0 && (info->flags & NavMeshInfoLayout::kFlagDisabled) == 0;
}

float DistanceSq3D(const NiPoint3 &a, const NiPoint3 &b) {
  const float dx = a.x - b.x;
  const float dy = a.y - b.y;
  const float dz = a.z - b.z;
  return dx * dx + dy * dy + dz * dz;
}

bool TriangleCentre(const NavMesh *mesh, uint16_t triangleIndex, NiPoint3 &out) {
  if (!mesh || triangleIndex >= mesh->GetTriangleCount())
    return false;
  const NavMeshTriangle *tri = mesh->GetTriangle(triangleIndex);
  if (!tri || (tri->uiFlags & NavMeshTriangle::DISABLED) != 0)
    return false;
  const uint32_t vertexCount = mesh->GetVertexCount();
  NiPoint3 sum = {0.0f, 0.0f, 0.0f};
  for (int corner = 0; corner < 3; ++corner) {
    const uint16_t vertexIndex = static_cast<uint16_t>(tri->sVertices[corner]);
    if (vertexIndex >= vertexCount)
      return false;
    const NiPoint3 *vertex = mesh->GetVertex(vertexIndex);
    if (!vertex)
      return false;
    sum.x += vertex->x;
    sum.y += vertex->y;
    sum.z += vertex->z;
  }
  out = {sum.x / 3.0f, sum.y / 3.0f, sum.z / 3.0f};
  return std::isfinite(out.x) && std::isfinite(out.y) && std::isfinite(out.z);
}

bool AcquireNavMesh(NavMeshInfoLayout *info, ScopedNavMeshPtr &outPtr) {
  if (!info)
    return false;
  // NavMeshInfo::GetNavMesh (0x69AD00): fills an owning NiPointer<NavMesh> from NavMeshInfo+0x54.
  return ThisCall<bool>(0x69AD00, info, outPtr.Slot()) && outPtr.Get() != nullptr;
}

void AppendLinks(const BSSimpleArrayLayout<NavMeshInfoLayout *> &arr, bool preferred,
                 std::vector<NavChain::Link> &out) {
  if (!arr.data || arr.size == 0)
    return;
  for (UINT32 index = 0; index < arr.size; ++index) {
    const NavMeshInfoLayout *neighbour = arr.data[index];
    if (!IsUsableInfo(neighbour))
      continue;
    out.push_back({neighbour->navMeshId, preferred});
  }
}

} // namespace

uint32_t NavmeshAt(const NiPoint3 &point, TESObjectCELL *cell, TESWorldSpace *worldSpace) {
  if (!cell && !worldSpace)
    return 0;
  const PathPoint3 pathPoint = {point.x, point.y, point.z};
  alignas(4) UINT8 loc[sizeof(PathingLocationLayout)] = {};
  ThisCall<void>(0x6DCEE0, loc, &pathPoint, cell, worldSpace); // PathingLocation::PathingLocation
  // Stored navMeshInfo/navMeshes are borrowed pointers; no owned references to release.
  ThisCall<bool>(0x6DD6F0, loc, 0); // PathingLocation::ResolveTriangle
  auto *layout = reinterpret_cast<const PathingLocationLayout *>(loc);
  auto *info = static_cast<const NavMeshInfoLayout *>(layout->navMeshInfo);
  return IsUsableInfo(info) ? info->navMeshId : 0;
}

void EngineGraph::Neighbours(uint32_t id, std::vector<NavChain::Link> &out) const {
  const NavMeshInfoLayout *info = GetInfo(id);
  if (!IsUsableInfo(info))
    return;
  AppendLinks(info->adjacent, false, out);
  AppendLinks(info->preferredAdjacent, true, out);
}

bool EngineGraph::Position(uint32_t id, NavChain::Point &out) const {
  const NavMeshInfoLayout *info = GetInfo(id);
  if (!IsUsableInfo(info))
    return false;
  out = {info->approxLocation.x, info->approxLocation.y, info->approxLocation.z};
  return std::isfinite(out.x) && std::isfinite(out.y) && std::isfinite(out.z);
}

bool CrossingPoint(uint32_t from, uint32_t to, const NiPoint3 &nearPoint, NiPoint3 &out) {
  NavMeshInfoLayout *fromInfo = GetInfo(from);
  NavMeshInfoLayout *toInfo = GetInfo(to);
  if (!IsUsableInfo(fromInfo) || !IsUsableInfo(toInfo))
    return false;

  ScopedNavMeshPtr fromPtr;
  if (!AcquireNavMesh(fromInfo, fromPtr)) {
    // `from` is not loaded: fall back to `to`'s approximate location.
    out = {toInfo->approxLocation.x, toInfo->approxLocation.y, toInfo->approxLocation.z};
    return std::isfinite(out.x) && std::isfinite(out.y) && std::isfinite(out.z);
  }

  const auto *fromMesh = static_cast<const NavMesh *>(fromPtr.Get());
  ScopedNavMeshPtr toPtr;
  const NavMesh *toMesh = AcquireNavMesh(toInfo, toPtr) ? static_cast<const NavMesh *>(toPtr.Get()) : nullptr;

  const uint32_t triCount = fromMesh->GetTriangleCount();
  const uint32_t edgeCount = fromMesh->kEdgeInfos.GetSize();
  bool found = false;
  float bestDistSq = FLT_MAX;
  NiPoint3 bestPoint = {0.0f, 0.0f, 0.0f};

  for (uint32_t triIndex = 0; triIndex < triCount; ++triIndex) {
    const NavMeshTriangle *tri = fromMesh->GetTriangle(static_cast<uint16_t>(triIndex));
    if (!tri || (tri->uiFlags & NavMeshTriangle::DISABLED) != 0)
      continue;
    if ((tri->uiFlags & 0x7u) == 0)
      continue;

    for (int side = 0; side < 3; ++side) {
      if ((tri->uiFlags & (1u << side)) == 0)
        continue;
      const uint16_t edgeIndex = static_cast<uint16_t>(tri->sSides[side]);
      if (edgeIndex >= edgeCount)
        continue;
      const EdgeExtraInfo &edge = fromMesh->kEdgeInfos.GetAt(edgeIndex);
      if (edge.unk000 == kEdgeTypeLedgeUp)
        continue;
      const auto *otherInfo = reinterpret_cast<const NavMeshInfoLayout *>(edge.kConnectTo.pNavMeshInfo);
      if (!otherInfo || otherInfo->navMeshId != to)
        continue;

      NiPoint3 candidate = {0.0f, 0.0f, 0.0f};
      bool haveCandidate = false;
      if (toMesh) {
        const uint16_t otherTri = static_cast<uint16_t>(edge.kConnectTo.sTriangle);
        haveCandidate = TriangleCentre(toMesh, otherTri, candidate);
      }
      if (!haveCandidate)
        haveCandidate = TriangleCentre(fromMesh, static_cast<uint16_t>(triIndex), candidate);
      if (!haveCandidate)
        continue;

      const float distSq = DistanceSq3D(candidate, nearPoint);
      if (distSq < bestDistSq) {
        bestDistSq = distSq;
        bestPoint = candidate;
        found = true;
      }
    }
  }

  if (!found)
    return false;
  out = bestPoint;
  return true;
}

bool NearestInfoLocation(const NiPoint3 &point, TESObjectCELL *interiorCell, TESWorldSpace *worldSpace, NiPoint3 &out,
                         uint32_t *outNavmeshId) {
  bool found = false;
  float bestDistSq = FLT_MAX;
  NiPoint3 bestPoint = {0.0f, 0.0f, 0.0f};
  uint32_t bestId = 0;

  auto scanArray = [&](void *container) {
    if (!container)
      return;
    const auto *infoArr = static_cast<const BSSimpleArrayLayout<NavMeshInfoLayout *> *>(container);
    if (!infoArr->data || infoArr->size == 0)
      return;
    for (UINT32 index = 0; index < infoArr->size; ++index) {
      const NavMeshInfoLayout *info = infoArr->data[index];
      if (!IsUsableInfo(info))
        continue;
      const NiPoint3 loc = {info->approxLocation.x, info->approxLocation.y, info->approxLocation.z};
      if (!std::isfinite(loc.x) || !std::isfinite(loc.y) || !std::isfinite(loc.z))
        continue;
      const float distSq = DistanceSq3D(loc, point);
      if (distSq < bestDistSq) {
        bestDistSq = distSq;
        bestPoint = loc;
        bestId = info->navMeshId;
        found = true;
      }
    }
  };

  if (interiorCell && interiorCell->IsInterior()) {
    // Pathing::GetPotentialNavMeshInfoForLocation(cell) (0x6D6F40)
    scanArray(CdeclCall<void *>(0x6D6F40, interiorCell));
  } else if (worldSpace) {
    // Pathing::GetPotentialNavMeshInfoForLocation(worldSpace, cellCoords) (0x6D6F60)
    const INT32 centreX = static_cast<INT32>(std::floor(point.x / 4096.0f));
    const INT32 centreY = static_cast<INT32>(std::floor(point.y / 4096.0f));
    for (INT32 dx = -1; dx <= 1; ++dx) {
      for (INT32 dy = -1; dy <= 1; ++dy) {
        const INT32 cellX = centreX + dx;
        const INT32 cellY = centreY + dy;
        const UINT32 key = ((static_cast<UINT32>(cellX) & 0xFFFFu) << 16) | (static_cast<UINT32>(cellY) & 0xFFFFu);
        scanArray(CdeclCall<void *>(0x6D6F60, worldSpace, key));
      }
    }
  }

  if (!found)
    return false;
  out = bestPoint;
  if (outNavmeshId)
    *outNavmeshId = bestId;
  return true;
}

std::vector<NeighbourSummary> DescribeNeighbours(uint32_t from) {
  std::vector<NeighbourSummary> out;
  NavMeshInfoLayout *fromInfo = GetInfo(from);
  if (!IsUsableInfo(fromInfo))
    return out;

  auto addFrom = [&](const BSSimpleArrayLayout<NavMeshInfoLayout *> &arr, bool preferred) {
    if (!arr.data || arr.size == 0)
      return;
    for (UINT32 index = 0; index < arr.size; ++index) {
      const NavMeshInfoLayout *neighbour = arr.data[index];
      if (!IsUsableInfo(neighbour))
        continue;
      bool merged = false;
      for (NeighbourSummary &existing : out) {
        if (existing.id == neighbour->navMeshId) {
          existing.preferred = existing.preferred || preferred;
          merged = true;
          break;
        }
      }
      if (merged)
        continue;
      NeighbourSummary summary;
      summary.id = neighbour->navMeshId;
      summary.preferred = preferred;
      summary.loaded = neighbour->navMesh != nullptr;
      summary.approxLocation = {neighbour->approxLocation.x, neighbour->approxLocation.y, neighbour->approxLocation.z};
      out.push_back(summary);
    }
  };
  addFrom(fromInfo->adjacent, false);
  addFrom(fromInfo->preferredAdjacent, true);

  ScopedNavMeshPtr fromPtr;
  if (!AcquireNavMesh(fromInfo, fromPtr))
    return out;

  for (NeighbourSummary &summary : out)
    summary.borderTriangles = 0;

  const auto *fromMesh = static_cast<const NavMesh *>(fromPtr.Get());
  const uint32_t triCount = fromMesh->GetTriangleCount();
  const uint32_t edgeCount = fromMesh->kEdgeInfos.GetSize();

  for (uint32_t triIndex = 0; triIndex < triCount; ++triIndex) {
    const NavMeshTriangle *tri = fromMesh->GetTriangle(static_cast<uint16_t>(triIndex));
    if (!tri || (tri->uiFlags & NavMeshTriangle::DISABLED) != 0)
      continue;
    if ((tri->uiFlags & 0x7u) == 0)
      continue;

    // Count each triangle at most once per neighbour.
    uint32_t countedUsable[3] = {0, 0, 0};
    uint32_t countedLedge[3] = {0, 0, 0};
    for (int side = 0; side < 3; ++side) {
      if ((tri->uiFlags & (1u << side)) == 0)
        continue;
      const uint16_t edgeIndex = static_cast<uint16_t>(tri->sSides[side]);
      if (edgeIndex >= edgeCount)
        continue;
      const EdgeExtraInfo &edge = fromMesh->kEdgeInfos.GetAt(edgeIndex);
      const auto *otherInfo = reinterpret_cast<const NavMeshInfoLayout *>(edge.kConnectTo.pNavMeshInfo);
      if (!otherInfo || otherInfo->navMeshId == 0)
        continue;
      const uint32_t otherId = otherInfo->navMeshId;
      const bool ledgeUp = edge.unk000 == kEdgeTypeLedgeUp;

      auto seenAlready = [&](uint32_t (&seen)[3]) {
        for (int s = 0; s < side; ++s)
          if (seen[s] == otherId)
            return true;
        seen[side] = otherId;
        return false;
      };
      if (ledgeUp ? seenAlready(countedLedge) : seenAlready(countedUsable))
        continue;

      for (NeighbourSummary &summary : out) {
        if (summary.id == otherId) {
          if (ledgeUp)
            ++summary.ledgeUpTriangles;
          else
            ++summary.borderTriangles;
          break;
        }
      }
    }
  }

  return out;
}

} // namespace NavMeshMap
