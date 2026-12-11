#include "ConfirmQuestChangeAction.hpp"
#include "Actions/ActionData.hpp"
#include "Actions/Json/JsonSchema.hpp"
#include "Context/QuestFollowLogic.hpp"
#include "GameplayHandler.hpp"
#include <string>
#include <utility>

namespace Actions::Gameplay {
namespace {

constexpr const char *kChoice = "choice";

Definition BuildDefinition() {
  auto schema = Json::JsonSchema::Object();
  auto choice = Json::JsonSchema::String();
  choice.Enum({std::string("yes"), std::string("no")});
  schema.Property(kChoice, std::move(choice), true);
  return {.name = "confirm_quest_change",
          .description =
              "Confirm whether to change course from your previously followed quest to the newly requested quest. "
              "Pass \"yes\" to switch or \"no\" to keep your current quest.",
          .schema = std::move(schema)};
}

const Definition kDefinition = BuildDefinition();

} // namespace

ConfirmQuestChangeAction::ConfirmQuestChangeAction(uint64_t generation) : m_generation(generation) {}

const Definition &ConfirmQuestChangeAction::GetDefinition() const { return kDefinition; }

PreparedAction ConfirmQuestChangeAction::Validate(const Request &request) {
  std::string error;
  auto data = ActionData::Parse(request.data, error);
  if (!data)
    return PreparedAction::Failure(std::move(error));
  if (!data->IsObject() || data->Size() != 1)
    return PreparedAction::Failure("Expected exactly one string property named choice (\"yes\" or \"no\").");

  std::string rawChoice;
  if (!data->GetString(kChoice, rawChoice))
    return PreparedAction::Failure("choice must be \"yes\" or \"no\".");

  bool confirm = false;
  if (!Quests::ParseConfirmationChoice(rawChoice, confirm, error))
    return PreparedAction::Failure(std::move(error));

  GameplayHandler::QuestChangeConfirmation decision;
  if (!GameplayHandler::ValidateQuestChangeConfirmation(m_generation, confirm, decision, error))
    return PreparedAction::Failure(std::move(error));

  return PreparedAction::Success([decision]() { GameplayHandler::ExecuteQuestChangeConfirmation(decision); },
                                 Revalidator([decision](std::string &revalidationError) {
                                   return GameplayHandler::RevalidateQuestChangeConfirmation(decision,
                                                                                             revalidationError);
                                 }));
}

} // namespace Actions::Gameplay
