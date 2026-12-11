#include "ActionRegistry.hpp"
#include "ActionWindow.hpp"
#include "NeuroSDK.hpp"
#include "Utils/DebugLog.hpp"
#include <algorithm>
#include <utility>

namespace Actions {

ActionRegistry &ActionRegistry::Get() {
  // Leaked on purpose: action windows owned by namespace-scope statics unbind from it in their destructors, which may
  // run after a function-local static would already have been destroyed.
  static auto *registry = new ActionRegistry;
  return *registry;
}

bool ActionRegistry::Bind(IAction &action) {
  const auto &name = action.GetDefinition().name;
  if (!m_entries.emplace(name, Entry{&action, nullptr}).second)
    return false;
  m_recentlyUnregistered.erase(name);
  return true;
}

void ActionRegistry::Unbind(IAction &action, ScopedState::Clock::time_point now) {
  auto entry = m_entries.find(action.GetDefinition().name);
  if (entry != m_entries.end() && entry->second.action == &action) {
    m_recentlyUnregistered[entry->first] = now;
    m_entries.erase(entry);
  }
}

bool ActionRegistry::Bind(ActionWindow &window) {
  for (const auto &action : window.GetActions()) {
    const auto &name = action->GetDefinition().name;
    if (m_entries.contains(name))
      return false;
  }
  for (const auto &action : window.GetActions()) {
    const auto &name = action->GetDefinition().name;
    m_entries.emplace(name, Entry{action.get(), &window});
    m_recentlyUnregistered.erase(name);
  }
  return true;
}

void ActionRegistry::Unbind(ActionWindow &window, ScopedState::Clock::time_point now) {
  for (auto iter = m_entries.begin(); iter != m_entries.end();) {
    if (iter->second.window == &window) {
      m_recentlyUnregistered[iter->first] = now;
      iter = m_entries.erase(iter);
    } else {
      ++iter;
    }
  }
}

bool ActionRegistry::IsBound(const std::string &name) const { return m_entries.contains(name); }

bool ActionRegistry::WasRecentlyUnregistered(const std::string &name, ScopedState::Clock::time_point now) {
  const auto iter = m_recentlyUnregistered.find(name);
  if (iter == m_recentlyUnregistered.end())
    return false;
  if (now - iter->second > kRecentlyUnregisteredWindow) {
    m_recentlyUnregistered.erase(iter);
    return false;
  }
  return true;
}

void ActionRegistry::Dispatch(std::vector<Request> requests, ScopedState::Clock::time_point now) {
  RetryPendingResults(now);

  for (const auto &request : requests) {
    _MESSAGE("ActionRegistry received action '%s' (id: %s)", request.name.c_str(), request.id.c_str());
    auto reject = [&](std::string message) {
      DeliverOrQueue({.id = request.id,
                      .actionName = request.name,
                      .success = false,
                      .message = std::move(message),
                      .execute = {},
                      .revalidate = {},
                      .queuedAt = now},
                     now);
    };

    if (request.id.empty()) {
      // Nothing can be answered or acknowledged without an id; leave the window alone so Neuro can retry.
      _WARNING("ActionRegistry dropped action '%s' because its request id is empty", request.name.c_str());
      continue;
    }

    auto entry = m_entries.find(request.name);
    if (entry == m_entries.end()) {
      _WARNING("ActionRegistry rejected unavailable action: %s", request.name.c_str());
      if (WasRecentlyUnregistered(request.name, now)) {
        reject("Unknown or recently unregistered action `" + request.name +
               "` (the game state changed). Choose from the currently registered actions.");
      } else {
        reject("Unknown or unavailable action `" + request.name + "`. Choose from the currently registered actions.");
      }
      continue;
    }
    if (HasPendingResult(request.name)) {
      reject("A previous request for `" + request.name + "` is still awaiting its result. Wait before retrying.");
      continue;
    }

    PreparedAction prepared = entry->second.action->Validate(request);
    if (!prepared.valid) {
      _WARNING("Action '%s' failed validation: %s", request.name.c_str(), prepared.message.c_str());
      reject(std::move(prepared.message));
      continue;
    }
    if (prepared.revalidate) {
      auto error = prepared.revalidate();
      if (error) {
        _WARNING("Action '%s' failed revalidation: %s", request.name.c_str(), error->c_str());
        reject(std::move(*error));
        continue;
      }
    }

    if (entry->second.window && !entry->second.window->End()) {
      reject("The decision changed while the action was being accepted. Choose again.");
      continue;
    }
    DeliverOrQueue({.id = request.id,
                    .actionName = request.name,
                    .success = true,
                    .message = std::move(prepared.message),
                    .execute = std::move(prepared.execute),
                    .revalidate = std::move(prepared.revalidate),
                    .queuedAt = now},
                   now);
  }
}

void ActionRegistry::Reset() {
  ++m_generation;
  m_entries.clear();
  m_recentlyUnregistered.clear();
  ActionWindow::ResetForceCooldown();
  for (auto &pending : m_pendingResults) {
    if (pending.success) {
      pending.success = false;
      pending.message = "Game state changed before the action could execute.";
    }
    pending.execute = {};
    pending.revalidate = {};
  }
}

void ActionRegistry::DropPendingResults() { m_pendingResults.clear(); }

bool ActionRegistry::HasPendingResult(const std::string &actionName) const {
  return std::any_of(m_pendingResults.begin(), m_pendingResults.end(),
                     [&](const PendingResult &pending) { return pending.actionName == actionName; });
}

void ActionRegistry::DeliverOrQueue(PendingResult result, ScopedState::Clock::time_point now) {
  if (!NeuroSDK::SendActionResult(result.id, result.success, result.message)) {
    _WARNING("Action '%s' result send deferred", result.actionName.c_str());
    result.queuedAt = now;
    m_pendingResults.push_back(std::move(result));
    return;
  }

  if (result.success && result.execute)
    result.execute();
  _MESSAGE("Action '%s' result delivered", result.actionName.c_str());
}

void ActionRegistry::RetryPendingResults(ScopedState::Clock::time_point now) {
  // Executions run after the loop: a callback may push new pending results or reset the registry, which would
  // invalidate the iterators of the loop below.
  struct Finished {
    std::string actionName;
    std::function<void()> execute;
  };
  std::vector<Finished> finished;

  for (auto iter = m_pendingResults.begin(); iter != m_pendingResults.end();) {
    if (now - iter->queuedAt >= kPendingResultTimeout) {
      _WARNING("Dropping expired deferred result for action '%s' (id: %s); server timeout elapsed",
               iter->actionName.c_str(), iter->id.c_str());
      iter = m_pendingResults.erase(iter);
      continue;
    }
    if (iter->success && iter->revalidate) {
      auto error = iter->revalidate();
      if (error) {
        iter->success = false;
        iter->message = std::move(*error);
        iter->execute = {};
        iter->revalidate = {};
      }
    }
    if (!NeuroSDK::SendActionResult(iter->id, iter->success, iter->message)) {
      ++iter;
      continue;
    }

    finished.push_back({iter->actionName, iter->success ? std::move(iter->execute) : std::function<void()>{}});
    iter = m_pendingResults.erase(iter);
  }

  for (auto &entry : finished) {
    if (entry.execute)
      entry.execute();
    _MESSAGE("Deferred action '%s' result delivered", entry.actionName.c_str());
  }
}

} // namespace Actions
