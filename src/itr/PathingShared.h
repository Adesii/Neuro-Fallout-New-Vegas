// standalone PathingRequest/Solution machinery shared by PathingCommands and NavmeshCommands
#pragma once

#include <cstddef>

class TESObjectCELL;
class TESWorldSpace;
class TESObjectREFR;

struct PathPoint3 {
  float x;
  float y;
  float z;
};
static_assert(sizeof(PathPoint3) == 0x0C);

template <typename T> struct BSSimpleArrayLayout {
  void *vtbl;
  T *data;
  UINT32 size;
  UINT32 allocSize;
};
static_assert(sizeof(BSSimpleArrayLayout<void>) == 0x10);

// NavMeshInfo (size 0x5C): FalloutNV.exe 1.4.0.525 0x6B4B50 (NVMI loader), 0x6B51A0 (NVCI loader),
// 0x6B63C0 (init pass), 0x693D70 (GetNavMeshInfo); matches JohnnyGuitarNVSE NavMeshInfo.hpp.
struct NavMeshInfoLayout {
  static constexpr UINT32 kFlagDisabled = 0x10;
  static constexpr UINT32 kFlagHasBounds = 0x20;

  UINT32 navMeshId;
  UINT32 parentSpaceId;
  UINT32 flags;
  UINT32 cellCoords;
  PathPoint3 approxLocation;
  void *parentSpace;
  float preferredPercentage;
  BSSimpleArrayLayout<NavMeshInfoLayout *> adjacent;
  BSSimpleArrayLayout<NavMeshInfoLayout *> preferredAdjacent;
  BSSimpleArrayLayout<TESObjectREFR *> connectedDoors;
  void *navMesh;
  void *bounds;
};
static_assert(offsetof(NavMeshInfoLayout, navMeshId) == 0x00);
static_assert(offsetof(NavMeshInfoLayout, parentSpaceId) == 0x04);
static_assert(offsetof(NavMeshInfoLayout, flags) == 0x08);
static_assert(offsetof(NavMeshInfoLayout, cellCoords) == 0x0C);
static_assert(offsetof(NavMeshInfoLayout, approxLocation) == 0x10);
static_assert(offsetof(NavMeshInfoLayout, parentSpace) == 0x1C);
static_assert(offsetof(NavMeshInfoLayout, preferredPercentage) == 0x20);
static_assert(offsetof(NavMeshInfoLayout, adjacent) == 0x24);
static_assert(offsetof(NavMeshInfoLayout, preferredAdjacent) == 0x34);
static_assert(offsetof(NavMeshInfoLayout, connectedDoors) == 0x44);
static_assert(offsetof(NavMeshInfoLayout, navMesh) == 0x54);
static_assert(offsetof(NavMeshInfoLayout, bounds) == 0x58);
static_assert(sizeof(NavMeshInfoLayout) == 0x5C);

struct PathingLocationLayout {
  void *vtbl;
  PathPoint3 location;
  void *navMeshInfo;
  void *navMeshes;
  TESObjectCELL *cell;
  TESWorldSpace *worldSpace;
  UINT32 cellCoords;
  UINT16 triangle;
  UINT8 flags;
  UINT8 clientData;
};
static_assert(sizeof(PathingLocationLayout) == 0x28);

// VirtualPathingNode (size 0x30): FalloutNV.exe 1.4.0.525 0x6C90D0, 0x6C9920, 0x6C9A70, 0x6C99C0;
// matches JohnnyGuitarNVSE VirtualPathingNode.hpp. Flags: 1 has a navmesh, 2 has a real position, 4 is a door.
struct VirtualPathingNodeLayout {
  static constexpr UINT32 kFlagHasNavMesh = 1;
  static constexpr UINT32 kFlagHasPosition = 2;
  static constexpr UINT32 kFlagIsDoor = 4;

  UINT32 flags;
  PathingLocationLayout location;
  TESObjectREFR *teleportDoor;
};
static_assert(sizeof(VirtualPathingNodeLayout) == 0x30);

struct PathingNodeLayout {
  UINT32 flags;
  PathingLocationLayout pathingLocation;
  PathPoint3 tangent;
  TESObjectREFR *actionRef;
};
static_assert(sizeof(PathingNodeLayout) == 0x3C);

struct PathingSolutionLayout {
  void *vtbl;
  UINT32 refCount;
  BSSimpleArrayLayout<VirtualPathingNodeLayout> virtualNodes;
  INT32 firstLoadedVirtualNodeIndex;
  INT32 lastLoadedVirtualNodeIndex;
  BSSimpleArrayLayout<PathingNodeLayout> currentNodes;
  BSSimpleArrayLayout<UINT32> previousNodes;
  UINT8 incompletePath;
};
static_assert(sizeof(PathingSolutionLayout) == 0x44);

struct ScopedPathingRequest {
  alignas(4) UINT8 data[0xB0] = {};

  ScopedPathingRequest() {
    ThisCall<void>(0x6E2420, data); // PathingRequest ctor
  }

  ~ScopedPathingRequest() {
    ThisCall<void>(0x6E2620, data); // PathingRequest dtor
  }

  void *Get() { return data; }
};

struct ScopedPathingSolution {
  alignas(4) UINT8 data[sizeof(PathingSolutionLayout)] = {};

  ScopedPathingSolution() {
    ThisCall<void>(0x6E7650, data); // PathingSolution ctor
  }

  ~ScopedPathingSolution() {
    ThisCall<void>(0x6E7720, data); // PathingSolution dtor
  }

  PathingSolutionLayout *Get() { return reinterpret_cast<PathingSolutionLayout *>(data); }
};

// NavMeshPtr, the owning NiPointer<NavMesh> the engine hands back from a NavMeshInfo
struct ScopedNavMeshPtr {
  void *navMesh = nullptr;

  ~ScopedNavMeshPtr() { Release(); }

  void Release() {
    if (navMesh) {
      ThisCall<void>(0x42FDA0, &navMesh); // NavMeshPtr dtor, drops the strong ref
      navMesh = nullptr;
    }
  }

  // the engine assigns through NiPointer::operator=, which releases whatever the slot already holds
  void **Slot() { return &navMesh; }

  void *Get() const { return navMesh; }
};
