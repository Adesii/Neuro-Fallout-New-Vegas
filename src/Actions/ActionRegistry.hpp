#pragma once

#include "Action.hpp"
#include "utils/ScopedState.hpp"
#include <chrono>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Actions {

class ActionWindow;

class ActionRegistry {
public:
  // Server gives up on unanswered actions after ~20 s (SPECIFICATION.md); don't execute stale deferred actions past it.
  static constexpr auto kPendingResultTimeout = std::chrono::seconds(20);
  // Mirrors Unity/Godot _dyingActions so late in-flight requests get a clearer message than a totally unknown action.
  static constexpr auto kRecentlyUnregisteredWindow = std::chrono::seconds(10);

  static ActionRegistry &Get();

  bool Bind(IAction &action);
  void Unbind(IAction &action, ScopedState::Clock::time_point now = ScopedState::Clock::now());
  bool Bind(ActionWindow &window);
  void Unbind(ActionWindow &window, ScopedState::Clock::time_point now = ScopedState::Clock::now());
  bool IsBound(const std::string &name) const;
  void Dispatch(std::vector<Request> requests, ScopedState::Clock::time_point now = ScopedState::Clock::now());
  void Reset();
  // Results owed for request ids of a dead connection can never be delivered usefully.
  void DropPendingResults();
  bool HasPendingResult(const std::string &actionName) const;
  bool HasPendingResults() const { return !m_pendingResults.empty(); }
  // Incremented by every Reset(), so owners with their own retry state can tell that the world was reset.
  uint64_t Generation() const { return m_generation; }

private:
  struct Entry {
    IAction *action = nullptr;
    ActionWindow *window = nullptr;
  };

  struct PendingResult {
    std::string id;
    std::string actionName;
    bool success = false;
    std::string message;
    std::function<void()> execute;
    std::function<std::optional<std::string>()> revalidate;
    ScopedState::Clock::time_point queuedAt{};
  };

  std::unordered_map<std::string, Entry> m_entries;
  std::unordered_map<std::string, ScopedState::Clock::time_point> m_recentlyUnregistered;
  std::vector<PendingResult> m_pendingResults;
  uint64_t m_generation = 0;

  void DeliverOrQueue(PendingResult result, ScopedState::Clock::time_point now);
  void RetryPendingResults(ScopedState::Clock::time_point now);
  bool WasRecentlyUnregistered(const std::string &name, ScopedState::Clock::time_point now);
};

} // namespace Actions
