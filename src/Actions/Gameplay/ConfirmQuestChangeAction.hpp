#pragma once

#include "Actions/Action.hpp"
#include <cstdint>

namespace Actions::Gameplay {

class ConfirmQuestChangeAction final : public IAction {
public:
  explicit ConfirmQuestChangeAction(uint64_t generation);

  const Definition &GetDefinition() const override;
  PreparedAction Validate(const Request &request) override;

private:
  uint64_t m_generation = 0;
};

} // namespace Actions::Gameplay
