#include "Inventory/MenuItems.hpp"
#include "GameAPI.h"
#include "GameForms.h"
#include "utils/UIUtils.hpp"
#include <algorithm>
#include <sstream>

namespace Inventory {
namespace {

// FNV keeps non-playable equipped forms (such as Pip-Boy 3000 and Pip-Boy Glove) in InventoryMenu::itemList with
// row->byte08 permanently hidden. Exclude them so listings never expose unactionable hidden rows (or pick one as the
// page-navigation anchor in InventoryHandler). Matches JIP-LN-NVSE Cmd_LNIsPlayable_Execute.
bool IsPlayableMenuItem(TESForm *form) {
  if (!form)
    return false;
  switch (form->eFormType) {
  case _FormType::TESObjectARMO:
    return static_cast<TESObjectARMO *>(form)->bipedModel.IsPlayable();
  case _FormType::TESObjectCLOT:
    return static_cast<TESObjectCLOT *>(form)->bipedModel.IsPlayable();
  case _FormType::TESObjectWEAP:
    return static_cast<TESObjectWEAP *>(form)->IsPlayable();
  case _FormType::TESAmmo:
    return static_cast<TESAmmo *>(form)->IsPlayable();
  default:
    return true;
  }
}

} // namespace

ItemIdentity GetItemIdentity(const ItemChange &item) {
  ExtraDataList *extra = nullptr;
  for (auto *node = item.pExtraLists; node && !extra; node = node->GetNext())
    extra = node->GetItem();
  return {item.pObject->GetFormID(), reinterpret_cast<uintptr_t>(extra)};
}

bool MatchesItemIdentity(const ItemChange &item, const ItemIdentity &identity) {
  if (!item.pObject || item.pObject->GetFormID() != identity.formId)
    return false;
  if (!identity.extra)
    return !GetItemIdentity(item).extra;
  for (auto *node = item.pExtraLists; node; node = node->GetNext())
    if (reinterpret_cast<uintptr_t>(node->GetItem()) == identity.extra)
      return true;
  return false;
}

ListBoxItem<ItemChange *> *FindMenuItem(MenuItemEntryList &items, const ItemIdentity &identity, bool *ambiguous) {
  if (ambiguous)
    *ambiguous = false;
  ListBoxItem<ItemChange *> *found = nullptr;
  for (auto *node = items.GetHead(); node; node = node->GetNext()) {
    auto *row = node->GetItem();
    if (!row || !row->tile || !row->object || row->object->iNumber <= 0 || !IsPlayableMenuItem(row->object->pObject) ||
        !MatchesItemIdentity(*row->object, identity))
      continue;
    // A base form alone must never select one of several condition/modification stacks.
    if (found) {
      if (ambiguous)
        *ambiguous = true;
      return nullptr;
    }
    found = row;
  }
  return found;
}

size_t CountMenuItems(MenuItemEntryList &items, ItemQueryType type) {
  size_t count = 0;
  for (auto *node = items.GetHead(); node; node = node->GetNext()) {
    auto *row = node->GetItem();
    auto *item = row ? row->object : nullptr;
    if (item && item->iNumber > 0 && IsPlayableMenuItem(item->pObject) && MatchesQuery(item->pObject, type))
      ++count;
  }
  return count;
}

std::vector<ListedItem> ReadMenuItemPage(MenuItemEntryList &items, ItemQueryType type, size_t first) {
  std::vector<ListedItem> listed;
  listed.reserve(kItemsPerPage);
  size_t index = 0;
  for (auto *node = items.GetHead(); node && listed.size() < kItemsPerPage; node = node->GetNext()) {
    auto *row = node->GetItem();
    auto *item = row ? row->object : nullptr;
    if (!item || item->iNumber <= 0 || !IsPlayableMenuItem(item->pObject) || !MatchesQuery(item->pObject, type))
      continue;
    if (index++ < first)
      continue;
    std::string name = UIUtils::GetTileString(row->tile ? row->tile->GetChild("ListItemText") : nullptr);
    if (name.empty())
      name = UIUtils::GetTileString(row->tile);
    if (name.empty())
      name = GetFullName(item->pObject);
    name = StripRowQuantitySuffix(name, item->iNumber);
    listed.push_back({GetItemIdentity(*item), std::move(name), item->iNumber, item->GetWorn(false)});
  }
  return listed;
}

std::optional<std::string> ValidateMenuPage(MenuItemEntryList &items, int page, ItemQueryType type) {
  return ValidatePage(CountMenuItems(items, type), page);
}

} // namespace Inventory
