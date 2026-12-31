#pragma once

#include "Actions/Action.hpp"
#include "Inventory/ItemQuery.hpp"
#include <optional>
#include <string>

namespace Menus::ContainerHandler {

void Reset(bool connectionLost = false);
bool Process();
// The container is the top menu, its listing went out, and nothing is queued, retried or closing: the game is waiting
// on Neuro's next container action. The idle poker does not count such a menu as busy (todo 40).
bool AwaitsDecision();
std::string ActiveTitle();
std::string DescribeStatus();
Actions::PreparedAction PrepareQuery(bool ownInventory, int page, Inventory::ItemQueryType type);
Actions::PreparedAction PrepareTransfer(bool stow, int index, std::optional<int> requestedQuantity = std::nullopt);
Actions::PreparedAction PrepareLootAll();
Actions::PreparedAction PrepareClose();

} // namespace Menus::ContainerHandler
