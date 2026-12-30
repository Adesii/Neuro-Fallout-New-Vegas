#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

class Menu;
class Tile;

namespace UIUtils {

std::string CopyBoundedString(const char *text, size_t capacity);
std::string GetTileString(Tile *tile);
// True when the menu is the top menu or the active menu in menu mode. Never infer this from the
// menu singleton alone: engine singletons stay allocated after their menu closes.
bool IsTopMenu(Menu *menu, uint32_t menuId);
// Looks up a live Menu* by its Interface::Menus ID via the engine's tile-menu table.
// Do NOT call vendored JG's InterfaceManager::GetMenuByType(): 0x00A09030 returns TileMenu*, not Menu*.
Menu *GetMenuByType(uint32_t menuId);

enum class ControlMatch {
  Missing,
  ExactPath,
  DescendantName,
  DescendantId,
};

struct ControlLookup {
  Tile *tile = nullptr;
  ControlMatch match = ControlMatch::Missing;
};

// ClickTile, but only when the tile is visible and enabled (IsControlAvailable); false otherwise.
bool ClickAvailable(Menu *menu, Tile *tile);
bool ClickTile(Menu *menu, Tile *tile);
Tile *GetControl(Menu *menu, const char *name);
// Tries the exact XML path first, then falls back to a breadth-first search of the menu's tile tree by leaf name and
// (when fallbackId >= 0) by kTileValue_id so UI mods that reparent or rename container tiles still resolve cleanly.
ControlLookup FindControl(Menu *menu, const char *path, int fallbackId = -1);
bool ClickControl(Menu *menu, const char *name);
// Visible and targetable, treating absent traits as their defaults.
bool IsControlAvailable(Tile *tile);
} // namespace UIUtils
