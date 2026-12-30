#include "MenuHandler.hpp"
#include "GameUI.h"
#include "Menus/CharGenHandler.hpp"
#include "Menus/CharacterEditorHandler.hpp"
#include "Menus/ContainerHandler.hpp"
#include "Menus/DialogHandler.hpp"
#include "Menus/MessagePopupHandler.hpp"
#include "Menus/PipBoyHandler.hpp"
#include "Menus/SpecialAllocationHandler.hpp"
#include "Menus/StartMenuHandler.hpp"
#include "Menus/StubMenuHandler.hpp"
#include "Menus/SubtitleHandler.hpp"
#include "Menus/TextEditHandler.hpp"
#include "Menus/TraitsHandler.hpp"
#include "Menus/VatsHandler.hpp"
#include "Utils/DebugLog.hpp"

namespace MenuHandler {

void Reset(bool connectionLost) {
  Menus::SubtitleHandler::Reset();
  Menus::StartMenuHandler::Reset();
  Menus::SpecialAllocationHandler::Reset();
  Menus::DialogHandler::Reset();
  Menus::CharGenHandler::Reset();
  Menus::TraitsHandler::Reset();
  Menus::ContainerHandler::Reset(connectionLost);
  Menus::PipBoyHandler::Reset(connectionLost);
  Menus::MessagePopupHandler::Reset();
  Menus::TextEditHandler::Reset();
  Menus::CharacterEditorHandler::Reset();
  Menus::VatsHandler::Reset();
  Menus::StubMenuHandler::Reset(connectionLost);
}

bool Process() {
  // Observation is independent of modal menu handling so subtitles are not lost behind a popup.
  Menus::SubtitleHandler::Process();
  Menus::DialogHandler::Observe();

  const UINT32 topMenu = Interface::GetTopMenuID();
  static UINT32 lastTopMenu = Interface::NoMenu;
  if (topMenu != lastTopMenu) {
    _DMESSAGE("MenuHandler top menu changed: %u -> %u", lastTopMenu, topMenu);
    lastTopMenu = topMenu;
  }
  const bool startMenuPresent = StartMenu::Get() != nullptr;
  const bool popupPresent = topMenu == Interface::Message && !startMenuPresent;
  const bool textEditPresent = topMenu == Interface::TextEdit;
  const bool characterEditorPresent = topMenu == Interface::RaceMenu;
  const bool dialogPresent = topMenu == Interface::Dialog;
  const bool charGenPresent = topMenu == Interface::CharGen;
  const bool traitsPresent = topMenu == Interface::Traits;
  // A popup, text prompt, character editor or StartMenu on top owns the controls. Every menu with a published action
  // window is still processed each frame, told it is obstructed, so it closes its window (freeing the process-wide
  // force for the popup's own window) and pauses its timers instead of going stale behind it.
  const bool modalPresent = startMenuPresent || popupPresent || textEditPresent || characterEditorPresent;
  const bool specialBlocksGameplay =
      Menus::SpecialAllocationHandler::Process(!modalPresent && !dialogPresent && !charGenPresent && !traitsPresent);
  const bool specialRunning = Menus::SpecialAllocationHandler::IsExecuting();
  const bool dialogBlocksGameplay = Menus::DialogHandler::Process(!modalPresent && !specialRunning);
  const bool charGenBlocksGameplay = Menus::CharGenHandler::Process(!modalPresent && !specialRunning);
  const bool traitsBlocksGameplay =
      Menus::TraitsHandler::Process(!modalPresent && !specialRunning && !Menus::CharGenHandler::IsExecuting());
  const bool containerBlocksGameplay = Menus::ContainerHandler::Process();
  const bool pipBoyBlocksGameplay = Menus::PipBoyHandler::Process();
  const bool vatsBlocksGameplay = Menus::VatsHandler::Process(!modalPresent && !dialogPresent);
  const bool stubMenuBlocksGameplay = Menus::StubMenuHandler::Process();

  if (Menus::StartMenuHandler::Process()) {
    Menus::MessagePopupHandler::Reset();
    Menus::TextEditHandler::Reset();
    Menus::CharacterEditorHandler::Reset();
    return true;
  }
  if (Menus::MessagePopupHandler::Process()) {
    Menus::TextEditHandler::Reset();
    Menus::CharacterEditorHandler::Reset();
    return true;
  }
  if (Menus::TextEditHandler::Process()) {
    Menus::CharacterEditorHandler::Reset();
    return true;
  }
  if (Menus::CharacterEditorHandler::Process())
    return true;
  if (dialogBlocksGameplay)
    return true;
  if (charGenBlocksGameplay)
    return true;
  if (traitsBlocksGameplay)
    return true;
  if (specialBlocksGameplay)
    return true;
  if (containerBlocksGameplay)
    return true;
  if (pipBoyBlocksGameplay)
    return true;
  if (vatsBlocksGameplay)
    return true;
  if (stubMenuBlocksGameplay)
    return true;

  // Unknown menus are not automated yet, but they still pause gameplay automation.
  auto *interfaceManager = InterfaceManager::GetSingleton();
  return interfaceManager && interfaceManager->IsInMenuMode();
}

std::string DescribeStatus() {
  if (Interface::IsLoadingMenuVisible() || Menu::IsMenuVisible(Interface::Loading))
    return "The game is loading.";
  if (std::string status = Menus::StartMenuHandler::DescribeStatus(); !status.empty())
    return status;
  if (StartMenu::Get())
    return "The game is paused in the pause menu.";

  for (const auto describe : {
           Menus::MessagePopupHandler::DescribeStatus,
           Menus::TextEditHandler::DescribeStatus,
           Menus::CharacterEditorHandler::DescribeStatus,
           Menus::DialogHandler::DescribeStatus,
           Menus::CharGenHandler::DescribeStatus,
           Menus::TraitsHandler::DescribeStatus,
           Menus::SpecialAllocationHandler::DescribeStatus,
       }) {
    if (std::string status = describe(); !status.empty())
      return status;
  }

  struct WaitingMenu {
    std::string (*describe)();
    bool (*awaitsDecision)();
  };
  // StubMenuHandler runs before PipBoyHandler because PipboyRepair/ItemModMenu open on top of the Pip-Boy.
  // AwaitsDecision() returns empty here without falling through so IdlePoker owns waiting screens.
  for (const auto &[describe, awaitsDecision] : {
           WaitingMenu{Menus::ContainerHandler::DescribeStatus, Menus::ContainerHandler::AwaitsDecision},
           WaitingMenu{Menus::StubMenuHandler::DescribeStatus, Menus::StubMenuHandler::AwaitsDecision},
           WaitingMenu{Menus::PipBoyHandler::DescribeStatus, Menus::PipBoyHandler::AwaitsDecision},
       }) {
    if (std::string status = describe(); !status.empty())
      return status;
    if (awaitsDecision())
      return {};
  }

  if (std::string status = Menus::VatsHandler::DescribeStatus(); !status.empty())
    return status;

  if (auto *interfaceManager = InterfaceManager::GetSingleton(); interfaceManager && interfaceManager->IsInMenuMode()) {
    switch (Interface::GetTopMenuID()) {
    case Interface::LevelUp:
      return "In the level-up menu, pausing gameplay.";
    case Interface::Hacking:
      return "In the terminal hacking minigame, pausing gameplay.";
    case Interface::Computers:
      return "Using a terminal menu, pausing gameplay.";
    case Interface::Surgery:
      return "In the facial surgery menu, pausing gameplay.";
    case Interface::BlackJack:
      return "Playing blackjack, pausing gameplay.";
    case Interface::Caravan:
      return "Playing Caravan, pausing gameplay.";
    case Interface::SPECIALBook:
      return "Reading the SPECIAL book, pausing gameplay.";
    case Interface::MedicalQuestionnaire:
      return "In the medical questionnaire menu, pausing gameplay.";
    case Interface::Credits:
      return "Viewing the credits screen.";
    case Interface::Quantity:
      return "In a quantity prompt, pausing gameplay.";
    case Interface::Pause:
    case Interface::AudioMenu:
    case Interface::VideoMenu:
    case Interface::GamePlayMenu:
      return "The game is paused in a settings or pause menu.";
    default:
      return "A menu is open, pausing gameplay.";
    }
  }
  return {};
}

} // namespace MenuHandler
