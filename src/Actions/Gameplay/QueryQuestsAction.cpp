#include "QueryQuestsAction.hpp"
#include "Actions/ActionData.hpp"
#include "GameplayHandler.hpp"
#include <optional>
#include <utility>

namespace Actions::Gameplay {
namespace {

const Definition kDefinition = {
    .name = "query_quests",
    .description = "List current incomplete quest objectives, grouped by quest with category tags (main story first) "
                   "and ids that can be passed to select_quest, and say which quest is already selected.",
    .schema = {}};

} // namespace

const Definition &QueryQuestsAction::GetDefinition() const { return kDefinition; }

PreparedAction QueryQuestsAction::Validate(const Request &request) {
  std::string error;
  if (!ActionData::ValidateNoParameters(request.data, error))
    return PreparedAction::Failure(std::move(error));
  return GameplayHandler::PrepareQueryQuests();
}

} // namespace Actions::Gameplay
