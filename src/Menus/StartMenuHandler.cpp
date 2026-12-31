#include "StartMenuHandler.hpp"
#include "GameObjects.h"
#include "GameUI.h"
#include "GameplayHandler.hpp"
#include "Menus/StartMenuPolicy.hpp"
#include "Utils/DebugLog.hpp"
#include "utils/ScopedState.hpp"
#include "utils/UIUtils.hpp"
#include <string>
#include <vector>

namespace Menus::StartMenuHandler {
namespace {

struct ListRow {
  Tile *tile = nullptr;
  std::string label;
};

StartMenuPolicy::Controller g_controller;
ScopedState::Delay g_actionDelay;
ScopedState::Observation g_stateObservation;
ScopedState::Observation g_popupObservation;
ScopedState::Observation g_unhandledPopupObservation;
bool g_autoEnabled = true;

bool IsContainerVisible(Tile *tile) {
  if (!tile)
    return false;
  auto *visible = tile->GetValue(kTileValue_visible);
  return visible && visible->num != 0.0f;
}

// StartMenu (id 1013, singleton 0x11DAAC0 in vendored GameUI.h) is shared between the title screen and the in-game
// Pause menu. Guard title-screen detection with three independent checks so the Pause menu is never touched:
// 1. GameplayHandler::IsReady() is false until PostLoadGame/NewGame (cleared on ExitToMainMenu/PreLoadGame).
// 2. PlayerCharacter has no loaded parentCell on the title screen (also used by itr-nvse StartNewGameCommand.cpp).
// 3. start_menu.xml keeps main_title (tile034, id 3) visible on the title screen and hides it on the Pause menu
//    (pause_background tile05C, id 13 binds <visible> to <not src="sibling(main_title)" trait="visible"/>).
bool IsTitleScreen(StartMenu *menu) {
  if (!menu || !menu->tile)
    return false;
  if (GameplayHandler::IsReady())
    return false;
  if (auto *player = PlayerCharacter::GetSingleton(); player && player->parentCell)
    return false;
  if (!menu->tile034)
    return false;
  if (auto *titleVisible = menu->tile034->GetValue(kTileValue_visible); titleVisible && titleVisible->num == 0.0f)
    return false;
  if (menu->tile05C) {
    if (auto *pauseVisible = menu->tile05C->GetValue(kTileValue_visible); pauseVisible && pauseVisible->num != 0.0f)
      return false;
  }
  return true;
}

bool IsSubmenuOpen(StartMenu *menu) {
  // tile02C=settings_container, tile030=options_container, tile040=saveload_container, tile060=downloads_container
  return IsContainerVisible(menu->tile02C) || IsContainerVisible(menu->tile030) || IsContainerVisible(menu->tile040) ||
         IsContainerVisible(menu->tile060);
}

std::vector<ListRow> ReadOptionRows(ListBox<StartMenu::Option> &listBox) {
  std::vector<ListRow> rows;
  for (auto *entry = listBox.GetHead(); entry; entry = entry->GetNext()) {
    auto *item = entry->GetItem();
    if (!item || !item->tile || item->byte08 != 0)
      continue;
    if (!UIUtils::IsControlAvailable(item->tile))
      continue;
    std::string label = UIUtils::GetTileString(item->tile);
    if (label.empty() && item->object && item->object->optionName)
      label = item->object->optionName;
    rows.push_back({item->tile, std::move(label)});
  }
  return rows;
}

std::vector<ListRow> ReadPopupButtons(MessageMenu *menu) {
  std::vector<ListRow> buttons;
  for (auto *entry = menu->buttonList.GetHead(); entry; entry = entry->GetNext()) {
    auto *item = entry->GetItem();
    if (!item || !item->tile)
      continue;
    buttons.push_back({item->tile, UIUtils::GetTileString(item->tile)});
  }
  return buttons;
}

std::vector<std::string> ExtractLabels(const std::vector<ListRow> &rows) {
  std::vector<std::string> labels;
  labels.reserve(rows.size());
  for (const auto &row : rows)
    labels.push_back(row.label);
  return labels;
}

std::string JoinLabels(const std::vector<ListRow> &rows) {
  std::string joined;
  for (const auto &row : rows)
    joined += (joined.empty() ? "\"" : ", \"") + row.label + "\"";
  return joined;
}

bool ClickListItem(Menu *menu, Tile *tile) {
  if (!menu || !tile)
    return false;
  if (UIUtils::ClickTile(menu, tile))
    return true;
  // ListBox::Insert normally assigns kTileValue_id = -1; match JIP ClickMenuButton if a modded item omits it.
  menu->HandleClick(-1, tile);
  return true;
}

void HandleStartupPopup(MessageMenu *msgMenu) {
  const std::string title = UIUtils::GetTileString(msgMenu->titleTile);
  const std::string text = UIUtils::GetTileString(msgMenu->messageText);
  const auto buttons = ReadPopupButtons(msgMenu);
  const auto labels = ExtractLabels(buttons);

  std::string signature = "popup\n" + title + "\n" + text;
  for (const auto &button : buttons)
    signature += "\n" + button.label;

  if (!g_popupObservation.IsCurrent(msgMenu, signature)) {
    g_popupObservation.Commit(msgMenu, signature);
    g_controller.ResetPopupRetries();
    _MESSAGE("StartMenuHandler: startup popup observed: title=\"%s\" text=\"%s\" buttons=[%s]", title.c_str(),
             text.c_str(), JoinLabels(buttons).c_str());
  }

  const auto decision = StartMenuPolicy::ChooseStartupPopupButton(title, text, labels);
  if (!decision.buttonIndex) {
    if (!g_unhandledPopupObservation.IsCurrent(msgMenu, signature)) {
      g_unhandledPopupObservation.Commit(msgMenu, signature);
      _WARNING("StartMenuHandler: startup popup has no safe automatic button; leaving it open for the user");
    }
    g_actionDelay.Reset();
    return;
  }

  const auto &target = buttons[*decision.buttonIndex];
  msgMenu->buttonList.SetSelectedTile(target.tile);
  msgMenu->buttonList.ScrollToHighlight();
  if (!g_actionDelay.Ready(msgMenu, signature, g_controller.PopupDelay()))
    return;

  if (ClickListItem(msgMenu, target.tile)) {
    g_controller.OnStartupPopupClicked(decision.kind);
    g_actionDelay.Reset();
    _MESSAGE("StartMenuHandler: clicked startup popup button \"%s\" (attempt %d, continueFailed=%d)",
             target.label.c_str(), g_controller.PopupClickAttempts(), g_controller.ContinueFailed() ? 1 : 0);
    if (g_controller.PopupClickAttempts() == StartMenuPolicy::Controller::kFastClickAttempts) {
      _WARNING(
          "StartMenuHandler: startup popup did not close after %d clicks; slowing retries to %lld s",
          g_controller.PopupClickAttempts(),
          static_cast<long long>(
              std::chrono::duration_cast<std::chrono::seconds>(StartMenuPolicy::Controller::kSlowRetryDelay).count()));
    }
  }
}

void HandleConfirmDialog(StartMenu *menu) {
  // tile048=confirm_question (id 8), tile078=confirm_warning (id 20), options0E4=confirm_container ListBox
  const std::string question = UIUtils::GetTileString(menu->tile048);
  const std::string warning = UIUtils::GetTileString(menu->tile078);
  const auto rows = ReadOptionRows(menu->options0E4);
  if (rows.empty()) {
    g_actionDelay.Reset();
    return;
  }

  const auto labels = ExtractLabels(rows);
  std::string signature = "confirm\n" + question + "\n" + warning;
  for (const auto &row : rows)
    signature += "\n" + row.label;

  const auto yesIndex = StartMenuPolicy::ChooseConfirmButton(question, warning, labels, g_controller.PendingChoice());
  if (!yesIndex) {
    if (!g_stateObservation.IsCurrent(menu, signature)) {
      g_stateObservation.Commit(menu, signature);
      _MESSAGE("StartMenuHandler: leaving non-entry confirm dialog for user: question=\"%s\" warning=\"%s\" "
               "options=[%s]",
               question.c_str(), warning.c_str(), JoinLabels(rows).c_str());
    }
    g_actionDelay.Reset();
    return;
  }

  const auto &target = rows[*yesIndex];
  if (!g_stateObservation.IsCurrent(menu, signature)) {
    g_stateObservation.Commit(menu, signature);
    _MESSAGE("StartMenuHandler: confirm dialog ready: question=\"%s\" -> targeting \"%s\"", question.c_str(),
             target.label.c_str());
  }

  menu->options0E4.SetSelectedTile(target.tile);
  menu->options0E4.ScrollToHighlight();
  if (!g_actionDelay.Ready(menu, signature, g_controller.ConfirmDelay()))
    return;

  if (ClickListItem(menu, target.tile)) {
    g_controller.OnConfirmClicked();
    g_actionDelay.Reset();
    _MESSAGE("StartMenuHandler: clicked confirm button \"%s\" (attempt %d)", target.label.c_str(),
             g_controller.ConfirmClickAttempts());
    if (g_controller.ConfirmClickAttempts() == StartMenuPolicy::Controller::kFastClickAttempts) {
      _WARNING(
          "StartMenuHandler: confirm dialog did not close after %d clicks; slowing retries to %lld s",
          g_controller.ConfirmClickAttempts(),
          static_cast<long long>(
              std::chrono::duration_cast<std::chrono::seconds>(StartMenuPolicy::Controller::kSlowRetryDelay).count()));
    }
  }
}

void HandleMainOptions(StartMenu *menu) {
  // options084 = main_container ListBox
  const auto rows = ReadOptionRows(menu->options084);
  if (rows.empty()) {
    g_actionDelay.Reset();
    return;
  }

  const auto labels = ExtractLabels(rows);
  const bool preferContinue = g_controller.PreferContinue();
  const auto selection = StartMenuPolicy::ChooseMainOption(labels, preferContinue);

  std::string signature = "main\n" + std::to_string(preferContinue ? 1 : 0);
  for (const auto &row : rows)
    signature += "\n" + row.label;

  if (!selection) {
    if (!g_stateObservation.IsCurrent(menu, signature)) {
      g_stateObservation.Commit(menu, signature);
      _WARNING("StartMenuHandler: no Continue or New option found on main menu (preferContinue=%d options=[%s])",
               preferContinue ? 1 : 0, JoinLabels(rows).c_str());
    }
    g_actionDelay.Reset();
    return;
  }

  const auto &target = rows[selection->index];
  if (!g_stateObservation.IsCurrent(menu, signature)) {
    g_stateObservation.Commit(menu, signature);
    _MESSAGE("StartMenuHandler: title screen ready (flags=%08X vis=%u preferContinue=%d options=[%s]) -> targeting "
             "\"%s\"",
             menu->flags, menu->unk24, preferContinue ? 1 : 0, JoinLabels(rows).c_str(), target.label.c_str());
  }

  menu->options084.SetSelectedTile(target.tile);
  menu->options084.ScrollToHighlight();
  if (!g_actionDelay.Ready(menu, signature, g_controller.MainMenuDelay()))
    return;

  if (ClickListItem(menu, target.tile)) {
    g_controller.OnMainOptionClicked(selection->choice);
    g_actionDelay.Reset();
    _MESSAGE("StartMenuHandler: clicked main menu option \"%s\" (attempt %d, continueAttempts=%d)",
             target.label.c_str(), g_controller.MainClickAttempts(), g_controller.ContinueAttempts());
    if (g_controller.MainClickAttempts() == StartMenuPolicy::Controller::kFastClickAttempts) {
      _WARNING(
          "StartMenuHandler: main menu did not advance after %d clicks; slowing retries to %lld s",
          g_controller.MainClickAttempts(),
          static_cast<long long>(
              std::chrono::duration_cast<std::chrono::seconds>(StartMenuPolicy::Controller::kSlowRetryDelay).count()));
    }
  }
}

} // namespace

void Reset() {
  g_controller.Reset();
  g_actionDelay.Reset();
  g_stateObservation.Reset();
  g_popupObservation.Reset();
  g_unhandledPopupObservation.Reset();
}

void SetAutoEnabled(bool enabled) {
  g_autoEnabled = enabled;
  g_actionDelay.Reset();
  g_stateObservation.Reset();
}

bool IsAutoEnabled() { return g_autoEnabled; }

bool Process() {
  auto *menu = StartMenu::Get();
  if (!IsTitleScreen(menu)) {
    Reset();
    return false;
  }

  if (!g_autoEnabled) {
    g_actionDelay.Reset();
    return true;
  }

  if (Interface::IsLoadingMenuVisible() || Menu::IsMenuVisible(Interface::Loading)) {
    g_actionDelay.Reset();
    return true;
  }

  if (auto *msgMenu = MessageMenu::Get(); msgMenu && msgMenu->tile && UIUtils::IsTopMenu(msgMenu, Interface::Message)) {
    HandleStartupPopup(msgMenu);
    return true;
  }

  // Vendored JG GameUI.h names menu ID 1013 (StartMenu) Interface::Pause.
  if (!UIUtils::IsTopMenu(menu, Interface::Pause)) {
    g_actionDelay.Reset();
    return true;
  }

  // tile044 = confirm_container (id 7)
  if (IsContainerVisible(menu->tile044)) {
    HandleConfirmDialog(menu);
    return true;
  }

  if (IsSubmenuOpen(menu)) {
    if (!g_stateObservation.IsCurrent(menu, "submenu")) {
      g_stateObservation.Commit(menu, "submenu");
      _DMESSAGE("StartMenuHandler: pausing main menu automation while a submenu is open");
    }
    g_actionDelay.Reset();
    return true;
  }

  // tile028 = main_container (id 0)
  if (IsContainerVisible(menu->tile028)) {
    HandleMainOptions(menu);
    return true;
  }

  g_actionDelay.Reset();
  return true;
}

std::string DescribeStatus() {
  auto *menu = StartMenu::Get();
  if (!IsTitleScreen(menu))
    return {};
  if (auto *msgMenu = MessageMenu::Get(); msgMenu && msgMenu->tile && UIUtils::IsTopMenu(msgMenu, Interface::Message)) {
    const std::string title = UIUtils::GetTileString(msgMenu->titleTile);
    const std::string text = UIUtils::GetTileString(msgMenu->messageText);
    const auto buttons = ReadPopupButtons(msgMenu);
    const auto decision = StartMenuPolicy::ChooseStartupPopupButton(title, text, ExtractLabels(buttons));
    return decision.buttonIndex ? "Dismissing a startup popup on the main menu."
                                : "A startup popup is open on the main menu.";
  }
  return "Navigating the main menu to enter the game.";
}

} // namespace Menus::StartMenuHandler
