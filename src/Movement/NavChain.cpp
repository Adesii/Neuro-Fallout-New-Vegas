#include "Movement/NavChain.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <queue>
#include <unordered_map>

namespace NavChain {
namespace {

bool IsFinitePoint(const Point &p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }

float Distance3D(const Point &a, const Point &b) {
  const float dx = a.x - b.x;
  const float dy = a.y - b.y;
  const float dz = a.z - b.z;
  return std::sqrt(dx * dx + dy * dy + dz * dz);
}

float Distance2D(const Point &a, const Point &b) { return std::hypot(a.x - b.x, a.y - b.y); }

} // namespace

std::pair<uint32_t, uint32_t> BlockedLinks::Canonical(uint32_t a, uint32_t b) {
  return a < b ? std::pair{a, b} : std::pair{b, a};
}

bool BlockedLinks::Add(uint32_t a, uint32_t b) {
  if (a == 0 || b == 0 || a == b)
    return false;
  const auto key = Canonical(a, b);
  if (std::find(m_entries.begin(), m_entries.end(), key) != m_entries.end())
    return false;
  if (m_entries.size() >= kMaxEntries)
    m_entries.erase(m_entries.begin());
  m_entries.push_back(key);
  return true;
}

bool BlockedLinks::Contains(uint32_t a, uint32_t b) const {
  if (a == 0 || b == 0 || a == b)
    return false;
  const auto key = Canonical(a, b);
  return std::find(m_entries.begin(), m_entries.end(), key) != m_entries.end();
}

Result Search(const Graph &graph, uint32_t from, Point fromPoint, uint32_t to, Point toPoint,
              const BlockedLinks &blocked, const Settings &settings) {
  Result result;
  if (from == 0 || to == 0 || !IsFinitePoint(fromPoint) || !IsFinitePoint(toPoint))
    return result;

  Point probePos;
  if (!graph.Position(from, probePos) || !graph.Position(to, probePos))
    return result;

  if (from == to) {
    result.found = true;
    result.chain = {from};
    return result;
  }
  if (settings.maxExpanded <= 0)
    return result;

  struct Visit {
    float g = 0.0f;
    uint32_t parent = 0;
    Point pos;
    bool closed = false;
  };
  struct OpenEntry {
    float f = 0.0f;
    float g = 0.0f;
    uint32_t id = 0;
    bool operator<(const OpenEntry &other) const {
      if (f != other.f)
        return f > other.f;
      if (g != other.g)
        return g > other.g;
      return id > other.id;
    }
  };

  std::unordered_map<uint32_t, Visit> visits;
  std::priority_queue<OpenEntry> open;

  visits.emplace(from, Visit{0.0f, 0, fromPoint, false});
  const float startH = settings.heuristicWeight * Distance3D(fromPoint, toPoint);
  open.push({startH, 0.0f, from});

  std::vector<Link> neighbours;
  while (!open.empty()) {
    const OpenEntry current = open.top();
    open.pop();

    auto currentIt = visits.find(current.id);
    if (currentIt == visits.end() || currentIt->second.closed || current.g > currentIt->second.g)
      continue;

    if (current.id == to) {
      result.found = true;
      result.cost = currentIt->second.g;
      uint32_t cursor = to;
      while (cursor != 0) {
        result.chain.push_back(cursor);
        auto it = visits.find(cursor);
        if (it == visits.end())
          break;
        cursor = it->second.parent;
      }
      std::reverse(result.chain.begin(), result.chain.end());
      return result;
    }

    if (result.expanded >= settings.maxExpanded)
      return result;

    currentIt->second.closed = true;
    ++result.expanded;
    const Point currentPos = currentIt->second.pos;
    const float currentG = currentIt->second.g;

    neighbours.clear();
    graph.Neighbours(current.id, neighbours);
    for (const Link &link : neighbours) {
      if (link.to == 0 || link.to == current.id || blocked.Contains(current.id, link.to))
        continue;

      Point nextPos;
      if (link.to == to) {
        nextPos = toPoint;
      } else {
        if (!graph.Position(link.to, nextPos) || !IsFinitePoint(nextPos))
          continue;
      }

      const float weight = link.preferred ? settings.preferredWeight : settings.normalWeight;
      const float stepCost = weight * Distance3D(currentPos, nextPos);
      const float nextG = currentG + stepCost;

      auto nextIt = visits.find(link.to);
      if (nextIt != visits.end()) {
        if (nextIt->second.closed || nextG >= nextIt->second.g)
          continue;
        nextIt->second.g = nextG;
        nextIt->second.parent = current.id;
      } else {
        visits.emplace(link.to, Visit{nextG, current.id, nextPos, false});
      }

      const float nextH = link.to == to ? 0.0f : settings.heuristicWeight * Distance3D(nextPos, toPoint);
      open.push({nextG + nextH, nextG, link.to});
    }
  }

  return result;
}

std::optional<std::pair<uint32_t, uint32_t>> BlockedCrossing(const std::vector<uint32_t> &routeNavmesh,
                                                             size_t blockedNode,
                                                             const std::vector<uint32_t> &engineChain) {
  uint32_t current = 0;
  for (size_t index = blockedNode; index < routeNavmesh.size(); ++index) {
    const uint32_t id = routeNavmesh[index];
    if (id == 0)
      continue;
    if (current == 0) {
      current = id;
    } else if (id != current) {
      return std::pair{current, id};
    }
  }

  if (current == 0)
    return std::nullopt;

  bool foundCurrent = false;
  for (uint32_t id : engineChain) {
    if (id == 0)
      continue;
    if (!foundCurrent) {
      if (id == current)
        foundCurrent = true;
    } else if (id != current) {
      return std::pair{current, id};
    }
  }
  return std::nullopt;
}

std::optional<std::pair<uint32_t, uint32_t>> FirstBlockedCrossing(const std::vector<uint32_t> &chain,
                                                                  const BlockedLinks &blocked) {
  uint32_t prev = 0;
  for (uint32_t id : chain) {
    if (id == 0)
      continue;
    if (prev != 0 && id != prev && blocked.Contains(prev, id))
      return std::pair{prev, id};
    prev = id;
  }
  return std::nullopt;
}

size_t BlockedRouteNode(const std::vector<Point> &probePath, float clearDistance, size_t routeChosen,
                        size_t routeSize) {
  if (routeSize == 0)
    return 0;

  size_t segment = 0;
  if (probePath.size() >= 2 && clearDistance > 0.0f) {
    float remaining = clearDistance;
    segment = probePath.size() - 2;
    for (size_t index = 1; index < probePath.size(); ++index) {
      const float leg = Distance2D(probePath[index - 1], probePath[index]);
      if (remaining <= leg) {
        segment = index - 1;
        break;
      }
      remaining -= leg;
    }
  }

  const size_t node = segment == 0 ? (routeChosen > 0 ? routeChosen - 1 : 0) : (routeChosen + segment - 1);
  return std::min(node, routeSize - 1);
}

void Follower::Reset() {
  m_chain.clear();
  m_index = 0;
  m_plans = 0;
}

void Follower::ClearChain() {
  m_chain.clear();
  m_index = 0;
}

void Follower::Begin(std::vector<uint32_t> chain) {
  m_chain = std::move(chain);
  m_index = 0;
}

Follower::Step Follower::StepAt(size_t index) const {
  if (index >= m_chain.size())
    return {};
  if (index + 1 >= m_chain.size())
    return {Status::Arrived, m_chain[index], 0, 0};
  const uint32_t following = index + 2 < m_chain.size() ? m_chain[index + 2] : 0;
  return {Status::Leg, m_chain[index], m_chain[index + 1], following};
}

Follower::Step Follower::Update(uint32_t hereNavmesh) {
  if (m_chain.empty() || hereNavmesh == 0)
    return {};
  for (size_t index = m_chain.size(); index-- > 0;) {
    if (m_chain[index] == hereNavmesh) {
      m_index = index;
      return StepAt(m_index);
    }
  }
  return {};
}

Follower::Step Follower::CurrentLeg() const { return StepAt(m_index); }

std::string FormatChain(const std::vector<uint32_t> &chain) {
  std::string out;
  char buffer[16];
  for (size_t index = 0; index < chain.size(); ++index) {
    if (index > 0)
      out += " > ";
    std::snprintf(buffer, sizeof(buffer), "%08X", static_cast<unsigned>(chain[index]));
    out += buffer;
  }
  return out;
}

} // namespace NavChain
