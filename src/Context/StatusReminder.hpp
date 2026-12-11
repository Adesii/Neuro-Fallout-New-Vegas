#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace Context {

// Periodic status reminders while the game is busy or blocked (todo 06). Engine-free (tests/StatusReminderTests.cpp);
// NeuroSDK::MainLoop feeds it once per frame from MenuHandler/CombatHandler/WalkerHandler/gameplay state and sends any
// reminder silently so Neuro knows what is happening without being interrupted mid-thought.
class StatusReminder {
public:
  static constexpr float kFirstInterval = 7.0f;   // seconds of uninterrupted busy/blocked state before first reminder
  static constexpr float kRepeatInterval = 10.0f; // seconds between repeat reminders for the same ongoing state
  static constexpr float kMinGap = 5.0f;          // never two reminders closer than this

  void Reset();
  // Postpones the next reminder without forgetting the current state (used on outgoing context, forces, and actions).
  void NotifyActivity();
  std::optional<std::string> Update(float dt, std::string_view status);

private:
  std::string m_status;
  float m_elapsed = 0.0f;
  float m_sinceLastReminder = kMinGap;
  bool m_sentForStatus = false;
};

} // namespace Context
