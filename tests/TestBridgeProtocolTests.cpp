#include "Debug/TestBridgeProtocol.hpp"
#include "TestFramework.hpp"
#include <cmath>

using namespace TestBridge::Protocol;

namespace {

TEST("TestBridge.ParsePort") {
  CHECK(!ParsePort(nullptr).has_value());
  CHECK(!ParsePort("").has_value());
  CHECK(!ParsePort("0").has_value());
  CHECK(!ParsePort("65536").has_value());
  CHECK(!ParsePort("-1").has_value());
  CHECK(!ParsePort("8765abc").has_value());
  CHECK(!ParsePort(" 8765").has_value());

  auto p1 = ParsePort("1");
  REQUIRE(p1.has_value());
  CHECK_EQ(*p1, static_cast<uint16_t>(1));

  auto p2 = ParsePort("8765");
  REQUIRE(p2.has_value());
  CHECK_EQ(*p2, static_cast<uint16_t>(8765));

  auto p3 = ParsePort("65535");
  REQUIRE(p3.has_value());
  CHECK_EQ(*p3, static_cast<uint16_t>(65535));
}

TEST("TestBridge.ParseFormIdHex") {
  uint32_t id = 0;
  CHECK(ParseFormIdHex("00015169", id));
  CHECK_EQ(id, 0x00015169u);

  CHECK(ParseFormIdHex("0x15169", id));
  CHECK_EQ(id, 0x15169u);

  CHECK(ParseFormIdHex("0XABCDEF01", id));
  CHECK_EQ(id, 0xABCDEF01u);

  CHECK(!ParseFormIdHex("", id));
  CHECK(!ParseFormIdHex("0x", id));
  CHECK(!ParseFormIdHex("00000000", id));
  CHECK(!ParseFormIdHex("123456789", id));
  CHECK(!ParseFormIdHex("1234g", id));
}

TEST("TestBridge.IsSafeSaveName") {
  CHECK(IsSafeSaveName("e2e_loot_base"));
  CHECK(IsSafeSaveName("Save 1 - Test Box"));
  CHECK(!IsSafeSaveName(""));
  CHECK(!IsSafeSaveName("../outside"));
  CHECK(!IsSafeSaveName("a/b"));
  CHECK(!IsSafeSaveName("a\\b"));
  CHECK(!IsSafeSaveName("bad\"quote"));
  CHECK(!IsSafeSaveName("bad;cmd"));
  CHECK(!IsSafeSaveName("bad\nline"));
  CHECK_EQ(BuildLoadGameCommand("e2e_loot_base"), std::string("LoadGame \"e2e_loot_base\""));
}

TEST("TestBridge.ParseRequest_PingAndStartMenu") {
  Request req;
  std::string err;

  REQUIRE(ParseRequest(R"({"op":"ping"})", req, err));
  CHECK(req.op == Op::Ping);

  REQUIRE(ParseRequest(R"({"op":"set_start_menu_auto","enabled":false})", req, err));
  CHECK(req.op == Op::SetStartMenuAuto);
  CHECK(!req.enabled);

  REQUIRE(ParseRequest(R"({"op":"set_start_menu_auto","enabled":true})", req, err));
  CHECK(req.op == Op::SetStartMenuAuto);
  CHECK(req.enabled);

  CHECK(!ParseRequest(R"({"op":"set_start_menu_auto","enabled":"yes"})", req, err));
  CHECK(!ParseRequest(R"({"op":"unknown"})", req, err));
  CHECK(!ParseRequest(R"(not json)", req, err));
}

TEST("TestBridge.ParseRequest_LoadSave") {
  Request req;
  std::string err;

  REQUIRE(ParseRequest(R"({"op":"load_save","name":"e2e_loot_base"})", req, err));
  CHECK(req.op == Op::LoadSave);
  CHECK_EQ(req.saveName, std::string("e2e_loot_base"));

  CHECK(!ParseRequest(R"({"op":"load_save"})", req, err));
  CHECK(!ParseRequest(R"({"op":"load_save","name":"../hack"})", req, err));
  CHECK(!ParseRequest(R"({"op":"load_save","name":"a\" ; quitgame"})", req, err));
}

TEST("TestBridge.ParseRequest_Console") {
  Request req;
  std::string err;

  REQUIRE(ParseRequest(
      R"({"op":"console","commands":["player.removeallitems",{"cmd":"additem 00015169 3","ref":"0x0010A2B3"},{"cmd":"removeallitems","ref":null}]})",
      req, err));
  CHECK(req.op == Op::Console);
  REQUIRE(req.commands.size() == static_cast<size_t>(3));
  CHECK_EQ(req.commands[0].line, std::string("player.removeallitems"));
  CHECK(!req.commands[0].targetFormId.has_value());
  CHECK_EQ(req.commands[1].line, std::string("additem 00015169 3"));
  REQUIRE(req.commands[1].targetFormId.has_value());
  CHECK_EQ(*req.commands[1].targetFormId, 0x0010A2B3u);
  CHECK_EQ(req.commands[2].line, std::string("removeallitems"));
  CHECK(!req.commands[2].targetFormId.has_value());

  CHECK(!ParseRequest(R"({"op":"console","commands":[]})", req, err));
  CHECK(!ParseRequest(R"({"op":"console","commands":[""]})", req, err));
  CHECK(!ParseRequest(R"({"op":"console","commands":["line1\nline2"]})", req, err));
  CHECK(!ParseRequest(R"({"op":"console","commands":[{"cmd":"additem 1 1","ref":"nothex"}]})", req, err));
}

TEST("TestBridge.FormatResponses") {
  CHECK_EQ(FormatOk(), std::string("{\"ok\":true}\n"));
  CHECK_EQ(FormatError("bad \"quote\"\nline"), std::string("{\"ok\":false,\"error\":\"bad \\\"quote\\\"\\nline\"}\n"));

  PingState state;
  state.ready = true;
  state.neuroConnected = true;
  state.startMenuAuto = false;
  state.topMenu = 1004;
  state.cellName = "Test \"Box\"";
  state.heldKeys = 0;
  state.hasPlayerPos = true;
  state.x = 12.5f;
  state.y = -3.25f;
  state.z = 100.0f;
  const std::string ping = FormatPing(state);
  CHECK(ping.find("\"ok\":true") != std::string::npos);
  CHECK(ping.find("\"ready\":true") != std::string::npos);
  CHECK(ping.find("\"neuro_connected\":true") != std::string::npos);
  CHECK(ping.find("\"start_menu_auto\":false") != std::string::npos);
  CHECK(ping.find("\"top_menu\":1004") != std::string::npos);
  CHECK(ping.find("\"cell\":\"Test \\\"Box\\\"\"") != std::string::npos);
  CHECK(ping.find("\"held_keys\":0") != std::string::npos);
  CHECK(ping.find("\"player_pos\":[12.50,-3.25,100.00]") != std::string::npos);
  CHECK(ping.back() == '\n');

  const std::string consoleRes = FormatConsoleResults({{true, ""}, {false, "ref not found"}});
  CHECK_EQ(consoleRes,
           std::string("{\"ok\":false,\"results\":[{\"ok\":true},{\"ok\":false,\"error\":\"ref not found\"}]}\n"));

  const std::string spawnRes = FormatSpawnResult({0xFF000812u, "Metal Box", 10.0f, 20.5f, 0.0f});
  CHECK_EQ(spawnRes,
           std::string("{\"ok\":true,\"ref\":\"FF000812\",\"name\":\"Metal Box\",\"pos\":[10.00,20.50,0.00]}\n"));
}

TEST("TestBridge.ParseRequest_Spawn") {
  Request req;
  std::string err;

  REQUIRE(ParseRequest(R"({"op":"spawn","form":"00096D5E"})", req, err));
  CHECK(req.op == Op::Spawn);
  REQUIRE(req.spawn.formId.has_value());
  CHECK_EQ(*req.spawn.formId, 0x00096D5Eu);
  CHECK(req.spawn.editorId.empty());
  CHECK_EQ(req.spawn.distance, 140u);
  CHECK_EQ(req.spawn.direction, 0u);

  REQUIRE(ParseRequest(R"({"op":"spawn","form":"MetalBox01Empty","distance":210,"direction":2})", req, err));
  CHECK(req.op == Op::Spawn);
  CHECK(!req.spawn.formId.has_value());
  CHECK_EQ(req.spawn.editorId, std::string("MetalBox01Empty"));
  CHECK_EQ(req.spawn.distance, 210u);
  CHECK_EQ(req.spawn.direction, 2u);

  CHECK(!ParseRequest(R"({"op":"spawn"})", req, err));
  CHECK(!ParseRequest(R"({"op":"spawn","form":""})", req, err));
  CHECK(!ParseRequest(R"({"op":"spawn","form":"bad form!"})", req, err));
  CHECK(!ParseRequest(R"({"op":"spawn","form":"00096D5E","direction":4})", req, err));
  CHECK(!ParseRequest(R"({"op":"spawn","form":"00096D5E","distance":-5})", req, err));
}

TEST("TestBridge.ComputeSpawnPosition") {
  constexpr float kHalfPi = 1.57079632679f;
  const Vec3 origin{10.0f, 20.0f, 5.0f};

  // Yaw 0 = North (+Y).
  const auto northFront = ComputeSpawnPosition(origin, 0.0f, 200, 0);
  CHECK(std::abs(northFront.x - 10.0f) < 0.01f);
  CHECK(std::abs(northFront.y - 220.0f) < 0.01f);
  CHECK(std::abs(northFront.z - 5.0f) < 0.01f);

  const auto northRight = ComputeSpawnPosition(origin, 0.0f, 100, 3);
  CHECK(std::abs(northRight.x - 110.0f) < 0.01f);
  CHECK(std::abs(northRight.y - 20.0f) < 0.01f);

  const auto northLeft = ComputeSpawnPosition(origin, 0.0f, 100, 2);
  CHECK(std::abs(northLeft.x - (-90.0f)) < 0.01f);
  CHECK(std::abs(northLeft.y - 20.0f) < 0.01f);

  // Yaw +pi/2 = East (+X).
  const auto eastFront = ComputeSpawnPosition(origin, kHalfPi, 150, 0);
  CHECK(std::abs(eastFront.x - 160.0f) < 0.01f);
  CHECK(std::abs(eastFront.y - 20.0f) < 0.01f);

  // Explicit 3D local offsets (forward, right, up).
  const auto offset = ComputeLocalOffsetPosition(origin, kHalfPi, 200.0f, 50.0f, 12.5f);
  CHECK(std::abs(offset.x - 210.0f) < 0.01f);
  CHECK(std::abs(offset.y - (-30.0f)) < 0.01f);
  CHECK(std::abs(offset.z - 17.5f) < 0.01f);

  // World yaw wrapping into [0, 360).
  CHECK(std::abs(ComputeWorldYawDegrees(kHalfPi, 90.0f) - 180.0f) < 0.01f);
  CHECK(std::abs(ComputeWorldYawDegrees(0.0f, -90.0f) - 270.0f) < 0.01f);
  CHECK(std::abs(ComputeWorldYawDegrees(kHalfPi, 300.0f) - 30.0f) < 0.01f);
}

TEST("TestBridge.ParseRequest_SpawnOffsetsYawScale") {
  Request req;
  std::string err;

  REQUIRE(ParseRequest(
      R"({"op":"spawn","form":"000213F2","forward":280.5,"right":-70.0,"up":10,"yaw_deg":90,"scale":1.5})", req, err));
  CHECK(req.op == Op::Spawn);
  CHECK(req.spawn.hasOffsets);
  CHECK(std::abs(req.spawn.forward - 280.5f) < 0.01f);
  CHECK(std::abs(req.spawn.right - (-70.0f)) < 0.01f);
  CHECK(std::abs(req.spawn.up - 10.0f) < 0.01f);
  REQUIRE(req.spawn.yawDeg.has_value());
  CHECK(std::abs(*req.spawn.yawDeg - 90.0f) < 0.01f);
  REQUIRE(req.spawn.scale.has_value());
  CHECK(std::abs(*req.spawn.scale - 1.5f) < 0.01f);

  CHECK(!ParseRequest(R"({"op":"spawn","form":"000213F2","scale":0})", req, err));
  CHECK(!ParseRequest(R"({"op":"spawn","form":"000213F2","scale":-1})", req, err));
  CHECK(!ParseRequest(R"({"op":"spawn","form":"000213F2","scale":25})", req, err));
  CHECK(!ParseRequest(R"({"op":"spawn","form":"000213F2","forward":"far"})", req, err));
}

} // namespace
