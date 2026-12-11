#include "ActionWindow.hpp"
#include "ActionRegistry.hpp"
#include "Utils/DebugLog.hpp"
#include <unordered_set>
#include <utility>

namespace Actions {
namespace {

ActionWindow *g_forcedWindow = nullptr;
ScopedState::Clock::time_point g_cancelledForceUntil{};

} // namespace

ActionWindow::~ActionWindow() {
  // A window destroyed while its actions are still bound would leave the registry holding dangling pointers.
  // The registry is intentionally never destroyed (see ActionRegistry::Get), so this is safe during static teardown.
  if (m_state == State::Registered || m_state == State::Forced || m_state == State::Closing)
    ActionRegistry::Get().Unbind(*this);
  if (m_ownsForce && g_forcedWindow == this)
    g_forcedWindow = nullptr;
}

bool ActionWindow::ForceOutstanding() { return g_forcedWindow != nullptr; }

void ActionWindow::ResetForceCooldown() { g_cancelledForceUntil = {}; }

ActionWindow &ActionWindow::Add(std::unique_ptr<IAction> action) {
  if (m_state == State::Building && action)
    m_actions.push_back(std::move(action));
  return *this;
}

ActionWindow &ActionWindow::SetForce(std::string query, std::string state, NeuroSDK::ActionPriority priority,
                                     bool ephemeralContext) {
  if (m_state == State::Building) {
    m_forceQuery = std::move(query);
    m_forceState = std::move(state);
    m_forcePriority = priority;
    m_forceEphemeralContext = ephemeralContext;
  }
  return *this;
}

bool ActionWindow::Register(ScopedState::Clock::time_point now) {
  if (m_state != State::Building || m_actions.empty()) {
    _WARNING("ActionWindow registration rejected in state %d with %zu actions", static_cast<int>(m_state),
             m_actions.size());
    return false;
  }

  std::vector<Definition> definitions;
  std::vector<std::string> names;
  std::unordered_set<std::string> uniqueNames;
  definitions.reserve(m_actions.size());
  names.reserve(m_actions.size());
  for (const auto &action : m_actions) {
    const auto &definition = action->GetDefinition();
    if (!IsValidActionName(definition.name) || !uniqueNames.insert(definition.name).second) {
      _WARNING("ActionWindow rejected invalid or duplicate action name: %s", definition.name.c_str());
      m_state = State::Faulted;
      return false;
    }
    definitions.push_back(definition);
    names.push_back(definition.name);
  }

  auto releaseForce = [this]() {
    if (m_ownsForce && g_forcedWindow == this)
      g_forcedWindow = nullptr;
    m_ownsForce = false;
  };
  if (!m_forceQuery.empty()) {
    if (g_forcedWindow && g_forcedWindow != this) {
      _WARNING("ActionWindow cannot register while another force is active");
      m_state = State::Faulted;
      return false;
    }
    if (g_cancelledForceUntil != ScopedState::Clock::time_point{} && now < g_cancelledForceUntil) {
      _DMESSAGE("ActionWindow deferring force registration while previous force cancellation settles");
      m_state = State::Faulted;
      return false;
    }
    g_forcedWindow = this;
    m_ownsForce = true;
  }

  if (!ActionRegistry::Get().Bind(*this)) {
    _WARNING("ActionWindow failed to bind actions locally");
    releaseForce();
    m_state = State::Faulted;
    return false;
  }
  if (!NeuroSDK::RegisterActions(definitions)) {
    _WARNING("ActionWindow failed to register actions with NeuroSDK");
    ActionRegistry::Get().Unbind(*this);
    releaseForce();
    m_state = State::Faulted;
    return false;
  }
  m_state = State::Registered;
  _MESSAGE("ActionWindow registered %zu action(s)", m_actions.size());

  if (!m_forceQuery.empty()) {
    if (!NeuroSDK::ForceActions(names, m_forceQuery, m_forceState, m_forcePriority, m_forceEphemeralContext)) {
      _WARNING("ActionWindow failed to force actions");
      End();
      return false;
    }
    m_state = State::Forced;
    _MESSAGE("ActionWindow forced %zu action(s)", m_actions.size());
  }
  return true;
}

bool ActionWindow::End() {
  if (m_state == State::Ended)
    return true;
  if (m_state == State::Building || m_state == State::Faulted) {
    // Nothing was bound or registered (or registration already rolled back).
    m_state = State::Ended;
    return true;
  }

  std::vector<std::string> names;
  names.reserve(m_actions.size());
  for (const auto &action : m_actions)
    names.push_back(action->GetDefinition().name);

  if (m_state != State::Closing) {
    ActionRegistry::Get().Unbind(*this);
    m_state = State::Closing;
  }
  const bool sent = NeuroSDK::UnregisterActions(names);
  if (sent) {
    if (m_ownsForce && g_forcedWindow == this)
      g_forcedWindow = nullptr;
    m_ownsForce = false;
    m_state = State::Ended;
    _MESSAGE("ActionWindow unregistered %zu action(s)", names.size());
  }
  return sent;
}

bool ActionWindow::Cancel(ScopedState::Clock::time_point now) {
  const bool wasActiveForce = m_ownsForce && m_state == State::Forced;
  const bool ended = End();
  if (wasActiveForce)
    g_cancelledForceUntil = now + kCancelledForceCooldown;
  return ended;
}

void ActionWindow::Abandon() {
  ActionRegistry::Get().Unbind(*this);
  if (m_ownsForce && g_forcedWindow == this)
    g_forcedWindow = nullptr;
  m_ownsForce = false;
  m_state = State::Ended;
}

void ActionWindow::Release() {
  if (!End())
    Abandon();
}

ActionWindow::State ActionWindow::GetState() const { return m_state; }

const std::vector<std::unique_ptr<IAction>> &ActionWindow::GetActions() const { return m_actions; }

} // namespace Actions
