#include "PersistentActionSet.hpp"
#include "ActionRegistry.hpp"
#include "NeuroSDK.hpp"
#include "Utils/DebugLog.hpp"
#include <unordered_set>
#include <utility>

namespace Actions {

PersistentActionSet &PersistentActionSet::Add(std::unique_ptr<IAction> action) {
  if (m_state == State::Unregistered && action)
    m_actions.push_back(std::move(action));
  return *this;
}

bool PersistentActionSet::Register(ScopedState::Clock::time_point now) {
  if (m_state == State::Closing && !Unregister())
    return false;
  if (m_state == State::Registered)
    return true;
  if (m_actions.empty())
    return false;

  const uint64_t generation = ActionRegistry::Get().Generation();
  if (generation != m_retryGeneration) {
    m_retryGeneration = generation;
    m_retry.Reset();
  }
  if (!m_retry.Ready(now))
    return false;

  std::vector<Definition> definitions;
  std::unordered_set<std::string> names;
  definitions.reserve(m_actions.size());
  for (const auto &action : m_actions) {
    const auto &definition = action->GetDefinition();
    if (!IsValidActionName(definition.name) || !names.insert(definition.name).second) {
      _WARNING("PersistentActionSet rejected invalid or duplicate action name: %s", definition.name.c_str());
      m_retry.Fail(now);
      return false;
    }
    definitions.push_back(definition);
  }

  size_t boundCount = 0;
  for (const auto &action : m_actions) {
    if (!ActionRegistry::Get().Bind(*action)) {
      _WARNING("PersistentActionSet failed to bind action: %s", action->GetDefinition().name.c_str());
      for (size_t index = 0; index < boundCount; ++index)
        ActionRegistry::Get().Unbind(*m_actions[index]);
      m_retry.Fail(now);
      return false;
    }
    ++boundCount;
  }

  if (!NeuroSDK::RegisterActions(definitions)) {
    for (const auto &action : m_actions)
      ActionRegistry::Get().Unbind(*action);
    m_retry.Fail(now);
    return false;
  }

  m_retry.Reset();
  m_state = State::Registered;
  _MESSAGE("PersistentActionSet registered %zu action(s)", m_actions.size());
  return true;
}

bool PersistentActionSet::Unregister() {
  if (m_state == State::Unregistered)
    return true;

  if (m_state != State::Closing) {
    for (const auto &action : m_actions)
      ActionRegistry::Get().Unbind(*action);
    m_state = State::Closing;
  }

  // Never unregister a name that another active handler has already rebound and registered (e.g. query_own_items
  // shared between ContainerHandler and InventoryHandler if a previous Closing retry lagged behind).
  std::vector<std::string> names;
  names.reserve(m_actions.size());
  for (const auto &action : m_actions) {
    const auto &name = action->GetDefinition().name;
    if (!ActionRegistry::Get().IsBound(name))
      names.push_back(name);
  }
  if (!names.empty() && !NeuroSDK::UnregisterActions(names))
    return false;

  m_state = State::Unregistered;
  _MESSAGE("PersistentActionSet unregistered %zu action(s)", names.size());
  return true;
}

void PersistentActionSet::Abandon() {
  for (const auto &action : m_actions)
    ActionRegistry::Get().Unbind(*action);
  m_state = State::Unregistered;
  m_retry.Reset();
}

} // namespace Actions
