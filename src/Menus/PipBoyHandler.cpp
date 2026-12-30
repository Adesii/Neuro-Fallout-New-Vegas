#include "PipBoyHandler.hpp"
#include "Actions/PersistentActionSet.hpp"
#include "Actions/PipBoy/ClosePipBoyAction.hpp"
#include "Context/MenuContext.hpp"
#include "GameUI.h"
#include "GameplayHandler.hpp"
#include "Menus/InventoryHandler.hpp"
#include "NeuroSDK.hpp"
#include "Utils/DebugLog.hpp"
#include <memory>
#include <string>

namespace Menus::PipBoyHandler {
namespace {

constexpr auto kTransitionTimeout = std::chrono::seconds(15);

struct Transition {
  Tab tab = Tab::Items;
  bool closing = false;
  bool activated = false;
  bool observedOpening = false;
  Clock::time_point startedAt;
  Clock::time_point nextStepAt;
};

Actions::PersistentActionSet g_actions;
bool g_observedOpen = false;
uint64_t g_session = 0;
std::optional<Transition> g_transition;
std::optional<Tab> g_announcedTab;

Interface::Menus MenuId(Tab tab) {
  switch (tab) {
  case Tab::Stats:
    return Interface::Stats;
  case Tab::Items:
    return Interface::Inventory;
  case Tab::Data:
    return Interface::PipboyData;
  }
  return Interface::NoMenu;
}

void StopTransition(const char *reason) {
  _WARNING("Pip-Boy navigation stopped: %s", reason);
  NeuroSDK::SendContext((std::string("## Pip-Boy navigation stopped\n") + reason).c_str());
  g_transition.reset();
}

// Stewie Tweaks (nvse_stewie_tweaks.dll) hooks InterfaceManager::ClosePipboy's epilogue (0x70F6D3) and replaces
// `ret 4` with `ret`, leaking the 4-byte callback argument on ESP. Vanilla callers hide this via EBP frame teardown,
// while Debug `/RTCs` trips `__RTC_CheckEsp` inside `ThisCall`. Saving and restoring ESP around the call absorbs the
// 4-byte skew in both Debug and Release builds while letting Stewie's hook run normally.
void ClosePipboySafe(InterfaceManager *manager) {
#if defined(_MSC_VER) && defined(_M_IX86)
  __asm {
    mov esi, esp
    push 0
    mov ecx, manager
    mov eax, 0x70F690
    call eax
    mov esp, esi
  }
#else
  manager->ClosePipboy(nullptr);
#endif
}

void AdvanceTransition() {
  if (!g_transition)
    return;
  auto *manager = InterfaceManager::GetSingleton();
  const auto now = Clock::now();
  auto &transition = *g_transition;
  if (!manager || now - transition.startedAt > kTransitionTimeout) {
    StopTransition("The native Pip-Boy animation did not complete. Close any obstructing menu before retrying.");
    return;
  }
  if (now < transition.nextStepAt)
    return;
  transition.nextStepAt = now + kStepDelay;

  const bool closed = manager->pipBoyMode == 0 && !IsOpen();
  const auto tab = CurrentTab();
  const bool ready = tab && IsActive(*tab);
  if (transition.closing) {
    // The player may close the Pip-Boy or switch tabs before our activation;
    // completion follows the observed menu state, not the tab accepted on.
    if (closed) {
      NeuroSDK::SendContext("## Pip-Boy\nClosed. Gameplay controls are available again.", true);
      _MESSAGE("Pip-Boy visibly closed");
      g_transition.reset();
      return;
    }
    if (transition.activated)
      return;
    if (!ready)
      return; // Popups retain their own controls; never close through them.
    ClosePipboySafe(manager);
  } else {
    if (transition.activated) {
      transition.observedOpening |= !closed;
      if (ready) {
        if (*tab == transition.tab) {
          _MESSAGE("Pip-Boy requested tab visibly opened");
        } else {
          _WARNING("Pip-Boy opened on a different tab than requested");
          NeuroSDK::SendContext("## Pip-Boy\nOpened on a different tab than requested.", true);
        }
        g_transition.reset();
      } else if (closed && transition.observedOpening) {
        StopTransition("The Pip-Boy closed before the requested tab opened.");
      }
      return;
    }
    if (manager->pipBoyMode != 0 || manager->IsInMenuMode()) {
      StopTransition("Another menu opened before the Pip-Boy could be opened.");
      return;
    }
    // Vendored JG's native calls animate the Pip-Boy. Its pinned TogglePipBoy
    // command corroborates mode 0 (closed), mode 3 (ready), and nullptr callbacks.
    manager->OpenPipboy(nullptr, MenuId(transition.tab));
  }
  transition.activated = true;
  _VMESSAGE("Pip-Boy native %s activated", transition.closing ? "close" : "open");
}

} // namespace

std::optional<Tab> CurrentTab() {
  uint32_t top = Interface::GetTopMenuID();
  if (top == Interface::MainFour) {
    // JG's UI commands and JIP's GetTopVisibleMenuID corroborate that the
    // rendered Pip-Boy can report the shared MainFour root instead of a tab ID.
    if (Menu::IsMenuVisible(Interface::PipboyRepair) || Menu::IsMenuVisible(Interface::ItemModMenu))
      return std::nullopt;
    auto *manager = InterfaceManager::GetSingleton();
    if (manager && manager->activeMenu)
      top = manager->activeMenu->GetID();
    if (top == Interface::MainFour) {
      if (Menu::IsMenuVisible(Interface::Inventory))
        top = Interface::Inventory;
      else if (Menu::IsMenuVisible(Interface::Stats))
        top = Interface::Stats;
      else if (Menu::IsMenuVisible(Interface::PipboyData))
        top = Interface::PipboyData;
    }
  }
  switch (top) {
  case Interface::Stats:
    return Tab::Stats;
  case Interface::Inventory:
    return Tab::Items;
  case Interface::PipboyData:
    return Tab::Data;
  default:
    return std::nullopt;
  }
}

bool IsOpen() {
  return Menu::IsMenuVisible(Interface::Stats) || Menu::IsMenuVisible(Interface::Inventory) ||
         Menu::IsMenuVisible(Interface::PipboyData);
}

namespace {
// `current` is CurrentTab(), passed in so a caller that already has it does not resolve it again.
bool IsActiveWith(Tab tab, const std::optional<Tab> &current) {
  auto *manager = InterfaceManager::GetSingleton();
  return manager && manager->pipBoyMode == 3 && Menu::IsMenuVisible(MenuId(tab)) && current == tab;
}
} // namespace

bool IsActive(Tab tab) { return IsActiveWith(tab, CurrentTab()); }

bool IsTransitioning() { return g_transition.has_value(); }

bool IsExecuting() {
  // Include future tab executors here so navigation and gameplay share one lockout.
  return IsTransitioning() || InventoryHandler::IsExecuting();
}

void Reset(bool connectionLost) {
  InventoryHandler::Reset(connectionLost);
  if (connectionLost)
    g_actions.Abandon();
  else
    g_actions.Unregister();
  g_transition.reset();
  g_announcedTab.reset();
  g_observedOpen = false;
  ++g_session;
}

bool Process() {
  AdvanceTransition();
  const bool open = IsOpen();
  if (open != g_observedOpen) {
    g_observedOpen = open;
    ++g_session;
  }

  // Add future Stats/Data observation and executors here. Only the active tab
  // publishes actions; shared navigation waits for tab-specific execution.
  const bool inventoryBlocks = InventoryHandler::Process();
  if (g_actions.Empty())
    g_actions.Add(std::make_unique<Actions::PipBoy::ClosePipBoyAction>());
  const auto tab = CurrentTab();
  if (!open || !tab || *tab == Tab::Items || !IsActiveWith(*tab, tab)) {
    g_announcedTab.reset();
  } else if ((*tab == Tab::Stats || *tab == Tab::Data) && !IsExecuting() && g_announcedTab != tab) {
    if (NeuroSDK::SendContext(Context::FormatPipBoyTabOpened(*tab == Tab::Stats ? "Stats" : "Data").c_str(), false))
      g_announcedTab = tab;
  }
  g_actions.Sync(tab && IsActiveWith(*tab, tab) && !IsExecuting());
  return open || IsTransitioning() || inventoryBlocks;
}

bool AwaitsDecision() {
  if (IsExecuting())
    return false;
  const auto tab = CurrentTab();
  if (!tab || !IsActiveWith(*tab, tab))
    return false;
  if (*tab == Tab::Items)
    return InventoryHandler::AwaitsDecision();
  return g_announcedTab == tab;
}

Context::WaitingScreen GetWaitingScreen() {
  if (!AwaitsDecision())
    return {};
  const auto tab = CurrentTab();
  if (!tab)
    return {};
  if (*tab == Tab::Items)
    return {Context::WaitingScreen::Kind::PipBoyInventory, "Pip-Boy inventory"};
  if (*tab == Tab::Stats)
    return {Context::WaitingScreen::Kind::Menu, "Pip-Boy Stats tab"};
  return {Context::WaitingScreen::Kind::Menu, "Pip-Boy Data tab"};
}

std::string DescribeStatus() {
  if (g_transition)
    return g_transition->closing ? "Closing your Pip-Boy." : "Opening your Pip-Boy.";
  if (const std::string inv = InventoryHandler::DescribeStatus(); !inv.empty())
    return inv;
  if (const auto tab = CurrentTab(); tab && IsActiveWith(*tab, tab) && !AwaitsDecision())
    return "Opening your Pip-Boy.";
  return {};
}

Actions::PreparedAction PrepareOpen(Tab tab) {
  const uint64_t session = g_session;
  auto revalidate = [session]() -> std::optional<std::string> {
    std::string error;
    if (!GameplayHandler::ValidateGameplayAction(error))
      return error;
    auto *manager = InterfaceManager::GetSingleton();
    if (session != g_session || !manager || manager->IsInMenuMode() || manager->pipBoyMode != 0 || IsOpen() ||
        IsTransitioning())
      return "Wait for the current menu or Pip-Boy animation to finish before opening the Pip-Boy.";
    return std::nullopt;
  };
  if (auto error = revalidate())
    return Actions::PreparedAction::Failure(*error);
  return Actions::PreparedAction::Success(
      [tab] {
        const auto now = Clock::now();
        g_transition = Transition{.tab = tab, .startedAt = now, .nextStepAt = now + kStepDelay};
      },
      revalidate);
}

Actions::PreparedAction PrepareClose() {
  const uint64_t session = g_session;
  const auto tab = CurrentTab();
  auto revalidate = [session, tab]() -> std::optional<std::string> {
    if (session != g_session || !tab || !IsActive(*tab))
      return "The Pip-Boy is no longer the active menu. Finish the current popup first.";
    if (IsExecuting())
      return "Wait for the accepted Pip-Boy actions to finish before closing it.";
    return std::nullopt;
  };
  if (auto error = revalidate())
    return Actions::PreparedAction::Failure(*error);
  return Actions::PreparedAction::Success(
      [] {
        const auto now = Clock::now();
        g_transition = Transition{.closing = true, .startedAt = now, .nextStepAt = now + kStepDelay};
      },
      revalidate);
}

} // namespace Menus::PipBoyHandler
