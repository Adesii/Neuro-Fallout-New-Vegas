#include "SelectTraitAction.hpp"
#include "Actions/ActionData.hpp"
#include "Actions/Json/JsonSchema.hpp"
#include "Menus/TraitsHandler.hpp"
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
  return {.name = "select_trait",
          .description = "Select a trait by index. If all trait slots are occupied, pass unselect to remove a "
                         "currently selected trait first; otherwise unselect may be omitted.",
          .schema = std::move(schema)};
}

} // namespace

SelectTraitAction::SelectTraitAction(size_t optionCount) : m_definition(BuildDefinition(optionCount)) {}

const Definition &SelectTraitAction::GetDefinition() const { return m_definition; }

PreparedAction SelectTraitAction::Validate(const Request &request) {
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

  Menus::TraitsHandler::SelectionSnapshot snapshot;
  if (!Menus::TraitsHandler::ValidateSelection(select, unselect, snapshot, error))
    return PreparedAction::Failure(std::move(error));
  return PreparedAction::Success([snapshot]() { Menus::TraitsHandler::StartSelection(snapshot); },
                                 Revalidator([snapshot](std::string &revalidationError) {
                                   return Menus::TraitsHandler::RevalidateSelection(snapshot, revalidationError);
                                 }));
}

} // namespace Actions::Menu
