#include "StubMenuHandler.hpp"
#include "Actions/Menu/CloseMenuAction.hpp"
#include "Actions/PersistentActionSet.hpp"
#include "Context/MenuContext.hpp"
#include "GameUI.h"
#include "Menus/NativeExit.hpp"
#include "Menus/Pacing.hpp"
#include "NeuroSDK.hpp"
#include "Utils/DebugLog.hpp"
#include "utils/ScopedState.hpp"
#include "utils/UIUtils.hpp"
#include <array>
#include <chrono>
#include <memory>
#include <optional>
#include <string>

namespace Menus::StubMenuHandler {
namespace {

using Pacing::Clock;
using Pacing::kStepDelay;

struct Entry {
  unsigned menuId;
  const char *action;
  const char *title;
  // Native exit control, relative to the menu root, and its XML <id> trait (used by Menu::HandleClick).
  // Paths and IDs come from the private menu XML (extracts/menus); Tutorial id=3 is also verified against
  // FalloutNV.exe 1.4.0.525 TutorialMenu::HandleClick (0x007E8DB0). None of the others has been clicked in game yet.
  const char *exitControl;
  int exitControlId;
};

// Menus left out on purpose: LevelUp (must be completed, not skipped), Hacking, Computers, Surgery and Caravan (their
// exits are handled in code, with no XML control), BlackJack (its exit button doubles as Stay) and Dialog, which has a
// real handler.
constexpr std::array kEntries = {
    Entry{Interface::Barter, "close_barter", "barter", "NOGLOW_BRANCH/BM_ButtonRect/BM_ButtonB", 19},
    Entry{Interface::LockPick, "close_lockpick", "lockpicking",
          "NOGLOW_BRANCH/LPM_MainRect/LPM_ButtonRect/LPM_ExitButton", 10},
    Entry{Interface::VendorRepair, "close_repair_services", "repair services",
          "NOGLOW_BRANCH/RSM_MainRect/RSM_ButtonRect/RSM_DoneButton", 15},
    Entry{Interface::PipboyRepair, "close_repair", "item repair",
          "GLOW_BRANCH/RM_MainRect/RM_ButtonRect/RM_CancelButton", 12},
    Entry{Interface::ItemModMenu, "close_item_mod", "weapon modification",
          "GLOW_BRANCH/IMM_MainRect/IMM_ButtonRect/IMM_CancelButton", 12},
    Entry{Interface::Recipe, "close_recipe", "crafting recipe", "NOGLOW_BRANCH/RM_ButtonRect/RM_ButtonB", 8},
    Entry{Interface::SleepWait, "close_sleep_wait", "sleep and wait", "NOGLOW_BRANCH/SWM_MainRect/SWM_CancelButton", 5},
    Entry{Interface::SlotMachine, "close_slot_machine", "slot machine",
          "NOGLOW_BRANCH/SMM_MainRect/SMM_ButtonRect/SMM_ExitButton", 8},
    Entry{Interface::Roulette, "close_roulette", "roulette", "NOGLOW_BRANCH/ROM_MainRect/ROM_ButtonRect/ROM_ExitButton",
          8},
    Entry{Interface::CompanionWheel, "close_companion_wheel", "companion wheel",
          "NOGLOW_BRANCH/CWM_MainRect/CWM_Button_Exit", 11},
    Entry{Interface::Tutorial, "close_tutorial", "tutorial",
          "NOGLOW_BRANCH/TM_Background/TM_depth_rect/TM_close_button", 3},
    Entry{Interface::BookMenu, "close_book", "book", "book_background/book_exit", 31},
};

std::array<std::unique_ptr<Actions::PersistentActionSet>, kEntries.size()> g_sets;
const Entry *g_open = nullptr; // the stubbed menu currently open
bool g_actionable = false;     // it is the top menu, so it owns the controls
bool g_announced = false;
uint64_t g_session = 0;
std::optional<CloseRequest> g_close;

const Entry *FindEntry(unsigned menuId) {
  for (const auto &entry : kEntries)
    if (entry.menuId == menuId)
      return &entry;
  return nullptr;
}

Actions::PersistentActionSet &SetFor(const Entry &entry) {
  auto &slot = g_sets[&entry - kEntries.data()];
  if (!slot) {
    slot = std::make_unique<Actions::PersistentActionSet>();
    slot->Add(std::make_unique<Actions::Menu::CloseMenuAction>(entry.menuId, entry.action, entry.title));
  }
  return *slot;
}

void UnregisterAll(bool connectionLost = false) {
  for (auto &set : g_sets) {
    if (!set)
      continue;
    if (connectionLost)
      set->Abandon();
    else
      set->Unregister();
  }
}

const Entry *FindOpenEntry() {
  // Prefer the top menu when one stubbed menu opens over another (for example, a first-time Tutorial popup appearing on
  // top of LockPick, Barter, Recipe, Repair, ItemMod, or CompanionWheel).
  if (const Entry *top = FindEntry(Interface::GetTopMenuID());
      top && ::Menu::IsMenuVisible(static_cast<Interface::Menus>(top->menuId)))
    return top;
  for (const auto &entry : kEntries)
    if (::Menu::IsMenuVisible(static_cast<Interface::Menus>(entry.menuId)))
      return &entry;
  return nullptr;
}

::Menu *MenuOf(const Entry &entry) { return UIUtils::GetMenuByType(entry.menuId); }

void FailClose(const Entry &entry, const std::string &reason) {
  _WARNING("Closing the %s menu failed: %s", entry.title, reason.c_str());
  g_close.reset();
  NeuroSDK::SendContext(("## " + std::string(entry.title) + " menu\n" + reason + " The menu is still open; try " +
                         entry.action + " again.")
                            .c_str());
}

void AdvanceClose(const Entry &entry) {
  if (!g_close)
    return;
  switch (AdvanceNativeClose(*g_close, MenuOf(entry), entry.exitControl, g_actionable, entry.exitControlId)) {
  case CloseStep::TimedOut:
    FailClose(entry, "The menu did not close.");
    break;
  case CloseStep::ControlUnavailable:
    FailClose(entry, "Its exit control could not be found or used.");
    break;
  case CloseStep::Clicked:
    _VMESSAGE("Clicked the exit control of the %s menu", entry.title);
    break;
  case CloseStep::Waiting:
    break;
  }
}

void Leave() {
  if (g_open && g_close && g_close->clicked)
    NeuroSDK::SendContext(
        ("## " + std::string(g_open->title) + " menu\nYou closed the menu. Gameplay controls are available again.")
            .c_str(),
        true);
  UnregisterAll();
  g_open = nullptr;
  g_actionable = false;
  g_announced = false;
  g_close.reset();
  ++g_session;
}

} // namespace

void Reset(bool connectionLost) {
  UnregisterAll(connectionLost);
  g_open = nullptr;
  g_actionable = false;
  g_announced = false;
  g_close.reset();
  ++g_session;
}

bool Process() {
  const Entry *open = FindOpenEntry();
  if (open != g_open) {
    Leave();
    g_open = open;
    if (g_open)
      _MESSAGE("Stubbed menu opened: %s", g_open->title);
  }
  if (!g_open)
    return false;

  g_actionable = Interface::GetTopMenuID() == g_open->menuId && MenuOf(*g_open) && MenuOf(*g_open)->tile;
  if (!g_actionable) {
    // A popup or another menu is on top and owns the controls.
    AdvanceClose(*g_open); // keeps the close timer paused while a popup covers the menu
    UnregisterAll();
    return true;
  }
  if (!g_announced)
    g_announced = NeuroSDK::SendContext(Context::FormatStubMenuOpened(g_open->title).c_str(), false);
  if (g_announced)
    SetFor(*g_open).Register();
  AdvanceClose(*g_open);
  return true;
}

bool AwaitsDecision() { return g_open && g_actionable && g_announced && !g_close; }

std::string ActiveTitle() { return g_open && g_actionable ? std::string(g_open->title) + " menu" : std::string(); }

std::string DescribeStatus() {
  if (g_open && g_close)
    return "Closing the " + std::string(g_open->title) + " menu.";
  if (g_open && g_actionable && !g_announced)
    return "Opening the " + std::string(g_open->title) + " menu.";
  return {};
}

Actions::PreparedAction PrepareClose(unsigned menuId) {
  const uint64_t session = g_session;
  auto revalidate = [session, menuId]() -> std::optional<std::string> {
    if (session != g_session || !g_open || g_open->menuId != menuId || !g_actionable)
      return "That menu is no longer the active menu.";
    if (g_close)
      return "The menu is already being closed.";
    return std::nullopt;
  };
  if (auto error = revalidate())
    return Actions::PreparedAction::Failure(*error);
  return Actions::PreparedAction::Success([] { g_close = CloseRequest{}; }, revalidate);
}

} // namespace Menus::StubMenuHandler
