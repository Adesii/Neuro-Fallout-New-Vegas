#include "ContainerHandler.hpp"
#include "Actions/Container/CloseContainerAction.hpp"
#include "Actions/Container/LootAllAction.hpp"
#include "Actions/Container/LootItemAction.hpp"
#include "Actions/Container/QueryItemsAction.hpp"
#include "Actions/Container/QueryOwnItemsAction.hpp"
#include "Actions/Container/StowAwayItemAction.hpp"
#include "Actions/PersistentActionSet.hpp"
#include "Context/MenuContext.hpp"
#include "GameAPI.h"
#include "GameObjects.h"
#include "GameUI.h"
#include "Inventory/ItemListing.hpp"
#include "Inventory/MenuItems.hpp"
#include "Inventory/QuantityPrompt.hpp"
#include "Menus/NativeExit.hpp"
#include "Menus/Pacing.hpp"
#include "NeuroSDK.hpp"
#include "Utils/DebugLog.hpp"
#include "utils/ScopedState.hpp"
#include "utils/UIUtils.hpp"
#include <algorithm>
#include <chrono>
#include <deque>
#include <memory>
#include <optional>
#include <sstream>

namespace Menus::ContainerHandler {
namespace {

using Pacing::Clock;
using Pacing::kStepDelay;

// The pane filter value that shows every item (the "All" arrow position).
constexpr uint32_t kAllItemsFilter = 0;
constexpr auto kTransferTimeout = std::chrono::seconds(60);

struct Transfer {
  Inventory::ItemIdentity identity;
  std::string name;
  int stackCount = 0;        // stack size when accepted
  int targetCount = 0;       // resolved amount to move (1..stackCount)
  int lastObservedCount = 0; // remaining source stack count before the next click/prompt
  bool stow = false;
  bool all = false;
  enum class Phase { Select, Click, Confirm, Observe } phase = Phase::Select;
  ScopedState::StepTimer timer; // counts only while the container or its quantity prompt owns the controls
  Clock::time_point nextStepAt{};

  int ExpectedRemaining() const { return stackCount - targetCount; }
};

// An accepted query whose listing could not be sent yet; the send is retried instead of silently leaving the old
// listing bound with Neuro holding no data.
struct PendingQuery {
  bool own = false;
  int page = 0;
  Inventory::ItemQueryType type = Inventory::ItemQueryType::All;
  int attempts = 0;
};
constexpr int kMaxPublishAttempts = 5;
constexpr auto kPublishRetryDelay = std::chrono::seconds(1);

Actions::PersistentActionSet g_actions;
std::optional<CloseRequest> g_close;
std::optional<PendingQuery> g_pendingQuery;
ScopedState::Backoff g_publishRetry{kPublishRetryDelay};
ContainerMenu *g_owner = nullptr;
uint32_t g_containerId = 0;
uint64_t g_session = 0;
bool g_announced = false;
Clock::time_point g_openedAt;
Inventory::ItemListing g_containerItems;
Inventory::ItemListing g_ownItems;
std::deque<Transfer> g_transfers;

bool IsActive() {
  return Interface::GetTopMenuID() == Interface::Container && g_owner && ContainerMenu::GetSingleton() == g_owner &&
         g_owner->containerRef && g_owner->containerRef->GetFormID() == g_containerId;
}

MenuItemEntryList &Items(bool own) { return own ? g_owner->leftItems : g_owner->rightItems; }
Inventory::ItemListing &Listing(bool own) { return own ? g_ownItems : g_containerItems; }

ListBoxItem<ItemChange *> *FindLive(bool own, const Inventory::ItemIdentity &identity, bool *ambiguous = nullptr) {
  return Inventory::FindMenuItem(Items(own), identity, ambiguous);
}

size_t CountItems(bool own, Inventory::ItemQueryType type) { return Inventory::CountMenuItems(Items(own), type); }

std::vector<Inventory::ListedItem> ReadPage(bool own, Inventory::ItemQueryType type, size_t first) {
  return Inventory::ReadMenuItemPage(Items(own), type, first);
}

std::optional<std::string> ValidateSession(uint64_t session) {
  if (session != g_session || !IsActive())
    return "The looting container is no longer the active menu. Open a container first.";
  if (g_close)
    return "The container is being closed.";
  return std::nullopt;
}

std::optional<std::string> ValidatePage(bool own, int page, Inventory::ItemQueryType type) {
  return Inventory::ValidateMenuPage(Items(own), page, type);
}

std::string ContainerTitle() {
  std::string title =
      UIUtils::GetTileString(UIUtils::GetControl(g_owner, "NOGLOW_BRANCH/CM_ContainerRect/CM_ContainerTitle"));
  if (title.find_first_not_of(" \t\r\n") == std::string::npos && g_owner && g_owner->containerRef) {
    const char *name = g_owner->containerRef->GetFullName();
    if (name && name[0] != '\0')
      title = name;
    else
      title.clear();
  }
  return title;
}

// Silent for query results (she asked for them); the listing sent when the container opens is not, so she is prompted
// to act on it (todo 40: with a silent opening, Neuro sat idle in front of the open container).
bool PublishItems(bool own, int page, Inventory::ItemQueryType type, bool opening = false) {
  const size_t count = CountItems(own, type);
  const size_t first = static_cast<size_t>(page) * Inventory::kItemsPerPage;
  auto listed = ReadPage(own, type, first);
  std::string message;
  if (opening) {
    message = Context::FormatContainerOpened(ContainerTitle(), count == 0,
                                             Inventory::FormatItemPage(type, page, count, listed));
  } else {
    std::ostringstream context;
    context << "## " << (own ? "Your inventory" : "Container contents");
    if (!own)
      context << ": " << ContainerTitle();
    context << "\n" << Inventory::FormatItemPage(type, page, count, listed);
    message = context.str();
  }
  if (!NeuroSDK::SendContext(message.c_str(), !opening, !opening))
    return false;
  Listing(own).Replace(std::move(listed), first + 1);
  return true;
}

void BuildActions() {
  if (!g_actions.Empty())
    return;
  g_actions.Add(std::make_unique<Actions::Container::LootItemAction>())
      .Add(std::make_unique<Actions::Container::QueryItemsAction>())
      .Add(std::make_unique<Actions::Container::LootAllAction>())
      .Add(std::make_unique<Actions::Container::QueryOwnItemsAction>())
      .Add(std::make_unique<Actions::Container::StowAwayItemAction>())
      .Add(std::make_unique<Actions::Container::CloseContainerAction>());
}

void StopTransfers(const std::string &reason) {
  _WARNING("Container transfer stopped: %s", reason.c_str());
  NeuroSDK::SendContext(("## Container transfer stopped\n" + reason + " Query items again before retrying.").c_str());
  g_transfers.clear();
}

int ContainerCount() {
  int count = 0;
  for (auto *node = g_owner->rightItems.GetHead(); node; node = node->GetNext()) {
    auto *row = node->GetItem();
    if (row && row->object && row->object->iNumber > 0)
      count += row->object->iNumber;
  }
  return count;
}

void FinishTransfer() {
  const auto &transfer = g_transfers.front();
  const std::string context = transfer.all
                                  ? "## Container loot\nTake All completed; the container is empty."
                                  : "## Container transfer\n" + std::string(transfer.stow ? "Stowed " : "Looted ") +
                                        transfer.name + " x" + std::to_string(transfer.targetCount) + ".";
  NeuroSDK::SendContext(context.c_str(), true);
  g_transfers.pop_front();
}

void AdvanceTransfer() {
  if (g_transfers.empty())
    return;
  auto &transfer = g_transfers.front();
  const auto now = Clock::now();
  const bool quantityActive = Interface::GetTopMenuID() == Interface::Quantity;
  // A warning or another popup owns its own controls. Time spent waiting for it does not count toward the timeout.
  const bool running = IsActive() || quantityActive;
  transfer.timer.Tick(running, now);
  if (!running)
    return;
  if (!transfer.timer.Started()) {
    transfer.timer.Start(now);
    transfer.nextStepAt = now + kStepDelay;
  }
  if (transfer.timer.Expired(kTransferTimeout)) {
    if (quantityActive && transfer.phase == Transfer::Phase::Confirm)
      if (auto *quantity = Inventory::ActiveQuantityMenu())
        Inventory::CancelQuantity(*quantity);
    StopTransfers("The visible transfer timed out or the game refused the item.");
    return;
  }
  if (now < transfer.nextStepAt)
    return;
  transfer.nextStepAt = now + kStepDelay;

  if (quantityActive) {
    if (transfer.all || transfer.phase != Transfer::Phase::Confirm)
      return; // Never confirm a quantity menu that this transfer did not open.
    auto *quantity = Inventory::ActiveQuantityMenu();
    if (!quantity)
      return;
    const int neededNow = transfer.lastObservedCount - transfer.ExpectedRemaining();
    switch (Inventory::AdvanceQuantity(*quantity, transfer.lastObservedCount, neededNow)) {
    case Inventory::QuantityStep::Adjusting:
      transfer.nextStepAt = now + Inventory::kQuantityStepDelay;
      return;
    case Inventory::QuantityStep::Confirmed:
      transfer.phase = Transfer::Phase::Observe;
      return;
    case Inventory::QuantityStep::Mismatch:
      Inventory::CancelQuantity(*quantity);
      StopTransfers("The quantity prompt no longer matches the selected stack.");
      return;
    case Inventory::QuantityStep::Failed:
      StopTransfers("The native quantity controls are unavailable or have an invalid selected amount.");
      return;
    }
    return;
  }

  if (transfer.all) {
    if (transfer.phase == Transfer::Phase::Observe) {
      if (ContainerCount() == 0)
        FinishTransfer();
      return;
    }
    // Take All uses the same native control as the keyboard A shortcut.
    auto *control = UIUtils::GetControl(g_owner, "NOGLOW_BRANCH/CM_ButtonRect/CM_TakeAllButton");
    if (!UIUtils::ClickAvailable(g_owner, control)) {
      StopTransfers("Take All is unavailable in this container.");
      return;
    }
    transfer.phase = Transfer::Phase::Observe;
    return;
  }

  bool ambiguous = false;
  auto *row = FindLive(transfer.stow, transfer.identity, &ambiguous);
  if (ambiguous) {
    StopTransfers("The selected stack became ambiguous; completion cannot be confirmed.");
    return;
  }
  if (transfer.phase == Transfer::Phase::Observe || transfer.phase == Transfer::Phase::Confirm) {
    const int expectedRemaining = transfer.ExpectedRemaining();
    if (!row) {
      if (expectedRemaining == 0)
        FinishTransfer();
      else
        StopTransfers("The stack disappeared instead of completing the requested partial transfer.");
      return;
    }
    const int liveCount = row->object->iNumber;
    if (liveCount == expectedRemaining) {
      FinishTransfer();
      return;
    }
    if (liveCount > transfer.lastObservedCount) {
      StopTransfers("The stack grew unexpectedly before the transfer could be confirmed.");
      return;
    }
    if (liveCount < expectedRemaining) {
      StopTransfers("More items were moved than requested.");
      return;
    }
    // On small stacks below FNV's quantity prompt threshold, a single click moves one item at a time.
    if (liveCount < transfer.lastObservedCount) {
      if (transfer.phase == Transfer::Phase::Observe) {
        StopTransfers("The stack changed without reaching the confirmed transfer quantity.");
        return;
      }
      transfer.lastObservedCount = liveCount;
      transfer.phase = Transfer::Phase::Select;
    }
    return;
  }
  if (!row) {
    StopTransfers("The selected stack disappeared or became ambiguous.");
    return;
  }
  const auto filter = transfer.stow ? g_owner->leftFilter : g_owner->rightFilter;
  if (filter != kAllItemsFilter) {
    const char *arrow = transfer.stow ? "NOGLOW_BRANCH/CM_ItemsRect/CM_Items_LeftFilterArrow"
                                      : "NOGLOW_BRANCH/CM_ContainerRect/CM_Container_LeftFilterArrow";
    if (!UIUtils::ClickControl(g_owner, arrow))
      StopTransfers("The source pane's All-items filter could not be selected.");
    return;
  }
  auto &list = Items(transfer.stow);
  if (g_owner->currentItems != &list) {
    // JIP-LN-NVSE nvse/GameUI.h documents vtable slot 0x38 as
    // HandleSpecialKeyInput(code, float). Included JG calls it Unk_0E;
    // passing integer zero has the identical x86 stack representation to 0.0f.
    // Codes 13/14 are the native Shift+Left/Shift+Right pane shortcuts.
    g_owner->Unk_0E(transfer.stow ? 13 : 14, 0);
    return;
  }
  if (row->byte08) {
    StopTransfers("The item is hidden by the current menu or search filter.");
    return;
  }
  if (transfer.phase == Transfer::Phase::Select) {
    if (row->object->iNumber != transfer.lastObservedCount) {
      StopTransfers("The listed stack quantity changed before it could be selected.");
      return;
    }
    list.SetSelectedTile(row->tile);
    list.ScrollToHighlight();
    transfer.phase = Transfer::Phase::Click;
    return;
  }
  if (!UIUtils::IsControlAvailable(row->tile)) {
    StopTransfers("The selected item is not visible or actionable after scrolling.");
    return;
  }
  if (list.GetSelectedTile() != row->tile || row->object->iNumber != transfer.lastObservedCount) {
    StopTransfers("The visible item selection changed before transfer.");
    return;
  }
  if (!UIUtils::ClickTile(g_owner, row->tile)) {
    StopTransfers("The selected item could not be activated.");
    return;
  }
  transfer.phase = Transfer::Phase::Confirm;
}

void RetryPendingQuery() {
  if (!g_pendingQuery || !IsActive() || !g_publishRetry.Ready())
    return;
  // The page may have changed since the query was accepted; a stale request is dropped rather than sent.
  if (ValidatePage(g_pendingQuery->own, g_pendingQuery->page, g_pendingQuery->type)) {
    g_pendingQuery.reset();
    return;
  }
  if (PublishItems(g_pendingQuery->own, g_pendingQuery->page, g_pendingQuery->type)) {
    g_pendingQuery.reset();
    return;
  }
  if (++g_pendingQuery->attempts >= kMaxPublishAttempts) {
    _WARNING("Container listing could not be sent after %d attempts", kMaxPublishAttempts);
    g_pendingQuery.reset();
    return;
  }
  g_publishRetry.Fail();
}

void FailClose(const std::string &reason) {
  _WARNING("Container close failed: %s", reason.c_str());
  g_close.reset();
  NeuroSDK::SendContext(("## Container\n" + reason + " The container is still open.").c_str(), false);
}

// The Exit button is the native control behind the keyboard E shortcut (container_menu.xml, CM_ExitButton, id 11).
constexpr const char *kExitControl = "NOGLOW_BRANCH/CM_ButtonRect/CM_ExitButton";
constexpr int kExitControlId = 11;

void AdvanceClose() {
  if (!g_close)
    return;
  // A popup over the container owns the controls: neither click Exit underneath it nor count the wait as a failure.
  switch (AdvanceNativeClose(*g_close, g_owner, kExitControl, IsActive(), kExitControlId)) {
  case CloseStep::TimedOut:
    FailClose("The container did not close.");
    break;
  case CloseStep::ControlUnavailable:
    FailClose("The Exit button is unavailable.");
    break;
  case CloseStep::Waiting:
  case CloseStep::Clicked:
    break;
  }
}

} // namespace

void Reset(bool connectionLost) {
  g_close.reset();
  g_pendingQuery.reset();
  g_publishRetry.Reset();
  if (connectionLost)
    g_actions.Abandon();
  else
    g_actions.Unregister();
  g_owner = nullptr;
  g_containerId = 0;
  ++g_session;
  g_announced = false;
  g_containerItems.Clear();
  g_ownItems.Clear();
  g_transfers.clear();
}

bool Process() {
  auto *menu = ContainerMenu::GetSingleton();
  const bool visible = Menu::IsMenuVisible(Interface::Container);
  if (!visible || !menu || !menu->containerRef) {
    if (g_owner) {
      if (g_close && g_close->clicked)
        NeuroSDK::SendContext("## Container\nYou closed the container. Gameplay controls are available again.", true);
      if (!g_transfers.empty()) {
        if (g_transfers.front().all && g_transfers.front().phase == Transfer::Phase::Observe)
          NeuroSDK::SendContext("## Container loot\nTake All was activated and the container menu closed.", true);
        else
          StopTransfers("The container closed before the remaining transfers could be confirmed.");
      }
      Reset();
    } else {
      g_actions.Unregister();
    }
    return false;
  }
  if (menu != g_owner || menu->containerRef->GetFormID() != g_containerId) {
    if (!g_transfers.empty())
      StopTransfers("A different container was opened.");
    Reset();
    g_owner = menu;
    g_containerId = menu->containerRef->GetFormID();
    g_openedAt = Clock::now();
  }
  AdvanceTransfer();
  AdvanceClose();
  RetryPendingQuery();
  if (!IsActive()) {
    g_actions.Unregister();
    return !g_transfers.empty();
  }
  BuildActions();
  if (!g_announced) {
    // Wait a visible frame for native inventory population before announcing an empty container.
    if (Clock::now() - g_openedAt < kStepDelay)
      return true;
    g_announced = PublishItems(false, 0, Inventory::ItemQueryType::All, true);
  }
  if (g_announced)
    g_actions.Register();
  return true;
}

bool AwaitsDecision() { return IsActive() && g_announced && g_transfers.empty() && !g_close && !g_pendingQuery; }

std::string ActiveTitle() { return IsActive() ? ContainerTitle() : std::string(); }

std::string DescribeStatus() {
  if (g_close)
    return "Closing the container menu.";
  if (!g_transfers.empty())
    return g_transfers.front().all ? "Taking all items from the container." : "Transferring items in the container.";
  if (g_pendingQuery)
    return "Reading container items.";
  if (IsActive() && !g_announced)
    return "Opening the container menu.";
  return {};
}

Actions::PreparedAction PrepareQuery(bool own, int page, Inventory::ItemQueryType type) {
  const uint64_t session = g_session;
  auto revalidate = [session, own, page, type]() -> std::optional<std::string> {
    if (auto error = ValidateSession(session))
      return error;
    if (!g_transfers.empty())
      return "Wait for the accepted transfers to finish before querying a new item listing.";
    return ValidatePage(own, page, type);
  };
  if (auto error = revalidate())
    return Actions::PreparedAction::Failure(*error);
  return Actions::PreparedAction::Success(
      [own, page, type] {
        g_pendingQuery = PendingQuery{.own = own, .page = page, .type = type};
        g_publishRetry.Reset();
        RetryPendingQuery();
      },
      revalidate);
}

Actions::PreparedAction PrepareTransfer(bool stow, int index, std::optional<int> requestedQuantity) {
  const uint64_t session = g_session;
  auto &listing = Listing(stow);
  if (auto error = ValidateSession(session))
    return Actions::PreparedAction::Failure(*error);
  if (!listing.Available())
    return Actions::PreparedAction::Failure(stow ? "Call query_own_items first before using stow_away_item."
                                                 : "Call query_items first before using loot_item.");
  auto *item = listing.Find(index);
  if (!item)
    return Actions::PreparedAction::Failure(
        stow ? "Index is not in your last inventory listing. Call query_own_items first."
             : "Index is not in the last container listing. Call query_items first; only the first 15 indexes are "
               "listed on opening.");
  const auto identity = item->identity;
  const int stackCount = item->count;
  const int targetCount = Inventory::ResolveTransferQuantity(stackCount, requestedQuantity);
  const uint64_t revision = listing.Revision();
  auto revalidate = [session, stow, index, revision, identity, stackCount]() -> std::optional<std::string> {
    if (auto error = ValidateSession(session))
      return error;
    auto &listing = Listing(stow);
    if (listing.Revision() != revision)
      return "The item listing changed. Use the indexes in the latest query.";
    auto *item = listing.Find(index);
    if (!item || item->consumed)
      return "That listed stack has already been accepted for transfer. Choose another index or query again.";
    auto *live = FindLive(stow, identity);
    if (!live)
      return "That stack is no longer available or cannot be identified uniquely. Query items again.";
    if (live->object->iNumber != stackCount)
      return "That stack's quantity changed. Query items again before transferring it.";
    if (std::any_of(g_transfers.begin(), g_transfers.end(), [](const Transfer &transfer) { return transfer.all; }))
      return "Loot all is already in progress. Wait for it to finish.";
    return std::nullopt;
  };
  if (auto error = revalidate())
    return Actions::PreparedAction::Failure(*error);
  const std::string name = item->name;
  return Actions::PreparedAction::Success(
      [stow, index, identity, name, stackCount, targetCount] {
        Listing(stow).Consume(index);
        g_transfers.push_back({.identity = identity,
                               .name = name,
                               .stackCount = stackCount,
                               .targetCount = targetCount,
                               .lastObservedCount = stackCount,
                               .stow = stow});
      },
      revalidate);
}

Actions::PreparedAction PrepareLootAll() {
  const uint64_t session = g_session;
  auto revalidate = [session]() -> std::optional<std::string> {
    if (auto error = ValidateSession(session))
      return error;
    if (!g_transfers.empty())
      return "Wait for the accepted item transfers to finish before using loot_all.";
    if (!UIUtils::IsControlAvailable(UIUtils::GetControl(g_owner, "NOGLOW_BRANCH/CM_ButtonRect/CM_TakeAllButton")))
      return "Take All is not available in this container.";
    return std::nullopt;
  };
  if (auto error = revalidate())
    return Actions::PreparedAction::Failure(*error);
  return Actions::PreparedAction::Success([] { g_transfers.push_back({.all = true}); }, revalidate);
}

Actions::PreparedAction PrepareClose() {
  const uint64_t session = g_session;
  auto revalidate = [session]() -> std::optional<std::string> {
    if (auto error = ValidateSession(session))
      return error;
    if (!g_transfers.empty())
      return "Wait for the accepted item transfers to finish before closing the container.";
    if (!UIUtils::IsControlAvailable(UIUtils::GetControl(g_owner, "NOGLOW_BRANCH/CM_ButtonRect/CM_ExitButton")))
      return "The container cannot be closed right now.";
    return std::nullopt;
  };
  if (auto error = revalidate())
    return Actions::PreparedAction::Failure(*error);
  return Actions::PreparedAction::Success([] { g_close = CloseRequest{}; }, revalidate);
}

} // namespace Menus::ContainerHandler
