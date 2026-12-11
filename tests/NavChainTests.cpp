#include "Movement/NavChain.hpp"
#include "TestFramework.hpp"
#include <unordered_map>
#include <vector>

using namespace NavChain;

namespace {

class TestGraph : public Graph {
public:
  void AddNode(uint32_t id, Point pos) { m_positions[id] = pos; }

  void AddEdge(uint32_t a, uint32_t b, bool preferred = false) {
    m_edges[a].push_back({b, preferred});
    m_edges[b].push_back({a, preferred});
  }

  void AddDirectedEdge(uint32_t a, uint32_t b, bool preferred = false) { m_edges[a].push_back({b, preferred}); }

  void Neighbours(uint32_t id, std::vector<Link> &out) const override {
    auto it = m_edges.find(id);
    if (it != m_edges.end())
      out.insert(out.end(), it->second.begin(), it->second.end());
  }

  bool Position(uint32_t id, Point &out) const override {
    auto it = m_positions.find(id);
    if (it == m_positions.end())
      return false;
    out = it->second;
    return true;
  }

private:
  std::unordered_map<uint32_t, Point> m_positions;
  std::unordered_map<uint32_t, std::vector<Link>> m_edges;
};

// Graph modelling the Primm wrecks layout:
//   1 (north highway) -- 2 (south highway) -- 5 (target)
//   1 -- 3 (west) -- 4 (southwest) -- 5                 (shorter detour)
//   1 -- 6 (east) -- 7 (underpass) -- 8 -- 5            (longer detour)
TestGraph MakeDiamondGraph() {
  TestGraph g;
  g.AddNode(1, {0.0f, 0.0f, 0.0f});
  g.AddNode(2, {0.0f, -100.0f, 0.0f});
  g.AddNode(3, {-100.0f, 0.0f, 0.0f});
  g.AddNode(4, {-100.0f, -200.0f, 0.0f});
  g.AddNode(5, {0.0f, -200.0f, 0.0f});
  g.AddNode(6, {150.0f, 0.0f, 0.0f});
  g.AddNode(7, {150.0f, -200.0f, 0.0f});
  g.AddNode(8, {80.0f, -250.0f, 0.0f});

  g.AddEdge(1, 2);
  g.AddEdge(2, 5);
  g.AddEdge(1, 3);
  g.AddEdge(3, 4);
  g.AddEdge(4, 5);
  g.AddEdge(1, 6);
  g.AddEdge(6, 7);
  g.AddEdge(7, 8);
  g.AddEdge(8, 5);
  return g;
}

} // namespace

TEST("nav chain: shortest chain wins when nothing is blocked") {
  const TestGraph g = MakeDiamondGraph();
  const BlockedLinks blocked;
  const Result r = Search(g, 1, {0.0f, 0.0f, 0.0f}, 5, {0.0f, -200.0f, 0.0f}, blocked);
  REQUIRE(r.found);
  CHECK(r.chain == std::vector<uint32_t>({1, 2, 5}));
  CHECK(r.expanded > 0);
}

TEST("nav chain: blocked crossing is avoided in either direction") {
  const TestGraph g = MakeDiamondGraph();
  BlockedLinks blocked;
  // Add in reverse order to verify symmetry.
  CHECK(blocked.Add(2, 1));
  CHECK(!blocked.Add(1, 2)); // duplicate ignored
  CHECK(blocked.Contains(1, 2));
  CHECK(blocked.Contains(2, 1));

  const Result r = Search(g, 1, {0.0f, 0.0f, 0.0f}, 5, {0.0f, -200.0f, 0.0f}, blocked);
  REQUIRE(r.found);
  CHECK(r.chain == std::vector<uint32_t>({1, 3, 4, 5}));

  // Blocking the west way too selects the longer east/underpass way.
  CHECK(blocked.Add(1, 3));
  const Result r2 = Search(g, 1, {0.0f, 0.0f, 0.0f}, 5, {0.0f, -200.0f, 0.0f}, blocked);
  REQUIRE(r2.found);
  CHECK(r2.chain == std::vector<uint32_t>({1, 6, 7, 8, 5}));
}

TEST("nav chain: all ways round blocked returns not found") {
  const TestGraph g = MakeDiamondGraph();
  BlockedLinks blocked;
  blocked.Add(1, 2);
  blocked.Add(1, 3);
  blocked.Add(1, 6);
  const Result r = Search(g, 1, {0.0f, 0.0f, 0.0f}, 5, {0.0f, -200.0f, 0.0f}, blocked);
  CHECK(!r.found);
  CHECK(r.chain.empty());
}

TEST("nav chain: preferred link beats a shorter normal link") {
  TestGraph g;
  g.AddNode(1, {0.0f, 0.0f, 0.0f});
  g.AddNode(2, {100.0f, 0.0f, 0.0f});
  g.AddNode(3, {100.0f, 80.0f, 0.0f});
  g.AddNode(4, {200.0f, 0.0f, 0.0f});
  // Direct through 2 costs 3 * (100 + 100) = 600.
  g.AddEdge(1, 2, false);
  g.AddEdge(2, 4, false);
  // Preferred through 3 costs 1 * (sqrt(100^2+80^2) * 2) ~= 256.
  g.AddEdge(1, 3, true);
  g.AddEdge(3, 4, true);

  const BlockedLinks blocked;
  const Result r = Search(g, 1, {0.0f, 0.0f, 0.0f}, 4, {200.0f, 0.0f, 0.0f}, blocked);
  REQUIRE(r.found);
  CHECK(r.chain == std::vector<uint32_t>({1, 3, 4}));
}

TEST("nav chain: start equals target returns single-element chain") {
  const TestGraph g = MakeDiamondGraph();
  const BlockedLinks blocked;
  const Result r = Search(g, 1, {0.0f, 0.0f, 0.0f}, 1, {10.0f, 0.0f, 0.0f}, blocked);
  REQUIRE(r.found);
  CHECK(r.chain == std::vector<uint32_t>({1}));
  CHECK_EQ(r.expanded, 0);
}

TEST("nav chain: unknown or zero ids return not found") {
  const TestGraph g = MakeDiamondGraph();
  const BlockedLinks blocked;
  CHECK(!Search(g, 0, {}, 5, {}, blocked).found);
  CHECK(!Search(g, 1, {}, 0, {}, blocked).found);
  CHECK(!Search(g, 999, {}, 5, {}, blocked).found);
  CHECK(!Search(g, 1, {}, 999, {}, blocked).found);
  CHECK(!Search(g, 999, {}, 999, {}, blocked).found);
}

TEST("nav chain: expansion cap stops long searches") {
  TestGraph g;
  for (uint32_t i = 1; i <= 20; ++i) {
    g.AddNode(i, {static_cast<float>(i) * 100.0f, 0.0f, 0.0f});
    if (i > 1)
      g.AddEdge(i - 1, i);
  }
  const BlockedLinks blocked;
  Settings tight;
  tight.maxExpanded = 5;
  const Result capped = Search(g, 1, {100.0f, 0.0f, 0.0f}, 20, {2000.0f, 0.0f, 0.0f}, blocked, tight);
  CHECK(!capped.found);
  CHECK_EQ(capped.expanded, 5);

  Settings roomy;
  roomy.maxExpanded = 25;
  const Result ok = Search(g, 1, {100.0f, 0.0f, 0.0f}, 20, {2000.0f, 0.0f, 0.0f}, blocked, roomy);
  REQUIRE(ok.found);
  CHECK_EQ(ok.chain.size(), size_t{20});
}

TEST("nav chain: blocked links cap drops the oldest entry") {
  BlockedLinks blocked;
  CHECK(!blocked.Add(0, 1));
  CHECK(!blocked.Add(1, 1));
  for (uint32_t i = 1; i <= BlockedLinks::kMaxEntries + 3; ++i)
    CHECK(blocked.Add(i, i + 100));
  CHECK_EQ(blocked.Size(), BlockedLinks::kMaxEntries);
  CHECK(!blocked.Contains(1, 101));
  CHECK(!blocked.Contains(2, 102));
  CHECK(!blocked.Contains(3, 103));
  CHECK(blocked.Contains(4, 104));
  CHECK(blocked.Contains(BlockedLinks::kMaxEntries + 3, BlockedLinks::kMaxEntries + 103));
  blocked.Clear();
  CHECK_EQ(blocked.Size(), size_t{0});
}

TEST("nav chain: blocked crossing handles route crossing, engine chain fallback, and none") {
  // Case 1: two different navmeshes follow each other in the route at/after blockedNode.
  const auto c1 = BlockedCrossing({10, 10, 20, 30}, 1, {10, 20, 30});
  REQUIRE(c1.has_value());
  CHECK_EQ(c1->first, 10u);
  CHECK_EQ(c1->second, 20u);

  // Skips zero entries in routeNavmesh.
  const auto c1z = BlockedCrossing({10, 0, 20}, 0, {});
  REQUIRE(c1z.has_value());
  CHECK_EQ(c1z->first, 10u);
  CHECK_EQ(c1z->second, 20u);

  // Case 2: rest of route stays on one navmesh; falls back to its successor in engineChain.
  const auto c2 = BlockedCrossing({10, 20, 20, 20}, 1, {10, 20, 20, 30, 40});
  REQUIRE(c2.has_value());
  CHECK_EQ(c2->first, 20u);
  CHECK_EQ(c2->second, 30u);

  // Case 3: neither exists (stays on the last navmesh of the engine chain, or empty).
  CHECK(!BlockedCrossing({10, 20, 20}, 1, {10, 20}).has_value());
  CHECK(!BlockedCrossing({10, 10}, 0, {}).has_value());
  CHECK(!BlockedCrossing({}, 0, {10, 20}).has_value());
  CHECK(!BlockedCrossing({10, 20}, 5, {10, 20}).has_value());
}

TEST("nav chain: blocked route node maps probe clear distance back to route nodes") {
  // routeNodes: [n0, n1, n2, n3], routeChosen = 1
  // probePath:  [player, n1, n2, n3]
  const std::vector<Point> probe = {
      {0.0f, 0.0f, 0.0f},
      {100.0f, 0.0f, 0.0f},
      {250.0f, 0.0f, 0.0f},
      {400.0f, 0.0f, 0.0f},
  };
  // Blocked between player and n1 -> starts at route node 0 (n0, where player stood).
  CHECK_EQ(BlockedRouteNode(probe, 50.0f, 1, 4), size_t{0});
  // Blocked between n1 and n2 -> starts at route node 1 (n1).
  CHECK_EQ(BlockedRouteNode(probe, 150.0f, 1, 4), size_t{1});
  // Blocked between n2 and n3 -> starts at route node 2 (n2).
  CHECK_EQ(BlockedRouteNode(probe, 300.0f, 1, 4), size_t{2});
}

TEST("nav chain: follower advances, skips ahead, detects lost and enforces budget") {
  Follower follower;
  CHECK(!follower.Active());
  CHECK(follower.MayReplan());

  follower.Begin({10, 20, 30, 40});
  follower.NoteReplan();
  CHECK(follower.Active());

  const auto s0 = follower.Update(10);
  CHECK(s0.status == Follower::Status::Leg);
  CHECK_EQ(s0.current, 10u);
  CHECK_EQ(s0.next, 20u);
  CHECK_EQ(s0.following, 30u);

  // Skipping ahead from 10 straight to 30 is not lost.
  const auto s2 = follower.Update(30);
  CHECK(s2.status == Follower::Status::Leg);
  CHECK_EQ(s2.current, 30u);
  CHECK_EQ(s2.next, 40u);
  CHECK_EQ(s2.following, 0u);

  // CurrentLeg preserves last known leg when momentarily off navmesh.
  const auto cur = follower.CurrentLeg();
  CHECK(cur.status == Follower::Status::Leg);
  CHECK_EQ(cur.next, 40u);

  // Standing on the last navmesh is Arrived.
  const auto s3 = follower.Update(40);
  CHECK(s3.status == Follower::Status::Arrived);
  CHECK_EQ(s3.current, 40u);

  // Standing on a navmesh not in the chain is Lost.
  const auto lost = follower.Update(99);
  CHECK(lost.status == Follower::Status::Lost);

  // Budget of kMaxPlans (4) plans per walk.
  for (int i = 1; i < Follower::kMaxPlans; ++i) {
    CHECK(follower.MayReplan());
    follower.NoteReplan();
  }
  CHECK(!follower.MayReplan());
  CHECK_EQ(follower.PlansUsed(), Follower::kMaxPlans);

  follower.Reset();
  CHECK(!follower.Active());
  CHECK(follower.MayReplan());
}

TEST("nav chain: format chain joins uppercase 8-digit hex form ids") {
  CHECK_EQ(FormatChain({0x00177B22u, 0x00177B23u}), std::string("00177B22 > 00177B23"));
  CHECK_EQ(FormatChain({}), std::string(""));
}

TEST("nav chain: first blocked crossing finds known blocked pair in an engine chain") {
  BlockedLinks blocked;
  blocked.Add(0x22, 0x31);
  const auto hit = FirstBlockedCrossing({0x22, 0x22, 0x31, 0x2D}, blocked);
  REQUIRE(hit.has_value());
  CHECK_EQ(hit->first, 0x22u);
  CHECK_EQ(hit->second, 0x31u);

  // Skips zeros and finds reverse direction too.
  const auto rev = FirstBlockedCrossing({0x2D, 0x31, 0u, 0x22}, blocked);
  REQUIRE(rev.has_value());
  CHECK_EQ(rev->first, 0x31u);
  CHECK_EQ(rev->second, 0x22u);

  CHECK(!FirstBlockedCrossing({0x22, 0x23, 0x33, 0x2D}, blocked).has_value());
}
