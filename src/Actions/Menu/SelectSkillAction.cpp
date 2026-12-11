#include "SelectSkillAction.hpp"
#include "Actions/ActionData.hpp"
#include "Actions/Json/JsonSchema.hpp"
#include "Menus/CharGenHandler.hpp"
#include <string>
#include <utility>

namespace Actions::Menu {
namespace {

constexpr const char *kSelect = "select";
constexpr const char *kUnselect = "unselect";

Definition BuildDefinition(size_t optionCount) {
  auto schema = Actions::Json::JsonSchema::Object();
  auto select = Actions::Json::JsonSchema::Integer();
  select.Minimum(0).Maximum(static_cast<int>(optionCount - 1));
  schema.Property(kSelect, std::move(select), true);
  auto unselect = Actions::Json::JsonSchema::Integer();
  unselect.Minimum(0).Maximum(static_cast<int>(optionCount - 1));
  schema.Property(kUnselect, std::move(unselect), false);
  return {.name = "select_skill",
          .description = "Tag a skill by index. If all tag slots are occupied, pass unselect to untag a currently "
                         "selected skill first; otherwise unselect may be omitted.",
          .schema = std::move(schema)};
}

} // namespace

SelectSkillAction::SelectSkillAction(size_t optionCount) : m_definition(BuildDefinition(optionCount)) {}

const Definition &SelectSkillAction::GetDefinition() const { return m_definition; }

PreparedAction SelectSkillAction::Validate(const Request &request) {
  std::string error;
  auto data = ActionData::Parse(request.data, error);
  if (!data)
    return PreparedAction::Failure(std::move(error));
  if (!data->IsObject() || data->Size() < 1 || data->Size() > 2 || !data->HasProperty(kSelect) ||
      (data->Size() == 2 && !data->HasProperty(kUnselect)))
    return PreparedAction::Failure("Expected integer property select and optional integer property unselect.");

  int select = -1;
  if (!data->GetInteger(kSelect, select))
    return PreparedAction::Failure("select must be an integer.");
  int unselect = -1;
  if (data->HasProperty(kUnselect) && !data->GetInteger(kUnselect, unselect))
    return PreparedAction::Failure("unselect must be an integer.");

  Menus::CharGenHandler::SelectionSnapshot snapshot;
  if (!Menus::CharGenHandler::ValidateSelection(select, unselect, snapshot, error))
    return PreparedAction::Failure(std::move(error));
  return PreparedAction::Success([snapshot]() { Menus::CharGenHandler::StartSelection(snapshot); },
                                 Revalidator([snapshot](std::string &revalidationError) {
                                   return Menus::CharGenHandler::RevalidateSelection(snapshot, revalidationError);
                                 }));
}

} // namespace Actions::Menu
