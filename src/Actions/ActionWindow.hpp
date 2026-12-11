#pragma once

#include "Action.hpp"
#include "NeuroSDK.hpp"
#include "utils/ScopedState.hpp"
#include <chrono>
#include <memory>
#include <string>
#include <vector>

namespace Actions {

class ActionWindow {
public:
  enum class State { Building, Registered, Forced, Closing, Ended, Faulted };
  // Brief settle window after cancelling an unanswered force so a covering menu does not fire a competing
  // actions/force on the exact same frame as actions/unregister.
  static constexpr auto kCancelledForceCooldown = std::chrono::milliseconds(500);

  ActionWindow() = default;
  ActionWindow(const ActionWindow &) = delete;
  ActionWindow &operator=(const ActionWindow &) = delete;
  // Never leaves the process-wide force guard held by a window that no longer exists.
  ~ActionWindow();

  ActionWindow &Add(std::unique_ptr<IAction> action);
  ActionWindow &SetForce(std::string query, std::string state,
                         NeuroSDK::ActionPriority priority = NeuroSDK::ActionPriority::High,
                         bool ephemeralContext = true);

  // True while any window owns the process-wide force (Neuro is expected to answer it).
  static bool ForceOutstanding();
  static void ResetForceCooldown();

  bool Register(ScopedState::Clock::time_point now = ScopedState::Clock::now());
  bool End();
  // Ends an unanswered window and, if it owned an active force, arms kCancelledForceCooldown before another force
  // can register. Use this when game state cancels a force (obstructing menu, changed options, vanished target).
  bool Cancel(ScopedState::Clock::time_point now = ScopedState::Clock::now());
  void Abandon();
  // End() so the server drops the actions and any force; Abandon() when it cannot be notified.
  void Release();
  State GetState() const;
  const std::vector<std::unique_ptr<IAction>> &GetActions() const;

private:
  State m_state = State::Building;
  std::string m_forceQuery;
  std::string m_forceState;
  NeuroSDK::ActionPriority m_forcePriority = NeuroSDK::ActionPriority::High;
  bool m_forceEphemeralContext = true;
  std::vector<std::unique_ptr<IAction>> m_actions;
  bool m_ownsForce = false;
};

} // namespace Actions
