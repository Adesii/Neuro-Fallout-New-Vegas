#include "UIUtils.hpp"
#include "ControlPath.hpp"
#include "GameTiles.h"
#include "GameUI.h"
#include <cstddef>
#include <deque>
#include <optional>
#include <string>

namespace UIUtils {
namespace {

static_assert(offsetof(TileMenu, menu) == 0x3C, "TileMenu::menu offset must match FNV 1.4.0.525 (0x00A03CF8)");

bool IsClickableControl(Tile *tile) { return tile && IsControlAvailable(tile) && tile->GetValue(kTileValue_id); }

template <typename Predicate> Tile *FindDescendant(Tile *root, Predicate &&matches) {
  if (!root)
    return nullptr;
  AutoTileLock lock;
  std::deque<Tile *> queue;
  queue.push_back(root);
  Tile *unavailableFallback = nullptr;
  while (!queue.empty()) {
    Tile *current = queue.front();
    queue.pop_front();
    auto iter = current->children.GetHeadPos();
    while (iter) {
      Tile *child = current->children.GetNext(iter);
      if (!child)
        continue;
      if (matches(child)) {
        if (IsClickableControl(child))
          return child;
        if (!unavailableFallback)
          unavailableFallback = child;
      }
      queue.push_back(child);
    }
  }
  return unavailableFallback;
}

} // namespace

Menu *GetMenuByType(uint32_t menuId) {
  // 0x00A09030 indexes g_TileMenuArray (0x011F3508) and returns TileMenu*, not Menu* (verified against
  // FalloutNV.exe 1.4.0.525 0x00A09030/0x00A03C90, NVSE GameUI.cpp:24-34, and JIP-LN-NVSE GameUI.cpp:14-20).
  AutoTileLock lock;
  auto *tileMenu = CdeclCall<TileMenu *>(0xA09030, menuId);
  if (!tileMenu || tileMenu->GetType() != Tile::kTileID_menu)
    return nullptr;
  return tileMenu->menu;
}

std::string CopyBoundedString(const char *text, size_t capacity) {
  if (!text)
    return {};
  size_t length = 0;
  while (length < capacity && text[length] != '\0')
    ++length;
  return std::string(text, length);
}

std::string GetTileString(Tile *tile) {
  if (!tile)
    return {};
  auto *value = tile->GetValue(kTileValue_string);
  return value && value->str ? value->str : "";
}

bool IsTopMenu(Menu *menu, uint32_t menuId) {
  if (!menu)
    return false;
  if (Interface::GetTopMenuID() == menuId)
    return true;
  auto *manager = InterfaceManager::GetSingleton();
  return manager && manager->IsInMenuMode() && manager->activeMenu == menu;
}

bool ClickAvailable(Menu *menu, Tile *tile) { return IsControlAvailable(tile) && ClickTile(menu, tile); }

bool ClickTile(Menu *menu, Tile *tile) {
  if (!menu || !tile)
    return false;
  auto *id = tile->GetValue(kTileValue_id);
  if (!id)
    return false;
  menu->HandleClick(id->num, tile);
  return true;
}

Tile *GetControl(Menu *menu, const char *name) {
  if (!menu || !menu->tile || !name)
    return nullptr;
  // Tile::GetComponent writes NULs into the path while it walks it (JG GameTiles.cpp), so it needs a writable copy of
  // any length: a fixed buffer overflowed (and hit the CRT's invalid-parameter handler) on a long name.
  std::string path(name);
  return menu->tile->GetComponentTile(path.data());
}

ControlLookup FindControl(Menu *menu, const char *path, int fallbackId) {
  if (!menu || !menu->tile)
    return {};

  Tile *exact = path ? GetControl(menu, path) : nullptr;
  if (IsClickableControl(exact))
    return {exact, ControlMatch::ExactPath};

  Tile *byName = nullptr;
  if (path) {
    const std::string_view leaf = LeafName(path);
    if (!leaf.empty()) {
      byName = FindDescendant(menu->tile, [leaf](Tile *tile) {
        return tile->name.pString && EqualsAsciiIgnoreCase(tile->name.pString, leaf);
      });
      if (IsClickableControl(byName))
        return {byName, ControlMatch::DescendantName};
    }
  }

  Tile *byId = nullptr;
  if (fallbackId >= 0) {
    byId = FindDescendant(menu->tile, [fallbackId](Tile *tile) {
      auto *id = tile->GetValue(kTileValue_id);
      return id && MatchesTileId(id->num, fallbackId);
    });
    if (IsClickableControl(byId))
      return {byId, ControlMatch::DescendantId};
  }

  if (exact)
    return {exact, ControlMatch::ExactPath};
  if (byName)
    return {byName, ControlMatch::DescendantName};
  if (byId)
    return {byId, ControlMatch::DescendantId};
  return {};
}

bool ClickControl(Menu *menu, const char *name) { return UIUtils::ClickTile(menu, GetControl(menu, name)); }

bool IsControlAvailable(Tile *tile) {
  if (!tile)
    return false;
  auto *visible = tile->GetValue(kTileValue_visible);
  auto *enabled = tile->GetValue(kTileValue_target);
  return TileIsAvailable(visible ? std::optional<float>(visible->num) : std::nullopt,
                         enabled ? std::optional<float>(enabled->num) : std::nullopt);
}
} // namespace UIUtils
