#include "CharacterEditorHandler.hpp"
#include "GameUI.h"
#include "utils/ScopedState.hpp"
#include "utils/UIUtils.hpp"
#include <chrono>

namespace Menus::CharacterEditorHandler {
namespace {

constexpr auto kAdvanceDelay = std::chrono::milliseconds(500);
ScopedState::Delay g_advanceDelay;

RaceSexMenu *GetOpenMenu() {
  auto *menu = RaceSexMenu::Get();
  if (!menu || !menu->tile || !UIUtils::IsTopMenu(menu, Interface::RaceMenu))
    return nullptr;
  return menu;
}

} // namespace

void Reset() { g_advanceDelay.Reset(); }

bool Process() {
  auto *menu = GetOpenMenu();
  if (!menu) {
    Reset();
    return false;
  }

  // A writable copy: Tile::GetComponent splits the path in place, so a string literal would be modified.
  char componentPath[] = "NOGLOW_BRANCH/RSM_Background/RSM_next_button";
  auto *nextButton = menu->tile->GetComponentTile(componentPath);
  if (UIUtils::IsControlAvailable(nextButton) && g_advanceDelay.Ready(menu, nextButton->name.c_str(), kAdvanceDelay) &&
      UIUtils::ClickTile(menu, nextButton)) {
    g_advanceDelay.Reset();
  }
  return true;
}

std::string DescribeStatus() {
  if (GetOpenMenu())
    return "Advancing through the character appearance screen.";
  return {};
}

} // namespace Menus::CharacterEditorHandler
