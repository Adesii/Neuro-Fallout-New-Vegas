#pragma once

#include "Actions/Action.hpp"
#include "Inventory/ItemQuery.hpp"
#include <string>

namespace Menus::InventoryHandler {

enum class Operation { Equip, Unequip, Use, Drop };

void Reset(bool connectionLost = false);
bool Process();
bool IsExecuting();
bool AwaitsDecision();
std::string DescribeStatus();
Actions::PreparedAction PrepareQuery(int page, Inventory::ItemQueryType type);
Actions::PreparedAction PrepareItem(Operation operation, int index);

} // namespace Menus::InventoryHandler
