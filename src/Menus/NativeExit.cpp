#include "NativeExit.hpp"
#include "GameTiles.h"
#include "GameUI.h"
#include "Utils/DebugLog.hpp"
#include "utils/UIUtils.hpp"

namespace Menus {
namespace {

const char *MatchName(UIUtils::ControlMatch match) {
  switch (match) {
  case UIUtils::ControlMatch::ExactPath:
    return "exact path";
  case UIUtils::ControlMatch::DescendantName:
    return "descendant name";
  case UIUtils::ControlMatch::DescendantId:
    return "descendant id";
  case UIUtils::ControlMatch::Missing:
    return "missing";
  }
  return "unknown";
}

} // namespace

CloseStep AdvanceNativeClose(CloseRequest &request, ::Menu *menu, const char *exitControl, bool actionable,
                             int exitControlId, Pacing::Clock::time_point now) {
  request.timer.Tick(actionable, now);
  if (!actionable)
    return CloseStep::Waiting;
  if (!request.timer.Started()) {
    request.timer.Start(now);
    request.nextStepAt = now + Pacing::kStepDelay;
  }
  if (request.timer.Expired(Pacing::kCloseTimeout))
    return CloseStep::TimedOut;
  if (request.clicked || now < request.nextStepAt)
    return CloseStep::Waiting;

  const auto lookup = UIUtils::FindControl(menu, exitControl, exitControlId);
  if (!lookup.tile) {
    _WARNING("Native close failed: control '%s' (fallback id=%d) not found (menu=%p id=%u tile=%p)",
             exitControl ? exitControl : "", exitControlId, menu, menu ? menu->id : 0u, menu ? menu->tile : nullptr);
    return CloseStep::ControlUnavailable;
  }
  if (lookup.match != UIUtils::ControlMatch::ExactPath) {
    _DMESSAGE("Native close resolved '%s' via %s -> '%s'", exitControl ? exitControl : "", MatchName(lookup.match),
              lookup.tile->name.pString ? lookup.tile->name.pString : "<unnamed>");
  }
  if (!UIUtils::IsControlAvailable(lookup.tile)) {
    auto *visible = lookup.tile->GetValue(kTileValue_visible);
    auto *target = lookup.tile->GetValue(kTileValue_target);
    _WARNING("Native close failed: control '%s' (%s) unavailable (visible=%s/%.2f target=%s/%.2f)",
             lookup.tile->name.pString ? lookup.tile->name.pString : "<unnamed>", MatchName(lookup.match),
             visible ? "set" : "default", visible ? visible->num : 1.0f, target ? "set" : "default",
             target ? target->num : 1.0f);
    return CloseStep::ControlUnavailable;
  }
  if (!UIUtils::ClickTile(menu, lookup.tile)) {
    _WARNING("Native close failed: control '%s' (%s) has no kTileValue_id trait",
             lookup.tile->name.pString ? lookup.tile->name.pString : "<unnamed>", MatchName(lookup.match));
    return CloseStep::ControlUnavailable;
  }
  request.clicked = true;
  return CloseStep::Clicked;
}

} // namespace Menus
