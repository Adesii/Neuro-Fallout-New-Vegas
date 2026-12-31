#include "Inventory/QuantityPrompt.hpp"
#include "GameUI.h"
#include "Utils/DebugLog.hpp"
#include "utils/UIUtils.hpp"
#include <algorithm>
#include <cmath>
#include <optional>

namespace Inventory {
namespace {

// A transfer reaches its target amount in at most this many visible steps, keeping large ammunition stacks well inside
// the executors' timeouts.
constexpr int kMaxAdjustSteps = 30;

// Control IDs from quantity_menu.xml and QuantityMenu::HandleClick (0x007ABE40 in FalloutNV.exe 1.4.0.525).
constexpr int kDecreaseArrowId = 1;
constexpr int kIncreaseArrowId = 2;
constexpr int kOkButtonId = 4;
constexpr int kCancelButtonId = 5;

std::optional<int> ReadSelectedAmount(QuantityMenu &menu, bool *fromTextTile = nullptr) {
  // QuantityMenu::HandleClick (0x007ABE49) reads the selected amount exclusively from tile34 (QM_AmountChosen) via
  // Tile::GetValueFloat(kTileValue_string), NOT menu.currentQtt (+0x40) or tile28 user2.
  if (menu.tile34) {
    if (auto *val = menu.tile34->GetValue(kTileValue_string)) {
      if (fromTextTile)
        *fromTextTile = true;
      return static_cast<int>(std::lround(val->num));
    }
  }
  if (fromTextTile)
    *fromTextTile = false;
  if (menu.tile28) {
    if (auto *val = menu.tile28->GetValue(kTileValue_user2))
      return static_cast<int>(std::lround(val->num));
  }
  return std::nullopt;
}

bool ClickQuantityControl(QuantityMenu &menu, Tile *directTile, const char *path, int controlId) {
  if (directTile && UIUtils::ClickTile(&menu, directTile))
    return true;
  if (auto lookup = UIUtils::FindControl(&menu, path, controlId); lookup.tile && UIUtils::ClickTile(&menu, lookup.tile))
    return true;
  return false;
}

} // namespace

QuantityMenu *ActiveQuantityMenu() {
  if (Interface::GetTopMenuID() != Interface::Quantity && !Menu::IsMenuVisible(Interface::Quantity))
    return nullptr;
  // Do not rely on InterfaceManager::activeMenu: it only tracks the menu currently hovered by the cursor.
  auto *menu = UIUtils::GetMenuByType(Interface::Quantity);
  return menu && menu->GetID() == Interface::Quantity ? static_cast<QuantityMenu *>(menu) : nullptr;
}

void CancelQuantity(QuantityMenu &menu) {
  ClickQuantityControl(menu, menu.tile3C, "NOGLOW_BRANCH/QM_MainRect/QM_CancelButton", kCancelButtonId);
}

QuantityStep AdvanceQuantity(QuantityMenu &menu, int stackCount, int targetQuantity) {
  if (stackCount < 1 || targetQuantity < 1 || targetQuantity > stackCount)
    return QuantityStep::Failed;

  auto *maximum = menu.tile28 ? menu.tile28->GetValue(kTileValue_user0) : nullptr;
  if (!maximum || static_cast<int>(std::lround(maximum->num)) != stackCount) {
    _WARNING("QuantityPrompt: max mismatch (expected=%d, tile28=%p, user0=%.2f).", stackCount,
             static_cast<void *>(menu.tile28), maximum ? maximum->num : -1.0f);
    return QuantityStep::Mismatch;
  }

  bool fromTextTile = false;
  auto selected = ReadSelectedAmount(menu, &fromTextTile);
  if (!selected) {
    _WARNING("QuantityPrompt: unable to read selected amount (tile34=%p, tile28=%p).", static_cast<void *>(menu.tile34),
             static_cast<void *>(menu.tile28));
    return QuantityStep::Failed;
  }

  const int stepBudget = std::max(1, (stackCount + kMaxAdjustSteps - 1) / kMaxAdjustSteps);
  if (*selected < targetQuantity) {
    const int clicks = std::min(targetQuantity - *selected, stepBudget);
    for (int click = 0; click < clicks && *selected < targetQuantity; ++click) {
      if (!ClickQuantityControl(menu, menu.tile30, "NOGLOW_BRANCH/QM_MainRect/QM_IncreaseArrow", kIncreaseArrowId))
        return QuantityStep::Failed;
      selected = ReadSelectedAmount(menu, &fromTextTile);
      if (!selected)
        return QuantityStep::Failed;
    }
    return QuantityStep::Adjusting;
  }

  if (*selected > targetQuantity) {
    const int clicks = std::min(*selected - targetQuantity, stepBudget);
    for (int click = 0; click < clicks && *selected > targetQuantity; ++click) {
      if (!ClickQuantityControl(menu, menu.tile2C, "NOGLOW_BRANCH/QM_MainRect/QM_DecreaseArrow", kDecreaseArrowId))
        return QuantityStep::Failed;
      selected = ReadSelectedAmount(menu, &fromTextTile);
      if (!selected)
        return QuantityStep::Failed;
    }
    return QuantityStep::Adjusting;
  }

  // Never click OK until tile34 (QM_AmountChosen) itself evaluates to targetQuantity; QuantityMenu::HandleClick
  // (0x007ABE49) reads tile34->GetValueFloat(kTileValue_string) and passes 0 if it is null/unevaluated.
  if (!fromTextTile)
    return QuantityStep::Adjusting;

  if (!ClickQuantityControl(menu, menu.tile38, "NOGLOW_BRANCH/QM_MainRect/QM_OKButton", kOkButtonId))
    return QuantityStep::Failed;
  _VMESSAGE("QuantityPrompt: confirmed %d/%d", *selected, stackCount);
  return QuantityStep::Confirmed;
}

QuantityStep AdvanceWholeStack(QuantityMenu &menu, int count) { return AdvanceQuantity(menu, count, count); }

} // namespace Inventory
