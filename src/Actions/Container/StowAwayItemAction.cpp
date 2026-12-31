#include "StowAwayItemAction.hpp"
#include "Actions/ActionData.hpp"
#include "Inventory/ItemQuery.hpp"
#include "Menus/ContainerHandler.hpp"
#include <optional>
#include <utility>

namespace Actions::Container {
namespace {

const Definition kDefinition = {
    .name = "stow_away_item",
    .description = "Stow items from a listed stack using its one-based stable index from the last own-items listing. "
                   "Optional positive quantity stows that many items (omit or exceed the stack size to stow the entire "
                   "stack). Query your items first to obtain current indexes.",
    .schema = Inventory::BuildItemTransferSchema()};

} // namespace

const Definition &StowAwayItemAction::GetDefinition() const { return kDefinition; }

PreparedAction StowAwayItemAction::Validate(const Request &request) {
  std::string error;
  auto data = ActionData::Parse(request.data, error);
  if (!data)
    return PreparedAction::Failure(std::move(error));
  int index = 0;
  std::optional<int> quantity;
  if (!Inventory::ParseItemTransfer(*data, index, quantity, error))
    return PreparedAction::Failure(std::move(error));
  return Menus::ContainerHandler::PrepareTransfer(true, index, quantity);
}

} // namespace Actions::Container
