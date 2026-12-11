#pragma once

// Engine-free navmesh-map chain planner (todo 54): searches the game's graph of NavMeshInfo records with A*,
// skipping crossings the Walker has found blocked, and tracks walking the resulting chain one navmesh at a time.
// Engine side (src/utils/NavMeshMap.*) implements `Graph` directly over the engine's NavMeshInfoMap without copying
// it. Design, weights and unverified numbers: docs/design/long-range-navmesh-map.md.

#include "Debug/OverlayMath.hpp"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace NavChain {

using Point = Overlay::Point3;

struct Link {
  uint32_t to = 0;
  bool preferred = false;
};

// The navmesh map as the search sees it. Ids are navmesh form IDs (0 is never a valid node).
class Graph {
public:
  virtual ~Graph() = default;
  // Appends the neighbours of `id` to `out` (caller clears `out` before each call).
  virtual void Neighbours(uint32_t id, std::vector<Link> &out) const = 0;
  // Approximate position of `id`. False when `id` is unknown.
  virtual bool Position(uint32_t id, Point &out) const = 0;
};

// Weights match the engine's own NavMeshInfoSearch (FalloutNV.exe 1.4.0.525 0x6B8490, constants 0x1021928 and
// 0x101FFA0), so with nothing blocked our chain matches the engine's.
struct Settings {
  float normalWeight = 3.0f;
  float preferredWeight = 1.0f;
  float heuristicWeight = 0.1f;
  int maxExpanded = 6000;
};

struct Result {
  bool found = false;
  std::vector<uint32_t> chain;
  int expanded = 0;
  float cost = 0.0f;
};

// Crossings between two navmeshes that the Walker has found blocked. Unordered pairs, capped at kMaxEntries with the
// oldest dropped when full. Cleared when leaving an interior/worldspace or loading a save.
class BlockedLinks {
public:
  static constexpr size_t kMaxEntries = 16;

  // Returns true when the pair was added, false when invalid (0 or self) or already present.
  bool Add(uint32_t a, uint32_t b);
  bool Contains(uint32_t a, uint32_t b) const;
  void Clear() { m_entries.clear(); }
  size_t Size() const { return m_entries.size(); }
  const std::vector<std::pair<uint32_t, uint32_t>> &Entries() const { return m_entries; }

private:
  static std::pair<uint32_t, uint32_t> Canonical(uint32_t a, uint32_t b);
  std::vector<std::pair<uint32_t, uint32_t>> m_entries;
};

// A* over `graph` from `from` (using real position `fromPoint`) to `to` (using real position `toPoint`), skipping
// every link in `blocked` in both directions and expanding at most `settings.maxExpanded` nodes.
Result Search(const Graph &graph, uint32_t from, Point fromPoint, uint32_t to, Point toPoint,
              const BlockedLinks &blocked, const Settings &settings = {});

// The navmesh crossing blocked on a route: the first two different non-zero navmesh ids that follow each other in
// `routeNavmesh` at or after `blockedNode`; when the rest of the route stays on one navmesh, that navmesh and its
// next different non-zero successor in `engineChain`; nothing when neither exists.
std::optional<std::pair<uint32_t, uint32_t>> BlockedCrossing(const std::vector<uint32_t> &routeNavmesh,
                                                             size_t blockedNode,
                                                             const std::vector<uint32_t> &engineChain);

// The first crossing between two different non-zero navmeshes in `chain` that is already in `blocked`, or none.
std::optional<std::pair<uint32_t, uint32_t>> FirstBlockedCrossing(const std::vector<uint32_t> &chain,
                                                                  const BlockedLinks &blocked);

// Maps a 2D clear distance along `probePath` ([player, routeNodes[routeChosen], ...]) back to the index in
// `routeNodes` at the start of the blocked segment.
size_t BlockedRouteNode(const std::vector<Point> &probePath, float clearDistance, size_t routeChosen, size_t routeSize);

// Tracks walking a planned chain one navmesh at a time, with a per-walk replan budget.
class Follower {
public:
  static constexpr int kMaxPlans = 4;

  enum class Status {
    Leg,     // head for the crossing from `current` to `next` (aimed toward `following` when non-zero)
    Arrived, // she is on the last navmesh of the chain
    Lost,    // she is on a navmesh not in the chain (or no chain is active)
  };

  struct Step {
    Status status = Status::Lost;
    uint32_t current = 0;
    uint32_t next = 0;
    uint32_t following = 0;
  };

  void Reset();
  void ClearChain();
  void Begin(std::vector<uint32_t> chain);

  bool Active() const { return !m_chain.empty(); }
  bool MayReplan() const { return m_plans < kMaxPlans; }
  void NoteReplan() { ++m_plans; }
  int PlansUsed() const { return m_plans; }
  size_t CurrentIndex() const { return m_index; }
  const std::vector<uint32_t> &Chain() const { return m_chain; }

  // Advances or updates the position along the chain for `hereNavmesh`. Being further along the chain than expected
  // is not lost; being on a navmesh outside the chain is Lost.
  Step Update(uint32_t hereNavmesh);
  // The leg for the last known index (used when the player momentarily steps off a navmesh triangle).
  Step CurrentLeg() const;

private:
  Step StepAt(size_t index) const;

  std::vector<uint32_t> m_chain;
  size_t m_index = 0;
  int m_plans = 0;
};

// "00177B22 > 00177B23 > ..." for log lines.
std::string FormatChain(const std::vector<uint32_t> &chain);

} // namespace NavChain
