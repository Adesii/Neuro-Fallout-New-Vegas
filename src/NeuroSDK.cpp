
#include "NeuroSDK.hpp"
#include "Actions/ActionRegistry.hpp"
#include "Actions/ActionWindow.hpp"
#include "Actions/TransportRules.hpp"
#include "CachedScripts.hpp"
#include "CombatHandler.hpp"
#include "Context/ContextGate.hpp"
#include "Context/WireText.hpp"
#include "GameUI.h"
#include "GameplayHandler.hpp"
#include "MenuHandler.hpp"
#include "Menus/ContainerHandler.hpp"
#include "Menus/PipBoyHandler.hpp"
#include "Menus/StubMenuHandler.hpp"
#include "Menus/VatsHandler.hpp"
#include "StanceHandler.hpp"
#include "Utils/DebugLog.hpp"
#include "WalkerHandler.hpp"
#include "common.hpp"
#include "hooks/Hooks_DirectInput8Create.h"
#include "neurosdk.h"
#include "nvse/CommandTable.h"
#include "nvse/GameObjects.h"
#include "nvse/PluginAPI.h"
#include <algorithm>
#include <cstring>
#include <mutex>
#include <string_view>
#include <utility>

CREATE_PLUGINSCRIPT(GetHeadingAngleBetweenPoints, float, callposx, float, callposy, float, callanglez, float, targetx,
                    float, targety);

CREATE_PLUGINSCRIPT(GetHeadingAngleAlt, float, callposx, float, callposy, float, callanglez, ref, target);

CREATE_PLUGINSCRIPT(SetGameSpeed, float, speed);

static_assert(std::string_view(kSetGameSpeedScript) ==
                  "float speed\nbegin function { speed }\nSetFunctionValue (SetGameSpeed speed)\nend\n",
              "CREATE_PLUGINSCRIPT expanded unexpectedly");
static_assert(std::string_view(kGetHeadingAngleAltScript) ==
                  "float callposx\nfloat callposy\nfloat callanglez\nref target\nbegin function { callposx, callposy, "
                  "callanglez, "
                  "target }\nSetFunctionValue (GetHeadingAngleAlt callposx callposy callanglez target)\nend\n",
              "CREATE_PLUGINSCRIPT expanded unexpectedly");

namespace {

#ifdef _DEBUG
constexpr neurosdk_severity_e kLogSeverity = neurosdk_severity_e::NeuroSDK_Severity_Debug;
constexpr int kContextFlags = neurosdk_context_create_flags_e::NeuroSDK_ContextCreateFlags_DebugPrints |
                              neurosdk_context_create_flags_e::NeuroSDK_ContextCreateFlags_ValidationLayers;
#else
constexpr neurosdk_severity_e kLogSeverity = neurosdk_severity_e::NeuroSDK_Severity_Info;
constexpr int kContextFlags = 0;
#endif

constexpr auto kReconnectDelay = std::chrono::seconds(10);
// A frame longer than this (a load, a debugger stop) must not count as that much idleness.
constexpr float kMaxFrameSeconds = 1.0f;

char DEFAULT_EMPTY[] = "";

Context::ContextGate g_contextGate;

DWORD g_mainThreadId = 0;
std::mutex g_deferredLogMutex;
std::vector<std::pair<neurosdk_severity_e, std::string>> g_deferredLogs;

void EmitLog(neurosdk_severity_e severity, const char *message) {
  if (severity == NeuroSDK_Severity_Error) {
    _ERROR("[NeuroSDK] %s", message);
  } else if (severity == NeuroSDK_Severity_Warn) {
    _WARNING("[NeuroSDK] %s", message);
  } else if (severity == NeuroSDK_Severity_Info) {
    _MESSAGE("[NeuroSDK] %s", message);
  } else if (severity == NeuroSDK_Severity_Debug) {
    _DMESSAGE("[NeuroSDK] %s", message);
  }
}

// libneurosdk logs from whichever thread called it; the game log is only written from the game thread.
void LogCallback(neurosdk_severity_e severity, char *message, void *) {
  if (!message || severity < kLogSeverity)
    return;
  // Emitted once per frame by libneurosdk's poll; it drowns every other line.
  if (std::strstr(message, "Polling context for new messages"))
    return;
  if (GetCurrentThreadId() == g_mainThreadId) {
    EmitLog(severity, message);
    return;
  }
  std::lock_guard lock(g_deferredLogMutex);
  g_deferredLogs.emplace_back(severity, message);
}

void FlushDeferredLogs() {
  std::vector<std::pair<neurosdk_severity_e, std::string>> logs;
  {
    std::lock_guard lock(g_deferredLogMutex);
    logs.swap(g_deferredLogs);
  }
  for (const auto &[severity, message] : logs)
    EmitLog(severity, message.c_str());
}

} // namespace

bool NeuroSDK::Initialize() {
  g_mainThreadId = GetCurrentThreadId();
  BeginConnect();
  return true;
}

void NeuroSDK::BeginConnect() {
  pendingConnect = std::async(std::launch::async, []() {
    neurosdk_context_create_desc desc = {
        .url = NULL,
        .game_name = "Fallout: New Vegas",
        .poll_ms = 0, // Non-blocking: every poll and send would otherwise stall the frame.
        .flags = static_cast<neurosdk_context_create_flags_e>(kContextFlags),
        .callback_log = LogCallback,
    };
    ConnectResult result;
    result.error = neurosdk_context_create(&result.context, &desc);
    return result;
  });
}

void NeuroSDK::UpdateConnection() {
  if (pendingConnect.valid()) {
    if (pendingConnect.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
      return;
    auto result = pendingConnect.get();
    FlushDeferredLogs();
    if (result.error != NeuroSDK_None || !result.context) {
      if (!connectFailureLogged)
        _WARNING("Could not connect to NeuroSDK (%s); retrying every %lld s", neurosdk_error_string(result.error),
                 static_cast<long long>(kReconnectDelay.count()));
      connectFailureLogged = true;
      nextConnectAttempt = std::chrono::steady_clock::now() + kReconnectDelay;
      return;
    }
    connectFailureLogged = false;
    ctx = result.context;
    connectionReady = false;
    return;
  }
  if (std::chrono::steady_clock::now() >= nextConnectAttempt)
    BeginConnect();
}

void NeuroSDK::DropContext() {
  if (ctx)
    neurosdk_context_destroy(&ctx);
  ctx = {};
  nextConnectAttempt = std::chrono::steady_clock::now() + kReconnectDelay;
}

void NeuroSDK::MainLoop() {
  FlushDeferredLogs();
  if (!ctx) {
    UpdateConnection();
    return;
  }

  if (!neurosdk_context_connected(&ctx)) {
    // libneurosdk never reconnects a closed socket; a fresh context is the only way back.
    if (connectionReady) {
      connectionReady = false;
      ResetAutomation(true);
    }
    _WARNING("NeuroSDK disconnected; local automation state was reset and a reconnect will be attempted");
    DropContext();
    return;
  }

  if (!connectionReady) {
    if (!StartupMessage())
      return;
    connectionReady = true;
    g_contextGate.Connected();
    // The first connection of a session gets the silent greeting only; a reconnect gets the status, which leads with
    // it.
    freshStatusPending = hasConnectedBefore;
    greetingPending = true;
    hasConnectedBefore = true;
    idlePoker.Reset();
    statusReminder.Reset();
    lastPokeSuppressionLog.clear();
    _MESSAGE("NeuroSDK connected; startup and action registration are being restored");
  }

  if (!PollMessages()) {
    connectionReady = false;
    ResetAutomation(true);
    DropContext();
    return;
  }

  const auto now = std::chrono::steady_clock::now();
  const float frameSeconds =
      lastFrameTime.time_since_epoch().count() == 0
          ? 0.0f
          : std::min(std::chrono::duration<float>(now - lastFrameTime).count(), kMaxFrameSeconds);
  lastFrameTime = now;

  const bool menuBlocksGameplay = MenuHandler::Process();
  GameplayHandler::Process(menuBlocksGameplay);
  CombatHandler::Process(menuBlocksGameplay);
  StanceHandler::Process(menuBlocksGameplay);

  // Send reconnect status and greetings after handlers register available actions so Neuro does not respond
  // to FreshStatus while zero actions are registered.
  SendFreshStatus();
  SendGreeting(frameSeconds);

  const bool neuroActed = !actionInbox.empty();
  Actions::ActionRegistry::Get().Dispatch(TakeActionInbox());

  // Opening is accepted after menu observation. Pause Walker on that same frame,
  // including the short delay before the native opening animation begins.
  if (menuBlocksGameplay || Menus::PipBoyHandler::IsExecuting())
    Walker::Pause(menuBlocksGameplay ? Walker::PauseReason::Menu : Walker::PauseReason::PipBoy);
  else
    Walker::Process();

  ProcessIdlePoke(frameSeconds, menuBlocksGameplay, neuroActed);
  ProcessStatusReminder(frameSeconds, menuBlocksGameplay, neuroActed);
}

void NeuroSDK::ResetAutomation(bool connectionLost) {
  idlePoker.Reset();
  statusReminder.Reset();
  lastPokeSuppressionLog.clear();
  MenuHandler::Reset(connectionLost);
  GameplayHandler::Reset(connectionLost);
  CombatHandler::Reset(connectionLost);
  StanceHandler::Reset(connectionLost);
  Actions::ActionRegistry::Get().Reset();
  if (connectionLost)
    Actions::ActionRegistry::Get().DropPendingResults();
  actionInbox.clear();
  Walker::Stop();
  // Last: whatever an owner failed to release itself (disconnect, load, new game) must not stay pressed.
  DIHookControl::GetSingleton().ClearAllScripted();
}

bool NeuroSDK::StartupMessage() {
  neurosdk_message_t startupMessage{};
  startupMessage.kind = NeuroSDK_MessageKind_Startup;
  return SendSDKMessage(startupMessage);
}

void NeuroSDK::SendFreshStatus() {
  if (!freshStatusPending)
    return;
  // Empty until a game is loaded; the status then waits instead of describing the main menu.
  const std::string status = GameplayHandler::BuildFreshStatus();
  if (status.empty())
    return;
  if (SendContext(status.c_str(), false)) {
    _MESSAGE("Sent the status after reconnecting to Neuro");
    freshStatusPending = false;
    // The status leads with the greeting.
    greetingPending = false;
    greetingTimer.Sent();
  }
}

void NeuroSDK::SendGreeting(float dt) {
  if (greetingTimer.Update(dt))
    greetingPending = true;
  // After a reconnect the status message carries the greeting, so the two never arrive back to back.
  if (!greetingPending || freshStatusPending)
    return;
  const std::string greeting = GameplayHandler::BuildGreeting();
  if (greeting.empty())
    return;
  if (SendContext(greeting.c_str(), true)) {
    _MESSAGE("Sent the greeting to Neuro");
    greetingPending = false;
    greetingTimer.Sent();
  }
}

// The one owner of the idle timer: everything that makes "doing nothing" not idle is read here, after the handlers ran.
void NeuroSDK::ProcessIdlePoke(float dt, bool menuBlocksGameplay, bool neuroActed) {
  auto *player = PlayerCharacter::GetSingleton();
  Context::WaitingScreen waitingScreen;
  if (Menus::ContainerHandler::AwaitsDecision())
    waitingScreen = {Context::WaitingScreen::Kind::Container, Menus::ContainerHandler::ActiveTitle()};
  else if (Menus::PipBoyHandler::AwaitsDecision())
    waitingScreen = Menus::PipBoyHandler::GetWaitingScreen();
  else if (Menus::StubMenuHandler::AwaitsDecision())
    waitingScreen = {Context::WaitingScreen::Kind::Menu, Menus::StubMenuHandler::ActiveTitle()};

  const bool menuAwaitsNeuro = waitingScreen.kind != Context::WaitingScreen::Kind::None;
  const bool controlsDisabled =
      player &&
      (player->pcControlFlags & (PlayerCharacter::kControlFlag_Movement | PlayerCharacter::kControlFlag_Look)) != 0;
  const bool gameplayActive =
      Walker::IsActive() || CombatHandler::IsEngaged() || CombatHandler::IsInCombat() || controlsDisabled;
  const bool loading = Interface::IsLoadingMenuVisible() || Menu::IsMenuVisible(Interface::Loading);
  const bool other = !GameplayHandler::IsReady() || !player || player->GetDead() || loading ||
                     Menus::PipBoyHandler::IsExecuting() || Menus::VatsHandler::IsActive() ||
                     Actions::ActionWindow::ForceOutstanding() || Actions::ActionRegistry::Get().HasPendingResults();
  const bool busy = Context::IsBusy({.menuBlocksGameplay = menuBlocksGameplay,
                                     .menuAwaitsNeuro = menuAwaitsNeuro,
                                     .gameplayActive = gameplayActive,
                                     .other = other});

  if (menuBlocksGameplay) {
    std::string logState;
    if (busy) {
      logState = "suppressed top=" + std::to_string(Interface::GetTopMenuID()) +
                 " awaits=" + std::to_string(menuAwaitsNeuro ? 1 : 0) +
                 " ready=" + std::to_string(GameplayHandler::IsReady() ? 1 : 0) +
                 " dead=" + std::to_string((!player || player->GetDead()) ? 1 : 0) +
                 " loading=" + std::to_string(loading ? 1 : 0) +
                 " pipExec=" + std::to_string(Menus::PipBoyHandler::IsExecuting() ? 1 : 0) +
                 " vats=" + std::to_string(Menus::VatsHandler::IsActive() ? 1 : 0) +
                 " force=" + std::to_string(Actions::ActionWindow::ForceOutstanding() ? 1 : 0) +
                 " pending=" + std::to_string(Actions::ActionRegistry::Get().HasPendingResults() ? 1 : 0);
    } else {
      logState = "active kind=" + std::to_string(static_cast<int>(waitingScreen.kind)) + " name=" + waitingScreen.name;
    }
    if (logState != lastPokeSuppressionLog) {
      lastPokeSuppressionLog = logState;
      _DMESSAGE("Idle poker in menu: %s", logState.c_str());
    }
  } else {
    lastPokeSuppressionLog.clear();
  }

  const auto poke =
      idlePoker.Update({.dt = dt, .busy = busy, .neuroActed = neuroActed, .screenKind = waitingScreen.kind});
  if (!poke.poke)
    return;
  const std::string phrase = Context::IdlePoker::FormatPoke(poke.phrase, waitingScreen);
  _DMESSAGE("Idle poke (repeat %d, next after %.0f s): %s", idlePoker.Repeats(), idlePoker.Threshold(), phrase.c_str());
  SendContext(phrase.c_str(), false);
}

void NeuroSDK::ProcessStatusReminder(float dt, bool menuBlocksGameplay, bool neuroActed) {
  if (neuroActed)
    statusReminder.NotifyActivity();

  std::string status;
  if (Interface::IsLoadingMenuVisible() || Menu::IsMenuVisible(Interface::Loading)) {
    status = "The game is loading.";
  } else if (GameplayHandler::IsReady()) {
    std::string menuStatus = MenuHandler::DescribeStatus();
    if (!menuStatus.empty()) {
      status = std::move(menuStatus);
    } else if (!menuBlocksGameplay) {
      if (auto *player = PlayerCharacter::GetSingleton(); player && !player->GetDead()) {
        if ((player->pcControlFlags & (PlayerCharacter::kControlFlag_Movement | PlayerCharacter::kControlFlag_Look)) !=
            0) {
          status = "Waiting for a scripted scene or cutscene; your controls are temporarily disabled.";
        } else if (std::string combatStatus = CombatHandler::DescribeStatus(); !combatStatus.empty()) {
          status = std::move(combatStatus);
        } else {
          status = Walker::DescribeStatus();
        }
      }
    }
  }

  if (auto message = statusReminder.Update(dt, status)) {
    _DMESSAGE("Periodic status reminder: %s", status.c_str());
    SendContext(message->c_str(), true);
  }
}

bool NeuroSDK::SendContext(const char *rawMessage, bool silent, bool allowDuplicate) {
  if (!rawMessage || strlen(rawMessage) == 0) {
    _WARNING("Cannot send empty context message to NeuroSDK.");
    return false;
  }
  // Every outgoing string is folded to ASCII: libneurosdk turns other bytes into invalid JSON (WireText.hpp).
  const std::string ascii = WireText::ToAscii(rawMessage);
  const char *message = ascii.c_str();
  auto sdk = &NeuroSDK::GetSingleton();
  if (!sdk->connectionReady) {
    // Context from before a reconnect would be stale, so it is dropped. Callers that clear state on success see false.
    if (g_contextGate.ShouldWarnOutage())
      _WARNING("NeuroSDK is not connected; context messages are dropped until it reconnects.");
    return false;
  }
  switch (g_contextGate.Check(message, silent)) {
  case Context::ContextGate::Verdict::Empty:
    _WARNING("Cannot send blank context message to NeuroSDK.");
    return false;
  case Context::ContextGate::Verdict::Duplicate:
    if (!allowDuplicate) {
      _DMESSAGE("Dropped a context message repeated within %lld s",
                static_cast<long long>(Context::ContextGate::kDuplicateWindow.count()));
      return true;
    }
    break;
  case Context::ContextGate::Verdict::Send:
    break;
  }

  neurosdk_message_t context_message{};
  context_message.kind = NeuroSDK_MessageKind_Context;
  context_message.value = {.context = {
                               .message = const_cast<char *>(message),
                               .silent = silent,
                           }};

  _DMESSAGE("Sending context message: %s", message);
  const bool sent = sdk->SendSDKMessage(context_message);
  if (sent) {
    sdk->statusReminder.NotifyActivity();
    // She was just prompted, so a nudge now would only repeat it.
    if (!silent)
      sdk->idlePoker.NotifyPrompted();
  }
  return sent;
}

bool NeuroSDK::RegisterActions(const std::vector<Actions::Definition> &definitions) {
  std::string reason;
  if (!Actions::Transport::CanRegister(definitions, &reason)) {
    _WARNING("Cannot register actions: %s", reason.c_str());
    return false;
  }

  std::vector<neurosdk_action_t> actions;
  std::vector<std::string> schemas;
  actions.reserve(definitions.size());
  schemas.reserve(definitions.size());
  std::vector<std::string> descriptions;
  descriptions.reserve(definitions.size());
  for (const auto &definition : definitions) {
    _DMESSAGE("Registering NeuroSDK action: %s", definition.name.c_str());
    schemas.push_back(definition.schema.Serialize()); // JsonSchema already writes ASCII
    descriptions.push_back(WireText::ToAscii(definition.description));
    actions.push_back({.name = const_cast<char *>(definition.name.c_str()),
                       .description = const_cast<char *>(descriptions.back().c_str()),
                       .json_schema = const_cast<char *>(schemas.back().c_str())});
  }

  neurosdk_message_t message{};
  message.kind = NeuroSDK_MessageKind_ActionsRegister;
  message.value.actions_register = {.actions = actions.data(), .actions_len = static_cast<int>(actions.size())};
  return NeuroSDK::GetSingleton().SendSDKMessage(message);
}

bool NeuroSDK::UnregisterActions(const std::vector<std::string> &names) {
  if (Actions::Transport::IsNoopUnregister(names))
    return true;

  std::vector<char *> actionNames;
  actionNames.reserve(names.size());
  for (const auto &name : names)
    actionNames.push_back(const_cast<char *>(name.c_str()));
  for (const auto &name : names)
    _DMESSAGE("Unregistering NeuroSDK action: %s", name.c_str());

  neurosdk_message_t message{};
  message.kind = NeuroSDK_MessageKind_ActionsUnregister;
  message.value.actions_unregister = {.action_names = actionNames.data(),
                                      .action_names_len = static_cast<int>(actionNames.size())};
  return NeuroSDK::GetSingleton().SendSDKMessage(message);
}

bool NeuroSDK::ForceActions(const std::vector<std::string> &names, const std::string &rawQuery,
                            const std::string &rawState, ActionPriority priority, bool ephemeralContext) {
  if (!Actions::Transport::CanForce(names, rawQuery))
    return false;
  // libneurosdk escapes the state but inserts the query into its JSON as it is, so the query is escaped here.
  const std::string query = WireText::ToJsonStringBody(rawQuery);
  const std::string state = WireText::ToAscii(rawState);
  _DMESSAGE("Forcing %zu NeuroSDK action(s): %s", names.size(), query.c_str());

  std::vector<char *> actionNames;
  actionNames.reserve(names.size());
  for (const auto &name : names)
    actionNames.push_back(const_cast<char *>(name.c_str()));

  neurosdk_priority_e sdkPriority = NeuroSDK_Priority_Low;
  switch (priority) {
  case ActionPriority::Medium:
    sdkPriority = NeuroSDK_Priority_Medium;
    break;
  case ActionPriority::High:
    sdkPriority = NeuroSDK_Priority_High;
    break;
  case ActionPriority::Critical:
    sdkPriority = NeuroSDK_Priority_Critical;
    break;
  default:
    break;
  }

  neurosdk_message_t message{};
  message.kind = NeuroSDK_MessageKind_ActionsForce;
  message.value.actions_force = {.state = state.empty() ? nullptr : const_cast<char *>(state.c_str()),
                                 .query = const_cast<char *>(query.c_str()),
                                 .ephemeral_context = ephemeralContext,
                                 .action_names = actionNames.data(),
                                 .action_names_len = static_cast<int>(actionNames.size()),
                                 .priority = sdkPriority};
  const bool sent = NeuroSDK::GetSingleton().SendSDKMessage(message);
  if (sent)
    NeuroSDK::GetSingleton().statusReminder.NotifyActivity();
  return sent;
}

bool NeuroSDK::SendActionResult(const std::string &id, bool success, const std::string &rawMessage) {
  if (!Actions::Transport::CanSendResult(id))
    return false;
  // libneurosdk inserts action_result.id directly into "id":"%s" without escaping (todo 49).
  const std::string safeId = WireText::ToJsonStringBody(id);
  const std::string resultMessage = WireText::ToAscii(rawMessage);
  _DMESSAGE("Sending action result (id: %s, success: %s): %s", safeId.c_str(), success ? "true" : "false",
            resultMessage.c_str());

  neurosdk_message_t message{};
  message.kind = NeuroSDK_MessageKind_ActionResult;
  message.value.action_result = {.id = const_cast<char *>(safeId.c_str()),
                                 .success = success,
                                 .message =
                                     resultMessage.empty() ? DEFAULT_EMPTY : const_cast<char *>(resultMessage.c_str())};
  return NeuroSDK::GetSingleton().SendSDKMessage(message);
}

bool NeuroSDK::SendSDKMessage(neurosdk_message_t &message) {
  if (!ctx || !neurosdk_context_connected(&ctx))
    return false;
  const auto error = neurosdk_context_send(&ctx, &message);
  if (error != NeuroSDK_None) {
    _WARNING("Failed to send NeuroSDK message kind %d: %s", message.kind, neurosdk_error_string(error));
    return false;
  }

  // libneurosdk polls its socket while enqueueing. Incoming actions stay in its queue and are drained by MainLoop.
  return true;
}

bool NeuroSDK::PollMessages() {
  neurosdk_message_t *messages = nullptr;
  int count = 0;
  const auto error = neurosdk_context_poll(&ctx, &messages, &count);
  if (error != NeuroSDK_None) {
    if (error == NeuroSDK_UnknownCommand || error == NeuroSDK_ReceivedBinary) {
      _WARNING("NeuroSDK poll failed with sticky submodule error (%s); upstream libneurosdk fix required (todo 49) "
               "-- forcing reconnect",
               neurosdk_error_string(error));
    } else {
      _WARNING("Failed to poll NeuroSDK context: %s", neurosdk_error_string(error));
    }
    return false;
  }

  for (int index = 0; index < count; ++index) {
    auto &message = messages[index];
    if (message.kind == NeuroSDK_MessageKind_Action) {
      const auto &action = message.value.action;
      _DMESSAGE("Polled NeuroSDK action: %s (id: %s)", action.name ? action.name : "<missing>",
                action.id ? action.id : "<missing>");
      actionInbox.push_back({.id = action.id ? action.id : "",
                             .name = action.name ? action.name : "",
                             .data = action.data ? action.data : ""});
    }
    // Every polled message is handed back, whatever its kind. The pinned libneurosdk only owns memory for Action
    // messages and returns NeuroSDK_UnknownCommand for the rest without freeing anything; a library update that
    // allocates for other kinds is then released without touching this loop.
    neurosdk_message_destroy(&message);
  }
  return true;
}

std::vector<Actions::Request> NeuroSDK::TakeActionInbox() {
  std::vector<Actions::Request> requests;
  requests.swap(actionInbox);
  return requests;
}

std::string NeuroSDK::GetCharacterDisplayName() {
  auto &sdk = NeuroSDK::GetSingleton();
  static bool warned = false;
  if (auto *name = neurosdk_context_character_display_name(&sdk.ctx); name && name[0]) {
    warned = false;
    return std::string(name);
  }
  if (auto *id = neurosdk_context_character_id(&sdk.ctx); id && id[0]) {
    warned = false;
    const std::string_view characterId(id);
    if (characterId == "neuro")
      return "Neuro-sama";
    if (characterId == "evil")
      return "Evil Neuro";
    return std::string(characterId);
  }
  // Callers poll this every frame while a prompt is open.
  if (!warned)
    _WARNING("Failed to get character display name or character id from NeuroSDK.");
  warned = true;
  return "";
}

// Command definitions
DEFINE_NEURO_COMMAND_PLUGIN(SendContext, "Send a context message to Neuro", false, kParams_OneString_OneOptionalInt);

bool Cmd_NSendContext_Execute(COMMAND_ARGS) {
  char message[2048] = {};
  BOOL silent = FALSE;
  ExtractArgsEx(EXTRACT_ARGS_EX, &message, &silent);
  NeuroSDK *neurosdk = NeuroSDK::GetSingletonPtr();
  if (!neurosdk) {
    _WARNING("NeuroSDK singleton is not initialized. Cannot send context message.");
    return false;
  }
  neurosdk->SendContext(message, silent);
  // _MESSAGE("Executing SendContext command with message: %s", message);
  return true;
}
void NeuroSDK::RegisterCommands(NVSEInterface *nvse) {
  // Register all commands here
  REG_CMD(nvse, SendContext);
}
