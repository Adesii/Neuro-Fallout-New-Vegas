#include "TestBridge.hpp"
#include "Debug/TestBridgeProtocol.hpp"
#include "GameAPI.h"
#include "GameObjects.h"
#include "GameUI.h"
#include "GameplayHandler.hpp"
#include "Menus/StartMenuHandler.hpp"
#include "NeuroSDK.hpp"
#include "Utils/DebugLog.hpp"
#include "common.hpp"
#include "hooks/Hooks_DirectInput8Create.h"
#include "itr/internal/EngineFunctions.h"
#include "utils/AimUtils.hpp"
#include "utils/WorldUtils.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

namespace TestBridge {
namespace {

constexpr const char *kPortEnvVar = "NEURO_FNV_E2E_PORT";
constexpr size_t kMaxRecvBuffer = 64 * 1024;
constexpr auto kLoadSaveTimeout = std::chrono::seconds(30);

using Clock = std::chrono::steady_clock;

struct PendingLoad {
  std::string saveName;
  Clock::time_point deadline{};
};

bool g_active = false;
bool g_wsaInitialized = false;
SOCKET g_listenSocket = INVALID_SOCKET;
SOCKET g_clientSocket = INVALID_SOCKET;
std::string g_recvBuffer;
std::optional<PendingLoad> g_pendingLoad;
TESObjectREFR *g_spawnMarker = nullptr;

void CloseClient() {
  if (g_clientSocket != INVALID_SOCKET) {
    closesocket(g_clientSocket);
    g_clientSocket = INVALID_SOCKET;
  }
  g_recvBuffer.clear();
}

bool SendAll(SOCKET sock, const std::string &payload) {
  if (sock == INVALID_SOCKET)
    return false;
  size_t offset = 0;
  int blockedRetries = 0;
  while (offset < payload.size()) {
    const int chunk = static_cast<int>(payload.size() - offset);
    const int sent = send(sock, payload.data() + offset, chunk, 0);
    if (sent > 0) {
      offset += static_cast<size_t>(sent);
      blockedRetries = 0;
      continue;
    }
    if (sent == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK && blockedRetries < 20) {
      ++blockedRetries;
      Sleep(1);
      continue;
    }
    return false;
  }
  return true;
}

void SendResponse(const std::string &response) {
  if (g_clientSocket == INVALID_SOCKET)
    return;
  if (!SendAll(g_clientSocket, response)) {
    _WARNING("TestBridge: failed to send response to client; closing connection.");
    CloseClient();
  }
}

bool SetNonBlocking(SOCKET sock) {
  u_long mode = 1;
  return ioctlsocket(sock, FIONBIO, &mode) == 0;
}

std::string ReadCellLabel(TESObjectCELL *cell) {
  if (!cell)
    return {};
  if (const char *name = cell->fullName.GetFullName(); name && name[0] != '\0')
    return name;
  if (const char *edid = Engine::TESForm_GetEditorID(cell); edid && edid[0] != '\0')
    return edid;
  return {};
}

Protocol::PingState CollectPingState() {
  Protocol::PingState state;
  state.ready = GameplayHandler::IsReady();
  auto *sdk = NeuroSDK::GetSingletonPtr();
  state.neuroConnected = sdk && sdk->IsConnected();
  state.startMenuAuto = Menus::StartMenuHandler::IsAutoEnabled();
  state.topMenu = Interface::GetTopMenuID();

  if (auto *player = PlayerCharacter::GetSingleton()) {
    state.cellName = ReadCellLabel(player->parentCell);
    if (player->parentCell) {
      const NiPoint3 pos = player->GetPos();
      state.hasPlayerPos = true;
      state.x = pos.x;
      state.y = pos.y;
      state.z = pos.z;
    }
  }

  auto &di = DIHookControl::GetSingleton();
  int held = 0;
  for (UINT32 key = 0; key < kMaxMacros; ++key) {
    if (di.IsKeyHeld(key))
      ++held;
  }
  state.heldKeys = held;
  return state;
}

void HandleConsole(const std::vector<Protocol::ConsoleCommand> &commands) {
  if (!g_consoleInterface || !g_consoleInterface->RunScriptLine2) {
    SendResponse(Protocol::FormatError("NVSEConsoleInterface::RunScriptLine2 is unavailable."));
    return;
  }

  std::vector<Protocol::ConsoleOutcome> outcomes;
  outcomes.reserve(commands.size());
  for (const auto &cmd : commands) {
    TESObjectREFR *callingRef = nullptr;
    if (cmd.targetFormId) {
      callingRef = WorldUtils::LookupReference(*cmd.targetFormId);
      if (!callingRef) {
        outcomes.push_back({false, "Reference FormID not found, deleted, or disabled."});
        continue;
      }
    }
    const bool ok = g_consoleInterface->RunScriptLine2(cmd.line.c_str(), callingRef, true);
    outcomes.push_back({ok, ok ? "" : "RunScriptLine2 returned false."});
  }
  SendResponse(Protocol::FormatConsoleResults(outcomes));
}

void HandleLoadSave(const std::string &saveName) {
  if (!g_consoleInterface || !g_consoleInterface->RunScriptLine2) {
    SendResponse(Protocol::FormatError("NVSEConsoleInterface::RunScriptLine2 is unavailable."));
    return;
  }
  if (g_pendingLoad) {
    SendResponse(Protocol::FormatError("A save load is already in progress."));
    return;
  }

  const std::string command = Protocol::BuildLoadGameCommand(saveName);
  _MESSAGE("TestBridge: executing %s", command.c_str());

  // Arm pending load before invoking RunScriptLine2 so a synchronous kMessage_PostLoadGame is captured cleanly.
  g_pendingLoad = PendingLoad{saveName, Clock::now() + kLoadSaveTimeout};
  const bool accepted = g_consoleInterface->RunScriptLine2(command.c_str(), nullptr, true);
  if (!accepted && g_pendingLoad) {
    g_pendingLoad.reset();
    SendResponse(Protocol::FormatError("LoadGame command failed to start."));
  }
}

// Engine PlaceAtMe helper in FalloutNV.exe 1.4.0.525 (verified in JIP-LN-NVSE internal/jip_core.h and
// itr-nvse commands/ImperativeCommands.cpp).
TESObjectREFR *PlaceAtMeEngine(TESObjectREFR *refr, TESForm *form, uint32_t count, uint32_t distance,
                               uint32_t direction, float health) {
  return CdeclCall<TESObjectREFR *>(0x5C4B30, refr, form, count, distance, direction, health);
}

void HandleSpawn(const Protocol::SpawnRequest &req) {
  auto *player = PlayerCharacter::GetSingleton();
  if (!GameplayHandler::IsReady() || !player || !player->parentCell) {
    SendResponse(Protocol::FormatError("Cannot spawn while no game cell is loaded."));
    return;
  }

  TESForm *baseForm =
      req.formId ? TESForm::GetFormByNumericID(*req.formId) : TESForm::GetFormByEditorID(req.editorId.c_str());
  if (!baseForm) {
    SendResponse(Protocol::FormatError("Base form not found."));
    return;
  }

  const NiPoint3 origin = player->GetPos();
  const float yaw = AimUtils::EffectiveYaw(player);
  const bool hasTargetPos = req.hasOffsets || req.distance > 0;
  const Protocol::Vec3 target =
      req.hasOffsets
          ? Protocol::ComputeLocalOffsetPosition({origin.x, origin.y, origin.z}, yaw, req.forward, req.right, req.up)
          : (req.distance > 0
                 ? Protocol::ComputeSpawnPosition({origin.x, origin.y, origin.z}, yaw, req.distance, req.direction)
                 : Protocol::Vec3{.x = origin.x, .y = origin.y, .z = origin.z});

  // Spawn directly at the target transform via a temporary marker reference (same pattern as JIP-LN-NVSE
  // Cmd_PlaceAtCell_Execute / WalkerHandler::EnsureWaypointMarker) so statics construct their 3D and Havok MOPP
  // collision directly at the requested world coordinates instead of at the player's feet.
  TESObjectREFR *anchor = player;
  if (hasTargetPos || req.yawDeg) {
    if (!g_spawnMarker)
      g_spawnMarker = TESObjectREFR::Create(true);
    if (g_spawnMarker) {
      g_spawnMarker->parentCell = player->parentCell;
      g_spawnMarker->pos = {target.x, target.y, target.z};
      constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
      const float spawnYawRad = req.yawDeg ? Protocol::ComputeWorldYawDegrees(yaw, *req.yawDeg) * kDegToRad : yaw;
      g_spawnMarker->rot = {0.0f, 0.0f, spawnYawRad};
      anchor = g_spawnMarker;
    }
  }

  TESObjectREFR *spawned = PlaceAtMeEngine(anchor, baseForm, 1, 0, 0, 1.0f);
  if (!spawned) {
    SendResponse(Protocol::FormatError("PlaceAtMe failed to create reference."));
    return;
  }

  if (g_consoleInterface && g_consoleInterface->RunScriptLine2) {
    char cmdBuf[96];
    if (anchor == player) {
      if (hasTargetPos) {
        std::snprintf(cmdBuf, sizeof(cmdBuf), "SetPos X %.2f", target.x);
        g_consoleInterface->RunScriptLine2(cmdBuf, spawned, true);
        std::snprintf(cmdBuf, sizeof(cmdBuf), "SetPos Y %.2f", target.y);
        g_consoleInterface->RunScriptLine2(cmdBuf, spawned, true);
        std::snprintf(cmdBuf, sizeof(cmdBuf), "SetPos Z %.2f", target.z);
        g_consoleInterface->RunScriptLine2(cmdBuf, spawned, true);
      }
      if (req.yawDeg) {
        const float worldYaw = Protocol::ComputeWorldYawDegrees(yaw, *req.yawDeg);
        std::snprintf(cmdBuf, sizeof(cmdBuf), "SetAngle Z %.2f", worldYaw);
        g_consoleInterface->RunScriptLine2(cmdBuf, spawned, true);
      }
    }
    if (req.scale) {
      std::snprintf(cmdBuf, sizeof(cmdBuf), "SetScale %.3f", *req.scale);
      g_consoleInterface->RunScriptLine2(cmdBuf, spawned, true);
      if (!spawned->IsActor())
        g_consoleInterface->RunScriptLine2("Update3D", spawned, true);
    }
  }

  const char *fullName = spawned->GetFullName();
  const NiPoint3 rawPos = spawned->GetPos();
  const Protocol::Vec3 pos = hasTargetPos ? target : Protocol::Vec3{.x = rawPos.x, .y = rawPos.y, .z = rawPos.z};
  _MESSAGE("TestBridge: spawned %08X ('%s') at (%.1f, %.1f, %.1f) [engine=(%.1f, %.1f, %.1f)]", spawned->GetFormID(),
           fullName ? fullName : "", pos.x, pos.y, pos.z, rawPos.x, rawPos.y, rawPos.z);
  SendResponse(Protocol::FormatSpawnResult(
      {.refFormId = spawned->GetFormID(), .name = fullName ? fullName : "", .x = pos.x, .y = pos.y, .z = pos.z}));
}

void HandleLine(std::string_view line) {
  Protocol::Request req;
  std::string error;
  if (!Protocol::ParseRequest(line, req, error)) {
    SendResponse(Protocol::FormatError(error));
    return;
  }

  switch (req.op) {
  case Protocol::Op::Ping:
    SendResponse(Protocol::FormatPing(CollectPingState()));
    break;
  case Protocol::Op::SetStartMenuAuto:
    Menus::StartMenuHandler::SetAutoEnabled(req.enabled);
    SendResponse(Protocol::FormatOk());
    break;
  case Protocol::Op::Console:
    HandleConsole(req.commands);
    break;
  case Protocol::Op::LoadSave:
    HandleLoadSave(req.saveName);
    break;
  case Protocol::Op::Spawn:
    HandleSpawn(req.spawn);
    break;
  }
}

void AcceptClient() {
  for (;;) {
    SOCKET incoming = accept(g_listenSocket, nullptr, nullptr);
    if (incoming == INVALID_SOCKET) {
      const int err = WSAGetLastError();
      if (err != WSAEWOULDBLOCK)
        _WARNING("TestBridge: accept() failed with WSA error %d.", err);
      return;
    }
    if (!SetNonBlocking(incoming)) {
      closesocket(incoming);
      continue;
    }
    if (g_clientSocket != INVALID_SOCKET) {
      _MESSAGE("TestBridge: replacing existing control connection with a new client.");
      CloseClient();
    }
    g_clientSocket = incoming;
    _MESSAGE("TestBridge: control client connected.");
  }
}

void ReadClient() {
  if (g_clientSocket == INVALID_SOCKET)
    return;

  char chunk[4096];
  for (;;) {
    const int received = recv(g_clientSocket, chunk, sizeof(chunk), 0);
    if (received > 0) {
      if (g_recvBuffer.size() + static_cast<size_t>(received) > kMaxRecvBuffer) {
        _WARNING("TestBridge: request exceeded %zu bytes; dropping client.", kMaxRecvBuffer);
        SendResponse(Protocol::FormatError("Request line too large."));
        CloseClient();
        return;
      }
      g_recvBuffer.append(chunk, static_cast<size_t>(received));
      continue;
    }
    if (received == 0) {
      _MESSAGE("TestBridge: control client disconnected.");
      CloseClient();
      return;
    }
    const int err = WSAGetLastError();
    if (err != WSAEWOULDBLOCK) {
      _WARNING("TestBridge: recv() failed with WSA error %d; closing client.", err);
      CloseClient();
    }
    return;
  }
}

} // namespace

void Initialize() {
  const char *rawPort = std::getenv(kPortEnvVar);
  if (!rawPort || rawPort[0] == '\0')
    return;

  const auto port = Protocol::ParsePort(rawPort);
  if (!port) {
    _WARNING("TestBridge: ignoring invalid %s value '%s' (expected 1..65535).", kPortEnvVar, rawPort);
    return;
  }

  WSADATA wsaData{};
  if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
    _ERROR("TestBridge: WSAStartup failed.");
    return;
  }
  g_wsaInitialized = true;

  g_listenSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (g_listenSocket == INVALID_SOCKET) {
    _ERROR("TestBridge: socket() failed with WSA error %d.", WSAGetLastError());
    Shutdown();
    return;
  }

  const int reuse = 1;
  setsockopt(g_listenSocket, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&reuse), sizeof(reuse));
  if (!SetNonBlocking(g_listenSocket)) {
    _ERROR("TestBridge: failed to put listen socket in non-blocking mode.");
    Shutdown();
    return;
  }

  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = htons(*port);
  if (bind(g_listenSocket, reinterpret_cast<const sockaddr *>(&addr), sizeof(addr)) == SOCKET_ERROR) {
    _ERROR("TestBridge: bind(127.0.0.1:%u) failed with WSA error %d.", static_cast<unsigned>(*port), WSAGetLastError());
    Shutdown();
    return;
  }
  if (listen(g_listenSocket, 4) == SOCKET_ERROR) {
    _ERROR("TestBridge: listen() failed with WSA error %d.", WSAGetLastError());
    Shutdown();
    return;
  }

  g_active = true;
  // Let the E2E harness decide which save to load instead of StartMenuHandler auto-clicking Continue on boot.
  Menus::StartMenuHandler::SetAutoEnabled(false);
  _MESSAGE("TestBridge: listening on 127.0.0.1:%u (opt-in E2E mode; StartMenu auto-navigation paused).",
           static_cast<unsigned>(*port));
}

void Update() {
  if (!g_active)
    return;

  if (g_pendingLoad && Clock::now() >= g_pendingLoad->deadline) {
    _WARNING("TestBridge: timed out waiting for PostLoadGame for '%s'.", g_pendingLoad->saveName.c_str());
    g_pendingLoad.reset();
    SendResponse(Protocol::FormatError("Timed out waiting for save load completion."));
  }

  AcceptClient();
  ReadClient();

  if (g_pendingLoad || g_clientSocket == INVALID_SOCKET)
    return;

  const size_t newline = g_recvBuffer.find('\n');
  if (newline == std::string::npos)
    return;

  std::string line = g_recvBuffer.substr(0, newline);
  g_recvBuffer.erase(0, newline + 1);
  if (!line.empty() && line.back() == '\r')
    line.pop_back();

  HandleLine(line);
}

void OnPostLoadGame(bool succeeded) {
  if (g_spawnMarker)
    g_spawnMarker->parentCell = nullptr;
  if (!g_active || !g_pendingLoad)
    return;
  const std::string saveName = g_pendingLoad->saveName;
  g_pendingLoad.reset();
  _MESSAGE("TestBridge: PostLoadGame for '%s' (%s).", saveName.c_str(), succeeded ? "succeeded" : "failed");
  if (succeeded)
    SendResponse(Protocol::FormatOk("\"loaded\":true"));
  else
    SendResponse(Protocol::FormatError("Save failed to load."));
}

void Shutdown() {
  g_active = false;
  g_pendingLoad.reset();
  if (g_spawnMarker)
    g_spawnMarker->parentCell = nullptr;
  CloseClient();
  if (g_listenSocket != INVALID_SOCKET) {
    closesocket(g_listenSocket);
    g_listenSocket = INVALID_SOCKET;
  }
  if (g_wsaInitialized) {
    WSACleanup();
    g_wsaInitialized = false;
  }
}

bool IsActive() { return g_active; }

} // namespace TestBridge
