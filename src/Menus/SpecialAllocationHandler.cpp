#include "SpecialAllocationHandler.hpp"
#include "Actions/ActionRegistry.hpp"
#include "Actions/ActionWindow.hpp"
#include "Actions/Menu/SetSpecialAction.hpp"
#include "GameAPI.h"
#include "GameObjects.h"
#include "GameUI.h"
#include "Menus/Pacing.hpp"
#include "NeuroSDK.hpp"
#include "Utils/DebugLog.hpp"
#include "defs/LoveTesterMenu.hpp"
#include "utils/ScopedState.hpp"
#include "utils/UIUtils.hpp"
#include <array>
#include <chrono>
#include <memory>
#include <numeric>
#include <optional>
#include <string>

namespace Menus::SpecialAllocationHandler {
namespace {

using Pacing::Clock;
using Pacing::kRegisterRetryDelay;

constexpr auto kValueChangeDelay = std::chrono::milliseconds(180);
constexpr auto kPageChangeDelay = std::chrono::milliseconds(1500);
constexpr auto kReviewDelay = std::chrono::milliseconds(1500);
constexpr auto kExecutionTimeout = std::chrono::seconds(90);
constexpr auto kRecoveryTimeout = std::chrono::seconds(10);
constexpr int kMaxSteps = 120;

enum class ExecutionPhase { Reduce, Rewind, Allocate };

constexpr std::array<const char *, Special::kAttributeCount> kSpecialNames = {
    "Strength", "Perception", "Endurance", "Charisma", "Intelligence", "Agility", "Luck"};

struct ExecutionState {
  Menu *owner = nullptr;
  SpecialValues targets{};
  std::string completionSummary;
  // Both count only while the menu is on top and unobstructed, so a covering popup cannot time them out.
  ScopedState::StepTimer timer;
  ScopedState::StepTimer recoveryTimer;
  Clock::time_point nextStepAt;
  int steps = 0;
  ExecutionPhase phase = ExecutionPhase::Reduce;
  bool reviewed = false;
  bool waitingForClose = false;
  bool aborting = false;
  bool confirmationClicked = false;
};

std::unique_ptr<Actions::ActionWindow> g_window;
// A registration that fails persistently must not be retried (and logged) every frame.
ScopedState::Backoff g_registerRetry{kRegisterRetryDelay};
std::optional<ExecutionState> g_execution;
bool g_invalidOverlayLogged = false;
Menu *g_lastObservedMenu = nullptr;

int GetSpecialValue(int index) {
  auto *player = PlayerCharacter::GetSingleton();
  return player ? static_cast<int>(player->avOwner.GetBaseActorValueI(eActorVal_Strength + index)) : 0;
}

std::string BuildState(int totalPoints) {
  std::string state = "## SPECIAL allocation\n"
                      "You are in the Vit-O-Matic Vigor Tester character creation menu, not in gameplay.\n"
                      "Available total: **" +
                      std::to_string(totalPoints) + "**\n\n## Current values";
  for (int index = 0; index < Special::kAttributeCount; ++index)
    state += "\n- **" + std::string(kSpecialNames[index]) + ":** " + std::to_string(GetSpecialValue(index));
  return state;
}

std::string BuildCompletionSummary(const SpecialValues &values) {
  std::string summary = "## Character build: SPECIAL";
  for (int index = 0; index < Special::kAttributeCount; ++index)
    summary += "\n- " + std::string(kSpecialNames[index]) + ": " + std::to_string(values[index]);
  return summary;
}

bool IsTopMenu() { return UIUtils::IsTopMenu(LoveTester::GetMenu(), Interface::LoveTester); }

bool IsValidMenuData(const LoveTester::Data *data) {
  return data && data->currentPage >= 0 && data->currentPage <= Special::kLastPage &&
         data->totalPoints >= Special::kMinTotal && data->totalPoints <= Special::kMaxTotal;
}

bool IsInitialPage(int page) { return page == 0 || page == 1; }

void CloseWindow() {
  if (!g_window)
    return;
  if (g_window->Cancel())
    g_window.reset();
}

void AbortExecution(const std::string &reason) {
  if (!g_execution || g_execution->aborting)
    return;
  _WARNING("SPECIAL allocation stopped: %s", reason.c_str());
  NeuroSDK::SendContext(("## SPECIAL allocation stopped\n" + reason).c_str());
  g_execution->aborting = true;
  g_execution->waitingForClose = false;
  g_execution->confirmationClicked = false;
  const auto now = Clock::now();
  g_execution->recoveryTimer.Start(now);
  g_execution->nextStepAt = now;
}

bool ValuesMatch(const SpecialValues &targets) {
  for (int index = 0; index < Special::kAttributeCount; ++index) {
    if (GetSpecialValue(index) != targets[index])
      return false;
  }
  return true;
}

// The one place an execution ends after the menu is gone: reports the allocation once if it was confirmed.
void FinishExecution() {
  if (g_execution && g_execution->confirmationClicked) {
    NeuroSDK::SendContext(g_execution->completionSummary.c_str(), true);
    _MESSAGE("SPECIAL visual execution completed");
  }
  g_execution.reset();
}

void AdvanceExecution(bool unobstructed) {
  auto *menu = LoveTester::GetMenu();
  if (!g_execution)
    return;
  if (!menu) {
    FinishExecution();
    return;
  }
  if (menu != g_execution->owner) {
    AbortExecution("The Vitals Tester menu changed unexpectedly.");
    return;
  }
  if (!unobstructed)
    return;
  if (!IsTopMenu()) {
    if (Menu::IsMenuVisible(Interface::LoveTester))
      return;
    if (!g_execution->confirmationClicked && !g_execution->aborting)
      _WARNING("SPECIAL execution stopped because the Vitals Tester closed unexpectedly");
    FinishExecution();
    return;
  }

  const auto now = Clock::now();
  auto *data = LoveTester::GetData();
  if (!data)
    return;
  if (g_execution->aborting) {
    if (data->currentPage <= 0) {
      g_execution.reset();
      return;
    }
    if (g_execution->recoveryTimer.Elapsed() >= kRecoveryTimeout) {
      if (UIUtils::ClickControl(menu, "exit_menu")) {
        g_execution->aborting = false;
        g_execution->waitingForClose = true;
        g_execution->timer.Start(now);
      } else {
        g_execution->nextStepAt = now + kPageChangeDelay;
      }
      return;
    }
    if (now >= g_execution->nextStepAt && UIUtils::ClickControl(menu, "previous_page")) {
      ++g_execution->steps;
      g_execution->nextStepAt = now + kPageChangeDelay;
    }
    return;
  }
  if (g_execution->timer.Expired(kExecutionTimeout) || g_execution->steps >= kMaxSteps) {
    AbortExecution("The visual allocation sequence timed out.");
    return;
  }
  if (now < g_execution->nextStepAt)
    return;

  if (g_execution->waitingForClose)
    return;

  const int page = data->currentPage;
  bool clicked = false;
  auto delay = kValueChangeDelay;
  if (page == 0) {
    clicked = UIUtils::ClickControl(menu, "next_page");
    if (clicked)
      _VMESSAGE("SPECIAL execution advancing from cover to Strength");
    delay = kPageChangeDelay;
  } else if (page >= 1 && page <= Special::kLastAttributePage) {
    const int index = page - 1;
    const int current = GetSpecialValue(index);
    if (g_execution->phase == ExecutionPhase::Reduce) {
      if (current > g_execution->targets[index]) {
        clicked = UIUtils::ClickControl(menu, "decrease_value");
        if (clicked)
          _VMESSAGE("SPECIAL reduction pass page %d decreasing %d toward %d", page, current,
                    g_execution->targets[index]);
      } else {
        clicked = UIUtils::ClickControl(menu, "next_page");
        if (clicked)
          _VMESSAGE("SPECIAL reduction pass page %d complete; advancing", page);
        delay = kPageChangeDelay;
      }
    } else if (g_execution->phase == ExecutionPhase::Rewind) {
      if (page > 1) {
        clicked = UIUtils::ClickControl(menu, "previous_page");
        if (clicked)
          _VMESSAGE("SPECIAL execution rewinding from page %d", page);
        delay = kPageChangeDelay;
      } else {
        g_execution->phase = ExecutionPhase::Allocate;
        g_execution->nextStepAt = now + kReviewDelay;
        _MESSAGE("SPECIAL reduction pass complete; starting allocation pass");
        return;
      }
    } else {
      if (current < g_execution->targets[index]) {
        clicked = UIUtils::ClickControl(menu, "increase_value");
        if (clicked)
          _VMESSAGE("SPECIAL allocation pass page %d increasing %d toward %d", page, current,
                    g_execution->targets[index]);
      } else if (current > g_execution->targets[index]) {
        clicked = UIUtils::ClickControl(menu, "decrease_value");
        if (clicked)
          _VMESSAGE("SPECIAL allocation pass page %d decreasing %d toward %d", page, current,
                    g_execution->targets[index]);
      } else {
        clicked = UIUtils::ClickControl(menu, "next_page");
        if (clicked)
          _VMESSAGE("SPECIAL allocation pass page %d complete at %d; advancing", page, current);
        delay = kPageChangeDelay;
      }
    }
  } else if (page == 8) {
    if (g_execution->phase == ExecutionPhase::Reduce) {
      g_execution->phase = ExecutionPhase::Rewind;
      clicked = UIUtils::ClickControl(menu, "previous_page");
      if (clicked)
        _MESSAGE("SPECIAL reduction pass complete; rewinding to Strength");
      delay = kPageChangeDelay;
    } else if (g_execution->phase == ExecutionPhase::Rewind) {
      clicked = UIUtils::ClickControl(menu, "previous_page");
      delay = kPageChangeDelay;
    } else {
      if (!ValuesMatch(g_execution->targets)) {
        AbortExecution("The displayed SPECIAL values no longer match the accepted allocation.");
        return;
      }
      if (!g_execution->reviewed) {
        _VMESSAGE("SPECIAL execution reached review page");
        g_execution->reviewed = true;
        g_execution->nextStepAt = now + kReviewDelay;
        return;
      }
      g_execution->completionSummary = BuildCompletionSummary(g_execution->targets);
      clicked = UIUtils::ClickControl(menu, "exit_menu");
      if (clicked) {
        g_execution->confirmationClicked = true;
        _VMESSAGE("SPECIAL execution confirmed allocation and requested menu exit");
      }
      g_execution->waitingForClose = clicked;
      delay = kPageChangeDelay;
    }
  } else {
    AbortExecution("The Vitals Tester is on an unknown page.");
    return;
  }

  if (!clicked) {
    AbortExecution("A required Vitals Tester control was unavailable.");
    return;
  }
  ++g_execution->steps;
  g_execution->nextStepAt = now + delay;
}

} // namespace

bool ValidateAllocation(const SpecialValues &values, std::string &error) {
  auto *menu = LoveTester::GetMenu();
  auto *data = LoveTester::GetData();
  return IsValidMenuData(data) && RevalidateAllocation(values, menu, data->currentPage, data->totalPoints, error);
}

bool RevalidateAllocation(const SpecialValues &values, const void *expectedOwner, int expectedPage, int expectedTotal,
                          std::string &error) {
  auto *menu = LoveTester::GetMenu();
  auto *data = LoveTester::GetData();
  if (!menu || menu != expectedOwner || !IsValidMenuData(data) || data->currentPage != expectedPage ||
      !IsInitialPage(data->currentPage) || data->totalPoints != expectedTotal || !IsTopMenu() || g_execution) {
    error = "The Vitals Tester is no longer ready for a SPECIAL allocation.";
    return false;
  }

  const int selectedTotal = std::accumulate(values.begin(), values.end(), 0);
  if (selectedTotal != data->totalPoints) {
    error = "Selected SPECIAL total is " + std::to_string(selectedTotal) + ". Available total is " +
            std::to_string(data->totalPoints) + ". Adjust all seven values and try again.";
    return false;
  }
  return true;
}

void StartExecution(const SpecialValues &values) {
  auto *menu = LoveTester::GetMenu();
  auto *data = LoveTester::GetData();
  std::string error;
  if (!data || !RevalidateAllocation(values, menu, data->currentPage, data->totalPoints, error)) {
    NeuroSDK::SendContext(("## SPECIAL allocation could not start\n" + error).c_str());
    return;
  }
  const auto now = Clock::now();
  g_execution.emplace(ExecutionState{.owner = menu, .targets = values, .nextStepAt = now});
  g_execution->timer.Start(now);
  _MESSAGE("SPECIAL visual execution started: S%d P%d E%d C%d I%d A%d L%d", values[0], values[1], values[2], values[3],
           values[4], values[5], values[6]);
}

bool IsExecuting() { return g_execution.has_value(); }

void Reset() {
  if (g_window) {
    g_window->Release();
    g_window.reset();
  }
  g_registerRetry.Reset();
  g_execution.reset();
  g_invalidOverlayLogged = false;
  g_lastObservedMenu = nullptr;
}

bool Process(bool unobstructed) {
  auto *menu = LoveTester::GetMenu();
  auto *data = LoveTester::GetData();
  const bool menuOpen = menu && IsTopMenu();
  if (Interface::GetTopMenuID() == Interface::LoveTester && (!menu || !IsValidMenuData(data))) {
    if (!g_invalidOverlayLogged) {
      _WARNING("Vitals Tester overlay invalid (singleton: %p, lookup: %p, page: %d, total: %d)", menu,
               LoveTester::GetMenuByType(), data ? data->currentPage : -1, data ? data->totalPoints : -1);
      g_invalidOverlayLogged = true;
    }
    CloseWindow();
    return true;
  }
  if (IsValidMenuData(data))
    g_invalidOverlayLogged = false;

  auto *observedMenu = menuOpen ? menu : nullptr;
  if (observedMenu != g_lastObservedMenu) {
    if (observedMenu) {
      _DMESSAGE("Vitals Tester detected (menu: %p, top: %u, page: %d, total: %d, unobstructed: %s)", menu,
                Interface::GetTopMenuID(), data ? data->currentPage : -1, data ? data->totalPoints : -1,
                unobstructed ? "true" : "false");
    } else if (g_lastObservedMenu) {
      _DMESSAGE("Vitals Tester closed");
    }
    g_lastObservedMenu = observedMenu;
  }
  if (g_execution) {
    g_execution->timer.Tick(unobstructed && menuOpen);
    g_execution->recoveryTimer.Tick(unobstructed && menuOpen);
    AdvanceExecution(unobstructed);
    return g_execution.has_value() || menuOpen;
  }

  if (g_window && g_window->GetState() == Actions::ActionWindow::State::Ended)
    g_window.reset();
  if (g_window && g_window->GetState() == Actions::ActionWindow::State::Closing) {
    CloseWindow();
    return true;
  }
  if (Actions::ActionRegistry::Get().HasPendingResult("set_special"))
    return true;

  if (!menuOpen || !data || !unobstructed || !IsInitialPage(data->currentPage)) {
    CloseWindow();
    return menuOpen;
  }
  if (g_window || !g_registerRetry.Ready())
    return true;

  const std::string state = BuildState(data->totalPoints);
  const std::string query =
      "Choose all seven SPECIAL values from 1 to 10. Their total must equal " + std::to_string(data->totalPoints) + ".";
  g_window = std::make_unique<Actions::ActionWindow>();
  _MESSAGE("Opening set_special action window: %s", state.c_str());
  g_window->Add(std::make_unique<Actions::Menu::SetSpecialAction>())
      .SetForce(query, state, NeuroSDK::ActionPriority::Medium);
  if (!g_window->Register()) {
    g_registerRetry.Fail();
    if (g_window->GetState() != Actions::ActionWindow::State::Closing)
      g_window.reset();
    return true;
  }
  return true;
}

std::string DescribeStatus() {
  if (g_execution)
    return "Allocating your SPECIAL attributes on the Vit-O-Matic Vigor Tester.";
  if (LoveTester::GetMenu() && IsTopMenu())
    return "At the Vit-O-Matic Vigor Tester, waiting for your SPECIAL allocation.";
  return {};
}

} // namespace Menus::SpecialAllocationHandler
