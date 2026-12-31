#include "LootItemAction.hpp"
#include "Actions/ActionData.hpp"
#include "Inventory/ItemQuery.hpp"
#include "Menus/ContainerHandler.hpp"
#include <optional>
#include <utility>

namespace Actions::Container {
namespace {

const Definition kDefinition = {
    .name = "loot_item",
    .description = "Take items from a listed stack using its one-based stable index from the last container listing. "
                   "Optional positive quantity takes that many items (omit or exceed the stack size to take the entire "
                   "stack). The initial open-container listing supports indexes 1 through 15.",
    .schema = Inventory::BuildItemTransferSchema()};

} // namespace

const Definition &LootItemAction::GetDefinition() const { return kDefinition; }

PreparedAction LootItemAction::Validate(const Request &request) {
  std::string error;
  auto data = ActionData::Parse(request.data, error);
  if (!data)
    return PreparedAction::Failure(std::move(error));
  int index = 0;
  std::optional<int> quantity;
  if (!Inventory::ParseItemTransfer(*data, index, quantity, error))
    return PreparedAction::Failure(std::move(error));
  return Menus::ContainerHandler::PrepareTransfer(false, index, quantity);
}

} // namespace Actions::Container
